// A drawing, walked from its outermost element in and painted as it goes. What needs its parts put together first (see-through groups, masks, filters) is painted
// on a layer of its own, only as large as it is seen. Nothing in a file can make it go on without end: every step is paid for out of one budget, and it
// goes only so deep.
#include "svg_inside.h"

static void draw(Svg *g, int32_t node, const State *up);
static void measure(Svg *g, int32_t node, const State *up, Bounds *b);
static void children(Svg *g, int32_t node, const State *s, Bounds *b);

bool svg_spend(Svg *g, int64_t work) { return (g->left -= work) > 0; }

Values *svg_enter(Svg *g) {
  if (g->depth >= SVG_DEEP || !svg_spend(g, 128)) return NULL;
  if (!g->slots[g->depth]) g->slots[g->depth] = AZA_PUT(&g->arena, Values);
  return g->slots[g->depth++];
}
void svg_leave(Svg *g) { g->depth--; }

Measure svg_measure(const State *s) { return (Measure){s->s.size, s->wide, s->high}; }

static bool sound(CGAffineTransform t) {   // it leads somewhere, and back
  double area = t.a * t.d - t.b * t.c;
  return isfinite(t.a) && isfinite(t.b) && isfinite(t.c) && isfinite(t.d) && isfinite(t.tx) && isfinite(t.ty) && isfinite(area) && fabs(area) > 1e-12;
}
static bool empty(CGRect r) { return !(r.size.width > 0 && r.size.height > 0); }

// ---- layers

static void set_up(Svg *g, Layer *l) {
  CGContextTranslateCTM(l->on, 0, l->h);
  CGContextScaleCTM(l->on, 1, -1);
  CGContextTranslateCTM(l->on, -l->x, -l->y);
  CGContextSetFillColorSpace(l->on, g->srgb);
  CGContextSetStrokeColorSpace(l->on, g->srgb);
  CGContextSetShouldSmoothFonts(l->on, false);
  CGContextSetShouldSubpixelPositionFonts(l->on, true);
  CGContextSetShouldSubpixelQuantizeFonts(l->on, false);
}

static CGRect clipped_to(const Svg *g) { return CGContextGetClipBoundingBox(g->layer->on); }

static bool layer_new(Svg *g, CGRect r, Layer *out) {
  if (empty(r) || CGRectIsInfinite(r)) return false;
  r = CGRectIntegral(r);
  if (!(r.size.width <= PICTURE_SIDE && r.size.height <= PICTURE_SIDE) || !(fabs(r.origin.x) < 1e6 && fabs(r.origin.y) < 1e6)) return false;
  *out = (Layer){.x = (int32_t)r.origin.x, .y = (int32_t)r.origin.y, .w = (int32_t)r.size.width, .h = (int32_t)r.size.height};
  out->stride = ((size_t)out->w * 4 + 63) & ~(size_t)63;
  size_t bytes = out->stride * (size_t)out->h;
  if (g->held + bytes > SVG_HELD || !svg_spend(g, (int64_t)bytes / 64)) return false;
  g->held += bytes;
  out->pixels = aza_alloc(bytes);
  out->on = picture_context(out->pixels, out->w, out->h, out->stride);
  set_up(g, out);
  return true;
}
static void layer_end(Svg *g, Layer *l) {
  CGContextRelease(l->on);
  free(l->pixels);
  g->held -= l->stride * (size_t)l->h;
}
static void layer_onto(Svg *g, Layer *l, float alpha, CGBlendMode mode) {
  CGContextRef on = g->layer->on;
  CGImageRef image = CGBitmapContextCreateImage(l->on);
  CGContextSaveGState(on);
  CGContextTranslateCTM(on, l->x, l->y + l->h);
  CGContextScaleCTM(on, 1, -1);
  CGContextSetInterpolationQuality(on, kCGInterpolationNone);
  CGContextSetAlpha(on, alpha);
  CGContextSetBlendMode(on, mode);
  CGContextDrawImage(on, CGRectMake(0, 0, l->w, l->h), image);
  CGContextRestoreGState(on);
  CGImageRelease(image);
  svg_spend(g, (int64_t)l->w * l->h / 32);
}

// `l` stays where `by` is; bright: by how light it is too, not only how solid.
static void keep_where(Layer *l, const Layer *by, bool bright) {
  for (int32_t y = 0; y < l->h; y++) {
    uint8_t *to = l->pixels + (size_t)y * l->stride;
    int32_t from = y + l->y - by->y;
    for (int32_t x = 0; x < l->w; x++, to += 4) {
      int32_t at = x + l->x - by->x;
      uint32_t k = 0;
      if (from >= 0 && from < by->h && at >= 0 && at < by->w) {
        const uint8_t *p = by->pixels + (size_t)from * by->stride + (size_t)at * 4;
        k = bright ? (p[0] * 4732u + p[1] * 46871u + p[2] * 13933u + 32768) >> 16 : p[3];
      }
      if (k == 255) continue;
      for (int32_t c = 0; c < 4; c++) to[c] = (uint8_t)((to[c] * k * 257 + 32768) >> 16);
    }
  }
}

// ---- what is inside a name: patterns, masks, markers and clips inherit from where they stand, not from who uses them

bool svg_origin(Svg *g, Ref ref, State *out) {
  int32_t chain[SVG_DEEP], count = 0;
  const ReadMarkup *m = svg_markup(ref.doc);
  for (int32_t n = ref.node; n >= 0; n = m->nodes[n].parent) {
    if (count == SVG_DEEP) return false;
    chain[count++] = n;
    if (ref.doc == g->docs[0] && n == g->root) break;
  }
  Values *v = svg_enter(g);
  if (!v) return false;
  Doc *doc = g->doc;
  g->doc = ref.doc;
  State s = g->first;
  while (count--) {
    svg_values(g, ref.doc, chain[count], v);
    svg_style(g, v, &s, &s);
  }
  g->doc = doc;
  svg_leave(g);
  *out = s;
  return true;
}

// Nothing is drawn inside itself.
static bool begin(Svg *g, Ref ref) {
  if (g->active_count == 128) return false;
  for (int32_t i = 0; i < g->active_count; i++) if (g->active[i].doc == ref.doc && g->active[i].node == ref.node) return false;
  g->active[g->active_count++] = ref;
  return true;
}
static void end(Svg *g) { g->active_count--; }

CGAffineTransform svg_to_box(CGRect box) { return CGAffineTransformMake(box.size.width, 0, 0, box.size.height, box.origin.x, box.origin.y); }
bool svg_of_box(AzaStr units, bool otherwise) { return units.length ? svg_is(units, "objectBoundingBox") : otherwise; }

CGRect svg_region(const Values *v, bool boxed, CGRect box, const State *s, double from, double size) {   // from, size: what it is when it isn't said
  Measure m = boxed ? (Measure){s->s.size, 1, 1} : svg_measure(s);
  double wide = boxed ? 1 : m.wide, high = boxed ? 1 : m.high;
  CGRect r = {{svg_length_or(v->is[V_X], &m, ALONG_X, from * wide), svg_length_or(v->is[V_Y], &m, ALONG_Y, from * high)},
              {svg_length_or(v->is[V_WIDTH], &m, ALONG_X, size * wide), svg_length_or(v->is[V_HEIGHT], &m, ALONG_Y, size * high)}};
  if (empty(r)) return CGRectZero;
  return boxed ? CGRectApplyAffineTransform(r, svg_to_box(box)) : r;
}

// ---- paint from a gradient or a pattern, wherever the clip lets it

typedef struct { AzaStr is[V_COUNT]; Ref inside; SvgTag tag; } Server;   // with what it takes from those it refers to; inside: which of them has the stops, or the tile

static bool server(Svg *g, Ref ref, Server *out) {
  Values *v = svg_enter(g);
  if (!v) return false;
  Doc *doc = g->doc;
  *out = (Server){.inside = {ref.doc, -1}, .tag = svg_tag(g, ref.doc, ref.node)};
  for (int32_t i = 0; i < 16 && ref.node >= 0; i++) {
    SvgTag tag = svg_tag(g, ref.doc, ref.node);
    if (tag != S_LINEAR && tag != S_RADIAL && tag != S_PATTERN) break;
    svg_values(g, ref.doc, ref.node, v);
    for (int32_t k = 0; k < V_COUNT; k++) if (!out->is[k].length) out->is[k] = v->is[k];
    const ReadMarkup *m = svg_markup(ref.doc);
    for (int32_t n = m->nodes[ref.node].first; out->inside.node < 0 && n >= 0; n = m->nodes[n].next) {
      SvgTag child = svg_tag(g, ref.doc, n);
      if (tag == S_PATTERN ? m->nodes[n].name && child != S_TITLE && child != S_DESC : child == S_STOP) out->inside = ref;
    }
    g->doc = ref.doc;
    ref = v->is[V_HREF].length ? svg_find(g, v->is[V_HREF]) : (Ref){ref.doc, -1};
  }
  g->doc = doc;
  svg_leave(g);
  return true;
}

