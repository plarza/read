// Words and stretches of text as glyphs. Core Text's shaping is what takes the time, and a book says the same words again and again: so each is shaped once for each
// font, together with others, and stays for as long as the book is open, for all its looks. What asks for one never waits for who adds one.
#include "type_inside.h"

#include <dispatch/dispatch.h>
#include <math.h>
#include <stdlib.h>
#include <unistd.h>

// ---- rows and tables

int32_t type_rows_take(Rows *r, int32_t n) {
  if (n <= 0) return 0;
  for (;;) {
    uint32_t b = (uint32_t)r->count + (1u << r->shift);
    int k = 31 - __builtin_clz(b);
    if ((uint64_t)b + (uint64_t)n > 1ull << 31) abort();       // two thousand million of anything: nothing could go on
    if (b + (uint32_t)n > 1u << (k + 1)) {                      // what is taken together lies together
      r->count = (int32_t)((1u << (k + 1)) - (1u << r->shift));
      continue;
    }
    if (!atomic_load_explicit(&r->at[k - r->shift], memory_order_relaxed)) atomic_store_explicit(&r->at[k - r->shift], (char *)aza_alloc(((size_t)1 << k) * (size_t)r->size), memory_order_release);
    int32_t at = r->count;
    r->count += n;
    return at;
  }
}
void type_rows_free(Rows *r) { for (int i = 0; i < 24; i++) free(r->at[i]); }

static void put_in(Slots *s, uint64_t key, int32_t is) {
  uint32_t i = (uint32_t)(key >> 32) & s->mask;
  while (atomic_load_explicit(&s->at[i].key, memory_order_relaxed)) i = (i + 1) & s->mask;
  atomic_store_explicit(&s->at[i].is, is, memory_order_relaxed);
  atomic_store_explicit(&s->at[i].key, key, memory_order_release);
}
void type_table_put(Table *t, uint64_t key, int32_t is) {
  Slots *s = atomic_load_explicit(&t->now, memory_order_relaxed);
  if (!s || t->count * 2 > s->mask) {
    uint32_t size = s ? (s->mask + 1) * 2 : 64;
    Slots *more = aza_alloc(sizeof *more + size * sizeof *more->at);
    more->mask = size - 1;
    more->before = s;
    for (uint32_t i = 0; s && i <= s->mask; i++) if (s->at[i].key) put_in(more, s->at[i].key, s->at[i].is);
    atomic_store_explicit(&t->now, s = more, memory_order_release);
  }
  put_in(s, key, is);
  t->count++;
}
void type_table_free(Table *t) {
  for (Slots *s = t->now, *before; s; s = before) before = s->before, free(s);
  *t = (Table){0};
}

// Four units at a time; what is past the end counts as zeros.
uint64_t type_text_hash(const uint16_t *units, int32_t length) {
  uint64_t h = 0xCBF29CE484222325, four;
  for (int32_t i = 0; i < length; i += 4) {
    if (i + 4 <= length) memcpy(&four, units + i, 8);
    else four = 0, memcpy(&four, units + i, (size_t)(length - i) * 2);
    h = mixed(h, four);
  }
  return h ^ (uint64_t)length << 56;
}

// ---- what is known of a book's words

typedef struct {
  ReadWord is;
  int32_t units, length, tag;                                   // which text, and for whom: see TAG
  _Atomic int32_t broken;                                       // where it can be broken, and 1; 0: nobody has asked
} Word;
typedef struct Store {
  struct Store *next;
  const ReadEpub *book;
  const ReadSheet *sheet;                                       // both held
  const Language *language;
  Faces *faces;
  int32_t holds;                                                // under `stores_lock`
  os_unfair_lock lock;                                          // for who adds
  Table index;
  Rows words, carets, glyphs, places, runs, texts, broken;   // places: which unit of its word each glyph is of
} Store;
struct ReadType { ReadLook look; Store *store; };

#define TAG(font, loose, right) ((font) << 2 | (int32_t)(loose) << 1 | (int32_t)(right))   // loose: without ligatures; right: in a paragraph that runs from the right
enum { STORE_MOST = 1 << 17, KEPT = 64 };                       // words, before another look begins with none; the longest piece of a line that is kept

static os_unfair_lock stores_lock = OS_UNFAIR_LOCK_INIT;
static Store *stores;

static Store *store_new(const ReadEpub *book, const ReadSheet *sheet, const Language *language) {
  Store *s = AZA_NEW(Store);
  s->book = aza_snap_hold(book);
  s->sheet = aza_snap_hold(sheet);
  s->language = language;
  s->faces = type_faces_new(book, sheet);
  s->holds = 1;
  s->words = (Rows){.size = sizeof(Word), .shift = 9};
  s->carets = (Rows){.size = sizeof(float), .shift = 12};
  s->glyphs = (Rows){.size = sizeof(ReadGlyph), .shift = 12};
  s->places = (Rows){.size = sizeof(int32_t), .shift = 12};
  s->runs = (Rows){.size = sizeof(ReadGlyphRun), .shift = 9};
  s->texts = (Rows){.size = sizeof(uint16_t), .shift = 12};
  s->broken = (Rows){.size = 1, .shift = 12};
  return s;
}
static void store_end(Store *s) {
  type_table_free(&s->index);
  Rows *all[] = {&s->words, &s->carets, &s->glyphs, &s->places, &s->runs, &s->texts, &s->broken};
  for (size_t i = 0; i < sizeof all / sizeof *all; i++) type_rows_free(all[i]);
  type_faces_free(s->faces);
  aza_snap_drop(s->book), aza_snap_drop(s->sheet);
  free(s);
}
static void type_end(void *type) {
  Store *s = ((ReadType *)type)->store;
  os_unfair_lock_lock(&stores_lock);
  bool last = --s->holds == 0;
  if (last) {
    Store **at = &stores;
    while (*at != s) at = &(*at)->next;
    *at = s->next;
  }
  os_unfair_lock_unlock(&stores_lock);
  if (last) store_end(s);
}
static bool full(Store *s) {
  os_unfair_lock_lock(&s->lock);
  bool is = s->words.count > STORE_MOST;
  os_unfair_lock_unlock(&s->lock);
  return is;
}
ReadType *read_type(const ReadEpub *book, const ReadSheet *faces, const ReadLook *look) {
  ReadType *t = aza_snap_new(sizeof *t, type_end);
  t->look = *look;
  const Language *language = type_language_of(look->language);
  os_unfair_lock_lock(&stores_lock);
  Store *s = stores;
  while (s && (s->book != book || s->sheet != faces || s->language != language || full(s))) s = s->next;
  if (s) s->holds++;
  else {
    s = store_new(book, faces, language);
    s->next = stores;
    stores = s;
  }
  t->store = s;
  os_unfair_lock_unlock(&stores_lock);
  return t;
}

const ReadWord *read_word(ReadType *t, int32_t word) { return row(&t->store->words, word); }
const float *read_word_carets(ReadType *t, const ReadWord *w) { return row(&t->store->carets, w->carets); }
int32_t read_word_runs(ReadType *t, const ReadWord *w, const ReadGlyphRun **runs, const ReadGlyph **glyphs) {
  *runs = row(&t->store->runs, w->runs);
  *glyphs = row(&t->store->glyphs, w->glyphs);
  return w->run_count;
}

// ---- fonts

int32_t read_font(ReadType *t, const ReadChapter *c, int32_t style) {
  const ReadTextStyle *s = &c->styles[style];
  Spec spec = {.size = roundf(s->size * 2) / 2, .narrow = 1, .bold = s->bold, .italic = s->italic, .small_caps = s->small_caps};
  if (s->mono) spec.base = BASE_MONO;
  else if (t->look.face != FACE_ORIGINAL) spec.base = type_face_base(t->look.face);
  else {
    const AzaStr *families = NULL;
    int32_t n = s->family >= 0 && c->sheet ? css_families(c->sheet, s->family, &families) : 0;
    if (n > 0) spec.base = type_faces_base(t->store->faces, families, n, &spec.bold, &spec.italic);
  }
  return type_font_of(spec);
}
int32_t read_font_sized(ReadType *t, int32_t font, float times) {
  (void)t;
  Font *f = type_font_at(font);
  return type_font_sized(font, roundf(f->size * times * 16) / 16, f->spec.narrow);
}
const void *read_font_ref(ReadType *t, int32_t font) { return (void)t, type_font_at(font)->ref; }
ReadMetrics read_metrics(ReadType *t, int32_t font) { return (void)t, type_font_at(font)->metrics; }
const void *read_face_font(ReadFace face, float size, float weight) {
  return type_font_at(type_font_of((Spec){.base = type_face_base(face), .size = size, .narrow = 1, .bold = weight >= 600}))->ref;
}

// An edge even to the ruler looks ragged where light characters stand at it.
float read_hang(uint16_t unit) {
  switch (unit) {
    case 0x2010: case 0x2D: case 0xAD: return .55f;
    case 0x2E: case 0x2C: return .65f;
    case 0x3A: case 0x3B: case 0x2019: case 0x201D: case 0x27: case 0x22: return .4f;
    case 0x2013: return .25f;
    case 0x2014: return .15f;
    default: return 0;
  }
}

// ---- a line of Core Text's, read off

typedef struct { int32_t unit, font, run; uint16_t glyph; bool right; float wide, x, y; } Drawn;   // x, y: from the pen
typedef AZA_LIST(Drawn) DrawnList;

typedef struct { const uint16_t *units; const int32_t *fonts; const bool *loose; int32_t length, font; bool any_loose, right; const Language *language; } Text;   // fonts: of each unit, or NULL: `font`

static CTParagraphStyleRef from_right(void) {
  static CTParagraphStyleRef style;
  static dispatch_once_t once;
  dispatch_once(&once, ^{
    CTWritingDirection way = kCTWritingDirectionRightToLeft;
    CTParagraphStyleSetting setting = {kCTParagraphStyleSpecifierBaseWritingDirection, sizeof way, &way};
    style = CTParagraphStyleCreate(&setting, 1);
  });
  return style;
}
static CFNumberRef none(void) {
  static CFNumberRef number;
  static dispatch_once_t once;
  dispatch_once(&once, ^{
    int32_t zero = 0;
    number = CFNumberCreate(NULL, kCFNumberSInt32Type, &zero);
  });
  return number;
}
static CGFloat nothing(void *context) { return (void)context, 0; }

