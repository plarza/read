// Reading, rule by rule: where the place is, what moves it, and what is said and marked there. Under it are the library in a folder of its own and books made up here.
#include "reading_books.h"
#include "reading/reader_inside.h"
#include "library/library_inside.h"
#include <unistd.h>

static const Spec NOVEL = {
    .name = "novel", .parts = 7, .paras = {2, 24, 24, 0, 24, 24, 3}, .aside = {[0] = true, [6] = true}, .line_count = 7,
    .lines = {{"Part One", 0, 1, -1}, {"One", 1, 1, 6}, {"Two", 1, 1, 14}, {"Three", 1, 2, 4}, {"Lost", 1, -1, -1}, {"Part Two", 0, 4, -1}, {"End", 0, 5, -1}},
    .links = {"c4.xhtml#s9", "https://example.com/a", "c77.xhtml", "javascript:run()"}, .link_count = 4, .language = "en"};
static const Spec SHORT = {.name = "short", .parts = 3, .paras = {12, 12, 12}, .line_count = 3, .lines = {{"A", 0, 0, -1}, {"B", 0, 1, -1}, {"C", 0, 2, -1}}, .language = "de"};
static const Spec HEBREW = {.name = "hebrew", .parts = 2, .paras = {12, 12}, .from_right = true, .language = "he"};
static const Spec TOKYO = {.name = "tokyo", .parts = 2, .paras = {3, 12}, .down = true, .language = "ja"};
static const Spec GONE = {.name = "gone", .parts = 2, .paras = {0, 0}, .language = "en"};
static const Spec SAID = {.name = "said", .parts = 1, .paras = {8}, .language = "fr",
                          .said = "  A   first\xe2\x80\xa8line \xf0\x9f\x8c\x8a of e\xcc\x81tudes, and then so many more words after it that nobody could want them all in a list of bookmarks, could they? No."};
static const Spec LONG = {.name = "endless", .parts = 2, .paras = {8000, 3}, .line_count = 2, .lines = {{"Low", 0, 0, 0}, {"High", 0, 0, 7000}}, .language = "en"};
static const Spec PAPER = {.name = "paper", .parts = 12, .line_count = 3, .lines = {{"Start", 0, 1, -1}, {"Middle", 0, 5, -1}, {"Close", 0, 10, -1}}};
static const Spec SCAN = {.name = "scan", .parts = 3, .pictures = true};
static const Spec *const ALL[] = {&NOVEL, &SHORT, &HEBREW, &TOKYO, &GONE, &SAID, &LONG, &PAPER, &SCAN};
enum { BOOKS = sizeof ALL / sizeof *ALL };

static char folder[256];
// ---- a desk to read at

static ReadLibrary *library;
static ReadReader *r;
static ReadTypography type;
static int shows, agains, screens;
static ReadMove last_move;
static char outside[128];
static void show(void *c, ReadMove m) { (void)c; shows++; last_move = m; }
static void again_(void *c) { (void)c; agains++; }
static void out_(void *c, const char *url) { (void)c; strlcpy(outside, url, sizeof outside); }
static void screen_(void *c, int32_t d) { (void)c; screens += d; }
static const ReadHost HOST = {show, again_, out_, NULL, screen_};

typedef struct { pthread_mutex_t lock; pthread_cond_t said; char id[80]; bool done, good; } Added;
static void added(void *context, const char *id, const AzaError *error) {
  Added *a = context;
  pthread_mutex_lock(&a->lock);
  if (id) strlcpy(a->id, id, sizeof a->id);
  a->good = !error;
  a->done = true;
  pthread_cond_signal(&a->said);
  pthread_mutex_unlock(&a->lock);
}

// The same book in a library of its own each time.
static const char *add(const Spec *s) {
  static Added a;
  char path[512];
  snprintf(path, sizeof path, "%s/%s.%s", folder, s->name, s == &PAPER || s == &SCAN ? "pdf" : "epub");
  a = (Added){.lock = PTHREAD_MUTEX_INITIALIZER, .said = PTHREAD_COND_INITIALIZER};
  read_add(library, path, added, &a);
  pthread_mutex_lock(&a.lock);
  while (!a.done) pthread_cond_wait(&a.said, &a.lock);
  pthread_mutex_unlock(&a.lock);
  CHECK(a.good);
  return a.id;
}

static ReadReader *open_at(const char *id, float w, float h) {
  AzaError error = {0};
  shows = agains = screens = 0;
  outside[0] = 0;
  ReadReader *made = read_open(library, id, &type, false, w, h, HOST, &error);
  CHECK_STR(aza_str(error.message), "");
  CHECK_INT(shows, 0);
  return made;
}

static const char *begin(const Spec *s) {
  static char id[80];
  static int number;
  char at[320];
  snprintf(at, sizeof at, "%s/library%d", folder, number++);
  aza_make_folders(at, NULL);
  read_prefs_apart(at);
  type = read_typography(true);
  library = read_library_open(&(ReadLibraryOptions){.folder = aza_text(aza_str(at)), .caches = aza_text(aza_str(at)), .testing = true});
  strlcpy(id, add(s), sizeof id);
  r = s == &GONE ? NULL : open_at(id, 390, 700);
  return id;
}

static void finish(void) {
  read_close(r);
  read_ready_forget();
  read_library_close(library);
  r = NULL;
}

// What the library has of the book now. Good until the next call.
static const ReadBook *kept(void) {
  static const ReadShelves *s;
  aza_snap_drop(s);
  s = library ? read_library(library) : NULL;
  return s ? read_book(s, read_open_id(r)) : NULL;
}

