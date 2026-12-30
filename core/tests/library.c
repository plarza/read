// The library: what is done is in the next snapshot, stays through a kill and a full disk, and is the same on two devices whatever they do at the same time.
#include "library_books.h"

#include <copyfile.h>
#include <signal.h>
#include <spawn.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>

#include "tests/fake_log.h"

static const char *hash_of(int n) {
  static char hash[8][65];
  static int turn;
  char *h = hash[turn++ % 8];
  snprintf(h, 65, "%064x", n);
  return h;
}

// Puts a book in without a file, as another device's comes.
static bool put_book(AzaTx *tx, void *context) {
  int n = *(int *)context;
  char title[32], *id = aza_text(aza_str(hash_of(n)));
  snprintf(title, sizeof title, "Book %d", n);
  const AzaSet fields[] = {{"format", aza_value_str(AZA_STR("epub"))}, {"size", aza_value_int(1000)}, {"added", aza_value_int(1000 + n)}, {"title", aza_value_str(aza_str(title))},
                           {"author", aza_value_str(AZA_STR("Mira Fenwick"))}, {"finished", aza_value_int(0)}, {"file", aza_value_str(aza_str(id))}};
  aza_insert(tx, "books", aza_str(id), fields, 7);
  free(id);
  return aza_db_good(aza_tx_db(tx));
}

static int32_t count_of(ReadLibrary *l) {
  const ReadShelves *s = read_library(l);
  int32_t count = s->count;
  aza_snap_drop(s);
  return count;
}

// One line about one book, now.
static const char *now_of(ReadLibrary *l, const char *id) {
  static AzaBuf out;
  const ReadShelves *s = read_library(l);
  const ReadBook *b = read_book(s, id);
  aza_clear(&out);
  aza_add_text(&out, "");
  if (b) test_describe_book(b, s, &out);
  aza_snap_drop(s);
  return out.at;
}
#define SAYS(l, id, what) (strstr(now_of(l, id), what) != NULL)

static void the_store_of_the_rust_is_his_library(void) {
  aza_make_folders(test_path("rust"), NULL);
  CHECK(copyfile("tests/vectors/library.sqlite", test_path("rust/store.sqlite"), NULL, COPYFILE_DATA) == 0);
  ReadLibrary *l = test_library("rust", NULL, NULL, NULL);
  const ReadShelves *s = read_library(l);
  CHECK_INT(s->count, 32);
  CHECK_INT(s->shelf_count, 3);
  CHECK(s->shelf_count == 3 && !strcmp(s->shelves[0].name, "Shelf 2") && s->shelves[0].count == 8);   // the oldest first
  int32_t highlights = 0, bookmarks = 0, placed = 0, finished = 0;
  for (int32_t i = 0; i < s->count; i++) {
    const ReadBook *b = &s->books[i];
    CHECK(!i || strcmp(s->books[i - 1].id, b->id) < 0);
    highlights += b->highlight_count, bookmarks += b->bookmark_count, placed += b->placed, finished += b->finished;
    for (int32_t j = 1; j < b->highlight_count; j++) CHECK(b->highlights[j - 1].progress <= b->highlights[j].progress);
    if (b->placed && !b->finished) CHECK(!strcmp(b->anchor, b->chapter ? "epubcfi(/6/8!/4/2/1:0)" : "epubcfi(/6/10!/4/2/1:7)"));
  }
  CHECK_INT(highlights + bookmarks, 61);
  CHECK_INT(bookmarks, 6);
  CHECK_INT(placed, 16);
  CHECK_INT(finished, 4);
  aza_snap_drop(s);
  read_library_close(l);
}

