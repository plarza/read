#import <CoreText/CoreText.h>
#import <Foundation/Foundation.h>
#import <ImageIO/ImageIO.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#import <zlib.h>
#include "invented.h"

int made_count = 24;
#define COUNT(a) (int)(sizeof(a) / sizeof *(a))
static const char *const names[][2] = {
    {"The Lamplighter’s Almanac", "Orla Fenwick"},
    {"A Field Guide to Quiet", "Tomas Aldane"},
    {"Salt and Cedar", "Ines Varga"},
    {"The Cartographer’s Winter", "Hugh Penrose"},
    {"Seven Bridges", "Mira Okafor"},
    {"What the Tide Kept", "Jonah Ashby"},
    {"Small Engines", "Lena Hartwig"},
    {"The Orchard Ledger", "Petra Lindqvist"},
    {"Night Ferry", "Callum Reyes"},
    {"On Borrowed Weather", "Anouk Delacroix"},
    {"The Glass Observatory", "Edmund Achebe"},
    {"Letters to an Unbuilt House", "Sofia Marchetti"},
    {"Harbour Light", "Ruth Calloway"},
    {"The Last Signalman", "Viktor Hale"},
    {"Bread and Granite", "Maeve Sorensen"},
    {"How to Fold a Mountain", "Kenji Arata"},
    {"The Understudy", "Clara Whitcombe"},
    {"A Short History of Rain", "Samuel Oyelaran"},
    {"Copper Street", "Dina Rosen"},
    {"The Beekeeper’s Arithmetic", "Laurence Quill"},
    {"Marginalia", "Isolde Brandt"},
    {"North of Everything", "Freya Nilsen"},
    {"The Clockwork Garden, and Other Stories Told on the Long Way Home", "Theodore Bramwell"},
    {"Dust", "Nadia Farouk"},
    {"The Weaver of Low Hills", "Gwen Prydderch"},
    {"Instructions for Snow", "Emil Novak"},
    {"Paper Rivers", "Hana Mori"},
    {"The Quarry", "Declan Moss"},
    {"An Inventory of Birds", "Beatrix Lowe"},
    {"The Second Lighthouse", "Arthur Venn"},
    {"Room for One Lantern", "Yara Haddad"},
    {"The Slow Machine", "Oskar Lindt"},
};
static const char *const firsts[] = {"The Hollow", "A Brief", "The Silver", "Beyond the", "The Unfinished", "Under the", "The Distant", "One More"},
                         *const seconds[] = {"Orchard", "Station", "Meridian", "Winter", "Harbour", "Staircase", "Archive", "Parade"};
static const char *const lines[] = {
    "The keeper had wound the clock before anyone was awake, and so the morning began a little early.",
    "Nothing on the coast road was ever quite where the map had it.",
    "She counted the steps down to the water, as she always did, and as always there was one more than the day before.",
    "“You could have written,” he said, and put the kettle on.",
    "By noon the fog had gone back to wherever it was kept.",
    "There are two kinds of silence in a house, and this was the other one.",
    "He had a way of folding letters so small that they seemed to apologise for having been sent.",
    "Rain came over the hill in long grey columns, taking its time.",
    "The ferry was late, which in that town was considered a form of punctuality.",
    "Someone had left a lamp burning in the signal box, though the line had been shut for years.",
    "“It isn’t lost,” she told him. “It is only somewhere that we haven’t looked.”",
    "The orchard ran down to the wall, and beyond the wall there was only weather.",
    "It took them the whole of the afternoon to agree on what they had seen.",
    "He kept the key in a tin that had once held peppermints, and it smelled of them still.",
    "The gulls had opinions about the bread, and shared them freely.",
    "Later, when it was told as a story, nobody mentioned the cold.",
    "Every window on the north side had been painted shut, and every one of them rattled.",
    "A dog that belonged to nobody in particular walked with them as far as the bridge.",
    "The ledger showed three entries for that week, each in a different hand.",
    "“Ask me again in the spring,” she said, which was as near as she came to a promise.",
    "What the tide had taken in October it returned, much improved, in March.",
    "They ate standing up, with their coats on, and were happier than they would afterwards admit.",
    "The old maps gave the island a name; the new ones gave it a number.",
    "He listened for the train out of habit, and out of habit he heard it.",
    "There was a stair behind the bookcase, but it only went to the cellar, and everybody knew about it.",
    "The light went round and round, looking for something it had put down.",
    "On the table lay an orange, a compass and a letter that began in the middle of a sentence.",
    "She had been warned about the wind, but not about how reasonable it would sound.",
    "In the end it was the smallest of the engines that got them home.",
    "The snow made no comment.",
    "It was a good chair, he thought, for a bad year.",
    "Afterwards the harbour was so still that the boats seemed to be standing on their own heads.",
};
static const char *const chapters[MADE_CHAPTERS] = {"The Harbour Office",   "Low Water",   "A Lamp in the Signal Box", "What the Map Left Out", "The Other Silence",
                                                    "An Orange, a Compass", "Three Hands", "Ask Me in the Spring"};

