// Fonts, words, stretches and breaks, held against what Core Text, AppKit and ICU say of the same.
#include "tests/test.h"

#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <sys/resource.h>
#include <time.h>

#include "page/type_inside.h"

// ---- a chapter by hand

typedef struct {
  ReadChapter c;
  AZA_LIST(uint16_t) units;
  AZA_LIST(ReadTextStyle) styles;
  AZA_LIST(ReadStyled) styled;
  AZA_LIST(ReadParagraph) paragraphs;
} Made;

static int32_t style_of(Made *m, ReadTextStyle s) {
  if (s.size == 0) s.size = 18;
  s.family = s.link = -1;
  AZA_PUSH(&m->styles, s);
  return (int32_t)m->styles.count - 1;
}
static void add(Made *m, const char *text, int32_t style) {     // in one style; a line feed ends a paragraph
  CFStringRef s = CFStringCreateWithCString(NULL, text, kCFStringEncodingUTF8);
  CFIndex n = CFStringGetLength(s);
  if (!m->styled.count || m->styled.items[m->styled.count - 1].style != style) AZA_PUSH(&m->styled, ((ReadStyled){(int32_t)m->units.count, style}));
  for (CFIndex i = 0; i < n; i++) AZA_PUSH(&m->units, CFStringGetCharacterAtIndex(s, i));
  CFRelease(s);
}
static void ends(Made *m, ReadParagraph like) {                 // the paragraph since the last one
  AZA_PUSH(&m->units, (uint16_t)'\n');
  like.span = (ReadSpan){m->paragraphs.count ? m->paragraphs.items[m->paragraphs.count - 1].span.to : 0, (int32_t)m->units.count};
  like.plain = true;
  for (int32_t i = like.span.from; i < like.span.to - 1; i++) if (m->units.items[i] == 0xFFFC || m->units.items[i] == 0x2028) like.plain = false;
  AZA_PUSH(&m->paragraphs, like);
}
static const ReadChapter *done(Made *m) {
  m->c.units = m->units.items, m->c.length = (int32_t)m->units.count;
  m->c.styles = m->styles.items, m->c.style_count = (int32_t)m->styles.count;
  m->c.styled = m->styled.items, m->c.styled_count = (int32_t)m->styled.count;
  m->c.paragraphs = m->paragraphs.items, m->c.paragraph_count = (int32_t)m->paragraphs.count;
  return &m->c;
}
static void drop(Made *m) { free(m->units.items), free(m->styles.items), free(m->styled.items), free(m->paragraphs.items); }
// A book with fonts of its own, and nothing else: what type.c asks of the parts that read books.
static CssFace book_faces[8];
static AzaStr book_files[8];
static AzaStr book_families[2];
static int32_t book_face_count;
int32_t css_families(const ReadSheet *s, int32_t list, const AzaStr **out) { return (void)s, *out = book_families + list, 1; }
int32_t css_faces(const ReadSheet *s, const CssFace **out) { return (void)s, *out = book_faces, book_face_count; }
bool read_epub_file(const ReadEpub *b, AzaStr path, size_t most, AzaBuf *out) {
  (void)b;
  for (int32_t i = 0; i < book_face_count; i++) if (aza_same(book_faces[i].path, path) && book_files[i].length <= most) return aza_add(out, book_files[i]), true;
  return false;
}
int32_t read_chapter_styled(const ReadChapter *c, int32_t at) {
  int32_t k;
  READ_PARTITION(k, c->styled_count, i, c->styled[i].at <= at);
  return k - 1;
}
static ReadType *type_for(ReadFace face, const char *language) {
  ReadLook look = {.face = face, .size = 18, .leading = 1.5f, .justify = true, .hyphens = true};
  strlcpy(look.language, language, sizeof look.language);
  return read_type(NULL, NULL, &look);
}

// ---- the faces, as NSFont makes them

