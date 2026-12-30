// Text in a drawing. Its letters are gathered with every place that is said for one of them, shaped a stretch at a time (a stretch starts where a
// place is said), and then stand along a line, down a column or on a path.
#include "svg_inside.h"

#include "base/unicode.h"

#include <unicode/uchar.h>

#define MOST_UNITS 65536

typedef struct SvgFont {
  struct SvgFont *next;
  AzaStr family;
  Doc *doc;
  int32_t weight;
  bool italic;
  double size, times;                                           // the font is so many times as large as is asked for: very small ones have no numbers to go by
  CTFontRef font;
} SvgFont;

// ---- fonts

static CTFontDescriptorRef described(CFStringRef key, CFStringRef name, int32_t weight, bool italic) {   // NULL: there is none of that name
  static const double weights[] = {-.8, -.6, -.4, 0, .23, .3, .4, .56, .62};
  double heavy = weights[weight < 100 ? 0 : weight > 900 ? 8 : (weight + 50) / 100 - 1], slant = italic ? .07 : 0;
  CFNumberRef w = CFNumberCreate(NULL, kCFNumberDoubleType, &heavy), i = CFNumberCreate(NULL, kCFNumberDoubleType, &slant);
  const CFDictionaryKeyCallBacks *keys = &kCFTypeDictionaryKeyCallBacks;
  const CFDictionaryValueCallBacks *values = &kCFTypeDictionaryValueCallBacks;
  CFDictionaryRef traits = CFDictionaryCreate(NULL, (const void *[]){kCTFontWeightTrait, kCTFontSlantTrait}, (const void *[]){w, i}, 2, keys, values);
  bool plain = CFEqual(key, kCTFontNameAttribute);
  CFDictionaryRef all = CFDictionaryCreate(NULL, (const void *[]){key, kCTFontTraitsAttribute}, (const void *[]){name, traits}, plain ? 1 : 2, keys, values);
  CTFontDescriptorRef wanted = CTFontDescriptorCreateWithAttributes(all);
  CFSetRef must = CFSetCreate(NULL, (const void *[]){key}, 1, &kCFTypeSetCallBacks);
  CTFontDescriptorRef found = CTFontDescriptorCreateMatchingFontDescriptor(wanted, must);
  CFRelease(must);
  CFRelease(wanted);
  CFRelease(all);
  CFRelease(traits);
  CFRelease(w);
  CFRelease(i);
  return found;
}

static CTFontDescriptorRef from_book(Svg *g, AzaStr family, int32_t weight, bool italic) {
  const SvgFace *faces, *best = NULL;
  int32_t count = svg_faces(g->doc, &faces), least = INT32_MAX;
  for (int32_t i = 0; i < count; i++) {
    if (faces[i].family.length != family.length || strncasecmp(faces[i].family.at, family.at, family.length)) continue;
    int32_t off = abs(faces[i].weight - weight) + (faces[i].italic != italic ? 1000 : 0);
    if (off < least) least = off, best = &faces[i];
  }
  AzaBuf bytes = {0};
  CTFontDescriptorRef found = NULL;
  if (best && svg_file(g, best->address, best->folder, &bytes) && bytes.length) {
    CFDataRef data = CFDataCreate(NULL, (const UInt8 *)bytes.at, (CFIndex)bytes.length);
    found = CTFontManagerCreateFontDescriptorFromData(data);
    CFRelease(data);
    svg_spend(g, (int64_t)bytes.length / 8);
  }
  aza_free(&bytes);
  return found;
}

