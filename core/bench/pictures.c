// Pictures by the CPU's time, all threads: how long it takes to know how large one is, to draw it, and to draw a drawing. The way of Read 2.0 (ImageIO for all of it) stands beside ours.
//   bench-pictures [a.svg …]
#include "page/picture_inside.h"

#include <ImageIO/ImageIO.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static double now(void) {
  struct timespec t;
  clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t);
  return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6;
}
#define TIME(name, times, ...)                                                  \
  do {                                                                          \
    double least = 1e9;                                                         \
    for (int r_ = 0; r_ < 3; r_++) {                                            \
      double since = now();                                                     \
      for (int k_ = 0; k_ < (times); k_++) { __VA_ARGS__; }                     \
      least = fmin(least, (now() - since) / (times));                           \
    }                                                                           \
    printf("  %-44s %9.4f ms\n", name, least);                                  \
  } while (0)

static AzaBuf made(const char *type, int w, int h) {            // clouds of colour with some grain, as a photograph has
  uint8_t *p = malloc((size_t)w * (size_t)h * 4);
  uint32_t seed = 1;
  for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
    seed = seed * 1664525 + 1013904223;
    int grain = (int)(seed >> 28);
    uint8_t *q = p + ((size_t)y * (size_t)w + (size_t)x) * 4;
    q[0] = (uint8_t)(120 + 90 * sin(x / 97.) + grain), q[1] = (uint8_t)(120 + 90 * sin(y / 61. + x / 200.) + grain), q[2] = (uint8_t)(120 + 90 * cos((x + y) / 143.) + grain), q[3] = 255;
  }
  CGContextRef on = picture_context(p, w, h, (size_t)w * 4);
  CGImageRef image = CGBitmapContextCreateImage(on);
  CFMutableDataRef data = CFDataCreateMutable(NULL, 0);
  CFStringRef kind = CFStringCreateWithCString(NULL, type, kCFStringEncodingUTF8);
  CGImageDestinationRef to = CGImageDestinationCreateWithData(data, kind, 1, NULL);
  CGImageDestinationAddImage(to, image, NULL);
  CGImageDestinationFinalize(to);
  AzaBuf out = {0};
  aza_add(&out, aza_bytes(CFDataGetBytePtr(data), (size_t)CFDataGetLength(data)));
  CFRelease(to), CFRelease(kind), CFRelease(data), CGImageRelease(image), CGContextRelease(on);
  free(p);
  return out;
}

