// This engine's half of compare.sh: the same measures of the same pages, and each page beside the one from before.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>

#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>

#include "page/set.h"

static double cpu(void) {
  struct rusage u;
  getrusage(RUSAGE_SELF, &u);
  return (double)(u.ru_utime.tv_sec + u.ru_stime.tv_sec) * 1000 + (double)(u.ru_utime.tv_usec + u.ru_stime.tv_usec) / 1000;
}
static int rising(const void *a, const void *b) { return (*(const double *)a > *(const double *)b) - (*(const double *)a < *(const double *)b); }

static uint8_t *draw(const ReadLeaf *l, int32_t *w, int32_t *h) {
  static const ReadPaper paper = {0xFFFFFF, 0x1D1D1F, 0x0A66C2, false};
  *w = (int32_t)(l->w * 3);
  *h = (int32_t)(l->h * 3);
  uint8_t *pixels = aza_alloc((size_t)*w * (size_t)*h * 4);
  read_leaf_pixels(l, &paper, NULL, 0, 3, pixels, *w, *h, (size_t)*w * 4);
  return pixels;
}

static CGImageRef image_of(uint8_t *pixels, int32_t w, int32_t h) {
  CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
  CGContextRef c = CGBitmapContextCreate(pixels, (size_t)w, (size_t)h, 8, (size_t)w * 4, space, (CGBitmapInfo)((uint32_t)kCGImageAlphaPremultipliedFirst | (uint32_t)kCGBitmapByteOrder32Little));
  CGImageRef image = CGBitmapContextCreateImage(c);
  CGContextRelease(c);
  CGColorSpaceRelease(space);
  return image;
}

static CFURLRef url_of(const char *path) { return CFURLCreateFromFileSystemRepresentation(NULL, (const uint8_t *)path, (CFIndex)strlen(path), false); }

static void beside(const char *folder, int32_t page, uint8_t *pixels, int32_t w, int32_t h) {
  char path[1024];
  snprintf(path, sizeof path, "%s/before-%d.png", folder, page);
  CFURLRef url = url_of(path);
  CGImageSourceRef from = CGImageSourceCreateWithURL(url, NULL);
  CGImageRef before = from ? CGImageSourceCreateImageAtIndex(from, 0, NULL) : NULL, now = image_of(pixels, w, h);
  int32_t all = before ? w * 2 + 24 : w;
  uint8_t *both = aza_alloc((size_t)all * (size_t)h * 4);
  memset(both, 0x80, (size_t)all * (size_t)h * 4);
  CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
  CGContextRef c = CGBitmapContextCreate(both, (size_t)all, (size_t)h, 8, (size_t)all * 4, space, (CGBitmapInfo)((uint32_t)kCGImageAlphaPremultipliedFirst | (uint32_t)kCGBitmapByteOrder32Little));
  if (before) CGContextDrawImage(c, CGRectMake(0, 0, w, h), before);
  CGContextDrawImage(c, CGRectMake(before ? w + 24 : 0, 0, w, h), now);
  CGImageRef image = CGBitmapContextCreateImage(c);
  snprintf(path, sizeof path, "%s/both-%d.png", folder, page);
  CFURLRef to = url_of(path);
  CGImageDestinationRef out = CGImageDestinationCreateWithURL(to, CFSTR("public.png"), 1, NULL);
  CGImageDestinationAddImage(out, image, NULL);
  CGImageDestinationFinalize(out);
  CFRelease(out);
  CFRelease(to);
  CGImageRelease(image);
  CGContextRelease(c);
  CGColorSpaceRelease(space);
  free(both);
  CGImageRelease(now);
  CGImageRelease(before);
  if (from) CFRelease(from);
  CFRelease(url);
}

