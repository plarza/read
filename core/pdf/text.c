// What is written on a page, letter by letter, in the order it is drawn: its content is walked with all that moves, sizes and spaces text, into the forms it draws
// and out again. Nothing is drawn.
#include "pdf_inside.h"
#include "base/unicode.h"
#include <math.h>

enum { MOST_SAVED = 256, MOST_DEEP = 16, MOST_FORMS = 1 << 12, MOST_SPANS = 64 };
typedef struct {
  CGAffineTransform at;
  PdfFont *font;
  double size, letters, words, across, leading, rise;
} State;
typedef struct { int32_t from; bool hidden; CFStringRef text; } Span;   // since a BDC; text: held, stands for all of it
typedef struct {
  PdfLetters *out;
  PdfFonts *fonts;
  CGPDFDocumentRef file;
  CGPDFOperatorTableRef table;
  CGPDFContentStreamRef stream;
  State now, saved[MOST_SAVED];
  int32_t depth, over;                                          // over: saved more often than there is room for
  int32_t base;                                                 // a form's own Q can't undo more than its own q
  CGAffineTransform line, text;                                 // where the line began, and where the next letter goes
  CGPDFStreamRef inside[MOST_DEEP];
  int32_t forms, deep;
  Span spans[MOST_SPANS];
  int32_t span_count, spans_over;
} Walk;

static double pop(CGPDFScannerRef s) { CGPDFReal n; return CGPDFScannerPopNumber(s, &n) && isfinite(n) ? n : 0; }
static bool pop_matrix(CGPDFScannerRef s, CGAffineTransform *m) {
  double n[6];
  for (int32_t k = 5; k >= 0; k--) { CGPDFReal r; if (!CGPDFScannerPopNumber(s, &r) || !isfinite(r)) return false; n[k] = r; }
  *m = (CGAffineTransform){n[0], n[1], n[2], n[3], n[4], n[5]};
  return true;
}

// ---- letters ----------------------------------------------------------------------------------------------------------------------------

// Old radicals, compatible forms and those for vertical lines are the characters they look like; a hyphen that is there is one.
static uint16_t plainly(uint16_t c) {
  uint32_t parts[18];
  if (c == 0xad) return '-';
  if (!((c >= 0x2e80 && c < 0x2fe0) || (c >= 0xf900 && c < 0xfb00) || (c >= 0xfe10 && c < 0xfe50))) return c;
  return aza_decompose(c, parts) == 1 && parts[0] < 0x10000 ? (uint16_t)parts[0] : c;
}

