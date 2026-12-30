// A page of a chapter, or all of it as one tall column: drawn, and asked what is where. Lines know `x` along themselves and `y` from one to the next; here that
// becomes a place on the screen: as it is, or, on a vertical page, down and to the left, or to the right.
#include "set_inside.h"

typedef struct {
  ReadLeaf leaf;
  const ReadSetting *s;                                         // held
  int32_t columns;
  float x[2], y;                                                // each column's corner: where its lines start. Vertical: its right edge, or its left if lines follow to the right
  bool from_left;
} Leaf;

static const Leaf *leaf_of(const ReadLeaf *l) { return (const Leaf *)l; }

// ---- from lines to the screen and back

static ReadBox box_on(const Leaf *l, int32_t column, float x, float y, float w, float h) {
  if (l->from_left) return (ReadBox){l->x[column] + y, l->y + x, h, w};
  return l->leaf.vertical ? (ReadBox){l->x[column] - y - h, l->y + x, h, w} : (ReadBox){l->x[column] + x, l->y + y, w, h};
}

// Something on a line: `up` and down from its baseline. Whichever way lines follow, the letters' heads are to the right.
static ReadBox box_in(const Leaf *l, int32_t column, const ReadLine *line, float down, float x, float y, float w, float h) {
  float base = line->y + down + line->top;
  if (l->from_left) return (ReadBox){l->x[column] + line->y * 2 + down * 2 + line->height - base - y - h, l->y + x, h, w};
  return box_on(l, column, x, base + y, w, h);
}

static void off(const Leaf *l, int32_t column, float px, float py, float *x, float *y) {
  *x = l->leaf.vertical ? py - l->y : px - l->x[column];
  *y = l->from_left ? px - l->x[column] : l->leaf.vertical ? l->x[column] - px : py - l->y;
}

static int32_t column_number(const Leaf *l, int32_t column) { return l->leaf.page * (l->s->scroll ? 1 : l->s->geometry.columns > 1 ? 2 : 1) + column; }

// A column's lines between two heights: all of a page's, and of a tall one only those near.
static ReadSpan lines_in(const Leaf *l, int32_t column, float top, float foot) {
  const ReadSetting *s = l->s;
  ReadSpan all = s->pages[l->leaf.page].columns[column];
  if (!s->scroll || all.to <= all.from) return all;
  int32_t from, to;
  if (s->bands) {
    READ_PARTITION(from, s->band_count, k, s->bands[k].gap + s->bands[k].high <= top);
    READ_PARTITION(to, s->band_count, k, s->bands[k].gap < foot);
    return (ReadSpan){from < s->band_count ? s->bands[from].line : s->line_count, to < s->band_count ? s->bands[to].line : s->line_count};
  }
  READ_PARTITION(from, s->line_count, k, s->lines[k].y + s->lines[k].height <= top);
  READ_PARTITION(to, s->line_count, k, s->lines[k].y < foot);
  return (ReadSpan){from, to > from ? to : from};
}

// ---- lines, held while they are looked at

typedef struct { const ReadSetting *s; const SetMade *made; int32_t group; } Hold;

static const SetLine *hold(Hold *h, const ReadSetting *s, int32_t line) {
  int32_t group = line / SET_TOGETHER;
  if (!h->made || h->group != group) {
    aza_snap_drop(h->made);
    *h = (Hold){s, set_made(s, group), group};
  }
  return &h->made->lines[line % SET_TOGETHER];
}

static float caret_x(const ReadLine *line, const SetFit *fit, const SetLine *made, int32_t at) {
  int32_t n = line->end - line->start, k = at - line->start;
  return line->x + (n > 0 ? made->carets[k < 0 ? 0 : k > n ? n : k] : 0) * fit->stretch;
}

typedef struct { float from, to; } Piece;

// What some of a line's characters take of it, from the line's column's edge: more than one piece where both directions meet.
static int32_t pieces(const ReadLine *line, const SetFit *fit, const SetLine *made, ReadSpan span, Piece *out, int32_t most) {
  int32_t count = 0;
  for (int32_t r = 0; r < made->stretch_count; r++) {
    const SetStretch *own = &made->stretches[r];
    int32_t from = span.from > own->span.from ? span.from : own->span.from, to = span.to < own->span.to ? span.to : own->span.to;
    if (to <= from) continue;
    // At an end of the stretch, its own edge: where directions meet, a character has two places.
    float a = from == own->span.from ? (own->right_to_left ? own->to : own->from) : made->carets[from - line->start];
    float b = to == own->span.to ? (own->right_to_left ? own->from : own->to) : made->carets[to - line->start];
    Piece piece = {line->x + read_least(a, b) * fit->stretch, line->x + read_most(a, b) * fit->stretch};
    if (count && fabsf(out[count - 1].to - piece.from) < .5f) out[count - 1].to = read_most(out[count - 1].to, piece.to);
    else if (count < most) out[count++] = piece;
  }
  return count;
}

