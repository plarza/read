// What a search finds: held against the expression the app searched with before, on the same texts; then books, their words in the caches, and searches that overtake each other.
#include "library_books.h"

#include <CoreFoundation/CoreFoundation.h>
#include <sys/stat.h>
#include <unicode/uregex.h>

static int32_t units_of(AzaStr text, uint16_t *out) {
  int32_t count = 0;
  while (text.length) {
    uint32_t c = aza_take_char(&text);
    if (c > 0xffff) out[count++] = (uint16_t)(0xd7c0 + (c >> 10)), c = 0xdc00 + (c & 1023);
    out[count++] = (uint16_t)c;
  }
  return count;
}

// SearchQuery.folded: without its accents, every character where it was.
static uint16_t folded(uint16_t u) {
  if (u < 0xc0 || u >= 0x2000) return u;
  CFMutableStringRef s = CFStringCreateMutable(NULL, 0);
  CFStringAppendCharacters(s, &u, 1);
  CFStringFold(s, kCFCompareDiacriticInsensitive, NULL);
  if (CFStringGetLength(s) == 1) u = CFStringGetCharacterAtIndex(s, 0);
  CFRelease(s);
  return u;
}

// SearchQuery.pattern, of words as they're typed: letters and digits with one space between.
static URegularExpression *before_us(AzaStr typed) {
  uint16_t pattern[1024], query[256];
  int32_t length = units_of(typed, query), at = units_of(AZA_STR("(?<![\\p{L}\\p{N}])"), pattern);
  for (int32_t i = 0; i < length; i++) {
    if (query[i] == ' ') at += units_of(AZA_STR("[^\\p{L}\\p{N}]+"), pattern + at);
    else pattern[at++] = folded(query[i]);
  }
  at += units_of(AZA_STR("[\\p{L}\\p{N}]*"), pattern + at);
  UErrorCode status = U_ZERO_ERROR;
  URegularExpression *regex = uregex_open(pattern, at, UREGEX_CASE_INSENSITIVE, NULL, &status);
  CHECK(status <= 0);
  return regex;
}

static int32_t find_before_us(URegularExpression *regex, const uint16_t *text, int32_t length, ReadSpan *out, int32_t most) {
  uint16_t plain[1024];
  for (int32_t i = 0; i < length; i++) plain[i] = folded(text[i]);
  UErrorCode status = U_ZERO_ERROR;
  int32_t count = 0;
  uregex_setText(regex, plain, length, &status);
  while (count < most && uregex_findNext(regex, &status) && status <= 0) out[count++] = (ReadSpan){uregex_start(regex, 0, &status), uregex_end(regex, 0, &status)};
  return count;
}

static uint64_t dice = 88172645463325252;
static uint32_t roll(uint32_t end) { dice ^= dice << 13, dice ^= dice >> 7, dice ^= dice << 17; return (uint32_t)(dice >> 16) % end; }

static void the_same_is_found_as_before(void) {
  // Few letters, so that they meet often. Where ours finds more on purpose isn't in here: signs apart from their letters, soft hyphens, scripts without spaces.
  static const char *const LETTERS[] = {"a", "A", "b", "é", "É", "e", "s", "S", "ß", "f", "i", "ﬁ", "ü", "ñ", "o", "ø", "đ", "1", "2", "λ", "Λ", "ς", "σ", "Σ", "ж", "Ж", "й", "и", "ё", "א", "ب", "ह", "한", "ı", "𝒳", "🙂"};
  static const char *const GAPS[] = {" ", " ", " ", ", ", "—", "’", "-", "\n", "  ", ".", "\u00a0", "…"};
  int differ = 0;
  for (int round = 0; round < 64; round++) {                    // an expression takes milliseconds to make: each looks through several texts
    AzaBuf typed = {0}, text = {0};
    uint32_t alike = 2 + roll(34), from = roll(36 - alike + 1);
    for (uint32_t w = 1 + roll(3); w--;) {
      for (uint32_t k = 1 + roll(3); k--;) aza_add_text(&typed, LETTERS[from + roll(alike)]);
      if (w) aza_add_text(&typed, " ");
    }
    if (aza_find(aza_all(&typed), AZA_STR("🙂")) >= 0) aza_clear(&typed), aza_add_text(&typed, "a");   // no letter: it's a gap
    URegularExpression *regex = before_us(aza_all(&typed));
    for (int t = 0; t < 32; t++) {
      uint16_t units[1024];
      ReadSpan ours[64], theirs[64];
      aza_clear(&text);
      aza_add_text(&text, "");
      for (uint32_t w = roll(24); w--;) {
        if (!roll(6)) aza_add(&text, aza_all(&typed));
        for (uint32_t k = roll(5); k--;) aza_add_text(&text, LETTERS[from + roll(alike)]);
        aza_add_text(&text, GAPS[roll(12)]);
      }
      int32_t length = units_of(aza_all(&text), units);
      int32_t n = read_search_in(units, length, aza_all(&typed), ours, 64), m = find_before_us(regex, units, length, theirs, 64);
      if (n == m && !memcmp(ours, theirs, (size_t)n * sizeof *ours)) continue;
      if (differ++ >= 8) continue;
      fprintf(stderr, "  \"%s\": ours %d", typed.at, n);
      for (int32_t i = 0; i < n; i++) fprintf(stderr, " %d-%d", ours[i].from, ours[i].to);
      fprintf(stderr, ", before %d", m);
      for (int32_t i = 0; i < m; i++) fprintf(stderr, " %d-%d", theirs[i].from, theirs[i].to);
      fprintf(stderr, " in \"%s\"\n", text.at);
    }
    uregex_close(regex);
    aza_free(&typed);
    aza_free(&text);
  }
  CHECK_INT(differ, 0);
}

