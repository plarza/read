// Text files as books really have them, on their way to the parsers: in UTF-8, in UTF-16 by its mark, or in Windows' Latin letters.
#include <stdlib.h>

#include "markup_inside.h"

// ---- is it UTF-8 ----------------------------------------------------------------------------------

// How many bytes the character here has, or 0 with how many bytes belong to its broken beginning.
static int one_of(const uint8_t *p, size_t left, int *broken) {
  uint8_t a = p[0];
  *broken = 1;
  if (a < 0x80) return 1;
  if (a < 0xc2 || a > 0xf4) return 0;
  int length = a < 0xe0 ? 2 : a < 0xf0 ? 3 : 4;
  uint8_t low = a == 0xe0 ? 0xa0 : a == 0xf0 ? 0x90 : 0x80, high = a == 0xed ? 0x9f : a == 0xf4 ? 0x8f : 0xbf;
  for (int i = 1; i < length; i++, low = 0x80, high = 0xbf) {
    if ((size_t)i >= left || p[i] < low || p[i] > high) return 0;
    *broken = i + 1;
  }
  return length;
}

static bool valid_slowly(const uint8_t *p, size_t length) {
  size_t at = 0;
  while (at < length) {
    if (length - at >= 8 && !(aza_le64(p + at) & 0x8080808080808080)) {
      at += 8;
      continue;
    }
    int broken, n = one_of(p + at, length - at, &broken);
    if (!n) return false;
    at += (size_t)n;
  }
  return true;
}

#if READ_NEON
// Every mistake shows in a byte, the half of it before and the half after: three tables say which mistakes each allows, and what
// all three allow is one. Third and fourth bytes are then checked against where they have to be.
enum { SHORT = 1, LONG = 2, OVER3 = 4, SURROGATE = 8, OVER2 = 16, TWICE = 128, LARGE = 32, LARGE4 = 64, OVER4 = 64, CARRY = SHORT | LONG | TWICE };

static inline uint8x16_t wrong(uint8x16_t now, uint8x16_t before) {
  enum { BEYOND = CARRY | LARGE | LARGE4, ANY = LONG | OVER2 | TWICE };
  static const uint8_t first_high[16] = {
    LONG, LONG, LONG, LONG, LONG, LONG, LONG, LONG, TWICE, TWICE, TWICE, TWICE,
    SHORT | OVER2, SHORT, SHORT | OVER3 | SURROGATE, SHORT | LARGE | LARGE4,
  };
  static const uint8_t first_low[16] = {
    CARRY | OVER3 | OVER2 | OVER4, CARRY | OVER2, CARRY, CARRY, CARRY | LARGE, BEYOND, BEYOND, BEYOND, BEYOND, BEYOND, BEYOND, BEYOND, BEYOND, BEYOND | SURROGATE, BEYOND, BEYOND,
  };
  static const uint8_t second_high[16] = {
    SHORT, SHORT, SHORT, SHORT, SHORT, SHORT, SHORT, SHORT,
    ANY | OVER3 | LARGE4 | OVER4, ANY | OVER3 | LARGE, ANY | SURROGATE | LARGE, ANY | SURROGATE | LARGE, SHORT, SHORT, SHORT, SHORT,
  };
  uint8x16_t one = vextq_u8(before, now, 15), two = vextq_u8(before, now, 14), three = vextq_u8(before, now, 13), low = vdupq_n_u8(15);
  uint8x16_t odd = vandq_u8(vandq_u8(vqtbl1q_u8(vld1q_u8(first_high), vshrq_n_u8(one, 4)), vqtbl1q_u8(vld1q_u8(first_low), vandq_u8(one, low))),
    vqtbl1q_u8(vld1q_u8(second_high), vshrq_n_u8(now, 4)));
  uint8x16_t follows = vorrq_u8(vcgeq_u8(two, vdupq_n_u8(0xe0)), vcgeq_u8(three, vdupq_n_u8(0xf0)));
  return veorq_u8(vandq_u8(follows, vdupq_n_u8(0x80)), odd);
}

