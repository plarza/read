// Words by the font's own rules: Latin, Greek, Cyrillic, Hebrew and Arabic. Core Text shapes the system's own faces (New York, San Francisco and what stands in for them) one thread at a time behind a lock, and
// takes a third of a microsecond for each letter: a chapter would wait for it however many cores there are. Their rules are few: letters that change beside others,
// ligatures, kerning. So they are read here and followed, some ten times as fast and on every core.
// Core Text stays the judge: each font first sets a line of awkward words both ways, and where the two differ, or there is a rule this doesn't know, it is Core Text's.
#include "type_inside.h"

#include <math.h>
#include <stdlib.h>

// ---- tables; what is past their end reads as 0

typedef struct { const uint8_t *at; uint32_t length; } Bytes;
static uint32_t u16(Bytes b, uint32_t at) { return at + 2 <= b.length && at + 2 > at ? aza_be16(b.at + at) : 0; }
static uint32_t u32(Bytes b, uint32_t at) { return at + 4 <= b.length && at + 4 > at ? aza_be32(b.at + at) : 0; }
static int32_t s16(Bytes b, uint32_t at) { return (int16_t)u16(b, at); }

static int32_t covered(Bytes b, uint32_t at, uint32_t glyph) {  // its place in a coverage table, or -1
  uint32_t kind = u16(b, at), n = u16(b, at + 2), lo = 0, hi = n;
  while (lo < hi) {
    uint32_t k = (lo + hi) / 2;
    if (kind == 1) {
      uint32_t is = u16(b, at + 4 + k * 2);
      if (is == glyph) return (int32_t)k;
      if (is < glyph) lo = k + 1; else hi = k;
    } else {
      uint32_t r = at + 4 + k * 6;
      if (glyph < u16(b, r)) hi = k;
      else if (glyph > u16(b, r + 2)) lo = k + 1;
      else return (int32_t)(u16(b, r + 4) + glyph - u16(b, r));
    }
  }
  return -1;
}
static uint32_t class_in(Bytes b, uint32_t at, uint32_t glyph) {
  uint32_t kind = u16(b, at);
  if (kind == 1) {
    uint32_t first = u16(b, at + 2);
    return glyph >= first && glyph - first < u16(b, at + 4) ? u16(b, at + 6 + (glyph - first) * 2) : 0;
  }
  uint32_t lo = 0, hi = kind == 2 ? u16(b, at + 2) : 0;
  while (lo < hi) {
    uint32_t k = (lo + hi) / 2, r = at + 4 + k * 6;
    if (glyph < u16(b, r)) hi = k;
    else if (glyph > u16(b, r + 2)) lo = k + 1;
    else return u16(b, r + 4);
  }
  return 0;
}

// ---- a file's rules

typedef struct {
  uint32_t type, flag, set;                                     // flag: which glyphs it passes over; set: the marks it doesn't, by a table of `def`
  uint32_t *subs;
  int32_t count;
  uint64_t *starts;                                             // glyphs it can begin at, a bit for each: most letters stop here
  uint16_t **classes;                                           // of each pair table: for every glyph its place as a first letter, or its class, NOWHERE if it is none; then its class as the second, or NULL
} Rule;
enum { NOWHERE = 0xFFFF, STAGES = 8, MARK = 3, TOGETHER = 16 };   // TOGETHER: so many letters a rule looks at, at most
typedef struct Rules {                                          // of one file and one script
  struct Rules *next;
  uint64_t key;
  bool good;
  Bytes sub, pos, def;
  uint32_t glyphs, sub_list, pos_list, sub_count, pos_count;
  Rule *subs, *poss;                                            // all of them; read when first needed
  AZA_LIST(uint16_t) stage[STAGES];                             // which change letters, in order; Arabic's four forms are stages of their own, for the letters that have them
  AZA_LIST(uint16_t) place;                                     // which move them
  uint8_t *sort, *attach;                                       // of each glyph: MARK or another; which kind of mark
  Bytes pairs;                                                  // the older table of pairs, for a script the newer one says nothing of: its first letters, sorted
  uint32_t store;                                               // of what varies, in `def`; 0: nothing does
} Rules;
struct Shaper { const Rules *rules; float scale; float *regions; uint32_t region_count; bool good; };

static os_unfair_lock lock = OS_UNFAIR_LOCK_INIT;
static Rules *known;                                            // of the system's fonts: as long as the app

static Bytes table(CTFontRef font, uint32_t tag) {
  CFDataRef data = CTFontCopyTable(font, tag, kCTFontTableOptionNoOptions);   // kept, with the rules
  return data ? (Bytes){CFDataGetBytePtr(data), (uint32_t)CFDataGetLength(data)} : (Bytes){0};
}
#define NAMED(a, b, c, d) ((uint32_t)(a) << 24 | (uint32_t)(b) << 16 | (uint32_t)(c) << 8 | (uint32_t)(d))

static bool read_rule(Rules *r, Bytes b, uint32_t list, uint32_t which, Rule *out, bool sub) {
  if (out->subs) return out->count > 0;
  uint32_t at = list + u16(b, list + 2 + which * 2), n = u16(b, at + 4);
  out->type = u16(b, at);
  out->flag = u16(b, at + 2);
  if (out->flag & 0x10) {
    uint32_t sets = u32(r->def, 0) >= 0x10002 ? u16(r->def, 12) : 0;
    if (!sets) return false;
    out->set = sets + u32(r->def, sets + 4 + u16(b, at + 6 + n * 2) * 4);
  }
  out->subs = AZA_ARRAY(uint32_t, n + 1);
  out->starts = AZA_ARRAY(uint64_t, r->glyphs / 64 + 1);
  out->classes = AZA_ARRAY(uint16_t *, n * 2 + 1);
  uint32_t extension = sub ? 7 : 9;
  bool extended = out->type == extension;
  for (uint32_t k = 0; k < n; k++) {
    uint32_t s = at + u16(b, at + 6 + k * 2);
    if (extended) {
      out->type = u16(b, s + 2);
      s += u32(b, s + 4);
    }
    out->subs[k] = s;
    uint32_t kind = u16(b, s), type = out->type, cover = s + u16(b, s + 2);
    if (sub && !(type == 1 || type == 2 || type == 4 || type == 5 || type == 6)) return false;
    if (!sub && !(type == 2 || type == 4 || type == 5 || type == 6)) return false;
    if (sub && type == 5 && kind == 3) cover = s + u16(b, s + 6);
    if (sub && type == 6 && kind == 3) cover = u16(b, s + 4 + u16(b, s + 2) * 2) ? s + u16(b, s + 6 + u16(b, s + 2) * 2) : 0;
    if (!cover || kind < 1 || kind > 3) return false;
    // All it covers.
    uint32_t form = u16(b, cover), m = u16(b, cover + 2);
    for (uint32_t i = 0; i < m; i++) {
      uint32_t from = u16(b, cover + 4 + i * (form == 1 ? 2 : 6)), to = form == 1 ? from : u16(b, cover + 6 + i * 6);
      for (uint32_t g = from; g <= to && g < r->glyphs; g++) out->starts[g / 64] |= 1ull << g % 64;
    }
    if (!sub && type == 2) {
      uint16_t *firsts = out->classes[k * 2] = AZA_ARRAY(uint16_t, r->glyphs), *seconds = kind == 2 ? out->classes[k * 2 + 1] = AZA_ARRAY(uint16_t, r->glyphs) : NULL;
      for (uint32_t g = 0; g < r->glyphs; g++) {
        int32_t place = covered(b, cover, g);
        firsts[g] = place < 0 ? NOWHERE : kind == 2 ? (uint16_t)class_in(b, s + u16(b, s + 8), g) : (uint16_t)place;
        if (seconds) seconds[g] = (uint16_t)class_in(b, s + u16(b, s + 10), g);
      }
    }
  }
  out->count = (int32_t)n;
  return n > 0;
}