static void show(Walk *w, const uint8_t *at, size_t left) {
  State *n = &w->now;
  PdfLetters *out = w->out;
  if (!n->font) return;
  bool down = pdf_font_down(n->font);
  float above, below;
  pdf_font_heights(n->font, &above, &below);
  // All of them are turned and sized alike; only where the next one goes changes.
  CGAffineTransform m = CGAffineTransformConcat(w->text, n->at);
  double tall = hypot(m.c, m.d) * fabs(n->size), wide = hypot(m.a, m.b) * fabs(n->size) * fabs(n->across);
  double ax = down ? -m.c : m.a, ay = down ? -m.d : m.b;        // which way the line goes
  if (n->size * n->across < 0 && !down) { ax = -ax; ay = -ay; }
  double turn = atan2(ay, ax) * 180 / M_PI, square = round(turn / 90) * 90;
  turn = fabs(turn - square) < 8 ? square : round(turn / 5) * 5;
  bool fits = isfinite(turn) && tall > .01 && tall < 1 << 14;
  PdfGlyph all = {.size = (float)tall, .em = (float)(down ? tall : wide), .way = fits ? (int16_t)(((int32_t)turn + 360) % 360) : 0};
  // Down the page letters hang from the middle of their tops: seen along the line, one's middle is the line it stands on.
  all.above = (down ? .5f : above) * all.size; all.below = (down ? .5f : below) * all.size;
  double x = m.c * n->rise + m.tx, y = m.d * n->rise + m.ty, ux = down ? -m.c : m.a * n->across, uy = down ? -m.d : m.b * n->across, gone = 0;
  while (left > 0 && out->glyphs.count < PDF_GLYPHS && out->units.count < PDF_UNITS) {
    uint32_t code; PdfLetter letter;
    int32_t bytes = pdf_letter(n->font, at, left, &code, &letter);
    double on = letter.wide * n->size;
    PdfGlyph g = all;
    g.x = (float)x; g.y = (float)y; g.dx = (float)(ux * on); g.dy = (float)(uy * on); g.text = (int32_t)out->units.count;
    uint16_t first = letter.count ? letter.units[0] : 0;
    bool blank = first == ' ' || first == 0xa0 || first == 0x3000 || first == '\t' || (first >= 0x2000 && first <= 0x200b);
    g.space = letter.count == 1 ? blank : !letter.count && bytes == 1 && *at == ' ';
    if (fits && fabsf(g.x) < 1 << 20 && fabsf(g.y) < 1 << 20 && fabsf(g.dx) < 1 << 20 && fabsf(g.dy) < 1 << 20) {
      for (int32_t k = 0; k < letter.count; k++) {
        uint16_t c = letter.units[k];
        if (c < 0x20 || (c >= 0x7f && c < 0xa0) || c == 0xfeff) continue;
        AZA_PUSH(&out->units, plainly(c));
        g.count++;
      }
      if (g.count || g.space || letter.wide > 0) AZA_PUSH(&out->glyphs, g);   // one nobody says what it is, too: words that stand for a stretch may
    }
    double step = on + n->letters + (bytes == 1 && *at == ' ' ? n->words : 0);
    x += ux * step; y += uy * step; gone += step;
    at += bytes; left -= (size_t)bytes;
  }
  w->text = CGAffineTransformTranslate(w->text, down ? 0 : gone * n->across, down ? -gone : 0);
}
static void show_string(Walk *w, CGPDFStringRef s) { if (s) show(w, CGPDFStringGetBytePtr(s), CGPDFStringGetLength(s)); }

static void next_line(Walk *w, double x, double y) { w->line = CGAffineTransformTranslate(w->line, x, y); w->text = w->line; }

static void op_BT(CGPDFScannerRef s, void *c) { (void)s; Walk *w = c; w->line = w->text = CGAffineTransformIdentity; }
static void op_Tc(CGPDFScannerRef s, void *c) { ((Walk *)c)->now.letters = pop(s); }
static void op_Tw(CGPDFScannerRef s, void *c) { ((Walk *)c)->now.words = pop(s); }
static void op_Tz(CGPDFScannerRef s, void *c) { ((Walk *)c)->now.across = pop(s) / 100; }
static void op_TL(CGPDFScannerRef s, void *c) { ((Walk *)c)->now.leading = pop(s); }
static void op_Ts(CGPDFScannerRef s, void *c) { ((Walk *)c)->now.rise = pop(s); }
static void op_Td(CGPDFScannerRef s, void *c) { double y = pop(s), x = pop(s); next_line(c, x, y); }
static void op_TD(CGPDFScannerRef s, void *c) { double y = pop(s), x = pop(s); ((Walk *)c)->now.leading = -y; next_line(c, x, y); }
static void op_Tm(CGPDFScannerRef s, void *c) { Walk *w = c; CGAffineTransform m; if (pop_matrix(s, &m)) w->line = w->text = m; }
static void op_Tstar(CGPDFScannerRef s, void *c) { (void)s; Walk *w = c; next_line(w, 0, -w->now.leading); }
static void op_Tj(CGPDFScannerRef s, void *c) { CGPDFStringRef t; if (CGPDFScannerPopString(s, &t)) show_string(c, t); }
static void op_quote(CGPDFScannerRef s, void *c) { CGPDFStringRef t; op_Tstar(s, c); if (CGPDFScannerPopString(s, &t)) show_string(c, t); }
static void op_quotes(CGPDFScannerRef s, void *c) {
  Walk *w = c; CGPDFStringRef t = NULL;
  CGPDFScannerPopString(s, &t);
  w->now.letters = pop(s); w->now.words = pop(s);
  op_Tstar(s, c); show_string(w, t);
}
static void op_TJ(CGPDFScannerRef s, void *c) {
  Walk *w = c; CGPDFArrayRef a;
  if (!CGPDFScannerPopArray(s, &a)) return;
  size_t count = CGPDFArrayGetCount(a);
  bool down = w->now.font && pdf_font_down(w->now.font);
  for (size_t k = 0; k < count; k++) {
    CGPDFStringRef t; CGPDFReal by;
    if (CGPDFArrayGetNumber(a, k, &by)) {
      if (!isfinite(by)) continue;
      double step = -by / 1000 * w->now.size;
      w->text = CGAffineTransformTranslate(w->text, down ? 0 : step * w->now.across, down ? step : 0);
    } else if (CGPDFArrayGetString(a, k, &t)) show_string(w, t);
  }
}

