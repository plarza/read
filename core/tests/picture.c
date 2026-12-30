// Pictures in a book made here: how large each says it is, held against the system's own answer; how it is drawn; covers; sound and film.
#include "page/picture_inside.h"
#include "tests/test.h"

#include <ImageIO/ImageIO.h>
#include <math.h>
#include <unistd.h>
#include <zlib.h>

// ---- a book

typedef struct { AzaBuf all, list; int count; } Pack;
static void le(AzaBuf *b, uint32_t n, int bytes) { for (; bytes--; n >>= 8) aza_add_byte(b, (uint8_t)n); }
static void put(Pack *p, const char *name, AzaStr s) {          // stored as it is
  uint32_t crc = (uint32_t)crc32(0, (const Bytef *)s.at, (uInt)s.length), at = (uint32_t)p->all.length;
  for (int k = 0; k < 2; k++) {
    AzaBuf *b = k ? &p->list : &p->all;
    aza_add(b, k ? aza_bytes("PK\1\2\24\0\24\0\0\0\0\0\0\0\0\0", 16) : aza_bytes("PK\3\4\24\0\0\0\0\0\0\0\0\0", 14));
    le(b, crc, 4), le(b, (uint32_t)s.length, 4), le(b, (uint32_t)s.length, 4), le(b, (uint32_t)strlen(name), 2), le(b, 0, 2);
    if (k) le(b, 0, 2), le(b, 0, 2), le(b, 0, 2), le(b, 0, 4), le(b, at, 4);
    aza_add_text(b, name);
    if (!k) aza_add(b, s);
  }
  p->count++;
}
static const char *written(Pack *p) {
  static char path[1024];
  char folder[900];
  confstr(_CS_DARWIN_USER_TEMP_DIR, folder, sizeof folder);
  snprintf(path, sizeof path, "%sread-picture-%d.epub", folder, getpid());
  uint32_t at = (uint32_t)p->all.length;
  aza_add(&p->all, aza_all(&p->list));
  aza_add(&p->all, aza_bytes("PK\5\6\0\0\0\0", 8));
  le(&p->all, (uint32_t)p->count, 2), le(&p->all, (uint32_t)p->count, 2), le(&p->all, (uint32_t)p->list.length, 4), le(&p->all, at, 4), le(&p->all, 0, 2);
  CHECK(aza_write_file(path, aza_all(&p->all), NULL));
  aza_free(&p->all), aza_free(&p->list);
  *p = (Pack){0};
  return path;
}
static Pack packed(const char *title, const char *cover) {
  Pack p = {0};
  AzaBuf s = {0};
  put(&p, "mimetype", AZA_STR("application/epub+zip"));
  put(&p, "META-INF/container.xml", AZA_STR("<?xml version='1.0'?><container version='1.0' xmlns='urn:oasis:names:tc:opendocument:xmlns:container'><rootfiles><rootfile full-path='O/content.opf' "
    "media-type='application/oebps-package+xml'/></rootfiles></container>"));
  aza_add_format(&s, "<?xml version='1.0'?><package xmlns='http://www.idpf.org/2007/opf' version='3.0' unique-identifier='i'><metadata xmlns:dc='http://purl.org/dc/elements/1.1/'><dc:title>%s</dc:title>"
    "<dc:identifier id='i'>urn:x:%s</dc:identifier><dc:language>en</dc:language></metadata><manifest><item id='c' href='c.xhtml' media-type='application/xhtml+xml'/>%s"
    "<item id='s' href='s/tone' media-type='audio/mp4'/></manifest><spine><itemref idref='c'/></spine></package>", title, title, cover);
  put(&p, "O/content.opf", aza_all(&s));
  aza_free(&s);
  return p;
}

// ---- pictures made here: four quarters, red, green, blue and white from the top left on

