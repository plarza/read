// What a filter does to a layer: blurs, shadows and the mixing they are made with. One with anything else in it isn't used at all, so that a drawing is
// plain rather than wrong.
#include "svg_inside.h"

typedef float Four __attribute__((ext_vector_type(4)));         // blue, green, red, alpha; premultiplied
typedef _Float16 Half __attribute__((ext_vector_type(4)));
typedef uint8_t Byte4 __attribute__((ext_vector_type(4)));

enum { SOURCE = -1, SOURCE_ALPHA = -2, MOST_STEPS = 64 };
typedef enum { OVER, IN, OUT, ATOP, XOR, LIGHTER, ARITHMETIC } Operator;
typedef enum { NORMAL, MULTIPLY, SCREEN, DARKEN, LIGHTEN, OVERLAY, DODGE, BURN, HARD, SOFT, DIFFERENCE, EXCLUSION } Mix;
typedef struct { uint8_t kind; int32_t count; float at[4]; const float *table; } Curve;   // kind: 0 as it is, 1 table, 2 steps, 3 linear, 4 gamma

typedef struct {
  SvgTag tag;
  int32_t in, in2;                                              // which step, or SOURCE
  bool linear;
  double x, y;                                                  // a blur's two deviations, in pixels
  double dx, dy;
  Color color;
  int32_t how;                                                  // Operator or Mix
  float numbers[20];
  Curve curves[4];                                              // red, green, blue, alpha
  int32_t merged[16], merges;
  CGRect only;                                                  // where it is seen, in pixels
} Step;

typedef struct { Half *at; bool linear; } Image;

// ---- light: numbers in a file are as an eye sees them, but light adds up otherwise

static float to_light[4097], from_light[4097];                  // the second by the root of the light, where it changes fastest
static void light(void *unused) {
  (void)unused;
  for (int32_t i = 0; i <= 4096; i++) {
    double v = i / 4096., l = v * v;
    to_light[i] = (float)(v <= .04045 ? v / 12.92 : pow((v + .055) / 1.055, 2.4));
    from_light[i] = (float)(l <= .0031308 ? l * 12.92 : 1.055 * pow(l, 1 / 2.4) - .055);
  }
}
static float bent(float v, bool linear) {
  v = v > 0 ? v < 1 ? v : 1 : 0;
  return linear ? to_light[(int32_t)(v * 4096 + .5f)] : from_light[(int32_t)(sqrtf(v) * 4096 + .5f)];
}
static Four bend(Four p, bool linear) {
  if (p.w <= 0) return p;
  float a = p.w;
  p /= a;
  return (Four){bent(p.x, linear), bent(p.y, linear), bent(p.z, linear), 1} * a;
}

// ---- reading

static int32_t input(AzaStr name, const AzaStr *results, int32_t count, bool *known) {
  if (!name.length) return count ? count - 1 : SOURCE;
  if (svg_is(name, "SourceGraphic")) return SOURCE;
  if (svg_is(name, "SourceAlpha")) return SOURCE_ALPHA;
  if (svg_is(name, "BackgroundImage") || svg_is(name, "BackgroundAlpha") || svg_is(name, "FillPaint") || svg_is(name, "StrokePaint")) return *known = false, SOURCE;
  for (int32_t i = count; i-- > 0;) if (results[i].length && aza_same(aza_trim(name), aza_trim(results[i]))) return i;
  return count ? count - 1 : SOURCE;
}

static double number_or(AzaStr s, double otherwise) {
  double n;
  return svg_number(&s, &n) ? n : otherwise;
}
static int32_t numbers(AzaStr s, float *out, int32_t most) {
  int32_t count = 0;
  double n;
  while (count < most && svg_number(&s, &n)) out[count++] = (float)n;
  return count;
}

