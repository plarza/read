// How long the library takes: opening it, a page turned in it, and a search of all of it, beside the way the Swift app searched (FTS5's phrases, and an expression over the
// text of each chapter it named). `bench/library [books]`, on invented words; CPU time beside the time it took, for a machine that has its hands full.
#pragma clang diagnostic ignored "-Wnonportable-include-path"   // the folder is Tests on a disk where that is the same
#include "tests/library_books.h"

#include <sqlite3.h>
#include <sys/resource.h>
#include <time.h>
#include <unicode/uregex.h>

enum { PARTS = 30, PART = 1 << 14, WORDS = 20000 };
static char vocabulary[WORDS][16];
static uint64_t dice = 88172645463325252;
static uint32_t roll(uint32_t end) { dice ^= dice << 13, dice ^= dice >> 7, dice ^= dice << 17; return (uint32_t)(dice >> 16) % end; }

static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec * 1000 + (double)t.tv_nsec / 1e6; }
static double cpu(void) {
  struct rusage u;
  getrusage(RUSAGE_SELF, &u);
  return (double)(u.ru_utime.tv_sec + u.ru_stime.tv_sec) * 1000 + (double)(u.ru_utime.tv_usec + u.ru_stime.tv_usec) / 1000;
}
#define TIMED(name, times, what)                                                                            \
  do {                                                                                                      \
    double best_ = 1e9, cpu_ = 1e9;                                                                         \
    for (int i_ = 0; i_ < (times); i_++) {                                                                  \
      double c_ = cpu(), t_ = now();                                                                        \
      what;                                                                                                 \
      t_ = now() - t_, c_ = cpu() - c_;                                                                     \
      if (t_ < best_) best_ = t_;                                                                           \
      if (c_ < cpu_) cpu_ = c_;                                                                             \
    }                                                                                                       \
    printf("%-44s %9.3f ms, cpu %9.3f\n", name, best_, cpu_);                                               \
  } while (0)

static void make_words(void) {
  static const char *const syllables[] = {"la", "ter", "ro", "min", "sha", "el", "du", "kor", "an", "the", "si", "ow", "ing", "ve", "pra", "um"};
  for (int i = 0; i < WORDS; i++) for (uint32_t k = 1 + roll(4); k--;) strlcat(vocabulary[i], syllables[roll(16)], sizeof *vocabulary);
}
static void add_part(AzaBuf *out) {
  size_t end = out->length + PART;
  while (out->length < end) {
    uint32_t a = roll(WORDS), b = roll(WORDS);
    aza_add_text(out, vocabulary[(uint64_t)a * b / WORDS]);     // a few of them often
    aza_add_text(out, roll(12) ? " " : roll(3) ? ", " : "’s ");
  }
}

static bool put_all(AzaTx *tx, void *context) {
  int books = *(int *)context;
  for (int n = 0; n < books; n++) {
    char id[65], title[32], key[128];
    snprintf(id, sizeof id, "%064x", n + 1);
    snprintf(title, sizeof title, "Book %d", n);
    const AzaSet fields[] = {{"format", aza_value_str(AZA_STR("epub"))}, {"size", aza_value_int(1000)}, {"added", aza_value_int(1000 + n)}, {"title", aza_value_str(aza_str(title))},
                             {"author", aza_value_str(AZA_STR("Mira Fenwick"))}, {"finished", aza_value_int(0)}, {"file", aza_value_str(aza_str(id))}};
    aza_insert(tx, "books", aza_str(id), fields, 7);
    snprintf(key, sizeof key, "%s/00112233445566aa", id);
    aza_insert(tx, "places", aza_str(key), &(AzaSet){"place", aza_value_str(AZA_STR("{\"anchor\":\"epubcfi(/6/8!/4/2/1:0)\",\"at\":5,\"knew\":0,\"progress\":0.5}"))}, 1);
    for (int m = 0; m < 4; m++) {
      snprintf(key, sizeof key, "mark-%d-%d", n, m);
      const AzaSet mark[] = {{"book", aza_value_str(aza_str(id))}, {"kind", aza_value_str(AZA_STR("highlight"))}, {"anchor", aza_value_str(AZA_STR("epubcfi(/6/4!/4/2,/1:0,/1:9)"))},
                             {"text", aza_value_str(AZA_STR("some words that somebody liked"))}, {"tint", aza_value_str(AZA_STR("blue"))}, {"progress", aza_value_real(m / 4.0)}, {"made", aza_value_int(m)}};
      aza_insert(tx, "marks", aza_str(key), mark, 7);
    }
  }
  return aza_db_good(aza_tx_db(tx));
}

