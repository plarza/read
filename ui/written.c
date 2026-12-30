// A few lines in one of the typefaces a book can be set in: its contents, what was marked in it, what was found. Core Text breaks and shapes them once; from then on
// they are glyphs already placed.
#define Rect MacRect
#include <CoreText/CoreText.h>
#undef Rect
#include "app.h"

// ---- lines, set once

typedef struct { CTFontRef font; int from, count; bool lit; } Run;
typedef struct { float x, wide, lit_from, lit_to; int from, count; } Line;   // its runs
typedef struct { uint64_t key; uint32_t used; int lines; float base; Run *runs; AzGlyph *glyphs; Line line[]; } Set;
enum { SETS = 1024 };
static Set *sets[SETS];                                       // eight places for each: the one longest unused makes room
static uint32_t turn;

static uint64_t mixed(uint64_t h, uint64_t v) { return (h ^ v) * 0x9e3779b97f4a7c15u ^ h >> 29; }
static uint64_t bits(float f) {
  uint32_t b;
  memcpy(&b, &f, 4);
  return b;
}
static CFIndex units_before(const char *s, int bytes) {       // as Core Text counts
  CFIndex n = 0;
  for (int i = 0; i < bytes; i++) n += ((uint8_t)s[i] & 0xc0) != 0x80, n += (uint8_t)s[i] >= 0xf0;
  return n;
}

