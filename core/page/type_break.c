// Where a line of unspaced text may end, by Unicode's rules (UAX 14) with what Japanese asks for beside them (kinsoku: no small kana and no long mark begins a line),
// and where a word can be broken with a hyphen. Thai, Lao, Khmer and Burmese have no sign between words: there the system's dictionary says.
#include "type_inside.h"

#include <stdalign.h>
#include <stdlib.h>

// ---- lines

enum {
  AL, BA, BB, B2, CB, CL, CM, CP, EX, GL, HL, HY, HH, ID, IN, IS, NS, NU, OP, PO, PR, QU, SP, SY, WJ, ZW, ZWJ, BK, H2, H3, JL, JT, JV, RI, EB, EM, AK, AP, AS, VF, VI, SA, CLASSES,
  CLASS = 63, WIDE = 64, FIRST = 128, FINAL = 256, FREE = 512, DOTTED = 1024,   // East Asian; a quote that opens, that closes; a picture not given out yet; the circle Aksara marks stand on
};
#define ONE(c) (1ull << (c))

static uint16_t class_of(UChar32 c) {
  static const uint8_t FROM[U_LB_COUNT] = {
    [U_LB_UNKNOWN] = AL, [U_LB_AMBIGUOUS] = AL, [U_LB_ALPHABETIC] = AL, [U_LB_BREAK_BOTH] = B2, [U_LB_BREAK_AFTER] = BA, [U_LB_BREAK_BEFORE] = BB, [U_LB_MANDATORY_BREAK] = BK, [U_LB_CONTINGENT_BREAK] = CB,
    [U_LB_CLOSE_PUNCTUATION] = CL, [U_LB_COMBINING_MARK] = CM, [U_LB_CARRIAGE_RETURN] = BK, [U_LB_EXCLAMATION] = EX, [U_LB_GLUE] = GL, [U_LB_HYPHEN] = HY, [U_LB_IDEOGRAPHIC] = ID, [U_LB_INSEPARABLE] = IN,
    [U_LB_INFIX_NUMERIC] = IS, [U_LB_LINE_FEED] = BK, [U_LB_NONSTARTER] = NS, [U_LB_NUMERIC] = NU, [U_LB_OPEN_PUNCTUATION] = OP, [U_LB_POSTFIX_NUMERIC] = PO, [U_LB_PREFIX_NUMERIC] = PR, [U_LB_QUOTATION] = QU,
    [U_LB_COMPLEX_CONTEXT] = SA, [U_LB_SURROGATE] = AL, [U_LB_SPACE] = SP, [U_LB_BREAK_SYMBOLS] = SY, [U_LB_ZWSPACE] = ZW, [U_LB_NEXT_LINE] = BK, [U_LB_WORD_JOINER] = WJ, [U_LB_H2] = H2, [U_LB_H3] = H3,
    [U_LB_JL] = JL, [U_LB_JT] = JT, [U_LB_JV] = JV, [U_LB_CLOSE_PARENTHESIS] = CP, [U_LB_CONDITIONAL_JAPANESE_STARTER] = NS, [U_LB_HEBREW_LETTER] = HL, [U_LB_REGIONAL_INDICATOR] = RI, [U_LB_E_BASE] = EB,
    [U_LB_E_MODIFIER] = EM, [U_LB_ZWJ] = ZWJ, [U_LB_AKSARA] = AK, [U_LB_AKSARA_PREBASE] = AP, [U_LB_AKSARA_START] = AS, [U_LB_VIRAMA_FINAL] = VF, [U_LB_VIRAMA] = VI, [U_LB_UNAMBIGUOUS_HYPHEN] = HH,
  };
  int is = u_getIntPropertyValue(c, UCHAR_LINE_BREAK);
  uint16_t out = is >= 0 && is < U_LB_COUNT ? FROM[is] : AL;    // a class of a Unicode to come is letters until this knows it
  int8_t type = u_charType(c);
  if (out == SA && (type == U_NON_SPACING_MARK || type == U_COMBINING_SPACING_MARK)) out = CM;
  if (out == QU && type == U_INITIAL_PUNCTUATION) out |= FIRST;
  if (out == QU && type == U_FINAL_PUNCTUATION) out |= FINAL;
  int wide = u_getIntPropertyValue(c, UCHAR_EAST_ASIAN_WIDTH);
  if (wide == U_EA_FULLWIDTH || wide == U_EA_WIDE || wide == U_EA_HALFWIDTH) out |= WIDE;
  if (type == U_UNASSIGNED && u_hasBinaryProperty(c, UCHAR_EXTENDED_PICTOGRAPHIC)) out |= FREE;
  if (c == 0x25CC) out |= DOTTED;
  return out;
}
static uint16_t class_at(UChar32 c) {                           // asked once for each 256
  static _Atomic(uint16_t *) pages[256];
  if (c >= 0x10000) return class_of(c);
  uint16_t *p = atomic_load_explicit(&pages[c >> 8], memory_order_acquire);
  if (!p) {
    p = AZA_ARRAY(uint16_t, 256);
    for (int32_t i = 0; i < 256; i++) p[i] = class_of((c & 0xFF00) | i);
    uint16_t *none = NULL;
    if (!atomic_compare_exchange_strong_explicit(&pages[c >> 8], &none, p, memory_order_acq_rel, memory_order_acquire)) free(p), p = none;
  }
  return p[c & 255];
}

