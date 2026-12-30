// A page of a PDF as whoever shows it sees it: where a finger finds words on it, and where words are.
#include "pdf_inside.h"
#include "base/unicode.h"
#include <math.h>
#include <stdatomic.h>

typedef struct {
  ReadLeaf leaf;                                                // first: a leaf is one of these
  AzaArena arena;
  const ReadPdf *pdf;
  ReadBox place;
  float scale;
  const ReadBox *link_boxes;                                    // on the page
  _Atomic(const PdfText *) text;                                // held, once somebody asked
} PdfLeaf;

static void leaf_end(void *snap) {
  PdfLeaf *l = snap;
  const PdfText *t = atomic_load(&l->text);
  if (t) aza_snap_drop(t);
  aza_snap_drop(l->pdf);
  aza_arena_free(&l->arena);
}
static const PdfText *text_of(const ReadLeaf *leaf) {
  PdfLeaf *l = (PdfLeaf *)leaf;
  const PdfText *t = atomic_load_explicit(&l->text, memory_order_acquire), *none = NULL;
  if (t) return t;
  t = pdf_text(l->pdf, leaf->page);
  if (atomic_compare_exchange_strong(&l->text, &none, t)) return t;
  aza_snap_drop(t);
  return none;
}

// ---- where ------------------------------------------------------------------------------------------------------------------------------

static ReadBox on_leaf(const PdfLeaf *l, ReadBox b) { return (ReadBox){l->place.x + b.x * l->scale, l->place.y + b.y * l->scale, b.w * l->scale, b.h * l->scale}; }
static bool upright(const PdfLine *line) { return line->way % 180 == 90; }   // it runs up or down
static float outside(float at, float from, float length) { return read_most(0, read_most(from - at, at - from - length)); }

static const PdfLine *line_near(const PdfText *t, float x, float y) {
  const PdfLine *best = NULL; float least = INFINITY;
  for (int32_t k = 0; k < t->line_count; k++) {
    const PdfLine *line = &t->lines[k];
    float along = outside(x, line->box.x, line->box.w), across = outside(y, line->box.y, line->box.h);
    if (upright(line)) { float other = along; along = across; across = other; }
    float away = along * along + across * across * 16;          // beside a line is nearer than above it
    if (away < least) { least = away; best = line; }
  }
  return best;
}
// The unit of a line a point is on, or the nearest one.
static int32_t unit_near(const PdfText *t, const PdfLine *line, float x, float y) {
  int32_t best = line->span.from; float least = INFINITY;
  for (int32_t k = line->span.from; k < line->span.to; k++) {
    const ReadBox *b = &t->boxes[k];
    float away = upright(line) ? outside(y, b->y, b->h) : outside(x, b->x, b->w);
    if (away < least) { least = away; best = k; }
  }
  return best;
}
static bool within(const PdfText *t, int32_t at) { return at > 0 && at < t->length && (t->units[at] & 0xfc00) == 0xdc00; }   // the second half of a character

static int32_t leaf_nearest(const ReadLeaf *leaf, float x, float y) {
  const PdfLeaf *l = (const PdfLeaf *)leaf; const PdfText *t = text_of(leaf);
  x = (x - l->place.x) / l->scale; y = (y - l->place.y) / l->scale;
  const PdfLine *line = line_near(t, x, y);
  if (!line) return 0;
  int32_t k = unit_near(t, line, x, y);
  const ReadBox *b = &t->boxes[k];
  bool past = upright(line) ? y > b->y + b->h / 2 : x > b->x + b->w / 2;
  if (t->from_right[k] != (line->way == 180 || line->way == 270)) past = !past;
  k += past;
  return k + within(t, k);
}
static int32_t leaf_under(const ReadLeaf *leaf, float x, float y, bool *on) {
  const PdfLeaf *l = (const PdfLeaf *)leaf; const PdfText *t = text_of(leaf);
  x = (x - l->place.x) / l->scale; y = (y - l->place.y) / l->scale;
  const PdfLine *line = line_near(t, x, y);
  if (on) *on = line && outside(x, line->box.x, line->box.w) <= 2 && outside(y, line->box.y, line->box.h) <= 2;
  if (!line) return -1;
  int32_t k = unit_near(t, line, x, y);
  return k - within(t, k);
}

// The first line that ends after a place.
static int32_t line_after(const PdfText *t, int32_t at) { int32_t k; READ_PARTITION(k, t->line_count, i, t->lines[i].span.to <= at); return k; }