// The language's own choice of features, if the font has one. Named here are all that the system's fonts tell apart.
static uint32_t system_of(Bytes b, uint32_t script, const char *code) {
  static const struct { char code[4]; uint32_t name; } NAMES[] = {
    {"af", NAMED('A', 'F', 'K', ' ')}, {"az", NAMED('A', 'Z', 'E', ' ')}, {"ba", NAMED('B', 'S', 'H', ' ')}, {"bg", NAMED('B', 'G', 'R', ' ')}, {"ca", NAMED('C', 'A', 'T', ' ')}, {"crh", NAMED('C', 'R', 'T', ' ')},
    {"de", NAMED('D', 'E', 'U', ' ')}, {"lt", NAMED('L', 'T', 'H', ' ')}, {"mo", NAMED('M', 'O', 'L', ' ')}, {"nl", NAMED('N', 'L', 'D', ' ')}, {"ro", NAMED('R', 'O', 'M', ' ')}, {"sah", NAMED('Y', 'A', 'K', ' ')},
    {"se", NAMED('N', 'S', 'M', ' ')}, {"sms", NAMED('S', 'K', 'S', ' ')}, {"sr", NAMED('S', 'R', 'B', ' ')}, {"tr", NAMED('T', 'R', 'K', ' ')},
  };
  uint32_t n = u16(b, script + 2), name = 0;
  uint32_t out = u16(b, script) ? script + u16(b, script) : 0;
  size_t length = strcspn(code, "-_");
  for (size_t i = 0; n && i < sizeof NAMES / sizeof *NAMES; i++) if (strlen(NAMES[i].code) == length && !strncasecmp(code, NAMES[i].code, length)) name = NAMES[i].name;
  for (uint32_t i = 0; name && i < n; i++) if (u32(b, script + 4 + i * 6) == name) out = script + u16(b, script + 8 + i * 6);
  return out;
}

static int by_number(const void *a, const void *b) { return *(const uint16_t *)a - *(const uint16_t *)b; }

