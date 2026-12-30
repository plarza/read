// XPointers. Every place of every chapter as a CFI and as an XPointer, and back from both, in one tree: tests/places.txt has what the Rust helper said that was before this
// one, but for spaces.html, where it kept white space that crengine doesn't. `xp <epub or html>` says it for one, `xp <epub> <part>` line by line. And tests/crengine.tsv, from
// crengine itself: its words in chapters no parser takes, or that it takes its own way (kindle/tools/odd.py).
#include "../xp.h"

#include <stdio.h>
#include <stdlib.h>

#include "base/snap.h"
#include "base/unicode.h"
#include "book/epub.h"
#include "tests/test.h"

typedef struct { uint64_t hash; int32_t count; } Told;

static void add_name(AzaBuf *out, ReadPosition at) {
  if (at.how == READ_IN_TEXT) aza_add_format(out, "t%d:%d", at.node, at.at);
  else aza_add_format(out, "%c%d", at.how == READ_BEFORE ? 'b' : 'e', at.node);
}

static void tell(Told *told, const ReadMarkup *m, int32_t part, ReadPosition at, bool all) {
  static AzaBuf line, cfi, xp;
  AzaArena arena = {0};
  ReadCfi read;
  ReadPosition back;
  aza_clear(&line);
  aza_clear(&cfi);
  aza_clear(&xp);
  add_name(&line, at);
  read_cfi_point(&cfi, part, at, m);
  aza_add_format(&line, " %s ", cfi.at);
  CHECK(read_cfi(&arena, aza_all(&cfi), &read) && read.part == part);
  add_name(&line, read_cfi_resolve(read.start, read.start_count, m));
  xp_write_in(&xp, m, part, at);
  aza_add_format(&line, " %s ", xp.at);
  if (xp_resolve_in(m, aza_all(&xp), &back)) add_name(&line, back);
  else aza_add_byte(&line, '-');
  aza_add_byte(&line, '\n');
  for (size_t i = 0; i < line.length; i++) told->hash = (told->hash ^ (uint8_t)line.at[i]) * 0x100000001b3;
  told->count++;
  if (all) fputs(line.at, stdout);
  aza_arena_free(&arena);
}

static Told tell_part(const ReadMarkup *m, int32_t part, bool all) {
  Told told = {.hash = 0xcbf29ce484222325};
  for (int32_t n = 0; n < m->count; n++) {
    if (read_is_element(m, n)) {
      tell(&told, m, part, (ReadPosition){READ_BEFORE, n, 0}, all);
      tell(&told, m, part, (ReadPosition){READ_AT_END, n, 0}, all);
      continue;
    }
    int32_t length = m->nodes[n].count;
    // A long text by strides, its ends whole.
    for (int32_t at = 0; at <= length; at += at < 64 || at + 64 > length ? 1 : 7) tell(&told, m, part, (ReadPosition){READ_IN_TEXT, n, at}, all);
  }
  return told;
}

static AzaArena words_said;

static const ReadMarkup *chapter(const char *text) {
  ReadNames *names = read_names_new();
  const ReadMarkup *m = read_markup(aza_str(text), names, false);
  aza_snap_drop(names);
  return m;
}

static int tell_book(const char *path, int32_t only) {
  AzaError error = {0};
  if (aza_ends(aza_str(path), AZA_STR(".html"))) {
    AzaBuf file = {0};
    CHECK(aza_read_file(&file, path, NULL));
    const ReadMarkup *m = chapter(file.at);
    Told told = tell_part(m, 0, only >= 0);
    printf("%s %d %016llx\n", strrchr(path, '/') + 1, told.count, (unsigned long long)told.hash);
    aza_snap_drop(m);
    aza_free(&file);
    return 0;
  }
  const ReadEpub *book = read_epub(path, &error);
  if (!book) return fprintf(stderr, "%s\n", error.message), 1;
  for (int32_t part = 0; part < book->part_count; part++) {
    if (only >= 0 && part != only) continue;
    const ReadMarkup *m = read_epub_markup(book, part);
    if (!m) {
      printf("%d none\n", part);
      continue;
    }
    Told told = tell_part(m, part, only >= 0);
    printf("%d %d %016llx\n", part, told.count, (unsigned long long)told.hash);
    aza_snap_drop(m);
  }
  aza_snap_drop(book);
  return 0;
}