static CTFontDescriptorRef by_family(Svg *g, AzaStr families, int32_t weight, bool italic) {
  static const struct { const char *said, *is; } generic[] = {
    {"serif", "Times New Roman"}, {"sans-serif", "Helvetica"}, {"monospace", "Menlo"}, {"cursive", "Snell Roundhand"}, {"fantasy", "Papyrus"}, {"system-ui", "Helvetica Neue"},
    {"ui-sans-serif", "Helvetica Neue"}, {"ui-serif", "Times New Roman"}, {"ui-monospace", "Menlo"}, {"-apple-system", "Helvetica Neue"}};
  while (families.length) {
    size_t at = 0;
    char quote = 0;
    for (; at < families.length && (quote || families.at[at] != ','); at++) {
      char c = families.at[at];
      if (quote ? c == quote : c == '"' || c == '\'') quote = quote ? 0 : c;
    }
    AzaStr one = aza_trim(aza_upto(families, at));
    families = aza_from(families, at + 1);
    if (one.length > 1 && (*one.at == '"' || *one.at == '\'')) one = aza_trim((AzaStr){one.at + 1, one.length - 2});
    if (!one.length || one.length > 256) continue;
    CTFontDescriptorRef found = from_book(g, one, weight, italic);
    if (found) return found;
    for (size_t i = 0; i < sizeof generic / sizeof *generic; i++) if (svg_is(one, generic[i].said)) one = aza_str(generic[i].is);
    CFStringRef name = CFStringCreateWithBytes(NULL, (const UInt8 *)one.at, (CFIndex)one.length, kCFStringEncodingUTF8, false);
    if (name && *one.at != '.') {
      found = described(kCTFontFamilyNameAttribute, name, weight, italic);
      if (!found) found = described(kCTFontNameAttribute, name, weight, italic);
    }
    if (name) CFRelease(name);
    if (found) return found;
  }
  return described(kCTFontFamilyNameAttribute, CFSTR("Times New Roman"), weight, italic);
}

static SvgFont *font_of(Svg *g, const Inherited *s) {
  for (SvgFont *f = g->fonts; f; f = f->next) {
    if (f->doc == g->doc && f->size == s->size && f->weight == s->weight && f->italic == s->italic && aza_same(f->family, s->family)) return f;
  }
  SvgFont *f = AZA_PUT(&g->arena, SvgFont);
  *f = (SvgFont){g->fonts, s->family, g->doc, s->weight, s->italic, s->size, s->size < 4 || s->size > 1024 ? 64 / s->size : 1, NULL};
  CTFontDescriptorRef found = by_family(g, s->family, s->weight, s->italic);
  if (found) {
    f->font = CTFontCreateWithFontDescriptor(found, s->size * f->times, NULL);
    if (s->italic && f->font && !(CTFontGetSymbolicTraits(f->font) & kCTFontItalicTrait)) {   // it has no italic: leant over
      CFRelease(f->font);
      f->font = CTFontCreateWithFontDescriptor(found, s->size * f->times, &(CGAffineTransform){1, 0, .25, 1, 0, 0});
    }
    CFRelease(found);
  }
  if (!f->font) f->font = CTFontCreateWithName(CFSTR("Times New Roman"), s->size * f->times, NULL);
  svg_spend(g, 16384);
  return g->fonts = f;
}
void svg_text_end(Svg *g) {
  for (SvgFont *f = g->fonts; f; f = f->next) CFRelease(f->font);
}

// ---- gathering

typedef struct { State s; double shift; bool under, over, through; int32_t path; SvgFont *font; } Look;
typedef struct { CGPoint *points; double *at; int32_t count; double length, start; } Way;      // a path to stand on, in short lines
typedef struct { int32_t from, to; double length; bool letters; } Stretch;   // letters: they grow too, not only the room between them
typedef struct { double x, y, dx, dy, turned; int32_t look; } Placed;     // NAN: not said
typedef struct {
  uint16_t *units;
  Placed *placed;
  int32_t count, room;
  bool space;                                                   // the last one is a space, or it hasn't begun
  struct { Look **items; size_t count, room; } looks;
  struct { Way *items; size_t count, room; } ways;
  struct { Stretch *items; size_t count, room; } stretches;
} Gathered;

static void add_unit(Gathered *t, uint16_t unit, int32_t look) {
  if (t->count >= MOST_UNITS) return;
  if (t->count == t->room) {
    t->room = t->room ? t->room * 2 : 64;
    t->units = aza_grow(t->units, aza_times((size_t)t->room, sizeof *t->units));
    t->placed = aza_grow(t->placed, aza_times((size_t)t->room, sizeof *t->placed));
  }
  t->units[t->count] = unit;
  t->placed[t->count++] = (Placed){NAN, NAN, NAN, NAN, NAN, look};
}
static bool second_half(uint16_t unit) { return (unit & 0xFC00) == 0xDC00; }

