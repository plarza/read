// Where lines end. Justified, a paragraph is broken as a whole (Knuth and Plass): every way of breaking it is weighed at once, and the one whose lines are most
// evenly filled wins. It is tried without hyphens first, then with them, then with spaces as wide as it takes. Otherwise each line takes what fits, and the lines
// of a heading are made about as long as one another.
//
// Words between spaces and what was shaped whole (Japanese, pictures, tabs, both directions in one word) become the same thing first: pieces with a width, which a
// line may end after, on one endless line. From there on there are only numbers.
#include "set_inside.h"

#include <stdlib.h>

#include <CoreText/CoreText.h>

typedef struct {
  int32_t start, length, spaces;                                // the spaces after it aren't in its length
  int32_t font;
  double x;                                                     // where it starts on the endless line
  float width, space;                                           // space: how wide what follows is, that a line's end swallows
  float gaps, inner, after;                                     // spaces before it; in it; after it
  float hang, lead, ascent, descent;
  const float *carets;                                          // where its units start, or NULL: `far` says it
  const double *far;
  uint64_t text;
  float picture;                                                // across the line, the largest in it
  int32_t word;                                                 // in the table, or -1
  int32_t broken;                                               // where in `broken` it says how many places it can be hyphenated at, and which; 0: not known yet
  bool breaks, open, hard;                                      // there is a dash or a soft hyphen in it; a line may end after it; or must
} Seg;
typedef struct { const Seg *segs; int32_t count, from; double from_x; float from_gaps; } Run;   // from: units of the first that are on lines already

#define WIDEN .01f                                              // letters may give a hundredth, which is a third of a letter in a line, before its spaces take the rest
#define WIDE .25f                                               // what a space may be given beyond its own width, in the type's size: before letters help more than that,
#define WIDEST .4375f                                           // and at most
#define LOOSE_LETTERS (1.f / 32)
#define STUB 8                                                  // a last line shorter than so many spaces' width, two ems, looks like a mistake
#define JOIN 6000                                               // what two hyphens one under the other cost, a loose line under a tight one, and a paragraph that ends in a stub
enum {
  SHORTEST = 6, SHORTEST_LAST = 5,                              // letters of a word that is broken; and when there is no other way
  OUTSIDE = 1000,                                               // what breaking one anywhere costs
  GUESSES = 32,                                                 // how often guesses are put right
};

void set_breaker_free(SetBreaker *b) {
  free(b->lines.items);
  free(b->fits.items);
  free(b->nodes.items);
  free(b->points.items);
  free(b->inside.items);
  free(b->segs);
  free(b->broken.items);
  aza_arena_free(&b->arena);
}

// ---- characters

static bool ideograph(uint16_t u) {                             // one that stands in a square of its own
  return (u >= 0x2E80 && u <= 0x312F) || (u >= 0x3190 && u <= 0xA4CF) || (u >= 0xD840 && u <= 0xD87F) || (u >= 0xDC00 && u <= 0xDFFF) || (u >= 0xF900 && u <= 0xFAFF) || (u >= 0xFE30 && u <= 0xFE4F) || (u >= 0xFF00 && u <= 0xFF60);
}

float set_gap(uint16_t before, uint16_t after) {
  if (before == 0x20) return 1;
  if (before < 0x2E80 || after < 0x2E80 || (after >= 0xDC00 && after <= 0xDFFF)) return 0;
  return ideograph(before) && ideograph(after) ? .25f : 0;
}

float set_blank(uint16_t unit) {
  switch (unit) {
    case 0x3001: case 0x3002: case 0x300D: case 0x300F: case 0x3009: case 0x300B: case 0x3011: case 0x3015: case 0xFF09: case 0xFF0C: case 0xFF0E: return .5f;
    default: return 0;
  }
}

float set_blank_before(uint16_t unit) {
  switch (unit) {
    case 0x300C: case 0x300E: case 0x3008: case 0x300A: case 0x3010: case 0x3014: case 0xFF08: return .5f;
    default: return 0;
  }
}

static bool space(uint16_t u) { return u == 0x20 || u == 0x3000 || u == 0x09; }

// Whether what stands here belongs to the character before it.
static bool joined(uint16_t before, uint16_t u) {
  return (u >= 0xDC00 && u <= 0xDFFF) || (u >= 0x300 && u <= 0x36F) || (u >= 0x591 && u <= 0x5C7) || (u >= 0x64B && u <= 0x65F) || u == 0x670 || (u >= 0x200C && u <= 0x200D) || before == 0x200D
      || (u >= 0x20D0 && u <= 0x20FF) || (u >= 0xFE00 && u <= 0xFE0F) || (u >= 0x3099 && u <= 0x309A);
}

// ---- what a paragraph asks for

float set_hanging(const ReadParagraph *p) { return p->marker ? read_least(p->right_to_left ? p->right : p->left, p->size * 1.4f) : 0; }

float set_tab_of(const ReadParagraph *p, float bullet) { return read_most(set_hanging(p), bullet + p->size * .3f); }

float set_tab(SetBreaker *b, const ReadParagraph *p, int32_t *after) {
  const uint16_t *units = b->chapter->units;
  int32_t from = p->span.from, tab = from;
  while (tab < p->span.to && units[tab] != 0x09) tab++;
  if (tab == p->span.to) tab = from;
  if (after) *after = tab > from ? tab + 1 : from;
  int32_t length = tab - from, style = b->chapter->styled[read_chapter_styled(b->chapter, from)].style;
  uint32_t hash = 2166136261u;
  for (int32_t i = from; i < tab; i++) hash = (hash ^ units[i]) * 16777619u;
  if (length && (b->marker.length != length || b->marker.style != style || b->marker.hash != hash)) {
    AzaArena arena = {0};
    b->marker.width = read_shape(b->type, b->chapter, (ReadSpan){from, tab}, p->right_to_left, b->vertical, 0, 0, NULL, &arena)->width;
    b->marker.length = length;
    b->marker.style = style;
    b->marker.hash = hash;
    aza_arena_free(&arena);
  }
  return set_tab_of(p, length ? b->marker.width : 0);
}

// How many times as tall as its type a line is.
static float times(SetBreaker *b, const ReadParagraph *p) {
  if (b->tall.style != p->style || b->tall.size != p->size || b->tall.leading != p->leading || b->tall.times == 0) {
    ReadMetrics m = read_metrics(b->type, read_font(b->type, b->chapter, p->style));
    b->tall.times = read_most(1, p->leading * p->size / read_most(1, m.ascent + m.descent + m.leading));
    b->tall.least = (m.ascent + m.descent) * b->tall.times;
    b->tall.own = m;
    b->tall.style = p->style;
    b->tall.size = p->size;
    b->tall.leading = p->leading;
  }
  return b->tall.times;
}