static int32_t find_in(const uint16_t *units, int32_t length, const char *text) {
  int32_t n = (int32_t)strlen(text);
  for (int32_t at = 0; at + n <= length; at++) {
    int32_t k = 0;
    while (k < n && units[at + k] == (uint8_t)text[k]) k++;
    if (k == n) return at;
  }
  return -1;
}
static bool on_page(const char *text) {
  const ReadLeaf *l = read_leaf_at(r, 0);
  int32_t at = find_in(l->units, l->length, text);
  bool is = read_span_has(l->span, at);
  aza_snap_drop(l);
  return is;
}
static ReadSpan span_of(const ReadLeaf *l, const char *text) {
  int32_t length;
  const uint16_t *units = read_leaf_text(l, &length);
  int32_t at = find_in(units, length, text);
  return (ReadSpan){at, at + (int32_t)strlen(text)};
}
// Where a page starts, or the first unit after it that isn't a line's end.
static int32_t r_start(const ReadLeaf *l) {
  int32_t at = l->span.from;
  while (at < l->length && l->units[at] <= ' ') at++;
  return at;
}
static void turn(int by) {
  for (; by > 0; by--) read_turn(r, 1);
  for (; by < 0; by++) read_turn(r, -1);
}
static int32_t marks(ReadMark *out) {
  const ReadLeaf *l = read_leaf_at(r, 0);
  int32_t n = read_marks_on(r, l, out, 16);
  aza_snap_drop(l);
  return n;
}

// ---- the place

static void a_book_only_opened_has_no_place(void) {
  begin(&NOVEL);
  ReadNow n = read_now(r);
  CHECK_INT(n.part, 1);                                         // past the cover, which isn't of the main flow
  CHECK_INT(n.page, 0);
  CHECK_STR(aza_str(n.title), "A Book");
  CHECK(n.progress > 0 && !n.at_end && !n.can_return && !n.bookmarked && !n.backwards);
  read_rested(r);
  read_resize(r, 700, 390);
  type.size = 24;
  read_restyle(r, &type, true);
  read_land(r, 1);                                              // under a finger, and back again
  read_land(r, -1);
  read_rested(r);
  CHECK(!kept()->placed && !kept()->finished);
  turn(1);
  CHECK(kept()->placed);
  CHECK_INT(read_cfi_part(aza_str(kept()->anchor)), 1);
  turn(-1);                                                     // it was read now, and so its first page is a place as any other
  CHECK(kept()->placed && kept()->progress < n.progress + 1e-9);
  finish();
}

static void pages_turn_through_the_book(void) {
  begin(&NOVEL);
  ReadNow n = read_now(r);
  int32_t pages = n.pages, turned = 0, part = 1;
  double before = -1;
  turn(-1);                                                     // to the cover, which only stands before
  CHECK_INT(read_now(r).part, 0);
  CHECK_INT(last_move, READ_BACK);
  while (read_now(r).part == 0) turn(1);
  CHECK_INT(last_move, READ_ON);
  for (int k = 0; k < 4096; k++) {
    n = read_now(r);
    CHECK(n.progress > before);
    before = n.progress;
    part = n.part;
    CHECK(part != 3);                                           // there is nothing in its file: passed over
    const ReadLeaf *next = read_leaf_at(r, 1);
    if (!next) break;
    CHECK(next->part > part || next->page == n.page + 1);
    ReadSpan span = next->span;
    aza_snap_drop(next);
    int was = shows;
    turn(1);
    turned++;
    CHECK_INT(shows, was + 1);
    const ReadLeaf *now = read_leaf_at(r, 0);
    CHECK(now->span.from == span.from && now->span.to == span.to);
    aza_snap_drop(now);
    if (n.at_end) break;
  }
  CHECK(turned > pages);
  while (read_now(r).part < 6 || read_now(r).left) turn(1);
  int was = shows;
  turn(1);
  CHECK_INT(shows, was);                                        // there is nothing after the last page
  CHECK(!read_leaf_at(r, 1));
  read_land(r, -4096);                                          // as far as there are pages
  CHECK_INT(read_now(r).part, 0);
  CHECK_INT(read_now(r).page, 0);
  CHECK(!read_leaf_at(r, -1));
  finish();
}

static void the_place_stays_through_any_change(void) {
  begin(&NOVEL);
  turn(5);
  char anchor[256];
  strlcpy(anchor, kept()->anchor, sizeof anchor);
  char words[33] = {0};
  const ReadLeaf *l = read_leaf_at(r, 0);
  for (int k = 0; k < 32; k++) words[k] = (char)l->units[l->span.from + k];
  aza_snap_drop(l);
  double progress = read_now(r).progress;
  const char *heading = read_now(r).heading;
  static const float SIZES[] = {12, 36, 19, 27, 14, 18};
  for (int k = 0; k < 6; k++) {
    type.size = SIZES[k];
    type.scroll = k == 3;
    type.margin = 10 + 8 * (float)k;
    read_restyle(r, &type, k & 1);
    read_resize(r, k & 1 ? 1100 : 390, k & 1 ? 500 : 700);
    CHECK_INT(last_move, READ_STAYS);
    CHECK(fabs(read_now(r).progress - progress) < 1e-12);       // the same place is the same share of the book at any size, and in a scroll
    CHECK(read_now(r).heading == heading);
    read_rested(r);
    CHECK_STR(aza_str(kept()->anchor), anchor);
    // And its words are on the page.
    CHECK(on_page(words));
  }
  read_land(r, 1);                                              // a look at the next page, and back: still the same words
  read_land(r, -1);
  read_rested(r);
  CHECK_STR(aza_str(kept()->anchor), anchor);
  int was = shows + agains;
  read_restyle(r, &type, true);                                 // k 5 was dark too: nothing changed
  read_resize(r, 1100, 500);
  read_resize(r, 8, 8);
  CHECK_INT(shows + agains, was);
  type.paper = READ_SEPIA;                                      // colours lay nothing out
  read_restyle(r, &type, true);
  CHECK_INT(shows + agains, was + 1);
  CHECK_INT(read_colours(r).page, 0xF6EEDC);
  finish();
}

