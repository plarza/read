// What stands at the side: pictures, boxes, notes in the margin and large first letters, and the paragraphs that run round them. Two of them stand beside each other where
// there is room for both, and else the second below the first. What is beside a float is one band with it; what goes on below is bands like any other.
#include "set_inside.h"

#include <CoreText/CoreText.h>

enum { SIDES = 8, ROOMS = 16, TURNS = 4 };                      // floats that stand at once; changes of a paragraph's width; how often its lines are broken anew for them
#define SHORT_WORDS 9.f                                         // so many ems must be left beside a float,
#define SHORT_CAP 5.f                                           // and beside large letters
#define APART .75f                                              // between a float and the text, in the text's size; and between large letters and theirs
#define APART_CAP .1f

typedef struct { float from, to, top, foot, apart; bool right; int32_t paragraph; } Side;      // where one stands
typedef struct {
  SetShare *s;
  SetIn in;
  float width, y;                                               // of all of it; how far down the next paragraph begins
  Side sides[SIDES];
  int32_t count;
  SetRoom rooms[ROOMS];                                         // what the paragraph in hand has
  int32_t room_count;
} Around;

static bool meets(const Side *a, float top, float foot) { return a->top < foot - .5f && a->foot > top + 1; }

static float foot_of(const Around *a) {
  float foot = 0;
  for (int32_t k = 0; k < a->count; k++) foot = read_most(foot, a->sides[k].foot);
  return foot;
}

// How much further in a paragraph's text stands between two heights.
static void room_at(const Around *a, const ReadParagraph *p, float top, float foot, float *left, float *right) {
  *left = *right = 0;
  for (int32_t k = 0; k < a->count; k++) {
    const Side *side = &a->sides[k];
    if (!meets(side, top, foot)) continue;
    if (side->right) *right = read_most(*right, a->width - side->from + side->apart - p->right);
    else *left = read_most(*left, side->to + side->apart + (p->right_to_left ? 0 : set_hanging(p)) - p->left);   // with its bullet
  }
}

// The rooms of a paragraph whose lines are as high as those from `line` on. False: one of them is too narrow for words.
static bool rooms_of(Around *a, const ReadParagraph *p, float y, size_t line) {
  const SetBreaker *b = &a->s->b;
  size_t n = b->lines.count - line;
  a->room_count = 0;
  for (size_t i = 0; y < foot_of(a) - 1; i++) {
    float high = read_most(1, b->lines.items[line + (i < n ? i : n - 1)].height), left, right;
    room_at(a, p, y, y + high, &left, &right);
    if (a->width - p->left - p->right - left - right < p->size * SHORT_CAP) return false;
    SetRoom *last = a->room_count ? &a->rooms[a->room_count - 1] : NULL;
    if (last && fabsf(last->left - left) < .01f && fabsf(last->right - right) < .01f) last->lines++;
    else if (a->room_count == ROOMS) return false;
    else a->rooms[a->room_count++] = (SetRoom){left, right, 1};
    y += high;
  }
  return true;
}

// Sets a paragraph from `y` on, its lines round what stands there: how high they are decides how many are beside it, and how long they are how high. False: it has no room there.
static bool round_it(Around *a, int32_t paragraph, float y) {
  SetBreaker *b = &a->s->b;
  const ReadParagraph *p = &b->chapter->paragraphs[paragraph];
  size_t line = b->lines.count;
  a->room_count = 0;
  for (int32_t turn = 0; turn < TURNS; turn++) {
    SetRoom was[ROOMS];
    int32_t count = a->room_count;
    memcpy(was, a->rooms, sizeof was);
    b->lines.count = b->fits.count = line;
    set_paragraph(b, paragraph, a->width, was, count);
    if (!rooms_of(a, p, y, line)) {
      b->lines.count = b->fits.count = line;
      return false;
    }
    if (a->room_count == count && !memcmp(was, a->rooms, (size_t)count * sizeof *was)) return true;
  }
  return true;
}