static AzaBuf encoded(const char *type, int w, int h, int way, CFStringRef space, int bits) {
  AzaBuf out = {0};
  CGColorSpaceRef in = CGColorSpaceCreateWithName(space);
  bool grey = CGColorSpaceGetNumberOfComponents(in) == 1;
  uint32_t info = grey ? (uint32_t)kCGImageAlphaNone : bits == 16 ? (uint32_t)kCGImageAlphaPremultipliedLast | (uint32_t)kCGBitmapByteOrder16Little : (uint32_t)kCGImageAlphaNoneSkipLast;
  CGContextRef on = CGBitmapContextCreate(NULL, (size_t)w, (size_t)h, (size_t)bits, 0, in, info);
  static const CGFloat colors[4][4] = {{1, 0, 0, 1}, {0, 1, 0, 1}, {0, 0, 1, 1}, {1, 1, 1, 1}};
  for (int i = 0; i < 4; i++) {
    CGContextSetFillColorSpace(on, in);
    if (grey) CGContextSetFillColor(on, (const CGFloat[]){i * .25, 1});
    else CGContextSetFillColor(on, colors[i]);
    CGContextFillRect(on, CGRectMake(i % 2 * (w / 2), i < 2 ? h / 2 : 0, w / 2, h / 2));
  }
  CGImageRef image = CGBitmapContextCreateImage(on);
  CFMutableDataRef data = CFDataCreateMutable(NULL, 0);
  CFStringRef kind = CFStringCreateWithCString(NULL, type, kCFStringEncodingUTF8);
  int frames = !strcmp(type, "com.compuserve.gif") ? 3 : 1;
  CGImageDestinationRef to = CGImageDestinationCreateWithData(data, kind, (size_t)frames, NULL);
  if (to) {
    double best = 1;
    CFNumberRef n = CFNumberCreate(NULL, kCFNumberIntType, &way), q = CFNumberCreate(NULL, kCFNumberDoubleType, &best);
    CFDictionaryRef said = CFDictionaryCreate(NULL, (const void *[]){kCGImagePropertyOrientation, kCGImageDestinationLossyCompressionQuality}, (const void *[]){n, q}, 2, &kCFTypeDictionaryKeyCallBacks,
      &kCFTypeDictionaryValueCallBacks);
    CGImageDestinationAddImage(to, image, said);
    CGContextFillRect(on, CGRectMake(0, 0, w, h));              // a later frame is all white
    CGImageRef later = CGBitmapContextCreateImage(on);
    for (int i = 1; i < frames; i++) CGImageDestinationAddImage(to, later, NULL);
    if (CGImageDestinationFinalize(to)) aza_add(&out, aza_bytes(CFDataGetBytePtr(data), (size_t)CFDataGetLength(data)));
    CGImageRelease(later);
    CFRelease(said), CFRelease(n), CFRelease(q), CFRelease(to);
  }
  CFRelease(kind), CFRelease(data), CGImageRelease(image), CGContextRelease(on), CGColorSpaceRelease(in);
  return out;
}

static bool system_size(AzaStr s, float *w, float *h) {
  CFDataRef data = CFDataCreate(NULL, (const UInt8 *)s.at, (CFIndex)s.length);
  CGImageSourceRef from = CGImageSourceCreateWithData(data, NULL);
  CFDictionaryRef said = from ? CGImageSourceCopyPropertiesAtIndex(from, CGImageSourceGetPrimaryImageIndex(from), NULL) : NULL;
  double n[3] = {0, 0, 1};
  const CFStringRef keys[] = {kCGImagePropertyPixelWidth, kCGImagePropertyPixelHeight, kCGImagePropertyOrientation};
  for (int i = 0; said && i < 3; i++) if (CFDictionaryContainsKey(said, keys[i])) CFNumberGetValue(CFDictionaryGetValue(said, keys[i]), kCFNumberDoubleType, &n[i]);
  *w = (float)(n[2] >= 5 ? n[1] : n[0]), *h = (float)(n[2] >= 5 ? n[0] : n[1]);
  if (said) CFRelease(said);
  if (from) CFRelease(from);
  CFRelease(data);
  return *w > 0;
}
static AzaBuf vector(const char *name) {
  AzaBuf out = {0};
  char path[256];
  snprintf(path, sizeof path, "tests/vectors/pictures/%s", name);
  CHECK(aza_read_file(&out, path, NULL));
  return out;
}

static void as_the_system(const char *name, AzaBuf *s) {
  float w = 0, h = 0, sw, sh;
  CHECK(read_picture_size(aza_all(s), &w, &h));
  CHECK(system_size(aza_all(s), &sw, &sh));
  if (w != sw || h != sh) fprintf(stderr, "%s: %g by %g, and the system says %g by %g\n", name, (double)w, (double)h, (double)sw, (double)sh);
  CHECK(w == sw && h == sh);
  for (size_t cut = 0; cut < s->length; cut += 1 + cut / 8) {   // the first bytes tell the same, or that they can't
    char *part = malloc(cut + 1);
    memcpy(part, s->at, cut);
    float pw = 0, ph = 0;
    if (read_picture_size((AzaStr){part, cut}, &pw, &ph) && (pw != w || ph != h)) {
      fprintf(stderr, "%s, its first %zu bytes: %g by %g\n", name, cut, (double)pw, (double)ph);
      CHECK(false);
    }
    free(part);
  }
}

