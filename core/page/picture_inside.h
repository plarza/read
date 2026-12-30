// What the files that make pictures share.
#pragma once
#include "picture.h"

#include <CoreGraphics/CoreGraphics.h>

#define PICTURE_BYTES ((size_t)1 << 28)                         // the largest file that is looked at
#define PICTURE_SIDE 16384
#define DRAWING_BYTES ((size_t)1 << 24)

// `own`: it says how wide it is; without, it has the shape of its viewBox and takes the room there is.
bool svg_size(const ReadMarkup *m, int32_t node, float *w, float *h, bool *own);
int32_t svg_root(const ReadMarkup *m);                          // the first <svg> in it, or -1
// Over what is there already. `outer`: the drawing it is a picture in, or NULL: together they take no more time and go no deeper than one.
struct Svg;
bool svg_draw(const ReadEpub *book, AzaStr folder, const ReadMarkup *m, int32_t node, uint8_t *pixels, int32_t w, int32_t h, size_t stride, uint32_t ink, struct Svg *outer);

bool picture_is_drawing(AzaStr bytes);
bool picture_data(AzaStr address, AzaBuf *out);                 // a `data:` address
CGImageRef picture_decode(AzaStr bytes, int32_t w, int32_t h);   // the right way up, no smaller than needed to be drawn so large; `bytes` stay until it is let go of
bool picture_paint(AzaStr bytes, uint8_t *pixels, int32_t w, int32_t h, size_t stride);   // over what is there
CGContextRef picture_context(uint8_t *pixels, int32_t w, int32_t h, size_t stride);

CGImageRef media_frame(const char *path, int32_t w, int32_t h);   // of a film (media.m)
