// What is written in a drawing, read: numbers and lengths, colours, transforms, paths, and the style sheets that say how its shapes look.
#include "svg_inside.h"

#include "base/unicode.h"

static bool white(char c) { return c == ' ' || (c >= '\t' && c <= '\r'); }
static char small(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }
static bool digit(char c) { return c >= '0' && c <= '9'; }
static AzaStr trimmed(AzaStr s) {
  while (s.length && white(*s.at)) s = aza_from(s, 1);
  while (s.length && white(s.at[s.length - 1])) s.length--;
  return s;
}
static bool same(AzaStr s, const char *word) {
  size_t length = strlen(word);
  return s.length == length && !strncasecmp(s.at ? s.at : "", word, length);
}
bool svg_is(AzaStr s, const char *word) { return same(trimmed(s), word); }
static bool begins(AzaStr s, const char *word) {
  size_t length = strlen(word);
  return s.length >= length && !strncasecmp(s.at, word, length);
}

// ---- numbers

static void skip_gap(AzaStr *s) {
  while (s->length && white(*s->at)) *s = aza_from(*s, 1);
  if (s->length && *s->at == ',') {
    *s = aza_from(*s, 1);
    while (s->length && white(*s->at)) *s = aza_from(*s, 1);
  }
}

bool svg_number(AzaStr *s, double *out) {
  static const double tens[] = {1, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8, 1e9, 1e10, 1e11, 1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18};
  AzaStr rest = *s;
  skip_gap(&rest);
  const char *p = rest.at, *end = p + rest.length;
  bool minus = false, any = false;
  if (p < end && (*p == '-' || *p == '+')) minus = *p++ == '-';
  uint64_t whole = 0;
  int32_t power = 0;
  for (; p < end && digit(*p); p++, any = true) {
    if (whole < 100000000000000000ull) whole = whole * 10 + (uint64_t)(*p - '0');
    else power++;
  }
  if (p < end && *p == '.') {
    const char *point = p++;
    for (; p < end && digit(*p); p++, any = true) if (whole < 100000000000000000ull) whole = whole * 10 + (uint64_t)(*p - '0'), power--;
    if (!any) p = point;
  }
  if (!any) return false;
  if (p < end && (*p == 'e' || *p == 'E')) {
    const char *q = p + 1;
    bool down = false;
    if (q < end && (*q == '-' || *q == '+')) down = *q++ == '-';
    if (q < end && digit(*q)) {
      int32_t e = 0;
      for (; q < end && digit(*q); q++) if (e < 4096) e = e * 10 + (*q - '0');
      power += down ? -e : e;
      p = q;
    }
  }
  double n = (double)whole;
  if (power < 0) n = power >= -18 ? n / tens[-power] : n * pow(10, power);
  else if (power > 0) n = power <= 18 ? n * tens[power] : n * pow(10, power);
  if (!isfinite(n)) return false;
  *out = minus ? -n : n;
  *s = aza_from(rest, (size_t)(p - rest.at));
  return true;
}

AzaStr svg_word(AzaStr *s) {
  skip_gap(s);
  size_t at = 0;
  int32_t inside = 0;
  char quote = 0;
  for (; at < s->length; at++) {
    char c = s->at[at];
    if (quote) quote = c == quote ? 0 : quote;
    else if (c == '"' || c == '\'') quote = c;
    else if (c == '(') inside++;
    else if (c == ')') inside--;
    else if (inside <= 0 && (white(c) || c == ',')) break;
  }
  AzaStr word = aza_upto(*s, at);
  *s = aza_from(*s, at);
  return word;
}

static bool in_units(double n, AzaStr unit, const Measure *m, Along along, double *out) {
  static const struct { const char *name; double times; } fixed[] = {
    {"px", 1}, {"pt", 96 / 72.}, {"mm", 96 / 25.4}, {"cm", 96 / 2.54}, {"in", 96}, {"pc", 16}, {"q", 96 / 101.6}, {"rem", 16}};
  if (!unit.length) *out = n;
  else if (same(unit, "%")) *out = n / 100 * (along == ALONG_X ? m->wide : along == ALONG_Y ? m->high : sqrt((m->wide * m->wide + m->high * m->high) / 2));
  else if (same(unit, "em")) *out = n * m->size;
  else if (same(unit, "ex") || same(unit, "ch")) *out = n * m->size / 2;
  else if (same(unit, "vw")) *out = n / 100 * m->wide;
  else if (same(unit, "vh")) *out = n / 100 * m->high;
  else {
    size_t i = 0;
    while (i < sizeof fixed / sizeof *fixed && !same(unit, fixed[i].name)) i++;
    if (i == sizeof fixed / sizeof *fixed) return false;
    *out = n * fixed[i].times;
  }
  return isfinite(*out);
}
static AzaStr unit_after(AzaStr *s) {
  size_t at = 0;
  while (at < s->length && ((small(s->at[at]) >= 'a' && small(s->at[at]) <= 'z') || s->at[at] == '%')) at++;
  AzaStr unit = aza_upto(*s, at);
  *s = aza_from(*s, at);
  return unit;
}
bool svg_length(AzaStr s, const Measure *m, Along along, double *out) {
  double n;
  s = trimmed(s);
  if (!s.length || !svg_number(&s, &n)) return false;
  AzaStr unit = unit_after(&s);
  return !s.length && in_units(n, unit, m, along, out);
}
double svg_length_or(AzaStr s, const Measure *m, Along along, double otherwise) {
  double n;
  return s.length && svg_length(s, m, along, &n) ? n : otherwise;
}

// ---- colours