static bool color_matrix(const Values *v, float m[20]) {
  AzaStr type = v->is[V_TYPE];
  float n[20];
  int32_t count = numbers(v->is[V_VALUES], n, 20);
  static const float same[20] = {1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0};
  memcpy(m, same, sizeof same);
  if (!type.length || svg_is(type, "matrix")) {
    if (count == 20) memcpy(m, n, sizeof n);
  } else if (svg_is(type, "saturate") || svg_is(type, "hueRotate")) {
    bool turn = svg_is(type, "hueRotate");
    float value = count ? n[0] : turn ? 0 : 1, c = cosf(value * (float)M_PI / 180), s = sinf(value * (float)M_PI / 180);
    static const float grey[3] = {.213f, .715f, .072f}, across[3][3] = {{-.213f, -.715f, .928f}, {.143f, .140f, -.283f}, {-.787f, .715f, .072f}};
    for (int32_t y = 0; y < 3; y++) for (int32_t x = 0; x < 3; x++) m[y * 5 + x] = grey[x] + ((x == y) - grey[x]) * (turn ? c : value) + (turn ? across[y][x] * s : 0);
  } else if (svg_is(type, "luminanceToAlpha")) {
    memset(m, 0, sizeof same);
    m[15] = .2125f, m[16] = .7154f, m[17] = .0721f;
  } else return false;
  return true;
}

static int32_t word_of(AzaStr s, const char *const *words, int32_t count) {
  for (int32_t i = 0; i < count; i++) if (svg_is(s, words[i])) return i;
  return s.length ? -1 : 0;
}

static CGRect pixels_of(CGRect r, const State *s) { return CGRectIntegral(CGRectInset(CGRectApplyAffineTransform(r, s->at), 1e-3, 1e-3)); }

// How many steps, or -1: there is something in it that isn't known.
static int32_t from_element(Svg *g, Ref ref, const State *s, CGRect box, Step *steps, CGRect *region) {
  State in;
  Values *v;
  if (!svg_origin(g, ref, &in) || !(v = svg_enter(g))) return -1;
  svg_values(g, ref.doc, ref.node, v);
  *region = pixels_of(svg_region(v, svg_of_box(v->is[V_FILTER_UNITS], true), box, s, -.1, 1.2), s);
  bool boxed = svg_of_box(v->is[V_PRIMITIVE_UNITS], false), known = true;
  double wide = boxed ? box.size.width : 1, high = boxed ? box.size.height : 1, sx = hypot(s->at.a, s->at.b), sy = hypot(s->at.c, s->at.d);
  AzaStr results[MOST_STEPS];
  int32_t count = 0;
  const ReadMarkup *m = svg_markup(ref.doc);
  for (int32_t n = m->nodes[ref.node].first; known && n >= 0 && svg_spend(g, 64); n = m->nodes[n].next) {
    SvgTag tag = svg_tag(g, ref.doc, n);
    if (!m->nodes[n].name || tag == S_TITLE || tag == S_DESC) continue;
    if (tag < S_BLUR || tag > S_TRANSFER || tag == S_MERGE_NODE || count == MOST_STEPS) {
      known = false;
      break;
    }
    State own;
    svg_values(g, ref.doc, n, v);
    svg_style(g, v, &in, &own);
    Step *to = &steps[count];
    *to = (Step){.tag = tag, .linear = !own.s.plain_filters, .in = input(v->is[V_IN], results, count, &known), .in2 = input(v->is[V_IN2], results, count, &known)};
    double dx = number_or(v->is[V_DX], tag == S_SHADOW ? 2 : 0) * wide, dy = number_or(v->is[V_DY], tag == S_SHADOW ? 2 : 0) * high;
    to->dx = dx * s->at.a + dy * s->at.c, to->dy = dx * s->at.b + dy * s->at.d;
    AzaStr deviation = v->is[V_DEVIATION];
    double x = tag == S_SHADOW ? 2 : 0, y;
    svg_number(&deviation, &x);
    y = number_or(deviation, x);
    to->x = x >= 0 && y >= 0 ? x * wide * sx : 0, to->y = x >= 0 && y >= 0 ? y * high * sy : 0;
    to->color = (Color){0, 0, 0, 1};
    svg_color(v->is[V_FLOOD_COLOR], own.s.color, &to->color);
    to->color.a *= (float)fmin(1, fmax(0, number_or(v->is[V_FLOOD_OPACITY], 1)));
    if (tag == S_MATRIX) known &= color_matrix(v, to->numbers);
    if (tag == S_COMPOSITE) {
      to->how = word_of(v->is[V_OPERATOR], (const char *const[]){"over", "in", "out", "atop", "xor", "lighter", "arithmetic"}, 7);
      for (int32_t k = 0; k < 4; k++) to->numbers[k] = (float)number_or(v->is[V_K1 + k], 0);
    }
    if (tag == S_BLEND) {
      to->how = word_of(v->is[V_MODE], (const char *const[]){"normal", "multiply", "screen", "darken", "lighten", "overlay", "color-dodge", "color-burn", "hard-light",
        "soft-light", "difference", "exclusion"}, 12);
    }
    known &= to->how >= 0;
    bool smaller = v->is[V_X].length || v->is[V_Y].length || v->is[V_WIDTH].length || v->is[V_HEIGHT].length;
    to->only = smaller ? CGRectIntersection(pixels_of(svg_region(v, boxed, box, s, -.1, 1.2), s), *region) : *region;
    results[count++] = v->is[V_RESULT];
    if (tag != S_MERGE && tag != S_TRANSFER) continue;
    Values *inner = svg_enter(g);
    if (!inner) break;
    for (int32_t k = m->nodes[n].first; k >= 0 && svg_spend(g, 16); k = m->nodes[k].next) {
      SvgTag of = svg_tag(g, ref.doc, k);
      svg_values(g, ref.doc, k, inner);
      if (tag == S_MERGE && of == S_MERGE_NODE) {
        if (to->merges == 16) known = false;
        else to->merged[to->merges++] = input(inner->is[V_IN], results, count - 1, &known);
      } else if (tag == S_TRANSFER && of >= S_RED && of <= S_ALPHA) {
        Curve *c = &to->curves[of - S_RED];
        *c = (Curve){.kind = (uint8_t)word_of(inner->is[V_TYPE], (const char *const[]){"identity", "table", "discrete", "linear", "gamma"}, 5)};
        if (c->kind == 3) c->at[0] = (float)number_or(inner->is[V_SLOPE], 1), c->at[1] = (float)number_or(inner->is[V_INTERCEPT], 0);
        if (c->kind == 4) {
          c->at[0] = (float)number_or(inner->is[V_AMPLITUDE], 1), c->at[1] = (float)number_or(inner->is[V_EXPONENT], 1), c->at[2] = (float)number_or(inner->is[V_OFFSET], 0);
        }
        if (c->kind == 1 || c->kind == 2) {
          float *table = AZA_PUTS(&g->arena, float, 256);
          c->count = numbers(inner->is[V_TABLE], table, 256);
          c->table = table;
          if (!c->count) c->kind = 0;
        }
        known &= c->kind <= 4;
      }
    }
    svg_leave(g);
  }
  svg_leave(g);
  return known ? count : -1;
}