static int32_t first_ruby(const ReadChapter *c, int32_t at) {
  int32_t k;
  READ_PARTITION(k, c->ruby_count, i, c->rubies[i].base.to <= at);
  return k;
}

void set_above(const ReadChapter *c, ReadSpan span, float *over, float *under) {
  *over = *under = 0;
  if (c->ruby_count) {
    for (int32_t k = first_ruby(c, span.from); k < c->ruby_count && c->rubies[k].base.from < span.to; k++) {
      float high = c->styles[c->styled[read_chapter_styled(c, c->rubies[k].base.from)].style].size * SET_READING_ROOM, *side = c->rubies[k].under ? under : over;
      *side = read_most(*side, high);
    }
  }
  for (int32_t k = read_chapter_styled(c, span.from); k < c->styled_count && c->styled[k].at < span.to; k++) {
    const ReadTextStyle *s = &c->styles[c->styled[k].style];
    if (s->emphasis) *over = read_most(*over, s->size * SET_READING_ROOM);
  }
}

// ---- a paragraph as pieces

static Seg *room_for(SetBreaker *b, int32_t count) {
  if (b->segs_room < (size_t)count) {
    b->segs_room = (size_t)count * 2;
    b->segs = aza_grow(b->segs, aza_times(b->segs_room, sizeof(Seg)));
  }
  return b->segs;
}

static Run words(SetBreaker *b, int32_t number) {
  ReadSpan span = b->pieces->paragraphs[number - b->base];
  int32_t n = read_span_length(span), font = -1;
  ReadMetrics m = {0};
  Seg *segs = room_for(b, n);
  double x = 0;
  float gaps = 0;
  for (int32_t k = 0; k < n; k++) {
    const ReadPiece *piece = &b->pieces->pieces[span.from + k];
    const ReadWord *w = read_word(b->type, piece->word);
    if (piece->font != font) m = read_metrics(b->type, font = piece->font);
    // Some letters stand nearer to a space of their own font, or further from it.
    if (k && segs[k - 1].spaces && segs[k - 1].font == font) {
      segs[k - 1].space += w->before;
      x += (double)w->before;
    }
    segs[k] = (Seg){.start = piece->start, .length = piece->length, .spaces = piece->spaces, .font = font, .word = piece->word, .x = x, .width = w->width, .space = piece->spaces ? (float)piece->spaces * m.space + w->after : 0, .gaps = gaps,
                    .after = (float)piece->spaces, .hang = w->hang, .ascent = w->ascent, .descent = w->descent, .carets = piece->length ? read_word_carets(b->type, w) : NULL,
                    .text = w->text, .breaks = w->breaks, .open = piece->spaces > 0 || k == n - 1};
    x += (double)w->width + (double)segs[k].space;
    gaps += (float)piece->spaces;
  }
  return (Run){segs, n, 0, 0, 0};
}

const float *set_rooms(const SetBreaker *b, const ReadParagraph *p, float width, ReadSpan span, AzaArena *arena, int32_t *at, int32_t *count, float **across) {
  const ReadChapter *c = b->chapter;
  READ_PARTITION(*at, c->picture_count, i, c->picture_at[i] < span.from);
  int32_t n = 0;
  while (*at + n < c->picture_count && c->picture_at[*at + n] < span.to) n++;
  *count = n;
  *across = NULL;
  if (!n) return NULL;
  float *room = AZA_PUTS(arena, float, n), line = read_most(20, width - p->left - p->right);
  *across = AZA_PUTS(arena, float, n);
  for (int32_t k = 0; k < n; k++) {
    if (b->vertical) read_picture_fit(c->pictures[*at + k], b->high, line, &(*across)[k], &room[k]);
    else read_picture_fit(c->pictures[*at + k], line, b->high, &room[k], &(*across)[k]);
    // As large as the book asks, if that is less.
    ReadAsked asked = c->asked ? c->asked[*at + k] : (ReadAsked){0};
    float *w = b->vertical ? &(*across)[k] : &room[k], *h = b->vertical ? &room[k] : &(*across)[k], wide = asked.share > 0 ? asked.share * line : asked.wide;
    float times = read_least(1, read_least(wide > 0 ? wide / read_most(1, *w) : 1, asked.high > 0 ? asked.high / read_most(1, *h) : 1));
    *w = read_most(1, *w * times);
    *h = read_most(1, *h * times);
  }
  return room;
}

float set_reading(ReadType *t, const ReadChapter *c, int32_t ruby, bool vertical) {
  const ReadRuby *r = &c->rubies[ruby];
  const uint16_t *units = c->readings + r->text.from;
  int32_t n = read_span_length(r->text), style = c->styled[read_chapter_styled(c, r->base.from)].style, square = 0;
  while (square < n && ((units[square] >= 0x3041 && units[square] <= 0x30FF) || (units[square] >= 0x4E00 && units[square] <= 0x9FFF))) square++;
  if (square == n) return (float)n * c->styles[style].size * SET_READING;
  AzaArena arena = {0};
  // Two in letters, side by side, are two words.
  float width = read_shape_text(t, units, n, read_font_sized(t, read_font(t, c, style), SET_READING), vertical, &arena)->width + c->styles[style].size * SET_READING * .25f;
  aza_arena_free(&arena);
  return width;
}

void set_tall(ReadType *t, const ReadChapter *c, const ReadShapedRun *run, bool vertical, float *ascent, float *descent) {
  float size = c->styles[run->style].size;
  if (ideograph(c->units[run->span.from]) && !run->turned) {
    *ascent = size * (vertical ? .5f : SET_SQUARE);
    *descent = size - *ascent;
    return;
  }
  ReadMetrics m = read_metrics(t, run->font);
  *ascent = vertical ? (m.ascent + m.descent) / 2 : m.ascent;
  *descent = vertical ? *ascent : m.descent;
}

typedef struct { ReadSpan span; float ascent, descent; int32_t font; } Tall;

static int earlier(const void *a, const void *b) {
  const Tall *x = a, *y = b;
  return (x->span.from > y->span.from) - (x->span.from < y->span.from);
}

static bool forced(uint16_t u) { return u == 0x2028 || u == 0x0A; }

