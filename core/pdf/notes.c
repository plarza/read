// What is laid over a page: stamps, highlights, notes and the fields of a form. Core Graphics draws pages and not those, so they are made into pages of their own, as large,
// which it does draw: their appearances are copied out of the file with all they need, and the plain ones that have none are drawn here.
#include "pdf_inside.h"
#include <math.h>

enum { MOST_NOTES = 1 << 12, MOST_COPIED = 1 << 13, MOST_BYTES = 1 << 26, DEEPEST = 16 };
typedef struct { const void *from; bool stream; } Piece;
typedef struct {
  AzaBuf *out;
  AZA_LIST(size_t) starts;                                      // where each object is, from 1
  AZA_LIST(Piece) pieces;                                       // what is copied, the k-th as object FIRST + k
  int32_t *table; size_t room;                                  // by where it came from: which piece, from 1
  bool failed;
} Copy;
enum { FIRST = 7 };                                             // after the catalog, the pages, both of them and what is on them

static size_t slot(const Copy *c, const void *from) {
  size_t at = ((uintptr_t)from >> 4) * 0x9e3779b97f4a7c15u >> 20 & (c->room - 1);
  while (c->table[at] && c->pieces.items[c->table[at] - 1].from != from) at = (at + 1) & (c->room - 1);
  return at;
}
static int32_t piece(Copy *c, const void *from, bool stream) {
  if (!c->room) { c->room = MOST_COPIED * 2; c->table = AZA_ARRAY(int32_t, c->room); }
  size_t at = slot(c, from);
  if (!c->table[at]) {
    if (c->pieces.count >= MOST_COPIED) { c->failed = true; return FIRST; }
    AZA_PUSH(&c->pieces, ((Piece){from, stream}));
    c->table[at] = (int32_t)c->pieces.count;
  }
  return c->table[at] - 1 + FIRST;
}

static void add_name(AzaBuf *out, const char *name) {
  aza_add_byte(out, '/');
  for (const uint8_t *s = (const uint8_t *)name; *s; s++) if (*s > 32 && *s < 127 && !strchr("()<>[]{}/%#", *s)) aza_add_byte(out, *s); else aza_add_format(out, "#%02x", *s);
}

static void add_value(Copy *c, CGPDFObjectRef o, int32_t deep) {
  AzaBuf *out = c->out;
  switch (CGPDFObjectGetType(o)) {
    case kCGPDFObjectTypeBoolean: { CGPDFBoolean b = 0; CGPDFObjectGetValue(o, kCGPDFObjectTypeBoolean, &b); aza_add_text(out, b ? "true" : "false"); return; }
    case kCGPDFObjectTypeInteger: { CGPDFInteger n = 0; CGPDFObjectGetValue(o, kCGPDFObjectTypeInteger, &n); aza_add_format(out, "%ld", n); return; }
    case kCGPDFObjectTypeReal: { CGPDFReal n = 0; CGPDFObjectGetValue(o, kCGPDFObjectTypeReal, &n); aza_add_format(out, "%.6f", isfinite(n) ? n : 0); return; }
    case kCGPDFObjectTypeName: { const char *name = ""; CGPDFObjectGetValue(o, kCGPDFObjectTypeName, &name); add_name(out, name); return; }
    case kCGPDFObjectTypeString: {
      CGPDFStringRef s = NULL; CGPDFObjectGetValue(o, kCGPDFObjectTypeString, &s);
      aza_add_byte(out, '<'); if (s) aza_add_hex(out, aza_bytes(CGPDFStringGetBytePtr(s), CGPDFStringGetLength(s))); aza_add_byte(out, '>');
      return;
    }
    case kCGPDFObjectTypeArray: {
      CGPDFArrayRef a = NULL; CGPDFObjectGetValue(o, kCGPDFObjectTypeArray, &a);
      aza_add_byte(out, '[');
      size_t count = a && deep < DEEPEST ? CGPDFArrayGetCount(a) : 0;
      for (size_t k = 0; k < count && !c->failed; k++) {
        CGPDFObjectRef each;
        if (CGPDFArrayGetObject(a, k, &each)) add_value(c, each, deep + 1); else aza_add_text(out, "null");
        aza_add_byte(out, ' ');
        if (out->length > MOST_BYTES) c->failed = true;
      }
      aza_add_byte(out, ']');
      return;
    }
    case kCGPDFObjectTypeDictionary: { CGPDFDictionaryRef d = NULL; CGPDFObjectGetValue(o, kCGPDFObjectTypeDictionary, &d); aza_add_format(out, "%d 0 R", piece(c, d, false));
        return; }
    case kCGPDFObjectTypeStream: { CGPDFStreamRef s = NULL; CGPDFObjectGetValue(o, kCGPDFObjectTypeStream, &s); aza_add_format(out, "%d 0 R", piece(c, s, true)); return; }
    case kCGPDFObjectTypeNull: break;
  }
  aza_add_text(out, "null");
}