// What a paragraph's own type has above its first line's letters.
static float above_capitals(SetShare *s, int32_t paragraph, const ReadLine *line) {
  const ReadChapter *c = s->b.chapter;
  return read_most(0, line->top - (float)CTFontGetCapHeight(read_font_ref(s->b.type, read_font(s->b.type, c, c->paragraphs[paragraph].style))));
}

// Large first letters, drawn so large that they stand from the top of the first line's letters to the foot of a later one, and take those lines and nothing above or below them.
static float set_cap(SetShare *s, int32_t cap, int32_t beside, const ReadLine *line, float width, float *wide) {
  SetBreaker *b = &s->b;
  const ReadChapter *c = b->chapter;
  float large = (float)CTFontGetCapHeight(read_font_ref(b->type, read_font(b->type, c, c->styled[read_chapter_styled(c, c->paragraphs[cap].span.from)].style))), least;
  float small = (float)CTFontGetCapHeight(read_font_ref(b->type, read_font(b->type, c, c->paragraphs[beside].style)));
  int32_t lines = (int32_t)read_most(2, 1 + roundf((large - small) / line->height));
  float scale = ((float)(lines - 1) * line->height + small) / read_most(1, large);
  set_widths(b, cap, width, &least, wide);
  *wide += .5f;
  s->lefts[cap] = 0;
  size_t own = b->lines.count;
  s->firsts[cap] = (int32_t)own;
  set_paragraph(b, cap, *wide, NULL, 0);
  set_scale(b, own, scale);
  *wide *= scale;
  s->scales[cap] = scale;
  ReadLine *is = &b->lines.items[own];
  is->y = 0;
  is->height = (float)lines * line->height;
  is->top = line->top + (float)(lines - 1) * line->height;
  is->ascent = read_least(is->ascent, is->top);
  is->descent = read_least(is->descent, is->height - is->top);
  return is->height;
}

// How wide a float is, of the room it has.
static float width_of(SetShare *s, const ReadFloat *f, float room) {
  float wide = f->wide > 0 ? f->wide * room : f->points;
  if (wide <= 0) {
    float least, most;
    for (int32_t p = f->paragraphs.from; p < f->paragraphs.to; p++) {
      if (s->b.chapter->paragraphs[p].cell != f->cell) continue;
      set_widths(&s->b, p, room, &least, &most);
      wide = read_most(wide, most + .5f);
    }
    int32_t t;
    READ_PARTITION(t, s->b.chapter->table_count, i, s->b.chapter->tables[i].paragraphs.to <= f->paragraphs.from);
    for (; t < s->b.chapter->table_count && s->b.chapter->tables[t].paragraphs.to <= f->paragraphs.to; t++) {
      if (s->b.chapter->tables[t].cell != f->cell) continue;
      set_table_widths(s, t, room, &least, &most);
      wide = read_most(wide, most + .5f);
    }
    wide = read_least(wide, room * .5f);
  }
  return read_least(wide, room);
}