const char *made_title(int i) {
  static char made[256][64];
  if (i < COUNT(names)) return names[i][0];
  snprintf(made[i & 255], 64, "%s %s", firsts[i % 8], seconds[i / 8 % 8]);
  if (i >= 96) snprintf(made[i & 255] + strlen(made[i & 255]), 16, " %s", (const char *[]){"II", "III", "IV"}[(i - 96) / 64 % 3]);
  return made[i & 255];
}
const char *made_author(int i) { return names[i * (i < COUNT(names) ? 1 : 7) % COUNT(names)][1]; }
const char *made_words(int book, int chapter, int paragraph) {
  static _Thread_local char all[16][2048];
  static _Thread_local int at;
  char *s = all[at++ & 15];
  unsigned r = (unsigned)(book * 7919 + chapter * 104729 + paragraph * 1299709) + 2654435769u;
  r ^= r >> 16, r *= 0x85ebca6b, r ^= r >> 13, r *= 0xc2b2ae35, r ^= r >> 16; // or all begin alike
  int n = 2 + (int)(r >> 28) % 6, used = 0;
  for (int k = 0; k < n; k++) r = r * 1103515245 + 12345, used += snprintf(s + used, 2048 - used, "%s%s", k ? " " : "", lines[(r >> 16) % COUNT(lines)]);
  return s;
}

// ---- its cover

