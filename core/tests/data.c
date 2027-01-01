// The collections as they lie in a store that Read 2.0 in Rust wrote (tests/vectors/library.sqlite), and which of a book's places stands: its rules, and its
// answers to some hundred questions. With READ_ORACLE naming that library's own program (.build/library/oracle), both take turns at one folder.
#include "library/data.h"

#include <copyfile.h>
#include <stdlib.h>
#include <unistd.h>

#include "tests/test.h"

static char folder[256];
static const char *in_folder(const char *name) {
  static char path[512];
  snprintf(path, sizeof path, "%s/%s", folder, name);
  return path;
}

static ReadPlace at(double progress, int64_t when, int64_t knew) { return (ReadPlace){.anchor = AZA_STR("page:1"), .at = when, .knew = knew, .progress = progress}; }

static void a_device_from_a_drawer_moves_nobody_back(void) {
  // The phone read to 60%. The tablet, still at 20% and without a network, turned a page later than that.
  ReadPlace all[] = {at(0.6, 1000, 500), at(0.21, 9000, 400)};
  CHECK_INT(read_place_shown(all, 2), 0);
  // Told of it, the phone reads on, and is ahead of both.
  all[0] = read_place_next(AZA_STR("page:61"), 0.61, AZA_NONE, 9500, all, 2);
  CHECK_INT(all[0].knew, 9000);
  CHECK_INT(read_place_shown(all, 2), 0);
}

static void going_back_on_purpose_stands(void) {
  ReadPlace all[] = {at(0.6, 1000, 0), {0}};
  all[1] = read_place_next(AZA_STR("page:0"), 0, AZA_NONE, 2000, all, 1);
  CHECK_INT(read_place_shown(all, 2), 1);
}

static void a_clock_that_is_slow_loses_nothing(void) {
  ReadPlace all[] = {at(0.4, 5000, 0), {0}};
  all[1] = read_place_next(AZA_STR("page:45"), 0.45, AZA_NONE, 100, all, 1);
  CHECK(all[1].at > all[0].at);
  CHECK_INT(read_place_shown(all, 2), 1);
}

static void odd_places(void) {
  CHECK_INT(read_place_shown(NULL, 0), -1);
  ReadPlace last = at(0.5, INT64_MAX, 3), next = read_place_next(AZA_STR("x"), 0.5, AZA_NONE, 7, &last, 1);
  CHECK_INT(next.at, INT64_MAX);
  static const struct { const char *json; bool good; } all[] = {
      {"{\"anchor\":\"\",\"at\":1,\"knew\":0,\"progress\":0}", true},
      {"{\"anchor\":\"a\",\"at\":1,\"chapter\":null,\"knew\":0,\"progress\":1e-3,\"more\":[1]}", true},
      {"{\"anchor\":\"a\",\"at\":1,\"progress\":0.5}", false},
      {"{\"anchor\":\"a\",\"at\":1.5,\"knew\":0,\"progress\":0.5}", false},
      {"{\"anchor\":null,\"at\":1,\"knew\":0,\"progress\":0.5}", false},
      {"{\"anchor\":\"a\",\"at\":1,\"knew\":0,\"progress\":\"0.5\"}", false},
      {"{\"anchor\":\"a\",\"at\":1,\"knew\":0,\"chapter\":4,\"progress\":0.5}", false},
      {"[1, 2]", false}, {"", false}, {"{\"anchor\":\"a\",\"at\":1", false},
  };
  for (size_t i = 0; i < sizeof all / sizeof *all; i++) {
    AzaArena arena = {0};
    ReadPlace place;
    if (read_place(&arena, aza_str(all[i].json), &place) != all[i].good) fprintf(stderr, "  %s\n", all[i].json), aza_failures++;
    aza_arena_free(&arena);
  }
}

static void places_are_the_rust_s_to_the_byte(void) {
  AzaBuf text = {0}, out = {0};
  CHECK(aza_read_file(&text, "tests/vectors/places.txt", NULL));
  AzaStr rest = aza_all(&text);
  int lines = 0;
  while (rest.length) {
    AzaStr line = aza_split(&rest, AZA_STR("\n")), fields[16];
    int count = 0;
    while (line.at && count < 16) fields[count++] = aza_split(&line, AZA_STR("\t"));
    if (count < 4) break;
    AzaArena arena = {0};
    ReadPlace all[16];
    int32_t places = count - 3;
    for (int32_t i = 0; i < places; i++) {
      CHECK(read_place(&arena, fields[i], &all[i]));
      aza_clear(&out);
      read_place_json(&all[i], &out);
      CHECK_STR(aza_all(&out), aza_put_text(&arena, fields[i]));
    }
    int64_t shown = 0, now = 0;
    CHECK(aza_int(fields[places], &shown) && aza_int(fields[places + 1], &now));
    CHECK_INT(read_place_shown(all, places), shown);
    ReadPlace next = read_place_next(all[0].anchor, all[0].progress, all[0].chapter, now, all, places);
    aza_clear(&out);
    read_place_json(&next, &out);
    CHECK_STR(aza_all(&out), aza_put_text(&arena, fields[places + 2]));
    aza_arena_free(&arena);
    lines++;
  }
  CHECK(lines >= 256);
  aza_free(&text);
  aza_free(&out);
}