static void sizes(void) {
  static const char *const types[] = {"public.jpeg", "public.png", "com.compuserve.gif", "public.tiff", "public.heic", "com.microsoft.bmp", "public.avif", "public.jpeg-2000"};
  for (size_t t = 0; t < sizeof types / sizeof *types; t++) for (int way = 1; way <= 8; way++) {
    AzaBuf s = encoded(types[t], 48, 32, way, kCGColorSpaceSRGB, 8);
    if (!s.length) break;                                       // the system can't write that one
    as_the_system(types[t], &s);
    aza_free(&s);
  }
  static const char *const files[] = {"lossy.webp", "lossless.webp", "ten.avif", "turned.avif"};
  for (size_t i = 0; i < sizeof files / sizeof *files; i++) {
    AzaBuf s = vector(files[i]);
    as_the_system(files[i], &s);
    aza_free(&s);
  }
  // Told by a WebP's outermost box, with what says it is turned after its pixels.
  AzaBuf s = {0};
  aza_add(&s, aza_bytes("RIFF\x3c\0\0\0WEBPVP8X\x0a\0\0\0\x08\0\0\0\x63\0\0\x31\0\0ALPH\4\0\0\0abcdEXIF\x1a\0\0\0II*\0\x08\0\0\0\1\0\x12\1\3\0\1\0\0\0\6\0\0\0\0\0\0\0", 76));
  float w, h;
  CHECK(!read_picture_size(aza_upto(aza_all(&s), 40), &w, &h));
  CHECK(read_picture_size(aza_all(&s), &w, &h) && w == 50 && h == 100);
  aza_free(&s);
  CHECK(read_picture_size(AZA_STR("\xEF\xBB\xBF<?xml version='1.0'?><!-- a --><svg xmlns='http://www.w3.org/2000/svg' width='30' height='40'><g><pa"), &w, &h) && w == 30 && h == 40);
  AzaBuf wide = {0};
  aza_add(&wide, AZA_STR("\xFF\xFE"));
  for (const char *c = "<svg xmlns='http://www.w3.org/2000/svg' width='30' height='40'/>"; *c; c++) aza_add_byte(&wide, (uint8_t)*c), aza_add_byte(&wide, 0);
  CHECK(read_picture_size(aza_all(&wide), &w, &h) && w == 30 && h == 40);
  aza_free(&wide);
  CHECK(!read_picture_size(AZA_STR("GIF89a\0\0\0\0\0\0"), &w, &h));
  CHECK(!read_picture_size(AZA_NONE, &w, &h));
  CHECK(!read_picture_size(AZA_STR("hello, this is no picture at all, only words"), &w, &h));
}

// ---- drawing

static uint32_t at(const uint8_t *p, int w, int x, int y) { return aza_le32(p + ((size_t)y * (size_t)w + (size_t)x) * 4); }   // 0xaarrggbb
static bool near(uint32_t a, uint32_t b, int off) {
  for (int i = 0; i < 32; i += 8) if (abs((int)(a >> i & 255) - (int)(b >> i & 255)) > off) return false;
  return true;
}
#define CHECK_NEAR(got, want, off)                                                                   \
  do {                                                                                               \
    uint32_t is = (got), should = (want);                                                            \
    if (!near(is, should, off)) fprintf(stderr, "line %d: is %08x, not %08x\n", __LINE__, is, should);      \
    CHECK(near(is, should, off));                                                                    \
  } while (0)

static void quarters(AzaStr s, int w, int h, int off) {
  uint8_t *p = calloc((size_t)w * (size_t)h, 4);
  CHECK(picture_paint(s, p, w, h, (size_t)w * 4));
  CHECK_NEAR(at(p, w, w / 4, h / 4), 0xFFFF0000, off);
  CHECK_NEAR(at(p, w, w * 3 / 4, h / 4), 0xFF00FF00, off);
  CHECK_NEAR(at(p, w, w / 4, h * 3 / 4), 0xFF0000FF, off);
  CHECK_NEAR(at(p, w, w * 3 / 4, h * 3 / 4), 0xFFFFFFFF, off);
  free(p);
}