// Sets a float and finds it a place, from `y` on beside paragraph `at`. False: there is none, and nothing is set.
static bool place(Around *a, const ReadFloat *f, int32_t at, float y, float most) {
  SetShare *s = a->s;
  SetBreaker *b = &s->b;
  const ReadChapter *c = b->chapter;
  const ReadParagraph *own = &c->paragraphs[f->paragraphs.from], *text = &c->paragraphs[at];
  if (a->count == SIDES) return false;
  bool cap = own->cap && s->scales;
  float room = a->width - f->inset[0] - f->inset[1], wide, high, apart = text->size * (cap ? APART_CAP : APART), top = y + read_most(0, own->before - text->before);
  SetPiece piece = set_since(s, f->paragraphs);
  // The lines it will be beside, as they'd be without it.
  if (!round_it(a, at, y)) return false;
  ReadLine first = b->lines.items[piece.line];
  float down = 0, lift = 0;
  if (!cap && f->from > text->span.from) for (size_t i = piece.line; i + 1 < b->lines.count && b->lines.items[i + 1].start <= f->from; i++) down += b->lines.items[i].height;
  float letters = above_capitals(s, at, &first);
  b->lines.count = b->fits.count = piece.line;
  if (cap) {
    high = set_cap(s, f->paragraphs.from, at, &first, room, &wide);
  } else {
    wide = width_of(s, f, room);
    high = set_piece(s, f->paragraphs, wide, (SetIn){f->cell, (int32_t)(f - c->floats)});
    // A picture's head stands as high as the letters beside it.
    if (c->units[own->span.from] == 0xFFFC && set_before(s, f->paragraphs.from) <= 0) lift = read_most(0, letters - 2);
    // And one line of words stands on the same line as they do: the number of a verse.
    else if (b->lines.count == piece.line + 1 && own->box == f->box) lift = read_most(0, first.top - b->lines.items[piece.line].top);
    top += lift;
    // Beside the words it is in, if they aren't too far down the page for it.
    if (top + down + high <= most) top += down;
  }
  bool across = false;
  for (int32_t k = 0; k < a->count; k++) if (own->clear & (a->sides[k].right ? 2 : 1)) top = read_most(top, a->sides[k].foot);
  for (int32_t turn = 0; turn <= a->count; turn++) {
    float left = f->inset[0], right = a->width - f->inset[1], next = INFINITY;
    for (int32_t k = 0; k < a->count; k++) {
      const Side *side = &a->sides[k];
      if (!meets(side, top, top + high)) continue;
      next = read_least(next, side->foot);
      across |= side->right != f->right;
      if (side->right) right = read_least(right, side->from - side->apart);
      else left = read_most(left, side->to + side->apart);
    }
    float from = f->right ? right - wide : left, begins = read_most(text->left, f->right ? left : left + wide + apart), ends = read_least(a->width - text->right, f->right ? from - apart : right);
    if (ends - begins >= text->size * (cap ? SHORT_CAP : SHORT_WORDS) && top + high <= most) {
      set_move(s, &piece, from, top);
      a->sides[a->count++] = (Side){from, from + wide, top, top + high + f->below, apart, f->right, f->paragraphs.from};
      return true;
    }
    if (isinf(next)) break;
    // No line goes between two of them that leave no room for words: this one begins with a line that is wholly below the other.
    top = across ? read_most(next, y + ceilf((next - 1 - y) / first.height) * first.height + lift) : next;
  }
  set_undo(s, &piece);
  return false;
}

// Whether a paragraph goes below one that stands there: not below its own.
static bool clears(const ReadChapter *c, int32_t p, const Side *side) {
  const ReadFloat *f = &c->floats[c->paragraphs[side->paragraph].beside];
  return c->paragraphs[p].clear & (side->right ? 2 : 1) && !(f->inside && f->at <= p && p - f->at < SIDES && c->paragraphs[p - 1].beside >= 0);
}

// A frame that ends with a paragraph holds what floats in it to its foot.
static void close_frames(Around *a, int32_t p) {
  const ReadChapter *c = a->s->b.chapter;
  for (int32_t k = c->paragraphs[p].box; k >= 0; k--) {
    if (c->boxes[k].paragraphs.to < p + 1) continue;            // one before it
    if (c->boxes[k].paragraphs.to > p + 1) return;
    for (int32_t i = 0; i < a->count; i++) if (a->sides[i].paragraph >= c->boxes[k].paragraphs.from) a->y = read_most(a->y, a->sides[i].foot);
  }
}

// What the frames take that begin with a float but are round what is beside it too.
static float round_float(const SetShare *s, const ReadFloat *f) {
  const ReadFrame *boxes = s->b.chapter->boxes;
  float all = 0;
  for (int32_t k = f->box; s->above && k >= 0 && boxes[k].paragraphs.from == f->paragraphs.from; k--) all += boxes[k].over + boxes[k].thick[0];
  return read_least(all, s->above ? s->above[f->paragraphs.from] : 0);
}

typedef enum { ENDED, BELOW, NOWHERE } Went;                     // nothing stands beside any more; the last paragraph goes on below, from `rest` on; a float had no place, and nothing was set

