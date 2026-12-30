// A page onto pixels, with Core Graphics: for tests, comparisons and thumbnails. The app's own painter is ui/pages.c.
#include "../pdf/pdf.h"
#include "set_inside.h"

#include <stdlib.h>

#include <CoreText/CoreText.h>

typedef struct { CGContextRef to; float high, scale; uint32_t color; float alpha; } Pixels;   // high: the page's, as y runs up here

static void color(Pixels *p, uint32_t rgb, float alpha) {
  rgb &= 0xFFFFFF;
  if (p->color == rgb && p->alpha == alpha) return;
  p->color = rgb;
  p->alpha = alpha;
  CGContextSetFillColor(p->to, (CGFloat[]){(rgb >> 16) / 255., (rgb >> 8 & 0xFF) / 255., (rgb & 0xFF) / 255., (double)alpha});
}

static void glyphs(void *context, const void *font, const ReadGlyph *g, int32_t count, float x, float y, float stretch, bool turned, uint32_t rgb) {
  Pixels *p = context;
  color(p, rgb, 1);
  CGFloat up = (double)(p->high - y);
  CGContextSetTextMatrix(p->to, turned ? (CGAffineTransform){0, -(double)stretch, 1, 0, (double)x, up} : (CGAffineTransform){(double)stretch, 0, 0, 1, (double)x, up});
  enum { MOST = 256 };
  CGGlyph names[MOST];
  CGPoint places[MOST];
  for (int32_t from = 0; from < count; from += MOST) {
    int32_t n = count - from < MOST ? count - from : MOST;
    for (int32_t k = 0; k < n; k++) {
      names[k] = g[from + k].glyph;
      places[k] = (CGPoint){(double)g[from + k].x, (double)g[from + k].y};
    }
    CTFontDrawGlyphs(font, names, places, (size_t)n, p->to);
  }
}

static void box(void *context, ReadBox r, float radius, uint32_t rgb, float alpha) {
  Pixels *p = context;
  color(p, rgb, alpha);
  // A thin line lies on whole pixels, or it would be two grey ones.
  if (r.h <= 2) r.y = roundf(r.y * p->scale) / p->scale;
  if (r.w <= 2) r.x = roundf(r.x * p->scale) / p->scale;
  CGRect rect = {{(double)r.x, (double)(p->high - r.y - r.h)}, {(double)r.w, (double)r.h}};
  if (radius <= 0) {
    CGContextFillRect(p->to, rect);
    return;
  }
  double corner = (double)read_least(radius, read_least(r.w, r.h) / 2);
  CGPathRef path = CGPathCreateWithRoundedRect(rect, corner, corner, NULL);
  CGContextAddPath(p->to, path);
  CGContextFillPath(p->to);
  CGPathRelease(path);
}

// Something that is drawn into pixels of its own first.
static void lay(Pixels *p, ReadBox r, float dim, bool (*draw)(const void *what, uint8_t *pixels, int32_t w, int32_t h, size_t stride), const void *what) {
  int32_t w = (int32_t)ceilf(r.w * p->scale), h = (int32_t)ceilf(r.h * p->scale);
  if (w <= 0 || h <= 0 || w > 1 << 14 || h > 1 << 14) return;
  size_t stride = (size_t)w * 4;
  uint8_t *room = aza_alloc_many((size_t)h, stride);
  if (draw(what, room, w, h, stride)) {
    if (dim > 0) {
      uint32_t keep = (uint32_t)lroundf((1 - dim) * 256);
      for (size_t k = 0; k < stride * (size_t)h; k++) if ((k & 3) != 3) room[k] = (uint8_t)(room[k] * keep >> 8);
    }
    CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef from = CGBitmapContextCreate(room, (size_t)w, (size_t)h, 8, stride, space, (CGBitmapInfo)((uint32_t)kCGImageAlphaPremultipliedFirst | (uint32_t)kCGBitmapByteOrder32Little));
    CGImageRef image = CGBitmapContextCreateImage(from);
    CGContextDrawImage(p->to, (CGRect){{(double)r.x, (double)(p->high - r.y - r.h)}, {(double)r.w, (double)r.h}}, image);
    CGImageRelease(image);
    CGContextRelease(from);
    CGColorSpaceRelease(space);
  }
  free(room);
}

typedef struct { const ReadPicture *picture; uint32_t ink; } Drawn;
static bool draw_picture(const void *what, uint8_t *pixels, int32_t w, int32_t h, size_t stride) {
  const Drawn *d = what;
  return read_picture_draw(d->picture, pixels, w, h, stride, d->ink);
}

static bool draw_page(const void *what, uint8_t *pixels, int32_t w, int32_t h, size_t stride) { return read_pdf_draw(what, (ReadBox){0, 0, 1, 1}, pixels, w, h, stride, NULL); }

typedef struct { Pixels p; uint32_t ink; } Painted;
static void picture(void *context, const ReadPicture *pic, ReadBox r, float dim) { lay(context, r, dim, draw_picture, &(Drawn){pic, ((Painted *)context)->ink}); }
static void page(void *context, const ReadLeaf *leaf, ReadBox r, float dim) { lay(context, r, dim, draw_page, leaf); }

bool read_leaf_pixels(const ReadLeaf *l, const ReadPaper *paper, const ReadMark *marks, int32_t count, float scale, uint8_t *pixels, int32_t w, int32_t h, size_t stride) {
  if (w <= 0 || h <= 0 || stride < (size_t)w * 4) return false;
  uint32_t ground = 0xFF000000 | paper->page;
  for (int32_t y = 0; y < h; y++) memset_pattern4(pixels + (size_t)y * stride, &ground, (size_t)w * 4);
  CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
  CGContextRef to = CGBitmapContextCreate(pixels, (size_t)w, (size_t)h, 8, stride, space, (CGBitmapInfo)((uint32_t)kCGImageAlphaPremultipliedFirst | (uint32_t)kCGBitmapByteOrder32Little));
  if (to) {
    CGContextSetFillColorSpace(to, space);
    // As an iPhone draws letters, and the app itself: a Mac would make them bolder. Each stands where it should to a quarter of a pixel.
    CGContextSetShouldSmoothFonts(to, false);
    CGContextSetAllowsFontSubpixelPositioning(to, true);
    CGContextSetShouldSubpixelPositionFonts(to, true);
    CGContextSetAllowsFontSubpixelQuantization(to, true);
    CGContextSetShouldSubpixelQuantizeFonts(to, true);
    CGContextScaleCTM(to, (double)scale, (double)scale);
    Painted painted = {{to, (float)h / scale, scale, 0, -1}, paper->ink};
    ReadPainter painter = {&painted, glyphs, box, picture, page};
    l->way->draw(l, &painter, paper, (ReadBox){0, 0, (float)w / scale, (float)h / scale}, marks, count);
    CGContextRelease(to);
  }
  CGColorSpaceRelease(space);
  return to != NULL;
}