static void say_places(Gathered *t, int32_t from, AzaStr list, const Measure *m, Along along, size_t field) {
  double n;
  for (int32_t i = from; i < t->count && list.length; i++) {
    if (second_half(t->units[i])) continue;
    AzaStr word = svg_word(&list);
    if (!word.length || !svg_length(word, m, along, &n)) return;
    double *at = (double *)(void *)((char *)&t->placed[i] + field);
    if (isnan(*at)) *at = n;
  }
}

static int32_t add_way(Svg *g, Gathered *t, const Values *v, const State *s) {
  Ref ref = svg_find(g, v->is[V_HREF]);
  if (ref.node < 0 || svg_tag(g, ref.doc, ref.node) != S_PATH) return -1;
  Values *own = svg_enter(g);
  if (!own) return -1;
  svg_values(g, ref.doc, ref.node, own);
  Path p = {0};
  svg_path(&p, own->is[V_D]);
  Measure m = svg_measure(s);
  bool good;
  CGAffineTransform by = svg_transform(own->is[V_TRANSFORM], &m, &good);
  AzaStr number = own->is[V_PATH_LENGTH];
  double said = 0;
  svg_number(&number, &said);
  svg_leave(g);
  int32_t way = -1;
  if (p.count > 1 && p.count < 65536 && svg_spend(g, (int64_t)p.count * 64)) {
    Way w = {.points = AZA_PUTS(&g->arena, CGPoint, p.count * 32), .at = AZA_PUTS(&g->arena, double, p.count * 32)};
    CGPoint at = CGPointApplyAffineTransform(p.items[0].a, by);
    w.points[w.count++] = at;
    for (size_t i = 1; i < p.count; i++) {
      const Segment *q = &p.items[i];
      CGPoint a = CGPointApplyAffineTransform(q->a, by), b = CGPointApplyAffineTransform(q->b, by), c = CGPointApplyAffineTransform(q->c, by);
      int32_t steps = q->kind == kCGPathElementAddCurveToPoint ? 32 : 1;
      CGPoint before = at, next = a;
      for (int32_t k = 1; k <= steps; k++) {
        if (steps > 1) next = svg_on_curve(at, a, b, c, k / 32.);
        double far = q->kind == kCGPathElementMoveToPoint ? 0 : hypot(next.x - before.x, next.y - before.y);
        w.length += far;
        w.at[w.count] = w.length;
        w.points[w.count++] = next;
        before = next;
      }
      at = before;
    }
    AzaStr offset = v->is[V_START_OFFSET];
    AzaStr trimmed = aza_trim(offset);
    if (trimmed.length && trimmed.at[trimmed.length - 1] == '%') w.start = svg_number(&trimmed, &w.start) ? w.start / 100 * w.length : 0;
    else w.start = svg_length_or(offset, &m, ALONG_BOTH, 0) * (said > 0 ? w.length / said : 1);
    AZA_PUSH(&t->ways, w);
    way = (int32_t)t->ways.count - 1;
  }
  free(p.items);
  return way;
}

static void decorate(Look *l, AzaStr lines) {
  for (AzaStr word; (word = svg_word(&lines)).length;) {
    l->under |= svg_is(word, "underline");
    l->over |= svg_is(word, "overline");
    l->through |= svg_is(word, "line-through");
  }
}