typedef struct { CGFloat *colors, *places; size_t count; bool one; } Stops;
static Stops stops(Svg *g, Ref inside, float opacity) {
  Stops out = {0};
  State at;
  if (inside.node < 0 || !svg_origin(g, inside, &at)) return out;
  Values *v = svg_enter(g);
  if (!v) return out;
  const ReadMarkup *m = svg_markup(inside.doc);
  size_t most = 0;
  for (int32_t n = m->nodes[inside.node].first; n >= 0; n = m->nodes[n].next) most += svg_tag(g, inside.doc, n) == S_STOP;
  out.colors = AZA_PUTS(&g->arena, CGFloat, most * 4 + 8);
  out.places = AZA_PUTS(&g->arena, CGFloat, most + 2);
  double before = 0;
  for (int32_t n = m->nodes[inside.node].first; n >= 0 && svg_spend(g, 64); n = m->nodes[n].next) {
    if (svg_tag(g, inside.doc, n) != S_STOP) continue;
    State s;
    svg_values(g, inside.doc, n, v);
    svg_style(g, v, &at, &s);
    Color c = {0, 0, 0, 1};
    svg_color(v->is[V_STOP_COLOR], s.s.color, &c);
    Measure one = {1, 1, 1};
    double solid = svg_length_or(v->is[V_STOP_OPACITY], &one, ALONG_X, 1), place = svg_length_or(v->is[V_OFFSET], &one, ALONG_X, 0);
    before = fmax(before, fmin(1, fmax(0, place)));
    CGFloat *to = out.colors + out.count * 4;
    to[0] = c.r, to[1] = c.g, to[2] = c.b, to[3] = c.a * opacity * fmin(1, fmax(0, solid));
    out.one = most == 1;
    if (!out.count && before > 0) memcpy(to + 4, to, 4 * sizeof *to), out.count++;   // from its very start to its very end, so that it can be repeated
    out.places[out.count++] = before;
  }
  if (out.count && before < 1) {
    memcpy(out.colors + out.count * 4, out.colors + out.count * 4 - 4, 4 * sizeof *out.colors);
    out.places[out.count++] = 1;
  }
  svg_leave(g);
  return out;
}

static void fill_all(Svg *g, const CGFloat *color) {
  CGContextSetFillColor(g->layer->on, color);
  CGContextFillRect(g->layer->on, clipped_to(g));
}

static void paint_gradient(Svg *g, const Server *v, const State *s, CGRect box, float opacity) {
  CGContextRef on = g->layer->on;
  Stops all = stops(g, v->inside, opacity);
  if (!all.count) return;
  const CGFloat *last = all.colors + (all.count - 1) * 4;
  if (all.one) return fill_all(g, last);
  bool boxed = svg_of_box(v->is[V_GRADIENT_UNITS], true), good;
  if (boxed && empty(box)) return;
  Measure m = boxed ? (Measure){s->s.size, 1, 1} : svg_measure(s);
  CGAffineTransform t = svg_transform(v->is[V_GRADIENT_TRANSFORM], &m, &good);
  if (boxed) t = CGAffineTransformConcat(t, svg_to_box(box));
  t = CGAffineTransformConcat(t, s->at);
  if (!sound(t)) return;
  CGPoint a, b;
  double ra = 0, rb = 0;
  if (v->tag == S_LINEAR) {
    a = (CGPoint){svg_length_or(v->is[V_X1], &m, ALONG_X, 0), svg_length_or(v->is[V_Y1], &m, ALONG_Y, 0)};
    b = (CGPoint){svg_length_or(v->is[V_X2], &m, ALONG_X, m.wide), svg_length_or(v->is[V_Y2], &m, ALONG_Y, 0)};
    if (a.x == b.x && a.y == b.y) return fill_all(g, last);
  } else {
    b = (CGPoint){svg_length_or(v->is[V_CX], &m, ALONG_X, m.wide / 2), svg_length_or(v->is[V_CY], &m, ALONG_Y, m.high / 2)};
    rb = svg_length_or(v->is[V_R], &m, ALONG_BOTH, sqrt((m.wide * m.wide + m.high * m.high) / 2) / 2);
    a = (CGPoint){svg_length_or(v->is[V_FX], &m, ALONG_X, b.x), svg_length_or(v->is[V_FY], &m, ALONG_Y, b.y)};
    ra = fmin(fmax(0, svg_length_or(v->is[V_FR], &m, ALONG_BOTH, 0)), rb);
    if (!(rb > 0)) return fill_all(g, last);
    double away = hypot(a.x - b.x, a.y - b.y), most = (rb - ra) * .99;   // the light's middle stays inside
    if (away > most) a = (CGPoint){b.x + (a.x - b.x) * most / away, b.y + (a.y - b.y) * most / away};
  }
  CGContextSaveGState(on);
  CGContextConcatCTM(on, t);
  bool mirror = svg_is(v->is[V_SPREAD], "reflect");
  if (mirror || svg_is(v->is[V_SPREAD], "repeat")) {   // as many times as it is seen
    CGRect r = CGContextGetClipBoundingBox(on);
    double from = 0, to = 1;
    for (int32_t i = 0; i < 4; i++) {
      CGPoint p = {r.origin.x + (i & 1 ? r.size.width : 0), r.origin.y + (i & 2 ? r.size.height : 0)};
      if (v->tag == S_LINEAR) {
        double dx = b.x - a.x, dy = b.y - a.y, k = ((p.x - a.x) * dx + (p.y - a.y) * dy) / (dx * dx + dy * dy);
        from = fmin(from, k), to = fmax(to, k);
      } else to = fmax(to, hypot(p.x - a.x, p.y - a.y) / fmax(1e-9, rb - ra - hypot(a.x - b.x, a.y - b.y)));
    }
    size_t most = 65536 / all.count;
    from = floor(fmax(from, -(double)(most / 2))), to = ceil(fmin(to, from + (double)most));
    size_t times = (size_t)(to - from), count = 0;
    if (!svg_spend(g, (int64_t)(times * all.count) * 8)) times = 0;
    CGFloat *colors = AZA_PUTS(&g->arena, CGFloat, times * all.count * 4 + 1), *places = AZA_PUTS(&g->arena, CGFloat, times * all.count + 1);
    for (size_t k = 0; k < times; k++) {
      bool back = mirror && ((int64_t)from + (int64_t)k) % 2 != 0;
      for (size_t i = 0; i < all.count; i++, count++) {
        size_t of = back ? all.count - 1 - i : i;
        memcpy(colors + count * 4, all.colors + of * 4, 4 * sizeof(CGFloat));
        places[count] = ((double)k + (back ? 1 - all.places[of] : all.places[of])) / (double)times;
      }
    }
    all = (Stops){colors, places, count, false};
    CGPoint p = a, q = b;
    double rp = ra, rq = rb;
    a = (CGPoint){p.x + (q.x - p.x) * from, p.y + (q.y - p.y) * from};
    b = (CGPoint){p.x + (q.x - p.x) * to, p.y + (q.y - p.y) * to};
    ra = rp + (rq - rp) * from, rb = rp + (rq - rp) * to;
  }
  CGGradientRef gradient = all.count ? CGGradientCreateWithColorComponents(g->srgb, all.colors, all.places, all.count) : NULL;
  CGGradientDrawingOptions on_and_on = kCGGradientDrawsBeforeStartLocation | kCGGradientDrawsAfterEndLocation;
  if (gradient && v->tag == S_LINEAR) CGContextDrawLinearGradient(on, gradient, a, b, on_and_on);
  else if (gradient) CGContextDrawRadialGradient(on, gradient, a, ra, b, rb, on_and_on);
  CGGradientRelease(gradient);
  CGContextRestoreGState(on);
}

typedef uint8_t Four __attribute__((ext_vector_type(4)));
typedef float FloatFour __attribute__((ext_vector_type(4)));
static FloatFour pixel(const Layer *l, int32_t x, int32_t y) {
  Four p;
  memcpy(&p, l->pixels + (size_t)y * l->stride + (size_t)x * 4, 4);
  return __builtin_convertvector(p, FloatFour);
}
// Every pixel of `to` looks up where in the tile it is, so that no seam can be seen however the tiles lie.
static void repeat(Layer *to, const Layer *tile, CGAffineTransform back) {
  for (int32_t y = 0; y < to->h; y++) {
    for (int32_t x = 0; x < to->w; x++) {
      CGPoint p = CGPointApplyAffineTransform((CGPoint){x + to->x + .5, y + to->y + .5}, back);
      double u = (p.x - floor(p.x)) * tile->w - .5, v = (p.y - floor(p.y)) * tile->h - .5;
      double fu = floor(u + 1e-6), fv = floor(v + 1e-6);
      float a = (float)fmax(0, u - fu), b = (float)fmax(0, v - fv);
      int32_t x0 = ((int32_t)fu + tile->w) % tile->w, y0 = ((int32_t)fv + tile->h) % tile->h, x1 = (x0 + 1) % tile->w, y1 = (y0 + 1) % tile->h;
      FloatFour c = (pixel(tile, x0, y0) * (1 - a) + pixel(tile, x1, y0) * a) * (1 - b) + (pixel(tile, x0, y1) * (1 - a) + pixel(tile, x1, y1) * a) * b + .5f;
      Four done = __builtin_convertvector(c, Four);
      memcpy(to->pixels + (size_t)y * to->stride + (size_t)x * 4, &done, 4);
    }
  }
}