typedef struct { const char *name; uint32_t rgb; } Named;
static const Named named[] = {
  {"aliceblue", 0xf0f8ff}, {"antiquewhite", 0xfaebd7}, {"aqua", 0x00ffff}, {"aquamarine", 0x7fffd4}, {"azure", 0xf0ffff}, {"beige", 0xf5f5dc}, {"bisque", 0xffe4c4},
  {"black", 0x000000}, {"blanchedalmond", 0xffebcd}, {"blue", 0x0000ff}, {"blueviolet", 0x8a2be2}, {"brown", 0xa52a2a}, {"burlywood", 0xdeb887}, {"cadetblue", 0x5f9ea0},
  {"chartreuse", 0x7fff00}, {"chocolate", 0xd2691e}, {"coral", 0xff7f50}, {"cornflowerblue", 0x6495ed}, {"cornsilk", 0xfff8dc}, {"crimson", 0xdc143c}, {"cyan", 0x00ffff},
  {"darkblue", 0x00008b}, {"darkcyan", 0x008b8b}, {"darkgoldenrod", 0xb8860b}, {"darkgray", 0xa9a9a9}, {"darkgreen", 0x006400}, {"darkgrey", 0xa9a9a9},
  {"darkkhaki", 0xbdb76b}, {"darkmagenta", 0x8b008b}, {"darkolivegreen", 0x556b2f}, {"darkorange", 0xff8c00}, {"darkorchid", 0x9932cc}, {"darkred", 0x8b0000},
  {"darksalmon", 0xe9967a}, {"darkseagreen", 0x8fbc8f}, {"darkslateblue", 0x483d8b}, {"darkslategray", 0x2f4f4f}, {"darkslategrey", 0x2f4f4f}, {"darkturquoise", 0x00ced1},
  {"darkviolet", 0x9400d3}, {"deeppink", 0xff1493}, {"deepskyblue", 0x00bfff}, {"dimgray", 0x696969}, {"dimgrey", 0x696969}, {"dodgerblue", 0x1e90ff},
  {"firebrick", 0xb22222}, {"floralwhite", 0xfffaf0}, {"forestgreen", 0x228b22}, {"fuchsia", 0xff00ff}, {"gainsboro", 0xdcdcdc}, {"ghostwhite", 0xf8f8ff},
  {"gold", 0xffd700}, {"goldenrod", 0xdaa520}, {"gray", 0x808080}, {"green", 0x008000}, {"greenyellow", 0xadff2f}, {"grey", 0x808080}, {"honeydew", 0xf0fff0},
  {"hotpink", 0xff69b4}, {"indianred", 0xcd5c5c}, {"indigo", 0x4b0082}, {"ivory", 0xfffff0}, {"khaki", 0xf0e68c}, {"lavender", 0xe6e6fa}, {"lavenderblush", 0xfff0f5},
  {"lawngreen", 0x7cfc00}, {"lemonchiffon", 0xfffacd}, {"lightblue", 0xadd8e6}, {"lightcoral", 0xf08080}, {"lightcyan", 0xe0ffff}, {"lightgoldenrodyellow", 0xfafad2},
  {"lightgray", 0xd3d3d3}, {"lightgreen", 0x90ee90}, {"lightgrey", 0xd3d3d3}, {"lightpink", 0xffb6c1}, {"lightsalmon", 0xffa07a}, {"lightseagreen", 0x20b2aa},
  {"lightskyblue", 0x87cefa}, {"lightslategray", 0x778899}, {"lightslategrey", 0x778899}, {"lightsteelblue", 0xb0c4de}, {"lightyellow", 0xffffe0}, {"lime", 0x00ff00},
  {"limegreen", 0x32cd32}, {"linen", 0xfaf0e6}, {"magenta", 0xff00ff}, {"maroon", 0x800000}, {"mediumaquamarine", 0x66cdaa}, {"mediumblue", 0x0000cd},
  {"mediumorchid", 0xba55d3}, {"mediumpurple", 0x9370db}, {"mediumseagreen", 0x3cb371}, {"mediumslateblue", 0x7b68ee}, {"mediumspringgreen", 0x00fa9a},
  {"mediumturquoise", 0x48d1cc}, {"mediumvioletred", 0xc71585}, {"midnightblue", 0x191970}, {"mintcream", 0xf5fffa}, {"mistyrose", 0xffe4e1}, {"moccasin", 0xffe4b5},
  {"navajowhite", 0xffdead}, {"navy", 0x000080}, {"oldlace", 0xfdf5e6}, {"olive", 0x808000}, {"olivedrab", 0x6b8e23}, {"orange", 0xffa500}, {"orangered", 0xff4500},
  {"orchid", 0xda70d6}, {"palegoldenrod", 0xeee8aa}, {"palegreen", 0x98fb98}, {"paleturquoise", 0xafeeee}, {"palevioletred", 0xdb7093}, {"papayawhip", 0xffefd5},
  {"peachpuff", 0xffdab9}, {"peru", 0xcd853f}, {"pink", 0xffc0cb}, {"plum", 0xdda0dd}, {"powderblue", 0xb0e0e6}, {"purple", 0x800080}, {"rebeccapurple", 0x663399},
  {"red", 0xff0000}, {"rosybrown", 0xbc8f8f}, {"royalblue", 0x4169e1}, {"saddlebrown", 0x8b4513}, {"salmon", 0xfa8072}, {"sandybrown", 0xf4a460}, {"seagreen", 0x2e8b57},
  {"seashell", 0xfff5ee}, {"sienna", 0xa0522d}, {"silver", 0xc0c0c0}, {"skyblue", 0x87ceeb}, {"slateblue", 0x6a5acd}, {"slategray", 0x708090}, {"slategrey", 0x708090},
  {"snow", 0xfffafa}, {"springgreen", 0x00ff7f}, {"steelblue", 0x4682b4}, {"tan", 0xd2b48c}, {"teal", 0x008080}, {"thistle", 0xd8bfd8}, {"tomato", 0xff6347},
  {"turquoise", 0x40e0d0}, {"violet", 0xee82ee}, {"wheat", 0xf5deb3}, {"white", 0xffffff}, {"whitesmoke", 0xf5f5f5}, {"yellow", 0xffff00}, {"yellowgreen", 0x9acd32}};

static float unit(double n) { return n > 0 ? n < 1 ? (float)n : 1 : 0; }

bool svg_color(AzaStr s, Color current, Color *out) {
  s = trimmed(s);
  if (!s.length) return false;
  if (*s.at == '#') {
    uint32_t v = 0, count = 0;
    for (size_t i = 1; i < s.length && isxdigit((uint8_t)s.at[i]); i++, count++) v = v << 4 | (uint32_t)(digit(s.at[i]) ? s.at[i] - '0' : small(s.at[i]) - 'a' + 10);
    if (count + 1 < s.length && !white(s.at[count + 1])) return false;
    if (count == 3 || count == 4) {
      if (count == 3) v = v << 4 | 15;
      v = (v >> 12 & 15) * 0x11000000 | (v >> 8 & 15) * 0x110000 | (v >> 4 & 15) * 0x1100 | (v & 15) * 0x11;
    } else if (count == 6) v = v << 8 | 255;
    else if (count != 8) return false;
    *out = (Color){(float)(v >> 24) / 255, (float)(v >> 16 & 255) / 255, (float)(v >> 8 & 255) / 255, (float)(v & 255) / 255};
    return true;
  }
  bool rgb = begins(s, "rgb(") || begins(s, "rgba("), hsl = begins(s, "hsl(") || begins(s, "hsla(");
  if (rgb || hsl) {
    s = aza_from(s, (size_t)((const char *)memchr(s.at, '(', s.length) - s.at) + 1);
    double n[4] = {0, 0, 0, 1};
    for (int32_t i = 0; i < 4; i++) {
      while (i == 3 && s.length && (white(*s.at) || *s.at == '/')) s = aza_from(s, 1);
      if (!svg_number(&s, &n[i])) {
        if (i == 3) break;
        return false;
      }
      AzaStr of = unit_after(&s);
      if (same(of, "%")) n[i] = n[i] / 100 * (rgb && i < 3 ? 255 : 1);
      else if (hsl && !i) n[i] *= same(of, "rad") ? 180 / M_PI : same(of, "turn") ? 360 : same(of, "grad") ? .9 : 1;
      else if (hsl && i < 3) n[i] /= 100;
    }
    if (rgb) *out = (Color){unit(n[0] / 255), unit(n[1] / 255), unit(n[2] / 255), unit(n[3])};
    else {
      double turn = n[0] / 360 - floor(n[0] / 360), l = unit(n[2]), a = unit(n[1]) * fmin(l, 1 - l);
      float c[3];
      for (int32_t i = 0; i < 3; i++) {
        double k = fmod((i == 0 ? 0 : i == 1 ? 8 : 4) + turn * 12, 12);
        c[i] = unit(l - a * fmax(-1, fmin(fmin(k - 3, 9 - k), 1)));
      }
      *out = (Color){c[0], c[1], c[2], unit(n[3])};
    }
    return true;
  }
  AzaStr word = svg_word(&s);
  if (same(word, "currentcolor")) return *out = current, true;
  if (same(word, "transparent")) return *out = (Color){0}, true;
  char lower[24];
  if (word.length >= sizeof lower) return false;
  for (size_t i = 0; i < word.length; i++) lower[i] = small(word.at[i]);
  lower[word.length] = 0;
  size_t low = 0, high = sizeof named / sizeof *named;
  while (low < high) {
    size_t k = (low + high) / 2;
    int order = strcmp(named[k].name, lower);
    if (!order) return *out = (Color){(float)(named[k].rgb >> 16) / 255, (float)(named[k].rgb >> 8 & 255) / 255, (float)(named[k].rgb & 255) / 255, 1}, true;
    if (order < 0) low = k + 1;
    else high = k;
  }
  return false;
}

// ---- where things go