static int32_t leaf_boxes(const ReadLeaf *leaf, ReadSpan span, ReadBox *out, int32_t most) {
  const PdfLeaf *l = (const PdfLeaf *)leaf; const PdfText *t = text_of(leaf);
  int32_t count = 0;
  for (int32_t k = line_after(t, span.from); k < t->line_count && t->lines[k].span.from < span.to && count < most; k++) {
    const PdfLine *line = &t->lines[k];
    float left = INFINITY, up = INFINITY, right = -INFINITY, down = -INFINITY;
    for (int32_t i = span.from > line->span.from ? span.from : line->span.from; i < span.to && i < line->span.to; i++) {
      const ReadBox *b = &t->boxes[i];
      left = read_least(left, b->x); right = read_most(right, b->x + b->w); up = read_least(up, b->y); down = read_most(down, b->y + b->h);
    }
    if (right < left) continue;
    // As high as its line all along.
    if (line->way % 180 == 0) { up = line->box.y; down = up + line->box.h; } else if (upright(line)) { left = line->box.x; right = left + line->box.w; }
    out[count++] = on_leaf(l, (ReadBox){left, up, right - left, down - up});
  }
  return count;
}

static ReadBox leaf_caret(const ReadLeaf *leaf, int32_t at) {
  enum { THICK = 2 };
  const PdfLeaf *l = (const PdfLeaf *)leaf; const PdfText *t = text_of(leaf);
  if (!t->line_count) return (ReadBox){l->place.x, l->place.y, 0, 0};
  int32_t k; READ_PARTITION(k, t->line_count, i, t->lines[i].span.to < at);
  if (k == t->line_count) k--;
  const PdfLine *line = &t->lines[k];
  if (at < line->span.from) at = line->span.from;
  bool past = at >= line->span.to;                              // after the last one
  int32_t unit = past ? line->span.to - 1 : at;
  ReadBox b = t->boxes[unit], all = line->box;
  bool far = past != (t->from_right[unit] != (line->way == 180 || line->way == 270));   // at its further edge
  if (upright(line)) { b = on_leaf(l, (ReadBox){all.x, far ? b.y + b.h : b.y, all.w, 0}); b.h = THICK; }
  else { b = on_leaf(l, (ReadBox){far ? b.x + b.w : b.x, all.y, 0, all.h}); b.w = THICK; }
  return b;
}
static bool leaf_from_right(const ReadLeaf *leaf, int32_t at) { const PdfText *t = text_of(leaf); return at >= 0 && at < t->length && t->from_right[at]; }

static int32_t leaf_link(const ReadLeaf *leaf, float x, float y) {
  const PdfLeaf *l = (const PdfLeaf *)leaf;
  int32_t best = -1; float least = 4.01f;                       // a finger is wider than a line of small print
  x = (x - l->place.x) / l->scale; y = (y - l->place.y) / l->scale;
  for (int32_t k = 0; k < leaf->link_count; k++) {
    const ReadBox *b = &l->link_boxes[k];
    float away = read_most(outside(x, b->x, b->w), outside(y, b->y, b->h));
    if (away < least) { least = away; best = k; }
  }
  return best;
}

static float leaf_y_of(const ReadLeaf *leaf, int32_t at) { return leaf_caret(leaf, at).y; }
static int32_t leaf_at_y(const ReadLeaf *leaf, float y) {
  const PdfLeaf *l = (const PdfLeaf *)leaf; const PdfText *t = text_of(leaf);
  int32_t best = 0; float highest = INFINITY;
  y = (y - l->place.y) / l->scale;
  for (int32_t k = 0; k < t->line_count; k++) if (t->lines[k].box.y + t->lines[k].box.h > y && t->lines[k].box.y < highest) {
    highest = t->lines[k].box.y;
    best = t->lines[k].span.from;
  }
  return best;
}

// A line's end is a space, as the lines of a page aren't those of whoever it is pasted for; none after a hyphen, nor between characters that have none.
static void leaf_copied(const ReadLeaf *leaf, ReadSpan span, AzaBuf *out) {
  const PdfText *t = text_of(leaf);
  bool space = false, line = false, any = false; uint32_t before = 0;
  for (int32_t k = span.from > 0 ? span.from : 0; k < span.to && k < t->length;) {
    uint32_t c; int32_t of = pdf_unicode(t->units + k, t->length - k, &c);
    k += of;
    if (aza_is_space(c)) { space = true; line |= c == '\n'; continue; }
    bool joined = line && ((before == '-' && aza_is_alphabetic(c)) || (before >= 0x2e80 && c >= 0x2e80 && !(c >= 0xac00 && c < 0xd7b0)));
    if (space && any && !joined) aza_add_byte(out, ' ');
    aza_add_char(out, c >= 0xd800 && c < 0xe000 ? 0xfffd : c);
    space = line = false; any = true; before = c;
  }
}
static int32_t leaf_picture(const ReadLeaf *l, float x, float y, const ReadPicture **out, ReadBox *box) { (void)l; (void)x; (void)y; (void)out; (void)box; return -1; }