static void what_is_done_is_there_at_once_and_stays(void) {
  ReadLibrary *l = test_library("once", NULL, NULL, NULL);
  int one = 1, two = 2;
  CHECK(aza_sync_write(l->sync, put_book, &one, NULL) && aza_sync_write(l->sync, put_book, &two, NULL));
  UNTIL(count_of(l) == 2);
  const char *id = aza_text(aza_str(hash_of(1)));
  const ReadShelves *before = read_library(l);
  read_set_title(l, id, "Lantern Road");
  CHECK(SAYS(l, id, "|Lantern Road|"));
  read_set_author(l, id, "Ada Okonkwo");
  read_keep_place(l, id, AZA_STR("epubcfi(/6/8!/4/2/1:0)"), 0.25, AZA_STR("Four"), false);
  CHECK(SAYS(l, id, "|0|0.25 1|epubcfi(/6/8!/4/2/1:0)|Four"));
  read_highlight(l, id, AZA_STR("b"), AZA_STR("second"), 0.5, READ_PINK);
  read_highlight(l, id, AZA_STR("a"), AZA_STR("first"), 0.25, READ_BLUE);
  read_bookmark(l, id, AZA_STR("c"), AZA_STR("page"), 0.75);
  const ReadShelves *s = read_library(l);
  const ReadBook *b = read_book(s, id);
  CHECK(b && b->highlight_count == 2 && b->bookmark_count == 1);
  if (b && b->highlight_count == 2) {
    CHECK_STR(b->highlights[0].text, "first");
    read_recolor(l, b->highlights[0].id, READ_PURPLE);
    CHECK(b->highlights[0].tint == READ_BLUE);                  // a snapshot never changes
    read_unmark(l, b->highlights[1].id);
    read_unmark(l, b->bookmarks[0].id);
  }
  aza_snap_drop(s);
  CHECK(SAYS(l, id, "0.25 ") && SAYS(l, id, " 4\n") && !SAYS(l, id, "second") && !SAYS(l, id, "bookmark"));
  char sea[37], hill[37];
  read_add_shelf(l, "By the sea", id, sea);
  read_add_shelf(l, "Hill", NULL, hill);
  CHECK(SAYS(l, id, "on By the sea") && !SAYS(l, id, "on Hill"));
  read_rename_shelf(l, sea, "By the lake");
  read_put_on_shelf(l, id, hill, true);
  CHECK(SAYS(l, id, "on By the lake") && SAYS(l, id, "on Hill"));
  read_remove_shelf(l, sea);
  CHECK(!SAYS(l, id, "lake") && SAYS(l, id, "on Hill"));
  // Reaching the end finishes a book; going back doesn't undo it.
  read_keep_place(l, id, AZA_STR("end"), 1, AZA_NONE, true);
  read_keep_place(l, id, AZA_STR("middle"), 0.5, AZA_NONE, false);
  CHECK(SAYS(l, id, "|1|1 1|middle|-"));
  read_set_finished(l, id, false);
  CHECK(SAYS(l, id, "|0|0.5 1|middle"));
  read_remove(l, hash_of(2));
  CHECK_INT(count_of(l), 1);
  // None of it means anything for what isn't there.
  read_remove(l, hash_of(2));
  read_set_title(l, hash_of(9), "x");
  read_keep_place(l, NULL, AZA_STR("x"), 1, AZA_NONE, true);
  read_highlight(l, hash_of(9), AZA_STR("b"), AZA_STR("second"), 0.5, READ_PINK);
  read_unmark(l, "nothing");
  read_rename_shelf(l, sea, "x");
  read_put_on_shelf(l, id, sea, true);
  CHECK(read_library_flush(l, 60000));
  AzaBuf had = {0}, has = {0};
  test_describe(l, &had);
  read_library_close(l);
  CHECK(before->count == 2 && !strcmp(read_book(before, id)->title, "Book 1"));   // it outlives the library
  aza_snap_drop(before);
  l = test_library("once", NULL, NULL, NULL);
  test_describe(l, &has);
  CHECK_STR(aza_all(&has), had.at);
  read_library_close(l);
  aza_free(&had), aza_free(&has);
  free((void *)id);
}

// ---- adding