// Pairs that never come apart, whatever is round them.
static const uint64_t KEPT[CLASSES] = {                  // by what comes first: what may not begin a line after it
#define ALPHA (ONE(AL) | ONE(HL))
  [AL] = ALPHA | ONE(NU) | ONE(PR) | ONE(PO), [HL] = ALPHA | ONE(NU) | ONE(PR) | ONE(PO), [NU] = ALPHA | ONE(NU) | ONE(PO) | ONE(PR), [PR] = ALPHA | ONE(ID) | ONE(EB) | ONE(EM) | ONE(NU) | ONE(H2) | ONE(H3) | ONE(JL) | ONE(JV) | ONE(JT),
  [PO] = ALPHA | ONE(NU), [ID] = ONE(PO), [EB] = ONE(PO) | ONE(EM), [EM] = ONE(PO), [HY] = ONE(NU), [IS] = ALPHA, [SY] = ONE(HL),
  [H2] = ONE(JV) | ONE(JT) | ONE(PO), [H3] = ONE(JT) | ONE(PO), [JL] = ONE(JL) | ONE(JV) | ONE(H2) | ONE(H3) | ONE(PO), [JV] = ONE(JV) | ONE(JT) | ONE(PO), [JT] = ONE(JT) | ONE(PO),
};

// The system's words, in a stretch of a script that has no spaces.
static int32_t dictionary(const uint16_t *units, int32_t from, int32_t to, const Language *language, int32_t *at, int32_t count, int32_t most) {
  CFStringRef text = CFStringCreateWithCharactersNoCopy(NULL, units + from, to - from, kCFAllocatorNull);
  CFLocaleRef locale = language->name ? CFLocaleCreate(NULL, language->name) : NULL;
  CFStringTokenizerRef words = CFStringTokenizerCreate(NULL, text, CFRangeMake(0, to - from), kCFStringTokenizerUnitLineBreak, locale);
  if (words) {
    while (count < most && CFStringTokenizerAdvanceToNextToken(words) != kCFStringTokenizerTokenNone) {
      CFRange token = CFStringTokenizerGetCurrentTokenRange(words);
      int32_t place = from + (int32_t)token.location;
      if (token.location > 0 && place < to && (!count || at[count - 1] < place)) at[count++] = place;
    }
    CFRelease(words);
  }
  if (locale) CFRelease(locale);
  CFRelease(text);
  return count;
}

typedef struct { int32_t at; uint16_t is; bool joins; } Letter;  // a character with its marks, or a stretch the dictionary knows; joins: it ends in a joiner