static bool read_rules(Rules *r, int script, const char *code) {
  static const uint32_t SCRIPT[SCRIPTS] = {NAMED('l', 'a', 't', 'n'), NAMED('g', 'r', 'e', 'k'), NAMED('c', 'y', 'r', 'l'), NAMED('h', 'e', 'b', 'r'), NAMED('a', 'r', 'a', 'b')};
  static const struct { uint32_t name; uint8_t stage, arabic; } FEATURES[] = {   // the stage of any script, and Arabic's
    {NAMED('r', 'v', 'r', 'n'), 0, 0}, {NAMED('c', 'c', 'm', 'p'), 0, 0}, {NAMED('l', 'o', 'c', 'l'), 0, 0}, {NAMED('i', 's', 'o', 'l'), STAGES, 1}, {NAMED('f', 'i', 'n', 'a'), STAGES, 2}, {NAMED('m', 'e', 'd', 'i'), STAGES, 3},
    {NAMED('i', 'n', 'i', 't'), STAGES, 4}, {NAMED('r', 'l', 'i', 'g'), 0, 5}, {NAMED('r', 'c', 'l', 't'), 0, 6}, {NAMED('c', 'a', 'l', 't'), 0, 6}, {NAMED('l', 'i', 'g', 'a'), 0, 7}, {NAMED('c', 'l', 'i', 'g'), 0, 7},
  };
  r->sort = AZA_ARRAY(uint8_t, r->glyphs);
  r->attach = AZA_ARRAY(uint8_t, r->glyphs);
  uint32_t sorts = u16(r->def, 4), attaches = u16(r->def, 10);
  for (uint32_t g = 0; g < r->glyphs; g++) r->sort[g] = sorts ? (uint8_t)class_in(r->def, sorts, g) : 0, r->attach[g] = attaches ? (uint8_t)class_in(r->def, attaches, g) : 0;
  for (int side = 0; side < 2; side++) {
    Bytes b = side ? r->pos : r->sub;
    if (!b.length) continue;
    if (u16(b, 0) != 1 || (u16(b, 2) >= 1 && u32(b, 10))) return false;   // rules that change with the weight
    uint32_t scripts = u16(b, 4), features = u16(b, 6), list = u16(b, 8), at = 0, system;
    for (uint32_t k = 0, n = u16(b, scripts); k < n; k++) {
      uint32_t name = u32(b, scripts + 2 + k * 6);
      if (name == SCRIPT[script] || (!at && name == NAMED('D', 'F', 'L', 'T'))) at = scripts + u16(b, scripts + 6 + k * 6);
    }
    uint32_t count = u16(b, list);
    if (side) r->pos_list = list, r->pos_count = count, r->poss = AZA_ARRAY(Rule, count + 1);
    else r->sub_list = list, r->sub_count = count, r->subs = AZA_ARRAY(Rule, count + 1);
    if (!at) continue;
    if (!(system = system_of(b, at, code))) continue;
    if (u16(b, system + 2) != 0xFFFF) return false;             // a feature nobody asked for
    for (uint32_t k = 0, n = u16(b, system + 4); k < n; k++) {
      uint32_t which = u16(b, system + 6 + k * 2), name = u32(b, features + 2 + which * 6), f = features + u16(b, features + 6 + which * 6);
      for (uint32_t i = 0, m = u16(b, f + 2); i < m; i++) {
        uint16_t rule = (uint16_t)u16(b, f + 4 + i * 2);
        if (side) {
          if (name == NAMED('d', 'i', 's', 't') || name == NAMED('c', 'u', 'r', 's')) return false;
          bool moves = name == NAMED('k', 'e', 'r', 'n') || (script == SCRIPT_ARABIC && (name == NAMED('m', 'a', 'r', 'k') || name == NAMED('m', 'k', 'm', 'k')));
          if (moves && rule < count) AZA_PUSH(&r->place, rule);
          continue;
        }
        for (size_t j = 0; j < sizeof FEATURES / sizeof *FEATURES; j++) {
          int stage = script == SCRIPT_ARABIC ? FEATURES[j].arabic : FEATURES[j].stage;
          if (FEATURES[j].name == name && stage < STAGES && rule < count) AZA_PUSH(&r->stage[stage], rule);
        }
      }
    }
  }
  for (int k = 0; k < STAGES; k++) {
    if (r->stage[k].count) qsort(r->stage[k].items, r->stage[k].count, sizeof(uint16_t), by_number);
    for (size_t i = 0; i < r->stage[k].count; i++) if (!read_rule(r, r->sub, r->sub_list, r->stage[k].items[i], &r->subs[r->stage[k].items[i]], true)) return false;
  }
  if (r->place.count) qsort(r->place.items, r->place.count, sizeof(uint16_t), by_number);
  for (size_t i = 0; i < r->place.count; i++) if (!read_rule(r, r->pos, r->pos_list, r->place.items[i], &r->poss[r->place.items[i]], false)) return false;
  // What a rule by context leads to.
  for (int round = 0; round < 4; round++) {
    for (uint32_t k = 0; k < r->sub_count; k++) {
      const Rule *rule = &r->subs[k];
      if (!rule->subs || rule->type < 5) continue;
      Bytes b = r->sub;
      for (int32_t i = 0; i < rule->count; i++) {
        uint32_t s = rule->subs[i], kind = u16(b, s);
        if (kind == 3) {
          uint32_t at = s + 2, n;                               // the records come two bytes after `at`
          if (rule->type == 6) {
            for (int part = 0; part < 3; part++) at += 2 + u16(b, at) * 2;
            n = u16(b, at);
          } else n = u16(b, s + 4), at = s + 4 + u16(b, s + 2) * 2;
          for (uint32_t j = 0; j < n; j++) {
            uint32_t which = u16(b, at + 2 + j * 4 + 2);
            if (which >= r->sub_count || !read_rule(r, b, r->sub_list, which, &r->subs[which], true)) return false;
          }
        } else {
          uint32_t sets = s + (kind == 1 ? 4 : rule->type == 6 ? 10 : 6);
          for (uint32_t j = 0, n = u16(b, sets); j < n; j++) {
            uint32_t set = u16(b, sets + 2 + j * 2);
            if (!set) continue;
            set += s;
            for (uint32_t m = 0, all = u16(b, set); m < all; m++) {
              uint32_t at = set + u16(b, set + 2 + m * 2), records;
              if (rule->type == 6) {
                at += 2 + u16(b, at) * 2;
                at += 2 + (u16(b, at) ? u16(b, at) - 1 : 0) * 2;
                at += 2 + u16(b, at) * 2;
                records = u16(b, at);
              } else records = u16(b, at + 2), at += 2 + (u16(b, at) ? u16(b, at) - 1 : 0) * 2;
              for (uint32_t q = 0; q < records; q++) {
                uint32_t which = u16(b, at + 2 + q * 4 + 2);
                if (which >= r->sub_count || !read_rule(r, b, r->sub_list, which, &r->subs[which], true)) return false;
              }
            }
          }
        }
      }
    }
  }
  if (r->def.length && u32(r->def, 0) >= 0x10003) r->store = u32(r->def, 14);
  return true;
}

// ---- following them

typedef struct { uint16_t glyph; int16_t unit; uint8_t form, part; } Letter;   // form: which of Arabic's stages is its own; part: of a mark on a ligature: which letter of it, or 0
typedef struct { const Rules *r; Letter *at; int32_t n, most; } Line;

static bool begins(const Rule *rule, uint32_t glyph, uint32_t glyphs) { return glyph < glyphs && rule->starts[glyph / 64] >> glyph % 64 & 1; }
static bool passed(const Rules *r, const Rule *rule, uint32_t glyph) {   // it isn't there, to this rule
  if (!(rule->flag & ~1u) || glyph >= r->glyphs) return false;
  uint32_t sort = r->sort[glyph];
  if (sort >= 1 && sort <= 3 && rule->flag >> sort & 1) return true;
  if (sort != MARK) return false;
  return rule->flag & 0x10 ? covered(r->def, rule->set, glyph) < 0 : rule->flag >> 8 && r->attach[glyph] != rule->flag >> 8;
}
static int32_t beside(const Rules *r, const Rule *rule, const Letter *l, int32_t n, int32_t i, int step) {   // the next one there, or -1
  for (i += step; i >= 0 && i < n; i += step) if (!passed(r, rule, l[i].glyph)) return i;
  return -1;
}

static int32_t apply(Line *l, const Rule *rule, int32_t i, int depth);   // where to go on, or -1: it doesn't apply

