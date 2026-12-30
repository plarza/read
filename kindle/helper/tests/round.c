// A phone and a Kindle on one account, on a pretend node: every row of what the Kindle does (K2 to K9), what is written on its flash, and what a run cut short leaves.
#include <fcntl.h>
#include <sys/stat.h>

#include "../round.h"
#include "base/snap.h"
#include "tests/fake_log.h"
#include "tests/test.h"

#define WHO "ab"

// ---- invented books

typedef struct { const char *name, *text; } Part;

static uint32_t crc_of(const char *text) {
  uint32_t crc = UINT32_MAX;
  for (; *text; text++) {
    crc ^= (uint8_t)*text;
    for (int k = 0; k < 8; k++) crc = crc >> 1 ^ (crc & 1 ? 0xedb88320 : 0);
  }
  return ~crc;
}

static AzaBuf zip_of(const Part *parts, size_t count) {   // nothing in it is packed
  AzaBuf out = {0}, directory = {0};
  for (size_t i = 0; i < count; i++) {
    uint8_t head[30] = {'P', 'K', 3, 4, 20}, entry[46] = {'P', 'K', 1, 2, 20, 0, 20};
    uint32_t length = (uint32_t)strlen(parts[i].text), crc = crc_of(parts[i].text), at = (uint32_t)out.length;
    uint16_t name = (uint16_t)strlen(parts[i].name);
    memcpy(head + 14, (uint32_t[]){crc, length, length}, 12);
    memcpy(head + 26, &name, 2);
    memcpy(entry + 16, (uint32_t[]){crc, length, length}, 12);
    memcpy(entry + 28, &name, 2);
    memcpy(entry + 42, &at, 4);
    aza_add(&out, aza_bytes(head, sizeof head));
    aza_add_text(&out, parts[i].name);
    aza_add_text(&out, parts[i].text);
    aza_add(&directory, aza_bytes(entry, sizeof entry));
    aza_add_text(&directory, parts[i].name);
  }
  uint8_t end[22] = {'P', 'K', 5, 6};
  uint32_t size = (uint32_t)directory.length, at = (uint32_t)out.length;
  memcpy(end + 8, (uint16_t[]){(uint16_t)count, (uint16_t)count}, 4);
  memcpy(end + 12, (uint32_t[]){size, at}, 8);
  aza_add(&out, aza_all(&directory));
  aza_add(&out, aza_bytes(end, sizeof end));
  aza_free(&directory);
  return out;
}

static AzaBuf epub_of(const char *first) {
  char one[512];
  snprintf(one, sizeof one, "<html><head><title>x</title></head><body><p>%s</p></body></html>", first);
  const Part parts[] = {
      {"mimetype", "application/epub+zip"},
      {"META-INF/container.xml", "<container><rootfiles><rootfile full-path=\"b.opf\"/></rootfiles></container>"},
      {"b.opf", "<package><metadata><title>x</title></metadata><manifest><item id=\"a\" href=\"a.xhtml\"/><item id=\"b\" href=\"b.xhtml\"/></manifest><spine><itemref idref=\"a\"/><itemref "
                "idref=\"b\"/></spine></package>"},
      {"a.xhtml", one},
      {"b.xhtml", "<html><head><title>x</title></head><body><h2>Two</h2><p>The crossing took eleven minutes.</p><p>Then it was morning.</p></body></html>"},
  };
  return zip_of(parts, sizeof parts / sizeof *parts);
}

// ---- a phone

typedef struct {
  AzaSync *sync;
  FakeClient *client;
  char device[17];
} Phone;

static char root[64];
static FakeNode *node;
static FakeClient *kindle;
static Dirs dirs;
static Phone phone;

static const char *in_root(const char *name) {
  static char paths[8][256];
  static int at;
  char *path = paths[at++ % 8];
  snprintf(path, 256, "%s/%s", root, name);
  return path;
}

static void sync_phone(void) {
  AzaError error = {0};
  aza_sync_follow(phone.sync, WHO, fake_log(phone.client), NULL, NULL);
  for (int again = 0; again < 2; again++) if (!aza_sync_flush(phone.sync, NULL, &error)) CHECK_STR(aza_str(error.message), "");
  AzaOutgoing left = {.files = 1};
  for (int i = 0; i < 512 && left.files && aza_sync_outgoing(phone.sync, &left, &error); i++) aza_sleep(NULL, 8);
  CHECK_INT(left.files, 0);
  CHECK(aza_sync_flush(phone.sync, NULL, &error));
  aza_sync_stop(phone.sync);
}