static CGPDFDictionaryRef resource(Walk *w, const char *kind, const char *name) {
  CGPDFObjectRef o = name ? CGPDFContentStreamGetResource(w->stream, kind, name) : NULL; CGPDFDictionaryRef d = NULL;
  return o && CGPDFObjectGetValue(o, kCGPDFObjectTypeDictionary, &d) ? d : NULL;
}
static void op_Tf(CGPDFScannerRef s, void *c) {
  Walk *w = c; const char *name = NULL;
  w->now.size = pop(s);
  if (CGPDFScannerPopName(s, &name)) w->now.font = pdf_font(w->fonts, resource(w, "Font", name));
}
static void op_gs(CGPDFScannerRef s, void *c) {
  Walk *w = c; const char *name; CGPDFArrayRef font; CGPDFDictionaryRef d; CGPDFReal size;
  if (!CGPDFScannerPopName(s, &name) || !(d = resource(w, "ExtGState", name)) || !CGPDFDictionaryGetArray(d, "Font", &font)) return;
  if (CGPDFArrayGetDictionary(font, 0, &d)) w->now.font = pdf_font(w->fonts, d);
  if (CGPDFArrayGetNumber(font, 1, &size) && isfinite(size)) w->now.size = size;
}

// ---- the rest of what moves it ----------------------------------------------------------------------------------------------------------

static void op_q(CGPDFScannerRef s, void *c) { (void)s; Walk *w = c; if (w->depth < MOST_SAVED) w->saved[w->depth++] = w->now; else w->over++; }
static void op_Q(CGPDFScannerRef s, void *c) { (void)s; Walk *w = c; if (w->over) w->over--; else if (w->depth > w->base) w->now = w->saved[--w->depth]; }
static void op_cm(CGPDFScannerRef s, void *c) { Walk *w = c; CGAffineTransform m; if (pop_matrix(s, &m)) w->now.at = CGAffineTransformConcat(m, w->now.at); }

static void op_Do(CGPDFScannerRef s, void *c) {
  Walk *w = c; const char *name, *kind; CGPDFStreamRef form; CGPDFObjectRef o;
  if (!CGPDFScannerPopName(s, &name) || !(o = CGPDFContentStreamGetResource(w->stream, "XObject", name)) || !CGPDFObjectGetValue(o, kCGPDFObjectTypeStream, &form)) return;
  CGPDFDictionaryRef d = CGPDFStreamGetDictionary(form);
  if (!CGPDFDictionaryGetName(d, "Subtype", &kind) || strcmp(kind, "Form")) return;
  if (w->deep >= MOST_DEEP || ++w->forms > MOST_FORMS || w->out->glyphs.count >= PDF_GLYPHS) return;
  for (int32_t k = 0; k < w->deep; k++) if (w->inside[k] == form) return;   // one that draws itself
  Walk before = {.now = w->now, .base = w->base, .over = w->over, .line = w->line, .text = w->text, .stream = w->stream};
  int32_t depth = w->depth;
  CGPDFArrayRef m; CGPDFReal n[6]; bool whole = CGPDFDictionaryGetArray(d, "Matrix", &m);
  for (size_t k = 0; whole && k < 6; k++) whole = CGPDFArrayGetNumber(m, k, &n[k]) && isfinite(n[k]);
  if (whole) w->now.at = CGAffineTransformConcat((CGAffineTransform){n[0], n[1], n[2], n[3], n[4], n[5]}, w->now.at);
  CGPDFDictionaryRef own = NULL;
  CGPDFDictionaryGetDictionary(d, "Resources", &own);
  w->inside[w->deep++] = form; w->base = depth; w->over = 0;
  w->stream = CGPDFContentStreamCreateWithStream(form, own ? own : d, before.stream);
  CGPDFScannerRef inner = CGPDFScannerCreate(w->stream, w->table, w);
  CGPDFScannerScan(inner);
  CGPDFScannerRelease(inner);
  CGPDFContentStreamRelease(w->stream);
  w->deep--;
  w->now = before.now; w->base = before.base; w->over = before.over; w->line = before.line; w->text = before.text; w->stream = before.stream; w->depth = depth;
}

