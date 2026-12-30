// Whole books: every invented one as the engine before this one read it (vectors/book.txt), and small ones for each rule.
#include "../book/epub.h"
#include "book_lines.h"
#include "zip_made.h"

// A hash of all that a book comes to. Written once from the engine before this one, but for damaged-sizes: there it gave up on a chapter whose size is a lie, and this one reads
// it.
static void as_before(void) {
  AzaBuf list = {0};
  CHECK(aza_read_file(&list, "tests/vectors/book.txt", NULL));
  const char *folders[] = {getenv("BOOKS") ? getenv("BOOKS") : "../.build/books", "../.build/more"};
  int32_t found = 0;
  for (AzaStr rest = aza_all(&list), line; (line = aza_split(&rest, AZA_STR("\n"))).length;) {
    AzaStr name = aza_split(&line, AZA_STR(" "));
    for (int k = 0; k < 2; k++) {
      char path[1024];
      snprintf(path, sizeof path, "%s/%.*s.epub", folders[k], AZA_ARG(name));
      if (!aza_exists(path)) continue;
      AzaBuf is = {0};
      char hash[17];
      found++;
      add_book(&is, path, name, 0);
      snprintf(hash, sizeof hash, "%llx", fnv(FNV, aza_all(&is)));
      if (!aza_same(aza_str(hash), line)) {
        snprintf(path, sizeof path, "/tmp/read-book-%.*s.txt", AZA_ARG(name));
        aza_write_file(path, aza_all(&is), NULL);
        fprintf(stderr, "%.*s reads otherwise: %s\n", AZA_ARG(name), path);
      }
      CHECK_STR(line, hash);
      aza_free(&is);
    }
  }
  printf("%d invented books\n", found);
  aza_free(&list);
}

#define CONTAINER "<container><rootfiles><rootfile full-path=\"in/b.opf\"/></rootfiles></container>"
#define PAGE(head, body) "<html xmlns=\"http://www.w3.org/1999/xhtml\"><head>" head "</head><body>" body "</body></html>"
typedef struct { const char *path, *text; } Text;

static const ReadEpub *opened(const Text *files, AzaError *error) {
  ZipMade z = {0};
  for (; files->path; files++) zip_text(&z, files->path, files->text);
  zip_end(&z, false, "");
  const char *path = zip_file(aza_all(&z.out));
  const ReadEpub *book = read_epub(path, error);
  unlink(path);
  zip_free(&z);
  return book;
}

static void refuses(void) {
  AzaError why = {0};
  CHECK(!read_epub("/tmp/there/is/none.epub", &why) && why.problem == AZA_MISSING);
  why = (AzaError){0};
  CHECK(!opened((Text[]){{"a", "b"}, {0}}, &why));
  CHECK_STR(aza_str(why.message), "This file isn't an EPUB Read can open.");
  why = (AzaError){0};
  CHECK(!opened((Text[]){{"META-INF/container.xml", CONTAINER}, {"in/b.opf",
      "<package><manifest><item id=\"a\" href=\"a\"/></manifest><spine><itemref idref=\"a\"/></spine></package>"}, {0}}, &why));
  CHECK_STR(aza_str(why.message), "This file isn't an EPUB Read can open.");
  static const struct { const char *path, *how; bool open; } LOCKS[] = {
    {"in/a.xhtml", "http://www.w3.org/2001/04/xmlenc#aes128-cbc", false}, {"in/a.HTML", "x", false}, {"in/b.opf", "x", false}, {"in/p.png", "x", true}, {"in/f.ttf",
    "http://www.idpf.org/2008/embedding", true}, {"in/a.xhtml", "http://www.idpf.org/2008/embedding", true},
  };
  for (size_t k = 0; k < sizeof LOCKS / sizeof *LOCKS; k++) {
    AzaBuf list = {0};
    aza_add_format(&list, "<encryption><EncryptedData><EncryptionMethod Algorithm=\"%s\"/><CipherData><CipherReference URI=\"%s\"/></CipherData></EncryptedData></encryption>",
        LOCKS[k].how, LOCKS[k].path);
    why = (AzaError){0};
    const ReadEpub *book = opened((Text[]){{"META-INF/container.xml", CONTAINER}, {"META-INF/encryption.xml", list.at}, {"in/a.xhtml", PAGE("", "x")},
      {"in/b.opf", "<package><manifest><item id=\"a\" href=\"a.xhtml\"/></manifest><spine><itemref idref=\"a\"/></spine></package>"}, {0}}, &why);
    CHECK((book != NULL) == LOCKS[k].open);
    if (!LOCKS[k].open) CHECK_STR(aza_str(why.message), "This book is copy-protected (DRM), so Read can't open it.");
    aza_snap_drop(book);
    aza_free(&list);
  }
}

