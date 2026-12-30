// A QR code of a few hundred letters, as ISO/IEC 18004 has it: bytes, error correction M (15 in 100 may be unreadable), the smallest version it fits in and the
// mask a reader finds easiest.
#include "qr.h"
#include <stdlib.h>
#include <string.h>

// Of level M for versions 1 to 40: how many bytes check each block, and how many blocks there are.
static const uint8_t checks[40] = {10, 16, 26, 18, 24, 16, 18, 22, 22, 26, 30, 22, 22, 24, 24, 28, 28, 26, 26, 26, 26, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28};
static const uint8_t blocks[40] = {1, 1, 1, 2, 2, 4, 4, 4, 5, 5, 5, 8, 9, 9, 10, 10, 11, 13, 14, 16, 17, 17, 18, 20, 21, 23, 25, 26, 28, 29, 31, 33, 35, 37, 38, 40, 43, 45, 47, 49};

static int bits_in(int version) {                             // for data and checks: all but the patterns
  int n = (16 * version + 128) * version + 64;
  if (version >= 2) {
    int k = version / 7 + 2;
    n -= (25 * k - 10) * k - 55;
    if (version >= 7) n -= 36;
  }
  return n;
}
static int data_bytes(int version) { return bits_in(version) / 8 - checks[version - 1] * blocks[version - 1]; }

// ---- Reed and Solomon's, over the field of 256 made with 0x11d

static uint8_t times(uint8_t a, uint8_t b) {
  unsigned p = 0;
  for (int i = 7; i >= 0; i--) p = p << 1 ^ (p >> 7) * 0x11d, p ^= (b >> i & 1u) * a;
  return (uint8_t)p;
}
static void divisor(uint8_t *out, int degree) {
  memset(out, 0, (size_t)degree);
  out[degree - 1] = 1;
  uint8_t root = 1;
  for (int i = 0; i < degree; i++) {
    for (int j = 0; j < degree; j++) out[j] = (uint8_t)(times(out[j], root) ^ (j + 1 < degree ? out[j + 1] : 0));
    root = times(root, 2);
  }
}
static void remainder_(const uint8_t *data, int n, const uint8_t *by, int degree, uint8_t *out) {
  memset(out, 0, (size_t)degree);
  for (int i = 0; i < n; i++) {
    uint8_t f = data[i] ^ out[0];
    memmove(out, out + 1, (size_t)degree - 1);
    out[degree - 1] = 0;
    for (int j = 0; j < degree; j++) out[j] ^= times(by[j], f);
  }
}

// ---- the patterns. A cell: 1 dark; 2 set, and not for data

typedef struct { uint8_t *at; int size; } Grid;
static void put(Grid g, int x, int y, bool dark) {
  if (x >= 0 && y >= 0 && x < g.size && y < g.size) g.at[y * g.size + x] = (uint8_t)(2 | dark);
}
static void finder(Grid g, int x, int y) {
  for (int dy = -4; dy <= 4; dy++)
    for (int dx = -4; dx <= 4; dx++) {
      int far = abs(dx) > abs(dy) ? abs(dx) : abs(dy);
      put(g, x + dx, y + dy, far != 2 && far != 4);
    }
}
static void format(Grid g, int mask) {                        // which level and mask, twice
  int data = mask, rest = data;                               // M is 00
  for (int i = 0; i < 10; i++) rest = rest << 1 ^ (rest >> 9) * 0x537;
  int bits = (data << 10 | rest) ^ 0x5412;
  for (int i = 0; i <= 5; i++) put(g, 8, i, bits >> i & 1);
  put(g, 8, 7, bits >> 6 & 1), put(g, 8, 8, bits >> 7 & 1), put(g, 7, 8, bits >> 8 & 1);
  for (int i = 9; i < 15; i++) put(g, 14 - i, 8, bits >> i & 1);
  for (int i = 0; i < 8; i++) put(g, g.size - 1 - i, 8, bits >> i & 1);
  for (int i = 8; i < 15; i++) put(g, 8, g.size - 15 + i, bits >> i & 1);
  put(g, 8, g.size - 8, true);
}
static void patterns(Grid g, int version) {
  for (int i = 0; i < g.size; i++) put(g, 6, i, !(i & 1)), put(g, i, 6, !(i & 1));
  finder(g, 3, 3), finder(g, g.size - 4, 3), finder(g, 3, g.size - 4);
  int n = version == 1 ? 0 : version / 7 + 2, step = n < 2 ? 0 : (version * 8 + n * 3 + 5) / (n * 4 - 4) * 2, at[7] = {6};
  for (int i = n - 1, x = g.size - 7; i >= 1; i--, x -= step) at[i] = x;
  for (int i = 0; i < n; i++)
    for (int j = 0; j < n; j++) {
      if ((!i && !j) || (!i && j == n - 1) || (i == n - 1 && !j)) continue;
      for (int dy = -2; dy <= 2; dy++)
        for (int dx = -2; dx <= 2; dx++) put(g, at[i] + dx, at[j] + dy, (abs(dx) > abs(dy) ? abs(dx) : abs(dy)) != 1);
    }
  format(g, 0);
  if (version < 7) return;
  int rest = version;
  for (int i = 0; i < 12; i++) rest = rest << 1 ^ (rest >> 11) * 0x1f25;
  int bits = version << 12 | rest;
  for (int i = 0; i < 18; i++) {
    int a = g.size - 11 + i % 3, b = i / 3;
    put(g, a, b, bits >> i & 1), put(g, b, a, bits >> i & 1);
  }
}
static bool masked(int mask, int x, int y) {
  switch (mask) {
  case 0: return !((x + y) % 2);
  case 1: return !(y % 2);
  case 2: return !(x % 3);
  case 3: return !((x + y) % 3);
  case 4: return !((x / 3 + y / 2) % 2);
  case 5: return !(x * y % 2 + x * y % 3);
  case 6: return !((x * y % 2 + x * y % 3) % 2);
  default: return !(((x + y) % 2 + x * y % 3) % 2);
  }
}