static void add_pairs(Copy *c, CGPDFDictionaryRef d, bool stream) {
  CGPDFDictionaryApplyBlock(d, ^bool(const char *key, CGPDFObjectRef value, void *info) {
    (void)info;
    static const char *const of_streams[] = {"Length", "Filter", "DecodeParms", "F", "FFilter", "FDecodeParms", "DL"}, *const elsewhere[] = {"Parent", "P", "StructParent",
        "StructParents", "Metadata", "Popup", "PieceInfo", "OC"};
    for (size_t k = 0; k < sizeof elsewhere / sizeof *elsewhere; k++) if (!strcmp(key, elsewhere[k])) return true;
    for (size_t k = 0; stream && k < sizeof of_streams / sizeof *of_streams; k++) if (!strcmp(key, of_streams[k])) return true;
    add_name(c->out, key); aza_add_byte(c->out, ' ');
    add_value(c, value, 0); aza_add_byte(c->out, '\n');
    return !c->failed && c->out->length < MOST_BYTES;
  }, NULL);
}

static void begin_object(Copy *c, int32_t number) { AZA_PUSH(&c->starts, c->out->length); aza_add_format(c->out, "%d 0 obj\n", number); }

// Adding to the pieces as it goes: whatever one names is copied after it.
static void add_pieces(Copy *c) {
  for (size_t k = 0; k < c->pieces.count && !c->failed; k++) {
    Piece p = c->pieces.items[k];
    begin_object(c, FIRST + (int32_t)k);
    aza_add_text(c->out, "<< ");
    if (p.stream) {
      CGPDFStreamRef s = (CGPDFStreamRef)p.from; CGPDFDataFormat format = CGPDFDataFormatRaw;
      CFDataRef data = CGPDFStreamCopyData(s, &format);
      size_t length = data ? (size_t)CFDataGetLength(data) : 0;
      add_pairs(c, CGPDFStreamGetDictionary(s), true);
      if (format != CGPDFDataFormatRaw) aza_add_text(c->out, format == CGPDFDataFormatJPEG2000 ? "/Filter /JPXDecode " : "/Filter /DCTDecode ");
      aza_add_format(c->out, "/Length %zu >>\nstream\n", length);
      if (length > MOST_BYTES || c->out->length + length > MOST_BYTES) c->failed = true;
      else if (length) aza_add(c->out, aza_bytes(CFDataGetBytePtr(data), length));
      if (data) CFRelease(data);
      aza_add_text(c->out, "\nendstream\nendobj\n");
    } else { add_pairs(c, (CGPDFDictionaryRef)p.from, false); aza_add_text(c->out, ">>\nendobj\n"); }
  }
}

// ---- one note ---------------------------------------------------------------------------------------------------------------------------