static void details(void) {
  AzaError why = {0};
  const ReadEpub *b = opened((Text[]){
    {"META-INF/container.xml", CONTAINER},
    {"in/b.opf", "<package unique-identifier=\"u\"><metadata><dc-metadata><dc:Title>Old</dc:Title><dc:Creator>One</dc:Creator><dc:Creator role=\"aut\">Two</dc:Creator><dc:Creator role=\"trl\">Three</dc:Creator>"
      "<dc:Identifier>a</dc:Identifier><dc:Identifier id=\"u\"> b </dc:Identifier></dc-metadata><meta property=\"rendition:layout\">pre-paginated</meta></metadata>"
      "<manifest><item id=\"n\" href=\"t/nav.xhtml\" properties=\"scripted nav\"/><item id=\"a\" href=\"t/a.xhtml\" media-type=\"application/xhtml+xml\"/><item id=\"b\" href=\"t/B%20b.xhtml\"/><item id=\"c\" href=\"c.svg\" media-type=\"image/svg+xml\" properties=\"cover-image\"/></manifest>"
      "<spine><itemref idref=\"n\" linear=\"no\"/><itemref idref=\"a\"/><itemref idref=\"gone\"/><itemref idref=\"b\"/></spine></package>"},
    {"in/t/nav.xhtml", PAGE("",
    "<nav epub:type=\"landmarks\"><ol><li><a href=\"a.xhtml\">No</a></li></ol></nav><nav epub:type=\"toc\"><ol><li><a href=\"a.xhtml\">A <b>line</b></a><ol><li><span>Head</span><ol><li><a href=\"b b.xhtml#x\">B</a></li></ol></li></ol></li>"
      "<li><a href=\"else.xhtml\">Gone</a></li><li><a href=\"a.xhtml#100%\">Back</a></li></ol></nav>")},
    {"in/t/a.xhtml", PAGE("", "a")}, {"in/t/B b.xhtml", PAGE("", "b")}, {"in/c.svg", "<svg/>"}, {0}}, &why);
  CHECK(b);
  if (!b) return;
  CHECK_STR(b->title, "Old");
  CHECK(b->author_count == 2 && aza_same(b->authors[1], AZA_STR("Two")));
  CHECK_STR(b->identifier, "b");
  CHECK_STR(b->cover, "in/c.svg");
  CHECK(!b->language.at && b->fixed && !b->right_to_left && !b->incomplete);
  CHECK_INT(b->part_count, 3);
  CHECK(b->first == 1 && b->last == 2 && b->starts[0] == 0 && b->starts[3] == 1);
  CHECK_INT(b->content_count, 3);
  if (b->content_count == 3) {
    CHECK_STR(b->contents[0].title, "A line");
    CHECK(b->contents[0].level == 0 && b->contents[1].level == 2 && b->contents[1].part == 2 && b->contents[2].part == 1);
    CHECK_STR(b->contents[1].fragment, "x");
    CHECK_STR(b->contents[2].fragment, "100%");
  }
  CHECK(read_epub_entry(b, 0) == -1 && read_epub_entry(b, 1) == 2 && read_epub_entry(b, 2) == 2 && read_epub_entry(b, 3) == -1 && read_epub_entry(b, -1) == -1);
  CHECK(read_epub_part(b, AZA_STR("in/t/b b.xhtml")) == 2 && read_epub_part(b, AZA_STR("in/t/B%20b.xhtml")) == 2 && read_epub_part(b, AZA_STR("in/c.svg")) == -1 &&
      read_epub_part(b, AZA_STR("x")) == -1);
  CHECK_STR(read_epub_type(b, AZA_STR("in/c.svg")), "image/svg+xml");
  CHECK(!read_epub_markup(b, 3) && !read_epub_markup(b, -1));
  aza_snap_drop(b);
}