static void rgb(CGContextRef c, unsigned x, double a) {
  CGContextSetRGBFillColor(c, (x >> 16) / 255., (x >> 8 & 255) / 255., (x & 255) / 255., a),
      CGContextSetRGBStrokeColor(c, (x >> 16) / 255., (x >> 8 & 255) / 255., (x & 255) / 255., a);
}
static double words(CGContextRef c, NSString *s, NSString *font, double size, unsigned color, CGRect r, CTTextAlignment how, bool foot) { // how high it is
  CTFontRef f = CTFontCreateWithName((__bridge CFStringRef)font, size, NULL);
  CGColorRef ink = CGColorCreateSRGB((color >> 16) / 255., (color >> 8 & 255) / 255., (color & 255) / 255., 1);
  CGFloat lead = size * 1.08;
  CTParagraphStyleRef p = CTParagraphStyleCreate((CTParagraphStyleSetting[]){{kCTParagraphStyleSpecifierAlignment, sizeof how, &how},
                                                                             {kCTParagraphStyleSpecifierMaximumLineHeight, sizeof lead, &lead},
                                                                             {kCTParagraphStyleSpecifierMinimumLineHeight, sizeof lead, &lead}},
                                                 3);
  NSAttributedString *a = [[NSAttributedString alloc]
      initWithString:s
          attributes:@{(id)kCTFontAttributeName: (__bridge id)f, (id)kCTForegroundColorAttributeName: (__bridge id)ink, (id)kCTParagraphStyleAttributeName: (__bridge id)p}];
  CTFramesetterRef set = CTFramesetterCreateWithAttributedString((__bridge CFAttributedStringRef)a);
  CGSize z = CTFramesetterSuggestFrameSizeWithConstraints(set, CFRangeMake(0, 0), NULL, r.size, NULL);
  CGPathRef path = CGPathCreateWithRect(CGRectMake(r.origin.x, foot ? r.origin.y : CGRectGetMaxY(r) - ceil(z.height) - 2, r.size.width, ceil(z.height) + 2), NULL);
  CTFrameRef frame = CTFramesetterCreateFrame(set, CFRangeMake(0, 0), path, NULL);
  CTFrameDraw(frame, c);
  CFRelease(frame), CGPathRelease(path), CFRelease(set), CFRelease(p), CGColorRelease(ink), CFRelease(f);
  return z.height;
}
static NSData *cover(int i) {
  static const unsigned inks[][4] = {{0xf2ead8, 0x1f3a4d, 0xd9743a, 0x86a59c}, {0x20263a, 0xf4e9cd, 0xe0a458, 0x6d7ba6}, {0xc8452f, 0xfbf3e4, 0x2b1d1a, 0xf0b67f},
                                     {0xe9e4da, 0x2b2b2b, 0xb23a48, 0x8c9c8a}, {0x2f4a3c, 0xf3ecd2, 0xd8b04c, 0x7fa287}, {0xf6d8c9, 0x47233b, 0xc65b7c, 0x7c4d6d},
                                     {0x10191f, 0xe7eef0, 0x4fa3b5, 0x36525e}, {0xd9c08a, 0x2d2417, 0x8d3f22, 0x5c6b4a}};
  static const double tall[] = {960, 1000, 920, 860, 980, 940};
  double w = 640, h = tall[i % 6];
  const unsigned *k = inks[(i * 5 + i / 8) % 8];
  CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
  CGContextRef c = CGBitmapContextCreate(NULL, w, h, 8, 0, space, (CGBitmapInfo)kCGImageAlphaNoneSkipLast);
  rgb(c, k[0], 1), CGContextFillRect(c, CGRectMake(0, 0, w, h));
  srand(i * 31 + 7);
  switch (i % 8) {
  case 0: // hills and a sun
    rgb(c, k[2], 1), CGContextFillEllipseInRect(c, CGRectMake(w * .5, h * .33, 190, 190));
    for (int n = 0; n < 4; n++) {
      rgb(c, n % 2 ? k[1] : k[3], 1 - .12 * n), CGContextMoveToPoint(c, 0, 0);
      for (int x = 0; x <= 640; x += 16) CGContextAddLineToPoint(c, x, h * (.38 - .1 * n) + sin(x * (.006 + .002 * n) + n * 2 + i) * 46);
      CGContextAddLineToPoint(c, w, 0), CGContextFillPath(c);
    }
    break;
  case 1:
    for (int n = 0; n < 9; n++)
      rgb(c, n % 3 == 0 ? k[2] : k[3], 1), CGContextSetLineWidth(c, 9),
          CGContextStrokeEllipseInRect(c, CGRectInset(CGRectMake(w * .5 - 330, h * .12 - 200, 660, 660), n * 34, n * 34));
    break; // rings
  case 2:
    for (int n = 0; n < 24; n++) rgb(c, n % 5 == 0 ? k[2] : k[n % 2 ? 3 : 1], .92), CGContextFillRect(c, CGRectMake(56 + n % 4 * 134, 60 + n / 4 * 82, 122, rand() % 3 ? 70 : 34));
    break; // a wall
  case 3:
    rgb(c, k[1], 1), CGContextSetLineWidth(c, 3);
    for (int n = 0; n < 46; n++)
      CGContextMoveToPoint(c, 60, 70 + n * 9), CGContextAddCurveToPoint(c, 220, 70 + n * 9 + sin(n * .3 + i) * 90, 420, 70 + n * 9 - cos(n * .22) * 80, 580, 70 + n * 9),
          CGContextStrokePath(c);
    break; // water
  case 4:
    for (int n = 0; n < 7; n++) {
      rgb(c, n % 2 ? k[3] : k[2], 1);
      double x = 80 + n * 70;
      CGContextFillRect(c, CGRectMake(x + 24, 60, 8, 200 + n * 53 % 170));
      CGContextFillEllipseInRect(c, CGRectMake(x - 20, 230 + n * 53 % 170, 96, 130));
    }
    break; // trees
  case 5:
    rgb(c, k[1], 1), CGContextFillRect(c, CGRectMake(0, 0, w, h * .44));
    rgb(c, k[2], 1), CGContextFillEllipseInRect(c, CGRectMake(w / 2 - 150, h * .44 - 150, 300, 300));
    rgb(c, k[1], 1), CGContextFillRect(c, CGRectMake(0, 0, w, h * .44 - 40));
    break; // the horizon
  case 6:
    for (int n = 0; n < 160; n++) {
      double z = 2 + rand() % 7;
      rgb(c, rand() % 6 ? k[1] : k[2], .9), CGContextFillEllipseInRect(c, CGRectMake(rand() % 640, rand() % (int)(h * .62), z, z));
    }
    break; // stars
  case 7:
    rgb(c, k[1], 1), CGContextSetLineWidth(c, 5), CGContextStrokeRect(c, CGRectInset(CGRectMake(0, 0, w, h), 36, 36)),
        CGContextStrokeRect(c, CGRectInset(CGRectMake(0, 0, w, h), 48, 48));
    rgb(c, k[2], 1), CGContextFillEllipseInRect(c, CGRectMake(w / 2 - 60, h * .3, 120, 120));
    break; // plain
  }
  static NSString *const fonts[] = {@"Didot-Bold",    @"Futura-Bold",   @"Baskerville-SemiBold", @"HelveticaNeue-CondensedBlack",
                                    @"Palatino-Bold", @"GillSans-Bold", @"Optima-Bold",          @"Georgia-Bold"};
  CTTextAlignment how = i % 8 == 7 || i % 8 == 1 || i % 8 == 5 ? kCTTextAlignmentCenter : kCTTextAlignmentLeft;
  double size = strlen(made_title(i)) > 40 ? 50
      : strlen(made_title(i)) < 14         ? 104
                                           : 76,
         high = words(c, @(made_title(i)), fonts[i % 8], size, k[1], CGRectMake(68, 0, w - 136, h - 72), how, false);
  words(c, @(made_author(i)), fonts[i % 8], 34, k[i % 8 == 2 || i % 8 == 6 ? 1 : 2], CGRectMake(68, 0, w - 136, h - 72 - high - 22), how, false);
  CGImageRef image = CGBitmapContextCreateImage(c);
  NSMutableData *d = [NSMutableData new];
  CGImageDestinationRef to = CGImageDestinationCreateWithData((__bridge CFMutableDataRef)d, (__bridge CFStringRef)UTTypeJPEG.identifier, 1, NULL);
  CGImageDestinationAddImage(to, image, (__bridge CFDictionaryRef) @{(id)kCGImageDestinationLossyCompressionQuality: @.88}), CGImageDestinationFinalize(to);
  CFRelease(to), CGImageRelease(image), CGContextRelease(c), CGColorSpaceRelease(space);
  return d;
}

