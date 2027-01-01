// The interface on invented books, with no window and no network. What it can do: run.sh.
#import "gpu.h"
#import "view.h"
#import <ImageIO/ImageIO.h>
#import <QuartzCore/QuartzCore.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#import <sys/clonefile.h>
#define Rect AzRect
#include "app.h"
#include "editor.h"
#include "robot.h"
#undef Rect
#include "invented.h"
void pretend(ReadLibrary *l, const char *what);                 // pretend.c

#define dev the_device
#define gpu the_gpu
static id<MTLCommandQueue> queue;
static AzApp app;
static ReadLibrary *library_;
static float W, H, K;
static bool windowed, quiet;
static double now = 1000;

// ---- a library of its own, in a folder that goes with it

static NSString *work;
static void changed(void *c) { (void)c, az_lock(), ui_library_changed(), az_unlock(); }
static void moved(void *c, const char *book) { (void)c, az_lock(), ui_book_moved(book), az_unlock(); }
static _Atomic int adding;
static void added(void *context, const char *id, const AzaError *error) {
  (void)id;
  if (error) printf("%s wasn't added: %s\n", (const char *)context, error->message);
  adding--;
}
static ReadLibrary *library_at(NSString *folder) {
  NSString *caches = [folder stringByAppendingString:@"-caches"];
  for (NSString *f in @[folder, caches]) [NSFileManager.defaultManager createDirectoryAtPath:f withIntermediateDirectories:YES attributes:nil error:nil];
  return read_library_open(
      &(ReadLibraryOptions){.folder = strdup(folder.UTF8String), .caches = strdup(caches.UTF8String), .testing = true, .phone = !windowed, .changed = changed, .moved = moved});
}
static void lived_in(ReadLibrary *l) { // some read, some marked, some on shelves
  const ReadShelves *s = read_library(l);
  char winter[37] = "", lend[37] = "";
  read_add_shelf(l, "Winter", NULL, winter), read_add_shelf(l, "To lend", NULL, lend);
  for (int i = 0; i < MIN(made_count, 256); i++) {
    const ReadBook *b = NULL;
    for (int k = 0; k < s->count; k++)
      if (!strcmp(s->books[k].title, made_title(i))) b = s->books + k;
    if (!b) continue;
    if (i % 3 == 0) {
      char a[64];
      int part = i % 9 == 6 ? 7 : i * 5 % 7;
      snprintf(a, sizeof a, "epubcfi(/6/%d!/4/%d/1:0)", 2 * part + 2, 2 * (i * 7 % 40) + 4);
      read_keep_place(l, b->id, aza_str(a), i % 9 == 6 ? 1 : (part + (i * 7 % 40) / 64.) / 8, AZA_STR("The Harbour Office"), i % 9 == 6);
    }
    if (i < 6) read_put_on_shelf(l, b->id, winter, true);
    if (i % 5 == 1) read_put_on_shelf(l, b->id, lend, true);
    for (int k = 0; i < 2 && k < 6; k++) {
      int part = k / 2, p = 1 + k * 5, n = 40;
      char a[96], words[64];
      strlcpy(words, made_words(i, part, p), (size_t)n + 1);
      while (n && (words[n - 1] & 0xc0) == 0x80) words[--n] = 0;
      int units = (int)[@(words) length];
      snprintf(a, sizeof a, "epubcfi(/6/%d!/4/%d/1,:0,:%d)", 2 * part + 2, 2 * p + 4, units);
      read_highlight(l, b->id, aza_str(a), aza_str(words), (part + p / 64.) / 8, (ReadTint)(k % READ_TINTS));
      if (k < 3)
        snprintf(a, sizeof a, "epubcfi(/6/%d!/4/%d/1:0)", 2 * part + 2, 2 * p + 12), read_bookmark(l, b->id, aza_str(a), aza_str(made_words(i, part, p + 4)), (part + p / 64.) / 8);
    }
  }
  aza_snap_drop(s);
}
// Made once for each number of books, and copied for each run, which takes nothing: they are the same bytes. Those of a number under 24 are the first few of the invented ones, with
// nothing done to them yet; over 256 the rest are small.
static bool oddly;                                              // the books are those that aren't as books are
static bool really;                                             // real ones, of philosophy and science, for pictures (bench/shelf.sh)
// Where somebody is in them. The one before is read after the one under it, so the first is what is read now.
static const struct { const char *title; int part; double progress; const char *chapter; bool done; } reads[] = {
    {"Meditations", 5, .16, "Book IV", false},         {"Relativity", 9, .22, "", false},
    {"Origin of Species", 7, .42, "", false},          {"Tractatus", 4, .64, "", false},
    {"Walden", 6, 1, "", true},                        {"Problems of Philosophy", 6, 1, "", true},
    {"Chemical History", 3, .12, "", false},                    {"Tao Te Ching", 4, 1, "", true},
};
static void studied(ReadLibrary *l) {
  const ReadShelves *s = read_library(l);
  char mind[37] = "", nature[37] = "";
  read_add_shelf(l, "Philosophy", NULL, mind), read_add_shelf(l, "Science", NULL, nature);
  static const char *const sciences[] = {"Faraday", "Einstein", "Darwin"};
  for (int k = 0; k < s->count; k++) {
    bool science = false;
    for (int i = 0; i < 3; i++) science |= strstr(s->books[k].author, sciences[i]) != NULL;
    read_put_on_shelf(l, s->books[k].id, science ? nature : mind, true);
  }
  for (int i = (int)(sizeof reads / sizeof *reads); i--;)
    for (int k = 0; k < s->count; k++) {
      if (!strstr(s->books[k].title, reads[i].title)) continue;
      char a[64];
      snprintf(a, sizeof a, "epubcfi(/6/%d!/4/2/1:0)", 2 * reads[i].part + 2);
      read_keep_place(l, s->books[k].id, aza_str(a), reads[i].progress, aza_str(reads[i].chapter), reads[i].done);
      usleep(4000);
      break;
    }
  aza_snap_drop(s);
}
static void library_open(void) {
  NSArray<NSString *> *real = nil;
  NSString *shelf = @(getenv("SHELF") ?: ".build/shelf");
  if (really) {
    real = [[[NSFileManager.defaultManager contentsOfDirectoryAtPath:shelf error:nil] filteredArrayUsingPredicate:[NSPredicate predicateWithFormat:@"self endswith '.epub'"]]
        sortedArrayUsingSelector:@selector(compare:)];
    if (!real.count) printf("no books in %s: bench/shelf.sh brings them\n", shelf.UTF8String), exit(1);
  }
  int n = really ? (int)real.count : oddly ? made_odd_count : made_count;
  NSString *made = [NSString stringWithFormat:@"%s/library-%s%d", getenv("MADE") ?: "build/invented", really ? "real-" : oddly ? "odd-" : "", n], *mine = [work stringByAppendingString:@"-library"];
  if (![NSFileManager.defaultManager fileExistsAtPath:made]) {
    NSString *half = [made stringByAppendingFormat:@".%d", getpid()];
    ReadLibrary *l = library_at(half);
    static const char *const others[] = {"novel.epub", "german.epub", "japanese.epub", "arabic.epub", "mixed.epub", "large.pdf"};
    adding = n;
    for (int i = 0; i < n; i++) @autoreleasepool {
      const char *f = really ? strdup([shelf stringByAppendingPathComponent:real[i]].UTF8String) : oddly ? made_odd(i) : i < 256 ? made_book(i) : made_small(i);
      read_add(l, f, added, (void *)f);
    }
    for (int i = 0; !oddly && !really && n >= 24 && i < 6; i++) {
      NSString *f = [NSString stringWithFormat:@"%s/%s", getenv("BOOKS") ?: ".build/books", others[i]];
      if ([NSFileManager.defaultManager fileExistsAtPath:f]) adding++, read_add(l, strdup(f.UTF8String), added, (void *)others[i]);
    }
    for (int i = 0; adding > 0 && i < 24000; i++) usleep(10000);
    if (really) studied(l);
    else if (!oddly && n >= 24) lived_in(l);
    read_library_flush(l, 4096), read_library_close(l);
    rename(half.UTF8String, made.UTF8String), rename([half stringByAppendingString:@"-caches"].UTF8String, [made stringByAppendingString:@"-caches"].UTF8String);
  }
  clonefile(made.UTF8String, mine.UTF8String, 0), clonefile([made stringByAppendingString:@"-caches"].UTF8String, [mine stringByAppendingString:@"-caches"].UTF8String, 0);
  library_ = library_at(mine);
}
static void library_away(void) {
  if (library_) read_library_close(library_), library_ = NULL;
  for (NSString *f in @[@"-library", @"-library-caches"]) [NSFileManager.defaultManager removeItemAtPath:[work stringByAppendingString:f] error:nil];
}

