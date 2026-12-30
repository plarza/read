// Raw deflate (RFC 1951), for files of a book's size: a few to a hundred kilobytes in a block or two, so making the tables quickly counts as much as a loop that runs quickly.
// 64 bits are held at a time, which is several codes with all their extra bits.
#include <pthread.h>

#include "zip.h"

typedef uint32_t Entry;
// The low byte is how many bits it takes in all. A literal: LITERAL, and itself from bit 16. A length or distance: how many of its bits are the code from bit 8, the rest
// being extra ones, and its base from bit 16. OTHER: with SUB a further table, its size in bits from bit 8 and its place from bit 16; else END, or no code at all.
enum : uint32_t { LITERAL = 1u << 31, OTHER = 1 << 15, SUB = 1 << 14, END = 1 << 13 };
enum { LETTERS = 288, DISTANCES = 32, LONGEST = 15, LETTER_BITS = 9, DISTANCE_BITS = 8, SIZE_BITS = 7 };
// The most entries a whole code can need with those bits: 512 or 256, and what its further tables take.
enum { LETTER_ROOM = 852, DISTANCE_ROOM = 402 };
enum { BEYOND = 320 };  // what a step may write past where it began: the longest match, and a copy's last bytes

#define V(base, extra) (Entry)(base) << 16 | (extra)
static const Entry LENGTH_OF[31] = {
  V(3, 0), V(4, 0), V(5, 0), V(6, 0), V(7, 0), V(8, 0), V(9, 0), V(10, 0), V(11, 1), V(13, 1), V(15, 1), V(17, 1), V(19, 2), V(23, 2), V(27, 2), V(31, 2),
  V(35, 3), V(43, 3), V(51, 3), V(59, 3), V(67, 4), V(83, 4), V(99, 4), V(115, 4), V(131, 5), V(163, 5), V(195, 5), V(227, 5), V(258, 0), OTHER, OTHER,
};
static const Entry DISTANCE_OF[DISTANCES] = {
  V(1, 0), V(2, 0), V(3, 0), V(4, 0), V(5, 1), V(7, 1), V(9, 2), V(13, 2), V(17, 3), V(25, 3), V(33, 4), V(49, 4), V(65, 5), V(97, 5), V(129, 6), V(193, 6),
  V(257, 7), V(385, 7), V(513, 8), V(769, 8), V(1025, 9), V(1537, 9), V(2049, 10), V(3073, 10), V(4097, 11), V(6145, 11), V(8193, 12), V(12289, 12), V(16385, 13), V(24577, 13),
      OTHER, OTHER,
};
#undef V
typedef enum { OF_LETTERS, OF_DISTANCES, OF_SIZES } Kind;

static inline Entry entry_of(Kind kind, uint32_t symbol, uint32_t length) {
  if (kind == OF_SIZES) return symbol << 16 | length;
  if (kind == OF_LETTERS && symbol < 256) return LITERAL | symbol << 16 | length;
  if (kind == OF_LETTERS && symbol == 256) return OTHER | END | length;
  return (kind == OF_LETTERS ? LENGTH_OF[symbol - 257] : DISTANCE_OF[symbol]) + (length << 8 | length);
}

// The code after `code`, which is written backwards, as the stream holds it: `ones` is `length` ones, and `code` isn't.
static inline uint32_t next_code(uint32_t code, uint32_t ones) {
  uint32_t bit = 0x80000000u >> __builtin_clz(code ^ ones);
  return (code & (bit - 1)) | bit;
}

// The symbols that have a code: each with its length in the low four bits.
typedef struct { uint16_t symbol, code, length; } Code;
typedef struct {
  uint16_t list[LETTERS];
  uint32_t count;
  Code made[LETTERS];                                            // once the table is: the shortest first
} Codes;
static inline void add_code(Codes *c, uint32_t symbol, uint32_t length) { c->list[c->count++] = (uint16_t)(symbol << 4 | length); }

