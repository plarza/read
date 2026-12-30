// Letters into words, lines and the order they are read in. Letters that follow each other make stretches, a page is parted at its gutters and what crosses them, and
// what stands side by side in one part is a line. Everything is measured along the way text is written, so a page of turned or vertical text is a page like any other.
#include "pdf_inside.h"
#include "base/unicode.h"
#include <math.h>

typedef struct {
  float from, to, top, bottom, em;                              // along the line, and across it
  int32_t glyph;
  bool spaced;                                                  // there was a space before it
  uint8_t kind, level;
  int32_t rank;
} Item;
enum { NEUTRAL, LEFT, RIGHT, DIGIT, MARK };
typedef struct { float from, to, top, bottom, size; int32_t first, count, next; bool mixed; } Stretch;   // items in the order they were drawn; next: in the same row
typedef struct { float top, bottom, size; int32_t count, first; } Row;
typedef struct { int32_t from, to; } Part;
typedef struct {
  PdfLetters *l;
  float ux, uy;                                                 // along the line; across it is (-uy, ux)
  AZA_LIST(Item) items;
  AZA_LIST(Stretch) stretches;
  AZA_LIST(Row) rows;
  AZA_LIST(Item) line, seen;                                    // seen: from left to right, as they stand
  AZA_LIST(int32_t) order;                                      // a row's stretches
  AZA_LIST(uint16_t) units;
  AZA_LIST(ReadBox) boxes;
  AZA_LIST(bool) from_right;
  AZA_LIST(PdfLine) lines;
  float size;                                                   // of most of its letters
  bool backwards;                                               // most of it is read from the right
  int16_t way;
} Setting;

static const uint16_t *units_of(const Setting *s, const Item *i) { return s->l->units.items + s->l->glyphs.items[i->glyph].text; }
static uint32_t first_of(const PdfLetters *l, const PdfGlyph *g) { uint32_t c = 0; if (g->count) pdf_unicode(l->units.items + g->text, g->count, &c); return c; }
// Written without spaces, in squares.
static bool is_square(uint32_t c) {
  return (c >= 0x2e80 && c < 0xa4d0 && c != 0x3000) || (c >= 0xf900 && c < 0xfb00) || (c >= 0xfe30 && c < 0xfe50) || (c >= 0xff01 && c < 0xffa0) || (c >= 0x20000 && c < 0x32000);
}
static uint8_t kind_of(uint32_t c) {
  if (c < 0x80) return c >= '0' && c <= '9' ? DIGIT : (c | 32) >= 'a' && (c | 32) <= 'z' ? LEFT : NEUTRAL;
  if ((c >= 0x590 && c < 0x900) || (c >= 0xfb1d && c < 0xfe00) || (c >= 0xfe70 && c < 0xff00) || (c >= 0x10800 && c < 0x11000) || (c >= 0x1e800 && c < 0x1f000)) {
    if ((c >= 0x660 && c <= 0x66c) || (c >= 0x6f0 && c <= 0x6f9)) return DIGIT;
    return aza_is_mark(c) ? MARK : c == 0x60c || c == 0x61b || c == 0x61f || c == 0xfd3e || c == 0xfd3f ? NEUTRAL : RIGHT;
  }
  return aza_is_mark(c) ? MARK : aza_is_alphabetic(c) ? LEFT : NEUTRAL;
}

// ---- before anything else ---------------------------------------------------------------------------------------------------------------