static void paint_pattern(Svg *g, Ref ref, const Server *v, const State *s, CGRect box, float opacity) {
  bool boxed = svg_of_box(v->is[V_PATTERN_UNITS], true), good;
  if (v->inside.node < 0 || (boxed && empty(box))) return;
  Measure m = boxed ? (Measure){s->s.size, 1, 1} : svg_measure(s);
  CGRect cell = {{svg_length_or(v->is[V_X], &m, ALONG_X, 0), svg_length_or(v->is[V_Y], &m, ALONG_Y, 0)},
                 {svg_length_or(v->is[V_WIDTH], &m, ALONG_X, 0), svg_length_or(v->is[V_HEIGHT], &m, ALONG_Y, 0)}};
  if (empty(cell)) return;
  if (boxed) cell = CGRectApplyAffineTransform(cell, svg_to_box(box));
  CGAffineTransform t = svg_transform(v->is[V_PATTERN_TRANSFORM], &m, &good);
  t = CGAffineTransformConcat(t, s->at);
  State in;
  if (!sound(t) || !svg_origin(g, v->inside, &in)) return;
  in.wide = s->wide, in.high = s->high;
  CGAffineTransform inside;   // what is in a tile counts from its corner, as every browser has it
  ViewBox view = svg_view_box(v->is[V_VIEW_BOX]);
  if (view.is && view.w > 0 && view.h > 0) {
    bool slice;
    inside = svg_fit(view, v->is[V_ASPECT], cell.size.width, cell.size.height, &slice);
    in.wide = view.w, in.high = view.h;
  } else if (svg_of_box(v->is[V_PATTERN_CONTENT], false)) {
    if (empty(box)) return;
    inside = CGAffineTransformMakeScale(box.size.width, box.size.height);
  } else inside = CGAffineTransformIdentity;
  CGRect seen = CGRectApplyAffineTransform(clipped_to(g), CGAffineTransformInvert(t));
  double x0 = floor((seen.origin.x - cell.origin.x) / cell.size.width), x1 = ceil((CGRectGetMaxX(seen) - cell.origin.x) / cell.size.width);
  double y0 = floor((seen.origin.y - cell.origin.y) / cell.size.height), y1 = ceil((CGRectGetMaxY(seen) - cell.origin.y) / cell.size.height);
  if (empty(seen) || !begin(g, ref)) return;
  Doc *doc = g->doc;
  Layer *under = g->layer, tile;
  if (x1 - x0 <= 1 && y1 - y0 <= 1) {   // one is all there is: painted where it is
    Layer all;
    bool apart = opacity < 1;
    if (!apart || layer_new(g, clipped_to(g), &all)) {
      if (apart) g->layer = &all;
      CGContextSaveGState(g->layer->on);
      CGAffineTransform at = CGAffineTransformConcat(CGAffineTransformMakeTranslation(cell.origin.x + x0 * cell.size.width, cell.origin.y + y0 * cell.size.height), t);
      CGPathRef edge = CGPathCreateWithRect(CGRectMake(0, 0, cell.size.width, cell.size.height), &at);
      CGContextAddPath(g->layer->on, edge);
      CGContextClip(g->layer->on);
      CGPathRelease(edge);
      in.at = CGAffineTransformConcat(inside, at);
      g->doc = v->inside.doc;
      children(g, v->inside.node, &in, NULL);
      g->doc = doc;
      CGContextRestoreGState(g->layer->on);
      g->layer = under;
      if (apart) layer_onto(g, &all, opacity, kCGBlendModeNormal), layer_end(g, &all);
    }
  } else {
    double wide = fmin(4096, fmax(1, ceil(cell.size.width * hypot(t.a, t.b) - 1e-3))), high = fmin(4096, fmax(1, ceil(cell.size.height * hypot(t.c, t.d) - 1e-3)));
    if (layer_new(g, CGRectMake(0, 0, wide, high), &tile)) {
      g->layer = &tile;
      in.at = CGAffineTransformConcat(inside, CGAffineTransformMakeScale(wide / cell.size.width, high / cell.size.height));
      g->doc = v->inside.doc;
      children(g, v->inside.node, &in, NULL);
      g->doc = doc;
      g->layer = under;
      Layer all;
      CGRect r = clipped_to(g);
      if (svg_spend(g, (int64_t)fmin(1e15, r.size.width * r.size.height)) && layer_new(g, r, &all)) {
        CGAffineTransform back = CGAffineTransformInvert(CGAffineTransformConcat(CGAffineTransformMake(cell.size.width, 0, 0, cell.size.height, cell.origin.x, cell.origin.y), t));
        repeat(&all, &tile, back);
        layer_onto(g, &all, opacity, kCGBlendModeNormal);
        layer_end(g, &all);
      }
      layer_end(g, &tile);
    }
  }
  end(g);
}

static void paint_server(Svg *g, Ref ref, const State *s, CGRect box, float opacity) {
  Server v;
  if (!server(g, ref, &v)) return;
  if (v.tag == S_PATTERN) paint_pattern(g, ref, &v, s, box, opacity);
  else if (v.tag == S_LINEAR || v.tag == S_RADIAL) paint_gradient(g, &v, s, box, opacity);
}

// ---- shapes

static const Paint *real(const Svg *g, const Paint *p) {
  static const Paint none = {PAINT_NONE};
  if (p->kind == PAINT_FILL) p = g->around_fill;
  else if (p->kind == PAINT_STROKE) p = g->around_stroke;
  return p && p->kind != PAINT_FILL && p->kind != PAINT_STROKE ? p : &none;
}
static bool set_color(CGContextRef on, const Paint *p, const State *s, float opacity, bool stroke) {
  Color c = p->current ? s->s.color : p->color;
  CGFloat parts[4] = {c.r, c.g, c.b, c.a * opacity};
  if (stroke) CGContextSetStrokeColor(on, parts);
  else CGContextSetFillColor(on, parts);
  return parts[3] > 0;
}
static bool is_server(Svg *g, const Paint *p) {
  if (p->kind != PAINT_SERVER) return false;
  SvgTag tag = svg_tag(g, p->server.doc, p->server.node);
  return tag == S_LINEAR || tag == S_RADIAL || tag == S_PATTERN;
}

static double rough_length(const Path *p) {
  double all = 0;
  CGPoint at = {0};
  for (size_t i = 0; i < p->count; i++) {
    const Segment *s = &p->items[i];
    if (s->kind == kCGPathElementAddCurveToPoint) all += hypot(s->a.x - at.x, s->a.y - at.y) + hypot(s->b.x - s->a.x, s->b.y - s->a.y) + hypot(s->c.x - s->b.x, s->c.y - s->b.y);
    else if (s->kind != kCGPathElementMoveToPoint) all += hypot(s->a.x - at.x, s->a.y - at.y);
    at = svg_end(s);
  }
  return all;
}

static size_t dashes(const State *s, const Path *segments, CGRect box, double times, CGFloat out[64]) {
  AzaStr rest = s->s.dashes;
  Measure m = svg_measure(s);
  size_t count = 0;
  double all = 0;
  if (!rest.length || svg_is(rest, "none")) return 0;
  while (count < 32) {
    AzaStr word = svg_word(&rest);
    double n;
    if (!word.length) break;
    if (!svg_length(word, &m, ALONG_BOTH, &n) || n < 0) return 0;
    out[count++] = n * times;
    all += n * times;
  }
  double length = segments ? rough_length(segments) : 256 * (box.size.width + box.size.height);
  if (!(all > 0) || !(length / all * (double)count < 65536)) return 0;
  if (count % 2) memcpy(out + count, out, count * sizeof *out), count *= 2;
  return count;
}

static CGRect on_screen(CGRect box, const State *s) { return CGRectApplyAffineTransform(box, s->at); }

static void work_of(Svg *g, CGPathRef path, const Path *segments, const State *s) {
  CGRect r = CGRectIntersection(on_screen(CGPathGetBoundingBox(path), s), clipped_to(g));
  double area = CGRectIsNull(r) ? 0 : r.size.width * r.size.height;
  svg_spend(g, 64 + (int64_t)(segments ? segments->count * 8 : 256) + (int64_t)fmin(1e12, area / 16));
}

static void fill(Svg *g, const State *s, CGPathRef path, CGRect box, bool even) {
  CGContextRef on = g->layer->on;
  const Paint *p = real(g, &s->s.fill);
  if (p->kind == PAINT_NONE || !(s->s.fill_opacity > 0)) return;
  CGContextSaveGState(on);
  CGContextConcatCTM(on, s->at);
  CGContextAddPath(on, path);
  if (is_server(g, p)) {
    CGContextRestoreGState(on);
    CGContextSaveGState(on);
    CGPathRef placed = CGPathCreateCopyByTransformingPath(path, &s->at);
    CGContextAddPath(on, placed);
    if (even) CGContextEOClip(on);
    else CGContextClip(on);
    CGPathRelease(placed);
    if (!empty(clipped_to(g))) paint_server(g, p->server, s, box, s->s.fill_opacity);
  } else if (set_color(on, p, s, s->s.fill_opacity, false)) {
    if (even) CGContextEOFillPath(on);
    else CGContextFillPath(on);
  }
  CGContextRestoreGState(on);
}