// How hard it is to read: long runs, squares of one colour, what looks like a finder, and more of one than of the other.
static long penalty(const uint8_t *c, int n) {
  long sum = 0;
  int dark = 0;
  for (int way = 0; way < 2; way++)
    for (int a = 0; a < n; a++) {
      int run = 0, last = -1;
      unsigned seen = 0;
      for (int b = 0; b < n; b++) {
        int v = way ? c[b * n + a] & 1 : c[a * n + b] & 1;
        run = v == last ? run + 1 : 1;
        last = v;
        if (run == 5) sum += 3;
        else if (run > 5) sum++;
        seen = (seen << 1 | (unsigned)v) & 0x7ff;
        if (b >= 10 && (seen == 0x05d || seen == 0x5d0)) sum += 40;
        if (!way) dark += v;
      }
    }
  for (int y = 0; y + 1 < n; y++)
    for (int x = 0; x + 1 < n; x++) {
      int v = c[y * n + x] & 1;
      if ((c[y * n + x + 1] & 1) == v && (c[(y + 1) * n + x] & 1) == v && (c[(y + 1) * n + x + 1] & 1) == v) sum += 3;
    }
  long all = (long)n * n, off = labs(dark * 20L - all * 10);
  return sum + (off + all - 1) / all * 10 - (off ? 10 : 0);
}

int qr_make(const char *text, size_t length, uint8_t cells[QR_MOST * QR_MOST]) {
  int version = 1;
  while (version <= 40 && 4 + (version < 10 ? 8 : 16) + (long)length * 8 > (long)data_bytes(version) * 8) version++;
  if (version > 40) return 0;
  int size = version * 4 + 17, room = data_bytes(version), raw = bits_in(version) / 8;
  uint8_t data[3706] = {}, all[3706];
  // What it says: bytes, how many, they themselves, and then filled up.
  size_t bit = 0;
#define ADD(value, count) for (int k_ = (count) - 1; k_ >= 0; k_--, bit++) data[bit >> 3] |= (uint8_t)(((unsigned)(value) >> k_ & 1u) << (7 - (bit & 7)))
  ADD(4, 4);
  ADD(length, version < 10 ? 8 : 16);
  for (size_t i = 0; i < length; i++) ADD((uint8_t)text[i], 8);
#undef ADD
  bit += 4;                                                   // its end, as much of it as there is room for
  size_t used = bit > (size_t)room * 8 ? (size_t)room : (bit + 7) / 8;
  for (size_t i = used; i < (size_t)room; i++) data[i] = (i - used) & 1 ? 0x11 : 0xec;
  // In blocks, each with its checks, and one byte of each in turn.
  int count = blocks[version - 1], ecc = checks[version - 1], shorter = count - raw % count, least = raw / count;
  uint8_t by[30], check[49][30];
  const uint8_t *from[49], *at = data;
  int lengths[49], n = 0;
  divisor(by, ecc);
  for (int i = 0; i < count; i++) {
    from[i] = at, lengths[i] = least - ecc + (i >= shorter);
    remainder_(at, lengths[i], by, ecc, check[i]);
    at += lengths[i];
  }
  for (int k = 0; k <= least - ecc; k++)
    for (int i = 0; i < count; i++)
      if (k < lengths[i]) all[n++] = from[i][k];
  for (int k = 0; k < ecc; k++)
    for (int i = 0; i < count; i++) all[n++] = check[i][k];
  // Onto the grid: two columns at a time from the right, up and down.
  Grid g = {cells, size};
  memset(cells, 0, (size_t)size * (size_t)size);
  patterns(g, version);
  int k = 0;
  for (int right = size - 1; right >= 1; right -= 2) {
    if (right == 6) right = 5;
    for (int v = 0; v < size; v++)
      for (int j = 0; j < 2; j++) {
        int x = right - j, y = (right + 1) & 2 ? v : size - 1 - v;
        uint8_t *c = cells + y * size + x;
        if (*c & 2) continue;
        if (k < n * 8) *c = all[k >> 3] >> (7 - (k & 7)) & 1, k++;
      }
  }
  long best = -1;
  int mask = 0;
#define MASK(m) for (int y = 0; y < size; y++) for (int x = 0; x < size; x++) if (!(cells[y * size + x] & 2)) cells[y * size + x] ^= masked(m, x, y)
  for (int m = 0; m < 8; m++) {
    MASK(m);
    format(g, m);
    long now = penalty(cells, size);
    if (best < 0 || now < best) best = now, mask = m;
    MASK(m);
  }
  MASK(mask);
#undef MASK
  format(g, mask);
  for (int i = 0; i < size * size; i++) cells[i] &= 1;
  return size;
}