static void drawn(void) {
  static const char *const types[] = {"public.jpeg", "public.png", "com.compuserve.gif", "public.tiff"};
  for (size_t t = 0; t < 4; t++) {
    AzaBuf s = encoded(types[t], 64, 64, 1, kCGColorSpaceSRGB, 8);
    quarters(aza_all(&s), 64, 64, 6);
    quarters(aza_all(&s), 16, 16, 12);
    quarters(aza_all(&s), 200, 100, 12);                        // larger, and in another shape
    aza_free(&s);
  }
  AzaBuf wide = encoded("public.png", 64, 64, 1, kCGColorSpaceDisplayP3, 16);   // colours beyond sRGB's go to its edge
  quarters(aza_all(&wide), 64, 64, 6);
  aza_free(&wide);
  AzaBuf ten = vector("ten.avif");
  uint8_t p[40 * 30 * 4] = {0};
  CHECK(picture_paint(aza_all(&ten), p, 40, 30, 160));
  CHECK_NEAR(at(p, 40, 20, 15), 0xFF00FF00, 12);
  aza_free(&ten);
  // The right way up, whichever of the eight it is: a picture in a camera held so that its top left is red.
  for (int way = 1; way <= 8; way++) {
    AzaBuf s = encoded("public.jpeg", 64, 32, way, kCGColorSpaceSRGB, 8);
    static const uint32_t top_left[] = {0, 0xFFFF0000, 0xFF00FF00, 0xFFFFFFFF, 0xFF0000FF, 0xFFFF0000, 0xFF0000FF, 0xFFFFFFFF, 0xFF00FF00};
    int w = way >= 5 ? 32 : 64, h = way >= 5 ? 64 : 32;
    uint8_t *q = calloc((size_t)w * (size_t)h, 4);
    CHECK(picture_paint(aza_all(&s), q, w, h, (size_t)w * 4));
    CHECK_NEAR(at(q, w, w / 4, h / 4), top_left[way], 12);
    free(q);
    aza_free(&s);
  }
  AzaBuf grey = encoded("public.png", 64, 64, 1, kCGColorSpaceGenericGrayGamma2_2, 8);
  uint8_t q[64 * 64 * 4];
  CHECK(picture_paint(aza_all(&grey), q, 64, 64, 256));
  CHECK_NEAR(at(q, 64, 48, 16), 0xFF404040, 6);
  aza_free(&grey);
  AzaBuf cut = encoded("public.png", 64, 64, 1, kCGColorSpaceSRGB, 8);
  for (size_t length = 0; length < cut.length; length += 7) picture_paint(aza_upto(aza_all(&cut), length), q, 64, 64, 256);
  aza_free(&cut);
}

static void fits(void) {
  float w, h;
  ReadPicture p = {.kind = READ_IMAGE, .w = 100, .h = 50, .alone = true};
  read_picture_fit(&p, 300, 600, &w, &h);
  CHECK(w == 100 && h == 50);                                   // a small one stays as it is
  p.w = 200, p.h = 100;
  read_picture_fit(&p, 300, 600, &w, &h);
  CHECK(w == 300 && h == 150);                                  // a large one takes the page
  p.alone = false;
  read_picture_fit(&p, 300, 600, &w, &h);
  CHECK(w == 200 && h == 100);
  p = (ReadPicture){.kind = READ_IMAGE, .w = 1000, .h = 3000, .alone = true};
  read_picture_fit(&p, 300, 600, &w, &h);
  CHECK(w == 200 && h == 600);
  p = (ReadPicture){.kind = READ_IMAGE, .w = 100000, .h = 1};
  read_picture_fit(&p, 300, 600, &w, &h);
  CHECK(w == 300 && h == 1);
  p = (ReadPicture){.kind = READ_VIDEO, .alone = true};
  read_picture_fit(&p, 320, 600, &w, &h);
  CHECK(w == 320 && h == 180);
  const ReadPicture *rule = read_picture_rule();
  read_picture_fit(rule, 300, 600, &w, &h);
  CHECK(w == 294 && h == 12);
  uint8_t line[60 * 12 * 4];
  CHECK(read_picture_draw(rule, line, 60, 12, 240, 0xFFFFFF));
  CHECK_NEAR(at(line, 60, 30, 5), 0x4D4D4D4D, 2);
  CHECK_NEAR(at(line, 60, 2, 5), 0, 0);
  aza_snap_drop(rule);
}