static bool finds(const char *text, const char *query, int32_t from, int32_t to) {   // the first one, or none: -1
  uint16_t units[256];
  ReadSpan span = {-1, -1};
  read_search_in(units, units_of(aza_str(text), units), aza_str(query), &span, 1);
  if (span.from == from && (from < 0 || span.to == to)) return true;
  fprintf(stderr, "  \"%s\" in \"%s\": %d to %d\n", query, text, span.from, span.to);
  return false;
}

static void words_are_found_however_they_are_written(void) {
  CHECK(finds("At the LANTERN road", "lantern ro", 7, 19));
  CHECK(finds("lantern—road", "lantern, road", 0, 12));
  CHECK(finds("a lanternroad", "lantern road", -1, 0));
  CHECK(finds("the enlantern", "lantern", -1, 0));
  CHECK(finds("Cafés", "cafe", 0, 5));
  CHECK(finds("Cafe\u0301s", "café", 0, 6));                    // its accent apart
  CHECK(finds("cafe\u0301", "cafe", 0, 5));
  CHECK(finds("Lan\u00adtern", "lantern", 0, 8));               // it may break there
  CHECK(finds("Straße", "STRASSE", 0, 6));
  CHECK(finds("ein ﬁnger", "finger", 4, 9));
  CHECK(finds("この灯は明るい", "灯", 2, 3));                       // no spaces: a word begins anywhere
  CHECK(finds("この灯台は", "灯台", 2, 4));
  CHECK(finds("がある", "か", -1, 0));                            // another letter
  CHECK(finds("ภาษาไทย", "ไทย", 4, 7));
  CHECK(finds("हिन्दी में", "हिन्दी", 0, 6));
  CHECK(finds("שָׁלוֹם עולם", "שלום", 0, 7));
  CHECK(finds("Привет, мир", "привет мир", 0, 11));
  CHECK(finds("page 12", "1", 5, 7));
  CHECK(finds("anything", "", -1, 0));
  CHECK(finds("anything", " …!", -1, 0));
  CHECK(finds("", "a", -1, 0));
  CHECK_INT(read_search_in(NULL, 0, AZA_STR("a"), NULL, 0), 0);
  AzaBuf far = {0};                                             // more words than anybody types
  for (int i = 0; i < 1000; i++) aza_add_text(&far, "word ");
  Query q;
  CHECK(query_make(&q, aza_all(&far)) && q.count <= QUERY_WORDS);
  aza_free(&far);
}

// Bytes that are nobody's text are looked through all the same, by both ways of looking.
static void any_bytes_will_do(void) {
  char bytes[96];
  for (int round = 0; round < 1 << 12; round++) {
    size_t length = roll(sizeof bytes + 1), typed = roll(12), start = 0, end = 0, at = 0;
    for (size_t i = 0; i < length; i++) bytes[i] = (char)(roll(3) ? "ab \xc3\xa9\xe2\x80\x99"[roll(8)] : roll(256));
    char *text = malloc(length + 1), *query = malloc(typed + 1);   // so that a byte too far is seen
    memcpy(text, bytes, length);
    memcpy(query, bytes, typed < length ? typed : length);
    Query q;
    if (query_make(&q, (AzaStr){query, typed < length ? typed : length})) {
      while (query_next(&q, (AzaStr){text, length}, at, &start, &end)) {
        if (!(start >= at && end > start && end <= length)) aza_failures++;
        at = end;
      }
    }
    free(text);
    free(query);
  }
  CHECK(true);
}