static void gather(Svg *g, Gathered *t, int32_t node, const Values *v, const Look *look) {
  const ReadMarkup *m = svg_markup(g->doc);
  int32_t from = t->count;
  Look *mine = AZA_PUT(&g->arena, Look);
  *mine = *look;
  AZA_PUSH(&t->looks, mine);
  int32_t number = (int32_t)t->looks.count - 1, small = number;
  if (mine->s.s.small_caps) {                                   // capitals, but smaller: few fonts have their own
    Look *less = AZA_PUT(&g->arena, Look);
    *less = *mine;
    less->s.s.size *= .8;
    AZA_PUSH(&t->looks, less);
    small++;
  }
  for (int32_t n = m->nodes[node].first; n >= 0 && t->count < MOST_UNITS && svg_spend(g, 16); n = m->nodes[n].next) {
    const ReadNode *at = &m->nodes[n];
    if (!at->name) {
      for (int32_t i = 0; i < at->count; i++) {
        uint16_t unit = m->units[at->start + i];
        bool gap = unit == ' ' || unit == '\t' || unit == '\n' || unit == '\r';
        if (gap && t->space && !mine->s.s.keep_spaces) continue;
        uint16_t large = small == number || (unit & 0xF800) == 0xD800 ? unit : (uint16_t)u_toupper(unit);
        add_unit(t, gap ? ' ' : large, large != unit ? small : number);
        t->space = gap;
      }
      continue;
    }
    SvgTag tag = svg_tag(g, g->doc, n);
    if (tag != S_TSPAN && tag != S_A && tag != S_TEXT_PATH) continue;
    Values *own = svg_enter(g);
    if (!own) return;
    svg_values(g, g->doc, n, own);
    if (!svg_is(own->is[V_DISPLAY], "none")) {
      Look next = *mine;
      uint8_t before = mine->s.s.baseline;
      svg_style(g, own, &mine->s, &next.s);
      if (!own->is[V_ALIGNMENT].length && !own->is[V_BASELINE].length) next.s.s.baseline = before;
      AzaStr shift = own->is[V_SHIFT];
      Measure of = {next.s.s.size, next.s.s.size, next.s.s.size};
      if (svg_is(shift, "super")) next.shift += mine->s.s.size * .4;
      else if (svg_is(shift, "sub")) next.shift -= mine->s.s.size * .2;
      else next.shift += svg_length_or(shift, &of, ALONG_Y, 0);
      decorate(&next, own->is[V_DECORATION]);
      if (tag != S_TEXT_PATH || (next.path = add_way(g, t, own, &next.s)) >= 0) gather(g, t, n, own, &next);
    }
    svg_leave(g);
  }
  Measure of = svg_measure(&mine->s);
  say_places(t, from, v->is[V_X], &of, ALONG_X, offsetof(Placed, x));
  say_places(t, from, v->is[V_Y], &of, ALONG_Y, offsetof(Placed, y));
  say_places(t, from, v->is[V_DX], &of, ALONG_X, offsetof(Placed, dx));
  say_places(t, from, v->is[V_DY], &of, ALONG_Y, offsetof(Placed, dy));
  AzaStr turns = v->is[V_ROTATE];
  double turned;
  bool any = svg_number(&turns, &turned);
  for (int32_t i = from; any && i < t->count; i++) {
    if (isnan(t->placed[i].turned)) t->placed[i].turned = turned;
    if (!second_half(t->units[i])) svg_number(&turns, &turned);   // the last one is for all that follow
  }
  double length = svg_length_or(v->is[V_TEXT_LENGTH], &of, ALONG_X, 0);
  if (length > 0 && t->count > from) AZA_PUSH(&t->stretches, ((Stretch){from, t->count, length, svg_is(v->is[V_LENGTH_ADJUST], "spacingAndGlyphs")}));
}

// ---- setting

typedef struct {
  CTFontRef font;
  CGGlyph glyph;
  int32_t look, chunk;
  CGAffineTransform at;
  double x, y, wide;
  bool plain;                                                   // on a straight line, where x, y is
} Glyph;
typedef struct { Glyph *items; size_t count, room; } Glyphs;

static double base_shift(const Look *l) {   // how far down the letters go
  CTFontRef f = l->font->font;
  double up = CTFontGetAscent(f), down = CTFontGetDescent(f), k = l->font->times, by = 0;
  switch ((Baseline)l->s.s.baseline) {
    case BASE_MIDDLE: by = CTFontGetXHeight(f) / 2; break;
    case BASE_CENTRAL: by = (up - down) / 2; break;
    case BASE_HANGING: by = up * .8; break;
    case BASE_TOP: by = up; break;
    case BASE_BOTTOM: by = -down; break;
    case BASE_MATH: by = up / 2; break;
    case BASE_AUTO: break;
  }
  return by / k - l->shift;
}

static bool on_way(const Way *w, double at, CGPoint *p, double *angle) {
  if (at < 0 || at > w->length || w->count < 2) return false;
  int32_t k;
  READ_PARTITION(k, w->count, i, w->at[i] < at);
  if (k == 0) k = 1;
  while (k < w->count - 1 && w->at[k] == w->at[k - 1]) k++;
  CGPoint a = w->points[k - 1], b = w->points[k];
  double part = w->at[k] - w->at[k - 1], f = part > 0 ? (at - w->at[k - 1]) / part : 0;
  *p = (CGPoint){a.x + (b.x - a.x) * f, a.y + (b.y - a.y) * f};
  *angle = atan2(b.y - a.y, b.x - a.x);
  return true;
}