static void start(void) {
  strcpy(root, "/tmp/readsync-XXXXXX");
  CHECK(mkdtemp(root) != NULL);
  node = fake_node_new((uint64_t)aza_now_ms(), 1 << 23);
  kindle = fake_client_new(node, 2);
  dirs = (Dirs){strdup(in_root("state")), strdup(in_root("keys")), strdup(in_root("books"))};
  phone = (Phone){.sync = read_data_open(in_root("phone"), AZA_FETCH_ALWAYS), .client = fake_client_new(node, 1)};
  AzaError error = {0};
  CHECK(aza_sync_ready(phone.sync, &error) && read_data_device(phone.sync, phone.device, &error));
}

static void stop(void) {
  aza_sync_close(phone.sync);
  aza_remove_tree(root);
  free(phone.client);
  free(kindle);
  free((char *)dirs.state);
  free((char *)dirs.keys);
  free((char *)dirs.books);
  fake_node_free(node);
}

typedef struct {
  enum { INSERT, SET, DELETE } what;
  const char *collection, *id;
  AzaSet fields[8];
  size_t count;
} Write;

static bool run_write(AzaTx *tx, void *context) {
  const Write *w = context;
  if (w->what == INSERT) aza_insert(tx, w->collection, aza_str(w->id), w->fields, w->count);
  else if (w->what == SET) aza_set(tx, w->collection, aza_str(w->id), w->fields[0].field, w->fields[0].value);
  else aza_delete(tx, w->collection, aza_str(w->id));
  return true;
}

static void on_phone(Write w) {
  AzaError error = {0};
  while (w.count < 8 && w.fields[w.count].field) w.count++;
  if (!aza_sync_write(phone.sync, run_write, &w, &error)) CHECK_STR(aza_str(error.message), "");
}
#define T(field, text) {field, aza_value_str(aza_str(text))}
#define N(field, n) {field, aza_value_int(n)}

static void add_book(char id[65], AzaBuf bytes, const char *title, const char *format) {
  AzaError error = {0};
  CHECK(aza_sync_add_bytes(phone.sync, aza_all(&bytes), id, &error));
  on_phone((Write){INSERT, "books", id, {T("title", title), T("format", format), T("author", "Ada Okonkwo"), T("file", id), N("size", (int64_t)bytes.length), N("added", 5)}});
  aza_free(&bytes);
}

static void read_on(const char *book, const char *anchor, double progress, int64_t knew) {
  AzaBuf json = {0}, id = {0};
  int64_t now = aza_now_ms();
  read_place_json(&(ReadPlace){.anchor = aza_str(anchor), .at = now > knew ? now : knew + 1, .knew = knew, .progress = progress}, &json);
  aza_add_format(&id, "%s/%s", book, phone.device);
  on_phone((Write){INSERT, "places", id.at, {T("place", json.at)}});
  aza_free(&json);
  aza_free(&id);
}

typedef struct { const char *sql; AzaBuf out; } Look;
static bool read_look(AzaDb *db, void *context) {
  Look *look = context;
  AzaQuery *q = aza_query(db, look->sql, "");
  while (aza_next(q)) {
    if (look->out.length) aza_add_byte(&look->out, '\n');
    aza_add(&look->out, aza_col_str(q, 0));
  }
  return aza_db_good(db);
}

static void check_phone(const char *sql, const char *should) {
  Look look = {.sql = sql};
  AzaError error = {0};
  CHECK(aza_read(aza_sync_store(phone.sync), NULL, read_look, &look, &error));
  if (!aza_same(aza_all(&look.out), aza_str(should))) CHECK_STR(aza_all(&look.out), should);
  aza_checks++;
  aza_free(&look.out);
}

// ---- the Kindle

static Outcome sync_kindle(bool goes) {
  Outcome out;
  AzaError error = {0};
  bool went = sync_round(&dirs, WHO, fake_log(kindle), &out, &error);
  CHECK(went == goes);
  if (goes && !went) fprintf(stderr, "  %s\n", error.message);
  return out;
}