// Copies it as it goes, as long as it is valid, and says whether there's an & in it.
static bool taken(uint8_t *out, const uint8_t *p, size_t length, bool *and) {
  static const uint8_t most[16] = {255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 0xef, 0xdf, 0xbf};
  uint8x16_t before = vdupq_n_u8(0), bad = before, ands = before;
  size_t at = 0;
  bool open = false;  // the last block may have ended inside a character
  for (; length - at >= 64; at += 64) {
    uint8x16x4_t in = vld1q_u8_x4(p + at);
    vst1q_u8_x4(out + at, in);
    const uint8x16_t sign = vdupq_n_u8('&');
    ands = vorrq_u8(ands, vorrq_u8(vorrq_u8(vceqq_u8(in.val[0], sign), vceqq_u8(in.val[1], sign)), vorrq_u8(vceqq_u8(in.val[2], sign), vceqq_u8(in.val[3], sign))));
    if (vmaxvq_u8(vorrq_u8(vorrq_u8(in.val[0], in.val[1]), vorrq_u8(in.val[2], in.val[3]))) < 0x80) {
      if (open) bad = vorrq_u8(bad, vqsubq_u8(before, vld1q_u8(most)));
      open = false;
    } else {
      bad = vorrq_u8(bad, vorrq_u8(vorrq_u8(wrong(in.val[0], before), wrong(in.val[1], in.val[0])), vorrq_u8(wrong(in.val[2], in.val[1]), wrong(in.val[3], in.val[2]))));
      open = true;
    }
    before = in.val[3];
  }
  if (vmaxvq_u8(bad)) return false;
  memcpy(out + at, p + at, length - at);
  *and = vmaxvq_u8(ands) || memchr(p + at, '&', length - at);
  if (open) {  // from the start of the last character: at most three back, as all before it is right
    while (at && (p[at - 1] & 0xc0) == 0x80) at--;
    if (at) at--;
  }
  return valid_slowly(p + at, length - at);
}
#else
static bool taken(uint8_t *out, const uint8_t *p, size_t length, bool *and) {
  if (!valid_slowly(p, length)) return false;
  if (length) memcpy(out, p, length);
  *and = memchr(out, '&', length);
  return true;
}
#endif

// ---- what else it may be in -----------------------------------------------------------------------

// What was written up to `to`, in room that was made for it before.
static void written(AzaBuf *out, char *to) {
  *to = 0;
  out->length = (size_t)(to - out->at);
}

static void from_utf16(AzaBuf *out, const uint8_t *p, size_t length, bool big) {
  size_t count = length / 2;
  aza_room(out, count * 3);
  char *to = out->at + out->length;
  for (size_t i = 0; i < count; i++) {
    uint32_t c = big ? aza_be16(p + i * 2) : (uint32_t)(p[i * 2] | p[i * 2 + 1] << 8);
    if (c >= 0xd800 && c < 0xe000) {
      uint32_t next = i + 1 < count ? big ? aza_be16(p + i * 2 + 2) : (uint32_t)(p[i * 2 + 2] | p[i * 2 + 3] << 8) : 0;
      if (c < 0xdc00 && next >= 0xdc00 && next < 0xe000) c = 0x10000 + ((c - 0xd800) << 10) + (next - 0xdc00), i++;
      else c = 0xfffd;
    }
    to += read_put_char(to, c);
  }
  written(out, to);
}

static void from_windows(AzaBuf *out, const uint8_t *p, size_t length) {
  static const uint16_t high[32] = {0x20ac, 0x81, 0x201a, 0x192, 0x201e, 0x2026, 0x2020, 0x2021, 0x2c6, 0x2030, 0x160, 0x2039, 0x152, 0x8d, 0x17d, 0x8f,
    0x90, 0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2013, 0x2014, 0x2dc, 0x2122, 0x161, 0x203a, 0x153, 0x9d, 0x17e, 0x178};
  aza_room(out, length * 3);
  char *to = out->at + out->length;
  for (size_t i = 0; i < length; i++) to += read_put_char(to, p[i] >= 0x80 && p[i] < 0xa0 ? high[p[i] - 0x80] : p[i]);
  written(out, to);
}