// Goes on from a paragraph for as long as something stands beside, or, `whole`, to the limit.
static Went go(Around *a, int32_t *paragraph, int32_t limit, bool whole, float most, size_t *rest) {
  SetShare *s = a->s;
  SetBreaker *b = &s->b;
  const ReadChapter *c = b->chapter;
  int32_t p = *paragraph;
  const int32_t in = a->in.cell, within = a->in.beside, start = p;
  for (bool first = true; p < limit;) {
    const ReadParagraph *own = &c->paragraphs[p];
    *paragraph = p;
    if (own->aside && !b->asides) {
      s->firsts[p++] = (int32_t)b->lines.count;
      continue;
    }
    if (!whole && p > start && a->y >= foot_of(a) - 1) return ENDED;
    if (own->page_before && !first && !whole) return ENDED;
    float gap = first ? 0 : own->before;
    if (own->cell >= 0 && own->cell != in) {
      // A table stands below what is at the side.
      if (!whole) return ENDED;
      int32_t t = set_table_at(c, own->cell, in);
      ReadSpan all = c->tables[t].paragraphs;
      a->y = read_most(a->y, foot_of(a)) + gap;
      SetPiece piece = set_since(s, all);
      float high = set_table_piece(s, t, a->width);
      set_move(s, &piece, 0, a->y);
      a->y += high;
      p = all.to;
      first = false;
      continue;
    }
    if (own->beside >= 0 && own->beside != within) {
      const ReadFloat *f = &c->floats[own->beside];
      int32_t at = f->paragraphs.to;
      while (at < limit && (c->paragraphs[at].aside || (c->paragraphs[at].beside >= 0 && c->paragraphs[at].beside != within))) at++;   // others may come between it and the text
      bool alone = at >= limit || (c->paragraphs[at].cell >= 0 && c->paragraphs[at].cell != in) || (f->box >= 0 && c->boxes[f->box].paragraphs.to <= at) || (c->paragraphs[at].clear & (f->right ? 2 : 1) && !f->inside);
      float outer = round_float(s, f), y = a->y + (alone || first ? 0 : c->paragraphs[at].before) + outer;
      if (!alone && f->inside) for (int32_t k = 0; k < a->count; k++) if (clears(c, at, &a->sides[k])) y = a->y = read_most(a->y, a->sides[k].foot);
      const int32_t begun = s->begun;
      const float less = s->less;
      s->begun = p, s->less = outer;
      bool there = !alone && place(a, f, at, y, most);
      if (!there && !whole) {
        s->begun = begun, s->less = less;
        return first ? NOWHERE : ENDED;
      }
      if (!there) {
        // By itself, at its side.
        float room = a->width - f->inset[0] - f->inset[1], wide = width_of(s, f, room);
        SetPiece piece = set_since(s, f->paragraphs);
        a->y = read_most(a->y, foot_of(a)) + gap + outer;
        float high = set_piece(s, f->paragraphs, wide, (SetIn){f->cell, own->beside});
        set_move(s, &piece, f->right ? a->width - f->inset[1] - wide : f->inset[0], a->y);
        a->y += high;
        first = false;
        if (f->box >= 0 && c->boxes[f->box].paragraphs.to == f->paragraphs.to) a->y += set_after(s, f->paragraphs.to - 1);
      } else {
        a->y += outer;
      }
      s->begun = begun, s->less = less;
      p = f->paragraphs.to;
      continue;
    }
    for (int32_t k = 0; k < a->count; k++) if (clears(c, p, &a->sides[k])) a->y = read_most(a->y, a->sides[k].foot - gap);
    float y = a->y + gap + set_before(s, p);
    size_t line = b->lines.count;
    s->firsts[p] = (int32_t)line;
    if (s->lefts) s->lefts[p] = 0;
    if (!round_it(a, p, y)) {
      if (!whole && !first) return ENDED;
      y = read_most(y, foot_of(a));
      set_paragraph(b, p, a->width, NULL, 0);
    }
    float foot = foot_of(a), begins = y;
    size_t i = line;
    for (; i < b->lines.count && (whole || y < foot - 1 || i == line); i++) {
      b->lines.items[i].y = y;
      y += b->lines.items[i].height;
    }
    *paragraph = ++p;
    first = false;
    if (i < b->lines.count) {
      a->y = y;
      *rest = i;
      return BELOW;
    }
    a->y = read_most(y, begins + own->high);
    if (set_after(s, p - 1) > 0) {
      close_frames(a, p - 1);
      a->y += set_after(s, p - 1);
    }
  }
  *paragraph = p;
  return ENDED;
}