// ---- the screen

static void wish(UiWish w, const char *text, AzRect r) {
  static const char *const names[] = {"pick books", "pick a cover", "open", "copy", "share", "look up", "translate", "felt", "bars", "sign in", "play", "pause", "seek"};
  static double began, at;                                       // a sound of three minutes, that nobody hears
  static bool going;
  if (w == UI_PLAY) at = 0, going = *text && r.w <= 0, began = now;
  if (w == UI_PAUSE) at += going ? now - began : 0, going = !*text, began = now;
  if (w == UI_SEEK) at = atof(text), began = now;
  if ((w == UI_PLAY && going) || w == UI_PAUSE || w == UI_SEEK) ui_playing(at, 184, going);
  if (!quiet && w != UI_FELT && w != UI_BARS) printf("  wish: %s \"%s\" at %.0f %.0f %.0f x %.0f\n", names[w], text ?: "", r.x, r.y, r.w, r.h);
}
// Settings of its own for each run and each screen: several runs go on at once.
static void settings_anew(void) {
  static int n;
  static NSString *last;
  if (last) [NSUserDefaults.standardUserDefaults removePersistentDomainForName:last];
  last = [NSString stringWithFormat:@"network.aza.read.tests.%d.%d", getpid(), n++];
  read_prefs_apart(last.UTF8String);
}
static void screen(bool wide_, float w, float h, float k, bool dark) {
  az_still |= getenv("STILL") != NULL; // as with less motion
  if (app.draw) az_lock(), ui_close(), az_unlock();
  settings_anew();
  library_away(); // with nothing locked: its threads may want to say something yet
  windowed = wide_, W = w, H = h, K = k;
  library_open();
  az_lock();
  app = ui_open(library_, (UiHost){wish}, windowed, dark);
  az_unlock();
}
static void again(void) { // the app is closed and opened again
  read_library_flush(library_, 4096);
  az_lock(), ui_close(), az_unlock();
  read_library_close(library_), library_ = library_at([work stringByAppendingString:@"-library"]);
  az_lock(), app = ui_open(library_, (UiHost){wish}, windowed, false), az_unlock();
}
static AzRect safe(void) {
  return windowed ? (AzRect){0, 0, W, H} : H < 600 ? (AzRect){62, 0, W - 124, H - 21} : W < 600 ? (AzRect){0, 177 / K, W, H - 279 / K} : (AzRect){0, 24, W, H - 44};
}
static AzOut frame(void) { // with the lock held
  az_begin(W, H, K, now);
  if (app.draw) app.draw(W, H, K, now, safe());
  return az_end();
}
static void stand(void) { // one frame, not seen
  az_lock(), frame(), az_unlock();
}
static bool keyboard = true;                                    // a phone's comes up while something is typed, as high as the system's
static void run(double seconds) {
  for (int n = (int)(seconds * 120 + .5); n--;) az_lock(), now += 1 / 120.0, az_keyboard_is(keyboard && !windowed && az_typing() ? 328 : 0, true), app.step ? app.step(1 / 120.f, now) : false, az_unlock();
}
static id<MTLTexture> target(MTLStorageMode mode) {
  MTLTextureDescriptor *t = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:W * K height:H * K mipmapped:NO];
  t.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
  t.storageMode = mode;
  return [dev newTextureWithDescriptor:t];
}
static id<MTLCommandBuffer> onto(id<MTLTexture> t) {
  id<MTLCommandBuffer> cb = [queue commandBuffer];
  az_gpu_free(gpu, 1);
  az_lock(), az_gpu_draw(gpu, cb, frame(), t), az_unlock();
  [cb commit];
  return cb;
}
static void look(void) {
  static id<MTLTexture> t;
  if (t.width != (int)(W * K) || t.height != (int)(H * K)) t = target(MTLStorageModePrivate);
  onto(t);
}
// Until everything that is made on other threads is there: the same picture for a quarter of a second.
static void rest(void) {
  long was = 0;
  for (int same = 0, i = 0; same < 64 && i < 2048; i++) @autoreleasepool {
      run(1 / 120.0), look();
      long is = az_drawn_sum();
      same = is == was ? same + 1 : 0, was = is;
      usleep(4000);
    }
}
static void go(double seconds) {
  for (double t = 0; t < seconds; t += 1 / 30.0) @autoreleasepool {
      run(1 / 30.0), look();
    }
} // time goes by, and it is drawn meanwhile