static void repaired(AzaBuf *out, const uint8_t *p, size_t length) {
  size_t from = 0, at = 0;
  while (at < length) {
    int broken, n = one_of(p + at, length - at, &broken);
    if (n) {
      at += (size_t)n;
      continue;
    }
    aza_add(out, aza_bytes(p + from, at - from));
    aza_add(out, AZA_STR("\xef\xbf\xbd"));
    from = at += (size_t)broken;
  }
  aza_add(out, aza_bytes(p + from, length - from));
}

static bool says(const uint8_t *p, size_t length, const char *what) {
  size_t n = strlen(what);
  for (size_t at = 0; at + n <= length; at++) {
    size_t i = 0;
    while (i < n && (p[at + i] >= 'A' && p[at + i] <= 'Z' ? p[at + i] | 0x20 : p[at + i]) == what[i]) i++;
    if (i == n) return true;
  }
  return false;
}

static bool has_mark(AzaStr bytes) {
  const uint8_t *p = (const uint8_t *)bytes.at;
  return bytes.length >= 2 && ((p[0] == 0xff && p[1] == 0xfe) || (p[0] == 0xfe && p[1] == 0xff));
}

static void converted(AzaStr bytes, AzaBuf *own) {
  const uint8_t *p = (const uint8_t *)bytes.at;
  if (has_mark(bytes)) return from_utf16(own, p + 2, bytes.length - 2, p[0] == 0xfe);
  size_t head = bytes.length < 200 ? bytes.length : 200;  // as every version has looked for it
  if (says(p, head, "iso-8859-1") || says(p, head, "windows-1252")) from_windows(own, p, bytes.length);
  else repaired(own, p, bytes.length);
}

AzaStr read_in_utf8(AzaStr bytes, AzaBuf *own, AzaBuf *room, bool *and) {
  aza_clear(room);
  aza_room(room, bytes.length + READ_PAD);
  if (!has_mark(bytes) && taken((uint8_t *)room->at, (const uint8_t *)bytes.at, bytes.length, and)) {
    room->length = bytes.length;
    return bytes;
  }
  aza_clear(room);
  converted(bytes, own);
  return aza_all(own);
}

void read_utf8(AzaBuf *out, AzaStr bytes) {
  bool and;
  aza_room(out, bytes.length);
  if (!has_mark(bytes) && taken((uint8_t *)out->at + out->length, (const uint8_t *)bytes.at, bytes.length, &and)) written(out, out->at + out->length + bytes.length);
  else converted(bytes, out);
}

bool read_encoding_known(AzaStr name) {
  static const char known[] =
#include "encodings.inc"
      ;
  char word[64];
  size_t n = 0;
  word[n++] = ' ';
  for (size_t i = 0; i < name.length; i++) {
    uint8_t c = (uint8_t)name.at[i];
    if (c == '0' && !read_digit((uint8_t)word[n - 1]) && i + 1 < name.length && read_digit((uint8_t)name.at[i + 1])) continue;
    if (!read_letter(c) && !read_digit(c)) continue;
    if (n == sizeof word - 2) return false;
    word[n++] = (char)(read_letter(c) ? c | 0x20 : c);
  }
  if (n == 1) return false;
  word[n++] = ' ';
  return aza_find(aza_bytes(known, sizeof known - 1), aza_bytes(word, n)) >= 0;
}

// ---- made ready for a parser ----------------------------------------------------------------------