typedef id (*Get)(id, SEL, ...);
static id send(id to, const char *what) { return ((id (*)(id, SEL))objc_msgSend)(to, sel_registerName(what)); }
static CTFontRef theirs(ReadFace face, double size, bool bold, bool italic, bool mono, bool small) {
  Class NSFont = objc_getClass("NSFont"), Descriptor = objc_getClass("NSFontDescriptor");
  id system = ((id (*)(Class, SEL, double))objc_msgSend)(NSFont, sel_registerName("systemFontOfSize:"), size), d = send(system, "fontDescriptor");
  id (*design)(id, SEL, CFStringRef) = (id (*)(id, SEL, CFStringRef))objc_msgSend;
  const char *family = read_face_family(face);
  if (mono) d = send(((id (*)(Class, SEL, double, double))objc_msgSend)(NSFont, sel_registerName("monospacedSystemFontOfSize:weight:"), size, 0), "fontDescriptor");
  else if (family) {
    CFStringRef name = CFStringCreateWithCString(NULL, family, kCFStringEncodingUTF8);
    const void *key = CFSTR("NSFontFamilyAttribute"), *value = name;
    CFDictionaryRef all = CFDictionaryCreate(NULL, &key, &value, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    d = ((id (*)(Class, SEL, CFDictionaryRef))objc_msgSend)(Descriptor, sel_registerName("fontDescriptorWithFontAttributes:"), all);
  } else if (face != FACE_SAN_FRANCISCO) d = design(d, sel_registerName("fontDescriptorWithDesign:"), face == FACE_ROUNDED ? CFSTR("NSCTFontUIFontDesignRounded") : CFSTR("NSCTFontUIFontDesignSerif"));
  uint32_t traits = ((uint32_t (*)(id, SEL))objc_msgSend)(d, sel_registerName("symbolicTraits"));
  d = ((id (*)(id, SEL, uint32_t))objc_msgSend)(d, sel_registerName("fontDescriptorWithSymbolicTraits:"), traits | (bold ? 2u : 0) | (italic ? 1u : 0));
  if (small) {
    int type = kLowerCaseType, selector = kLowerCaseSmallCapsSelector;
    const void *keys[] = {CFSTR("CTFeatureTypeIdentifier"), CFSTR("CTFeatureSelectorIdentifier")}, *values[] = {CFNumberCreate(NULL, kCFNumberIntType, &type), CFNumberCreate(NULL, kCFNumberIntType, &selector)};
    const void *one = CFDictionaryCreate(NULL, keys, values, 2, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks), *list = CFArrayCreate(NULL, &one, 1, &kCFTypeArrayCallBacks), *key = CFSTR("NSCTFontFeatureSettingsAttribute");
    d = ((id (*)(id, SEL, CFDictionaryRef))objc_msgSend)(d, sel_registerName("fontDescriptorByAddingAttributes:"), CFDictionaryCreate(NULL, &key, &list, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks));
  }
  id font = ((id (*)(Class, SEL, id, double))objc_msgSend)(NSFont, sel_registerName("fontWithDescriptor:size:"), d, size);
  return (CTFontRef)(void *)font;
}
static double wide_of(CTFontRef font, CFStringRef text) {
  const void *key = kCTFontAttributeName, *value = font;
  CFDictionaryRef all = CFDictionaryCreate(NULL, &key, &value, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
  CFAttributedStringRef set = CFAttributedStringCreate(NULL, text, all);
  CTLineRef line = CTLineCreateWithAttributedString(set);
  double w = CTLineGetTypographicBounds(line, NULL, NULL, NULL);
  CFRelease(all), CFRelease(set), CFRelease(line);
  return w;
}
static void faces(void) {
  if (!dlopen("/System/Library/Frameworks/AppKit.framework/AppKit", RTLD_NOW)) return;
  void *pool = ((void *(*)(void))dlsym(RTLD_DEFAULT, "objc_autoreleasePoolPush"))();
  for (int face = 0; face < FACE_COUNT; face++) {
    ReadType *t = type_for((ReadFace)face, "en");
    for (int how = 0; how < 16; how++) {
      for (int k = 0; k < 4; k++) {
        double size = (double[]){12, 18, 23.5, 36}[k];
        Made m = {0};
        ReadTextStyle s = {.size = (float)size, .bold = how & 1, .italic = how & 2, .small_caps = how & 4, .mono = how & 8};
        const ReadChapter *c = (style_of(&m, s), done(&m));
        CTFontRef ours = read_font_ref(t, read_font(t, c, 0)), own = theirs((ReadFace)face, size, s.bold, s.italic, s.mono, s.small_caps);
        if (!own) {                                             // Didot, Bodoni 72 and Futura have no bold italic; AppKit's answer is none, ours leans
          CHECK(s.bold && s.italic && CTFontGetSymbolicTraits(ours) & kCTFontTraitBold && CTFontGetMatrix(ours).c > .2);
          drop(&m);
          continue;
        }
        CFStringRef a = CTFontCopyPostScriptName(ours), b = CTFontCopyPostScriptName(own);
        bool same = CFEqual(a, b) && fabs(CTFontGetAscent(ours) - CTFontGetAscent(own)) < 1e-6 && fabs(CTFontGetDescent(ours) - CTFontGetDescent(own)) < 1e-6 && fabs(CTFontGetLeading(ours) - CTFontGetLeading(own)) < 1e-6
          && fabs(wide_of(ours, CFSTR("Affable 1859, Quizzes; Tax.")) - wide_of(own, CFSTR("Affable 1859, Quizzes; Tax."))) < 1e-6;
        if (!same) {
          char x[128], y[128];
          CFStringGetCString(a, x, 128, kCFStringEncodingUTF8), CFStringGetCString(b, y, 128, kCFStringEncodingUTF8);
          printf("%s how %d size %g: %s, not %s; %g %g\n", read_face_name((ReadFace)face), how, size, x, y, wide_of(ours, CFSTR("Affable 1859, Quizzes; Tax.")), wide_of(own, CFSTR("Affable 1859, Quizzes; Tax.")));
        }
        CHECK(same);
        CFRelease(a), CFRelease(b);
        drop(&m);
      }
    }
    aza_snap_drop(t);
  }
  ((void (*)(void *))dlsym(RTLD_DEFAULT, "objc_autoreleasePoolPop"))(pool);
}

// ---- a line made of words is the line Core Text makes

typedef struct { uint16_t glyph; float x, y; CTFontRef font; } Told;
static int32_t line_of(CTFontRef font, const char *language, const uint16_t *units, int32_t n, bool right, Told *out, float *width) {
  CFStringRef text = CFStringCreateWithCharacters(NULL, units, n), name = CFStringCreateWithCString(NULL, language, kCFStringEncodingUTF8);
  CTWritingDirection way = right ? kCTWritingDirectionRightToLeft : kCTWritingDirectionLeftToRight;
  CTParagraphStyleSetting setting = {kCTParagraphStyleSpecifierBaseWritingDirection, sizeof way, &way};
  CTParagraphStyleRef style = CTParagraphStyleCreate(&setting, 1);
  const void *keys[] = {kCTFontAttributeName, kCTLanguageAttributeName, kCTParagraphStyleAttributeName}, *values[] = {font, name, style};
  CFDictionaryRef all = CFDictionaryCreate(NULL, keys, values, 3, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
  CFAttributedStringRef set = CFAttributedStringCreate(NULL, text, all);
  CTLineRef line = CTLineCreateWithAttributedString(set);
  *width = (float)CTLineGetTypographicBounds(line, NULL, NULL, NULL);
  CFArrayRef runs = CTLineGetGlyphRuns(line);
  int32_t count = 0;
  for (CFIndex r = 0; r < CFArrayGetCount(runs); r++) {
    CTRunRef run = CFArrayGetValueAtIndex(runs, r);
    for (CFIndex g = 0; g < CTRunGetGlyphCount(run); g++) {
      CGGlyph glyph;
      CGPoint at;
      CFIndex unit;
      CTRunGetGlyphs(run, CFRangeMake(g, 1), &glyph), CTRunGetPositions(run, CFRangeMake(g, 1), &at), CTRunGetStringIndices(run, CFRangeMake(g, 1), &unit);
      if (units[unit] != ' ') out[count++] = (Told){glyph, (float)at.x, (float)at.y, (CTFontRef)CFRetain(CFDictionaryGetValue(CTRunGetAttributes(run), kCTFontAttributeName))};
    }
  }
  CFRelease(line), CFRelease(set), CFRelease(all), CFRelease(style), CFRelease(name), CFRelease(text);
  return count;
}
static const char *name_of(CTFontRef font, char *to) { return CFStringGetCString(CTFontCopyPostScriptName(font), to, 128, kCFStringEncodingUTF8), to; }
static bool same_name(CTFontRef a, CTFontRef b) {
  if (CFEqual(a, b)) return true;
  CFStringRef x = CTFontCopyPostScriptName(a), y = CTFontCopyPostScriptName(b);
  bool same = CFEqual(x, y) && CTFontGetSize(a) == CTFontGetSize(b);
  return CFRelease(x), CFRelease(y), same;
}
static bool alike(const char *what, const Told *a, int32_t n, const Told *b, int32_t m, float x, float y) {
  bool wrong = n != m || fabsf(x - y) > .02f;
  if (wrong) printf("%s: %d glyphs, not %d; wide %g, not %g\n", what, n, m, x, y);
  for (int32_t i = 0; i < n && i < m; i++) {
    if (a[i].glyph == b[i].glyph && fabsf(a[i].x - b[i].x) < .02f && fabsf(a[i].y - b[i].y) < .02f && same_name(a[i].font, b[i].font)) continue;
    char p[128], q[128];
    return printf("%s: glyph %d of %d: %d at %g,%g of %s, not %d at %g,%g of %s\n", what, i, n, a[i].glyph, a[i].x, a[i].y, name_of(a[i].font, p), b[i].glyph, b[i].x, b[i].y, name_of(b[i].font, q)), false;
  }
  return !wrong;
}
static const char PLAIN[] = "Affable Officers, Tomorrow: V. was “Off” AWAY for a Year; Tail (f) a flight; Wave ‘Yes’ P. J. Fox—they’re 1,984 fi-fi x² Á À of Ty 7 T. o Te r. W";
static void lines(void) {
  Told *ours = malloc(sizeof *ours * 4096), *own = malloc(sizeof *own * 4096);
  for (int face = 0; face < FACE_COUNT; face++) {
    ReadType *t = type_for((ReadFace)face, "en");
    for (int how = 0; how < 8; how++) {
      Made m = {0};
      add(&m, PLAIN, style_of(&m, (ReadTextStyle){.size = how & 4 ? 27.5f : 18, .bold = how & 1, .italic = how & 2}));
      ends(&m, (ReadParagraph){0});
      const ReadChapter *c = done(&m);
      const ReadPieces *p = read_pieces(t, c);
      CHECK_INT(p->count, 32);
      float x = 0, wide;
      int32_t n = 0;
      for (int32_t k = 0; k < p->count; k++) {
        const ReadPiece *piece = &p->pieces[k];
        const ReadWord *w = read_word(t, piece->word);
        const ReadGlyphRun *runs;
        const ReadGlyph *glyphs;
        if (k) x += w->before;
        for (int32_t r = 0, all = read_word_runs(t, w, &runs, &glyphs); r < all; r++)
          for (int32_t i = runs[r].start; i < runs[r].start + runs[r].count; i++) ours[n++] = (Told){glyphs[i].glyph, x + glyphs[i].x, glyphs[i].y, read_font_ref(t, runs[r].font)};
        x += w->width;
        if (piece->spaces) x += w->after + (float)piece->spaces * read_metrics(t, piece->font).space;
      }
      int32_t count = line_of(read_font_ref(t, p->pieces[0].font), "en", c->units, c->length - 1, false, own, &wide);
      char what[128];
      snprintf(what, sizeof what, "%s %d", read_face_name((ReadFace)face), how);
      CHECK(alike(what, ours, n, own, count, x, wide));
      // And the same line shaped whole.
      AzaArena arena = {0};
      const ReadShaped *s = read_shape(t, c, (ReadSpan){0, c->length - 1}, false, false, 0, 0, NULL, &arena);
      n = 0;
      for (int32_t r = 0; r < s->run_count; r++) for (int32_t i = 0; i < s->runs[r].count; i++) ours[n++] = (Told){s->runs[r].glyphs[i].glyph, s->runs[r].glyphs[i].x, s->runs[r].glyphs[i].y, read_font_ref(t, s->runs[r].font)};
      CHECK(alike(what, ours, n, own, count, s->width, wide));
      aza_arena_free(&arena);
      aza_snap_drop(p);
      drop(&m);
    }
    aza_snap_drop(t);
  }
  free(ours), free(own);
}

// ---- other scripts: what stands in for the letters a face lacks, both ways, marks, pictures

static void scripts(void) {
  static const struct { const char *language, *text; bool right; } TEXTS[] = {
    {"ar", "بعد ذلك، قال: «السلام عليكم» في عام 1984 (أو نحو ذلك) مُحَمَّدٌ.", true}, {"ar", "كتاب Hello World والسلام 12.5% شكرا", true}, {"fa", "می‌خواهم این کتاب را ۱۲ بار بخوانم؛ چرا؟", true},
    {"he", "לא הוא שָׁלוֹם על (12) זט. ״של״ abc!", true}, {"en", "He wrote שלום עולם and مرحبا بك in 1999.", false},
    {"en", "Ελληνικά και кириллица, Đặng Văn ế ệ naïve", false}, {"en", "x̌ q̃ naïve cafe\u0301", false}, {"en", "Yes 😀 👩‍👩‍👧 🇦🇺🇯🇵 ❤️ ☺ 👍🏽 1️⃣ → ✓ ½ № ℃", false},
    {"th", "ภาษาไทยเป็นภาษาที่มีวรรณยุกต์ น้ำ ปี่", false}, {"hi", "हिन्दी में लिखा हुआ पाठ, क्षत्रिय", false}, {"ko", "한국어로 쓴 글, 그리고 book 하나.", false},
  };
  Told *ours = malloc(sizeof *ours * 4096), *own = malloc(sizeof *own * 4096);
  static const ReadFace FACES[] = {FACE_NEW_YORK, FACE_GEORGIA, FACE_TIMES, FACE_HELVETICA, FACE_SAN_FRANCISCO, FACE_PALATINO};
  for (size_t k = 0; k < sizeof TEXTS / sizeof *TEXTS; k++) {
    for (size_t f = 0; f < sizeof FACES / sizeof *FACES; f++) {
      ReadType *t = type_for(FACES[f], TEXTS[k].language);
      Made m = {0};
      if (f == 1 || f == 4) add(&m, TEXTS[k].text, style_of(&m, (ReadTextStyle){.size = 30, .bold = k % 2})), m.units.count = m.styled.count = m.styles.count = 0, read_pieces(t, done(&m));
      add(&m, TEXTS[k].text, style_of(&m, (ReadTextStyle){0}));
      ends(&m, (ReadParagraph){.right_to_left = TEXTS[k].right});
      const ReadChapter *c = done(&m);
      AzaArena arena = {0};
      const ReadShaped *s = read_shape(t, c, (ReadSpan){0, c->length - 1}, TEXTS[k].right, false, 0, 0, NULL, &arena);
      int32_t n = 0;
      float wide;
      for (int32_t r = 0; r < s->run_count; r++) for (int32_t i = 0; i < s->runs[r].count; i++) ours[n++] = (Told){s->runs[r].glyphs[i].glyph, s->runs[r].glyphs[i].x, s->runs[r].glyphs[i].y, read_font_ref(t, s->runs[r].font)};
      int32_t count = line_of(read_font_ref(t, read_font(t, c, 0)), TEXTS[k].language, c->units, c->length - 1, TEXTS[k].right, own, &wide);
      char what[256];
      snprintf(what, sizeof what, "%zu %s %s", k, read_face_name(FACES[f]), TEXTS[k].language);
      CHECK(alike(what, ours, n, own, count, s->width, wide));
      aza_arena_free(&arena);
      drop(&m);
      aza_snap_drop(t);
    }
  }
  free(ours), free(own);
}

// ---- where lines may end, against ICU's own rules for strict Japanese

static void breaks(void) {
  typedef struct UBreakIterator UBreakIterator;
  UBreakIterator *(*begin)(int, const char *, const uint16_t *, int32_t, UErrorCode *) = (typeof(begin))dlsym(RTLD_DEFAULT, "ubrk_open");
  int32_t (*next)(UBreakIterator *) = (typeof(next))dlsym(RTLD_DEFAULT, "ubrk_next");
  void (*end)(UBreakIterator *) = (typeof(end))dlsym(RTLD_DEFAULT, "ubrk_close"), (*read)(UBreakIterator *, const uint16_t *, int32_t, UErrorCode *) = (typeof(read))dlsym(RTLD_DEFAULT, "ubrk_setText");
  CHECK(begin && next && end && read);
  UErrorCode error = U_ZERO_ERROR;
  UBreakIterator *it = begin(2, "ja@lb=strict", NULL, 0, &error);
  const Language *japanese = type_language_of("ja");
  static const UChar32 SOME[] = {'a', 'Z', '1', '9', ' ', ' ', '-', '.', ',', '(', ')', '/', '%', '$', '!', '"', '\'', ':', 0xA0, 0xAD, 0xB7, 0x300, 0x301, 0x5D0, 0x5D1, 0x627, 0x664, 0x200B, 0x200D, 0x2010, 0x2014, 0x2014, 0x2018, 0x2019, 0x201C, 0x201D, 0x2026, 0x2060,
    0x20AC, 0xAB, 0xBB, 0x3001, 0x3002, 0x300C, 0x300D, 0x3000, 0x3041, 0x3042, 0x3063, 0x30FC, 0x30FB, 0x30A2, 0x3005, 0x4E00, 0x4E8C, 0x9FA0, 0xAC00, 0xAC01, 0x1100, 0x1161, 0x11A8, 0xFF01, 0xFF08, 0xFF09, 0xFF0C, 0xFF05, 0xFFE5, 0xFFFC, 0x1F600, 0x1F44D, 0x1F3FD, 0x1F1E6, 0x1F1FA,
    0x20000, 0x1F000, 0x1B05, 0x1B44, 0x1B13, 0x25CC, 0x2028, 0x2E3A, 0x58A, 0x5BE, 0x0F0B, 0x2044, 0x3099};
  uint64_t seed = 7;
  int wrong = 0;
  for (int round = 0; round < 1 << 15; round++) {
    uint16_t units[64];
    int32_t n = 0, want[64], wants = 0, got[64];
    UChar32 codes[24];
    int32_t letters = 2 + (int32_t)(seed >> 40) % 9;
    for (int32_t i = 0; i < letters; i++) {
      seed = seed * 6364136223846793005u + 1442695040888963407u;
      UChar32 c = codes[i] = SOME[(seed >> 33) % (sizeof SOME / sizeof *SOME)];
      if (c >= 0x10000) units[n++] = (uint16_t)(0xD7C0 + (c >> 10)), units[n++] = (uint16_t)(0xDC00 | (c & 0x3FF));
      else units[n++] = (uint16_t)c;
    }
    read(it, units, n, &error);
    for (int32_t at; it && (at = next(it)) >= 0;) if (at < n) want[wants++] = at;
    int32_t gots = type_breaks_in(units, n, japanese, got, 64);
    bool same = gots == wants && !memcmp(got, want, (size_t)gots * sizeof *got);
    if (same) continue;
    if (wrong++ < 24) {
      for (int32_t i = 0; i < letters; i++) printf("%04X ", codes[i]);
      printf(": at");
      for (int32_t i = 0; i < gots; i++) printf(" %d", got[i]);
      printf(", not");
      for (int32_t i = 0; i < wants; i++) printf(" %d", want[i]);
      printf("\n");
    }
  }
  CHECK_INT(wrong, 0);
  end(it);
  uint16_t thai[] = u"ภาษาไทยเป็นภาษาที่มีวรรณยุกต์";
  int32_t at[32], n = type_breaks_in(thai, sizeof thai / 2 - 1, type_language_of("th"), at, 32);
  CHECK(n >= 5 && at[0] == 4 && at[1] == 7);
}

// ---- the font's own rules, followed here, give what Core Text gives

static uint64_t dice(uint64_t *seed, uint64_t below) { return ((*seed = *seed * 6364136223846793005u + 1442695040888963407u) >> 33) % below; }
static void rules(void) {
  static const struct { const char *language, *letters, *capitals; bool right; } SCRIPT[] = {
    {"en", "etaoinshrdlucmfwypvbgkjqxzéüßøœfiflttşţșțıĳŀij", "ETAOINSHRDLUCMFWYPVBGKJQXZÉÜØTVWAYİŞŢŁ", false}, {"el", "αβγδεζηθικλμνξοπρσςτυφχψωάέή", "ΑΒΓΔΕΖΗΘΙΚΛΜΝΞΟΠΡΣΤΥΦΧΨΩ", false},
    {"ru", "абвгдежзийклмнопрстуфхцчшщъыьэюя", "АБВГДЕЖЗИЙКЛМНОПРСТУФХЦЧШЩЪЫЬЭЮЯ", false}, {"he", "אבגדהוזחטיכלמנסעפצקרשתםןץףך", "אבגד", true},
    {"ar", "ابتثجحخدذرزسشصضطظعغفقكلمنهويىةءآأإلالاَُِّْ", "ابتثجحخ", true}};
  static const char *const AROUND[] = {"", "", "", "", "", ".", ",", "”", "’s", ";", "?", ")", ":", "—"}, *const BEFORE[] = {"", "", "", "", "", "“", "(", "‘", "«"};
  Told *ours = malloc(sizeof *ours * 8192), *own = malloc(sizeof *own * 8192);
  uint64_t seed = 11;
  int32_t done_here[SCRIPTS] = {0}, all[SCRIPTS] = {0};
  for (int face = 1; face < FACE_COUNT; face++) {
    for (int how = 0; how < 6; how++) {
      for (int k = 0; k < SCRIPTS; k++) {
        const char *code = k == SCRIPT_LATIN ? (const char *[]){"en", "nl", "ca", "tr", "ro", "lt", "af", "de", "xx"}[(face + how) % 9] : k == SCRIPT_CYRILLIC ? (const char *[]){"ru", "sr", "bg"}[how % 3] : SCRIPT[k].language;
        const Language *language = type_language_of(code);
        int32_t font = type_font_of((Spec){.base = type_face_base((ReadFace)face), .size = (float[]){18, 12, 27.5f, 36, 21, 17}[how], .narrow = 1, .bold = how % 3 == 1, .italic = how % 3 == 2});
        const Cover *cover = type_cover_of(font, language);
        if (SCRIPT[k].right) {                                  // what stands in for it
          uint16_t letter = k == SCRIPT_ARABIC ? 0x627 : 0x5D0;
          font = type_cover_font(cover, &letter, 1, font);
          cover = type_cover_of(font, language);
        }
        CFMutableStringRef text = CFStringCreateMutable(NULL, 0);
        CFStringRef letters = CFStringCreateWithCString(NULL, SCRIPT[k].letters, kCFStringEncodingUTF8), capitals = CFStringCreateWithCString(NULL, SCRIPT[k].capitals, kCFStringEncodingUTF8);
        for (int w = 0; w < 256; w++) {
          if (k != SCRIPT_ARABIC) CFStringAppendCString(text, BEFORE[dice(&seed, 9)], kCFStringEncodingUTF8);
          for (int i = 0, n = 1 + (int)dice(&seed, 9); i < n; i++) {
            CFStringRef from = !i && dice(&seed, 4) == 0 ? capitals : letters;
            UniChar c = CFStringGetCharacterAtIndex(from, (CFIndex)dice(&seed, (uint64_t)CFStringGetLength(from))), was = i ? CFStringGetCharacterAtIndex(text, CFStringGetLength(text) - 1) : 0;
            if (c >= 0x64B && c <= 0x652 && (!i || was == 0x622 || (was >= 0x64B && was <= 0x652))) c = c < 0x651 && was == 0x651 ? c : 0x644;   // a vowel sign on a letter, or on one that is doubled
            CFStringAppendCharacters(text, &c, 1);
          }
          const char *closes = k == SCRIPT_ARABIC ? (const char *[]){"", "،", "؟", ""}[dice(&seed, 4)] : AROUND[dice(&seed, 14)];
          CFStringAppendCString(text, k && strchr(closes, 's') ? "." : closes, kCFStringEncodingUTF8);
          if (w < 255) CFStringAppendCString(text, " ", kCFStringEncodingUTF8);
        }
        int32_t n = (int32_t)CFStringGetLength(text), count = 0;
        uint16_t *units = malloc((size_t)n * 2);
        CFStringGetCharacters(text, CFRangeMake(0, n), units);
        double x = 0;
        float wide;
        bool whole = true;
        for (int32_t from = 0, to; from < n && whole; from = to + 1) {
          for (to = from; to < n && units[to] != ' ';) to++;
          Shaped out[SHAPED_MOST];
          int32_t made;
          float before, after;
          whole = type_shape(cover, units + from, to - from, SCRIPT[k].right, true, out, &made, &before, &after);
          if (!whole) break;
          if (from) x += (double)before;
          for (int32_t i = 0; i < made; i++) {
            double left = SCRIPT[k].right ? -(x + (double)out[i].wide) : x;
            ours[count++] = (Told){out[i].glyph, (float)(left + (double)out[i].x), out[i].y, read_font_ref(NULL, font)};
            x += (double)out[i].wide;
          }
          if (to < n) x += (double)(after + read_metrics(NULL, font).space);
        }
        all[k]++;
        if (whole) {
          done_here[k]++;
          if (SCRIPT[k].right) for (int32_t i = 0, j = count - 1; i <= j; i++, j--) { Told swap = ours[i]; ours[i] = ours[j], ours[j] = swap; }
          for (int32_t i = 0; i < count && SCRIPT[k].right; i++) ours[i].x += (float)x;
          int32_t theirs_ = line_of(read_font_ref(NULL, font), code, units, n, SCRIPT[k].right, own, &wide);
          char what[128];
          snprintf(what, sizeof what, "%s %d %s", read_face_name((ReadFace)face), how, code);
          CHECK(alike(what, ours, count, own, theirs_, (float)x, wide));
        }
        free(units);
        CFRelease(text), CFRelease(letters), CFRelease(capitals);
      }
    }
  }
  for (int k = 0; k < SCRIPTS; k++) printf("%s: %d of %d fonts\n", SCRIPT[k].language, done_here[k], all[k]);
  CHECK(done_here[SCRIPT_LATIN] >= 48 && done_here[SCRIPT_CYRILLIC] >= 54 && done_here[SCRIPT_ARABIC] >= 18);   // New York, San Francisco and the others without Apple's own tables; one lacks a letter
  free(ours), free(own);
}

// ---- a line of words that all run from the right

static void from_right(void) {
  static const char *const TEXTS[] = {"بعد ذلك، قال السلام «عليكم» يا مُحَمَّدٌ … و؟", "לא הוא שָׁלוֹם על זט. ״של״ (אבג) — כן!"};
  Told *ours = malloc(sizeof *ours * 1024), *own = malloc(sizeof *own * 1024);
  for (int k = 0; k < 2; k++) {
    ReadType *t = type_for(FACE_NEW_YORK, k ? "he" : "ar");
    Made m = {0};
    add(&m, TEXTS[k], style_of(&m, (ReadTextStyle){0}));
    ends(&m, (ReadParagraph){.right_to_left = true});
    const ReadChapter *c = done(&m);
    const ReadPieces *p = read_pieces(t, c);
    float whole = 0, wide;
    for (int32_t i = 0; i < p->count; i++) {
      const ReadWord *w = read_word(t, p->pieces[i].word);
      whole += w->width + (i ? w->before : 0) + (p->pieces[i].spaces ? w->after + (float)p->pieces[i].spaces * read_metrics(t, p->pieces[i].font).space : 0);
    }
    float x = 0;
    int32_t n = 0;
    for (int32_t i = p->count - 1; i >= 0; i--) {
      const ReadWord *w = read_word(t, p->pieces[i].word);
      const ReadGlyphRun *runs;
      const ReadGlyph *glyphs;
      CHECK_INT(w->way, 1);
      for (int32_t r = 0, all = read_word_runs(t, w, &runs, &glyphs); r < all; r++)
        for (int32_t g = runs[r].start; g < runs[r].start + runs[r].count; g++) ours[n++] = (Told){glyphs[g].glyph, x + glyphs[g].x, glyphs[g].y, read_font_ref(t, runs[r].font)};
      x += w->width + (i ? w->before + (float)p->pieces[i - 1].spaces * read_metrics(t, p->pieces[i].font).space + read_word(t, p->pieces[i - 1].word)->after : 0);
    }
    int32_t count = line_of(read_font_ref(t, read_font(t, c, 0)), k ? "he" : "ar", c->units, c->length - 1, true, own, &wide);
    CHECK(alike(k ? "Hebrew words" : "Arabic words", ours, n, own, count, whole, wide));
    aza_snap_drop(p);
    aza_snap_drop(t);
    drop(&m);
  }
  free(ours), free(own);
}

// ---- squares, vertical text, pictures, tabs, room between letters

static const ReadShaped *shaped(ReadType *t, const char *text, ReadTextStyle style, bool vertical, const float *room, float tab, AzaArena *arena, Made *m) {
  *m = (Made){0};
  add(m, text, style_of(m, style));
  ends(m, (ReadParagraph){0});
  const ReadChapter *c = done(m);
  return read_shape(t, c, (ReadSpan){0, c->length - 1}, false, vertical, tab, 0, room, arena);
}
static void whole(const ReadShaped *s, int32_t n) {             // its runs follow each other, in place and in text, and its carets rise
  int32_t at = 0;
  float x = 0;
  for (int32_t r = 0; r < s->run_count; r++) {
    CHECK_INT(s->runs[r].span.from, at);
    CHECK(fabsf(s->runs[r].from - x) < .01f);
    at = s->runs[r].span.to, x = s->runs[r].to;
    for (int32_t g = 0; g < s->runs[r].count; g++) CHECK(read_span_has(s->runs[r].span, s->runs[r].units[g]));
  }
  CHECK_INT(at, n);
  CHECK(fabsf(x - s->width) < .01f && s->carets[n] == s->width);
  for (int32_t i = 0; i < n; i++) CHECK(s->carets[i] <= s->carets[i + 1] + .001f);
}
static void squares(void) {
  ReadType *t = type_for(FACE_NEW_YORK, "ja");
  AzaArena arena = {0};
  Made m;
  // 「 and （ keep the room before them unless one opens before them; what closes gives up its own to what follows it.
  const ReadShaped *s = shaped(t, "「ああっ、」（漢字）。ー", (ReadTextStyle){0}, false, NULL, 0, &arena, &m);
  static const float WIDE[] = {18, 18, 18, 18, 9, 9, 18, 18, 18, 9, 18, 18};
  whole(s, 12);
  for (int i = 0; i < 12; i++) CHECK(fabsf(s->carets[i + 1] - s->carets[i] - WIDE[i]) < .01f);
  drop(&m);
  // The same, down the page: each stands in the middle of the line, below the one before.
  s = shaped(t, "「ああっ、」（漢字）。ー", (ReadTextStyle){0}, true, NULL, 0, &arena, &m);
  whole(s, 12);
  for (int i = 0; i < 12; i++) CHECK(fabsf(s->carets[i + 1] - s->carets[i] - WIDE[i]) < .01f);
  CHECK(s->run_count == 1 && !s->runs[0].turned && s->ascent == 9 && s->descent == 9);
  for (int32_t g = 0; g < s->runs[0].count; g++) CHECK(fabsf(s->runs[0].glyphs[g].x + 9) < .5f && s->runs[0].glyphs[g].y < 0);
  drop(&m);
  // Latin lies on its side, digits together stand in one square, no wider than it.
  s = shaped(t, "第abc de話", (ReadTextStyle){0}, true, NULL, 0, &arena, &m);
  whole(s, 8);
  CHECK(s->run_count == 3 && !s->runs[0].turned && s->runs[1].turned && !s->runs[2].turned);
  drop(&m);
  s = shaped(t, "2026", (ReadTextStyle){.combine = true}, true, NULL, 0, &arena, &m);
  whole(s, 4);
  CHECK(s->width == 18 && s->run_count == 1 && !s->runs[0].turned && s->runs[0].count == 4);
  for (int32_t g = 0; g < s->runs[0].count; g++) CHECK(s->runs[0].glyphs[g].x >= -9.01f && s->runs[0].glyphs[g].x < 9 && s->runs[0].glyphs[g].y < -9);
  drop(&m);
  s = shaped(t, "ABC", (ReadTextStyle){.upright = true}, true, NULL, 0, &arena, &m);
  whole(s, 3);
  CHECK(s->run_count == 1 && !s->runs[0].turned);
  drop(&m);
  // Punctuation both hands have is the ideographs' own beside them.
  s = shaped(t, "そう……と—A—", (ReadTextStyle){0}, false, NULL, 0, &arena, &m);
  whole(s, 8);
  CHECK(fabsf(s->carets[4] - 72) < .01f);
  drop(&m);
  // Pictures, tabs, a line break.
  s = shaped(t, "1.\ta \uFFFCb\u2028c \uFFFC", (ReadTextStyle){0}, false, (float[]){40, 7}, 30, &arena, &m);
  whole(s, 11);
  CHECK(s->carets[3] == 30 && fabsf(s->carets[6] - s->carets[5] - 40) < .001f && s->carets[8] == s->carets[7] && fabsf(s->width - s->carets[10] - 7) < .001f);
  for (int32_t r = 0; r < s->run_count; r++) {
    const ReadShapedRun *run = &s->runs[r];                     // what comes after a picture is drawn by itself
    if (m.units.items[run->span.from] == 0xFFFC) CHECK(read_span_length(run->span) == 1 && run->count == 0);
  }
  drop(&m);
  s = shaped(t, "\uFFFC The end", (ReadTextStyle){0}, false, (float[]){40}, 0, &arena, &m);
  whole(s, 9);
  CHECK(s->run_count == 2 && s->runs[1].count == 6);
  drop(&m);
  // Room between letters: after each, none before an accent, and no ligatures.
  s = shaped(t, "office cafe\u0301", (ReadTextStyle){.letters = 2}, false, NULL, 0, &arena, &m);
  whole(s, 12);
  float with = s->width;
  drop(&m);
  s = shaped(t, "office cafe\u0301", (ReadTextStyle){0}, false, NULL, 0, &arena, &m);
  CHECK(fabsf(with - s->width - 22) < 1);
  drop(&m);
  // From the right: pictures and tabs there too.
  m = (Made){0};
  add(&m, "١.\tمرحبا \uFFFC بك", style_of(&m, (ReadTextStyle){0}));
  ends(&m, (ReadParagraph){.right_to_left = true});
  const ReadChapter *c = done(&m);
  s = read_shape(t, c, (ReadSpan){0, c->length - 1}, true, false, 30, 0, (float[]){40}, &arena);
  CHECK(fabsf(s->width - s->carets[3] - 30) < .01f && fabsf(s->carets[9] - s->carets[10] - 40) < .01f && s->carets[c->length - 1] == 0);
  drop(&m);
  // Nothing, and a single text without a chapter.
  s = read_shape_text(t, u"", 0, 0, false, &arena);
  CHECK(s->run_count == 0 && s->width == 0 && s->carets[0] == 0);
  s = read_shape_text(t, u"\u2010", 1, read_font_sized(t, 0, .5f), false, &arena);
  CHECK(s->run_count == 1 && s->runs[0].count == 1 && s->width > 0 && s->runs[0].style == -1);
  aza_arena_free(&arena);
  aza_snap_drop(t);
}

// ---- words

static void words(void) {
  ReadType *t = type_for(FACE_GEORGIA, "en");
  Made m = {0};
  int32_t plain = style_of(&m, (ReadTextStyle){0}), slanted = style_of(&m, (ReadTextStyle){.italic = true}), wide = style_of(&m, (ReadTextStyle){.letters = 1});
  add(&m, "The well-known  word, the ", plain), add(&m, "word", slanted), add(&m, ".", plain);
  ends(&m, (ReadParagraph){0});
  add(&m, "12.\tAn item", plain);
  ends(&m, (ReadParagraph){.marker = true});
  add(&m, "with ", plain), add(&m, "room", wide);
  ends(&m, (ReadParagraph){0});
  add(&m, "ああああ あ", plain);
  ends(&m, (ReadParagraph){0});
  ends(&m, (ReadParagraph){0});
  const ReadChapter *c = done(&m);
  const ReadPieces *p = read_pieces(t, c), *again = read_pieces(t, c);
  static const struct { int32_t start, length, spaces; } WANT[] = {{0, 3, 1}, {4, 10, 2}, {16, 5, 1}, {22, 3, 1}, {26, 4, 0}, {30, 1, 0}, {36, 2, 1}, {39, 4, 0}};
  CHECK_INT(p->count, 8);
  CHECK(p->paragraphs[0].to == 6 && p->paragraphs[1].to == 8 && !read_span_length(p->paragraphs[2]) && !read_span_length(p->paragraphs[3]) && !read_span_length(p->paragraphs[4]));
  for (int32_t i = 0; i < p->count && i < 8; i++) CHECK(p->pieces[i].start == WANT[i].start && p->pieces[i].length == WANT[i].length && p->pieces[i].spaces == WANT[i].spaces);
  CHECK(!memcmp(p->pieces, again->pieces, (size_t)p->count * sizeof *p->pieces));
  const ReadWord *known = read_word(t, p->pieces[1].word), *word = read_word(t, p->pieces[4].word);
  CHECK(known->breaks && !word->breaks && known->hang == 0 && read_word(t, p->pieces[2].word)->hang > 0);
  CHECK(read_word_carets(t, known)[0] == 0 && read_word_carets(t, known)[9] < known->width);
  // Another size of the same book knows the words of the first; justifying or not changes none.
  ReadLook look = {.face = FACE_GEORGIA, .size = 18};
  strlcpy(look.language, "en", sizeof look.language);
  ReadType *other = read_type(NULL, NULL, &look);
  const ReadPieces *third = read_pieces(other, c);
  CHECK(read_word(other, third->pieces[1].word) == known);
  uint8_t at[16];
  CHECK_INT(read_hyphens(other, c->units, 10, 1, at, 16), 0);   // its look has no hyphens
  static const uint16_t LONG[] = u"understanding", SOFT[] = u"under\u00ADstanding";
  CHECK(read_hyphens(t, LONG, 13, 7, at, 16) == 3 && at[0] == 2 && at[1] == 5 && at[2] == 10);
  CHECK(read_hyphens(t, LONG, 13, 7, at, 2) == 2 && read_hyphens(t, SOFT, 14, 7, at, 16) == 0);
  const uint8_t *places;
  CHECK(read_word_hyphens(t, p->pieces[1].word, &places) == 0 && read_word_hyphens(other, p->pieces[1].word, &places) == 0);
  Made long_ = {0};
  add(&long_, "understanding", style_of(&long_, (ReadTextStyle){0}));
  ends(&long_, (ReadParagraph){0});
  const ReadPieces *one = read_pieces(t, done(&long_));
  for (int k = 0; k < 2; k++) CHECK(read_word_hyphens(t, one->pieces[0].word, &places) == 3 && places[0] == 2 && places[1] == 5 && places[2] == 10);
  aza_snap_drop(one);
  drop(&long_);
  aza_snap_drop(p), aza_snap_drop(again), aza_snap_drop(third);
  aza_snap_drop(other), aza_snap_drop(t);
  drop(&m);
}

// The packed patterns against the system's, which knows the same ones.
static void hyphens(void) {
  static const struct { const char *code, *words; } ALL[] = {
    {"en", "representation understanding hyphenation photograph typography wonderful university environment candlelight beautiful description everything television knowledge language"},
    {"en-GB", "representation understanding hyphenation photograph typography wonderful environment"},
    {"de", "Straßenbahn Geschwindigkeit Entschuldigung Verantwortung Freundschaft selbstverständlich Wissenschaft Übersetzung Zusammenarbeit"},
    {"fr", "représentation développement gouvernement bibliothèque naturellement connaissance université extraordinaire"}, {"es", "representación conocimiento extraordinario universidad gobierno"},
    {"it", "rappresentazione conoscenza straordinario università governo sviluppo"}, {"nl", "vertegenwoordiging verantwoordelijkheid ontwikkeling universiteit"}, {"sv", "utveckling universitetet självklart människor"},
    {"ru", "представление ответственность университет замечательный"}, {"uk", "відповідальність університет представлення"}, {"el", "αντιπροσώπευση πανεπιστήμιο γνώση"}, {"hu", "egyetemisták fejlesztés természetesen"},
    {"fi", "yliopistossa kehittäminen luonnollisesti"}, {"hr", "sveučilište razvijanje prirodno"}, {"da", "udvikling universitetet selvfølgelig"}, {"ca", "representació coneixement universitat"}, {"ro", "reprezentare universitate cunoaștere"},
    {"pl", "przedstawienie uniwersytet"}, {"pt", "representação conhecimento universidade"}, {"no", "utvikling universitetet selvfølgelig"}, {"cs", "univerzita odpovědnost představení"},
  };
  for (size_t k = 0; k < sizeof ALL / sizeof *ALL; k++) {
    const Language *language = type_language_of(ALL[k].code);
    CHECK((language->patterns != NULL) == (strcmp(ALL[k].code, "cs") != 0));
    static Language each[sizeof ALL / sizeof *ALL];              // what is remembered of a word goes by where its language lies
    Language asked = *language;
    CFStringRef name = CFStringCreateWithCString(NULL, ALL[k].code, kCFStringEncodingUTF8), words = CFStringCreateWithCString(NULL, ALL[k].words, kCFStringEncodingUTF8);
    asked.patterns = NULL;
    asked.locale = CFLocaleCreate(NULL, name);
    each[k] = asked;
    int32_t n = (int32_t)CFStringGetLength(words);
    uint16_t units[256];
    CFStringGetCharacters(words, CFRangeMake(0, n), units);
    for (int32_t from = 0, to; from < n; from = to + 1) {
      for (to = from; to < n && units[to] != ' ';) to++;
      uint8_t ours[64], own[64];
      uint64_t key = type_text_hash(units + from, to - from);
      if (!language->patterns) CHECK_INT(type_hyphens_in(units + from, to - from, language, key, false, ours, 64), -1);
      int32_t a = type_hyphens_in(units + from, to - from, language, key, true, ours, 64), b = type_hyphens_in(units + from, to - from, &each[k], key, true, own, 64);
      CHECK_INT(a, type_hyphens_in(units + from, to - from, language, key, false, ours, 64));
      bool same = a == b && !memcmp(ours, own, (size_t)a);
      CHECK(same);
      if (!same) {
        printf("%s, word at %d: ours", ALL[k].code, from);
        for (int32_t i = 0; i < a; i++) printf(" %d", ours[i]);
        printf(", not");
        for (int32_t i = 0; i < b; i++) printf(" %d", own[i]);
        printf("\n");
      }
    }
    CFRelease(asked.locale), CFRelease(name), CFRelease(words);
  }
  // Where the system falls short: it leaves a last letter by itself in Polish, and most of a Spanish word whole.
  uint8_t few[8];
  CHECK(type_hyphens_in(u"odpowiedzialność", 16, type_language_of("pl"), 4, true, few, 8) == 4 && few[3] == 12);
  CHECK(type_hyphens_in(u"desarrollo", 10, type_language_of("es"), 5, true, few, 8) == 3 && few[0] == 2 && few[1] == 4 && few[2] == 7);
  // Nothing in a word of digits, in one that is too long for a byte only its first part.
  uint16_t longest[600];
  for (int i = 0; i < 600; i++) longest[i] = (uint16_t)('a' + i % 5);
  uint8_t at[256];
  int32_t n = type_hyphens_in(longest, 600, type_language_of("en"), 1, true, at, 256);
  for (int32_t i = 1; i < n; i++) CHECK(at[i] > at[i - 1]);
  CHECK(type_hyphens_in(u"1234567", 7, type_language_of("en"), 2, true, at, 256) == 0 && type_hyphens_in(u"words", 5, type_language_of("xx"), 3, true, at, 256) == 0);
}

// Chapters asked for all at once get the same words as one after the other.
static void threads(void) {
  enum { CHAPTERS = 16 };
  static Made made[CHAPTERS];
  static const char *const SCRIPTS[] = {"abcdefghijklmnoprstuvw", "абвгдежзийклмн", "אבגדהוזחטיכלמנ", "αβγδεζηθικλ"};
  uint64_t seed = 3;
  for (int k = 0; k < CHAPTERS; k++) {
    made[k] = (Made){0};
    int32_t style = style_of(&made[k], (ReadTextStyle){.size = k % 2 ? 18 : 21, .italic = k % 3 == 0});
    AZA_PUSH(&made[k].styled, ((ReadStyled){0, style}));
    for (int w = 0; w < 1500; w++) {
      CFStringRef letters = CFStringCreateWithCString(NULL, SCRIPTS[w % 40 ? 0 : 1 + w % 3], kCFStringEncodingUTF8);
      for (int i = 0, n = 1 + (int)((seed = seed * 6364136223846793005u + 1442695040888963407u) >> 62); i < n; i++) {
        seed = seed * 6364136223846793005u + 1442695040888963407u;
        AZA_PUSH(&made[k].units, CFStringGetCharacterAtIndex(letters, (CFIndex)((seed >> 33) % (uint64_t)CFStringGetLength(letters))));
      }
      CFRelease(letters);
      AZA_PUSH(&made[k].units, (uint16_t)' ');
      if (w % 100 == 99) ends(&made[k], (ReadParagraph){0});
    }
    done(&made[k]);
  }
  ReadType *t = type_for(FACE_NEW_YORK, "en"), *alone = type_for(FACE_NEW_YORK, "de");
  static const ReadPieces *got[CHAPTERS];
  static _Atomic int wrong;
  dispatch_apply(CHAPTERS, DISPATCH_APPLY_AUTO, ^(size_t k) {
    got[k] = read_pieces(t, &made[k].c);
    AzaArena arena = {0};
    const ReadShaped *s = read_shape(t, &made[k].c, made[k].paragraphs.items[k % 8].span, false, k % 2, 0, 0, NULL, &arena);
    if (s->width <= 0) wrong++;
    uint8_t at[16];
    const uint8_t *places;
    for (int32_t i = 0; i < got[k]->count; i++) if (read_word_hyphens(t, got[k]->pieces[i].word, &places) < 0) wrong++;
    for (int32_t i = 0; i < 32; i++) read_hyphens(t, made[k].c.units + got[k]->pieces[i].start, got[k]->pieces[i].length, read_word(t, got[k]->pieces[i].word)->text, at, 16);
    aza_arena_free(&arena);
  });
  for (int k = 0; k < CHAPTERS; k++) {
    const ReadPieces *one = read_pieces(alone, &made[k].c);
    CHECK_INT(one->count, got[k]->count);
    for (int32_t i = 0; i < one->count; i++) {
      const ReadWord *a = read_word(t, got[k]->pieces[i].word), *b = read_word(alone, one->pieces[i].word);
      const ReadGlyphRun *x, *y;
      const ReadGlyph *p, *q;
      int32_t n = read_word_runs(t, a, &x, &p), l = read_word_runs(alone, b, &y, &q);
      if (a->text != b->text || fabsf(a->width - b->width) > .001f || a->glyph_count != b->glyph_count || n != l) { wrong++; continue; }
      for (int32_t g = 0; g < a->glyph_count; g++) wrong += p[g].glyph != q[g].glyph || fabsf(p[g].x - q[g].x) > .001f;
      for (int32_t r = 0; r < n; r++) wrong += x[r].font != y[r].font || x[r].count != y[r].count;
    }
    aza_snap_drop(one), aza_snap_drop(got[k]);
    drop(&made[k]);
  }
  CHECK_INT(wrong, 0);
  aza_snap_drop(t), aza_snap_drop(alone);
}

// ---- any text at all

static void anything(void) {
  static const char *const LANGUAGES[] = {"en", "ja", "ar"};
  static const uint16_t FROM[][2] = {{0x20, 0x7E}, {0x20, 0x20}, {0xA0, 0x24F}, {0x300, 0x36F}, {0x370, 0x52F}, {0x590, 0x6FF}, {0x900, 0x97F}, {0xE00, 0xE7F}, {0x2000, 0x206F}, {0x20D0, 0x20FF}, {0x2190, 0x21FF}, {0x3000, 0x30FF}, {0x4E00, 0x4E3F},
    {0xAC00, 0xACFF}, {0xD83C, 0xD83E}, {0xDC00, 0xDC3F}, {0xFE00, 0xFE0F}, {0xFF00, 0xFFEF}, {0xFFFC, 0xFFFC}, {0x09, 0x0A}, {0x2028, 0x2029}, {0xE000, 0xE003}};
  uint64_t seed = 5;
  int32_t broken = 0;
  for (int round = 0; round < 1 << 5; round++) {
    ReadType *t = type_for((ReadFace)(round & 1), LANGUAGES[round / 2 % 3]);
    Made m = {0};
    for (int k = 0; k < 4; k++) style_of(&m, (ReadTextStyle){.size = 18, .bold = k == 1, .small_caps = k == 2, .combine = k == 3, .letters = k == 2 ? 1.5f : 0, .upright = round % 7 == 0});
    int32_t pictures = 0;
    for (int p = 0; p < 2; p++) {
      for (int stretch = 0; stretch < 6; stretch++) {
        int32_t style = (int32_t)dice(&seed, 8);
        if (style > 3) style = 0;
        if (!m.styled.count || m.styled.items[m.styled.count - 1].style != style) AZA_PUSH(&m.styled, ((ReadStyled){(int32_t)m.units.count, style}));
        size_t from = dice(&seed, sizeof FROM / sizeof *FROM);
        for (int i = 0, n = 1 + (int)dice(&seed, 12); i < n; i++) {
          if (dice(&seed, 3) == 0) from = dice(&seed, sizeof FROM / sizeof *FROM);
          uint16_t u = (uint16_t)(FROM[from][0] + dice(&seed, (uint64_t)(FROM[from][1] - FROM[from][0]) + 1));
          pictures += u == 0xFFFC;
          AZA_PUSH(&m.units, u);
        }
      }
      ends(&m, (ReadParagraph){.right_to_left = round % 5 == 0});
    }
    const ReadChapter *c = done(&m);
    const ReadPieces *p = read_pieces(t, c);
    for (int32_t k = 0; k < p->count; k++) broken += !(read_word(t, p->pieces[k].word)->width >= 0 && read_word(t, p->pieces[k].word)->width < 1e5f);
    if (broken) printf("words\n");
    AzaArena arena = {0};
    float *room = AZA_PUTS(&arena, float, pictures + 1);
    for (int32_t i = 0; i < pictures; i++) room[i] = 10;
    for (int way = 0; way < 3; way++) {
      const ReadShaped *s = read_shape(t, c, (ReadSpan){0, c->length - 1}, way == 1, way == 2, way ? 40 : 0, 0, room, &arena);
      float along = 0;
      for (int32_t r = 0; r < s->run_count; r++) {
        const ReadShapedRun *run = &s->runs[r];
        broken += fabsf(run->from - along) > .1f || run->span.from < 0 || run->span.to > c->length - 1 || run->span.from > run->span.to;
        along = run->to;
        for (int32_t g = 0; g < run->count; g++) broken += run->units[g] < 0 || run->units[g] >= c->length - 1 || !isfinite(run->glyphs[g].x) || !isfinite(run->glyphs[g].y);
      }
      broken += fabsf(along - s->width) > .1f || !isfinite(s->width);
      if (broken) { printf("way %d width %g along %g\n", way, s->width, along); for (int32_t r = 0; r < s->run_count; r++) printf("  run [%d %d) %g %g n %d right %d turned %d font %d\n", s->runs[r].span.from, s->runs[r].span.to, s->runs[r].from, s->runs[r].to, s->runs[r].count, s->runs[r].right_to_left, s->runs[r].turned, s->runs[r].font); for (int i = 0; i < c->length; i++) printf("%04X:%g ", c->units[i], s->carets[i]); printf("\n"); break; }
      for (int32_t i = 0; i < c->length; i++) broken += !(s->carets[i] > -1 && s->carets[i] < s->width + 1);
    }
    int32_t at[512], count = read_breaks(t, c->units, c->length, at, 512);
    for (int32_t i = 0; i < count; i++) broken += at[i] <= (i ? at[i - 1] : 0) || at[i] >= c->length;
    uint8_t places[8];
    read_hyphens(t, c->units, c->length, (uint64_t)round, places, 8);
    aza_arena_free(&arena);
    aza_snap_drop(p), aza_snap_drop(t);
    drop(&m);
    if (broken) {
      printf("round %d\n", round);
      break;
    }
  }
  CHECK_INT(broken, 0);
}

// ---- a book's own fonts

static void own_fonts(void) {
  AzaBuf plain = {0}, slanted = {0};
  if (!aza_read_file(&plain, "/System/Library/Fonts/Supplemental/Georgia.ttf", NULL) || !aza_read_file(&slanted, "/System/Library/Fonts/Supplemental/Georgia Italic.ttf", NULL)) return;
  book_files[0] = aza_all(&plain), book_files[1] = aza_all(&slanted), book_files[2] = AZA_STR("not a font");
  book_faces[0] = (CssFace){AZA_STR("mine"), false, false, AZA_STR("a.ttf")};
  book_faces[1] = (CssFace){AZA_STR("mine"), false, true, AZA_STR("b.ttf")};
  book_faces[2] = (CssFace){AZA_STR("mine"), true, false, AZA_STR("c.ttf")};
  book_families[0] = AZA_STR("mine"), book_families[1] = AZA_STR("palatino");
  book_face_count = 3;
  ReadEpub *book = aza_snap_new(sizeof *book, NULL);
  ReadSheet *sheet = aza_snap_new(16, NULL);
  int32_t first = -1;
  for (int round = 0; round < 2; round++) {                     // the second time after everything of the first is gone
    ReadLook look = {.face = FACE_ORIGINAL, .size = 18};
    ReadType *t = read_type(book, sheet, &look);
    Made m = {.c.sheet = sheet};
    for (int k = 0; k < 6; k++) {
      style_of(&m, (ReadTextStyle){.italic = k & 1, .bold = k & 2});
      m.styles.items[k].family = k < 4 ? 0 : 1;
    }
    const ReadChapter *c = done(&m);
    static const char *const NAMES[] = {"Georgia", "Georgia-Italic", "Georgia-Bold", "Georgia-BoldItalic", "Palatino-Roman", "Palatino-Italic"};   // its bold can't be read: the system has that family's
    int32_t fonts[6];
    char name[128];
    for (int k = 0; k < 6; k++) CHECK_STR(aza_str(name_of(read_font_ref(t, fonts[k] = read_font(t, c, k)), name)), NAMES[k]);
    CHECK(fonts[0] != fonts[1] && fonts[0] != fonts[4] && read_font(t, c, 0) == fonts[0]);
    if (first >= 0) CHECK(fonts[0] <= first + 8);               // numbers are used again
    first = fonts[0];
    add(&m, "Its own words", 0);
    ends(&m, (ReadParagraph){0});
    const ReadPieces *p = read_pieces(t, done(&m));
    CHECK(p->count == 3 && read_word(t, p->pieces[0].word)->width > 0);
    aza_snap_drop(p);
    aza_snap_drop(t);
    drop(&m);
  }
  book_face_count = 0;
  aza_snap_drop(book), aza_snap_drop(sheet);
  aza_free(&plain), aza_free(&slanted);
}

// ---- the page

static void pages(void) {
  CHECK_STR(aza_str(read_face_key(FACE_NEW_YORK)), "newYork");
  CHECK_STR(aza_str(read_face_name(FACE_TIMES)), "Times");
  CHECK_STR(aza_str(read_face_family(FACE_BODONI)), "Bodoni 72");
  CHECK(!read_face_family(FACE_ROUNDED) && !strcmp(read_face_key(FACE_HELVETICA), "helvetica"));
  static const struct { float w, h, margin, size; bool paged, spread; float measure; ReadGeometry is; } ALL[] = {
    {402, 740, 26, 18, true, true, READ_MEASURE, {402, 740, 350, 52, 1}}, {1200.6f, 800, 40, 18, true, true, READ_MEASURE, {1200, 800, 520, 80, 2}}, {1200, 800, 40, 18, false, true, READ_MEASURE, {1200, 800, 612, 588, 1}},
    {1200, 800, 40, 18, true, false, 0, {1200, 800, 1120, 80, 1}}, {1600, 900, 30, 14, true, true, 30, {1600, 900, 420, 380, 2}}, {100, 50, 60, 18, true, true, READ_MEASURE, {100, 50, 60, 40, 1}},
  };
  for (size_t k = 0; k < sizeof ALL / sizeof *ALL; k++) {
    ReadGeometry g = read_geometry(ALL[k].w, ALL[k].h, ALL[k].margin, ALL[k].size, ALL[k].paged, ALL[k].spread, ALL[k].measure), is = ALL[k].is;
    CHECK(g.width == is.width && g.height == is.height && g.column == is.column && g.gap == is.gap && g.columns == is.columns);
  }
  char name[128];
  CHECK_STR(aza_str(name_of(read_face_font(FACE_ORIGINAL, 20, 400), name)), ".NewYork-Regular");
  CHECK_STR(aza_str(name_of(read_face_font(FACE_GEORGIA, 20, 600), name)), "Georgia-Bold");
  CHECK(read_face_font(FACE_GEORGIA, 20, 600) == read_face_font(FACE_GEORGIA, 20, 600));
  // Every face's hyphen is as wide as it is told to be.
  AzaArena arena = {0};
  for (int face = 0; face < FACE_COUNT; face++) {
    ReadType *t = type_for((ReadFace)face, "en");
    Made m = {0};
    int32_t font = (style_of(&m, (ReadTextStyle){0}), read_font(t, done(&m), 0));
    const ReadShaped *s = read_shape_text(t, u"\u2010", 1, font, false, &arena);
    CHECK(fabsf(s->width - read_metrics(t, font).hyphen) < .02f && s->run_count == 1 && s->runs[0].font == font);
    drop(&m);
    aza_snap_drop(t);
  }
  aza_arena_free(&arena);
}

int main(void) {
  RUN(faces);
  RUN(pages);
  RUN(lines);
  RUN(scripts);
  RUN(rules);
  RUN(from_right);
  RUN(squares);
  RUN(words);
  RUN(hyphens);
  RUN(own_fonts);
  RUN(threads);
  RUN(breaks);
  RUN(anything);
  return DONE();
}
