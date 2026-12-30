// What the letters of a PDF stand for and how wide they are. A font says it in up to six ways, which are asked in turn: a table to Unicode, an encoding with names,
// a CMap of a known name, the numbers of a known collection, the encoding inside the font's own file, and the file's own table of characters.
#include "pdf_inside.h"
#include "base/unicode.h"
#include <CoreText/CoreText.h>
#include <math.h>
#include "names.inc"

enum { MOST_RANGES = 1 << 20, MOST_SPACES = 64, FAR = (int32_t)0x80000000 };
typedef enum { ONE_BYTE, TWO_BYTES, UTF16, UTF8, UTF32, LEGACY, OWN_CODES } Codes;
typedef enum { NO_COLLECTION, JAPAN, CHINA, TAIWAN, KOREA, COLLECTIONS } Collection;

struct PdfFont {
  PdfFonts *all;
  Codes codes;
  bool composite, down;
  Collection collection;
  CFStringEncoding legacy;
  uint8_t set_at;                                               // LEGACY: added to both bytes, for the seven-bit ones
  float above, below;
  float wide, scale;                                            // of a letter nothing is said about; and what a width of 1 is, of the font's size
  float down_wide;                                              // vertical, where nothing is said: how far down the next one is
  PdfPages unicode;                                             // by code; from its own table to Unicode, or found once
  PdfPages asked;                                               // codes already looked for
  PdfPages cids;                                                // OWN_CODES: numbers by code
  PdfPages widths;                                              // by code, or by CID in a composite one: a float's bits, plus one so that 0 says nothing
  PdfPages down_widths;                                         // vertical, by CID
  struct { uint8_t bytes; uint32_t from, to; } spaces[MOST_SPACES];
  int32_t space_count;
  AZA_LIST(uint16_t) strings;                                   // what a code stands for when it's more than one character: how many units, then those
  uint16_t one[2];
  CGPDFDictionaryRef descriptor;
  PdfPages *own_glyphs;                                         // the characters of the font in the file, by glyph
  const uint8_t *glyph_of; CFDataRef glyph_of_data;             // CIDToGIDMap
};

struct PdfFonts {
  AzaArena arena;
  struct { const void *key; PdfFont *font; } *table;            // open addressing, a power of two
  size_t room, count;
  PdfPages *collections[COLLECTIONS], *collection_codes[COLLECTIONS];
  AZA_LIST(CFDataRef) held;
};

PdfFonts *pdf_fonts_new(void) { return AZA_NEW(PdfFonts); }

void pdf_fonts_free(PdfFonts *f) {
  if (!f) return;
  for (size_t k = 0; k < f->room; k++) if (f->table[k].font) free(f->table[k].font->strings.items);
  for (size_t k = 0; k < f->held.count; k++) CFRelease(f->held.items[k]);
  free(f->held.items);
  free(f->table);
  aza_arena_free(&f->arena);
  free(f);
}

static void page_set(PdfFonts *f, PdfPages *p, uint32_t code, uint32_t value) {
  if (code > 0xffff) return;
  if (!p->page[code >> 8]) p->page[code >> 8] = AZA_PUTS(&f->arena, uint32_t, 256);
  p->page[code >> 8][code & 255] = value;
}
static uint32_t bits_of(float wide) { uint32_t b; memcpy(&b, &wide, 4); return b + 1; }
static float float_of(uint32_t bits) { float w; bits--; memcpy(&w, &bits, 4); return w; }

// ---- characters by the names of glyphs --------------------------------------------------------------------------------------------------

static uint32_t listed(AzaStr name) {
  static uint32_t starts[GLYPH_NAMES];
  static dispatch_once_t once;
  dispatch_once(&once, ^{
    uint32_t at = 0;
    for (int32_t k = 0; k < GLYPH_NAMES; k++) { starts[k] = at; while (glyph_names[at] != ' ') at++; at++; }
  });
  int32_t low = 0, high = GLYPH_NAMES;
  while (low < high) {
    int32_t k = (low + high) / 2;
    const char *s = glyph_names + starts[k];
    AzaStr here = {s, (size_t)((k + 1 < GLYPH_NAMES ? starts[k + 1] : sizeof glyph_names - 1) - starts[k]) - 1};
    int order = aza_compare(here, name);
    if (!order) return glyph_values[k];
    if (order < 0) low = k + 1; else high = k;
  }
  return 0;
}

static bool hex_number(AzaStr s, uint32_t *out) {
  uint32_t n = 0;
  if (!s.length || s.length > 6) return false;
  for (size_t k = 0; k < s.length; k++) {
    char c = s.at[k];
    if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F'))) return false;
    n = n * 16 + (uint32_t)(c <= '9' ? c - '0' : c - 'A' + 10);
  }
  *out = n;
  return true;
}
static bool is_character(uint32_t c) { return c && c < 0x110000 && (c < 0xd800 || c > 0xdfff) && c != 0xfffd && c != 0xffff && c != 0xfffe; }

static int32_t put_utf16(uint32_t c, uint16_t *out) {
  if (c < 0x10000) { out[0] = (uint16_t)c; return 1; }
  c -= 0x10000; out[0] = (uint16_t)(0xd800 | c >> 10); out[1] = (uint16_t)(0xdc00 | (c & 0x3ff));
  return 2;
}
// Letters that were set as one: the names and the encodings mean them by themselves.
static int32_t put_parted(uint32_t c, uint16_t *out) {
  static const char *const parts[] = {"ff", "fi", "fl", "ffi", "ffl", "st", "st"};
  if (c < 0xfb00 || c > 0xfb06) return put_utf16(c, out);
  int32_t n = 0;
  for (const char *s = parts[c - 0xfb00]; *s; s++) out[n++] = (uint8_t)*s;
  return n;
}