// How wide each unit of a stretch is, whichever way it runs, with the room its readings need. Counted from the stretch's first.
float *set_unit_widths(ReadType *t, const ReadChapter *c, const ReadShaped *s, ReadSpan span, bool vertical, AzaArena *arena, bool **whole) {
  int32_t n = read_span_length(span);
  float *wide = AZA_PUTS(arena, float, n);
  for (int32_t r = 0; r < s->run_count; r++) {
    const ReadShapedRun *run = &s->runs[r];
    int32_t to = (run->span.to < span.to ? run->span.to : span.to) - span.from;
    for (int32_t i = (run->span.from > span.from ? run->span.from : span.from) - span.from; i < to; i++) {
      bool end = i + 1 == run->span.to - span.from;
      wide[i] = read_most(0, run->right_to_left ? s->carets[i] - (end ? run->from : s->carets[i + 1]) : (end ? run->to : s->carets[i + 1]) - s->carets[i]);
    }
  }
  if (whole) *whole = NULL;
  if (!c->ruby_count) return wide;
  for (int32_t k = first_ruby(c, span.from); k < c->ruby_count && c->rubies[k].base.from < span.to; k++) {
    ReadSpan base = {c->rubies[k].base.from - span.from, (c->rubies[k].base.to < span.to ? c->rubies[k].base.to : span.to) - span.from};
    if (base.from < 0 || base.to <= base.from) continue;
    float under = 0;
    for (int32_t i = base.from; i < base.to; i++) under += wide[i];
    float more = set_reading(t, c, k, vertical) - under;
    // One wider than what it stands over pushes that apart.
    if (more > 0) for (int32_t i = base.from; i < base.to; i++) wide[i] += more / (float)read_span_length(base);
    if (whole) {
      if (!*whole) *whole = AZA_PUTS(arena, bool, n + 1);
      for (int32_t i = base.from + 1; i < base.to; i++) (*whole)[i] = true;
    }
  }
  return wide;
}

// What isn't words between spaces: shaped whole, and cut where a line may end.
static Run shaped(SetBreaker *b, const ReadParagraph *p, ReadSpan span, float width, float tab) {
  const ReadChapter *c = b->chapter;
  const uint16_t *units = c->units + span.from;
  int32_t n = read_span_length(span), picture, pictures;
  float *across;
  const float *room = set_rooms(b, p, width, span, &b->arena, &picture, &pictures, &across);
  const ReadShaped *s = read_shape(b->type, c, span, p->right_to_left, b->vertical, tab, 0, room, &b->arena);
  Tall *tall = AZA_PUTS(&b->arena, Tall, s->run_count + 1);
  for (int32_t r = 0; r < s->run_count; r++) {
    tall[r] = (Tall){.span = s->runs[r].span, .font = s->runs[r].font};
    set_tall(b->type, c, &s->runs[r], b->vertical, &tall[r].ascent, &tall[r].descent);
  }
  qsort(tall, (size_t)s->run_count, sizeof *tall, earlier);
  bool *whole;
  const float *wide = set_unit_widths(b->type, c, s, span, b->vertical, &b->arena, &whole);
  double *x = AZA_PUTS(&b->arena, double, n + 1);
  for (int32_t i = 0; i < n; i++) x[i + 1] = x[i] + (double)wide[i];
  bool *may = AZA_PUTS(&b->arena, bool, n + 1);
  int32_t *at = AZA_PUTS(&b->arena, int32_t, n + 1), breaks = read_breaks(b->type, units, n, at, n), pieces = 1;
  for (int32_t k = 0; k < breaks; k++) if (at[k] > 0 && at[k] < n && !(whole && whole[at[k]])) may[at[k]] = true;
  for (int32_t i = 0; i < n; i++) {
    if (forced(units[i])) may[i + 1] = true;
    if (units[i] == 0xAD) may[i + 1] = false;                   // a line may, but for a hyphen: look() sees to that
    pieces += may[i + 1];
  }
  may[n] = true;
  Seg *segs = room_for(b, pieces);
  int32_t count = 0, r = 0, from = 0, seen = 0;
  float gaps = 0;
  for (int32_t to = 1; to <= n; to++) {
    if (!may[to]) continue;
    int32_t end = to;
    bool hard = forced(units[to - 1]);
    end -= hard;
    while (end > from && space(units[end - 1])) end--;
    Seg seg = {.word = -1, .start = span.from + from, .length = end - from, .spaces = to - end, .x = x[from], .width = (float)(x[end] - x[from]), .space = (float)(x[to] - x[end]), .gaps = gaps, .far = x + from, .open = true, .hard = hard};
    uint64_t hash = 0xCBF29CE484222325;
    for (int32_t i = from; i < end; i++) {
      uint16_t u = units[i];
      if (i + 1 < end) seg.inner += set_gap(u, units[i + 1]);
      if (u == 0xAD || u == 0x2D || (u >= 0x2010 && u <= 0x2014)) seg.breaks = true;
      if (u == 0xFFFC && seen < pictures) seg.picture = read_most(seg.picture, across[seen++]);
      hash = (hash ^ u) * 0xFF51AFD7ED558CCD;
      hash ^= hash >> 32;
    }
    seg.text = hash ^ (uint64_t)(end - from) << 56;
    for (int32_t i = end; i < to; i++) seg.after += units[i] == 0x20;
    if (end == to && to < n) seg.after = set_gap(units[to - 1], units[to]);
    while (r + 1 < s->run_count && tall[r].span.to <= span.from + from) r++;
    for (int32_t q = r; q < s->run_count && tall[q].span.from < span.from + (end > from ? end : from + 1); q++) {
      if (c->units[tall[q].span.from] != 0xFFFC) {
        seg.ascent = read_most(seg.ascent, tall[q].ascent);
        seg.descent = read_most(seg.descent, tall[q].descent);
      }
      seg.font = tall[q].font;
    }
    if (end - from > 1 || (end > from && set_blank(units[end - 1]) > 0)) seg.hang = read_most(read_hang(units[end - 1]), set_blank(units[end - 1])) * (float)(x[end] - x[end - 1]);
    if (end > from) seg.lead = set_blank_before(units[from]) * (float)(x[from + 1] - x[from]);
    gaps += seg.inner + seg.after;
    segs[count++] = seg;
    from = to;
  }
  return (Run){segs, count, 0, 0, 0};
}

// ---- the lines

static double where(const Seg *s, int32_t at) { return at >= s->length ? s->x + (double)s->width : s->carets ? s->x + (double)s->carets[at] : s->x + (s->far[at] - s->far[0]); }