static void leaf_draw(const ReadLeaf *leaf, const ReadPainter *to, const ReadPaper *paper, ReadBox seen, const ReadMark *marks, int32_t count) {
  (void)paper;                                                  // a PDF's pages are its own colours
  const PdfLeaf *l = (const PdfLeaf *)leaf;
  to->box(to->context, l->place, 0, 0xffffff, 1);
  for (int32_t k = 0; k < count; k++) {
    ReadBox boxes[256];
    int32_t n = leaf_boxes(leaf, marks[k].span, boxes, 256);
    for (int32_t i = 0; i < n; i++) {
      ReadBox b = {boxes[i].x - 1, boxes[i].y - 1, boxes[i].w + 2, boxes[i].h + 2};
      if (b.x < seen.x + seen.w && b.x + b.w > seen.x && b.y < seen.y + seen.h && b.y + b.h > seen.y) to->box(to->context, b, 0, marks[k].color, marks[k].alpha);
    }
  }
  to->page(to->context, leaf, l->place, 0);
}

// ---- making one -------------------------------------------------------------------------------------------------------------------------

static const ReadLeafWay way = {
  .draw = leaf_draw, .nearest = leaf_nearest, .under = leaf_under, .boxes = leaf_boxes, .caret = leaf_caret, .from_right = leaf_from_right, .link = leaf_link, .y_of = leaf_y_of,
      .at_y = leaf_at_y,
  .copied = leaf_copied, .picture = leaf_picture,
};

const ReadLeaf *read_pdf_leaf(const ReadPdf *p, int32_t page, float w, float h) {
  if (page < 0 || page >= read_pdf_pages(p) || !(w > 0) || !(h >= 0)) return NULL;
  PdfLeaf *l = aza_snap_new(sizeof *l, leaf_end);
  float wide, high;
  read_pdf_size(p, page, &wide, &high);
  l->pdf = aza_snap_hold(p);
  l->scale = h > 0 ? read_least(w / wide, h / high) : w / wide;
  l->place = (ReadBox){(w - wide * l->scale) / 2, h > 0 ? (h - high * l->scale) / 2 : 0, wide * l->scale, high * l->scale};
  l->leaf = (ReadLeaf){.way = &way, .w = w, .h = h > 0 ? h : high * l->scale, .part = page, .page = page, .span = {0, INT32_MAX}};
  l->leaf.link_count = pdf_links(p, page, &l->arena, &l->leaf.links, &l->link_boxes);
  return &l->leaf;
}
ReadBox read_pdf_place(const ReadLeaf *l) { return ((const PdfLeaf *)l)->place; }
uint64_t read_pdf_key(const ReadLeaf *l) { return pdf_number(((const PdfLeaf *)l)->pdf) << 20 | (uint32_t)l->page; }
bool read_pdf_draw(const ReadLeaf *l, ReadBox part, uint8_t *pixels, int32_t w, int32_t h, size_t stride, AzaCancel *cancel) {
    return pdf_draw(((const PdfLeaf *)l)->pdf, l->page, part, pixels, w, h, stride, cancel); }

const uint16_t *read_leaf_text(const ReadLeaf *l, int32_t *length) {
  if (l->way != &way) { *length = l->length; return l->units; }
  const PdfText *t = text_of(l);
  *length = t->length;
  return t->units;
}

ReadSpan read_pdf_link_words(const ReadLeaf *leaf, int32_t link) {
  if (leaf->way != &way || link < 0 || link >= leaf->link_count) return (ReadSpan){0, 0};
  const PdfText *t = text_of(leaf);
  ReadBox b = ((const PdfLeaf *)leaf)->link_boxes[link];
  ReadSpan out = {0, 0};
  for (int32_t k = 0; k < t->length; k++) {
    float x = t->boxes[k].x + t->boxes[k].w / 2, y = t->boxes[k].y + t->boxes[k].h / 2;
    if (t->units[k] == '\n' || t->units[k] == ' ' || x < b.x || x > b.x + b.w || y < b.y || y > b.y + b.h) continue;
    if (out.to && read_span_length((ReadSpan){out.to, k}) > 2) break;   // on one page a link may be told twice; its first stretch is what it says
    if (!out.to) out.from = k;
    out.to = k + 1;
  }
  return out;
}

// ---- highlights of before ---------------------------------------------------------------------------------------------------------------