static int lines_in(CTTypesetterRef setter, CFIndex all, float w, int most) {   // most + 1: more than that
  int n = 0;
  for (CFIndex from = 0; from < all && n <= most; n++) {
    CFIndex next = CTTypesetterSuggestLineBreak(setter, from, w);
    from += next > 0 ? next : 1;
  }
  return n;
}
static bool may_go(UniChar c) { return c <= ' ' || c == '.' || c == ',' || c == ';' || c == ':' || c == '-' || c == 0xa0 || (c >= 0x2013 && c <= 0x2015) || c == 0x2026; }   // before an …
// The last line of several, with more after it: it ends after a word, unless that would leave half of it empty. NULL: it would.
static CTLineRef cut_at_word(CTTypesetterRef setter, CFAttributedStringRef a, CFAttributedStringRef end, double dots, CFIndex from, float w) {
  CFIndex n = CTTypesetterSuggestLineBreak(setter, from, w - dots);
  CFStringRef words = CFAttributedStringGetString(a);
  while (n > 0 && may_go(CFStringGetCharacterAtIndex(words, from + n - 1))) n--;
  if (n <= 0) return NULL;
  CFAttributedStringRef part = CFAttributedStringCreateWithSubstring(NULL, a, CFRangeMake(from, n));
  CFMutableAttributedStringRef whole = CFAttributedStringCreateMutableCopy(NULL, 0, part);
  CFAttributedStringReplaceAttributedString(whole, CFRangeMake(n, 0), end);
  CTLineRef line = CTLineCreateWithAttributedString(whole);
  CFRelease(part), CFRelease(whole);
  double wide = CTLineGetTypographicBounds(line, NULL, NULL, NULL);
  if (wide >= w * .5 && wide <= w + .5) return line;
  CFRelease(line);
  return NULL;
}
static Set *set_lines(const char *text, size_t bytes, float room, const Written *how, float weight) {
  float w = room;
  CTFontRef font = read_face_font(how->face, how->size, weight);
  CFStringRef words = CFStringCreateWithBytes(NULL, (const uint8_t *)text, (CFIndex)bytes, kCFStringEncodingUTF8, false);
  if (!words) words = CFStringCreateWithCString(NULL, "", kCFStringEncodingUTF8);
  CFMutableAttributedStringRef a = CFAttributedStringCreateMutable(NULL, 0);
  CFAttributedStringReplaceString(a, CFRangeMake(0, 0), words);
  CFIndex all = CFStringGetLength(words), from = 0, lit = 0, lit_end = 0;
  CFAttributedStringSetAttribute(a, CFRangeMake(0, all), kCTFontAttributeName, font);
  if (how->to > how->from && (size_t)how->to <= bytes) {
    lit = units_before(text, how->from), lit_end = units_before(text, how->to);
    lit_end = lit_end > all ? all : lit_end;
    if (lit_end > lit) CFAttributedStringSetAttribute(a, CFRangeMake(lit, lit_end - lit), CFSTR("lit"), kCFBooleanTrue);   // so that a run ends there
  }
  CTTypesetterRef setter = CTTypesetterCreateWithAttributedString(a);
  CTLineRef lines[64];
  int count = 0, most = how->lines < 1 ? 1 : how->lines > 64 ? 64 : how->lines;
  CFIndex runs = 0, glyphs = 0;
  if (how->even && most > 1) {                                // as narrow as they can be without taking another line
    int need = lines_in(setter, all, w, most);
    float least = w * .5f, enough = w;
    for (int i = 0; i < 6 && need > 1 && need <= most; i++) {
      float middle = (least + enough) / 2;
      if (lines_in(setter, all, middle, most) > need) least = middle;
      else enough = middle;
    }
    w = enough;
  }
  while (from < all && count < most) {
    CFIndex n = CTTypesetterSuggestLineBreak(setter, from, w);
    CFIndex next = from + (n > 0 ? n : 1);
    if (count == most - 1 && next < all) {
      CTLineRef rest = CTTypesetterCreateLine(setter, CFRangeMake(from, all - from));
      CFStringRef dots = CFSTR("\u2026");
      const void *k[] = {kCTFontAttributeName, CFSTR("lit")}, *v[] = {font, kCFBooleanTrue};   // cut off within what is marked, … is marked too
      CFDictionaryRef as = CFDictionaryCreate(NULL, k, v, lit_end == all && lit_end > lit ? 2 : 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
      CFAttributedStringRef end = CFAttributedStringCreate(NULL, dots, as);
      CTLineRef token = CTLineCreateWithAttributedString(end), cut = cut_at_word(setter, a, end, CTLineGetTypographicBounds(token, NULL, NULL, NULL), from, w);
      if (!cut) cut = CTLineCreateTruncatedLine(rest, w, kCTLineTruncationEnd, token);
      lines[count] = cut ? cut : CFRetain(rest);
      CFRelease(rest), CFRelease(as), CFRelease(end), CFRelease(token);
    } else lines[count] = CTTypesetterCreateLine(setter, CFRangeMake(from, next - from));
    runs += CFArrayGetCount(CTLineGetGlyphRuns(lines[count]));
    glyphs += CTLineGetGlyphCount(lines[count++]);
    from = next;
  }
  size_t head = sizeof(Set) + (size_t)count * sizeof(Line), size = head + (size_t)runs * sizeof(Run);
  Set *s = aza_alloc(size + (size_t)glyphs * sizeof(AzGlyph));
  s->lines = count;
  s->runs = (Run *)(void *)((char *)s + head);
  s->glyphs = (AzGlyph *)(void *)((char *)s + size);
  float up = (float)CTFontGetAscent(font), down = (float)CTFontGetDescent(font);
  s->base = (how->step - up - down) / 2 + up;
  bool right = az_text_from_right(text);
  int r = 0, g = 0;
  for (int i = 0; i < count; i++) {
    Line *l = s->line + i;
    double wide = CTLineGetTypographicBounds(lines[i], NULL, NULL, NULL) - CTLineGetTrailingWhitespaceWidth(lines[i]);
    l->wide = (float)wide, l->x = right ? room - (float)wide : 0, l->from = r;
    CFArrayRef in = CTLineGetGlyphRuns(lines[i]);
    float a_ = 1e9f, b_ = -1e9f;
    for (CFIndex k = 0; k < CFArrayGetCount(in); k++) {
      CTRunRef run = CFArrayGetValueAtIndex(in, k);
      CFDictionaryRef as = CTRunGetAttributes(run);
      CFIndex n = CTRunGetGlyphCount(run);
      CTFontRef its = CFDictionaryGetValue(as, kCTFontAttributeName);
      // What stands in for a letter the typeface lacks: kept, for glyphs that are known go by where their font lies.
      static struct { CTFontRef font; } others[256];
      static int other_n;
      bool there = its == font;
      for (int j = 0; j < other_n && !there; j++)
        if (CFEqual(others[j].font, its)) its = others[j].font, there = true;
      if (!there && other_n < 256) others[other_n++].font = CFRetain(its);
      else if (!there) its = font, n = 0;
      s->runs[r] = (Run){its, g, (int)n, CFDictionaryContainsKey(as, CFSTR("lit"))};
      CGGlyph ids[256];
      CGPoint at[256];
      for (CFIndex done = 0; done < n; done += 256) {
        CFIndex part = n - done < 256 ? n - done : 256;
        CTRunGetGlyphs(run, CFRangeMake(done, part), ids);
        CTRunGetPositions(run, CFRangeMake(done, part), at);
        for (CFIndex j = 0; j < part; j++) s->glyphs[g++] = (AzGlyph){ids[j], (float)at[j].x, (float)at[j].y};
      }
      if (s->runs[r].lit && n) {
        CGPoint first;
        CTRunGetPositions(run, CFRangeMake(0, 1), &first);
        float x0 = (float)first.x, x1 = x0 + (float)CTRunGetTypographicBounds(run, CFRangeMake(0, 0), NULL, NULL, NULL);
        a_ = fminf(a_, x0), b_ = fmaxf(b_, x1);
      }
      r++;
    }
    l->count = r - l->from;
    if (b_ > a_) l->lit_from = a_, l->lit_to = fminf(b_, l->wide);
    CFRelease(lines[i]);
  }
  CFRelease(setter), CFRelease(a), CFRelease(words);
  return s;
}

static const Set *set_of(const char *text, float w, const Written *how, float weight) {
  size_t bytes = strlen(text);
  uint64_t key = aza_hash((AzaStr){text, bytes});
  key = mixed(mixed(mixed(mixed(mixed(key, bits(w)), bits(how->size) << 32 | bits(how->step)), (uint64_t)how->face << 32 | (uint32_t)how->lines), (uint64_t)how->from << 32 | (uint32_t)how->to), bits(weight) << 1 | how->even);
  key |= 1;
  Set **at = sets + (key >> 32) % (SETS / 8) * 8, **oldest = at;
  turn++;
  for (int i = 0; i < 8; i++) {
    if (at[i] && at[i]->key == key) return at[i]->used = turn, at[i];
    if (!at[i] || (*oldest && at[i]->used < (*oldest)->used)) oldest = at + i;
  }
  free(*oldest);
  *oldest = set_lines(text, bytes, w, how, weight);
  (*oldest)->key = key;
  (*oldest)->used = turn;
  return *oldest;
}

static void paint(const Set *s, const Line *l, float x, float baseline, Color c, Color lit) {
  for (int k = l->from; k < l->from + l->count; k++) {
    const Run *r = s->runs + k;
    if (r->count) az_glyphs(r->font, s->glyphs + r->from, r->count, x + l->x, baseline, 1, false, r->lit && lit.a > 0 ? lit : c);
  }
}

float written(float x, float y, float w, const char *text, const Written *how, bool draw) {
  if (!text || !*text || w < 8) return 0;
  const Set *s = set_of(text, w, how, how->weight > 0 ? how->weight : 400);
  if (!draw) return (float)s->lines * how->step;
  for (int i = 0; i < s->lines; i++) {                        // the marker first: letters of the line above hang into it
    const Line *l = s->line + i;
    if (l->lit_to <= l->lit_from || how->behind.a <= 0) continue;
    float high = fminf(how->size * 1.28f, how->step), m = y + ((float)i + .5f) * how->step;
    az_marker((Rect){x + l->x + l->lit_from - 2, m - high / 2, l->lit_to - l->lit_from + 4, high}, 3, how->behind);
  }
  for (int i = 0; i < s->lines; i++) paint(s, s->line + i, x, roundf((y + (float)i * how->step + s->base) * on.scale) / on.scale, how->color, how->lit);
  if (az_text_seen) az_text_seen(text, az_clipped((Rect){x, y, w, (float)s->lines * how->step}), (TextStyle){.size = how->size, .weight = 400, .color = how->color, .max = w});
  return (float)s->lines * how->step;
}

void written_name(float x, float baseline, float max, const char *text, ReadFace face, float size, Color c, int flags) {
  if (!text || !*text) return;
  const Set *s = set_of(text, fmaxf(max, 8), &(Written){.face = face, .size = size, .step = size, .lines = 1}, 400);
  if (!s->lines) return;
  const Line *l = s->line;
  float from = flags & TEXT_CENTER ? x - l->wide / 2 : flags & TEXT_RIGHT ? x - l->wide : x;
  paint(s, l, from - l->x, baseline, c, (Color){});
  if (az_text_seen) az_text_seen(text, az_clipped((Rect){from, baseline - size, l->wide, size * 1.3f}), (TextStyle){.size = size, .weight = 400, .color = c, .max = max});
}