// ---- words that stand for what is drawn -------------------------------------------------------------------------------------------------

// Whether an optional part is one that isn't shown when the file is opened.
static bool put_away(Walk *w, CGPDFDictionaryRef group) {
  CGPDFDictionaryRef all, first; CGPDFArrayRef off;
  if (!group || !CGPDFDictionaryGetDictionary(CGPDFDocumentGetCatalog(w->file), "OCProperties", &all) || !CGPDFDictionaryGetDictionary(all, "D", &first) ||
      !CGPDFDictionaryGetArray(first, "OFF", &off)) return false;
  size_t count = CGPDFArrayGetCount(off);
  for (size_t k = 0; k < count && k < 1 << 10; k++) { CGPDFDictionaryRef one; if (CGPDFArrayGetDictionary(off, k, &one) && one == group) return true; }
  return false;
}
static void begin(Walk *w, Span span) {
  if (w->span_count == MOST_SPANS) { w->spans_over++; if (span.text) CFRelease(span.text); return; }
  span.from = (int32_t)w->out->glyphs.count;
  w->spans[w->span_count++] = span;
}
static void op_BMC(CGPDFScannerRef s, void *c) { const char *tag; CGPDFScannerPopName(s, &tag); begin(c, (Span){0}); }
static void op_BDC(CGPDFScannerRef s, void *c) {
  Walk *w = c; CGPDFObjectRef o = NULL; CGPDFDictionaryRef d = NULL; CGPDFStringRef text; const char *name, *tag = "";
  CGPDFScannerPopObject(s, &o);
  CGPDFScannerPopName(s, &tag);
  if (o && CGPDFObjectGetValue(o, kCGPDFObjectTypeName, &name)) d = resource(w, "Properties", name);
  else if (o) CGPDFObjectGetValue(o, kCGPDFObjectTypeDictionary, &d);
  Span span = {0};
  if (d && !strcmp(tag, "OC")) span.hidden = put_away(w, d);
  else if (d && CGPDFDictionaryGetString(d, "ActualText", &text)) span.text = CGPDFStringCopyTextString(text);   // now: it goes with the operator
  begin(w, span);
}

// The letters a text has when nobody cares how they were set.
static size_t spelled(const uint16_t *units, size_t count, uint32_t *out, size_t most) {
  size_t n = 0;
  for (size_t k = 0; k < count;) {
    uint32_t c, parts[18]; k += (size_t)pdf_unicode(units + k, (int32_t)(count - k), &c);
    size_t many = aza_decompose(c == 0xad ? '-' : c, parts);
    for (size_t i = 0; i < many && n < most; i++) if (!aza_is_space(parts[i])) out[n++] = parts[i];
  }
  return n;
}