static SetPoint end_of(const Run *r, int32_t k) {
  const Seg *s = &r->segs[k];
  int32_t end = s->start + s->length;
  double x = s->x + (double)s->width;
  float lead = k + 1 < r->count ? s[1].lead : 0;                // the empty half of a bracket that would begin the next line stands before its edge
  return (SetPoint){end, end + s->spaces, x, x + (double)(s->space + lead), s->gaps + s->inner, s->gaps + s->inner + s->after, s->hang, 0, k, false, false};
}

static int by_place(const void *a, const void *b) {
  const SetPoint *x = a, *y = b;
  return (x->end > y->end) - (x->end < y->end);
}

// The places inside a piece, past `from` units of it and not past `until`: after its dashes, where it can be hyphenated, and, `anywhere`, between any two of its characters.
static void look(SetBreaker *b, const Run *r, int32_t k, int32_t from, double until, bool hyphens, int32_t shortest, bool anywhere) {
  const Seg *s = &r->segs[k];
  const uint16_t *units = b->chapter->units + s->start;
  bool last = k == r->count - 1;
  ReadMetrics m = read_metrics(b->type, s->font);
  b->inside.count = 0;
#define INSIDE(place, cost, dash, unsure)                                                                                                                              \
  do {                                                                                                                                                         \
    int32_t place_ = (place);                                                                                                                                  \
    double x_ = where(s, place_);                                                                                                                              \
    SetPoint point_ = {s->start + place_, s->start + place_, x_ + (dash ? (double)m.hyphen : 0), x_, s->gaps, s->gaps, dash ? m.hang : read_hang(units[place_ - 1]) * m.hyphen, cost, k, dash, unsure}; \
    if (place_ > from) AZA_PUSH(&b->inside, point_);                                                                                                            \
  } while (0)
  bool sorted = true;
  if (s->breaks) {
    for (int32_t i = from; i < s->length && where(s, i) <= until; i++) {
      uint16_t u = units[i];
      // Before a space, the space is the place.
      if (i + 1 == s->length && (s->spaces > 0 || last)) break;
      if (u == 0x2D || u == 0x2010 || u == 0x2013 || u == 0x2014) INSIDE(i + 1, 30, false, false);
      if (hyphens && u == 0xAD && i + 1 < s->length) INSIDE(i + 1, 50, true, false);
    }
    sorted = b->inside.count == 0;
  }
  if (hyphens && s->length >= shortest) {
    uint8_t some[256];
    const uint8_t *at = some;
    int32_t n = -1;
    // Of a word in the table it is kept there; of a stretch that was shaped whole, for the paragraph: it is tried several times.
    if (s->word >= 0) {
      n = read_word_hyphens(b->type, s->word, &at);
      if (n < 0 && !b->guesses) n = read_hyphens(b->type, units, s->length, s->text, some, 255), at = some;
    } else if (s->broken) {
      at = b->broken.items + s->broken;
      n = at[-1];
    } else if ((n = b->guesses ? read_hyphens_known(b->type, units, s->length, s->text, some, 255) : read_hyphens(b->type, units, s->length, s->text, some, 255)) >= 0) {
      AZA_PUSH(&b->broken, (uint8_t)n);
      ((Seg *)s)->broken = (int32_t)b->broken.count;
      for (int32_t i = 0; i < n; i++) AZA_PUSH(&b->broken, some[i]);
    }
    // Nobody knows yet: as if it could be broken anywhere. If the best way does break it there, it is asked for (honest).
    bool guess = n < 0;
    if (guess) at = some;
    if (guess) for (int32_t i = n = 0; i < s->length - 1 && i < 254; i++) if (i > 1 && units[i] >= 0x41 && units[i - 1] >= 0x41) some[n++] = (uint8_t)i;
    for (int32_t i = 0; i < n; i++) {
      // Two letters carried over read badly, but better than a line full of holes.
      int32_t left = at[i];
      while (left < s->length && left - at[i] < 3 && units[left] >= 0x41 && units[left] != 0x2019) left++;
      if (at[i] > 0 && at[i] < s->length) INSIDE(at[i], left - at[i] >= 3 ? 50 : 140, true, guess);
    }
  }
  if (anywhere) {
    for (int32_t i = from + 1; i < s->length; i++) if (!joined(units[i - 1], units[i])) INSIDE(i, OUTSIDE, false, false);
    sorted = false;
  }
  if (!sorted) qsort(b->inside.items, b->inside.count, sizeof *b->inside.items, by_place);
#undef INSIDE
}

// The cheapest way to end a line at a point, if there is any. The starts a line can still have stand in a row, the farthest first: how full a line would be only
// falls along it, so what is too full goes from its front, and the first that is too loose ends the search.
static void weigh(SetBreaker *b, const SetPoint *p, bool last) {
  if (p->end == b->shunned) return;
  double cheapest = INFINITY;
  int32_t from = -1, line = -1, ladder = 0;
  int8_t how = 0;
  bool front = true;
  const size_t end = b->nodes.count;
  const float stretch = b->space * .5f, shrink = b->space / 3, loosest = b->loosest, gaps_here = p->gaps;
  for (size_t a = b->head; a < end; a++) {
    const SetNode *n = &b->nodes.items[a];
    float natural = (float)(p->x - n->at.next_x), slack = (a ? b->rest : b->first) + p->hang - natural, gaps = gaps_here - n->at.next_gaps, ratio;
    if (slack >= 0) {
      float give = read_most(.001f, gaps * stretch + natural * WIDEN);
      front = false;
      if (!last && slack > loosest * give) {
        if (a) break;
        continue;
      }
      ratio = last ? 0 : slack / give;
    } else {
      float take = read_most(.001f, gaps * shrink);
      if (-slack > take) {
        // It can't reach any later point either, but for the hyphen, which only stands here.
        if (front && !p->hyphen) b->head = a + 1;
        continue;
      }
      front = false;
      ratio = -slack / take;
    }
    if (b->by_line && from >= 0 && n->line != line) {
      // Starts stand in the order of their lines, too: what was the cheapest of so many is settled.
      AZA_PUSH(&b->nodes, ((SetNode){*p, cheapest, from, line + 1, p->hyphen ? ladder + 1 : 0, how}));
      n = &b->nodes.items[a];
      cheapest = INFINITY;
    }
    // How the line looks: tight, even, loose, very loose. A loose one beside a tight one shows more than either.
    int8_t ease = slack < 0 && ratio > .5f ? -1 : slack < 0 || ratio <= .5f ? 0 : ratio <= 1 ? 1 : 2;
    double badness = (double)(1 + 100 * ratio * ratio * ratio + p->penalty), cost = n->cost + badness * badness;
    // The third hyphen under two others shows more than the second did.
    if (p->hyphen) cost += JOIN * (double)n->ladder;
    if (!last && a && abs(ease - n->ease) > 1) cost += JOIN;
    if (last && a && natural < b->space * STUB) cost += JOIN;
    if (cost < cheapest) {
      cheapest = cost;
      from = (int32_t)a;
      line = n->line;
      ladder = n->ladder;
      how = ease;
    }
  }
  if (from >= 0) AZA_PUSH(&b->nodes, ((SetNode){*p, cheapest, from, line + 1, p->hyphen ? ladder + 1 : 0, how}));
}