// ---- its file: a zip with nothing in it squeezed

typedef struct {
  NSMutableData *all, *list;
  int n;
} Zip;
static void u16(NSMutableData *d, unsigned v) { [d appendBytes:(uint8_t[]){v & 255, v >> 8 & 255} length:2]; }
static void u32(NSMutableData *d, unsigned v) { u16(d, v & 65535), u16(d, v >> 16); }
static void put(Zip *z, const char *name, NSData *data) {
  unsigned crc = (unsigned)crc32(0, data.bytes, (unsigned)data.length), at = (unsigned)z->all.length, n = (unsigned)strlen(name);
  u32(z->all, 0x04034b50), u16(z->all, 20), u16(z->all, 0), u16(z->all, 0), u32(z->all, 0x28210000), u32(z->all, crc), u32(z->all, (unsigned)data.length),
      u32(z->all, (unsigned)data.length), u16(z->all, n), u16(z->all, 0);
  [z->all appendBytes:name length:n], [z->all appendData:data];
  u32(z->list, 0x02014b50), u16(z->list, 20), u16(z->list, 20), u16(z->list, 0), u16(z->list, 0), u32(z->list, 0x28210000), u32(z->list, crc), u32(z->list, (unsigned)data.length),
      u32(z->list, (unsigned)data.length), u16(z->list, n);
  for (int i = 0; i < 4; i++) u16(z->list, 0);
  u32(z->list, 0), u32(z->list, at), [z->list appendBytes:name length:n];
  z->n++;
}
static NSData *utf8(NSString *s) { return [s dataUsingEncoding:NSUTF8StringEncoding]; }
static NSString *folder(void) {
  NSString *f = @(getenv("MADE") ?: "build/invented");
  [NSFileManager.defaultManager createDirectoryAtPath:f withIntermediateDirectories:YES attributes:nil error:nil];
  return f;
}
const char *made_book(int i) {
  NSString *path = [folder() stringByAppendingFormat:@"/book-%03d.epub", i];
  if ([NSFileManager.defaultManager fileExistsAtPath:path]) return path.UTF8String;
  Zip z = {[NSMutableData new], [NSMutableData new], 0};
  put(&z, "mimetype", utf8(@"application/epub+zip"));
  put(&z, "META-INF/container.xml",
      utf8(@"<?xml version=\"1.0\"?><container version=\"1.0\" xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\"><rootfiles><rootfile full-path=\"content.opf\" "
           @"media-type=\"application/oebps-package+xml\"/></rootfiles></container>"));
  NSMutableString *items = [NSMutableString new], *spine = [NSMutableString new], *nav = [NSMutableString new];
  for (int k = 0; k < MADE_CHAPTERS; k++) {
    [items appendFormat:@"<item id=\"c%d\" href=\"c%d.xhtml\" media-type=\"application/xhtml+xml\"/>", k, k], [spine appendFormat:@"<itemref idref=\"c%d\"/>", k],
        [nav appendFormat:@"<li><a href=\"c%d.xhtml\">%s</a></li>", k, chapters[(k + i) % 8]];
    NSMutableString *s = [NSMutableString stringWithFormat:@"<html xmlns=\"http://www.w3.org/1999/xhtml\"><head><title>%s</title><style>p { margin: 0; text-indent: 1.3em } h1 + p "
                                                           @"{ text-indent: 0 } h1 { font-size: 1.5em; margin: 2em 0 1.4em }</style></head><body><h1>%s</h1>",
                                                           chapters[(k + i) % 8], chapters[(k + i) % 8]];
    for (int p = 0; p < MADE_PARAGRAPHS; p++) [s appendFormat:@"<p>%@</p>", @(made_words(i, k, p))];
    put(&z, [NSString stringWithFormat:@"c%d.xhtml", k].UTF8String, utf8([s stringByAppendingString:@"</body></html>"]));
  }
  put(&z, "nav.xhtml",
      utf8([NSString
          stringWithFormat:@"<html xmlns=\"http://www.w3.org/1999/xhtml\" xmlns:epub=\"http://www.idpf.org/2007/ops\"><body><nav epub:type=\"toc\"><ol>%@</ol></nav></body></html>",
                           nav]));
  put(&z, "cover.jpg", cover(i));
  put(&z, "content.opf",
      utf8([NSString
          stringWithFormat:
              @"<package xmlns=\"http://www.idpf.org/2007/opf\" version=\"3.0\" unique-identifier=\"id\"><metadata xmlns:dc=\"http://purl.org/dc/elements/1.1/\"><dc:identifier "
              @"id=\"id\">made-%d</dc:identifier><dc:title>%@</dc:title><dc:creator>%@</dc:creator><dc:language>en</dc:language></metadata><manifest><item id=\"nav\" "
              @"href=\"nav.xhtml\" media-type=\"application/xhtml+xml\" properties=\"nav\"/><item id=\"cover\" href=\"cover.jpg\" media-type=\"image/jpeg\" "
              @"properties=\"cover-image\"/>%@</manifest><spine>%@</spine></package>",
              i, @(made_title(i)), @(made_author(i)), items, spine]));
  unsigned at = (unsigned)z.all.length, n = (unsigned)z.list.length;
  [z.all appendData:z.list];
  u32(z.all, 0x06054b50), u32(z.all, 0), u16(z.all, z.n), u16(z.all, z.n), u32(z.all, n), u32(z.all, at), u16(z.all, 0);
  [z.all writeToFile:path atomically:YES];
  return path.UTF8String;
}