// Whether a line may end before letter k. `solid`: the last before it that isn't a space; `number`, `closed`: it ends a number, and one with a bracket after it.
static bool may_end(const Letter *l, int32_t n, int32_t k, int32_t solid, bool number, bool closed, int32_t flags) {
  uint16_t is = l[k].is, last = l[k - 1].is, before = k > 1 ? l[k - 2].is : 0, next = k + 1 < n ? l[k + 1].is : 0;
  int now = is & CLASS, was = last & CLASS, held = solid >= 0 ? l[solid].is & CLASS : SP;
  uint64_t one = ONE(now), after = k + 1 < n ? ONE(next & CLASS) : 0, ago = k > 1 ? ONE(before & CLASS) : 0;
  const uint64_t begins = ONE(BK) | ONE(OP) | ONE(QU) | ONE(GL) | ONE(SP) | ONE(ZW), alpha = ONE(AL) | ONE(HL);
  if (was == BK) return true;                                   // 4 to 8
  if (one & (ONE(BK) | ONE(SP) | ONE(ZW))) return false;
  if (held == ZW) return true;
  if (l[k - 1].joins) return false;
  if (now == WJ || was == WJ || was == GL) return false;        // 11, 12
  if (now == GL && !(ONE(was) & (ONE(SP) | ONE(BA) | ONE(HY) | ONE(HH)))) return false;
  if (one & (ONE(CL) | ONE(CP) | ONE(EX) | ONE(SY)) || held == OP) return false;   // 13, 14
  if (held == QU && l[solid].is & FIRST && (solid == 0 || ONE(l[solid - 1].is & CLASS) & begins)) return false;   // 15
  if (now == QU && is & FINAL && (k + 1 == n || after & (ONE(SP) | ONE(GL) | ONE(WJ) | ONE(CL) | ONE(QU) | ONE(CP) | ONE(EX) | ONE(IS) | ONE(SY) | ONE(BK) | ONE(ZW)))) return false;
  if (was == SP && now == IS && after == ONE(NU)) return true;
  if (now == IS) return false;
  if ((held == CL || held == CP) && now == NS) return false;    // 16 to 18
  if (held == B2 && now == B2) return false;
  if (was == SP) return true;
  if (now == QU && (!(is & FIRST) || !(last & WIDE) || k + 1 == n || !(next & WIDE))) return false;   // 19
  if (was == QU && (!(last & FINAL) || !(is & WIDE) || k == 1 || !(before & WIDE))) return false;
  if (now == CB || was == CB) return true;                      // 20
  if ((was == HY || was == HH) && one & alpha && (k == 1 || ago & (ONE(BK) | ONE(SP) | ONE(ZW) | ONE(CB) | ONE(GL)))) return false;
  if (one & (ONE(BA) | ONE(HH) | ONE(HY) | ONE(NS) | ONE(IN)) || was == BB) return false;   // 21, 22
  if ((was == HY || was == HH) && ago == ONE(HL) && now != HL) return false;
  if ((number && one & (ONE(PO) | ONE(PR) | ONE(NU))) || (closed && one & (ONE(PO) | ONE(PR)))) return false;   // 25
  if ((was == PO || was == PR) && now == OP && (after == ONE(NU) || (after == ONE(IS) && k + 2 < n && (l[k + 2].is & CLASS) == NU))) return false;
  if (was == IS && now == NU) return false;
#define STANDS(c) ((c) & DOTTED || ((c) & CLASS) == AK || ((c) & CLASS) == AS)
  if (was == AP && STANDS(is)) return false;                    // 28a
  if (STANDS(last) && (now == VF || now == VI || (STANDS(is) && after == ONE(VF)))) return false;
  if (was == VI && k > 1 && STANDS(before) && (now == AK || is & DOTTED)) return false;
  if ((ONE(was) & alpha || was == NU) && now == OP && !(is & WIDE)) return false;   // 30
  if (was == CP && !(last & WIDE) && (one & alpha || now == NU)) return false;
  if (was == RI && now == RI && flags % 2) return false;
  if (last & FREE && now == EM) return false;
  return !(KEPT[was] & one);
}

int32_t type_breaks_in(const uint16_t *units, int32_t n, const Language *language, int32_t *at, int32_t most) {
  enum { FEW = 1 << 10 };
  Letter few[FEW], *l = n <= FEW ? few : malloc((size_t)n * sizeof *l);
  int32_t letters = 0, count = 0;
  UChar32 c;
  for (int32_t i = 0, size; i < n; i += size) {                 // 1, 9 and 10
    size = code_at(units, n, i, &c);
    uint16_t is = class_at(c);
    if (language->east && (c == 0x201C || c == 0x201D)) is = c == 0x201C ? OP : CL;   // double quotes are brackets there; a single one may be an apostrophe
    int now = is & CLASS;
    Letter *last = letters ? &l[letters - 1] : NULL;
    bool open = last && !(ONE(last->is & CLASS) & (ONE(BK) | ONE(SP) | ONE(ZW)));
    if (now == CM || now == ZWJ) {
      if (open) { last->joins = now == ZWJ; continue; }
      l[letters++] = (Letter){i, AL, now == ZWJ};
      continue;
    }
    if (now == SA && open && (last->is & CLASS) == SA) { last->joins = false; continue; }
    l[letters++] = (Letter){i, is, false};
  }
  int32_t solid = -1, flags = 0;
  bool number = false, closed = false;
  for (int32_t k = 0; k < letters && count < most; k++) {
    bool dictionary_knows = (l[k].is & CLASS) == SA;
    if (dictionary_knows) l[k].is = AL;
    int now = l[k].is & CLASS;
    if (k && may_end(l, letters, k, solid, number, closed, flags)) at[count++] = l[k].at;
    if (dictionary_knows) count = dictionary(units, l[k].at, k + 1 < letters ? l[k + 1].at : n, language, at, count, most);
    closed = number && (now == CL || now == CP);
    number = now == NU || (number && (now == SY || now == IS));
    flags = now == RI ? flags + 1 : 0;
    if (now != SP) solid = k;
  }
  if (l != few) free(l);
  return count;
}

