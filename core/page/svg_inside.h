// What the files that draw SVG share: svg.c walks a drawing and paints it, svg_read.c reads its numbers, colours, paths and styles, svg_text.c sets
// its text, svg_filter.c blurs and mixes.
#pragma once
#include "picture_inside.h"

#include <CoreText/CoreText.h>
#include <math.h>

// Everything read from an element, by one number each: attributes; properties, which a style sheet can say too; those that are inherited; those that stand for several.
#define SVG_NAMES(N) \
  N(HREF, "href", 0) N(STYLE, "style", 0) N(VIEW_BOX, "viewBox", 0) N(ASPECT, "preserveAspectRatio", 0) N(X1, "x1", 0) N(Y1, "y1", 0) N(X2, "x2", 0) N(Y2, "y2", 0) \
  N(POINTS, "points", 0) N(PATH_LENGTH, "pathLength", 0) N(GRADIENT_UNITS, "gradientUnits", 0) N(GRADIENT_TRANSFORM, "gradientTransform", 0) N(SPREAD, "spreadMethod", 0) \
  N(FX, "fx", 0) N(FY, "fy", 0) N(FR, "fr", 0) N(OFFSET, "offset", 0) N(PATTERN_UNITS, "patternUnits", 0) N(PATTERN_CONTENT, "patternContentUnits", 0) \
  N(PATTERN_TRANSFORM, "patternTransform", 0) N(CLIP_UNITS, "clipPathUnits", 0) N(MASK_UNITS, "maskUnits", 0) N(MASK_CONTENT, "maskContentUnits", 0) \
  N(MARKER_UNITS, "markerUnits", 0) N(MARKER_WIDTH, "markerWidth", 0) N(MARKER_HEIGHT, "markerHeight", 0) N(REF_X, "refX", 0) N(REF_Y, "refY", 0) N(ORIENT, "orient", 0) \
  N(DX, "dx", 0) N(DY, "dy", 0) N(ROTATE, "rotate", 0) N(TEXT_LENGTH, "textLength", 0) N(LENGTH_ADJUST, "lengthAdjust", 0) N(START_OFFSET, "startOffset", 0) \
  N(FILTER_UNITS, "filterUnits", 0) N(PRIMITIVE_UNITS, "primitiveUnits", 0) N(DEVIATION, "stdDeviation", 0) N(IN, "in", 0) N(IN2, "in2", 0) N(RESULT, "result", 0) \
  N(OPERATOR, "operator", 0) N(K1, "k1", 0) N(K2, "k2", 0) N(K3, "k3", 0) N(K4, "k4", 0) N(MODE, "mode", 0) N(TYPE, "type", 0) N(VALUES, "values", 0) \
  N(TABLE, "tableValues", 0) N(SLOPE, "slope", 0) N(INTERCEPT, "intercept", 0) N(AMPLITUDE, "amplitude", 0) N(EXPONENT, "exponent", 0) \
  N(EXTENSIONS, "requiredExtensions", 0) N(LANGUAGE, "systemLanguage", 0) N(SPACE, "space", 0) N(MEDIA, "media", 0) N(REL, "rel", 0) N(D, "d", 1) N(X, "x", 1) N(Y, "y", 1) \
  N(CX, "cx", 1) N(CY, "cy", 1) N(R, "r", 1) N(RX, "rx", 1) N(RY, "ry", 1) N(WIDTH, "width", 1) N(HEIGHT, "height", 1) N(TRANSFORM, "transform", 1) \
  N(ORIGIN, "transform-origin", 1) N(OPACITY, "opacity", 1) N(DISPLAY, "display", 1) N(CLIP_PATH, "clip-path", 1) N(MASK, "mask", 1) N(FILTER, "filter", 1) \
  N(OVERFLOW, "overflow", 1) N(STOP_COLOR, "stop-color", 1) N(STOP_OPACITY, "stop-opacity", 1) N(FLOOD_COLOR, "flood-color", 1) N(FLOOD_OPACITY, "flood-opacity", 1) \
  N(BLEND, "mix-blend-mode", 1) N(ISOLATION, "isolation", 1) N(EFFECT, "vector-effect", 1) N(ALIGNMENT, "alignment-baseline", 1) N(SHIFT, "baseline-shift", 1) \
  N(MASK_TYPE, "mask-type", 1) N(DECORATION, "text-decoration", 1) N(DECORATION_LINE, "text-decoration-line", 1) N(COLOR, "color", 2) N(FILL, "fill", 2) \
  N(FILL_OPACITY, "fill-opacity", 2) N(FILL_RULE, "fill-rule", 2) N(STROKE, "stroke", 2) N(STROKE_WIDTH, "stroke-width", 2) N(STROKE_OPACITY, "stroke-opacity", 2) \
  N(CAP, "stroke-linecap", 2) N(JOIN, "stroke-linejoin", 2) N(MITER, "stroke-miterlimit", 2) N(DASHES, "stroke-dasharray", 2) N(DASH_OFFSET, "stroke-dashoffset", 2) \
  N(CLIP_RULE, "clip-rule", 2) N(FAMILY, "font-family", 2) N(SIZE, "font-size", 2) N(WEIGHT, "font-weight", 2) N(FONT_STYLE, "font-style", 2) N(VARIANT, "font-variant", 2) \
  N(LETTERS, "letter-spacing", 2) N(WORDS, "word-spacing", 2) N(ANCHOR, "text-anchor", 2) N(BASELINE, "dominant-baseline", 2) N(WRITING, "writing-mode", 2) \
  N(DIRECTION, "direction", 2) N(VISIBILITY, "visibility", 2) N(MARKER_START, "marker-start", 2) N(MARKER_MID, "marker-mid", 2) N(MARKER_END, "marker-end", 2) \
  N(ORDER, "paint-order", 2) N(IMAGE_RENDERING, "image-rendering", 2) N(WHITE_SPACE, "white-space", 2) N(FILTER_COLORS, "color-interpolation-filters", 2) \
  N(FONT, "font", 3) N(MARKER, "marker", 3)