enum { PIECES = 64 };

// ---- drawing

static float light(uint32_t rgb) {
  float all = 0;
  static const float share[3] = {.2126f, .7152f, .0722f};
  for (int32_t k = 0; k < 3; k++) {
    float v = (float)(rgb >> (16 - k * 8) & 0xFF) / 255;
    all += share[k] * (v <= .04045f ? v / 12.92f : powf((v + .055f) / 1.055f, 2.4f));
  }
  return all;
}

static float apart(uint32_t a, uint32_t b) {
  float x = light(a), y = light(b);
  return (read_most(x, y) + .05f) / (read_least(x, y) + .05f);
}

// The colour a style is written in: the book's own where it says something ink wouldn't, and can be read on this paper.
static uint32_t ink_of(const ReadTextStyle *t, const ReadPaper *paper) {
  if (t->link >= 0) return paper->link;
  if (!(t->color >> 24)) return paper->ink;
  uint32_t own = t->color & 0xFFFFFF, r = own >> 16, g = own >> 8 & 0xFF, b = own & 0xFF, most = r > g ? r : g, least = r < g ? r : g;
  most = most > b ? most : b;
  least = least < b ? least : b;
  if (most - least < 16 && most < 64) return paper->ink;
  return apart(own, paper->page) >= 3 ? own : paper->ink;
}

// Whether the book itself writes there in a colour that can be read on it.
static bool written_on(uint32_t ground, uint32_t written) { return written >> 24 && ground >> 24 == 0xFF && apart(ground & 0xFFFFFF, written & 0xFFFFFF) >= 3; }

// A ground the ink can be read on, or the colour the book writes there in; otherwise the ink itself, very thin.
static void ground_of(uint32_t ground, uint32_t written, const ReadPaper *paper, uint32_t *color, float *alpha) {
  bool good = apart(ground & 0xFFFFFF, paper->ink) >= 4.5f || written_on(ground, written);
  *color = good ? ground & 0xFFFFFF : paper->ink;
  *alpha = good ? (float)(ground >> 24) / 255 : .08f;
}

static bool meets(ReadBox a, ReadBox b) { return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h; }

static void draw_plate(const Leaf *l, int32_t column, const SetPlate *p, const ReadPainter *to, const ReadPaper *paper, ReadBox seen) {
  ReadBox r = box_on(l, column, p->x, p->y, p->w, p->h);
  if (!meets(r, seen)) return;
  if (p->ground >> 24) {
    uint32_t color;
    float alpha;
    ground_of(p->ground, p->written, paper, &color, &alpha);
    to->box(to->context, r, 0, color, alpha);
  }
  uint32_t faint = 0;
  for (int32_t k = 0; k < 24; k += 8) faint |= (uint32_t)roundf((float)(paper->ink >> k & 0xFF) * .3f + (float)(paper->page >> k & 0xFF) * .7f) << k;
  for (int32_t k = 0; k < 4; k++) {
    if (!(p->edges & 1 << k)) continue;
    // Not seen through, or there would be a dot wherever two of them cross.
    uint32_t edge = p->edge[k], color = edge >> 24 && apart(edge & 0xFFFFFF, paper->page) >= 1.25f ? edge & 0xFFFFFF : edge >> 24 ? paper->ink : faint;
    float alpha = edge >> 24 ? (float)(edge >> 24) / 255 : 1, thick = p->thick[k] > 0 ? p->thick[k] : 1;
    ReadBox side = k == 0 ? box_on(l, column, p->x, p->y, p->w, thick) : k == 1 ? box_on(l, column, p->x + p->w - thick, p->y, thick, p->h)
                 : k == 2 ? box_on(l, column, p->x, p->y + p->h - thick, p->w, thick) : box_on(l, column, p->x, p->y, thick, p->h);
    to->box(to->context, side, 0, color, alpha);
  }
}

