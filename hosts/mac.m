// The Mac's app: one window with one view in it, its menus, and what only the system can do. All plain AppKit, without a nib, so that the window is there, whole, a tenth of a
// second after the app is opened.
#import "host.h"
#import <AppKit/AppKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
void checks_begin(void);

@interface App : NSObject <NSApplicationDelegate, NSWindowDelegate, NSMenuItemValidation>
@end
static NSWindow *window;

static bool dark(void) {
  return [[NSApp.effectiveAppearance bestMatchFromAppearancesWithNames:@[NSAppearanceNameAqua, NSAppearanceNameDarkAqua]] isEqual:NSAppearanceNameDarkAqua];
}
// The window's own buttons, its edge and the system's panels are as light as what is in it.
static void lit(void) {
  NSAppearance *a = [NSAppearance appearanceNamed:app_light ? NSAppearanceNameAqua : NSAppearanceNameDarkAqua];
  if (![window.appearance.name isEqual:a.name]) window.appearance = a;
  [app_shown ground:CGColorGetConstantColor(app_light ? kCGColorWhite : kCGColorBlack)];
}

// ---- what the interface asks for

static void pick(NSArray<UTType *> *types, BOOL several, void (^then)(NSArray<NSURL *> *)) {
  NSOpenPanel *p = [NSOpenPanel openPanel];
  p.allowedContentTypes = types;
  p.allowsMultipleSelection = several;
  [p beginSheetModalForWindow:window
            completionHandler:^(NSModalResponse r) {
              if (r == NSModalResponseOK) then(p.URLs);
            }];
}
void app_do(UiWish wish, NSString *text, CGRect r) {
  if (app_testing && wish != UI_BARS && wish < UI_PLAY) return; // nobody has asked for it: no panel, nothing in his hand or on his clipboard. What plays is mute (app_play)
  CGRect at = app_place(r);
  if (CGRectIsEmpty(at)) at = CGRectMake(NSMidX(app_shown.bounds), NSMidY(app_shown.bounds), 1, 1);
  switch (wish) {
  case UI_PICK_BOOKS: return pick(@[UTTypeEPUB, UTTypePDF], YES, ^(NSArray<NSURL *> *all) { app_add(all, false); });
  case UI_PICK_COVER: return pick(@[UTTypeImage], NO, ^(NSArray<NSURL *> *all) { app_tell(^{ ui_cover(text.UTF8String, all[0].fileSystemRepresentation); }); });
  case UI_OPEN_URL: {
    NSURL *u = [NSURL URLWithString:text];
    if (u) [NSWorkspace.sharedWorkspace openURL:u];
    return;
  }
  case UI_COPY: [NSPasteboard.generalPasteboard clearContents], [NSPasteboard.generalPasteboard setString:text forType:NSPasteboardTypeString]; return;
  case UI_SHARE: return [[[NSSharingServicePicker alloc] initWithItems:@[text]] showRelativeToRect:at ofView:app_shown preferredEdge:NSRectEdgeMinY];
  case UI_LOOK_UP: {
    NSAttributedString *s = [[NSAttributedString alloc] initWithString:text attributes:@{NSFontAttributeName: [NSFont systemFontOfSize:MAX(12, MIN(at.size.height * .7, 36))]}];
    return [app_shown showDefinitionForAttributedString:s atPoint:CGPointMake(at.origin.x, NSMaxY(at))];
  }
  case UI_TRANSLATE: {
    NSViewController *c = app_translation(text);
    if (!c) return;
    NSPopover *p = [NSPopover new];
    p.behavior = NSPopoverBehaviorTransient;
    p.contentViewController = c;
    return [p showRelativeToRect:at ofView:app_shown preferredEdge:NSRectEdgeMinY];
  }
  case UI_FELT:
    return [NSHapticFeedbackManager.defaultPerformer performFeedbackPattern:[text isEqual:@"tick"] ? NSHapticFeedbackPatternAlignment : NSHapticFeedbackPatternGeneric
                                                            performanceTime:NSHapticFeedbackPerformanceTimeNow];
  case UI_BARS: return lit();   // the window has none, but this is said also when the light changes
  case UI_SIGN_IN_PAGE: return; // the code is drawn in the window
  case UI_PLAY: return app_play(text, r);
  case UI_PAUSE: return app_pause(text.length > 0);
  case UI_SEEK: return app_seek(text.doubleValue);
  }
}

// ---- menus