static void a_book_is_added_once_and_comes_back_with_its_marks(void) {
  const char *text[] = {"The first lamp was lit.", "The road went on."};
  test_book(test_path("Tide_Tables.epub"), (TestBook){"Tide Tables (Kindle Edition)", "Okonkwo, Ada", "en-gb", text, 2, true});
  test_book(test_path("other.zip"), (TestBook){"Lantern", "Mira Fenwick", "und", text, 1, false});
  aza_write_file(test_path("note.TXT"), AZA_STR("hello"), NULL);
  aza_write_file(test_path("cut.epub"), AZA_STR("PK\3\4 and no more"), NULL);
  ReadLibrary *l = test_library("adding", NULL, NULL, NULL);
  TestDone one = test_add(l, test_path("Tide_Tables.epub"));
  CHECK_STR(aza_str(one.error.message), "");
  CHECK(SAYS(l, one.id, "|Tide Tables|Ada Okonkwo|en-GB|"));    // there when `done` says so
  const ReadShelves *s = read_library(l);
  const ReadBook *b = read_book(s, one.id);
  CHECK(b && b->here && b->cover && b->cover_here && !b->placed && s->bytes_here == (uint64_t)b->size && b->size == aza_file_size(test_path("Tide_Tables.epub")));
  char path[1024], *cover = b && b->cover ? aza_text(aza_str(b->cover)) : NULL;
  CHECK(read_library_file(l, one.id, path) && aza_exists(path) && cover && read_library_file(l, cover, path) && !read_library_file(l, "../store.sqlite", path));
  aza_snap_drop(s);
  CHECK(test_add(l, test_path("other.zip")).id[0]);             // by its bytes, whatever it's called
  TestDone bad = test_add(l, test_path("note.TXT"));
  CHECK_STR(aza_str(bad.error.message), "Read opens EPUB and PDF files, not .txt.");
  aza_write_file(test_path("called.epub"), AZA_STR("only called one"), NULL), aza_write_file(test_path("nothing.pdf"), AZA_STR(""), NULL);
  TestDone called = test_add(l, test_path("called.epub")), nothing = test_add(l, test_path("nothing.pdf"));
  CHECK_STR(aza_str(called.error.message), "This file isn't an EPUB, only called one.");
  CHECK_STR(aza_str(nothing.error.message), "This file is empty.");
  CHECK(!bad.id[0] && test_add(l, test_path("cut.epub")).error.problem && test_add(l, test_path("nowhere.epub")).error.problem);
  CHECK_INT(count_of(l), 2);
  read_highlight(l, one.id, AZA_STR("a"), AZA_STR("lamp"), 0.25, READ_GREEN);
  read_set_title(l, one.id, "Mine");
  CHECK(!strcmp(test_add(l, test_path("Tide_Tables.epub")).id, one.id) && SAYS(l, one.id, "|Mine|"));
  read_remove(l, one.id);
  CHECK_INT(count_of(l), 1);
  CHECK(!strcmp(test_add(l, test_path("Tide_Tables.epub")).id, one.id));
  CHECK(SAYS(l, one.id, "|Mine|") && SAYS(l, one.id, "|lamp|"));
  // A cover of one's own.
  AzaBuf png = {0};
  test_png(&png, 8, 8, 3);
  aza_write_file(test_path("cover.png"), aza_all(&png), NULL);
  aza_free(&png);
  TestDone done = {.signal = aza_signal_new()};
  read_set_cover(l, one.id, test_path("cover.png"), test_done, &done);
  CHECK(aza_wait(done.signal, NULL, 60000) && !done.error.problem && cover && !SAYS(l, one.id, cover));
  read_set_cover(l, one.id, test_path("note.TXT"), test_done, &done);
  CHECK(aza_wait(done.signal, NULL, 60000) && done.error.problem);
  aza_signal_free(done.signal);
  free(cover);
  read_library_close(l);
}

// ---- several devices

typedef struct { _Atomic int changed, moved; } Heard;
static void heard_changed(void *context) { ((Heard *)context)->changed++; }
static void heard_moved(void *context, const char *book) { (void)book; ((Heard *)context)->moved++; }

