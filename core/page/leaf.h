// A page as whoever shows it sees it, of an EPUB or a PDF: what is on it, and how a finger finds words there.
#pragma once
#include "look.h"
#include "picture.h"
#include "type.h"

typedef struct ReadLeaf ReadLeaf;                               // counted

typedef struct { ReadSpan span; uint32_t color; float alpha; int32_t mark; } ReadMark;   // a highlight or a match, in the part's units; mark: whoever draws it knows which

// What a page is made of, told in the order it is drawn. `turned`: a quarter to the right about where the run starts. `dim`: 0 to 1, pictures on dark paper. Colours are
// 0xrrggbb, whatever stands above that.
typedef struct {
  void *context;
  void (*glyphs)(void *context, const void *font, const ReadGlyph *g, int32_t count, float x, float y, float stretch, bool turned, uint32_t color);
  void (*box)(void *context, ReadBox r, float radius, uint32_t color, float alpha);
  void (*picture)(void *context, const ReadPicture *p, ReadBox r, float dim);
  void (*page)(void *context, const ReadLeaf *leaf, ReadBox r, float dim);   // a PDF's own page: pdf.h draws any part of it
} ReadPainter;

typedef struct {
  void (*draw)(const ReadLeaf *l, const ReadPainter *to, const ReadPaper *paper, ReadBox seen, const ReadMark *marks, int32_t count);
  int32_t (*nearest)(const ReadLeaf *l, float x, float y);      // a place between units, for a selection
  int32_t (*under)(const ReadLeaf *l, float x, float y, bool *on);   // the unit there, and whether the point is on it; -1: none
  int32_t (*boxes)(const ReadLeaf *l, ReadSpan span, ReadBox *out, int32_t most);
  ReadBox (*caret)(const ReadLeaf *l, int32_t at);
  bool (*from_right)(const ReadLeaf *l, int32_t at);
  int32_t (*link)(const ReadLeaf *l, float x, float y);         // which of `links`, or -1
  float (*y_of)(const ReadLeaf *l, int32_t at);                 // on one as tall as its chapter: how far down, and what is there. A vertical one is as wide as it: how far from its right edge
  int32_t (*at_y)(const ReadLeaf *l, float y);
  void (*copied)(const ReadLeaf *l, ReadSpan span, AzaBuf *out);
  int32_t (*picture)(const ReadLeaf *l, float x, float y, const ReadPicture **out, ReadBox *box);   // the picture, sound or film there; -1
} ReadLeafWay;

struct ReadLeaf {
  const ReadLeafWay *way;
  float w, h;
  int32_t part, page;                                           // of a PDF both are its page
  ReadSpan span;                                                // what of its part is on it
  const uint16_t *units;         int32_t length;                // the whole part's
  const ReadLink *links;         int32_t link_count;
  bool vertical;
};

// Onto pixels, for tests, comparisons and thumbnails: BGRA, premultiplied.
bool read_leaf_pixels(const ReadLeaf *l, const ReadPaper *paper, const ReadMark *marks, int32_t count, float scale, uint8_t *pixels, int32_t w, int32_t h, size_t stride);