static AzaArena told;                    // of library.json, until the next is asked for
static const AzaJson *library(const char *book) {
  AzaBuf file = {0};
  aza_arena_free(&told);
  CHECK(aza_read_file(&file, in_root("state/library.json"), NULL));
  const AzaJson *all = aza_json_read(&told, aza_all(&file), NULL);
  CHECK(all != NULL);
  aza_free(&file);
  return book ? aza_json_get(aza_json_get(all, "books"), book) : all;
}

static void check_json(const AzaJson *value, const char *path, const char *should) {
  AzaBuf buf = {0};
  AzaJsonOut out = {.buf = &buf};
  aza_json_put(&out, aza_json_path(value, path));
  if (!aza_same(aza_all(&buf), aza_str(should))) fprintf(stderr, "  at %s:\n", path);
  CHECK_STR(aza_all(&buf), should);
  aza_free(&buf);
}

__attribute__((format(printf, 1, 2))) static void plugin_writes(const char *format, ...) {
  AzaBuf buf = {0};
  va_list args;
  va_start(args, format);
  aza_add_vformat(&buf, format, args);
  va_end(args);
  CHECK(aza_json_read(&told, aza_all(&buf), NULL) != NULL);
  CHECK(aza_write_file(in_root("state/outbox.json"), aza_all(&buf), NULL));
  aza_free(&buf);
}

static bool has_file(const char *name, AzaBuf bytes) {
  AzaBuf file = {0};
  bool same = aza_read_file(&file, in_root(name), NULL) && aza_same(aza_all(&file), aza_all(&bytes));
  aza_free(&file);
  aza_free(&bytes);
  return same;
}

static size_t count_in(const char *folder) {
  AzaBuf command = {0};
  size_t count = 0;
  char line[1024];
  aza_add_format(&command, "ls -A '%s'", in_root(folder));
  FILE *all = popen(command.at, "r");
  while (all && fgets(line, sizeof line, all)) count++;
  if (all) pclose(all);
  aza_free(&command);
  return count;
}

static struct stat stat_of(const char *name) {
  struct stat is = {0};
  CHECK(stat(in_root(name), &is) == 0);
  return is;
}

// ---- the tests

