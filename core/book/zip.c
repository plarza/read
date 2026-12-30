#include "zip.h"

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include "base/unicode.h"
#include "inside.h"

enum { LOCAL = 0x04034b50, CENTRAL = 0x02014b50, AFTER = 0x08074b50, LAST = 0x06054b50, LAST_64 = 0x06064b50, POINTER_64 = 0x07064b50 };
enum { STORED = 0, DEFLATED = 8 };
enum { DENSEST = 1032 };             // deflate can't pack more bytes than this into one
enum { LARGEST = 1 << 28 };          // nothing a book packs unpacks to more: a file that would isn't unpacked
enum { UNKNOWN = 0xffffffff };       // the size is somewhere else

typedef struct {
  uint64_t header;                   // where in the file
  uint16_t method;
  bool locked;                       // encrypted
  bool loose;                        // its size isn't known: it is read as far as it goes
} Place;

struct ReadZip {
  const uint8_t *at;
  size_t length;
  AZA_LIST(ReadZipEntry) entries;
  AZA_LIST(Place) places;            // beside `entries`
  ReadTable table;                   // by its name whatever its case
  uint64_t seed;
  bool salvaged;
};

// Little-endian numbers in the file; past its end they are 0.
static bool within(const ReadZip *z, uint64_t at, uint64_t length) { return at <= z->length && length <= z->length - at; }
static uint32_t two(const ReadZip *z, uint64_t at) { return within(z, at, 2) ? aza_le16(z->at + at) : 0; }
static uint32_t four(const ReadZip *z, uint64_t at) { return within(z, at, 4) ? aza_le32(z->at + at) : 0; }
static uint64_t eight(const ReadZip *z, uint64_t at) { return within(z, at, 8) ? aza_le64(z->at + at) : 0; }

// ---- names ----------------------------------------------------------------------------------------

// A name as everything that means the same is written: small letters, accents apart from them, and slashes one way.
static void fold(AzaBuf *out, AzaStr name) {
  aza_clear(out);
  aza_room(out, name.length);
  while (name.length) {
    uint8_t c = (uint8_t)*name.at;
    if (c < 0x80) {
      aza_room(out, 1);
      out->at[out->length++] = (char)(c >= 'A' && c <= 'Z' ? c | 0x20 : c == '\\' ? '/' : c);
      name.at++, name.length--;
      continue;
    }
    uint32_t small[3], apart[18];
    size_t count = aza_lower(aza_take_char(&name), small);
    for (size_t k = 0; k < count; k++) {
      size_t pieces = aza_decompose(small[k], apart);
      for (size_t p = 0; p < pieces; p++) aza_add_char(out, apart[p]);
    }
  }
}

bool read_unescape(AzaBuf *out, AzaStr s) {
  aza_clear(out);
  aza_room(out, s.length);
  for (size_t k = 0; k < s.length; k++) {
    uint8_t byte = (uint8_t)s.at[k];
    if (byte == '%') {
      if (s.length - k < 3 || !aza_from_hex((AzaStr){s.at + k + 1, 2}, &byte, 1)) return false;
      k += 2;
    }
    aza_add_byte(out, byte);
  }
  return aza_is_utf8(aza_all(out));
}

static int32_t find(const ReadZip *z, AzaStr path) {
  AzaBuf folded = {0}, plain = {0}, other = {0};
  int32_t found = -1;
  bool escaped = path.length && memchr(path.at, '%', path.length) && read_unescape(&plain, path);
  // As it is written, then with its escapes undone; then the last one that only differs in its case.
  for (int turn = 0; turn < (escaped ? 2 : 1) && found < 0; turn++) {
    AzaStr name = turn ? aza_all(&plain) : path;
    fold(&folded, name);
    uint32_t at = 0;
    uint64_t hash = read_hash(z->seed, aza_all(&folded));
    int32_t alike = -1;
    for (int32_t k; (k = read_table_next(&z->table, hash, &at)) >= 0;) {
      if (aza_same(z->entries.items[k].path, name)) { found = k; break; }
      if (turn == 0 && escaped) continue;
      fold(&other, z->entries.items[k].path);
      if (aza_same(aza_all(&other), aza_all(&folded))) alike = k;
    }
    if (found < 0) found = alike;
  }
  aza_free(&folded), aza_free(&plain), aza_free(&other);
  return found;
}

const ReadZipEntry *read_zip_find(const ReadZip *zip, AzaStr path) {
  int32_t k = find(zip, path);
  return k < 0 ? NULL : &zip->entries.items[k];
}

int32_t read_zip_entries(const ReadZip *zip, const ReadZipEntry **out) {
  *out = zip->entries.items;
  return (int32_t)zip->entries.count;
}