// The ones books really use. Any other reads as a space.
static const struct { char name[8]; uint16_t is; } named[] = {
  {"nbsp", 0xa0}, {"mdash", 0x2014}, {"ndash", 0x2013}, {"hellip", 0x2026}, {"lsquo", 0x2018}, {"rsquo", 0x2019}, {"ldquo", 0x201c}, {"rdquo", 0x201d}, {"laquo", 0xab},
    {"raquo", 0xbb},
  {"copy", 0xa9}, {"reg", 0xae}, {"trade", 0x2122}, {"deg", 0xb0}, {"middot", 0xb7}, {"bull", 0x2022}, {"sect", 0xa7}, {"para", 0xb6}, {"dagger", 0x2020}, {"Dagger", 0x2021},
    {"times", 0xd7},
  {"divide", 0xf7}, {"frac12", 0xbd}, {"frac14", 0xbc}, {"frac34", 0xbe}, {"eacute", 0xe9}, {"egrave", 0xe8}, {"ecirc", 0xea}, {"euml", 0xeb}, {"aacute", 0xe1}, {"agrave", 0xe0},
  {"acirc", 0xe2}, {"auml", 0xe4}, {"aring", 0xe5}, {"atilde", 0xe3}, {"ccedil", 0xe7}, {"iacute", 0xed}, {"igrave", 0xec}, {"icirc", 0xee}, {"iuml", 0xef}, {"ntilde", 0xf1},
  {"oacute", 0xf3}, {"ograve", 0xf2}, {"ocirc", 0xf4}, {"ouml", 0xf6}, {"otilde", 0xf5}, {"oslash", 0xf8}, {"uacute", 0xfa}, {"ugrave", 0xf9}, {"ucirc", 0xfb}, {"uuml", 0xfc},
  {"szlig", 0xdf}, {"Eacute", 0xc9}, {"Ouml", 0xd6}, {"Uuml", 0xdc}, {"Auml", 0xc4}, {"aelig", 0xe6}, {"oelig", 0x153}, {"euro", 0x20ac}, {"pound", 0xa3}, {"yen", 0xa5},
    {"cent", 0xa2},
  {"shy", 0xad}, {"ensp", 0x2002}, {"emsp", 0x2003}, {"thinsp", 0x2009}, {"zwnj", 0x200c}, {"zwj", 0x200d}, {"prime", 0x2032}, {"Prime", 0x2033}, {"minus", 0x2212},
};

// XML's own five are `keep`; 0 is one nobody knows.
static uint32_t character_named(const uint8_t *p, size_t length, bool *keep) {
  *keep = false;
  if (length > 7) return 0;
  char name[8] = {0};
  memcpy(name, p, length);
  uint64_t is = aza_le64(name);
  if (is == aza_le64("amp\0\0\0\0") || is == aza_le64("lt\0\0\0\0\0") || is == aza_le64("gt\0\0\0\0\0") || is == aza_le64("quot\0\0\0") ||
    is == aza_le64("apos\0\0\0")) return *keep = true, 0;
  for (size_t i = 0; i < sizeof named / sizeof *named; i++) if (aza_le64(named[i].name) == is) return named[i].is;
  return 0;
}

static inline char *copied(char *to, const uint8_t *from, const uint8_t *end) {
  memcpy(to, from, (size_t)(end - from));
  return to + (end - from);
}

static ReadSource ended(char *at, char *end) {
  memset(end, 0, READ_PAD);
  return (ReadSource){(uint8_t *)at, (size_t)(end - at)};
}

ReadSource read_as_it_is(AzaBuf *room) { return ended(room->at, room->at + room->length); }

ReadSource read_for_xml(AzaStr utf8, AzaBuf *room) {
  const uint8_t *p = (const uint8_t *)utf8.at, *end = p + utf8.length, *from = p;
  aza_clear(room);
  aza_room(room, utf8.length + utf8.length / 2 + READ_PAD);
  char *to = room->at;  // no name is written longer than by two fifths
  while (p < end && (p = memchr(p, '&', (size_t)(end - p)))) {
    const uint8_t *name = p + 1, *stop = name;
    while (stop < end && (read_letter(*stop) || (stop > name && read_digit(*stop)))) stop++;
    const uint8_t *and = p;
    p = stop;
    if (stop == end || *stop != ';' || stop == name) continue;
    bool keep;
    uint32_t c = character_named(name, (size_t)(stop - name), &keep);
    if (keep) continue;
    to = copied(to, from, and);
    if (c) {
      char digits[8];
      int n = 0;
      for (; c; c /= 10) digits[n++] = (char)('0' + c % 10);
      *to++ = '&';
      *to++ = '#';
      while (n) *to++ = digits[--n];
      *to++ = ';';
    } else *to++ = ' ';
    from = p = stop + 1;
  }
  return ended(room->at, copied(to, from, end));
}