// Whether what follows letter i, or comes before it, is as asked. `how`: 1 glyphs, 2 classes, 3 coverages, whose offsets count from `base`. `places`: where, or NULL.
static bool matches(const Line *l, const Rule *rule, int32_t i, int step, uint32_t at, uint32_t n, int how, uint32_t base, int32_t *places) {
  Bytes b = l->r->sub;
  for (uint32_t k = 0; k < n; k++) {
    if ((i = beside(l->r, rule, l->at, l->n, i, step)) < 0) return false;
    uint32_t want = u16(b, at + k * 2), is = l->at[i].glyph;
    if (how == 1 ? is != want : how == 2 ? class_in(b, base, is) != want : covered(b, base + want, is) < 0) return false;
    if (places) places[k] = i;
  }
  return true;
}
static int32_t nested(Line *l, int32_t *places, uint32_t inputs, uint32_t at, uint32_t records, int depth) {
  Bytes b = l->r->sub;
  for (uint32_t k = 0; k < records; k++) {
    uint32_t place = u16(b, at + k * 4), which = u16(b, at + 2 + k * 4);
    if (place >= inputs || places[place] >= l->n || which >= l->r->sub_count || !l->r->subs[which].subs) continue;
    int32_t before = l->n;
    apply(l, &l->r->subs[which], places[place], depth + 1);
    for (uint32_t j = place + 1; j < inputs; j++) places[j] += l->n - before;
  }
  return places[inputs - 1] + 1;
}
static int32_t apply(Line *l, const Rule *rule, int32_t i, int depth) {
  uint32_t glyph = l->at[i].glyph;
  if (depth > 4 || !begins(rule, glyph, l->r->glyphs) || passed(l->r, rule, glyph)) return -1;
  Bytes b = l->r->sub;
  int32_t places[TOGETHER] = {i};
  for (int32_t k = 0; k < rule->count; k++) {
    uint32_t s = rule->subs[k], kind = u16(b, s);
    int32_t place = kind < 3 ? covered(b, s + u16(b, s + 2), glyph) : 0;
    if (place < 0) continue;
    uint32_t p = (uint32_t)place;
    if (rule->type == 1) {
      l->at[i].glyph = (uint16_t)(kind == 1 ? glyph + u16(b, s + 4) : u16(b, s + 6 + p * 2));
      return i + 1;
    }
    if (rule->type == 2) {
      uint32_t list = s + u16(b, s + 6 + p * 2), n = u16(b, list);
      if (!n || l->n - 1 + (int32_t)n > l->most) return -1;
      Letter first = l->at[i];
      memmove(l->at + i + n, l->at + i + 1, (size_t)(l->n - i - 1) * sizeof *l->at);
      for (uint32_t j = 0; j < n; j++) l->at[i + (int32_t)j] = first, l->at[i + (int32_t)j].glyph = (uint16_t)u16(b, list + 2 + j * 2);
      l->n += (int32_t)n - 1;
      return i + (int32_t)n;
    }
    if (rule->type == 4) {
      uint32_t set = s + u16(b, s + 6 + p * 2);
      for (uint32_t j = 0, n = u16(b, set); j < n; j++) {
        uint32_t one = set + u16(b, set + 2 + j * 2), parts = u16(b, one + 2);
        if (!parts || parts > TOGETHER || !matches(l, rule, i, 1, one + 4, parts - 1, 1, 0, places + 1)) continue;
        l->at[i].glyph = (uint16_t)u16(b, one);
        // The marks between its letters stay, after it, and know whose they were.
        int32_t to = i + 1;
        for (uint32_t q = 1; q < parts; q++) for (int32_t m = places[q - 1] + 1; m < places[q]; m++) l->at[to] = l->at[m], l->at[to++].part = (uint8_t)q;
        int32_t from = places[parts - 1] + 1;
        memmove(l->at + to, l->at + from, (size_t)(l->n - from) * sizeof *l->at);
        l->n -= from - to;
        return to;
      }
      continue;
    }
    bool chained = rule->type == 6;
    if (kind == 3) {
      uint32_t behind = 0, ahead = 0, at = s + 2, back = 0, front = 0, inputs, input;
      if (chained) {
        behind = u16(b, at), back = at + 2, at = back + behind * 2;
        inputs = u16(b, at), input = at + 2, at = input + inputs * 2;
        ahead = u16(b, at), front = at + 2, at = front + ahead * 2;
      } else inputs = u16(b, at), input = at + 4, at = input + inputs * 2 - 2;
      uint32_t records = chained ? u16(b, at) : u16(b, s + 4);
      if (inputs && inputs <= TOGETHER && covered(b, s + u16(b, input), glyph) >= 0 && matches(l, rule, i, 1, input + 2, inputs - 1, 3, s, places + 1) && matches(l, rule, i, -1, back, behind, 3, s, NULL)
          && matches(l, rule, places[inputs - 1], 1, front, ahead, 3, s, NULL)) return nested(l, places, inputs, at + 2, records, depth);
      continue;
    }
    uint32_t sets = s + (kind == 1 ? 4 : chained ? 10 : 6), which = kind == 1 ? p : class_in(b, s + u16(b, s + (chained ? 6 : 4)), glyph);
    uint32_t set = which < u16(b, sets) ? u16(b, sets + 2 + which * 2) : 0;
    if (!set) continue;
    set += s;
    uint32_t back_classes = chained ? s + u16(b, s + 4) : 0, classes = s + u16(b, s + (chained ? 6 : 4)), front_classes = chained ? s + u16(b, s + 8) : 0;
    int how = (int)kind;
    for (uint32_t j = 0, n = u16(b, set); j < n; j++) {
      uint32_t at = set + u16(b, set + 2 + j * 2), behind = 0, ahead = 0, back = 0, front = 0, inputs, input, records;
      if (chained) {
        behind = u16(b, at), back = at + 2, at = back + behind * 2;
        inputs = u16(b, at), input = at + 2, at = input + (inputs ? inputs - 1 : 0) * 2;
        ahead = u16(b, at), front = at + 2, at = front + ahead * 2;
        records = u16(b, at);
        at += 2;
      } else inputs = u16(b, at), records = u16(b, at + 2), input = at + 4, at = input + (inputs ? inputs - 1 : 0) * 2;
      if (!inputs || inputs > TOGETHER || !matches(l, rule, i, 1, input, inputs - 1, how, classes, places + 1) || !matches(l, rule, i, -1, back, behind, how, back_classes, NULL)
          || !matches(l, rule, places[inputs - 1], 1, front, ahead, how, front_classes, NULL)) continue;
      return nested(l, places, inputs, at, records, depth);
    }
  }
  return -1;
}

// ---- what varies with the size and the weight

static float varied(const Shaper *s, uint32_t outer, uint32_t inner) {
  Bytes b = s->rules->def;
  uint32_t store = s->rules->store;
  if (!store || outer >= u16(b, store + 6)) return 0;
  uint32_t data = store + u32(b, store + 8 + outer * 4), items = u16(b, data), words = u16(b, data + 2), n = u16(b, data + 4);
  bool large = words & 0x8000;
  words &= 0x7FFF;
  if (inner >= items || words > n) return 0;
  uint32_t row = data + 6 + n * 2 + inner * (large ? words * 4 + (n - words) * 2 : words * 2 + (n - words));
  float sum = 0;
  for (uint32_t k = 0; k < n; k++) {
    int32_t delta;
    if (large) delta = k < words ? (int32_t)u32(b, row + k * 4) : s16(b, row + words * 4 + (k - words) * 2);
    else if (k < words) delta = s16(b, row + k * 2);
    else {
      uint32_t at = row + words * 2 + (k - words);
      delta = at < b.length ? (int8_t)b.at[at] : 0;
    }
    uint32_t region = u16(b, data + 6 + k * 2);
    if (region < s->region_count) sum += (float)delta * s->regions[region];
  }
  return sum;
}
// Of a value in a pair table: how much further along, and how far moved.
static uint32_t value(const Shaper *s, uint32_t sub, uint32_t at, uint32_t format, float *wide, float *x) {
  Bytes b = s->rules->pos;
  uint32_t place[8] = {0}, next = at;
  for (int k = 0; k < 8; k++) if (format >> k & 1) place[k] = next, next += 2;
  if (place[0]) *x += (float)s16(b, place[0]);
  if (place[2]) *wide += (float)s16(b, place[2]);
  for (int k = 4; k <= 6; k += 2) {
    uint32_t device = place[k] ? u16(b, place[k]) : 0;
    if (!device || u16(b, sub + device + 4) != 0x8000) continue;
    *(k == 4 ? x : wide) += varied(s, u16(b, sub + device), u16(b, sub + device + 2));
  }
  return next - at;
}
static uint32_t bits(uint32_t v) { return (uint32_t)__builtin_popcount(v & 0xFF) * 2; }