static void stroke(Svg *g, const State *s, CGPathRef path, const Path *segments, CGRect box, double times, bool fixed) {
  CGContextRef on = g->layer->on;
  const Paint *p = real(g, &s->s.stroke);
  double width = s->s.width;
  if (p->kind == PAINT_NONE || !(width > 0) || !(s->s.stroke_opacity > 0)) return;
  CGFloat dash[64];
  size_t count = dashes(s, segments, box, times, dash);
  double phase = s->s.dash_offset * times;
  CGAffineTransform at = s->at;
  CGPathRef own = NULL;
  if (fixed) {   // as wide as it says whatever became of the shape
    path = own = CGPathCreateCopyByTransformingPath(path, &s->at);
    at = CGAffineTransformIdentity;
    width *= g->unit, phase *= g->unit;
    for (size_t i = 0; i < count; i++) dash[i] *= g->unit;
  }
  CGContextSaveGState(on);
  if (is_server(g, p)) {
    CGPathRef broken = count ? CGPathCreateCopyByDashingPath(path, NULL, phase, dash, count) : NULL;
    CGPathRef outline = CGPathCreateCopyByStrokingPath(broken ? broken : path, NULL, width, s->s.cap, s->s.join, s->s.miter);
    CGPathRef placed = outline ? CGPathCreateCopyByTransformingPath(outline, &at) : NULL;
    if (placed) {
      CGContextAddPath(on, placed);
      CGContextClip(on);
      if (!empty(clipped_to(g))) paint_server(g, p->server, s, box, s->s.stroke_opacity);
    }
    CGPathRelease(placed);
    CGPathRelease(outline);
    CGPathRelease(broken);
  } else if (set_color(on, p, s, s->s.stroke_opacity, true)) {
    CGContextConcatCTM(on, at);
    CGContextAddPath(on, path);
    CGContextSetLineWidth(on, width);
    CGContextSetLineCap(on, s->s.cap);
    CGContextSetLineJoin(on, s->s.join);
    CGContextSetMiterLimit(on, s->s.miter);
    if (count) CGContextSetLineDash(on, phase, dash, count);
    CGContextStrokePath(on);
  }
  CGContextRestoreGState(on);
  CGPathRelease(own);
}

// ---- markers

static CGPoint direction(CGPoint from, CGPoint to) {
  double x = to.x - from.x, y = to.y - from.y, far = hypot(x, y);
  return far > 1e-9 ? (CGPoint){x / far, y / far} : CGPointZero;
}
static bool nowhere(CGPoint p) { return p.x == 0 && p.y == 0; }
static void directions(CGPoint from, const Segment *s, CGPoint *first, CGPoint *last) {
  if (s->kind != kCGPathElementAddCurveToPoint) {
    *first = *last = direction(from, s->a);
    return;
  }
  *first = direction(from, s->a);
  if (nowhere(*first)) *first = direction(from, s->b);
  if (nowhere(*first)) *first = direction(from, s->c);
  *last = direction(s->b, s->c);
  if (nowhere(*last)) *last = direction(s->a, s->c);
  if (nowhere(*last)) *last = direction(from, s->c);
}

static double place_in(AzaStr s, const Measure *m, Along along, double size) {   // refX, which has words too
  if (svg_is(s, "left") || svg_is(s, "top")) return 0;
  if (svg_is(s, "center")) return size / 2;
  if (svg_is(s, "right") || svg_is(s, "bottom")) return size;
  return svg_length_or(s, m, along, 0);
}

static void marker(Svg *g, Ref ref, const State *s, CGPoint at, double angle, bool start) {
  if (ref.node < 0 || svg_tag(g, ref.doc, ref.node) != S_MARKER || !begin(g, ref)) return;
  State in;
  Values *v = NULL;
  if (svg_origin(g, ref, &in) && (v = svg_enter(g))) {
    svg_values(g, ref.doc, ref.node, v);
    Measure m = svg_measure(s);
    double wide = svg_length_or(v->is[V_MARKER_WIDTH], &m, ALONG_X, 3), high = svg_length_or(v->is[V_MARKER_HEIGHT], &m, ALONG_Y, 3);
    AzaStr orient = v->is[V_ORIENT];
    double turned;
    if (svg_is(orient, "auto-start-reverse")) turned = angle + (start ? M_PI : 0);
    else if (svg_is(orient, "auto")) turned = angle;
    else turned = svg_number(&orient, &turned) ? turned * M_PI / 180 : 0;
    double times = svg_is(v->is[V_MARKER_UNITS], "userSpaceOnUse") ? 1 : s->s.width;
    ViewBox view = svg_view_box(v->is[V_VIEW_BOX]);
    bool slice, boxed = view.is && view.w > 0 && view.h > 0;
    CGAffineTransform fit = boxed ? svg_fit(view, v->is[V_ASPECT], wide, high, &slice) : CGAffineTransformIdentity;
    Measure own = {in.s.size, boxed ? view.w : wide, boxed ? view.h : high};
    CGPoint by = CGPointApplyAffineTransform((CGPoint){place_in(v->is[V_REF_X], &own, ALONG_X, own.wide), place_in(v->is[V_REF_Y], &own, ALONG_Y, own.high)}, fit);
    CGAffineTransform t = CGAffineTransformMakeTranslation(-by.x, -by.y);
    t = CGAffineTransformConcat(t, CGAffineTransformMakeScale(times, times));
    t = CGAffineTransformConcat(t, CGAffineTransformMakeRotation(turned));
    t = CGAffineTransformConcat(CGAffineTransformConcat(t, CGAffineTransformMakeTranslation(at.x, at.y)), s->at);
    if (wide > 0 && high > 0 && times > 0 && sound(t) && !(view.is && !boxed)) {
      const Paint *fill_before = g->around_fill, *stroke_before = g->around_stroke;
      Paint of_fill = *real(g, &s->s.fill), of_stroke = *real(g, &s->s.stroke);
      if (of_fill.current) of_fill.color = s->s.color, of_fill.current = false;
      if (of_stroke.current) of_stroke.color = s->s.color, of_stroke.current = false;
      Doc *doc = g->doc;
      CGContextRef on = g->layer->on;
      CGContextSaveGState(on);
      if (!svg_is(v->is[V_OVERFLOW], "visible") && !svg_is(v->is[V_OVERFLOW], "auto")) {
        CGPathRef edge = CGPathCreateWithRect(CGRectMake(0, 0, wide, high), &t);
        CGContextAddPath(on, edge);
        CGContextClip(on);
        CGPathRelease(edge);
      }
      in.at = CGAffineTransformConcat(fit, t);
      in.wide = own.wide, in.high = own.high;
      g->around_fill = &of_fill, g->around_stroke = &of_stroke;
      g->doc = ref.doc;
      if (!empty(clipped_to(g))) children(g, ref.node, &in, NULL);
      g->doc = doc;
      g->around_fill = fill_before, g->around_stroke = stroke_before;
      CGContextRestoreGState(on);
    }
    svg_leave(g);
  }
  end(g);
}

static void markers(Svg *g, const State *s, const Path *p) {
  Ref refs[3];
  bool any = false;
  for (int32_t k = 0; k < 3; k++) {
    refs[k] = s->s.markers[k].length ? svg_find(g, s->s.markers[k]) : (Ref){g->doc, -1};
    any |= refs[k].node >= 0;
  }
  if (!any) return;
  size_t last = p->count;
  while (last && !p->items[last - 1].corner) last--;
  CGPoint at = {0};
  size_t started = 0;
  for (size_t i = 0; i < last && svg_spend(g, 16); i++) {
    const Segment *q = &p->items[i];
    CGPoint in = {0}, out = {0}, unused, to = svg_end(q);
    if (q->kind == kCGPathElementMoveToPoint) {
      started = i;
      size_t close = i + 1;   // one that closes comes into its first point too
      while (close < p->count && p->items[close].kind != kCGPathElementMoveToPoint && p->items[close].kind != kCGPathElementCloseSubpath && close - i < 65536) close++;
      if (i == 0 && close < p->count && p->items[close].kind == kCGPathElementCloseSubpath) {
        directions(svg_end(&p->items[close - 1]), &p->items[close], &unused, &in);
        for (size_t k = close - 1; nowhere(in) && k > i; k--) directions(svg_end(&p->items[k - 1]), &p->items[k], &unused, &in);
      }
    } else directions(at, q, &unused, &in);
    if (q->corner) {
      size_t next = i + 1;
      if (q->kind == kCGPathElementCloseSubpath) next = started + 1;
      if (next < p->count && p->items[next].kind != kCGPathElementMoveToPoint) directions(to, &p->items[next], &out, &unused);
      if (nowhere(in)) in = out;
      if (nowhere(out)) out = in;
      double angle = atan2(in.y + out.y, in.x + out.x);
      if (fabs(in.x + out.x) < 1e-9 && fabs(in.y + out.y) < 1e-9) angle = nowhere(in) ? 0 : atan2(in.y, in.x) + M_PI / 2;
      if (i == 0) marker(g, refs[0], s, to, angle, true);
      if (i && i + 1 < last) marker(g, refs[1], s, to, angle, false);
      if (i + 1 == last) marker(g, refs[2], s, to, angle, false);
    }
    at = to;
  }
}