// The same letter again in the same place, a hair off, is bold or a shadow: it is there once.
static void drop_twice(PdfLetters *l) {
  size_t room = 64;
  while (room < l->glyphs.count * 4) room *= 2;
  int32_t *table = aza_alloc_many(room, sizeof *table);         // from 1; by the letter and the square it is in, each square as wide as a letter may be off
  for (size_t k = 0; k < l->glyphs.count; k++) {
    PdfGlyph *g = &l->glyphs.items[k];
    if (!g->count) continue;
    float off = read_most(g->size * .1f, .25f), grain = 16;     // points: no letter worth reading is off by more than half of this
    int32_t x = (int32_t)floorf(g->x / grain), y = (int32_t)floorf(g->y / grain);
    // The square itself, and those it is near the edge of.
    int32_t left = g->x - (float)x * grain < off ? x - 1 : x, right = (float)(x + 1) * grain - g->x < off ? x + 1 : x;
    int32_t up = g->y - (float)y * grain < off ? y - 1 : y, down = (float)(y + 1) * grain - g->y < off ? y + 1 : y;
    uint16_t unit = l->units.items[g->text];
    for (int32_t j = up; j <= down && !g->gone; j++) for (int32_t i = left; i <= right && !g->gone; i++) {
      uint64_t key = ((uint64_t)(uint32_t)i << 32 | (uint32_t)j) * 0x9e3779b97f4a7c15u ^ unit * 0xff51afd7ed558ccdu;
      int32_t tries = 0;
      for (size_t at = (key ^ key >> 32) & (room - 1); table[at] && tries < 64; at = (at + 1) & (room - 1), tries++) {
        const PdfGlyph *o = &l->glyphs.items[table[at] - 1];
        if (o->count == g->count && o->way == g->way && fabsf(o->x - g->x) < off && fabsf(o->y - g->y) < off &&
            !memcmp(l->units.items + o->text, l->units.items + g->text, g->count * 2u)) { g->gone = true; break; }
      }
    }
    if (g->gone) continue;
    uint64_t key = ((uint64_t)(uint32_t)x << 32 | (uint32_t)y) * 0x9e3779b97f4a7c15u ^ unit * 0xff51afd7ed558ccdu;
    size_t at = (key ^ key >> 32) & (room - 1);
    int32_t tries = 0;
    while (table[at] && tries++ < 64) at = (at + 1) & (room - 1);
    if (!table[at]) table[at] = (int32_t)k + 1;
  }
  free(table);
}

// An accent drawn over its letter, before or after it: one character, as anyone would look for it.
static void join_accents(PdfLetters *l) {
  static const struct { uint16_t alone, over; } accents[] = {
    {'`', 0x300}, {0xb4, 0x301}, {0x2c6, 0x302}, {'^', 0x302}, {0x2dc, 0x303}, {'~', 0x303}, {0xaf, 0x304},
    {0x2d8, 0x306}, {0x2d9, 0x307}, {0xa8, 0x308}, {0x2da, 0x30a}, {0x2dd, 0x30b}, {0x2c7, 0x30c}, {0xb8, 0x327}, {0x2db, 0x328},
  };
  PdfGlyph *before = NULL;
  for (size_t k = 0; k < l->glyphs.count; k++) {
    PdfGlyph *g = &l->glyphs.items[k];
    if (g->gone || !g->count) continue;
    PdfGlyph *last = before;
    before = g;
    if (!last || last->way != g->way || last->count > 4 || g->count > 4) continue;
    uint16_t over = 0; bool after = true;
    for (int32_t both = 0; both < 2 && !over; both++) {
      const PdfGlyph *a = both ? last : g;
      uint32_t c = first_of(l, a);
      if (a->count == 1 && c >= 0x300 && c < 0x370 && !both) over = (uint16_t)c;
      for (size_t i = 0; a->count == 1 && i < sizeof accents / sizeof *accents && !over; i++) if (accents[i].alone == c) over = accents[i].over;
      after = !both;
    }
    if (!over) continue;
    PdfGlyph *letter = after ? last : g, *accent = after ? g : last;
    if (!aza_is_alphabetic(first_of(l, letter)) || hypotf(accent->x + accent->dx / 2 - letter->x - letter->dx / 2,
        accent->y + accent->dy / 2 - letter->y - letter->dy / 2) > letter->em * .3f) continue;
    CFMutableStringRef s = CFStringCreateMutable(NULL, 0);
    CFStringAppendCharacters(s, l->units.items + letter->text, letter->count);
    CFStringAppendCharacters(s, &over, 1);
    CFStringNormalize(s, kCFStringNormalizationFormC);
    CFIndex n = CFStringGetLength(s);
    if (n == letter->count) {
      CFStringGetCharacters(s, CFRangeMake(0, n), l->units.items + letter->text);
      accent->gone = true; before = letter;
    }
    CFRelease(s);
  }
}