static void sheets(void) {
  AzaError why = {0};
  const ReadEpub *b = opened((Text[]){{"META-INF/container.xml", CONTAINER}, {"in/b.opf",
      "<package><manifest><item id=\"a\" href=\"a.xhtml\"/></manifest><spine><itemref idref=\"a\"/></spine></package>"},
    {"in/a.xhtml", PAGE("<link rel=\"stylesheet\" href=\"s/1.css\"/>", "<p>x</p>")}, {"in/s/1.css",
    "@import \"../2.css\"; @import url(3.css); @import '4.css' print; p { text-indent: 1em }"},
    {"in/2.css", "@import 's/1.css'; p { text-indent: 2em; font-weight: bold } @font-face { font-family: F; src: url(f.ttf) }"}, {"in/s/3.css", "p { font-weight: normal }"},
    {"in/s/4.css", "p { font-style: italic }"}, {0}}, &why);
  CHECK(b);
  const ReadMarkup *m = read_epub_markup(b, 0);
  ReadSheet *sheet = sheet_of(b, m, AZA_STR("in"), true);
  CssMemory *memory = css_memory_new(sheet, m);
  const CssDeclared *d = css_declared(memory, read_first(m, 0, "p"));
  CHECK(d->is[CSS_INDENT].number == 1 && d->is[CSS_WEIGHT].word == CSS_NORMAL && d->is[CSS_STYLE].kind == CSS_UNSET);
  const CssFace *faces;
  CHECK_INT(css_faces(sheet, &faces), 1);
  CHECK_STR(faces[0].path, "in/f.ttf");
  css_memory_free(memory), aza_snap_drop(sheet), aza_snap_drop(m), aza_snap_drop(b);
}

static void paths(void) {
  static const char *const CASES[][4] = {
    {"a.xhtml", "", "a.xhtml", ""}, {"a.xhtml#b", "in/t", "in/t/a.xhtml", "b"}, {"../a%20b.xhtml?q#c%C3%A9", "in/t", "in/a b.xhtml", "cé"}, {"/a", "in", "a", ""},
    {"../../../a",
    "in/t", "a", ""}, {"./x/./../y//z", "in", "in/y/z", ""}, {"#only", "in", "", "only"}, {"", "in", "", ""}, {"100%.html#", "", "100%.html", ""},
    {"%FF", "", "%FF", ""}, {"a/..", "", "", ""}, {"..", "in/t", "in", ""}, {"?x", "in", "",
    ""},
  };
  AzaArena arena = {0};
  for (size_t k = 0; k < sizeof CASES / sizeof *CASES; k++) {
    AzaStr path, fragment;
    read_resolve(&arena, aza_str(CASES[k][0]), aza_str(CASES[k][1]), &path, &fragment);
    CHECK_STR(path, CASES[k][2]);
    CHECK_STR(fragment, CASES[k][3]);
    CHECK((fragment.at != NULL) == (*CASES[k][3] != 0));
  }
  CHECK_STR(read_folder(AZA_STR("a/b/c")), "a/b");
  CHECK_STR(read_folder(AZA_STR("c")), "");
  aza_arena_free(&arena);
}

// A chapter some of whose bytes are damaged reads as far as it goes.
static void hurt(void) {
  const char *books = getenv("BOOKS") ? getenv("BOOKS") : "../.build/books";
  char from[1024];
  snprintf(from, sizeof from, "%s/damaged-chapter.epub", books);
  if (!aza_exists(from)) return;
  AzaError error = {0};
  const ReadEpub *b = read_epub(from, &error);
  CHECK(b);
  for (int32_t k = 0; b && k < b->part_count; k++) {
    const ReadMarkup *m = read_epub_markup(b, k);
    CHECK(m && m->length > 0);
    aza_snap_drop(m);
  }
  aza_snap_drop(b);
}

