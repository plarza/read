// An EPUB as the reader sees it: its parts are chapters, set as pages or as one column for a scroll, and a place is a word in one.
#include "reader_inside.h"

static bool open_book(ReadOpened *o, const char *path, const char *id, const char *language, AzaError *error) {
  o->epub = read_epub(path, error);
  if (!o->epub) return false;
  o->parts = o->epub->part_count;
  if (o->parts <= 0) return aza_fail(error, AZA_MALFORMED, "There is nothing to read in this book.");
  o->first = o->epub->first;
  o->last = o->epub->last;
  o->source = read_source(o->epub, aza_hash(aza_str(id)));
  AzaBuf says = {0};
  bool known = read_tidy_language(&says, o->epub->language);
  const char *in = known ? says.at : language && *language ? language : "en";
  strlcpy(o->look.language, in, sizeof o->look.language);
  aza_free(&says);
  return true;
}

static void close_book(ReadOpened *o) {
  if (o->edition) read_edition_stop(o->edition);
  aza_snap_drop(o->deep);
  aza_snap_drop(o->edition);
  aza_snap_drop(o->source);
  aza_snap_drop(o->epub);
}

// Its pages go from right to left when it says so, or when it is a book of East Asia whose text runs down, which older ones don't say: their longest
// chapter tells, so that all of a book turns one way, whatever its first pages are.
static bool goes_back(const ReadOpened *o) {
  if (o->epub->right_to_left) return true;
  static const char *const DOWN[] = {"ja", "zh", "ko"};
  bool may = false;
  for (size_t k = 0; k < sizeof DOWN / sizeof *DOWN; k++) may |= strncmp(o->look.language, DOWN[k], 2) == 0;
  if (!may) return false;
  int32_t longest = o->first;
  for (int32_t k = 0; k < o->parts; k++) {
    if (o->epub->parts[k].linear && o->epub->parts[k].size > o->epub->parts[longest].size) longest = k;
  }
  const ReadChapter *c = read_source_chapter(o->source, longest, &o->look);
  bool down = c && c->vertical;
  aza_snap_drop(c);
  return down;
}

static bool same_shape(const ReadGeometry *a, const ReadGeometry *b) {
  return a->width == b->width && a->height == b->height && a->column == b->column && a->gap == b->gap && a->columns == b->columns && a->vertical == b->vertical;
}

static bool lay(ReadOpened *o, const ReadTypography *t, float w, float h) {
  ReadLook look;
  memset(&look, 0, sizeof look);
  look.face = t->face;
  look.size = t->size;
  look.leading = t->leading;
  look.justify = t->justify;
  look.hyphens = t->hyphens;
  memcpy(look.language, o->look.language, sizeof look.language);
  ReadGeometry g = read_geometry(w, h, t->margin, t->size, !t->scroll, t->spread, t->width);
  if (o->edition && o->scroll == t->scroll && same_shape(&g, &o->geometry) && memcmp(&look, &o->look, sizeof look) == 0) return false;
  bool first = !o->edition;
  const ReadEdition *before = o->edition;
  o->look = look;
  o->geometry = g;
  o->scroll = t->scroll;
  if (before) read_edition_stop(before);
  o->edition = read_edition(o->source, &look, &g, t->scroll, before);
  aza_snap_drop(before);
  if (first) o->backwards = goes_back(o);
  return true;
}

static int32_t contents(const ReadOpened *o, int32_t k, AzaStr *title, int32_t *level, bool *deep) {
  if (!title) return o->epub->content_count;
  const ReadEntry *e = &o->epub->contents[k];
  *title = e->title;
  *level = e->level;
  *deep = e->fragment.length > 0;
  return e->part;
}

typedef struct { const ReadEdition *edition; const ReadEpub *epub; ReadDeep *deep; } Deepen;

static void find_deep(void *context) {
  Deepen *d = context;
  int32_t last = -1;
  const ReadSetting *s = NULL;
  for (int32_t k = 0; k < d->deep->count && !aza_snap_alone(d->deep); k++) {   // alone: the book was closed, and is gone from the desk
    const ReadEntry *e = &d->epub->contents[k];
    if (e->part < 0 || !e->fragment.length) continue;
    if (e->part != last) {
      aza_snap_drop(s);
      s = read_edition_part(d->edition, e->part);
      last = e->part;
    }
    if (!s) continue;
    const ReadChapter *c = read_setting_chapter(s);
    int32_t at = read_chapter_id(c, e->fragment);
    d->deep->at[k] = at > 0 ? at : 0;
    d->deep->through[k] = c->length ? (double)d->deep->at[k] / c->length : 0;
  }
  aza_snap_drop(s);
  atomic_store_explicit(&d->deep->done, true, memory_order_release);
  aza_snap_drop(d->deep);
  aza_snap_drop(d->edition);
  aza_snap_drop(d->epub);
  free(d);
}