// ---- pictures

static CGImageRef seen(void) CF_RETURNS_RETAINED {
  id<MTLTexture> t = target(MTLStorageModeShared);
  for (int i = 0; i < 3; i++) run(0), [onto(t) waitUntilCompleted]; // what one frame asked for is in the next
  int w = (int)t.width, h = (int)t.height;
  uint8_t *p = malloc((size_t)w * h * 4);
  [t getBytes:p bytesPerRow:w * 4 fromRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0];
  CGColorSpaceRef rgb = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
  CGContextRef c = CGBitmapContextCreate(p, w, h, 8, w * 4, rgb, (CGBitmapInfo)kCGImageAlphaNoneSkipFirst | kCGBitmapByteOrder32Little);
  CGImageRef image = CGBitmapContextCreateImage(c);
  CGContextRelease(c), CGColorSpaceRelease(rgb), free(p);
  return image;
}
static void write_png(CGImageRef image, NSString *path) {
  [NSFileManager.defaultManager createDirectoryAtPath:path.stringByDeletingLastPathComponent withIntermediateDirectories:YES attributes:nil error:nil];
  CGImageDestinationRef d = CGImageDestinationCreateWithURL((__bridge CFURLRef)[NSURL fileURLWithPath:path], (__bridge CFStringRef)UTTypePNG.identifier, 1, NULL);
  if (!d) {
    printf("can't write %s\n", path.UTF8String);
    return;
  }
  CGImageDestinationAddImage(d, image, NULL), CGImageDestinationFinalize(d), CFRelease(d);
}
static void save(NSString *path) {
  CGImageRef i = seen();
  write_png(i, path), CGImageRelease(i);
}
// N moments of it side by side, each no wider than 480.
static void film(NSString *path, int n, double each) {
  double k = MIN(1, 480 / (W * K));
  int w = W * K * k, h = H * K * k, across = MIN(n, MAX(1, 3840 / (w + 8)));
  CGColorSpaceRef rgb = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
  CGContextRef c = CGBitmapContextCreate(NULL, across * (w + 8), (n + across - 1) / across * (h + 8), 8, 0, rgb, (CGBitmapInfo)kCGImageAlphaNoneSkipLast);
  CGContextSetRGBFillColor(c, .5, .5, .5, 1), CGContextFillRect(c, CGRectMake(0, 0, 1e5, 1e5)), CGContextSetInterpolationQuality(c, kCGInterpolationHigh);
  for (int i = 0; i < n; i++) @autoreleasepool {
      run(each);
      CGImageRef one = seen();
      CGContextDrawImage(c, CGRectMake(i % across * (w + 8) + 4, ((n + across - 1) / across - 1 - i / across) * (h + 8) + 4, w, h), one), CGImageRelease(one);
    }
  CGImageRef all = CGBitmapContextCreateImage(c);
  write_png(all, path), CGImageRelease(all), CGContextRelease(c), CGColorSpaceRelease(rgb);
}