static void a_phone_and_a_kindle(void) {
  start();
  char id[65];
  add_book(id, epub_of("First words."), "Lantern: Road", "epub");
  read_on(id, "epubcfi(/6/4!/4/4/1:4)", 0.4, 0);
  on_phone((Write){INSERT, "marks", "m1", {T("book", id), T("kind", "highlight"), T("anchor", "epubcfi(/6/4!/4/4/1,:4,:12)"), T("tint", "pink"), T("text", "crossing"), {"progress", aza_value_real(0.5)}, N("made", 7)}});
  on_phone((Write){INSERT, "marks", "b1", {T("book", id), T("kind", "bookmark"), T("anchor", "epubcfi(/6/2!/4/2/1:6)"), T("text", "words")}});
  sync_phone();

  // The Kindle gets the book, opens where the phone left it, with the highlight in KOReader's red.
  Outcome out = sync_kindle(true);
  CHECK_INT(out.downloaded, 1);
  CHECK(has_file("books/Lantern_ Road.epub", epub_of("First words.")));
  CHECK_INT(count_in("state/library/files"), 0);   // it lies there once
  const AzaJson *b = library(id);
  check_json(b, "place.xp", "\"/body/DocFragment[2]/body/p[1]/text().4\"");
  check_json(b, "place.progress", "0.4");
  check_json(b, "highlights.0.pos0", "\"/body/DocFragment[2]/body/p[1]/text().4\"");
  check_json(b, "highlights.0.pos1", "\"/body/DocFragment[2]/body/p[1]/text().12\"");
  check_json(b, "highlights.0.color", "\"red\"");
  check_json(b, "highlights.0.made", "7");
  check_json(b, "bookmarks.0.xp", "\"/body/DocFragment[1]/body/p/text().6\"");
  check_json(b, "bookmarks.0.text", "\"words\"");
  check_json(b, "finished.value", "false");
  check_json(b, "title", "\"Lantern: Road\"");

  // Read on, marked, shelved and finished on the Kindle, without a network; then the network is back.
  int64_t now = aza_now_ms();
  plugin_writes("{\"books\": {\"%s\": {\"place\": {\"xp\": \"/body/DocFragment[2]/body/p[2]/text().5\", \"progress\": 0.8, \"time\": %lld}, \"finished\": {\"value\": true, \"time\": %lld},"
                "\"highlights\": [{\"id\": \"k1\", \"pos0\": \"/body/DocFragment[2]/body/p[2]/text().12\", \"pos1\": \"/body/DocFragment[2]/body/p[2]/text().19\", \"text\": \"morning\","
                "\"color\": \"blue\", \"progress\": 0.8, \"made\": 5, \"changed\": 6, \"removed\": false}, {\"id\": \"m1\", \"changed\": 7, \"removed\": true}],"
                "\"bookmarks\": [{\"id\": \"k2\", \"xp\": \"/body[1]/DocFragment[1]/body[1]/p[1]/text()[1].0\", \"text\": \"First\", \"made\": 5.0, \"changed\": 6}],"
                "\"shelves\": {\"By the sea\": {\"value\": true, \"time\": 9}}}, \"nobody's\": {\"finished\": {\"value\": true, \"time\": 9}}}}", id, (long long)now, (long long)now);
  fake_fault(kindle, FAKE_AWAY);
  CHECK(!sync_kindle(false).signed_out);
  CHECK(!aza_exists(in_root("state/outbox.json")) && !aza_exists(in_root("state/outbox.taking.json")));
  fake_fault(kindle, FAKE_FINE);
  sync_kindle(true);
  sync_phone();
  check_phone("SELECT id || ' ' || anchor || ' ' || ifnull(tint, '-') || ' ' || ifnull(made, '-') FROM marks ORDER BY id", "b1 epubcfi(/6/2!/4/2/1:6) - -\nk1 epubcfi(/6/4!/4/6/1,:12,:19) blue 5\nk2 epubcfi(/6/2!/4/2/1:0) - 5");
  check_phone("SELECT name || made FROM shelves JOIN shelved ON shelves.id = shelf", "By the sea9");
  check_phone("SELECT CAST(finished AS TEXT) FROM books", "1");
  check_phone("SELECT ifnull(json_extract(place, '$.anchor'), '') || (json_extract(place, '$.knew') > 0) FROM places ORDER BY json_extract(place, '$.at') DESC LIMIT 1", "epubcfi(/6/4!/4/6/1:5)1");
  // Its own place isn't offered back to it, and its mark isn't newer than it is.
  b = library(id);
  check_json(b, "place", "null");
  check_json(b, "highlights.0.id", "\"k1\"");
  check_json(b, "highlights.0.changed", "6");
  check_json(b, "highlights.1.removed", "true");
  check_json(b, "shelves.By the sea.value", "true");

  // The phone takes the Kindle's highlight off, and reads on; then the book goes out of the library.
  on_phone((Write){DELETE, "marks", "k1", {}});
  on_phone((Write){SET, "books", id, {N("finished", 0)}});
  read_on(id, "epubcfi(/6/2!/4/2/1:0)", 0.1, now + (1 << 20));
  sync_phone();
  sync_kindle(true);
  b = library(id);
  check_json(b, "highlights.0.id", "\"k1\"");
  check_json(b, "highlights.0.removed", "true");
  CHECK(aza_json_int(aza_json_path(b, "highlights.0.changed"), 0) > 6);
  check_json(b, "finished.value", "false");
  check_json(b, "place.xp", "\"/body/DocFragment[1]/body/p/text().0\"");
  CHECK(aza_make_folders(in_root("books/Lantern_ Road.sdr"), NULL) && aza_write_file(in_root("books/Lantern_ Road.sdr/metadata.epub.lua"), AZA_STR("return {}"), NULL));
  on_phone((Write){DELETE, "books", id, {}});
  sync_phone();
  CHECK_INT(sync_kindle(true).removed, 1);
  CHECK_INT(count_in("books"), 0);
  stop();
}

