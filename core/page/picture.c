// Pictures: how large they are, told by their first bytes; their pixels, made only as large as they are drawn; covers; and sound and film as files.
#include "picture_inside.h"

#include <ImageIO/ImageIO.h>
#include <dirent.h>
#include <math.h>
#include <pthread.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

// ---- how large, from the first bytes

typedef enum { UNKNOWN, KNOWN, MORE } Told;                     // MORE: it is one of ours, but what is asked for comes later in the file

static bool at_start(AzaStr s, size_t at, const char *what, size_t length) { return s.length >= at + length && !memcmp(s.at + at, what, length); }
#define STARTS(s, at, what) at_start(s, at, what, sizeof what - 1)

// Which way up, 1 to 8, as EXIF says it: 5 and above lie on their side.
static int32_t orientation(AzaStr tiff) {
  bool little = STARTS(tiff, 0, "II*\0");
  if (tiff.length < 8 || (!little && !STARTS(tiff, 0, "MM\0*"))) return 1;
#define U16(from) (int32_t)(little ? aza_le16(tiff.at + (from)) : aza_be16(tiff.at + (from)))
  size_t at = little ? aza_le32(tiff.at + 4) : aza_be32(tiff.at + 4);
  if (at > tiff.length || tiff.length - at < 2) return 1;
  int32_t count = U16(at);
  for (at += 2; count-- > 0 && tiff.length - at >= 12; at += 12) {
    if (U16(at) == 0x112) return U16(at + 8) >= 1 && U16(at + 8) <= 8 ? U16(at + 8) : 1;
  }
#undef U16
  return 1;
}

static Told told(double w, double h, int32_t way, float *out_w, float *out_h) {
  if (!(w > 0 && h > 0)) return UNKNOWN;
  *out_w = (float)(way >= 5 ? h : w), *out_h = (float)(way >= 5 ? w : h);
  return KNOWN;
}

static Told jpeg(AzaStr s, float *w, float *h) {
  int32_t way = 0;
  for (size_t at = 2; at + 4 <= s.length;) {
    const uint8_t *p = (const uint8_t *)s.at + at;
    if (*p != 0xFF) return UNKNOWN;
    if (p[1] == 0xFF) {
      at++;
      continue;
    }
    if (p[1] == 1 || (p[1] >= 0xD0 && p[1] <= 0xD8)) {
      at += 2;
      continue;
    }
    size_t length = aza_be16(p + 2);
    if (length < 2 || p[1] == 0xD9 || p[1] == 0xDA) return UNKNOWN;
    if (p[1] >= 0xC0 && p[1] <= 0xCF && p[1] != 0xC4 && p[1] != 0xC8 && p[1] != 0xCC) return at + 9 > s.length ? MORE : told(aza_be16(p + 7), aza_be16(p + 5), way, w, h);
    if (p[1] == 0xE1 && !way && length >= 8 && STARTS(s, at + 4, "Exif\0")) {
      if (at + 2 + length > s.length) return MORE;
      way = orientation((AzaStr){s.at + at + 10, length - 8});
    }
    at += 2 + length;
  }
  return MORE;
}

static Told png(AzaStr s, float *w, float *h) {
  if (!STARTS(s, 12, "IHDR") || s.length < 24) return s.length < 24 ? MORE : UNKNOWN;
  int32_t way = 1;
  for (size_t at = 8; at + 8 <= s.length;) {                    // before its pixels it may say which way up it is
    size_t length = aza_be32(s.at + at);
    if (STARTS(s, at + 4, "IDAT")) break;
    if (STARTS(s, at + 4, "eXIf") && length <= s.length - at - 8) way = orientation((AzaStr){s.at + at + 8, length});
    if (length > s.length) return MORE;
    at += 12 + length;
    if (at + 8 > s.length) return MORE;
  }
  return told(aza_be32(s.at + 16), aza_be32(s.at + 20), way, w, h);
}

static uint32_t le24(const char *p) { return (uint32_t)(uint8_t)p[0] | (uint32_t)(uint8_t)p[1] << 8 | (uint32_t)(uint8_t)p[2] << 16; }
static Told webp(AzaStr s, float *w, float *h) {
  if (s.length < 30) return MORE;
  if (STARTS(s, 12, "VP8 ")) return STARTS(s, 23, "\x9d\x01\x2a") ? told(aza_le16(s.at + 26) & 0x3FFF, aza_le16(s.at + 28) & 0x3FFF, 1, w, h) : UNKNOWN;
  if (STARTS(s, 12, "VP8L")) {
    uint32_t bits = aza_le32(s.at + 21);
    return s.at[20] == 0x2F ? told((bits & 0x3FFF) + 1, (bits >> 14 & 0x3FFF) + 1, 1, w, h) : UNKNOWN;
  }
  if (!STARTS(s, 12, "VP8X")) return UNKNOWN;
  int32_t way = 1;
  if (s.at[20] & 8) {                                           // it says more about itself, after all of its pixels
    size_t at = 12;
    for (;;) {
      if (at + 8 > s.length) {
        if (at + 8 > (size_t)aza_le32(s.at + 4) + 8) break;
        return MORE;
      }
      size_t length = aza_le32(s.at + at + 4);
      if (STARTS(s, at, "EXIF")) {
        if (length > s.length - at - 8) return MORE;
        AzaStr exif = {s.at + at + 8, length};
        way = orientation(STARTS(exif, 0, "Exif\0\0") ? aza_from(exif, 6) : exif);
        break;
      }
      at += 8 + length + (length & 1);
    }
  }
  return told(le24(s.at + 24) + 1, le24(s.at + 27) + 1, way, w, h);
}

