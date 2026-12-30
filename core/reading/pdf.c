// A PDF as the reader sees it: its parts are its pages, one page each, and a place is a page. Anchors are `page:12` and `page:12:340-410`, from 0.
#include "reader_inside.h"

// Whether there are words in it at all, found out behind the first page: one with words has them on its first pages, one that was scanned on none.
typedef struct { const ReadPdf *pdf; _Atomic int *words; } Look;

static void look(void *context) {
  Look *l = context;
  int32_t count = read_pdf_pages(l->pdf);
  int found = -1;
  for (int32_t k = 0; k < count && found < 0; k++) {
    if (aza_snap_alone(l->words)) break;                        // the book was closed
    int32_t length = 0;
    const uint16_t *text = read_pdf_text(l->pdf, k, &length);
    for (int32_t i = 0; i < length && found < 0; i++) if (!aza_is_space(text[i])) found = 1;
  }
  atomic_store_explicit(l->words, found, memory_order_relaxed);
  aza_snap_drop(l->words);
  aza_snap_drop(l->pdf);
  free(l);
}

static bool open_book(ReadOpened *o, const char *path, const char *id, const char *language, AzaError *error) {
  (void)id, (void)language;
  o->pdf = read_pdf(path, error);
  if (!o->pdf) return false;
  o->parts = read_pdf_pages(o->pdf);
  if (o->parts <= 0) return aza_fail(error, AZA_MALFORMED, "This PDF can't be opened.");
  o->first = 0;
  o->last = o->parts - 1;
  o->words = aza_snap_new(sizeof *o->words, NULL);
  Look *l = AZA_NEW(Look);
  *l = (Look){aza_snap_hold(o->pdf), (_Atomic int *)aza_snap_hold(o->words)};
  read_desk_work(look, l);
  return true;
}

static void close_book(ReadOpened *o) {
  aza_snap_drop(o->words);
  aza_snap_drop(o->pdf);
}

static bool lay(ReadOpened *o, const ReadTypography *t, float w, float h) {
  if (o->w == w && o->h == h && o->scroll == t->scroll) return false;
  o->scroll = t->scroll;
  return true;
}

static int32_t contents(const ReadOpened *o, int32_t k, AzaStr *title, int32_t *level, bool *deep) {
  const ReadOutline *all;
  int32_t count = read_pdf_outline(o->pdf, &all);
  if (!title) return count;
  *title = all[k].title;
  *level = all[k].level;
  *deep = false;
  return all[k].page;
}

static void deepen(ReadOpened *o) { (void)o; }
static const void *set(const ReadOpened *o, int32_t part) { return part < 0 || part >= o->parts ? NULL : aza_snap_hold(o->pdf); }
static const void *some(const ReadOpened *o, int32_t part, int32_t at) { return (void)at, set(o, part); }
static const void *all(const ReadOpened *o, int32_t part, bool wait) { return (void)wait, set(o, part); }
static bool whole(const void *set) { return (void)set, true; }
static void near(const ReadOpened *o, const void *set, int32_t part, ReadSpan shown) { (void)o, (void)set, (void)part, (void)shown; }
static int32_t pages(const void *set) { return (void)set, 1; }
static int32_t page_of(const void *set, int32_t at) { return (void)set, (void)at, 0; }
static ReadSpan units(const void *set, int32_t page) { return (void)set, (void)page, (ReadSpan){0, INT32_MAX}; }
static const uint16_t *text(const void *set, int32_t part, int32_t *length) { return read_pdf_text(set, part, length); }

static const ReadLeaf *leaf(const ReadOpened *o, const void *set, int32_t part, int32_t page) {
  (void)page;
  return read_pdf_leaf(set, part, o->w, o->scroll ? 0 : o->h);
}

static bool number(AzaStr *s, int32_t *out) {                   // the one it begins with
  size_t n = 0;
  while (n < s->length && s->at[n] >= '0' && s->at[n] <= '9') n++;
  int64_t value;
  if (!n || !aza_int(aza_upto(*s, n), &value) || value > INT32_MAX) return false;
  *s = aza_from(*s, n);
  *out = (int32_t)value;
  return true;
}

static int32_t part_of(AzaStr anchor) {
  int32_t page;
  if (!aza_starts(anchor, AZA_STR("page:"))) return -1;
  anchor = aza_from(anchor, 5);
  return number(&anchor, &page) ? page : -1;
}

static bool find(const void *set, AzaStr anchor, AzaStr text, ReadSpan *out) {
  int32_t page, from, to;
  *out = (ReadSpan){0};
  if (!aza_starts(anchor, AZA_STR("page:"))) return false;
  anchor = aza_from(anchor, 5);
  if (!number(&anchor, &page)) return false;
  if (!aza_starts(anchor, AZA_STR(":"))) return true;
  anchor = aza_from(anchor, 1);
  if (!number(&anchor, &from) || !aza_starts(anchor, AZA_STR("-"))) return true;
  anchor = aza_from(anchor, 1);
  if (number(&anchor, &to) && !anchor.length && to > from) *out = text.length ? read_pdf_old_span(set, page, (ReadSpan){from, to}, text) : (ReadSpan){from, to};
  return true;
}

static void anchor(const void *set, int32_t part, int32_t at, AzaBuf *out) { (void)set, (void)at, aza_add_format(out, "page:%d", part); }
static bool anchor_of(const void *set, int32_t part, ReadSpan span, AzaBuf *out) {
  (void)set;
  aza_add_format(out, "page:%d:%d-%d", part, span.from, span.to);
  return true;
}

static int32_t line_at(const ReadOpened *o, const void *set, int32_t line) { return (void)o, (void)set, (void)line, 0; }
static int32_t link_part(const ReadOpened *o, AzaStr path) {
  int32_t page = part_of(path);
  return page < o->parts ? page : -1;
}
static int32_t link_at(const void *set, AzaStr fragment) { return (void)set, (void)fragment, 0; }
static const ReadLeaf *note(const ReadOpened *o, const void *set, int32_t link, float wide) { return (void)o, (void)set, (void)link, (void)wide, NULL; }

// The first page is 0 and the last 1.
static double share(const ReadOpened *o, int32_t part) { return (void)part, 1.0 / fmax(1, o->parts - 1); }
static double progress(const ReadOpened *o, int32_t part, double through) { return (void)through, o->parts > 1 ? (double)part / (o->parts - 1) : 1; }
static int32_t part_at(const ReadOpened *o, double progress, double *through) {
  *through = 0;
  return (int32_t)lround((progress > 0 ? fmin(progress, 1) : 0) * (o->parts - 1));
}

const ReadKind read_pdf_kind = {
    .exact = false, .open = open_book, .close = close_book, .lay = lay, .contents = contents, .deepen = deepen, .set = set, .some = some, .all = all, .whole = whole, .near = near, .pages = pages, .page_of = page_of, .units = units, .text = text,
    .leaf = leaf, .part_of = part_of, .find = find, .anchor = anchor, .anchor_of = anchor_of, .line_at = line_at, .link_part = link_part, .link_at = link_at, .note = note,
    .progress = progress, .part_at = part_at, .share = share,
};
