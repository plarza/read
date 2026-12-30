// The book being read. The place is the words at the top of the page, kept as an anchor: only moving changes it, and whatever lays the text out again
// goes back to it.
#include "reader_inside.h"

enum { RETURN_AFTER = 3, WORDS = 400, WORDS_KEPT = 120, UNKNOWN = -1 };   // the first two numbers are what the reader promises; the third is as long as bookmarks always were
#define ABOVE_MATCH 128.f                                       // in a scroll, how much is seen above a match
#define TOP 8.f                                                 // the words at the top of a scroll are those this far down

typedef struct { int32_t part; ReadSpan span; bool known, there; } Placed;   // where a mark is: worked out when its part is first shown

struct ReadReader {
  ReadOpened open;
  const ReadKind *kind;
  char *id;
  ReadLibrary *library;
  const ReadShelves *shelves;                                   // held, and `book` is in it
  const ReadBook *book;
  ReadHost host;
  ReadTypography type;
  bool dark;

  // The contents: each line with its part, and the lines of each part together.
  AzaArena arena;
  ReadContent *lines;
  int32_t line_count;
  bool settled;                                                 // where the deep ones start is known, and so how far through the book
  int32_t *line_part, *line_at;                                 // where in its part it starts; UNKNOWN until the part is set
  int32_t *by_part, *part_lines;                                // lines by part, and where each part's begin, with one more for the end
  int32_t *before;                                              // the last line at or before each part
  ReadStretch *stretches;
  int32_t stretch_count, stretch_most;

  // The page showing.
  const void *set;                                              // held
  int32_t part, page;
  int32_t start;                                                // its first word, or that of the place
  AzaBuf anchor;
  int32_t line, line_end;                                       // the contents line it is under, and where the next in the same part starts, or -1
  bool some;                                                    // of a very long part, only the pages round the place are there yet: `page` counts from the first of them
  double progress;
  bool at_end, bookmarked;
  int32_t shown_page, shown_pages, left;
  double span;

  // In a scroll: the word at the top, how far down its leaf that is, the leaf's own length and the screen's.
  int32_t top;
  float y, tall, screen;
  bool ended;

  // An anchor that was gone to stays as it is for as long as its page is the one showing, whatever was looked at between.
  AzaBuf given;
  int32_t given_part, given_page, given_start;
  // The place as it was opened, followed or kept last. Closing the book there says nothing: another device may have read on since, or somebody have said that the
  // book isn't finished.
  AzaBuf rest;
  bool rest_end;                                                // the end was reached there
  bool only_opened;                                             // nothing moved since it was opened, and it never was read: no place is kept

  bool scrubbing;
  struct { bool on; AzaBuf anchor; double progress; } came;     // where a jump was made from
  int32_t landed_part, landed_at, moved_on;                     // part -1: nowhere yet

  struct { bool lit, first; int32_t part; ReadSpan span; } match;   // first: it is what is shown, nobody scrolled since

  Placed *highlights, *bookmarks;
  char said[32];
};

// ---- small things

static bool paging(const ReadReader *r) { return !r->type.scroll; }
static float along(const ReadLeaf *l) { return l->vertical ? l->w : l->h; }
static const ReadLeaf *leaf_of(ReadReader *r, const void *set, int32_t part, int32_t page) { return read_opened_leaf(&r->open, set, part, page); }

static void copy(AzaBuf *to, AzaStr text) {
  aza_clear(to);
  aza_add(to, text);
}

static void again(ReadReader *r) {
  if (r->host.again) r->host.again(r->host.context);
}

// Text as one line: runs of white space, line breaks and pictures as one space, `most` characters at most (0: all of them).
static void words(AzaBuf *out, const uint16_t *units, int32_t count, int32_t most) {
  size_t begins = out->length;
  int32_t from = 0, said = 0;
  bool gap = false;
  while (from < count) {
    bool pair = (units[from] & 0xFC00) == 0xD800 && from + 1 < count && (units[from + 1] & 0xFC00) == 0xDC00;
    int32_t n = pair ? 2 : 1;
    uint32_t c = pair ? 0x10000 + ((uint32_t)(units[from] - 0xD800) << 10) + (units[from + 1] - 0xDC00) : units[from];
    if (c == 0xFFFC || c == 0 || aza_is_space(c)) gap = true;
    else {
      bool lead = gap && out->length > begins;
      if (!aza_is_mark(c)) said += 1 + lead;                    // an accent goes with its letter
      if (most && said > most) return;
      if (lead) aza_add_byte(out, ' ');
      gap = false;
      read_add_utf16(out, units + from, (size_t)n);
    }
    from += n;
  }
}

// ---- the contents

static void read_lines(ReadReader *r) {
  int32_t count = r->kind->contents(&r->open, 0, NULL, NULL, NULL), parts = r->open.parts;
  r->line_count = count;
  r->lines = AZA_PUTS(&r->arena, ReadContent, (size_t)count + 1);
  r->line_part = AZA_PUTS(&r->arena, int32_t, (size_t)count + 1);
  r->line_at = AZA_PUTS(&r->arena, int32_t, (size_t)count + 1);
  r->by_part = AZA_PUTS(&r->arena, int32_t, (size_t)count + 1);
  r->part_lines = AZA_PUTS(&r->arena, int32_t, (size_t)parts + 2);
  r->before = AZA_PUTS(&r->arena, int32_t, (size_t)parts + 1);
  for (int32_t p = 0; p < parts; p++) r->before[p] = -1;
  int32_t *starts = r->part_lines + 1;                          // one on, as they are counted; after the lines are put, right
  for (int32_t k = 0; k < count; k++) {
    AzaStr title;
    bool deep;
    int32_t part = r->kind->contents(&r->open, k, &title, &r->lines[k].level, &deep);
    if (part >= parts) part = -1;
    r->lines[k].title = title.at ? aza_put_text(&r->arena, title) : "";
    r->lines[k].progress = part < 0 ? 0 : r->kind->progress(&r->open, part, 0);
    r->line_part[k] = part;
    r->line_at[k] = deep ? UNKNOWN : 0;
    if (part < 0) continue;
    r->before[part] = k;
    if (part + 1 < parts) starts[part + 1]++;
  }
  for (int32_t p = 1; p < parts; p++) {
    starts[p] += starts[p - 1];
    if (r->before[p] < r->before[p - 1]) r->before[p] = r->before[p - 1];
  }
  for (int32_t k = 0; k < count; k++) if (r->line_part[k] >= 0) r->by_part[starts[r->line_part[k]]++] = k;
}