// `blur(2px) drop-shadow(1px 1px 2px #000)`
static int32_t from_functions(const State *s, AzaStr list, Step *steps, CGRect *region) {
  Measure m = svg_measure(s);
  double sx = hypot(s->at.a, s->at.b), sy = hypot(s->at.c, s->at.d);
  int32_t count = 0;
  *region = CGRectInfinite;
  for (AzaStr one; (one = svg_word(&list)).length;) {
    const char *open = memchr(one.at, '(', one.length);
    if (!open || one.at[one.length - 1] != ')' || count == MOST_STEPS) return -1;
    AzaStr name = aza_upto(one, (size_t)(open - one.at)), inside = {open + 1, one.length - name.length - 2};
    Step *to = &steps[count];
    *to = (Step){.in = count ? count - 1 : SOURCE, .only = CGRectInfinite, .color = s->s.color};
    double n[3] = {0};
    int32_t have = 0;
    for (AzaStr word; (word = svg_word(&inside)).length;) if (have == 3 || !svg_length(word, &m, ALONG_X, &n[have])) svg_color(word, s->s.color, &to->color); else have++;
    if (svg_is(name, "blur")) {
      to->tag = S_BLUR;
      to->x = fmax(0, n[0]) * sx, to->y = fmax(0, n[0]) * sy;
    } else if (svg_is(name, "drop-shadow")) {
      to->tag = S_SHADOW;
      to->dx = n[0] * s->at.a + n[1] * s->at.c, to->dy = n[0] * s->at.b + n[1] * s->at.d;
      to->x = fmax(0, n[2]) * sx, to->y = fmax(0, n[2]) * sy;
    } else return -1;
    count++;
  }
  return count;
}

