// Invented books and libraries for the tests here: an EPUB as a file, a library opened over a folder of its own, and all a snapshot says, as text.
#pragma once
#include "library/library_inside.h"

#include "base/unicode.h"

#include <stdarg.h>
#include <unistd.h>
#include <zlib.h>

#include "tests/test.h"

static char test_folder[256];
static inline const char *test_path(const char *format, ...) {   // good until the 16th after it
  static char paths[16][512];
  static int turn;
  char *path = paths[turn++ % 16];
  int length = snprintf(path, 512, "%s/", test_folder);
  va_list args;
  va_start(args, format);
  vsnprintf(path + length, 512 - (size_t)length, format, args);
  va_end(args);
  return path;
}
static inline bool test_begin(void) {
  snprintf(test_folder, sizeof test_folder, "%s/read-library-XXXXXX", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp");
  return mkdtemp(test_folder) != NULL;
}

// ---- a book as a file: a zip of what nobody packed

typedef struct { AzaBuf all, end; uint32_t count; } TestZip;
static inline void put16(AzaBuf *b, uint32_t n) { aza_add(b, aza_bytes(&(uint16_t){(uint16_t)n}, 2)); }
static inline void put32(AzaBuf *b, uint32_t n) { aza_add(b, aza_bytes(&n, 4)); }
static inline void zip_put(TestZip *z, const char *name, AzaStr bytes) {
  uint32_t at = (uint32_t)z->all.length, sum = (uint32_t)crc32(0, (const Bytef *)bytes.at, (uInt)bytes.length), size = (uint32_t)bytes.length, length = (uint32_t)strlen(name);
  put32(&z->all, 0x04034b50), put16(&z->all, 20), put16(&z->all, 0x800), put16(&z->all, 0), put32(&z->all, 0x5c21), put32(&z->all, sum), put32(&z->all, size), put32(&z->all, size), put16(&z->all, length), put16(&z->all, 0);
  aza_add_text(&z->all, name);
  aza_add(&z->all, bytes);
  put32(&z->end, 0x02014b50), put16(&z->end, 20), put16(&z->end, 20), put16(&z->end, 0x800), put16(&z->end, 0), put32(&z->end, 0x5c21), put32(&z->end, sum), put32(&z->end, size), put32(&z->end, size);
  put16(&z->end, length), put16(&z->end, 0), put16(&z->end, 0), put16(&z->end, 0), put16(&z->end, 0), put32(&z->end, 0), put32(&z->end, at);
  aza_add_text(&z->end, name);
  z->count++;
}

static inline void png_chunk(AzaBuf *out, const char *kind, AzaStr data) {
  uint8_t n[4];
  aza_put_be32(n, (uint32_t)data.length);
  aza_add(out, aza_bytes(n, 4));
  size_t from = out->length;
  aza_add_text(out, kind);
  aza_add(out, data);
  aza_put_be32(n, (uint32_t)crc32(0, (const Bytef *)out->at + from, (uInt)(out->length - from)));
  aza_add(out, aza_bytes(n, 4));
}
static inline void test_png(AzaBuf *out, uint32_t w, uint32_t h, uint8_t shade) {
  uint8_t head[13] = {0};
  aza_put_be32(head, w), aza_put_be32(head + 4, h);
  head[8] = 8;                                                  // grey
  size_t size = (size_t)(w + 1) * h;
  uint8_t *rows = aza_alloc(size);
  for (uint32_t y = 0; y < h; y++) for (uint32_t x = 1; x <= w; x++) rows[(size_t)y * (w + 1) + x] = (uint8_t)(shade + x);
  uLongf packed = compressBound(size);
  uint8_t *bytes = aza_alloc(packed);
  compress(bytes, &packed, rows, size);
  aza_add(out, aza_bytes("\x89PNG\r\n\x1a\n", 8));
  png_chunk(out, "IHDR", aza_bytes(head, 13));
  png_chunk(out, "IDAT", aza_bytes(bytes, packed));
  png_chunk(out, "IEND", AZA_STR(""));
  free(rows);
  free(bytes);
}

typedef struct { const char *title, *author, *language; const char *const *chapters; int32_t count; bool cover; } TestBook;
static inline void test_book(const char *path, TestBook b) {
  TestZip z = {0};
  AzaBuf text = {0}, png = {0};
  zip_put(&z, "mimetype", AZA_STR("application/epub+zip"));
  zip_put(&z, "META-INF/container.xml", AZA_STR("<?xml version=\"1.0\"?><container version=\"1.0\" xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\"><rootfiles><rootfile full-path=\"book.opf\" media-type=\"application/oebps-package+xml\"/></rootfiles></container>"));
  aza_add_format(&text, "<?xml version=\"1.0\"?><package xmlns=\"http://www.idpf.org/2007/opf\" version=\"3.0\" unique-identifier=\"id\"><metadata xmlns:dc=\"http://purl.org/dc/elements/1.1/\">"
                 "<dc:identifier id=\"id\">%s</dc:identifier><dc:title>%s</dc:title><dc:creator>%s</dc:creator><dc:language>%s</dc:language></metadata><manifest>", b.title, b.title, b.author, b.language);
  if (b.cover) aza_add_text(&text, "<item id=\"cover\" href=\"cover.png\" media-type=\"image/png\" properties=\"cover-image\"/>");
  for (int32_t i = 0; i < b.count; i++) aza_add_format(&text, "<item id=\"c%d\" href=\"c%d.xhtml\" media-type=\"application/xhtml+xml\"/>", i, i);
  aza_add_text(&text, "</manifest><spine>");
  for (int32_t i = 0; i < b.count; i++) aza_add_format(&text, "<itemref idref=\"c%d\"/>", i);
  aza_add_text(&text, "</spine></package>");
  zip_put(&z, "book.opf", aza_all(&text));
  if (b.cover) test_png(&png, 60, 90, (uint8_t)strlen(b.title)), zip_put(&z, "cover.png", aza_all(&png));
  for (int32_t i = 0; i < b.count; i++) {
    char name[32];
    snprintf(name, sizeof name, "c%d.xhtml", i);
    aza_clear(&text);
    aza_add_format(&text, "<?xml version=\"1.0\" encoding=\"utf-8\"?><html xmlns=\"http://www.w3.org/1999/xhtml\"><head><title>%s</title></head><body><p>%s</p></body></html>", b.title, b.chapters[i]);
    zip_put(&z, name, aza_all(&text));
  }
  uint32_t at = (uint32_t)z.all.length, size = (uint32_t)z.end.length;
  aza_add(&z.all, aza_all(&z.end));
  put32(&z.all, 0x06054b50), put32(&z.all, 0), put16(&z.all, z.count), put16(&z.all, z.count), put32(&z.all, size), put32(&z.all, at), put16(&z.all, 0);
  CHECK(aza_write_file(path, aza_all(&z.all), NULL));
  aza_free(&z.all), aza_free(&z.end), aza_free(&text), aza_free(&png);
}

// ---- a library

static inline ReadLibrary *test_library(const char *name, void (*changed)(void *), void (*moved)(void *, const char *), void *context) {
  return read_library_open(&(ReadLibraryOptions){.folder = test_path("%s", name), .caches = test_path("%s-caches", name), .testing = true, .phone = true, .changed = changed, .moved = moved, .context = context});
}

static inline void test_describe_book(const ReadBook *b, const ReadShelves *s, AzaBuf *out) {
  aza_add_format(out, "%s %s %lld %lld read %lld|%s|%s|%s|%s|%d|%.17g %d|", b->id, b->format == READ_PDF_FILE ? "pdf" : "epub", b->size, b->added, b->read, b->title, b->author, b->language ? b->language : "-",
                 b->cover ? b->cover : "-", b->finished, b->progress, b->started);
  aza_add_format(out, "%s|%s\n", b->placed ? b->anchor : "-", b->chapter ? b->chapter : "-");
  for (int k = 0; k < 2; k++) {
    const ReadMarked *all = k ? b->bookmarks : b->highlights;
    for (int32_t i = 0; i < (k ? b->bookmark_count : b->highlight_count); i++) {
      aza_add_format(out, "  %s %s %s|%s|%.17g %lld %d\n", k ? "bookmark" : "highlight", all[i].id, all[i].anchor.at, all[i].text.at, all[i].progress, all[i].made, k ? 0 : (int)all[i].tint);
    }
  }
  for (int32_t i = 0; i < b->shelf_count; i++) aza_add_format(out, "  on %s\n", s->shelves[b->shelves[i]].name);
}
static inline void test_describe(ReadLibrary *l, AzaBuf *out) {
  const ReadShelves *s = read_library(l);
  aza_clear(out);
  aza_add_text(out, "");
  for (int32_t i = 0; i < s->count; i++) test_describe_book(&s->books[i], s, out);
  for (int32_t i = 0; i < s->shelf_count; i++) aza_add_format(out, "shelf %s|%s|%lld %d\n", s->shelves[i].id, s->shelves[i].name, s->shelves[i].made, s->shelves[i].count);
  aza_snap_drop(s);
}

typedef struct { AzaSignal *signal; char id[65]; AzaError error; } TestDone;
static inline void test_done(void *context, const char *id, const AzaError *error) {
  TestDone *d = context;
  strlcpy(d->id, id ? id : "", sizeof d->id);
  if (error) d->error = *error;
  aza_raise(d->signal);
}
static inline TestDone test_add(ReadLibrary *l, const char *path) {
  TestDone d = {.signal = aza_signal_new()};
  read_add(l, path, test_done, &d);
  CHECK(aza_wait(d.signal, NULL, 60000));
  aza_signal_free(d.signal);
  return d;
}

// Until it's so, as long as it may take on a machine with its hands full.
#define UNTIL(what)                                                                                     \
  do {                                                                                                  \
    uint64_t until_ = aza_ticks_ms() + 60000;                                                           \
    while (!(what) && aza_ticks_ms() < until_) aza_sleep(NULL, 4);                                      \
    CHECK(what);                                                                                        \
  } while (0)