// ---- a whole book

#define SVG_START "<svg xmlns='http://www.w3.org/2000/svg' xmlns:xlink='http://www.w3.org/1999/xlink' "

static void in_a_book(void) {
  AzaBuf jpeg = encoded("public.jpeg", 640, 320, 6, kCGColorSpaceSRGB, 8), png = encoded("public.png", 64, 64, 1, kCGColorSpaceSRGB, 8), film = vector("film.mp4"), first = vector("first.mp4"), tone = vector("tone.m4a");
  Pack pack = packed("Pictures", "<item id='p' href='i/cover.svg' media-type='image/svg+xml' properties='cover-image'/>");
  put(&pack, "O/c.xhtml", AZA_STR("<html xmlns='http://www.w3.org/1999/xhtml'><head><link rel='stylesheet' href='s/a.css'/></head><body><p>a</p>" SVG_START "viewBox='0 0 100 200'><title>A  leaf</title>"
    "<image class='x' xlink:href='i/a.png' width='100' height='100'/><rect class='x' y='100' width='100' height='100'/></svg></body></html>"));
  put(&pack, "O/s/a.css", AZA_STR("svg .x{fill:#0f0}"));
  put(&pack, "O/i/a.png", aza_all(&png));
  put(&pack, "O/i/a.jpg", aza_all(&jpeg));
  put(&pack, "O/i/cover.svg", AZA_STR(SVG_START "viewBox='0 0 100 150'><image xlink:href='a.png' width='100' height='150' preserveAspectRatio='none'/></svg>"));
  put(&pack, "O/s/film.webm", aza_all(&film));
  put(&pack, "O/s/first.mp4", aza_all(&first));
  put(&pack, "O/s/tone", aza_all(&tone));
  AzaBuf font = {0};
  CHECK(aza_read_file(&font, "/System/Library/Fonts/Supplemental/Wingdings.ttf", NULL));   // whose n is a black square
  put(&pack, "O/f/own.ttf", aza_all(&font));
  aza_free(&font);
  put(&pack, "O/i/parts.svg", AZA_STR(SVG_START "><defs><g id='half'><rect width='50' height='100' fill='#00f'/></g></defs></svg>"));
  put(&pack, "O/i/more.svg", AZA_STR(SVG_START "viewBox='0 0 100 100'><style>@font-face{font-family:Own;src:local('x'),url(../f/own.ttf)}</style><use href='parts.svg#half'/>"
    "<text x='50' y='80' font-size='50' font-family=\"'Own', serif\" fill='#0f0'>n</text><image x='90' y='90' width='10' height='10' href='more.svg'/></svg>"));
  AzaError error = {0};
  const char *path = written(&pack);
  const ReadEpub *book = read_epub(path, &error);
  CHECK(book);
  if (!book) return;

  const ReadPicture *a = read_picture_image(book, AZA_STR("O/i/a.jpg"), AZA_STR("a photo"), true), *b = read_picture_image(book, AZA_STR("O/i/a.jpg"), AZA_NONE, false);
  const ReadPicture *c = read_picture_image(book, AZA_STR("O/i/a.png"), AZA_NONE, true), *svg = read_picture_image(book, AZA_STR("O/i/cover.svg"), AZA_NONE, true);
  CHECK(a && b && c && svg);
  CHECK(a->w == 320 && a->h == 640);
  CHECK_STR(a->words, "a photo");
  CHECK(a->key == b->key && a->key != c->key);
  CHECK(!read_picture_image(book, AZA_STR("O/i/none.png"), AZA_NONE, true));
  CHECK(!read_picture_image(book, AZA_STR("O/s/tone"), AZA_NONE, true));
  uint8_t p[80 * 160 * 4];
  CHECK(read_picture_draw(a, p, 80, 160, 320, 0));
  CHECK_NEAR(at(p, 80, 20, 40), 0xFF0000FF, 12);
  CHECK(read_picture_draw(svg, p, 80, 120, 320, 0));
  CHECK_NEAR(at(p, 80, 20, 30), 0xFFFF0000, 6);
  CHECK_NEAR(at(p, 80, 60, 90), 0xFFFFFFFF, 6);
  const ReadPicture *more = read_picture_image(book, AZA_STR("O/i/more.svg"), AZA_NONE, true);
  CHECK(more && read_picture_draw(more, p, 80, 80, 320, 0));
  CHECK_NEAR(at(p, 80, 20, 20), 0xFF0000FF, 2);                 // out of another file
  CHECK_NEAR(at(p, 80, 58, 50), 0xFF00FF00, 2);                 // in the book's own font
  CHECK_NEAR(at(p, 80, 73, 74), 0xFF0000FF, 40);                // itself in itself, as deep as it goes
  aza_snap_drop(more);
  CHECK(!read_picture_draw(a, p, 0, 5, 320, 0) && !read_picture_draw(a, p, 80, 5, 10, 0));

  const ReadMarkup *m = read_epub_markup(book, 0);
  int32_t node = svg_root(m);
  const ReadPicture *drawing = read_picture_drawing(book, AZA_STR("O"), m, node, true), *again = read_picture_drawing(book, AZA_STR("O"), m, node, true);
  CHECK(drawing && drawing->kind == READ_DRAWING && drawing->w == 100 && drawing->h == 200);
  CHECK_STR(drawing->words, "A leaf");
  CHECK(drawing->key == again->key && drawing->key != svg->key);
  float w, h;
  read_picture_fit(drawing, 300, 400, &w, &h);
  CHECK(w == 200 && h == 400);                                  // only its shape is said: as large as there is room
  CHECK(read_picture_draw(drawing, p, 80, 160, 320, 0));
  CHECK_NEAR(at(p, 80, 20, 20), 0xFFFF0000, 6);                 // the picture in it
  CHECK_NEAR(at(p, 80, 40, 120), 0xFF00FF00, 2);                // and its colour, out of the page's own sheet
  CHECK(!read_picture_drawing(book, AZA_NONE, m, -1, true) && !read_picture_drawing(book, AZA_NONE, m, m->count, true));

  const ReadPicture *movie = read_picture_media(book, AZA_STR("O/s/film.webm"), AZA_NONE, true, true), *soon = read_picture_media(book, AZA_STR("O/s/first.mp4"), AZA_STR("O/i/a.png"), true, true);
  const ReadPicture *sound = read_picture_media(book, AZA_STR("O/s/tone"), AZA_NONE, false, false);
  CHECK(movie && soon && sound && !read_picture_media(book, AZA_STR("O/s/none"), AZA_NONE, false, false));
  CHECK(movie->w == 64 && movie->h == 48 && soon->w == 64 && soon->h == 48);
  char file[1024], other[1024], third[1024];
  CHECK(read_picture_media_file(movie, file, &error) && read_picture_media_file(soon, other, &error) && read_picture_media_file(sound, third, &error));
  CHECK(aza_ends(aza_str(file), AZA_STR(".mp4")) && aza_ends(aza_str(third), AZA_STR(".m4a")) && strcmp(file, other));
  AzaBuf back = {0};
  CHECK(aza_read_file(&back, file, NULL) && aza_same(aza_all(&back), aza_all(&film)));
  aza_free(&back);
  CHECK(read_picture_media_file(movie, other, &error) && !strcmp(file, other));
  CHECK(!read_picture_media_file(a, other, NULL));
  uint8_t still[64 * 48 * 4];
  CHECK(read_picture_draw(movie, still, 64, 48, 256, 0));
  CHECK_NEAR(at(still, 64, 32, 24), 0xFF20FF00, 48);            // as video has it: red for half a second, then green
  CHECK(read_picture_draw(soon, still, 64, 48, 256, 0));
  CHECK_NEAR(at(still, 64, 8, 8), 0xFFFF0000, 6);
  CHECK(!read_picture_draw(sound, still, 64, 48, 256, 0));
  read_picture_fit(sound, 300, 600, &w, &h);
  CHECK(w == 300 && h == 64);
  unlink(file), unlink(third);
  if (read_picture_media_file(soon, other, NULL)) unlink(other);

  AzaBuf cover = {0};
  CHECK(read_cover(book, &cover) && read_picture_size(aza_all(&cover), &w, &h) && w == 800 && h == 1200);
  quarters(aza_all(&cover), 80, 120, 12);
  aza_free(&cover);
  const ReadPicture *all[] = {a, b, c, svg, drawing, again, movie, soon, sound};
  for (size_t i = 0; i < 9; i++) aza_snap_drop(all[i]);
  aza_snap_drop(m);
  aza_snap_drop(book);

  pack = packed("Drawn", "");                                   // no cover but a first page that is one drawing
  put(&pack, "O/c.xhtml", AZA_STR("<html xmlns='http://www.w3.org/1999/xhtml'><body>" SVG_START "width='100%' height='100%' viewBox='0 0 300 400'><rect width='300' height='400' fill='#00f'/><text>A Title</text></svg></body></html>"));
  book = read_epub(written(&pack), &error);
  CHECK(book && read_cover(book, &cover) && read_picture_size(aza_all(&cover), &w, &h) && w == 900 && h == 1200);
  aza_free(&cover);
  if (book) aza_snap_drop(book);
  unlink(path);
  aza_free(&jpeg), aza_free(&png), aza_free(&film), aza_free(&first), aza_free(&tone);
}

