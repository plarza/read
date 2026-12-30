#import "host.h"
#import <AVKit/AVKit.h>
#import <dlfcn.h>

ReadLibrary *app_library;
AzView *app_shown;
bool app_testing, app_light = true;
AzApp app_ways;
static dispatch_group_t ready;
static void interface(bool phone);

NSString *app_setting(NSString *name) { return NSProcessInfo.processInfo.environment[name] ?: [NSUserDefaults.standardUserDefaults volatileDomainForName:NSArgumentDomain][name]; }

void app_tell(void (^what)(void)) { az_lock(), what(), az_unlock(), az_wake(); }
bool app_command(const char *name) {
  if (!app_shown) return false;
  __block bool did;
  app_tell(^{ did = ui_command(name); });
  [app_shown keyboard]; // it may have asked for something to be typed
  return did;
}

// ---- opening

static void changed(void *context) {
  (void)context, app_tell(^{ ui_library_changed(); });
}
static void moved(void *context, const char *book) {
  (void)context, app_tell(^{ ui_book_moved(book); });
}

void app_begin(bool phone) {
  NSString *own = app_setting(@"READ_LIBRARY"), *name = @"network.aza.read";
  bool thrown = [app_setting(@"READ_TESTING") isEqual:@"1"] || [NSProcessInfo.processInfo.arguments containsObject:@"-uiTesting"];
  app_testing = own || thrown;
  if (thrown && !own) own = [NSTemporaryDirectory() stringByAppendingFormat:@"read-testing-%d", getpid()];
  NSString * (^in)(NSSearchPathDirectory) =
      ^(NSSearchPathDirectory d) { return [NSSearchPathForDirectoriesInDomains(d, NSUserDomainMask, YES).firstObject stringByAppendingPathComponent:name]; };
  NSString *folder = [own ?: in(NSApplicationSupportDirectory) stringByAppendingPathComponent:@"library"],
           *caches = own ? [own stringByAppendingPathComponent:@"caches"] : in(NSCachesDirectory);
  for (NSString *f in @[folder, caches]) [NSFileManager.defaultManager createDirectoryAtPath:f withIntermediateDirectories:YES attributes:nil error:nil];
  if (app_testing) { // settings of its own, never the real ones
    if (thrown) [NSUserDefaults.standardUserDefaults removePersistentDomainForName:@"network.aza.read.testing"];
    read_prefs_apart("network.aza.read.testing");
  }
  ready = dispatch_group_create();
  dispatch_queue_t at_once = dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE, 0);
  dispatch_group_async(ready, at_once, ^{ gpu_open(NSBundle.mainBundle.resourcePath, [NSBundle.mainBundle pathForResource:@"SF" ofType:@"ttf"], caches, phone); });
  dispatch_group_async(ready, at_once, ^{
    static ReadLibraryOptions o;
    o = (ReadLibraryOptions){.folder = strdup(folder.fileSystemRepresentation),
                             .caches = strdup(caches.fileSystemRepresentation),
                             .testing = app_testing,
                             .phone = phone,
                             .changed = changed,
                             .moved = moved};
    app_library = read_library_open(&o);
    az_tell("library");
  });
  // Then the interface, and a frame that nobody sees: it asks for its covers and sets its page while the system still makes a window.
  dispatch_group_t both = ready;
  ready = dispatch_group_create();
  dispatch_group_enter(ready);
  dispatch_group_notify(both, at_once, ^{
    interface(phone);
    dispatch_group_leave(ready);
  });
}