// ---- hands

static void touch(AzPhase p, float x, float y) { az_lock(), app.touch(p, x, y, now), az_unlock(); }
static void tap(float x, float y) { touch(AZ_TOUCH, x, y), run(.05), touch(AZ_UP, x, y); }
static void drag(float x, float y, float dx, float dy, bool let_go) {
  touch(AZ_TOUCH, x, y);
  for (int i = 1; i <= 16; i++) run(1 / 120.0), look(), touch(AZ_MOVE, x + dx * i / 16, y + dy * i / 16);
  if (let_go) touch(AZ_UP, x + dx, y + dy);
}
static void hold(float x, float y) { touch(AZ_TOUCH, x, y), run(.6), touch(AZ_UP, x, y); }
static bool key(int k, bool command) {
  az_lock();
  bool b = app.key && app.key(k, command);
  az_unlock();
  return b;
}
static bool named(const char *name, AzRect *r) {
  stand();
  az_lock();
  int n;
  const AzHot *all = az_hots(&n);
  bool found = false;
  for (int pass = 0; pass < 2 && !found; pass++) // called exactly so, or else beginning so
    for (int i = n; i-- && !found;)
      if (all[i].label && (pass ? !strncasecmp(all[i].label, name, strlen(name)) : !strcmp(all[i].label, name))) found = true, *r = all[i].r;
  az_unlock();
  return found;
}
static bool press(const char *name) {
  AzRect r;
  if (!named(name, &r)) return printf("  nothing here is called %s\n", name), false;
  if (windowed) az_lock(), app.pointer(r.x + r.w / 2, r.y + r.h / 2), az_unlock();
  tap(r.x + r.w / 2, r.y + r.h / 2);
  return true;
}
static bool open_title(const char *title) { // by a touch where it is in sight, else as a search does
  AzRect r;
  if (named(title, &r) && r.y > 0 && r.y + r.h < H) return press(title);
  const ReadShelves *s = read_library(library_);
  bool found = false;
  az_lock();
  for (int k = 0; k < s->count && !found; k++)
    if (!strcmp(s->books[k].title, title) || (really && strstr(s->books[k].title, title))) found = true, reader_open(s->books[k].id, NULL, -1, (ReadSpan){});
  az_unlock();
  if (!found)
    for (int k = printf("  no book here is called “%s”, but:\n", title) * 0; k < s->count; k++) printf("    %s\n", s->books[k].title);
  aza_snap_drop(s);
  return found;
}
static bool open_book(int i) { return open_title(really ? reads[i & 7].title : made_title(i)); }
static void names(void) {
  stand(), az_lock();
  int n;
  const AzHot *all = az_hots(&n);
  for (int i = 0; i < n; i++)
    printf("  %4d %3d  %4.0f %4.0f  %4.0f x %-4.0f %s\n", all[i].what, all[i].n, all[i].r.x, all[i].r.y, all[i].r.w, all[i].r.h, all[i].label ?: "(no name)");
  az_unlock();
}