typedef struct { AzaSignal *all; double began, first; int32_t hits; } Heard;
static void heard(void *context, const ReadFound *f) {
  Heard *h = context;
  if (h->first < 0 && f->count) h->first = now() - h->began;
  h->hits = f->count;
  if (f->all) aza_raise(h->all);
}
static void search(ReadLibrary *l, Heard *h, const char *words) {
  h->began = now();
  h->first = -1;
  read_search(l, NULL, words, heard, h);
  aza_wait(h->all, NULL, AZA_FOREVER);
}

// SearchIndex.search: which chapters, then their texts a chapter a book at a time, until there are 1,024.
static int before_us(sqlite3 *db, const char *match, const char *pattern, int books) {
  sqlite3_stmt *q;
  UErrorCode status = U_ZERO_ERROR;
  UChar units[256];
  int length = 0, hits = 0;
  for (const char *c = pattern; *c; c++) units[length++] = (UChar)*c;
  URegularExpression *regex = uregex_open(units, length, UREGEX_CASE_INSENSITIVE, NULL, &status);
  typedef AZA_LIST(int64_t) Rowids;
  Rowids *rows = AZA_ARRAY(Rowids, (size_t)books);
  int *had = AZA_ARRAY(int, (size_t)books);
  size_t *at = AZA_ARRAY(size_t, (size_t)books);
  sqlite3_prepare_v2(db, "SELECT rowid, book FROM parts WHERE parts MATCH ? ORDER BY rowid", -1, &q, NULL);
  sqlite3_bind_text(q, 1, match, -1, SQLITE_TRANSIENT);
  while (sqlite3_step(q) == SQLITE_ROW) {
    int book = (int)strtol((const char *)sqlite3_column_text(q, 1) + 56, NULL, 16) - 1;
    AZA_PUSH(&rows[book], sqlite3_column_int64(q, 0));
  }
  sqlite3_finalize(q);
  sqlite3_prepare_v2(db, "SELECT body FROM parts WHERE rowid = ?", -1, &q, NULL);
  UChar *text = AZA_ARRAY(UChar, PART * 2);
  for (bool more = true; more && hits < 1024;) {
    more = false;
    for (int b = 0; b < books; b++) {
      if (at[b] >= rows[b].count || had[b] >= 12) continue;
      more = true;
      sqlite3_bind_int64(q, 1, rows[b].items[at[b]++]);
      if (sqlite3_step(q) != SQLITE_ROW) break;
      AzaStr body = {(const char *)sqlite3_column_text(q, 0), (size_t)sqlite3_column_bytes(q, 0)};
      int32_t count = 0;
      while (body.length) {
        uint32_t c = (uint8_t)*body.at;
        if (c < 0x80) body = aza_from(body, 1);
        else c = aza_take_char(&body);
        text[count++] = (UChar)c;
      }
      uregex_setText(regex, text, count, &status);
      while (had[b] < 12 && uregex_findNext(regex, &status)) had[b]++, hits++;
      sqlite3_reset(q);
    }
  }
  sqlite3_finalize(q);
  uregex_close(regex);
  for (int b = 0; b < books; b++) free(rows[b].items);
  free(rows), free(had), free(at), free(text);
  return hits;
}