static void the_same_place_reads_the_same_everywhere(void) {
  const char *id = begin(&NOVEL);
  read_go(r, 0.53);
  turn(1);
  ReadNow here = read_now(r);
  double progress = here.progress;
  char heading[64], anchor[256];
  strlcpy(heading, here.heading, sizeof heading);
  strlcpy(anchor, kept()->anchor, sizeof anchor);
  read_close(r);
  read_ready_forget();
  type.size = 31;
  r = open_at(id, 1200, 640);                                   // another device: other type, another window
  CHECK(fabs(read_now(r).progress - progress) < 1e-12);
  CHECK_STR(aza_str(read_now(r).heading), heading);
  read_rested(r);
  CHECK_STR(aza_str(kept()->anchor), anchor);
  finish();
}

static void the_last_page_finishes(void) {
  const char *id = begin(&SHORT);
  read_go(r, 1);
  while (read_leaf_at(r, 1)) turn(1);
  CHECK(read_now(r).at_end);
  CHECK(read_now(r).progress == 1);
  CHECK(kept()->finished);
  turn(-2);
  CHECK(!read_now(r).at_end && read_now(r).progress < 1);
  CHECK(kept()->finished);                                      // going back doesn't undo it
  while (read_leaf_at(r, 1)) turn(1);
  read_set_finished(library, id, false);
  read_close(r);
  r = open_at(id, 390, 700);
  CHECK(read_now(r).at_end);
  CHECK(!kept()->finished);                                     // opening isn't reaching it
  read_rested(r);                                               // nor is closing it there
  CHECK(!kept()->finished);
  finish();
}

// ---- going places

static void the_way_back(void) {
  begin(&NOVEL);
  turn(2);
  char anchor[256];
  strlcpy(anchor, kept()->anchor, sizeof anchor);
  read_mark_return(r);
  CHECK(read_now(r).can_return);
  read_go_line(r, 4);
  CHECK_INT(read_now(r).part, 4);
  CHECK_INT(last_move, READ_ON);
  turn(1);
  turn(1);
  CHECK(read_now(r).can_return);
  read_go_back(r);
  CHECK_INT(last_move, READ_BACK);
  CHECK(!read_now(r).can_return);
  CHECK_STR(aza_str(kept()->anchor), anchor);
  read_mark_return(r);
  read_go_line(r, 4);
  turn(3);                                                      // three pages read on
  CHECK(!read_now(r).can_return);
  read_go_back(r);
  CHECK_INT(read_now(r).part, 4);
  read_mark_return(r);
  read_go_line(r, 5);
  read_forget_return(r);
  CHECK(!read_now(r).can_return);
  read_mark_return(r);                                          // a jump to where one is leaves nothing to go back to
  read_go_anchor(r, kept()->anchor);
  CHECK(!read_now(r).can_return);
  finish();
}

static void the_slider(void) {
  begin(&NOVEL);
  turn(1);
  char anchor[256];
  strlcpy(anchor, kept()->anchor, sizeof anchor);
  for (int k = 0; k < 32; k++) {
    double at = 0.1 + 0.02 * k;
    int32_t page, of;
    read_scrub(r, at);
    CHECK(read_scrubbing(r));
    CHECK_INT(last_move, READ_STAYS);
    CHECK(read_page_at(r, at, &page, &of));                     // what it says is what is shown
    CHECK_INT(page, read_now(r).page);
    CHECK_INT(of, read_now(r).pages);
    read_rested(r);
    CHECK_STR(aza_str(kept()->anchor), anchor);                 // nothing is kept while it is in hand
  }
  read_scrubbed(r, 0.6);
  CHECK(!read_scrubbing(r));
  CHECK(fabs(kept()->progress - 0.6) < 0.05);
  CHECK(read_now(r).can_return);
  turn(2);
  CHECK(read_now(r).can_return);
  turn(1);
  CHECK(!read_now(r).can_return);
  double was = read_now(r).progress;
  read_go(r, was);                                              // to where a page says it is, is to that page
  CHECK(fabs(read_now(r).progress - was) < 1e-12);
  read_scrub(r, 0.2);
  read_scrubbed(r, was);
  CHECK(!read_now(r).can_return);                               // back where it was taken
  read_go(r, NAN);
  read_go(r, -4);
  read_go(r, 7);
  CHECK(read_now(r).progress > 0.9);
  finish();
}

static void another_device_reads_on(void) {
  begin(&NOVEL);
  turn(1);
  char mine[256], theirs[256];
  strlcpy(mine, kept()->anchor, sizeof mine);
  read_go_line(r, 4);
  strlcpy(theirs, kept()->anchor, sizeof theirs);
  read_go_back(r);
  read_go_anchor(r, mine);
  read_scrub(r, 0.05);
  read_keep_place(library, read_open_id(r), aza_str(theirs), 0.5, AZA_NONE, false);
  read_followed(r);
  CHECK_INT(read_now(r).part, 1);                               // not under a finger
  read_scrubbed(r, 0.05);
  read_forget_return(r);
  double was = read_now(r).progress;
  read_keep_place(library, read_open_id(r), aza_str(theirs), 0.5, AZA_NONE, false);
  read_followed(r);
  CHECK_INT(read_now(r).part, 4);
  CHECK_INT(last_move, READ_ON);
  CHECK_STR(aza_str(kept()->anchor), theirs);
  CHECK(read_now(r).can_return);
  int shown = shows;
  read_followed(r);                                             // it is there already
  CHECK_INT(shows, shown);
  read_go_back(r);
  CHECK(fabs(read_now(r).progress - was) < 1e-12);
  finish();
}

typedef struct { const char *book; ReadPlace place; } Theirs;
static bool put_theirs(AzaTx *tx, void *context) {
  const Theirs *t = context;
  AzaBuf id = {0}, json = {0};
  aza_add_format(&id, "%s/00000000000000ee", t->book);
  read_place_json(&t->place, &json);
  aza_insert(tx, "places", aza_all(&id), &(AzaSet){"place", aza_value_str(aza_all(&json))}, 1);
  aza_free(&id), aza_free(&json);
  return aza_db_good(aza_tx_db(tx));
}
static void theirs_is(const char *anchor, double progress) {     // another device's place, in the library but not told to the reader yet
  int64_t after = kept()->read;
  Theirs t = {read_open_id(r), {.anchor = aza_str(anchor), .at = after + 1000, .knew = after, .progress = progress}};
  CHECK(read_library_flush(library, 60000) && aza_sync_write(library->sync, put_theirs, &t, NULL));
  uint64_t until = aza_ticks_ms() + 60000;
  while (strcmp(kept()->anchor, anchor) && aza_ticks_ms() < until) aza_sleep(NULL, 4);
  CHECK_STR(aza_str(kept()->anchor), anchor);
}