// Letters that stand upright one under the other are vertical text, whatever their font calls itself.
static void find_vertical(PdfLetters *l) {
  int32_t run[2] = {-1, -1}, long_ = 0, before = -1;            // glyphs since `run[0]`
  size_t count = l->glyphs.count;
  for (size_t k = 0; k <= count; k++) {
    const PdfGlyph *g = k < count ? &l->glyphs.items[k] : NULL;
    if (g && (g->gone || !g->count)) continue;
    bool on = false;
    if (g && g->way == 0 && is_square(first_of(l, g)) && before >= 0) {
      const PdfGlyph *b = &l->glyphs.items[before];
      on = b->way == 0 && is_square(first_of(l, b)) && fabsf(b->x - g->x) < g->size * .6f && g->y - b->y > g->size * .4f && g->y - b->y < g->size * 1.6f &&
          fabsf(b->size - g->size) < g->size * .1f;
    }
    if (on) { if (!long_) run[0] = before; run[1] = (int32_t)k; long_++; }
    else {
      if (long_ >= 2) for (int32_t i = run[0]; i <= run[1]; i++) {
        PdfGlyph *v = &l->glyphs.items[i];
        float top = v->y - v->size * .88f;
        v->x += v->dx / 2; v->y = top; v->dx = 0; v->dy = v->size; v->way = 90; v->above = v->below = v->size / 2; v->em = v->size;
      }
      long_ = 0;
    }
    before = g ? (int32_t)k : -1;
  }
}

// ---- stretches --------------------------------------------------------------------------------------------------------------------------

static float overlap(float a, float b, float c, float d) { return read_least(b, d) - read_most(a, c); }

static void make_stretches(Setting *s) {
  s->items.count = s->stretches.count = 0;
  bool spaced = false;
  int32_t rights = 0, lefts = 0;
  for (size_t k = 0; k < s->l->glyphs.count; k++) {
    const PdfGlyph *g = &s->l->glyphs.items[k];
    if (g->way != s->way || g->gone) continue;
    if (g->space) { spaced = true; continue; }
    if (!g->count) continue;
    // off the page
    if (read_most(g->x, g->x + g->dx) <= 0 || read_least(g->x, g->x + g->dx) + g->em / 32 >= s->l->w || read_most(g->y, g->y + g->dy) <= 0 ||
        read_least(g->y, g->y + g->dy) - (s->way ? 0 : g->above) >= s->l->h) continue;
    float u = g->x * s->ux + g->y * s->uy, on = g->dx * s->ux + g->dy * s->uy, v = g->y * s->ux - g->x * s->uy;
    Item i = {.from = read_least(u, u + on), .to = read_most(u, u + on), .top = v - g->above, .bottom = v + g->below, .em = g->em, .glyph = (int32_t)k, .spaced = spaced,
        .kind = kind_of(first_of(s->l, g))};
    spaced = false;
    rights += i.kind == RIGHT; lefts += i.kind == LEFT;
    Stretch *last = s->stretches.count ? &s->stretches.items[s->stretches.count - 1] : NULL;
    bool with = false;
    if (last) {
      const Item *b = &s->items.items[s->items.count - 1];
      float high = i.bottom - i.top, before = b->bottom - b->top, em = read_most(i.em, b->em), gap = i.from - b->to;
      if (overlap(i.top, i.bottom, b->top, b->bottom) > .4f * read_least(high, before) && high < before * 1.75f && before < high * 1.75f) {
        with = gap > -.6f * em && gap < (i.spaced ? 2.f : 1.f) * em;
        // From the right, letter by letter.
        if (!with && (last->mixed || i.kind == RIGHT || i.kind == MARK)) { gap = b->from - i.to; with = gap > -.6f * em && gap < (i.spaced ? 2.f : 1.f) * em; }
      }
    }
    if (!with) {
      AZA_PUSH(&s->stretches, ((Stretch){.from = i.from, .to = i.to, .first = (int32_t)s->items.count, .next = -1}));
      last = &s->stretches.items[s->stretches.count - 1];
    }
    last->from = read_least(last->from, i.from); last->to = read_most(last->to, i.to);
    if (i.bottom - i.top > last->bottom - last->top) { last->top = i.top; last->bottom = i.bottom; last->size = g->size; }
    last->count++; last->mixed |= i.kind == RIGHT;
    AZA_PUSH(&s->items, i);
  }
  s->backwards = rights > lefts;
}