// AVIF and HEIF: boxes in boxes. The picture's number, what is said of it, and which of that is a size or a turn.
typedef struct { AzaStr type, inside; } Box;
static bool box(AzaStr *s, Box *out, bool *cut) {
  if (s->length < 8) return *cut |= s->length > 0, false;
  uint64_t length = aza_be32(s->at);
  size_t head = 8;
  if (length == 1) {
    if (s->length < 16) return *cut = true, false;
    length = aza_be64(s->at + 8);
    head = 16;
  } else if (!length) length = s->length;
  if (length < head) return false;
  out->type = (AzaStr){s->at + 4, 4};
  if (length > s->length) *cut = true, length = s->length;
  out->inside = (AzaStr){s->at + head, (size_t)length - head};
  *s = aza_from(*s, (size_t)length);
  return true;
}
static Told heif(AzaStr s, float *w, float *h) {
  bool cut = false;
  Box b;
  AzaStr meta = AZA_NONE, items = AZA_NONE, sizes = AZA_NONE, uses = AZA_NONE;
  while (!meta.at && box(&s, &b, &cut)) if (aza_same(b.type, AZA_STR("meta"))) meta = aza_from(b.inside, 4);
  if (!meta.at) return cut || !s.length ? MORE : UNKNOWN;
  if (cut) return MORE;
  uint32_t first = 0;
  while (box(&meta, &b, &cut)) {
    if (aza_same(b.type, AZA_STR("pitm")) && b.inside.length >= 6) first = b.inside.at[0] ? b.inside.length >= 8 ? aza_be32(b.inside.at + 4) : 0 : aza_be16(b.inside.at + 4);
    if (aza_same(b.type, AZA_STR("iprp"))) items = b.inside;
  }
  while (box(&items, &b, &cut)) {
    if (aza_same(b.type, AZA_STR("ipco"))) sizes = b.inside;
    if (aza_same(b.type, AZA_STR("ipma"))) uses = b.inside;
  }
  if (!sizes.at || uses.length < 8) return UNKNOWN;
  bool wide_id = uses.at[0] != 0, wide_use = uses.at[3] & 1;
  uint32_t count = aza_be32(uses.at + 4);
  size_t at = 8;
  double wide = 0, high = 0;
  bool turned = false;
  while (count--) {
    size_t id_size = wide_id ? 4 : 2;
    if (at + id_size + 1 > uses.length) return UNKNOWN;
    uint32_t id = wide_id ? aza_be32(uses.at + at) : aza_be16(uses.at + at);
    int32_t many = (uint8_t)uses.at[at + id_size];
    at += id_size + 1;
    if (at + (size_t)many * (wide_use ? 2 : 1) > uses.length) return UNKNOWN;
    for (int32_t i = 0; i < many; i++, at += wide_use ? 2 : 1) {
      int32_t which = wide_use ? aza_be16(uses.at + at) & 0x7FFF : (uint8_t)uses.at[at] & 0x7F;
      AzaStr all = sizes;
      bool there = id == first;
      while (there && which-- > 0) there = box(&all, &b, &cut);
      if (!there || !b.type.at) continue;
      if (aza_same(b.type, AZA_STR("ispe")) && b.inside.length >= 12) wide = aza_be32(b.inside.at + 4), high = aza_be32(b.inside.at + 8);
      if (aza_same(b.type, AZA_STR("irot")) && b.inside.length) turned ^= b.inside.at[0] & 1;
    }
  }
  return told(wide, high, turned ? 6 : 1, w, h);
}