static void turn_round(SetBreaker *b, int32_t from) {
  b->points.count = 0;
  for (int32_t k = from; b->nodes.items[k].from >= 0; k = b->nodes.items[k].from) AZA_PUSH(&b->points, b->nodes.items[k].at);
  for (size_t i = 0, j = b->points.count; i + 1 < j; i++) {
    SetPoint t = b->points.items[i];
    b->points.items[i] = b->points.items[--j];
    b->points.items[j] = t;
  }
}

// Whether a line that begins at one of the starts there are could end within a word: not full before it, nor too empty with all of it.
static bool reaches(const SetBreaker *b, const Seg *s, float loosest) {
  float stretch = b->space * .5f, shrink = b->space / 3;
  double end = s->x + (double)s->width;
  for (size_t a = b->head; a < b->nodes.count; a++) {
    const SetPoint *n = &b->nodes.items[a].at;
    float room = a ? b->rest : b->first, gaps = s->gaps - n->next_gaps, with = (float)(end - n->next_x);
    if ((float)(s->x - n->next_x) > room + gaps * shrink) continue;
    if (room - with <= loosest * (gaps * stretch + with * WIDEN)) return true;
    if (a) return false;
  }
  return false;
}

// The best way to break it whose spaces stretch at most `loosest` times half their width. False: there is none.
static bool weigh_all(SetBreaker *b, const Run *r, float loosest, bool hyphens) {
  b->nodes.count = 0;
  b->head = 0;
  b->loosest = loosest;
  SetNode start = {.at = {.next_x = r->from_x, .next_gaps = r->from_gaps}, .from = -1};
  AZA_PUSH(&b->nodes, start);
  // The last try, which has to take what comes, may break words of five letters too, and one that fits no line anywhere.
  bool any = isinf(loosest);
  int32_t shortest = any ? SHORTEST_LAST : SHORTEST;
  float narrow = read_least(b->first, b->rest);
  for (int32_t k = 0; k < r->count; k++) {
    const Seg *s = &r->segs[k];
    bool last = k == r->count - 1, anywhere = any && s->width > narrow, breaks = hyphens && s->length >= shortest;
    // Any word may be broken, not only one that runs past the end of a line: the lines after it may be the better for it. But only where some line could end in it.
    if (breaks && !any) breaks = reaches(b, s, loosest);
    if (s->breaks || breaks || anywhere) {
      look(b, r, k, k ? 0 : r->from, INFINITY, breaks, shortest, anywhere);
      for (size_t i = 0; i < b->inside.count; i++) weigh(b, &b->inside.items[i], false);
    }
    if (s->open) {
      SetPoint point = end_of(r, k);
      weigh(b, &point, last);
    }
    if (b->head == b->nodes.count) return false;
  }
  const SetNode *end = &b->nodes.items[b->nodes.count - 1];
  const Seg *s = &r->segs[r->count - 1];
  if (b->nodes.count < 2 || end->at.piece != r->count - 1 || end->at.hyphen || end->at.end != s->start + s->length) return false;
  turn_round(b, (int32_t)b->nodes.count - 1);
  return true;
}

// Whether the ways found break only where words can be broken: those nobody knew are asked for now. What was weighed with more places than there are and still
// takes only real ones is what would have won among the real ones alone.
static bool honest(SetBreaker *b, const Run *r) {
  bool all = true;
  for (size_t k = 0; k < b->points.count; k++) {
    const SetPoint *p = &b->points.items[k];
    if (!p->guess) continue;
    const Seg *s = &r->segs[p->piece];
    uint8_t at[256];
    int32_t n = read_hyphens(b->type, b->chapter->units + s->start, s->length, s->text, at, 256), i = 0;
    while (i < n && s->start + at[i] != p->end) i++;
    all &= i < n;
  }
  return all;
}

// The same, asking for as few words as it can.
static bool best(SetBreaker *b, const Run *r, float loosest, bool hyphens) {
  bool found = false;
  for (int32_t k = 0; k <= GUESSES; k++) {
    b->guesses = k < GUESSES;                                   // it is enough: from now on every word is asked for
    found = weigh_all(b, r, loosest, hyphens);
    if (!found || !hyphens || honest(b, r)) break;
  }
  return found;
}

// Each line takes the words that fit, and the first part of the next where it would end with much room to spare.
static void each(SetBreaker *b, const Run *r, float loose, bool hyphens) {
  b->points.count = 0;
  b->guesses = false;
  double start = r->from_x;
  int32_t fits = -1, k = 0, begun = r->from;                    // begun: units of piece k that are on lines already
  while (k < r->count) {
    const Seg *s = &r->segs[k];
    bool last = k == r->count - 1;
    float room = b->points.count ? b->rest : b->first;
    if (s->x + (double)s->width - start <= (double)(room + s->hang * .5f)) {
      if (s->open) fits = k;
      if (last) AZA_PUSH(&b->points, end_of(r, k));
      k++;
      begun = 0;
      continue;
    }
    double full = fits >= 0 ? r->segs[fits].x + (double)r->segs[fits].width - start : 0;
    look(b, r, k, begun, start + (double)room, hyphens && (fits < 0 || (double)room - full > (double)loose), SHORTEST, false);
    const SetPoint *part = NULL;
    for (size_t i = 0; i < b->inside.count; i++) {
      const SetPoint *p = &b->inside.items[i];
      if (p->x - start <= (double)room && p->penalty < 100) part = p;
    }
    SetPoint chosen;
    if (part) {
      chosen = *part;
    } else if (fits >= 0) {
      chosen = end_of(r, fits);
    } else {
      // Nothing of it fits by its own rules: as many characters as do, and at least one.
      const uint16_t *units = b->chapter->units + s->start;
      int32_t at = begun + 1;
      while (at < s->length && joined(units[at - 1], units[at])) at++;
      for (int32_t i = at + 1; i <= s->length && where(s, i) - start <= (double)room; i++) if (i == s->length || !joined(units[i - 1], units[i])) at = i;
      if (at >= s->length) {
        chosen = end_of(r, k);
      } else {
        double x = where(s, at);
        chosen = (SetPoint){s->start + at, s->start + at, x, x, s->gaps, s->gaps, 0, 0, k, false, false};
      }
    }
    AZA_PUSH(&b->points, chosen);
    start = chosen.next_x;
    fits = -1;
    // On from there: the piece it broke in again, or the one after.
    const Seg *in = &r->segs[chosen.piece];
    if (chosen.end >= in->start + in->length) {
      k = chosen.piece + 1;
      begun = 0;
    } else {
      k = chosen.piece;
      begun = chosen.end - in->start;
    }
  }
}