// All since `first` is said to be `text`. Only for a stretch on one line: one that stands for a paragraph would lose where its words are.
static void stand_for(PdfLetters *out, size_t first, CFStringRef text) {
  size_t count = out->glyphs.count - first;
  if (out->glyphs.count <= first) return;
  PdfGlyph *g = out->glyphs.items + first, all = g[0];
  double ux = cos(all.way * M_PI / 180), uy = sin(all.way * M_PI / 180), low = 0, high = 0;
  for (size_t k = 0; k < count; k++) {
    double x = g[k].x - all.x, y = g[k].y - all.y, u = x * ux + y * uy;
    if (g[k].way != all.way || fabs(-x * uy + y * ux) > all.size * .6) return;
    low = fmin(low, u); high = fmax(high, u + g[k].dx * ux + g[k].dy * uy);
  }
  CFIndex n = CFStringGetLength(text);
  uint16_t units[256]; uint32_t said[512], drawn[512];
  CFStringGetCharacters(text, CFRangeMake(0, n), units);
  // The same letters as were drawn are better where they were drawn.
  size_t from = (size_t)all.text, a = spelled(units, (size_t)n, said, 512), b = out->units.count - from < 256
      ? spelled(out->units.items + from, out->units.count - from, drawn, 512) : 0;
  if (a && a == b && !memcmp(said, drawn, a * 4)) return;
  out->glyphs.count = first;
  // A letter each, side by side over the room the drawn ones took.
  double each = n ? (high - low) / (double)n : 0;
  for (CFIndex k = 0; k < n && out->units.count < PDF_UNITS; k++) {
    uint32_t is; int32_t of = pdf_unicode(units + k, (int32_t)(n - k), &is);
    PdfGlyph one = all;
    one.x = (float)(all.x + ux * (low + each * (double)k)); one.y = (float)(all.y + uy * (low + each * (double)k));
    one.dx = (float)(ux * each * of); one.dy = (float)(uy * each * of);
    one.text = (int32_t)out->units.count; one.count = 0;
    one.space = aza_is_space(is) || is == 0x200b;
    if (!one.space && is >= 0x20 && is != 0xfeff) for (int32_t i = 0; i < of; i++, one.count++) AZA_PUSH(&out->units, plainly(units[k + i]));
    if (one.count || one.space) AZA_PUSH(&out->glyphs, one);
    k += of - 1;
  }
}

static void op_EMC(CGPDFScannerRef s, void *c) {
  (void)s; Walk *w = c;
  if (w->spans_over) { w->spans_over--; return; }
  if (!w->span_count) return;
  Span span = w->spans[--w->span_count];
  if (span.hidden) w->out->glyphs.count = (size_t)span.from;
  if (!span.text) return;
  if (CFStringGetLength(span.text) < 256) stand_for(w->out, (size_t)span.from, span.text);
  CFRelease(span.text);
}

static CGPDFOperatorTableRef operators(void) {
  static CGPDFOperatorTableRef table;
  static dispatch_once_t once;
  dispatch_once(&once, ^{
    static const struct { const char *name; CGPDFOperatorCallback does; } all[] = {
      {"BT", op_BT}, {"Tc", op_Tc}, {"Tw", op_Tw}, {"Tz", op_Tz}, {"TL", op_TL}, {"Ts", op_Ts}, {"Td", op_Td}, {"TD", op_TD}, {"Tm", op_Tm}, {"T*", op_Tstar}, {"Tj", op_Tj}, {"'",
          op_quote}, {"\"", op_quotes},
      {"TJ", op_TJ}, {"Tf", op_Tf}, {"gs", op_gs}, {"q", op_q}, {"Q", op_Q}, {"cm", op_cm}, {"Do", op_Do}, {"BMC", op_BMC}, {"BDC", op_BDC}, {"EMC", op_EMC},
    };
    table = CGPDFOperatorTableCreate();
    for (size_t k = 0; k < sizeof all / sizeof *all; k++) CGPDFOperatorTableSetCallback(table, all[k].name, all[k].does);
  });
  return table;
}

void pdf_letters(PdfLetters *out, CGPDFPageRef page, CGAffineTransform turn, PdfFonts *fonts) {
  Walk *w = AZA_NEW(Walk);
  *w = (Walk){.out = out, .fonts = fonts, .file = CGPDFPageGetDocument(page), .table = operators(), .now = {.at = turn, .across = 1}, .line = CGAffineTransformIdentity,
      .text = CGAffineTransformIdentity};
  w->stream = CGPDFContentStreamCreateWithPage(page);
  CGPDFScannerRef s = CGPDFScannerCreate(w->stream, w->table, w);
  CGPDFScannerScan(s);
  CGPDFScannerRelease(s);
  CGPDFContentStreamRelease(w->stream);
  while (w->span_count) if (w->spans[--w->span_count].text) CFRelease(w->spans[w->span_count].text);
  free(w);
}
void pdf_letters_free(PdfLetters *l) { free(l->glyphs.items); free(l->units.items); *l = (PdfLetters){0}; }
