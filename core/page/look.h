// How text is set: the reader's choices, which the book's own styles sit under.
#pragma once
#include "../read.h"

#define READ_FACES(F) \
  F(ORIGINAL, "original", "Original", NULL, 0) F(NEW_YORK, "newYork", "New York", NULL, 0) F(IOWAN, "iowan", "Iowan", "Iowan Old Style", 0) F(CHARTER, "charter", "Charter", "Charter", 0) \
  F(PALATINO, "palatino", "Palatino", "Palatino", 0) F(GEORGIA, "georgia", "Georgia", "Georgia", 0) F(ATHELAS, "athelas", "Athelas", "Athelas", 0) \
  F(BASKERVILLE, "baskerville", "Baskerville", "Baskerville", 0) F(HOEFLER, "hoefler", "Hoefler", "Hoefler Text", 0) F(COCHIN, "cochin", "Cochin", "Cochin", 0) \
  F(DIDOT, "didot", "Didot", "Didot", 0) F(BODONI, "bodoni", "Bodoni", "Bodoni 72", 0) F(TIMES, "times", "Times", "Times New Roman", 0) \
  F(SAN_FRANCISCO, "sanFrancisco", "San Francisco", NULL, 1) F(ROUNDED, "rounded", "SF Rounded", NULL, 1) F(AVENIR, "avenir", "Avenir Next", "Avenir Next", 1) \
  F(SERAVEK, "seravek", "Seravek", "Seravek", 1) F(OPTIMA, "optima", "Optima", "Optima", 1) F(GILL_SANS, "gillSans", "Gill Sans", "Gill Sans", 1) \
  F(FUTURA, "futura", "Futura", "Futura", 1) F(HELVETICA, "helvetica", "Helvetica Neue", "Helvetica Neue", 1)
#define READ_FACE(id, key, name, family, sans) FACE_##id,
typedef enum { READ_FACES(READ_FACE) FACE_COUNT } ReadFace;
#undef READ_FACE
const char *read_face_key(ReadFace f);                          // as settings keep it
const char *read_face_name(ReadFace f);
const char *read_face_family(ReadFace f);                       // installed; NULL for the system's own and the book's

typedef struct {
  ReadFace face;
  float size, leading;
  bool justify, hyphens;
  char language[16];
} ReadLook;                                                     // all that changes a measure; colours are only drawn. Compare with memcmp: zero it first

typedef struct { uint32_t page, ink, link; bool dark; } ReadPaper;   // 0xrrggbb

// Where text goes on a screen: a page is as wide as the window, in one column or two. A column is never wider than `measure` ems; what is over goes to the margins.
typedef struct {
  float width, height, column, gap;                             // whole points
  int32_t columns;
  bool vertical;                                                // lines run down, and follow each other to the left: `column` is still across the screen
} ReadGeometry;
#define READ_MEASURE 34.f
#define READ_EDGE 10.f                                          // above and below a column
ReadGeometry read_geometry(float w, float h, float margin, float size, bool paged, bool spread, float measure);   // measure 0: to the margins
static inline float read_column_high(const ReadGeometry *g) { return read_most(40, g->height - READ_EDGE * 2); }
static inline float read_column_x(const ReadGeometry *g, int32_t k) { return g->gap / 2 + (float)k * (g->column + g->gap); }