typedef struct { float wide, x, y; int32_t on; } Moved;         // more along, and how far from where it would be; on: which letter a mark stands on, and 1

static bool anchor(const Shaper *s, uint32_t at, float *x, float *y) {
  Bytes b = s->rules->pos;
  uint32_t kind = u16(b, at);
  if (kind < 1 || kind > 3) return false;
  *x = (float)s16(b, at + 2), *y = (float)s16(b, at + 4);
  for (int k = 0; k < 2 && kind == 3; k++) {
    uint32_t device = u16(b, at + 6 + (uint32_t)k * 2);
    if (device && u16(b, at + device + 4) == 0x8000) *(k ? y : x) += varied(s, u16(b, at + device), u16(b, at + device + 2));
  }
  return true;
}
// Puts mark i on what comes before it: a letter (4), one of a ligature's (5), another mark (6).
static void stand(const Shaper *s, const Rule *rule, const Letter *l, int32_t i, Moved *moved) {
  const Rules *r = s->rules;
  Bytes b = r->pos;
  int32_t on = i - 1;
  if (rule->type == 6) {
    if ((on = beside(r, rule, l, i + 1, i, -1)) < 0 || l[on].glyph >= r->glyphs || r->sort[l[on].glyph] != MARK || l[on].part != l[i].part) return;
  } else while (on >= 0 && l[on].glyph < r->glyphs && r->sort[l[on].glyph] == MARK) on--;
  if (on < 0) return;
  for (int32_t k = 0; k < rule->count; k++) {
    uint32_t sub = rule->subs[k], classes = u16(b, sub + 6), marks = sub + u16(b, sub + 8), others = sub + u16(b, sub + 10);
    int32_t mark = covered(b, sub + u16(b, sub + 2), l[i].glyph), other = covered(b, sub + u16(b, sub + 4), l[on].glyph);
    if (mark < 0 || other < 0) continue;
    uint32_t class = u16(b, marks + 2 + (uint32_t)mark * 4), from = others, row = (uint32_t)other;
    if (rule->type == 5) {
      from = others + u16(b, others + 2 + (uint32_t)other * 2);
      uint32_t parts = u16(b, from);
      if (!parts) return;
      row = l[i].part && l[i].part <= parts ? l[i].part - 1u : parts - 1;
    }
    uint32_t to = class < classes ? u16(b, from + 2 + (row * classes + class) * 2) : 0;
    float x, y, own_x, own_y;
    if (!to || !anchor(s, from + to, &x, &y) || !anchor(s, marks + u16(b, marks + 4 + (uint32_t)mark * 4), &own_x, &own_y)) continue;
    moved[i] = (Moved){0, x - own_x, y - own_y, on + 1};
    return;
  }
}
// How the font moves letters for each other's sake. What the last one gives or takes for a space after it, whose unit is `end`, isn't the word's: that is told in `after`.
static void place(const Shaper *s, const Letter *l, int32_t n, int32_t end, Moved *moved, float *after) {
  const Rules *r = s->rules;
  Bytes b = r->pos;
  for (int32_t i = 0; r->pairs.length && i + 1 < n; i++) {
    uint32_t want = (uint32_t)l[i].glyph << 16 | l[i + 1].glyph, lo = 0, hi = r->pairs.length / 6;
    while (lo < hi) {
      uint32_t m = (lo + hi) / 2, is = u32(r->pairs, m * 6);
      if (is == want) { *(l[i + 1].unit == end ? after : &moved[i].wide) += (float)s16(r->pairs, m * 6 + 4); break; }
      if (is < want) lo = m + 1; else hi = m;
    }
  }
  for (size_t q = 0; q < r->place.count; q++) {
    const Rule *rule = &r->poss[r->place.items[q]];
    for (int32_t i = 0; i < n; i++) {
      uint32_t a = l[i].glyph;
      if (!begins(rule, a, r->glyphs) || passed(r, rule, a)) continue;
      if (rule->type != 2) { stand(s, rule, l, i, moved); continue; }
      int32_t next = beside(r, rule, l, n, i, 1);
      if (next < 0) break;
      uint32_t c = l[next].glyph;
      for (int32_t k = 0; k < rule->count; k++) {
        uint32_t sub = rule->subs[k], kind = u16(b, sub), one = u16(b, sub + 4), two = u16(b, sub + 6), size = bits(one) + bits(two), at = 0;
        uint32_t first = rule->classes[k * 2][a];
        if (first == NOWHERE) continue;
        if (kind == 1) {
          uint32_t set = sub + u16(b, sub + 10 + first * 2), lo = 0, hi = u16(b, set);
          while (lo < hi) {
            uint32_t m = (lo + hi) / 2, is = u16(b, set + 2 + m * (size + 2));
            if (is == c) { at = set + 2 + m * (size + 2) + 2; break; }
            if (is < c) lo = m + 1; else hi = m;
          }
          sub = set;                                            // what varies counts from the set
        } else {
          uint32_t second = c < r->glyphs ? rule->classes[k * 2 + 1][c] : 0;
          if (first < u16(b, sub + 12) && second < u16(b, sub + 14)) at = sub + 16 + (first * u16(b, sub + 14) + second) * size;
        }
        if (!at) continue;
        at += value(s, sub, at, one, l[next].unit == end ? after : &moved[i].wide, &moved[i].x);
        if (two) {
          value(s, sub, at, two, &moved[next].wide, &moved[next].x);
          i = next;
        }
        break;
      }
    }
  }
}

// ---- a font's shaper