static void wish(UiWish w, const char *text, AzRect r) {
  NSString *words = @(text ?: "");
  if (w == UI_BARS) app_light = az_light; // as it is while this is asked: the paper's, while a book is open
  dispatch_async(dispatch_get_main_queue(), ^{ app_do(w, words, CGRectMake(r.x, r.y, r.w, r.h)); });
}
static bool was_dark;
static void interface(bool phone) {
  AzaBuf last = {}, dark = {};
  read_pref("screen", &last), read_pref("AppleInterfaceStyle", &dark); // the second is the Mac's own, and there for every app
  float w, h, k, x, y, right, foot;
  az_lock();
  app_ways = ui_open(app_library, (UiHost){wish}, !phone, was_dark = dark.length);
  if (last.length && sscanf(last.at, "%f %f %f %f %f %f %f", &w, &h, &k, &x, &y, &right, &foot) == 7 && w > 64 && h > 64 && k > 0) {
    az_begin(w, h, k, CACurrentMediaTime());
    app_ways.draw(w, h, k, CACurrentMediaTime(), (AzRect){x, y, w - x - right, h - y - foot});
    az_end();
  }
  az_unlock();
  aza_free(&last), aza_free(&dark);
  az_tell("interface");
}
// How large it is now, for the next time.
void app_keep_size(CGFloat scale, CGFloat left, CGFloat top, CGFloat right, CGFloat foot) {
  CGFloat z = app_shown.zoom;
  CGSize b = app_shown.bounds.size;
  char s[128];
  snprintf(s, sizeof s, "%.3f %.3f %.3f %.3f %.3f %.3f %.3f", b.width / z, b.height / z, scale * z, left / z, top / z, right / z, foot / z);
  if (b.width > 64) read_pref_set("screen", s);
}
AzView *app_view(bool dark) {
  dispatch_group_wait(ready, DISPATCH_TIME_FOREVER);
  az_lock();
  if (dark != was_dark) ui_dark(dark);
  if (!app_testing) ui_welcome();
  az_unlock();
  return app_shown = [[AzView alloc] initWithApp:app_ways gpu:the_gpu device:the_device];
}

// ---- what comes from elsewhere

void app_add(NSArray<NSURL *> *files, bool open) {
  int n = 0;
  const char **paths = malloc((files.count + 1) * sizeof *paths);
  for (NSURL *u in files)
    if (u.fileURL) paths[n++] = u.fileSystemRepresentation;
  if (n) app_tell(^{ ui_add(paths, n, open); });
  free(paths);
}
void app_opened(NSURL *url) {
  if (url.fileURL)
    app_add(@[url], true);
  else
    app_tell(^{ ui_url(url.absoluteString.UTF8String); });
}

CGRect app_place(CGRect r) {
  CGFloat k = app_shown.zoom;
  return CGRectMake(r.origin.x * k, r.origin.y * k, r.size.width * k, r.size.height * k);
}

// ---- what a book sounds and moves like

#if TARGET_OS_IPHONE
#define PlayerView UIView
#else
#define PlayerView AVPlayerView
#endif
void app_play(NSString *file, CGRect r) {
  static NSString *playing;
  static AVPlayer *player;
  static PlayerView *view;
#if TARGET_OS_IPHONE
  static AVPlayerViewController *controls;
#endif
  if ([file isEqual:playing]) {
    view.frame = app_place(r);
    return;
  } // the page moved under it
  [player pause], [view removeFromSuperview];
  player = nil, view = nil, playing = nil;
#if TARGET_OS_IPHONE
  [controls willMoveToParentViewController:nil], [controls removeFromParentViewController], controls = nil;
#endif
  if (!file.length) return;
  playing = file;
  player = [AVPlayer playerWithURL:[NSURL fileURLWithPath:file]];
#if TARGET_OS_IPHONE
  [AVAudioSession.sharedInstance setCategory:AVAudioSessionCategoryPlayback error:nil]; // heard also when the phone is silent: somebody asked for it
  controls = [AVPlayerViewController new];
  controls.player = player;
  [app_shown.window.rootViewController addChildViewController:controls];
  view = controls.view;
#else
  view = [AVPlayerView new];
  view.player = player;
  view.controlsStyle = AVPlayerViewControlsStyleInline;
  view.showsFullScreenToggleButton = YES;
#endif
  view.frame = app_place(r);
  [app_shown addSubview:view];
#if TARGET_OS_IPHONE
  [controls didMoveToParentViewController:app_shown.window.rootViewController];
#endif
  [player play];
}

// ---- translating: the system has a card for it, but only Swift is given it by name

id app_translation(NSString *text) {
  dlopen("/System/Library/PrivateFrameworks/TranslationUIServices.framework/TranslationUIServices", RTLD_LAZY);
  Class card = NSClassFromString(@"LTUITranslationViewController");
  if (![card instancesRespondToSelector:@selector(setText:)]) return nil;
  id c = [card new];
  [c setValue:[[NSAttributedString alloc] initWithString:text] forKey:@"text"];
  return c;
}