static void a_filter_never_says_no_to_what_is_there(void) {
  static const char *const text = "The first lamp was lit at Crème Street, 12 Größe ﬁnger; この灯台は明るい, Привет мир. हिन्दी a";
  AzaBuf all = {0}, whole = {0};
  aza_add_text(&all, text);
  WordsPart part = {0, (uint32_t)all.length};
  words_make(&whole, &all, &part, 1);
  const Words *w = words_of(&whole);
  int found = 0, no = 0;
  for (size_t from = 0; from < all.length; from++) {
    for (size_t to = from + 1; to <= all.length && to < from + 40; to++) {
      Query q;
      size_t start, end;
      if (!aza_is_utf8((AzaStr){text + from, to - from}) || !query_make(&q, (AzaStr){text + from, to - from})) continue;
      if (!query_next(&q, aza_all(&all), 0, &start, &end)) continue;
      found++;
      if (!words_have(w, q.keys, q.count)) no++, fprintf(stderr, "  %.*s\n", (int)(to - from), text + from);
    }
  }
  CHECK(found > 256);
  CHECK_INT(no, 0);
  Query q;
  query_make(&q, AZA_STR("zebra"));
  CHECK(!words_have(w, q.keys, q.count));
  aza_snap_drop(w);
  aza_free(&all);
}

// ---- a library of books

typedef struct { pthread_mutex_t lock; AzaSignal *all; AzaBuf text; int32_t hits, tells; uint64_t asked, last; } Heard;
static void heard(void *context, const ReadFound *f) {
  Heard *h = context;
  pthread_mutex_lock(&h->lock);
  h->tells++;
  h->hits = f->count;
  h->last = f->asked;
  aza_clear(&h->text);
  aza_add_text(&h->text, "");
  for (int32_t i = 0; i < f->count; i++) {
    const ReadHit *hit = &f->hits[i];
    aza_add_format(&h->text, "%s %d %d-%d %.*s[%.*s]%.*s\n", f->in->books[hit->book].title, hit->part, hit->span.from, hit->span.to, AZA_ARG(hit->before), AZA_ARG(hit->match), AZA_ARG(hit->after));
  }
  pthread_mutex_unlock(&h->lock);
  if (f->all) aza_raise(h->all);
}
static void look_for(ReadLibrary *l, Heard *h, const char *book, const char *words) {
  h->asked = read_search(l, book, words, heard, h);
  bool heard_it = false;
  while (!heard_it && aza_wait(h->all, NULL, 60000)) {          // one that was overtaken may have said so too
    pthread_mutex_lock(&h->lock);
    heard_it = h->last == h->asked;
    pthread_mutex_unlock(&h->lock);
  }
  CHECK(heard_it);
}
static int32_t left_to_read(ReadLibrary *l) {
  const ReadShelves *s = read_library(l);
  int32_t left = s->indexing;
  for (int32_t i = 0; i < s->count; i++) {
    const Words *w = index_words(l->index, s->books[i].id, NULL);
    left += !w;
    aza_snap_drop(w);
  }
  aza_snap_drop(s);
  return left;
}