float set_piece(SetShare *s, ReadSpan paragraphs, float width, SetIn in) {
  Around a = {.s = s, .width = width, .in = in};
  size_t rest;
  int32_t p = paragraphs.from;
  if (paragraphs.to <= paragraphs.from) return 0;
  go(&a, &p, paragraphs.to, true, s->scroll ? INFINITY : s->across * .5f, &rest);
  return read_most(a.y, foot_of(&a));
}

int32_t set_beside(SetShare *s, int32_t number, int32_t limit, float x, float width, float gap, SetIn in) {
  SetBreaker *b = &s->b;
  const ReadChapter *c = b->chapter;
  const ReadFloat *f = &c->floats[c->paragraphs[number].beside];
  SetPiece piece = set_since(s, (ReadSpan){number, limit});
  int32_t at = f->paragraphs.to;
  while (at < limit && c->paragraphs[at].beside >= 0 && c->paragraphs[at].beside != in.beside) at++;
  // The room above is the text's; what comes between that and the text has as much.
  float own = gap >= 0 ? gap : at < limit ? c->paragraphs[at].before : 0;
  Around a = {.s = s, .width = width, .in = in};
  int32_t p = number;
  size_t rest = 0;
  Went went = go(&a, &p, limit, false, s->scroll ? INFINITY : s->across * .5f, &rest);
  if (went == NOWHERE) {
    // Nothing fits beside it: it stands between what is before and after it, where its side is; words as wide as they can.
    set_undo(s, &piece);
    float room = width - f->inset[0] - f->inset[1], wide = width_of(s, f, room);
    int32_t picture;
    READ_PARTITION(picture, c->picture_count, i, c->picture_at[i] < c->paragraphs[f->paragraphs.from].span.from);
    if (picture == c->picture_count || c->picture_at[picture] >= c->paragraphs[f->paragraphs.to - 1].span.to) wide = room;
    if (s->scales) for (int32_t k = f->paragraphs.from; k < f->paragraphs.to; k++) s->scales[k] = 1;
    set_blocks(s, f->paragraphs, x + (f->right ? width - f->inset[1] - wide : f->inset[0]), wide, read_most(own, gap >= 0 ? 0 : c->paragraphs[number].before), (SetIn){f->cell, c->paragraphs[number].beside});
    return f->paragraphs.to;
  }
  piece.paragraphs.to = p;
  size_t end = went == BELOW ? rest : b->lines.count;
  set_move(s, &piece, x, 0);
  for (size_t k = piece.cell; k < s->cells.count; k++) s->cells.items[k].band = (int32_t)s->bands.count;
  AZA_PUSH(&s->bands, ((SetBand){.line = (int32_t)piece.line, .gap = own, .high = read_most(a.y, foot_of(&a)), .cost = set_begins(s, number), .table = -1}));
  if (went != BELOW) return p;
  // The rest of the last paragraph is below.
  const ReadParagraph *last = &c->paragraphs[p - 1];
  s->bands.items[s->bands.count - 1].high = a.y;
  for (size_t i = end; i < b->lines.count; i++) {
    ReadLine *l = &b->lines.items[i];
    bool ends = i + 1 == b->lines.count;
    l->y = 0;
    float cost = set_goes_on(last) + (ends && i > (size_t)s->firsts[p - 1] + 1 ? SET_ALONE : 0) + (l[-1].hyphen ? 8 : 0);
    AZA_PUSH(&s->bands, ((SetBand){.line = (int32_t)i, .high = l->height + (ends ? set_after(s, p - 1) : 0), .cost = cost, .table = -1}));
  }
  return p;
}