static void five_colours_both_ways(void) {
  start();
  char id[65];
  static const char *const tints[] = {"blue", "green", "pink", "purple", "yellow"}, *const colours[] = {"blue", "green", "red", "purple", "yellow"};
  add_book(id, epub_of("Colours."), "Colours", "epub");
  for (int i = 0; i < 5; i++) on_phone((Write){INSERT, "marks", tints[i], {T("book", id), T("kind", "highlight"), T("anchor", "epubcfi(/6/2!/4/2/1,:0,:4)"), T("tint", tints[i]), T("text", "Colo")}});
  sync_phone();
  sync_kindle(true);
  const AzaJson *b = library(id);
  AzaBuf list = {0};
  for (int i = 0; i < 5; i++) {
    char path[32], should[16];
    snprintf(path, sizeof path, "highlights.%d.color", i);
    snprintf(should, sizeof should, "\"%s\"", colours[i]);
    check_json(b, path, should);
    aza_add_format(&list, "%s{\"id\": \"k%d\", \"pos0\": \"/body/DocFragment[1]/body/p/text().0\", \"pos1\": \"/body/DocFragment[1]/body/p/text().7\", \"color\": \"%s\", \"changed\": 1, \"made\": 1}", i ? "," : "",
                   i, colours[i]);
  }
  plugin_writes("{\"books\": {\"%s\": {\"highlights\": [%s, {\"id\": \"o\", \"pos0\": \"/body/DocFragment[1]/body/p/text().0\", \"pos1\": \"/body/DocFragment[1]/body/p/text().7\", \"color\": \"orange\"}]}}}", id, list.at);
  sync_kindle(true);
  sync_phone();
  check_phone("SELECT group_concat(tint, ' ') FROM (SELECT tint FROM marks WHERE id GLOB 'k*' OR id = 'o' ORDER BY id)", "blue green pink purple yellow pink");
  aza_free(&list);
  stop();
}

static void a_pdf_goes_by_pages(void) {
  start();
  char id[65];
  AzaBuf pdf = {0};
  aza_add_text(&pdf, "%PDF-1.4 invented");
  add_book(id, pdf, "Plans", "pdf");
  read_on(id, "page:12", 0.3, 0);
  on_phone((Write){INSERT, "marks", "b", {T("book", id), T("kind", "bookmark"), T("anchor", "page:4:0.5")}});
  sync_phone();
  sync_kindle(true);
  const AzaJson *b = library(id);
  check_json(b, "place.page", "13");
  check_json(b, "bookmarks.0.page", "5");
  check_json(b, "format", "\"pdf\"");
  CHECK(aza_exists(in_root("books/Plans.pdf")));
  // KOReader writes his notes into the file: it stays as it is.
  FILE *file = fopen(in_root("books/Plans.pdf"), "a");
  fputs(" and a note", file);
  fclose(file);
  plugin_writes("{\"books\": {\"%s\": {\"place\": {\"page\": 20, \"progress\": 0.5, \"time\": %lld}, \"bookmarks\": [{\"id\": \"k\", \"page\": 3, \"text\": \"\", \"changed\": 5, \"made\": 5}]}}}", id, (long long)aza_now_ms());
  CHECK_INT(sync_kindle(true).downloaded, 0);
  sync_phone();
  check_phone("SELECT anchor FROM marks ORDER BY id", "page:4:0.5\npage:2");
  check_phone("SELECT count(*) || '' FROM places WHERE place LIKE '%\"page:19\"%'", "1");
  stop();
}

static void names_nobody_else_has(void) {
  start();
  char a[65], b[65], c[65], long_one[65], pdf_id[65];
  add_book(a, epub_of("One."), "The Sea", "epub");
  add_book(b, epub_of("Two."), "the sea", "epub");
  add_book(c, epub_of("Three."), " ..Up/Down?", "epub");
  AzaBuf title = {0}, pdf = {0};
  for (int i = 0; i < 96; i++) aza_add_text(&title, "海");
  add_book(long_one, epub_of("Four."), title.at, "epub");
  aza_add_text(&pdf, "%PDF-1.4");
  add_book(pdf_id, pdf, "The Sea", "pdf");
  sync_phone();
  // One he put there himself stays his; one of the library's that lies there already isn't fetched.
  CHECK(aza_make_folders(dirs.books, NULL) && aza_write_file(in_root("books/The Sea.epub"), AZA_STR("his own"), NULL));
  AzaBuf three = epub_of("Three.");
  CHECK(aza_write_file(in_root("books/Up_Down_.epub"), aza_all(&three), NULL));
  aza_free(&three);
  CHECK_INT(sync_kindle(true).downloaded, 4);
  CHECK_INT(count_in("books"), 6);
  AzaBuf his = {0};
  aza_add_text(&his, "his own");
  CHECK(has_file("books/The Sea.epub", his));
  check_json(library(c), "title", "\" ..Up/Down?\"");
  // The two of one title share a folder of KOReader's: only its own part goes with a book.
  AzaStr path = aza_json_str(aza_json_get(library(a), "path"));
  char sdr[1024], file[1100];
  snprintf(sdr, sizeof sdr, "%s/The Sea.sdr", dirs.books);
  CHECK(aza_ends(path, AZA_STR(").epub")));
  CHECK(aza_make_folders(sdr, NULL));
  snprintf(file, sizeof file, "%s/metadata.pdf.lua", sdr);
  CHECK(aza_write_file(file, AZA_STR("return {}"), NULL));
  on_phone((Write){DELETE, "books", a, {}});
  sync_phone();
  CHECK_INT(sync_kindle(true).removed, 1);
  CHECK(aza_exists(file) && aza_exists(in_root("books/The Sea.pdf")) && aza_exists(in_root("books/The Sea.epub")));
  on_phone((Write){DELETE, "books", pdf_id, {}});
  sync_phone();
  sync_kindle(true);
  CHECK(!aza_exists(file));
  aza_free(&title);
  stop();
}