// The line a unit of a part is under, and where the next one in the same part starts. `set` may be NULL where no line begins inside the part.
static int32_t line_under(ReadReader *r, const void *set, int32_t part, int32_t at, int32_t *next) {
  int32_t line = -1, from = r->part_lines[part], to = r->part_lines[part + 1];
  *next = -1;
  for (int32_t i = from; i < to; i++) {
    int32_t k = r->by_part[i];
    if (r->line_at[k] == UNKNOWN) r->line_at[k] = r->kind->line_at(&r->open, set, k);
    if (r->line_at[k] <= at) line = k;
    else if (*next < 0) *next = r->line_at[k];
  }
  if (line >= 0) return line;
  // Before the part's first line, or in one that has none, it is still under the line before.
  return from == to ? r->before[part] : part > 0 ? r->before[part - 1] : -1;
}

// Takes in where the lines inside chapters start, once that was found out.
static void settle(ReadReader *r) {
  const ReadDeep *d = r->open.deep;
  if (r->settled || !d || !atomic_load_explicit(&d->done, memory_order_acquire)) return;
  r->settled = true;
  for (int32_t k = 0; k < r->line_count; k++) {
    if (r->line_part[k] < 0 || r->line_at[k] == 0) continue;
    r->line_at[k] = d->at[k];
    r->lines[k].progress = r->kind->progress(&r->open, r->line_part[k], d->through[k]);
  }
  r->stretch_most = 0;
}

int32_t read_contents(const ReadReader *r, const ReadContent **out) {
  settle((ReadReader *)r);
  return *out = r->lines, r->line_count;
}

// Of a unit in a part, or, with `anchor`, of where that is in it.
static const char *heading(ReadReader *r, int32_t part, int32_t at, const char *anchor) {
  if (part < 0 || part >= r->open.parts) return NULL;
  settle(r);
  bool inside = false, known = !anchor;
  for (int32_t i = r->part_lines[part]; i < r->part_lines[part + 1]; i++) {
    inside |= r->line_at[r->by_part[i]] != 0;
    known &= r->line_at[r->by_part[i]] != UNKNOWN;
  }
  // Only where a line begins inside the part does it matter where in it this is.
  const void *set = !inside || known ? NULL : part == r->part ? aza_snap_hold(r->set) : r->kind->set(&r->open, part);
  ReadSpan span = {0};
  if (set && anchor && r->kind->find(set, aza_str(anchor), AZA_NONE, &span)) at = span.from;
  int32_t next, line = inside && !known && !set ? r->before[part] : line_under(r, set, part, at, &next);
  aza_snap_drop(set);
  if (line >= 0) return r->lines[line].title;
  if (r->kind->exact) return NULL;
  snprintf(r->said, sizeof r->said, "Page %d", part + 1);
  return r->said;
}

const char *read_heading_of(ReadReader *r, const char *anchor) { return heading(r, r->kind->part_of(aza_str(anchor)), 0, anchor); }
const char *read_heading_at(ReadReader *r, int32_t part, int32_t at) { return heading(r, part, at, NULL); }

// ---- the slider's stretches

typedef struct { double progress; int32_t line, level; } Start;

static int by_progress(const void *a, const void *b) {
  const Start *x = a, *y = b;
  return x->progress != y->progress ? (x->progress > y->progress) - (x->progress < y->progress) : (x->line > y->line) - (x->line < y->line);
}

static int by_level(const void *a, const void *b) { return (*(const int32_t *)a > *(const int32_t *)b) - (*(const int32_t *)a < *(const int32_t *)b); }

// Those shorter than `least` take in what follows them. `out` NULL: only how many are left.
static int32_t join(const ReadStretch *all, int32_t count, double least, ReadStretch *out) {
  int32_t n = 0;
  double from = 0;
  for (int32_t k = 0; k < count; k++) {
    if (n && all[k].from - from < least) {
      if (out) out[n - 1].to = all[k].to;
      continue;
    }
    from = all[k].from;
    if (out) out[n] = all[k];
    n++;
  }
  return n;
}