static int32_t numbers(CGPDFDictionaryRef d, const char *key, double *out, int32_t most) {
  CGPDFArrayRef a; int32_t n = 0;
  if (!CGPDFDictionaryGetArray(d, key, &a)) return 0;
  for (size_t count = CGPDFArrayGetCount(a); (size_t)n < count && n < most; n++) { CGPDFReal r; if (!CGPDFArrayGetNumber(a, (size_t)n, &r) || !isfinite(r)) return 0; out[n] = r; }
  return n;
}
static CGPDFStreamRef appearance(CGPDFDictionaryRef note) {
  CGPDFDictionaryRef ap, states; CGPDFStreamRef s; const char *state = "Off";
  if (!CGPDFDictionaryGetDictionary(note, "AP", &ap)) return NULL;
  if (CGPDFDictionaryGetStream(ap, "N", &s)) return s;
  CGPDFDictionaryGetName(note, "AS", &state);
  return CGPDFDictionaryGetDictionary(ap, "N", &states) && CGPDFDictionaryGetStream(states, state, &s) ? s : NULL;
}

static bool add_color(AzaBuf *to, CGPDFDictionaryRef note, const char *key, bool fill) {
  double c[4]; int32_t n = numbers(note, key, c, 4);
  if (n != 1 && n != 3 && n != 4) return false;
  for (int32_t k = 0; k < n; k++) aza_add_format(to, "%.4f ", c[k]);
  aza_add_format(to, "%s ", n == 1 ? fill ? "g" : "G" : n == 3 ? fill ? "rg" : "RG" : fill ? "k" : "K");
  return true;
}