// ---- a whole one of any title, author and cover, with one short chapter
static const char *write_small(NSString *path, NSString *title, NSString *author, NSData *picture, NSString *language) {
  if ([NSFileManager.defaultManager fileExistsAtPath:path]) return strdup(path.UTF8String);
  NSString * (^safe)(NSString *) = ^(NSString *s) { return [[s stringByReplacingOccurrencesOfString:@"&" withString:@"&amp;"] stringByReplacingOccurrencesOfString:@"<" withString:@"&lt;"]; };
  Zip z = {[NSMutableData new], [NSMutableData new], 0};
  put(&z, "mimetype", utf8(@"application/epub+zip"));
  put(&z, "META-INF/container.xml",
      utf8(@"<?xml version=\"1.0\"?><container version=\"1.0\" xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\"><rootfiles><rootfile full-path=\"content.opf\" "
           @"media-type=\"application/oebps-package+xml\"/></rootfiles></container>"));
  put(&z, "c.xhtml", utf8([NSString stringWithFormat:@"<html xmlns=\"http://www.w3.org/1999/xhtml\"><head><title/></head><body><h1>One</h1><p>%s</p></body></html>", lines[path.hash % COUNT(lines)]]));
  if (picture) put(&z, "cover.img", picture);
  put(&z, "content.opf",
      utf8([NSString stringWithFormat:@"<package xmlns=\"http://www.idpf.org/2007/opf\" version=\"3.0\" unique-identifier=\"id\"><metadata xmlns:dc=\"http://purl.org/dc/elements/1.1/\"><dc:identifier "
                                      @"id=\"id\">%@</dc:identifier><dc:title>%@</dc:title>%@<dc:language>%@</dc:language></metadata><manifest>%@<item id=\"c\" href=\"c.xhtml\" "
                                      @"media-type=\"application/xhtml+xml\"/></manifest><spine><itemref idref=\"c\"/></spine></package>",
                                      path.lastPathComponent, safe(title), author.length ? [NSString stringWithFormat:@"<dc:creator>%@</dc:creator>", safe(author)] : @"", language,
                                      picture ? @"<item id=\"cover\" href=\"cover.img\" media-type=\"image/jpeg\" properties=\"cover-image\"/>" : @""]));
  unsigned at = (unsigned)z.all.length, n = (unsigned)z.list.length;
  [z.all appendData:z.list];
  u32(z.all, 0x06054b50), u32(z.all, 0), u16(z.all, z.n), u16(z.all, z.n), u32(z.all, n), u32(z.all, at), u16(z.all, 0);
  [z.all writeToFile:path atomically:YES];
  return strdup(path.UTF8String);
}
static NSData *painted(int w, int h, unsigned a, unsigned b, bool clear, CFStringRef as) {   // two colours, a frame and a sun: enough to see how it lies
  CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
  CGContextRef c = CGBitmapContextCreate(NULL, w, h, 8, 0, space, (CGBitmapInfo)(clear ? kCGImageAlphaPremultipliedLast : kCGImageAlphaNoneSkipLast));
  if (!clear) rgb(c, a, 1), CGContextFillRect(c, CGRectMake(0, 0, w, h));
  double s = MIN(w, h);
  rgb(c, b, 1), CGContextFillEllipseInRect(c, CGRectMake(w / 2. - s * .25, h / 2. - s * .25, s * .5, s * .5));
  CGContextSetLineWidth(c, MAX(1, s * .03)), CGContextStrokeRect(c, CGRectInset(CGRectMake(0, 0, w, h), s * .06, s * .06));
  CGImageRef image = CGBitmapContextCreateImage(c);
  NSMutableData *d = [NSMutableData new];
  CGImageDestinationRef to = CGImageDestinationCreateWithData((__bridge CFMutableDataRef)d, as, 1, NULL);
  CGImageDestinationAddImage(to, image, NULL), CGImageDestinationFinalize(to);
  CFRelease(to), CGImageRelease(image), CGContextRelease(c), CGColorSpaceRelease(space);
  return d;
}
const char *made_small(int i) {
  @autoreleasepool {
    static const unsigned tones[] = {0x1f3a4d, 0xd9743a, 0x86a59c, 0x20263a, 0xe0a458, 0xc8452f, 0x2f4a3c, 0xc65b7c, 0x7c4d6d, 0xf2ead8, 0x10191f, 0xd9c08a};
    static const char *const thirds[] = {"of Salt", "at Low Tide", "in Winter", "for Beginners", "and After", "Revisited", "by Lamplight", "from Memory"};
    NSString *title = [NSString stringWithFormat:@"%s %s %s %d", firsts[i % 8], seconds[i / 8 % 8], thirds[i / 64 % 8], i / 512 + 1];
    return write_small([folder() stringByAppendingFormat:@"/small-%05d.epub", i], title, @(names[i * 7 % COUNT(names)][1]),
                       painted(160, 200 + i % 7 * 12, tones[i % 12], tones[(i * 5 + 3) % 12], false, (__bridge CFStringRef)UTTypeJPEG.identifier), @"en");
  }
}
const int made_odd_count = 16;
const char *made_odd(int i) {
  CFStringRef jpeg = (__bridge CFStringRef)UTTypeJPEG.identifier, png = (__bridge CFStringRef)UTTypePNG.identifier;
  NSString *path = [folder() stringByAppendingFormat:@"/odd-%02d.epub", i], *endless = [@"" stringByPaddingToLength:900 withString:@"A Complete and Unabridged History of the Harbour, Its Keepers and Their Clocks, " startingAtIndex:0];
  switch (i) {
  case 0: return write_small(path, @"Without a Cover", @"Orla Fenwick", nil, @"en");
  case 1: return write_small(path, @"Nobody Wrote This", @"", nil, @"en");
  case 2: return write_small(path, endless, endless, nil, @"en");
  case 3: return write_small(path, @"Donaudampfschifffahrtselektrizitätenhauptbetriebswerkbauunterbeamtengesellschaft", @"Hubert Blaine Wolfeschlegelsteinhausenbergerdorff", nil, @"de");
  case 4: return write_small(path, @"As Wide as a Street", @"Tomas Aldane", painted(1600, 500, 0x1f3a4d, 0xe0a458, false, jpeg), @"en");
  case 5: return write_small(path, @"As Tall as a Tower", @"Ines Varga", painted(200, 1600, 0xc8452f, 0xfbf3e4, false, jpeg), @"en");
  case 6: return write_small(path, @"Square", @"Mira Okafor", painted(800, 800, 0x2f4a3c, 0xd8b04c, false, jpeg), @"en");
  case 7: return write_small(path, @"One Dot", @"Jonah Ashby", painted(1, 1, 0x20263a, 0x20263a, false, jpeg), @"en");
  case 8: return write_small(path, @"Clear as Water", @"Lena Hartwig", painted(600, 900, 0, 0xb23a48, true, png), @"en");
  case 9: return write_small(path, @"White on White", @"Petra Lindqvist", painted(600, 900, 0xffffff, 0xf4f4f4, false, jpeg), @"en");
  case 10: return write_small(path, @"Black on Black", @"Callum Reyes", painted(600, 900, 0x000000, 0x0a0a0a, false, jpeg), @"en");
  case 11: return write_small(path, @"Not a Picture", @"Anouk Delacroix", [@"this is no picture at all" dataUsingEncoding:NSUTF8StringEncoding], @"en");
  case 12: return write_small(path, @"ألف ليلة وليلة", @"شهرزاد", nil, @"ar");
  case 13: return write_small(path, @"吾輩は猫である", @"夏目漱石", nil, @"ja");
  case 14: return write_small(path, @"🚢 A Ferry & Its <Bells> 🔔", @"Callum “Cal” Reyes", nil, @"en");
  default: return write_small(path, @"X", @"Y", nil, @"en");
  }
}