int32_t read_stretches(ReadReader *r, int32_t most, const ReadStretch **out) {
  settle(r);
  if (most < 1) most = 1;
  *out = r->stretches;
  if (r->stretches && r->stretch_most == most) return r->stretch_count;

  // Lines at the same place are one start. The contents from their top level, down a level while that gives too few: a book in three parts goes by the
  // chapters in them.
  Start *lines = AZA_ARRAY(Start, (size_t)r->line_count + 1);
  int32_t *levels = AZA_ARRAY(int32_t, (size_t)r->line_count + 1), n = 0, starts = 0, level = INT32_MIN;
  for (int32_t k = 0; k < r->line_count; k++) if (r->line_part[k] >= 0) lines[n++] = (Start){r->lines[k].progress, k, r->lines[k].level};
  qsort(lines, (size_t)n, sizeof *lines, by_progress);
  for (int32_t k = 0, g = 0; k < n; k++) {
    if (!k || lines[k].progress - lines[g].progress >= 0.000001) g = k, levels[starts++] = lines[k].level;
    else if (lines[k].level < levels[starts - 1]) levels[starts - 1] = lines[k].level;
  }
  qsort(levels, (size_t)starts, sizeof *levels, by_level);
  for (int32_t k = 0; k < starts;) {
    int32_t next = k;
    while (next < starts && levels[next] == levels[k]) next++;
    if (next > most && k) break;
    level = levels[k];
    k = next;
    if (k >= 8) break;
  }
  ReadStretch *all = AZA_ARRAY(ReadStretch, (size_t)starts + 1);
  int32_t count = 0;
  double last = -1;
  for (int32_t k = 0; k < n; k++) {
    if (lines[k].level > level || lines[k].progress - last < 0.000001) continue;
    last = lines[k].progress;
    if (!count && last > 0.0005) all[count++] = (ReadStretch){r->book->title, 0, 1, -1};
    all[count] = (ReadStretch){r->lines[lines[k].line].title, count ? last : 0, 1, lines[k].line};
    count++;
  }
  if (!count) all[count++] = (ReadStretch){r->book->title, 0, 1, -1};
  int32_t kept = 0;
  for (int32_t k = 0; k < count; k++) {
    if (k + 1 < count) all[k].to = all[k + 1].from;
    if (all[k].to > all[k].from) all[kept++] = all[k];
  }
  count = kept;
  if (count > most) {                                           // the least a stretch may be for them to fit
    double few = 1, many = 0;
    for (int i = 0; i < 32; i++) {
      double middle = (few + many) / 2;
      if (join(all, count, middle, NULL) > most) many = middle;
      else few = middle;
    }
    count = join(all, count, few, all);
  }
  free(lines);
  free(levels);
  free(r->stretches);
  *out = r->stretches = all;
  r->stretch_most = most;
  return r->stretch_count = count;
}

// ---- marks

static bool same_marks(const ReadMarked *a, int32_t count, const ReadMarked *b, int32_t others) {
  if (count != others) return false;
  for (int32_t k = 0; k < count; k++) if (strcmp(a[k].id, b[k].id) != 0 || a[k].tint != b[k].tint || !aza_same(a[k].anchor, b[k].anchor)) return false;
  return true;
}

static Placed *place_marks(const ReadReader *r, const ReadMarked *marks, int32_t count) {
  Placed *out = AZA_ARRAY(Placed, (size_t)count + 1);
  for (int32_t k = 0; k < count; k++) out[k].part = r->kind->part_of(marks[k].anchor);
  return out;
}

static bool find_mark(const ReadReader *r, const void *set, const ReadMarked *mark, Placed *p) {
  if (!p->known) {
    p->known = true;
    p->there = r->kind->find(set, mark->anchor, mark->text, &p->span);
  }
  return p->there;
}

static void forget_marks(ReadReader *r) {                       // where they are, which a relayout may change
  for (int32_t k = 0; k < r->book->highlight_count; k++) r->highlights[k].known = false;
  for (int32_t k = 0; k < r->book->bookmark_count; k++) r->bookmarks[k].known = false;
}

// The newest snapshot of the library. True if the book's marks aren't what they were. A book taken out of the library while it is open stays as it was.
static bool look(ReadReader *r) {
  const ReadShelves *s = read_library(r->library);
  const ReadBook *b = read_book(s, r->id);
  if (!b || s == r->shelves) return aza_snap_drop(s), false;
  bool other = !r->book || !same_marks(b->highlights, b->highlight_count, r->book->highlights, r->book->highlight_count) ||
               !same_marks(b->bookmarks, b->bookmark_count, r->book->bookmarks, r->book->bookmark_count);
  if (other) {
    free(r->highlights);
    free(r->bookmarks);
    r->highlights = place_marks(r, b->highlights, b->highlight_count);
    r->bookmarks = place_marks(r, b->bookmarks, b->bookmark_count);
  }
  for (int32_t k = 0; k < r->stretch_count; k++) if (r->stretches[k].line < 0) r->stretches[k].title = b->title;
  aza_snap_drop(r->shelves);
  r->shelves = s;
  r->book = b;
  return other;
}

// What of the part is seen.
static ReadSpan seen(ReadReader *r) {
  if (paging(r) || !r->kind->exact) return r->kind->units(r->set, r->page);
  const ReadLeaf *l = leaf_of(r, r->set, r->part, 0);
  int32_t to = l ? l->way->at_y(l, r->y + r->screen) : 0;
  return (ReadSpan){r->top, to > r->top ? to : r->top + 1};
}

static bool marks_page(ReadReader *r, int32_t k, ReadSpan on) {
  Placed *p = &r->bookmarks[k];
  if (p->part != r->part || !find_mark(r, r->set, &r->book->bookmarks[k], p)) return false;
  return read_span_has(on, p->span.from) || (on.from >= on.to && p->span.from == on.from);
}

static void see_bookmarks(ReadReader *r) {
  r->bookmarked = false;
  if (!r->book->bookmark_count) return;
  ReadSpan on = seen(r);
  for (int32_t k = 0; k < r->book->bookmark_count && !r->bookmarked; k++) r->bookmarked = marks_page(r, k, on);
}

static void marked(ReadReader *r) {                             // something here changed a mark
  if (look(r)) see_bookmarks(r);
  again(r);
}

void read_library_changed(ReadReader *r) {
  if (!look(r)) return;
  see_bookmarks(r);
  again(r);
}