static void books_are_searched(void) {
  Heard h = {.lock = PTHREAD_MUTEX_INITIALIZER, .all = aza_signal_new()};
  ReadLibrary *l = test_library("books", NULL, NULL, NULL);
  AzaBuf long_one = {0};
  for (int i = 0; i < 40; i++) aza_add_format(&long_one, "Number %d of the lamps along the shore was the one that nobody lit any more. ", i);
  const char *lamps[] = {"Nothing here.", long_one.at, "One lamp\n\t more."}, *road[] = {"The road, by lamplight."};
  test_book(test_path("lamps.epub"), (TestBook){"Lamps", "Mira Fenwick", "en", lamps, 3, false});
  test_book(test_path("road.epub"), (TestBook){"Road", "Mira Fenwick", "en", road, 1, false});
  TestDone one = test_add(l, test_path("lamps.epub"));
  look_for(l, &h, one.id, "lamp");                              // just added: read for it, if need be
  CHECK_INT(h.hits, 41);
  TestDone two = test_add(l, test_path("road.epub"));
  UNTIL(left_to_read(l) == 0);
  const ReadShelves *s = read_library(l);
  CHECK(read_book(s, two.id) && read_book(s, two.id)->units == 24);
  aza_snap_drop(s);
  look_for(l, &h, NULL, "lamp");
  CHECK_INT(h.hits, 13);                                        // 12 a book, the book with most first
  aza_clear(&long_one);
  aza_add(&long_one, aza_upto(aza_all(&h.text), 215));
  CHECK_STR(aza_all(&long_one), "Lamps 1 16-21 Number 0 of the [lamps] along the shore was the one that nobody lit any more. Number 1 of the lamps along the…\n"
                                "Lamps 1 92-97 …was the one that nobody lit any more. Number 1 of the [lamps] along the");
  CHECK(strstr(h.text.at, "\nRoad 0 13-22 The road, by [lamplight]. \n"));
  look_for(l, &h, one.id, "more");
  CHECK(strstr(h.text.at, "\nLamps 2 9-13 One lamp [more]. \n") && h.hits == 41);
  look_for(l, &h, NULL, "ROAD by");
  CHECK_STR(aza_all(&h.text), "Road 0 4-12 The [road, by] lamplight. \n");
  look_for(l, &h, NULL, "nowhere");
  CHECK_INT(h.hits, 0);
  look_for(l, &h, NULL, " ");
  CHECK_INT(h.hits, 0);
  look_for(l, &h, "0000", "lamp");
  CHECK_INT(h.hits, 0);
  // A PDF by its pages, across the ends of its lines.
  TestDone pdf = test_add(l, "tests/vectors/pdf/plain.pdf");
  look_for(l, &h, pdf.id, "cafe naive");
  CHECK_INT(h.hits, 1);
  look_for(l, &h, NULL, "that night nobody");
  CHECK(h.hits == 1 && aza_starts(aza_all(&h.text), AZA_STR("plain 0 22-40 The harbour was quiet [that night. Nobody] had lit the lamps")));
  s = read_library(l);
  const ReadBook *b = read_book(s, pdf.id);
  CHECK(b && b->format == READ_PDF_FILE && b->units == 2048 && b->cover && b->cover_here);
  aza_snap_drop(s);
  TestDone locked = test_add(l, "tests/vectors/pdf/locked.pdf");
  CHECK(!locked.id[0] && locked.error.message[0]);
  read_remove(l, pdf.id);
  // Each letter overtakes the last: only the last one asked says that it's all.
  for (int i = 0; i < 256; i++) h.asked = read_search(l, NULL, i % 2 ? "l" : "la", heard, &h);
  look_for(l, &h, NULL, "la");
  CHECK_INT(h.hits, 13);
  read_remove(l, two.id);
  UNTIL(!aza_exists(test_path("books-caches/words/%s", two.id)));
  look_for(l, &h, NULL, "road");
  CHECK_INT(h.hits, 0);
  read_library_close(l);
  // The words are there for the next time. One that's damaged is made again.
  struct stat before, after;
  const char *file = test_path("books-caches/words/%s", one.id);
  char *kept = aza_text(aza_str(file));
  CHECK(stat(kept, &before) == 0);
  l = test_library("books", NULL, NULL, NULL);
  look_for(l, &h, NULL, "lamps");
  CHECK(h.hits == 12 && stat(kept, &after) == 0 && after.st_ino == before.st_ino);
  read_library_close(l);
  CHECK(truncate(kept, before.st_size / 2) == 0);
  l = test_library("books", NULL, NULL, NULL);
  UNTIL(left_to_read(l) == 0);
  look_for(l, &h, NULL, "lamps");
  CHECK(h.hits == 12 && stat(kept, &after) == 0 && after.st_size == before.st_size);
  read_library_close(l);
  free(kept);
  aza_signal_free(h.all);
  aza_free(&h.text);
  aza_free(&long_one);
}

int main(void) {
  if (!test_begin()) return 1;
  RUN(words_are_found_however_they_are_written);
  RUN(the_same_is_found_as_before);
  RUN(any_bytes_will_do);
  RUN(a_filter_never_says_no_to_what_is_there);
  RUN(books_are_searched);
  aza_remove_tree(test_folder);
  return DONE();
}