static void covers(void) {
  float w, h;
  AzaBuf large = encoded("public.jpeg", 3000, 2000, 1, kCGColorSpaceSRGB, 8), small = encoded("public.png", 90, 60, 1, kCGColorSpaceSRGB, 8), out = {0};
  CHECK(read_cover_jpeg(aza_all(&large), &out) && read_picture_size(aza_all(&out), &w, &h) && w == 1200 && h == 800);
  CHECK(aza_starts(aza_all(&out), AZA_STR("\xff\xd8\xff")));
  aza_clear(&out);
  CHECK(read_cover_jpeg(aza_all(&small), &out) && read_picture_size(aza_all(&out), &w, &h) && w == 90 && h == 60);
  aza_clear(&out);
  CHECK(read_cover_jpeg(AZA_STR(SVG_START "width='2' height='4'><circle cx='1' cy='1' r='1' fill='red'/></svg>"), &out) && read_picture_size(aza_all(&out), &w, &h) && w == 600 && h == 1200);
  uint8_t p[20 * 40 * 4];
  CHECK(picture_paint(aza_all(&out), p, 20, 40, 80));
  CHECK_NEAR(at(p, 20, 10, 30), 0xFFFFFFFF, 6);
  aza_clear(&out);
  CHECK(!read_cover_jpeg(AZA_STR("no picture"), &out) && !out.length);
  aza_free(&large), aza_free(&small), aza_free(&out);
}