// What a line is written on: the paper, or a dark ground of the book's that is kept because its words are written light. The ink is then whatever can be read there.
static ReadPaper under_line(const ReadChapter *c, int32_t paragraph, const ReadPaper *paper) {
  const ReadParagraph *p = &c->paragraphs[paragraph];
  uint32_t ground = 0;
  ReadSpan of = {0};
  for (int32_t k = p->box; k >= 0 && !ground; k--) {
    if (c->boxes[k].paragraphs.to <= paragraph) continue;
    if (p->cell >= 0 && c->boxes[k].cell != p->cell && c->cells[p->cell].ground) break;   // it is round the table
    ground = c->boxes[k].ground, of = c->boxes[k].paragraphs;
  }
  if (!ground && p->cell >= 0) ground = c->cells[p->cell].ground, of = c->cells[p->cell].paragraphs;
  if (!ground || apart(ground & 0xFFFFFF, paper->ink) >= 4.5f || !written_on(ground, set_written(c, of))) return *paper;
  ground &= 0xFFFFFF;
  uint32_t ink = apart(0xFFFFFF, ground) >= apart(0, ground) ? 0xFFFFFF : 0;
  return (ReadPaper){.page = ground, .ink = ink, .link = apart(paper->link, ground) >= 4.5f ? paper->link : ink, .dark = paper->dark};
}

// What is written on a line. `down`: for a table's head that stands there again.
static void draw_line(const Leaf *l, int32_t column, int32_t number, float down, const SetLine *made, const ReadPainter *to, const ReadPaper *on) {
  const ReadSetting *s = l->s;
  const ReadLine *line = &s->lines[number];
  const ReadChapter *c = s->chapter;
  const ReadPaper own = c->box_count || c->cell_count ? under_line(c, line->paragraph, on) : *on, *paper = &own;
  float stretch = s->fits[number].stretch;
  for (int32_t pass = 0; pass < 2; pass++) {
    for (int32_t k = 0; k < made->rule_count; k++) {
      const SetRule *rule = &made->rules[k];
      if (rule->ground != (pass == 0)) continue;
      const ReadTextStyle *style = &c->styles[rule->style];
      ReadBox r = box_in(l, column, line, down, line->x + rule->box.x * stretch, rule->box.y, rule->box.w * stretch, rule->box.h);
      uint32_t color = ink_of(style, paper);
      float alpha = 1;
      if (rule->ground) ground_of(style->ground, 0, paper, &color, &alpha);
      to->box(to->context, r, rule->ground ? 2 : 0, color, alpha);
    }
    if (pass) break;
    ReadBox at = box_in(l, column, line, down, line->x, 0, 0, 0);
    for (int32_t k = 0; k < made->ink_count; k++) {
      const SetInk *ink = &made->inks[k];
      float x = at.x + (l->leaf.vertical ? ink->up : 0), y = at.y - (l->leaf.vertical ? 0 : ink->up);
      to->glyphs(to->context, ink->font, ink->glyphs, ink->count, x, y, stretch, ink->turned, ink_of(&c->styles[ink->style], paper));
    }
  }
  for (int32_t k = 0; k < made->picture_count; k++) {
    const SetPicture *p = &made->pictures[k];
    const ReadPicture *picture = c->pictures[p->picture];
    ReadBox r = box_in(l, column, line, down, line->x + p->box.x * stretch, p->box.y, p->box.w, p->box.h);
    if (picture->kind != READ_RULE) to->picture(to->context, picture, r, paper->dark ? .14f : 0);
    else if (l->leaf.vertical) to->box(to->context, (ReadBox){r.x + r.w / 2, r.y + r.h * .35f, 1, r.h * .3f}, 0, paper->ink, .3f);
    else to->box(to->context, (ReadBox){r.x + r.w * .35f, r.y + r.h / 2, r.w * .3f, 1}, 0, paper->ink, .3f);
  }
}

static ReadBox marked(const Leaf *l, int32_t column, const ReadLine *line, Piece piece, float over) {
  return box_in(l, column, line, 0, piece.from - over, -line->ascent - over, piece.to - piece.from + over * 2, line->ascent + line->descent + over * 2);
}

