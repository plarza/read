// What the files that know about type share: type_font.c (which font, and what stands in for it), type_shape.c (its rules), type.c (words and stretches as glyphs), type_break.c (where
// lines and words may break). Fonts, and what is known of them, are the same for all books of the app; words belong to a book, and stay for all its looks.
#pragma once
#include "type.h"

#include <stdatomic.h>
#include <unicode/uchar.h>

#include <CoreText/CoreText.h>
#include <os/lock.h>

// ---- rows that never move: each block is twice as long as the one before, and what is taken together lies together. One writer at a time, any reader.
typedef struct { _Atomic(char *) at[24]; int32_t count, size, shift; } Rows;
static inline void *row(const Rows *r, int32_t i) {
  uint32_t b = (uint32_t)i + (1u << r->shift);
  int k = 31 - __builtin_clz(b);
  return atomic_load_explicit(&r->at[k - r->shift], memory_order_acquire) + (size_t)(b - (1u << k)) * (size_t)r->size;
}
int32_t type_rows_take(Rows *r, int32_t n);
void type_rows_free(Rows *r);

// ---- a table asked without a lock: a key leads to a number. One writer at a time. What it grew out of stays until the end, for whoever is still in it.
typedef struct { _Atomic uint64_t key; _Atomic int32_t is; } Slot;
typedef struct Slots { struct Slots *before; uint32_t mask; Slot at[]; } Slots;
typedef struct { _Atomic(Slots *) now; uint32_t count; } Table;
// The next with that key, from `*place` on (0 at first); -1: there is none.
static inline int32_t table_next(const Table *t, uint64_t key, uint32_t *place) {
  const Slots *s = atomic_load_explicit(&t->now, memory_order_acquire);
  if (!s) return -1;
  for (uint32_t i = *place;; i++) {
    const Slot *at = &s->at[((uint32_t)(key >> 32) + i) & s->mask];
    uint64_t is = atomic_load_explicit(&at->key, memory_order_acquire);
    if (is == key) return *place = i + 1, atomic_load_explicit(&at->is, memory_order_relaxed);
    if (!is) return -1;
  }
}
void type_table_put(Table *t, uint64_t key, int32_t is);           // the key isn't 0
void type_table_free(Table *t);

static inline uint64_t mixed(uint64_t h, uint64_t v) { h = (h ^ v) * 0xFF51AFD7ED558CCD; return h ^ h >> 32; }
uint64_t type_text_hash(const uint16_t *units, int32_t length);

// ---- languages
typedef struct Language {
  struct Language *next;
  char code[16];
  CFStringRef name;                                             // NULL: none is said
  CFLocaleRef locale;                                           // NULL: the system doesn't break its words either
  const struct Patterns *patterns;                              // where its words can be broken, or NULL: the system is asked
  bool east, old_stops;                                         // Chinese or Japanese; its full stops stand in the middle of their square
  UChar32 sample;                                               // a letter of its script, for what is no script's own; 0: it is Latin
} Language;
const Language *type_language_of(const char *code);

// ---- fonts, by number
enum { FONT_MOST = 1 << 14, STAND_AS_BEFORE = 0xFFFF };
enum { BASE_SERIF, BASE_SYSTEM, BASE_ROUNDED, BASE_MONO, BASE_FOUND, BASE_OWN };   // FOUND: what stands in for another; from OWN on: families by name, and those of books
typedef struct { int32_t base; float size, narrow; bool bold, italic, small_caps, capitals; } Spec;   // narrow: so many times as wide as it is, 1 mostly; capitals: small letters are drawn as capitals