static int32_t read_steps(Svg *g, AzaStr filter, const State *s, CGRect box, Step *steps, CGRect *region) {
  AzaStr trimmed = aza_trim(filter);
  if (trimmed.length < 4 || strncasecmp(trimmed.at, "url(", 4)) return from_functions(s, filter, steps, region);
  Ref ref = svg_find(g, filter);
  if (ref.node < 0 || svg_tag(g, ref.doc, ref.node) != S_FILTER) return -1;
  Doc *doc = g->doc;
  g->doc = ref.doc;
  int32_t count = from_element(g, ref, s, box, steps, region);
  g->doc = doc;
  return count;
}

bool svg_filter_room(Svg *g, AzaStr filter, const State *s, CGRect box, FilterRoom *out) {
  Step *steps = AZA_ARRAY(Step, MOST_STEPS);
  int32_t count = read_steps(g, filter, s, box, steps, &out->region);
  out->pad = 2;
  for (int32_t i = 0; i < count; i++) if (steps[i].tag == S_BLUR || steps[i].tag == S_OFFSET || steps[i].tag == S_SHADOW) {
    out->pad += 3 * fmax(steps[i].x, steps[i].y) + fmax(fabs(steps[i].dx), fabs(steps[i].dy));
  }
  out->pad = fmin(ceil(out->pad), 4096);
  free(steps);
  return count >= 0;
}

// ---- blurring

// Three boxes in a row are a bell, whatever their size, for the same work; a very small one is worked out.
static void blur_line(Four *line, Four *other, int32_t count, double deviation) {
  if (deviation < 2) {
    float bell[8];
    int32_t reach = (int32_t)ceil(deviation * 3);
    float all = 0;
    for (int32_t i = 0; i <= reach; i++) all += (bell[i] = (float)exp(-i * i / (2 * deviation * deviation))) * (i ? 2 : 1);
    for (int32_t x = 0; x < count; x++) {
      Four sum = line[x] * bell[0];
      for (int32_t i = 1; i <= reach; i++) sum += ((x >= i ? line[x - i] : 0) + (x + i < count ? line[x + i] : 0)) * bell[i];
      other[x] = sum / all;
    }
    memcpy(line, other, (size_t)count * sizeof *line);
    return;
  }
  int32_t size = (int32_t)fmin(8192, floor(deviation * 3 * sqrt(2 * M_PI) / 4 + .5));
  for (int32_t pass = 0; pass < 3; pass++) {
    int32_t wide = size, before = size / 2;                     // so many units before each one, and itself, and the rest after
    if (size % 2 == 0 && pass == 1) before = size / 2 - 1;
    if (size % 2 == 0 && pass == 2) wide = size + 1;
    int32_t after = wide - 1 - before;
    Four sum = 0;
    for (int32_t i = 0; i < after && i < count; i++) sum += line[i];
    float share = 1 / (float)wide;
    for (int32_t x = 0; x < count; x++) {
      if (x + after < count) sum += line[x + after];
      other[x] = sum * share;
      if (x - before >= 0) sum -= line[x - before];
    }
    Four *swap = line;
    line = other, other = swap;
  }
  memcpy(other, line, (size_t)count * sizeof *line);            // after three the last one written is the other
}

static void blur(Half *at, int32_t w, int32_t h, double x, double y) {
  int32_t most = w > h ? w : h;
  enum { SIDE = 16 };                                           // columns are done some at a time: next to each other in memory
  Four *lines = aza_alloc_many((size_t)most * (SIDE + 1), sizeof *lines), *other = lines + (size_t)most * SIDE;
  for (int32_t row = 0; x > .01 && row < h; row++) {
    Half *p = at + (size_t)row * (size_t)w;
    for (int32_t i = 0; i < w; i++) lines[i] = __builtin_convertvector(p[i], Four);
    blur_line(lines, other, w, x);
    for (int32_t i = 0; i < w; i++) p[i] = __builtin_convertvector(lines[i], Half);
  }
  for (int32_t from = 0; y > .01 && from < w; from += SIDE) {
    int32_t some = w - from < SIDE ? w - from : SIDE;
    for (int32_t row = 0; row < h; row++) {
      const Half *p = at + (size_t)row * (size_t)w + from;
      for (int32_t k = 0; k < some; k++) lines[(size_t)k * (size_t)most + (size_t)row] = __builtin_convertvector(p[k], Four);
    }
    for (int32_t k = 0; k < some; k++) blur_line(lines + (size_t)k * (size_t)most, other, h, y);
    for (int32_t row = 0; row < h; row++) {
      Half *p = at + (size_t)row * (size_t)w + from;
      for (int32_t k = 0; k < some; k++) p[k] = __builtin_convertvector(lines[(size_t)k * (size_t)most + (size_t)row], Half);
    }
  }
  free(lines);
}