static void draw(const ReadLeaf *leaf, const ReadPainter *to, const ReadPaper *paper, ReadBox seen, const ReadMark *marks, int32_t count) {
  const Leaf *l = leaf_of(leaf);
  const ReadSetting *s = l->s;
  Hold h = {0};
  for (int32_t column = 0; column < l->columns; column++) {
    float x, top, foot;
    // A line's marks and its raised letters reach a little past it.
    off(l, column, leaf->vertical && !l->from_left ? seen.x + seen.w : seen.x, seen.y, &x, &top);
    foot = top + (leaf->vertical ? seen.w : seen.h) + 4;
    top -= 4;
    int32_t place = column_number(l, column);
    if (s->column_plates) for (int32_t k = s->column_plates[place]; k < s->column_plates[place + 1]; k++) draw_plate(l, column, &s->plates[k], to, paper, seen);
    int32_t head;
    READ_PARTITION(head, s->head_count, k, s->heads[k].column < place);
    if (head < s->head_count && s->heads[head].column == place)
      for (int32_t k = s->heads[head].lines.from; k < s->heads[head].lines.to; k++) draw_line(l, column, k, s->heads[head].down, hold(&h, s, k), to, paper);
    ReadSpan lines = lines_in(l, column, top, foot);
    for (int32_t k = lines.from; k < lines.to && count; k++) {
      const ReadLine *line = &s->lines[k];
      if (line->y + line->height < top || line->y > foot) continue;
      for (int32_t i = 0; i < count; i++) {
        if (!read_span_meets(marks[i].span, (ReadSpan){line->start, line->end})) continue;
        Piece at[PIECES];
        int32_t n = pieces(line, &s->fits[k], hold(&h, s, k), marks[i].span, at, PIECES);
        for (int32_t q = 0; q < n; q++) to->box(to->context, marked(l, column, line, at[q], 1), 3, marks[i].color, marks[i].alpha);
      }
    }
    for (int32_t k = lines.from; k < lines.to; k++) {
      const ReadLine *line = &s->lines[k];
      if (line->y + line->height < top || line->y > foot) continue;
      draw_line(l, column, k, 0, hold(&h, s, k), to, paper);
    }
  }
  aza_snap_drop(h.made);
}

// ---- where things are

static float past(float at, float from, float to) { return at < from ? from - at : at > to ? at - to : 0; }

// The line nearest a point, or -1; and the point as that line's column has it.
static int32_t line_near(const Leaf *l, float px, float py, int32_t *column, float *x, float *y) {
  const ReadSetting *s = l->s;
  float least = INFINITY;
  int32_t best = -1;
  for (int32_t k = 0; k < l->columns; k++) {
    ReadSpan own = s->pages[l->leaf.page].columns[k];
    if (own.to <= own.from) continue;
    float a, b, way;
    off(l, k, px, py, &a, &b);
    way = l->leaf.vertical ? past(b, 0, s->across) : past(a, 0, s->along);
    if (way >= least) continue;
    least = way;
    *column = k;
    *x = a;
    *y = b;
    best = own.from;
  }
  if (best < 0) return -1;
  ReadSpan own = s->pages[l->leaf.page].columns[*column];
  int32_t k;
  if (!s->bands) {
    READ_PARTITION(k, read_span_length(own), i, s->lines[own.from + i].y <= *y);
    return own.from + (k ? k - 1 : 0);
  }
  // Several lines side by side: of those in the same row, the one nearest.
  int32_t first, last;
  READ_PARTITION(first, s->band_count, i, s->bands[i].line < own.from);
  READ_PARTITION(last, s->band_count, i, s->bands[i].line < own.to);
  READ_PARTITION(k, last - first, i, s->bands[first + i].gap <= *y);
  int32_t band = first + (k ? k - 1 : 0), end = band + 1 < last ? s->bands[band + 1].line : own.to;
  best = s->bands[band].line;
  least = INFINITY;
  for (int32_t i = best; i < end; i++) {
    const ReadLine *line = &s->lines[i];
    float way = past(*x, line->x, line->x + line->width) + past(*y, line->y, line->y + line->height);
    if (way >= least) continue;
    least = way;
    best = i;
  }
  return best < own.to ? best : own.to - 1;
}