// "f_i", "one.oldstyle", "uni0141", "u1F600". Up to 16 units; 0: a name that says nothing.
static int32_t named(AzaStr name, bool dingbats, uint16_t out[16]) {
  ptrdiff_t dot = aza_find(name, AZA_STR("."));
  if (dot == 0) return 0;
  if (dot > 0) name = aza_upto(name, (size_t)dot);
  int32_t n = 0;
  while (name.at && name.length && n <= 12) {
    AzaStr part = aza_split(&name, AZA_STR("_"));
    uint32_t c = 0;
    // Dingbats are called a1 to a206, and so is any drawing.
    bool drawn = part.length > 1 && part.at[0] == 'a' && part.at[1] >= '0' && part.at[1] <= '9';
    if (!drawn || dingbats) c = listed(part);
    if (!c && aza_starts(part, AZA_STR("uni")) && part.length >= 7 && part.length % 4 == 3) {
      for (size_t k = 3; k < part.length && n <= 12; k += 4) if (hex_number(aza_upto(aza_from(part, k), 4), &c) && is_character(c)) n += put_utf16(c, out + n);
      continue;
    }
    if (!c && part.length >= 5 && part.at[0] == 'u' && !hex_number(aza_from(part, 1), &c)) c = 0;
    if (is_character(c)) n += put_parted(c, out + n);
  }
  return n;
}

// ---- CMaps ------------------------------------------------------------------------------------------------------------------------------

typedef enum { AT_END, HEX, NUMBER, WORD, NAME, OPEN, CLOSE, OTHER } Kind;
typedef struct { Kind kind; uint8_t hex[64]; int32_t length; uint32_t number; AzaStr word; } Token;
static bool is_white(uint8_t c) { return c == ' ' || c == '\n' || c == '\r' || c == '\t' || c == '\f' || c == 0; }
static bool is_mark(uint8_t c) { return c == '<' || c == '>' || c == '[' || c == ']' || c == '(' || c == ')' || c == '/' || c == '%' || c == '{' || c == '}'; }

static Token next_token(const uint8_t **from, const uint8_t *end) {
  const uint8_t *s = *from;
  Token t = {0};
  for (;;) {
    while (s < end && is_white(*s)) s++;
    if (s < end && *s == '%') { while (s < end && *s != '\n' && *s != '\r') s++; continue; }
    break;
  }
  if (s >= end) { *from = s; return t; }
  const uint8_t *first = s;
  if (*s == '<' && s + 1 < end && s[1] != '<') {
    t.kind = HEX;
    int32_t digits = 0;
    for (s++; s < end && *s != '>'; s++) {
      int d = *s >= '0' && *s <= '9' ? *s - '0' : (*s | 32) >= 'a' && (*s | 32) <= 'f' ? (*s | 32) - 'a' + 10 : -1;
      if (d < 0 || digits >= 128) continue;
      t.hex[digits / 2] = (uint8_t)(digits % 2 ? t.hex[digits / 2] | d : d << 4);
      digits++;
    }
    if (s < end) s++;
    t.length = (digits + 1) / 2;
    for (int32_t k = 0; k < t.length && k < 4; k++) t.number = t.number << 8 | t.hex[k];
  } else if (*s == '[') { t.kind = OPEN; s++; }
  else if (*s == ']') { t.kind = CLOSE; s++; }
  else if (*s == '/') { t.kind = NAME; s++; while (s < end && !is_white(*s) && !is_mark(*s)) s++; t.word = aza_bytes(first + 1, (size_t)(s - first - 1)); }
  else if (is_mark(*s)) { t.kind = OTHER; s++; }
  else {
    while (s < end && !is_white(*s) && !is_mark(*s)) s++;
    t.word = aza_bytes(first, (size_t)(s - first));
    uint64_t n;
    t.kind = aza_uint(t.word, &n) ? NUMBER : WORD;
    if (t.kind == NUMBER) t.number = (uint32_t)(n > UINT32_MAX ? UINT32_MAX : n);
  }
  *from = s;
  return t;
}

// What a code stands for, from UTF-16 as a file has it, `more` on from what it says.
static uint32_t meant(PdfFont *f, const uint8_t *hex, int32_t length, uint32_t more) {
  uint16_t units[32]; int32_t n = 0;
  if (length == 1) units[n++] = hex[0];
  for (int32_t k = 0; k + 1 < length; k += 2) units[n++] = aza_be16(hex + k);
  if (!n) return 0;
  uint32_t c = 0;
  if (pdf_unicode(units, n, &c) == n) return is_character(c + more) ? c + more : 0;
  units[n - 1] = (uint16_t)(units[n - 1] + more);
  if (f->strings.count > 1 << 22) return 0;
  uint32_t at = (uint32_t)f->strings.count;
  AZA_PUSH(&f->strings, (uint16_t)n);
  for (int32_t k = 0; k < n; k++) AZA_PUSH(&f->strings, units[k]);
  return (uint32_t)FAR | at;
}

// Either kind: `unicode` takes what its codes stand for, or `cids` their numbers.
static void read_cmap(PdfFont *f, AzaStr text, PdfPages *unicode, PdfPages *cids) {
  const uint8_t *s = (const uint8_t *)text.at, *end = s + text.length;
  int64_t left = MOST_RANGES;
  Token before = {0};
  for (Token t = next_token(&s, end); t.kind != AT_END && left > 0; before = t, t = next_token(&s, end)) {
    if (t.kind != WORD) {
      if (cids && t.kind == NUMBER && before.kind == NAME && aza_same(before.word, AZA_STR("WMode"))) f->down = t.number == 1;
      continue;
    }
    bool chars = aza_same(t.word, AZA_STR("beginbfchar")), ranges = aza_same(t.word, AZA_STR("beginbfrange"));
    bool cid_chars = aza_same(t.word, AZA_STR("begincidchar")), cid_ranges = aza_same(t.word, AZA_STR("begincidrange"));
    if (aza_same(t.word, AZA_STR("begincodespacerange"))) {
      for (Token a = next_token(&s, end); a.kind == HEX && cids; a = next_token(&s, end)) {
        Token b = next_token(&s, end);
        if (b.kind != HEX) break;
        if (f->space_count < MOST_SPACES && a.length >= 1 && a.length <= 4 && a.length == b.length) {
          f->spaces[f->space_count].bytes = (uint8_t)a.length; f->spaces[f->space_count].from = a.number; f->spaces[f->space_count++].to = b.number;
        }
      }
    } else if (chars || ranges || cid_chars || cid_ranges) {
      for (Token a = next_token(&s, end); a.kind == HEX && left > 0; a = next_token(&s, end)) {
        Token b = a;
        if (ranges || cid_ranges) { b = next_token(&s, end); if (b.kind != HEX) break; }
        Token to = next_token(&s, end);
        if (to.kind == AT_END) break;
        uint32_t last = b.number < 0xffff ? b.number : 0xffff;
        if (to.kind == OPEN) {
          for (uint32_t code = a.number;; code++) {
            Token each = next_token(&s, end);
            left--;
            if (each.kind == CLOSE || each.kind == AT_END) break;
            if (each.kind == HEX && unicode && code <= last && code >= a.number) page_set(f->all, unicode, code, meant(f, each.hex, each.length, 0));
          }
          continue;
        }
        left--;
        for (uint32_t code = a.number; code <= last && left > 0; code++, left--) {
          if (unicode && to.kind == HEX) page_set(f->all, unicode, code, meant(f, to.hex, to.length, code - a.number));
          else if (cids && to.kind == NUMBER) page_set(f->all, cids, code, to.number + (code - a.number) + 1);
        }
      }
    }
  }
}