// A heading's lines, as many as it takes, made about as long as one another: the narrowest column that takes no more of them.
static void even(SetBreaker *b, const Run *r, float loose, bool hyphens) {
  size_t count = b->points.count;
  if (count < 2 || count > 8) return;
  float first = b->first, rest = b->rest, lo = rest * .5f, hi = rest;
  for (int32_t k = 0; k < 6; k++) {
    float mid = (lo + hi) / 2;
    b->rest = mid;
    b->first = read_most(1, first - (rest - mid));
    each(b, r, loose, hyphens);
    if (b->points.count <= count) hi = mid; else lo = mid;
  }
  b->rest = hi;
  b->first = read_most(1, first - (rest - hi));
  each(b, r, loose, hyphens);
  b->first = first;
  b->rest = rest;
}

// ---- a whole paragraph

typedef struct {
  const ReadParagraph *p;
  int32_t number;
  float width, tab, times, over, under, y;
  float left, right;                                            // what a float beside it takes
  bool begun, vertical;                                         // begun: its first line is there
} Stand;

static void sides(const Stand *s, float *left, float *right) {
  const ReadParagraph *p = s->p;
  float into = s->begun ? 0 : p->marker ? -set_hanging(p) : p->first;
  *left = read_most(0, p->left + (p->right_to_left ? 0 : into)) + s->left;
  *right = read_most(0, p->right + (p->right_to_left ? into : 0)) + s->right;
}

static float room_of(const Stand *s) {
  float left, right;
  sides(s, &left, &right);
  return read_most(20, s->width - left - right);
}

static void ready(SetBreaker *b, Stand *s) {
  bool begun = s->begun;
  b->first = read_most(20, room_of(s) - (begun ? 0 : s->tab));
  s->begun = true;
  b->rest = room_of(s);
  s->begun = begun;
  b->space = s->p->size * .25f;
}

// ---- rivers: spaces under one another down several lines, white where the page should be even

enum { RIVER = 4, SPOTS = 32, DAMS = 4 };                       // lines that make one; spaces of a line that are looked at; how often a paragraph is broken anew
#define DAM 8192.                                               // what it may cost to be rid of one

// How many lines the longest one goes down, and the unit in the middle of it that a line begins at.
static int32_t river(const SetBreaker *b, const Run *r, int32_t *middle) {
  float was[SPOTS], near = b->space * .8f;
  int32_t down[SPOTS], spots = 0, most = 0, piece = 0;
  double x = r->from_x;
  float before = r->from_gaps;
  for (size_t k = 0; k < b->points.count; k++) {
    const SetPoint *e = &b->points.items[k];
    float now[SPOTS], natural = (float)(e->x - x), gaps = e->gaps - before, each = k + 1 < b->points.count && gaps > 0 ? ((k ? b->rest : b->first) - natural) / gaps : 0, begins = k ? 0 : b->rest - b->first;
    int32_t deep[SPOTS], n = 0, seen = 0;
    for (int32_t q = piece; q < e->piece && n < SPOTS; q++) {
      const Seg *g = &r->segs[q];
      if (!g->spaces) continue;
      now[n] = begins + (float)(g->x + (double)g->width - x) + g->space / 2 + each * ((float)n + .5f);
      deep[n] = 1;
      // Both lines' spaces stand in order.
      while (seen < spots && was[seen] < now[n] - near) seen++;
      for (int32_t i = seen; i < spots && was[i] <= now[n] + near; i++) if (down[i] >= deep[n]) deep[n] = down[i] + 1;
      if (deep[n] > most) {
        most = deep[n];
        *middle = b->points.items[k - (size_t)(most / 2 < (int32_t)k ? most / 2 : (int32_t)k)].end;
      }
      n++;
    }
    memcpy(was, now, sizeof was);
    memcpy(down, deep, sizeof down);
    spots = n;
    piece = e->end >= r->segs[e->piece].start + r->segs[e->piece].length ? e->piece + 1 : e->piece;
    x = e->next_x;
    before = e->next_gaps;
  }
  return most;
}

// Tries other ways that cost little more, each without the break in the middle of the river.
static void dam(SetBreaker *b, const Run *r, float loosest, bool hyphens) {
  int32_t middle = 0, deep = b->points.count < RIVER ? 0 : river(b, r, &middle);
  if (deep < RIVER) return;
  double cost = b->nodes.items[b->nodes.count - 1].cost, limit = cost + DAM;
  size_t kept = b->points.count;
  SetPoint *held = aza_put(&b->arena, aza_times(kept, sizeof *held));
  memcpy(held, b->points.items, kept * sizeof *held);
  for (int32_t k = 0; k < DAMS && deep >= RIVER; k++) {
    b->shunned = middle;
    bool found = best(b, r, loosest, hyphens);
    b->shunned = -1;
    if (!found || b->nodes.items[b->nodes.count - 1].cost > limit) break;
    int32_t less = river(b, r, &middle);
    if (less >= deep) continue;
    deep = less;
    if (b->points.count > kept) held = aza_put(&b->arena, aza_times(b->points.count, sizeof *held));
    kept = b->points.count;
    memcpy(held, b->points.items, kept * sizeof *held);
  }
  b->points.count = 0;
  for (size_t k = 0; k < kept; k++) AZA_PUSH(&b->points, held[k]);
}