static void act(NSString *script) {
  static NSDictionary<NSString *, NSNumber *> *keys;
  keys = keys ?: @{
    @"esc": @27,
    @"return": @10,
    @"up": @'u',
    @"down": @'d',
    @"left": @'l',
    @"right": @'r',
    @"tab": @9,
    @"backtab": @25,
    @"pageup": @'P',
    @"pagedown": @'N',
    @"home": @'H',
    @"end": @'E',
    @"delete": @127,
    @"space": @' '
  };
  for (NSString *one in [script componentsSeparatedByString:@";"]) @autoreleasepool {
      NSString *step = [one stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceCharacterSet];
      if (!step.length) continue;
      NSArray<NSString *> *w = [step componentsSeparatedByString:@" "];
      NSString *what = w[0], *words = step.length > what.length ? [step substringFromIndex:what.length + 1] : @"";
      float n[4] = {};
      for (int i = 0; i < 4 && i + 1 < (int)w.count; i++) n[i] = w[i + 1].floatValue;
      float *v = n;
      void (^locked)(void (^)(void)) = ^(void (^b)(void)) { az_lock(), b(), az_unlock(); };
      if ([what isEqual:@"tap"])
        look(), tap(n[0], n[1]);
      else if ([what isEqual:@"name"])
        press(words.UTF8String);
      else if ([what isEqual:@"drag"])
        look(), drag(n[0], n[1], n[2], n[3], w.count < 6);
      else if ([what isEqual:@"pick"])
        look(), locked(^{
          const AzWords *on_it = az_words_now();
          if (on_it) az_words_picked(on_it->from + (int)v[0], on_it->from + (int)v[1], true);
        });
      else if ([what isEqual:@"middle"])
        look(), windowed ? locked(^{ app.pointer(W / 2, H / 2), app.pointer(W / 2 + 8, H / 2); }) : tap(W / 2, H / 2);
      else if ([what isEqual:@"up"])
        touch(AZ_UP, n[0], n[1]);
      else if ([what isEqual:@"hold"])
        look(), hold(n[0], n[1]);
      else if ([what isEqual:@"right"])
        look(), locked(^{ app.secondary(v[0], v[1]); });
      else if ([what isEqual:@"pointer"])
        look(), locked(^{ app.pointer(v[0], v[1]); });
      else if ([what isEqual:@"wheel"]) {
        look();
        for (int i = 0; i < 16; i++) locked(^{ app.wheel(AZ_FINGERS, v[0] / 16, v[1] / 16, v[2], v[3]); }), run(1 / 120.0), look();
        locked(^{ app.wheel(AZ_LIFTED, 0, 0, v[2], v[3]), app.wheel(AZ_STILL, 0, 0, v[2], v[3]); });
      } else if ([what isEqual:@"pinch"]) {
        look(), locked(^{ app.pinch(AZ_TOUCH, 1, v[1], v[2]); });
        for (int i = 1; i <= 16; i++) run(1 / 120.0), locked(^{ app.pinch(AZ_MOVE, 1 + (v[0] - 1) * i / 16, v[1], v[2]); }), look();
        locked(^{ app.pinch(AZ_UP, v[0], v[1], v[2]); });
      } else if ([what isEqual:@"key"] || [what isEqual:@"cmd"]) {
        if (words.length) key(keys[words] ? keys[words].intValue : [words characterAtIndex:0], [what isEqual:@"cmd"]);
      } else if ([what isEqual:@"type"])
        locked(^{ az_text_changed(words.UTF8String); });
      else if ([what isEqual:@"wait"])
        go(w.count > 1 ? n[0] : 1);
      else if ([what isEqual:@"back"])
        locked(^{ az_back(); });
      else if ([what isEqual:@"open"])
        isdigit(words.UTF8String[0]) ? open_book((int)n[0]) : open_title(words.UTF8String);
      else if ([what isEqual:@"settings"])
        locked(^{ ui_command("settings"); }), words.length ? go(1), press(words.UTF8String) : false;
      else if ([what isEqual:@"do"]) {
        __block bool did;
        locked(^{ did = ui_command(words.UTF8String); });
        if (!did) printf("  %s can't be now\n", words.UTF8String);
      } else if ([what isEqual:@"dark"])
        locked(^{ ui_dark(v[0] > 0); });
      else if ([what isEqual:@"account"])
        for (NSString *how in [words componentsSeparatedByString:@" "]) pretend(library_, how.UTF8String);
      else if ([what isEqual:@"welcome"])
        locked(^{ ui_welcome(); });
      else if ([what isEqual:@"url"])
        locked(^{ if (!ui_url(words.UTF8String)) printf("  %s isn't ours\n", words.UTF8String); });
      else if ([what isEqual:@"add"]) {                         // from elsewhere, and opened if it is alone
        const char *paths[64];
        int k = 0;
        for (NSString *f in [words componentsSeparatedByString:@","]) paths[k++] = strdup(f.UTF8String);
        az_lock(), ui_add(paths, k, true), az_unlock();
      } else if ([what isEqual:@"cover"]) {                     // of the first there is
        const ReadShelves *s = read_library(library_);
        if (s->count) ui_cover(s->books[0].id, words.UTF8String);
        aza_snap_drop(s);
      } else if ([what isEqual:@"again"])
        again();
      else if ([what isEqual:@"indexed"]) {                     // until the words of all of them are read, and how long that took
        double from = CACurrentMediaTime();
        int left = 1;
        for (; left && CACurrentMediaTime() - from < 32; usleep(4000)) {
          const ReadShelves *s = read_library(library_);
          left = s->indexing, aza_snap_drop(s);
        }
        printf("  %d left after %.2f s\n", left, CACurrentMediaTime() - from);
      }
      else if ([what isEqual:@"names"])
        names();
      else if ([what isEqual:@"shot"])
        rest(), save(words);
      else if ([what isEqual:@"rest"])
        rest();
      else
        printf("  no such thing to do: %s\n", what.UTF8String);
    }
}