// How evenly lines are filled, from what each engine wrote down of its own: gaps are first spaces, in the type's size.
// `half`: the old one told half of what a line gives a space, as Core Text's carets have it; this is a space's own width then.
static void even(const char *folder, const char *who, double size, double high, double half) {
  char path[1024];
  snprintf(path, sizeof path, "%s/%s.txt", folder, who);
  FILE *in = fopen(path, "r");
  if (!in) return;
  int start, end, page, column, hyphen, last, lines = 0, rivers = 0, spots = 0, run[64], hyphens = 0, runs = 0, ladders = 0, before = 0, loose = 0, holes = 0, tight = 0, filled = 0, stubs = 0, pages = 0, less = 0, at = 0, side = 0;
  double gap, x, width, foot, all = 0, worst = 0, down = 0, spot[64];
  char list[2048];
  while (fscanf(in, "%d %d %d %d %d %d %lf %lf %lf %lf %2047s", &start, &end, &page, &column, &hyphen, &last, &gap, &x, &width, &foot, list) == 11) {
    if (page != at || column != side) {
      less += down < high - size * 1.5;
      pages++;
      at = page;
      side = column;
      down = 0;
    }
    down = foot > down ? foot : down;
    lines++;
    // A river: a space under a space under a space, or more.
    double now[64];
    int n = 0, long_[64];
    for (char *rest = list, *one; (one = strsep(&rest, ",")) && n < 64;) {
      if (!*one) continue;
      now[n] = atof(one);
      long_[n] = 1;
      for (int k = 0; k < spots; k++) if (fabs(spot[k] - now[n]) < size * .2 && run[k] >= long_[n]) long_[n] = run[k] + 1;
      rivers += long_[n] == 4;
      n++;
    }
    spots = n;
    memcpy(spot, now, sizeof spot);
    memcpy(run, long_, sizeof run);
    hyphens += hyphen;
    runs += hyphen && before;
    before = hyphen ? before + 1 : 0;
    ladders += before == 3;
    stubs += last && width < size * 2.5;
    if (gap <= 0) continue;
    double wide = (half > 0 ? gap * 2 - half : gap) / size;
    filled++;
    all += (wide - .25) * (wide - .25);
    loose += wide > .5;
    holes += wide > .625;
    tight += wide < .19;
    worst = wide > worst ? wide : worst;
  }
  fclose(in);
  printf("%-7s %5d lines  %4d columns, %d short  gaps: %.4f from even, %d tight, %d loose, %d holes, widest %.2f em  %d hyphens, %d under one another, %d ladders  %d stubs  %d rivers\n", who, lines, pages + 1, less, filled ? sqrt(all / filled) : 0, tight, loose, holes,
         worst, hyphens, runs, ladders, stubs, rivers);
}