void svg_paint_path(Svg *g, const State *s, CGPathRef path, const Path *segments, CGRect box, double times, bool even) {
  if (s->s.hidden || !sound(s->at)) return;
  work_of(g, path, segments, s);
  if (g->left <= 0) return;
  if (g->clipping) {
    CGContextRef on = g->layer->on;
    CGPathRef placed = CGPathCreateCopyByTransformingPath(path, &s->at);
    CGContextSetFillColor(on, (const CGFloat[]){1, 1, 1, 1});
    CGContextAddPath(on, placed);
    if (s->s.clip_even) CGContextEOFillPath(on);
    else CGContextFillPath(on);
    CGPathRelease(placed);
    return;
  }
  for (int32_t k = 0; k < 3; k++) {
    if (s->s.order[k] == 0) fill(g, s, path, box, even);
    else if (s->s.order[k] == 1) stroke(g, s, path, segments, box, fabs(times), times < 0);
    else if (segments) markers(g, s, segments);
  }
}

static bool drawn_as_shape(SvgTag tag) { return tag >= S_PATH && tag <= S_POLYGON; }

static bool shape(Svg *g, SvgTag tag, const Values *v, const State *s, Path *p) {
  Measure m = svg_measure(s);
  size_t start = p->count;
  double x = svg_length_or(v->is[V_X], &m, ALONG_X, 0), y = svg_length_or(v->is[V_Y], &m, ALONG_Y, 0);
  switch (tag) {
    case S_PATH: {
      AzaStr d = v->is[V_D];
      if (aza_starts(d, AZA_STR("path("))) d = aza_from(d, 6), d.length -= d.length > 2 ? 2 : 0;
      svg_spend(g, (int64_t)d.length);
      svg_path(p, d);
      break;
    }
    case S_POLYLINE: case S_POLYGON: svg_spend(g, (int64_t)v->is[V_POINTS].length); svg_points(p, v->is[V_POINTS], tag == S_POLYGON); break;
    case S_LINE:
      svg_add(p, kCGPathElementMoveToPoint, (CGPoint){svg_length_or(v->is[V_X1], &m, ALONG_X, 0), svg_length_or(v->is[V_Y1], &m, ALONG_Y, 0)}, CGPointZero, CGPointZero, true);
      svg_add(p, kCGPathElementAddLineToPoint, (CGPoint){svg_length_or(v->is[V_X2], &m, ALONG_X, 0), svg_length_or(v->is[V_Y2], &m, ALONG_Y, 0)}, CGPointZero, CGPointZero, true);
      break;
    case S_CIRCLE: case S_ELLIPSE: {
      double rx, ry;
      if (tag == S_CIRCLE) rx = ry = svg_length_or(v->is[V_R], &m, ALONG_BOTH, 0);
      else {
        rx = svg_length_or(v->is[V_RX], &m, ALONG_X, -1), ry = svg_length_or(v->is[V_RY], &m, ALONG_Y, -1);
        if (rx < 0) rx = ry;
        if (ry < 0) ry = rx;
      }
      if (rx > 0 && ry > 0) svg_ellipse(p, svg_length_or(v->is[V_CX], &m, ALONG_X, 0), svg_length_or(v->is[V_CY], &m, ALONG_Y, 0), rx, ry);
      break;
    }
    default: {
      double w = svg_length_or(v->is[V_WIDTH], &m, ALONG_X, 0), h = svg_length_or(v->is[V_HEIGHT], &m, ALONG_Y, 0);
      double rx = svg_length_or(v->is[V_RX], &m, ALONG_X, -1), ry = svg_length_or(v->is[V_RY], &m, ALONG_Y, -1);
      if (!(w > 0 && h > 0)) break;
      if (rx < 0) rx = ry;
      if (ry < 0) ry = rx;
      rx = fmin(fmax(rx, 0), w / 2), ry = fmin(fmax(ry, 0), h / 2);
      const double k = 1 - .5522847498;
      bool round = rx > 0 && ry > 0;
      if (!round) rx = ry = 0;
      CGPoint none = CGPointZero;
      svg_add(p, kCGPathElementMoveToPoint, (CGPoint){x + rx, y}, none, none, false);
      svg_add(p, kCGPathElementAddLineToPoint, (CGPoint){x + w - rx, y}, none, none, false);
      if (round) svg_add(p, kCGPathElementAddCurveToPoint, (CGPoint){x + w - k * rx, y}, (CGPoint){x + w, y + k * ry}, (CGPoint){x + w, y + ry}, false);
      svg_add(p, kCGPathElementAddLineToPoint, (CGPoint){x + w, y + h - ry}, none, none, false);
      if (round) svg_add(p, kCGPathElementAddCurveToPoint, (CGPoint){x + w, y + h - k * ry}, (CGPoint){x + w - k * rx, y + h}, (CGPoint){x + w - rx, y + h}, false);
      svg_add(p, kCGPathElementAddLineToPoint, (CGPoint){x + rx, y + h}, none, none, false);
      if (round) svg_add(p, kCGPathElementAddCurveToPoint, (CGPoint){x + k * rx, y + h}, (CGPoint){x, y + h - k * ry}, (CGPoint){x, y + h - ry}, false);
      svg_add(p, kCGPathElementAddLineToPoint, (CGPoint){x, y + ry}, none, none, false);
      if (round) svg_add(p, kCGPathElementAddCurveToPoint, (CGPoint){x, y + k * ry}, (CGPoint){x + k * rx, y}, (CGPoint){x + rx, y}, false);
      svg_add(p, kCGPathElementCloseSubpath, (CGPoint){x + rx, y}, none, none, false);
    }
  }
  return p->count > start;
}

void svg_bounds_add(Bounds *b, const State *s, CGRect box, double more) {
  CGRect mine = CGRectApplyAffineTransform(box, CGAffineTransformConcat(s->at, b->back));
  b->box = CGRectIsNull(b->box) ? mine : CGRectUnion(b->box, mine);
  CGRect seen = CGRectInset(on_screen(CGRectInset(box, -more, -more), s), -2, -2);
  b->seen = CGRectIsNull(b->seen) ? seen : CGRectUnion(b->seen, seen);
}

static void draw_shape(Svg *g, SvgTag tag, const Values *v, const State *s, Bounds *b) {
  Path p = {0};
  if (shape(g, tag, v, s, &p)) {
    CGPathRef path = svg_cg_path(&p);
    if (b) {
      CGAffineTransform t = CGAffineTransformConcat(s->at, b->back);
      CGRect box = CGPathGetPathBoundingBox(path);
      double more = s->s.stroke.kind == PAINT_NONE ? 0 : s->s.width * (s->s.join == kCGLineJoinMiter ? fmax(s->s.miter, 1.5) : 1.5) / 2;
      bool markers_on = tag != S_RECT && tag != S_CIRCLE && tag != S_ELLIPSE && (s->s.markers[0].length || s->s.markers[1].length || s->s.markers[2].length);
      if (markers_on || svg_is(v->is[V_EFFECT], "non-scaling-stroke")) b->all = true;
      svg_spend(g, (int64_t)p.count * 4);
      CGRect before = b->box;
      svg_bounds_add(b, s, box, more);
      if (fabs(t.b) > 1e-9 || fabs(t.c) > 1e-9) {   // turned: around what it is, not around its box
        CGPathRef turned = CGPathCreateCopyByTransformingPath(path, &t);
        CGRect mine = CGPathGetPathBoundingBox(turned);
        b->box = CGRectIsNull(before) ? mine : CGRectUnion(before, mine);
        CGPathRelease(turned);
      }
    } else {
      double times = 1, said;
      AzaStr length = v->is[V_PATH_LENGTH];
      if (svg_number(&length, &said) && said > 0 && s->s.dashes.length) {
        double all = 0;   // as it is drawn: short lines along every curve
        CGPoint at = {0};
        for (size_t i = 0; i < p.count; i++) {
          const Segment *q = &p.items[i];
          CGPoint to = svg_end(q), before = at;
          if (q->kind == kCGPathElementAddCurveToPoint) for (int32_t k = 1; k <= 32; k++) {
            CGPoint next = svg_on_curve(at, q->a, q->b, q->c, k / 32.);
            all += hypot(next.x - before.x, next.y - before.y);
            before = next;
          } else if (q->kind != kCGPathElementMoveToPoint) all += hypot(to.x - at.x, to.y - at.y);
          at = to;
        }
        if (all > 0) times = all / said;
      }
      if (svg_is(v->is[V_EFFECT], "non-scaling-stroke")) times = -times;
      Path plain = tag == S_RECT || tag == S_CIRCLE || tag == S_ELLIPSE ? (Path){0} : p;   // no markers on these
      State own = *s;
      if (!plain.items) own.s.markers[0] = own.s.markers[1] = own.s.markers[2] = AZA_NONE;
      svg_paint_path(g, &own, path, &p, CGPathGetPathBoundingBox(path), times, s->s.fill_even);
    }
    CGPathRelease(path);
  }
  free(p.items);
}

// ---- pictures in it