static void find(SetBreaker *b, const Run *r, Stand *s) {
  const ReadParagraph *p = s->p;
  ready(b, s);
  b->shunned = -1;
  if (p->align == READ_JUSTIFIED) {
    if (best(b, r, 1, false)) return dam(b, r, 1, false);
    if (p->hyphens && best(b, r, 2, true)) return dam(b, r, 2, true);
    if (best(b, r, INFINITY, p->hyphens)) return;
  }
  each(b, r, p->size * .6f, p->hyphens);
  if (p->heading) even(b, r, p->size * .6f, p->hyphens);
}

// Where in its room a line stands, and how its spaces share what is left of it.
static void place(const Stand *s, ReadLine *line, SetFit *fit, float natural, float hang, float gaps) {
  const ReadParagraph *p = s->p;
  float left, right;
  sides(s, &left, &right);
  float room = read_most(20, s->width - left - right), slack = room + hang - natural;
  *fit = (SetFit){0, 1};
  line->width = natural;
  line->x = left;
  // A last line keeps its own width, unless it was broken to fit a little tighter.
  if (p->align == READ_JUSTIFIED && gaps > 0 && ((!line->hard && !line->last) || slack < 0)) {
    // Once the spaces are a quarter wider than they'd be, letters take a share, up to a hundredth of their width.
    float ease = gaps * p->size * .0625f;
    if (slack > ease && !s->vertical) fit->stretch = 1 + read_least(WIDEN, (slack - ease) / 2 / natural);
    float each = ((room + hang) / fit->stretch - natural) / gaps;
    // Where no better break was to be had, letters give up to three hundredths before the spaces are twice as wide; and when that isn't enough the line
    // ends short, as the last line does: a short line is quieter than one full of holes.
    if (each > p->size * WIDE && !s->vertical) {
      fit->stretch = read_least(1 + LOOSE_LETTERS, (room + hang) / (natural + p->size * WIDE * gaps));
      each = ((room + hang) / fit->stretch - natural) / gaps;
    }
    fit->each = read_least(each, p->size * WIDEST);
    line->width = (natural + fit->each * gaps) * fit->stretch;
    if (p->right_to_left) line->x = left + room - line->width;
    return;
  }
  if (p->align == READ_CENTER) line->x += (room - natural) / 2;
  else if ((p->align == READ_END) != p->right_to_left) line->x += room - natural;
}

// The first `most` of the lines that were found.
static void put(SetBreaker *b, const Run *r, Stand *s, int32_t most, bool last) {
  int32_t start = r->segs[0].start + r->from, piece = 0, count = (int32_t)b->points.count < most ? (int32_t)b->points.count : most;
  double x = r->from_x;
  float gaps = r->from_gaps;
  for (int32_t k = 0; k < count; k++) {
    const SetPoint *e = &b->points.items[k];
    bool ends = k == (int32_t)b->points.count - 1;
    float ascent = 0, descent = 0, picture = 0;
    for (int32_t q = piece; q <= e->piece; q++) {
      ascent = read_most(ascent, r->segs[q].ascent);
      descent = read_most(descent, r->segs[q].descent);
      picture = read_most(picture, r->segs[q].picture);
    }
    if (ascent + descent == 0 && picture == 0) {
      ReadMetrics m = read_metrics(b->type, read_font(b->type, b->chapter, s->p->style));
      ascent = m.ascent;
      descent = m.descent;
    }
    // Lines stand as far apart as the block's own type has them, whatever else is on one: another script, a word in another face. Larger letters have their own room.
    ReadMetrics own = b->tall.own;
    if (s->vertical) own.ascent = own.descent = (own.ascent + own.descent) / 2;
    float spare = (ascent + descent) * (s->times - 1), above = spare / 2, below = spare - above;
    bool even = ascent + descent <= (own.ascent + own.descent) * 1.02f;
    if (!even) {
      even = true;
      for (int32_t q = piece; q <= e->piece && even; q++) even = (float)CTFontGetSize(read_font_ref(b->type, r->segs[q].font)) <= s->p->size * 1.02f;
    }
    if (even) {
      float half = (b->tall.least - own.ascent - own.descent) / 2, slight = s->p->size * .125f;
      // What a font says it needs is more than its letters take: a little of that doesn't move the lines.
      if (ascent - half - own.ascent < slight) ascent = read_least(ascent, half + own.ascent);
      if (descent - half - own.descent < slight) descent = read_least(descent, half + own.descent);
      above = read_most(0, half + own.ascent - ascent);
      below = read_most(0, half + own.descent - descent);
    }
    if (s->over > 0 || s->under > 0) {
      // Readings stand on the squares of what they are over. Lines with letters of another height among them are as far apart as the others.
      float size = s->p->size, up = b->vertical ? .5f : SET_SQUARE;
      above = read_most(s->over > 0 ? 0 : above, size * up + s->over - ascent);
      below = read_most(s->under > 0 ? size * (1 - up) + s->under - descent : 0, size * (b->vertical ? .625f : .25f) - descent);
      above = read_most(above, 0);
      below = read_most(below, read_most(0, b->tall.least - above - ascent - descent));
    }
    if (picture > 0) {
      // Never less room than the text beside it has: small ones don't move the lines.
      float up = b->vertical ? picture / 2 : picture, down = b->vertical ? picture / 2 : 0;
      above = read_most(2, above - read_most(0, up - ascent));
      below = read_most(2, below - read_most(0, down - descent));
      const ReadParagraph *next = s->number + 1 < b->chapter->paragraph_count ? s->p + 1 : NULL;
      if (e->end - start == 1 && ends && last && !s->begun && picture > s->p->size * 2 && s->p->beside < 0 && s->p->cell < 0) {
        // One by itself stands half an em off from the words above and below it, where the book leaves no room and the page has it.
        float some = read_least(s->p->size / 2, (b->high + 8 - picture) / 2);
        above = read_most(2, some - s->p->before);
        below = read_most(2, some - (next ? next->before : 0));
      }
      ascent = read_most(ascent, up);
      descent = read_most(descent, down);
    }
    ReadLine line = {.start = start, .end = e->end, .paragraph = s->number, .y = s->y, .height = above + ascent + descent + below, .top = above + ascent, .ascent = ascent, .descent = descent,
                     .hyphen = e->hyphen, .last = ends && last, .hard = ends && !last};
    SetFit fit;
    place(s, &line, &fit, (float)(e->x - x) + (s->begun ? 0 : s->tab), e->hang, e->gaps - gaps);
    AZA_PUSH(&b->lines, line);
    AZA_PUSH(&b->fits, fit);
    s->y += line.height;
    s->begun = true;
    start = e->next;
    x = e->next_x;
    gaps = e->next_gaps;
    // The piece it broke in goes on, unless it broke at its end.
    const Seg *in = &r->segs[e->piece];
    piece = e->end >= in->start + in->length ? e->piece + 1 : e->piece;
  }
}