static CFDataRef stream_bytes(CGPDFStreamRef stream) {
  CGPDFDataFormat format;
  CFDataRef data = CGPDFStreamCopyData(stream, &format);
  if (data && format != CGPDFDataFormatRaw) { CFRelease(data); return NULL; }
  return data;
}
static AzaStr data_str(CFDataRef d) { return aza_bytes(CFDataGetBytePtr(d), (size_t)CFDataGetLength(d)); }

// ---- the collections whose numbers a system font has ------------------------------------------------------------------------------------

static void turn_round(PdfFonts *f, CTFontRef font, PdfPages *by_glyph, PdfPages *by_code) {
  uint16_t codes[256]; CGGlyph glyphs[256];
  // The look-alikes, old radicals and compatible forms, last: they only stand where nothing better does.
  for (int32_t pass = 0; pass < 2; pass++) for (uint32_t page = 0; page < 256; page++) {
    if (page >= 0xd8 && page <= 0xf8) continue;
    bool worse = page == 0x2e || page == 0x2f || page >= 0xf9;
    if (worse != (pass == 1)) continue;
    for (uint32_t k = 0; k < 256; k++) codes[k] = (uint16_t)(page << 8 | k);
    memset(glyphs, 0, sizeof glyphs);
    CTFontGetGlyphsForCharacters(font, codes, glyphs, 256);
    for (uint32_t k = 0; k < 256; k++) {
      if (!glyphs[k] || !is_character(codes[k])) continue;
      if (!pdf_page_of(by_glyph, glyphs[k])) page_set(f, by_glyph, glyphs[k], codes[k]);
      if (by_code) page_set(f, by_code, codes[k], glyphs[k]);
    }
  }
}