// ---- mixing

static float mixed(Mix how, float under, float over) {
  switch (how) {
    case MULTIPLY: return under * over;
    case SCREEN: return under + over - under * over;
    case DARKEN: return fminf(under, over);
    case LIGHTEN: return fmaxf(under, over);
    case OVERLAY: return mixed(HARD, over, under);
    case DODGE: return under <= 0 ? 0 : over >= 1 ? 1 : fminf(1, under / (1 - over));
    case BURN: return under >= 1 ? 1 : over <= 0 ? 0 : 1 - fminf(1, (1 - under) / over);
    case HARD: return over <= .5f ? under * 2 * over : under + (2 * over - 1) - under * (2 * over - 1);
    case SOFT: {
      float d = under <= .25f ? ((16 * under - 12) * under + 4) * under : sqrtf(under);
      return over <= .5f ? under - (1 - 2 * over) * under * (1 - under) : under + (2 * over - 1) * (d - under);
    }
    case DIFFERENCE: return fabsf(under - over);
    case EXCLUSION: return under + over - 2 * under * over;
    case NORMAL: break;
  }
  return over;
}
static Four mix(Mix how, Four over, Four under) {
  if (how == NORMAL || over.w <= 0 || under.w <= 0) return over + under * (1 - over.w);
  Four c = over * (1 - under.w) + under * (1 - over.w), o = over / over.w, u = under / under.w;
  c.xyz += over.w * under.w * (__typeof__(c.xyz)){mixed(how, u.x, o.x), mixed(how, u.y, o.y), mixed(how, u.z, o.z)};
  c.w = over.w + under.w - over.w * under.w;
  return c;
}
static Four clamped(Four p) {
  p = __builtin_elementwise_min(__builtin_elementwise_max(p, (Four)0), (Four)1);
  return __builtin_elementwise_min(p, (Four)p.w);
}
static Four composed(const Step *s, Four a, Four b) {
  switch ((Operator)s->how) {
    case OVER: return a + b * (1 - a.w);
    case IN: return a * b.w;
    case OUT: return a * (1 - b.w);
    case ATOP: return a * b.w + b * (1 - a.w);
    case XOR: return a * (1 - b.w) + b * (1 - a.w);
    case LIGHTER: return clamped(a + b);
    case ARITHMETIC: return clamped(s->numbers[0] * a * b + s->numbers[1] * a + s->numbers[2] * b + s->numbers[3]);
  }
  return a;
}
static Four through(const float *m, Four p) {
  Four c = p.w > 0 ? p / p.w : (Four)0;
  c.w = p.w;
  float r = m[0] * c.z + m[1] * c.y + m[2] * c.x + m[3] * c.w + m[4], g = m[5] * c.z + m[6] * c.y + m[7] * c.x + m[8] * c.w + m[9];
  float b = m[10] * c.z + m[11] * c.y + m[12] * c.x + m[13] * c.w + m[14], a = m[15] * c.z + m[16] * c.y + m[17] * c.x + m[18] * c.w + m[19];
  a = fminf(1, fmaxf(0, a));
  return (Four){fminf(1, fmaxf(0, b)) * a, fminf(1, fmaxf(0, g)) * a, fminf(1, fmaxf(0, r)) * a, a};
}
static float curved(const Curve *c, float v) {
  switch (c->kind) {
    case 1: {
      if (c->count == 1) return c->table[0];
      float at = v * (float)(c->count - 1);
      int32_t k = (int32_t)fminf(at, (float)(c->count - 2));
      v = c->table[k] + (at - (float)k) * (c->table[k + 1] - c->table[k]);
      break;
    }
    case 2: v = c->table[(int32_t)fminf(v * (float)c->count, (float)(c->count - 1))]; break;
    case 3: v = c->at[0] * v + c->at[1]; break;
    case 4: v = c->at[0] * powf(v, c->at[1]) + c->at[2]; break;
    default: return v;
  }
  return v > 0 ? v < 1 ? v : 1 : 0;
}
static Four transferred(const Step *s, Four p) {
  float a = fminf(1, p.w), back = a > 0 ? 1 / a : 0;
  a = curved(&s->curves[3], a);
  return (Four){curved(&s->curves[2], fminf(1, p.x * back)) * a, curved(&s->curves[1], fminf(1, p.y * back)) * a, curved(&s->curves[0], fminf(1, p.z * back)) * a, a};
}