static void another_device_reads_on(void) {
  FakeNode *node = fake_node_new((uint64_t)aza_now_ms(), 1 << 20);
  FakeClient *a = fake_client_new(node, 1), *b = fake_client_new(node, 2);
  Heard heard_a = {0}, heard_b = {0};
  ReadLibrary *phone = test_library("phone", heard_changed, heard_moved, &heard_a), *mac = test_library("mac", heard_changed, heard_moved, &heard_b);
  library_follow(phone, "ab", fake_log(a));
  library_follow(mac, "ab", fake_log(b));
  const char *text[] = {"The first lamp was lit."};
  test_book(test_path("far.epub"), (TestBook){"Far", "Mira Fenwick", "en", text, 1, true});
  TestDone added = test_add(phone, test_path("far.epub"));
  // The other has it, its cover and its file without being asked.
#define BOTH_HERE(l) ({ const ReadShelves *s_ = read_library(l); const ReadBook *b_ = read_book(s_, added.id); bool is_ = b_ && b_->here && b_->cover_here; aza_snap_drop(s_); is_; })
  UNTIL(BOTH_HERE(mac));
  CHECK_INT(heard_b.moved, 0);
  read_keep_place(phone, added.id, AZA_STR("p"), 0.5, AZA_STR("One"), false);
  CHECK(read_library_flush(phone, 60000));
  UNTIL(SAYS(mac, added.id, "|0.5 1|p|One"));
  UNTIL(heard_b.moved == 1);
  // It goes on from there, and back on purpose.
  read_keep_place(mac, added.id, AZA_STR("q"), 0.25, AZA_NONE, false);
  CHECK(read_library_flush(mac, 60000));
  UNTIL(SAYS(phone, added.id, "|0.25 1|q|-"));
  UNTIL(heard_a.moved == 1);
  CHECK_INT(heard_b.moved, 1);
  // Following it there isn't reading: the place stays the other's.
  read_keep_place(phone, added.id, AZA_STR("q"), 0.26, AZA_NONE, false);
  CHECK(SAYS(phone, added.id, "|0.25 1|q|-"));
  // Without a network each goes on; then the one further on stands, and every mark is kept.
  fake_fault(a, FAKE_AWAY), fake_fault(b, FAKE_AWAY);
  read_keep_place(phone, added.id, AZA_STR("r"), 0.75, AZA_NONE, false);
  read_keep_place(mac, added.id, AZA_STR("s"), 0.3, AZA_NONE, false);
  read_highlight(phone, added.id, AZA_STR("x"), AZA_STR("of the phone"), 0.7, READ_YELLOW);
  read_highlight(mac, added.id, AZA_STR("y"), AZA_STR("of the mac"), 0.2, READ_PINK);
  read_library_flush(phone, 64), read_library_flush(mac, 64);
  fake_fault(a, FAKE_FINE), fake_fault(b, FAKE_FINE);
  read_library_woke(phone), read_library_woke(mac);
  UNTIL(SAYS(mac, added.id, "|0.75 1|r|") && SAYS(mac, added.id, "of the phone") && SAYS(phone, added.id, "of the mac") && SAYS(phone, added.id, "|0.75 1|r|"));
  // Gone on one is gone on both, the file too.
  read_remove(mac, added.id);
  UNTIL(count_of(phone) == 0);
  char path[1024];
  library_file(phone, added.id, path);
  UNTIL(!aza_exists(path));
  CHECK(heard_a.changed > 0);
  const ReadShelves *s = read_library(phone);
  CHECK(s->sync != READ_OFFLINE && !s->problem[0]);
  aza_snap_drop(s);
  read_library_close(phone), read_library_close(mac);
  free(a), free(b);
  fake_node_free(node);
}

