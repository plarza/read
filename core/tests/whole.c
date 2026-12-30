// A whole book as somebody would read it, and damaged anyhow: opened, every chapter set in pages, on a wide screen and as a scroll, its leaves drawn, touched everywhere, marked and
// found again. `run-whole` does it a little, to the fixtures; `whole <books…>`, with FUZZ=<times> and SEED, as much as is asked for, and says which seed it was that took long or broke.
#include "made_book.h"
#include "pdf/pdf.h"

#include <time.h>

static uint64_t seed = 1;
static uint32_t roll(uint32_t end) {
  seed ^= seed << 13, seed ^= seed >> 7, seed ^= seed << 17;
  return end ? (uint32_t)((seed >> 16) % end) : 0;
}

// ---- damage

static const char *const bits[] = {"<", ">", "&", "\"", "\0", "\xFF\xFE", "</p>", "<p>", "<table border='1'><tr><td>", "</td></tr></table>", "<div style='float:left;width:30%'>", "<span style='float:right'>x</span>",
  "</div>", "<ruby>漢<rt>かん</rt></ruby>", "<li>", "<ul>", "<img src='x.png'/>", "<svg viewBox='0 0 1 1'>", "<math><mfrac>", "<br/>", "<h1>", "<pre>\n\t", "style='position:absolute;column-count:3'", "colspan='999'",
  "rowspan='0'", "{float:left}", "{display:table-cell}", "{writing-mode:vertical-lr}", "{writing-mode:vertical-rl}", "{font-size:99999em}", "{margin:-9999px}", "{width:0;height:-1px}", "@import url(s.css);", "}", "*",
  "p::first-letter{float:left;font-size:4em}", "شيءً", "&#x202E;", "&#xFFFC;", "\u2028", "-99999999999", "1e308", "NaN", "/Length 9999999", "/Kids [1 0 R]", "/Type /Page", "endobj", "stream\n", "BT", "Tj", "q", "Q",
  "0 0 0 0 0 0 cm", "/Rotate 45", "[", "]", "<<", ">>"};

static void damage(AzaBuf *b, int32_t times) {
  AzaBuf out = {0};
  for (; times > 0 && b->length; times--) {
    size_t at = roll((uint32_t)b->length), n = roll(roll(4) ? 16 : 2048);
    if (at + n > b->length) n = b->length - at;
    uint32_t how = roll(8);
    if (how < 3) { b->at[at] = (char)roll(256); continue; }
    aza_clear(&out);
    aza_add(&out, aza_bytes(b->at, at));
    if (how == 4) aza_add(&out, aza_bytes(b->at + at, n)), n = 0;                                   // twice
    else if (how > 4) { const char *w = bits[roll(sizeof bits / sizeof *bits)]; aza_add(&out, aza_bytes(w, strlen(w) ? strlen(w) : 1)); n = 0; }   // something of another place
    aza_add(&out, aza_bytes(b->at + at + n, b->length - at - n));
    AzaBuf was = *b;
    *b = out;
    out = was;
  }
  aza_free(&out);
}

// Its files damaged and put together again: or else few of them would be seen past the archive's own checks.
static void damage_files(const char *from, AzaBuf *all) {
  AzaError error = {0};
  const ReadZip *zip = read_zip_open(from, &error);
  if (!zip) return;
  const ReadZipEntry *files;
  int32_t n = read_zip_entries(zip, &files);
  MadeZip z = {0};
  for (int32_t k = 0; k < n; k++) {
    AzaBuf one = {0};
    char path[512];
    snprintf(path, sizeof path, "%.*s", AZA_ARG(files[k].path));
    read_zip_file(zip, files[k].path, 1 << 20, &one, NULL);
    if (one.length && (strstr(path, "html") || strstr(path, "css") ? roll(3) : !roll(8))) damage(&one, (int32_t)roll(12));
    made_file(&z, path, aza_all(&one));
    aza_free(&one);
  }
  uint32_t at = (uint32_t)z.out.length;
  aza_add(&z.out, aza_all(&z.directory));
  made_le(&z.out, 0x06054B50, 4), made_le(&z.out, 0, 4), made_le(&z.out, (uint64_t)z.count, 2), made_le(&z.out, (uint64_t)z.count, 2), made_le(&z.out, z.directory.length, 4), made_le(&z.out, at, 4), made_le(&z.out, 0, 2);
  aza_clear(all);
  aza_add(all, aza_all(&z.out));
  aza_free(&z.out), aza_free(&z.directory);
  aza_snap_drop(zip);
}