// ---- the screens

typedef struct {
  const char *name;
  bool wide;
  float w, h, k;
} Device;
static const Device devices[] = {{"phone", false, 402, 874, 3},  {"pad", false, 1032, 1376, 2}, {"window", true, 1280, 820, 2},
                                 {"across", false, 874, 402, 3}, {"small", true, 720, 520, 2},  {"large", true, 1920, 1080, 2}};
static bool device(NSString *name, bool dark) {
  for (int i = 0; i < 6; i++)
    if (!strcmp(devices[i].name, name.UTF8String)) return screen(devices[i].wide, devices[i].w, devices[i].h, devices[i].k, dark), true;
  int w, h;
  float k = 0;                                                  // 320x696@3.77: a phone with larger letters
  if (sscanf(name.UTF8String, "%dx%d@%f", &w, &h, &k) < 2 || w < 200 || h < 200 || w > 4096 || h > 4096) return false;
  return screen(w >= 600 && !k, w, h, k ?: w >= 600 ? 2 : 3, dark), true;
}
static const char *const tour[][2] = {
    {"01-library", ""},
    {"02-library-down", "wheel 0 500 200 500"},
    {"03-choices", "hold 100 600"},
    {"04-search", "do find; wait 1; type harbour"},
    {"05-page", "open 0"},
    {"06-controls", "open 0; wait 1; middle"},
    {"07-contents", "open 0; wait 1; do contents"},
    {"08-find", "open 0; wait 1; do find; wait .5; type lantern"},
    {"09-looks", "open 0; wait 1; middle; wait .5; name Appearance"},
    {"10-settings", "settings"},
};
static void shots(NSString *out, NSString *only) {
  for (int d = 0; d < 3; d++)
    for (int dark = 0; dark < 2; dark++)
      for (int i = 0; i < (int)(sizeof tour / sizeof *tour); i++) @autoreleasepool {
          NSString *name = [NSString stringWithFormat:@"%s-%s%s", devices[d].name, tour[i][0], dark ? "-dark" : ""];
          if (only && ![name containsString:only]) continue;
          device(@(devices[d].name), dark), rest(), act(really ? [[@(tour[i][1]) stringByReplacingOccurrencesOfString:@"harbour" withString:@"nature"] stringByReplacingOccurrencesOfString:@"lantern" withString:@"reason"] : @(tour[i][1])), go(1), rest(), save([out stringByAppendingFormat:@"/%@.png", name]);
          printf("%s\n", name.UTF8String);
        }
}

// ---- what a frame costs