static const AdvancePage *advance_page(Font *f, uint32_t page) {
  AdvancePage *p = atomic_load_explicit(&f->advances[page], memory_order_acquire);
  if (p) return p;
  p = AZA_NEW(AdvancePage);
  CGGlyph glyphs[256];
  CGSize wides[256];
  uint32_t count = (uint32_t)CTFontGetGlyphCount(f->ref);
  for (uint32_t i = 0; i < 256; i++) glyphs[i] = (CGGlyph)((page << 8 | i) < count ? page << 8 | i : 0);
  CTFontGetAdvancesForGlyphs(f->ref, kCTFontOrientationHorizontal, glyphs, wides, 256);
  for (int i = 0; i < 256; i++) p->wide[i] = (float)wides[i].width;
  AdvancePage *none = NULL;
  if (atomic_compare_exchange_strong_explicit(&f->advances[page], &none, p, memory_order_acq_rel, memory_order_acquire)) return p;
  free(p);
  return none;
}

static float axis_place(double at, double least, double usual, double most) {
  at = fmin(most, fmax(least, at));
  return (float)(at < usual ? (usual > least ? (at - usual) / (usual - least) : 0) : most > usual ? (at - usual) / (most - usual) : 0);
}
// How much each region of the font's space counts at this size and weight.
static bool read_regions(Shaper *s, CTFontRef font) {
  const Rules *r = s->rules;
  if (!r->store) return true;
  CFDataRef axes_data = CTFontCopyTable(font, kCTFontTableFvar, 0), bends_data = CTFontCopyTable(font, kCTFontTableAvar, 0);
  Bytes axes = axes_data ? (Bytes){CFDataGetBytePtr(axes_data), (uint32_t)CFDataGetLength(axes_data)} : (Bytes){0}, bends = bends_data ? (Bytes){CFDataGetBytePtr(bends_data), (uint32_t)CFDataGetLength(bends_data)} : (Bytes){0};
  CFDictionaryRef now = CTFontCopyVariation(font);
  enum { AXES = 16 };
  float place[AXES] = {0};
  uint32_t n = u16(axes, 8), from = u16(axes, 4), size = u16(axes, 10), bend = 8;
  bool good = n <= AXES && (!bends.length || u32(bends, 0) == 0x10000);
  for (uint32_t k = 0; good && k < n; k++) {
    uint32_t at = from + k * size;
    double least = (int32_t)u32(axes, at + 4) / 65536., usual = (int32_t)u32(axes, at + 8) / 65536., most = (int32_t)u32(axes, at + 12) / 65536., is = usual;
    int64_t name = u32(axes, at);
    CFNumberRef key = CFNumberCreate(NULL, kCFNumberSInt64Type, &name), number = now ? CFDictionaryGetValue(now, key) : NULL;
    if (number) CFNumberGetValue(number, kCFNumberDoubleType, &is);
    CFRelease(key);
    float v = roundf(axis_place(is, least, usual, most) * 16384) / 16384;
    if (bends.length) {
      uint32_t m = u16(bends, bend);
      for (uint32_t i = 1; i < m; i++) {
        float x0 = (float)s16(bends, bend + 2 + (i - 1) * 4) / 16384, y0 = (float)s16(bends, bend + 4 + (i - 1) * 4) / 16384, x1 = (float)s16(bends, bend + 2 + i * 4) / 16384, y1 = (float)s16(bends, bend + 4 + i * 4) / 16384;
        if (v >= x0 && v <= x1 && x1 > x0) { v = y0 + (v - x0) * (y1 - y0) / (x1 - x0); break; }
      }
      bend += 2 + m * 4;
    }
    place[k] = v;
  }
  Bytes b = r->def;
  uint32_t list = r->store + u32(b, r->store + 2), axis_count = u16(b, list), count = u16(b, list + 2);
  if (axis_count != n) good = false;
  if (good) {
    s->regions = AZA_ARRAY(float, count + 1);
    s->region_count = count;
    for (uint32_t k = 0; k < count; k++) {
      float all = 1;
      for (uint32_t a = 0; a < n; a++) {
        uint32_t at = list + 4 + (k * n + a) * 6;
        float begin = (float)s16(b, at) / 16384, peak = (float)s16(b, at + 2) / 16384, end = (float)s16(b, at + 4) / 16384, is = place[a];
        if (peak == 0 || begin > peak || peak > end || (begin < 0 && end > 0)) continue;
        if (is < begin || is > end) all = 0;
        else if (is < peak) all *= (is - begin) / (peak - begin);
        else if (is > peak) all *= (end - is) / (end - peak);
      }
      s->regions[k] = all;
    }
  }
  if (axes_data) CFRelease(axes_data);
  if (bends_data) CFRelease(bends_data);
  if (now) CFRelease(now);
  return good;
}

static const Rules *rules_of(CTFontRef font, int script, const char *code) {
  Bytes head = table(font, kCTFontTableHead);
  CFTypeRef file = CTFontCopyAttribute(font, kCTFontURLAttribute);
  uint64_t key = mixed(mixed(mixed(aza_hash(aza_bytes(head.at, head.length)), file ? CFHash(file) : 0), (uint64_t)script), aza_hash(aza_str(code)));
  if (file) CFRelease(file);
  os_unfair_lock_lock(&lock);
  Rules *r = known;
  while (r && r->key != key) r = r->next;
  if (!r) {
    r = AZA_NEW(Rules);
    r->key = key;
    r->glyphs = (uint32_t)CTFontGetGlyphCount(font);
    r->sub = table(font, kCTFontTableGSUB);
    r->pos = table(font, kCTFontTableGPOS);
    r->def = table(font, kCTFontTableGDEF);
    // A font with Apple's own tables is set by those.
    CFArrayRef tables = CTFontCopyAvailableTables(font, kCTFontTableOptionNoOptions);
    bool other = !r->sub.length && !r->pos.length;
    for (CFIndex k = 0; tables && k < CFArrayGetCount(tables); k++) {
      uint32_t is = (uint32_t)(uintptr_t)CFArrayGetValueAtIndex(tables, k);
      other |= is == kCTFontTableMorx || is == kCTFontTableMort || is == NAMED('k', 'e', 'r', 'x');
    }
    if (tables) CFRelease(tables);
    r->good = !other && read_rules(r, script, code);
    Bytes old = r->good && !r->place.count ? table(font, kCTFontTableKern) : (Bytes){0};
    if (old.length) {                                           // one table of pairs along the line, or it is Core Text's
      uint32_t pairs = u16(old, 10);
      r->good = u16(old, 0) == 0 && u16(old, 2) == 1 && u16(old, 8) == 1 && 18 + pairs * 6 <= old.length;
      if (r->good) r->pairs = (Bytes){old.at + 18, pairs * 6};
    }
    r->next = known;
    known = r;
  }
  os_unfair_lock_unlock(&lock);
  return r;
}
void type_shaper_free(Shaper *s) {
  if (s) free(s->regions), free(s);
}