// One without an appearance of its own, as its kind is drawn everywhere. False: there is nothing to see.
static bool add_plain(AzaBuf *to, CGPDFDictionaryRef note, const char *kind, CGRect r, const char *look) {
  CGPDFObjectRef edge;
  if (!strcmp(kind, "Link") && !CGPDFDictionaryGetObject(note, "Border", &edge) && !CGPDFDictionaryGetObject(note, "BS", &edge)) return false;   // most have no box round them
  double border[4] = {0, 0, 1}, quads[8 * 64], ends[4]; CGPDFDictionaryRef style; CGPDFReal wide;
  numbers(note, "Border", border, 3);
  if (CGPDFDictionaryGetDictionary(note, "BS", &style) && CGPDFDictionaryGetNumber(style, "W", &wide) && isfinite(wide)) border[2] = wide;
  aza_add_format(to, "q /%s gs ", look);
  bool fill = false, line = add_color(to, note, "C", false) && border[2] > 0, any = false;
  bool link = !strcmp(kind, "Link"), square = link || !strcmp(kind, "Square"), circle = !strcmp(kind, "Circle"), marker = !strcmp(kind, "Highlight");
  if ((square && !link) || circle || !strcmp(kind, "Polygon")) fill = add_color(to, note, "IC", true);
  aza_add_format(to, "%.4f w ", border[2]);
  int32_t n = numbers(note, "QuadPoints", quads, 8 * 64) / 8;
  if (marker && add_color(to, note, "C", true)) for (int32_t k = 0; k < n; k++, any = true) {
    const double *q = quads + k * 8;
    aza_add_format(to, "%.3f %.3f m %.3f %.3f l %.3f %.3f l %.3f %.3f l f ", q[0], q[1], q[2], q[3], q[6], q[7], q[4], q[5]);
  } else if (line && (!strcmp(kind, "Underline") || !strcmp(kind, "Squiggly") || !strcmp(kind, "StrikeOut"))) for (int32_t k = 0; k < n; k++, any = true) {
    const double *q = quads + k * 8, up = strcmp(kind, "StrikeOut") ? .1 : .5;
    aza_add_format(to, "%.3f %.3f m %.3f %.3f l S ", q[4] + (q[0] - q[4]) * up, q[5] + (q[1] - q[5]) * up, q[6] + (q[2] - q[6]) * up, q[7] + (q[3] - q[7]) * up);
  } else if (square || circle) {
    CGRect in = CGRectInset(r, border[2] / 2, border[2] / 2);
    any = (fill || line) && !CGRectIsNull(in);
    double x = in.origin.x, y = in.origin.y, w = in.size.width, h = in.size.height, k = .2238576;   // how far from a corner an arc's handles are
    if (any && square) aza_add_format(to, "%.3f %.3f %.3f %.3f re ", x, y, w, h);
    else if (any) aza_add_format(to, "%.3f %.3f m %.3f %.3f %.3f %.3f %.3f %.3f c %.3f %.3f %.3f %.3f %.3f %.3f c %.3f %.3f %.3f %.3f %.3f %.3f c %.3f %.3f %.3f %.3f %.3f %.3f "
                                     "c h ", x, y + h / 2,
                                 x, y + h * (1 - k), x + w * k, y + h, x + w / 2, y + h, x + w * (1 - k), y + h, x + w, y + h * (1 - k), x + w, y + h / 2,
                                 x + w, y + h * k, x + w * (1 - k), y, x + w / 2, y, x + w * k, y, x, y + h * k, x, y + h / 2);
    if (any) aza_add_text(to, fill && line ? "B " : fill ? "f " : "S ");
  } else if (!strcmp(kind, "Line")) {
    if ((any = line && numbers(note, "L", ends, 4) == 4)) aza_add_format(to, "%.3f %.3f m %.3f %.3f l S ", ends[0], ends[1], ends[2], ends[3]);
  } else if (!strcmp(kind, "Ink") || !strcmp(kind, "Polygon") || !strcmp(kind, "PolyLine")) {
    CGPDFArrayRef all = NULL, one; bool ink = !strcmp(kind, "Ink"), closed = !strcmp(kind, "Polygon");
    CGPDFDictionaryGetArray(note, ink ? "InkList" : "Vertices", &all);
    size_t count = all ? ink ? CGPDFArrayGetCount(all) : 1 : 0;
    if (ink) aza_add_text(to, "1 J 1 j ");
    for (size_t k = 0; k < count && k < MOST_NOTES; k++) {
      one = all;
      if (ink && !CGPDFArrayGetArray(all, k, &one)) continue;
      size_t points = CGPDFArrayGetCount(one) / 2;
      for (size_t i = 0; i < points && to->length < MOST_BYTES; i++) {
        CGPDFReal x, y;
        if (CGPDFArrayGetNumber(one, i * 2, &x) && CGPDFArrayGetNumber(one, i * 2 + 1, &y) && isfinite(x) && isfinite(y))
          aza_add_format(to, "%.3f %.3f %s ", x, y, i ? "l" : "m");
      }
      if (points) { aza_add_text(to, closed ? fill && line ? "b " : fill ? "f " : "s " : "S "); any = true; }
    }
    any &= fill || line;
  }
  aza_add_text(to, "Q\n");
  return any;
}