#define SVG_NAME(id, text, kind) V_##id,
typedef enum { SVG_NAMES(SVG_NAME) V_COUNT } SvgName;
#undef SVG_NAME

#define SVG_TAGS(T) \
  T(NONE, "") T(SVG, "svg") T(G, "g") T(A, "a") T(SWITCH, "switch") T(USE, "use") T(SYMBOL, "symbol") T(PATH, "path") T(RECT, "rect") T(CIRCLE, "circle") \
  T(ELLIPSE, "ellipse") T(LINE, "line") T(POLYLINE, "polyline") T(POLYGON, "polygon") T(IMAGE, "image") T(TEXT, "text") T(TSPAN, "tspan") T(TEXT_PATH, "textpath") \
  T(LINEAR, "lineargradient") T(RADIAL, "radialgradient") T(STOP, "stop") T(PATTERN, "pattern") T(CLIP, "clippath") T(MASK, "mask") T(MARKER, "marker") T(FILTER, "filter") \
  T(STYLE, "style") T(LINK, "link") T(BLUR, "fegaussianblur") T(OFFSET, "feoffset") T(FLOOD, "feflood") T(MERGE, "femerge") T(MERGE_NODE, "femergenode") \
  T(SHADOW, "fedropshadow") T(MATRIX, "fecolormatrix") T(COMPOSITE, "fecomposite") T(BLEND, "feblend") T(TRANSFER, "fecomponenttransfer") T(RED, "fefuncr") \
  T(GREEN, "fefuncg") T(BLUE, "fefuncb") T(ALPHA, "fefunca") T(TITLE, "title") T(DESC, "desc")
#define SVG_TAG(id, text) S_##id,
typedef enum { SVG_TAGS(SVG_TAG) S_COUNT } SvgTag;
#undef SVG_TAG

typedef struct { AzaStr is[V_COUNT]; uint32_t rank[V_COUNT]; } Values;   // as it is written, with everything that was said of it weighed. rank 0: only the element itself says it
typedef struct { float r, g, b, a; } Color;