static NSMenuItem *item(NSString *title, SEL action, NSString *key, NSEventModifierFlags held) {
  NSMenuItem *i = [[NSMenuItem alloc] initWithTitle:title action:action keyEquivalent:key];
  i.keyEquivalentModifierMask = held;
  return i;
}
static NSMenuItem *ours(NSString *title, NSString *key, NSString *command) { // one of ui_command's
  NSMenuItem *i = item(title, @selector(command:), key, NSEventModifierFlagCommand);
  i.target = NSApp.delegate;
  i.representedObject = command;
  return i;
}
static NSMenuItem *menu(NSString *title, NSArray<NSMenuItem *> *items) {
  NSMenuItem *i = [NSMenuItem new];
  i.submenu = [[NSMenu alloc] initWithTitle:title];
  i.submenu.itemArray = items;
  i.title = title;
  return i;
}
static NSMenu *menus(void) {
  enum { CMD = NSEventModifierFlagCommand, SHIFT = NSEventModifierFlagShift, OPTION = NSEventModifierFlagOption, CONTROL = NSEventModifierFlagControl };
  NSMenuItem * (^line)(void) = ^{ return NSMenuItem.separatorItem; };
  NSMenuItem *services = menu(@"Services", @[]), *also = ours(@"Bigger", @"=", @"bigger"); // ⌘= is ⌘+ without the shift
  also.hidden = YES, also.allowsKeyEquivalentWhenHidden = YES;
  NSMenuItem *windows = menu(@"Window", @[
    item(@"Minimize", @selector(performMiniaturize:), @"m", CMD), item(@"Zoom", @selector(performZoom:), @"", 0), line(),
    item(@"Bring All to Front", @selector(arrangeInFront:), @"", 0)
  ]);
  NSMenuItem *help = menu(@"Help", @[item(@"Read on the Web", @selector(web:), @"", 0)]);
  NSMenu *bar = [NSMenu new];
  bar.itemArray = @[
    menu(@"Read",
         @[
           item(@"About Read", @selector(orderFrontStandardAboutPanel:), @"", 0), line(), ours(@"Settings…", @",", @"settings"), line(), services, line(),
           item(@"Hide Read", @selector(hide:), @"h", CMD), item(@"Hide Others", @selector(hideOtherApplications:), @"h", CMD | OPTION),
           item(@"Show All", @selector(unhideAllApplications:), @"", 0), line(), item(@"Quit Read", @selector(terminate:), @"q", CMD)
         ]),
    menu(@"File", @[ours(@"Add Books…", @"o", @"add"), line(), item(@"Close Window", @selector(performClose:), @"w", CMD)]),
    menu(@"Edit",
         @[
           item(@"Undo", @selector(undo:), @"z", CMD), item(@"Redo", @selector(redo:), @"z", CMD | SHIFT), line(), item(@"Cut", @selector(cut:), @"x", CMD),
           item(@"Copy", @selector(copy:), @"c", CMD), item(@"Paste", @selector(paste:), @"v", CMD), item(@"Select All", @selector(selectAll:), @"a", CMD), line(),
           ours(@"Find…", @"f", @"find")
         ]),
    menu(@"View",
         @[
           ours(@"Bigger", @"+", @"bigger"), also, ours(@"Smaller", @"-", @"smaller"), ours(@"Actual Size", @"0", @"actual"), line(), ours(@"Contents", @"t", @"contents"),
           ours(@"Bookmark This Page", @"d", @"bookmark"), line(), ours(@"Back to Library", @"l", @"library"), line(),
           item(@"Enter Full Screen", @selector(toggleFullScreen:), @"f", CMD | CONTROL)
         ]),
    windows,
    help,
  ];
  NSApp.servicesMenu = services.submenu, NSApp.windowsMenu = windows.submenu, NSApp.helpMenu = help.submenu;
  return bar;
}

// ---- the app

void app_rests(void) { app_keep_size(window.backingScaleFactor, 0, 0, 0, 0); }

@implementation App {
  bool _leaving, _replied;
}
- (void)command:(NSMenuItem *)i {
  app_command([i.representedObject UTF8String]), lit();
}
- (void)web:(id)sender {
  [NSWorkspace.sharedWorkspace openURL:[NSURL URLWithString:@"https://aza.network"]];
}
- (BOOL)validateMenuItem:(NSMenuItem *)i {
  if (i.action != @selector(command:)) return YES;
  az_lock();
  bool can = ui_can([i.representedObject UTF8String]);
  az_unlock();
  return can;
}

