// Archives for the tests, made as they are asked for: packed or not, with sizes that lie, written as a stream, in ZIP64, without an end.
#pragma once
#include <stdlib.h>
#include <unistd.h>
#include <zlib.h>

#include "tests/test.h"

typedef struct { AzaBuf out, directory; uint32_t count; } ZipMade;
typedef struct { bool packed, stream, wide, locked; uint32_t lie; uint16_t method; } ZipHow;   // stream: sizes after the data; wide: ZIP64; lie: said for the size in the directory

static inline void zip_number(AzaBuf *b, uint64_t n, int bytes) { for (int k = 0; k < bytes; k++) aza_add_byte(b, k < 8 ? (uint8_t)(n >> 8 * k) : 0); }

static inline AzaBuf zip_pack(AzaStr body, int level, int strategy) {
  AzaBuf out = {0};
  aza_room(&out, body.length + body.length / 4 + 1024);
  z_stream z = {.next_in = (Bytef *)body.at, .avail_in = (uInt)body.length, .next_out = (Bytef *)out.at, .avail_out = (uInt)out.room};
  deflateInit2(&z, level, Z_DEFLATED, -15, 9, strategy);
  if (deflate(&z, Z_FINISH) != Z_STREAM_END) abort();
  out.length = z.total_out;
  deflateEnd(&z);
  return out;
}

static inline void zip_add(ZipMade *z, const char *path, AzaStr body, ZipHow how) {
  AzaBuf packed = {0};
  AzaStr data = body;
  if (how.packed) packed = zip_pack(body, 6, Z_DEFAULT_STRATEGY), data = aza_all(&packed);
  uint32_t at = (uint32_t)z->out.length, crc = (uint32_t)crc32(0, (const Bytef *)body.at, (uInt)body.length), size = (uint32_t)body.length, name = (uint32_t)strlen(path),
      much = (uint32_t)data.length;
  uint32_t method = how.method ? how.method : how.packed ? 8 : 0, flags = (how.stream ? 8 : 0) | (how.locked ? 1 : 0);
  zip_number(&z->out, 0x04034b50, 4), zip_number(&z->out, 20, 2), zip_number(&z->out, flags, 2), zip_number(&z->out, method, 2), zip_number(&z->out, 0, 4);
  zip_number(&z->out, how.stream ? 0 : crc, 4), zip_number(&z->out, how.stream ? 0 : much, 4), zip_number(&z->out, how.stream ? 0 : size, 4), zip_number(&z->out, name, 2),
      zip_number(&z->out, 0, 2);
  aza_add_text(&z->out, path);
  aza_add(&z->out, data);
  if (how.stream) zip_number(&z->out, 0x08074b50, 4), zip_number(&z->out, crc, 4), zip_number(&z->out, much, 4), zip_number(&z->out, size, 4);
  AzaBuf *d = &z->directory;
  zip_number(d, 0x02014b50, 4), zip_number(d, 20, 2), zip_number(d, 20, 2), zip_number(d, flags, 2), zip_number(d, method, 2), zip_number(d, 0, 4), zip_number(d, crc, 4);
  if (how.lie) size = how.lie;
  zip_number(d, how.wide ? UINT32_MAX : much, 4), zip_number(d, how.wide ? UINT32_MAX : size, 4), zip_number(d, name, 2), zip_number(d, how.wide ? 28 : 0, 2), zip_number(d, 0, 10);
  zip_number(d, how.wide ? UINT32_MAX : at, 4);
  aza_add_text(d, path);
  if (how.wide) zip_number(d, 1, 2), zip_number(d, 24, 2), zip_number(d, size, 8), zip_number(d, much, 8), zip_number(d, at, 8);
  z->count++;
  aza_free(&packed);
}
static inline void zip_text(ZipMade *z, const char *path, const char *text) { zip_add(z, path, aza_str(text), (ZipHow){.packed = strlen(text) > 64}); }

// Its directory and end. With `wide` the end says nothing by itself.
static inline void zip_end(ZipMade *z, bool wide, const char *comment) {
  uint64_t at = z->out.length;
  aza_add(&z->out, aza_all(&z->directory));
  if (wide) {
    uint64_t record = z->out.length;
    zip_number(&z->out, 0x06064b50, 4), zip_number(&z->out, 44, 8), zip_number(&z->out, 45, 2), zip_number(&z->out, 45, 2), zip_number(&z->out, 0, 8);
    zip_number(&z->out, z->count, 8), zip_number(&z->out, z->count, 8), zip_number(&z->out, z->directory.length, 8), zip_number(&z->out, at, 8);
    zip_number(&z->out, 0x07064b50, 4), zip_number(&z->out, 0, 4), zip_number(&z->out, record, 8), zip_number(&z->out, 1, 4);
  }
  zip_number(&z->out, 0x06054b50, 4), zip_number(&z->out, 0, 4), zip_number(&z->out, wide ? UINT16_MAX : z->count, 2), zip_number(&z->out, wide ? UINT16_MAX : z->count, 2);
  zip_number(&z->out, wide ? UINT32_MAX : z->directory.length, 4), zip_number(&z->out, wide ? UINT32_MAX : at, 4), zip_number(&z->out, strlen(comment), 2);
  aza_add_text(&z->out, comment);
}
static inline void zip_free(ZipMade *z) { aza_free(&z->out), aza_free(&z->directory); }

// Written to a file of its own, whose name is good until the next but 4; whoever opened it can have it taken away at once.
static inline const char *zip_file(AzaStr bytes) {
  static char paths[4][32];
  static int turn;
  char *path = paths[turn++ % 4];
  strcpy(path, "/tmp/read-zip-XXXXXX");
  int file = mkstemp(path);
  if (file < 0 || write(file, bytes.at, bytes.length) != (ssize_t)bytes.length) abort();
  close(file);
  return path;
}

static uint64_t zip_seed = 0x9e3779b97f4a7c15;                  // the same chances every time
static inline uint64_t zip_random(uint64_t end) {
  zip_seed ^= zip_seed << 13, zip_seed ^= zip_seed >> 7, zip_seed ^= zip_seed << 17;
  return zip_seed % end;
}