// HTML's elements that never have anything in them.
static bool is_empty_element(const uint8_t *p, size_t length) {
  static const char all[][8] = {"area", "base", "br", "col", "embed", "hr", "img", "input", "link", "meta", "source", "track", "wbr"};
  if (length > 7) return false;
  char name[8] = {0};
  for (size_t i = 0; i < length; i++) name[i] = (char)(p[i] | (p[i] >= 'A' && p[i] <= 'Z' ? 0x20 : 0));
  for (size_t i = 0; i < sizeof all / sizeof *all; i++) if (aza_le64(all[i]) == aza_le64(name)) return true;
  return false;
}

ReadSource read_for_html(AzaStr utf8, AzaBuf *room) {
  const uint8_t *p = (const uint8_t *)utf8.at, *end = p + utf8.length, *from = p;
  aza_clear(room);
  aza_room(room, aza_times(utf8.length, 2) + READ_PAD);
  char *to = room->at;
  while (p < end && (p = memchr(p, '<', (size_t)(end - p)))) {
    if (++p == end || !read_letter(*p)) continue;
    const uint8_t *name = p;
    while (p < end && (read_letter(*p) || read_digit(*p) || *p == ':')) p++;
    const uint8_t *stop = p;
    while (stop < end && *stop != '>' && *stop != '<') stop++;
    if (stop == end || *stop != '>' || stop[-1] != '/' || stop - 1 < p || (p != stop - 1 && *p != ' ' && !(*p >= 9 && *p <= 13))) continue;
    const uint8_t *last = stop - 1;
    while (last > p && (last[-1] == ' ' || (last[-1] >= 9 && last[-1] <= 13))) last--;
    to = copied(to, from, last);
    *to++ = '>';
    if (!is_empty_element(name, (size_t)(p - name))) {
      *to++ = '<';
      *to++ = '/';
      to = copied(to, name, p);
      *to++ = '>';
    }
    from = p = stop + 1;
  }
  return ended(room->at, copied(to, from, end));
}

// ---- text and values out of the source ------------------------------------------------------------

#if READ_NEON
// Which of four units stay, close together.
#define U(n) (n) * 2, (n) * 2 + 1
static const uint8_t together[16][8] = {{0}, {U(0)}, {U(1)}, {U(0), U(1)}, {U(2)}, {U(0), U(2)}, {U(1), U(2)}, {U(0), U(1), U(2)}, {U(3)}, {U(0), U(3)}, {U(1), U(3)}, {U(0),
  U(1), U(3)},
  {U(2), U(3)}, {U(0), U(2), U(3)}, {U(1), U(2), U(3)}, {U(0), U(1), U(2), U(3)}};
#undef U
static const uint8_t how_many[16] = {0, 1, 1, 2, 1, 2, 2, 3, 1, 2, 2, 3, 2, 3, 3, 4};

// The rows of < & ] and control characters, but for tab and line end; and of what begins a character of four bytes.
static const uint8_t ends_low[16] = {3, 3, 3, 3, 3, 3, 7, 3, 3, 2, 2, 3, 0xb, 0x13, 3, 3}, ends_high[16] = {1, 2, 4, 8, 0, 0x10, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2};
// The same, and of all that isn't ASCII.
static const uint8_t odd_high[16] = {1, 2, 4, 8, 0, 0x10, 0, 0, 2, 2, 2, 2, 2, 2, 2, 2};

