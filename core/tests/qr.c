// The QR code of ui/qr.c read back: its patterns where they belong, its checks right, and in it what was written. Apple's own reader read all of these too.
#include "../../ui/qr.c"
#include "../read.h"
#include <stdio.h>

static int failed;
#define CHECK(so, ...) do { if (!(so)) failed++, printf(__VA_ARGS__), puts(""); } while (0)

static uint8_t power[512], log_[256];
static uint8_t by(uint8_t a, uint8_t b) { return a && b ? power[log_[a] + log_[b]] : 0; }

static int read_back(const uint8_t *cells, int size, char *out) {
  int version = (size - 17) / 4, format_ = 0;
  for (int i = 0; i < 6; i++) format_ |= (cells[i * size + 8]) << i;
  format_ |= cells[7 * size + 8] << 6 | cells[8 * size + 8] << 7 | cells[8 * size + 7] << 8;
  for (int i = 9; i < 15; i++) format_ |= cells[8 * size + 14 - i] << i;
  int other = 0;
  for (int i = 0; i < 8; i++) other |= cells[8 * size + size - 1 - i] << i;
  for (int i = 8; i < 15; i++) other |= cells[(size - 15 + i) * size + 8] << i;
  CHECK(format_ == other, "version %d: the two formats differ", version);
  int said = (format_ ^ 0x5412) >> 10, mask = said & 7;
  CHECK(said >> 3 == 0, "version %d: not level M", version);
  static uint8_t set[QR_MOST * QR_MOST];
  memset(set, 0, sizeof set);
  patterns((Grid){set, size}, version);
  for (int i = 0; i < size * size; i++) {
    bool fixed = set[i] & 2, formats = (i / size == 8 && (i % size < 9 || i % size >= size - 8)) || (i % size == 8 && (i / size < 9 || i / size >= size - 8));
    if (fixed && !formats) CHECK((set[i] & 1) == cells[i], "version %d: a pattern is broken at %d, %d", version, i % size, i / size);
  }
  static uint8_t all[3706], data[3706];
  memset(all, 0, sizeof all);
  int k = 0, raw = bits_in(version) / 8, count = blocks[version - 1], ecc = checks[version - 1], least = raw / count, shorter = count - raw % count;
  for (int right = size - 1; right >= 1; right -= 2) {
    if (right == 6) right = 5;
    for (int v = 0; v < size; v++)
      for (int j = 0; j < 2; j++) {
        int x = right - j, y = (right + 1) & 2 ? v : size - 1 - v;
        if (set[y * size + x] & 2) continue;
        if (k < raw * 8) all[k >> 3] |= (uint8_t)((cells[y * size + x] ^ masked(mask, x, y)) << (7 - (k & 7))), k++;
      }
  }
  int at = 0;
  for (int b = 0; b < count; b++) {
    int n = least - ecc + (b >= shorter), total = n + ecc;
    uint8_t whole[256];
    for (int i = 0; i < n; i++) whole[i] = all[i < least - ecc ? i * count + b : (least - ecc) * count + b - shorter];
    for (int i = 0; i < ecc; i++) whole[n + i] = all[raw - ecc * count + i * count + b];
    for (int s = 0; s < ecc; s++) {
      uint8_t sum = 0;
      for (int i = 0; i < total; i++) sum = by(sum, power[s]) ^ whole[i];
      CHECK(!sum, "version %d, block %d: its checks are wrong", version, b);
    }
    memcpy(data + at, whole, (size_t)n), at += n;
  }
  CHECK(data[0] >> 4 == 4, "version %d: these aren't bytes", version);
#define NIBBLE(i) (data[(i) / 2] >> ((i) & 1 ? 0 : 4) & 15)
  int length = 0, from = 1;
  for (int i = 0; i < (version < 10 ? 2 : 4); i++) length = length << 4 | NIBBLE(from), from++;
  for (int i = 0; i < length; i++) out[i] = (char)(NIBBLE(from + i * 2) << 4 | NIBBLE(from + i * 2 + 1));
  return length;
}

int main(void) {
  for (int i = 0, x = 1; i < 255; i++) power[i] = power[i + 255] = (uint8_t)x, log_[x] = (uint8_t)i, x = x << 1 ^ (x >> 7) * 0x11d;
  static uint8_t cells[QR_MOST * QR_MOST];
  static char text[2400], back[4000];
  uint32_t seed = 7;
  int seen = 0, versions = 0;
  for (int n = 0; n <= 2331; n += n < 512 ? 1 : 7) {
    for (int i = 0; i < n; i++) seed = seed * 1664525 + 1013904223, text[i] = (char)(seed >> 24);
    int size = qr_make(text, (size_t)n, cells);
    CHECK(size >= 21 && size <= QR_MOST, "%d bytes: %d cells", n, size);
    if (size < 21) continue;
    if (size != seen) versions++, seen = size;
    int got = read_back(cells, size, back);
    CHECK(got == n && !memcmp(back, text, (size_t)n), "%d bytes: something else is in it", n);
  }
  CHECK(!qr_make(text, 2332, cells), "one too many was taken");
  if (failed) return printf("%d wrong\n", failed), 1;
  printf("read back whole, in %d versions\n", versions);
  return 0;
}