// What a run leaves that is killed at its worst moment is as good as nothing having happened.
static void a_run_cut_short(void) {
  start();
  char id[65];
  add_book(id, epub_of("Cut."), "Cut", "epub");
  sync_phone();
  fake_fault(kindle, FAKE_AWAY);
  sync_kindle(false);
  check_json(library(NULL), "books", "{}");
  fake_fault(kindle, FAKE_FINE);
  CHECK_INT(sync_kindle(true).downloaded, 1);
  // Two outboxes: one was being taken as it was killed, and the plugin wrote another since.
  plugin_writes("{\"books\": {\"%s\": {\"shelves\": {\"Night\": {\"value\": true, \"time\": 9}}}}}", id);
  CHECK(rename(in_root("state/outbox.json"), in_root("state/outbox.taking.json")) == 0);
  plugin_writes("{\"books\": {\"%s\": {\"shelves\": {\"Night\": {\"value\": false, \"time\": 10}, \"Day\": {\"value\": true, \"time\": 10}, \"Never\": {\"value\": false, \"time\": 10}}}}}", id);
  sync_kindle(true);
  sync_phone();
  check_phone("SELECT name || ' ' || (SELECT count(*) FROM shelved WHERE shelf = shelves.id) FROM shelves ORDER BY name", "Day 1\nNight 0");
  // The power went as the book was written: it's fetched again, under its name.
  CHECK(truncate(in_root("books/Cut.epub"), 100) == 0);
  CHECK_INT(sync_kindle(true).downloaded, 1);
  CHECK(has_file("books/Cut.epub", epub_of("Cut.")));
  // He took it off himself: it's in the library still, and comes back.
  unlink(in_root("books/Cut.epub"));
  CHECK_INT(sync_kindle(true).downloaded, 1);
  // Nothing kept but the library: the book is known by what's in it.
  unlink(in_root("state/kindle.json"));
  CHECK_INT(sync_kindle(true).downloaded, 0);
  CHECK_INT(count_in("books"), 1);
  // Nonsense in the outbox costs nothing.
  CHECK(aza_write_file(in_root("state/outbox.json"), AZA_STR("{\"books\": {\"x\""), NULL));
  sync_kindle(true);
  CHECK(!aza_exists(in_root("state/outbox.json")));
  CHECK_INT(count_in("state/library/files"), 0);
  stop();
}

static void a_book_nobody_sent_yet(void) {
  start();
  char id[65];
  add_book(id, epub_of("Here."), "Here", "epub");
  char missing[65];
  memset(missing, 'c', 64);
  missing[64] = 0;
  on_phone((Write){INSERT, "books", missing, {T("title", "Not here"), T("format", "epub"), T("file", missing)}});
  sync_phone();
  Outcome out = sync_kindle(true);
  CHECK_INT(out.waiting, 1);
  CHECK_INT(out.downloaded, 1);
  stop();
}