static bool add_row(AzaDb *db, AzaBuf *out, const char *sql, int columns) {
  AzaQuery *query = aza_query(db, sql, "");
  while (aza_next(query)) {
    for (int k = 0; k < columns; k++) {
      AzaValue value = aza_col(query, k);
      if (k) aza_add_text(out, "|");
      if (value.kind == AZA_VALUE_NULL) aza_add_text(out, "-");
      else if (value.kind == AZA_VALUE_INT) aza_add_format(out, "%lld", value.integer);
      else if (value.kind == AZA_VALUE_REAL) aza_add_format(out, "%.17g", value.real);
      else aza_add(out, value.bytes);
    }
    aza_add_text(out, "\n");
  }
  return aza_db_good(db);
}

static bool all_of_it(AzaDb *db, void *context) {
  return add_row(db, context, "SELECT id, format, size, title, author, language, finished, added, cover, file FROM books ORDER BY id", 10) &&
         add_row(db, context, "SELECT id, place FROM places ORDER BY id", 2) && add_row(db, context, "SELECT id, book, kind, anchor, text, tint, progress, made FROM marks ORDER BY id", 8) &&
         add_row(db, context, "SELECT id, name, made FROM shelves ORDER BY id", 3) && add_row(db, context, "SELECT id, shelf, book FROM shelved ORDER BY id", 3) &&
         add_row(db, context, "SELECT key, value FROM own", 2) && add_row(db, context, "SELECT c, name, kind FROM _sync_fields ORDER BY n", 3) &&
         add_row(db, context, "SELECT type, name, sql FROM sqlite_schema ORDER BY name", 3) && add_row(db, context, "SELECT v FROM _sync WHERE k = 'writer'", 1);
}

static void see(AzaBuf *out) {
  AzaError error = {0};
  AzaSync *sync = read_data_open(folder, AZA_FETCH_ALWAYS);
  if (!aza_read(aza_sync_store(sync), NULL, all_of_it, out, &error)) fprintf(stderr, "  %s\n", error.message), aza_failures++;
  aza_sync_close(sync);
}

static bool change(AzaTx *tx, void *context) {
  const char *book = context;
  AzaBuf id = {0}, json = {0};
  aza_add_format(&id, "%s/00000000000000ff", book);
  read_place_json(&(ReadPlace){.anchor = AZA_STR("page:9"), .at = 1800000000000, .knew = 1790000000000, .progress = 1.0 / 3}, &json);
  aza_set_field(tx, "books", aza_str(book), "title", aza_value_str(AZA_STR("Changed in C")));
  aza_insert(tx, "places", aza_all(&id), &(AzaSet){"place", aza_value_str(aza_all(&json))}, 1);
  aza_delete(tx, "marks", AZA_STR("mark-4-0"));
  aza_free(&id);
  aza_free(&json);
  return true;
}

static int lines_of(AzaStr text) {
  int count = 0;
  while (aza_split(&text, AZA_STR("\n")).at) count++;
  return count;
}

static void a_store_of_the_rust_s_opens_as_it_lies(void) {
  CHECK(copyfile("tests/vectors/library.sqlite", in_folder("store.sqlite"), NULL, COPYFILE_DATA) == 0);
  AzaBuf before = {0}, after = {0};
  see(&before);
  CHECK(aza_find(aza_all(&before), AZA_STR("Lantern Road 3 — Ünïcødé 灯|Mira Fenwick|en-GB|0|1760000000003")) >= 0);
  CHECK(aza_find(aza_all(&before), AZA_STR("shelves|name|1\nshelves|made|4\n")) >= 0);
  char device[17], again[17];
  AzaError error = {0};
  AzaSync *sync = read_data_open(folder, AZA_FETCH_ALWAYS);
  CHECK(read_data_device(sync, device, &error) && read_data_device(sync, again, &error));
  AzaBuf own = {0};
  aza_add_format(&own, "device|%s\n", device);
  CHECK(strlen(device) == 16 && !strcmp(device, again) && aza_find(aza_all(&before), aza_all(&own)) >= 0);
  aza_sync_close(sync);
  // Opened again and left alone it is the same, whatever was asked of it.
  see(&after);
  CHECK(aza_same(aza_all(&before), aza_all(&after)));
  aza_free(&own);
  aza_free(&before);
  aza_free(&after);
}