static void only_who_reads_moves_the_place(void) {
  begin(&NOVEL);
  turn(1);
  char theirs[256];
  read_go_line(r, 4);
  strlcpy(theirs, kept()->anchor, sizeof theirs);
  read_go_line(r, 2);
  // The book is closed, or Read left, in the moment another device's place has come: it stands.
  theirs_is(theirs, 0.5);
  read_rested(r);
  CHECK_STR(aza_str(kept()->anchor), theirs);
  read_followed(r);
  CHECK_INT(read_now(r).part, 4);
  // One that says no more than how far: followed there, and it's still theirs.
  theirs_is("", 0.75);
  int was = shows;
  read_followed(r);
  CHECK_INT(shows, was + 1);
  read_rested(r);
  CHECK_STR(aza_str(kept()->anchor), "");
  turn(1);
  CHECK(kept()->anchor[0]);
  finish();
}

static void chapters_that_share_a_file(void) {
  begin(&NOVEL);
  CHECK_STR(aza_str(read_now(r).heading), "Part One");
  read_go_line(r, 1);
  CHECK(on_page("chapter 1 has its paragraph 006"));
  CHECK_STR(aza_str(kept()->chapter), read_now(r).heading);
  read_go_line(r, 2);
  while (read_now(r).line != 2) turn(1);
  CHECK_STR(aza_str(read_now(r).heading), "Two");
  read_go_anchor(r, "epubcfi(/6/4!/4/14/1:0)");                 // the seventh paragraph, where One begins
  ReadNow n = read_now(r);
  CHECK_INT(n.line, 1);
  CHECK(n.left < n.pages - 1 - n.page);                         // to where Two begins, not to the file's end
  turn(n.left);
  CHECK_INT(read_now(r).left, 0);
  CHECK(read_now(r).line == 1);
  turn(1);
  CHECK(on_page("chapter 1 has its paragraph 014") || read_now(r).line == 2);
  read_go_anchor(r, "epubcfi(/6/6!/4/2/1:0)");                  // before its file's first line it is still under the line before
  CHECK_STR(aza_str(read_now(r).heading), "Two");
  CHECK_STR(aza_str(read_heading_of(r, "epubcfi(/6/4!/4/4/1:3)")), "Part One");
  CHECK_STR(aza_str(read_heading_of(r, "epubcfi(/6/4!/4/20/1,:3,:9)")), "One");
  CHECK_STR(aza_str(read_heading_of(r, "epubcfi(/6/6!/4/40/1:3)")), "Three");
  CHECK_STR(aza_str(read_heading_of(r, "epubcfi(/6/8!/4/2/1:3)")), "Three");   // a file with nothing in it
  CHECK(!read_heading_of(r, "epubcfi(/6/2!/4/2/1:3)"));
  CHECK(!read_heading_of(r, "nonsense"));
  CHECK_STR(aza_str(read_heading_at(r, 1, 0)), "Part One");
  CHECK_STR(aza_str(read_heading_at(r, 1, 1 << 20)), "Two");
  CHECK_STR(aza_str(read_heading_at(r, 5, 9)), "End");
  CHECK(!read_heading_at(r, 0, 5) && !read_heading_at(r, -1, 0) && !read_heading_at(r, 99, 0));
  read_go_line(r, -1);
  read_go_line(r, 99);
  CHECK_INT(read_now(r).part, 2);
  finish();
}

static void links(void) {
  begin(&NOVEL);
  const ReadLeaf *l = read_leaf_at(r, 0);
  CHECK_INT(l->link_count, 4);
  read_go_link(r, l, 1);
  CHECK_STR(aza_str(outside), "https://example.com/a");
  outside[0] = 0;
  read_go_link(r, l, 2);
  read_go_link(r, l, 3);
  read_go_link(r, l, 4);
  CHECK_STR(aza_str(outside), "");
  CHECK_INT(shows, 0);
  CHECK(!read_now(r).can_return);
  read_go_link(r, l, 0);
  CHECK(on_page("chapter 4 has its paragraph 009"));
  CHECK(read_now(r).can_return);
  read_go_back(r);
  CHECK_INT(read_now(r).part, 1);
  CHECK_INT(read_now(r).page, 0);
  aza_snap_drop(l);
  finish();
}

static void contents_and_stretches(void) {
  begin(&NOVEL);
  const ReadContent *lines;
  const ReadStretch *all, *same;
  CHECK_INT(read_contents(r, &lines), 6);                       // the one that leads to no file isn't there
  CHECK_STR(aza_str(lines[3].title), "Three");
  CHECK_INT(lines[3].level, 1);
  CHECK(lines[3].progress > lines[1].progress && lines[4].progress < lines[5].progress);
  int32_t n = 0;                                                // where the lines inside chapters are is found out behind the page
  for (int k = 0; k < 512 && n != 7; k++) n = read_stretches(r, 64, &all), aza_sleep(NULL, 2);
  CHECK_INT(n, 7);                                              // what is before the first line, and each of them
  read_contents(r, &lines);
  CHECK(lines[0].progress < lines[1].progress && lines[1].progress < lines[2].progress && lines[2].progress < lines[3].progress);
  read_go(r, lines[2].progress);
  CHECK_INT(read_now(r).part, 1);
  CHECK(on_page("chapter 1 has its paragraph 014"));
  CHECK_STR(aza_str(all[0].title), "A Book");
  CHECK_INT(all[0].line, -1);
  CHECK_STR(aza_str(all[1].title), "Part One");
  CHECK_STR(aza_str(all[4].title), "Three");
  CHECK_INT(all[6].line, 5);
  CHECK(all[0].from == 0 && all[n - 1].to == 1);
  for (int32_t k = 1; k < n; k++) CHECK(all[k].from == all[k - 1].to && all[k].to > all[k].from);
  CHECK_INT(read_stretches(r, 64, &same), n);
  CHECK(all == same);                                           // worked out once
  CHECK_INT(read_stretches(r, 4, &all), 4);                     // the top level alone, as the next is too many
  CHECK_STR(aza_str(all[2].title), "Part Two");
  n = read_stretches(r, 2, &all);
  CHECK(n >= 1 && n <= 2 && all[0].from == 0 && all[n - 1].to == 1);
  CHECK_INT(read_stretches(r, 0, &all), 1);
  read_go(r, 0);
  finish();
  begin(&SCAN);                                                 // no contents at all
  CHECK_INT(read_contents(r, &lines), 0);
  CHECK_INT(read_stretches(r, 64, &all), 1);
  CHECK(all[0].from == 0 && all[0].to == 1);
  CHECK(!read_now(r).heading);
  CHECK_INT(read_now(r).line, -1);
  finish();
}