CGAffineTransform svg_transform(AzaStr s, const Measure *m, bool *good) {
  CGAffineTransform all = CGAffineTransformIdentity;
  *good = true;
  for (;;) {
    skip_gap(&s);
    if (!s.length || svg_is(s, "none")) return all;
    size_t at = 0;
    while (at < s.length && s.at[at] != '(') at++;
    AzaStr name = trimmed(aza_upto(s, at));
    s = aza_from(s, at + 1);
    double n[6] = {0};
    int32_t count = 0;
    for (; count < 6 && svg_number(&s, &n[count]); count++) {
      AzaStr of = unit_after(&s);
      bool across = same(name, "translate") ? count == 0 : same(name, "translatex");
      if (same(of, "rad")) n[count] *= 180 / M_PI;
      else if (same(of, "turn")) n[count] *= 360;
      else if (same(of, "grad")) n[count] *= .9;
      else if (of.length && !same(of, "deg") && !in_units(n[count], of, m, across ? ALONG_X : ALONG_Y, &n[count])) return *good = false, CGAffineTransformIdentity;
    }
    while (s.length && white(*s.at)) s = aza_from(s, 1);
    if (!s.length || *s.at != ')') return *good = false, CGAffineTransformIdentity;
    s = aza_from(s, 1);
    CGAffineTransform t = CGAffineTransformIdentity;
    if (same(name, "matrix") && count == 6) t = CGAffineTransformMake(n[0], n[1], n[2], n[3], n[4], n[5]);
    else if (same(name, "translate") && (count == 1 || count == 2)) t = CGAffineTransformMakeTranslation(n[0], n[1]);
    else if (same(name, "translatex") && count == 1) t = CGAffineTransformMakeTranslation(n[0], 0);
    else if (same(name, "translatey") && count == 1) t = CGAffineTransformMakeTranslation(0, n[0]);
    else if (same(name, "scale") && (count == 1 || count == 2)) t = CGAffineTransformMakeScale(n[0], count == 2 ? n[1] : n[0]);
    else if (same(name, "scalex") && count == 1) t = CGAffineTransformMakeScale(n[0], 1);
    else if (same(name, "scaley") && count == 1) t = CGAffineTransformMakeScale(1, n[0]);
    else if (same(name, "rotate") && (count == 1 || count == 3)) {
      t = CGAffineTransformMakeTranslation(-n[1], -n[2]);
      t = CGAffineTransformConcat(CGAffineTransformConcat(t, CGAffineTransformMakeRotation(n[0] * M_PI / 180)), CGAffineTransformMakeTranslation(n[1], n[2]));
    } else if ((same(name, "skewx") || same(name, "skew")) && count >= 1) t = CGAffineTransformMake(1, count == 2 ? tan(n[1] * M_PI / 180) : 0, tan(n[0] * M_PI / 180), 1, 0, 0);
    else if (same(name, "skewy") && count == 1) t = CGAffineTransformMake(1, tan(n[0] * M_PI / 180), 0, 1, 0, 0);
    else return *good = false, CGAffineTransformIdentity;
    all = CGAffineTransformConcat(t, all);
  }
}

ViewBox svg_view_box(AzaStr s) {
  ViewBox b = {0};
  b.is = svg_number(&s, &b.x) && svg_number(&s, &b.y) && svg_number(&s, &b.w) && svg_number(&s, &b.h) && b.w >= 0 && b.h >= 0;
  return b;
}

CGAffineTransform svg_fit(ViewBox box, AzaStr aspect, double w, double h, bool *slice) {
  AzaStr how = svg_word(&aspect);
  if (same(how, "defer")) how = svg_word(&aspect);
  *slice = same(svg_word(&aspect), "slice");
  double sx = w / box.w, sy = h / box.h, x = .5, y = .5;
  if (same(how, "none")) *slice = false;
  else {
    sx = sy = *slice ? fmax(sx, sy) : fmin(sx, sy);
    if (how.length == 8) {
      x = same(aza_upto(how, 4), "xmin") ? 0 : same(aza_upto(how, 4), "xmax") ? 1 : .5;
      y = same(aza_from(how, 4), "ymin") ? 0 : same(aza_from(how, 4), "ymax") ? 1 : .5;
    }
  }
  return CGAffineTransformMake(sx, 0, 0, sy, (w - box.w * sx) * x - box.x * sx, (h - box.h * sy) * y - box.y * sy);
}

// ---- paths

#define FAR 1e9
static CGPoint near(CGPoint p) { return (CGPoint){fmax(-FAR, fmin(FAR, p.x)), fmax(-FAR, fmin(FAR, p.y))}; }

void svg_add(Path *to, CGPathElementType kind, CGPoint a, CGPoint b, CGPoint c, bool corner) {
  AZA_PUSH(to, ((Segment){near(a), near(b), near(c), (uint8_t)kind, corner}));
}
CGPoint svg_end(const Segment *s) { return s->kind == kCGPathElementAddCurveToPoint ? s->c : s->a; }

static void arc(Path *to, CGPoint from, double rx, double ry, double turned, bool large, bool sweep, CGPoint end) {
  if (from.x == end.x && from.y == end.y) return;
  rx = fabs(rx), ry = fabs(ry);
  if (rx < 1e-12 || ry < 1e-12) return svg_add(to, kCGPathElementAddLineToPoint, end, CGPointZero, CGPointZero, true);
  double c = cos(turned * M_PI / 180), s = sin(turned * M_PI / 180), dx = (from.x - end.x) / 2, dy = (from.y - end.y) / 2;
  double x = (c * dx + s * dy) / rx, y = (-s * dx + c * dy) / ry, far = x * x + y * y;   // on a circle of 1
  if (far > 1) {   // too small to reach: as large as it has to be
    double more = sqrt(far);
    rx *= more, ry *= more, x /= more, y /= more, far = 1;
  }
  double k = sqrt(fmax(0, 1 / far - 1)) * (large == sweep ? -1 : 1), cx = k * y, cy = -k * x;
  double start = atan2(y - cy, x - cx), stop = atan2(-y - cy, -x - cx), turn = stop - start;
  if (sweep && turn < 0) turn += 2 * M_PI;
  if (!sweep && turn > 0) turn -= 2 * M_PI;
  int32_t count = (int32_t)fmax(1, ceil(fabs(turn) / (M_PI / 2) - 1e-9));
  double step = turn / count, reach = 4. / 3 * tan(step / 4);
  CGPoint middle = {(from.x + end.x) / 2, (from.y + end.y) / 2};
  CGAffineTransform t = {c * rx, s * rx, -s * ry, c * ry, middle.x, middle.y};
  for (int32_t i = 0; i < count; i++) {
    double a = start + step * i, b = a + step;
    CGPoint p = CGPointApplyAffineTransform((CGPoint){cx + cos(a) - reach * sin(a), cy + sin(a) + reach * cos(a)}, t);
    CGPoint q = CGPointApplyAffineTransform((CGPoint){cx + cos(b) + reach * sin(b), cy + sin(b) - reach * cos(b)}, t);
    CGPoint r = i + 1 == count ? end : CGPointApplyAffineTransform((CGPoint){cx + cos(b), cy + sin(b)}, t);
    svg_add(to, kCGPathElementAddCurveToPoint, p, q, r, i + 1 == count);
  }
}

static bool flag(AzaStr *s, double *out) {
  skip_gap(s);
  if (!s->length || (*s->at != '0' && *s->at != '1')) return false;
  *out = *s->at - '0';
  *s = aza_from(*s, 1);
  return true;
}

void svg_path(Path *to, AzaStr d) {
  CGPoint at = {0}, start = {0}, last = {0};   // last: the control point the next smooth curve mirrors
  char before = 0;
  for (;;) {
    while (d.length && white(*d.at)) d = aza_from(d, 1);
    if (!d.length) return;
    char command = *d.at, kind = small(command);
    d = aza_from(d, 1);
    if (!strchr("mlhvcsqtaz", kind) || !kind || (!before && kind != 'm')) return;
    bool by = command == kind;   // from where we are
    if (kind == 'z') {
      svg_add(to, kCGPathElementCloseSubpath, start, CGPointZero, CGPointZero, true);
      at = start;
      before = 'z';
      continue;
    }
    static const struct { char kind; int8_t count; } counts[] = {{'m', 2}, {'l', 2}, {'h', 1}, {'v', 1}, {'c', 6}, {'s', 4}, {'q', 4}, {'t', 2}, {'a', 7}};
    int32_t count = 0;
    for (size_t i = 0; i < 9; i++) if (counts[i].kind == kind) count = counts[i].count;
    for (bool first = true;; first = false) {
      double n[7];
      AzaStr rest = d;
      int32_t have = 0;
      while (have < count && (kind == 'a' && (have == 3 || have == 4) ? flag(&rest, &n[have]) : svg_number(&rest, &n[have]))) have++;
      if (have < count) {
        if (first) return;   // what follows makes no sense
        break;
      }
      d = rest;
      double ox = by ? at.x : 0, oy = by ? at.y : 0;
      if (before == 'z' && kind != 'm') svg_add(to, kCGPathElementMoveToPoint, at, CGPointZero, CGPointZero, false);
      CGPoint next = at;
      switch (kind) {
        case 'm': case 'l':
          next = (CGPoint){ox + n[0], oy + n[1]};
          svg_add(to, kind == 'm' && first ? kCGPathElementMoveToPoint : kCGPathElementAddLineToPoint, next, CGPointZero, CGPointZero, true);
          if (kind == 'm' && first) start = next;
          break;
        case 'h': case 'v':
          if (kind == 'h') next.x = ox + n[0];
          else next.y = oy + n[0];
          svg_add(to, kCGPathElementAddLineToPoint, next, CGPointZero, CGPointZero, true);
          break;
        case 'c': case 's': {
          CGPoint a = {at.x, at.y};
          if (kind == 'c') a = (CGPoint){ox + n[0], oy + n[1]};
          else if (before == 'c' || before == 's') a = (CGPoint){2 * at.x - last.x, 2 * at.y - last.y};
          const double *r = kind == 'c' ? n + 2 : n;
          last = (CGPoint){ox + r[0], oy + r[1]};
          next = (CGPoint){ox + r[2], oy + r[3]};
          svg_add(to, kCGPathElementAddCurveToPoint, a, last, next, true);
          break;
        }
        case 'q': case 't': {
          if (kind == 'q') last = (CGPoint){ox + n[0], oy + n[1]};
          else last = before == 'q' || before == 't' ? (CGPoint){2 * at.x - last.x, 2 * at.y - last.y} : at;
          next = kind == 'q' ? (CGPoint){ox + n[2], oy + n[3]} : (CGPoint){ox + n[0], oy + n[1]};
          CGPoint a = {at.x + (last.x - at.x) * 2 / 3, at.y + (last.y - at.y) * 2 / 3}, b = {next.x + (last.x - next.x) * 2 / 3, next.y + (last.y - next.y) * 2 / 3};
          svg_add(to, kCGPathElementAddCurveToPoint, a, b, next, true);
          break;
        }
        default:
          next = (CGPoint){ox + n[5], oy + n[6]};
          arc(to, at, n[0], n[1], n[2], n[3] > 0, n[4] > 0, next);
      }
      at = near(next);
      before = kind;
    }
  }
}