// A flat battery sets it back by years: what it stamps is by the node's clock once that's known.
static void a_wrong_clock(void) {
  start();
  char id[65];
  const int64_t years = 1LL << 38;       // some eight and a half
  fake_set_now(node, (uint64_t)(aza_now_ms() + years));
  add_book(id, epub_of("Clock."), "Clock", "epub");
  sync_phone();
  sync_kindle(true);
  int64_t now = aza_now_ms();
  plugin_writes("{\"books\": {\"%s\": {\"place\": {\"xp\": \"/body/DocFragment[2]/body/p[1]/text().5\", \"progress\": 0.6, \"time\": %lld}, \"bookmarks\": [{\"id\": \"k\", \"xp\": \"/body/DocFragment[1]/body/p/text().0\","
                "\"made\": %lld, \"changed\": %lld}]}}}", id, (long long)now, (long long)now, (long long)now);
  sync_kindle(true);
  check_json(library(id), "bookmarks.0.changed", ({ static char text[32]; snprintf(text, sizeof text, "%lld", (long long)now); text; }));   // the plugin goes by its own
  sync_phone();
  AzaBuf sql = {0};
  aza_add_format(&sql, "SELECT (abs(made - %lld) < 60000) || (SELECT count(*) FROM places WHERE abs(json_extract(place, '$.at') - %lld) < 60000) FROM marks", (long long)(now + years), (long long)(now + years));
  check_phone(sql.at, "11");
  // Somebody sets the clock right: what was known of it is no good any more.
  AzaBuf kept = {0}, set = {0};
  CHECK(aza_read_file(&kept, in_root("state/kindle.json"), NULL));
  ptrdiff_t boot = aza_find(aza_all(&kept), AZA_STR("\"boot\":"));
  CHECK(boot > 0);
  aza_add(&set, aza_upto(aza_all(&kept), (size_t)boot));
  aza_add_text(&set, "\"boot\":1}");
  CHECK(aza_write_file(in_root("state/kindle.json"), aza_all(&set), NULL));
  plugin_writes("{\"books\": {\"%s\": {\"bookmarks\": [{\"id\": \"l\", \"xp\": \"/body/DocFragment[1]/body/p/text().0\", \"made\": %lld, \"changed\": %lld}]}}}", id, (long long)(now + years), (long long)now);
  sync_kindle(true);
  sync_phone();
  aza_clear(&sql);
  aza_add_format(&sql, "SELECT (abs(made - %lld) < 60000) || '' FROM marks WHERE id = 'l'", (long long)now);
  check_phone(sql.at, "1");
  aza_free(&kept);
  aza_free(&set);
  aza_free(&sql);
  stop();
}

static bool refuse(void *context, const AzaCursor *cursor, const AzaAppend *append, AzaArena *arena, AzaPage *page, AzaCancel *cancel, AzaError *error) {
  (void)context, (void)cursor, (void)append, (void)arena, (void)page, (void)cancel;
  error->status = 403;
  return aza_fail(error, AZA_REFUSED, "no such client");
}

static void signed_out_in_the_aza_app(void) {
  start();
  char id[65];
  add_book(id, epub_of("Out."), "Out", "epub");
  sync_phone();
  sync_kindle(true);
  plugin_writes("{\"books\": {\"%s\": {\"finished\": {\"value\": true, \"time\": 9}}}}", id);
  Outcome out;
  AzaError error = {0};
  AzaLog log = fake_log(kindle);
  log.sync = refuse;
  CHECK(!sync_round(&dirs, WHO, log, &out, &error) && out.signed_out && !out.anothers);
  // The same person signs in again: what was done meanwhile goes out.
  sync_kindle(true);
  sync_phone();
  check_phone("SELECT finished || '' FROM books", "1");
  // Somebody else does.
  CHECK(!sync_round(&dirs, "cd", fake_log(kindle), &out, &error) && out.anothers && !out.signed_out);
  stop();
}

// A round that brings nothing writes the time, and turns no place again.
static void little_is_written(void) {
  start();
  char id[65];
  add_book(id, epub_of("Little."), "Little", "epub");
  on_phone((Write){INSERT, "marks", "m", {T("book", id), T("kind", "highlight"), T("anchor", "epubcfi(/6/4!/4/4/1,:4,:12)"), T("tint", "pink"), T("text", "crossing")}});
  sync_phone();
  sync_kindle(true);
  sync_kindle(true);
  struct stat library_was = stat_of("state/library.json"), kept_was = stat_of("state/kindle.json");
  int64_t synced = aza_json_int(aza_json_get(library(NULL), "synced"), 0);
  // Without the book there's nothing to turn a place with.
  AzaBuf kept = {0}, bytes = {0};
  CHECK(aza_read_file(&bytes, in_root("books/Little.epub"), NULL));
  AzaBuf spoiled = {0};
  aza_add_space(&spoiled, bytes.length);
  CHECK(aza_write_file(in_root("books/Little.epub"), aza_all(&spoiled), NULL));
  aza_sleep(NULL, 4);
  sync_kindle(true);
  struct stat library_is = stat_of("state/library.json"), kept_is = stat_of("state/kindle.json");
  CHECK(library_was.st_ino == library_is.st_ino && library_was.st_size == library_is.st_size && kept_was.st_ino == kept_is.st_ino && kept_was.st_mtimespec.tv_nsec == kept_is.st_mtimespec.tv_nsec);
  CHECK(aza_json_int(aza_json_get(library(NULL), "synced"), 0) > synced);
  check_json(library(id), "highlights.0.pos1", "\"/body/DocFragment[2]/body/p[1]/text().12\"");
  aza_free(&kept);
  aza_free(&bytes);
  aza_free(&spoiled);
  stop();
}