// One so long that a new size of type can't be set in a frame: the page is there at once, and what is said of it becomes exact.
static void a_chapter_without_end(void) {
  begin(&LONG);
  read_go(r, 0.4);
  turn(3);
  ReadNow was = read_now(r);
  char words[33] = {0};
  const ReadLeaf *l = read_leaf_at(r, 0);
  for (int i = 0; i < 32; i++) words[i] = (char)l->units[r_start(l) + i];
  aza_snap_drop(l);
  static const float SIZES[] = {22, 15, 31, 18};
  for (int k = 0; k < 4; k++) {
    type.size = SIZES[k];
    read_restyle(r, &type, false);
    ReadNow n = read_now(r);
    CHECK(on_page(words));
    CHECK(fabs(n.progress - was.progress) < 1e-12);
    CHECK_STR(aza_str(n.heading), "Low");
    // Its neighbours are the ones a whole chapter has, on both sides, and turning goes to them.
    l = read_leaf_at(r, 0);
    const ReadLeaf *before = read_leaf_at(r, -1), *after = read_leaf_at(r, 1);
    CHECK(before && after && before->span.to == l->span.from && after->span.from == l->span.to);
    int was_shown = shows;
    turn(-1);
    CHECK_INT(shows, was_shown + 1);
    CHECK_INT(last_move, READ_BACK);
    const ReadLeaf *now = read_leaf_at(r, 0);
    CHECK(now->span.from == before->span.from && now->span.to == before->span.to);
    aza_snap_drop(now);
    turn(1);
    CHECK_INT(last_move, READ_ON);
    CHECK(on_page(words));
    int32_t page, of;
    CHECK(!read_leaf_at(r, -(1 << 20)));                        // that waits for all of it
    CHECK(read_page_at(r, read_now(r).progress, &page, &of));
    CHECK_INT(page, read_now(r).page);
    CHECK_INT(of, read_now(r).pages);
    CHECK(abs(n.pages - of) <= 1 + of / 2 && abs(n.page - page) <= 1 + of / 2);   // until then, about
    aza_snap_drop(l);
    aza_snap_drop(before);
    aza_snap_drop(after);
  }
  // Opened, and gone about in, with nothing of it made before.
  char id[80];
  strlcpy(id, read_open_id(r), sizeof id);
  for (int k = 0; k < 3; k++) {
    read_rested(r);
    was = read_now(r);
    read_close(r);
    read_ready_forget();
    r = open_at(id, 390, 700);
    CHECK(fabs(read_now(r).progress - was.progress) < 1e-12);
    if (k == 0) {
      read_go_line(r, 1);
      CHECK_STR(aza_str(read_now(r).heading), "High");
      CHECK(on_page("paragraph 7000."));
    } else if (k == 1) {
      read_go(r, 1);
      CHECK_INT(read_now(r).part, 1);
      while (read_now(r).part) turn(-1);
      CHECK_INT(read_now(r).left, 0);
      CHECK(!read_now(r).at_end);
    }
  }
  finish();
}

// ---- marks

static void bookmarks(void) {
  begin(&NOVEL);
  turn(3);
  int32_t part = read_now(r).part, page = read_now(r).page;
  read_bookmark_page(r);
  CHECK(read_now(r).bookmarked);
  CHECK_INT(agains, 1);
  CHECK_INT(kept()->bookmark_count, 1);
  CHECK_STR(kept()->bookmarks[0].anchor, kept()->anchor);
  CHECK(kept()->bookmarks[0].text.length > 60 && kept()->bookmarks[0].text.length <= 120);
  CHECK(fabs(kept()->bookmarks[0].progress - read_now(r).progress) < 1e-12);
  turn(1);
  CHECK(!read_now(r).bookmarked);
  turn(-1);
  CHECK(read_now(r).bookmarked);
  char words[64];
  snprintf(words, sizeof words, "%.40s", kept()->bookmarks[0].text.at);
  type.size = 30;                                               // its words are on another page now
  read_restyle(r, &type, false);
  CHECK(read_now(r).bookmarked && on_page(words));
  read_bookmark_page(r);
  CHECK(!read_now(r).bookmarked);
  CHECK_INT(kept()->bookmark_count, 0);
  // From elsewhere, by an old CFI.
  char anchor[64];
  type.size = 18;
  read_restyle(r, &type, false);
  snprintf(anchor, sizeof anchor, "epubcfi(/6/%d!/4/2/1:0)", part * 2 + 2);
  read_bookmark(library, read_open_id(r), aza_str(anchor), AZA_STR("x"), 0.1);
  read_library_changed(r);
  read_go_anchor(r, anchor);
  CHECK(read_now(r).bookmarked);
  (void)page;
  finish();
  begin(&SAID);
  read_bookmark_page(r);
  CHECK_STR(kept()->bookmarks[0].text, "A first line \xf0\x9f\x8c\x8a of e\xcc\x81tudes, and then so many more words after it that nobody could want them all in a list of bookmarks, c");
  finish();
}