static void files_come_in_order_or_are_waited_for(void) {
  FakeNode *node = fake_node_new((uint64_t)aza_now_ms(), 1 << 20);
  FakeClient *a = fake_client_new(node, 1), *b = fake_client_new(node, 2);
  ReadLibrary *phone = test_library("gives", NULL, NULL, NULL), *mac = test_library("takes", NULL, NULL, NULL);
  int nobody = 5;                                               // whose file no device has
  CHECK(aza_sync_write(phone->sync, put_book, &nobody, NULL));
  TestDone added[3];
  for (int i = 0; i < 3; i++) {
    const char *text[] = {"Words of a book."};
    char title[16];
    snprintf(title, sizeof title, "Book %c", 'a' + i);
    test_book(test_path("%d.epub", i), (TestBook){title, "Mira Fenwick", "en", text, 1, i == 1});
    added[i] = test_add(phone, test_path("%d.epub", i));
  }
  library_follow(phone, "ab", fake_log(a));
  UNTIL(fake_files(node) == 4);
  // To be spared: only covers, and what somebody asks for.
  fetching_network(mac->fetching, false, true);
  library_follow(mac, "ab", fake_log(b));
#define HERE(l, book, what) ({ const ReadShelves *s_ = read_library(l); const ReadBook *b_ = read_book(s_, book); bool is_ = b_ && b_->what; aza_snap_drop(s_); is_; })
  UNTIL(HERE(mac, added[1].id, cover_here));
  char path[1024];
  CHECK(!HERE(mac, added[0].id, here) && !HERE(mac, added[1].id, here));
  CHECK(!read_library_file(mac, added[2].id, path));
  UNTIL(HERE(mac, added[2].id, here));
  CHECK(!HERE(mac, added[0].id, here) && !HERE(mac, added[1].id, here));
  fetching_network(mac->fetching, false, false);
  UNTIL(HERE(mac, added[0].id, here) && HERE(mac, added[1].id, here));
#define WAITING(l) ({ const ReadShelves *s_ = read_library(l); int32_t n_ = s_->waiting; aza_snap_drop(s_); n_; })
  UNTIL(WAITING(mac) == 1);
  read_library_close(phone), read_library_close(mac);
  free(a), free(b);
  fake_node_free(node);
}

// A page turned sends nothing by itself, nor does opening what's there: it goes with the next thing that's done, or as Read is left.
static void a_place_waits_for_company(void) {
  FakeNode *node = fake_node_new((uint64_t)aza_now_ms(), 1 << 20);
  FakeClient *a = fake_client_new(node, 1);
  ReadLibrary *l = test_library("quiet", NULL, NULL, NULL);
  int one = 1;
  CHECK(aza_sync_write(l->sync, put_book, &one, NULL));
  UNTIL(count_of(l) == 1);
#define IS_SYNCED(l) ({ const ReadShelves *s_ = read_library(l); bool is_ = s_->sync == READ_SYNCED; aza_snap_drop(s_); is_; })
  library_follow(l, "ab", fake_log(a));
  UNTIL(IS_SYNCED(l));
  CHECK(read_library_flush(l, 60000));
  uint64_t sent = fake_traffic(a).sent;
  for (int i = 0; i < 4; i++) read_keep_place(l, hash_of(1), aza_str(hash_of(i)), 0.1 * i, AZA_NONE, false), aza_sleep(NULL, 256);
  CHECK_INT(fake_traffic(a).sent, sent);
  CHECK(read_library_flush(l, 60000));
  CHECK(fake_traffic(a).sent > sent);
  read_library_close(l);
  sent = fake_traffic(a).sent;
  l = test_library("quiet", NULL, NULL, NULL);
  library_follow(l, "ab", fake_log(a));
  CHECK(read_library_flush(l, 60000));
  CHECK_INT(fake_traffic(a).sent, sent);
  read_library_close(l);
  free(a);
  fake_node_free(node);
}

static bool put_on_the_shelf(AzaTx *tx, void *context) {
  AzaBuf id = {0};
  aza_add_format(&id, "shelf/%s", (const char *)context);
  const AzaSet fields[] = {{"shelf", aza_value_str(AZA_STR("shelf"))}, {"book", aza_value_str(aza_str(context))}};
  aza_insert(tx, "shelved", aza_all(&id), fields, 2);
  aza_free(&id);
  return aza_db_good(aza_tx_db(tx));
}
static bool put_shelf(AzaTx *tx, void *context) {
  (void)context;
  const AzaSet fields[] = {{"name", aza_value_str(AZA_STR("Comes last"))}, {"made", aza_value_int(5)}};
  aza_insert(tx, "shelves", AZA_STR("shelf"), fields, 2);
  return aza_db_good(aza_tx_db(tx));
}
static void a_shelf_may_come_after_its_books(void) {
  ReadLibrary *l = test_library("order", NULL, NULL, NULL);
  int one = 1;
  char *id = aza_text(aza_str(hash_of(1)));
  CHECK(aza_sync_write(l->sync, put_on_the_shelf, id, NULL));
  CHECK(aza_sync_write(l->sync, put_book, &one, NULL));
  UNTIL(count_of(l) == 1);
  CHECK(aza_sync_write(l->sync, put_shelf, NULL, NULL));
  UNTIL(SAYS(l, id, "on Comes last"));
  read_library_close(l);
  free(id);
}

