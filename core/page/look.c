// The faces by name, and where text goes on a screen.
#include "look.h"

#include <math.h>

static const struct { const char *key, *name, *family; } FACES[FACE_COUNT] = {
#define READ_FACE(id, key, name, family, sans) {key, name, family},
  READ_FACES(READ_FACE)
#undef READ_FACE
};
static ReadFace known(ReadFace f) { return f >= 0 && f < FACE_COUNT ? f : FACE_ORIGINAL; }
const char *read_face_key(ReadFace f) { return FACES[known(f)].key; }
const char *read_face_name(ReadFace f) { return FACES[known(f)].name; }
const char *read_face_family(ReadFace f) { return FACES[known(f)].family; }

// In doubles, as the pages have always been measured: a place in a book must not move by a line because of a rounding.
ReadGeometry read_geometry(float w, float h, float margin, float size, bool paged, bool spread, float measure) {
  ReadGeometry g = {.width = floorf(w), .height = floorf(h), .columns = 1};
  double wide = (double)g.width, edge = round(fmin((double)margin, wide * .2)), most = measure > 0 ? round((double)size * (double)measure) : INFINITY;
  if (paged && spread && wide >= fmax(880, fmin(most, (double)size * (double)READ_MEASURE) * 1.6)) g.columns = 2;
  double column = fmin(floor((wide - g.columns * edge * 2) / g.columns), most);
  g.column = (float)column;
  g.gap = (float)floor(wide / g.columns - column);
  return g;
}