int main(int count, char **words) {
  int books = count > 1 ? atoi(words[1]) : 256, many = 4096;
  if (!test_begin()) return 1;
  make_words();
  // The library of many books: opening it, and a page turned.
  ReadLibrary *l = test_library("many", NULL, NULL, NULL);
  aza_sync_write(l->sync, put_all, &many, NULL);
  read_library_close(l);
  for (int i = 0; i < 3; i++) {
    TIMED("4,096 books, 16,384 marks: opened", 1, l = test_library("many", NULL, NULL, NULL));
    if (i < 2) read_library_close(l);
  }
  char id[65], anchor[64];
  snprintf(id, sizeof id, "%064x", 2000);
  double turns[1024];
  for (int i = 0; i < 1024; i++) {
    snprintf(anchor, sizeof anchor, "epubcfi(/6/8!/4/2/1:%d)", i);
    const ReadShelves *shown = read_library(l);                 // as a screen has one
    double t = now();
    read_keep_place(l, id, aza_str(anchor), i / 1024.0, AZA_STR("Four"), false);
    turns[i] = now() - t;
    aza_snap_drop(shown);
    if (i % 16 == 0) aza_sleep(NULL, 1);
  }
  for (int i = 1; i < 1024; i++) for (int j = i; j && turns[j] < turns[j - 1]; j--) { double t = turns[j]; turns[j] = turns[j - 1]; turns[j - 1] = t; }
  printf("%-44s %9.3f ms, 99 of 100 in %.3f\n", "a page turned, half of them in", turns[512], turns[1013]);
  double c = cpu();
  for (int i = 0; i < 1024; i++) snprintf(anchor, sizeof anchor, "epubcfi(/6/9!/4/2/1:%d)", i), read_keep_place(l, id, aza_str(anchor), 0.5, AZA_STR("Four"), false);
  read_library_flush(l, 60000);
  printf("%-44s %9.3f ms of CPU each, written and all\n", "1,024 pages in a row", (cpu() - c) / 1024);
  read_library_close(l);
  // The words of so many books, in our files and in FTS5's.
  l = test_library("words", NULL, NULL, NULL);
  aza_sync_write(l->sync, put_all, &books, NULL);
  read_library_close(l);
  aza_make_folders(test_path("words-caches/words"), NULL);
  aza_make_folders(test_path("words/files"), NULL);
  sqlite3 *db;
  sqlite3_open(test_path("fts.sqlite"), &db);
  sqlite3_exec(db, "PRAGMA journal_mode = WAL; PRAGMA cache_size = -4096; CREATE VIRTUAL TABLE parts USING fts5(book, part UNINDEXED, body, tokenize = 'unicode61 remove_diacritics 2', prefix = '1 2 3')", NULL, NULL, NULL);
  sqlite3_stmt *insert;
  sqlite3_prepare_v2(db, "INSERT INTO parts (book, part, body) VALUES (?, ?, ?)", -1, &insert, NULL);
  double ours = 0, theirs = 0;
  size_t bytes = 0;
  for (int n = 0; n < books; n++) {
    AzaBuf text = {0}, whole = {0};
    WordsPart parts[PARTS];
    for (int p = 0; p < PARTS; p++) {
      uint32_t from = (uint32_t)text.length;
      add_part(&text);
      if (n == books / 2 && p == PARTS - 1) aza_add_text(&text, "a zymurgist was there ");
      parts[p] = (WordsPart){from, (uint32_t)text.length - from};
    }
    snprintf(id, sizeof id, "%064x", n + 1);
    aza_write_file(test_path("words/files/%s", id), AZA_STR("x"), NULL);
    double t = cpu();
    words_make(&whole, &text, parts, PARTS);
    aza_write_file(test_path("words-caches/words/%s", id), aza_all(&whole), NULL);
    ours += cpu() - t, bytes += whole.length, t = cpu();
    sqlite3_exec(db, "BEGIN", NULL, NULL, NULL);
    for (int p = 0; p < PARTS; p++) {
      sqlite3_bind_text(insert, 1, id, -1, SQLITE_TRANSIENT), sqlite3_bind_int(insert, 2, p), sqlite3_bind_text(insert, 3, text.at + parts[p].at, (int)parts[p].length, SQLITE_TRANSIENT);
      sqlite3_step(insert), sqlite3_reset(insert);
    }
    sqlite3_exec(db, "COMMIT", NULL, NULL, NULL);
    theirs += cpu() - t;
    aza_free(&text), aza_free(&whole);
  }
  sqlite3_finalize(insert);
  printf("a book's words kept: %.1f ms of CPU, %.0f KB; before %.1f ms, %.0f KB\n", ours / books, (double)bytes / books / 1000, theirs / books, (double)aza_file_size(test_path("fts.sqlite")) / books / 1000);
  l = test_library("words", NULL, NULL, NULL);
  UNTIL(({ const Words *w = index_words(l->index, id, NULL); aza_snap_drop(w); w != NULL; }));
  Heard h = {.all = aza_signal_new()};
  static const struct { const char *typed, *match, *pattern; } asked[] = {
      {"l", "body : \"l\" *", "(?<![\\p{L}\\p{N}])l[\\p{L}\\p{N}]*"},
      {"later", "body : \"later\" *", "(?<![\\p{L}\\p{N}])later[\\p{L}\\p{N}]*"},
      {"terro min", "body : \"terro min\" *", "(?<![\\p{L}\\p{N}])terro[^\\p{L}\\p{N}]+min[\\p{L}\\p{N}]*"},
      {"zymurg", "body : \"zymurg\" *", "(?<![\\p{L}\\p{N}])zymurg[\\p{L}\\p{N}]*"},
      {"nowhere", "body : \"nowhere\" *", "(?<![\\p{L}\\p{N}])nowhere[\\p{L}\\p{N}]*"},
  };
  printf("%d books of %d KB:\n", books, PARTS * PART / 1000);
  for (size_t i = 0; i < sizeof asked / sizeof *asked; i++) {
    char name[64];
    int hits = 0;
    snprintf(name, sizeof name, "  \"%s\"", asked[i].typed);
    search(l, &h, asked[i].typed);
    printf("%-44s %9.3f ms to the first, %d found\n", name, h.first, h.hits);
    TIMED("     again", 5, search(l, &h, asked[i].typed));
    TIMED("     before", 5, hits = before_us(db, asked[i].match, asked[i].pattern, books));
    printf("     (%d found)\n", hits);
  }
  read_library_close(l);
  sqlite3_close(db);
  aza_signal_free(h.all);
  aza_remove_tree(test_folder);
  return 0;
}