static CGImageRef picture(Svg *g, AzaStr address, double wide, double high, double *w, double *h) {   // wide, high: pixels; w, h: its own size
  if (g->picture.image && aza_same(address, g->picture.address) && aza_same(svg_folder(g->doc), g->picture.folder) && g->picture.w >= wide - 1 && g->picture.h >= high - 1) {
    *w = g->picture.wide, *h = g->picture.high;
    return g->picture.image;
  }
  AzaBuf bytes = {0};
  float fw = 0, fh = 0;
  CGImageRef image = NULL;
  if (svg_file(g, address, svg_folder(g->doc), &bytes) && svg_spend(g, 4096 + (int64_t)bytes.length / 2) && read_picture_size(aza_all(&bytes), &fw, &fh) && fw > 0 && fh > 0) {
    int32_t pw = (int32_t)fmin(PICTURE_SIDE / 2, fmax(1, ceil(wide))), ph = (int32_t)fmin(PICTURE_SIDE / 2, fmax(1, ceil(high)));
    if (svg_spend(g, (int64_t)pw * ph / 8)) {
      if (picture_is_drawing(aza_all(&bytes))) {
        ReadNames *own = g->book ? NULL : read_names_new();
        const ReadMarkup *m = bytes.length <= DRAWING_BYTES ? read_markup(aza_all(&bytes), own ? own : g->book->names, false) : NULL;
        int32_t node = m ? svg_root(m) : -1;
        AzaStr path = AZA_NONE, fragment;
        if (!aza_starts(aza_trim(address), AZA_STR("data:"))) read_resolve(&g->arena, address, svg_folder(g->doc), &path, &fragment);
        if (node >= 0 && g->depth + 16 < SVG_DEEP && g->held + (size_t)pw * (size_t)ph * 4 < SVG_HELD) {
          double wider = pw / (double)fw, higher = ph / (double)fh, by = fmin(fmax(wider, higher), fmin(wider, higher) * 4);   // in its own shape, and no blur if it is cut
          by = fmin(by, PICTURE_SIDE / 2 / fmax(fw, fh));
          pw = (int32_t)fmax(1, round(fw * by)), ph = (int32_t)fmax(1, round(fh * by));
          size_t stride = (size_t)pw * 4;
          uint8_t *pixels = aza_alloc(stride * (size_t)ph);
          svg_draw(g->book, read_folder(path), m, node, pixels, pw, ph, stride, 0, g);
          CGContextRef on = picture_context(pixels, pw, ph, stride);
          image = CGBitmapContextCreateImage(on);
          CGContextRelease(on);
          free(pixels);
        }
        if (m) aza_snap_drop(m);
        if (own) aza_snap_drop(own);
      } else image = picture_decode(aza_all(&bytes), pw, ph);
    }
  }
  aza_free(&bytes);
  if (!image) return NULL;
  CGImageRelease(g->picture.image);
  g->picture.image = image;
  g->picture.address = address, g->picture.folder = svg_folder(g->doc);
  g->picture.w = (int32_t)fmin(1e9, fmax(wide, 1)), g->picture.h = (int32_t)fmin(1e9, fmax(high, 1));
  *w = g->picture.wide = fw, *h = g->picture.high = fh;
  return image;
}

static void draw_image(Svg *g, const Values *v, const State *s, Bounds *b) {
  Measure m = svg_measure(s);
  CGRect r = {{svg_length_or(v->is[V_X], &m, ALONG_X, 0), svg_length_or(v->is[V_Y], &m, ALONG_Y, 0)},
              {svg_length_or(v->is[V_WIDTH], &m, ALONG_X, -1), svg_length_or(v->is[V_HEIGHT], &m, ALONG_Y, -1)}};
  if (!v->is[V_HREF].length || r.size.width == 0 || r.size.height == 0 || !sound(s->at) || s->s.hidden) return;
  double sx = hypot(s->at.a, s->at.b), sy = hypot(s->at.c, s->at.d), w = 0, h = 0;
  bool own = r.size.width < 0 || r.size.height < 0;
  if (b && !own) return svg_bounds_add(b, s, r, 0);
  if (!b && !own && !CGRectIntersectsRect(on_screen(r, s), clipped_to(g))) return;
  CGImageRef image = picture(g, v->is[V_HREF], own ? 2048 : r.size.width * sx, own ? 2048 : r.size.height * sy, &w, &h);
  if (!image) return;
  if (r.size.width < 0 && r.size.height < 0) r.size = (CGSize){w, h};
  else if (r.size.width < 0) r.size.width = r.size.height * w / h;
  else if (r.size.height < 0) r.size.height = r.size.width * h / w;
  if (b) return svg_bounds_add(b, s, r, 0);
  bool slice;
  CGAffineTransform fit = svg_fit((ViewBox){0, 0, w, h, true}, v->is[V_ASPECT], r.size.width, r.size.height, &slice);
  CGRect to = CGRectOffset(CGRectApplyAffineTransform(CGRectMake(0, 0, w, h), fit), r.origin.x, r.origin.y);
  CGContextRef on = g->layer->on;
  svg_spend(g, (int64_t)fmin(1e12, to.size.width * sx * to.size.height * sy / 16));
  CGContextSaveGState(on);
  CGContextConcatCTM(on, s->at);
  if (slice) CGContextClipToRect(on, r);
  CGContextTranslateCTM(on, to.origin.x, CGRectGetMaxY(to));
  CGContextScaleCTM(on, 1, -1);
  CGContextSetInterpolationQuality(on, s->s.pixels ? kCGInterpolationNone : kCGInterpolationHigh);
  CGContextDrawImage(on, CGRectMake(0, 0, to.size.width, to.size.height), image);
  CGContextRestoreGState(on);
}

// ---- walking

// What an <svg> or a <symbol> holds, in the room it has.
static void in_viewport(Svg *g, int32_t node, const Values *v, const State *s, CGRect r, Bounds *b) {
  if (empty(r)) return;
  ViewBox view = svg_view_box(v->is[V_VIEW_BOX]);
  if (view.is && !(view.w > 0 && view.h > 0)) return;
  bool slice;
  State in = *s;
  CGAffineTransform t = CGAffineTransformConcat(CGAffineTransformMakeTranslation(r.origin.x, r.origin.y), s->at);
  in.at = view.is ? CGAffineTransformConcat(svg_fit(view, v->is[V_ASPECT], r.size.width, r.size.height, &slice), t) : t;
  in.wide = view.is ? view.w : r.size.width, in.high = view.is ? view.h : r.size.height;
  if (!sound(in.at)) return;
  if (b) return children(g, node, &in, b);
  CGContextRef on = g->layer->on;
  CGContextSaveGState(on);
  if (!svg_is(v->is[V_OVERFLOW], "visible") && !svg_is(v->is[V_OVERFLOW], "auto")) {
    CGPathRef edge = CGPathCreateWithRect(r, &s->at);
    CGContextAddPath(on, edge);
    CGContextClip(on);
    CGPathRelease(edge);
  }
  if (!empty(clipped_to(g))) children(g, node, &in, NULL);
  CGContextRestoreGState(on);
}

static void draw_use(Svg *g, int32_t node, const Values *v, const State *s, Bounds *b) {
  Ref ref = svg_find(g, v->is[V_HREF]);
  if (ref.node < 0) return;
  if (ref.doc == g->doc) for (int32_t n = node, k = 0; n >= 0 && k < 1024; n = svg_markup(g->doc)->nodes[n].parent, k++) if (n == ref.node) return;
  if (!begin(g, ref)) return;
  Measure m = svg_measure(s);
  State in = *s;
  in.at = CGAffineTransformConcat(CGAffineTransformMakeTranslation(svg_length_or(v->is[V_X], &m, ALONG_X, 0), svg_length_or(v->is[V_Y], &m, ALONG_Y, 0)), s->at);
  AzaStr width = v->is[V_WIDTH], height = v->is[V_HEIGHT];
  Doc *doc = g->doc;
  g->doc = ref.doc;
  SvgTag tag = svg_tag(g, ref.doc, ref.node);
  if (tag == S_SYMBOL || tag == S_SVG) {
    Values *own = svg_enter(g);
    if (own) {
      State inner;
      bool good;
      svg_values(g, ref.doc, ref.node, own);
      svg_style(g, own, &in, &inner);
      inner.at = CGAffineTransformConcat(svg_transform(own->is[V_TRANSFORM], &m, &good), in.at);
      if (!width.length) width = own->is[V_WIDTH];
      if (!height.length) height = own->is[V_HEIGHT];
      CGRect r = {{0, 0}, {svg_length_or(width, &m, ALONG_X, m.wide), svg_length_or(height, &m, ALONG_Y, m.high)}};
      if (tag == S_SVG) r.origin = (CGPoint){svg_length_or(own->is[V_X], &m, ALONG_X, 0), svg_length_or(own->is[V_Y], &m, ALONG_Y, 0)};
      if (!svg_is(own->is[V_DISPLAY], "none") || tag == S_SYMBOL) in_viewport(g, ref.node, own, &inner, r, b);
      svg_leave(g);
    }
  } else if (b) measure(g, ref.node, &in, b);
  else draw(g, ref.node, &in);
  g->doc = doc;
  end(g);
}

static bool speaks(const Svg *g, AzaStr languages) {   // one of them is the book's
  AzaStr own = g->book && g->book->language.length ? g->book->language : AZA_STR("en");
  while (languages.length) {
    AzaStr one = svg_word(&languages);
    if (!one.length) break;
    size_t length = 0;
    while (length < own.length && own.at[length] != '-' && own.at[length] != '_') length++;
    if (one.length >= length && !strncasecmp(one.at, own.at, length) && (one.length == length || one.at[length] == '-')) return true;
  }
  return false;
}
static bool painted(SvgTag tag) { return tag == S_SVG || (tag >= S_G && tag <= S_USE) || drawn_as_shape(tag) || tag == S_IMAGE || tag == S_TEXT; }