// The characters that sixteen bytes begin, for each byte the one it would with the two after it, and which of them do.
typedef struct { uint8x16_t first, last, keep; bool other, wrong; } Letters;
static inline Letters letters_at(const uint8_t *p, uint8x16_t in) {
  uint8x16_t second = vld1q_u8(p + 1), third = vld1q_u8(p + 2), two = vcgeq_u8(in, vdupq_n_u8(0xc0)), three = vcgeq_u8(in, vdupq_n_u8(0xe0));
  uint8x16_t lows = vbslq_u8(three, vsliq_n_u8(third, second, 6), vbslq_u8(two, vsliq_n_u8(second, in, 6), in));
  uint8x16_t highs = vbslq_u8(three, vsliq_n_u8(vshrq_n_u8(second, 2), in, 4), vandq_u8(two, vandq_u8(vshrq_n_u8(in, 2), vdupq_n_u8(7))));
  Letters l = {vzip1q_u8(lows, highs), vzip2q_u8(lows, highs), vcgeq_s8(vreinterpretq_s8_u8(in), vdupq_n_s8(-64)), false, false};
  uint16_t most = vmaxvq_u16(vmaxq_u16(vreinterpretq_u16_u8(l.first), vreinterpretq_u16_u8(l.last)));
  l.other = most >= 0x80;
  l.wrong = most >= 0xfffe;
  return l;
}

// Those of the bytes that begin one, close together.
static inline uint16_t *put_letters(Letters l, uint16_t *out) {
  static const uint8_t bits[16] = {1, 2, 4, 8, 1, 2, 4, 8, 1, 2, 4, 8, 1, 2, 4, 8};
  uint8x16_t keep = vandq_u8(l.keep, vld1q_u8(bits));
  keep = vpaddq_u8(keep, keep);
  uint32_t kept = vgetq_lane_u32(vreinterpretq_u32_u8(vpaddq_u8(keep, keep)), 0);
  vst1_u8((uint8_t *)out, vtbl1_u8(vget_low_u8(l.first), vld1_u8(together[kept & 15])));
  out += how_many[kept & 15];
  vst1_u8((uint8_t *)out, vtbl1_u8(vget_high_u8(l.first), vld1_u8(together[kept >> 8 & 15])));
  out += how_many[kept >> 8 & 15];
  vst1_u8((uint8_t *)out, vtbl1_u8(vget_low_u8(l.last), vld1_u8(together[kept >> 16 & 15])));
  out += how_many[kept >> 16 & 15];
  vst1_u8((uint8_t *)out, vtbl1_u8(vget_high_u8(l.last), vld1_u8(together[kept >> 24])));
  return out + how_many[kept >> 24];
}

uint16_t *read_widened(const uint8_t **at, uint16_t *out) {
  const uint8x16_t low = vld1q_u8(ends_low), high = vld1q_u8(odd_high), half = vdupq_n_u8(15), zero = vdupq_n_u8(0);
#define ODD(in) vtstq_u8(vqtbl1q_u8(low, vandq_u8(in, half)), vqtbl1q_u8(high, vshrq_n_u8(in, 4)))
  const uint8_t *p = *at;
  for (;;) {
    uint8x16_t in;
    int n;
    if (*p < 0x80) {
      // ASCII, for as long as it lasts.
      in = vld1q_u8(p);
      uint64_t odd = read_where(ODD(in));
      vst2q_u8((uint8_t *)out, ((uint8x16x2_t){{in, zero}}));
      if (!odd) {
        p += 16;
        out += 16;
        for (;; p += 32, out += 32) {
          uint8x16_t one = vld1q_u8(p), two = vld1q_u8(p + 16);
          if (read_where(vorrq_u8(ODD(one), ODD(two)))) break;
          vst2q_u8((uint8_t *)out, ((uint8x16x2_t){{one, zero}}));
          vst2q_u8((uint8_t *)(out + 16), ((uint8x16x2_t){{two, zero}}));
        }
        continue;
      }
      n = __builtin_ctzll(odd) >> 2;
      p += n;
      out += n;
      if (*p < 0x80) return *at = p, out;
    }
    // Where one other letter is there are more: until 64 bytes have been without.
    for (int plain = 0; plain < 4;) {
      in = vld1q_u8(p);
      Letters l = letters_at(p, in);
      if (l.wrong) {
        // One that no file may have, somewhere here.
        int length;
        for (; *p >= 0x80 || (*p >= 0x20 && *p != '<' && *p != '&' && *p != ']'); p += length) {
          uint32_t c = (*p & 0xc0) == 0x80 ? length = 1, 0 : read_char(p, &length);
          if (c && !read_is_char(c)) return *at = p, out;
          if (c) out += read_put_unit(out, c);
        }
        break;
      }
      uint64_t stops = read_where(read_rows(in, low, vld1q_u8(ends_high)));
      if (!stops) {
        // A branch, so that the next sixteen needn't wait for what is known of these.
        out = put_letters(l, out);
        p += 16;
        plain = l.other ? 0 : plain + 1;
        continue;
      }
      static const uint8_t place[16] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
      n = __builtin_ctzll(stops) >> 2;
      l.keep = vandq_u8(l.keep, vcltq_u8(vld1q_u8(place), vdupq_n_u8((uint8_t)n)));
      out = put_letters(l, out);
      p += n;
      if (*p < 0xf0) return *at = p, out;
      int length;
      out += read_put_unit(out, read_char(p, &length));
      p += 4;
      plain = 0;
    }
    while ((*p & 0xc0) == 0x80) p++;  // of a character that is said already
  }
#undef ODD
}