static int by_top(const void *a, const void *b) {
  const Stretch *x = a, *y = b;
  if (x->top != y->top) return x->top < y->top ? -1 : 1;
  return (x->first > y->first) - (x->first < y->first);
}
static int by_number(const void *a, const void *b) { float x = *(const float *)a, y = *(const float *)b; return (x > y) - (x < y); }

// The size the middle one of its letters is, to an eighth of a point.
static float usual_size(const Setting *s) {
  enum { SIZES = 1 << 10 };
  int32_t many[SIZES] = {0}, before = 0, k = 0;
  for (size_t i = 0; i < s->items.count; i++) { float size = s->l->glyphs.items[s->items.items[i].glyph].size * 8; many[size < SIZES - 1 ? (int32_t)size : SIZES - 1]++; }
  while (k < SIZES - 1 && before + many[k] <= (int32_t)s->items.count / 2) before += many[k++];
  return ((float)k + 1) / 8;
}

// ---- gutters ----------------------------------------------------------------------------------------------------------------------------

typedef struct { int32_t from, to; float at, score; } Gutter;   // between which of a part's stretches, by their tops, and where

// The tallest strip nothing crosses that has lines of prose on both sides of it; short things in rows are a table, and read across.
static bool find_gutter(const Setting *s, Part part, Gutter *best) {
  enum { MOST_STRIPS = 256, MOST_STRETCHES = 1 << 12, LINES = 3 };
  const Stretch *all = s->stretches.items;
  float low = INFINITY, high = -INFINITY;
  if (part.to - part.from < LINES * 2 || part.to - part.from > MOST_STRETCHES) return false;
  for (int32_t k = part.from; k < part.to; k++) { low = read_least(low, all[k].from); high = read_most(high, all[k].to); }
  float wide = read_most(s->size / 2, (high - low) / (float)MOST_STRIPS);
  *best = (Gutter){0};
  float same_from = 0;                                          // strips beside each other that are as good are one: its middle
  for (float at = low + wide; at + wide < high; at += wide) {
    struct { int32_t count, prose; float top, bottom; } side[2] = {{0, 0, INFINITY, -INFINITY}, {0, 0, INFINITY, -INFINITY}};
    int32_t from = part.from;
    for (int32_t k = part.from; k <= part.to; k++) {
      const Stretch *t = k < part.to ? &all[k] : NULL;
      if (t && (t->to <= at || t->from >= at + wide)) {
        typeof(side[0]) *on = &side[t->to > at];
        on->count++;
        if (t->to - t->from > s->size * 5) { on->prose++; on->top = read_least(on->top, t->top); on->bottom = read_most(on->bottom, t->bottom); }
        continue;
      }
      float score = overlap(side[0].top, side[0].bottom, side[1].top, side[1].bottom);
      if (side[0].prose >= LINES && side[1].prose >= LINES && side[0].prose * 2 >= side[0].count && side[1].prose * 2 >= side[1].count && score > s->size * 3) {
        if (score > best->score) { *best = (Gutter){from, k, at + wide / 2, score}; same_from = at; }
        else if (score == best->score && from == best->from && k == best->to) best->at = (same_from + at + wide) / 2;
      }
      from = k + 1;
      side[0] = side[1] = (typeof(side[0])){0, 0, INFINITY, -INFINITY};
    }
  }
  if (best->score <= 0) return false;
  // A head over both columns, or a page's number under them, stands apart from them: a line or two, and then more room than between lines.
  float below = -INFINITY;
  for (int32_t k = best->from; k + 1 < best->to && k < best->from + 4; k++) {
    below = read_most(below, all[k].bottom);
    if (all[k + 1].top - below > s->size) { best->from = k + 1; break; }
  }
  for (int32_t k = best->to - 1; k > best->from && k > best->to - 5; k--) {
    float reach = -INFINITY;
    for (int32_t i = best->from; i < k; i++) reach = read_most(reach, all[i].bottom);
    if (all[k].top - reach > s->size) { best->to = k; break; }
  }
  return best->to - best->from >= LINES * 2;
}