// The files that describe a book, damaged anyhow; and a book with much of everything.
static void survives_damage(void) {
  const char *opf = "<package unique-identifier=\"u\"><metadata><dc:title id=\"t\">T</dc:title><meta refines=\"#t\" property=\"title-type\">main</meta><dc:creator id=\"c\">C</dc:creator><dc:identifier id=\"u\">urn:uuid:12345678901234567890123456789012</dc:identifier><meta name=\"cover\" content=\"p\"/></metadata>"
                    "<manifest><item id=\"n\" href=\"nav.xhtml\" properties=\"nav\"/><item id=\"a\" href=\"a.xhtml\"/><item id=\"p\" href=\"p.png\" media-type=\"image/png\"/><item id=\"x\" href=\"x.ncx\"/></manifest><spine toc=\"x\"><itemref idref=\"a\"/><itemref idref=\"n\"/></spine><guide><reference type=\"cover\" href=\"a.xhtml\"/></guide></package>";
  const char *nav = PAGE("", "<nav epub:type=\"toc\"><ol><li><a href=\"a.xhtml\">A</a><ol><li><a href=\"nav.xhtml#b\">B</a></li></ol></li></ol></nav>"),
      *ncx = "<ncx><navMap><navPoint><navLabel><text>A</text></navLabel><content src=\"a.xhtml\"/></navPoint></navMap></ncx>";
  const char *lock = "<encryption><EncryptedData><EncryptionMethod Algorithm=\"http://ns.adobe.com/pdf/enc#RC\"/><CipherData><CipherReference URI=\"in/a.xhtml\"/></CipherData></EncryptedData></encryption>";
  const char *page = PAGE("<title>T</title>", "<h1>H</h1><img src=\"p.png\"/>");
  for (uint64_t n = getenv("FUZZ") ? strtoull(getenv("FUZZ"), NULL, 10) : 512; n--;) {
    char *texts[] = {aza_text(aza_str(opf)), aza_text(aza_str(nav)), aza_text(aza_str(ncx)), aza_text(aza_str(lock)), aza_text(aza_str(page))};
    for (uint64_t k = zip_random(8); k--;) {
      char *text = texts[zip_random(5)];
      size_t length = strlen(text), at = zip_random(length), to = zip_random(length), many = zip_random(20);
      if (many > length - (at > to ? at : to)) continue;
      if (zip_random(2)) memmove(text + to, text + at, many);
      else text[at] = "<>\"/#.%a "[zip_random(9)];
    }
    const ReadEpub *b = opened((Text[]){{"META-INF/container.xml", CONTAINER}, {"META-INF/encryption.xml", texts[3]}, {"in/b.opf", texts[0]}, {"in/nav.xhtml", texts[1]},
        {"in/x.ncx", texts[2]}, {"in/a.xhtml", texts[4]}, {"in/p.png", "p"}, {0}}, NULL);
    for (int32_t k = 0; b && k < b->part_count; k++) {
      aza_snap_drop(read_epub_markup(b, k));
      CHECK(read_epub_entry(b, k) < b->content_count);
    }
    aza_snap_drop(b);
    for (int k = 0; k < 5; k++) free(texts[k]);
    aza_checks++;
  }
  AzaBuf big = {0}, many = {0};
  aza_add_text(&big, "<package><metadata>");
  for (int k = 0; k < 1 << 14; k++) aza_add_format(&big, "<dc:creator id=\"c%d\">x</dc:creator><meta refines=\"#c%d\" property=\"role\">aut</meta>", k, k);
  aza_add_text(&big, "</metadata><manifest><item id=\"a\" href=\"a.xhtml\"/></manifest><spine>");
  for (int k = 0; k < 1 << 14; k++) aza_add_text(&big, "<itemref idref=\"a\"/>");
  aza_add_text(&big, "</spine></package>");
  for (int k = 0; k < 1 << 14; k++) aza_add_text(&many, "<EncryptedData>");
  const ReadEpub *b = opened((Text[]){{"META-INF/container.xml", CONTAINER}, {"META-INF/encryption.xml", many.at}, {"in/b.opf", big.at}, {"in/a.xhtml", page}, {0}}, NULL);
  CHECK(b && b->part_count == 1 << 14 && b->author_count == 1 << 14);
  aza_snap_drop(b);
  aza_free(&big), aza_free(&many);
}

int main(void) {
  RUN(refuses);
  RUN(details);
  RUN(sheets);
  RUN(paths);
  RUN(hurt);
  RUN(survives_damage);
  RUN(as_before);
  return DONE();
}