// ---- anything at all

static uint64_t dice = 88172645463325252;
static uint32_t roll(uint32_t end) { dice ^= dice << 13, dice ^= dice >> 7, dice ^= dice << 17; return (uint32_t)(dice >> 16) % end; }

static void do_anything(ReadLibrary *l) {
  const ReadShelves *s = read_library(l);
  const ReadBook *b = s->count ? &s->books[roll((uint32_t)s->count)] : NULL;
  const char *shelf = s->shelf_count ? s->shelves[roll((uint32_t)s->shelf_count)].id : NULL;
  char text[32], id[37];
  snprintf(text, sizeof text, "%u", roll(1000));
  switch (b ? roll(12) : 0) {
    case 0: read_add_shelf(l, text, b && roll(2) ? b->id : NULL, id); break;
    case 1: read_rename_shelf(l, shelf, text); break;
    case 2: if (!roll(4)) read_remove_shelf(l, shelf); break;
    case 3: read_put_on_shelf(l, b->id, shelf, roll(2)); break;
    case 4: read_set_title(l, b->id, text); break;
    case 5: read_set_finished(l, b->id, roll(2)); break;
    case 6: case 7: case 8: read_keep_place(l, b->id, aza_str(text), roll(64) / 64.0, roll(2) ? aza_str(text) : AZA_NONE, !roll(8)); break;
    case 9: read_highlight(l, b->id, aza_str(text), aza_str(text), roll(8) / 8.0, (ReadTint)roll(5)); break;
    case 10: if (b->highlight_count) read_recolor(l, b->highlights[roll((uint32_t)b->highlight_count)].id, (ReadTint)roll(5)); else read_bookmark(l, b->id, aza_str(text), aza_str(text), 0.5); break;
    default: if (b->bookmark_count) read_unmark(l, b->bookmarks[0].id); else if (!roll(16)) read_remove(l, b->id); break;
  }
  aza_snap_drop(s);
}

static void two_devices_end_alike_whatever_they_do(void) {
  FakeNode *node = fake_node_new((uint64_t)aza_now_ms(), 1 << 20);
  FakeClient *clients[2] = {fake_client_new(node, 1), fake_client_new(node, 2)};
  ReadLibrary *l[2] = {test_library("any0", NULL, NULL, NULL), test_library("any1", NULL, NULL, NULL)};
  for (int n = 1; n <= 16; n++) CHECK(aza_sync_write(l[n % 2]->sync, put_book, &n, NULL));
  for (int i = 0; i < 2; i++) library_follow(l[i], "ab", fake_log(clients[i]));
  UNTIL(count_of(l[0]) == 16 && count_of(l[1]) == 16);
  for (int n = 0; n < 1024; n++) {
    do_anything(l[roll(2)]);
    if (!roll(64)) read_library_flush(l[roll(2)], 256);
  }
  AzaBuf one = {0}, two = {0};
  uint64_t until = aza_ticks_ms() + 60000;
  do {
    for (int i = 0; i < 4; i++) CHECK(read_library_flush(l[i % 2], 60000));
    test_describe(l[0], &one), test_describe(l[1], &two);
  } while (!aza_same(aza_all(&one), aza_all(&two)) && aza_ticks_ms() < until);
  CHECK_STR(aza_all(&one), two.at);
  read_library_close(l[0]), read_library_close(l[1]);
  // What memory showed is what the store has.
  l[0] = test_library("any0", NULL, NULL, NULL);
  test_describe(l[0], &one);
  CHECK_STR(aza_all(&one), two.at);
  read_library_close(l[0]);
  aza_free(&one), aza_free(&two);
  free(clients[0]), free(clients[1]);
  fake_node_free(node);
}

// ---- killed, and no room