// The place between two characters nearest a point along a line.
static int32_t place_near(const ReadLine *line, const SetFit *fit, const SetLine *made, float x) {
  float at = (x - line->x) / fit->stretch, least = INFINITY;
  const SetStretch *own = NULL;
  for (int32_t r = 0; r < made->stretch_count; r++) {
    float way = past(at, made->stretches[r].from, made->stretches[r].to);
    if (way < least) {
      least = way;
      own = &made->stretches[r];
    }
  }
  if (!own) return line->start;
  int32_t n = read_span_length(own->span), k;
  const float *carets = made->carets + (own->span.from - line->start);
  READ_PARTITION(k, n, i, own->right_to_left ? carets[i] >= at : carets[i] <= at);
  // Between the one before and the next: characters that share a glyph have no place inside it.
  int32_t before = k ? k - 1 : 0, after = k;
  while (before > 0 && carets[before - 1] == carets[before]) before--;
  float a = carets[before], b = after < n ? carets[after] : own->right_to_left ? own->from : own->to;
  return own->span.from + (fabsf(at - a) <= fabsf(at - b) ? before : after);
}

static int32_t nearest(const ReadLeaf *leaf, float px, float py) {
  const Leaf *l = leaf_of(leaf);
  const ReadSetting *s = l->s;
  int32_t column = 0;
  float x, y;
  int32_t k = line_near(l, px, py, &column, &x, &y);
  if (k < 0) return leaf->span.from;
  const ReadLine *line = &s->lines[k];
  // Above a page's first line and below its last, the ends of them. In a table the nearest line may lie above or below, and is meant.
  if (y < line->y && k == s->pages[leaf->page].columns[column].from) return line->start;
  if (y > line->y + line->height && line->end >= leaf->span.to - 1) return line->end;
  Hold h = {0};
  int32_t at = place_near(line, &s->fits[k], hold(&h, s, k), x);
  aza_snap_drop(h.made);
  return at;
}

static int32_t under(const ReadLeaf *leaf, float px, float py, bool *on) {
  const Leaf *l = leaf_of(leaf);
  const ReadSetting *s = l->s;
  int32_t column = 0;
  float x, y;
  int32_t k = line_near(l, px, py, &column, &x, &y);
  if (on) *on = false;
  if (k < 0) return -1;
  const ReadLine *line = &s->lines[k];
  if (on) *on = y >= line->y && y <= line->y + line->height && x >= line->x - 2 && x <= line->x + line->width + 2;
  if (line->end <= line->start) return line->start;
  Hold h = {0};
  const SetLine *made = hold(&h, s, k);
  int32_t near = place_near(line, &s->fits[k], made, x), found = near < line->end ? near : line->end - 1;
  // The character the point is over may be the one before the nearest caret.
  for (int32_t at = near - 1; at <= near; at++) {
    if (at < line->start || at >= line->end) continue;
    Piece piece[2];
    int32_t n = pieces(line, &s->fits[k], made, (ReadSpan){at, at + 1}, piece, 2);
    if (n && x >= piece[0].from && x <= piece[0].to && piece[0].to > piece[0].from) {
      found = at;
      break;
    }
  }
  aza_snap_drop(h.made);
  return found;
}

static int32_t boxes(const ReadLeaf *leaf, ReadSpan span, ReadBox *out, int32_t most) {
  const Leaf *l = leaf_of(leaf);
  const ReadSetting *s = l->s;
  int32_t count = 0;
  Hold h = {0};
  if (span.to <= span.from) return 0;
  for (int32_t column = 0; column < l->columns; column++) {
    ReadSpan own = s->pages[leaf->page].columns[column];
    int32_t from = set_line_of(s, span.from);
    if (from < own.from) from = own.from;
    for (int32_t k = from; k < own.to && s->lines[k].start < span.to && count < most; k++) {
      const ReadLine *line = &s->lines[k];
      if (!read_span_meets(span, (ReadSpan){line->start, line->end})) continue;
      Piece at[PIECES];
      int32_t n = pieces(line, &s->fits[k], hold(&h, s, k), span, at, PIECES);
      for (int32_t q = 0; q < n && count < most; q++) {
        ReadBox r = marked(l, column, line, at[q], 0);
        r.w = read_most(1, r.w);
        r.h = read_most(1, r.h);
        out[count++] = r;
      }
    }
  }
  aza_snap_drop(h.made);
  return count;
}

static ReadBox caret(const ReadLeaf *leaf, int32_t at) {
  const Leaf *l = leaf_of(leaf);
  const ReadSetting *s = l->s;
  for (int32_t column = 0; column < l->columns; column++) {
    ReadSpan own = s->pages[leaf->page].columns[column];
    int32_t k = set_line_of(s, at);
    // Where a word is broken, it is still at the end of its first part.
    if (k > own.from && s->lines[k].start == at && s->lines[k - 1].end == at && s->lines[k - 1].hyphen) k--;
    if (k < own.from || k >= own.to) continue;
    const ReadLine *line = &s->lines[k];
    Hold h = {0};
    float x = caret_x(line, &s->fits[k], hold(&h, s, k), at);
    aza_snap_drop(h.made);
    return box_in(l, column, line, 0, x, -line->ascent, 2, line->ascent + line->descent);
  }
  return (ReadBox){0};
}