void svg_points(Path *to, AzaStr points, bool close) {
  CGPoint p;
  bool any = false;
  while (svg_number(&points, &p.x) && svg_number(&points, &p.y)) {
    svg_add(to, any ? kCGPathElementAddLineToPoint : kCGPathElementMoveToPoint, p, CGPointZero, CGPointZero, true);
    any = true;
  }
  if (any && close) svg_add(to, kCGPathElementCloseSubpath, to->items[0].a, CGPointZero, CGPointZero, true);
}

void svg_ellipse(Path *to, double cx, double cy, double rx, double ry) {
  const double k = .5522847498;
  svg_add(to, kCGPathElementMoveToPoint, (CGPoint){cx + rx, cy}, CGPointZero, CGPointZero, false);
  svg_add(to, kCGPathElementAddCurveToPoint, (CGPoint){cx + rx, cy + k * ry}, (CGPoint){cx + k * rx, cy + ry}, (CGPoint){cx, cy + ry}, false);
  svg_add(to, kCGPathElementAddCurveToPoint, (CGPoint){cx - k * rx, cy + ry}, (CGPoint){cx - rx, cy + k * ry}, (CGPoint){cx - rx, cy}, false);
  svg_add(to, kCGPathElementAddCurveToPoint, (CGPoint){cx - rx, cy - k * ry}, (CGPoint){cx - k * rx, cy - ry}, (CGPoint){cx, cy - ry}, false);
  svg_add(to, kCGPathElementAddCurveToPoint, (CGPoint){cx + k * rx, cy - ry}, (CGPoint){cx + rx, cy - k * ry}, (CGPoint){cx + rx, cy}, false);
  svg_add(to, kCGPathElementCloseSubpath, (CGPoint){cx + rx, cy}, CGPointZero, CGPointZero, false);
}

CGPoint svg_on_curve(CGPoint from, CGPoint a, CGPoint b, CGPoint to, double part) {
  double t = part, u = 1 - t, k0 = u * u * u, k1 = 3 * u * u * t, k2 = 3 * u * t * t, k3 = t * t * t;
  return (CGPoint){k0 * from.x + k1 * a.x + k2 * b.x + k3 * to.x, k0 * from.y + k1 * a.y + k2 * b.y + k3 * to.y};
}

CGMutablePathRef svg_cg_path(const Path *p) {
  CGMutablePathRef path = CGPathCreateMutable();
  for (size_t i = 0; i < p->count; i++) {
    const Segment *s = &p->items[i];
    bool ends = i + 1 == p->count || p->items[i + 1].kind == kCGPathElementMoveToPoint;
    if (ends && i && p->items[i - 1].kind == kCGPathElementMoveToPoint && s->kind != kCGPathElementMoveToPoint) {
      CGPoint from = p->items[i - 1].a, to = svg_end(s);
      if (from.x == to.x && from.y == to.y && s->kind != kCGPathElementAddCurveToPoint) {   // a dot: it has ends to draw, which lie as if it went to the right
        CGPathAddLineToPoint(path, NULL, to.x + fmax(1, fabs(to.x)) * 1e-5, to.y);
        continue;
      }
    }
    switch (s->kind) {
      case kCGPathElementMoveToPoint: CGPathMoveToPoint(path, NULL, s->a.x, s->a.y); break;
      case kCGPathElementAddLineToPoint: CGPathAddLineToPoint(path, NULL, s->a.x, s->a.y); break;
      case kCGPathElementAddCurveToPoint: CGPathAddCurveToPoint(path, NULL, s->a.x, s->a.y, s->b.x, s->b.y, s->c.x, s->c.y); break;
      default: CGPathCloseSubpath(path);
    }
  }
  return path;
}

// ---- names

typedef struct { int32_t number, tag, name; } Known;            // tag, name: from 1; 0 is none
#define KNOWN 1024

#define SVG_NAME(id, text, kind) text,
static const char *const name_texts[] = {SVG_NAMES(SVG_NAME)};
#undef SVG_NAME
#define SVG_NAME(id, text, kind) kind,
static const uint8_t name_kinds[] = {SVG_NAMES(SVG_NAME)};
#undef SVG_NAME
#define SVG_TAG(id, text) text,
static const char *const tag_texts[] = {SVG_TAGS(SVG_TAG)};
#undef SVG_TAG
_Static_assert((int)V_COUNT + (int)S_COUNT < KNOWN / 4, "room for every name");

static Known *known(const Svg *g, int32_t number) {
  Known *all = (Known *)(void *)g->names;
  uint32_t at = (uint32_t)number * 2654435761u >> 22;
  while (all[at].number && all[at].number != number + 1) at = (at + 1) % KNOWN;
  return &all[at];
}

// Those of the book's own table, looked up once: names are numbers there. HTML writes `viewBox` small.
void svg_names(Svg *g, ReadNames *names) {
  g->names = (int32_t *)(void *)AZA_PUTS(&g->arena, Known, KNOWN);
  for (int32_t i = 1; i < S_COUNT; i++) {
    int32_t number = read_name_known(names, aza_str(tag_texts[i]));
    if (number >= 0) *known(g, number) = (Known){number + 1, i, 0};
  }
  for (int32_t i = 0; i < V_COUNT; i++) {
    if (name_kinds[i] == 3) continue;
    char lower[32] = {0};
    for (size_t k = 0; name_texts[i][k]; k++) lower[k] = small(name_texts[i][k]);
    int32_t numbers[2] = {read_name_known(names, aza_str(name_texts[i])), read_name_known(names, aza_str(lower))};
    for (int32_t k = 0; k < 2; k++) {
      if (numbers[k] < 0) continue;
      Known *at = known(g, numbers[k]);
      at->number = numbers[k] + 1;
      at->name = i + 1;
    }
  }
}

// ---- style sheets

typedef struct {
  int32_t tag, id, classes[4];                                  // -1: any
  uint8_t class_count, left;                                    // left: how it stands to the part before it: ' ', '>', '+', '~', or 0 for the first
  bool first_child, last_child;
  AzaStr attribute, value;                                      // value .at NULL: only that it has one
} Part;
typedef struct { uint8_t name; bool important; AzaStr value; } Said;
typedef struct { int32_t part, parts, said, says, order, next; uint32_t weight; } Rule;
typedef struct { int32_t id, node; } Id;