// ---- words

static bool letter(uint16_t u) { return u < 0x80 ? (u | 0x20) >= 'a' && (u | 0x20) <= 'z' : (u & 0xF800) != 0xD800 && u_isUAlphabetic(u); }

// Where a language's words can be broken is packed in hyphens.bin (tools/hyphens.py says how it lies): letters with a digit at every place between them that matters, of which the
// highest counts, and an odd one is a place to break. The system knows the same patterns, but takes fifteen microseconds for each place in a word where this takes less than
// one for all of it. It is asked only in a language that isn't here.
alignas(4) static const uint8_t PATTERNS[] = {
#embed "hyphens.bin"
};
typedef struct Patterns {
  const uint16_t *starts;                                       // of each digits' bytes
  const uint32_t *nodes;
  const uint8_t *digits;
  uint32_t bits;
  uint8_t letter[0x600];                                        // which letter of theirs a unit is, small or capital, and 1; 0: none. 0 stands for a word's end
} Patterns;
enum { LETTERS = 0x600, LONGEST = 255 };

const Patterns *type_patterns_of(const char *code) {            // of a language; NULL: there are none here
  uint32_t n = aza_le32(PATTERNS + 4), at = 0;
  size_t length = strcspn(code, "-_");
  bool exact = false;
  for (uint32_t i = 0; i < n && !exact; i++) {
    const char *name = (const char *)PATTERNS + 8 + i * 12;     // "en", or "en-gb" for a country of its own
    size_t own = strcspn(name, "-");
    bool alike = (own == length && !strncasecmp(name, code, own)) || (length == 2 && !strncasecmp(code, "no", 2) && !strcmp(name, "nb"));
    exact = alike && name[own] && code[length] && !strcasecmp(name + own + 1, code + length + 1);
    if (exact || (alike && !name[own])) at = aza_le32(name + 8);
  }
  if (!at) return NULL;
  Patterns *p = AZA_NEW(Patterns);
  const uint8_t *part = PATTERNS + at;
  uint32_t letters = aza_le32(part), starts = aza_le32(part + 4), nodes = aza_le32(part + 12);
  const uint16_t *own = (const void *)(part + 20);
  p->bits = aza_le32(part + 16);
  p->starts = own + letters;
  p->nodes = (const void *)(p->starts + starts);
  p->digits = (const void *)(p->nodes + nodes);
  for (uint32_t k = 0; k < letters; k++) {
    uint16_t u = own[k], large = type_capital(u);
    if (u == '.') p->letter[0] = (uint8_t)(k + 1);
    else if (u < LETTERS) p->letter[u] = (uint8_t)(k + 1);
    if (large < LETTERS && large != u) p->letter[large] = (uint8_t)(k + 1);
  }
  return p;
}

static int32_t by_patterns(const Patterns *p, const uint16_t *units, int32_t n, uint8_t *at, int32_t most, int32_t from) {
  uint8_t word[LONGEST + 2], best[LONGEST + 4] = {0};
  word[0] = word[n + 1] = p->letter[0];
  for (int32_t i = 0; i < n; i++) word[i + 1] = units[i] && units[i] < LETTERS ? p->letter[units[i]] : 0;
  uint32_t digits_of = (1u << p->bits) - 1;
  for (int32_t i = 0; i < n + 2; i++) {
    if (!word[i]) continue;
    const uint32_t *node = p->nodes + (word[i] - 1);
    for (int32_t k = i;;) {
      uint32_t digits = *node >> 7 & digits_of, child = *node >> (7 + p->bits);
      if (digits) {
        const uint8_t *d = p->digits + p->starts[digits];
        uint8_t *to = best + k + 2 - d[0];
        for (int32_t j = 0; j < d[1]; j++) if (d[2 + j] > to[j]) to[j] = d[2 + j];
      }
      if (!child || ++k >= n + 2 || !word[k]) break;
      uint32_t want = word[k] - 1u;
      node = p->nodes + child * 2;
      while ((*node & 63) != want && !(*node & 64)) node++;
      if ((*node & 63) != want) break;
    }
  }
  int32_t count = 0;
  for (int32_t i = 2; i + 2 <= n && count < most; i++) if (best[i + 1] & 1) at[count++] = (uint8_t)(from + i);
  return count;
}

