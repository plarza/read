// Opening books and what is read of them, against what the system brings: `make bench-book PARTS=book`, with BOOKS=<folder> for other books than the invented ones.
#include <compression.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <zlib.h>

#include "../book/css.h"
#include "../book/epub.h"

static double now(void) { return (double)clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID) / 1e6; }
// The least of many, in milliseconds of this thread.
#define LEAST(out, times, ...)                                     \
  do {                                                             \
    out = 1e9;                                                     \
    for (int t_ = 0; t_ < (times); t_++) {                         \
      double since_ = now();                                       \
      __VA_ARGS__;                                                 \
      double took_ = now() - since_;                               \
      if (took_ < out) out = took_;                                \
    }                                                              \
  } while (0)

static const char *books;
static typeof(compression_decode_buffer) *decode;               // the system's; nothing else here is linked with it
static const char *path_of(const char *name) {
  static char path[1024];
  snprintf(path, sizeof path, "%s/%s.epub", books, name);
  return path;
}

typedef struct { AzaStr packed; size_t size; } Piece;

static void unpacking(const char *name) {
  const char *path = path_of(name);
  AzaBuf file = {0};
  if (!aza_read_file(&file, path, NULL)) return;
  const ReadZip *zip = read_zip_open(path, NULL);
  const ReadZipEntry *entries;
  int32_t count = read_zip_entries(zip, &entries), pieces = 0;
  Piece *all = AZA_ARRAY(Piece, (size_t)count);
  size_t total = 0;
  const char *at = file.at;
  // The entries stand one after another in these.
  for (int32_t k = 0; k < count; k++) {
    size_t start = 30 + (size_t)aza_le16(at + 26) + aza_le16(at + 28), packed = aza_le32(at + 18);
    if (aza_le16(at + 8) == 8) all[pieces++] = (Piece){aza_bytes(at + start, packed), aza_le32(at + 22)}, total += aza_le32(at + 22);
    at += start + packed;
  }
  AzaBuf out = {0};
  uint8_t *room = malloc(1 << 24);
  double ours, zlibs, apples;
  LEAST(ours, 32, for (int32_t k = 0; k < pieces; k++) { aza_clear(&out); if (!read_inflate(all[k].packed, all[k].size, &out)) abort(); });
  LEAST(zlibs, 32, for (int32_t k = 0; k < pieces; k++) {
    z_stream z = {.next_in = (Bytef *)all[k].packed.at, .avail_in = (uInt)all[k].packed.length, .next_out = room, .avail_out = 1 << 24};
    inflateInit2(&z, -15);
    if (inflate(&z, Z_FINISH) != Z_STREAM_END) abort();
    inflateEnd(&z);
  });
  LEAST(apples, 32, for (int32_t k = 0; k < pieces; k++) if (decode(room, all[k].size, (const uint8_t *)all[k].packed.at, all[k].packed.length, NULL, COMPRESSION_ZLIB)
      != all[k].size) abort());
  printf("%-10s %5d files, %6zu KB each: inflate %7.3f ms (%5.0f MB/s)   zlib %7.3f (%.2f x)   Compression %7.3f (%.2f x)\n", name, pieces, total / (size_t)pieces / 1024, ours,
      (double)total / ours / 1e3,
         zlibs, zlibs / ours, apples, apples / ours);
  free(all), free(room), aza_free(&out), aza_free(&file);
  aza_snap_drop(zip);
}

// Opening it, reading the sheets of every chapter, and asking them about every element.
static void opening(const char *name) {
  double open, sheets = 0, asking = 0;
  int64_t elements = 0;
  LEAST(open, 32, aza_snap_drop(read_epub(path_of(name), NULL)));
  const ReadEpub *book = read_epub(path_of(name), NULL);
  AzaArena arena = {0};
  for (int32_t k = 0; k < book->part_count; k++) {
    const ReadMarkup *m = read_epub_markup(book, k);
    if (!m) continue;
    double read, ask;
    ReadSheet *sheet = NULL;
    LEAST(read, 4, {
      aza_snap_drop(sheet);
      sheet = read_sheet_new(book->names);
      int32_t head = read_first(m, 0, "head");
      for (int32_t n = head < 0 ? -1 : read_first(m, head, "link"); n >= 0; n = read_after(m, head, n, "link")) {
        AzaStr path, fragment;
        read_resolve(&arena, read_attribute(m, n, "href"), read_folder(book->parts[k].path), &path, &fragment);
        read_epub_sheet(book, path, sheet);
      }
    });
    LEAST(ask, 4, {
      CssMemory *memory = css_memory_new(sheet, m);
      for (int32_t n = 0; n < m->count; n++) css_declared(memory, n);
      css_memory_free(memory);
    });
    for (int32_t n = 0; n < m->count; n++) elements += read_is_element(m, n);
    sheets += read, asking += ask;
    aza_snap_drop(sheet);
    aza_snap_drop(m);
  }
  aza_arena_free(&arena);
  aza_snap_drop(book);
  printf("%-10s open %6.3f ms   sheets %7.2f ms   asking %7.2f ms for %lld elements\n", name, open, sheets, asking, elements);
}

int main(void) {
  decode = dlsym(dlopen("/usr/lib/libcompression.dylib", RTLD_NOW), "compression_decode_buffer");
  books = getenv("BOOKS") ? getenv("BOOKS") : "../.build/books";
  static const char *NAMES[] = {"novel", "long", "onefile", "many", "css", "japanese", "arabic", "mixed"};
  for (size_t k = 0; k < sizeof NAMES / sizeof *NAMES; k++) unpacking(NAMES[k]);
  static const char *OPENED[] = {"novel", "many", "css", "pictures", "mixed", "onefile", "japanese"};
  for (size_t k = 0; k < sizeof OPENED / sizeof *OPENED; k++) opening(OPENED[k]);
}