typedef struct Doc Doc;                                         // a file things are drawn from: the drawing's own, or one that its links name
typedef struct { Doc *doc; int32_t node; } Ref;                 // node -1: nothing

typedef struct {
  enum { PAINT_NONE, PAINT_COLOR, PAINT_SERVER, PAINT_FILL, PAINT_STROKE } kind;   // the last two: what the shape a marker stands on is painted with
  Color color;                                                  // SERVER: when that isn't there
  Ref server;
  bool current;                                                 // currentColor, which is asked for where it is used
} Paint;

typedef struct {                                                // what is inherited
  Color color;
  Paint fill, stroke;
  float fill_opacity, stroke_opacity;
  bool fill_even, clip_even;
  CGLineCap cap;
  CGLineJoin join;
  double width, miter, dash_offset;
  AzaStr dashes, family, markers[3];
  double size, letters, words;
  int32_t weight;
  bool italic, small_caps, vertical, rtl, hidden, keep_spaces, pixels, plain_filters;   // plain_filters: they mix in sRGB
  uint8_t anchor, baseline;                                     // 0 start, 1 middle, 2 end; a Baseline
  uint8_t order[3];                                             // 0 fill, 1 stroke, 2 markers
} Inherited;
typedef enum { BASE_AUTO, BASE_MIDDLE, BASE_CENTRAL, BASE_HANGING, BASE_TOP, BASE_BOTTOM, BASE_MATH } Baseline;

typedef struct {
  Inherited s;
  CGAffineTransform at;                                         // from here to the pixels of the whole picture, y down
  double wide, high;                                            // what a percentage is of
} State;

// Lines and curves. CORNER: a point the file names, where a marker can stand.
typedef struct { CGPoint a, b, c; uint8_t kind; bool corner; } Segment;   // kind: a CGPathElementType; the last point is where it ends
typedef struct { Segment *items; size_t count, room; } Path;

typedef struct {
  CGContextRef on;
  uint8_t *pixels;                                              // BGRA, premultiplied; NULL: it is the caller's
  int32_t x, y, w, h;                                           // where in the picture
  size_t stride;
} Layer;

typedef struct Svg {
  const ReadEpub *book;                                         // or NULL
  AzaArena arena;                                               // for as long as the drawing takes
  Doc *docs[8];
  int32_t doc_count;
  Doc *doc;                                                     // the one things are drawn from now
  Color ink;
  Layer *layer;                                                 // what is painted on now
  double unit;                                                  // pixels to one unit of the page
  int64_t left;                                                 // the work it may still be, or it ends there: about 10 ns each
  size_t held;                                                  // bytes of layers now
  int32_t depth;
  bool clipping;                                                // everything is painted opaque: only its shape counts
  const Paint *around_fill, *around_stroke;                     // of the shape a marker stands on
  Ref active[128];                                              // what is being drawn by its name now: none of it can be drawn inside itself
  int32_t active_count;
  Values *slots[128];
  int32_t *names;                                               // of this book's table: which SvgName, and which SvgTag
  struct SvgFont *fonts;
  CGColorSpaceRef srgb;
  State first;                                                  // what the outermost element inherits
  int32_t root;
  struct { AzaStr address, folder; int32_t w, h; CGImageRef image; double wide, high; } picture;   // the last one decoded: a drawing often repeats one
} Svg;

#define SVG_DEEP 128
#define SVG_WORK (1ll << 28)                                    // some 3 seconds
#define SVG_HELD ((size_t)1 << 28)