// What the system said of a word is kept for all books and looks: the words of one language are much the same.
typedef struct { int32_t units, length, places; } Broken;       // a word and where it can be broken: a count, and so many
enum { BROKEN_MOST = 1 << 17 };
static struct Known {
  os_unfair_lock lock;                                          // for who adds
  Table index;
  Rows words, texts, places;
} known = {OS_UNFAIR_LOCK_INIT, {0}, {.size = sizeof(Broken), .shift = 9}, {.size = 2, .shift = 12}, {.size = 1, .shift = 12}};

static uint64_t key_of(uint64_t text, const Language *language) { return mixed(text, (uint64_t)(uintptr_t)language) | 1; }
static int32_t remembered(const uint16_t *units, int32_t n, uint64_t key, uint8_t *at, int32_t most) {   // -1: not
  uint32_t place = 0;
  for (int32_t k; (k = table_next(&known.index, key, &place)) >= 0;) {
    const Broken *b = row(&known.words, k);
    if (b->length != n || memcmp(row(&known.texts, b->units), units, (size_t)n * 2)) continue;
    const uint8_t *is = row(&known.places, b->places);
    int32_t count = is[0] < most ? is[0] : most;
    if (count > 0) memcpy(at, is + 1, (size_t)count);
    return count;
  }
  return -1;
}
static void remember(const uint16_t *units, int32_t n, uint64_t key, const uint8_t *at, int32_t count) {
  os_unfair_lock_lock(&known.lock);
  if (known.index.count < BROKEN_MOST) {
    int32_t word = type_rows_take(&known.words, 1), text = type_rows_take(&known.texts, n), places = type_rows_take(&known.places, count + 1);
    memcpy(row(&known.texts, text), units, (size_t)n * 2);
    uint8_t *to = row(&known.places, places);
    to[0] = (uint8_t)count;
    if (count) memcpy(to + 1, at, (size_t)count);
    *(Broken *)row(&known.words, word) = (Broken){text, n, places};
    type_table_put(&known.index, key, word);                    // two at once: the first is found
  }
  os_unfair_lock_unlock(&known.lock);
}

int32_t type_hyphens_in(const uint16_t *units, int32_t n, const Language *language, uint64_t text, bool ask, uint8_t *at, int32_t most) {
  if (n > LONGEST) n = LONGEST;
  if (n < 5 || (!language->patterns && !language->locale)) return 0;
  uint64_t key = key_of(text, language);
  int32_t count = language->patterns ? -1 : remembered(units, n, key, at, most);
  if (count >= 0) return count;
  if (!language->patterns && !ask) return -1;
  uint8_t all[LONGEST + 1];
  count = 0;
  CFStringRef string = NULL;
  for (int32_t k = 0; k < n;) {
    if (!letter(units[k])) { k++; continue; }
    int32_t first = k;
    while (k < n && letter(units[k])) k++;
    // One with soft hyphens says for itself.
    if (k - first < 5 || (k < n && units[k] == 0xAD) || (first > 0 && units[first - 1] == 0xAD)) continue;
    if (language->patterns) {
      count += by_patterns(language->patterns, units + first, k - first, all + count, LONGEST - count, first);
      continue;
    }
    if (!string) string = CFStringCreateWithCharactersNoCopy(NULL, units, n, kCFAllocatorNull);
    int32_t begun = count;
    for (CFIndex before = k - 1; before > first + 2 && count < LONGEST;) {
      before = CFStringGetHyphenationLocationBeforeIndex(string, before, CFRangeMake(first, k - first), 0, language->locale, NULL);
      if (before == kCFNotFound || before < first + 2) break;
      all[count++] = (uint8_t)before;                           // the last one first
    }
    for (int32_t i = begun, j = count - 1; i < j; i++, j--) { uint8_t swap = all[i]; all[i] = all[j], all[j] = swap; }
  }
  if (string) CFRelease(string);
  if (!language->patterns) remember(units, n, key, all, count);
  if (count > most) count = most;
  if (count > 0) memcpy(at, all, (size_t)count);
  return count;
}