bool read_zip_salvaged(const ReadZip *zip) { return zip->salvaged; }

// ---- finding the entries --------------------------------------------------------------------------

static void add(ReadZip *z, AzaBuf *folded, ReadZipEntry e, Place p) {
  if (!e.path.length || e.path.at[e.path.length - 1] == '/' || z->entries.count >= INT32_MAX) return;
  fold(folded, e.path);
  uint64_t hash = read_hash(z->seed, aza_all(folded));
  uint32_t at = 0;
  // Of two with one name, the first.
  for (int32_t k; (k = read_table_next(&z->table, hash, &at)) >= 0;) if (aza_same(z->entries.items[k].path, e.path)) return;
  if (p.method == STORED) e.size = e.packed;
  // A size that can't be. The header in front of the data may know better; else what text mostly comes to stands for it.
  if (p.method == DEFLATED && !p.loose && (e.size / DENSEST > e.packed || (e.size == 0 && e.packed > 2))) {
    p.loose = true;
    e.size = four(z, p.header) == LOCAL ? four(z, p.header + 22) : 0;
    if (e.size == 0 || e.size / DENSEST > e.packed) e.size = e.packed <= UINT64_MAX / 4 ? e.packed * 4 : e.packed;
  }
  read_table_put(&z->table, hash, (int32_t)z->entries.count);
  AZA_PUSH(&z->entries, e);
  AZA_PUSH(&z->places, p);
}

// Zip64: what is too large for a header is in its extra field.
static void widen(const ReadZip *z, uint64_t at, uint64_t length, uint64_t *size, uint64_t *packed, uint64_t *header) {
  if (*size != UNKNOWN && *packed != UNKNOWN && (!header || *header != UNKNOWN)) return;
  for (uint64_t end = at + length; at + 4 <= end; at += 4 + two(z, at + 2)) {
    if (two(z, at) != 1) continue;
    uint64_t k = at + 4;
    if (*size == UNKNOWN) *size = eight(z, k), k += 8;
    if (*packed == UNKNOWN) *packed = eight(z, k), k += 8;
    if (header && *header == UNKNOWN) *header = eight(z, k);
    return;
  }
}

// True: it was there, and whole.
static bool directory(ReadZip *z, AzaBuf *folded) {
  // The end record is the last thing in the file, before a comment of at most 64 KB.
  for (uint64_t end = z->length - 22, least = z->length > 22 + UINT16_MAX ? z->length - 22 - UINT16_MAX : 0;; end--) {
    if (four(z, end) == LAST) {
      uint64_t at = four(z, end + 16), size = four(z, end + 12), count = two(z, end + 10), before = end, shift = 0;
      if (end >= 20 && four(z, end - 20) == POINTER_64) {
        uint64_t record = eight(z, end - 12);
        if (four(z, record) == LAST_64) count = eight(z, record + 32), size = eight(z, record + 40), at = eight(z, record + 48), before = record;
      }
      // Something was put in front of the archive: all its places are off by that much.
      if (four(z, at) != CENTRAL && size <= before && four(z, before - size) == CENTRAL && before - size > at) shift = before - size - at, at = before - size;
      uint64_t seen = 0;
      while (four(z, at) == CENTRAL) {
        uint32_t name = two(z, at + 28), extra = two(z, at + 30), comment = two(z, at + 32);
        if (!within(z, at, 46 + (uint64_t)name + extra)) break;
        ReadZipEntry e = {.path = aza_bytes(z->at + at + 46, name), .crc = four(z, at + 16), .packed = four(z, at + 20), .size = four(z, at + 24)};
        Place p = {.header = four(z, at + 42), .method = (uint16_t)two(z, at + 10), .locked = two(z, at + 8) & 1};
        widen(z, at + 46 + name, extra, &e.size, &e.packed, &p.header);
        if (p.header <= z->length) p.header += shift;
        add(z, folded, e, p);
        at += 46 + (uint64_t)name + extra + comment;
        seen++;
      }
      if (z->entries.count) return seen >= count;
    }
    if (end <= least) return false;
  }
}

// Where `mark` comes next, or the file's end.
static uint64_t next(const ReadZip *z, uint64_t at, const char mark[4]) {
  if (at >= z->length) return z->length;
  const uint8_t *found = memmem(z->at + at, z->length - (size_t)at, mark, 4);
  return found ? (uint64_t)(found - z->at) : z->length;
}