// A canonical code as a table. False: more codes than there is room for, or too few (but for a single one, of one bit, and none at all).
static bool make_table(Entry *table, uint32_t bits, Kind kind, Codes *codes) {
  uint16_t of_length[LONGEST + 2] = {0}, at[LONGEST + 1];
  for (uint32_t k = 0; k < codes->count; k++) of_length[codes->list[k] & 15]++;
  uint32_t used = 0, sum = 0;
  for (uint32_t k = 1; k <= LONGEST; k++) {
    at[k] = (uint16_t)sum;
    sum += of_length[k];
    used += (uint32_t)of_length[k] << (LONGEST - k);
  }
  if (used > 1u << LONGEST) return false;
  Code *next = codes->made;
  if (used < 1u << LONGEST) {
    if (codes->count > 1 || (codes->count == 1 && of_length[1] != 1) || kind == OF_SIZES) return false;
    if (codes->count) *next = (Code){codes->list[0] >> 4, 0, 1};
    Entry only = codes->count ? entry_of(kind, next->symbol, 1) : OTHER;
    for (uint32_t k = 0; k < 1u << bits; k += 2) table[k] = only, table[k + 1] = OTHER;
    return true;
  }
  for (uint32_t k = 0; k < codes->count; k++) {
    uint16_t length = codes->list[k] & 15;
    next[at[length]++] = (Code){codes->list[k] >> 4, 0, length};
  }
  // Shorter codes first, in a table that doubles for every bit more: each is written once, and copied with the rest.
  uint32_t code = 0, length = next->length, size = 1u << length;
  for (;; next++) {
    for (; length < next->length && length < bits; length++, size <<= 1) memcpy(table + size, table, size * sizeof *table);
    if (next->length > bits) break;
    next->code = (uint16_t)code;
    table[code] = entry_of(kind, next->symbol, length);
    if (code == size - 1) {
      for (; length < bits; length++, size <<= 1) memcpy(table + size, table, size * sizeof *table);
      return true;
    }
    code = next_code(code, size - 1);
  }
  // Those longer than the table's bits share further tables, one for each beginning.
  uint32_t end = 1u << bits, mask = end - 1, begun = UINT32_MAX, start = 0, left = 0;
  for (length = bits;; next++, left--) {
    if (next->length > length) length = next->length, left = of_length[length];
    if ((code & mask) != begun) {
      begun = code & mask;
      start = end;
      uint32_t more = length - bits, taken = left;
      while (taken < 1u << more) more++, taken = (taken << 1) + of_length[bits + more];
      end = start + (1u << more);
      table[begun] = OTHER | SUB | start << 16 | more << 8 | bits;
    }
    next->code = (uint16_t)code;
    Entry entry = entry_of(kind, next->symbol, length - bits);
    for (uint32_t k = start + (code >> bits); k < end; k += 1u << (length - bits)) table[k] = entry;
    if (code == (1u << length) - 1) return true;
    code = next_code(code, (1u << length) - 1);
  }
}

// Most of what text is packed into is matches whose length, and the code of whose distance, are ten bits or so in all. So one look can find a whole match, but for the
// distance's extra bits, which are read where they stand. A literal is found in the same way: as a match one byte long, whose source is the entry itself. Then nothing has to be
// guessed, and a step is one look, a shift and a copy.
// From bit 0 how many bits it takes in all, from bit 8 how many of them come before the extra ones, from bit 16 the length, from bit 32 the distance's base, from bit 48 a
// literal. A length above the distance: no such entry, and the symbol is read by itself.
typedef uint64_t Step;
enum : uint64_t { ITSELF = 1u << 31, NO_STEP = 63 << 16 };
enum { FEW = 2048, FEW_STEP_BITS = 8 };   // for less input than that, steps of so many bits: they take less time to make than they save
enum { STEP_BITS = 11, STEP_ROOM = (1 << STEP_BITS) + 4, STEP_LONGEST = 32 };

typedef struct {
  Entry letters[LETTER_ROOM], distances[DISTANCE_ROOM];
  uint64_t step_mask;
  Step steps[STEP_ROOM];
} Tables;

static void make_steps(Tables *t, const Codes *codes, uint32_t bits) {
  uint32_t size = 1u << bits;
  t->step_mask = size - 1;
  for (uint32_t k = 0; k < size; k++) t->steps[k] = NO_STEP;
  Step far[1 << DISTANCE_BITS];
  for (uint32_t k = 0; k < 1 << DISTANCE_BITS; k++) {
    Entry e = t->distances[k];
    far[k] = e & OTHER ? 31 << 8 : (Step)(e >> 16) << 32 | (e & 0xf00) | (e & 63);
  }
  for (const Code *c = codes->made, *end = c + codes->count; c < end && c->length <= bits; c++) {
    if (c->symbol < 256) {
      Step step = (Step)c->symbol << 48 | 1ull << 32 | 1 << 16 | ITSELF | (uint32_t)c->length << 8 | c->length;
      for (uint32_t k = c->code; k < size; k += 1u << c->length) t->steps[k] = step;
      continue;
    }
    if (c->symbol == 256) continue;
    Entry e = LENGTH_OF[c->symbol - 257];
    uint32_t extra = e & 63, all = c->length + extra;
    if (e & OTHER || all >= bits || e >> 16 > STEP_LONGEST - 3) continue;
    for (uint32_t more = 0; more < 1u << extra; more++) {
      // A distance's code has what bits are left; its entry has only this length to be added.
      Step length = ((e >> 16) + more) << 16 | all << 8 | all;
      uint32_t left = bits - all;
      for (uint32_t k = 0; k < 1u << left; k++) {
        Step d = far[k & ((1 << DISTANCE_BITS) - 1)];
        t->steps[c->code | more << c->length | k << all] = (d >> 8 & 31) <= left ? d + length : NO_STEP;
      }
    }
  }
}