static void highlights(void) {
  begin(&NOVEL);
  ReadMark all[16];
  read_go_line(r, 4);
  const ReadLeaf *l = read_leaf_at(r, 0);
  CHECK(read_mark_span(r, l, span_of(l, "chapter 4 has"), READ_GREEN));
  CHECK(!read_mark_span(r, l, (ReadSpan){7, 7}, READ_GREEN));
  CHECK(!read_mark_span(r, l, (ReadSpan){INT32_MAX - 1, INT32_MAX}, READ_GREEN));
  CHECK_INT(kept()->highlight_count, 1);
  CHECK_STR(kept()->highlights[0].text, "chapter 4 has");
  CHECK_INT(read_marks_on(r, l, all, 16), 1);
  CHECK(all[0].span.from == span_of(l, "chapter 4 has").from && read_span_length(all[0].span) == 13);
  CHECK_INT(all[0].color, 0x33C759);
  CHECK(all[0].alpha == 0.36f);
  CHECK_STR(aza_str(read_mark_id(r, all[0].mark)), kept()->highlights[0].id);
  CHECK(!read_mark_id(r, -1) && !read_mark_id(r, 99));
  int was = agains;
  read_library_changed(r);                                      // nothing of this book's
  CHECK_INT(agains, was);
  read_recolor(library, kept()->highlights[0].id, READ_PINK);
  read_library_changed(r);
  CHECK_INT(agains, was + 1);
  type.paper = READ_BLACK;
  read_restyle(r, &type, false);
  CHECK_INT(marks(all), 1);
  CHECK_INT(all[0].color, 0xFF385E);
  turn(1);
  CHECK_INT(marks(all), 0);
  CHECK_INT(read_marks_on(r, l, all, 16), 1);                   // on the page beside too
  CHECK_INT(read_marks_on(r, l, all, 0), 0);
  // Two paragraphs, and one that is only a point, from elsewhere.
  read_highlight(library, read_open_id(r), AZA_STR("epubcfi(/6/10!/4,/2/1:5,/4/1:9)"), AZA_STR("x"), 0.5, READ_BLUE);
  read_highlight(library, read_open_id(r), AZA_STR("epubcfi(/6/10!/4/2/1:5)"), AZA_STR("x"), 0.5, READ_BLUE);
  read_highlight(library, read_open_id(r), AZA_STR("nonsense"), AZA_STR("x"), 0.5, READ_BLUE);
  read_library_changed(r);
  CHECK_INT(read_marks_on(r, l, all, 16), 2);
  CHECK_INT(read_marks_on(r, l, all, 1), 1);
  aza_snap_drop(l);
  const char *id = kept()->highlights[0].id;
  read_unmark(library, id);
  read_library_changed(r);
  CHECK_INT(kept()->highlight_count, 3);
  finish();
}

static void a_match_is_lit(void) {
  begin(&NOVEL);
  ReadMark all[16];
  read_go_line(r, 5);
  const ReadLeaf *l = read_leaf_at(r, 0);
  ReadSpan span = span_of(l, "paragraph 011");
  aza_snap_drop(l);
  read_go(r, 0.1);
  read_go_hit(r, 5, span);
  CHECK(on_page("paragraph 011") && read_now(r).part == 5 && read_now(r).matched);
  CHECK_INT(marks(all), 1);
  CHECK(all[0].span.from == span.from && all[0].span.to == span.to && all[0].mark == -1 && all[0].color == 0xFFD60A);
  type.size = 26;
  read_restyle(r, &type, false);                                // still lit, whatever it is set in
  CHECK(read_now(r).matched);
  turn(1);
  CHECK(read_now(r).matched);
  turn(-1);
  int was = agains;
  read_unmatch(r);
  CHECK_INT(agains, was + 1);
  CHECK(!read_now(r).matched);
  CHECK_INT(marks(all), 0);
  read_unmatch(r);
  CHECK_INT(agains, was + 1);
  read_go_hit(r, 5, span);
  read_go_line(r, 0);                                           // moved on
  CHECK(!read_now(r).matched);
  read_go_hit(r, 5, (ReadSpan){-9, INT32_MAX});
  read_go_hit(r, 99, span);
  CHECK_INT(read_now(r).part, 5);
  finish();
}

// ---- a scroll

static void a_scroll(void) {
  begin(&SHORT);
  turn(1);
  type.scroll = true;
  double was = read_now(r).progress;
  read_restyle(r, &type, false);
  CHECK(read_now(r).scroll);
  CHECK(fabs(read_now(r).progress - was) < 1e-12);
  float y;
  const ReadLeaf *l = read_scroll_start(r, &y);
  CHECK(y > 0 && y < l->h);
  CHECK(l->way->at_y(l, y + 8) > 0);
  read_scrolled(r, l, y, 700, false, false);                    // the screen says where it stands: that takes the place from nobody
  CHECK(fabs(read_now(r).progress - was) < 1e-12);
  char anchor[256];
  strlcpy(anchor, kept()->anchor, sizeof anchor);
  read_scrolled(r, l, y + 300, 700, false, true);
  CHECK(read_now(r).progress > was);
  CHECK_STR(aza_str(kept()->anchor), anchor);                   // kept once it rests
  read_rested(r);
  CHECK(!aza_same(aza_str(kept()->anchor), aza_str(anchor)));
  ReadNow n = read_now(r);
  CHECK(n.pages > 1 && n.page + n.left == n.pages - 1);
  read_bookmark_page(r);
  CHECK(read_now(r).bookmarked);
  read_scrolled(r, l, y + 2000 < l->h - 700 ? y + 2000 : l->h - 700, 700, false, true);
  CHECK(!read_now(r).bookmarked);
  read_turn(r, 1);
  read_turn(r, 1);
  read_turn(r, -1);
  CHECK_INT(screens, 1);
  CHECK(!read_scroll_beside(r, l, -1));
  const ReadLeaf *next = read_scroll_beside(r, l, 1);
  CHECK_INT(next->part, 1);
  read_scrolled(r, next, 40, 700, false, true);
  CHECK_STR(aza_str(read_now(r).heading), "B");
  int32_t page, of;
  CHECK(read_page_at(r, read_now(r).progress, &page, &of) && page == 0 && of == read_now(r).pages);
  CHECK(!read_page_at(r, 0.99, &page, &of));
  // A match is seen with something above it.
  ReadSpan span = span_of(next, "paragraph 009");
  read_go_hit(r, 1, span);
  aza_snap_drop(l);
  aza_snap_drop(next);
  l = read_scroll_start(r, &y);
  CHECK(fabsf(l->way->y_of(l, span.from) - 128 - y) < 0.1f);
  aza_snap_drop(l);
  // The end finishes the book, reached by hand or by a jump.
  CHECK(!kept()->finished);
  read_go(r, 1);
  l = read_scroll_start(r, &y);
  CHECK(read_now(r).at_end == (y + 700 >= l->h - 4));
  read_scrolled(r, l, l->h - 700, 700, true, true);
  read_rested(r);
  CHECK(read_now(r).at_end && read_now(r).progress == 1 && kept()->finished);
  aza_snap_drop(l);
  type.scroll = false;
  read_restyle(r, &type, false);
  CHECK(!read_now(r).scroll && read_now(r).part == 2);
  finish();
}