// Every entry whose header and data are still here, by the headers in front of the data.
static void salvage(ReadZip *z, AzaBuf *folded) {
  if (four(z, 0) != LOCAL) return;
  z->salvaged = true;
  for (uint64_t at = 0; (at = next(z, at, "PK\3\4")) + 30 <= z->length;) {
    uint32_t flags = two(z, at + 6), name = two(z, at + 26), extra = two(z, at + 28);
    uint64_t start = at + 30 + name + extra;
    if (start > z->length) return;
    ReadZipEntry e = {.path = aza_bytes(z->at + at + 30, name), .crc = four(z, at + 14), .packed = four(z, at + 18), .size = four(z, at + 22)};
    Place p = {.header = at, .method = (uint16_t)two(z, at + 8), .locked = flags & 1};
    widen(z, at + 30 + name, extra, &e.size, &e.packed, NULL);
    // Written as a stream, the sizes come after the data: a record that says just how far back the data began.
    if (flags & 8 && e.packed == 0) {
      uint64_t after = start;
      while ((after = next(z, after, "PK\7\10")) < z->length && four(z, after + 8) != (uint32_t)(after - start)) after++;
      e.packed = after - start;
      e.crc = four(z, after + 4);
      e.size = four(z, after + 12);
      p.loose = after >= z->length;
    }
    if (!within(z, start, e.packed)) return;
    add(z, folded, e, p);
    at = start + e.packed;
  }
}

static void end_zip(void *snap) {
  ReadZip *z = snap;
  if (z->at) munmap((void *)z->at, z->length);
  free(z->entries.items);
  free(z->places.items);
  read_table_free(&z->table);
}

const ReadZip *read_zip_open(const char *path, AzaError *error) {
  int file = open(path, O_RDONLY | O_CLOEXEC);
  struct stat stat;
  if (file < 0 || fstat(file, &stat) != 0) {
    aza_fail(error, errno == ENOENT ? AZA_MISSING : AZA_FAILED, "The file can't be opened: %s.", strerror(errno));
    if (file >= 0) close(file);
    return NULL;
  }
  bool fits = S_ISREG(stat.st_mode) && stat.st_size >= 30 && (uint64_t)stat.st_size <= SIZE_MAX / 2;
  void *at = fits ? mmap(NULL, (size_t)stat.st_size, PROT_READ, MAP_PRIVATE, file, 0) : MAP_FAILED;
  int why = errno;
  close(file);
  if (at == MAP_FAILED) {
    if (fits) aza_fail(error, AZA_FAILED, "The file can't be opened: %s.", strerror(why));
    else aza_fail(error, AZA_MALFORMED, "This isn't a ZIP archive.");
    return NULL;
  }
  ReadZip *z = aza_snap_new(sizeof *z, end_zip);
  z->at = at;
  z->length = (size_t)stat.st_size;
  aza_random(&z->seed, sizeof z->seed);
  AzaBuf folded = {0};
  if (!directory(z, &folded)) salvage(z, &folded);
  aza_free(&folded);
  if (z->entries.count) return z;
  aza_snap_drop(z);
  aza_fail(error, AZA_MALFORMED, "This isn't a ZIP archive.");
  return NULL;
}

// ---- reading one ----------------------------------------------------------------------------------

bool read_zip_file(const ReadZip *zip, AzaStr path, size_t most, AzaBuf *out, AzaError *error) {
  int32_t k = find(zip, path);
  if (k < 0) return aza_fail(error, AZA_MISSING, "The book has no %.*s.", AZA_ARG(path));
  const ReadZipEntry *e = &zip->entries.items[k];
  const Place *p = &zip->places.items[k];
  if (p->locked) return aza_fail(error, AZA_REFUSED, "%.*s is encrypted.", AZA_ARG(e->path));
  uint64_t start = p->header + 30 + two(zip, p->header + 26) + two(zip, p->header + 28);
  bool whole = four(zip, p->header) == LOCAL && within(zip, start, e->packed);
  // Of one the file's end cuts through, what is there.
  if (four(zip, p->header) == LOCAL && start < zip->length) {
    AzaStr packed = aza_bytes(zip->at + start, whole ? (size_t)e->packed : (size_t)(zip->length - start));
    uint64_t size = p->loose ? LARGEST : e->size;
    if (p->method == STORED) {
      aza_add(out, aza_upto(packed, most));
    } else if (p->method == DEFLATED && (size <= LARGEST || most <= LARGEST)) {
      size_t had = out->length;
      whole = (read_inflate(packed, size < most ? (size_t)size : most, out) && whole) || (p->loose && zip->salvaged && out->length > had);
    } else {
      whole = false;
    }
  }
  return whole || aza_fail(error, AZA_MALFORMED, "%.*s is damaged.", AZA_ARG(e->path));
}