// ---- lines ------------------------------------------------------------------------------------------------------------------------------

// What is between two that are read one after the other. Where a line turns round they don't stand beside each other: then it is what is beside the one of them that goes
// the way of the line.
typedef struct { float from, to, em; bool said; } Between;
static Between between(const Setting *s, const Item *a, const Item *b, bool mixed) {
  const Item *left = a, *right = b;
  if (mixed) {
    const Item *all = s->seen.items, *by = a->level <= b->level ? a : b;
    int32_t step = (by->level & 1) == (by == a) ? -1 : 1, k = by->rank + step, count = (int32_t)s->seen.count;
    while (k >= 0 && k < count && all[k].kind == MARK) k += step;
    if (k >= 0 && k < count) { left = step < 0 ? &all[k] : by; right = step < 0 ? by : &all[k]; }
  }
  const Item *later = left->glyph < right->glyph ? right : left;
  return (Between){left->to, right->from, read_most(left->em, right->em), later->spaced};
}

static int by_middle(const void *a, const void *b) {
  const Item *x = a, *y = b; float p = x->from + x->to, q = y->from + y->to;
  if (p != q) return p < q ? -1 : 1;
  return (x->glyph > y->glyph) - (x->glyph < y->glyph);
}
static int by_rank(const void *a, const void *b) {
  const Item *x = a, *y = b;
  if (x->rank != y->rank) return x->rank < y->rank ? -1 : 1;
  return (x->glyph > y->glyph) - (x->glyph < y->glyph);
}

// From how they stand to how they are read. Runs that go the other way are turned round, and in them again the numbers.
static void put_in_order(Setting *s) {
  Item *i = s->line.items; int32_t count = (int32_t)s->line.count, right = 0, left = 0;
  // Letters from left to right, each mark with the letter it is on.
  qsort(i, (size_t)count, sizeof *i, by_middle);
  bool marks = false;
  for (int32_t k = 0; k < count; k++) {
    i[k].rank = k * 2;
    if (i[k].kind != MARK) continue;
    marks = true;
    float middle = (i[k].from + i[k].to) / 2, least = INFINITY;
    for (int32_t j = k > 8 ? k - 8 : 0; j < count && j <= k + 8; j++) {
      float away = fabsf((i[j].from + i[j].to) / 2 - middle);
      if (i[j].kind != MARK && middle >= i[j].from - .1f && middle <= i[j].to + .1f && away < least) { least = away; i[k].rank = j * 2 + 1; }
    }
  }
  if (marks) qsort(i, (size_t)count, sizeof *i, by_rank);
  s->seen.count = 0;
  for (int32_t k = 0; k < count; k++) { i[k].rank = k; AZA_PUSH(&s->seen, i[k]); }
  for (int32_t k = 0; k < count; k++) { right += i[k].kind == RIGHT; left += i[k].kind == LEFT; }
  uint8_t base = right >= left;
  uint8_t before = base ? RIGHT : LEFT;
  for (int32_t k = 0; k < count;) {
    uint8_t kind = i[k].kind;
    if (kind == MARK) { i[k].level = k ? i[k - 1].level : base; k++; continue; }
    if (kind == RIGHT) { i[k++].level = 1; before = RIGHT; continue; }
    if (kind == LEFT) { i[k++].level = base ? 2 : 0; before = LEFT; continue; }
    int32_t end = k; bool digits = false;
    while (end < count && (i[end].kind == NEUTRAL || i[end].kind == DIGIT)) digits |= i[end++].kind == DIGIT;
    uint8_t after = end < count ? i[end].kind == RIGHT ? RIGHT : LEFT : base ? RIGHT : LEFT;
    uint8_t whole = before == after ? (before == RIGHT ? 1 : base ? 2 : 0) : base;
    for (int32_t j = k; j < end; j++) i[j].level = whole;
    if (digits && whole == 1) for (int32_t j = k; j < end; j++) {
      // "1,923.50" is a number; a space or a bracket beside one isn't its own.
      bool joins = j > k && j + 1 < end && i[j - 1].kind == DIGIT && i[j + 1].kind == DIGIT && !i[j].spaced && !i[j + 1].spaced;
      if (i[j].kind == DIGIT) i[j].level = 2;
      else if (joins) { uint16_t c = units_of(s, &i[j])[0]; if (c == '.' || c == ',' || c == ':' || c == '/' || c == '-' || c == 0x66b || c == 0x66c) i[j].level = 2; }
    }
    k = end;
  }
  for (uint8_t level = 2; level > 0; level--) for (int32_t k = 0; k < count;) {
    if (i[k].level < level) { k++; continue; }
    int32_t end = k;
    while (end < count && i[end].level >= level) end++;
    for (int32_t a = k, b = end - 1; a < b; a++, b--) { Item t = i[a]; i[a] = i[b]; i[b] = t; }
    k = end;
  }
  // Marks come after their letter whichever way it goes.
  for (int32_t k = 0; k < count; k++) if (i[k].kind == MARK && (i[k].level & 1)) {
    int32_t end = k;
    while (end < count && i[end].kind == MARK) end++;
    if (end < count) { Item letter = i[end]; memmove(i + k + 1, i + k, (size_t)(end - k) * sizeof *i); i[k] = letter; }
    k = end;
  }
}

