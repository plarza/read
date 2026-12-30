// What a search finds in a text: its words in order, whatever stands between them, the last one perhaps unfinished; case and accents don't matter. A match begins
// where a word does, but in the scripts that write no spaces. Text is looked through sixteen bytes at a time for where one may begin, and compared letter by letter there.
#include "library_inside.h"
#include "base/unicode.h"
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

// ---- letters
// What a character is to a search: a gap, a letter as it's compared (perhaps two or three: ß is ss), or a sign that belongs to the letter before it.
typedef enum { GAP, LETTER, SIGN } Kind;
enum { SEVERAL = 1u << 27, OPEN = 1u << 28, KIND = 30 };        // above a letter of 21 bits

// Accents, vowel points and what only says where a word may break. The signs of Indic scripts, and those that make が of か, are letters: without them it's another word.
typedef struct { uint32_t from, to; } Range;
static bool in(const Range *ranges, size_t count, uint32_t c) {
  for (size_t i = 0; i < count; i++) if (c >= ranges[i].from && c <= ranges[i].to) return true;
  return false;
}

static bool is_sign(uint32_t c) {
  static const Range signs[] = {{0xad, 0xad}, {0x300, 0x36f}, {0x483, 0x489}, {0x610, 0x61a}, {0x64b, 0x65f}, {0x670, 0x670}, {0x1ab0, 0x1aff}, {0x1dc0, 0x1dff}, {0x200c, 0x200d},
                                {0x2060, 0x2060}, {0x20d0, 0x20ff}, {0xfe00, 0xfe0f}, {0xfe20, 0xfe2f}, {0xfeff, 0xfeff}};
  static const Range some[] = {{0x591, 0x5c7}, {0x6d6, 0x6ed}};   // Hebrew's and Arabic's, with a few letters among them
  return in(signs, sizeof signs / sizeof *signs, c) || (in(some, 2, c) && aza_is_mark(c));
}

static bool is_open(uint32_t c) {
  static const Range open[] = {{0xe00, 0xeff}, {0x1000, 0x109f}, {0x1780, 0x17ff}, {0x3005, 0x3007}, {0x3040, 0x312f}, {0x31f0, 0x31ff}, {0x3400, 0x4dbf}, {0x4e00, 0x9fff},
                               {0xf900, 0xfaff}, {0xff66, 0xff9f}, {0x20000, 0x3ffff}};
  return in(open, sizeof open / sizeof *open, c);
}

static int fold_whole(uint32_t c, uint32_t out[3]) {
  if (c == 0xdf || c == 0x1e9e) return out[0] = out[1] = 's', 2;
  uint32_t parts[18], lower[3];
  size_t count = aza_decompose(c, parts), kept = 0;
  bool ligature = c >= 0xfb00 && c <= 0xfb06;
  for (size_t i = 0; i < count; i++) {
    if (i && is_sign(parts[i])) continue;
    if (kept == 3 || (i && !ligature && !aza_is_mark(parts[i]))) return out[0] = aza_lower(c, lower) == 1 ? lower[0] : c, 1;   // one character that is several letters stays one
    aza_lower(parts[i], lower);
    out[kept++] = lower[0] == 0x3c2 ? 0x3c3 : lower[0];         // the sigma that ends a word
  }
  return (int)kept;
}

static uint32_t look_up(uint32_t c) {
  if (is_sign(c)) return (uint32_t)SIGN << KIND | c;
  if (!aza_is_alphanumeric(c) && !aza_is_mark(c)) return 0;
  uint32_t to[3];
  int count = fold_whole(c, to);
  return (uint32_t)LETTER << KIND | (is_open(c) ? OPEN : 0) | (count > 1 ? SEVERAL | c : to[0]);
}

// The first 65,536 are looked up once, a page of 256 at a time.
static _Atomic(uint32_t *) pages[256];
static const uint32_t *make_page(uint32_t page) {
  uint32_t *made = AZA_ARRAY(uint32_t, 256), *there = NULL;
  for (uint32_t i = 0; i < 256; i++) made[i] = look_up(page << 8 | i);
  if (atomic_compare_exchange_strong(&pages[page], &there, made)) return made;
  free(made);
  return there;
}
static inline uint32_t letter_of(uint32_t c) {
  if (c > 0xffff) return look_up(c);
  const uint32_t *page = atomic_load_explicit(&pages[c >> 8], memory_order_acquire);
  return (page ? page : make_page(c >> 8))[c & 255];
}
static inline Kind kind_of(uint32_t letter) { return (Kind)(letter >> KIND); }
static inline int letters_in(uint32_t letter, uint32_t out[3]) {
  if (letter & SEVERAL) return fold_whole(letter & 0x1fffff, out);
  out[0] = letter & 0x1fffff;
  return 1;
}