static ReadMark colour(ReadTint tint, bool dark) {
  static const ReadMark ALL[2][READ_TINTS] = {
      {[READ_YELLOW] = {.color = 0xFFD60A, .alpha = 0.42f}, [READ_GREEN] = {.color = 0x33C759, .alpha = 0.36f}, [READ_BLUE] = {.color = 0x007AFF, .alpha = 0.28f},
       [READ_PINK] = {.color = 0xFF2E54, .alpha = 0.28f}, [READ_PURPLE] = {.color = 0xB052DE, .alpha = 0.3f}},
      {[READ_YELLOW] = {.color = 0xFFCC00, .alpha = 0.46f}, [READ_GREEN] = {.color = 0x30D159, .alpha = 0.44f}, [READ_BLUE] = {.color = 0x0A85FF, .alpha = 0.48f},
       [READ_PINK] = {.color = 0xFF385E, .alpha = 0.46f}, [READ_PURPLE] = {.color = 0xBF59F2, .alpha = 0.5f}},
  };
  return ALL[dark][tint < READ_TINTS ? tint : READ_YELLOW];
}

ReadPaper read_colours(const ReadReader *r) { return read_paper(r->kind->exact ? r->type.paper : READ_AUTO, r->dark); }   // a PDF's pages are its own: what is round them goes by the app

int32_t read_marks_on(ReadReader *r, const ReadLeaf *l, ReadMark *out, int32_t most) {
  bool dark = r->kind->exact && read_colours(r).dark;
  int32_t n = 0;
  const void *set = NULL;
  bool lit = r->match.lit && r->match.part == l->part && most > 0;
  for (int32_t k = 0; k < r->book->highlight_count && n < most - lit; k++) {
    Placed *p = &r->highlights[k];
    if (p->part != l->part) continue;
    if (!p->known && !set) {
      set = l->part == r->part ? aza_snap_hold(r->set) : r->kind->set(&r->open, l->part);
      if (!set) break;
    }
    if (!find_mark(r, set, &r->book->highlights[k], p) || read_span_length(p->span) <= 0 || !read_span_meets(p->span, l->span)) continue;
    out[n] = colour(r->book->highlights[k].tint, dark);
    out[n].span = p->span;
    out[n++].mark = k;
  }
  aza_snap_drop(set);
  if (lit && read_span_meets(r->match.span, l->span)) out[n++] = (ReadMark){r->match.span, 0xFFD60A, 0.5f, -1};
  return n;
}

const char *read_mark_id(const ReadReader *r, int32_t mark) { return mark < 0 || mark >= r->book->highlight_count ? NULL : r->book->highlights[mark].id; }

// ---- where the reader is

static void rests(ReadReader *r) {
  copy(&r->rest, aza_all(&r->anchor));
  r->rest_end = r->at_end;
}

static void keep(ReadReader *r) {
  if (!r->anchor.length || (aza_same(aza_all(&r->anchor), aza_all(&r->rest)) && (r->only_opened || r->at_end == r->rest_end))) return;
  r->only_opened = false;
  rests(r);
  const char *heading = r->line >= 0 ? r->lines[r->line].title : NULL;
  read_keep_place(r->library, r->id, aza_all(&r->anchor), r->progress, aza_str(heading), r->at_end);
}

static int32_t stands(const ReadReader *r) { return paging(r) ? r->kind->units(r->set, r->page).from : r->top; }   // which page of its part this is, whatever number it has

// The way back stays until some pages were read on from where a jump landed, or until one is back by oneself. The pages the slider passes aren't read.
static void moved(ReadReader *r) {
  if (!r->came.on) return;
  int32_t at = stands(r);
  bool other = r->landed_part >= 0 && (r->landed_part != r->part || r->landed_at != at);
  if (other) r->moved_on++;
  r->landed_part = r->part;
  r->landed_at = at;
  if (r->moved_on >= RETURN_AFTER || aza_same(aza_all(&r->came.anchor), aza_all(&r->anchor))) r->came.on = false;
}

// The place, from the first words on the page.
static void take(ReadReader *r) {
  if (paging(r) && r->part == r->given_part && r->page == r->given_page) {
    r->start = r->given_start;
    copy(&r->anchor, aza_all(&r->given));
  } else {
    r->start = paging(r) ? r->kind->units(r->set, r->page).from : r->top;
    aza_clear(&r->anchor);
    r->kind->anchor(r->set, r->part, r->start, &r->anchor);
  }
  r->line = line_under(r, r->set, r->part, r->start, &r->line_end);
}

static double through(const ReadReader *r) {                    // by characters: the same place is the same share of the book at any size, in pages and in a scroll
  int32_t length;
  r->kind->text(r->set, r->part, &length);
  return (double)r->start / fmax(1, length);
}

// What the footer, the slider and the bookmark say.
static void report(ReadReader *r) {
  settle(r);
  const ReadKind *kind = r->kind;
  double share = kind->share(&r->open, r->part);
  int32_t pages = kind->pages(r->set);
  if (!kind->exact) {                                           // a PDF's pages are counted through the whole book
    r->shown_page = r->part;
    r->shown_pages = r->open.parts;
    r->left = r->open.parts - 1 - r->part;
    r->span = share;
    r->at_end = r->part == r->open.last;
  } else if (paging(r) && r->some) {                            // by how much of the part this page is, until all of it is there
    ReadSpan on = kind->units(r->set, r->page);
    int32_t length;
    kind->text(r->set, r->part, &length);
    double each = fmax(1, read_span_length(on));
    r->shown_pages = (int32_t)fmax(1, round(length / each));
    r->shown_page = (int32_t)fmin(r->shown_pages - 1, round(on.from / each));
    r->left = (int32_t)round((r->line_end < 0 ? length - on.to : r->line_end - on.to) / each);
    r->span = share / r->shown_pages;
    r->at_end = on.to >= length && r->part == r->open.last;
  } else if (paging(r)) {
    r->shown_page = r->page;
    r->shown_pages = pages;
    r->left = r->line_end < 0 ? pages - 1 - r->page : kind->page_of(r->set, r->line_end - 1) - r->page;
    r->span = share / pages;
    r->at_end = r->page >= pages - 1 && r->part == r->open.last;
  } else {
    const ReadLeaf *l = leaf_of(r, r->set, r->part, 0);
    float screen = fmaxf(1, r->screen), end = l && r->line_end >= 0 ? l->way->y_of(l, r->line_end) : r->tall;
    r->shown_pages = (int32_t)fmaxf(1, roundf(r->tall / screen));
    int32_t rest = (int32_t)fmaxf(0, roundf((r->tall - r->y) / screen) - 1);
    r->shown_page = rest < r->shown_pages ? r->shown_pages - 1 - rest : 0;
    r->left = (int32_t)fmaxf(0, roundf((end - r->y) / screen) - 1);
    r->span = share / r->shown_pages;
    r->at_end = r->ended;
  }
  if (r->left < 0) r->left = 0;
  r->progress = r->at_end ? 1 : kind->progress(&r->open, r->part, kind->exact ? through(r) : 0);
  see_bookmarks(r);
}