static void deepen(ReadOpened *o) {
  int32_t count = o->epub->content_count;
  bool any = false;
  for (int32_t k = 0; k < count; k++) any |= o->epub->contents[k].part >= 0 && o->epub->contents[k].fragment.length;
  if (o->deep || !any) return;
  AzaArena *arena;
  ReadDeep *deep = aza_snap_with_arena(sizeof *deep, &arena);
  deep->count = count;
  deep->at = AZA_PUTS(arena, int32_t, (size_t)count);
  deep->through = AZA_PUTS(arena, double, (size_t)count);
  o->deep = aza_snap_hold(deep);
  Deepen *d = AZA_NEW(Deepen);
  *d = (Deepen){aza_snap_hold(o->edition), aza_snap_hold(o->epub), deep};
  read_desk_work(find_deep, d);
}

static const void *set(const ReadOpened *o, int32_t part) { return part < 0 || part >= o->parts ? NULL : read_edition_part(o->edition, part); }

static const void *some(const ReadOpened *o, int32_t part, int32_t at) { return read_edition_at(o->edition, part, at); }
static const void *all(const ReadOpened *o, int32_t part, bool wait) { return wait ? read_edition_part(o->edition, part) : read_edition_ready(o->edition, part); }
static bool whole(const void *set) { return read_setting_whole(set); }

static void near(const ReadOpened *o, const void *set, int32_t part, ReadSpan shown) {
  read_edition_near(o->edition, part);
  read_setting_forget(set, shown);
}

static int32_t pages(const void *set) {
  const ReadPage *all;
  return read_setting_pages(set, &all);
}

static int32_t page_of(const void *set, int32_t at) { return read_setting_page(set, at); }

static ReadSpan units(const void *set, int32_t page) {
  const ReadPage *all;
  int32_t count = read_setting_pages(set, &all);
  return page >= 0 && page < count ? all[page].span : (ReadSpan){0};
}

static const uint16_t *text(const void *set, int32_t part, int32_t *length) {
  (void)part;
  const ReadChapter *c = read_setting_chapter(set);
  *length = c->length;
  return c->units;
}

static const ReadLeaf *leaf(const ReadOpened *o, const void *set, int32_t part, int32_t page) {
  (void)o, (void)part;
  return read_setting_leaf(set, page);
}

static bool find(const void *set, AzaStr anchor, AzaStr text, ReadSpan *out) { return (void)text, read_chapter_find(read_setting_chapter(set), anchor, out); }

static void anchor(const void *set, int32_t part, int32_t at, AzaBuf *out) {
  (void)part;
  read_chapter_anchor(read_setting_chapter(set), at, out);
}

static bool anchor_of(const void *set, int32_t part, ReadSpan span, AzaBuf *out) {
  (void)part;
  return read_chapter_anchor_of(read_setting_chapter(set), span, out);
}

static int32_t at_id(const void *set, AzaStr fragment) {
  int32_t at = fragment.length ? read_chapter_id(read_setting_chapter(set), fragment) : 0;
  return at < 0 ? 0 : at;
}

static int32_t line_at(const ReadOpened *o, const void *set, int32_t line) { return at_id(set, o->epub->contents[line].fragment); }
static int32_t link_part(const ReadOpened *o, AzaStr path) { return read_epub_part(o->epub, path); }

static const ReadLeaf *note(const ReadOpened *o, const void *set, int32_t link, float wide) {
  return read_source_note(o->source, read_setting_chapter(set), link, &o->look, wide);
}

static double share(const ReadOpened *o, int32_t part) { return o->epub->starts[part + 1] - o->epub->starts[part]; }
static double progress(const ReadOpened *o, int32_t part, double through) { return fmin(1, o->epub->starts[part] + share(o, part) * through); }

static int32_t part_at(const ReadOpened *o, double progress, double *through) {
  double p = progress > 0 ? progress : 0;                       // a NaN too
  if (p >= 1) return *through = 1, o->last;                     // the end of the main flow, which is where a book is finished
  int32_t after;
  READ_PARTITION(after, o->parts, k, o->epub->starts[k] <= p + 0.000001);
  int32_t part = after > 0 ? after - 1 : 0;
  double of = share(o, part);
  *through = of > 0 ? fmax(0, fmin(0.9999, (p - o->epub->starts[part]) / of)) : 0;
  return part;
}

const ReadKind read_epub_kind = {
    .exact = true, .open = open_book, .close = close_book, .lay = lay, .contents = contents, .deepen = deepen, .set = set, .some = some, .all = all, .whole = whole, .near = near, .pages = pages, .page_of = page_of, .units = units, .text = text,
    .leaf = leaf, .part_of = read_cfi_part, .find = find, .anchor = anchor, .anchor_of = anchor_of, .line_at = line_at, .link_part = link_part, .link_at = at_id, .note = note,
    .progress = progress, .part_at = part_at, .share = share,
};