static void as_the_rust_told_it(void) {
  AzaBuf places = {0};
  int seen = 0;
  CHECK(aza_read_file(&places, "tests/places.txt", NULL));
  for (AzaStr rest = aza_all(&places); rest.length;) {
    AzaStr line = aza_split(&rest, AZA_STR("\n")), name = aza_split(&line, AZA_STR(" ")), count = aza_split(&line, AZA_STR(" "));
    char path[256], hash[17];
    if (!line.length) continue;
    snprintf(path, sizeof path, "../../tests/trees/%.*s", AZA_ARG(name));
    AzaBuf file = {0};
    int64_t should = -1;
    CHECK(aza_read_file(&file, path, NULL) && aza_int(count, &should));
    const ReadMarkup *m = chapter(file.at);
    Told told = tell_part(m, 0, false);
    snprintf(hash, sizeof hash, "%016llx", (unsigned long long)told.hash);
    if (told.count != should || !aza_same(line, aza_str(hash))) CHECK_STR(name, "told as before");
    aza_snap_drop(m);
    aza_free(&file);
    seen++;
  }
  CHECK(seen > 16);
  aza_free(&places);
}

static void as_crengine_tells_it(void) {
  AzaBuf all = {0}, file = {0};
  AzaStr now = AZA_NONE;
  const ReadMarkup *ours = NULL, *theirs = NULL;
  XpPart *part = NULL;
  int seen = 0;
  CHECK(aza_read_file(&all, "tests/crengine.tsv", NULL));
  for (AzaStr rest = aza_all(&all); rest.length; seen++) {
    AzaStr word = aza_split(&rest, AZA_STR("\n")), name = aza_split(&word, AZA_STR("\t")), xp = aza_split(&word, AZA_STR("\t"));
    if (!aza_same(name, now)) {
      ReadNames *names = read_names_new();
      char path[256];
      now = name;
      xp_close(part);
      aza_snap_drop(ours);
      aza_snap_drop(theirs);
      aza_clear(&file);
      snprintf(path, sizeof path, "tests/odd/%.*s.html", AZA_ARG(name));
      if (!aza_exists(path)) snprintf(path, sizeof path, "../../tests/trees/%.*s.html", AZA_ARG(name));
      CHECK(aza_read_file(&file, path, NULL));
      ours = read_markup(aza_all(&file), names, false);
      theirs = read_as_theirs(aza_all(&file), names);
      part = xp_open(ours, theirs);
      aza_snap_drop(names);
    }
    ReadPosition at;
    AzaBuf here = {0}, back = {0};
    if (!xp_resolve(part, xp, &at)) at = (ReadPosition){READ_AT_END, 0, 0};
    xp_text(&here, ours, at, (int32_t)aza_count_chars(word));
    xp_write(&back, part, xp_part(xp), at);
    if (!aza_same(aza_all(&here), word)) fprintf(stderr, "  %.*s %.*s:\n", AZA_ARG(name), AZA_ARG(xp));
    CHECK_STR(aza_all(&here), aza_put_text(&words_said, word));
    if (!xp_same(aza_all(&back), xp)) CHECK_STR(xp, back.at);
    aza_free(&here);
    aza_free(&back);
  }
  CHECK(seen > 256);
  xp_close(part);
  aza_snap_drop(ours);
  aza_snap_drop(theirs);
  aza_arena_free(&words_said);
  aza_free(&all);
  aza_free(&file);
}