static void complete(ReadReader *r, bool wait);

ReadNow read_now(const ReadReader *r) {
  complete((ReadReader *)r, false);                             // the same page, by its true number
  return (ReadNow){
      .part = r->part, .page = r->shown_page, .pages = r->shown_pages, .left = r->left, .progress = r->progress, .span = r->span,
      .title = r->book->title, .author = r->book->author, .heading = r->line >= 0 ? r->lines[r->line].title : NULL, .line = r->line,
      .bookmarked = r->bookmarked, .at_end = r->at_end, .backwards = r->open.backwards, .scroll = r->type.scroll, .can_return = r->came.on, .matched = r->match.lit,
      .no_words = r->open.words && atomic_load_explicit(r->open.words, memory_order_relaxed) < 0,
  };
}

static void enter(ReadReader *r, const void *set, int32_t part) {
  if (part != r->part) r->match.lit = false;
  if (set != r->set || part != r->part) {
    aza_snap_hold(set);
    aza_snap_drop(r->set);
    r->set = set;
    r->part = part;
  }
}

// All of a very long part, once it was made behind the page, or now if it has to be: in the place of the few pages there were, with the same page showing.
static void complete(ReadReader *r, bool wait) {
  if (!r->some) return;
  const void *set = r->kind->all(&r->open, r->part, wait);
  if (!set) return;
  int32_t page = r->kind->page_of(set, r->kind->units(r->set, r->page).from);
  if (r->given_part == r->part && r->given_page == r->page) r->given_page = page;
  else r->given_part = -1;
  r->some = false;
  r->page = page;
  enter(r, set, r->part);
  aza_snap_drop(set);
  report(r);
}

// The part before or after another, held: one whose file can't be read is passed over.
static const void *beside(const ReadReader *r, int32_t *part, int32_t direction) {
  for (int32_t k = *part + direction; k >= 0 && k < r->open.parts; k += direction) {
    const void *set = r->kind->set(&r->open, k);
    if (set) return *part = k, set;
  }
  return NULL;
}

// The page so many on from the one showing, through as many parts as it takes: its part, held. Past the book's ends NULL, or the page there with `far`.
static const void *step(ReadReader *r, int32_t steps, bool far, int32_t *part, int32_t *page) {
  int64_t there = (int64_t)r->page + steps;
  complete(r, r->some && (there < 0 || there >= r->kind->pages(r->set)));
  const void *at = aza_snap_hold(r->set);
  int64_t to = (int64_t)r->page + steps;
  *part = r->part;
  while (at) {
    int32_t count = r->kind->pages(at);
    if (to >= 0 && to < count) return *page = (int32_t)to, at;
    if (to >= count) to -= count;
    const void *next = beside(r, part, to < 0 ? -1 : 1);
    if (!next && far) return *page = to < 0 ? 0 : count - 1, at;
    if (next && to < 0) to += r->kind->pages(next);
    aza_snap_drop(at);
    at = next;
  }
  return NULL;
}

static void land(ReadReader *r, const void *set, int32_t part, int32_t page) {
  enter(r, set, part);
  r->some = !r->kind->whole(set);
  r->page = page;
  r->y = 0;
  r->match.first = false;
  r->kind->near(&r->open, set, part, r->kind->units(set, page));
  take(r);
  report(r);
}

const ReadLeaf *read_leaf_at(ReadReader *r, int32_t steps) {
  int32_t part, page;
  const void *set = step(r, steps, false, &part, &page);
  const ReadLeaf *l = set ? aza_snap_hold(leaf_of(r, set, part, page)) : NULL;
  aza_snap_drop(set);
  return l;
}

static bool carry(ReadReader *r, int32_t steps) {               // true: to another page
  int32_t part, page;
  const void *set = steps ? step(r, steps, true, &part, &page) : NULL;
  bool other = set && (part != r->part || page != r->page);
  if (set) land(r, set, part, page);
  aza_snap_drop(set);
  return other;
}

void read_land(ReadReader *r, int32_t steps) { carry(r, steps); }

void read_rested(ReadReader *r) {
  if (r->scrubbing) return;
  moved(r);
  keep(r);
}

void read_turn(ReadReader *r, int32_t direction) {
  direction = direction < 0 ? -1 : 1;
  if (r->type.scroll) {
    if (r->host.screen) r->host.screen(r->host.context, direction);
    return;
  }
  if (!carry(r, direction)) return;
  read_rested(r);
  if (r->host.show) r->host.show(r->host.context, direction < 0 ? READ_BACK : READ_ON);
}

// ---- a scroll

static float scroll_y(ReadReader *r, const ReadLeaf *l) {
  r->tall = along(l);
  if (r->match.lit && r->match.first && r->match.part == r->part) return fmaxf(0, l->way->y_of(l, r->match.span.from) - ABOVE_MATCH);
  if (!r->kind->exact) return r->y;
  if (r->top > 0 && r->top >= l->length - 1) return fmaxf(0, r->tall - r->screen);
  return r->top > 0 ? fmaxf(0, l->way->y_of(l, r->top) - TOP) : 0;
}