static void a_kill_loses_nothing(void) {
  char *folder = aza_text(aza_str(test_folder)), number[16];
  extern char **environ;
  for (int round = 0; round < 4; round++) {
    int says[2];
    CHECK(pipe(says) == 0);
    pid_t child;
    char *args[] = {(char *)getprogname(), "kill", folder, number, NULL};
    snprintf(number, sizeof number, "%d", round);
    posix_spawn_file_actions_t files;
    posix_spawn_file_actions_init(&files);
    posix_spawn_file_actions_adddup2(&files, says[1], 1);
    char self[1024];
    uint32_t size = sizeof self;
    extern int _NSGetExecutablePath(char *, uint32_t *);
    _NSGetExecutablePath(self, &size);
    CHECK(posix_spawn(&child, self, &files, NULL, args, environ) == 0);
    posix_spawn_file_actions_destroy(&files);
    close(says[1]);
    // It says every title once that's written. After some of them it's killed, wherever it is.
    int last = 0, n;
    while (last < 8 + round * 7 && read(says[0], &n, sizeof n) == sizeof n) last = n;
    kill(child, SIGKILL);
    while (read(says[0], &n, sizeof n) == sizeof n) last = n;
    close(says[0]);
    waitpid(child, NULL, 0);
    CHECK(last >= 8);
    ReadLibrary *l = test_library("kill", NULL, NULL, NULL);
    const ReadShelves *s = read_library(l);
    const ReadBook *b = read_book(s, hash_of(7));
    CHECK(b && atoi(b->title) >= last && b->highlight_count >= last);
    CHECK_STR(aza_str(s->problem), "");
    aza_snap_drop(s);
    read_library_close(l);
    aza_remove_tree(test_path("kill"));
  }
  free(folder);
}

static int be_killed(void) {
  ReadLibrary *l = test_library("kill", NULL, NULL, NULL);
  int seven = 7;
  aza_sync_write(l->sync, put_book, &seven, NULL);
  while (!count_of(l)) aza_sleep(NULL, 1);
  for (int n = 1;; n++) {
    char title[16];
    snprintf(title, sizeof title, "%d", n);
    read_set_title(l, hash_of(7), title);
    read_highlight(l, hash_of(7), aza_str(title), aza_str(title), 0.5, READ_BLUE);
    if (!read_library_flush(l, 60000) || write(1, &n, sizeof n) != sizeof n) return 1;
  }
}

static void a_full_disk_is_said_and_loses_nothing(void) {
  ReadLibrary *l = test_library("full", NULL, NULL, NULL);
  int one = 1;
  CHECK(aza_sync_write(l->sync, put_book, &one, NULL));
  UNTIL(count_of(l) == 1);
  struct rlimit had, none;
  getrlimit(RLIMIT_FSIZE, &had);
  none = had;
  none.rlim_cur = 1;                                            // no file may grow: every write fails
  signal(SIGXFSZ, SIG_IGN);
  setrlimit(RLIMIT_FSIZE, &none);
  read_set_title(l, hash_of(1), "Written later");
#define PROBLEM(l) ({ const ReadShelves *s_ = read_library(l); bool is_ = aza_starts(aza_str(s_->problem), AZA_STR("A change couldn't be saved: ")); aza_snap_drop(s_); is_; })
  UNTIL(PROBLEM(l));
  CHECK(SAYS(l, hash_of(1), "Written later") && !read_library_flush(l, 16));
  read_set_author(l, hash_of(1), "And this");
  setrlimit(RLIMIT_FSIZE, &had);
  read_library_woke(l);
  UNTIL(!PROBLEM(l));
  CHECK(read_library_flush(l, 60000));
  read_library_close(l);
  l = test_library("full", NULL, NULL, NULL);
  CHECK(SAYS(l, hash_of(1), "|Written later|And this|"));
  read_library_close(l);
}