bool picture_is_drawing(AzaStr s) {
  s = aza_from(s, STARTS(s, 0, "\xEF\xBB\xBF") ? 3 : STARTS(s, 0, "\xFF\xFE") || STARTS(s, 0, "\xFE\xFF") ? 2 : 0);
  while (s.length && (uint8_t)*s.at <= ' ') s = aza_from(s, 1);   // room before it; and UTF-16 has a 0 beside every letter
  return s.length > 4 && *s.at == '<' && (aza_find(aza_upto(s, 4096), AZA_STR("svg")) >= 0 || aza_find(aza_upto(s, 4096), AZA_STR("s\0v\0g")) >= 0 || STARTS(s, 0, "<?xml"));
}
// Its outermost tag says it, whatever has become of the rest: that is read as if it held nothing.
static Told drawing(AzaStr s, float *w, float *h) {
  AzaBuf tag = {0};
  for (size_t at = 0; at + 5 < s.length && !tag.length; at++) {
    if (STARTS(s, at, "<!--")) {
      ptrdiff_t end = aza_find(aza_from(s, at), AZA_STR("-->"));
      if (end < 0) return MORE;
      at += (size_t)end;
    }
    if (s.at[at] != '<') continue;
    size_t name = at + 1, end = name;
    while (end < s.length && (uint8_t)s.at[end] > ' ' && s.at[end] != '>' && s.at[end] != '/') if (s.at[end++] == ':') name = end;
    if (end - name != 3 || memcmp(s.at + name, "svg", 3)) continue;
    char quote = 0;
    for (; end < s.length && (quote || s.at[end] != '>'); end++) if (quote ? s.at[end] == quote : s.at[end] == '"' || s.at[end] == '\'') quote = quote ? 0 : s.at[end];
    if (end == s.length) return MORE;
    aza_add_text(&tag, "<svg");
    aza_add(&tag, (AzaStr){s.at + name + 3, end - name - 3 - (s.at[end - 1] == '/')});
    aza_add_text(&tag, "/>");
  }
  ReadNames *names = read_names_new();
  const ReadMarkup *m = read_markup(tag.length ? aza_all(&tag) : s, names, false);   // none found: it may be in UTF-16
  int32_t node = m ? svg_root(m) : -1;
  bool own;
  Told is = node >= 0 && svg_size(m, node, w, h, &own) ? KNOWN : UNKNOWN;
  if (m) aza_snap_drop(m);
  aza_snap_drop(names);
  aza_free(&tag);
  return is;
}

