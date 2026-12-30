// The app itself, by script, for tests/app.sh and for whoever wants to see it: READ_ADD names files (or folders of them) to add at launch, READ_DRIVE says what is done then.
//   wait 1 · tap x y · name Label · drag x y dx dy · key esc · type words · open Title · do find · until Label (8 seconds at most) · gone Label · says Label = words · back · tell
//   words · link URL · names · pace · quit
// Only in a build that isn't shipped.
#import "host.h"
void checks_begin(void);
#if DEBUG
#define Rect AzRect
#include "stage.h"
#undef Rect

static int failed;
static bool named(NSString *name, AzRect *r) {
  az_lock();
  int n;
  const AzHot *all = az_hots(&n);
  bool found = false;
  for (int pass = 0; pass < 2 && !found; pass++)
    for (int i = n; i-- && !found;)
      if (all[i].label && (pass ? !strncasecmp(all[i].label, name.UTF8String, strlen(name.UTF8String)) : !strcmp(all[i].label, name.UTF8String))) found = true, *r = all[i].r;
  az_unlock();
  return found;
}
static void touch(AzPhase phase, float x, float y) {
  app_tell(^{ app_ways.touch(phase, x, y, CACurrentMediaTime()); });
}
static void tap(float x, float y) { touch(AZ_TOUCH, x, y), usleep(32000), touch(AZ_UP, x, y); }
static void adding(void *context, const char *id, const AzaError *error) {
  (void)id;
  if (error) printf("FAIL adding: %s\n", error->message), failed++;
  dispatch_semaphore_signal((__bridge dispatch_semaphore_t)context);
}

static void drive(NSString *script) { // on a thread of its own
  AzRect r;
  for (NSString *one in [script componentsSeparatedByString:@";"]) @autoreleasepool {
      NSString *step = [one stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceCharacterSet];
      if (!step.length) continue;
      NSArray<NSString *> *w = [step componentsSeparatedByString:@" "];
      NSString *what = w[0], *words = step.length > what.length ? [step substringFromIndex:what.length + 1] : @"";
      float n[4] = {};
      for (int i = 0; i < 4 && i + 1 < (int)w.count; i++) n[i] = w[i + 1].floatValue;
      if ([what isEqual:@"wait"])
        usleep((useconds_t)(n[0] * 1e6));
      else if ([what isEqual:@"tap"])
        tap(n[0], n[1]);
      else if ([what isEqual:@"name"] || [what isEqual:@"open"])
        named(words, &r) ? tap(r.x + r.w / 2, r.y + r.h / 2) : (void)(failed++, printf("FAIL nothing here is called %s\n", words.UTF8String));
      else if ([what isEqual:@"drag"]) {
        for (int i = 0; i <= 16; i++) touch(!i ? AZ_TOUCH : i < 16 ? AZ_MOVE : AZ_UP, n[0] + n[2] * i / 16, n[1] + n[3] * i / 16), usleep(8000);
      } else if ([what isEqual:@"key"]) {
        int k = [words isEqual:@"esc"]  ? 27
            : [words isEqual:@"return"] ? '\n'
            : [words isEqual:@"left"]   ? 'l'
            : [words isEqual:@"right"]  ? 'r'
            : words.length              ? [words characterAtIndex:0]
                                        : 0;
        app_tell(^{ app_ways.key(k, false); });
      } else if ([what isEqual:@"type"])
        app_tell(^{ az_text_changed(words.UTF8String); });
      else if ([what isEqual:@"do"])
        dispatch_sync(dispatch_get_main_queue(), ^{
          if (!app_command(words.UTF8String)) printf("FAIL %s can't be now\n", words.UTF8String), failed++;
        });
      else if ([what isEqual:@"back"])
        app_tell(^{ az_back(); });
      else if ([what isEqual:@"link"])
        dispatch_sync(dispatch_get_main_queue(), ^{ app_opened([NSURL URLWithString:words]); });
      else if ([what isEqual:@"until"] || [what isEqual:@"gone"]) {
        bool want = [what isEqual:@"until"];
        double from = CACurrentMediaTime();
        while (named(words, &r) != want && CACurrentMediaTime() - from < 8) usleep(8000);
        bool so = named(words, &r) == want;
        failed += !so, printf("%s %s %s (%.0f ms)\n", so ? "ok  " : "FAIL", what.UTF8String, words.UTF8String, (CACurrentMediaTime() - from) * 1e3);
      } else if ([what isEqual:@"says"]) { // Label = what a screen reader is to be told of it, or how that begins: within eight seconds
        NSArray<NSString *> *both = [words componentsSeparatedByString:@" = "];
        double from = CACurrentMediaTime();
        NSString *said = @"nothing: it isn't there";
        bool so = false;
        for (; !so && CACurrentMediaTime() - from < 8; usleep(8000)) {
          az_lock();
          int count;
          const AzHot *all = az_hots(&count);
          for (int i = 0; i < count; i++)
            if (all[i].label && !strcmp(all[i].label, both[0].UTF8String)) said = @(app_ways.value(all[i].what, all[i].n).text);
          az_unlock();
          so = [said hasPrefix:both.lastObject];
        }
        failed += !so, printf("%s %s says %s\n", so ? "ok  " : "FAIL", both[0].UTF8String, said.UTF8String);
      } else if ([what isEqual:@"tell"])
        printf("%s\n", words.UTF8String);
      else if ([what isEqual:@"names"]) {
        az_lock();
        int count;
        const AzHot *all = az_hots(&count);
        for (int i = 0; i < count; i++)
          printf("  %4d %3d  %4.0f %4.0f  %4.0f x %-4.0f %s\n", all[i].what, all[i].n, all[i].r.x, all[i].r.y, all[i].r.w, all[i].r.h, all[i].label ?: "(no name)");
        az_unlock();
      } else if ([what isEqual:@"pace"]) {
        AzPace p = az_pace();
        printf("pace: %d frames, %d late, cpu %.2f worst %.2f, gpu %.2f worst %.2f ms\n", p.frames, p.late, p.cpu_ms, p.cpu_worst_ms, p.gpu_ms, p.gpu_worst_ms);
      } else if ([what isEqual:@"quit"])
        dispatch_sync(dispatch_get_main_queue(), ^{ app_rests(); }), read_library_flush(app_library, 4096), printf("%d failed\n", failed), fflush(stdout), exit(failed != 0);
      else
        printf("no such thing to do: %s\n", what.UTF8String);
      fflush(stdout);
    }
}
void checks_begin(void) {
  NSString *add = app_setting(@"READ_ADD"), *script = app_setting(@"READ_DRIVE");
  if (!app_testing || (!add && !script)) return;
  dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
    for (NSString *at in [add componentsSeparatedByString:@":"]) {
      NSArray<NSString *> *in = [[NSFileManager.defaultManager contentsOfDirectoryAtPath:at error:nil] sortedArrayUsingSelector:@selector(compare:)];
      for (NSString *f in in ?: @[@""]) {
        NSString *file = f.length ? [at stringByAppendingPathComponent:f] : at;
        if (![@[@"epub", @"pdf"] containsObject:file.pathExtension.lowercaseString]) continue;
        dispatch_semaphore_t done = dispatch_semaphore_create(0);
        read_add(app_library, strdup(file.fileSystemRepresentation), adding, (__bridge void *)done);
        dispatch_semaphore_wait(done, dispatch_time(DISPATCH_TIME_NOW, 32 * NSEC_PER_SEC));
      }
    }
    drive(script ?: @"");
  });
}
#endif