// Arabic's vowel signs: at most one on a letter, or one with the sign that doubles it. Core Text puts more than those in an order of its own first, and takes the alef that has its madda apart for one.
static bool signs(const uint16_t *units, int32_t n) {
  int32_t on = 0;
  bool doubled = false;
  for (int32_t i = 0; i < n; i++) {
    bool sign = units[i] >= 0x64B && units[i] <= 0x652, twice = units[i] == 0x651;
    if (sign && (!i || units[i - 1] == 0x622 || on == 2 || (on == 1 && (twice == doubled || units[i] == 0x652 || units[i - 1] == 0x652)))) return false;
    on = sign ? on + 1 : 0;
    doubled = sign && (on == 2 || twice);
  }
  return true;
}
static int script_of(const uint16_t *units, int32_t n) {        // -1: another, or more than one
  int is = -2;
  for (int32_t i = 0; i < n; i++) {
    uint16_t u = units[i];
    int own;
    if (u < 0x41 || (u >= 0x5B && u <= 0x60) || (u >= 0x7B && u < 0xC0 && u != 0xAA && u != 0xBA) || u == 0xD7 || u == 0xF7) {
      if (u < 0x21 || u == 0xAD) return -1;
      continue;
    }
    if (u < 0x250) own = SCRIPT_LATIN;
    else if (u >= 0x370 && u < 0x400) own = SCRIPT_GREEK;
    else if (u >= 0x400 && u < 0x483) own = SCRIPT_CYRILLIC;
    else if (u >= 0x5D0 && u <= 0x5EA) own = SCRIPT_HEBREW;
    else if ((u >= 0x620 && u <= 0x652) || (u >= 0x671 && u <= 0x6D3)) own = SCRIPT_ARABIC;
    else if (u == 0x60C || u == 0x61B || u == 0x61F) continue;
    else if ((u >= 0x2010 && u <= 0x2027 && u != 0x2011) || u == 0x2032 || u == 0x2033 || u == 0x2039 || u == 0x203A || u == 0x20AC) continue;
    else return -1;
    if (is == -2) is = own;
    else if (is != own) return -1;
  }
  if (is == SCRIPT_ARABIC && !signs(units, n)) return -1;
  return is == -2 ? SCRIPT_LATIN : is;
}

static uint16_t faced(int script, uint16_t u) { return script >= SCRIPT_HEBREW ? (uint16_t)u_charMirror(u) : u; }   // from the right, brackets look the other way
static bool follow(Font *f, const Shaper *s, int script, const uint16_t *units, int32_t n, bool spaces, Shaped *out, int32_t *count, float *before, float *after) {
  const Rules *r = s->rules;
  Letter letters[SHAPED_MOST + 2];
  if (n > SHAPED_MOST / 2) return false;
  int32_t m = 0;
  uint16_t space = type_glyph_page(f, 0)->glyph[' '];
  if (spaces) letters[m++] = (Letter){.glyph = space, .unit = -1};
  for (int32_t i = 0; i < n; i++) {
    uint16_t u = faced(script, units[i]), is = type_glyph_page(f, u >> 8)->glyph[u & 255];
    if (!is) return false;
    letters[m++] = (Letter){.glyph = is, .unit = (int16_t)i};
  }
  if (spaces) letters[m++] = (Letter){.glyph = space, .unit = (int16_t)n};
  if (script == SCRIPT_ARABIC) {                                // by itself, last, in the middle, first: by what its neighbours reach out to
    int32_t last = -1, reached = U_JT_NON_JOINING;
    for (int32_t i = 0; i < n; i++) {
      int joins = u_getIntPropertyValue(units[i], UCHAR_JOINING_TYPE);
      if (joins == U_JT_TRANSPARENT) continue;
      bool back = (joins == U_JT_DUAL_JOINING || joins == U_JT_RIGHT_JOINING || joins == U_JT_JOIN_CAUSING) && (reached == U_JT_DUAL_JOINING || reached == U_JT_LEFT_JOINING || reached == U_JT_JOIN_CAUSING);
      if (back) letters[last].form = letters[last].form == 1 ? 4 : 3;
      letters[i + spaces].form = joins == U_JT_NON_JOINING ? 0 : back ? 2 : 1;
      last = i + spaces, reached = joins;
    }
  }
  Line l = {r, letters, m, SHAPED_MOST + 2};
  for (int stage = 0; stage < STAGES; stage++) {
    bool form = script == SCRIPT_ARABIC && stage >= 1 && stage <= 4;
    for (size_t k = 0; k < r->stage[stage].count; k++) {
      const Rule *rule = &r->subs[r->stage[stage].items[k]];
      for (int32_t i = 0; i < l.n;) {
        int32_t next = begins(rule, letters[i].glyph, r->glyphs) && (!form || letters[i].form == stage) ? apply(&l, rule, i, 0) : -1;
        i = next > i ? next : i + 1;
      }
    }
  }
  Moved moved[SHAPED_MOST + 2] = {0};
  *before = *after = 0;
  place(s, letters, l.n, spaces ? n : -2, moved, after);
  *after *= s->scale;
  *count = 0;
  // Where each stands from where the word begins, and a mark from what it is on.
  float at_x[SHAPED_MOST + 2], at_y[SHAPED_MOST + 2], pen = 0;
  bool right = script >= SCRIPT_HEBREW;
  for (int32_t i = 0; i < l.n; i++) {
    uint16_t glyph = letters[i].glyph;
    if (letters[i].unit < 0) *before += moved[i].wide * s->scale;
    if (letters[i].unit < 0 || letters[i].unit == n) { at_x[i] = at_y[i] = 0; continue; }
    float wide = glyph < r->glyphs && r->sort[glyph] == MARK ? 0 : advance_page(f, glyph >> 8)->wide[glyph & 255] + moved[i].wide * s->scale, left = right ? pen - wide : pen;
    int32_t on = moved[i].on - 1;
    at_x[i] = (on >= 0 ? at_x[on] : left) + moved[i].x * s->scale;
    at_y[i] = (on >= 0 ? at_y[on] : 0) + moved[i].y * s->scale;
    out[(*count)++] = (Shaped){glyph, letters[i].unit, wide, at_x[i] - left, at_y[i]};
    pen += right ? -wide : wide;
  }
  return true;
}