static int by_size(const void *a, const void *b) {
  double x = *(const double *)a, y = *(const double *)b;
  return (x > y) - (x < y);
}
// The GPU slows its clock with so little to do, and others are at it too: so every eighth frame is drawn sixteen times without a rest, and costs what lies between the ends of
// two, by the quickest: that one had the GPU to itself. Of the processor it is told what this thread worked, not how long it waited for its turn.
static double worked(void) { return (double)clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID) / 1e9; }
static void bench(const char *name, int n, void (^each)(int i)) {
  enum { BURST = 16, EVERY = 8 };
  static double cpus[1024], gpus[1024];
  id<MTLTexture> t = target(MTLStorageModePrivate);
  int m = 0;
  for (int i = 0; i < n; i++) @autoreleasepool {
      double from = worked();
      az_lock();
      each(i), now += 1 / 120.0, app.step(1 / 120.f, now);
      AzOut o = frame();
      double cpu = worked() - from;
      az_unlock();
      int times = i % EVERY == EVERY / 2 ? BURST : 1;
      id<MTLCommandBuffer> all[BURST];
      for (int k = 0; k < times; k++) {
        az_gpu_free(gpu, 1);
        from = worked();
        all[k] = [queue commandBuffer];
        az_lock(), az_gpu_draw(gpu, all[k], o, t), az_unlock();
        [all[k] commit];
        if (!k) cpu += worked() - from;
      }
      [all[times - 1] waitUntilCompleted];
      cpus[i] = cpu * 1e3;
      if (times == 1) continue;
      double gaps[BURST];
      for (int k = 1; k < BURST; k++) gaps[k - 1] = (all[k].GPUEndTime - all[k - 1].GPUEndTime) * 1e3;
      qsort(gaps, BURST - 1, sizeof *gaps, by_size);
      gpus[m++] = gaps[0];
    }
  qsort(cpus, n, sizeof *cpus, by_size), qsort(gpus, m, sizeof *gpus, by_size);
  printf("%-20s cpu %5.2f  p95 %5.2f  max %5.2f    gpu %5.2f  worst %5.2f\n", name, cpus[n / 2], cpus[n * 95 / 100], cpus[n - 1], gpus[m / 2], gpus[m - 1]);
}
static void benches(void) {
  made_count = 256;
  for (int d = 0; d < 4; d += 2) {
    printf("%s, %.0f x %.0f, 256 books, milliseconds a frame\n", devices[d].name, devices[d].w * devices[d].k, devices[d].h * devices[d].k);
    device(@(devices[d].name), false), rest();
    float x = W / 2, y = H * .6f;
    bench("library scrolls", 240, ^(int i) { app.wheel(AZ_FINGERS, 0, i < 120 ? 24 : -24, x, y); });
    rest();
    AzRect r = {x - 10, y - 10, 20, 20};
    for (int i = 0; i < 24 && !named(made_title(i), &r); i++) {}
    float bx = r.x + r.w / 2, by = r.y + r.h / 2;
    bench("a book opens", 120, ^(int i) {
      if (!i) app.touch(AZ_TOUCH, bx, by, now), app.touch(AZ_UP, bx, by, now + .05);
    });
    rest();
    bench("pages turn", 240, ^(int i) {
      if (i % 24 == 0) app.key('r', false);
    });
    rest();
    float from = W * .8f;
    bench("a page is dragged", 64, ^(int i) { app.touch(!i ? AZ_TOUCH : i == 63 ? AZ_UP : AZ_MOVE, from - i * W / 128, y, now); });
    rest();
    bench("letters grow", 96, ^(int i) {
      if (i % 24 == 0) ui_command("bigger");
    });
    rest();
    bench("nothing moves", 60, ^(int i) { (void)i; });
    bench("the book closes", 120, ^(int i) {
      if (!i)
        while (az_back()) {}
    });
  }
}

// ---- anything at all

static void play(int n, unsigned seed) {
  static const char *const words[] = {"", "h", "harbour", "zzz", "é夜", "%s%n", "a very long search that goes on and on and on for longer than the field and then some more"};
  static const char *const commands[] = {"find", "library", "settings", "bigger", "smaller", "actual", "bookmark", "contents"};
  srand(seed), quiet = true;
  device(@"phone", false);
  long shapes = 0;
  for (int i = 0; i < n; i++) @autoreleasepool {
      float x = rand() % (int)W, y = rand() % (int)H;
      int a = rand(), b = rand();
      az_lock();
      switch (rand() % 20) {
      case 0:
      case 1:
      case 2: az_unlock(), tap(x, y), az_lock(); break;
      case 3:
      case 4:
      case 5: az_unlock(), drag(x, y, a % 400 - 200, b % 900 - 350, rand() % 12), az_lock(); break;
      case 6: app.pinch(AZ_TOUCH, 1, x, y), app.pinch(AZ_MOVE, .2f + a % 40 / 10.f, x, y), app.pinch(AZ_UP, .2f + b % 40 / 10.f, x, y); break;
      case 7:
        az_text_changed(words[a % 7]);
        if (b % 3 == 0) az_text_done();
        break;
      case 8:
      case 9: app.wheel((AzWheel)(a % 5), b % 300 - 150, rand() % 3000 - 1400, x, y); break;
      case 10: az_unlock(), hold(x, y), az_lock(); break;
      case 11: app.key("lrud\n\x1b? PNHE\t"[a % 13], false); break;
      case 12: app.secondary(x, y); break;
      case 13: app.pointer(x, y); break;
      case 14: ui_command(commands[a % 8]); break;
      case 15:
        ui_dark(a % 2);
        if (b % 4 == 0) ui_warned();
        if (b % 4 == 1) ui_leaves();
        break;
      case 16:
        if (a % 8 == 0) W = windowed ? 640 + b % 1200 : 402, H = windowed ? 480 + b % 700 : 874;
        break;
      case 17:
        if (a % 24 == 0) { az_unlock(), screen(b % 2, b % 2 ? 900 : 402, b % 2 ? 700 : 874, 2, a % 2), az_lock(); }
        break;
      default: { // anything that is on the screen
        int k;
        const AzHot *all = az_hots(&k);
        if (k) {
          AzRect r = all[a % k].r;
          az_unlock(), tap(r.x + r.w / 2, r.y + r.h / 2), az_lock();
        }
      }
      }
      az_unlock();
      run(rand() % 24 / 120.0);
      az_lock(), shapes += frame().shape_count, az_unlock();
      if (i % 64 == 0) look();
    }
  printf("%d things done, %ld shapes drawn\n", n, shapes);
}