static bool ends(const ReadReader *r, int32_t part) { return part == r->open.last && r->y + r->screen >= r->tall - 4; }

const ReadLeaf *read_scroll_start(ReadReader *r, float *y) {
  const ReadLeaf *l = leaf_of(r, r->set, r->part, 0);
  *y = l ? scroll_y(r, l) : 0;
  return aza_snap_hold(l);
}

const ReadLeaf *read_scroll_beside(ReadReader *r, const ReadLeaf *l, int32_t direction) {
  int32_t part = l->part;
  const void *set = beside(r, &part, direction < 0 ? -1 : 1);
  const ReadLeaf *next = set ? aza_snap_hold(leaf_of(r, set, part, 0)) : NULL;
  aza_snap_drop(set);
  return next;
}

void read_scrolled(ReadReader *r, const ReadLeaf *l, float y, float screen, bool end, bool by_hand) {
  int32_t part = l->part;
  if (!r->kind->exact && end && by_hand) part = r->open.last;   // short pages: the last one may never reach the top
  if (part != r->part) {
    const void *set = r->kind->set(&r->open, part);
    if (!set) return;
    enter(r, set, part);
    r->kind->near(&r->open, set, part, (ReadSpan){0});
    aza_snap_drop(set);
    r->top = 0;
  }
  r->y = y;
  r->tall = along(l);
  r->screen = screen;
  r->ended = end || ends(r, part);
  if (by_hand) {
    r->match.first = false;
    r->top = r->kind->exact ? l->way->at_y(l, fmaxf(0, y + TOP)) : 0;
    r->kind->near(&r->open, r->set, part, (ReadSpan){r->top, r->top + 1});
    take(r);
  }
  report(r);
}

// ---- going places

static int32_t unit_at(double through, int32_t length) {        // what is at a page's own share of a chapter is that page's first
  int32_t at = (int32_t)(length * through + 0.5);
  return at < length ? at : length > 0 ? length - 1 : 0;
}

typedef struct {
  enum { TO_START, TO_ANCHOR, TO_ID, TO_SHARE, TO_SPAN } how;   // SPAN: where it starts, and lit, if there is anything in it
  AzaStr text;
  double through;
  ReadSpan span;
} Target;

// Laid out again it is still there: the match stays lit, and a scroll as far down. A jump is on its way there from here, unless the slider is in hand; one that
// follows another device keeps no place, wherever it comes out: the place is that device's.
typedef enum { OPENS, JUMPS, FOLLOWS, STAYS } Why;

static bool load(ReadReader *r, int32_t part, Target to, Why why) {
  if (part < 0 || part >= r->open.parts) return false;
  complete(r, false);
  const void *set = paging(r) ? r->kind->some(&r->open, part, why == STAYS ? r->start : 0) : r->kind->set(&r->open, part);
  int32_t found = part;
  if (!set) set = beside(r, &found, 1);
  if (!set) set = beside(r, &found, -1);
  if (!set) return false;
  if (found != part) to = (Target){.how = TO_START};
  int32_t before_part = r->part, before = r->set && (why == JUMPS || why == FOLLOWS) ? stands(r) : 0, length = INT32_MAX, at = 0;
  if (r->kind->exact) r->kind->text(set, found, &length);
  if (why != STAYS) r->match.lit = false;
  switch (to.how) {
    case TO_START: break;
    case TO_ID: at = r->kind->link_at(set, to.text); break;
    case TO_SHARE: at = unit_at(to.through, length); break;
    case TO_ANCHOR: {
      ReadSpan span;
      if (r->kind->find(set, to.text, AZA_NONE, &span)) at = span.from;
      break;
    }
    case TO_SPAN:
      to.span.from = to.span.from < 0 ? 0 : to.span.from;
      to.span.to = to.span.to > length ? length : to.span.to;
      at = to.span.from;
      break;
  }
  if (at > length - 1) at = length > 0 ? length - 1 : 0;
  if (why != STAYS && !r->kind->whole(set)) {                   // its text said where; now the pages there
    const void *there = r->kind->some(&r->open, found, at);
    if (there) aza_snap_drop(set), set = there;
  }
  enter(r, set, found);
  r->some = !r->kind->whole(set);
  if (to.how == TO_SPAN) {
    r->match.lit = to.span.from < to.span.to;
    r->match.first = true;
    r->match.part = found;
    r->match.span = to.span;
  }
  r->page = paging(r) ? r->kind->page_of(set, at) : 0;
  r->top = r->kind->exact ? at : 0;
  r->given_part = -1;
  bool named = to.how == TO_ID || (to.how == TO_SPAN && to.span.from >= to.span.to);   // a chapter or a link's end may begin half way down its page: it is what one went to, not the end of the last one above it
  if (r->kind->exact && (to.how == TO_ANCHOR || (named && at > 0))) {
    if (named) aza_clear(&r->given), r->kind->anchor(set, found, at, &r->given);
    else copy(&r->given, to.text);
    r->given_start = at;
    r->given_page = r->page;
    r->given_part = found;
    r->start = at;
    copy(&r->anchor, aza_all(&r->given));
    r->line = line_under(r, set, found, at, &r->line_end);
  } else {
    take(r);
  }
  if (why != STAYS) r->y = 0;
  const ReadLeaf *l = r->type.scroll ? leaf_of(r, set, found, 0) : NULL;
  if (l) {
    r->screen = l->vertical ? r->open.w : r->open.h;
    r->y = scroll_y(r, l);
    r->ended = ends(r, found);
  }
  r->kind->near(&r->open, set, found, paging(r) ? r->kind->units(set, r->page) : (ReadSpan){r->top, r->top + 1});
  report(r);
  aza_snap_drop(set);
  if (why == OPENS || why == FOLLOWS) rests(r);
  if (why == OPENS) return true;
  ReadMove move = READ_STAYS;
  if (why != STAYS && !r->scrubbing) {
    int32_t now = stands(r);
    if (before_part != r->part) move = r->part < before_part ? READ_BACK : READ_ON;
    else if (before != now) move = now < before ? READ_BACK : READ_ON;
    r->only_opened = false;
    moved(r);
    keep(r);
  }
  if (r->host.show) r->host.show(r->host.context, move);
  return true;
}