static Run pieces_of(SetBreaker *b, int32_t number, float width, Stand *s) {
  const ReadParagraph *p = &b->chapter->paragraphs[number];
  ReadSpan span = {p->span.from, p->span.to - 1};
  if (p->marker) {
    int32_t after;
    s->tab = set_tab(b, p, &after);
    span.from = after;
  }
  if (span.to <= span.from) return (Run){0};
  return b->pieces && read_span_length(b->pieces->paragraphs[number - b->base]) ? words(b, number) : shaped(b, p, span, width, 0);
}

void set_paragraph(SetBreaker *b, int32_t number, float width, const SetRoom *beside, int32_t rooms) {
  const ReadParagraph *p = &b->chapter->paragraphs[number];
  Stand s = {.p = p, .number = number, .width = width, .times = times(b, p), .vertical = b->vertical};
  size_t first = b->lines.count;
  if (b->widths) b->widths[number] = width;
  b->broken.count = 0;
  if (b->chapter->ruby_count || b->marked) set_above(b->chapter, p->span, &s.over, &s.under);
  if (b->annotated && !p->heading) s.over = read_most(s.over, p->size * SET_READING_ROOM);
  Run all = pieces_of(b, number, width, &s);
  int32_t near = rooms ? beside->lines : 0;
  // A line feed in a paragraph ends a line and begins another as if nothing had been before.
  for (int32_t from = 0; from < all.count;) {
    int32_t to = from;
    while (!all.segs[to].hard && to < all.count - 1) to++;
    Run r = {all.segs + from, to + 1 - from, 0, all.segs[from].x, all.segs[from].gaps};
    bool last = to == all.count - 1;
    for (;;) {
      while (rooms && near <= 0) near = --rooms ? (++beside)->lines : 0;
      s.left = rooms ? beside->left : 0;
      s.right = rooms ? beside->right : 0;
      find(b, &r, &s);
      int32_t most = near > 0 && (int32_t)b->points.count > near ? near : (int32_t)b->points.count;
      put(b, &r, &s, most, last);
      near -= most;
      if (most == (int32_t)b->points.count) break;
      const SetPoint *e = &b->points.items[most - 1];
      const Seg *in = &r.segs[e->piece];
      bool whole = e->end >= in->start + in->length;
      r = (Run){r.segs + e->piece + whole, r.count - e->piece - whole, whole ? 0 : e->end - in->start, e->next_x, e->next_gaps};
    }
    from = to + 1;
  }
  if (b->lines.count == first) {
    // Nothing in it, or only a bullet: a line all the same.
    int32_t end = p->span.to - 1;
    float high = p->size * s.times, left, right;
    sides(&s, &left, &right);
    ReadLine line = {.start = p->span.from, .end = end, .paragraph = number, .x = p->right_to_left ? width - right - s.tab : left, .width = s.tab, .last = true, .height = high, .top = high * .75f, .ascent = high * .75f, .descent = high * .25f};
    AZA_PUSH(&b->lines, line);
    AZA_PUSH(&b->fits, ((SetFit){0, 1}));
  } else {
    b->lines.items[first].start = p->span.from;
  }
  if (b->arena.last) aza_arena_free(&b->arena);
}

bool set_longer(SetBreaker *b, int32_t number, float width, int32_t lines, double *cost) {
  const ReadParagraph *p = &b->chapter->paragraphs[number];
  if (p->align != READ_JUSTIFIED || p->heading || p->marker) return false;
  Stand s = {.p = p, .number = number, .width = width, .times = times(b, p), .vertical = b->vertical};
  if (b->chapter->ruby_count || b->marked) set_above(b->chapter, p->span, &s.over, &s.under);
  if (b->annotated) s.over = read_most(s.over, p->size * SET_READING_ROOM);
  b->broken.count = 0;
  Run all = pieces_of(b, number, width, &s);
  bool one = all.count > 0, found = false;
  for (int32_t k = 0; k + 1 < all.count; k++) one &= !all.segs[k].hard;
  if (one) {
    ready(b, &s);
    b->shunned = -1;
    b->by_line = true;
    for (int32_t k = 0, hyphens = 0; hyphens <= p->hyphens && !found; k++) {
      b->guesses = k < GUESSES;
      weigh_all(b, &all, 1, hyphens);
      double longer = INFINITY;
      int32_t last = -1;
      const Seg *end = &all.segs[all.count - 1];
      for (int32_t i = (int32_t)b->nodes.count - 1; i > 0 && b->nodes.items[i].at.piece == all.count - 1; i--) {
        const SetNode *n = &b->nodes.items[i];
        if (n->at.hyphen || n->at.end != end->start + end->length || n->line != lines) continue;
        longer = n->cost;
        last = i;
      }
      if (last < 0) {
        hyphens++;
        k = -1;
        continue;
      }
      turn_round(b, last);
      if (!honest(b, &all)) continue;
      *cost = longer / (double)lines;
      put(b, &all, &s, INT32_MAX, true);
      b->lines.items[b->lines.count - (size_t)lines].start = p->span.from;
      found = true;
    }
    b->by_line = false;
  }
  if (b->arena.last) aza_arena_free(&b->arena);
  return found;
}

void set_widths(SetBreaker *b, int32_t number, float width, float *least, float *most) {
  const ReadParagraph *p = &b->chapter->paragraphs[number];
  Stand s = {.p = p, .number = number, .width = width, .vertical = b->vertical};
  Run r = pieces_of(b, number, width, &s);
  double begun = 0, word = 0;
  float into = p->marker ? s.tab - set_hanging(p) : p->first, longest = 0, line = 0;
  for (int32_t k = 0; k < r.count; k++) {
    const Seg *g = &r.segs[k];
    if (k == 0 || r.segs[k - 1].hard) begun = g->x;
    if (k == 0 || r.segs[k - 1].open) word = g->x;
    longest = read_most(longest, (float)(g->x + (double)g->width - word));
    line = read_most(line, (float)(g->x + (double)g->width - begun));
  }
  // And a hair, so that what was measured in one sum fits in another.
  *least = longest + p->left + p->right + .25f;
  *most = line + p->left + p->right + read_most(0, into) + .25f;
  if (b->arena.last) aza_arena_free(&b->arena);
}