void match_warm(void) { for (uint32_t c = 0; c < 0x10000; c += 256) letter_of(c); }

static inline uint32_t take(const uint8_t *at, const uint8_t *end, const uint8_t **next) {
  uint32_t c = *at;
  size_t more = c < 0xc0 ? 0 : c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
  if (!more || (size_t)(end - at) <= more) return *next = at + 1, c < 0x80 ? c : 0xfffd;
  c &= 0x3fu >> more;
  for (size_t i = 1; i <= more; i++) c = c << 6 | (at[i] & 63);
  *next = at + 1 + more;
  return c;
}

static uint32_t letter_before(const uint8_t *text, const uint8_t *at) {   // signs aside
  while (at > text) {
    const uint8_t *from = at - 1, *next;
    while (from > text && (*from & 0xc0) == 0x80 && at - from < 4) from--;
    uint32_t letter = letter_of(take(from, at, &next));
    if (kind_of(letter) != SIGN) return letter;
    at = from;
  }
  return 0;
}

// ---- keys: what an index knows a word by, its first letters
static inline uint64_t key_on(uint64_t key, uint32_t letter) { return (key ^ letter) * 0x9e3779b97f4a7c15 ^ (key >> 29); }
enum { OPEN_KEY = 2 };                                          // of a script without spaces every character begins a word: two are kept of each

void text_keys(AzaStr text, void (*key)(void *context, uint64_t key), void *context) {
  const uint8_t *at = (const uint8_t *)text.at, *end = at + text.length;
  bool inside = false;
  while (at < end) {
    const uint8_t *next, *on;
    uint32_t letter = letter_of(take(at, end, &next));
    if (kind_of(letter) != LETTER) {
      inside &= kind_of(letter) == SIGN;
      at = next;
      continue;
    }
    if (!inside || (letter & OPEN)) {
      uint64_t k = 0;
      int count = 0, most = letter & OPEN ? OPEN_KEY : WORD_KEY;
      uint32_t l = letter;
      for (on = next; count < most && kind_of(l) != GAP;) {
        uint32_t to[3];
        int several = kind_of(l) == LETTER ? letters_in(l, to) : 0;
        for (int i = 0; i < several && count < most; i++, count++) key(context, k = key_on(k, to[i]));
        if (on == end) break;
        l = letter_of(take(on, end, &on));
      }
    }
    inside = !(letter & OPEN);                                  // what follows such a character begins a word too
    at = next;
  }
}

// ---- a query

static void allow(Query *q, int place, uint8_t byte, uint8_t bit) {
  q->low[place][byte & 15] |= bit;
  q->high[place][byte >> 4] |= bit;
}

static void allow_ascii(Query *q, int place, uint32_t letter, uint8_t bit) {
  allow(q, place, (uint8_t)letter, bit);
  if (letter >= 'a' && letter <= 'z') allow(q, place, (uint8_t)(letter - 32), bit);
}

// Which three bytes a match may begin with. More than those do no harm: they're compared.
static void make_filter(Query *q) {
  // Of ASCII: three letters; two, and then anything else (an accent of the second's own, say); one and anything else; or none.
  enum { PLAIN = 1, TWO = 2, ONE = 4, LEAD = 8, OTHERS = 16 };
  uint32_t first = q->letters[0];
  int32_t letters = q->words[0].to;
  bool second = letters > 1 && q->letters[1] < 0x80, third = second && letters > 2 && q->letters[2] < 0x80;
  for (int b = 0; b < 256; b++) allow(q, 2, (uint8_t)b, first < 0x80 ? (uint8_t)(ONE | LEAD | (b >= 0x80 ? TWO : third ? 0 : PLAIN)) : 255);
  if (first < 0x80) {
    allow_ascii(q, 0, first, PLAIN | TWO | ONE);
    if (second) allow_ascii(q, 1, q->letters[1], PLAIN | TWO);
    else for (int b = 0; b < 128; b++) allow(q, 1, (uint8_t)b, PLAIN | TWO);
    if (third) allow_ascii(q, 2, q->letters[2], PLAIN);
    for (int b = 128; b < 256; b++) allow(q, 1, (uint8_t)b, ONE);
    // A letter with an accent, or a ligature, may stand for it.
    for (int b = 0xc2; b < 0xf5; b++) allow(q, 0, (uint8_t)b, LEAD);
    for (int b = 0x80; b < 0xc0; b++) allow(q, 1, (uint8_t)b, LEAD);
    return;
  }
  uint8_t bits[256] = {0}, next = OTHERS;
  for (uint32_t c = 0x80; c < 0x10000; c++) {
    uint32_t letter = letter_of(c), to[3];
    if (kind_of(letter) != LETTER) continue;
    letters_in(letter, to);
    if (to[0] != first) continue;
    AzaBuf bytes = {0};
    aza_add_char(&bytes, c);
    uint8_t lead = (uint8_t)bytes.at[0];
    if (!bits[lead]) bits[lead] = next, next = next == 128 ? OTHERS : (uint8_t)(next << 1);
    allow(q, 0, lead, bits[lead]);
    allow(q, 1, (uint8_t)bytes.at[1], bits[lead]);
    aza_free(&bytes);
  }
  for (int b = 0xf0; b < 0xf5; b++) allow(q, 0, (uint8_t)b, LEAD);
  for (int b = 0x80; b < 0xc0; b++) allow(q, 1, (uint8_t)b, LEAD);
}