static bool go_anchor(ReadReader *r, AzaStr anchor, Why why) { return load(r, r->kind->part_of(anchor), (Target){.how = TO_ANCHOR, .text = anchor}, why); }
static void go(ReadReader *r, double progress, Why why) {
  Target to = {.how = TO_SHARE};
  int32_t part = r->kind->part_at(&r->open, progress, &to.through);
  load(r, part, to, why);
}

void read_go_anchor(ReadReader *r, const char *anchor) { go_anchor(r, aza_str(anchor), JUMPS); }
void read_go(ReadReader *r, double progress) { go(r, progress, JUMPS); }

void read_go_line(ReadReader *r, int32_t line) {
  if (line < 0 || line >= r->line_count || r->line_part[line] < 0) return;
  int32_t part = r->line_part[line], next;
  const void *set = r->line_at[line] != UNKNOWN ? NULL : r->kind->set(&r->open, part);
  if (set) line_under(r, set, part, 0, &next);
  aza_snap_drop(set);
  int32_t at = r->line_at[line];
  load(r, part, at > 0 ? (Target){.how = TO_SPAN, .span = {at, at}} : (Target){.how = TO_START}, JUMPS);
}

void read_go_hit(ReadReader *r, int32_t part, ReadSpan span) { load(r, part, (Target){.how = TO_SPAN, .span = span}, JUMPS); }

static bool scheme(const char *url, const char *of) { return strncasecmp(url, of, strlen(of)) == 0; }

static void mark_return(ReadReader *r, bool replacing) {
  if ((replacing || !r->came.on) && r->anchor.length) {
    r->came.on = true;
    r->came.progress = r->progress;
    copy(&r->came.anchor, aza_all(&r->anchor));
  }
  r->landed_part = -1;
  r->moved_on = 0;
}

void read_go_link(ReadReader *r, const ReadLeaf *l, int32_t link) {
  if (link < 0 || link >= l->link_count) return;
  const ReadLink *to = &l->links[link];
  if (to->outside.length) {
    char *url = aza_text(to->outside);
    if (r->host.outside && (scheme(url, "http:") || scheme(url, "https:") || scheme(url, "mailto:"))) r->host.outside(r->host.context, url);
    free(url);
    return;
  }
  int32_t part = r->kind->link_part(&r->open, to->path);
  if (part < 0) return;
  aza_snap_hold(l);
  mark_return(r, true);
  load(r, part, to->fragment.length ? (Target){.how = TO_ID, .text = to->fragment} : (Target){.how = TO_START}, JUMPS);
  aza_snap_drop(l);
}

void read_scrub(ReadReader *r, double progress) {
  if (!r->scrubbing) {
    mark_return(r, false);
    r->scrubbing = true;
  }
  read_go(r, progress);
}

void read_scrubbed(ReadReader *r, double progress) {
  read_go(r, progress);
  if (!r->scrubbing) return;
  r->scrubbing = false;
  r->only_opened = false;
  r->landed_part = -1;
  r->moved_on = 0;
  read_rested(r);
}

bool read_scrubbing(const ReadReader *r) { return r->scrubbing; }
void read_mark_return(ReadReader *r) { mark_return(r, false); }
void read_forget_return(ReadReader *r) { r->came.on = false; }

void read_go_back(ReadReader *r) {
  if (!r->came.on) return;
  r->came.on = false;
  if (!go_anchor(r, aza_all(&r->came.anchor), JUMPS)) read_go(r, r->came.progress);
}

void read_unmatch(ReadReader *r) {
  if (!r->match.lit) return;
  r->match.lit = false;
  again(r);
}

void read_followed(ReadReader *r) {
  if (look(r)) again(r);
  const ReadBook *b = r->book;
  if (r->scrubbing || !b->placed) return;
  if (b->anchor && aza_same(aza_str(b->anchor), aza_all(&r->anchor))) return;
  mark_return(r, true);
  if (!b->anchor || !go_anchor(r, aza_str(b->anchor), FOLLOWS)) go(r, b->progress, FOLLOWS);
}

bool read_page_at(ReadReader *r, double progress, int32_t *page, int32_t *of) {
  double share;
  int32_t part = r->kind->part_at(&r->open, progress, &share), length;
  if (!r->kind->exact) return *page = part, *of = r->open.parts, true;
  complete(r, false);
  if (r->type.scroll || (r->some && part == r->part)) {
    if (part != r->part) return false;
    *of = r->shown_pages;
    *page = (int32_t)fmin(*of - 1, share * *of);
    return true;
  }
  const void *set = part == r->part ? aza_snap_hold(r->set) : r->kind->set(&r->open, part);
  if (!set) return false;
  r->kind->text(set, part, &length);
  *page = r->kind->page_of(set, unit_at(share, length));
  *of = r->kind->pages(set);
  aza_snap_drop(set);
  return true;
}

// ---- marking