static CFAttributedStringRef attributed(const Gathered *t, int32_t from, int32_t to) {
  CFStringRef text = CFStringCreateWithCharacters(NULL, t->units + from, to - from);
  CFMutableAttributedStringRef out = CFAttributedStringCreateMutable(NULL, 0);
  CFAttributedStringReplaceString(out, CFRangeMake(0, 0), text);
  CFRelease(text);
  CFAttributedStringBeginEditing(out);
  int32_t zero = 0;
  CFNumberRef none = CFNumberCreate(NULL, kCFNumberSInt32Type, &zero);
  for (int32_t i = from; i < to;) {
    int32_t end = i + 1;
    const Look *l = t->looks.items[t->placed[i].look];
    bool down = l->s.s.vertical, stands = false;
    for (; end <= to; end++) {   // alike ones; in a column, those that stand and those that lie apart
      bool now = false;
      if (down) {
        uint32_t c = t->units[end - 1];
        if ((c & 0xFC00) == 0xD800 && end < to) c = U16_GET_SUPPLEMENTARY(c, t->units[end]);
        else if (second_half((uint16_t)c)) c = 0;
        now = c ? u_getIntPropertyValue((UChar32)c, UCHAR_VERTICAL_ORIENTATION) != U_VO_ROTATED : stands;
        if (end - 1 == i) stands = now;
      }
      if (end - 1 > i && (t->placed[end - 1].look != t->placed[i].look || now != stands)) break;
    }
    CFRange r = {i - from, end - 1 - i};
    CFAttributedStringSetAttribute(out, r, kCTFontAttributeName, l->font->font);
    CFAttributedStringSetAttribute(out, r, kCTForegroundColorFromContextAttributeName, kCFBooleanTrue);
    if (l->s.s.letters != 0) CFAttributedStringSetAttribute(out, r, kCTLigatureAttributeName, none);
    if (stands) CFAttributedStringSetAttribute(out, r, kCTVerticalFormsAttributeName, kCFBooleanTrue);
    i = end - 1;
  }
  CFRelease(none);
  uint8_t way = t->looks.items[t->placed[from].look]->s.s.rtl ? 1 : 0;
  CTParagraphStyleSetting setting = {kCTParagraphStyleSpecifierBaseWritingDirection, sizeof way, &way};
  CTParagraphStyleRef style = CTParagraphStyleCreate(&setting, 1);
  CFAttributedStringSetAttribute(out, CFRangeMake(0, to - from), kCTParagraphStyleAttributeName, style);
  CFRelease(style);
  CFAttributedStringEndEditing(out);
  return out;
}