// ---- drawing

typedef struct { Svg *g; int32_t w, h; size_t count, bytes; Image source; Image results[MOST_STEPS]; } Work;

static Half *image_new(Work *k) {
  if (k->g->held + k->bytes > SVG_HELD || !svg_spend(k->g, (int64_t)k->count * 2)) return NULL;
  k->g->held += k->bytes;
  return aza_alloc(k->bytes);
}
static void image_end(Work *k, Half *at) {
  if (!at) return;
  free(at);
  k->g->held -= k->bytes;
}

// A copy of what goes into a step, in the light it works in.
static Half *taken(Work *k, int32_t which, bool linear) {
  const Image *from = which >= 0 ? &k->results[which] : &k->source;
  Half *to = from->at ? image_new(k) : NULL;
  if (!to) return NULL;
  for (size_t i = 0; i < k->count; i++) {
    Half p = from->at[i];
    if (which == SOURCE_ALPHA) to[i] = (Half){0, 0, 0, p.w};
    else to[i] = from->linear == linear ? p : __builtin_convertvector(bend(__builtin_convertvector(p, Four), linear), Half);
  }
  return to;
}

static void move(Work *k, Half *at, double dx, double dy) {
  int32_t x = (int32_t)lround(fmax(-1e6, fmin(1e6, dx))), y = (int32_t)lround(fmax(-1e6, fmin(1e6, dy)));
  if (!x && !y) return;
  if (abs(x) >= k->w || abs(y) >= k->h) {
    memset(at, 0, k->bytes);
    return;
  }
  size_t row = (size_t)k->w, some = row - (size_t)abs(x);
  for (int32_t i = 0; i < k->h; i++) {
    int32_t to = y > 0 ? k->h - 1 - i : i, from = to - y;
    Half *line = at + (size_t)to * row;
    if (from < 0 || from >= k->h) {
      memset(line, 0, row * sizeof *line);
      continue;
    }
    const Half *old = at + (size_t)from * row;
    memmove(line + (x > 0 ? x : 0), old + (x > 0 ? 0 : -x), some * sizeof *line);
    memset(x > 0 ? line : line + some, 0, (size_t)abs(x) * sizeof *line);
  }
}

static Four flood(const Step *s) {
  Four c = (Four){s->color.b, s->color.g, s->color.r, 1} * s->color.a;
  return s->linear ? bend(c, true) : c;
}

static bool step(Work *k, const Step *s, Half **out) {
  Half *a = NULL, *b = NULL;
  if (s->tag != S_FLOOD && s->tag != S_MERGE && !(a = taken(k, s->in, s->linear))) return false;
  switch (s->tag) {
    case S_BLUR: blur(a, k->w, k->h, s->x, s->y); break;
    case S_OFFSET: move(k, a, s->dx, s->dy); break;
    case S_MATRIX: for (size_t i = 0; i < k->count; i++) a[i] = __builtin_convertvector(through(s->numbers, __builtin_convertvector(a[i], Four)), Half); break;
    case S_TRANSFER: for (size_t i = 0; i < k->count; i++) a[i] = __builtin_convertvector(transferred(s, __builtin_convertvector(a[i], Four)), Half); break;
    case S_FLOOD: {
      if (!(a = image_new(k))) return false;
      Half c = __builtin_convertvector(flood(s), Half);
      for (size_t i = 0; i < k->count; i++) a[i] = c;
      break;
    }
    case S_MERGE:
      if (!(a = image_new(k))) return false;
      for (int32_t n = 0; n < s->merges; n++) {
        if (!(b = taken(k, s->merged[n], s->linear))) return image_end(k, a), false;
        for (size_t i = 0; i < k->count; i++) {
          Four over = __builtin_convertvector(b[i], Four);
          a[i] = __builtin_convertvector(over + __builtin_convertvector(a[i], Four) * (1 - over.w), Half);
        }
        image_end(k, b);
      }
      break;
    case S_SHADOW: {
      if (!(b = taken(k, s->in, s->linear))) return image_end(k, a), false;
      move(k, b, s->dx, s->dy);
      blur(b, k->w, k->h, s->x, s->y);
      Four c = flood(s);
      for (size_t i = 0; i < k->count; i++) {
        Four over = __builtin_convertvector(a[i], Four);
        a[i] = __builtin_convertvector(over + c * (float)b[i].w * (1 - over.w), Half);
      }
      image_end(k, b);
      break;
    }
    default:                                                    // two together
      if (!(b = taken(k, s->in2, s->linear))) return image_end(k, a), false;
      for (size_t i = 0; i < k->count; i++) {
        Four over = __builtin_convertvector(a[i], Four), under = __builtin_convertvector(b[i], Four);
        a[i] = __builtin_convertvector(s->tag == S_BLEND ? mix((Mix)s->how, over, under) : composed(s, over, under), Half);
      }
      image_end(k, b);
  }
  *out = a;
  return true;
}