// The library's thread stands still in `changed` for as long as `stands` is up, so that what's done meanwhile is written in one go.
static _Atomic bool stands, is_standing;
static void stand_still(void *context) {
  (void)context;
  while (stands) is_standing = true, aza_sleep(NULL, 1);
}
static void what_can_t_be_written_takes_nothing_else_with_it(void) {
  ReadLibrary *l = test_library("mixed", stand_still, NULL, NULL);
  int one = 1;
  CHECK(aza_sync_write(l->sync, put_book, &one, NULL));
  UNTIL(count_of(l) == 1);
  AzaBuf long_ = {0};
  memset(aza_add_space(&long_, (1 << 20) + 1), 'x', (1 << 20) + 1);   // more than the account takes of one thing
  stands = true;
  read_set_author(l, hash_of(1), "Somebody");
  UNTIL(is_standing);
  read_highlight(l, hash_of(1), AZA_STR("a"), aza_all(&long_), 0.25, READ_BLUE);
  read_highlight(l, hash_of(1), AZA_STR("b"), AZA_STR("a few words"), 0.5, READ_BLUE);
  struct rlimit had, none;
  getrlimit(RLIMIT_FSIZE, &had);
  none = had;
  none.rlim_cur = 1;
  signal(SIGXFSZ, SIG_IGN);
  setrlimit(RLIMIT_FSIZE, &none);
  stands = false;
  UNTIL(PROBLEM(l));
  aza_sleep(NULL, 64);
  CHECK(SAYS(l, hash_of(1), "a few words"));
  setrlimit(RLIMIT_FSIZE, &had);
  read_library_woke(l);
  CHECK(read_library_flush(l, 60000));
  UNTIL(!SAYS(l, hash_of(1), "xxx") && SAYS(l, hash_of(1), "a few words"));
  read_library_close(l);
  l = test_library("mixed", NULL, NULL, NULL);
  CHECK(SAYS(l, hash_of(1), "|Somebody|") && SAYS(l, hash_of(1), "a few words") && !SAYS(l, hash_of(1), "xxx"));
  read_library_close(l);
  aza_free(&long_);
}

static void a_folder_that_can_t_be_written_is_said(void) {
  aza_make_folders(test_path("shut"), NULL);
  chmod(test_path("shut"), 0500);
  ReadLibrary *l = test_library("shut", NULL, NULL, NULL);
  const ReadShelves *s = read_library(l);
  CHECK(s->count == 0 && aza_starts(aza_str(s->problem), AZA_STR("Your library can't be opened: ")));
  aza_snap_drop(s);
  char id[37];
  read_add_shelf(l, "Kept meanwhile", NULL, id);
  chmod(test_path("shut"), 0700);
  read_library_woke(l);
  CHECK(read_library_flush(l, 60000));
  read_library_close(l);
  AzaBuf out = {0};
  l = test_library("shut", NULL, NULL, NULL);
  test_describe(l, &out);
  CHECK(strstr(out.at, "Kept meanwhile"));
  aza_free(&out);
  read_library_close(l);
}

static void it_rests_and_wakes(void) {
  ReadLibrary *l = test_library("rest", NULL, NULL, NULL);
  char id[37];
  read_add_shelf(l, "Before", NULL, id);
  read_library_rests(l);
  CHECK(read_library_flush(l, 60000));
  read_library_woke(l);
  read_add_shelf(l, "After", NULL, id);
  CHECK(read_library_flush(l, 60000));
  read_library_close(l);
}

int main(int count, char **words) {
  if (count > 2 && !strcmp(words[1], "kill")) {
    strlcpy(test_folder, words[2], sizeof test_folder);
    return be_killed();
  }
  if (!test_begin()) return 1;
  RUN(the_store_of_the_rust_is_his_library);
  RUN(what_is_done_is_there_at_once_and_stays);
  RUN(a_book_is_added_once_and_comes_back_with_its_marks);
  RUN(another_device_reads_on);
  RUN(files_come_in_order_or_are_waited_for);
  RUN(a_place_waits_for_company);
  RUN(a_shelf_may_come_after_its_books);
  RUN(two_devices_end_alike_whatever_they_do);
  RUN(a_kill_loses_nothing);
  RUN(a_full_disk_is_said_and_loses_nothing);
  RUN(what_can_t_be_written_takes_nothing_else_with_it);
  RUN(a_folder_that_can_t_be_written_is_said);
  RUN(it_rests_and_wakes);
  aza_remove_tree(test_folder);
  return DONE();
}