static CFDictionaryRef attributes(const Text *t, int32_t font, bool loose) {
  const void *keys[4], *values[4];
  CFIndex n = 0;
  keys[n] = kCTFontAttributeName, values[n++] = type_font_at(font)->ref;
  if (t->language->name) keys[n] = kCTLanguageAttributeName, values[n++] = t->language->name;
  if (loose) keys[n] = kCTLigatureAttributeName, values[n++] = none();
  if (t->right) keys[n] = kCTParagraphStyleAttributeName, values[n++] = from_right();
  return CFDictionaryCreate(NULL, keys, values, n, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
}

// Every glyph of a text on one line, from its left to its right.
static void draw(const Text *t, DrawnList *out) {
  out->count = 0;
  if (t->length <= 0) return;
  // A face without small capitals has its own capitals, smaller, in their place.
  const uint16_t *drawn = t->units;
  uint16_t *raised = NULL;
  bool raises = false;
  if (!t->fonts) raises = type_font_at(t->font)->spec.capitals;
  else for (int32_t i = 0; i < t->length && !raises; i++) raises = (!i || t->fonts[i] != t->fonts[i - 1]) && type_font_at(t->fonts[i])->spec.capitals;
  if (raises) {
    raised = malloc((size_t)t->length * 2);
    for (int32_t i = 0; i < t->length; i++) raised[i] = type_font_at(t->fonts ? t->fonts[i] : t->font)->spec.capitals ? type_capital(t->units[i]) : t->units[i];
    drawn = raised;
  }
  CFStringRef string = CFStringCreateWithCharactersNoCopy(NULL, drawn, t->length, kCFAllocatorNull);
  CFAttributedStringRef set;
  if (!t->fonts && !t->any_loose) {
    CFDictionaryRef all = attributes(t, t->font, false);
    set = CFAttributedStringCreate(NULL, string, all);
    CFRelease(all);
  } else {
    CFMutableAttributedStringRef made = CFAttributedStringCreateMutable(NULL, 0);
    CFAttributedStringReplaceString(made, CFRangeMake(0, 0), string);
    CFAttributedStringBeginEditing(made);
    for (int32_t i = 0, end; i < t->length; i = end) {
      int32_t font = t->fonts ? t->fonts[i] : t->font;
      bool loose = t->any_loose && t->loose[i];
      for (end = i + 1; end < t->length && (!t->fonts || t->fonts[end] == font) && (!t->any_loose || t->loose[end] == loose);) end++;
      CFDictionaryRef all = attributes(t, font, loose);
      CFAttributedStringSetAttributes(made, CFRangeMake(i, end - i), all, true);
      CFRelease(all);
      for (int32_t k = i; k < end; k++) {
        if (t->units[k] != 0xFFFC) continue;
        CTRunDelegateCallbacks calls = {kCTRunDelegateVersion1, NULL, nothing, nothing, nothing};
        CTRunDelegateRef delegate = CTRunDelegateCreate(&calls, NULL);
        CFAttributedStringSetAttribute(made, CFRangeMake(k, 1), kCTRunDelegateAttributeName, delegate);
        CFRelease(delegate);
      }
    }
    CFAttributedStringEndEditing(made);
    set = made;
  }
  CTLineRef line = CTLineCreateWithAttributedString(set);
  CFArrayRef runs = CTLineGetGlyphRuns(line);
  double pen = 0;
  CTFontRef last = NULL;
  int32_t number = t->font;
  enum { SOME = 256 };
  for (CFIndex r = 0, all = CFArrayGetCount(runs); r < all; r++) {
    CTRunRef run = CFArrayGetValueAtIndex(runs, r);
    CFIndex count = CTRunGetGlyphCount(run);
    if (count <= 0) continue;
    bool right = CTRunGetStatus(run) & kCTRunStatusRightToLeft;
    CTFontRef font = CFDictionaryGetValue(CTRunGetAttributes(run), kCTFontAttributeName);
    CGGlyph glyphs[SOME];
    CGPoint points[SOME];
    CGSize wides[SOME];
    CFIndex units[SOME];
    for (CFIndex from = 0; from < count; from += SOME) {
      CFIndex some = count - from < SOME ? count - from : SOME;
      CFRange range = CFRangeMake(from, some);
      CTRunGetGlyphs(run, range, glyphs);
      CTRunGetPositions(run, range, points);
      CTRunGetAdvances(run, range, wides);
      CTRunGetStringIndices(run, range, units);
      if (font != last) {
        // Mostly what was asked for; Core Text may still have chosen another.
        int32_t asked = t->fonts && units[0] >= 0 && units[0] < t->length ? t->fonts[units[0]] : t->font;
        CTFontRef ref = type_font_at(asked)->ref;
        number = !font || font == ref || CFEqual(font, ref) ? asked : type_font_number(font);
        last = font;
      }
      for (CFIndex g = 0; g < some; g++) {
        int32_t unit = units[g] < 0 ? 0 : units[g] >= t->length ? t->length - 1 : (int32_t)units[g];
        if (!r && !from && !g && t->units[unit] == ' ') pen = points[0].x;   // the spaces a line from the right ends in hang out at its left
        // A mark's advance only leads back from where it was moved to: the pen is where a glyph is and as much further as it says.
        double after = points[g].x + wides[g].width;
        if (after < pen) {                                      // nothing goes backwards: the one before is as much narrower, and a mark with nothing to stand on has no width
          Drawn *before = from + g ? &out->items[out->count - 1] : NULL;
          if (before && before->wide > (float)(pen - after) - .01f) before->wide = read_most(0, before->wide - (float)(pen - after)), pen = after;
          else after = pen;
        }
        AZA_PUSH(out, ((Drawn){unit, number, (int32_t)r, glyphs[g], right, (float)(after - pen), (float)(points[g].x - pen), (float)points[g].y}));
        pen = after;
      }
    }
  }
  CFRelease(line), CFRelease(set), CFRelease(string);
  free(raised);
}

// Where each unit starts when what is drawn for some of them together is shared out: an accent starts where the next letter does, and each letter of a ligature has its part.
static void share(const uint16_t *units, int32_t n, const float *wide, const bool *has, float *starts) {
  float x = 0;
  for (int32_t i = 0, end; i < n; i = end) {
    for (end = i + 1; end < n && !has[end];) end++;
    int32_t parts = 1, k = 0;
    if (end - i > 1) for (int32_t j = i + 1; j < end; j++) parts += !((units[j] & 0xFC00) == 0xDC00 || type_goes_on(units[j]));
    for (int32_t j = i; j < end; j++) {
      if (j > i && ((units[j] & 0xFC00) == 0xDC00 || type_goes_on(units[j]))) starts[j] = x + wide[i] * (float)k / (float)parts;
      else starts[j] = x + wide[i] * (float)k++ / (float)parts;
    }
    x += wide[i];
  }
}

// ---- new words

typedef struct {
  const uint16_t *units;
  uint64_t text;
  int32_t length, tag, font;                                    // font: what draws all of it, if not `mixed`
  int32_t word;                                                 // where it is, once it is
  uint32_t order;
  bool breaks, mixed;
  int8_t way;
  const struct Pool *pool;                                      // of one that isn't kept: where its glyphs are
  int32_t place;
} Ask;
typedef AZA_LIST(Ask) AskList;
// Words as they come from Core Text, before they have a place of their own.
typedef struct Pool {
  AZA_LIST(ReadWord) words;
  AZA_LIST(float) carets;
  AZA_LIST(ReadGlyph) glyphs;
  AZA_LIST(int32_t) places;
  AZA_LIST(ReadGlyphRun) runs;
  // To work in.
  DrawnList drawn;
  AZA_LIST(int32_t) count;
  void *room;
  size_t room_size;
} Pool;
static void pool_free(Pool *p) { free(p->words.items), free(p->carets.items), free(p->glyphs.items), free(p->places.items), free(p->runs.items), free(p->drawn.items), free(p->count.items), free(p->room); }
#define POOL_TAKE(list, n)                                                                                        \
  do {                                                                                                            \
    if ((list)->room < (list)->count + (size_t)(n)) {                                                             \
      (list)->room = ((list)->count + (size_t)(n)) * 2;                                                           \
      (list)->items = aza_grow((list)->items, aza_times((list)->room, sizeof *(list)->items));                    \
    }                                                                                                             \
    (list)->count += (size_t)(n);                                                                                 \
  } while (0)
static void *room(Pool *p, size_t size) {
  if (p->room_size < size) p->room = aza_grow(p->room, p->room_size = size * 2);
  return p->room;
}

// Which way it runs, and what draws it.
static void look_at(const Store *s, Ask *a, AzaArena *arena) {
  bool left = false, right = false, digit = false;
  for (int32_t i = 0; i < a->length; i++) {
    uint16_t u = a->units[i];
    if (u < 0x80) {
      if ((u | 0x20) >= 'a' && (u | 0x20) <= 'z') left = true;
      else if (u >= '0' && u <= '9') digit = true;
    } else if (right_letter(u) && u >= 0xD800 && u < 0xE000) right = true;
    else switch (u_charDirection(u)) {
      case U_LEFT_TO_RIGHT: left = true; break;
      case U_RIGHT_TO_LEFT: case U_RIGHT_TO_LEFT_ARABIC: right = true; break;
      case U_EUROPEAN_NUMBER: digit = true; break;
      case U_ARABIC_NUMBER: digit = right = true; break;
      case U_LEFT_TO_RIGHT_EMBEDDING: case U_LEFT_TO_RIGHT_OVERRIDE: case U_RIGHT_TO_LEFT_EMBEDDING: case U_RIGHT_TO_LEFT_OVERRIDE: case U_FIRST_STRONG_ISOLATE: case U_LEFT_TO_RIGHT_ISOLATE: case U_RIGHT_TO_LEFT_ISOLATE:
        left = right = true; break;
      default: break;
    }
  }
  if (a->tag & 1) a->way = left ? (right ? -1 : 0) : digit ? -1 : 1;
  else a->way = right ? (left || digit ? -1 : 1) : 0;
  int32_t base = a->tag >> 2;
  const Cover *cover = type_cover_of(base, s->language);
  a->font = base;
  a->mixed = false;
  int32_t few[KEPT], *fonts = a->length <= KEPT ? few : AZA_PUTS(arena, int32_t, a->length);
  if (!type_cover_fonts(cover, a->units, a->length, fonts)) return;
  a->font = fonts[0];
  for (int32_t i = 1; i < a->length; i++) if (fonts[i] != fonts[0]) a->font = base, a->mixed = true;
}
static uint64_t kind(const Ask *a) { return (uint64_t)a->font << 48 | (uint64_t)a->tag << 5 | (uint64_t)a->mixed << 4 | (uint64_t)(a->way + 1) << 2; }
static int by_kind(const void *x, const void *y) {
  const Ask *a = *(Ask *const *)x, *b = *(Ask *const *)y;
  uint64_t p = kind(a), q = kind(b);
  return p != q ? (p > q) - (p < q) : (a->order > b->order) - (a->order < b->order);
}

// Words of one kind as one line, a space between them: that takes a twentieth of the time each would take by itself.
// `apart`: words in a stand-in between spaces of the font that was asked for, as they are in a book. A letter may look at the space beside it and be another there, so that
// is what is right; but it takes three to eight times as long as one font throughout. So only those few are made again that a space did something to.
static void shape(const Store *s, Pool *p, Ask **asks, int32_t n, bool apart) {
  int32_t length = 1;
  for (int32_t k = 0; k < n; k++) length += asks[k]->length + 1;
  const Ask *first = asks[0];
  int32_t base = first->tag >> 2;
  bool mixed_fonts = first->mixed || apart, loose = first->tag & 2;
  size_t size = (size_t)length;
  char *at = room(p, size * (sizeof(uint16_t) + sizeof(int32_t) * 2 + sizeof(float) + sizeof(bool) * 2) + 64);
  int32_t *owner = (void *)at, *fonts = owner + size;
  float *wide = (void *)(fonts + size);
  uint16_t *units = (void *)(wide + size);
  bool *has = (void *)(units + size), *all_loose = has + size;
  int32_t m = 0;
  units[m] = ' ', owner[m++] = -1;
  for (int32_t k = 0; k < n; k++) {
    memcpy(units + m, asks[k]->units, (size_t)asks[k]->length * 2);
    for (int32_t i = 0; i < asks[k]->length; i++) owner[m + i] = k;
    if (!first->mixed) for (int32_t i = 0; mixed_fonts && i < asks[k]->length; i++) fonts[m + i] = first->font;
    else type_cover_fonts(type_cover_of(base, s->language), asks[k]->units, asks[k]->length, fonts + m);
    m += asks[k]->length;
    units[m] = ' ', owner[m++] = -1;
  }
  if (mixed_fonts) for (int32_t i = 0; i < m; i++) if (owner[i] < 0) fonts[i] = base;
  memset(wide, 0, size * sizeof *wide);
  memset(has, 0, size);
  memset(all_loose, loose, size);
  draw(&(Text){.units = units, .fonts = mixed_fonts ? fonts : NULL, .loose = all_loose, .length = m, .font = first->font, .any_loose = loose, .right = first->way == 1 || (first->tag & 1), .language = s->language}, &p->drawn);

  // How many glyphs each word has, and where its first one is.
  p->count.count = 0;
  POOL_TAKE(&p->count, n * 4);
  int32_t *count = p->count.items, *begin = count + n, *last = begin + n, *front = last + n;
  memset(count, 0, (size_t)n * sizeof *count);
  for (size_t g = 0; g < p->drawn.count; g++) {
    const Drawn *d = &p->drawn.items[g];
    int32_t k = owner[d->unit];
    wide[d->unit] += d->wide;
    has[d->unit] = true;
    if (k >= 0) {
      if (!count[k]++) front[k] = (int32_t)g;
      last[k] = (int32_t)g;
    }
  }
  size_t glyphs = p->glyphs.count, words = p->words.count;
  int32_t sum = 0;
  for (int32_t k = 0; k < n; k++) begin[k] = (int32_t)glyphs + sum, sum += count[k];
  POOL_TAKE(&p->glyphs, sum);
  POOL_TAKE(&p->places, sum);
  POOL_TAKE(&p->words, n);

  // Some faces kern with the space: that isn't the word's own, as it may stand at a line's end. What a pair gives or takes is told of the one at its left: of the letter
  // before a space and of the space before a letter; read from the right, the other way round.
  Font *font = type_font_at(first->font);
  float space = font->metrics.space;
  bool plain = first->way >= 0 && !mixed_fonts, back = first->way == 1, stands = plain && first->font != base;
  int32_t start = 1, touched = 0;
  CGGlyph *ends = plain ? malloc((size_t)n * 2 * (sizeof(CGGlyph) + sizeof(CGSize)) + 16) : NULL;
  CGSize *natural = ends ? (void *)(((uintptr_t)(ends + n * 2) + 7) & ~(uintptr_t)7) : NULL;
  if (ends) {
    for (int32_t k = 0; k < n; k++) ends[k] = count[k] ? p->drawn.items[last[k]].glyph : 0, ends[n + k] = count[k] ? p->drawn.items[front[k]].glyph : 0;
    CTFontGetAdvancesForGlyphs(font->ref, kCTFontOrientationHorizontal, ends, natural, stands ? n * 2 : n);
  }
  Ask **again = stands ? malloc((size_t)n * sizeof *again) : NULL;
  for (int32_t k = 0; k < n; k++) {
    Ask *a = asks[k];
    ReadWord w = {.text = a->text, .breaks = a->breaks, .way = a->way, .glyphs = begin[k], .glyph_count = count[k], .carets = (int32_t)p->carets.count};
    if (stands && count[k]) {
      bool did = fabsf(wide[start - 1] - space) > .001f || fabsf(wide[start + a->length] - space) > .001f;
      for (int side = 0; side < 2 && !did; side++) {
        const Drawn *d = &p->drawn.items[side ? front[k] : last[k]];
        did = d->font != first->font || fabsf(d->wide - (float)natural[side ? n + k : k].width) > .001f;
      }
      if (did) again[touched++] = a;
    } else if (ends && count[k]) {
      const Drawn *d = &p->drawn.items[last[k]];
      float more = d->wide - (float)natural[k].width;
      if (d->font == first->font && fabsf(more) > .001f && fabsf(more) < font->size / 2 && !type_goes_on(units[d->unit])) {
        wide[d->unit] -= more;
        *(back ? &w.before : &w.after) = more;
      }
      float beside = wide[back ? start + a->length : start - 1] - space;
      if (fabsf(beside) > .001f && fabsf(beside) < font->size) *(back ? &w.after : &w.before) = beside;
    }
    POOL_TAKE(&p->carets, a->length);
    float *carets = p->carets.items + w.carets;
    share(units + start, a->length, wide + start, has + start, carets);
    for (int32_t i = 0; i < a->length; i++) w.width += wide[start + i];
    if (a->length > 1) w.hang = read_hang(a->units[a->length - 1]) * read_most(0, w.width - carets[a->length - 1]);
    w.runs = -1;
    p->words.items[words + (size_t)k] = w;
    a->pool = p;
    a->place = (int32_t)words + k;
    start += a->length + 1;
  }
  free(ends);
  // The glyphs, from each word's left to its right.
  float pen = 0;
  int32_t now = -1;
  memset(count, 0, (size_t)n * sizeof *count);
  for (size_t g = 0; g < p->drawn.count; g++) {
    const Drawn *d = &p->drawn.items[g];
    int32_t k = owner[d->unit];
    if (k != now) pen = 0, now = k;
    if (k < 0) continue;
    int32_t to = begin[k] + count[k];
    ReadWord *w = &p->words.items[words + (size_t)k];
    p->glyphs.items[to] = (ReadGlyph){d->glyph, pen + d->x, d->y};
    p->places.items[to] = d->unit;                              // counted from the line's first for now
    ReadGlyphRun *run = w->run_count ? &p->runs.items[p->runs.count - 1] : NULL;
    if (!run || run->font != d->font) {
      if (w->runs < 0) w->runs = (int32_t)p->runs.count;
      AZA_PUSH(&p->runs, ((ReadGlyphRun){d->font, count[k], 0}));
      w->run_count++;
      run = &p->runs.items[p->runs.count - 1];
      const ReadMetrics *its = &type_font_at(d->font)->metrics;
      w->ascent = read_most(w->ascent, its->ascent);
      w->descent = read_most(w->descent, its->descent);
    }
    run->count++;
    count[k]++;
    pen += d->wide;
  }
  start = 1;
  for (int32_t k = 0; k < n; k++) {
    for (int32_t i = 0; i < count[k]; i++) p->places.items[begin[k] + i] -= start;
    ReadWord *w = &p->words.items[words + (size_t)k];
    if (w->runs < 0) w->runs = 0;
    start += asks[k]->length + 1;
  }
  if (touched) shape(s, p, again, touched, true);
  free(again);
}

// The same for one word, by the font's own rules; false: Core Text has to do it.
static bool own(const Store *s, Pool *p, Ask *a) {
  if (a->mixed || a->way < 0 || a->tag & 2 || !a->length || (a->tag & 1 && !a->way)) return false;
  Font *font = type_font_at(a->font);
  if (font->spec.capitals) return false;
  Shaped out[SHAPED_MOST];
  int32_t n;
  bool stands = a->font != a->tag >> 2;
  ReadWord w = {.text = a->text, .breaks = a->breaks, .way = a->way, .ascent = font->metrics.ascent, .descent = font->metrics.descent, .run_count = 1};
  if (!type_shape(type_cover_of(a->font, s->language), a->units, a->length, a->way, !stands, out, &n, &w.before, &w.after)) return false;
  w.glyphs = (int32_t)p->glyphs.count, w.glyph_count = n, w.carets = (int32_t)p->carets.count, w.runs = (int32_t)p->runs.count;
  float wide[SHAPED_MOST] = {0};
  bool has[SHAPED_MOST] = {0};
  for (int32_t g = 0; g < n; g++) wide[out[g].unit] += out[g].wide, has[out[g].unit] = true, w.width += out[g].wide;
  POOL_TAKE(&p->carets, a->length);
  float *carets = p->carets.items + w.carets, pen = 0;
  share(a->units, a->length, wide, has, carets);
  if (a->length > 1) w.hang = read_hang(a->units[a->length - 1]) * read_most(0, w.width - carets[a->length - 1]);
  for (int32_t k = 0; k < n; k++) {
    const Shaped *g = &out[a->way ? n - 1 - k : k];
    AZA_PUSH(&p->glyphs, ((ReadGlyph){g->glyph, pen + g->x, g->y}));
    AZA_PUSH(&p->places, g->unit);
    pen += g->wide;
  }
  AZA_PUSH(&p->runs, ((ReadGlyphRun){a->font, 0, n}));
  AZA_PUSH(&p->words, w);
  a->pool = p;
  a->place = (int32_t)p->words.count - 1;
  return true;
}

static Word *find(const Store *s, uint64_t key, int32_t tag, const uint16_t *units, int32_t length, int32_t *number) {
  uint32_t place = 0;
  for (int32_t n; (n = table_next(&s->index, key, &place)) >= 0;) {
    Word *w = row(&s->words, n);
    if (w->tag == tag && w->length == length && !memcmp(row(&s->texts, w->units), units, (size_t)length * 2)) return *number = n, w;
  }
  return NULL;
}
static uint64_t key_for(uint64_t text, int32_t tag) {
  uint64_t key = mixed(text, (uint64_t)tag * 0x9E3779B97F4A7C15);
  return key ? key : 1;
}

typedef struct { Store *store; Ask **asks; int32_t count, parts; Pool *pools; } Work;
static void part(void *context, size_t k) {
  Work *w = context;
  int32_t from = (int32_t)((int64_t)w->count * (int64_t)k / w->parts), to = (int32_t)((int64_t)w->count * ((int64_t)k + 1) / w->parts);
  enum { TOGETHER = 64, UNITS = 2048 };
  while (from < to) {
    int32_t end = from + 1, units = w->asks[from]->length;
    if (w->asks[from]->way >= 0) while (end < to && end - from < TOGETHER && units < UNITS && kind(w->asks[end]) == kind(w->asks[from])) units += w->asks[end++]->length;
    shape(w->store, &w->pools[k], w->asks + from, end - from, false);
    from = end;
  }
}

static void own_part(void *context, size_t k) {                  // what is done has a pool from then on
  Work *w = context;
  int32_t from = (int32_t)((int64_t)w->count * (int64_t)k / w->parts), to = (int32_t)((int64_t)w->count * ((int64_t)k + 1) / w->parts);
  for (int32_t i = from; i < to; i++) own(w->store, &w->pools[k], w->asks[i]);
}

typedef struct { Pool *pools; int32_t count; } Pools;
static void pools_free(Pools *p) {
  for (int32_t i = 0; i < p->count; i++) pool_free(&p->pools[i]);
  free(p->pools);
}
static void shape_these(Store *s, Ask **order, int32_t n, Pools pools) {   // on every core if there are many
  qsort(order, (size_t)n, sizeof *order, by_kind);
  // The font's own rules take so little that waking another core pays only for very many; Core Text's a hundred times as much.
  enum { LEAST = 64, LEAST_OWN = 4096 };
  int32_t most = pools.count, parts = n / LEAST_OWN < 1 ? 1 : n / LEAST_OWN < most ? n / LEAST_OWN : most;
  Work work = {s, order, n, parts, pools.pools};
  if (parts == 1) own_part(&work, 0);
  else dispatch_apply_f((size_t)parts, DISPATCH_APPLY_AUTO, &work, own_part);
  int32_t left = 0;
  for (int32_t k = 0; k < n; k++) if (!order[k]->pool) order[left++] = order[k];
  parts = left / LEAST < 1 ? 1 : left / LEAST < most ? left / LEAST : most;
  work.count = left;
  work.parts = parts;
  if (left && parts == 1) part(&work, 0);
  else if (left) dispatch_apply_f((size_t)parts, DISPATCH_APPLY_AUTO, &work, part);
}

// A word that several fonts draw is as many stretches side by side: letters of two fonts do nothing to each other, and each stretch is shaped with others of its font.
static void put_together(Pool *to, Ask *a, const Ask *parts, int32_t n) {
  ReadWord w = {.text = a->text, .breaks = a->breaks, .way = a->way, .carets = (int32_t)to->carets.count, .glyphs = (int32_t)to->glyphs.count, .runs = (int32_t)to->runs.count};
  int32_t base = a->tag >> 2;
  for (int32_t k = 0; k < n; k++) {
    const ReadWord *its = &parts[k].pool->words.items[parts[k].place];
    w.width += its->width, w.glyph_count += its->glyph_count, w.run_count += its->run_count;
    w.ascent = read_most(w.ascent, its->ascent), w.descent = read_most(w.descent, its->descent);
    if (!k && parts[k].font == base) w.before = its->before;
    if (k == n - 1 && parts[k].font == base) w.after = its->after;
  }
  POOL_TAKE(&to->carets, a->length);
  float along = 0;
  for (int32_t k = 0, from = 0; k < n; from += parts[k++].length) {
    const ReadWord *its = &parts[k].pool->words.items[parts[k].place];
    for (int32_t i = 0; i < parts[k].length; i++) to->carets.items[w.carets + from + i] = along + parts[k].pool->carets.items[its->carets + i];
    along += its->width;
  }
  // From its left: read from the right, the last stretch comes first.
  along = 0;
  for (int32_t j = 0; j < n; j++) {
    int32_t k = a->way ? n - 1 - j : j, from = (int32_t)(parts[k].units - a->units), begun = (int32_t)to->glyphs.count - w.glyphs;
    const ReadWord its = parts[k].pool->words.items[parts[k].place];
    for (int32_t i = 0; i < its.glyph_count; i++) {
      ReadGlyph g = parts[k].pool->glyphs.items[its.glyphs + i];
      int32_t place = parts[k].pool->places.items[its.glyphs + i];
      g.x += along;
      AZA_PUSH(&to->glyphs, g);
      AZA_PUSH(&to->places, from + place);
    }
    for (int32_t i = 0; i < its.run_count; i++) {
      ReadGlyphRun r = parts[k].pool->runs.items[its.runs + i];
      r.start += begun;
      AZA_PUSH(&to->runs, r);
    }
    along += its.width;
  }
  if (a->length > 1) w.hang = read_hang(a->units[a->length - 1]) * read_most(0, w.width - to->carets.items[w.carets + a->length - 1]);
  AZA_PUSH(&to->words, w);
  a->pool = to;
  a->place = (int32_t)to->words.count - 1;
}

// Shapes them all. Those to be kept get their place; the others are in the pools until those are let go of.
static Pools shape_all(Store *s, Ask *asks, int32_t n, bool keep) {
  if (!n) return (Pools){0};
  static _Atomic long cores;
  if (!cores) cores = sysconf(_SC_NPROCESSORS_ONLN);
  Pools pools = {AZA_ARRAY(Pool, (size_t)cores * 2), (int32_t)cores * 2};
  AzaArena arena = {0};
  AskList parts = {0};
  for (int32_t k = 0; k < n; k++) {
    Ask *a = &asks[k];
    a->order = (uint32_t)k;
    look_at(s, a, &arena);
    if (!a->mixed || a->way < 0) continue;                      // one that runs both ways has to be put in order whole
    int32_t *fonts = AZA_PUTS(&arena, int32_t, a->length);
    type_cover_fonts(type_cover_of(a->tag >> 2, s->language), a->units, a->length, fonts);
    a->word = (int32_t)parts.count;                             // for now
    for (int32_t i = 0, end; i < a->length; i = end) {
      for (end = i + 1; end < a->length && fonts[end] == fonts[i];) end++;
      AZA_PUSH(&parts, ((Ask){.units = a->units + i, .length = end - i, .tag = a->tag, .font = fonts[i], .way = a->way, .order = (uint32_t)(n + (int32_t)parts.count)}));
    }
    a->place = (int32_t)parts.count - a->word;
  }
  aza_arena_free(&arena);
  Ask **order = malloc(((size_t)n + parts.count) * sizeof *order);
  int32_t count = 0;
  for (int32_t k = 0; k < n; k++) if (!asks[k].mixed || asks[k].way < 0) order[count++] = &asks[k];
  for (size_t k = 0; k < parts.count; k++) order[count++] = &parts.items[k];
  shape_these(s, order, count, pools);
  for (int32_t k = 0; k < n && parts.count; k++) if (asks[k].mixed && asks[k].way >= 0) put_together(&pools.pools[0], &asks[k], parts.items + asks[k].word, asks[k].place);
  free(parts.items);
  os_unfair_lock_lock(&s->lock);
  for (int32_t k = 0; k < n; k++) {
    Ask *a = &asks[k];
    if (!keep && a->length > KEPT) continue;
    uint64_t key = key_for(a->text, a->tag);
    // Another thread may have been quicker with the same word.
    if (find(s, key, a->tag, a->units, a->length, &a->word)) { a->pool = NULL; continue; }
    ReadWord w = a->pool->words.items[a->place];
    int32_t glyphs = type_rows_take(&s->glyphs, w.glyph_count), places = type_rows_take(&s->places, w.glyph_count), carets = type_rows_take(&s->carets, a->length), runs = type_rows_take(&s->runs, w.run_count);
    int32_t units = type_rows_take(&s->texts, a->length), word = type_rows_take(&s->words, 1);
    if (w.glyph_count) memcpy(row(&s->glyphs, glyphs), a->pool->glyphs.items + w.glyphs, (size_t)w.glyph_count * sizeof(ReadGlyph));
    if (w.glyph_count) memcpy(row(&s->places, places), a->pool->places.items + w.glyphs, (size_t)w.glyph_count * sizeof(int32_t));
    if (w.run_count) memcpy(row(&s->runs, runs), a->pool->runs.items + w.runs, (size_t)w.run_count * sizeof(ReadGlyphRun));
    if (a->length) memcpy(row(&s->carets, carets), a->pool->carets.items + w.carets, (size_t)a->length * sizeof(float));
    if (a->length) memcpy(row(&s->texts, units), a->units, (size_t)a->length * 2);
    w.glyphs = glyphs, w.carets = carets, w.runs = runs;
    *(Word *)row(&s->words, word) = (Word){w, units, a->length, a->tag, 0};
    type_table_put(&s->index, key, word);
    a->word = word;
    a->pool = NULL;
  }
  os_unfair_lock_unlock(&s->lock);
  free(order);
  return pools;
}

// The words asked for so far, so that one is asked for once.
typedef struct { AskList asks; int32_t *slots; uint32_t mask; } Asking;
static int32_t ask(Asking *q, const uint16_t *units, int32_t length, uint64_t text, int32_t tag, bool breaks) {
  if (q->asks.count * 2 >= q->mask) {
    uint32_t size = q->mask ? (q->mask + 1) * 4 : 256;
    free(q->slots);
    q->slots = AZA_ARRAY(int32_t, size);
    q->mask = size - 1;
    for (size_t i = 0; i < q->asks.count; i++) {
      uint32_t at = (uint32_t)(key_for(q->asks.items[i].text, q->asks.items[i].tag) >> 32) & q->mask;
      while (q->slots[at]) at = (at + 1) & q->mask;
      q->slots[at] = (int32_t)i + 1;
    }
  }
  uint32_t at = (uint32_t)(key_for(text, tag) >> 32) & q->mask;
  for (; q->slots[at]; at = (at + 1) & q->mask) {
    const Ask *a = &q->asks.items[q->slots[at] - 1];
    if (a->text == text && a->tag == tag && a->length == length && !memcmp(a->units, units, (size_t)length * 2)) return q->slots[at] - 1;
  }
  AZA_PUSH(&q->asks, ((Ask){.units = units, .length = length, .text = text, .tag = tag, .breaks = breaks}));
  return (q->slots[at] = (int32_t)q->asks.count) - 1;
}
static void asking_free(Asking *q) { free(q->asks.items), free(q->slots); }

// ---- a chapter as words

// Scripts whose lines don't break at spaces.
static bool unspaced(uint16_t u) {
  return u >= 0xE00 && (u <= 0x109F || (u >= 0x1100 && u <= 0x11FF) || (u >= 0x1780 && u <= 0x17FF) || (u >= 0x2E80 && u <= 0xD7FF) || (u >= 0xD840 && u <= 0xD87F) || (u >= 0xF900 && u <= 0xFAFF)
                        || (u >= 0xFF00 && u <= 0xFFEF));
}

#define EACH(unit) ((uint64_t)(unit) * 0x0001000100010001u)
#define NOUGHT(v) (((v) - EACH(1)) & ~(v) & EACH(0x8000))       // the top bit of the first unit that is 0, and maybe of some after it

typedef struct { ReadPieces is; ReadPiece *pieces; } Pieces;
static void pieces_end(void *p) { free(((Pieces *)p)->pieces); }

const ReadPieces *read_pieces(ReadType *t, const ReadChapter *c) {
  Store *s = t->store;
  Pieces *out = aza_snap_new(sizeof *out, pieces_end);
  // Each style's font; -1: what is set in it isn't made of words with a width of their own.
  int32_t *fonts = AZA_ARRAY(int32_t, (size_t)c->style_count + 1);
  for (int32_t k = 0; k < c->style_count; k++) {
    const ReadTextStyle *y = &c->styles[k];
    fonts[k] = y->letters != 0 || y->words != 0 || y->emphasis || y->combine ? -1 : read_font(t, c, k);
  }
  ReadSpan *paragraphs = aza_alloc_many((size_t)c->paragraph_count + 1, sizeof *paragraphs);
  AZA_LIST(ReadPiece) list = {0};
  typedef struct { uint64_t text; int32_t tag; bool breaks; } Key;
  AZA_LIST(Key) keys = {0};                                     // of the paragraph's pieces, until it is known to be words
  list.room = (size_t)c->length / 4 + 16;
  list.items = aza_grow(NULL, aza_times(list.room, sizeof *list.items));
  Asking new = {0};
  const uint16_t *units = c->units;
  int32_t y = 0, ruby = 0;
  for (int32_t k = 0; k < c->paragraph_count; k++) {
    const ReadParagraph *p = &c->paragraphs[k];
    int32_t first = (int32_t)list.count, i = p->span.from, end = p->span.to - 1, odd = 0;
    paragraphs[k] = (ReadSpan){first, first};
    while (ruby < c->ruby_count && c->rubies[ruby].base.to <= p->span.from) ruby++;
    if (!p->plain || p->pre || (ruby < c->ruby_count && c->rubies[ruby].base.from < p->span.to)) continue;
    // A bullet and its tab aren't words: the text starts after them.
    if (p->marker) {
      int32_t tab = i;
      while (tab < end && units[tab] != 0x09) tab++;
      if (tab < end) i = tab + 1;
    }
    if (end <= i) continue;
    int32_t from = i;
    bool words = true;
    keys.count = 0;
    while (y + 1 < c->styled_count && c->styled[y + 1].at <= i) y++;
    while (i < end && words) {
      int32_t next = y + 1 < c->styled_count && c->styled[y + 1].at < end ? c->styled[y + 1].at : end, font = fonts[c->styled[y].style], tag = font < 0 ? 0 : TAG(font, false, p->right_to_left);
      if (font < 0) words = false;
      while (i < next && words) {
        int32_t start = i;
        uint64_t h = 0xCBF29CE484222325, high = 0, dash = 0;
        for (;;) {
          uint64_t four = 0;
          int32_t n = 4;
          if (i + 4 <= next) memcpy(&four, units + i, 8);
          else if (i < next) n = next - i, memcpy(&four, units + i, (size_t)n * 2);
          else break;
          uint64_t gap = NOUGHT(four ^ EACH(' '));
          bool ends = gap != 0 || n < 4;
          if (gap) {
            int32_t before = __builtin_ctzll(gap) / 16;
            if (before < n) n = before;
            four &= n ? ~0ull >> (64 - 16 * n) : 0;
          }
          if (n) h = mixed(h, four);
          high |= four & EACH(0xFE00);
          dash |= NOUGHT(four ^ EACH('-')) | NOUGHT(four ^ EACH(0xAD));
          i += n;
          if (ends) break;
        }
        int32_t length = i - start;
        while (i < next && units[i] == ' ') i++;
        int32_t spaces = i - start - length;
        // Spaces in a style of their own belong to the piece before them.
        if (!length && (int32_t)list.count > first) {
          list.items[list.count - 1].spaces += spaces;
          continue;
        }
        bool breaks = dash != 0;
        if (high) {
          for (int32_t j = start; j < start + length; j++) {
            odd += unspaced(units[j]);
            breaks |= units[j] >= 0x2010 && units[j] <= 0x2014;
          }
        }
        h ^= (uint64_t)length << 56;
        AZA_PUSH(&list, ((ReadPiece){start, length, 0, spaces, font}));
        AZA_PUSH(&keys, ((Key){h, tag, breaks}));
      }
      if (i < end && words) y++;
    }
    if (!words || odd * 4 > end - from) list.count = (size_t)first;
    for (size_t j = (size_t)first; j < list.count; j++) {
      ReadPiece *piece = &list.items[j];
      Key key = keys.items[j - (size_t)first];
      if (!find(s, key_for(key.text, key.tag), key.tag, units + piece->start, piece->length, &piece->word)) piece->word = -1 - ask(&new, units + piece->start, piece->length, key.text, key.tag, key.breaks);
    }
    paragraphs[k].to = (int32_t)list.count;
  }
  Pools pools = shape_all(s, new.asks.items, (int32_t)new.asks.count, true);
  if (new.asks.count) for (size_t k = 0; k < list.count; k++) if (list.items[k].word < 0) list.items[k].word = new.asks.items[-1 - list.items[k].word].word;
  pools_free(&pools);
  asking_free(&new);
  free(keys.items);
  free(fonts);
  // Both in one piece of memory.
  size_t spans = ((size_t)c->paragraph_count + 1) * sizeof *paragraphs;
  out->pieces = aza_grow(list.items, list.count * sizeof *list.items + spans);
  memcpy(out->pieces + list.count, paragraphs, spans);
  free(paragraphs);
  out->is = (ReadPieces){out->pieces, (int32_t)list.count, (const ReadSpan *)(out->pieces + list.count)};
  return &out->is;
}

int32_t read_hyphens(ReadType *t, const uint16_t *units, int32_t length, uint64_t key, uint8_t *at, int32_t most) {
  return t->look.hyphens ? type_hyphens_in(units, length, t->store->language, key, true, at, most) : 0;
}
int32_t read_hyphens_known(ReadType *t, const uint16_t *units, int32_t length, uint64_t key, uint8_t *at, int32_t most) {
  return t->look.hyphens ? type_hyphens_in(units, length, t->store->language, key, false, at, most) : 0;
}

int32_t read_word_hyphens(ReadType *t, int32_t word, const uint8_t **at) {
  Store *s = t->store;
  Word *w = row(&s->words, word);
  *at = NULL;
  if (!t->look.hyphens || w->length < 5) return 0;
  int32_t is = atomic_load_explicit(&w->broken, memory_order_acquire);
  if (!is) {
    uint8_t places[256];
    int32_t count = type_hyphens_in(row(&s->texts, w->units), w->length, s->language, w->is.text, false, places, 255);
    if (count < 0) return -1;
    os_unfair_lock_lock(&s->lock);
    is = atomic_load_explicit(&w->broken, memory_order_relaxed);
    if (!is) {
      is = type_rows_take(&s->broken, count + 1) + 1;
      uint8_t *to = row(&s->broken, is - 1);
      to[0] = (uint8_t)count;
      if (count) memcpy(to + 1, places, (size_t)count);
      atomic_store_explicit(&w->broken, is, memory_order_release);
    }
    os_unfair_lock_unlock(&s->lock);
  }
  const uint8_t *known = row(&s->broken, is - 1);
  *at = known + 1;
  return known[0];
}

int32_t read_breaks(ReadType *t, const uint16_t *units, int32_t length, int32_t *at, int32_t most) { return type_breaks_in(units, length, t->store->language, at, most); }

// ---- a stretch, whole

typedef struct {
  AzaArena *arena;
  AZA_LIST(ReadShapedRun) runs;
  AZA_LIST(ReadGlyph) glyphs;
  AZA_LIST(int32_t) places;
  float *carets;
  float pen, ascent, descent;
  int32_t from;                                                 // of the span in its chapter
  bool vertical, alone;                                         // alone: nothing is added to the last run
} Line;

static void tall(Line *l, int32_t font, bool stands) {
  const Font *f = type_font_at(font);
  float half = stands ? f->size / 2 : (f->metrics.ascent + f->metrics.descent) / 2;
  l->ascent = read_most(l->ascent, l->vertical ? half : f->metrics.ascent);
  l->descent = read_most(l->descent, l->vertical ? half : f->metrics.descent);
}
// The run that units from `from` on belong to: the last one if it is alike, and has letters or spaces in it: a picture's, a tab's and a line break's are their own.
static ReadShapedRun *run_for(Line *l, int32_t font, int32_t style, bool turned, bool right, int32_t from) {
  ReadShapedRun *r = l->runs.count ? &l->runs.items[l->runs.count - 1] : NULL;
  if (r && !l->alone && r->font == font && r->style == style && r->turned == turned && r->right_to_left == right && r->span.to == l->from + from) return r;
  AZA_PUSH(&l->runs, ((ReadShapedRun){.font = font, .from = l->pen, .to = l->pen, .right_to_left = right, .turned = turned, .style = style, .span = {l->from + from, l->from + from}}));
  l->alone = false;
  return &l->runs.items[l->runs.count - 1];
}
static void glyph(Line *l, ReadShapedRun *r, uint16_t is, float x, float y, int32_t unit) {
  AZA_PUSH(&l->glyphs, ((ReadGlyph){is, x, y}));
  AZA_PUSH(&l->places, unit);
  r->count++;
}
static const ReadShaped *line_done(Line *l, int32_t n, bool from_right) {
  ReadShaped *out = AZA_PUT(l->arena, ReadShaped);
  out->run_count = (int32_t)l->runs.count;
  out->runs = AZA_PUTS(l->arena, ReadShapedRun, l->runs.count);
  ReadGlyph *glyphs = AZA_PUTS(l->arena, ReadGlyph, l->glyphs.count);
  int32_t *places = AZA_PUTS(l->arena, int32_t, l->places.count);
  if (l->glyphs.count) memcpy(glyphs, l->glyphs.items, l->glyphs.count * sizeof *glyphs), memcpy(places, l->places.items, l->places.count * sizeof *places);
  for (size_t k = 0; k < l->runs.count; k++) {
    out->runs[k] = l->runs.items[k];
    out->runs[k].glyphs = glyphs;
    out->runs[k].units = places;
    glyphs += l->runs.items[k].count;
    places += l->runs.items[k].count;
  }
  out->width = l->pen;
  out->ascent = l->ascent;
  out->descent = l->descent;
  out->carets = l->carets;
  out->carets[n] = from_right ? 0 : l->pen;
  free(l->runs.items), free(l->glyphs.items), free(l->places.items);
  return out;
}

// Full-width punctuation is half empty: what opens has its room before it, what closes behind it. Where two stand together, one room is enough.
enum { SQUARE_PLAIN, SQUARE_OPENS, SQUARE_CLOSES, SQUARE_MIDDLE };
static int punctuation(uint16_t u, const Language *language) {
  switch (u) {
    case 0x3008: case 0x300A: case 0x300C: case 0x300E: case 0x3010: case 0x3014: case 0x3016: case 0x3018: case 0x301A: case 0x301D: case 0xFF08: case 0xFF3B: case 0xFF5B: case 0xFF5F: case 0x2018: case 0x201C: return SQUARE_OPENS;
    case 0x3009: case 0x300B: case 0x300D: case 0x300F: case 0x3011: case 0x3015: case 0x3017: case 0x3019: case 0x301B: case 0x301E: case 0x301F: case 0xFF09: case 0xFF3D: case 0xFF5D: case 0xFF60: case 0x2019: case 0x201D: return SQUARE_CLOSES;
    case 0x3001: case 0x3002: case 0xFF0C: case 0xFF0E: return language->old_stops ? SQUARE_PLAIN : SQUARE_CLOSES;
    case 0x30FB: case 0xFF1A: case 0xFF1B: return SQUARE_MIDDLE;
    default: return SQUARE_PLAIN;
  }
}
// Characters that stand each in a square of its own, whatever is beside them.
static bool square(uint16_t u) {
  if (u < 0x2E80) return false;
  return u <= 0x2FDF || (u >= 0x3000 && u <= 0x303F && !(u >= 0x302A && u <= 0x302F)) || (u >= 0x3041 && u <= 0x3096) || (u >= 0x309B && u <= 0x30FF) || (u >= 0x3105 && u <= 0x312F) || (u >= 0x3190 && u <= 0x4DBF)
      || (u >= 0x4E00 && u <= 0x9FFF) || (u >= 0xAC00 && u <= 0xD7A3) || (u >= 0xF900 && u <= 0xFAFF) || (u >= 0xFE30 && u <= 0xFE4F) || (u >= 0xFF01 && u <= 0xFF60);
}
// Punctuation that Latin and Chinese or Japanese type both have, each in its own shape.
static bool either(uint16_t u) { return u == 0x2014 || u == 0x2015 || u == 0x2018 || u == 0x2019 || u == 0x201C || u == 0x201D || u == 0x2025 || u == 0x2026 || u == 0xB7; }

// Whether such punctuation stands with ideographs: what is at either end of all that stands together says so.
static bool with_squares(const uint16_t *units, int32_t n, int32_t at) {
  enum { FAR = 8 };
  int32_t before = at - 1, after = at + 1;
  while (before >= 0 && at - before < FAR && either(units[before])) before--;
  while (after < n && after - at < FAR && either(units[after])) after++;
  return (before >= 0 && square(units[before])) || (after < n && square(units[after]));
}

enum { IS_SPACE, IS_PICTURE, IS_TAB, IS_BREAK, IS_SQUARE, IS_ACROSS, IS_WORD };   // ACROSS: in vertical text a few digits, or a picture character, side by side in one square
typedef struct { int32_t from, to, font, style, word; uint8_t kind; } Token;    // word: below 0: which was asked for
typedef struct { const ReadWord *w; const float *carets; const ReadGlyphRun *runs; const ReadGlyph *glyphs; const int32_t *places; } Seen;
static Seen seen(const Store *s, const Asking *q, int32_t word) {
  if (word < 0) {
    const Ask *a = &q->asks.items[-1 - word];
    if (a->pool) {
      const ReadWord *w = &a->pool->words.items[a->place];
      return (Seen){w, a->pool->carets.items + w->carets, a->pool->runs.items + w->runs, a->pool->glyphs.items + w->glyphs, a->pool->places.items + w->glyphs};
    }
    word = a->word;
  }
  const ReadWord *w = row(&s->words, word);
  int32_t places = w->glyphs;                                   // both rows are taken from in step
  return (Seen){w, row(&s->carets, w->carets), row(&s->runs, w->runs), row(&s->glyphs, w->glyphs), row(&s->places, places)};
}

typedef struct { int32_t from, to, font, style; float letters, words; bool combine, upright; } Styled;   // a stretch in one style, counted from the span's start

static int32_t word_for(Store *s, Asking *q, const uint16_t *units, int32_t length, int32_t tag) {
  uint64_t text = type_text_hash(units, length);
  int32_t word;
  if (find(s, key_for(text, tag), tag, units, length, &word)) return word;
  bool breaks = false;
  for (int32_t i = 0; i < length; i++) breaks |= units[i] == '-' || units[i] == 0xAD || (units[i] >= 0x2010 && units[i] <= 0x2014);
  return -1 - ask(q, units, length, text, tag, breaks);
}

// One way only: each character in a square by itself, and the words between them as they are known already.
static const ReadShaped *one_way(Store *s, const uint16_t *units, int32_t n, int32_t from, const Styled *styled, int32_t styled_count, bool vertical, float tab, float spaces, const float *wide_pictures, AzaArena *arena) {
  Line l = {.arena = arena, .carets = AZA_PUTS(arena, float, n + 1), .from = from, .vertical = vertical};
  AZA_LIST(Token) tokens = {0};
  Asking q = {0};
  for (int32_t k = 0; k < styled_count; k++) {
    const Styled *y = &styled[k];
    const Cover *cover = type_cover_of(y->font, s->language);
    int32_t tag = TAG(y->font, y->letters != 0, false);
#define TOKEN(is, to_, font_, word_) do { AZA_PUSH(&tokens, ((Token){i, to_, font_, k, word_, is})); i = to_; } while (0)
    for (int32_t i = y->from; i < y->to;) {
      uint16_t u = units[i];
      if (u == ' ') {
        int32_t to = i + 1;
        while (to < y->to && units[to] == ' ') to++;
        TOKEN(IS_SPACE, to, y->font, 0);
        continue;
      }
      if (u == 0xFFFC) { TOKEN(IS_PICTURE, i + 1, y->font, 0); continue; }
      if (u == 0x09) { TOKEN(IS_TAB, i + 1, y->font, 0); continue; }
      if (u == 0x0A || u == 0x2028) { TOKEN(IS_BREAK, i + 1, y->font, 0); continue; }
      if (vertical && y->combine) { TOKEN(IS_ACROSS, y->to, y->font, 0); continue; }
      // A square, or the start of a word, which goes on until something else comes.
      int32_t start = i, at = i, word_font = y->font;
      while (at < y->to) {
        u = units[at];
        if (u == ' ' || u == 0xFFFC || u == 0x09 || u == 0x0A || u == 0x2028) break;
        if (u < 0xB7 && !(vertical && y->upright)) { at++; continue; }
        bool alone = at + 1 >= n || units[at + 1] < 0x300 || !type_goes_on(units[at + 1]);
        int32_t font = -1;
        bool east = s->language->east && either(u) && with_squares(units, n, at);
        if (east) {
          font = type_cover_east(cover);
          if (!type_glyph_page(type_font_at(font), u >> 8)->glyph[u & 255]) font = -1, east = false;
        }
        if (vertical) {
          UChar32 code;
          int32_t size = code_at(units, n, at, &code);
          if (size == 2 || (!alone && !type_goes_on(u) && !right_letter(u) && u >= 0x2190)) {
            // Past the first plane, or of several parts: a picture character or a rare ideograph.
            while (at + size < y->to && (units[at + size] == 0x200D || type_goes_on(units[at + size]) || units[at + size - 1] == 0x200D || (units[at + size] == 0xD83C && at + size + 1 < y->to && units[at + size + 1] >= 0xDFFB))) size += (units[at + size] & 0xFC00) == 0xD800 && at + size + 1 < y->to ? 2 : 1;
            if (at > start) break;
            TOKEN(IS_ACROSS, at + size, y->font, 0);
            start = -1;
            break;
          }
          if (!type_goes_on(u)) {
            if (font < 0) font = type_cover_font(cover, &u, 1, y->font);
            if (type_glyph_page(type_font_at(font), u >> 8)->glyph[u & 255] && (y->upright || type_upright_page(type_font_at(font), u >> 8)->stands[u & 255])) {
              if (at > start) break;
              TOKEN(IS_SQUARE, at + 1, font, 0);
              start = -1;
              break;
            }
          }
          if (east) {                                           // it turns, but it is still the other hand's
            if (at > start && word_font != font) break;
            word_font = font;
          } else if (word_font != y->font) break;
        } else if (alone && (east || square(u))) {
          if (font < 0) font = type_cover_font(cover, &u, 1, y->font);
          if (type_glyph_page(type_font_at(font), u >> 8)->glyph[u & 255]) {
            if (at > start) break;
            TOKEN(IS_SQUARE, at + 1, font, 0);
            start = -1;
            break;
          }
        }
        at++;
      }
      if (start < 0) continue;
      TOKEN(IS_WORD, at, word_font, word_for(s, &q, units + start, at - start, TAG(word_font, tag >> 1 & 1, false)));
    }
#undef TOKEN
  }
  Pools pools = shape_all(s, q.asks.items, (int32_t)q.asks.count, false);

  int32_t picture = 0;
  float after = 0;                                              // what the last word does to the space after it
  for (size_t k = 0; k < tokens.count; k++) {
    const Token *t = &tokens.items[k];
    const Styled *y = &styled[t->style];
    Font *f = type_font_at(t->font);
    float down = vertical ? (f->metrics.descent - f->metrics.ascent) / 2 : 0;
    if (t->kind != IS_WORD && t->kind != IS_SPACE) after = 0;
    if (t->kind == IS_SPACE) {
      ReadShapedRun *r = run_for(&l, t->font, y->style, vertical, false, t->from);
      l.pen += after;
      after = 0;
      for (int32_t i = t->from; i < t->to; i++) l.carets[i] = l.pen, l.pen += f->metrics.space + y->words + spaces + y->letters;
      if (k + 1 < tokens.count && tokens.items[k + 1].kind == IS_WORD && tokens.items[k + 1].font == t->font) l.pen += seen(s, &q, tokens.items[k + 1].word).w->before;
      r->to = l.pen;
      r->span.to = from + t->to;
      tall(&l, t->font, false);
    } else if (t->kind == IS_SQUARE) {
      uint16_t u = units[t->from];
      const GlyphPage *flat = type_glyph_page(f, u >> 8);
      const UprightPage *up = vertical ? type_upright_page(f, u >> 8) : NULL;
      ReadShapedRun *r = run_for(&l, t->font, y->style, false, false, t->from);
      float wide = up ? up->high[u & 255] : flat->wide[u & 255], moved = 0;
      int is = punctuation(u, s->language);
      if (is && fabsf(wide - f->size) < .01f) {
        const Token *near = is == SQUARE_OPENS ? (k > 0 ? t - 1 : NULL) : k + 1 < tokens.count ? t + 1 : NULL;
        int other = near && near->kind == IS_SQUARE ? punctuation(units[near->from], s->language) : SQUARE_PLAIN;
        if (is == SQUARE_OPENS && (other == SQUARE_OPENS || other == SQUARE_MIDDLE)) moved = -wide / 2, wide /= 2;
        else if (is == SQUARE_CLOSES && other != SQUARE_PLAIN) wide /= 2;
      }
      l.carets[t->from] = l.pen;
      if (up) glyph(&l, r, up->glyph[u & 255], up->x[u & 255], up->y[u & 255] - l.pen - moved, t->from);
      else glyph(&l, r, flat->glyph[u & 255], l.pen + moved, 0, t->from);
      l.pen += wide + y->letters;
      r->to = l.pen;
      r->span.to = from + t->to;
      tall(&l, t->font, true);
    } else if (t->kind == IS_ACROSS) {
      // Side by side in one square, made narrower if they are wider than that: such a font draws narrower, but Core Text tells the places of the wide one.
      Asking few = {0};
      int32_t word = word_for(s, &few, units + t->from, t->to - t->from, TAG(t->font, false, false));
      Pools made = shape_all(s, few.asks.items, (int32_t)few.asks.count, false);
      Seen now = seen(s, &few, word);
      float times = now.w->width > f->size ? read_most(1, floorf(f->size / now.w->width * 64)) / 64 : 1, x = -now.w->width * times / 2;
      for (int32_t i = t->from; i < t->to; i++) l.carets[i] = i > t->from ? l.pen + f->size : l.pen;
      for (int32_t g = 0; g < now.w->run_count; g++) {
        const ReadGlyphRun *own = &now.runs[g];
        Font *d = type_font_at(own->font);
        float base = own->font == t->font ? (float)CTFontGetCapHeight(d->ref) / 2 : (d->metrics.ascent - d->metrics.descent) / 2;
        ReadShapedRun *r = run_for(&l, times < 1 ? type_font_sized(own->font, d->size, times) : own->font, y->style, false, false, g ? t->to : t->from);
        r->to = l.pen + f->size + y->letters;
        if (g && r->count == 0) r->from = r->to;                // what draws the first stands for all of it
        for (int32_t i = own->start; i < own->start + own->count; i++) glyph(&l, r, now.glyphs[i].glyph, x + now.glyphs[i].x * times, now.glyphs[i].y - l.pen - f->size / 2 - base, t->from + now.places[i]);
        r->span.to = from + t->to;
      }
      if (!now.w->run_count) AZA_PUSH(&l.runs, ((ReadShapedRun){.font = t->font, .from = l.pen, .to = l.pen + f->size + y->letters, .style = y->style, .span = {from + t->from, from + t->to}}));
      l.pen += f->size + y->letters;
      tall(&l, t->font, true);
      pools_free(&made);
      asking_free(&few);
    } else if (t->kind == IS_WORD) {
      Seen now = seen(s, &q, t->word);
      const uint16_t *own = units + t->from;
      int32_t length = t->to - t->from;
      float *more = NULL, wide = now.w->width;
      if (y->letters != 0) {                                    // after each letter, but not between it and its accent
        more = AZA_PUTS(arena, float, length + 1);
        float sum = 0;
        for (int32_t i = 0; i < length; i++) {
          bool on = i > 0 && ((own[i] & 0xFC00) == 0xDC00 || type_goes_on(own[i]));
          more[i] = on ? sum - y->letters : sum;
          if (!on) sum += y->letters;
        }
        more[length] = sum;
        wide += sum;
      }
      for (int32_t i = 0; i < length; i++) l.carets[t->from + i] = l.pen + now.carets[i] + (more ? more[i] : 0);
      if (!now.w->run_count) {
        ReadShapedRun *r = run_for(&l, t->font, y->style, vertical, false, t->from);
        r->to = l.pen + wide;
        r->span.to = from + t->to;
      }
      for (int32_t g = 0; g < now.w->run_count; g++) {
        const ReadGlyphRun *piece = &now.runs[g];
        int32_t first = g ? now.places[piece->start] : 0, last = g + 1 < now.w->run_count ? now.places[now.runs[g + 1].start] : length;
        if (now.w->way) first = g ? length : 0, last = length;  // from the right, lying in vertical text: the first run stands for all of the word
        if (piece->font != t->font && vertical) down = (type_font_at(piece->font)->metrics.descent - type_font_at(piece->font)->metrics.ascent) / 2;
        float pen = l.pen;
        l.pen += first < length ? now.carets[first] + (more ? more[first] : 0) : wide;
        ReadShapedRun *r = run_for(&l, piece->font, y->style, vertical, false, t->from + first);
        l.pen = pen;
        for (int32_t i = piece->start; i < piece->start + piece->count; i++) glyph(&l, r, now.glyphs[i].glyph, l.pen + now.glyphs[i].x + (more ? more[now.places[i]] : 0), now.glyphs[i].y + down, t->from + now.places[i]);
        r->to = last < length ? l.pen + now.carets[last] + (more ? more[last] : 0) : l.pen + wide;
        r->span.to = from + t->from + last;
        tall(&l, piece->font, false);
      }
      l.pen += wide;
      after = t->font == y->font ? now.w->after : 0;
    } else {
      float wide = 0;
      if (t->kind == IS_PICTURE) wide = wide_pictures ? wide_pictures[picture++] : 0;
      else if (t->kind == IS_TAB) {
        float step = f->metrics.space * 8;
        wide = tab > l.pen ? tab - l.pen : step > 0 ? (floorf(l.pen / step + .001f) + 1) * step - l.pen : 0;
      }
      AZA_PUSH(&l.runs, ((ReadShapedRun){.font = t->font, .from = l.pen, .to = l.pen + wide, .style = y->style, .span = {from + t->from, from + t->to}}));
      l.alone = true;
      l.carets[t->from] = l.pen;
      l.pen += wide;
    }
  }
  free(tokens.items);
  pools_free(&pools);
  asking_free(&q);
  return line_done(&l, n, false);
}

// Both ways, or from the right: Core Text puts it in order.
static const ReadShaped *both_ways(Store *s, const uint16_t *units, int32_t n, int32_t from, const Styled *styled, int32_t styled_count, bool right, float tab, float spaces, const float *wide_pictures, AzaArena *arena) {
  Line l = {.arena = arena, .carets = AZA_PUTS(arena, float, n + 1), .from = from};
  AzaArena mine = {0};
  uint16_t *text = AZA_PUTS(&mine, uint16_t, n + 1);
  int32_t *fonts = AZA_PUTS(&mine, int32_t, n + 1), *style = AZA_PUTS(&mine, int32_t, n + 1), *ends = AZA_PUTS(&mine, int32_t, n + 1);
  bool *loose = AZA_PUTS(&mine, bool, n + 1), *has = AZA_PUTS(&mine, bool, n + 1);
  float *wide = AZA_PUTS(&mine, float, n + 1), *pictures = AZA_PUTS(&mine, float, n + 1), *left = AZA_PUTS(&mine, float, n + 1);
  bool any = false;
  int32_t picture = 0;
  for (int32_t i = 0; i < n; i++) {
    text[i] = units[i] == 0x09 || units[i] == 0x0A || units[i] == 0x2028 ? ' ' : units[i];
    if (units[i] == 0xFFFC) pictures[i] = wide_pictures ? wide_pictures[picture++] : 0;
  }
  for (int32_t k = 0; k < styled_count; k++) {
    const Styled *y = &styled[k];
    any |= y->letters != 0;
    for (int32_t i = y->from; i < y->to; i++) fonts[i] = y->font, style[i] = k, loose[i] = y->letters != 0;
    const Cover *cover = type_cover_of(y->font, s->language);
    // A picture's place is nobody's letter.
    for (int32_t i = y->from, to; i < y->to; i = to + 1) {
      for (to = i; to < y->to && units[to] != 0xFFFC;) to++;
      if (to > i) type_cover_fonts(cover, text + i, to - i, fonts + i);
      if (to > i) for (int32_t j = i; j < to; j++) if (text[j] == ' ') fonts[j] = y->font;
    }
  }
  DrawnList drawn = {0};
  draw(&(Text){.units = text, .fonts = fonts, .loose = loose, .length = n, .font = fonts[0], .any_loose = any, .right = right, .language = s->language}, &drawn);
  for (size_t g = 0; g < drawn.count; g++) has[drawn.items[g].unit] = true;
  for (int32_t i = n - 1, end = n; i >= 0; i--) {
    ends[i] = end;
    if (has[i]) end = i;
  }
  // How wide each is, with the room its style gives it: on its first glyph as it is seen.
  for (size_t g = 0; g < drawn.count; g++) {
    Drawn *d = &drawn.items[g];
    int32_t i = d->unit;
    const Styled *y = &styled[style[i]];
    if (g && drawn.items[g - 1].unit == i) { wide[i] += d->wide; continue; }
    if (units[i] == 0xFFFC) d->wide = pictures[i];
    else if (units[i] == 0x0A || units[i] == 0x2028) d->wide = 0;
    else if (units[i] == 0x09) d->wide = 0;                     // told below, once all before it is
    else if (units[i] == ' ') d->wide += y->words + spaces + y->letters;
    wide[i] += d->wide;
  }
  for (int32_t i = 0, tabs = 0; i < n; i++) {
    if (units[i] != 0x09) continue;
    float before = 0, step = type_font_at(styled[style[i]].font)->metrics.space * 8;
    if (++tabs > 64) continue;                                  // no line has so many, and each looks at all before it
    for (int32_t j = 0; j < i; j++) before += wide[j];
    wide[i] = tab > before ? tab - before : step > 0 ? (floorf(before / step + .001f) + 1) * step - before : 0;
  }
  int32_t was = -1;
  float to_letter = 0;
  for (size_t g = 0; g < drawn.count; g++) {
    Drawn *d = &drawn.items[g];
    int32_t i = d->unit;
    const Styled *y = &styled[style[i]];
    bool first = !g || drawn.items[g - 1].unit != i, empty = units[i] == 0xFFFC || units[i] == 0x09 || units[i] == 0x0A || units[i] == 0x2028;
    ReadShapedRun *r = l.runs.count ? &l.runs.items[l.runs.count - 1] : NULL;
    if (!r || r->font != d->font || r->style != y->style || r->right_to_left != d->right || was != d->run || empty || (g && units[drawn.items[g - 1].unit] == 0xFFFC)) {
      AZA_PUSH(&l.runs, ((ReadShapedRun){.font = d->font, .from = l.pen, .to = l.pen, .right_to_left = d->right, .style = y->style, .span = {from + i, from + ends[i]}}));
      r = &l.runs.items[l.runs.count - 1];
      if (!empty) tall(&l, d->font, false);
    }
    was = d->run;
    if (from + i < r->span.from) r->span.from = from + i;
    if (from + ends[i] > r->span.to) r->span.to = from + ends[i];
    // Letters that are joined by hand stay joined.
    to_letter = !empty && units[i] != ' ' && y->letters != 0 && !right_letter(units[i]) ? y->letters : 0;
    if (first) left[i] = l.pen;
    if (!empty && units[i] != ' ') glyph(&l, r, d->glyph, l.pen + d->x, d->y, i);
    l.pen += units[i] == 0x09 ? (first ? wide[i] : 0) : d->wide;
    if (to_letter != 0 && (g + 1 == drawn.count || drawn.items[g + 1].unit != i)) l.pen += to_letter, wide[i] += to_letter;
    r->to = l.pen;
  }
  // Where each begins as it is read.
  float *starts = AZA_PUTS(&mine, float, n + 1);
  share(units, n, wide, has, starts);
  bool *back = AZA_PUTS(&mine, bool, n + 1);
  for (size_t g = 0; g < drawn.count; g++) back[drawn.items[g].unit] = drawn.items[g].right;
  for (int32_t i = 0, lead = 0; i < n; i++) {
    if (has[i]) lead = i;
    float in = starts[i] - starts[lead];
    l.carets[i] = !has[lead] ? (right ? l.pen : 0) : back[lead] ? left[lead] + wide[lead] - in : left[lead] + in;
  }
  free(drawn.items);
  aza_arena_free(&mine);
  return line_done(&l, n, right);
}

const ReadShaped *read_shape(ReadType *t, const ReadChapter *c, ReadSpan span, bool right_to_left, bool vertical, float tab, float spaces, const float *pictures, AzaArena *arena) {
  int32_t n = read_span_length(span), k = n > 0 ? read_chapter_styled(c, span.from) : 0;
  if (n <= 0) return line_done(&(Line){.arena = arena, .carets = AZA_PUTS(arena, float, 1)}, 0, false);
  const uint16_t *units = c->units + span.from;
  AZA_LIST(Styled) styled = {0};
  for (int32_t at = span.from; at < span.to; k++) {
    int32_t to = k + 1 < c->styled_count && c->styled[k + 1].at < span.to ? c->styled[k + 1].at : span.to;
    if (to <= at) continue;
    const ReadTextStyle *y = &c->styles[c->styled[k].style];
    AZA_PUSH(&styled, ((Styled){at - span.from, to - span.from, read_font(t, c, c->styled[k].style), c->styled[k].style, y->letters, y->words, y->combine, y->upright}));
    at = to;
  }
  bool both = right_to_left;
  for (int32_t i = 0; i < n && !both; i++) both = right_letter(units[i]) || units[i] == 0x200F || (units[i] >= 0x202A && units[i] <= 0x202E) || (units[i] >= 0x2066 && units[i] <= 0x2069);
  const ReadShaped *out = both && !vertical ? both_ways(t->store, units, n, span.from, styled.items, (int32_t)styled.count, right_to_left, tab, spaces, pictures, arena)
                                            : one_way(t->store, units, n, span.from, styled.items, (int32_t)styled.count, vertical, tab, spaces, pictures, arena);
  free(styled.items);
  return out;
}

const ReadShaped *read_shape_text(ReadType *t, const uint16_t *units, int32_t length, int32_t font, bool vertical, AzaArena *arena) {
  if (length <= 0) return line_done(&(Line){.arena = arena, .carets = AZA_PUTS(arena, float, 1)}, 0, false);
  // A face without a hyphen of its own has a minus for it, as read_metrics counts on.
  static const uint16_t MINUS[] = u"-";
  if (length == 1 && units[0] == 0x2010 && !type_glyph_page(type_font_at(font), 0x20)->glyph[0x10] && type_glyph_page(type_font_at(font), 0)->glyph['-']) units = MINUS;
  Styled all = {.to = length, .font = font, .style = -1};
  bool both = false;
  for (int32_t i = 0; i < length; i++) both |= right_letter(units[i]);
  return both && !vertical ? both_ways(t->store, units, length, 0, &all, 1, true, 0, 0, NULL, arena) : one_way(t->store, units, length, 0, &all, 1, vertical, 0, 0, NULL, arena);
}