bool query_make(Query *q, AzaStr typed) {
  *q = (Query){0};
  const uint8_t *at = (const uint8_t *)typed.at, *end = at + typed.length;
  int32_t letters = 0;
  bool inside = false, room = true;
  while (at < end && room) {
    uint32_t letter = letter_of(take(at, end, &at)), to[3];
    if (kind_of(letter) == SIGN) continue;
    if (kind_of(letter) == GAP) {
      inside = false;
      continue;
    }
    int several = letters_in(letter, to);
    room = letters + several <= QUERY_LETTERS && (inside || q->count < QUERY_WORDS);
    if (!room) break;
    if (!inside) q->words[q->count++] = (QueryWord){letters, letters, false};
    QueryWord *word = &q->words[q->count - 1];
    if (word->from == letters) q->anywhere |= q->count == 1 && (letter & OPEN);
    for (int i = 0; i < several; i++) q->letters[letters++] = to[i];
    word->to = letters;
    word->open = letter & OPEN;
    inside = true;
  }
  for (int32_t w = 0; w < q->count; w++) {
    int32_t most = is_open(q->letters[q->words[w].from]) ? OPEN_KEY : WORD_KEY;
    for (int32_t i = q->words[w].from; i < q->words[w].to && i < q->words[w].from + most; i++) q->keys[w] = key_on(q->keys[w], q->letters[i]);
  }
  if (q->count) make_filter(q);
  return q->count > 0;
}

// Whether all of it stands here, and where it ends.
static bool stands(const Query *q, const uint8_t *at, const uint8_t *end, const uint8_t **over) {
  for (int32_t w = 0; w < q->count; w++) {
    int32_t i = q->words[w].from, to = q->words[w].to;
    while (i < to) {
      if (at == end) return false;
      uint32_t letter = letter_of(take(at, end, &at)), is[3];
      if (kind_of(letter) == SIGN) continue;
      if (kind_of(letter) == GAP) return false;
      int several = letters_in(letter, is);
      if (several > to - i) return false;                       // it would end inside a character
      for (int k = 0; k < several; k++) if (is[k] != q->letters[i++]) return false;
    }
    const uint8_t *next = at;
    bool gap = q->words[w].open, last = w == q->count - 1;
    *over = at;
    for (; at < end; at = next) {
      uint32_t c = take(at, end, &next), letter = letter_of(c);
      if (kind_of(letter) == SIGN) {
        if (last && aza_is_mark(c)) *over = next;               // the last letter's own accent
      } else if (kind_of(letter) == GAP) {
        if (last) return true;
        gap = true;
      } else if (!last) {
        if (!gap) return false;                                 // the word goes on
        break;
      } else {
        if (q->words[w].open || (letter & OPEN)) return true;
        *over = next;
      }
    }
    if (!last && at == end) return false;
  }
  return true;
}

static bool may_begin(const Query *q, const uint8_t *text, const uint8_t *at) {
  uint32_t before = letter_before(text, at);
  return q->anywhere || kind_of(before) != LETTER || (before & OPEN);
}