// ---- a PDF

static void a_pdf(void) {
  const char *id = begin(&PAPER);
  ReadMark all[16];
  ReadNow n = read_now(r);
  CHECK(read_is_pdf(r) && n.part == 0 && n.page == 0 && n.pages == 12 && n.left == 11 && n.progress == 0 && !n.backwards && !n.heading);
  read_rested(r);
  CHECK(!kept()->placed);
  turn(1);
  CHECK_STR(aza_str(kept()->anchor), "page:1");
  CHECK_STR(aza_str(kept()->chapter), "Start");
  CHECK(fabs(kept()->progress - 1.0 / 11) < 1e-12);
  read_go_line(r, 1);
  CHECK_INT(read_now(r).page, 5);
  CHECK_INT(last_move, READ_ON);
  read_go_anchor(r, "page:3:5-11");
  CHECK_INT(read_now(r).page, 3);
  CHECK_INT(last_move, READ_BACK);
  CHECK_STR(aza_str(kept()->anchor), "page:3");
  read_go_anchor(r, "page:77");
  read_go_anchor(r, "page:");
  read_go_anchor(r, "page:99999999999999999999");
  CHECK_INT(read_now(r).page, 3);
  CHECK_STR(aza_str(read_heading_of(r, "page:7:1-2")), "Middle");
  CHECK_STR(aza_str(read_heading_of(r, "page:0")), "Page 1");
  CHECK_STR(aza_str(read_heading_at(r, 11, 3)), "Close");
  const ReadLeaf *l = read_leaf_at(r, 0);
  CHECK_INT(l->part, 3);
  CHECK(read_mark_span(r, l, span_of(l, "number"), READ_YELLOW));
  aza_snap_drop(l);
  CHECK_STR(kept()->highlights[0].anchor, "page:3:5-11");
  CHECK_STR(kept()->highlights[0].text, "number");
  read_highlight(library, id, AZA_STR("page:3"), AZA_STR("x"), 0.5, READ_BLUE);      // no words: a page
  read_highlight(library, id, AZA_STR("page:3:9-4"), AZA_STR("x"), 0.5, READ_BLUE);
  read_highlight(library, id, AZA_STR("page:4:0-4"), AZA_STR("x"), 0.5, READ_BLUE);
  read_library_changed(r);
  CHECK_INT(marks(all), 1);
  CHECK(all[0].span.from == 5 && all[0].span.to == 11);
  read_bookmark_page(r);
  CHECK(read_now(r).bookmarked);
  CHECK_STR(kept()->bookmarks[0].anchor, "page:3");
  CHECK_STR(kept()->bookmarks[0].text, "Page number 4 is here");
  turn(1);
  CHECK(!read_now(r).bookmarked);
  read_go_hit(r, 8, (ReadSpan){5, 11});
  CHECK_INT(marks(all), 1);
  CHECK(read_now(r).matched && all[0].mark == -1);
  read_go(r, 0.5);
  CHECK_INT(read_now(r).page, 6);                               // 5.5, rounded
  int32_t page, of;
  CHECK(read_page_at(r, 0.5, &page, &of) && page == 6 && of == 12);
  read_scrub(r, 0.9);
  CHECK_STR(aza_str(kept()->anchor), "page:6");
  read_scrubbed(r, 0.9);
  CHECK_STR(aza_str(kept()->anchor), "page:10");
  read_go_back(r);
  CHECK_INT(read_now(r).page, 6);
  const ReadStretch *parts;
  CHECK_INT(read_stretches(r, 64, &parts), 4);
  CHECK(!read_now(r).no_words);
  // A scroll.
  type.scroll = true;
  read_restyle(r, &type, true);
  CHECK_INT(read_colours(r).page, 0);                           // round it, the app's own dark
  float y;
  l = read_scroll_start(r, &y);
  CHECK(l->part == 6 && y == 0);
  read_scrolled(r, l, l->h / 2, 700, false, true);
  aza_snap_drop(l);
  read_resize(r, 780, 1400);
  l = read_scroll_start(r, &y);
  CHECK(l->part == 6 && fabsf(y - l->h / 2) < 1);               // as far down its page
  read_scrolled(r, l, 10, 1400, true, true);                    // the last ones are short: the end is the last page
  read_rested(r);
  CHECK(read_now(r).page == 11 && read_now(r).progress == 1 && kept()->finished);
  aza_snap_drop(l);
  finish();
  begin(&SCAN);
  for (int k = 0; k < 256 && !read_now(r).no_words; k++) aza_sleep(NULL, 4);
  CHECK(read_now(r).no_words);
  read_bookmark_page(r);
  CHECK(read_now(r).bookmarked);
  finish();
}

// ---- which way

