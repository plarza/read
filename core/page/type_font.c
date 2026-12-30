// Which font a style is set in, and what draws the characters it lacks. Both are asked of Core Text once and remembered for all books: a font made again is another
// one to whoever keeps its glyphs, and finding what stands in for a missing letter takes longer than shaping a page.
#include "type_inside.h"

#include <math.h>
#include <stdlib.h>

static os_unfair_lock lock = OS_UNFAIR_LOCK_INIT;               // over everything that is made here
static _Atomic(Font *) fonts[FONT_MOST];
static int32_t font_count, free_fonts[FONT_MOST], free_count;
typedef struct { CTFontDescriptorRef descriptor; uint64_t key; size_t length; int32_t holds; bool own, bold, italic; char *family; } Base;   // own: a book's, held by those who have it open
static AZA_LIST(Base) bases;
static Language *_Atomic languages;

Font *type_font_at(int32_t number) { return atomic_load_explicit(&fonts[number], memory_order_acquire); }

static CFDictionaryRef one(const void *key, const void *value) {
  return CFDictionaryCreate(NULL, &key, &value, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
}
static CFStringRef text(const char *s) { return CFStringCreateWithCString(NULL, s, kCFStringEncodingUTF8); }

// ---- languages

const Language *type_language_of(const char *code) {
  for (Language *l = atomic_load_explicit(&languages, memory_order_acquire); l; l = l->next) if (!strncmp(l->code, code, sizeof l->code)) return l;
  os_unfair_lock_lock(&lock);
  Language *l = atomic_load_explicit(&languages, memory_order_relaxed);
  while (l && strncmp(l->code, code, sizeof l->code)) l = l->next;
  if (!l) {
    l = AZA_NEW(Language);
    strlcpy(l->code, code, sizeof l->code);
    l->patterns = type_patterns_of(l->code);
    if (l->code[0] && (l->name = text(l->code))) {
      l->locale = l->patterns ? NULL : CFLocaleCreate(NULL, l->name);
      if (l->locale && !CFStringIsHyphenationAvailableForLocale(l->locale)) CFRelease(l->locale), l->locale = NULL;
    }
    static const struct { char code[3]; UChar32 sample; } SCRIPTS[] = {
      {"ja", 0x4E00}, {"zh", 0x4E00}, {"ko", 0xAC00}, {"ar", 0x627}, {"fa", 0x627}, {"ur", 0x627}, {"ps", 0x627}, {"ug", 0x627}, {"he", 0x5D0}, {"yi", 0x5D0}, {"th", 0xE01}, {"lo", 0xE81}, {"km", 0x1780},
      {"my", 0x1000}, {"hi", 0x915}, {"mr", 0x915}, {"ne", 0x915}, {"sa", 0x915}, {"bn", 0x995}, {"as", 0x995}, {"pa", 0xA15}, {"gu", 0xA95}, {"ta", 0xB95}, {"te", 0xC15}, {"kn", 0xC95}, {"ml", 0xD15}, {"si", 0xD9A}, {"ka", 0x10D0}, {"hy", 0x561}, {"am", 0x12A0},
    };
    bool two = l->code[0] && l->code[1] && (l->code[2] == 0 || l->code[2] == '-' || l->code[2] == '_');
    for (size_t i = 0; two && i < sizeof SCRIPTS / sizeof *SCRIPTS; i++) if (!strncasecmp(l->code, SCRIPTS[i].code, 2)) l->sample = SCRIPTS[i].sample;
    l->east = l->sample == 0x4E00;
    l->old_stops = l->east && (strcasestr(l->code, "hant") || strcasestr(l->code, "-tw") || strcasestr(l->code, "-hk") || strcasestr(l->code, "-mo"));
    l->next = atomic_load_explicit(&languages, memory_order_relaxed);
    atomic_store_explicit(&languages, l, memory_order_release);
  }
  os_unfair_lock_unlock(&lock);
  return l;
}

// ---- making one

// The system's designs last only if weight and slant are asked for along with them; any other font has a function for that.
static CTFontDescriptorRef described(const Spec *s) {
  uint32_t traits = s->italic ? kCTFontTraitItalic : 0;
  if (s->base >= BASE_OWN) {
    CTFontDescriptorRef plain = bases.items[s->base].descriptor, with = NULL;
    if (s->bold) traits |= kCTFontTraitBold;
    if (traits) with = CTFontDescriptorCreateCopyWithSymbolicTraits(plain, traits, traits);
    if (!with && s->bold && s->italic) with = CTFontDescriptorCreateCopyWithSymbolicTraits(plain, kCTFontTraitBold, kCTFontTraitBold);   // it is slanted below
    return with ? with : CFRetain(plain);
  }
  CTFontRef plain = CTFontCreateUIFontForLanguage(kCTFontUIFontSystem, (CGFloat)s->size, NULL);
  CTFontDescriptorRef system = CTFontCopyFontDescriptor(plain);
  CFRelease(plain);
  if (s->base == BASE_SYSTEM) {
    CTFontDescriptorRef with = traits || s->bold ? CTFontDescriptorCreateCopyWithSymbolicTraits(system, traits | (s->bold ? kCTFontTraitBold : 0), traits | (s->bold ? kCTFontTraitBold : 0)) : NULL;
    if (with) CFRelease(system), system = with;
    return system;
  }
  // These are the names NSFontDescriptor and UIFontDescriptor give their designs.
  static const CFStringRef DESIGNS[] = {[BASE_SERIF] = CFSTR("NSCTFontUIFontDesignSerif"), [BASE_ROUNDED] = CFSTR("NSCTFontUIFontDesignRounded"), [BASE_MONO] = CFSTR("NSCTFontUIFontDesignMonospaced")};
  double weight = .3;                                           // what the system takes for bold beside its own regular
  CFNumberRef heavy = CFNumberCreate(NULL, kCFNumberDoubleType, &weight), how = CFNumberCreate(NULL, kCFNumberSInt32Type, &traits);
  const void *keys[3] = {CFSTR("NSCTFontUIFontDesignTrait")}, *values[3] = {DESIGNS[s->base]};
  CFIndex n = 1;
  if (s->bold) keys[n] = kCTFontWeightTrait, values[n++] = heavy;
  if (s->italic) keys[n] = kCTFontSymbolicTrait, values[n++] = how;
  CFDictionaryRef all = CFDictionaryCreate(NULL, keys, values, n, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks), one_ = one(kCTFontTraitsAttribute, all);
  CTFontDescriptorRef out = CTFontDescriptorCreateCopyWithAttributes(system, one_);
  CFRelease(heavy), CFRelease(how), CFRelease(all), CFRelease(one_);
  if (!out) return system;
  CFRelease(system);
  return out;
}

static CTFontRef make(const Spec *s) {
  CTFontDescriptorRef d = described(s);
  if (s->small_caps) {
    int32_t type = kLowerCaseType, selector = kLowerCaseSmallCapsSelector;
    CFNumberRef numbers[] = {CFNumberCreate(NULL, kCFNumberSInt32Type, &type), CFNumberCreate(NULL, kCFNumberSInt32Type, &selector)};
    const void *keys[] = {kCTFontFeatureTypeIdentifierKey, kCTFontFeatureSelectorIdentifierKey};
    CFDictionaryRef setting = CFDictionaryCreate(NULL, keys, (const void **)numbers, 2, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFArrayRef settings = CFArrayCreate(NULL, (const void **)&setting, 1, &kCFTypeArrayCallBacks);
    CFDictionaryRef all = one(kCTFontFeatureSettingsAttribute, settings);
    CTFontDescriptorRef with = CTFontDescriptorCreateCopyWithAttributes(d, all);
    if (with) CFRelease(d), d = with;
    CFRelease(numbers[0]), CFRelease(numbers[1]), CFRelease(setting), CFRelease(settings), CFRelease(all);
  }
  CGAffineTransform shape = CGAffineTransformMakeScale((CGFloat)s->narrow, 1);
  CTFontRef font = CTFontCreateWithFontDescriptor(d, (CGFloat)s->size, s->narrow == 1 ? NULL : &shape);
  if (s->italic && s->base >= BASE_OWN && !(CTFontGetSymbolicTraits(font) & kCTFontTraitItalic)) {
    CFRelease(font);
    shape.c = .2126;                                            // a face without an italic leans by twelve degrees
    font = CTFontCreateWithFontDescriptor(d, (CGFloat)s->size, &shape);
  }
  CFRelease(d);
  return font;
}

#define SMALL .8f                                               // a small capital, of a capital

static float advance(CTFontRef font, uint16_t unit) {
  CGGlyph glyph = 0;
  if (!CTFontGetGlyphsForCharacters(font, &unit, &glyph, 1) || !glyph) return -1;
  return (float)CTFontGetAdvancesForGlyphs(font, kCTFontOrientationHorizontal, &glyph, NULL, 1);
}
static int32_t add(CTFontRef ref, Spec spec) {                  // takes the font over; -1: there are too many
  if (!free_count && font_count == FONT_MOST) return CFRelease(ref), -1;
  int32_t number = free_count ? free_fonts[--free_count] : font_count++;
  Font *f = AZA_NEW(Font);
  f->ref = ref;
  f->spec = spec;
  f->size = (float)CTFontGetSize(ref);
  f->book = spec.base >= BASE_OWN && bases.items[spec.base].own;
  float dash = advance(ref, 0x2010), gap = advance(ref, ' ');
  if (dash < 0) dash = read_most(0, advance(ref, '-'));
  f->metrics = (ReadMetrics){.space = gap < 0 ? f->size * .25f : gap, .ascent = (float)CTFontGetAscent(ref), .descent = (float)CTFontGetDescent(ref), .leading = (float)CTFontGetLeading(ref),
                             .hyphen = dash, .hang = dash * read_hang(0x2010)};
  if (spec.capitals) f->metrics.ascent /= SMALL, f->metrics.descent /= SMALL;   // a line of them is as tall as any other
  atomic_store_explicit(&fonts[number], f, memory_order_release);
  return number;
}

static Table by_spec, by_ref, by_kind;                          // all with the lock held; by_kind: whatever the size
static uint64_t key_of(const Spec *s) {
  uint32_t size, narrow;
  memcpy(&size, &s->size, 4);
  memcpy(&narrow, &s->narrow, 4);
  uint64_t key = mixed(mixed(0x9E3779B97F4A7C15, (uint64_t)size << 32 | narrow), (uint64_t)s->base << 4 | (uint64_t)s->capitals << 3 | (uint64_t)s->bold << 2 | (uint64_t)s->italic << 1 | s->small_caps);
  return key ? key : 1;
}
static bool same(const Spec *a, const Spec *b) {
  return a->base == b->base && a->size == b->size && a->narrow == b->narrow && a->bold == b->bold && a->italic == b->italic && a->small_caps == b->small_caps && a->capitals == b->capitals;
}
static int32_t held(const Spec *s, uint64_t key) {
  uint32_t place = 0;
  for (int32_t n; (n = table_next(&by_spec, key, &place)) >= 0;) {
    Font *f = type_font_at(n);
    if (f && same(&f->spec, s)) return n;
  }
  return -1;
}
static bool has_small(CTFontRef font) {                         // small capitals of its own: an "a" that isn't drawn as its "a"
  UniChar a = 'a';
  CGGlyph plain = 0, drawn = 0;
  if (!CTFontGetGlyphsForCharacters(font, &a, &plain, 1)) return true;
  CFDictionaryRef all = one(kCTFontAttributeName, font);
  CFAttributedStringRef set = CFAttributedStringCreate(NULL, CFSTR("a"), all);
  CTLineRef line = CTLineCreateWithAttributedString(set);
  CFArrayRef runs = CTLineGetGlyphRuns(line);
  if (CFArrayGetCount(runs)) CTRunGetGlyphs(CFArrayGetValueAtIndex(runs, 0), CFRangeMake(0, 1), &drawn);
  CFRelease(line), CFRelease(set), CFRelease(all);
  return drawn != plain;
}
static int32_t made(Spec spec) {                                // with the lock held; -1: there are too many
  uint64_t key = key_of(&spec);
  int32_t n = held(&spec, key);
  if (n >= 0) return n;
  if ((n = add(make(&spec), spec)) < 0) return n;
  type_table_put(&by_spec, key, n);
  Font *f = type_font_at(n);
  Spec any = spec;
  any.size = 0;
  uint32_t place = 0;
  uint64_t kind = key_of(&any);
  f->first = f->book ? n : table_next(&by_kind, kind, &place);  // two kinds with one key: 1 in 2 to the 64th
  if (f->first < 0) type_table_put(&by_kind, kind, f->first = n);
  if (!spec.small_caps || has_small(f->ref)) return n;
  spec.small_caps = false;
  spec.capitals = true;
  spec.size *= SMALL;
  f->small = made(spec) + 1;
  return n;
}
int32_t type_font_of(Spec spec) {
  spec.size = read_least(512, read_most(1, spec.size == spec.size ? spec.size : 1));
  os_unfair_lock_lock(&lock);
  int32_t n = made(spec);
  os_unfair_lock_unlock(&lock);
  return n < 0 ? 0 : n;
}
static int32_t number_locked(CTFontRef ref) {
  uint64_t key = mixed(1, CFHash(ref)) | 1;
  uint32_t place = 0;
  for (int32_t n; (n = table_next(&by_ref, key, &place)) >= 0;) {
    Font *f = type_font_at(n);
    if (f && f->spec.base == BASE_FOUND && CFEqual(f->ref, ref)) return n;
  }
  int32_t n = add((CTFontRef)CFRetain(ref), (Spec){.base = BASE_FOUND, .size = (float)CTFontGetSize(ref), .narrow = 1});
  if (n >= 0) type_table_put(&by_ref, key, n);
  return n < 0 ? 0 : n;
}
int32_t type_font_number(CTFontRef ref) {
  os_unfair_lock_lock(&lock);
  int32_t n = number_locked(ref);
  os_unfair_lock_unlock(&lock);
  return n;
}
int32_t type_font_sized(int32_t font, float size, float narrow) {
  Font *f = type_font_at(font);
  if (f->size == size && f->spec.narrow == narrow) return font;
  Spec spec = f->spec;
  spec.size = size;
  spec.narrow = narrow;
  if (spec.base != BASE_FOUND) return type_font_of(spec);
  CGAffineTransform matrix = CGAffineTransformMakeScale((CGFloat)narrow, 1);
  CTFontRef made = CTFontCreateCopyWithAttributes(f->ref, (CGFloat)read_least(512, read_most(1, size)), narrow == 1 ? NULL : &matrix, NULL);
  int32_t n = type_font_number(made);
  CFRelease(made);
  return n;
}

// ---- its glyphs

const GlyphPage *type_glyph_page(Font *f, int32_t page) {
  GlyphPage *p = atomic_load_explicit(&f->pages[page], memory_order_acquire);
  if (p) return p;
  p = AZA_NEW(GlyphPage);
  UniChar units[256];
  CGSize wides[256];
  for (int32_t i = 0; i < 256; i++) units[i] = (UniChar)(page << 8 | i);
  if ((page & 0xF8) != 0xD8) CTFontGetGlyphsForCharacters(f->ref, units, p->glyph, 256);
  CTFontGetAdvancesForGlyphs(f->ref, kCTFontOrientationHorizontal, p->glyph, wides, 256);
  for (int32_t i = 0; i < 256; i++) p->wide[i] = p->glyph[i] ? (float)wides[i].width : 0;
  GlyphPage *none = NULL;
  if (atomic_compare_exchange_strong_explicit(&f->pages[page], &none, p, memory_order_acq_rel, memory_order_acquire)) return p;
  free(p);
  return none;
}

// Which characters stand in vertical text, and as which glyph: Unicode says it of most (UAX 50); those that turn unless the font has a form for them, the font.
const UprightPage *type_upright_page(Font *f, int32_t page) {
  UprightPage *p = atomic_load_explicit(&f->upright[page], memory_order_acquire);
  if (p) return p;
  const GlyphPage *flat = type_glyph_page(f, page);
  p = AZA_NEW(UprightPage);
  memcpy(p->glyph, flat->glyph, sizeof p->glyph);
  if (!(page >= 0x34 && page <= 0x9F) && !(page >= 0xAC && page <= 0xD7)) {   // ideographs and Hangul have no other forms
    UniChar units[256];
    int32_t n = 0;
    for (int32_t i = 0; i < 256; i++) if (flat->glyph[i] && !type_goes_on(page << 8 | i)) units[n++] = (UniChar)(page << 8 | i);
    if (n) {
      const void *keys[] = {kCTFontAttributeName, kCTVerticalFormsAttributeName, kCTLigatureAttributeName}, *values[] = {f->ref, kCFBooleanTrue, NULL};
      int32_t zero = 0;
      CFNumberRef none = CFNumberCreate(NULL, kCFNumberSInt32Type, &zero);
      values[2] = none;
      CFStringRef string = CFStringCreateWithCharacters(NULL, units, n);
      CFDictionaryRef all = CFDictionaryCreate(NULL, keys, values, 3, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
      CFAttributedStringRef set = CFAttributedStringCreate(NULL, string, all);
      CTLineRef line = CTLineCreateWithAttributedString(set);
      CFArrayRef runs = CTLineGetGlyphRuns(line);
      for (CFIndex r = 0; r < CFArrayGetCount(runs); r++) {
        CTRunRef run = CFArrayGetValueAtIndex(runs, r);
        CTFontRef own = CFDictionaryGetValue(CTRunGetAttributes(run), kCTFontAttributeName);
        CFStringRef name = own ? CTFontCopyPostScriptName(own) : NULL, mine = CTFontCopyPostScriptName(f->ref);   // it isn't the same font any more, only its forms are
        bool same = name && mine && CFEqual(name, mine);
        if (name) CFRelease(name);
        if (mine) CFRelease(mine);
        if (!same) continue;
        CFIndex count = CTRunGetGlyphCount(run), at[256];
        CGGlyph glyphs[256];
        for (CFIndex from = 0; from < count; from += 256) {
          CFIndex some = count - from < 256 ? count - from : 256;
          CTRunGetStringIndices(run, CFRangeMake(from, some), at);
          CTRunGetGlyphs(run, CFRangeMake(from, some), glyphs);
          for (CFIndex g = 0; g < some; g++) if (at[g] >= 0 && at[g] < n && glyphs[g]) p->glyph[units[at[g]] & 255] = glyphs[g];
        }
      }
      CFRelease(none), CFRelease(string), CFRelease(all), CFRelease(set), CFRelease(line);
    }
  }
  CGSize highs[256], moved[256];
  CTFontGetAdvancesForGlyphs(f->ref, kCTFontOrientationVertical, p->glyph, highs, 256);
  CTFontGetVerticalTranslationsForGlyphs(f->ref, p->glyph, moved, 256);
  for (int32_t i = 0; i < 256; i++) {
    if (!p->glyph[i]) continue;
    int way = u_getIntPropertyValue(page << 8 | i, UCHAR_VERTICAL_ORIENTATION);
    p->stands[i] = way == U_VO_UPRIGHT || way == U_VO_TRANSFORMED_UPRIGHT || (way == U_VO_TRANSFORMED_ROTATED && p->glyph[i] != flat->glyph[i]);
    p->high[i] = (float)highs[i].width;
    p->x[i] = (float)moved[i].width;
    p->y[i] = (float)moved[i].height;
  }
  UprightPage *none = NULL;
  if (atomic_compare_exchange_strong_explicit(&f->upright[page], &none, p, memory_order_acq_rel, memory_order_acquire)) return p;
  free(p);
  return none;
}

// ---- what stands in

bool type_goes_on(UChar32 c) {
  if (c < 0x300) return c == 0xAD;
  return u_hasBinaryProperty(c, UCHAR_GRAPHEME_EXTEND) || u_hasBinaryProperty(c, UCHAR_DEFAULT_IGNORABLE_CODE_POINT) || u_charType(c) == U_COMBINING_SPACING_MARK;
}

const Cover *type_cover_of(int32_t font, const Language *language) {
  Font *f = type_font_at(font);
  for (const Cover *c = atomic_load_explicit(&f->covers, memory_order_acquire); c; c = c->next) if (c->language == language) return c;
  os_unfair_lock_lock(&lock);
  Cover *c = atomic_load_explicit(&f->covers, memory_order_relaxed);
  while (c && c->language != language) c = c->next;
  if (!c) {
    c = AZA_NEW(Cover);
    c->language = language;
    c->font = font;
    c->next = atomic_load_explicit(&f->covers, memory_order_relaxed);
    atomic_store_explicit(&f->covers, c, memory_order_release);
  }
  os_unfair_lock_unlock(&lock);
  return c;
}

// What Core Text finds isn't the best there is: for Korean a face of one weight only, even for bold, and for Mongolian a Chinese one, whose letters don't join.
static CTFontRef better(CTFontRef own, CTFontRef found, uint16_t unit) {
  CFStringRef name = NULL;
  if (unit >= 0x1800 && unit <= 0x18AF) name = CFSTR("NotoSansMongolian");
  if (unit >= 0xAC00 && unit <= 0xD7A3 && CTFontGetSymbolicTraits(own) & kCTFontTraitBold && !(CTFontGetSymbolicTraits(found) & kCTFontTraitBold)) name = CFSTR("AppleSDGothicNeo-Bold");
  CTFontRef other = name ? CTFontCreateWithName(name, CTFontGetSize(own), NULL) : NULL;
  CGGlyph glyph = 0;
  if (other && CTFontGetGlyphsForCharacters(other, &unit, &glyph, 1)) {
    CFRelease(found);
    return other;
  }
  if (other) CFRelease(other);
  return found;
}

static int32_t asked(const Cover *c, const uint16_t *units, int32_t n) {   // Core Text's choice
  const Font *f = type_font_at(c->font);
  if (f->spec.base != BASE_FOUND && f->first != c->font) {
    int32_t there = type_cover_font(type_cover_of(f->first, c->language), units, n, f->first);
    return there == f->first ? c->font : type_font_sized(there, f->size, 1);
  }
  CTFontRef own = type_font_at(c->font)->ref;
  CFStringRef string = CFStringCreateWithCharacters(NULL, units, n);
  CTFontRef found = CTFontCreateForStringWithLanguage(own, string, CFRangeMake(0, n), c->language->name);
  CFRelease(string);
  if (!found) return c->font;
  found = better(own, found, units[0]);
  int32_t number = found == own || CFEqual(found, own) ? c->font : type_font_number(found);
  CFRelease(found);
  return number;
}
static bool draws(int32_t font, UChar32 u) { return u < 0x10000 && type_glyph_page(type_font_at(font), u >> 8)->glyph[u & 255]; }

// A script's letters all come from one font: the one that draws the first of them, so that it doesn't matter which was met first.
static int32_t script_font(Cover *c, int32_t script, UChar32 sample) {
  int32_t is = atomic_load_explicit(&c->scripts[script & 255], memory_order_relaxed);
  if (is) return is - 1;
  uint16_t unit = (uint16_t)sample;
  int32_t n = asked(c, &unit, 1);
  atomic_store_explicit(&c->scripts[script & 255], n + 1, memory_order_relaxed);
  return n;
}
static UChar32 sample_of(int32_t script, UChar32 u) {
  static const UChar32 SAMPLES[] = {0x3B1, 0x430, 0x561, 0x5D0, 0x627, 0x712, 0x915, 0x995, 0xA15, 0xA95, 0xB15, 0xB95, 0xC15, 0xC95, 0xD15, 0xD9A, 0xE01, 0xE81, 0xF40, 0x1000, 0x10D0, 0x12A0, 0x13A0, 0x1780, 0x1820, 0x3042, 0x30A2, 0x3105, 0x4E00, 0xA000, 0xAC00};
  for (size_t i = 0; i < sizeof SAMPLES / sizeof *SAMPLES; i++) if (u_getIntPropertyValue(SAMPLES[i], UCHAR_SCRIPT) == script) return SAMPLES[i];
  return u;
}
static int32_t stand_in(Cover *c, UChar32 u) {
  int32_t script = u_getIntPropertyValue(u, UCHAR_SCRIPT);
  UChar32 sample = script > 1 ? sample_of(script, u) : c->language->sample;   // 0 and 1 are no script's own
  // Kana and ideographs side by side are of one hand.
  if (c->language->east && (sample == 0x3042 || sample == 0x30A2 || sample == 0x3105)) sample = 0x4E00;
  if (sample && sample != u) {
    int32_t n = script_font(c, u_getIntPropertyValue(sample, UCHAR_SCRIPT), sample);
    if (draws(n, u)) return n;
  }
  uint16_t unit = (uint16_t)u;
  return asked(c, &unit, 1);
}

int32_t type_cover_east(const Cover *c) { return script_font((Cover *)c, u_getIntPropertyValue(0x4E00, UCHAR_SCRIPT), 0x4E00); }

static int32_t cover_plain(const Cover *cover, uint16_t u) {    // STAND_AS_BEFORE, or a font
  Cover *c = (Cover *)cover;
  _Atomic uint16_t *page = atomic_load_explicit(&c->pages[u >> 8], memory_order_acquire);
  if (!page) {
    Font *f = type_font_at(c->font);
    const GlyphPage *own = type_glyph_page(f, u >> 8);
    page = AZA_ARRAY(_Atomic uint16_t, 256);
    for (int32_t i = 0; i < 256; i++) {
      UChar32 is = (u & 0xFF00) | i;
      bool small = f->small && own->glyph[i] && type_capital((uint16_t)is) != is && draws(f->small - 1, type_capital((uint16_t)is));
      page[i] = is < 0x20 || type_goes_on(is) ? STAND_AS_BEFORE : small ? (uint16_t)f->small : own->glyph[i] ? (uint16_t)(c->font + 1) : 0;
    }
    _Atomic uint16_t *none = NULL;
    if (!atomic_compare_exchange_strong_explicit(&c->pages[u >> 8], &none, page, memory_order_acq_rel, memory_order_acquire)) free((void *)page), page = none;
  }
  uint16_t is = atomic_load_explicit(&page[u & 255], memory_order_relaxed);
  if (!is) atomic_store_explicit(&page[u & 255], is = (uint16_t)(stand_in(c, u) + 1), memory_order_relaxed);
  return is == STAND_AS_BEFORE ? STAND_AS_BEFORE : is - 1;
}

int32_t type_cover_font(const Cover *cover, const uint16_t *units, int32_t n, int32_t before) {
  if (n == 1) {
    int32_t is = cover_plain(cover, units[0]);
    return is == STAND_AS_BEFORE ? before : is;
  }
  // Several parts: what draws the first may draw them all. A joiner or a choice of form makes one picture of them, which only the font for all of it has.
  bool one = false;
  for (int32_t i = 0; i < n; i++) if ((units[i] & 0xF800) == 0xD800 || units[i] == 0x200D || (units[i] >= 0xFE00 && units[i] <= 0xFE0F) || units[i] == 0x20E3) one = true;
  if (!one) {
    int32_t is = cover_plain(cover, units[0]), all = is != STAND_AS_BEFORE;
    for (int32_t i = 1; i < n && all; i++) all = draws(is, units[i]) || !u_hasBinaryProperty(units[i], UCHAR_GRAPHEME_EXTEND);
    if (all) return is;
  }
  Cover *c = (Cover *)cover;
  uint64_t key = type_text_hash(units, n) | 1;
  uint32_t place = 0;
  int32_t is = table_next(&c->others, key, &place);
  if (is >= 0) return is;
  is = asked(c, units, n);
  os_unfair_lock_lock(&lock);
  place = 0;
  if (table_next(&c->others, key, &place) < 0) type_table_put(&c->others, key, is);
  os_unfair_lock_unlock(&lock);
  return is;
}

bool type_cover_fonts(const Cover *cover, const uint16_t *units, int32_t n, int32_t *out) {
  Cover *c = (Cover *)cover;
  // Mostly the font has them all.
  uint16_t own = (uint16_t)(c->font + 1), high = 256;
  const _Atomic uint16_t *page = NULL;
  int32_t i = 0;
  for (; i < n; i++) {
    if (units[i] >> 8 != high) {
      if (!(page = atomic_load_explicit(&c->pages[high = units[i] >> 8], memory_order_acquire))) break;
    }
    if (atomic_load_explicit(&page[units[i] & 255], memory_order_relaxed) != own) break;
  }
  if (i == n) return false;
  int32_t before = c->font;
  bool other = false;
  for (int32_t k = 0, end; k < n; k = end) {
    UChar32 u, next;
    end = k + code_at(units, n, k, &u);
    bool joined = false, flag = u >= 0x1F1E6 && u <= 0x1F1FF;
    while (end < n) {
      int32_t more = code_at(units, n, end, &next);
      if (flag && next >= 0x1F1E6 && next <= 0x1F1FF) flag = false;
      else if (!(joined && next >= 0x200D) && !(next >= 0x300 && type_goes_on(next)) && !(next >= 0x1F3FB && next <= 0x1F3FF)) break;
      joined = next == 0x200D && u >= 0x2190;                   // a joiner makes one of two pictures; between letters it only says how they are joined
      end += more;
    }
    before = type_cover_font(c, units + k, end - k, before);
    other |= before != c->font;
    for (int32_t j = k; j < end; j++) out[j] = before;
  }
  return other;
}

// ---- families

enum { FACE_BYTES = 1 << 25, FAMILIES = 16, BASES = 1 << 10 };   // of one file; of a list; in all

static int32_t named(const char *family) {                      // its base, or -1: it isn't installed
  os_unfair_lock_lock(&lock);
  int32_t base = -1;
  for (size_t i = BASE_OWN; i < bases.count && base < 0; i++) if (!bases.items[i].own && bases.items[i].family && !strcmp(bases.items[i].family, family)) base = (int32_t)i;
  if (base < 0 && bases.count < BASES) {
    while (bases.count < BASE_OWN) AZA_PUSH(&bases, ((Base){0}));
    CFStringRef name = text(family);
    Base b = {.family = aza_text(aza_str(family))};
    if (name) {
      CFDictionaryRef all = one(kCTFontFamilyNameAttribute, name);
      CTFontDescriptorRef probe = CTFontDescriptorCreateWithAttributes(all);
      const void *must = kCTFontFamilyNameAttribute;
      CFSetRef needed = CFSetCreate(NULL, &must, 1, &kCFTypeSetCallBacks);
      CFArrayRef found = CTFontDescriptorCreateMatchingFontDescriptors(probe, needed);
      if (found && CFArrayGetCount(found)) b.descriptor = (CTFontDescriptorRef)CFRetain(probe);
      if (found) CFRelease(found);
      CFRelease(needed), CFRelease(probe), CFRelease(all), CFRelease(name);
    }
    base = (int32_t)bases.count;
    AZA_PUSH(&bases, b);
  }
  bool there = base >= 0 && bases.items[base].descriptor;
  os_unfair_lock_unlock(&lock);
  return there ? base : -1;
}

int32_t type_face_base(ReadFace face) {
  static _Atomic int32_t known[FACE_COUNT];                     // and 1
  switch (face) {
    case FACE_ORIGINAL: case FACE_NEW_YORK: return BASE_SERIF;
    case FACE_SAN_FRANCISCO: return BASE_SYSTEM;
    case FACE_ROUNDED: return BASE_ROUNDED;
    default: break;
  }
  if (face < 0 || face >= FACE_COUNT) return BASE_SERIF;
  int32_t is = atomic_load_explicit(&known[face], memory_order_relaxed);
  if (is) return is - 1;
#define READ_FACE(id, key, name, family, sans) sans,
  // Without its own font a face is the system's of its kind.
  static const bool SANS[] = {READ_FACES(READ_FACE)};
#undef READ_FACE
  is = named(read_face_family(face));
  if (is < 0) is = SANS[face] ? BASE_SYSTEM : BASE_SERIF;
  atomic_store_explicit(&known[face], is + 1, memory_order_relaxed);
  return is;
}

typedef struct { char *family, *path; bool bold, italic; int32_t base; } Own;   // base 0: not looked at yet; -1: it can't be read
struct Faces {
  const ReadEpub *book;
  Own *own;
  int32_t count;
  os_unfair_lock lock;
};
Faces *type_faces_new(const ReadEpub *book, const ReadSheet *sheet) {
  Faces *f = AZA_NEW(Faces);
  f->book = book ? aza_snap_hold(book) : NULL;
  const CssFace *all = NULL;
  int32_t n = book && sheet ? css_faces(sheet, &all) : 0;
  f->own = AZA_ARRAY(Own, (size_t)n + 1);
  for (int32_t i = 0; i < n; i++) f->own[f->count++] = (Own){aza_text(all[i].family), aza_text(all[i].path), all[i].bold, all[i].italic, 0};
  return f;
}

static int32_t own_base(Faces *f, Own *own) {                   // with the faces' lock
  if (own->base) return own->base;
  own->base = -1;
  AzaBuf bytes = {0};
  CTFontDescriptorRef first = NULL;
  if (own->path && read_epub_file(f->book, aza_str(own->path), FACE_BYTES, &bytes) && bytes.length) {
    CFDataRef data = CFDataCreate(NULL, (const UInt8 *)bytes.at, (CFIndex)bytes.length);
    CFArrayRef found = CTFontManagerCreateFontDescriptorsFromData(data);
    if (found && CFArrayGetCount(found)) first = (CTFontDescriptorRef)CFRetain(CFArrayGetValueAtIndex(found, 0));
    if (found) CFRelease(found);
    CFRelease(data);
  }
  if (first) {
    uint64_t key = aza_hash(aza_all(&bytes));
    os_unfair_lock_lock(&lock);
    while (bases.count < BASE_OWN) AZA_PUSH(&bases, ((Base){0}));
    size_t at = 0;
    for (size_t i = BASE_OWN; i < bases.count; i++) {
      const Base *b = &bases.items[i];
      if (b->own && b->holds && b->key == key && b->length == bytes.length) { at = i; break; }
      if (b->own && !b->holds) at = i;
    }
    if (!at) {
      at = bases.count;
      AZA_PUSH(&bases, ((Base){0}));
    }
    Base *b = &bases.items[at];
    if (b->holds) CFRelease(first);
    else *b = (Base){.descriptor = first, .key = key, .length = bytes.length, .own = true};
    b->holds++;
    own->base = (int32_t)at;
    os_unfair_lock_unlock(&lock);
  }
  aza_free(&bytes);
  return own->base;
}

static void font_end(Font *f) {
  for (Cover *c = f->covers, *next; c; c = next) {
    next = c->next;
    for (int i = 0; i < 256; i++) free((void *)c->pages[i]);
    for (int i = 0; i < SCRIPTS; i++) type_shaper_free(c->shapers[i]);
    type_table_free(&c->others);
    free(c);
  }
  for (int i = 0; i < 256; i++) free(f->pages[i]), free(f->upright[i]), free(f->advances[i]);
  CFRelease(f->ref);
  free(f);
}
void type_faces_free(Faces *f) {
  os_unfair_lock_lock(&lock);
  bool any = false;
  for (int32_t i = 0; i < f->count; i++) {
    if (f->own[i].base <= 0) continue;
    Base *b = &bases.items[f->own[i].base];
    if (--b->holds) continue;
    CFRelease(b->descriptor);
    b->descriptor = NULL;
    any = true;
  }
  // Nobody has a book open that brings them: their numbers are free for others.
  for (int32_t n = 0; any && n < font_count; n++) {
    Font *one = type_font_at(n);
    if (!one || one->spec.base < BASE_OWN || !bases.items[one->spec.base].own || bases.items[one->spec.base].holds) continue;
    atomic_store_explicit(&fonts[n], NULL, memory_order_relaxed);
    free_fonts[free_count++] = n;
    font_end(one);
  }
  if (any) {
    // The table can't forget one: it is made again.
    type_table_free(&by_spec);
    for (int32_t n = 0; n < font_count; n++) {
      Font *one = type_font_at(n);
      if (one && one->spec.base != BASE_FOUND) type_table_put(&by_spec, key_of(&one->spec), n);
    }
  }
  os_unfair_lock_unlock(&lock);
  for (int32_t i = 0; i < f->count; i++) free(f->own[i].family), free(f->own[i].path);
  free(f->own);
  if (f->book) aza_snap_drop(f->book);
  free(f);
}

int32_t type_faces_base(Faces *f, const AzaStr *families, int32_t count, bool *bold, bool *italic) {
  // The book's own face for the first family it names that it brings, nearest the weight and style. One that can't be read isn't there.
  if (count > FAMILIES) count = FAMILIES;
  for (int32_t i = 0; i < count; i++) {
    for (;;) {
      Own *best = NULL;
      int32_t how = 0;
      os_unfair_lock_lock(&f->lock);
      for (int32_t k = 0; k < f->count; k++) {
        Own *o = &f->own[k];
        if (o->base < 0 || !o->family || !aza_same(aza_str(o->family), families[i])) continue;
        int32_t fits = o->bold == *bold && o->italic == *italic ? 4 : o->italic == *italic ? 3 : !o->bold && !o->italic ? 2 : 1;
        if (fits > how) best = o, how = fits;
      }
      int32_t base = best ? own_base(f, best) : 0;
      os_unfair_lock_unlock(&f->lock);
      if (!best) break;
      if (base < 0) continue;
      *bold = *bold && !best->bold;
      *italic = *italic && !best->italic;
      return base;
    }
  }
  // Or the first one this device has.
  static const char *const SERIF[] = {"serif", "ui-serif", "times", "times new roman"}, *const SANS[] = {"sans-serif", "ui-sans-serif", "system-ui", "-apple-system", "helvetica", "arial"};
  for (int32_t i = 0; i < count; i++) {
    for (size_t k = 0; k < sizeof SERIF / sizeof *SERIF; k++) if (aza_same(families[i], aza_str(SERIF[k]))) return BASE_SERIF;
    for (size_t k = 0; k < sizeof SANS / sizeof *SANS; k++) if (aza_same(families[i], aza_str(SANS[k]))) return BASE_SYSTEM;
    char *name = aza_text(families[i]);
    int32_t base = name ? named(name) : -1;
    free(name);
    if (base >= 0) return base;
  }
  return BASE_SERIF;
}