static bool allowed(Svg *g, const Values *v) {
  if (v->is[V_EXTENSIONS].at && aza_trim(v->is[V_EXTENSIONS]).length) return false;
  return !v->is[V_LANGUAGE].at || speaks(g, v->is[V_LANGUAGE]);
}

static void children(Svg *g, int32_t node, const State *s, Bounds *b) {
  const ReadMarkup *m = svg_markup(g->doc);
  bool one = svg_tag(g, g->doc, node) == S_SWITCH;
  for (int32_t n = m->nodes[node].first; n >= 0 && svg_spend(g, 4); n = m->nodes[n].next) {
    if (!painted(svg_tag(g, g->doc, n))) continue;
    if (one) {
      Values *v = svg_enter(g);
      if (!v) return;
      svg_values(g, g->doc, n, v);
      bool right = allowed(g, v);
      svg_leave(g);
      if (!right) continue;
    }
    if (b) measure(g, n, s, b);
    else draw(g, n, s);
    if (one) return;
  }
}

static void inside(Svg *g, int32_t node, SvgTag tag, const Values *v, const State *s, Bounds *b) {
  if (drawn_as_shape(tag)) draw_shape(g, tag, v, s, b);
  else if (tag == S_IMAGE) draw_image(g, v, s, b);
  else if (tag == S_TEXT) svg_text_draw(g, node, s, b);
  else if (tag == S_USE) draw_use(g, node, v, s, b);
  else if (tag == S_SVG && node == g->root && g->doc == g->docs[0]) in_viewport(g, node, v, s, CGRectMake(0, 0, g->first.wide, g->first.high), b);
  else if (tag == S_SVG) {
    Measure m = svg_measure(s);
    in_viewport(g, node, v, s, CGRectMake(svg_length_or(v->is[V_X], &m, ALONG_X, 0), svg_length_or(v->is[V_Y], &m, ALONG_Y, 0),
      svg_length_or(v->is[V_WIDTH], &m, ALONG_X, m.wide), svg_length_or(v->is[V_HEIGHT], &m, ALONG_Y, m.high)), b);
  } else children(g, node, s, b);
}

// What an element says of itself: false if it isn't shown.
static bool shown(Svg *g, int32_t node, SvgTag tag, const State *up, Values **v, State *s) {
  if (!painted(tag) || !(*v = svg_enter(g))) return false;
  svg_values(g, g->doc, node, *v);
  svg_style(g, *v, up, s);
  bool seen = !svg_is((*v)->is[V_DISPLAY], "none") && allowed(g, *v);
  if (seen && (*v)->is[V_TRANSFORM].length) {
    Measure m = svg_measure(s);
    bool good;
    CGAffineTransform t = svg_transform((*v)->is[V_TRANSFORM], &m, &good);
    AzaStr about = (*v)->is[V_ORIGIN];
    if (about.length) {
      AzaStr first = svg_word(&about), second = svg_word(&about);
      if (svg_is(first, "top") || svg_is(first, "bottom") || svg_is(second, "left") || svg_is(second, "right")) {
        AzaStr swap = first;
        first = second, second = swap;
      }
      double x = svg_is(first, "left") ? 0 : svg_is(first, "right") ? m.wide : svg_length_or(first, &m, ALONG_X, m.wide / 2);
      double y = svg_is(second, "top") ? 0 : svg_is(second, "bottom") ? m.high : svg_length_or(second, &m, ALONG_Y, m.high / 2);
      t = CGAffineTransformConcat(CGAffineTransformConcat(CGAffineTransformMakeTranslation(-x, -y), t), CGAffineTransformMakeTranslation(x, y));
    }
    s->at = CGAffineTransformConcat(t, s->at);
    seen = sound(s->at);
  }
  if (!seen) svg_leave(g);
  return seen;
}

static void measure(Svg *g, int32_t node, const State *up, Bounds *b) {
  SvgTag tag = svg_tag(g, g->doc, node);
  Values *v;
  State s;
  if (!shown(g, node, tag, up, &v, &s)) return;
  if (v->is[V_FILTER].length) b->all = true;
  inside(g, node, tag, v, &s, b);
  svg_leave(g);
}

// ---- clips and masks

// A clip that is one shape is a path, which is sharper and costs nothing. NULL: it isn't; `none`: it lets nothing through.
static CGPathRef clip_shape(Svg *g, Ref ref, const State *s, CGRect box, bool *even, bool *none) {
  const ReadMarkup *m = svg_markup(ref.doc);
  int32_t only = -1;
  *none = false;
  for (int32_t n = m->nodes[ref.node].first; n >= 0; n = m->nodes[n].next) {
    SvgTag tag = svg_tag(g, ref.doc, n);
    if (!painted(tag)) continue;
    if (only >= 0 || !drawn_as_shape(tag)) return NULL;
    only = n;
  }
  if (only < 0) return *none = true, NULL;
  State in;
  Values *v;
  CGPathRef path = NULL;
  if (!svg_origin(g, ref, &in) || !(v = svg_enter(g))) return NULL;
  Doc *doc = g->doc;
  g->doc = ref.doc;
  svg_values(g, ref.doc, ref.node, v);
  bool good, plain = !v->is[V_CLIP_PATH].length || svg_is(v->is[V_CLIP_PATH], "none");
  Measure measured = svg_measure(s);
  in.wide = s->wide, in.high = s->high;
  in.at = CGAffineTransformConcat(svg_transform(v->is[V_TRANSFORM], &measured, &good), s->at);
  if (svg_of_box(v->is[V_CLIP_UNITS], false)) {
    if (empty(box)) *none = true;
    in.at = CGAffineTransformConcat(svg_to_box(box), in.at);
  }
  State own;
  SvgTag tag = svg_tag(g, ref.doc, only);
  if (plain && !*none && shown(g, only, tag, &in, &v, &own)) {
    if (!v->is[V_CLIP_PATH].length && !own.s.hidden) {
      Path p = {0};
      if (shape(g, tag, v, &own, &p)) {
        CGPathRef made = svg_cg_path(&p);
        path = CGPathCreateCopyByTransformingPath(made, &own.at);
        *even = own.s.clip_even;
        CGPathRelease(made);
      } else *none = true;
      free(p.items);
    } else if (own.s.hidden) *none = true;
    svg_leave(g);
  } else if (plain) *none = true;
  g->doc = doc;
  svg_leave(g);
  return path;
}

// Paints what a clip or a mask is made of on a layer as large as `l`, and keeps of `l` what is there.
static void keep_with(Svg *g, Ref ref, const State *s, CGRect box, Layer *l, bool clip) {
  State in;
  Values *v;
  Layer by;
  if (!begin(g, ref)) return;
  bool done = false;
  if (svg_origin(g, ref, &in) && (v = svg_enter(g))) {
    Doc *doc = g->doc;
    g->doc = ref.doc;
    svg_values(g, ref.doc, ref.node, v);
    Measure m = svg_measure(s);
    bool good;
    in.wide = s->wide, in.high = s->high;
    in.at = clip ? CGAffineTransformConcat(svg_transform(v->is[V_TRANSFORM], &m, &good), s->at) : s->at;
    bool boxed = svg_of_box(v->is[clip ? V_CLIP_UNITS : V_MASK_CONTENT], false);
    CGRect r = clip ? CGRectInfinite : svg_region(v, svg_of_box(v->is[V_MASK_UNITS], true), box, s, -.1, 1.2);
    if (boxed) in.at = CGAffineTransformConcat(svg_to_box(box), in.at);
    if (!(boxed && empty(box)) && !empty(r) && layer_new(g, CGRectMake(l->x, l->y, l->w, l->h), &by)) {
      Layer *under = g->layer;
      bool clipping = g->clipping;
      g->layer = &by;
      g->clipping = clip;
      CGContextSaveGState(by.on);
      if (!clip) {
        CGPathRef edge = CGPathCreateWithRect(r, &s->at);
        CGContextAddPath(by.on, edge);
        CGContextClip(by.on);
        CGPathRelease(edge);
      }
      children(g, ref.node, &in, NULL);
      CGContextRestoreGState(by.on);
      g->layer = under;
      g->clipping = clipping;
      AzaStr own = v->is[clip ? V_CLIP_PATH : V_MASK];
      if (own.length && !svg_is(own, "none")) {
        Ref next = svg_find(g, own);
        if (next.node >= 0 && svg_tag(g, next.doc, next.node) == (clip ? S_CLIP : S_MASK)) keep_with(g, next, s, box, &by, clip);
      }
      keep_where(l, &by, !clip && !svg_is(v->is[V_MASK_TYPE], "alpha"));
      svg_spend(g, (int64_t)l->w * l->h / 8);
      layer_end(g, &by);
      done = true;
    }
    g->doc = doc;
    svg_leave(g);
  }
  if (!done) memset(l->pixels, 0, l->stride * (size_t)l->h);
  end(g);
}