typedef struct { uint16_t glyph[256]; float wide[256]; } GlyphPage;                // glyph 0: it has none
typedef struct { uint16_t glyph[256]; bool stands[256]; float high[256], x[256], y[256]; } UprightPage;   // in vertical text: from the middle of the line and the pen to where it is drawn
typedef struct Shaper Shaper;                                   // the font's own rules, as type_shape.c follows them
enum { SCRIPT_LATIN, SCRIPT_GREEK, SCRIPT_CYRILLIC, SCRIPT_HEBREW, SCRIPT_ARABIC, SCRIPTS };
typedef struct Cover {                                          // what draws each character where a font is asked for, in one language
  struct Cover *next;
  const Language *language;
  int32_t font;
  _Atomic(_Atomic uint16_t *) pages[256];                       // 0: not asked yet; else a font's number and 1, or STAND_AS_BEFORE
  _Atomic int32_t scripts[256];                                 // what stands in for a script's letters, and 1
  _Atomic(Shaper *) shapers[SCRIPTS];
  Table others;                                                 // characters past the first plane, and those of several parts
} Cover;
typedef struct { float wide[256]; } AdvancePage;
typedef struct {
  CTFontRef ref;
  Spec spec;
  float size;
  int32_t small;                                                // the font whose capitals stand for the small ones it was asked for and hasn't, and 1; or 0
  ReadMetrics metrics;
  _Atomic(Cover *) covers;
  _Atomic(GlyphPage *) pages[256];
  _Atomic(UprightPage *) upright[256];
  _Atomic(AdvancePage *) advances[256];                         // by glyph
  bool book;                                                    // from a book's own file
  int32_t first;                                                // the same one at the size it was first asked for: what stands in for a letter there does here too
} Font;
Font *type_font_at(int32_t number);
int32_t type_font_of(Spec spec);
int32_t type_font_number(CTFontRef ref);                             // of one that Core Text chose
int32_t type_font_sized(int32_t font, float size, float narrow);
const Cover *type_cover_of(int32_t font, const Language *language);
// What draws each unit of a text. False: it is the font that was asked for, throughout, and `out` isn't filled.
bool type_cover_fonts(const Cover *c, const uint16_t *units, int32_t n, int32_t *out);
int32_t type_cover_font(const Cover *c, const uint16_t *units, int32_t n, int32_t before);   // of one character, all its parts
int32_t type_cover_east(const Cover *c);                             // what draws ideographs
const GlyphPage *type_glyph_page(Font *f, int32_t page);
const UprightPage *type_upright_page(Font *f, int32_t page);

// A word shaped by the font's rules here, without Core Text, as it would. `spaces`: it stands between spaces of the same font, which its letters may look at; what they do to
// those is told apart. Glyphs come as they are read.
// False: this font, script or word is Core Text's to do.
typedef struct { uint16_t glyph; int32_t unit; float wide, x, y; } Shaped;
enum { SHAPED_MOST = 96 };
bool type_shape(const Cover *c, const uint16_t *units, int32_t n, bool right, bool spaces, Shaped *out, int32_t *count, float *before, float *after);
void type_shaper_free(Shaper *s);

// A book's own fonts, and which family of a list there is.
typedef struct Faces Faces;
Faces *type_faces_new(const ReadEpub *book, const ReadSheet *sheet);
void type_faces_free(Faces *f);
int32_t type_face_base(ReadFace face);                              // of the reader's typefaces, but for ORIGINAL
int32_t type_faces_base(Faces *f, const AzaStr *families, int32_t count, bool *bold, bool *italic);   // a base; what the face found is already, isn't asked for again

// ---- characters
bool type_goes_on(UChar32 c);                                        // it belongs to the character before it: marks, joiners, variations
static inline int32_t code_at(const uint16_t *u, int32_t n, int32_t i, UChar32 *c) {   // how many units it takes
  if ((u[i] & 0xFC00) == 0xD800 && i + 1 < n && (u[i + 1] & 0xFC00) == 0xDC00) return *c = ((UChar32)(u[i] - 0xD800) << 10) + (u[i + 1] - 0xDC00) + 0x10000, 2;
  return *c = u[i], 1;
}
static inline uint16_t type_capital(uint16_t u) { return u < 0x80 ? (u >= 'a' && u <= 'z' ? u - 32 : u) : (u & 0xF800) == 0xD800 ? u : (uint16_t)u_toupper(u); }   // no small letter's capital is in another plane
static inline bool right_letter(uint16_t u) { return u >= 0x590 && (u <= 0x8FF || (u >= 0xFB1D && u <= 0xFDFF) || (u >= 0xFE70 && u <= 0xFEFE) || (u >= 0xD802 && u <= 0xD803) || (u >= 0xD83A && u <= 0xD83B)); }
int32_t type_breaks_in(const uint16_t *units, int32_t length, const Language *language, int32_t *at, int32_t most);
int32_t type_hyphens_in(const uint16_t *units, int32_t length, const Language *language, uint64_t text, bool ask, uint8_t *at, int32_t most);   // -1: it takes asking, and `ask` is false
const struct Patterns *type_patterns_of(const char *code);