struct Doc {
  const ReadMarkup *m;
  AzaStr folder, path;
  struct { Part *items; size_t count, room; } parts;
  struct { Said *items; size_t count, room; } said;
  struct { Rule *items; size_t count, room; } rules;
  struct { SvgFace *items; size_t count, room; } faces;
  int32_t buckets[256];
  Id *ids;
  uint32_t id_mask;
  bool ours;                                                    // `m` is let go of with it
};

const ReadMarkup *svg_markup(const Doc *doc) { return doc->m; }
AzaStr svg_folder(const Doc *doc) { return doc->folder; }
int32_t svg_faces(const Doc *doc, const SvgFace **out) { return *out = doc->faces.items, (int32_t)doc->faces.count; }

SvgTag svg_tag(const Svg *g, const Doc *doc, int32_t node) {
  int32_t name = doc->m->nodes[node].name;
  return name ? (SvgTag)known(g, name)->tag : S_NONE;
}

AzaStr svg_text(Svg *g, const ReadMarkup *m, int32_t node) {
  AzaBuf out = {0};
  int32_t end = read_inside_end(m, node);
  for (int32_t i = node + 1; i < end; i++) if (!m->nodes[i].name) read_add_utf16(&out, m->units + m->nodes[i].start, (size_t)m->nodes[i].count);
  AzaStr all = aza_put_str(&g->arena, aza_all(&out));
  aza_free(&out);
  return all;
}

static bool name_char(char c) { return digit(c) || (small(c) >= 'a' && small(c) <= 'z') || c == '-' || c == '_' || (c & 0x80); }
static AzaStr css_name(AzaStr *s) {
  size_t at = 0;
  while (at < s->length && name_char(s->at[at])) at++;
  AzaStr name = aza_upto(*s, at);
  *s = aza_from(*s, at);
  return name;
}
static AzaStr css_until(AzaStr *s, const char *ends) {   // up to one of `ends` outside quotes and brackets, which stays
  size_t at = 0;
  int32_t inside = 0;
  for (; at < s->length; at++) {
    char c = s->at[at];
    if (c == '\\') at++;
    else if (c == '"' || c == '\'') {
      const char *close = memchr(s->at + at + 1, c, s->length - at - 1);
      if (!close) at = s->length - 1;
      else at = (size_t)(close - s->at);
    } else if (!inside && strchr(ends, c)) break;
    else if (c == '(' || c == '[') inside++;
    else if ((c == ')' || c == ']') && inside) inside--;
  }
  AzaStr piece = aza_upto(*s, at);
  *s = aza_from(*s, at);
  return piece;
}
static AzaStr css_block(AzaStr *s) {   // from a `{` to its `}`; both are taken
  *s = aza_from(*s, 1);
  AzaStr whole = *s;
  for (int32_t deep = 1; s->length;) {
    css_until(s, "{}");
    if (!s->length) break;
    deep += *s->at == '{' ? 1 : -1;
    *s = aza_from(*s, 1);
    if (!deep) return aza_upto(whole, whole.length - s->length - 1);
  }
  return whole;
}
static AzaStr unquoted(AzaStr s) {
  s = trimmed(s);
  return s.length >= 2 && (*s.at == '"' || *s.at == '\'') && s.at[s.length - 1] == *s.at ? (AzaStr){s.at + 1, s.length - 2} : s;
}
static AzaStr address_in(AzaStr s) {   // of url(…)
  s = trimmed(s);
  if (!begins(s, "url(")) return AZA_NONE;
  s = aza_from(s, 4);
  AzaStr inside = css_until(&s, ")");
  return unquoted(inside);
}

static int32_t property(AzaStr name) {
  for (int32_t i = 0; i < V_COUNT; i++) if (name_kinds[i] && same(name, name_texts[i])) return i;
  return -1;
}

typedef struct { Values *to; uint32_t rank; Doc *doc; } Sayer;   // either says it of an element, or keeps it for a rule
static void say(Sayer *to, int32_t name, AzaStr value, bool important) {
  if (to->to) {
    uint32_t rank = to->rank | (important ? 1u << 31 : 0);
    if (rank < to->to->rank[name]) return;
    to->to->is[name] = value;
    to->to->rank[name] = rank;
  } else AZA_PUSH(&to->doc->said, ((Said){(uint8_t)name, important, value}));
}

// `font: italic bold 12px/1.4 serif`
static void say_font(Sayer *to, AzaStr value, bool important) {
  say(to, V_FONT_STYLE, AZA_STR("normal"), important);
  say(to, V_WEIGHT, AZA_STR("normal"), important);
  say(to, V_VARIANT, AZA_STR("normal"), important);
  for (;;) {
    AzaStr word = svg_word(&value);
    if (!word.length) return;
    if (same(word, "italic") || same(word, "oblique")) say(to, V_FONT_STYLE, word, important);
    else if (same(word, "small-caps")) say(to, V_VARIANT, word, important);
    else if (same(word, "bold") || same(word, "bolder") || same(word, "lighter") || (word.length == 3 && digit(*word.at) && aza_ends(word, AZA_STR("00")))) {
      say(to, V_WEIGHT, word, important);
    }
    else if (!same(word, "normal")) {
      const char *slash = memchr(word.at, '/', word.length);
      say(to, V_SIZE, slash ? aza_upto(word, (size_t)(slash - word.at)) : word, important);
      value = trimmed(value);
      if (value.length && *value.at == '/') value = aza_from(value, 1), svg_word(&value);
      if (trimmed(value).length) say(to, V_FAMILY, trimmed(value), important);
      return;
    }
  }
}

static void say_all(Sayer *to, AzaStr block) {
  while (block.length) {
    AzaStr one = css_until(&block, ";");
    block = aza_from(block, 1);
    AzaStr name = trimmed(css_until(&one, ":")), value = trimmed(aza_from(one, 1));
    if (!name.length || !value.length) continue;
    bool important = false;
    if (value.length > 10 && same(aza_from(value, value.length - 9), "important")) {
      AzaStr before = trimmed(aza_upto(value, value.length - 9));
      if (before.length && before.at[before.length - 1] == '!') important = true, value = trimmed(aza_upto(before, before.length - 1));
    }
    int32_t which = property(name);
    if (which < 0) continue;
    if (which == V_FONT) say_font(to, value, important);
    else if (which == V_MARKER) for (int32_t k = 0; k < 3; k++) say(to, V_MARKER_START + k, value, important);
    else say(to, which == V_DECORATION_LINE ? V_DECORATION : which, value, important);
  }
}

AzaStr svg_said(AzaStr style, const char *name) {
  AzaStr found = AZA_NONE;
  while (style.length) {
    AzaStr one = css_until(&style, ";");
    style = aza_from(style, 1);
    if (svg_is(css_until(&one, ":"), name)) found = trimmed(aza_from(one, 1));
  }
  return found;
}

static bool add_part(Doc *doc, AzaStr *s, uint8_t left, uint32_t *weight) {
  Part p = {.tag = -1, .id = -1, .left = left};
  bool any = false;
  for (; s->length; any = true) {
    char c = *s->at;
    if (c == '*') *s = aza_from(*s, 1);
    else if (c == '#' || c == '.') {
      *s = aza_from(*s, 1);
      AzaStr name = css_name(s);
      int32_t number = name.length ? read_name_known(doc->m->names, name) : -1;
      if (number < 0) return false;
      if (c == '#') p.id = number, *weight += 1 << 16;
      else if (p.class_count == 4) return false;
      else p.classes[p.class_count++] = number, *weight += 1 << 8;
    } else if (c == '[') {
      *s = aza_from(*s, 1);
      AzaStr inside = css_until(s, "]");
      if (!s->length) return false;
      *s = aza_from(*s, 1);
      p.attribute = trimmed(css_until(&inside, "="));
      if (inside.length) p.value = unquoted(aza_from(inside, 1));
      if (!p.attribute.length || !name_char(p.attribute.at[p.attribute.length - 1])) return false;
      *weight += 1 << 8;
    } else if (c == ':') {
      *s = aza_from(*s, 1);
      AzaStr name = css_name(s);
      if (same(name, "first-child")) p.first_child = true;
      else if (same(name, "last-child")) p.last_child = true;
      else if (!same(name, "link")) return false;   // of nothing else is it known whether it is so
      *weight += 1 << 8;
    } else if (name_char(c) && !any) {
      AzaBuf lower = {0};
      aza_add_lower(&lower, css_name(s));
      p.tag = read_name_known(doc->m->names, aza_all(&lower));
      aza_free(&lower);
      if (p.tag < 0) return false;
      *weight += 1;
    } else break;
  }
  AZA_PUSH(&doc->parts, p);
  return any;
}