// Two pages: what is marked with a pen that lets the page through, and what stands on it.
bool pdf_notes(CGPDFPageRef page, AzaBuf *out) {
  typedef struct { AzaBuf content, forms, looks; } Sheet;
  CGPDFArrayRef notes;
  if (!CGPDFDictionaryGetArray(CGPDFPageGetDictionary(page), "Annots", &notes)) return false;
  size_t count = CGPDFArrayGetCount(notes);
  Sheet sheets[2] = {0};
  Copy c = {.out = out};
  bool any = false;
  for (size_t k = 0; k < count && k < MOST_NOTES; k++) {
    CGPDFDictionaryRef note; CGPDFInteger flags = 0; const char *kind; double r[4], box[4], m[6] = {1, 0, 0, 1, 0, 0};
    if (!CGPDFArrayGetDictionary(notes, k, &note) || !CGPDFDictionaryGetName(note, "Subtype", &kind) || !strcmp(kind, "Popup") || numbers(note, "Rect", r, 4) != 4) continue;
    CGPDFDictionaryGetInteger(note, "F", &flags);
    if (flags & (2 | 32)) continue;                             // hidden, or not on a screen
    Sheet *on = &sheets[strcmp(kind, "Highlight") != 0];
    CGRect rect = CGRectStandardize(CGRectMake(r[0], r[1], r[2] - r[0], r[3] - r[1]));
    CGPDFStreamRef form = appearance(note);
    if (form) {
      if (numbers(CGPDFStreamGetDictionary(form), "BBox", box, 4) != 4) continue;
      numbers(CGPDFStreamGetDictionary(form), "Matrix", m, 6);
      CGRect drawn = CGRectApplyAffineTransform(CGRectStandardize(CGRectMake(box[0], box[1], box[2] - box[0], box[3] - box[1])), (CGAffineTransform){m[0], m[1], m[2], m[3], m[4],
          m[5]});
      if (!(drawn.size.width > 0) || !(drawn.size.height > 0)) continue;
      double x = rect.size.width / drawn.size.width, y = rect.size.height / drawn.size.height;
      aza_add_format(&on->forms, "/N%zu %d 0 R ", k, piece(&c, form, true));
      aza_add_format(&on->content, "q %.6f 0 0 %.6f %.4f %.4f cm /N%zu Do Q\n", x, y, rect.origin.x - drawn.origin.x * x, rect.origin.y - drawn.origin.y * y, k);
      any = true;
      continue;
    }
    CGPDFReal alpha = 1; char look[32];
    CGPDFDictionaryGetNumber(note, "CA", &alpha);
    if (!isfinite(alpha)) alpha = 1;
    snprintf(look, sizeof look, "L%zu", k);
    aza_add_format(&on->looks, "/%s << /CA %.4f /ca %.4f >> ", look, alpha, alpha);
    any |= add_plain(&on->content, note, kind, rect, look);
  }
  if (any) {
    CGRect box = CGPDFPageGetBoxRect(page, kCGPDFMediaBox);
    aza_add_text(out, "%PDF-1.7\n");
    begin_object(&c, 1); aza_add_text(out, "<< /Type /Catalog /Pages 2 0 R >>\nendobj\n");
    begin_object(&c, 2); aza_add_text(out, "<< /Type /Pages /Kids [3 0 R 5 0 R] /Count 2 >>\nendobj\n");
    for (int32_t k = 0; k < 2; k++) {
      const Sheet *on = &sheets[k];
      begin_object(&c, 3 + k * 2);
      aza_add_format(out, "<< /Type /Page /Parent 2 0 R /MediaBox [%.4f %.4f %.4f %.4f] /Contents %d 0 R /Resources << /XObject << %.*s >> /ExtGState << %.*s >> >> >>\nendobj\n",
          CGRectGetMinX(box), CGRectGetMinY(box),
                     CGRectGetMaxX(box), CGRectGetMaxY(box), 4 + k * 2, AZA_ARG(aza_all(&on->forms)), AZA_ARG(aza_all(&on->looks)));
      begin_object(&c, 4 + k * 2);
      aza_add_format(out, "<< /Length %zu >>\nstream\n", on->content.length); aza_add(out, aza_all(&on->content)); aza_add_text(out, "\nendstream\nendobj\n");
    }
    add_pieces(&c);
    size_t at = out->length;
    aza_add_format(out, "xref\n0 %zu\n0000000000 65535 f \n", c.starts.count + 1);
    for (size_t k = 0; k < c.starts.count; k++) aza_add_format(out, "%010zu 00000 n \n", c.starts.items[k]);
    aza_add_format(out, "trailer\n<< /Size %zu /Root 1 0 R >>\nstartxref\n%zu\n%%%%EOF\n", c.starts.count + 1, at);
    any = !c.failed;
  }
  for (int32_t k = 0; k < 2; k++) { aza_free(&sheets[k].content); aza_free(&sheets[k].forms); aza_free(&sheets[k].looks); }
  free(c.starts.items); free(c.pieces.items); free(c.table);
  return any;
}