// ---- reading

#define WIDE 120
static uint8_t pixels[WIDE * WIDE * 4];

static void touch(const ReadLeaf *l, int32_t length) {
  ReadPaper paper = {roll(2) ? 0xFFFFFF : 0x101010, 0x1D1D1F, 0x0A66C2, false};
  if (paper.page == 0x101010) paper.ink = 0xD0D0D0, paper.dark = true;
  int32_t a = l->span.from + (int32_t)roll((uint32_t)(read_span_length(l->span) + 1) & 0xFFFFFF);
  ReadMark mark = {{a, a + (int32_t)roll(200)}, 0xFFCC00, .4f, 0};
  read_leaf_pixels(l, &paper, &mark, 1, (float)WIDE / read_most(1, read_most(l->w, l->h)), pixels, WIDE, WIDE, WIDE * 4);
  for (int k = 0; k < 6; k++) {
    float x = (float)roll((uint32_t)read_least(1e6f, l->w) + 60) - 30, y = (float)roll((uint32_t)read_least(1e6f, l->h) + 60) - 30;
    bool on;
    int32_t at = l->way->nearest(l, x, y), under = l->way->under(l, x, y, &on);
    CHECK(at >= 0 && under >= -1 && (length <= 0 || (at <= length && under <= length)));
    ReadBox some[16], box;
    const ReadPicture *picture;
    int32_t n = l->way->boxes(l, (ReadSpan){at, at + 60}, some, 16);
    for (int32_t i = 0; i < n; i++) CHECK(isfinite(some[i].x) && isfinite(some[i].y) && some[i].w >= 0 && some[i].h >= 0);
    l->way->caret(l, at), l->way->link(l, x, y), l->way->from_right(l, at), l->way->picture(l, x, y, &picture, &box);
    AzaBuf words = {0};
    l->way->copied(l, (ReadSpan){at, at + 60}, &words);
    aza_free(&words);
  }
}

static void find_again(const ReadChapter *c) {
  if (!c->length) return;
  for (int k = 0; k < 8; k++) {
    int32_t a = (int32_t)roll((uint32_t)c->length);
    ReadSpan is = {a, a + 1 + (int32_t)roll(120)}, got = {0};
    if (is.to > c->length) is.to = c->length;
    AzaBuf cfi = {0};
    if (read_chapter_anchor_of(c, is, &cfi)) {
      CHECK(read_chapter_find(c, aza_all(&cfi), &got) && got.from <= got.to && got.to <= c->length);
      ReadPosition p;
      // Words of the book's own are found just where they are.
      if (read_chapter_position(c, is.from, &p) && p.how == READ_IN_TEXT && read_chapter_offset(c, p) == is.from && got.to > got.from && !c->float_count) CHECK_INT(got.from, is.from);
    }
    aza_free(&cfi);
  }
}

static void read_a_book(const char *path) {
  AzaError error = {0};
  const ReadEpub *book = read_epub(path, &error);
  if (!book) return;
  const ReadSource *source = read_source(book, 1);
  static const ReadFace faces[] = {FACE_ORIGINAL, FACE_NEW_YORK, FACE_GEORGIA, FACE_SAN_FRANCISCO};
  for (int turn = 0; turn < 3; turn++) {
    ReadLook look = made_look("");
    snprintf(look.language, sizeof look.language, "%.*s", (int)(book->language.length < 15 ? book->language.length : 15), book->language.length ? book->language.at : "");
    look.size = turn ? 18 : 31, look.face = faces[roll(4)], look.justify = roll(4), look.hyphens = roll(4);
    ReadGeometry g = turn == 1 ? read_geometry(1100, 760, 48, look.size, true, true, READ_MEASURE) : read_geometry(390, 760, 26, look.size, turn == 0, false, READ_MEASURE);
    const ReadEdition *e = read_edition(source, &look, &g, turn == 2, NULL);
    for (int32_t part = 0; part < book->part_count && part < 8; part++) {
      const ReadSetting *s = read_edition_at(e, part, (int32_t)roll(4000));
      if (!s) continue;
      const ReadChapter *c = read_setting_chapter(s);
      if (read_setting_whole(s)) made_check(s);
      find_again(c);
      const ReadPage *pages;
      int32_t n = read_setting_pages(s, &pages);
      for (int32_t k = 0; k < n; k += 1 + n / 8) {
        const ReadLeaf *l = read_setting_leaf(s, k);
        touch(l, c->length);
        aza_snap_drop(l);
      }
      for (int32_t k = 0; k < c->link_count && k < 4; k++) {
        const ReadLeaf *note = read_source_note(source, c, k, &look, 300);
        if (note) touch(note, 0);
        aza_snap_drop(note);
      }
      aza_snap_drop(s);
    }
    aza_snap_drop(e);
  }
  aza_snap_drop(source);
  aza_snap_drop(book);
}