static void add_rule(Doc *doc, AzaStr selector, int32_t said, int32_t says) {
  size_t from = doc->parts.count;
  uint32_t weight = 0;
  uint8_t left = 0;
  AzaStr s = trimmed(selector);
  while (s.length) {
    if (doc->parts.count - from == 32 || !add_part(doc, &s, left, &weight)) {
      doc->parts.count = from;
      return;
    }
    left = ' ';
    while (s.length && (white(*s.at) || *s.at == '>' || *s.at == '+' || *s.at == '~')) {
      if (!white(*s.at)) left = (uint8_t)*s.at;
      s = aza_from(s, 1);
    }
  }
  if (doc->parts.count == from) return;
  AZA_PUSH(&doc->rules, ((Rule){(int32_t)from, (int32_t)(doc->parts.count - from), said, says, (int32_t)doc->rules.count, -1, weight}));
}

static bool for_screens(AzaStr media) {
  if (!trimmed(media).length) return true;
  while (media.length) {
    AzaStr one = trimmed(css_until(&media, ","));
    media = aza_from(media, 1);
    if (begins(one, "only ")) one = trimmed(aza_from(one, 5));
    if (same(one, "all") || same(one, "screen")) return true;
  }
  return false;
}

static void add_face(Doc *doc, AzaStr block, AzaStr folder) {
  SvgFace f = {.weight = 400, .folder = folder};
  while (block.length) {
    AzaStr one = css_until(&block, ";");
    block = aza_from(block, 1);
    AzaStr name = trimmed(css_until(&one, ":")), value = trimmed(aza_from(one, 1));
    if (same(name, "font-family")) f.family = unquoted(value);
    else if (same(name, "font-weight")) f.weight = same(value, "bold") ? 700 : value.length && digit(*value.at) ? atoi(value.at) : 400;
    else if (same(name, "font-style")) f.italic = begins(value, "italic") || begins(value, "oblique");
    else if (same(name, "src")) {
      while (value.length && !f.address.length) {
        AzaStr source = css_until(&value, ",");
        value = aza_from(value, 1);
        f.address = address_in(source);
      }
    }
  }
  if (f.family.length && f.address.length) AZA_PUSH(&doc->faces, f);
}

static void add_sheet(Svg *g, Doc *doc, AzaStr css, AzaStr folder, int32_t deep);
static void add_sheet_at(Svg *g, Doc *doc, AzaStr address, AzaStr folder, int32_t deep) {
  AzaBuf bytes = {0}, text = {0};
  if (deep < 4 && address.length && svg_file(g, address, folder, &bytes)) {
    read_utf8(&text, aza_all(&bytes));
    AzaStr path = AZA_NONE, fragment;
    if (!begins(address, "data:")) read_resolve(&g->arena, address, folder, &path, &fragment);
    add_sheet(g, doc, aza_all(&text), aza_put_str(&g->arena, read_folder(path)), deep + 1);
  }
  aza_free(&bytes);
  aza_free(&text);
}

static void add_sheet(Svg *g, Doc *doc, AzaStr given, AzaStr folder, int32_t deep) {
  AzaBuf bare = {0};
  while (given.length) {   // without its comments
    const char *slash = memchr(given.at, '/', given.length);
    size_t at = slash ? (size_t)(slash - given.at) : given.length;
    aza_add(&bare, aza_upto(given, at));
    given = aza_from(given, at);
    if (aza_starts(given, AZA_STR("/*"))) {
      ptrdiff_t end = aza_find(aza_from(given, 2), AZA_STR("*/"));
      given = end < 0 ? AZA_NONE : aza_from(given, (size_t)end + 4);
      aza_add_byte(&bare, ' ');
    } else if (given.length) aza_add_byte(&bare, '/'), given = aza_from(given, 1);
  }
  AzaStr css = aza_put_str(&g->arena, aza_all(&bare));
  aza_free(&bare);
  int64_t work = (int64_t)css.length;
  while (css.length && svg_spend(g, work)) {
    work = 0;
    while (css.length && (white(*css.at) || *css.at == '}' || *css.at == ';')) css = aza_from(css, 1);
    if (begins(css, "<!--")) css = aza_from(css, 4);
    if (begins(css, "-->")) css = aza_from(css, 3);
    AzaStr head = trimmed(css_until(&css, "{;}"));
    bool block = css.length && *css.at == '{';
    if (!block) {
      if (begins(head, "@import")) {
        AzaStr rest = trimmed(aza_from(head, 7)), first = svg_word(&rest), address = address_in(first);
        if (for_screens(rest)) add_sheet_at(g, doc, address.at ? address : unquoted(first), folder, deep);
      }
      continue;
    }
    AzaStr inside = css_block(&css);
    if (head.length && *head.at == '@') {
      if (begins(head, "@font-face")) add_face(doc, inside, folder);
      else if (begins(head, "@media") && for_screens(aza_from(head, 6)) && deep < 4) add_sheet(g, doc, inside, folder, deep + 1);
      continue;
    }
    size_t said = doc->said.count;
    Sayer to = {.doc = doc};
    say_all(&to, inside);
    if (doc->said.count == said) continue;
    while (head.length) {
      AzaStr one = css_until(&head, ",");
      head = aza_from(head, 1);
      add_rule(doc, one, (int32_t)said, (int32_t)(doc->said.count - said));
    }
  }
}

static int by_weight(const void *a, const void *b) {
  const Rule *x = a, *y = b;
  return x->weight != y->weight ? (x->weight < y->weight ? -1 : 1) : (x->order > y->order) - (x->order < y->order);
}
static uint8_t bucket(int32_t kind, int32_t number) { return (uint8_t)(((uint32_t)number * 4 + (uint32_t)kind) * 2654435761u >> 24); }

void svg_docs_end(Svg *g) {
  for (int32_t i = 0; i < g->doc_count; i++) {
    Doc *doc = g->docs[i];
    free(doc->parts.items);
    free(doc->said.items);
    free(doc->rules.items);
    free(doc->faces.items);
    if (doc->ours) aza_snap_drop(doc->m);
  }
}

Doc *svg_doc(Svg *g, const ReadMarkup *m, AzaStr folder, AzaStr path) {
  if (g->doc_count == 8) return NULL;
  Doc *doc = AZA_PUT(&g->arena, Doc);
  *doc = (Doc){.m = m, .folder = aza_put_str(&g->arena, folder), .path = aza_put_str(&g->arena, path)};
  g->docs[g->doc_count++] = doc;
  for (int32_t i = 0; i < m->count; i++) {
    int32_t name = m->nodes[i].name;
    if (name == TAG_STYLE) {
      if (for_screens(read_attribute(m, i, "media"))) add_sheet(g, doc, svg_text(g, m, i), doc->folder, 0);
    } else if (name == TAG_LINK && svg_is(read_attribute(m, i, "rel"), "stylesheet") && for_screens(read_attribute(m, i, "media"))) {
      add_sheet_at(g, doc, read_attribute(m, i, "href"), doc->folder, 0);
    }
  }
  if (doc->rules.count) qsort(doc->rules.items, doc->rules.count, sizeof(Rule), by_weight);
  memset(doc->buckets, -1, sizeof doc->buckets);
  for (size_t i = 0; i < doc->rules.count; i++) {
    Rule *r = &doc->rules.items[i];
    const Part *last = &doc->parts.items[r->part + r->parts - 1];
    uint8_t at = last->id >= 0 ? bucket(1, last->id) : last->class_count ? bucket(2, last->classes[0]) : last->tag >= 0 ? bucket(3, last->tag) : bucket(0, 0);
    r->next = doc->buckets[at];
    doc->buckets[at] = (int32_t)i;
  }
  return doc;
}