static void check_place(const ReadMarkup *m, const char *xp, const char *words, const char *written) {
  AzaBuf buf = {0};
  ReadPosition at;
  if (!xp_resolve_in(m, aza_str(xp), &at)) {
    CHECK_STR(AZA_NONE, xp);
    return;
  }
  xp_text(&buf, m, at, (int32_t)strlen(words));
  CHECK_STR(aza_all(&buf), words);
  aza_clear(&buf);
  xp_write_in(&buf, m, xp_part(aza_str(xp)), at);
  CHECK_STR(aza_all(&buf), written);
  CHECK(xp_same(aza_all(&buf), aza_str(xp)) == xp_same(aza_str(written), aza_str(xp)));
  aza_free(&buf);
}

// From DOM version 20260812 KOReader writes [1] everywhere; before it only where there are more. Either names the same place.
static void either_way_of_writing_it(void) {
  const ReadMarkup *m = chapter("<html><head><title>x</title></head><body><div><p>One <b>two</b> <i>three</i></p>\n<p>four<!-- --> five  six</p></div></body></html>");
  check_place(m, "/body/DocFragment[3]/body/div/p[2]/text()[2].6", "six", "/body/DocFragment[3]/body/div/p[2]/text()[2].6");
  check_place(m, "/body[1]/DocFragment[3]/body[1]/div[1]/p[2]/text()[2].6", "six", "/body/DocFragment[3]/body/div/p[2]/text()[2].6");
  check_place(m, "/body[1]/DocFragment[1]/body[1]/div[1]/p[1]/b[1]/text()[1].1", "wo", "/body/DocFragment[1]/body/div/p[1]/b/text().1");
  check_place(m, "/body/DocFragment/body/div/p[1]/text()[2].0", " ", "/body/DocFragment[1]/body/div/p[1]/text()[2].0");
  check_place(m, "/body/DocFragment[2]/body/autoBoxing/div/floatBox[2]/p[1]/i", "three", "/body/DocFragment[2]/body/div/p[1]/i/text().0");
  CHECK(xp_same(AZA_STR("/body[1]/p[1]/text()[1].3"), AZA_STR("/body/p[1]/text().3")) && !xp_same(AZA_STR("/body/p[2]"), AZA_STR("/body/p")) && !xp_same(AZA_STR("/body/p"), AZA_STR("/body/p/b")));
  aza_snap_drop(m);
}

static void what_is_no_place(void) {
  const ReadMarkup *m = chapter("<html><body><p>One</p></body></html>");
  static const char *const wrong[] = {"", "/", "/body", "/body/DocFragment[0]/body/p", "/body/DocFragment[", "/body/DocFragment[x]/body", "/body/DocFragment[1]/p", "/body/DocFragment[1]/body/p[2]",
                                      "/body/DocFragment[1]/body/p[", "/body/DocFragment[1]/body/p[0]/text().0", "/body/DocFragment[1]/body/p/text()[2].0", "/body/DocFragment[1]/body/q/text().0",
                                      "/body/DocFragment[99999999999]/body", "/body/DocFragment[1]/body/p]/text()"};
  ReadPosition at;
  for (size_t i = 0; i < sizeof wrong / sizeof *wrong; i++) if (xp_resolve_in(m, aza_str(wrong[i]), &at)) CHECK_STR(AZA_STR("a place"), wrong[i]);
  CHECK_INT(xp_part(AZA_STR("/body/DocFragment[7]/body")), 6);
  CHECK_INT(xp_part(AZA_STR("/body/DocFragment/body")), 0);
  CHECK_INT(xp_part(AZA_STR("/body/p")), -1);
  CHECK(xp_resolve_in(m, AZA_STR("/body/DocFragment[1]/body/p/text().99999999999999"), &at) && at.at == 0);
  CHECK(xp_resolve_in(m, AZA_STR("/body/DocFragment[1]/body/p/text().99"), &at) && at.at == 3);
  aza_snap_drop(m);
}

int main(int count, char **words) {
  if (count == 3 && strspn(words[2], "0123456789") == strlen(words[2])) return tell_book(words[1], atoi(words[2]));
  if (count > 1) return tell_book(words[1], -1);
  RUN(as_the_rust_told_it);
  RUN(as_crengine_tells_it);
  RUN(either_way_of_writing_it);
  RUN(what_is_no_place);
  return DONE();
}