- (void)applicationWillFinishLaunching:(NSNotification *)n {
  az_tell("launching");
  window = [[NSWindow alloc]
      initWithContentRect:NSMakeRect(0, 0, 1180, 820)
                styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable | NSWindowStyleMaskFullSizeContentView
                  backing:NSBackingStoreBuffered
                    defer:YES];
  window.title = @"Read";
  window.titleVisibility = NSWindowTitleHidden;
  window.titlebarAppearsTransparent = YES;
  window.releasedWhenClosed = NO;
  window.contentMinSize = NSMakeSize(760, 540);
  window.collectionBehavior = NSWindowCollectionBehaviorFullScreenPrimary;
  window.tabbingMode = NSWindowTabbingModeDisallowed;
  window.delegate = self;
  [window center];
  // Where the app before this one left it, once; then where this one does.
  if (!app_testing && ([window setFrameUsingName:@"main"] || [window setFrameUsingName:@"main-AppWindow-1"])) {}
  if (!app_testing) window.frameAutosaveName = @"main";
  AzView *v = app_view(dark());
  v.dropped = ^(NSArray<NSURL *> *files) { return app_add(files, false), YES; };
  v.files = YES;
  window.contentView = v;
  lit();
  az_tell("window");
  if (app_testing)
    window.alphaValue = 0, window.ignoresMouseEvents = YES, [window orderFront:nil]; // never seen, and takes no clicks
  else
    [window makeKeyAndOrderFront:nil];
  NSApp.mainMenu = menus(); // after the window: nobody reads them sooner
  [NSApp addWindowsItem:window title:window.title filename:NO];
}
- (void)applicationDidFinishLaunching:(NSNotification *)n {
  [NSApp addObserver:self forKeyPath:@"effectiveAppearance" options:0 context:NULL];
  if (!app_testing) [NSApp activate];
#if DEBUG
  checks_begin();
#endif
}
- (void)observeValueForKeyPath:(NSString *)path ofObject:(id)o change:(NSDictionary *)c context:(void *)x {
  app_tell(^{ ui_dark(dark()); }), lit();
}

- (void)application:(NSApplication *)a openURLs:(NSArray<NSURL *> *)urls { // dropped on the Dock icon, opened from the Finder, or an address
  NSMutableArray<NSURL *> *files = [NSMutableArray new];
  for (NSURL *u in urls) u.fileURL ? [files addObject:u] : app_opened(u);
  app_add(files, true);
}
- (BOOL)application:(NSApplication *)a continueUserActivity:(NSUserActivity *)what restorationHandler:(void (^)(NSArray<id<NSUserActivityRestoring>> *))h {
  return what.webpageURL ? app_opened(what.webpageURL), YES : NO;
}
- (BOOL)applicationSupportsSecureRestorableState:(NSApplication *)a {
  return YES;
}
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)a {
  return YES;
}

// The place in the book, and whatever else was changed, is written and on its way before Read quits, for two seconds at most. Nobody sees it wait.
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication *)a {
  if (_leaving) return NSTerminateNow;
  _leaving = true;
  app_rests();
  [window orderOut:nil];
  app_tell(^{ ui_leaves(); });
  dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
    read_library_flush(app_library, 2048);
    CFRunLoopPerformBlock(CFRunLoopGetMain(), (__bridge CFTypeRef) @[(__bridge id)kCFRunLoopCommonModes, NSModalPanelRunLoopMode],
                          ^{ [self reply]; }); // not by the main queue: asked to quit from there it stands still until this is answered
    CFRunLoopWakeUp(CFRunLoopGetMain());
  });
  return NSTerminateLater;
}
- (void)reply {
  if (!_replied) _replied = true, [NSApp replyToApplicationShouldTerminate:YES];
}
- (void)applicationDidResignActive:(NSNotification *)n {
  dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{ read_library_flush(app_library, 4096); });
}
- (void)applicationDidBecomeActive:(NSNotification *)n {
  if (app_library) read_library_woke(app_library);
}
@end

int main(void) {
  @autoreleasepool {
    app_begin(false);
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE, 0), ^{ CGMainDisplayID(); }); // the window server's part of an app takes a while to answer, and it is asked now
    NSApplication *a = NSApplication.sharedApplication;
    static App *app;
    a.delegate = app = [App new];
    a.activationPolicy = app_testing ? NSApplicationActivationPolicyAccessory : NSApplicationActivationPolicyRegular;
    az_tell("application");
    [a run];
  }
  return 0;
}