static bool part_fits(const ReadMarkup *m, const Part *p, int32_t node) {
  const ReadNode *n = &m->nodes[node];
  if ((p->tag >= 0 && p->tag != n->name) || (p->id >= 0 && p->id != n->id)) return false;
  for (int32_t i = 0; i < p->class_count; i++) {
    int32_t k = 0;
    while (k < n->class_count && m->classes[n->classes + k] != p->classes[i]) k++;
    if (k == n->class_count) return false;
  }
  if (p->attribute.length) {
    char name[64];
    if (p->attribute.length >= sizeof name) return false;
    memcpy(name, p->attribute.at, p->attribute.length);
    name[p->attribute.length] = 0;
    AzaStr value = read_attribute(m, node, name);
    if (!value.at || (p->value.at && !aza_same(value, p->value))) return false;
  }
  if (p->first_child || p->last_child) {
    if (n->parent < 0) return false;
    int32_t work = 4096;
    if (p->first_child) {
      int32_t i = m->nodes[n->parent].first;
      while (i >= 0 && !m->nodes[i].name && work--) i = m->nodes[i].next;
      if (i != node) return false;
    }
    if (p->last_child) {
      int32_t i = n->next;
      while (i >= 0 && !m->nodes[i].name && work--) i = m->nodes[i].next;
      if (i >= 0) return false;
    }
  }
  return true;
}
static int32_t brother_before(const ReadMarkup *m, int32_t node, int32_t *work) {   // the element before it, or -1
  int32_t parent = m->nodes[node].parent, found = -1;
  if (parent < 0) return -1;
  for (int32_t i = m->nodes[parent].first; i >= 0 && i != node; i = m->nodes[i].next) {
    if (--*work < 0) return -1;
    if (m->nodes[i].name) found = i;
  }
  return found;
}
// Its last part fits already. The parts before it are looked for from there, and further on where one that fitted led nowhere.
static bool rule_fits(const ReadMarkup *m, const Part *parts, int32_t count, int32_t node, int32_t *work) {
  if (count == 1) return true;
  int32_t tried[32], k = count - 1, at = node;   // tried[k]: where part k stands
  tried[k] = node;
  for (;;) {
    char left = (char)parts[k].left;
    if (--*work < 0) return false;
    bool up = left == ' ' || left == '>';
    at = up ? m->nodes[at].parent : brother_before(m, at, work);
    while (at >= 0 && !part_fits(m, &parts[k - 1], at) && (left == ' ' || left == '~') && --*work >= 0) at = up ? m->nodes[at].parent : brother_before(m, at, work);
    if (at >= 0 && *work >= 0 && part_fits(m, &parts[k - 1], at)) {
      tried[--k] = at;
      if (!k) return true;
      continue;
    }
    do {   // the last one that may stand elsewhere
      if (++k >= count) return false;
      left = (char)parts[k].left;
    } while (left == '>' || left == '+');
    at = tried[k - 1];
  }
}

void svg_values(Svg *g, Doc *doc, int32_t node, Values *out) {
  const ReadMarkup *m = doc->m;
  const ReadNode *n = &m->nodes[node];
  memset(out, 0, sizeof *out);
  if (!n->name) return;                                         // text says nothing of itself
  for (int32_t i = 0; i < n->count; i++) {
    const ReadAttribute *a = &m->attributes[n->start + i];
    int32_t name = known(g, a->name)->name - 1;
    if (name >= 0 && (name != V_HREF || !out->is[name].length)) out->is[name] = a->value.at ? a->value : AZA_STR("");
  }
  if (doc->rules.count) {
    uint8_t in[4 + 16];
    int32_t count = 0, work = 4096;
    in[count++] = bucket(0, 0);
    in[count++] = bucket(3, n->name);
    if (n->id >= 0) in[count++] = bucket(1, n->id);
    for (int32_t i = 0; i < n->class_count && count < 20; i++) in[count++] = bucket(2, m->classes[n->classes + i]);
    for (int32_t i = 0; i < count; i++) {
      bool again = false;
      for (int32_t k = 0; k < i; k++) again |= in[k] == in[i];
      for (int32_t r = again ? -1 : doc->buckets[in[i]]; r >= 0; r = doc->rules.items[r].next) {
        const Rule *rule = &doc->rules.items[r];
        const Part *parts = &doc->parts.items[rule->part];
        g->left -= 4;
        if (!part_fits(m, &parts[rule->parts - 1], node) || !rule_fits(m, parts, rule->parts, node, &work)) continue;
        Sayer to = {.to = out, .rank = (uint32_t)r + 1};
        for (int32_t k = 0; k < rule->says; k++) {
          const Said *said = &doc->said.items[rule->said + k];
          say(&to, said->name, said->value, said->important);
        }
      }
    }
    svg_spend(g, (4096 - work) * 2);
  }
  if (out->is[V_STYLE].length) {
    Sayer to = {.to = out, .rank = 1 << 30};
    say_all(&to, out->is[V_STYLE]);
  }
}

// ---- links

Ref svg_find(Svg *g, AzaStr address) {
  Ref none = {g->doc, -1};
  AzaStr in = address_in(address);
  if (in.at) address = in;
  address = trimmed(address);
  const char *hash = address.length ? memchr(address.at, '#', address.length) : NULL;
  if (!hash) return none;
  AzaStr id = aza_from(address, (size_t)(hash - address.at) + 1), path = AZA_NONE, fragment = AZA_NONE;
  Doc *doc = g->doc;
  if (hash != address.at) {
    if (!g->book || begins(address, "data:")) return none;
    read_resolve(&g->arena, address, doc->folder, &path, &fragment);
    id = fragment;
    int32_t i = 0;
    while (i < g->doc_count && !aza_same(g->docs[i]->path, path)) i++;
    if (i < g->doc_count) doc = g->docs[i];
    else {
      AzaBuf bytes = {0};
      const ReadMarkup *m = g->doc_count < 8 && read_epub_file(g->book, path, DRAWING_BYTES, &bytes) ? read_markup(aza_all(&bytes), g->book->names, false) : NULL;
      aza_free(&bytes);
      if (!m) return none;
      doc = svg_doc(g, m, read_folder(path), path);
      doc->ours = true;
      svg_names(g, g->book->names);   // it may have said some for the first time
    }
  }
  if (!doc->ids) {
    uint32_t size = 16;
    int32_t count = 0;
    for (int32_t i = 0; i < doc->m->count; i++) count += doc->m->nodes[i].id >= 0;
    while (size < (uint32_t)count * 2) size *= 2;
    doc->ids = AZA_PUTS(&g->arena, Id, size);
    doc->id_mask = size - 1;
    for (int32_t i = 0; i < doc->m->count; i++) {
      int32_t name = doc->m->nodes[i].name ? doc->m->nodes[i].id : -1;
      if (name < 0) continue;
      uint32_t at = (uint32_t)name * 2654435761u & doc->id_mask;
      while (doc->ids[at].id && doc->ids[at].id != name + 1) at = (at + 1) & doc->id_mask;
      if (!doc->ids[at].id) doc->ids[at] = (Id){name + 1, i};   // the first of two that have the same
    }
    svg_spend(g, doc->m->count);
  }
  int32_t name = read_name_known(doc->m->names, id);
  if (name < 0) return none;
  for (uint32_t at = (uint32_t)name * 2654435761u & doc->id_mask; doc->ids[at].id; at = (at + 1) & doc->id_mask) {
    if (doc->ids[at].id == name + 1) return (Ref){doc, doc->ids[at].node};
  }
  return none;
}

bool svg_file(Svg *g, AzaStr address, AzaStr folder, AzaBuf *out) {
  address = trimmed(address);
  if (begins(address, "data:")) return picture_data(address, out);
  if (!g->book) return false;
  AzaStr path, fragment;
  read_resolve(&g->arena, address, folder, &path, &fragment);
  return path.length && read_epub_file(g->book, path, PICTURE_BYTES, out);
}

// ---- what an element looks like

static void read_paint(Svg *g, AzaStr s, Color current, Paint *out) {
  s = trimmed(s);
  Paint p = {.kind = PAINT_COLOR, .server = {.node = -1}};
  if (!s.length || same(s, "inherit")) return;
  if (begins(s, "url(")) {
    AzaStr address = svg_word(&s), rest = trimmed(s);
    p.server = svg_find(g, address);
    bool none = !rest.length || same(rest, "none") || !svg_color(rest, current, &p.color);
    if (p.server.node >= 0) p.kind = PAINT_SERVER;
    else if (none) p.kind = PAINT_NONE;
  } else if (same(s, "none")) p.kind = PAINT_NONE;
  else if (same(s, "context-fill")) p.kind = PAINT_FILL;
  else if (same(s, "context-stroke")) p.kind = PAINT_STROKE;
  else if (!svg_color(s, current, &p.color)) return;
  p.current = same(s, "currentcolor");
  *out = p;
}
static void read_share(AzaStr s, float *out) {   // 0.5 or 50%
  double n;
  s = trimmed(s);
  if (!s.length || !svg_number(&s, &n)) return;
  if (s.length && *s.at == '%') n /= 100;
  *out = unit(n);
}
static bool says(const Values *v, SvgName name) {
  AzaStr s = trimmed(v->is[name]);
  return s.length && !same(s, "inherit");
}