// Words in which most of what these rules do happens. Told by Core Text as one line.
static const char *const TRIALS[SCRIPTS] = {
  "Affable office VATA Wave, “To” Yes. AWAY 1984 fi-fi ‘Ty’ P. (f) 10:30 3×4 10–20 L’Avé fly—off ff ffi Qu? «Œuvre» ½ [a] {b} A/V x* @me #1 $5 50% ij ß ıİ łó & “V”",
  "Αυτό είναι, «Τα» ΑΥΓΟ Γάλα. (ώρα) Ρ. ϊΰ 1984", "Это «Та» ТАТА Уга, Гд. (ы) АУДИ ёж—Ўў її Љуљ 1984 ЬТ", "שלום «עולם», לא. (הוא) ״של״ זט—כן",
  "كتاب السلام، عليكم والله لا إلى في «هو» (مع)؟ محمد مُحَمَّدٌ بعد ذلك ىئء الأَلْفِ لأنّ كلًّا يجب گپ چه هنا تتبين بسم نهر سيستم ظلّ صغير قطط"};
static bool agrees(Font *f, const Shaper *s, const Language *language, int script) {
  CFStringRef text = CFStringCreateWithCString(NULL, TRIALS[script], kCFStringEncodingUTF8);
  CFIndex n = CFStringGetLength(text);
  uint16_t *units = malloc((size_t)n * 2);
  CFStringGetCharacters(text, CFRangeMake(0, n), units);
  bool right = script >= SCRIPT_HEBREW;
  CTWritingDirection way = right ? kCTWritingDirectionRightToLeft : kCTWritingDirectionLeftToRight;
  CTParagraphStyleSetting setting = {kCTParagraphStyleSpecifierBaseWritingDirection, sizeof way, &way};
  CTParagraphStyleRef style = CTParagraphStyleCreate(&setting, 1);
  const void *keys[] = {kCTFontAttributeName, kCTParagraphStyleAttributeName, kCTLanguageAttributeName}, *values[] = {f->ref, style, language->name};
  CFDictionaryRef all = CFDictionaryCreate(NULL, keys, values, language->name ? 3 : 2, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
  CFAttributedStringRef set = CFAttributedStringCreate(NULL, text, all);
  CTLineRef line = CTLineCreateWithAttributedString(set);
  CFArrayRef runs = CTLineGetGlyphRuns(line);
  // Every glyph as it is read, and where it stands.
  typedef struct { float x, y; uint16_t glyph; int32_t unit; } Is;
  int32_t many = (int32_t)CTLineGetGlyphCount(line), at = 0;
  Is *theirs = AZA_ARRAY(Is, (size_t)many + 1);
  for (CFIndex r = 0; r < CFArrayGetCount(runs); r++) {
    CTRunRef run = CFArrayGetValueAtIndex(runs, r);
    for (CFIndex g = 0, m = CTRunGetGlyphCount(run); g < m && at < many; g++) {
      CFIndex unit;
      CGPoint point;
      CGGlyph glyph;
      CFRange one = CFRangeMake(g, 1);
      CTRunGetStringIndices(run, one, &unit), CTRunGetPositions(run, one, &point), CTRunGetGlyphs(run, one, &glyph);
      theirs[right ? many - 1 - at : at] = (Is){(float)point.x, (float)point.y, glyph, (int32_t)unit};
      at++;
    }
  }
  bool good = at == many;
  int32_t compared = 0, next = 0;
  float gap = type_glyph_page(f, 0)->wide[' '], pen = 0, moved = 0;   // moved: from our places to theirs
  bool begun = false;
  for (int32_t from = 0, to; from < n && good; from = to + 1) {
    for (to = from; to < n && units[to] != ' ';) to++;
    while (next < many && theirs[next].unit < from) next++;
    Shaped ours[SHAPED_MOST];
    int32_t count;
    float before, after;
    bool whole = script_of(units + from, to - from) == script;
    for (int32_t i = from; i < to && whole; i++) whole = type_glyph_page(f, units[i] >> 8)->glyph[units[i] & 255];
    if (!whole) { begun = false; continue; }                    // a face that lacks one of these letters isn't asked for it
    if (!follow(f, s, script, units + from, to - from, true, ours, &count, &before, &after)) good = false;
    pen += right ? -before : before;
    for (int32_t i = 0; i < count && good; i++, next++) {
      if (right) pen -= ours[i].wide;
      if (next < many && !begun) moved = theirs[next].x - pen - ours[i].x, begun = true;
      // Of two marks that became one, either may be the one it is of.
      int32_t unit = from + ours[i].unit;
      bool same = next < many && (theirs[next].unit == unit || (abs(theirs[next].unit - unit) == 1 && type_goes_on(units[unit]) && type_goes_on(units[theirs[next].unit])));
      good = same && theirs[next].glyph == ours[i].glyph && fabsf(theirs[next].x - pen - ours[i].x - moved) < .01f && fabsf(theirs[next].y - ours[i].y) < .01f;
      if (!right) pen += ours[i].wide;
      compared++;
    }
    pen += right ? -after - gap : after + gap;
  }
  free(theirs), free(units);
  CFRelease(line), CFRelease(set), CFRelease(all), CFRelease(style), CFRelease(text);
  return good && compared > 8;
}

bool type_shape(const Cover *cover, const uint16_t *units, int32_t n, bool right, bool spaces, Shaped *out, int32_t *count, float *before, float *after) {
  Cover *c = (Cover *)cover;
  Font *f = type_font_at(c->font);
  if (n > SHAPED_MOST / 2 || f->book || f->spec.small_caps || f->spec.narrow != 1) return false;   // a book's file goes with the book, and its rules may be anything
  int script = script_of(units, n);
  if (script < 0 || right != (script >= SCRIPT_HEBREW)) return false;
  Shaper *s = atomic_load_explicit(&c->shapers[script], memory_order_acquire);
  if (!s) {
    s = AZA_NEW(Shaper);
    s->rules = rules_of(f->ref, script, c->language->code);
    s->scale = f->size / (float)CTFontGetUnitsPerEm(f->ref);
    s->good = s->rules->good && read_regions(s, f->ref) && agrees(f, s, c->language, script);
    Shaper *none = NULL;
    if (!atomic_compare_exchange_strong_explicit(&c->shapers[script], &none, s, memory_order_acq_rel, memory_order_acquire)) type_shaper_free(s), s = none;
  }
  return s->good && follow(f, s, script, units, n, spaces, out, count, before, after);
}
