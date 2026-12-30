// Books as they are seen: which picture is on the front of one, how wide it is, how thick, and in what cloth. Pictures come from the ones kept, in the frame they
// are first wanted in; what was never kept is made on other threads. A book without one is bound here: cloth or paper in a colour of its own, its title set on it.
#pragma once
#define Rect MacRect
#include <CoreGraphics/CoreGraphics.h>
#undef Rect
#include "app.h"

// What only the host can do. `file` is where a picture is kept as the GPU has it (az_gpu_kept, az_gpu_picture's `keep`).
typedef struct {
  bool (*kept)(int layer, uint64_t key, const char *file);      // starts to put it in that layer, then covers_here; false: there is no such file
  void (*give)(int layer, uint64_t key, const char *file, CGImageRef square);   // the same from a picture, which is kept there; called on any thread
  void (*wait)(double seconds);                                 // until those that were begun are there, at most so long
} CoverHost;
void covers_open(const char *folder, CoverHost h);              // before ui_open; the folder is the caches' `covers`
void covers_here(int layer, uint64_t key, const Color *edge);   // from any thread, without az_lock; edge NULL: it can't be read
void covers_fresh(void);                                        // there is another snapshot: nothing that was known of a ReadBook holds any more
void covers_close(void);                                        // covers_forget is in app.h

// The whole of a cover is in its layer, stretched to the square: `shape` gives it its width back.
AzBook book_of(const ReadBook *b, float high, bool ask);        // so many points high; `ask` false: only what is there already
float book_shape(const ReadBook *b);                            // width / height
Color book_color(const ReadBook *b);                            // the most of it
void book_flat(Rect r, const ReadBook *b, float alpha);         // only its front, as high as r, from its left
void books_soon(const ReadBook *b, float high);                 // it will be wanted
bool book_prepare(const ReadBook *b);                           // so that it is kept before it is seen; false: it is already
void books_wait(void);                                          // once in a frame, after all that is wanted was asked for, and before it is drawn
bool face_picture(Rect r, const char *file, float alpha);       // somebody's, round; false: there is none, and nothing was drawn
int face_layer(const char *file);                               // the layer that is in, or -1: not here yet
void cloth_paint(CGContextRef c, double w, double h, const char *id, const char *title, const char *author);   // a binding, y up