// ---- somebody who has all day, and misses nothing

static double what_time(void) { return now; }
static void anew(void) {
  for (int i = 0; i < 32; i++) {
    az_lock();
    bool more = az_back();
    az_unlock();
    if (!more) break;
  }
  run(1), stand();
}
static bool leaves(const char *label) {
  return label && (!strcmp(label, "Page") || !strncmp(label, "Add", 3) || !strncmp(label, "Share", 5) || !strncmp(label, "Look Up", 7) || !strncmp(label, "Translate", 9));
}
static int robot(int steps, int only) {
  keyboard = false;                                             // it is the system's, and gone once one comes back: that isn't what is looked at
  static const struct {
    bool wide;
    float w, h;
  } sizes[] = {{true, 1280, 800}, {true, 720, 520}, {true, 1920, 1100}, {false, 402, 874}, {false, 375, 667}, {false, 1032, 1376}, {false, 320, 693}};
  int all = 0;
  quiet = true;
  for (int i = 0; i < 7; i++) {
    if (only >= 0 && i != only) continue;
    screen(sizes[i].wide, sizes[i].w, sizes[i].h, 2, i % 2), rest();
    printf("%.0f x %.0f\n", W, H);
    all += az_robot(&(AzRobot){.app = app, .wide = sizes[i].wide, .w = W, .h = H, .run = run, .look = stand, .now = what_time, .fresh = anew, .leaves = leaves}, steps,
                    getenv("SEED") ? atoi(getenv("SEED")) : 7);
  }
  return all > 0;
}

#include "check.m"

int main(int argc, char **argv) {
  @autoreleasepool {
    setvbuf(stdout, NULL, _IOLBF, 0);
    NSMutableArray<NSString *> *a = [NSMutableArray new];
    for (int i = 1; i < argc; i++) [a addObject:@(argv[i])];
    NSString *what = a.count ? a[0] : @"";
    work = @(getenv("WORK") ?: "build/ui/run");
    gpu_open(@(getenv("SHADERS") ?: "build/ui"), [@(getenv("ENGINE") ?: ".") stringByAppendingPathComponent:@"assets/SF.ttf"], [work stringByAppendingString:@"-caches"], false);
    queue = [dev newCommandQueue];
    int code = 0;
    if ([what isEqual:@"do"] || [what isEqual:@"film"]) {
      if (a.count < 3) return puts("do \"SCRIPT\" OUT.png [phone|pad|window|WxH|WxH@SCALE] [dark] [many|books=N|odd] [still]"), 64;
      NSArray *rest_ = [a subarrayWithRange:NSMakeRange(3, a.count - 3)];
      int n = 8;
      double each = 1 / 20.;
      bool dark = false, there = false;
      NSString *on_ = @"phone";
      for (NSString *s in rest_) {
        if ([s isEqual:@"dark"])
          dark = true;
        else if ([s isEqual:@"many"])
          made_count = 256;
        else if ([s isEqual:@"odd"])
          oddly = true;
        else if ([s isEqual:@"real"])
          really = true;
        else if ([s isEqual:@"still"])
          az_still = true;
        else if ([s hasPrefix:@"books="])
          made_count = MIN(MAX([s substringFromIndex:6].intValue, 0), 8192);
        else if (![s isEqual:@"light"] && (isdigit([s characterAtIndex:0]) || [s hasPrefix:@"."]) && ![s containsString:@"x"])
          there ? (each = s.doubleValue) : (n = s.intValue), there = true;
        else
          on_ = s;
      }
      if (!device(on_, dark)) return printf("no device called %s\n", on_.UTF8String), 64;
      rest(), act(a[1]);
      if ([what isEqual:@"film"])
        film(a[2], MIN(MAX(n, 1), 64), each);
      else
        go(1), rest(), save(a[2]);
      printf("%s\n", a[2].UTF8String);
    } else if ([what isEqual:@"shots"] && a.count > 1)
      really = a.count > 2 && [a.lastObject isEqual:@"real"], shots(a[1], a.count > 2 + really ? a[2] : nil);
    else if ([what isEqual:@"bench"])
      benches();
    else if ([what isEqual:@"play"])
      play(a.count > 1 ? a[1].intValue : 1024, a.count > 2 ? a[2].intValue : 7);
    else if ([what isEqual:@"robot"])
      code = robot(a.count > 1 ? a[1].intValue : 256, a.count > 2 ? a[2].intValue : -1);
    else if ([what isEqual:@"check"])
      code = check(a.count > 1 ? a[1].intValue : -1);
    else
      puts("do, film, shots, bench, play, robot or check: see run.sh"), code = 64;
    if (app.draw) az_lock(), ui_close(), az_unlock();
    library_away();
    [NSFileManager.defaultManager removeItemAtPath:[work stringByAppendingString:@"-caches"] error:nil];
    settings_anew();
    return code;
  }
}