static bool from_right(const ReadLeaf *leaf, int32_t at) {
  const ReadChapter *c = leaf_of(leaf)->s->chapter;
  return c->paragraph_count > 0 && c->paragraphs[read_chapter_paragraph(c, at)].right_to_left;
}

static int32_t link_at(const ReadLeaf *leaf, float x, float y) {
  bool on;
  int32_t at = under(leaf, x, y, &on);
  return at >= 0 && on ? read_chapter_link(leaf_of(leaf)->s->chapter, at) : -1;
}

static float y_of(const ReadLeaf *leaf, int32_t at) {
  const Leaf *l = leaf_of(leaf);
  return l->s->line_count ? l->s->lines[set_line_of(l->s, at)].y : 0;
}

static int32_t at_y(const ReadLeaf *leaf, float y) {
  const Leaf *l = leaf_of(leaf);
  if (!l->s->line_count) return leaf->span.from;
  ReadSpan lines = lines_in(l, 0, y, INFINITY);
  return l->s->lines[lines.from < l->s->line_count ? lines.from : l->s->line_count - 1].start;
}

static void copied(const ReadLeaf *leaf, ReadSpan span, AzaBuf *out) { read_chapter_text(leaf_of(leaf)->s->chapter, span, out); }

static int32_t picture_at(const ReadLeaf *leaf, float px, float py, const ReadPicture **out, ReadBox *box) {
  const Leaf *l = leaf_of(leaf);
  const ReadSetting *s = l->s;
  int32_t column = 0, found = -1;
  float x, y;
  int32_t k = line_near(l, px, py, &column, &x, &y);
  if (k < 0 || !s->chapter->picture_count) return -1;
  const ReadLine *line = &s->lines[k];
  Hold h = {0};
  const SetLine *made = hold(&h, s, k);
  for (int32_t i = 0; i < made->picture_count && found < 0; i++) {
    const SetPicture *p = &made->pictures[i];
    const ReadPicture *picture = s->chapter->pictures[p->picture];
    ReadBox r = box_in(l, column, line, 0, line->x + p->box.x * s->fits[k].stretch, p->box.y, p->box.w, p->box.h);
    if (picture->kind == READ_RULE || px < r.x || px > r.x + r.w || py < r.y || py > r.y + r.h) continue;
    found = p->picture;
    if (out) *out = picture;
    if (box) *box = r;
  }
  aza_snap_drop(h.made);
  return found;
}

static const ReadLeafWay way = {draw, nearest, under, boxes, caret, from_right, link_at, y_of, at_y, copied, picture_at};

// ---- making one

static void end_leaf(void *snap) { aza_snap_drop(((Leaf *)snap)->s); }

const ReadLeaf *read_setting_leaf(const ReadSetting *s, int32_t page) {
  if (page < 0 || page >= s->page_count) return NULL;
  Leaf *l = aza_snap_new(sizeof *l, end_leaf);
  const ReadChapter *c = s->chapter;
  const ReadGeometry *g = &s->geometry;
  l->s = aza_snap_hold(s);
  l->columns = s->pages[page].column_count;
  l->leaf = (ReadLeaf){.way = &way, .w = g->width, .h = g->height, .part = c->part, .page = page, .span = s->pages[page].span, .units = c->units, .length = c->length, .links = c->links, .link_count = c->link_count, .vertical = g->vertical};
  l->y = READ_EDGE;
  l->from_left = g->vertical && c->from_left;
  // Of two columns the first is where reading starts.
  bool back = g->columns > 1 && !s->scroll && ((g->vertical && !c->from_left) || (c->paragraph_count && c->paragraphs[0].right_to_left));
  for (int32_t k = 0; k < 2; k++) l->x[k] = read_column_x(g, back ? 1 - k : k) + (g->vertical && !c->from_left ? g->column : 0);
  if (s->scroll) {
    float all = ceilf(s->height);
    if (g->vertical) {
      l->leaf.w = all;
      l->x[0] = all;
    } else {
      l->leaf.h = all;
      l->y = 0;
    }
  }
  return &l->leaf;
}