void read_bookmark_page(ReadReader *r) {
  if (r->bookmarked) {
    ReadSpan on = seen(r);
    for (int32_t k = 0; k < r->book->bookmark_count; k++) if (marks_page(r, k, on)) read_unmark(r->library, r->book->bookmarks[k].id);
  } else {
    int32_t length;
    const uint16_t *text = r->kind->text(r->set, r->part, &length);
    int32_t from = r->start < length ? r->start : length, count = length - from < WORDS ? length - from : WORDS;
    AzaBuf first = {0};
    words(&first, text + from, count, WORDS_KEPT);
    read_bookmark(r->library, r->id, aza_all(&r->anchor), aza_all(&first), r->progress);
    aza_free(&first);
  }
  marked(r);
}

bool read_mark_span(ReadReader *r, const ReadLeaf *l, ReadSpan span, ReadTint tint) {
  const void *set = l->part == r->part ? aza_snap_hold(r->set) : r->kind->set(&r->open, l->part);
  if (!set) return false;
  int32_t length;
  const uint16_t *units = r->kind->text(set, l->part, &length);
  AzaBuf text = {0}, anchor = {0};
  span.from = span.from < 0 ? 0 : span.from;
  span.to = span.to > length ? length : span.to;
  if (span.from < span.to) words(&text, units + span.from, read_span_length(span), 0);
  bool good = text.length && r->kind->anchor_of(set, l->part, span, &anchor);
  if (good) read_highlight(r->library, r->id, aza_all(&anchor), aza_all(&text), r->kind->progress(&r->open, l->part, (double)span.from / length), tint);
  aza_free(&text);
  aza_free(&anchor);
  aza_snap_drop(set);
  if (good) marked(r);
  return good;
}

const ReadLeaf *read_note_of(ReadReader *r, const ReadLeaf *l, int32_t link, float wide) {
  if (link < 0 || link >= l->link_count) return NULL;
  const void *set = l->part == r->part ? aza_snap_hold(r->set) : r->kind->set(&r->open, l->part);
  const ReadLeaf *note = set ? r->kind->note(&r->open, set, link, wide) : NULL;
  aza_snap_drop(set);
  return note;
}

// ---- opening, closing, and other looks

static void relaid(ReadReader *r) {
  forget_marks(r);
  AzaBuf at = {0};                                              // the anchor's own buffer is written to on the way
  aza_add(&at, aza_all(&r->anchor));
  float y = r->y / fmaxf(1, r->tall);
  if (!r->kind->exact && r->type.scroll) {                      // as far down its page as it was
    const ReadLeaf *l = leaf_of(r, r->set, r->part, 0);
    r->y = l ? y * along(l) : 0;
  }
  if (!load(r, r->part, (Target){.how = TO_ANCHOR, .text = aza_all(&at)}, STAYS)) aza_log("reader: the chapter can't be laid out again");
  aza_free(&at);
}

void read_restyle(ReadReader *r, const ReadTypography *t, bool dark) {
  if (memcmp(t, &r->type, sizeof *t) == 0 && dark == r->dark) return;
  r->type = *t;
  r->dark = dark;
  if (read_opened_lay(&r->open, t, r->open.w, r->open.h)) relaid(r);
  else again(r);
}

void read_resize(ReadReader *r, float w, float h) {
  if (w <= 20 || h <= 20 || (w == r->open.w && h == r->open.h)) return;
  if (read_opened_lay(&r->open, &r->type, w, h)) relaid(r);
}

static void end(ReadReader *r) {
  aza_snap_drop(r->set);
  read_opened_end(&r->open);
  aza_snap_drop(r->shelves);
  aza_arena_free(&r->arena);
  aza_free(&r->anchor);
  aza_free(&r->given);
  aza_free(&r->rest);
  aza_free(&r->came.anchor);
  free(r->stretches);
  free(r->highlights);
  free(r->bookmarks);
  free(r->id);
  free(r);
}

ReadReader *read_open(ReadLibrary *l, const char *book, const ReadTypography *t, bool dark, float w, float h, ReadHost host, AzaError *error) {
  ReadReader *r = AZA_NEW(ReadReader);
  char path[1024];
  r->library = l;
  r->id = aza_text(aza_str(book));
  r->type = *t;
  r->dark = dark;
  r->part = r->landed_part = r->given_part = r->line = -1;
  const ReadShelves *s = read_library(l);
  const ReadBook *b = read_book(s, book);
  bool good = b != NULL;
  if (!good) aza_fail(error, AZA_MISSING, "This book isn't in your library any more.");
  if (good && !read_desk_take(book, &r->open)) {
    good = read_library_file(l, book, path);
    if (!good) aza_fail(error, AZA_MISSING, "This book isn't on this device yet.");
    good = good && read_opened(&r->open, b->format, path, book, b->language, error);
  }
  aza_snap_drop(s);
  if (!good) return end(r), NULL;
  r->kind = r->open.kind;
  look(r);
  if (!r->book) return aza_fail(error, AZA_MISSING, "This book isn't in your library any more."), end(r), NULL;
  read_lines(r);
  if (w <= 20) w = 20;
  if (h <= 20) h = 20;
  read_opened_lay(&r->open, t, w, h);
  r->only_opened = !r->book->placed;
  Target to = {.how = r->book->placed ? TO_SHARE : TO_START};
  int32_t part = read_opened_begins(&r->open, r->book, &to.through);
  if (to.through < 0) to = (Target){.how = TO_ANCHOR, .text = aza_str(r->book->anchor)};
  if (!load(r, part, to, OPENS)) {
    aza_fail(error, AZA_MALFORMED, "This book is damaged: none of its pages can be read.");
    return end(r), NULL;
  }
  r->kind->deepen(&r->open);
  r->host = host;
  return r;
}

void read_close(ReadReader *r) {
  if (!r) return;
  aza_snap_drop(r->set);
  r->set = NULL;
  read_desk_keep(r->id, &r->open);
  end(r);
}

const char *read_open_id(const ReadReader *r) { return r->id; }
bool read_is_pdf(const ReadReader *r) { return !r->kind->exact; }