// Written by the helper in Rust that was on the Kindle before this one, for an invented account: sealed sign-in, library and all. It's gone on with as it lies.
static void what_the_rust_left(void) {
  static const char *const id = "76a8b4da9e495c0e315c64fa9e89fb19a9f8745d20909b8a29f8a05e7674cb85";
  start();
  char command[256];
  snprintf(command, sizeof command, "cp -R tests/rust/state tests/rust/keys %s/", root);
  AzaBuf bytes = epub_of("Kept as it was."), identity = {0};
  AzaError error = {0};
  AzaLog log = {0};
  CHECK(system(command) == 0 && aza_make_folders(dirs.books, NULL) && aza_write_file(in_root("books/Whole.epub"), aza_all(&bytes), NULL));
  CHECK(account_is_in(&dirs) && account_open(&dirs, &identity, &log, &error) && identity.length == 64);
  if (log.free) log.free(log.context);
  plugin_writes("{\"books\": {\"%s\": {\"bookmarks\": [{\"id\": \"new\", \"xp\": \"/body/DocFragment[2]/body/h2/text().1\", \"made\": 8, \"changed\": 9}], \"shelves\": {\"Shelf 1\": {\"value\": false, \"time\": 9}}}}}", id);
  Outcome out;
  fake_fault(kindle, FAKE_AWAY);
  CHECK(!sync_round(&dirs, identity.at, fake_log(kindle), &out, &error) && !out.signed_out && !out.anothers);
  const AzaJson *b = library(id);
  // Nothing is said to have changed that hasn't, or KOReader would put every mark down anew.
  check_json(b, "highlights.0.id", "\"k2\"");
  check_json(b, "highlights.0.changed", "102");
  check_json(b, "highlights.2.changed", "104");
  check_json(b, "highlights.3.changed", "1798619399930");
  check_json(b, "highlights.3.text", "\"quote \\\" and\\nline\"");
  check_json(b, "highlights.3.pos1", "\"/body/DocFragment[1]/body/p/text().4\"");
  check_json(b, "highlights.4", "{\"changed\":1798619408807,\"id\":\"k1\",\"made\":1798619408807,\"progress\":0.0,\"removed\":true,\"text\":\"\"}");
  check_json(b, "finished", "{\"time\":4,\"value\":false}");
  check_json(b, "bookmarks.0.xp", "\"/body/DocFragment[2]/body/h2/text().1\"");
  check_json(b, "shelves", "{\"Shelf 0\":{\"value\":true},\"Shelf 1\":{\"value\":false},\"Shelf 2\":{\"value\":true}}");
  account_forget(&dirs);
  CHECK(!account_is_in(&dirs) && aza_exists(in_root("state/library/store.sqlite")));
  account_forget_library(&dirs);
  CHECK(!aza_exists(in_root("state/library")) && !aza_exists(in_root("state/kindle.json")) && aza_exists(in_root("books/Whole.epub")));
  aza_free(&bytes);
  aza_free(&identity);
  stop();
}

int main(void) {
  RUN(what_the_rust_left);
  RUN(a_phone_and_a_kindle);
  RUN(five_colours_both_ways);
  RUN(a_pdf_goes_by_pages);
  RUN(names_nobody_else_has);
  RUN(a_run_cut_short);
  RUN(a_book_nobody_sent_yet);
  RUN(a_wrong_clock);
  RUN(signed_out_in_the_aza_app);
  RUN(little_is_written);
  aza_arena_free(&told);
  return DONE();
}