static void books_from_the_right(void) {
  begin(&HEBREW);
  CHECK(read_now(r).backwards);
  turn(1);
  CHECK_INT(read_now(r).page, 1);
  CHECK_INT(last_move, READ_ON);
  finish();
  begin(&TOKYO);                                                // its text runs down, and nothing says that its pages go back
  CHECK(read_now(r).backwards);
  finish();
  begin(&SHORT);
  CHECK(!read_now(r).backwards);
  finish();
}

// ---- before and after

static void what_is_ready(void) {
  const char *id = begin(&NOVEL);
  turn(4);
  const ReadLeaf *l = read_leaf_at(r, 0);
  read_close(r);
  CHECK(read_desk_has(id));
  r = open_at(id, 390, 700);                                    // closed, it was there still: the same page itself
  CHECK(!read_desk_has(id));
  const ReadLeaf *same = read_leaf_at(r, 0);
  CHECK(l == same);
  aza_snap_drop(l);
  aza_snap_drop(same);
  double was = read_now(r).progress;
  read_close(r);
  read_ready_forget();
  CHECK(!read_desk_has(id));
  const ReadShelves *s = read_library(library);
  read_ready(library, read_book(s, id), &type, 390, 700);
  CHECK(read_desk_has(id));
  read_ready(library, read_book(s, id), &type, 390, 700);
  r = open_at(id, 390, 700);
  CHECK(fabs(read_now(r).progress - was) < 1e-12);
  read_close(r);
  // More than the desk holds, some of them taken away while they are made.
  static const Spec *const MORE[] = {&SHORT, &HEBREW, &TOKYO, &GONE, &SAID, &PAPER, &SCAN};
  for (int k = 0; k < 7; k++) add(MORE[k]);
  aza_snap_drop(s);
  s = read_library(library);
  for (int turn_ = 0; turn_ < 16; turn_++) {
    for (int32_t k = 0; k < s->count; k++) read_ready(library, &s->books[k], &type, 390, 700);
    if (turn_ & 1) read_ready_forget();
  }
  for (int32_t k = 0; k < s->count; k++) {
    ReadOpened o;
    if (read_desk_take(s->books[k].id, &o)) read_opened_end(&o);
  }
  aza_snap_drop(s);
  r = open_at(id, 390, 700);
  finish();
}

static void what_cannot_be_opened(void) {
  const char *id = begin(&GONE);
  AzaError error = {0};
  CHECK(!read_open(library, id, &type, false, 390, 700, HOST, &error));
  CHECK(error.message[0] != 0);
  error = (AzaError){0};
  CHECK(!read_open(library, "nobody", &type, false, 390, 700, HOST, &error));
  CHECK(error.message[0] != 0);
  read_close(NULL);
  read_ready_forget();
  read_library_close(library);
}

// Places come from other devices: whatever they say, the reader stands on a page of the book.
static void places_that_make_no_sense(void) {
  static const char *const SEEDS[] = {"epubcfi(/6/4!/4/14/1:12)", "epubcfi(/6/6!/4,/2/1:5,/4/1:9)", "page:3:5-11", "epubcfi(/6/4!/4/2[s0]/1:0)"};
  for (int kind = 0; kind < 2; kind++) {
    begin(kind ? &PAPER : &NOVEL);
    uint32_t dice = 7;
    for (int k = 0; k < 1 << 12; k++) {
      char anchor[64];
      strlcpy(anchor, SEEDS[k % 4], sizeof anchor);
      for (int i = 0; i < 1 + k % 5; i++) {
        dice = dice * 1664525 + 1013904223;
        size_t at = (dice >> 8) % strlen(anchor);
        anchor[at] = "0123456789/:,!()[]^-9a"[(dice >> 20) % 22];
      }
      read_go_anchor(r, anchor);
      read_heading_of(r, anchor);
      ReadNow n = read_now(r);
      CHECK(n.page >= 0 && n.page < n.pages && n.left >= 0 && n.progress >= 0 && n.progress <= 1);
    }
    finish();
  }
}

static void a_turn_is_quick(void) {
  begin(&NOVEL);
  enum { TIMES = 1 << 12 };
  read_go(r, 0.5);
  for (int k = 0; k < 8; k++) turn(1), turn(-1);
  uint64_t since = clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID);   // this thread's own, whatever else the machine does
  for (int k = 0; k < TIMES; k++) turn(k & 1 ? -1 : 1);
  double each = (double)(clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID) - since) / 1000 / (double)TIMES;
  printf("     a turn: %.2f us\n", each);
#if !__has_feature(address_sanitizer) && !__has_feature(thread_sanitizer)
  CHECK(each < 50);
#endif
  finish();
}

int main(void) {
  snprintf(folder, sizeof folder, "/tmp/read-reading-%d", getpid());
  aza_make_folders(folder, NULL);
  for (int k = 0; k < BOOKS; k++) {
    char path[512];
    bool pdf = ALL[k] == &PAPER || ALL[k] == &SCAN;
    snprintf(path, sizeof path, "%s/%s.%s", folder, ALL[k]->name, pdf ? "pdf" : "epub");
    (pdf ? write_pdf : write_epub)(ALL[k], path);
  }
  RUN(a_book_only_opened_has_no_place);
  RUN(pages_turn_through_the_book);
  RUN(the_place_stays_through_any_change);
  RUN(the_same_place_reads_the_same_everywhere);
  RUN(the_last_page_finishes);
  RUN(the_way_back);
  RUN(the_slider);
  RUN(another_device_reads_on);
  RUN(only_who_reads_moves_the_place);
  RUN(chapters_that_share_a_file);
  RUN(links);
  RUN(contents_and_stretches);
  RUN(a_chapter_without_end);
  RUN(bookmarks);
  RUN(highlights);
  RUN(a_match_is_lit);
  RUN(a_scroll);
  RUN(a_pdf);
  RUN(books_from_the_right);
  RUN(what_is_ready);
  RUN(what_cannot_be_opened);
  RUN(places_that_make_no_sense);
  RUN(a_turn_is_quick);
  aza_remove_tree(folder);
  return DONE();
}