static uint16_t mirrored(uint16_t c) {
  static const uint16_t pairs[] = u"()[]{}<>«»‹›≤≥「」『』";
  for (size_t k = 0; pairs[k]; k++) if (pairs[k] == c) return pairs[k ^ 1];
  return c;
}

static ReadBox box_of(const Setting *s, float from, float to, float top, float bottom) {
  float xs[4], ys[4], left = INFINITY, up = INFINITY, right = -INFINITY, down = -INFINITY;
  for (int32_t k = 0; k < 4; k++) {
    float u = k & 1 ? to : from, v = k & 2 ? bottom : top;
    xs[k] = u * s->ux - v * s->uy; ys[k] = u * s->uy + v * s->ux;
    left = read_least(left, xs[k]); right = read_most(right, xs[k]); up = read_least(up, ys[k]); down = read_most(down, ys[k]);
  }
  return (ReadBox){left, up, right - left, down - up};
}
static void add_unit(Setting *s, uint16_t unit, ReadBox box, bool from_right) { AZA_PUSH(&s->units, unit); AZA_PUSH(&s->boxes, box); AZA_PUSH(&s->from_right, from_right); }

static void write_line(Setting *s, float top, float bottom) {
  Item *i = s->line.items; int32_t count = (int32_t)s->line.count;
  bool mixed = false;
  for (int32_t k = 0; k < count; k++) mixed |= i[k].kind == RIGHT;
  if (mixed) put_in_order(s); else for (int32_t k = 0; k < count; k++) i[k].level = 0;
  // How far apart its letters are: a head may be set wide, and is still one word.
  float gaps[256]; int32_t known = 0;
  for (int32_t k = 1; k < count && known < 256; k++) {
    Between b = between(s, &i[k - 1], &i[k], mixed);
    if (!b.said) gaps[known++] = (b.to - b.from) / b.em;
  }
  qsort(gaps, (size_t)known, sizeof *gaps, by_number);
  float usual = known >= 4 ? gaps[known / 2] : 0, apart = usual > .12f && usual < .6f ? usual * 1.6f + .05f : .18f;
  // A bracket drawn in a line from the right is told as it looks by some, and as it is meant by others: what closes can't come first.
  bool swap = false;
  for (int32_t k = 0; k < count && mixed; k++) if (i[k].level == 1) {
    uint16_t c = units_of(s, &i[k])[0];
    if (mirrored(c) == c) continue;
    swap = c == ')' || c == ']' || c == '}' || c == 0xbb || c == 0x203a;
    break;
  }
  PdfLine line = {.span.from = (int32_t)s->units.count, .way = s->way};
  float first = INFINITY, last = -INFINITY;
  int32_t backwards = 0;
  for (int32_t k = 0; k < count; k++) {
    const PdfGlyph *g = &s->l->glyphs.items[i[k].glyph];
    const uint16_t *units = units_of(s, &i[k]);
    bool odd = i[k].level & 1;
    if (k) {
      const Item *b = &i[k - 1];
      Between gap = between(s, b, &i[k], mixed);
      float wide = gap.to - gap.from;
      bool square = is_square(first_of(s->l, g)) || is_square(first_of(s->l, &s->l->glyphs.items[b->glyph]));
      if ((gap.said && wide > -.3f * gap.em) || wide > (square ? .5f : apart) * gap.em) {
        ReadBox space = box_of(s, gap.from, read_most(gap.from, gap.to), read_least(b->top, i[k].top), read_most(b->bottom, i[k].bottom));
        add_unit(s, ' ', space, odd && (b->level & 1));
      }
    }
    uint16_t out[64]; int32_t n = 0;
    for (int32_t j = 0; j < g->count;) {
      uint32_t c; int32_t of = pdf_unicode(units + j, g->count - j, &c);
      if ((c >= 0xfb1d && c < 0xfe00 && c != 0xfd3e && c != 0xfd3f) || (c >= 0xfe70 && c < 0xfeff)) {   // how a letter looks in its word, not which one it is
        uint32_t parts[18]; size_t many = aza_decompose(c, parts);
        for (size_t p = 0; p < many && n < 62; p++) if (parts[p] != ' ' && parts[p] < 0x10000) out[n++] = (uint16_t)parts[p];
      } else for (int32_t p = 0; p < of && n < 62; p++) out[n++] = swap && i[k].level == 1 ? mirrored(units[j + p]) : units[j + p];
      j += of;
    }
    float each = (i[k].to - i[k].from) / (float)(n ? n : 1);
    first = read_least(first, i[k].from); last = read_most(last, i[k].to);
    for (int32_t j = 0; j < n; j++) {
      float from = odd ? i[k].to - each * (float)(j + 1) : i[k].from + each * (float)j;
      add_unit(s, out[j], box_of(s, from, from + each, i[k].top, i[k].bottom), odd);
    }
    backwards += odd ? 1 : -1;
  }
  line.span.to = (int32_t)s->units.count;
  if (line.span.to == line.span.from) return;
  line.box = box_of(s, first, last, top, bottom);               // as high as most of it, not as a large first letter
  line.from_right = mixed && backwards >= 0;
  ReadBox end = s->boxes.items[s->boxes.count - 1];
  if (s->way % 180) { end.y += s->way == 90 ? end.h : 0; end.h = 0; } else { end.x += line.from_right != (s->way == 180) ? 0 : end.w; end.w = 0; }
  add_unit(s, '\n', end, line.from_right);
  AZA_PUSH(&s->lines, line);
}