bool query_next(const Query *q, AzaStr text, size_t from, size_t *start, size_t *end) {
  const uint8_t *all = (const uint8_t *)text.at, *last = all + text.length, *over;
  size_t i = from;
#define TRY(place)                                                                              \
  do {                                                                                          \
    const uint8_t *at_ = all + (place);                                                         \
    if (may_begin(q, all, at_) && stands(q, at_, last, &over)) {                                \
      *start = (place);                                                                         \
      *end = (size_t)(over - all);                                                              \
      return true;                                                                              \
    }                                                                                           \
  } while (0)
#ifdef __ARM_NEON
  uint8x16_t low[3], high[3], half = vdupq_n_u8(15), before = vdupq_n_u8(0);
  for (int k = 0; k < 3; k++) low[k] = vld1q_u8(q->low[k]), high[k] = vld1q_u8(q->high[k]);
#define MAY(bytes, k) vandq_u8(vqtbl1q_u8(low[k], vandq_u8(bytes, half)), vqtbl1q_u8(high[k], vshrq_n_u8(bytes, 4)))
  uint8x16_t anywhere = vdupq_n_u8(q->anywhere ? 0 : 255);
  if (i) before = vsetq_lane_u8(all[i - 1], before, 15);
  for (; i + 18 <= text.length; i += 16) {                      // two bytes more than it goes on by
    uint8x16_t a = vld1q_u8(all + i), b = vld1q_u8(all + i + 1), c = vld1q_u8(all + i + 2), p = vextq_u8(before, a, 15);
    uint8x16_t hits = vandq_u8(vandq_u8(MAY(a, 0), MAY(b, 1)), MAY(c, 2));
    uint8x16_t word = vorrq_u8(vcltq_u8(vsubq_u8(vorrq_u8(p, vdupq_n_u8(32)), vdupq_n_u8('a')), vdupq_n_u8(26)), vcltq_u8(vsubq_u8(p, vdupq_n_u8('0')), vdupq_n_u8(10)));
    hits = vbicq_u8(vtstq_u8(hits, hits), vandq_u8(word, anywhere));
    before = a;
    uint64_t mask = vget_lane_u64(vreinterpret_u64_u8(vshrn_n_u16(vreinterpretq_u16_u8(hits), 4)), 0) & 0x8888888888888888;
    for (; mask; mask &= mask - 1) TRY(i + (size_t)__builtin_ctzll(mask) / 4);
  }
#undef MAY
#endif
  for (; i < text.length; i++) {
    uint8_t may = 255;
    for (size_t k = 0; k < 3 && i + k < text.length; k++) may &= q->low[k][all[i + k] & 15] & q->high[k][all[i + k] >> 4];
    if (may) TRY(i);
  }
#undef TRY
  return false;
}

// ---- between the bytes here and the units everybody else counts

size_t text_units(AzaStr text) {
  const uint8_t *at = (const uint8_t *)text.at, *end = at + text.length;
  size_t count = 0;
#ifdef __ARM_NEON
  for (; end - at >= 16; at += 16) {
    uint8x16_t b = vld1q_u8(at);
    // Every byte that begins a character, and those of four bytes twice.
    count += vaddvq_u8(vaddq_u8(vshrq_n_u8(vcgeq_s8(vreinterpretq_s8_u8(b), vdupq_n_s8(-64)), 7), vshrq_n_u8(vcgeq_u8(b, vdupq_n_u8(0xf0)), 7)));
  }
#endif
  for (; at < end; at++) count += ((*at & 0xc0) != 0x80) + (*at >= 0xf0);
  return count;
}

void text_add_units(AzaBuf *out, const uint16_t *units, int32_t length) {
  aza_room(out, (size_t)length * 3);
  uint8_t *to = (uint8_t *)out->at + out->length;
  for (int32_t i = 0; i < length; i++) {
    uint32_t c = units[i];
    if (c < 0x80) {
      *to++ = (uint8_t)c;
    } else if (c < 0x800) {
      *to++ = (uint8_t)(0xc0 | c >> 6);
      *to++ = (uint8_t)(0x80 | (c & 63));
    } else if ((c & 0xfc00) == 0xd800 && i + 1 < length && (units[i + 1] & 0xfc00) == 0xdc00) {
      c = 0x10000 + ((c - 0xd800) << 10) + (units[++i] - 0xdc00u);
      *to++ = (uint8_t)(0xf0 | c >> 18);
      *to++ = (uint8_t)(0x80 | (c >> 12 & 63));
      *to++ = (uint8_t)(0x80 | (c >> 6 & 63));
      *to++ = (uint8_t)(0x80 | (c & 63));
    } else {
      *to++ = (uint8_t)(0xe0 | c >> 12);
      *to++ = (uint8_t)(0x80 | (c >> 6 & 63));
      *to++ = (uint8_t)(0x80 | (c & 63));
    }
  }
  out->length = (size_t)(to - (uint8_t *)out->at);
  out->at[out->length] = 0;
}

int32_t read_search_in(const uint16_t *words, int32_t length, AzaStr query, ReadSpan *out, int32_t most) {
  Query q;
  if (length <= 0 || most <= 0 || !query_make(&q, query)) return 0;
  AzaBuf text = {0};
  text_add_units(&text, words, length);
  int32_t count = 0;
  size_t at = 0, start, end, units = 0;
  AzaStr all = aza_all(&text);
  while (count < most && query_next(&q, all, at, &start, &end)) {
    int32_t from = (int32_t)(units += text_units(aza_upto(aza_from(all, at), start - at)));
    units += text_units(aza_upto(aza_from(all, start), end - start));
    out[count++] = (ReadSpan){from, (int32_t)units};
    at = end;
  }
  aza_free(&text);
  return count;
}