static Tables fixed;                 // of the codes the format itself names
static void make_fixed(void) {
  Codes codes = {0}, distances = {0};
  for (uint32_t k = 0; k < LETTERS; k++) add_code(&codes, k, k < 144 ? 8 : k < 256 ? 9 : k < 280 ? 7 : 8);
  for (uint32_t k = 0; k < DISTANCES; k++) add_code(&distances, k, 5);
  make_table(fixed.letters, LETTER_BITS, OF_LETTERS, &codes);
  make_table(fixed.distances, DISTANCE_BITS, OF_DISTANCES, &distances);
  make_steps(&fixed, &codes, STEP_BITS);
}

typedef struct { const uint8_t *in, *end; uint64_t bits; uint32_t count; } Input;   // `count` of the bits are counted as read; what is above them is right or 0

// Near the input's end: as many as there are.
static inline void refill_last(Input *s) {
  while (s->count <= 56 && s->in < s->end) s->bits |= (uint64_t)*s->in++ << s->count, s->count += 8;
}
static inline void refill_wide(Input *s) {
  s->bits |= aza_le64(s->in) << s->count;
  s->in += (63 - s->count) >> 3;
  s->count |= 56;
}
static inline void refill(Input *s) {
  if (s->end - s->in < 8) refill_last(s);
  else refill_wide(s);
}
static inline void take(Input *s, uint32_t bits) { s->bits >>= bits, s->count -= bits; }