void svg_style(Svg *g, const Values *v, const State *up, State *out) {
  if (out != up) *out = *up;
  Inherited *s = &out->s;
  const Inherited *before = &up->s;
  Measure m = {before->size, up->wide, up->high};
  double n;
  if (says(v, V_SIZE)) {
    static const struct { const char *word; double size; } words[] = {
      {"xx-small", 9}, {"x-small", 10}, {"small", 13}, {"medium", 16}, {"large", 18}, {"x-large", 24}, {"xx-large", 32}, {"xxx-large", 48}};
    AzaStr size = trimmed(v->is[V_SIZE]);
    if (*size.at == '-') n = -1;
    else if (size.at[size.length - 1] == '%') {
      AzaStr rest = size;
      n = svg_number(&rest, &n) ? n / 100 * before->size : -1;
    } else if (!svg_length(size, &m, ALONG_BOTH, &n)) {
      n = same(size, "smaller") ? before->size / 1.2 : same(size, "larger") ? before->size * 1.2 : -1;
      for (size_t i = 0; i < 8; i++) if (same(size, words[i].word)) n = words[i].size;
    }
    if (n >= 0) s->size = n;
  }
  m.size = s->size;
  if (says(v, V_COLOR)) svg_color(v->is[V_COLOR], before->color, &s->color);
  if (says(v, V_FILL)) read_paint(g, v->is[V_FILL], s->color, &s->fill);
  if (says(v, V_STROKE)) read_paint(g, v->is[V_STROKE], s->color, &s->stroke);
  read_share(v->is[V_FILL_OPACITY], &s->fill_opacity);
  read_share(v->is[V_STROKE_OPACITY], &s->stroke_opacity);
  if (says(v, V_FILL_RULE)) s->fill_even = svg_is(v->is[V_FILL_RULE], "evenodd");
  if (says(v, V_CLIP_RULE)) s->clip_even = svg_is(v->is[V_CLIP_RULE], "evenodd");
  if (says(v, V_STROKE_WIDTH) && svg_length(v->is[V_STROKE_WIDTH], &m, ALONG_BOTH, &n) && n >= 0) s->width = n;
  if (says(v, V_CAP)) s->cap = svg_is(v->is[V_CAP], "round") ? kCGLineCapRound : svg_is(v->is[V_CAP], "square") ? kCGLineCapSquare : kCGLineCapButt;
  if (says(v, V_JOIN)) s->join = svg_is(v->is[V_JOIN], "round") ? kCGLineJoinRound : svg_is(v->is[V_JOIN], "bevel") ? kCGLineJoinBevel : kCGLineJoinMiter;
  AzaStr miter = v->is[V_MITER];
  if (says(v, V_MITER) && svg_number(&miter, &n) && n >= 1) s->miter = n;
  if (says(v, V_DASHES)) s->dashes = v->is[V_DASHES];
  if (says(v, V_DASH_OFFSET)) s->dash_offset = svg_length_or(v->is[V_DASH_OFFSET], &m, ALONG_BOTH, s->dash_offset);
  if (says(v, V_FAMILY)) s->family = v->is[V_FAMILY];
  if (says(v, V_WEIGHT)) {
    AzaStr w = trimmed(v->is[V_WEIGHT]);
    int32_t old = before->weight;
    if (same(w, "normal")) s->weight = 400;
    else if (same(w, "bold")) s->weight = 700;
    else if (same(w, "bolder")) s->weight = old < 350 ? 400 : old < 550 ? 700 : 900;
    else if (same(w, "lighter")) s->weight = old < 550 ? 100 : old < 750 ? 400 : 700;
    else if (svg_number(&w, &n) && n >= 1 && n <= 1000) s->weight = (int32_t)n;
  }
  if (says(v, V_FONT_STYLE)) s->italic = !svg_is(v->is[V_FONT_STYLE], "normal");
  if (says(v, V_VARIANT)) s->small_caps = svg_is(v->is[V_VARIANT], "small-caps");
  if (says(v, V_LETTERS)) s->letters = svg_length_or(v->is[V_LETTERS], &m, ALONG_BOTH, 0);
  if (says(v, V_WORDS)) s->words = svg_length_or(v->is[V_WORDS], &m, ALONG_BOTH, 0);
  if (says(v, V_ANCHOR)) s->anchor = svg_is(v->is[V_ANCHOR], "middle") ? 1 : svg_is(v->is[V_ANCHOR], "end") ? 2 : 0;
  if (says(v, V_WRITING)) {
    AzaStr w = trimmed(v->is[V_WRITING]);
    s->vertical = begins(w, "tb") || begins(w, "vertical");
  }
  if (says(v, V_DIRECTION)) s->rtl = svg_is(v->is[V_DIRECTION], "rtl");
  if (says(v, V_VISIBILITY)) s->hidden = !svg_is(v->is[V_VISIBILITY], "visible");
  for (int32_t k = 0; k < 3; k++) if (says(v, V_MARKER_START + k)) s->markers[k] = svg_is(v->is[V_MARKER_START + k], "none") ? AZA_NONE : v->is[V_MARKER_START + k];
  if (says(v, V_SPACE)) s->keep_spaces = svg_is(v->is[V_SPACE], "preserve");
  if (says(v, V_WHITE_SPACE)) s->keep_spaces = begins(trimmed(v->is[V_WHITE_SPACE]), "pre") && !svg_is(v->is[V_WHITE_SPACE], "pre-line");
  if (says(v, V_IMAGE_RENDERING)) {
    AzaStr how = v->is[V_IMAGE_RENDERING];
    s->pixels = svg_is(how, "pixelated") || svg_is(how, "optimizeSpeed") || svg_is(how, "crisp-edges");
  }
  if (says(v, V_FILTER_COLORS)) s->plain_filters = svg_is(v->is[V_FILTER_COLORS], "sRGB");
  if (says(v, V_ORDER)) {
    AzaStr words = v->is[V_ORDER];
    uint8_t order[6];
    int32_t count = 0;
    for (int32_t k = 0; k < 3; k++) {
      AzaStr word = svg_word(&words);
      if (same(word, "fill")) order[count++] = 0;
      else if (same(word, "stroke")) order[count++] = 1;
      else if (same(word, "markers")) order[count++] = 2;
    }
    for (uint8_t k = 0; k < 3; k++) order[count++] = k;
    int32_t kept = 0;
    for (int32_t i = 0; i < count && kept < 3; i++) {
      bool had = false;
      for (int32_t k = 0; k < kept; k++) had |= s->order[k] == order[i];
      if (!had) s->order[kept++] = order[i];
    }
  }
  if (says(v, V_BASELINE) || says(v, V_ALIGNMENT)) {
    static const struct { const char *word; Baseline is; } words[] = {
      {"middle", BASE_MIDDLE}, {"central", BASE_CENTRAL}, {"hanging", BASE_HANGING}, {"text-before-edge", BASE_TOP}, {"before-edge", BASE_TOP}, {"text-top", BASE_TOP},
      {"text-after-edge", BASE_BOTTOM}, {"after-edge", BASE_BOTTOM}, {"text-bottom", BASE_BOTTOM}, {"ideographic", BASE_BOTTOM}, {"mathematical", BASE_MATH}};
    AzaStr word = says(v, V_ALIGNMENT) && !svg_is(v->is[V_ALIGNMENT], "baseline") && !svg_is(v->is[V_ALIGNMENT], "auto") ? v->is[V_ALIGNMENT] : v->is[V_BASELINE];
    if (word.length) s->baseline = BASE_AUTO;
    for (size_t i = 0; i < sizeof words / sizeof *words; i++) if (svg_is(word, words[i].word)) s->baseline = (uint8_t)words[i].is;
  }
}