#else
uint16_t *read_widened(const uint8_t **at, uint16_t *out) {
  const uint8_t *p = *at;
  for (;;) {
    while (*p >= 0x20 && *p < 0x80 && *p != '<' && *p != '&' && *p != ']') *out++ = *p++;
    if (*p == '\t' || *p == '\n') {
      *out++ = *p++;
      continue;
    }
    if (*p < 0x80) break;
    int length;
    uint32_t c = read_char(p, &length);
    if (!read_is_char(c)) break;
    out += read_put_unit(out, c);
    p += length;
  }
  return *at = p, out;
}
#endif

// ---- UTF-16 ---------------------------------------------------------------------------------------

void read_add_utf16(AzaBuf *out, const uint16_t *units, size_t count) {
  aza_room(out, aza_times(count, 3) + 16);
  char *to = out->at + out->length;
  size_t i = 0;
  while (i < count) {
#if READ_NEON
    if (count - i >= 16) {
      uint16x8_t a = vld1q_u16(units + i), b = vld1q_u16(units + i + 8);
      if (vmaxvq_u16(vorrq_u16(a, b)) < 0x80) {
        vst1q_u8((uint8_t *)to, vuzp1q_u8(vreinterpretq_u8_u16(a), vreinterpretq_u8_u16(b)));
        to += 16;
        i += 16;
        continue;
      }
    }
#endif
    uint32_t c = units[i++];
    if (c >= 0xd800 && c < 0xe000) {
      if (c < 0xdc00 && i < count && units[i] >= 0xdc00 && units[i] < 0xe000) c = 0x10000 + ((c - 0xd800) << 10) + (units[i++] - 0xdc00u);
      else c = 0xfffd;
    }
    to += read_put_char(to, c);
  }
  written(out, to);
}

size_t read_to_utf16(AzaStr text, uint16_t *out) {
  const uint8_t *p = (const uint8_t *)text.at;
  size_t n = 0, at = 0;
  while (at < text.length) {
#if READ_NEON
    if (text.length - at >= 16) {
      uint8x16_t in = vld1q_u8(p + at);
      if (vmaxvq_u8(in) < 0x80) {
        if (out) {
          vst1q_u16(out + n, vmovl_u8(vget_low_u8(in)));
          vst1q_u16(out + n + 8, vmovl_high_u8(in));
        }
        n += 16;
        at += 16;
        continue;
      }
    }
#endif
    int broken, length = one_of(p + at, text.length - at, &broken);
    uint32_t c = length ? read_char(p + at, &length) : 0xfffd;
    at += (size_t)(length ? length : broken);
    uint16_t two[2];
    int units = read_put_unit(two, c);
    if (out) memcpy(out + n, two, (size_t)units * 2);
    n += (size_t)units;
  }
  return n;
}