int main(int argc, char **argv) {
  if (argc < 9) return 1;
  AzaError error = {0};
  ReadLook look = {.size = (float)atof(argv[4]), .leading = 1.5f, .justify = true, .hyphens = true};
  for (int32_t f = 0; f < FACE_COUNT; f++) if (strcmp(read_face_key((ReadFace)f), argv[5]) == 0) look.face = (ReadFace)f;
  enum { RUNS = 5, STEPS = 5 };
  double took[STEPS][RUNS];
  const ReadSetting *set = NULL;
  for (int32_t run = 0; run < RUNS; run++) {
    const ReadEpub *book = read_epub(argv[1], &error);
    if (!book) return fprintf(stderr, "%s\n", error.message), 1;
    snprintf(look.language, sizeof look.language, "%.*s", book->language.length >= 2 ? 2 : 0, book->language.length ? book->language.at : "");
    if (!look.language[0]) memcpy(look.language, "en", 3);
    int32_t part = atoi(argv[3]) < 0 ? book->part_count / 2 : atoi(argv[3]), w, h;
    const ReadSource *source = read_source(book, 1);
    ReadGeometry g = read_geometry((float)atof(argv[6]), (float)atof(argv[7]), 26, look.size, true, true, READ_MEASURE);
    double c = cpu();
    const ReadChapter *text = read_source_chapter(source, part, &look);
    took[0][run] = cpu() - c;
    c = cpu();
    ReadType *type = read_type(book, NULL, &look);
    aza_snap_drop(set);
    set = read_set(type, text, &g, false);
    took[1][run] = cpu() - c;
    const ReadPage *pages;
    int32_t count = read_setting_pages(set, &pages);
    const ReadLeaf *leaf = read_setting_leaf(set, count / 2);
    for (int32_t k = 2; k < 4; k++) {
      c = cpu();
      free(draw(leaf, &w, &h));
      took[k][run] = cpu() - c;
    }
    aza_snap_drop(leaf);
    ReadLook larger = look;
    larger.size += 2;
    const ReadChapter *text2 = read_source_chapter(source, part, &larger);
    ReadGeometry g2 = read_geometry((float)atof(argv[6]), (float)atof(argv[7]), 26, larger.size, true, true, READ_MEASURE);
    c = cpu();
    ReadType *type2 = read_type(book, NULL, &larger);
    aza_snap_drop(read_set(type2, text2, &g2, false));
    took[4][run] = cpu() - c;
    aza_snap_drop(type2);
    aza_snap_drop(type);
    aza_snap_drop(text);
    aza_snap_drop(text2);
    aza_snap_drop(source);
    aza_snap_drop(book);
  }
  static const char *const names[STEPS] = {"text", "lines", "draw", "draw again", "larger"};
  printf("now:   ");
  for (int32_t k = 0; k < STEPS; k++) {
    qsort(took[k], RUNS, sizeof(double), rising);
    printf(" %s %.2f ", names[k], took[k][RUNS / 2]);
  }
  printf("\n");

  const ReadChapter *c = read_setting_chapter(set);
  const ReadLine *lines;
  const ReadPage *pages;
  int32_t page_count = read_setting_pages(set, &pages);
  read_setting_lines(set, &lines);
  char path[1024];
  snprintf(path, sizeof path, "%s/now.txt", argv[2]);
  FILE *out = fopen(path, "w");
  for (int32_t p = 0; p < page_count; p++) {
    const ReadLeaf *leaf = read_setting_leaf(set, p);
    for (int32_t k = 0; k < pages[p].column_count; k++) {
      for (int32_t i = pages[p].columns[k].from; i < pages[p].columns[k].to; i++) {
        const ReadLine *l = &lines[i];
        double gap = 0;
        if (c->paragraphs[l->paragraph].align == READ_JUSTIFIED && !l->last && !l->hard) {
          for (int32_t at = l->start; at + 1 < l->end; at++) {
            if (c->units[at] != 0x20 || c->units[at + 1] == 0x20) continue;
            ReadBox box[4];
            int32_t n = leaf->way->boxes(leaf, (ReadSpan){at, at + 1}, box, 4);
            gap = n ? (double)box[0].w : 0;
            break;
          }
        }
        fprintf(out, "%d %d %d %d %d %d %.2f %.2f %.2f %.2f ", l->start, l->end, p, k, l->hyphen, l->last, gap, (double)l->x, (double)l->width, (double)(l->y + l->height));
        for (int32_t at = l->start; at + 1 < l->end; at++) {
          ReadBox box[1];
          if (c->units[at] == 0x20 && leaf->way->boxes(leaf, (ReadSpan){at, at + 1}, box, 1)) fprintf(out, "%.1f,", (double)(box[0].x + box[0].w / 2 - leaf->way->caret(leaf, l->start).x + l->x));
        }
        fprintf(out, ",\n");
      }
    }
    aza_snap_drop(leaf);
  }
  fclose(out);
  for (char *list = argv[8], *one; (one = strsep(&list, ","));) {
    int32_t p = atoi(one), w, h;
    if (p >= page_count) continue;
    const ReadLeaf *leaf = read_setting_leaf(set, p);
    uint8_t *pixels = draw(leaf, &w, &h);
    beside(argv[2], p, pixels, w, h);
    free(pixels);
    aza_snap_drop(leaf);
  }
  ReadType *type = read_type(NULL, NULL, &look);
  double space = 0;
  for (int32_t k = 0; k < c->paragraph_count && space <= 0; k++) if (c->paragraphs[k].align == READ_JUSTIFIED) space = (double)read_metrics(type, read_font(type, c, c->paragraphs[k].style)).space;
  aza_snap_drop(type);
  even(argv[2], "before", (double)look.size, atof(argv[7]) - 20, space);
  even(argv[2], "now", (double)look.size, atof(argv[7]) - 20, 0);
  aza_snap_drop(set);
  return 0;
}