static void set(Svg *g, Gathered *t, int32_t from, int32_t to, CGPoint *pen, int32_t chunk, Glyphs *out) {
  const Look *first = t->looks.items[t->placed[from].look];
  bool down = first->s.s.vertical;
  const Way *way = first->path >= 0 ? &t->ways.items[first->path] : NULL;
  CFAttributedStringRef text = attributed(t, from, to);
  CTLineRef line = CTLineCreateWithAttributedString(text);
  CFRelease(text);
  svg_spend(g, 2048 + (to - from) * 64);
  double wide = 0, more = 0, off = 0, each = 0, grow = 1;       // more, off: what has been added along the line and across it
  int32_t letters = 0;
  for (int32_t i = from; i < to; i++) letters += !second_half(t->units[i]);
  size_t start = out->count;
  bool *seen = AZA_ARRAY(bool, to - from);
  CFArrayRef runs = CTLineGetGlyphRuns(line);
  for (int32_t pass = 0; pass < 2; pass++) {                    // the first only finds how long it comes out, where it is to be of a length
    const Stretch *stretch = NULL;
    for (size_t i = 0; i < t->stretches.count && !stretch; i++) if (t->stretches.items[i].from <= from && t->stretches.items[i].to >= to) stretch = &t->stretches.items[i];
    if (!pass && !stretch) continue;
    if (pass && stretch && wide > 0) {
      double share = (double)letters / fmax(1, stretch->to - stretch->from);   // one in several pieces is that long all together
      double length = to - from == stretch->to - stretch->from ? stretch->length : stretch->length * share;
      if (stretch->letters) grow = length / wide;
      else if (letters > 1) each = (length - wide) / (letters - 1);
    }
    out->count = start;
    memset(seen, 0, (size_t)(to - from) * sizeof *seen);
    more = off = 0;
    double along = 0;                                           // down a column we count ourselves
    bool begun = false;
    for (CFIndex r = 0; r < CFArrayGetCount(runs); r++) {
      CTRunRef run = CFArrayGetValueAtIndex(runs, r);
      CFIndex count = CTRunGetGlyphCount(run);
      if (!count) continue;
      CFDictionaryRef said = CTRunGetAttributes(run);
      CTFontRef font = CFDictionaryGetValue(said, kCTFontAttributeName);
      bool stands = CFDictionaryGetValue(said, kCTVerticalFormsAttributeName) == kCFBooleanTrue;
      CGGlyph *glyphs = malloc((size_t)count * sizeof *glyphs);
      CGPoint *at = malloc((size_t)count * sizeof *at);
      CGSize *steps = malloc((size_t)count * sizeof *steps), *moves = calloc((size_t)count, sizeof *moves);
      CFIndex *indices = malloc((size_t)count * sizeof *indices);
      CTRunGetGlyphs(run, CFRangeMake(0, 0), glyphs);
      CTRunGetPositions(run, CFRangeMake(0, 0), at);
      CTRunGetAdvances(run, CFRangeMake(0, 0), steps);
      CTRunGetStringIndices(run, CFRangeMake(0, 0), indices);
      if (stands) {
        CTFontGetVerticalTranslationsForGlyphs(font, glyphs, moves, count);
        CTFontGetAdvancesForGlyphs(font, kCTFontOrientationVertical, glyphs, steps, count);
      }
      for (CFIndex i = 0; i < count; i++) {
        int32_t unit = from + (int32_t)indices[i];
        if (unit < from || unit >= to) continue;
        const Placed *p = &t->placed[unit];
        const Look *l = t->looks.items[p->look];
        double k = 1 / l->font->times;
        if (!seen[unit - from]) {
          seen[unit - from] = true;
          if (begun) more += each + (isnan(down ? p->dy : p->dx) ? 0 : down ? p->dy : p->dx);
          begun = true;
          off += isnan(down ? p->dx : p->dy) ? 0 : down ? p->dx : p->dy;
        }
        if (down) at[i] = (CGPoint){along, 0}, along += steps[i].width;
        double x = (at[i].x * k + more) * grow, step = steps[i].width * k * grow, y = off + (down ? 0 : base_shift(l) - at[i].y * k);
        AZA_PUSH(out, ((Glyph){(CTFontRef)CFRetain(font), glyphs[i], p->look, chunk, CGAffineTransformIdentity, x, y, step, true}));
        Glyph *made = &out->items[out->count - 1];
        if (stands) {   // in its middle on the line, from its top
          made->at = CGAffineTransformMake(k, 0, 0, -k * grow, moves[i].width * k, -moves[i].height * k);
        } else if (down) {
          double middle = (CTFontGetAscent(font) - CTFontGetDescent(font)) / 2 * k;
          made->at = CGAffineTransformMake(0, k * grow, k, 0, -middle, 0);
        } else made->at = CGAffineTransformMake(k * grow, 0, 0, -k, 0, 0);
        if (!isnan(p->turned) && p->turned != 0) made->at = CGAffineTransformConcat(made->at, CGAffineTransformMakeRotation(p->turned * M_PI / 180));
        bool last = i + 1 == count || indices[i + 1] != indices[i];
        if (last) more += l->s.s.letters + (t->units[unit] == ' ' ? l->s.s.words : 0);
      }
      free(glyphs), free(at), free(steps), free(moves), free(indices);
    }
    wide = 0;
    for (size_t i = start; i < out->count; i++) wide = fmax(wide, out->items[i].x + out->items[i].wide);
    if (first->s.s.letters > 0 && out->count > start) wide += first->s.s.letters * grow;
    if (!pass) for (size_t i = start; i < out->count; i++) CFRelease(out->items[i].font);
  }
  free(seen);
  CFRelease(line);

  int32_t anchor = first->s.s.rtl ? 2 - first->s.s.anchor : first->s.s.anchor;
  const Placed *p = &t->placed[from];
  double ahead = isnan(down ? p->dy : p->dx) ? 0 : down ? p->dy : p->dx, back = anchor == 1 ? wide / 2 : anchor == 2 ? wide : 0;
  if (!isnan(p->x)) pen->x = p->x;
  if (!isnan(p->y)) pen->y = p->y;
  CGPoint origin = way ? (CGPoint){way->start + (isnan(p->x) ? 0 : p->x), 0} : *pen;
  if (down) origin.y += ahead - back;
  else origin.x += ahead - back;
  size_t kept = start;
  for (size_t i = start; i < out->count; i++) {
    Glyph made = out->items[i];
    CGPoint at = down ? (CGPoint){origin.x + made.y, origin.y + made.x} : (CGPoint){origin.x + made.x, origin.y + made.y};
    if (way) {
      CGPoint on;
      double angle;
      if (!on_way(way, at.x + made.wide / 2, &on, &angle)) {
        CFRelease(made.font);
        continue;
      }
      CGAffineTransform turn = CGAffineTransformConcat(CGAffineTransformMakeTranslation(-made.wide / 2, made.y), CGAffineTransformMakeRotation(angle));
      made.at = CGAffineTransformConcat(CGAffineTransformConcat(made.at, turn), CGAffineTransformMakeTranslation(on.x, on.y));
      made.plain = false;
    } else made.at = CGAffineTransformConcat(made.at, CGAffineTransformMakeTranslation(at.x, at.y));
    made.x = at.x, made.y = at.y;
    out->items[kept++] = made;
  }
  out->count = kept;
  if (way) *pen = way->points[way->count - 1];
  else if (down) pen->y = origin.y + wide, pen->x += off;
  else pen->x = origin.x + wide, pen->y += off;
}