static CFDictionaryRef options(const void *const *keys, const void *const *values, CFIndex count) {
  return CFDictionaryCreate(NULL, (const void **)(uintptr_t)keys, (const void **)(uintptr_t)values, count, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
}
static CGImageSourceRef source_of(AzaStr bytes) {
  CFDataRef data = CFDataCreateWithBytesNoCopy(NULL, (const UInt8 *)bytes.at, (CFIndex)bytes.length, kCFAllocatorNull);
  CFDictionaryRef how = options((const void *const[]){kCGImageSourceShouldCache}, (const void *const[]){kCFBooleanFalse}, 1);
  CGImageSourceRef source = CGImageSourceCreateWithData(data, how);
  CFRelease(how);
  CFRelease(data);
  return source;
}
static bool number_in(CFDictionaryRef all, CFStringRef key, double *out) {
  CFNumberRef n = CFDictionaryGetValue(all, key);
  return n && CFGetTypeID(n) == CFNumberGetTypeID() && CFNumberGetValue(n, kCFNumberDoubleType, out);
}
static bool by_system(CGImageSourceRef source, size_t which, float *w, float *h, int32_t *which_way) {
  CFDictionaryRef said = source ? CGImageSourceCopyPropertiesAtIndex(source, which, NULL) : NULL;
  double wide = 0, high = 0, way = 1;
  bool is = said && number_in(said, kCGImagePropertyPixelWidth, &wide) && number_in(said, kCGImagePropertyPixelHeight, &high);
  if (said) number_in(said, kCGImagePropertyOrientation, &way);
  if (said) CFRelease(said);
  *which_way = way >= 1 && way <= 8 ? (int32_t)way : 1;
  return is && told(wide, high, *which_way, w, h) == KNOWN;
}

static Told size_of(AzaStr s, float *w, float *h) {
  if (STARTS(s, 0, "\xff\xd8\xff")) return jpeg(s, w, h);
  if (STARTS(s, 0, "\x89PNG\r\n\x1a\n")) return png(s, w, h);
  if (STARTS(s, 0, "GIF87a") || STARTS(s, 0, "GIF89a")) return s.length < 10 ? MORE : told(aza_le16(s.at + 6), aza_le16(s.at + 8), 1, w, h);
  if (STARTS(s, 0, "RIFF") && STARTS(s, 8, "WEBP")) return webp(s, w, h);
  if (STARTS(s, 4, "ftyp") && !STARTS(s, 8, "qt") && !STARTS(s, 8, "mp4") && !STARTS(s, 8, "iso")) return heif(s, w, h);
  if (picture_is_drawing(s)) return drawing(s, w, h);
  return UNKNOWN;
}
bool read_picture_size(AzaStr head, float *w, float *h) {
  Told is = size_of(head, w, h);
  if (is != UNKNOWN) return is == KNOWN;
  if (head.length < 8 || picture_is_drawing(head)) return false;
  CGImageSourceRef source = source_of(head);
  int32_t way;
  bool good = by_system(source, 0, w, h, &way);
  if (source) CFRelease(source);
  return good;
}

// ---- a book's files

bool picture_data(AzaStr address, AzaBuf *out) {
  address = aza_trim(address);
  if (address.length < 5 || strncasecmp(address.at, "data:", 5)) return false;
  const char *comma = memchr(address.at, ',', address.length);
  if (!comma) return false;
  AzaStr head = aza_upto(address, (size_t)(comma - address.at)), body = aza_from(address, head.length + 1);
  AzaBuf plain = {0};
  aza_from_url(&plain, body);
  bool good = true;
  if (head.length > 7 && !strncasecmp(head.at + head.length - 7, ";base64", 7)) {
    size_t kept = 0;                                            // written over many lines, and its end forgotten as often as not
    for (size_t i = 0; i < plain.length; i++) if ((uint8_t)plain.at[i] > ' ' && plain.at[i] != '=') plain.at[kept++] = plain.at[i];
    plain.length = kept;
    while (plain.length % 4) aza_add_byte(&plain, '=');
    good = aza_from_base64(out, aza_all(&plain), AZA_BASE64);
  } else aza_add(out, aza_all(&plain));
  aza_free(&plain);
  return good && out->length;
}
static bool file(const ReadEpub *book, AzaStr path, size_t most, AzaBuf *out) {
  aza_clear(out);
  if (path.length > 5 && !strncasecmp(path.at, "data:", 5)) return picture_data(path, out);
  return book && path.length && read_epub_file(book, path, most, out) && out->length;
}

// ---- pictures

static uint64_t key_of(const ReadEpub *book, const char *kind, AzaStr path) {
  AzaBuf all = {0};
  aza_add_text(&all, kind);
  if (book) {
    aza_add(&all, book->identifier);
    aza_add_format(&all, "|%.*s|%d|", AZA_ARG(book->title), book->part_count);
    if (book->part_count) aza_add(&all, book->parts[0].path);
  }
  aza_add_byte(&all, 0);
  aza_add(&all, path);
  uint64_t key = aza_hash(aza_all(&all));
  aza_free(&all);
  return key;
}

static ReadPicture *picture(const ReadEpub *book, ReadPictureKind kind, bool alone, AzaArena **arena) {
  ReadPicture *p = aza_snap_with_arena(sizeof *p, arena);
  p->kind = kind;
  p->book = book;
  p->alone = alone;
  p->node = -1;
  if (book) aza_snap_also(p, aza_snap_hold(book));
  return p;
}

const ReadPicture *read_picture_image(const ReadEpub *book, AzaStr path, AzaStr words, bool alone) {
  AzaBuf bytes = {0};
  float w = 0, h = 0;
  Told is = UNKNOWN;
  static const size_t steps[] = {1024, 65536, PICTURE_BYTES};
  bool drawn = false;
  for (int32_t i = 0; i < 3 && is != KNOWN; i++) {              // a few keep it further on
    if (!file(book, path, steps[i], &bytes)) break;
    bool all = bytes.length < steps[i];
    if ((drawn = picture_is_drawing(aza_all(&bytes)))) break;
    is = size_of(aza_all(&bytes), &w, &h);
    if (is == UNKNOWN && (all || i)) is = read_picture_size(aza_all(&bytes), &w, &h) ? KNOWN : UNKNOWN;
    if (all) break;
  }
  const ReadMarkup *m = NULL;
  int32_t node = -1;
  bool own;
  if (drawn && file(book, path, DRAWING_BYTES, &bytes)) {
    ReadNames *names = book ? NULL : read_names_new();
    m = read_markup(aza_all(&bytes), names ? names : book->names, false);
    node = m ? svg_root(m) : -1;
    if (names) aza_snap_drop(names);
    is = node >= 0 && svg_size(m, node, &w, &h, &own) ? KNOWN : UNKNOWN;
  }
  aza_free(&bytes);
  if (is != KNOWN) {
    if (m) aza_snap_drop(m);
    return NULL;
  }
  AzaArena *arena;
  ReadPicture *p = picture(book, READ_IMAGE, alone, &arena);
  p->path = aza_put_str(arena, path);
  p->words = aza_put_str(arena, words);
  p->folder = aza_put_str(arena, read_folder(path));
  p->key = key_of(book, "image", path);
  p->markup = m;
  p->node = node;
  if (m) aza_snap_also(p, m);
  p->w = w, p->h = h;
  return p;
}

const ReadPicture *read_picture_drawing(const ReadEpub *book, AzaStr folder, const ReadMarkup *m, int32_t node, bool alone) {
  float w, h;
  bool own;
  if (!m || node < 0 || node >= m->count || !svg_size(m, node, &w, &h, &own)) return NULL;
  AzaArena *arena;
  ReadPicture *p = picture(book, READ_DRAWING, alone, &arena);
  p->markup = aza_snap_hold(m);
  aza_snap_also(p, m);
  p->node = node;
  p->folder = aza_put_str(arena, folder);
  p->w = w, p->h = h;
  AzaBuf all = {0};                                             // what is written in it, and where it stands
  aza_add_format(&all, "%.*s|%d|%d|%d|", AZA_ARG(folder), node, m->count, m->length);
  int32_t end = read_inside_end(m, node);
  for (int32_t i = node; i < end; i++) {
    const ReadNode *n = &m->nodes[i];
    if (!n->name) aza_add(&all, aza_bytes(m->units + n->start, (size_t)n->count * 2));
    else {
      aza_add(&all, read_name_text(m->names, n->name));
      for (int32_t k = 0; k < n->count; k++) aza_add_byte(&all, '='), aza_add(&all, m->attributes[n->start + k].value);
    }
    aza_add_byte(&all, '<');
    if (n->name == TAG_TITLE && !p->words.at) {
      AzaBuf words = {0};
      read_content(m, i, &words);
      p->words = aza_put_str(arena, aza_all(&words));
      aza_free(&words);
    }
  }
  p->key = key_of(book, "drawing", aza_all(&all));
  aza_free(&all);
  return p;
}

const ReadPicture *read_picture_rule(void) {
  AzaArena *arena;
  ReadPicture *p = picture(NULL, READ_RULE, true, &arena);
  p->key = key_of(NULL, "rule", AZA_NONE);
  return p;
}

// ---- how large it is drawn

void read_picture_fit(const ReadPicture *p, float wide, float high, float *w, float *h) {
  if (p->kind == READ_RULE) {
    *w = read_most(1, wide * .98f), *h = 12;
    return;
  }
  if (p->kind == READ_SOUND) {
    *w = read_most(1, floorf(read_least(wide, 512))), *h = read_most(1, read_least(high, 64));
    return;
  }
  double pw = p->w, ph = p->h;
  bool own = true;
  if (p->markup) {
    float fw, fh;
    svg_size(p->markup, p->node, &fw, &fh, &own);
  }
  if (!(pw > 0 && ph > 0)) pw = 16, ph = 9, own = false;        // a film that hasn't said
  bool large = p->alone && (!own || pw > wide * .5 || ph > high * .5);
  double times = fmin(large ? INFINITY : 1, fmin(wide / pw, high / ph));
  if (!p->alone && !own && p->kind == READ_VIDEO) times = fmin(wide / pw, high / ph);
  *w = (float)fmax(1, floor(pw * times + 1e-4)), *h = (float)fmax(1, floor(ph * times + 1e-4));
}

// ---- pixels

CGContextRef picture_context(uint8_t *pixels, int32_t w, int32_t h, size_t stride) {
  CGColorSpaceRef srgb = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
  CGContextRef on = CGBitmapContextCreate(pixels, (size_t)w, (size_t)h, 8, stride, srgb, (uint32_t)kCGImageAlphaPremultipliedFirst | (uint32_t)kCGBitmapByteOrder32Little);
  CGColorSpaceRelease(srgb);
  return on;
}

CGImageRef picture_decode(AzaStr bytes, int32_t w, int32_t h) {
  CGImageSourceRef source = source_of(bytes);
  if (!source) return NULL;
  size_t which = CGImageSourceGetCount(source) > 1 ? CGImageSourceGetPrimaryImageIndex(source) : 0;
  float wide, high;
  int32_t way;
  CGImageRef image = NULL;
  if (by_system(source, which, &wide, &high, &way)) {
    double times = fmin(1, fmax(w / (double)wide, h / (double)high));
    int32_t side = (int32_t)fmin(PICTURE_SIDE, fmax(1, ceil(fmax(wide, high) * times)));
    CFNumberRef most = CFNumberCreate(NULL, kCFNumberSInt32Type, &side);
    CFDictionaryRef how = options((const void *const[]){kCGImageSourceCreateThumbnailFromImageAlways, kCGImageSourceCreateThumbnailWithTransform,
      kCGImageSourceShouldCacheImmediately, kCGImageSourceThumbnailMaxPixelSize}, (const void *const[]){kCFBooleanTrue, kCFBooleanTrue, kCFBooleanTrue, most}, 4);
    image = CGImageSourceCreateThumbnailAtIndex(source, which, how);
    CFRelease(how);
    CFRelease(most);
  }
  CFRelease(source);
  return image;
}

static void place(CGImageRef image, CGContextRef on, int32_t w, int32_t h) {
  CGContextSetInterpolationQuality(on, (int32_t)CGImageGetWidth(image) == w && (int32_t)CGImageGetHeight(image) == h ? kCGInterpolationNone : kCGInterpolationHigh);
  CGContextDrawImage(on, CGRectMake(0, 0, w, h), image);
}

// A JPEG can be read at a half, a quarter or an eighth for less, and is then brought to its size once, straight into the pixels.
static bool paint_jpeg(AzaStr bytes, uint8_t *pixels, int32_t w, int32_t h, size_t stride) {
  CGImageSourceRef source = source_of(bytes);
  float wide, high;
  int32_t way;
  CGImageRef image = NULL;
  if (source && by_system(source, 0, &wide, &high, &way)) {
    double times = fmin((double)wide / w, (double)high / h);
    int32_t part = times >= 8 ? 8 : times >= 4 ? 4 : times >= 2 ? 2 : 1;
    CFNumberRef n = CFNumberCreate(NULL, kCFNumberSInt32Type, &part);
    CFDictionaryRef how = options((const void *const[]){kCGImageSourceSubsampleFactor, kCGImageSourceShouldCacheImmediately}, (const void *const[]){n, kCFBooleanTrue}, 2);
    image = CGImageSourceCreateImageAtIndex(source, 0, how);
    CFRelease(how);
    CFRelease(n);
  }
  if (source) CFRelease(source);
  CGContextRef on = image ? picture_context(pixels, w, h, stride) : NULL;
  if (on) {
    const CGAffineTransform turns[] = {{1, 0, 0, 1, 0, 0}, {-1, 0, 0, 1, w, 0}, {-1, 0, 0, -1, w, h}, {1, 0, 0, -1, 0, h},
      {0, -1, -1, 0, w, h}, {0, -1, 1, 0, 0, h}, {0, 1, 1, 0, 0, 0}, {0, 1, -1, 0, w, 0}};
    CGContextConcatCTM(on, turns[way - 1]);
    CGContextSetInterpolationQuality(on, kCGInterpolationHigh);
    CGContextDrawImage(on, way >= 5 ? CGRectMake(0, 0, h, w) : CGRectMake(0, 0, w, h), image);
  }
  CGContextRelease(on);
  CGImageRelease(image);
  return on != NULL;
}

bool picture_paint(AzaStr bytes, uint8_t *pixels, int32_t w, int32_t h, size_t stride) {
  if (STARTS(bytes, 0, "\xff\xd8\xff") && paint_jpeg(bytes, pixels, w, h, stride)) return true;
  CGImageRef image = picture_decode(bytes, w, h);
  if (!image) return false;
  CGContextRef on = picture_context(pixels, w, h, stride);
  if (on) place(image, on, w, h);
  CGContextRelease(on);
  CGImageRelease(image);
  return on != NULL;
}

bool read_picture_draw(const ReadPicture *p, uint8_t *pixels, int32_t w, int32_t h, size_t stride, uint32_t ink) {
  if (w < 1 || h < 1 || w > PICTURE_SIDE || h > PICTURE_SIDE || stride < (size_t)w * 4) return false;
  for (int32_t y = 0; y < h; y++) memset(pixels + (size_t)y * stride, 0, (size_t)w * 4);
  if (p->markup) return svg_draw(p->book, p->folder, p->markup, p->node, pixels, w, h, stride, ink, NULL);
  bool good = false;
  AzaBuf bytes = {0};
  if (p->kind == READ_IMAGE) good = file(p->book, p->path, PICTURE_BYTES, &bytes) && picture_paint(aza_all(&bytes), pixels, w, h, stride);
  else if (p->kind == READ_VIDEO) {
    good = file(p->book, p->poster, PICTURE_BYTES, &bytes) && picture_paint(aza_all(&bytes), pixels, w, h, stride);
    char path[1024];
    if (!good && read_picture_media_file(p, path, NULL)) {      // none in the book, or none that can be read: one out of the film
      CGImageRef image = media_frame(path, w, h);
      CGContextRef on = image ? picture_context(pixels, w, h, stride) : NULL;
      if (on) place(image, on, w, h);
      good = on != NULL;
      CGContextRelease(on);
      CGImageRelease(image);
    }
  } else if (p->kind == READ_RULE) {
    int32_t thick = h > 12 ? h / 12 : 1, wide = w * 3 / 10 > 0 ? w * 3 / 10 : 1;
    uint8_t color[4] = {(uint8_t)((ink & 255) * 77 / 255), (uint8_t)((ink >> 8 & 255) * 77 / 255), (uint8_t)((ink >> 16 & 255) * 77 / 255), 77};
    for (int32_t y = (h - thick) / 2; y < (h - thick) / 2 + thick; y++) {
      for (int32_t x = (w - wide) / 2; x < (w - wide) / 2 + wide; x++) memcpy(pixels + (size_t)y * stride + (size_t)x * 4, color, 4);
    }
    good = true;
  }
  aza_free(&bytes);
  return good;
}

// ---- covers

#define COVER_SIDE 1200

static bool encode(const uint8_t *pixels, int32_t w, int32_t h, size_t stride, AzaBuf *out) {
  CGContextRef on = picture_context((uint8_t *)(uintptr_t)pixels, w, h, stride);
  CGImageRef image = on ? CGBitmapContextCreateImage(on) : NULL;
  CFMutableDataRef data = CFDataCreateMutable(NULL, 0);
  CGImageDestinationRef to = image ? CGImageDestinationCreateWithData(data, CFSTR("public.jpeg"), 1, NULL) : NULL;
  bool good = false;
  if (to) {
    double quality = .85;
    CFNumberRef n = CFNumberCreate(NULL, kCFNumberDoubleType, &quality);
    CFDictionaryRef how = options((const void *const[]){kCGImageDestinationLossyCompressionQuality}, (const void *const[]){n}, 1);
    CGImageDestinationAddImage(to, image, how);
    good = CGImageDestinationFinalize(to);
    CFRelease(how);
    CFRelease(n);
    CFRelease(to);
  }
  if (good) aza_add(out, aza_bytes(CFDataGetBytePtr(data), (size_t)CFDataGetLength(data)));
  CFRelease(data);
  CGImageRelease(image);
  CGContextRelease(on);
  return good;
}

// On white, which is what is behind a see-through one. A drawing is made as large as a cover may be; a picture is never made larger than it is.
static bool cover(const ReadEpub *book, AzaStr folder, const ReadMarkup *m, int32_t node, AzaStr bytes, AzaBuf *out) {
  float w = 0, h = 0;
  bool own;
  if (m ? !svg_size(m, node, &w, &h, &own) : !read_picture_size(bytes, &w, &h)) return false;
  double times = COVER_SIDE / fmax(w, h);
  if (!m) times = fmin(1, times);
  int32_t wide = (int32_t)fmax(1, round(w * times)), high = (int32_t)fmax(1, round(h * times));
  size_t stride = (size_t)wide * 4;
  uint8_t *pixels = malloc(stride * (size_t)high);
  if (!pixels) return false;
  memset(pixels, 255, stride * (size_t)high);
  bool good = m ? svg_draw(book, folder, m, node, pixels, wide, high, stride, 0, NULL) : picture_paint(bytes, pixels, wide, high, stride);
  good = good && encode(pixels, wide, high, stride, out);
  free(pixels);
  return good;
}

static bool cover_of(const ReadEpub *book, AzaStr folder, AzaStr bytes, AzaBuf *out) {
  if (!picture_is_drawing(bytes)) return cover(book, folder, NULL, -1, bytes, out);
  ReadNames *names = read_names_new();
  const ReadMarkup *m = bytes.length <= DRAWING_BYTES ? read_markup(bytes, names, false) : NULL;
  int32_t node = m ? svg_root(m) : -1;
  bool good = node >= 0 && cover(book, folder, m, node, AZA_NONE, out);
  if (m) aza_snap_drop(m);
  aza_snap_drop(names);
  return good;
}
bool read_cover_jpeg(AzaStr bytes, AzaBuf *out) { return cover_of(NULL, AZA_NONE, bytes, out); }

bool read_cover(const ReadEpub *book, AzaBuf *out) {
  AzaBuf bytes = {0};
  bool good = file(book, book->cover, PICTURE_BYTES, &bytes) && cover_of(book, read_folder(book->cover), aza_all(&bytes), out);
  aza_free(&bytes);
  if (good || !book->part_count) return good;
  const ReadMarkup *m = read_epub_markup(book, 0);              // a first page that is a drawing, and nothing else to speak of
  int32_t node = m ? svg_root(m) : -1;
  if (node >= 0) {
    AzaBuf page = {0}, inside = {0};
    int32_t body = read_first(m, 0, "body");
    read_content(m, body >= 0 ? body : 0, &page);
    read_content(m, node, &inside);
    if (page.length <= inside.length + 256) good = cover(book, read_folder(book->parts[0].path), m, node, AZA_NONE, out);
    aza_free(&page);
    aza_free(&inside);
  }
  if (m) aza_snap_drop(m);
  return good;
}

// ---- sound and film

#define MEDIA_BYTES ((size_t)1 << 30)                           // the largest film, and what all of them together may take

// A film's size stands in its `moov`, which comes at its start, or after everything else.
static Told film_size(AzaStr s, float *w, float *h) {
  Box b;
  bool cut = false;
  if (!STARTS(s, 4, "ftyp")) return UNKNOWN;
  while (box(&s, &b, &cut)) {
    if (!aza_same(b.type, AZA_STR("moov"))) continue;
    if (cut) return MORE;
    Box track, head;
    while (box(&b.inside, &track, &cut)) {
      if (!aza_same(track.type, AZA_STR("trak"))) continue;
      while (box(&track.inside, &head, &cut)) {
        if (!aza_same(head.type, AZA_STR("tkhd")) || head.inside.length < 84) continue;
        AzaStr t = head.inside;
        size_t at = t.at[0] ? 52 : 40;                          // its matrix, and then how large it is
        if (t.length < at + 44) continue;
        bool turned = aza_be32(t.at + at) == 0 && aza_be32(t.at + at + 4) != 0;
        if (told(aza_be32(t.at + at + 36) / 65536., aza_be32(t.at + at + 40) / 65536., turned ? 6 : 1, w, h) == KNOWN) return KNOWN;
      }
    }
    return UNKNOWN;
  }
  return MORE;
}

const ReadPicture *read_picture_media(const ReadEpub *book, AzaStr path, AzaStr poster, bool video, bool alone) {
  AzaBuf bytes = {0};
  if (!file(book, path, 65536, &bytes)) return aza_free(&bytes), NULL;
  AzaArena *arena;
  ReadPicture *p = picture(book, video ? READ_VIDEO : READ_SOUND, alone, &arena);
  p->path = aza_put_str(arena, path);
  p->poster = aza_put_str(arena, poster);
  p->key = key_of(book, video ? "video" : "sound", path);
  if (video) {
    Told is = film_size(aza_all(&bytes), &p->w, &p->h);
    if (is != KNOWN && poster.length) {
      const ReadPicture *still = read_picture_image(book, poster, AZA_NONE, alone);
      if (still) p->w = still->w, p->h = still->h, is = KNOWN, aza_snap_drop(still);
    }
    if (is == MORE && file(book, path, MEDIA_BYTES, &bytes)) film_size(aza_all(&bytes), &p->w, &p->h);
  }
  aza_free(&bytes);
  return p;
}

// The system goes by a file's ending, and books are wrong about theirs: what it is says so itself.
static const char *ending(AzaStr s, bool video, AzaStr type, AzaStr path) {
  if (STARTS(s, 4, "ftyp")) return STARTS(s, 8, "qt") ? "mov" : STARTS(s, 8, "M4A") || STARTS(s, 8, "M4B") || !video ? "m4a" : "mp4";
  if (STARTS(s, 0, "ID3")) return "mp3";
  if (s.length > 1 && (uint8_t)s.at[0] == 0xFF && ((uint8_t)s.at[1] & 0xE0) == 0xE0) return ((uint8_t)s.at[1] & 6) == 0 ? "aac" : "mp3";
  if (STARTS(s, 0, "RIFF") && STARTS(s, 8, "WAVE")) return "wav";
  if (STARTS(s, 0, "OggS")) return aza_find(aza_upto(s, 64), AZA_STR("OpusHead")) >= 0 ? "opus" : "ogg";
  if (STARTS(s, 0, "\x1a\x45\xdf\xa3")) return "webm";
  if (STARTS(s, 0, "fLaC")) return "flac";
  if (STARTS(s, 0, "FORM") && STARTS(s, 8, "AIF")) return "aiff";
  if (STARTS(s, 0, "caff")) return "caf";
  static const char *const known[] = {"mp3", "m4a", "m4v", "mp4", "mov", "aac", "wav", "ogg", "opus", "webm", "flac"};
  for (size_t i = 0; i < sizeof known / sizeof *known; i++) {
    size_t length = strlen(known[i]);
    if (path.length > length && path.at[path.length - length - 1] == '.' && !strncasecmp(path.at + path.length - length, known[i], length)) return known[i];
  }
  return aza_same(type, AZA_STR("audio/mpeg")) ? "mp3" : video ? "mp4" : "m4a";
}

static bool media_folder(char out[1024], AzaError *error) {
  AzaBuf path = {0};
  CFBundleRef app = CFBundleGetMainBundle();
  CFStringRef name = app ? CFBundleGetIdentifier(app) : NULL;
  const char *home = name ? getenv("HOME") : NULL;               // the app's own, where it lives in a box
  char text[1024];
  if (home && CFStringGetCString(name, text, sizeof text, kCFStringEncodingUTF8)) aza_add_format(&path, "%s/Library/Caches/%s/media", home, text);
  else if (confstr(_CS_DARWIN_USER_TEMP_DIR, text, sizeof text)) aza_add_format(&path, "%sread-media", text);   // no app: a test
  bool good = path.length && path.length < 896 && aza_make_folders(path.at, error);
  if (good) memcpy(out, path.at, path.length + 1);
  else if (path.length >= 896 || !path.length) aza_fail(error, AZA_FAILED, "There's nowhere to put it.");
  aza_free(&path);
  return good;
}

// The ones played longest ago go when all of them take too much.
static void tidy_media(const char *folder, const char *keep) {
  for (int32_t round = 0; round < 1024; round++) {
    DIR *all = opendir(folder);
    if (!all) return;
    char path[1280], oldest[1280] = "";
    struct stat of;
    int64_t bytes = 0, when = INT64_MAX;
    for (struct dirent *e; (e = readdir(all));) {
      if (e->d_name[0] == '.' || snprintf(path, sizeof path, "%s/%s", folder, e->d_name) >= (int)sizeof path || stat(path, &of) || !S_ISREG(of.st_mode)) continue;
      bytes += of.st_size;
      if (of.st_mtimespec.tv_sec < when && strcmp(path, keep)) when = of.st_mtimespec.tv_sec, memcpy(oldest, path, sizeof oldest);
    }
    closedir(all);
    if (bytes <= (int64_t)MEDIA_BYTES || !*oldest) return;
    unlink(oldest);
  }
}

bool read_picture_media_file(const ReadPicture *p, char path[1024], AzaError *error) {
  if (p->kind != READ_SOUND && p->kind != READ_VIDEO) return aza_fail(error, AZA_FAILED, "That can't be played.");
  char folder[1024];
  if (!media_folder(folder, error)) return false;
  const ReadZipEntry *entry = p->book ? read_zip_find(p->book->zip, p->path) : NULL;
  AzaBuf head = {0};
  if (!file(p->book, p->path, 1024, &head)) return aza_free(&head), aza_fail(error, AZA_MISSING, "It isn't in this book.");
  const char *end = ending(aza_all(&head), p->kind == READ_VIDEO, p->book ? read_epub_type(p->book, p->path) : AZA_NONE, p->path);
  int64_t size = entry ? (int64_t)entry->size : -1;             // named by what is in it: two books' `1.mp3` are two files, and the same one twice is one
  snprintf(path, 1024, "%s/%016llx-%08x-%llx.%s", folder, entry ? aza_hash(aza_all(&head)) ^ p->key : p->key, entry ? entry->crc : 0, (long long)size, end);
  aza_free(&head);
  if (size >= 0 && aza_file_size(path) == size) {
    utimes(path, NULL);
    return true;
  }
  static pthread_mutex_t one = PTHREAD_MUTEX_INITIALIZER;       // a page's player and its poster may both ask
  pthread_mutex_lock(&one);
  AzaBuf bytes = {0};
  bool good = (size >= 0 && aza_file_size(path) == size) ||
    ((file(p->book, p->path, MEDIA_BYTES, &bytes) || aza_fail(error, AZA_MALFORMED, "This part of the book is damaged.")) && aza_write_file(path, aza_all(&bytes), error));
  aza_free(&bytes);
  if (good) tidy_media(folder, path);
  pthread_mutex_unlock(&one);
  return good;
}