static CGBlendMode blend(AzaStr word) {
  static const struct { const char *word; CGBlendMode mode; } modes[] = {
    {"multiply", kCGBlendModeMultiply}, {"screen", kCGBlendModeScreen}, {"overlay", kCGBlendModeOverlay}, {"darken", kCGBlendModeDarken}, {"lighten", kCGBlendModeLighten},
    {"color-dodge", kCGBlendModeColorDodge}, {"color-burn", kCGBlendModeColorBurn}, {"hard-light", kCGBlendModeHardLight}, {"soft-light", kCGBlendModeSoftLight},
    {"difference", kCGBlendModeDifference}, {"exclusion", kCGBlendModeExclusion}, {"hue", kCGBlendModeHue}, {"saturation", kCGBlendModeSaturation}, {"color", kCGBlendModeColor},
    {"luminosity", kCGBlendModeLuminosity}, {"plus-lighter", kCGBlendModePlusLighter}};
  for (size_t i = 0; word.length && i < sizeof modes / sizeof *modes; i++) if (svg_is(word, modes[i].word)) return modes[i].mode;
  return kCGBlendModeNormal;
}

static void draw(Svg *g, int32_t node, const State *up) {
  SvgTag tag = svg_tag(g, g->doc, node);
  Values *v;
  State s;
  if (!shown(g, node, tag, up, &v, &s)) return;
  float opacity = 1;
  double said;
  AzaStr number = v->is[V_OPACITY];
  if (!g->clipping && svg_number(&number, &said)) opacity = (float)fmin(1, fmax(0, number.length && *number.at == '%' ? said / 100 : said));
  CGBlendMode mode = g->clipping ? kCGBlendModeNormal : blend(v->is[V_BLEND]);
  Ref clip = {g->doc, -1}, mask = clip;
  AzaStr filter = g->clipping || svg_is(v->is[V_FILTER], "none") ? AZA_NONE : v->is[V_FILTER];
  if (v->is[V_CLIP_PATH].length) clip = svg_find(g, v->is[V_CLIP_PATH]);
  if (v->is[V_MASK].length && !g->clipping) mask = svg_find(g, v->is[V_MASK]);
  if (clip.node >= 0 && svg_tag(g, clip.doc, clip.node) != S_CLIP) clip.node = -1;
  if (mask.node >= 0 && svg_tag(g, mask.doc, mask.node) != S_MASK) mask.node = -1;
  bool marked = s.s.markers[0].length || s.s.markers[1].length || s.s.markers[2].length;
  if (drawn_as_shape(tag) && opacity < 1 && !filter.length && !marked && (s.s.fill.kind == PAINT_NONE || s.s.stroke.kind == PAINT_NONE)) {
    s.s.fill_opacity *= opacity, s.s.stroke_opacity *= opacity;   // one paint: as see-through by itself
    opacity = 1;
  }
  bool effects = clip.node >= 0 || mask.node >= 0 || filter.length;
  if (opacity <= 0 || g->left <= 0) return svg_leave(g);
  bool apart = opacity < 1 || mode != kCGBlendModeNormal || (!g->clipping && svg_is(v->is[V_ISOLATION], "isolate"));
  if (!effects && !apart) {
    inside(g, node, tag, v, &s, NULL);
    return svg_leave(g);
  }

  Bounds b = {CGRectNull, CGRectNull, false, CGAffineTransformInvert(s.at)};
  inside(g, node, tag, v, &s, &b);
  CGRect box = CGRectIsNull(b.box) ? CGRectZero : b.box;
  bool none = false, even = false;
  CGPathRef path = clip.node >= 0 ? clip_shape(g, clip, &s, box, &even, &none) : NULL;
  CGContextRef on = g->layer->on;
  CGContextSaveGState(on);
  if (path) {
    CGContextAddPath(on, path);
    if (even) CGContextEOClip(on);
    else CGContextClip(on);
    CGPathRelease(path);
    clip.node = -1;
  }
  CGRect room = clipped_to(g);
  FilterRoom filtered;
  bool filters = false;
  if (filter.length && svg_filter_room(g, filter, &s, box, &filtered)) {
    filters = true;
    room = CGRectIntersection(CGRectInset(room, -filtered.pad, -filtered.pad), filtered.region);
    if (CGRectIsInfinite(filtered.region) && !b.all) room = CGRectIntersection(room, CGRectInset(b.seen, -filtered.pad, -filtered.pad));
  } else if (!b.all) room = CGRectIntersection(room, b.seen);
  Layer l;
  if (none || CGRectIsNull(room) || empty(room)) {
  } else if (clip.node < 0 && mask.node < 0 && !filters && !apart) inside(g, node, tag, v, &s, NULL);
  else if (layer_new(g, room, &l)) {
    Layer *under = g->layer;
    g->layer = &l;
    inside(g, node, tag, v, &s, NULL);
    g->layer = under;
    if (filters) svg_filter_draw(g, filter, &s, box, filtered.region, &l);
    if (clip.node >= 0) keep_with(g, clip, &s, box, &l, true);
    if (mask.node >= 0) keep_with(g, mask, &s, box, &l, false);
    layer_onto(g, &l, opacity, mode);
    layer_end(g, &l);
  }
  CGContextRestoreGState(on);
  svg_leave(g);
}

// ---- from outside

int32_t svg_root(const ReadMarkup *m) {
  int32_t svg = m->count ? read_name_known(m->names, AZA_STR("svg")) : -1;
  for (int32_t i = 0; svg >= 0 && i < m->count; i++) if (m->nodes[i].name == svg) return i;
  return -1;
}

static bool own_length(const ReadMarkup *m, int32_t node, const char *name, double *out) {
  AzaStr s = svg_said(read_attribute(m, node, "style"), name);
  if (!s.length || svg_is(s, "auto")) s = read_attribute(m, node, name);
  s = aza_trim(s);
  Measure of = {16, 0, 0};
  return s.length && s.at[s.length - 1] != '%' && svg_length(s, &of, ALONG_X, out) && *out > 0 && *out < 1e6;
}
static ViewBox own_view(const ReadMarkup *m, int32_t node) {
  AzaStr s = read_attribute(m, node, "viewBox");
  return svg_view_box(s.at ? s : read_attribute(m, node, "viewbox"));
}

bool svg_size(const ReadMarkup *m, int32_t node, float *w, float *h, bool *own) {
  double wide = 0, high = 0;
  bool has_wide = own_length(m, node, "width", &wide), has_high = own_length(m, node, "height", &high);
  ViewBox view = own_view(m, node);
  bool boxed = view.is && view.w > 0 && view.h > 0 && view.w < 1e6 && view.h < 1e6;
  *own = has_wide || has_high;
  if (!has_wide) wide = !boxed ? 0 : has_high ? high * view.w / view.h : view.w;
  if (!has_high) high = !boxed ? 0 : has_wide ? wide * view.h / view.w : view.h;
  if (!(wide > 0 && high > 0)) {   // nothing says its shape: the size a browser gives it
    if (!(wide > 0)) wide = 300;
    if (!(high > 0)) high = 150;
  }
  *w = (float)fmin(1e6, wide), *h = (float)fmin(1e6, high);
  return *w > 0 && *h > 0;
}

bool svg_draw(const ReadEpub *book, AzaStr folder, const ReadMarkup *m, int32_t node, uint8_t *pixels, int32_t w, int32_t h, size_t stride, uint32_t ink, Svg *outer) {
  float wide, high;
  bool own;
  if (!svg_size(m, node, &wide, &high, &own)) return false;
  Svg *g = AZA_NEW(Svg);
  Layer page = {.on = picture_context(pixels, w, h, stride), .w = w, .h = h, .stride = stride};
  if (!page.on) return free(g), false;
  g->book = book;
  g->left = outer ? outer->left : SVG_WORK;
  g->held = outer ? outer->held : 0;
  g->depth = outer ? outer->depth + 16 : 0;
  g->srgb = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
  g->ink = (Color){(float)(ink >> 16 & 255) / 255, (float)(ink >> 8 & 255) / 255, (float)(ink & 255) / 255, 1};
  g->layer = &page;
  g->root = node;
  g->unit = w / (double)wide;
  set_up(g, &page);
  svg_names(g, m->names);
  g->first = (State){.s = {.color = g->ink, .fill = {.kind = PAINT_COLOR, .color = {0, 0, 0, 1}}, .fill_opacity = 1, .stroke_opacity = 1, .width = 1, .miter = 4, .size = 16,
    .weight = 400, .order = {0, 1, 2}}, .at = CGAffineTransformMakeScale(g->unit, g->unit), .wide = wide, .high = h / g->unit};
  g->doc = svg_doc(g, m, folder, AZA_NONE);
  svg_names(g, m->names);   // its sheets may have been the first to say some
  int32_t above[SVG_DEEP], count = 0;
  for (int32_t n = m->nodes[node].parent; n >= 0 && count < SVG_DEEP; n = m->nodes[n].parent) above[count++] = n;
  Values *v = svg_enter(g);
  if (v) {
    while (count--) {   // the page it stands in says what its letters look like, but not how large they are, nor their colour: that is the ink
      svg_values(g, g->doc, above[count], v);
      svg_style(g, v, &g->first, &g->first);
      g->first.s.size = 16;
      g->first.s.color = g->ink;
    }
    svg_leave(g);
    draw(g, node, &g->first);
  }
  if (outer) outer->left = g->left;
  svg_text_end(g);
  svg_docs_end(g);
  CGImageRelease(g->picture.image);
  CGColorSpaceRelease(g->srgb);
  CGContextRelease(page.on);
  aza_arena_free(&g->arena);
  free(g);
  return true;
}