static void a_new_one_is_made_alike(void) {
  AzaBuf rust = {0}, own = {0};
  see(&rust);
  char kept[256];
  snprintf(kept, sizeof kept, "%s", folder);
  snprintf(folder, sizeof folder, "%s/new", kept);
  see(&own);
  // The tables, their columns and how fields are numbered: from the first collection's on.
  AzaStr a = aza_all(&rust), b = aza_all(&own);
  a = aza_from(a, (size_t)aza_find(a, AZA_STR("books|format|1\n")));
  b = aza_from(b, (size_t)aza_find(b, AZA_STR("books|format|1\n")));
  AzaStr last = AZA_STR("\nindex|marks_book");
  CHECK(aza_find(a, last) > 0 && aza_same(aza_upto(a, (size_t)aza_find(a, last)), aza_upto(b, (size_t)aza_find(b, last))));
  char device[17] = "";
  AzaSync *sync = read_data_open(NULL, AZA_FETCH_ALWAYS);   // in memory
  CHECK(read_data_device(sync, device, NULL) && strlen(device) == 16);
  aza_sync_close(sync);
  snprintf(folder, sizeof folder, "%s", kept);
  aza_free(&rust);
  aza_free(&own);
}

static bool oracle(const char *words, AzaBuf *out) {
  char command[1024];
  snprintf(command, sizeof command, "'%s' %s", getenv("READ_ORACLE"), words);
  FILE *said = popen(command, "r");
  char part[4096];
  size_t got;
  while (said && (got = fread(part, 1, sizeof part, said))) if (out) aza_add(out, aza_bytes(part, got));
  return said && pclose(said) == 0;
}

static void both_take_turns(void) {
  if (!getenv("READ_ORACLE")) return;
  char words[600];
  aza_remove_tree(folder);
  snprintf(words, sizeof words, "write '%s' 64", folder);
  CHECK(oracle(words, NULL));
  AzaBuf first = {0}, said = {0}, last = {0};
  see(&first);
  const char *book = aza_text(aza_upto(aza_all(&first), 64));
  AzaSync *sync = read_data_open(folder, AZA_FETCH_ALWAYS);
  AzaError error = {0};
  CHECK(aza_sync_write(sync, change, (void *)book, &error));
  aza_sync_close(sync);
  snprintf(words, sizeof words, "dump '%s'", folder);
  CHECK(oracle(words, &said));
  CHECK(aza_find(aza_all(&said), AZA_STR("Changed in C")) > 0 && aza_find(aza_all(&said), AZA_STR("mark-4-0")) < 0);
  CHECK(aza_find(aza_all(&said), AZA_STR("{\"anchor\":\"page:9\",\"at\":1800000000000,\"knew\":1790000000000,\"progress\":0.3333333333333333}")) > 0);
  snprintf(words, sizeof words, "change '%s'", folder);
  CHECK(oracle(words, NULL));
  see(&last);
  CHECK(aza_find(aza_all(&last), AZA_STR("Changed in Rust")) > 0 && aza_find(aza_all(&last), AZA_STR("Changed in C")) > 0);
  CHECK(aza_find(aza_all(&last), AZA_STR("mark-3-0")) < 0 && lines_of(aza_all(&last)) >= lines_of(aza_all(&first)) - 3);
  aza_free(&first);
  aza_free(&said);
  aza_free(&last);
  free((void *)book);
}

int main(void) {
  snprintf(folder, sizeof folder, "%s/read-data-XXXXXX", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp");
  if (!mkdtemp(folder)) return 1;
  RUN(a_device_from_a_drawer_moves_nobody_back);
  RUN(going_back_on_purpose_stands);
  RUN(a_clock_that_is_slow_loses_nothing);
  RUN(odd_places);
  RUN(places_are_the_rust_s_to_the_byte);
  RUN(a_store_of_the_rust_s_opens_as_it_lies);
  RUN(a_new_one_is_made_alike);
  RUN(both_take_turns);
  aza_remove_tree(folder);
  return DONE();
}