static bool read_tables(Input *s, Tables *tables) {
  static const uint8_t ORDER[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
  refill(s);
  uint32_t letter_count = (s->bits & 31) + 257, distance_count = (s->bits >> 5 & 31) + 1, size_count = (s->bits >> 10 & 15) + 4;
  if (s->count < 14 || letter_count > 286 || distance_count > 30) return false;
  take(s, 14);
  uint8_t sizes[19] = {0};
  for (uint32_t k = 0; k < size_count; k++) {
    if (s->count < 3) refill(s);
    if (s->count < 3) return false;
    sizes[ORDER[k]] = s->bits & 7;
    take(s, 3);
  }
  Codes codes, distances;
  codes.count = distances.count = 0;
  for (uint32_t k = 0; k < 19; k++) if (sizes[k]) add_code(&codes, k, sizes[k]);
  Entry table[1 << SIZE_BITS];
  if (!make_table(table, SIZE_BITS, OF_SIZES, &codes)) return false;
  codes.count = 0;
  uint32_t all = letter_count + distance_count, last = 0;
  bool ends = false;
  for (uint32_t k = 0; k < all;) {
    if (s->count < 14) refill(s);
    Entry e = table[s->bits & ((1 << SIZE_BITS) - 1)];
    uint32_t symbol = e >> 16, bits = e & 255, times = 1;
    if (symbol >= 16) {
      uint32_t extra = symbol == 16 ? 2 : symbol == 17 ? 3 : 7;
      if (symbol == 16 && k == 0) return false;
      if (symbol > 16) last = 0;
      times = (uint32_t)(s->bits >> bits & ((1u << extra) - 1)) + (symbol == 18 ? 11 : 3);
      bits += extra;
    } else {
      last = symbol;
    }
    if (bits > s->count || times > all - k) return false;
    take(s, bits);
    if (!last) { k += times; continue; }
    for (; times; times--, k++) {
      if (k < letter_count) add_code(&codes, k, last), ends |= k == 256;
      else add_code(&distances, k - letter_count, last);
    }
  }
  if (!ends || !make_table(tables->letters, LETTER_BITS, OF_LETTERS, &codes) || !make_table(tables->distances, DISTANCE_BITS, OF_DISTANCES, &distances)) return false;
  make_steps(tables, &codes, s->end - s->in < FEW ? FEW_STEP_BITS : STEP_BITS);
  return true;
}

static inline void copy8(uint8_t *to, const uint8_t *from) { uint64_t n; memcpy(&n, from, 8); memcpy(to, &n, 8); }
static inline void copy16(uint8_t *to, const uint8_t *from) {
  typedef uint8_t Wide __attribute__((vector_size(16)));
  Wide n;
  memcpy(&n, from, 16);
  memcpy(to, &n, 16);
}
// Up to 31 bytes past its end are written too.
static inline uint8_t *repeat(uint8_t *out, uint32_t distance, uint32_t length) {
  const uint8_t *from = out - distance;
  uint8_t *end = out + length;
  if (__builtin_expect(distance >= 16, 1)) {
    copy16(out, from);
    copy16(out + 16, from + 16);
    for (out += 32, from += 32; out < end; out += 16, from += 16) copy16(out, from);
  } else if (distance == 1) {
    memset(out, *from, length);
  } else {
    // What repeats is shorter than a copy: the first eight by themselves, then from as many whole repeats back as make eight.
    if (distance < 8) {
      for (int k = 0; k < 8; k++) out[k] = from[k];
      out += 8;
      from = out - distance * ((7 + distance) / distance);
    }
    for (; out < end; out += 8, from += 8) copy8(out, from);
  }
  return end;
}

#define LETTER(bits) letters[(bits) & ((1 << LETTER_BITS) - 1)]
#define DISTANCE(bits) distances[(bits) & ((1 << DISTANCE_BITS) - 1)]
#define FURTHER(table, e, bits) (table)[(e >> 16) + (uint32_t)((bits) & ((1u << (e >> 8 & 15)) - 1))]
// A length or distance: its base, and what the extra bits after its code say.
static inline uint32_t value_of(Entry e, uint64_t bits) { return (e >> 16) + (uint32_t)((bits & ((1ull << (e & 63)) - 1)) >> (e >> 8 & 15)); }

typedef enum { MORE, FULL, OVER, BAD } How;   // the input's end is near; the output's end; the block's; damage

// By the low six bits of `by`, which is all the processor looks at; said so that nothing is spent on cutting the others off, as every step waits for this.
static inline uint64_t shift(uint64_t bits, uint64_t by) {
#ifdef __aarch64__
  __asm__("lsr %0, %1, %2" : "=r"(bits) : "r"(bits), "r"(by));
  return bits;
#else
  return bits >> (by & 63);
#endif
}

// While neither end is near.
static How run(Input *s, const Tables *tables, const uint8_t *begin, uint8_t **at, const uint8_t *full) {
  const Entry *restrict letters = tables->letters, *restrict distances = tables->distances;
  const Step *restrict steps = tables->steps;
  const uint64_t mask = tables->step_mask;
  uint64_t bits = s->bits;
  uint32_t count = s->count;                                    // only its low six bits count, so that a whole entry can be taken from it
  const uint8_t *in = s->in, *last = s->end - 16;
  uint8_t *out = *at;
  How how = MORE;
#define REFILL() (bits |= aza_le64(in) << (count & 63), in += (63 - (count & 63)) >> 3, count |= 56)
#define TAKE(e) (bits = shift(bits, e), count -= (uint32_t)(e))
  while (in <= last) {
    if (__builtin_expect(out >= full, 0)) { how = FULL; break; }
    // 56 bits or more, and a step takes 24 at most. The step is found by its number alone, and its address made beside that: two steps on, all waits for the finding.
    REFILL();
#define STEP()                                                                                                                                                   \
    {                                                                                                                                                            \
      size_t which = (size_t)(bits & mask);                                                                                                                                \
      Step step = steps[which];                                                                                                                                  \
      __asm__("" : "+r"(which));                                                                                                                                 \
      size_t distance = (size_t)((step >> 32 & 0x7fff) + ((bits & ((1ull << (step & 63)) - 1)) >> (step >> 8 & 31))), length = step >> 16 & 63;                  \
      if (__builtin_expect(distance < length || distance > (size_t)(out - begin), 0)) goto by_itself;                                                            \
      const uint8_t *from = step & ITSELF ? (const uint8_t *)&steps[which] + 6 : out - distance;                                                                 \
      TAKE(step);                                                                                                                                                \
      copy16(out, from);                                                                                                                                         \
      copy16(out + 16, from + 16);                                                                                                                               \
      out += length;                                                                                                                                             \
    }
    STEP()
    STEP()
    continue;
  by_itself:
    REFILL();
    Entry e = LETTER(bits);
    if (!(e & LITERAL) && e & SUB) {
      TAKE(LETTER_BITS);
      e = FURTHER(letters, e, bits);
    }
    if (e & LITERAL) {
      *out++ = (uint8_t)(e >> 16);
      TAKE(e);
      continue;
    }
    if (e & OTHER) {
      how = e & END ? OVER : BAD;
      TAKE(e);
      break;
    }
    uint32_t length = value_of(e, bits);
    TAKE(e);
    e = DISTANCE(bits);
    if (e & SUB) {
      TAKE(DISTANCE_BITS);
      e = FURTHER(distances, e, bits);
    }
    if (e & OTHER) { how = BAD; break; }
    uint32_t distance = value_of(e, bits);
    TAKE(e);
    if (distance > (size_t)(out - begin)) { how = BAD; break; }
    out = repeat(out, distance, length);
  }
  *s = (Input){in, s->end, bits, count & 63};
  *at = out;
  return how;
}

// The input's last bytes: a symbol at a time, none of which may take more bits than there are.
static How run_last(Input *s, const Tables *tables, const uint8_t *begin, uint8_t **at, const uint8_t *full) {
  const Entry *letters = tables->letters, *distances = tables->distances;
  while (*at < full) {
    refill_last(s);
    Entry e = LETTER(s->bits);
    if (!(e & LITERAL) && e & SUB) {
      if (s->count < LETTER_BITS) return BAD;
      take(s, LETTER_BITS);
      e = FURTHER(letters, e, s->bits);
    }
    uint32_t bits = e & 63;
    if (bits > s->count) return BAD;
    if (e & LITERAL) {
      *(*at)++ = (uint8_t)(e >> 16);
      take(s, bits);
      continue;
    }
    uint32_t length = value_of(e, s->bits);
    take(s, bits);
    if (e & OTHER) return e & END ? OVER : BAD;
    refill_last(s);
    e = DISTANCE(s->bits);
    if (e & SUB) {
      if (s->count < DISTANCE_BITS) return BAD;
      take(s, DISTANCE_BITS);
      e = FURTHER(distances, e, s->bits);
    }
    if (e & OTHER || (e & 63) > s->count) return BAD;
    uint32_t distance = value_of(e, s->bits);
    take(s, e & 63);
    if (distance > (size_t)(*at - begin)) return BAD;
    *at = repeat(*at, distance, length);
  }
  return FULL;
}

bool read_inflate(AzaStr packed, size_t most, AzaBuf *out) {
  static pthread_once_t once = PTHREAD_ONCE_INIT;
  Input s = {.in = (const uint8_t *)packed.at, .end = (const uint8_t *)packed.at + packed.length};
  size_t start = out->length, made = 0;
  bool whole = false, last = false;
  // Text is a third or a quarter of its size here: room for that at once, and for more only as more comes.
  size_t room = packed.length < SIZE_MAX / 8 ? packed.length * 4 + 1024 : SIZE_MAX / 2;
  aza_room(out, (room < most ? room : most) + BEYOND);
  Tables own;
  while (made < most) {
    if (last) { whole = true; break; }
    refill(&s);
    if (s.count < 3) break;
    last = s.bits & 1;
    uint32_t type = s.bits >> 1 & 3;
    take(&s, 3);
    if (type == 0) {
      // As it is, from the next whole byte on.
      s.in -= s.count >> 3;
      s.bits = 0, s.count = 0;
      if (s.end - s.in < 4 || (aza_le16(s.in) ^ aza_le16(s.in + 2)) != 0xffff) break;
      size_t length = aza_le16(s.in), left = (size_t)(s.end - s.in) - 4, some = length < left ? length : left;
      if (some > most - made) some = most - made;
      out->length = start + made;
      aza_add(out, aza_bytes(s.in + 4, some));
      made += some;
      if (some < length) break;
      s.in += 4 + length;
      continue;
    }
    if (type == 3 || (type == 2 && !read_tables(&s, &own))) break;
    if (type == 1) pthread_once(&once, make_fixed);
    const Tables *tables = type == 1 ? &fixed : &own;
    How how = FULL;
    while (how == FULL && made < most) {
      size_t have = out->room - 1 - start - made;
      if (have < BEYOND * 2 && have < most - made + BEYOND) {
        size_t more = made > 1 << 16 ? made : 1 << 16;
        out->length = start + made;
        aza_room(out, (more < most - made ? more : most - made) + BEYOND);
        have = out->room - 1 - start - made;
      }
      uint8_t *begin = (uint8_t *)out->at + start, *at = begin + made;
      const uint8_t *full = at + (have - BEYOND < most - made ? have - BEYOND : most - made);
      how = s.end - s.in < 16 ? MORE : run(&s, tables, begin, &at, full);
      if (how == MORE) how = run_last(&s, tables, begin, &at, full);
      made = (size_t)(at - begin);
    }
    if (how == BAD) break;
  }
  if (made >= most) made = most, whole = true;
  out->length = start + made;
  out->at[out->length] = 0;
  return whole;
}