// The forms punctuation and small kana take in vertical lines are numbers of their own, which no table of characters knows.
static void add_vertical(PdfFonts *f, CTFontRef font, PdfPages *by_glyph) {
  static const uint16_t turned[] = u"、。，．：；？！「」『』（）［］【】〈〉《》｛｝〔〕ー～〜…‥―—－＝｜→←↑↓ぁぃぅぇぉっゃゅょゎァィゥェォッャュョヮヵヶ";
  CFStringRef text = CFStringCreateWithCharacters(NULL, turned, sizeof turned / 2 - 1);
  const void *keys[] = {kCTFontAttributeName, kCTVerticalFormsAttributeName}, *values[] = {font, kCFBooleanTrue};
  CFDictionaryRef look = CFDictionaryCreate(NULL, keys, values, 2, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
  CFAttributedStringRef all = CFAttributedStringCreate(NULL, text, look);
  CTLineRef line = CTLineCreateWithAttributedString(all);
  CFArrayRef runs = CTLineGetGlyphRuns(line);
  for (CFIndex r = 0; r < CFArrayGetCount(runs); r++) {
    CTRunRef run = CFArrayGetValueAtIndex(runs, r);
    CTFontRef used = CFDictionaryGetValue(CTRunGetAttributes(run), kCTFontAttributeName);
    if (!used || !CFEqual(used, font)) continue;
    for (CFIndex k = 0; k < CTRunGetGlyphCount(run); k++) {
      CGGlyph glyph; CFIndex at;
      CTRunGetGlyphs(run, CFRangeMake(k, 1), &glyph);
      CTRunGetStringIndices(run, CFRangeMake(k, 1), &at);
      if (at >= 0 && at < (CFIndex)(sizeof turned / 2 - 1) && !pdf_page_of(by_glyph, glyph)) page_set(f, by_glyph, glyph, turned[at]);
    }
  }
  CFRelease(line); CFRelease(all); CFRelease(look); CFRelease(text);
}

// Only a font whose glyphs are numbered as the collection is: CFF, by CID, of that collection, all of it.
static bool numbered_as(CTFontRef font, const char *ordering) {
  CFDataRef cff = CTFontCopyTable(font, 'CFF ', kCTFontTableOptionNoOptions);
  if (!cff) return false;
  AzaStr all = aza_upto(data_str(cff), 4096);
  bool is = aza_find(all, aza_str(ordering)) >= 0 && aza_find(all, AZA_STR("Adobe")) >= 0;
  CFRelease(cff);
  return is;
}

static PdfPages *collection(PdfFonts *f, Collection which) {
  static const struct { const char *ordering, *faces[2]; } known[COLLECTIONS] = {
    [JAPAN] = {"Japan1", {"HiraMinProN-W3", "HiraginoSans-W3"}}, [CHINA] = {"GB1", {"HiraginoSansGB-W3"}},
    [KOREA] = {"Korea1", {"AppleSDGothicNeo-Regular"}},         // of Taiwan's no system has one
  };
  if (which == NO_COLLECTION) return NULL;
  if (f->collections[which]) return f->collections[which];
  PdfPages *glyphs = f->collections[which] = AZA_PUT(&f->arena, PdfPages), *codes = f->collection_codes[which] = AZA_PUT(&f->arena, PdfPages);
  bool found = false;
  for (int32_t k = 0; k < 2 && known[which].faces[k] && !found; k++) {
    CFStringRef name = CFStringCreateWithCString(NULL, known[which].faces[k], kCFStringEncodingUTF8);
    CTFontRef font = CTFontCreateWithName(name, 16, NULL);
    CFStringRef got = CTFontCopyPostScriptName(font);
    if (CFEqual(got, name) && numbered_as(font, known[which].ordering)) { turn_round(f, font, glyphs, codes); add_vertical(f, font, glyphs); found = true; }
    CFRelease(got); CFRelease(font); CFRelease(name);
  }
  // Every one of them begins with the letters of a typewriter.
  if (!found) for (uint32_t c = 0x20; c < 0x7f; c++) { page_set(f, glyphs, c - 31, c); page_set(f, codes, c, c - 31); }
  return glyphs;
}

// ---- how wide ---------------------------------------------------------------------------------------------------------------------------

static bool number_at(CGPDFArrayRef a, size_t k, float *out) {
  CGPDFReal n;
  if (!CGPDFArrayGetNumber(a, k, &n) || !isfinite(n)) return false;
  *out = (float)n;
  return true;
}
static float number_of(CGPDFDictionaryRef d, const char *key, float otherwise) {
  CGPDFReal n;
  return d && CGPDFDictionaryGetNumber(d, key, &n) && isfinite(n) ? (float)n : otherwise;
}

static void set_wide(PdfFont *f, PdfPages *to, float first, size_t more, float wide) { page_set(f->all, to, (uint32_t)first + (uint32_t)more, bits_of(wide)); }

static void read_cid_widths(PdfFont *f, CGPDFDictionaryRef own) {
  CGPDFArrayRef w;
  int64_t left = MOST_RANGES;
  f->wide = number_of(own, "DW", 1000);
  if (CGPDFDictionaryGetArray(own, "W", &w)) {
    size_t count = CGPDFArrayGetCount(w);
    for (size_t k = 0; k + 1 < count && left > 0;) {
      float from, to, wide; CGPDFArrayRef each;
      if (!number_at(w, k, &from) || from < 0 || from > 65535) { k++; left--; continue; }
      if (CGPDFArrayGetArray(w, k + 1, &each)) {
        size_t n = CGPDFArrayGetCount(each);
        for (size_t i = 0; i < n && (size_t)from + i < 0x10000; i++, left--) if (number_at(each, i, &wide)) set_wide(f, &f->widths, from, i, wide);
        k += 2;
      } else {
        bool whole = k + 2 < count && number_at(w, k + 1, &to) && number_at(w, k + 2, &wide) && to <= 65535;
        for (size_t i = 0; whole && from + (float)i <= to && left > 0; i++, left--) set_wide(f, &f->widths, from, i, wide);
        k += 3; left--;
      }
    }
  }
  if (!f->down) return;
  f->down_wide = -1000;
  if (CGPDFDictionaryGetArray(own, "DW2", &w)) number_at(w, 1, &f->down_wide);
  if (!CGPDFDictionaryGetArray(own, "W2", &w)) return;
  size_t count = CGPDFArrayGetCount(w);
  for (size_t k = 0; k + 1 < count && left > 0;) {              // each with where it hangs from, too, which only drawing needs
    float from, to, wide; CGPDFArrayRef each;
    if (!number_at(w, k, &from) || from < 0 || from > 65535) { k++; left--; continue; }
    if (CGPDFArrayGetArray(w, k + 1, &each)) {
      size_t n = CGPDFArrayGetCount(each) / 3;
      for (size_t i = 0; i < n && (size_t)from + i < 0x10000; i++, left--) if (number_at(each, i * 3, &wide)) set_wide(f, &f->down_widths, from, i, wide);
      k += 2;
    } else {
      bool whole = k + 2 < count && number_at(w, k + 1, &to) && number_at(w, k + 2, &wide) && to <= 65535;
      for (size_t i = 0; whole && from + (float)i <= to && left > 0; i++, left--) set_wide(f, &f->down_widths, from, i, wide);
      k += 5; left--;
    }
  }
}

// One of the fourteen every reader has to know, or one that forgot to say.
static void ask_the_system(PdfFont *f, const char *base) {
  static const struct { const char *start, *face; } known[] = {
    {"Courier-BoldOblique", "Courier-BoldOblique"}, {"Courier-Bold", "Courier-Bold"}, {"Courier-Oblique", "Courier-Oblique"},
    {"CourierNew", "CourierNewPSMT"}, {"Courier", "Courier"},
    {"Helvetica-BoldOblique", "Helvetica-BoldOblique"}, {"Helvetica-Bold", "Helvetica-Bold"}, {"Helvetica-Oblique", "Helvetica-Oblique"}, {"Helvetica", "Helvetica"},
    {"Arial,BoldItalic", "Arial-BoldItalicMT"}, {"Arial,Bold", "Arial-BoldMT"}, {"Arial,Italic", "Arial-ItalicMT"},
    {"Arial-Bold", "Arial-BoldMT"}, {"Arial-Italic", "Arial-ItalicMT"}, {"Arial", "ArialMT"},
    {"Times-BoldItalic", "TimesNewRomanPS-BoldItalicMT"}, {"Times-Bold", "TimesNewRomanPS-BoldMT"}, {"Times-Italic", "TimesNewRomanPS-ItalicMT"}, {"Times", "TimesNewRomanPSMT"},
    {"Symbol", "Symbol"}, {"ZapfDingbats", "ZapfDingbatsITC"},
  };
  // Never by a name a file made up: looking for one that isn't here may ask the network.
  uint32_t flags = (uint32_t)number_of(f->descriptor, "Flags", 0);
  const char *face = flags & 1 ? "Courier" : flags & 2 ? "TimesNewRomanPSMT" : "Helvetica";
  for (size_t k = 0; k < sizeof known / sizeof *known; k++) if (aza_starts(aza_str(base), aza_str(known[k].start))) { face = known[k].face; break; }
  CFStringRef name = CFStringCreateWithCString(NULL, face, kCFStringEncodingUTF8);
  CTFontRef font = CTFontCreateWithName(name, 1000, NULL);
  CFRelease(name);
  f->above = (float)CTFontGetAscent(font); f->below = (float)CTFontGetDescent(font);
  for (uint32_t code = 0; code < 256; code++) {
    uint32_t c = pdf_page_of(&f->unicode, code), is; uint16_t one[2];
    if (!c || pdf_page_of(&f->widths, code)) continue;
    // Letters set as one are about as wide as they are side by side.
    const uint16_t *units = c & (uint32_t)FAR ? f->strings.items + (c & ~(uint32_t)FAR) + 1 : one;
    int32_t n = c & (uint32_t)FAR ? units[-1] : put_utf16(c, one); double wide = 0;
    for (int32_t k = 0, of; k < n; k += of) {
      CGGlyph glyphs[2] = {0}; CGSize each = {0};
      of = pdf_unicode(units + k, n - k, &is);
      CTFontGetGlyphsForCharacters(font, units + k, glyphs, of);
      CTFontGetAdvancesForGlyphs(font, kCTFontOrientationHorizontal, glyphs, &each, 1);
      if (glyphs[0]) wide += each.width;                        // one the font lacks is not drawn, and moves nothing
    }
    page_set(f->all, &f->widths, code, bits_of((float)wide));
  }
  CFRelease(font);
}

// ---- the encoding inside the file of a font ---------------------------------------------------------------------------------------------

static void set_name(PdfFont *f, uint32_t code, AzaStr name, bool dingbats) {
  uint16_t units[16];
  int32_t n = named(name, dingbats, units);
  if (!n) { page_set(f->all, &f->unicode, code, 0); return; }
  uint8_t bytes[32];
  for (int32_t k = 0; k < n; k++) aza_put_be16(bytes + k * 2, units[k]);
  page_set(f->all, &f->unicode, code, meant(f, bytes, n * 2, 0));
}

// Type 1: "dup 65 /A put", in the part that isn't enciphered.
static bool read_type1_encoding(PdfFont *f, AzaStr file) {
  ptrdiff_t at = aza_find(file, AZA_STR("/Encoding"));
  if (at < 0) return false;
  AzaStr rest = aza_from(file, (size_t)at + 9);
  ptrdiff_t to = aza_find(rest, AZA_STR("eexec"));
  if (to >= 0) rest = aza_upto(rest, (size_t)to);
  const uint8_t *s = (const uint8_t *)rest.at, *end = s + rest.length;
  Token a = next_token(&s, end), b = {0}, c = {0};
  if (a.kind == WORD && aza_same(a.word, AZA_STR("StandardEncoding"))) return false;
  bool any = false;
  for (Token t = next_token(&s, end); t.kind != AT_END; t = next_token(&s, end)) {
    if (t.kind == WORD && any && (aza_same(t.word, AZA_STR("def")) || aza_same(t.word, AZA_STR("readonly")))) break;
    if (t.kind == WORD && aza_same(t.word, AZA_STR("put")) && b.kind == NUMBER && c.kind == NAME && b.number < 256) { set_name(f, b.number, c.word, false); any = true; }
    b = c; c = t;
  }
  return any;
}

typedef struct { const uint8_t *at; size_t length; } Bytes;
static uint32_t big(Bytes b, size_t at, uint32_t size) { uint32_t n = 0; for (uint32_t k = 0; k < size; k++) n = n << 8 | (at + k < b.length ? b.at[at + k] : 0); return n; }
// Where an index of a CFF ends, and one of what is in it.
static size_t index_end(Bytes b, size_t at, uint32_t want, Bytes *one, uint32_t *count) {
  uint32_t n = big(b, at, 2), size = at + 2 < b.length ? b.at[at + 2] : 0;
  *count = n;
  if (one) *one = (Bytes){0};
  if (!n) return at + 2;
  if (size < 1 || size > 4) return b.length;
  size_t data = at + 3 + (size_t)(n + 1) * size - 1;
  if (one && want < n) {
    size_t from = data + big(b, at + 3 + (size_t)want * size, size), to = data + big(b, at + 3 + (size_t)(want + 1) * size, size);
    if (from <= to && to <= b.length) *one = (Bytes){b.at + from, to - from};
  }
  size_t end = data + big(b, at + 3 + (size_t)n * size, size);
  return end < b.length ? end : b.length;
}

// CFF: which glyph a code is. What a glyph is called Core Graphics says.
static bool read_cff_encoding(PdfFont *f, CFDataRef file) {
  Bytes b = {CFDataGetBytePtr(file), (size_t)CFDataGetLength(file)}, top;
  uint32_t n;
  if (b.length < 4) return false;
  size_t at = index_end(b, b.at[2], 0, NULL, &n);
  index_end(b, at, 0, &top, &n);
  uint32_t encoding = 0; int64_t number = 0;
  for (size_t k = 0; k < top.length;) {
    uint8_t c = top.at[k];
    if (c == 28) { number = (int16_t)big(top, k + 1, 2); k += 3; }
    else if (c == 29) { number = (int32_t)big(top, k + 1, 4); k += 5; }
    else if (c == 30) { k++; while (k < top.length && (top.at[k] & 15) != 15 && top.at[k] >> 4 != 15) k++; k++; }
    else if (c >= 32 && c <= 246) { number = c - 139; k++; }
    else if (c >= 247 && c <= 250) { number = (c - 247) * 256 + (int64_t)big(top, k + 1, 1) + 108; k += 2; }
    else if (c >= 251 && c <= 254) { number = -(c - 251) * 256 - (int64_t)big(top, k + 1, 1) - 108; k += 2; }
    else if (c == 12) k += 2;
    else { if (c == 16 && number >= 0) encoding = (uint32_t)number; k++; }
  }
  if (encoding < 2 || encoding >= b.length) return false;
  CGDataProviderRef from = CGDataProviderCreateWithCFData(file);
  CGFontRef font = CGFontCreateWithDataProvider(from);
  CGDataProviderRelease(from);
  if (!font) return false;
  uint8_t kind = b.at[encoding] & 127;
  uint32_t count = big(b, encoding + 1, 1), glyph = 1;
  bool any = false;
  for (uint32_t k = 0; k < count; k++) {
    uint32_t code = big(b, encoding + 2 + (kind ? k * 2 : k), 1), more = kind ? big(b, encoding + 3 + k * 2, 1) : 0;
    for (uint32_t i = 0; i <= more; i++, glyph++) {
      CFStringRef name = code + i < 256 ? CGFontCopyGlyphNameForGlyph(font, (CGGlyph)glyph) : NULL;
      char text[128];
      if (name && CFStringGetCString(name, text, sizeof text, kCFStringEncodingUTF8)) { set_name(f, code + i, aza_str(text), false); any = true; }
      if (name) CFRelease(name);
    }
  }
  CGFontRelease(font);
  return any;
}

static CFDataRef font_file(PdfFont *f, const char *key) {
  CGPDFStreamRef stream;
  return f->descriptor && CGPDFDictionaryGetStream(f->descriptor, key, &stream) ? stream_bytes(stream) : NULL;
}

// The characters the font in the file says its glyphs are.
static uint32_t by_own_glyph(PdfFont *f, uint32_t cid) {
  if (!f->own_glyphs) {
    f->own_glyphs = AZA_PUT(&f->all->arena, PdfPages);
    CFDataRef file = font_file(f, "FontFile2");
    if (!file) file = font_file(f, "FontFile3");
    CTFontDescriptorRef about = file ? CTFontManagerCreateFontDescriptorFromData(file) : NULL;
    if (about) {
      CTFontRef font = CTFontCreateWithFontDescriptor(about, 16, NULL);
      turn_round(f->all, font, f->own_glyphs, NULL);
      CFRelease(font); CFRelease(about);
    }
    if (file) CFRelease(file);
  }
  if (f->glyph_of) cid = (size_t)cid * 2 + 1 < data_str(f->glyph_of_data).length ? aza_be16(f->glyph_of + cid * 2) : 0;
  return cid ? pdf_page_of(f->own_glyphs, cid) : 0;
}

// ---- opening one ------------------------------------------------------------------------------------------------------------------------

static void add_codes(PdfFont *f, const uint16_t codes[256]) {
  for (uint32_t k = 0; k < 256; k++) {
    if (!codes[k]) { page_set(f->all, &f->unicode, k, 0); continue; }
    uint16_t units[4]; uint8_t bytes[8];
    int32_t n = put_parted(codes[k], units);
    for (int32_t i = 0; i < n; i++) aza_put_be16(bytes + i * 2, units[i]);
    page_set(f->all, &f->unicode, k, meant(f, bytes, n * 2, 0));
  }
}

static bool base_encoding(PdfFont *f, const char *name) {
  if (!strcmp(name, "WinAnsiEncoding")) add_codes(f, win_codes);
  else if (!strcmp(name, "MacRomanEncoding")) add_codes(f, mac_codes);
  else if (!strcmp(name, "MacExpertEncoding")) add_codes(f, expert_codes);
  else if (!strcmp(name, "StandardEncoding")) add_codes(f, standard_codes);
  else return false;
  return true;
}

static void open_simple(PdfFont *f, CGPDFDictionaryRef d, const char *base, bool type3) {
  AzaStr plain_name = aza_str(base);
  if (plain_name.length > 7 && base[6] == '+') plain_name = aza_from(plain_name, 7);
  bool dingbats = aza_find(plain_name, AZA_STR("Dingbats")) >= 0, symbol = aza_starts(plain_name, AZA_STR("Symbol"));
  uint32_t flags = (uint32_t)number_of(f->descriptor, "Flags", 0);
  CGPDFObjectRef said = NULL; const char *name = NULL; CGPDFDictionaryRef own = NULL;
  if (CGPDFDictionaryGetObject(d, "Encoding", &said) && !CGPDFObjectGetValue(said, kCGPDFObjectTypeName, &name)) CGPDFObjectGetValue(said, kCGPDFObjectTypeDictionary, &own);
  if (own) CGPDFDictionaryGetName(own, "BaseEncoding", &name);
  if (!(name && base_encoding(f, name))) {
    bool found = false;
    CFDataRef file = font_file(f, "FontFile");
    if (file) { found = read_type1_encoding(f, data_str(file)); CFRelease(file); }
    if (!found && !file && (file = font_file(f, "FontFile3"))) {
      add_codes(f, standard_codes);
      found = read_cff_encoding(f, file);
      CFRelease(file);
    }
    const char *kind = NULL;
    CGPDFDictionaryGetName(d, "Subtype", &kind);
    bool truetype = kind && !strcmp(kind, "TrueType");
    if (!found && !type3) add_codes(f, dingbats ? dingbat_codes : symbol ? symbol_codes : truetype && (flags & 4) ? mac_codes : truetype ? win_codes : standard_codes);
  }
  CGPDFArrayRef changes;
  if (own && CGPDFDictionaryGetArray(own, "Differences", &changes)) {
    CGPDFInteger code = 0; size_t count = CGPDFArrayGetCount(changes);
    for (size_t k = 0; k < count && k < 1 << 12; k++) {
      if (CGPDFArrayGetInteger(changes, k, &code)) continue;
      if (CGPDFArrayGetName(changes, k, &name) && code >= 0 && code < 256) set_name(f, (uint32_t)code, aza_str(name), dingbats);
      code++;
    }
  }
  CGPDFArrayRef widths;
  f->wide = number_of(f->descriptor, "MissingWidth", 0);
  if (CGPDFDictionaryGetArray(d, "Widths", &widths)) {
    float first = number_of(d, "FirstChar", 0), wide;
    size_t count = CGPDFArrayGetCount(widths);
    for (size_t k = 0; k < count && k < 256; k++) if (number_at(widths, k, &wide) && first >= 0 && first + (float)k < 256) set_wide(f, &f->widths, first, k, wide);
  } else if (!type3) ask_the_system(f, plain_name.at);       // before its table to Unicode: how wide a letter is goes by what is drawn
}

// What a CMap is that a file only names.
static void known_cmap(PdfFont *f, const char *text) {
  enum { SJIS = kCFStringEncodingDOSJapanese, EUC_JP = kCFStringEncodingEUC_JP, GB = kCFStringEncodingGB_18030_2000, BIG5 = kCFStringEncodingDOSChineseTrad,
         HKSCS = kCFStringEncodingBig5_HKSCS_1999, EUC_TW = kCFStringEncodingEUC_TW, UHC = kCFStringEncodingDOSKorean };
  static const struct { const char *start; Codes codes; CFStringEncoding legacy; uint8_t set_at; Collection of; } known[] = {
    {"Identity", TWO_BYTES, 0, 0, NO_COLLECTION},
    {"83pv-RKSJ", LEGACY, SJIS, 0, JAPAN}, {"90ms-RKSJ", LEGACY, SJIS, 0, JAPAN}, {"90msp-RKSJ", LEGACY, SJIS, 0, JAPAN}, {"90pv-RKSJ", LEGACY, SJIS, 0, JAPAN},
    {"Add-RKSJ", LEGACY, SJIS, 0, JAPAN}, {"Ext-RKSJ", LEGACY, SJIS, 0, JAPAN},
    {"GBK2K", LEGACY, GB, 0, CHINA}, {"GBK", LEGACY, GB, 0, CHINA}, {"GB-EUC", LEGACY, GB, 0, CHINA}, {"GBpc-EUC", LEGACY, GB, 0, CHINA},
    {"GB-H", LEGACY, GB, 0x80, CHINA}, {"GB-V", LEGACY, GB, 0x80, CHINA},
    {"HKscs-B5", LEGACY, HKSCS, 0, TAIWAN}, {"B5pc", LEGACY, BIG5, 0, TAIWAN}, {"ETen", LEGACY, BIG5, 0, TAIWAN}, {"CNS-EUC", LEGACY, EUC_TW, 0, TAIWAN},
    {"KSC-H", LEGACY, UHC, 0x80, KOREA}, {"KSC-V", LEGACY, UHC, 0x80, KOREA}, {"KSC", LEGACY, UHC, 0, KOREA},
    {"UniJIS", UTF16, 0, 0, JAPAN}, {"UniGB", UTF16, 0, 0, CHINA}, {"UniCNS", UTF16, 0, 0, TAIWAN}, {"UniKS", UTF16, 0, 0, KOREA},
    {"EUC-", LEGACY, EUC_JP, 0, JAPAN}, {"H", LEGACY, EUC_JP, 0x80, JAPAN}, {"V", LEGACY, EUC_JP, 0x80, JAPAN},
  };
  AzaStr name = aza_str(text);
  f->codes = TWO_BYTES;
  f->down = aza_same(name, AZA_STR("V")) || aza_ends(name, AZA_STR("-V"));
  for (size_t k = 0; k < sizeof known / sizeof *known; k++) if (aza_starts(name, aza_str(known[k].start))) {
    f->codes = known[k].codes; f->legacy = known[k].legacy; f->set_at = known[k].set_at;
    if (known[k].of) f->collection = known[k].of;
    break;
  }
  if (f->codes == UTF16 && aza_find(name, AZA_STR("UTF8")) >= 0) f->codes = UTF8;
  if (f->codes == UTF16 && aza_find(name, AZA_STR("UTF32")) >= 0) f->codes = UTF32;
}

static void open_composite(PdfFont *f, CGPDFDictionaryRef d, CGPDFDictionaryRef own) {
  CGPDFDictionaryRef system; CGPDFStringRef ordering;
  if (own && CGPDFDictionaryGetDictionary(own, "CIDSystemInfo", &system) && CGPDFDictionaryGetString(system, "Ordering", &ordering)) {
    AzaStr o = aza_bytes(CGPDFStringGetBytePtr(ordering), CGPDFStringGetLength(ordering));
    f->collection = aza_starts(o, AZA_STR("Japan")) ? JAPAN : aza_starts(o, AZA_STR("GB")) ? CHINA : aza_starts(o, AZA_STR("CNS")) ? TAIWAN : aza_starts(o, AZA_STR("Korea")) ||
        aza_starts(o, AZA_STR("KR")) ? KOREA : NO_COLLECTION;
  }
  const char *name; CGPDFStreamRef stream;
  f->codes = TWO_BYTES;
  if (CGPDFDictionaryGetName(d, "Encoding", &name)) known_cmap(f, name);
  else if (CGPDFDictionaryGetStream(d, "Encoding", &stream)) {
    CFDataRef data = stream_bytes(stream);
    if (data) { read_cmap(f, data_str(data), NULL, &f->cids); CFRelease(data); }
    if (f->space_count) f->codes = OWN_CODES;
    CGPDFInteger mode;
    if (CGPDFDictionaryGetInteger(CGPDFStreamGetDictionary(stream), "WMode", &mode)) f->down = mode == 1;
  }
  if (!own) { f->wide = 1000; return; }
  read_cid_widths(f, own);
  if (CGPDFDictionaryGetStream(own, "CIDToGIDMap", &stream) && (f->glyph_of_data = stream_bytes(stream))) {
    AZA_PUSH(&f->all->held, f->glyph_of_data);
    f->glyph_of = CFDataGetBytePtr(f->glyph_of_data);
  }
}

static PdfFont *open_font(PdfFonts *all, CGPDFDictionaryRef d) {
  PdfFont *f = AZA_PUT(&all->arena, PdfFont);
  *f = (PdfFont){.all = all, .scale = .001f, .above = 0, .below = 0};
  const char *kind = "", *base = "";
  CGPDFDictionaryGetName(d, "Subtype", &kind);
  CGPDFDictionaryGetName(d, "BaseFont", &base);
  CGPDFArrayRef under; CGPDFDictionaryRef own = NULL;
  f->composite = !strcmp(kind, "Type0");
  if (f->composite && CGPDFDictionaryGetArray(d, "DescendantFonts", &under)) CGPDFArrayGetDictionary(under, 0, &own);
  CGPDFDictionaryGetDictionary(own ? own : d, "FontDescriptor", &f->descriptor);
  bool type3 = !strcmp(kind, "Type3");
  if (f->composite) open_composite(f, d, own); else open_simple(f, d, base, type3);
  CGPDFStreamRef stream;
  if (CGPDFDictionaryGetStream(d, "ToUnicode", &stream)) {
    CFDataRef data = stream_bytes(stream);
    PdfPages said = {0};
    if (data) { read_cmap(f, data_str(data), &said, NULL); CFRelease(data); }
    for (uint32_t page = 0; page < 256; page++) if (said.page[page]) for (uint32_t k = 0; k < 256; k++) if (said.page[page][k]) page_set(all, &f->unicode, page << 8 | k,
        said.page[page][k]);
  }
  if (f->descriptor) {
    float up = number_of(f->descriptor, "Ascent", 0), down = fabsf(number_of(f->descriptor, "Descent", 0));
    if (up > 0) f->above = up;
    if (down > 0) f->below = down;
  }
  if (type3) {
    CGPDFArrayRef m, box; float a = .001f, up = .001f, low = 0, high = 0;
    if (CGPDFDictionaryGetArray(d, "FontMatrix", &m)) { number_at(m, 0, &a); number_at(m, 3, &up); }
    f->scale = fabsf(a);
    if (CGPDFDictionaryGetArray(d, "FontBBox", &box)) { number_at(box, 1, &low); number_at(box, 3, &high); }
    f->above = high * fabsf(up) * 1000; f->below = -low * fabsf(up) * 1000;
  }
  // What a font says of its heights is often nonsense. A line's box shouldn't reach into the next one.
  f->above = f->above < 400 || f->above > 1600 ? .78f : read_least(f->above / 1000, .92f);
  f->below = f->below < 40 || f->below > 800 ? .22f : read_least(f->below / 1000, .28f);
  return f;
}

PdfFont *pdf_font(PdfFonts *all, CGPDFDictionaryRef d) {
  if (!d) return NULL;
  if (all->count * 2 >= all->room) {
    size_t room = all->room ? all->room * 2 : 64;
    typeof(all->table) table = aza_alloc_many(room, sizeof *table);
    for (size_t k = 0; k < all->room; k++) if (all->table[k].font) {
      size_t at = ((uintptr_t)all->table[k].key >> 4) * 0x9e3779b97f4a7c15u >> 20 & (room - 1);
      while (table[at].font) at = (at + 1) & (room - 1);
      table[at] = all->table[k];
    }
    free(all->table); all->table = table; all->room = room;
  }
  size_t at = ((uintptr_t)d >> 4) * 0x9e3779b97f4a7c15u >> 20 & (all->room - 1);
  for (; all->table[at].font; at = (at + 1) & (all->room - 1)) if (all->table[at].key == d) return all->table[at].font;
  all->table[at].key = d; all->count++;
  return all->table[at].font = open_font(all, d);
}

bool pdf_font_down(const PdfFont *f) { return f->down; }
void pdf_font_heights(const PdfFont *f, float *above, float *below) { *above = f->above; *below = f->below; }

// ---- reading letters --------------------------------------------------------------------------------------------------------------------

int32_t pdf_unicode(const uint16_t *units, int32_t count, uint32_t *c) {
  if (count > 1 && (units[0] & 0xfc00) == 0xd800 && (units[1] & 0xfc00) == 0xdc00) { *c = 0x10000 + ((uint32_t)(units[0] & 0x3ff) << 10 | (units[1] & 0x3ff)); return 2; }
  *c = units[0];
  return count > 0;
}

static int32_t code_length(const PdfFont *f, const uint8_t *at, size_t left, uint32_t *code) {
  int32_t n = 1;
  switch (f->codes) {
    case ONE_BYTE: break;
    case TWO_BYTES: n = 2; break;
    case UTF16: n = left >= 4 && (at[0] & 0xfc) == 0xd8 ? 4 : 2; break;
    case UTF32: n = 4; break;
    case UTF8: {
      AzaStr s = aza_bytes(at, left);
      *code = aza_take_char(&s);
      return (int32_t)(left - s.length);
    }
    case LEGACY:
      if (f->set_at) n = 2;
      else if (f->legacy == kCFStringEncodingDOSJapanese) n = (at[0] >= 0x81 && at[0] <= 0x9f) || at[0] >= 0xe0 ? 2 : 1;
      else if (f->legacy == kCFStringEncodingEUC_TW && at[0] == 0x8e) n = 4;
      else if (f->legacy == kCFStringEncodingEUC_JP && at[0] == 0x8f) n = 3;
      else if (at[0] >= 0x81) n = f->legacy == kCFStringEncodingGB_18030_2000 && left > 1 && at[1] >= '0' && at[1] <= '9' ? 4 : 2;
      break;
    case OWN_CODES: {
      uint32_t so_far = 0;
      for (int32_t k = 0; k < 4 && (size_t)k < left; k++) {
        so_far = so_far << 8 | at[k];
        for (int32_t r = 0; r < f->space_count; r++) {
          if (f->spaces[r].bytes != k + 1) continue;
          bool in = true;   // each byte in its own range
          for (int32_t b = 0; b <= k; b++) { uint8_t c = (uint8_t)(so_far >> b * 8); in &= c >= (uint8_t)(f->spaces[r].from >> b * 8) && c <= (uint8_t)(f->spaces[r].to >> b * 8); }
          if (in) { *code = so_far; return k + 1; }
        }
      }
      n = f->spaces[0].bytes;
      break;
    }
  }
  if ((size_t)n > left) n = (int32_t)left;
  *code = 0;
  for (int32_t k = 0; k < n; k++) *code = *code << 8 | at[k];
  return n;
}

// What a code of a composite font stands for when its own table doesn't say.
static uint32_t look_for(PdfFont *f, const uint8_t *at, int32_t bytes, uint32_t code, uint32_t cid) {
  uint32_t c = 0;
  if (f->codes == UTF8 || f->codes == UTF32) c = code;
  else if (f->codes == UTF16) { uint16_t units[2] = {bytes >= 2 ? aza_be16(at) : at[0], bytes == 4 ? aza_be16(at + 2) : 0}; pdf_unicode(units, bytes / 2, &c); }
  else if (f->codes == LEGACY) {
    uint8_t raw[4];
    for (int32_t k = 0; k < bytes; k++) raw[k] = at[k] | f->set_at;
    CFStringRef s = CFStringCreateWithBytes(NULL, raw, bytes, f->legacy, false);
    if (s) {
      uint16_t units[2] = {0}; CFIndex n = CFStringGetLength(s);
      if (n > 0 && n <= 2) { CFStringGetCharacters(s, CFRangeMake(0, n), units); pdf_unicode(units, (int32_t)n, &c); }
      CFRelease(s);
    }
  } else if (f->collection) { PdfPages *by = collection(f->all, f->collection); c = pdf_page_of(by, cid); }
  if (!is_character(c) && (f->codes == TWO_BYTES || f->codes == OWN_CODES)) c = by_own_glyph(f, cid);
  return is_character(c) ? c : 0;
}

int32_t pdf_letter(PdfFont *f, const uint8_t *at, size_t left, uint32_t *code, PdfLetter *out) {
  int32_t bytes = code_length(f, at, left, code);
  *out = (PdfLetter){0};
  uint32_t c = pdf_page_of(&f->unicode, *code), cid = *code;
  if (f->composite) {
    if (f->codes == OWN_CODES) { cid = pdf_page_of(&f->cids, *code); if (cid) cid--; }
    if (!c) {
      bool kept = *code < 0x10000, known = kept && pdf_page_of(&f->asked, *code);
      if (!known) c = look_for(f, at, bytes, *code, cid);
      if (kept && !known) { page_set(f->all, &f->asked, *code, 1); page_set(f->all, &f->unicode, *code, c); }
    }
    if (f->codes != TWO_BYTES && f->codes != OWN_CODES) {
      collection(f->all, f->collection);
      cid = f->collection && c && !(c & (uint32_t)FAR) ? pdf_page_of(f->all->collection_codes[f->collection], c) : 0;
    }
  }
  if (c & (uint32_t)FAR) { size_t from = c & ~(uint32_t)FAR; out->count = f->strings.items[from]; out->units = f->strings.items + from + 1; }
  else if (c) { out->count = put_utf16(c, f->one); out->units = f->one; }
  uint32_t wide = pdf_page_of(f->down ? &f->down_widths : &f->widths, cid);
  out->wide = (wide ? float_of(wide) : f->down ? f->down_wide : f->wide) * (f->down ? -f->scale : f->scale);
  return bytes;
}