static int by_place(void *context, const void *a, const void *b) {
  const Stretch *all = context, *x = &all[*(const int32_t *)a], *y = &all[*(const int32_t *)b];
  if (x->from != y->from) return x->from < y->from ? -1 : 1;
  return (x->first > y->first) - (x->first < y->first);
}
static int rows_by_top(const void *a, const void *b) {
  const Row *x = a, *y = b;
  float p = x->top + x->bottom, q = y->top + y->bottom;
  if (p != q) return p < q ? -1 : 1;
  return (x->first > y->first) - (x->first < y->first);
}

static void write_part(Setting *s, Part part) {
  s->rows.count = 0;
  for (int32_t k = part.from; k < part.to; k++) {
    Stretch *t = &s->stretches.items[k];
    Row *in = NULL; float most = .5f;
    for (size_t r = s->rows.count, looked = 0; r > 0 && looked < 16; r--, looked++) {
      Row *row = &s->rows.items[r - 1];
      float share = overlap(t->top, t->bottom, row->top, row->bottom) / read_most(.01f, read_least(t->bottom - t->top, row->bottom - row->top));
      if (share > most) { most = share; in = row; }
    }
    if (!in) { AZA_PUSH(&s->rows, ((Row){t->top, t->bottom, t->size, t->count, k})); continue; }
    // A large first letter stands beside several lines, and belongs to the first.
    if (in->size > t->size * 1.75f && t->count > in->count) { in->top = t->top; in->bottom = t->bottom; in->size = t->size; in->count = t->count; }
    t->next = in->first; in->first = k;
  }
  qsort(s->rows.items, s->rows.count, sizeof *s->rows.items, rows_by_top);
  for (size_t r = 0; r < s->rows.count; r++) {
    s->order.count = s->line.count = 0;
    for (int32_t k = s->rows.items[r].first; k >= 0; k = s->stretches.items[k].next) AZA_PUSH(&s->order, k);
    qsort_r(s->order.items, s->order.count, sizeof *s->order.items, s->stretches.items, by_place);
    for (size_t k = 0; k < s->order.count; k++) {
      const Stretch *t = &s->stretches.items[s->order.items[k]];
      for (int32_t i = t->first; i < t->first + t->count; i++) AZA_PUSH(&s->line, s->items.items[i]);
    }
    write_line(s, s->rows.items[r].top, s->rows.items[r].bottom);
  }
}