// Letters and digits alone, whichever way they were set: how spaces, hyphens, brackets and joined letters are told is what differs.
typedef struct { uint16_t *letters; int32_t *at; int32_t count; } Bare;
static void bare_add(Bare *b, uint32_t c, int32_t at) {
  uint32_t parts[18];
  size_t n = aza_decompose(c, parts);
  for (size_t k = 0; k < n; k++) if (aza_is_alphanumeric(parts[k])) { b->letters[b->count] = (uint16_t)(parts[k] ^ parts[k] >> 16); b->at[b->count++] = at; }
}

ReadSpan read_pdf_old_span(const ReadPdf *p, int32_t page, ReadSpan span, AzaStr text) {
  enum { MOST_WORK = 1 << 24 };
  if (page < 0 || page >= read_pdf_pages(p)) return (ReadSpan){0, 0};
  const PdfText *t = pdf_text(p, page);
  if (span.from < 0) span.from = 0;
  ReadSpan out = {span.from < t->length ? span.from : t->length, span.to < t->length ? span.to : t->length};
  if (out.to < out.from) out.to = out.from;
  size_t said = aza_count_utf16(text);
  if (said > 1 << 20) said = 0;
  Bare page_letters = {AZA_ARRAY(uint16_t, (size_t)t->length * 18 + 1), AZA_ARRAY(int32_t, (size_t)t->length * 18 + 1), 0}, words = {AZA_ARRAY(uint16_t, said * 18 + 1),
      AZA_ARRAY(int32_t, said * 18 + 1), 0};
  for (int32_t k = 0; k < t->length;) { uint32_t c; int32_t of = pdf_unicode(t->units + k, t->length - k, &c); bare_add(&page_letters, c, k); k += of; }
  for (AzaStr rest = said ? text : AZA_NONE; rest.length;) bare_add(&words, aza_take_char(&rest), 0);
  int32_t n = page_letters.count, m = words.count, from, to;
  READ_PARTITION(from, n, k, page_letters.at[k] < out.from);
  READ_PARTITION(to, n, k, page_letters.at[k] < out.to);
  bool same = !m || (to - from == m && !memcmp(page_letters.letters + from, words.letters, (size_t)m * 2));
  if (!same && n) {
    int32_t best = -1, best_end = 0; int64_t least = INT64_MAX;
    // As they were kept, letter for letter; of several, the one nearest to where it was.
    const uint16_t *hay = page_letters.letters;
    for (int32_t k = 0; k + m <= n;) {
      const uint16_t *hit = memmem(hay + k, (size_t)(n - k) * 2, words.letters, (size_t)m * 2);
      if (!hit) break;
      size_t off = (size_t)((const char *)hit - (const char *)hay);
      k = (int32_t)(off / 2) + 1;
      if (off % 2) continue;
      int64_t away = llabs((int64_t)page_letters.at[k - 1] - span.from);
      if (away < least) { least = away; best = k - 1; best_end = k - 1 + m; }
    }
    if (best < 0 && (int64_t)n * m <= MOST_WORK) {
      // Else what is most like them: the fewest letters to put in, take out or change, wherever it begins.
      int32_t *cost = AZA_ARRAY(int32_t, (size_t)m + 1), *start = AZA_ARRAY(int32_t, (size_t)m + 1);
      for (int32_t j = 0; j <= m; j++) cost[j] = j;
      for (int32_t i = 1; i <= n; i++) {
        int32_t corner = cost[0], corner_start = start[0];
        cost[0] = 0; start[0] = i;
        for (int32_t j = 1; j <= m; j++) {
          int32_t was = cost[j], was_start = start[j], c = corner + (hay[i - 1] != words.letters[j - 1]), s = corner_start;
          if (was + 1 < c) { c = was + 1; s = was_start; }
          if (cost[j - 1] + 1 < c) { c = cost[j - 1] + 1; s = start[j - 1]; }
          corner = was; corner_start = was_start; cost[j] = c; start[j] = s;
        }
        if (start[m] >= i || cost[m] * 2 > m) continue;         // half of it has to be there
        int64_t score = ((int64_t)cost[m] << 32) + llabs((int64_t)page_letters.at[start[m]] - span.from);
        if (score < least) { least = score; best = start[m]; best_end = i; }
      }
      free(cost); free(start);
    }
    if (best >= 0) {
      out.from = page_letters.at[best]; out.to = page_letters.at[best_end - 1] + 1;
      if (within(t, out.to)) out.to++;
    }
  }
  free(page_letters.letters); free(page_letters.at); free(words.letters); free(words.at);
  aza_snap_drop(t);
  return out;
}