static void read_a_pdf(const char *path) {
  AzaError error = {0};
  const ReadPdf *p = read_pdf(path, &error);
  if (!p) return;
  const ReadOutline *lines;
  read_pdf_outline(p, &lines);
  int32_t n = read_pdf_pages(p);
  for (int32_t k = 0; k < n; k += 1 + n / 6) {
    const ReadLeaf *l = read_pdf_leaf(p, k, roll(2) ? 390 : 900, roll(2) ? 0 : 700);
    int32_t length;
    read_leaf_text(l, &length);
    ((ReadLeaf *)l)->span = (ReadSpan){0, length};
    touch(l, length);
    for (int32_t i = 0; i < l->link_count && i < 4; i++) read_pdf_link_words(l, i);
    aza_snap_drop(l);
  }
  aza_snap_drop(p);
}

int main(int count, char **books) {
  static char *fixtures[] = {NULL, "../tests/fixtures/The Lantern Road.epub", "../tests/fixtures/Tide Tables.epub", "../tests/fixtures/Harbour Notes.pdf"};
  int32_t times = getenv("FUZZ") ? atoi(getenv("FUZZ")) : 4;
  uint64_t first = getenv("SEED") ? strtoull(getenv("SEED"), NULL, 10) : 1;
  if (count < 2) books = fixtures, count = 4;
  char path[] = "/tmp/read-whole-XXXXXX";
  close(mkstemp(path));
  for (int32_t t = 0; t < times; t++) {
    for (int b = 1; b < count; b++) {
      uint64_t mine = first + (uint64_t)t;
      seed = mine * 0x9E3779B97F4A7C15u + aza_hash(aza_str(strrchr(books[b], '/') ? strrchr(books[b], '/') : books[b]));
      for (int k = 0; k < 4; k++) roll(2);
      AzaBuf all = {0};
      size_t name = strlen(books[b]);
      bool pdf = name > 4 && !strcmp(books[b] + name - 4, ".pdf");
      if (!aza_read_file(&all, books[b], NULL)) continue;
      if (mine > 1 && pdf) damage(&all, 1 + (int32_t)roll(24));
      else if (mine > 1 && roll(4)) damage_files(books[b], &all);
      else if (mine > 1) damage(&all, 1 + (int32_t)roll(8));
      aza_write_file(path, aza_all(&all), NULL);
      if (getenv("SAY")) fprintf(stderr, "SEED=%llu %s\n", mine, books[b]);
      uint64_t since = clock_gettime_nsec_np(CLOCK_PROCESS_CPUTIME_ID);
      if (pdf) read_a_pdf(path);
      else read_a_book(path);
      double took = (double)(clock_gettime_nsec_np(CLOCK_PROCESS_CPUTIME_ID) - since) / 1e9;
      if (took > 8) printf("SEED=%llu %s took %.1f s\n", mine, books[b], took);
      aza_free(&all);
      if (aza_failures) {
        fprintf(stderr, "SEED=%llu %s\n", mine, books[b]);
        char kept[64];
        snprintf(kept, sizeof kept, "/tmp/read-whole-%llu", mine);
        rename(path, kept);
        return 1;
      }
    }
  }
  unlink(path);
  printf("%d checks, %d failed\n", aza_checks, aza_failures);
  return aza_failures != 0;
}