// ---- painting

static void add_line(CGMutablePathRef to, const Glyphs *all, size_t from, size_t end, double y, double thick) {   // under, over or through some letters
  const Glyph *a = &all->items[from], *b = &all->items[end - 1];
  CGPathAddRect(to, NULL, CGRectMake(a->x, a->y + y - thick / 2, b->x + b->wide - a->x, thick));
}

static bool alike(const Glyph *a, const Glyph *b) { return a->font == b->font && !memcmp(&a->at, &b->at, offsetof(CGAffineTransform, tx)); }

static void paint(Svg *g, const Gathered *t, const Glyphs *all, CGRect box) {
  CGContextRef on = g->layer->on;
  for (size_t i = 0; i < all->count;) {
    size_t end = i + 1;
    while (end < all->count && all->items[end].look == all->items[i].look && all->items[end].chunk == all->items[i].chunk) end++;
    const Look *l = t->looks.items[all->items[i].look];
    const State *s = &l->s;
    CTFontRef font = l->font->font;
    double k = l->font->times, thick = fmax(CTFontGetUnderlineThickness(font) / k, s->s.size / 24);
    bool lines = all->items[i].plain && !s->s.vertical;
    if (lines && (l->under || l->over)) {
      CGMutablePathRef path = CGPathCreateMutable();
      if (l->under) add_line(path, all, i, end, -CTFontGetUnderlinePosition(font) / k + thick / 2, thick);
      if (l->over) add_line(path, all, i, end, -CTFontGetAscent(font) / k, thick);
      svg_paint_path(g, s, path, NULL, box, 1, false);
      CGPathRelease(path);
    }
    CGMutablePathRef path = CGPathCreateMutable();
    bool outlines = false, plain = !g->clipping && s->s.stroke.kind == PAINT_NONE && s->s.fill.kind == PAINT_COLOR;
    for (size_t n = i; n < end && svg_spend(g, 64); n++) {
      const Glyph *q = &all->items[n];
      bool colored = CTFontGetSymbolicTraits(q->font) & kCTFontTraitColorGlyphs;
      if (!plain && !colored) {   // painted as any other shape
        CGPathRef letter = CTFontCreatePathForGlyph(q->font, q->glyph, &q->at);
        if (letter) CGPathAddPath(path, NULL, letter), outlines = true;
        CGPathRelease(letter);
        continue;
      }
      if (s->s.hidden || g->clipping) continue;
      size_t next = n + 1;   // those that lie alike at once
      while (next < end && next - n < 256 && alike(q, &all->items[next])) next++;
      CGGlyph glyphs[256];
      CGPoint at[256];
      CGAffineTransform flat = {q->at.a, q->at.b, q->at.c, q->at.d, 0, 0}, back = CGAffineTransformInvert(flat);
      for (size_t m = n; m < next; m++) {
        glyphs[m - n] = all->items[m].glyph;
        at[m - n] = CGPointApplyAffineTransform((CGPoint){all->items[m].at.tx, all->items[m].at.ty}, back);
      }
      Color c = s->s.fill.current ? s->s.color : s->s.fill.color;
      if (s->s.fill.kind != PAINT_COLOR) c = (Color){0, 0, 0, 1};
      CGContextSaveGState(on);
      CGContextConcatCTM(on, s->at);
      CGContextSetFillColor(on, (const CGFloat[]){c.r, c.g, c.b, c.a * s->s.fill_opacity});
      if (colored) CGContextSetAlpha(on, c.a * s->s.fill_opacity);
      CGContextSetTextMatrix(on, flat);
      CTFontDrawGlyphs(q->font, glyphs, at, next - n, on);
      CGContextRestoreGState(on);
      svg_spend(g, (int64_t)(next - n) * 64);
      n = next - 1;
    }
    if (outlines) svg_paint_path(g, s, path, NULL, box, 1, false);
    CGPathRelease(path);
    if (lines && l->through) {
      path = CGPathCreateMutable();
      add_line(path, all, i, end, -CTFontGetXHeight(font) / k / 2, thick);
      svg_paint_path(g, s, path, NULL, box, 1, false);
      CGPathRelease(path);
    }
    i = end;
  }
}