static void only_in(Work *k, Half *at, CGRect r, const Layer *l) {   // nothing of it is seen elsewhere
  int32_t x0 = (int32_t)fmax(0, fmin(k->w, CGRectGetMinX(r) - l->x)), x1 = (int32_t)fmax(x0, fmin(k->w, CGRectGetMaxX(r) - l->x));
  int32_t y0 = (int32_t)fmax(0, fmin(k->h, CGRectGetMinY(r) - l->y)), y1 = (int32_t)fmax(y0, fmin(k->h, CGRectGetMaxY(r) - l->y));
  for (int32_t y = 0; y < k->h; y++) {
    Half *line = at + (size_t)y * (size_t)k->w;
    if (y < y0 || y >= y1) memset(line, 0, (size_t)k->w * sizeof *line);
    else memset(line, 0, (size_t)x0 * sizeof *line), memset(line + x1, 0, (size_t)(k->w - x1) * sizeof *line);
  }
}

void svg_filter_draw(Svg *g, AzaStr filter, const State *s, CGRect box, CGRect region, Layer *l) {
  static dispatch_once_t once;
  dispatch_once_f(&once, NULL, light);
  Step *steps = AZA_ARRAY(Step, MOST_STEPS);
  CGRect unused;
  int32_t count = read_steps(g, filter, s, box, steps, &unused);
  Work *k = AZA_NEW(Work);
  *k = (Work){.g = g, .w = l->w, .h = l->h, .count = (size_t)l->w * (size_t)l->h};
  k->bytes = k->count * sizeof(Half);
  bool good = count >= 0 && (k->source.at = image_new(k));
  for (int32_t y = 0; good && y < l->h; y++) for (int32_t x = 0; x < l->w; x++) {
    Byte4 p;
    memcpy(&p, l->pixels + (size_t)y * l->stride + (size_t)x * 4, 4);
    k->source.at[(size_t)y * (size_t)l->w + (size_t)x] = __builtin_convertvector(__builtin_convertvector(p, Four) / 255, Half);
  }
  if (good) only_in(k, k->source.at, region, l);
  for (int32_t i = 0; good && i < count; i++) {
    const Step *now = &steps[i];
    good = svg_spend(g, (int64_t)k->count * 8) && step(k, now, &k->results[i].at);
    if (!good) break;
    k->results[i].linear = now->linear;
    only_in(k, k->results[i].at, now->only, l);
    for (int32_t old = 0; old < i; old++) {                     // what nothing after this asks for
      bool asked = false;
      for (int32_t n = i + 1; n < count; n++) {
        asked |= steps[n].in == old || steps[n].in2 == old;
        for (int32_t m = 0; m < steps[n].merges; m++) asked |= steps[n].merged[m] == old;
      }
      if (!asked) image_end(k, k->results[old].at), k->results[old].at = NULL;
    }
  }
  if (good && !count) memset(l->pixels, 0, l->stride * (size_t)l->h);
  for (int32_t y = 0; good && count && y < l->h; y++) for (int32_t x = 0; x < l->w; x++) {
    const Image *last = &k->results[count - 1];
    Four p = clamped(__builtin_convertvector(last->at[(size_t)y * (size_t)l->w + (size_t)x], Four));
    Byte4 done = __builtin_convertvector((last->linear ? bend(p, false) : p) * 255 + .5f, Byte4);
    memcpy(l->pixels + (size_t)y * l->stride + (size_t)x * 4, &done, 4);
  }
  for (int32_t i = 0; i < count; i++) image_end(k, k->results[i].at);
  image_end(k, k->source.at);
  free(k);
  free(steps);
}