static void addresses(void) {
  AzaBuf out = {0};
  CHECK(picture_data(AZA_STR("data:text/plain;base64,aGVs\n bG8"), &out));
  CHECK_STR(aza_all(&out), "hello");
  aza_clear(&out);
  CHECK(picture_data(AZA_STR(" data:,a%20b"), &out));
  CHECK_STR(aza_all(&out), "a b");
  CHECK(!picture_data(AZA_STR("data:nothing"), &out) && !picture_data(AZA_STR("http://x/y,z"), &out));
  aza_free(&out);
}

static void broken(void) {
  static const char *const types[] = {"public.jpeg", "public.png", "com.compuserve.gif", "public.heic"};
  static const char *const files[] = {"lossy.webp", "lossless.webp", "ten.avif", "turned.avif", "film.mp4", "first.mp4"};
  uint32_t seed = 7;
  const int rounds = getenv("ROUNDS") ? atoi(getenv("ROUNDS")) : 256;
  for (int t = 0; t < 10; t++) {
    AzaBuf s = t < 4 ? encoded(types[t], 32, 32, 6, kCGColorSpaceSRGB, 8) : vector(files[t - 4]);
    for (int i = 0; i < rounds && s.length; i++) {
      char *copy = malloc(s.length);                            // of its very length, so that one byte past it is seen
      memcpy(copy, s.at, s.length);
      for (int k = i % 9; k >= 0; k--) seed = seed * 1664525 + 1013904223, copy[(seed >> 8) % (k ? s.length < 64 ? s.length : 64 : s.length)] = (char)(seed >> 3);
      seed = seed * 1664525 + 1013904223;
      size_t length = i % 4 ? s.length : (seed >> 8) % s.length;
      char *exact = malloc(length ? length : 1);
      memcpy(exact, copy, length);
      float w, h;
      read_picture_size((AzaStr){exact, length}, &w, &h);
      free(exact);
      free(copy);
    }
    aza_free(&s);
  }
  CHECK(true);
}

int main(void) {
  RUN(sizes);
  RUN(drawn);
  RUN(fits);
  RUN(addresses);
  RUN(covers);
  RUN(broken);
  RUN(in_a_book);
  return DONE();
}