void svg_text_draw(Svg *g, int32_t node, const State *s, Bounds *b) {
  Values *v = svg_enter(g);
  if (!v) return;
  svg_values(g, g->doc, node, v);
  Gathered t = {.space = true};
  Look look = {.s = *s, .path = -1};
  decorate(&look, v->is[V_DECORATION]);
  gather(g, &t, node, v, &look);
  if (t.count && t.space && t.units[t.count - 1] == ' ' && !s->s.keep_spaces) t.count--;
  bool fine = true;
  for (size_t i = 0; i < t.looks.count; i++) {
    Look *l = t.looks.items[i];
    fine &= isfinite(l->s.s.size) && l->s.s.size < 1e6;
    if (l->s.s.size > 1e-6 && fine) l->font = font_of(g, &l->s.s);
    else fine = false;
  }
  Glyphs all = {0};
  if (fine && t.count) {
    CGPoint pen = {0};
    int32_t from = 0, chunk = 0;
    for (int32_t i = 1; i <= t.count && svg_spend(g, 1); i++) {
      bool new_place = i == t.count || !isnan(t.placed[i].x) || !isnan(t.placed[i].y) || t.looks.items[t.placed[i].look]->path != t.looks.items[t.placed[i - 1].look]->path;
      if (!new_place) continue;
      set(g, &t, from, i, &pen, chunk++, &all);
      from = i;
    }
    CGRect box = CGRectNull;
    for (size_t i = 0; i < all.count; i++) {
      const Glyph *q = &all.items[i];
      const Look *l = t.looks.items[q->look];
      double k = l->font->times;
      CTFontRef font = l->font->font;
      CGRect cell = s->s.vertical ? CGRectMake(q->x - l->s.s.size / 2, q->y, l->s.s.size, q->wide)
        : q->plain ? CGRectMake(q->x, q->y - CTFontGetAscent(font) / k, q->wide, (CTFontGetAscent(font) + CTFontGetDescent(font)) / k)
        : CGRectApplyAffineTransform(CGRectMake(0, -CTFontGetDescent(font), q->wide * k, CTFontGetAscent(font) + CTFontGetDescent(font)), q->at);
      box = CGRectIsNull(box) ? cell : CGRectUnion(box, cell);
    }
    if (!CGRectIsNull(box)) {
      if (b) svg_bounds_add(b, s, box, s->s.size + s->s.width * 2);
      else paint(g, &t, &all, box);
    }
  }
  for (size_t i = 0; i < all.count; i++) CFRelease(all.items[i].font);
  free(all.items);
  free(t.units);
  free(t.placed);
  free(t.looks.items);
  free(t.ways.items);
  free(t.stretches.items);
  svg_leave(g);
}