static CGImageSourceRef opened(AzaStr s) {
  CFDataRef data = CFDataCreate(NULL, (const UInt8 *)s.at, (CFIndex)s.length);
  CFDictionaryRef how = CFDictionaryCreate(NULL, (const void *[]){kCGImageSourceShouldCache}, (const void *[]){kCFBooleanFalse}, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
  CGImageSourceRef from = CGImageSourceCreateWithData(data, how);
  CFRelease(how), CFRelease(data);
  return from;
}
static void size_before(AzaStr s) {
  CGImageSourceRef from = opened(s);
  CFDictionaryRef said = from ? CGImageSourceCopyPropertiesAtIndex(from, 0, NULL) : NULL;
  if (said) CFRelease(said);
  if (from) CFRelease(from);
}
static void as_before(AzaStr s, uint8_t *pixels, int32_t w, int32_t h) {   // a thumbnail no larger than asked, and that drawn
  CGImageSourceRef from = opened(s);
  int32_t side = w > h ? w : h;
  CFNumberRef n = CFNumberCreate(NULL, kCFNumberSInt32Type, &side);
  CFDictionaryRef how = CFDictionaryCreate(NULL, (const void *[]){kCGImageSourceCreateThumbnailFromImageAlways, kCGImageSourceCreateThumbnailWithTransform, kCGImageSourceShouldCacheImmediately,
    kCGImageSourceThumbnailMaxPixelSize}, (const void *[]){kCFBooleanTrue, kCFBooleanTrue, kCFBooleanTrue, n}, 4, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
  CGImageRef image = CGImageSourceCreateThumbnailAtIndex(from, 0, how);
  CGContextRef on = picture_context(pixels, w, h, (size_t)w * 4);
  CGContextDrawImage(on, CGRectMake(0, 0, w, h), image);
  CGContextRelease(on), CGImageRelease(image), CFRelease(how), CFRelease(n), CFRelease(from);
}
// Every so many pixels only, and the rest of the way by one careful scaling: what was tried for all of them, and is kept for JPEG.
static void by_parts(AzaStr s, uint8_t *pixels, int32_t w, int32_t h, float wide) {
  int32_t part = wide >= (float)w * 8 ? 8 : wide >= (float)w * 4 ? 4 : wide >= (float)w * 2 ? 2 : 1;
  CGImageSourceRef from = opened(s);
  CFNumberRef n = CFNumberCreate(NULL, kCFNumberSInt32Type, &part);
  CFDictionaryRef how = CFDictionaryCreate(NULL, (const void *[]){kCGImageSourceSubsampleFactor, kCGImageSourceShouldCacheImmediately}, (const void *[]){n, kCFBooleanTrue}, 2, &kCFTypeDictionaryKeyCallBacks,
    &kCFTypeDictionaryValueCallBacks);
  CGImageRef image = CGImageSourceCreateImageAtIndex(from, 0, how);
  CGContextRef on = picture_context(pixels, w, h, (size_t)w * 4);
  CGContextSetInterpolationQuality(on, kCGInterpolationHigh);
  CGContextDrawImage(on, CGRectMake(0, 0, w, h), image);
  CGContextRelease(on), CGImageRelease(image), CFRelease(how), CFRelease(n), CFRelease(from);
}

int main(int count, char **names) {
  setvbuf(stdout, NULL, _IOLBF, 0);
  static const struct { const char *type; int w, h; } kinds[] = {{"public.jpeg", 4000, 3000}, {"public.jpeg", 1200, 1600}, {"public.png", 1600, 1200}, {"public.heic", 2000, 1500}, {"com.compuserve.gif", 800, 600}};
  for (size_t i = 0; i < sizeof kinds / sizeof *kinds; i++) {
    AzaBuf s = made(kinds[i].type, kinds[i].w, kinds[i].h);
    printf("%s, %d by %d, %zu KB\n", kinds[i].type, kinds[i].w, kinds[i].h, s.length >> 10);
    float w, h;
    AzaStr head = aza_upto(aza_all(&s), 65536);
    TIME("its size, as before", 16, size_before(head));
    TIME("its size", 256, read_picture_size(aza_upto(head, 1024), &w, &h) || read_picture_size(head, &w, &h));
    int pw = 1024, ph = (int)(1024.f * h / w);
    uint8_t *p = malloc((size_t)pw * (size_t)ph * 4);
    TIME("drawn 1024 wide", 2, picture_paint(aza_all(&s), p, pw, ph, (size_t)pw * 4));
    TIME("drawn 1024 wide, as before", 2, as_before(aza_all(&s), p, pw, ph));
    TIME("drawn 1024 wide, by parts", 2, by_parts(aza_all(&s), p, pw, ph, w));
    AzaBuf cover = {0};
    TIME("a cover of it", 1, aza_clear(&cover); read_cover_jpeg(aza_all(&s), &cover));
    aza_free(&cover);
    free(p);
    aza_free(&s);
  }
  for (int i = 1; i < count; i++) {
    AzaBuf s = {0};
    if (!aza_read_file(&s, names[i], NULL)) continue;
    ReadNames *all = read_names_new();
    const ReadMarkup *m = read_markup(aza_all(&s), all, false);
    int32_t node = m ? svg_root(m) : -1;
    float w, h;
    bool own;
    if (node >= 0 && svg_size(m, node, &w, &h, &own)) {
      int pw = 1024, ph = (int)fmaxf(1, 1024 * h / w);
      uint8_t *p = calloc((size_t)pw * (size_t)ph, 4);
      printf("%s, %zu KB, %d nodes\n", names[i], s.length >> 10, m->count);
      TIME("read", 1, aza_snap_drop(read_markup(aza_all(&s), all, false)));
      TIME("drawn 1024 wide", 1, svg_draw(NULL, AZA_NONE, m, node, p, pw, ph, (size_t)pw * 4, 0, NULL));
      free(p);
    }
    if (m) aza_snap_drop(m);
    aza_snap_drop(all);
    aza_free(&s);
  }
}
