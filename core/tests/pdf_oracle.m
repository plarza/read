// PDFKit's answers about a PDF, which core/pdf is held against. Never in the app.
//   pdf_oracle make <folder>: invents the PDFs the test reads, and writes PDFKit's answers beside each
//   pdf_oracle say <file.pdf> [first] [last]: what it answers about any other
//   pdf_oracle draw <file.pdf> <page> <scale> <out.png>
//   pdf_oracle time <file.pdf>
// To build it: A=../../protocol-read/c; clang -std=gnu23 -fobjc-arc -I. -I$A -Itests tests/pdf_oracle.m $A/base/base.c $A/base/unicode.c -framework PDFKit -framework AppKit
// -framework CoreText -framework ImageIO -framework CoreGraphics -licucore -o pdf_oracle
#import <PDFKit/PDFKit.h>
#include <CoreText/CoreText.h>
#include <mach/mach.h>
#include "pdf_books.h"

static void escaped(FILE *to, NSString *s) {
  for (NSUInteger k = 0; k < s.length; k++) {
    unichar c = [s characterAtIndex:k];
    if (c < 32 || c == '\\' || c > 126) fprintf(to, "\\%04x", c); else fputc(c, to);
  }
}

// A line each: `doc pages title|author`, `outline level page title`, `page number w h`, `text …`, `box x y w h` for each unit (`box -` for none), `link x y w h page|url`.
static void say(NSString *path, FILE *to, NSUInteger first, NSUInteger last) {
  PDFDocument *d = [[PDFDocument alloc] initWithURL:[NSURL fileURLWithPath:path]];
  if (!d || !d.pageCount) { fprintf(to, "unreadable\n"); return; }
  if (d.isLocked) { fprintf(to, "locked\n"); return; }
  NSString *title = d.documentAttributes[PDFDocumentTitleAttribute], *author = d.documentAttributes[PDFDocumentAuthorAttribute];
  fprintf(to, "pages %lu\ntitle ", (unsigned long)d.pageCount); escaped(to, title ?: @""); fprintf(to, "\nauthor "); escaped(to, author ?: @""); fprintf(to, "\n");
  NSMutableArray *walk = [NSMutableArray array];
  if (d.outlineRoot) [walk addObject:@[d.outlineRoot, @(-1)]];
  while (walk.count) {
    NSArray *next = walk.lastObject; [walk removeLastObject];
    PDFOutline *o = next[0]; int level = [next[1] intValue];
    if (level >= 0 && o.label && o.destination.page) { fprintf(to, "outline %d %lu ", level, (unsigned long)[d indexForPage:o.destination.page]); escaped(to, o.label);
        fprintf(to, "\n"); }
    for (NSUInteger k = o.numberOfChildren; k > 0; k--) [walk addObject:@[[o childAtIndex:k - 1], @(level + 1)]];
  }
  for (NSUInteger n = first; n < d.pageCount && n < last; n++) @autoreleasepool {
    PDFPage *p = [d pageAtIndex:n];
    CGRect box = [p boundsForBox:kPDFDisplayBoxCropBox];
    CGAffineTransform turn = [p transformForBox:kPDFDisplayBoxCropBox];
    BOOL side = p.rotation % 180 != 0;
    fprintf(to, "page %lu %.2f %.2f\ntext ", (unsigned long)n, side ? box.size.height : box.size.width, side ? box.size.width : box.size.height);
    NSString *s = p.string ?: @""; escaped(to, s); fprintf(to, "\n");
    for (NSUInteger k = 0; k < s.length; k++) {
      CGRect b = [p characterBoundsAtIndex:(NSInteger)k];
      if (CGRectIsNull(b) || CGRectIsInfinite(b)) { fprintf(to, "box -\n"); continue; }
      b = CGRectApplyAffineTransform(b, turn);
      fprintf(to, "box %.2f %.2f %.2f %.2f\n", b.origin.x, b.origin.y, b.size.width, b.size.height);
    }
    for (PDFAnnotation *a in p.annotations) if ([a.type isEqual:@"Link"]) {
      CGRect b = CGRectApplyAffineTransform(a.bounds, turn);
      PDFPage *at = a.destination.page ?: ([a.action isKindOfClass:PDFActionGoTo.class] ? ((PDFActionGoTo *)a.action).destination.page : nil);
      fprintf(to, "link %.2f %.2f %.2f %.2f ", b.origin.x, b.origin.y, b.size.width, b.size.height);
      if (a.URL) fprintf(to, "%s\n", a.URL.absoluteString.UTF8String); else if (at) fprintf(to, "%lu\n", (unsigned long)[d indexForPage:at]); else fprintf(to, "-\n");
    }
  }
}