// svg_read.c
bool svg_number(AzaStr *s, double *out);                        // off the front, and the comma or space before it
AzaStr svg_word(AzaStr *s);                                     // up to the next space or comma outside brackets
typedef struct { double size, wide, high; } Measure;
typedef enum { ALONG_X, ALONG_Y, ALONG_BOTH } Along;
bool svg_length(AzaStr s, const Measure *m, Along along, double *out);   // in user units
double svg_length_or(AzaStr s, const Measure *m, Along along, double otherwise);
bool svg_color(AzaStr s, Color current, Color *out);
CGAffineTransform svg_transform(AzaStr s, const Measure *m, bool *good);
typedef struct { double x, y, w, h; bool is; } ViewBox;
ViewBox svg_view_box(AzaStr s);
CGAffineTransform svg_fit(ViewBox box, AzaStr aspect, double w, double h, bool *slice);   // to a viewport at 0, 0
bool svg_is(AzaStr s, const char *word);                        // whatever its case, and the room around it
void svg_path(Path *to, AzaStr d);                              // as far as it is right
void svg_points(Path *to, AzaStr points, bool close);
void svg_ellipse(Path *to, double cx, double cy, double rx, double ry);
void svg_add(Path *to, CGPathElementType kind, CGPoint a, CGPoint b, CGPoint c, bool corner);
CGMutablePathRef svg_cg_path(const Path *p);
CGPoint svg_end(const Segment *s);
CGPoint svg_on_curve(CGPoint from, CGPoint a, CGPoint b, CGPoint to, double part);

void svg_names(Svg *g, ReadNames *names);
SvgTag svg_tag(const Svg *g, const Doc *doc, int32_t node);
Doc *svg_doc(Svg *g, const ReadMarkup *m, AzaStr folder, AzaStr path);
void svg_docs_end(Svg *g);
const ReadMarkup *svg_markup(const Doc *doc);
AzaStr svg_folder(const Doc *doc);
Ref svg_find(Svg *g, AzaStr address);                           // `#id`, `url(#id)`, or in another file of the book
void svg_values(Svg *g, Doc *doc, int32_t node, Values *out);
void svg_style(Svg *g, const Values *v, const State *up, State *out);   // what it inherits and what it says
typedef struct { AzaStr family, address; int32_t weight; bool italic; AzaStr folder; } SvgFace;
int32_t svg_faces(const Doc *doc, const SvgFace **out);
bool svg_file(Svg *g, AzaStr address, AzaStr folder, AzaBuf *out);      // of the book, or a `data:` one
AzaStr svg_said(AzaStr style, const char *name);                // in a `style`
AzaStr svg_text(Svg *g, const ReadMarkup *m, int32_t node);             // all of the text in it as it is

// svg.c
typedef struct {
  CGRect box;                                                   // of its shapes alone, in the space of who asks
  CGRect seen;                                                  // of all that may be painted, in pixels of the picture
  bool all;                                                     // it may be anywhere
  CGAffineTransform back;                                       // from pixels to who asks
} Bounds;
void svg_bounds_add(Bounds *b, const State *s, CGRect box, double more);   // more: around it, a stroke's width
bool svg_spend(Svg *g, int64_t work);                           // false: there is none left
Values *svg_enter(Svg *g);                                      // one deeper; NULL: too deep
void svg_leave(Svg *g);
Measure svg_measure(const State *s);
void svg_paint_path(Svg *g, const State *s, CGPathRef path, const Path *segments, CGRect box, double times, bool even);   // times: its own length is so many of the file's

bool svg_origin(Svg *g, Ref ref, State *out);                   // what is inside it inherits
CGAffineTransform svg_to_box(CGRect box);                       // from 0 to 1
bool svg_of_box(AzaStr units, bool otherwise);
// Its x, y, width and height; from, size: what they are when they aren't said.
CGRect svg_region(const Values *v, bool boxed, CGRect box, const State *s, double from, double size);

// svg_text.c
void svg_text_draw(Svg *g, int32_t node, const State *s, Bounds *b);   // b: only measured, into that
void svg_text_end(Svg *g);

// svg_filter.c: the layer changed in place. False: something in it isn't known here, and the drawing is shown without it.
typedef struct { CGRect region; double pad; } FilterRoom;
bool svg_filter_room(Svg *g, AzaStr filter, const State *s, CGRect box, FilterRoom *out);   // region: of the picture's pixels, whole ones; pad: how much more around it can come in
void svg_filter_draw(Svg *g, AzaStr filter, const State *s, CGRect box, CGRect region, Layer *layer);