static void set_way(Setting *s, int16_t way) {
  enum { MOST_PARTS = 64 };
  s->way = way;
  s->ux = way == 90 || way == 270 ? 0 : cosf((float)way * (float)M_PI / 180);
  s->uy = way == 0 || way == 180 ? 0 : sinf((float)way * (float)M_PI / 180);
  make_stretches(s);
  if (!s->stretches.count) return;
  s->size = usual_size(s);
  qsort(s->stretches.items, s->stretches.count, sizeof *s->stretches.items, by_top);
  Part parts[MOST_PARTS * 4]; int32_t left = 1, parted = 0;
  parts[0] = (Part){0, (int32_t)s->stretches.count};
  Stretch *beside = AZA_ARRAY(Stretch, s->stretches.count);
  while (left > 0) {
    Part part = parts[--left]; Gutter g;
    if (part.from >= part.to) continue;
    if (parted >= MOST_PARTS || !find_gutter(s, part, &g)) { write_part(s, part); continue; }
    parted++;
    // What is above, one side, the other, what is below. Each side stays in the order of its tops.
    int32_t at = g.from, other = 0;
    for (int32_t k = g.from; k < g.to; k++) {
      Stretch t = s->stretches.items[k];
      bool second = (t.from + t.to) / 2 > g.at;
      if (second == (s->backwards && !(s->way % 180))) s->stretches.items[at++] = t; else beside[other++] = t;
    }
    memcpy(s->stretches.items + at, beside, (size_t)other * sizeof *beside);
    parts[left++] = (Part){g.to, part.to};
    parts[left++] = (Part){at, g.to};
    parts[left++] = (Part){g.from, at};
    parts[left++] = (Part){part.from, g.from};
  }
  free(beside);
}

const PdfText *pdf_set_lines(PdfLetters *l) {
  drop_twice(l);
  join_accents(l);
  find_vertical(l);
  int32_t ways[360] = {0};
  for (size_t k = 0; k < l->glyphs.count; k++) if (l->glyphs.items[k].count && !l->glyphs.items[k].gone) ways[l->glyphs.items[k].way]++;
  Setting s = {.l = l};
  for (;;) {                                                    // most of the page first, and then what is written another way
    int32_t most = 0;
    for (int32_t k = 1; k < 360; k++) if (ways[k] > ways[most]) most = k;
    if (!ways[most]) break;
    ways[most] = 0;
    set_way(&s, (int16_t)most);
  }
  AzaArena *arena;
  PdfText *t = aza_snap_with_arena(sizeof *t, &arena);
  size_t n = s.units.count;
  uint16_t *units = AZA_PUTS(arena, uint16_t, n + 1);
  ReadBox *boxes = AZA_PUTS(arena, ReadBox, n + 1);
  bool *from_right = AZA_PUTS(arena, bool, n + 1);
  PdfLine *lines = AZA_PUTS(arena, PdfLine, s.lines.count + 1);
  if (n) {
    memcpy(units, s.units.items, n * 2); memcpy(boxes, s.boxes.items, n * sizeof *boxes); memcpy(from_right, s.from_right.items, n);
    memcpy(lines, s.lines.items, s.lines.count * sizeof *lines);
  }
  *t = (PdfText){units, boxes, from_right, (int32_t)n, lines, (int32_t)s.lines.count};
  free(s.items.items); free(s.stretches.items); free(s.rows.items); free(s.line.items); free(s.seen.items); free(s.order.items); free(s.units.items); free(s.boxes.items);
  free(s.from_right.items); free(s.lines.items);
  return t;
}