static void draw(NSString *path, NSUInteger n, double scale, NSString *out) {
  PDFDocument *d = [[PDFDocument alloc] initWithURL:[NSURL fileURLWithPath:path]];
  PDFPage *p = [d pageAtIndex:n];
  CGRect box = [p boundsForBox:kPDFDisplayBoxCropBox];
  if (p.rotation % 180) box.size = CGSizeMake(box.size.height, box.size.width);
  CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
  CGContextRef c = CGBitmapContextCreate(NULL, (size_t)(box.size.width * scale), (size_t)(box.size.height * scale), 8, 0, space,
      (uint32_t)kCGImageAlphaPremultipliedFirst | (uint32_t)kCGBitmapByteOrder32Little);
  CGContextSetRGBFillColor(c, 1, 1, 1, 1); CGContextFillRect(c, CGRectInfinite); CGContextScaleCTM(c, scale, scale);
  [p drawWithBox:kPDFDisplayBoxCropBox toContext:c];
  CGImageRef image = CGBitmapContextCreateImage(c);
  CGImageDestinationRef to = CGImageDestinationCreateWithURL((__bridge CFURLRef)[NSURL fileURLWithPath:out], CFSTR("public.png"), 1, NULL);
  CGImageDestinationAddImage(to, image, NULL); CGImageDestinationFinalize(to);
}

static double megabytes(void) {
  task_vm_info_data_t info; mach_msg_type_number_t n = TASK_VM_INFO_COUNT;
  task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&info, &n);
  return (double)info.phys_footprint / (1 << 20);
}
static double cpu(void) { return (double)clock_gettime_nsec_np(CLOCK_PROCESS_CPUTIME_ID) / 1e6; }
static double wall(void) { return (double)clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1e6; }

// What bench/pdf.c measures of ours, of PDFKit: in milliseconds of CPU, and of waiting.
static void times(NSString *path) {
  CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
  CGContextRef c = CGBitmapContextCreate(NULL, 1224, 1584, 8, 1224 * 4, space, (uint32_t)kCGImageAlphaPremultipliedFirst | (uint32_t)kCGBitmapByteOrder32Little);
  CGContextSetRGBFillColor(c, 1, 1, 1, 1); CGContextFillRect(c, CGRectInfinite); CGContextScaleCTM(c, 2, 2);
  double a = cpu(), b = wall();
  PDFDocument *d = [[PDFDocument alloc] initWithURL:[NSURL fileURLWithPath:path]];
  PDFPage *p = [d pageAtIndex:0];
  [p drawWithBox:kPDFDisplayBoxCropBox toContext:c];
  printf("PDFKit: the first page %.1f ms of CPU, %.1f waited\n", cpu() - a, wall() - b);
  a = cpu();
  NSUInteger n = MIN(d.pageCount, 256), units = 0;
  for (NSUInteger k = 1; k <= 32 && k < d.pageCount; k++) @autoreleasepool { [[d pageAtIndex:k] drawWithBox:kPDFDisplayBoxCropBox toContext:c]; }
  printf("  a page more %.2f\n", (cpu() - a) / 32);
  a = cpu();
  for (NSUInteger k = 0; k < n; k++) @autoreleasepool { units += [d pageAtIndex:k].string.length; }
  printf("  a page's text %.3f (%lu units a page)\n", (cpu() - a) / (double)n, (unsigned long)(units / n));
  a = cpu();
  for (NSUInteger k = 0; k < 4 && k < n; k++) @autoreleasepool { PDFPage *at = [d pageAtIndex:k]; NSUInteger l = at.string.length;
      for (NSUInteger i = 0; i < l; i++) units += (NSUInteger)[at characterBoundsAtIndex:(NSInteger)i].size.width; }
  printf("  where a page's words are %.2f\n", (cpu() - a) / (double)MIN(n, 4u));
  a = cpu();
  for (NSUInteger k = 0; k < d.outlineRoot.numberOfChildren; k++) units += [d indexForPage:[d.outlineRoot childAtIndex:k].destination.page];
  printf("  the outline %.2f\n  memory %.0f MB\n", cpu() - a, megabytes());
}

int main(int count, char **words) {
  @autoreleasepool {
    if (count == 3 && !strcmp(words[1], "make")) {
      for (size_t k = 0; k < sizeof books / sizeof *books; k++) @autoreleasepool {
        NSString *path = [NSString stringWithFormat:@"%s/%s.pdf", words[2], books[k].name];
        books[k].make(path.fileSystemRepresentation);
        FILE *to = fopen([NSString stringWithFormat:@"%s/%s.txt", words[2], books[k].name].fileSystemRepresentation, "w");
        say(path, to, 0, 64);
        fclose(to);
      }
      return 0;
    }
    if (count >= 3 && !strcmp(words[1], "say")) { say(@(words[2]), stdout, count > 3 ? (NSUInteger)atoi(words[3]) : 0, count > 4 ? (NSUInteger)atoi(words[4]) : 1 << 20); return 0;
        }
    if (count == 3 && !strcmp(words[1], "time")) { times(@(words[2])); return 0; }
    if (count == 6 && !strcmp(words[1], "draw")) { draw(@(words[2]), (NSUInteger)atoi(words[3]), atof(words[4]), @(words[5])); return 0; }
    return fprintf(stderr, "make, say, draw or time?\n"), 2;
  }
}
