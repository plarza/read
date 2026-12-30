// The iPhone's and the iPad's app: one window with one view in it, and what only the system can do.
#import "host.h"
#import <PhotosUI/PhotosUI.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#import <dlfcn.h>
#import <objc/message.h>
void checks_begin(void);

static NSArray<UTType *> *books(void) { return @[UTTypeEPUB, UTTypePDF]; }

// ---- the screen: the status bar and the home line come and go with the reader's controls

@interface Screen : UIViewController <UIDropInteractionDelegate, UIDocumentPickerDelegate, PHPickerViewControllerDelegate>
@property(nonatomic) BOOL bare;
@property(nonatomic) NSString *book; // whose cover is being picked
@end
static Screen *shown;
static bool dark(UIScene *s) { return ((UIWindowScene *)s).traitCollection.userInterfaceStyle == UIUserInterfaceStyleDark; } // the scene's: the window's own follows the theme

static NSString *room(NSString *name) { // a new folder for what another app hands over: its own file goes as soon as it has been given
  NSString *f = [NSTemporaryDirectory() stringByAppendingPathComponent:[@"arrived/" stringByAppendingString:NSUUID.UUID.UUIDString]];
  [NSFileManager.defaultManager createDirectoryAtPath:f withIntermediateDirectories:YES attributes:nil error:nil];
  return [f stringByAppendingPathComponent:name.length ? name.lastPathComponent : @"book"];
}
static void taken(NSItemProvider *from, UTType *type, void (^then)(NSURL *mine)) { // on any thread; nil: it couldn't be
  [from loadFileRepresentationForTypeIdentifier:type.identifier completionHandler:^(NSURL *u, NSError *) {
    NSString *mine = room(u.lastPathComponent);
    then(u && [NSFileManager.defaultManager copyItemAtPath:u.path toPath:mine error:nil] ? [NSURL fileURLWithPath:mine] : nil);
  }];
}
static void clear_out(void) { // what was handed over more than an hour ago is in the library
  NSString *documents = NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES).firstObject;
  NSFileManager *files = NSFileManager.defaultManager;
  for (NSString *f in @[[NSTemporaryDirectory() stringByAppendingPathComponent:@"arrived"], [documents stringByAppendingPathComponent:@"Inbox"]])
    for (NSString *one in [files contentsOfDirectoryAtPath:f error:nil]) {
      NSString *path = [f stringByAppendingPathComponent:one];
      if (-[files attributesOfItemAtPath:path error:nil].fileModificationDate.timeIntervalSinceNow > 4096) [files removeItemAtPath:path error:nil];
    }
}

@implementation Screen
- (void)loadView {
  self.view = [UIView new];
  self.view.backgroundColor = UIColor.systemBackgroundColor;
  AzView *v = app_view(dark(UIApplication.sharedApplication.connectedScenes.anyObject));
  v.frame = self.view.bounds;
  v.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
  [v ground:CGColorGetConstantColor(app_light ? kCGColorWhite : kCGColorBlack)];
  [v addInteraction:[[UIDropInteraction alloc] initWithDelegate:self]];
  [self.view addSubview:v];
}
- (BOOL)prefersStatusBarHidden {
  return self.bare;
}
- (BOOL)prefersHomeIndicatorAutoHidden {
  return self.bare;
}
- (UIStatusBarAnimation)preferredStatusBarUpdateAnimation {
  return UIStatusBarAnimationFade;
}
- (UIStatusBarStyle)preferredStatusBarStyle {
  return app_light ? UIStatusBarStyleDarkContent : UIStatusBarStyleLightContent;
}
- (void)barsShown:(BOOL)on {
  self.bare = !on;
  [app_shown ground:CGColorGetConstantColor(app_light ? kCGColorWhite : kCGColorBlack)];
  self.view.window.overrideUserInterfaceStyle = app_light ? UIUserInterfaceStyleLight : UIUserInterfaceStyleDark; // the system's own sheets and keyboard with it
  [UIView animateWithDuration:.25 animations:^{ [self setNeedsStatusBarAppearanceUpdate], [self setNeedsUpdateOfHomeIndicatorAutoHidden]; }];
}

- (void)documentPicker:(UIDocumentPickerViewController *)p didPickDocumentsAtURLs:(NSArray<NSURL *> *)urls {
  app_add(urls, false);
}
- (void)picker:(PHPickerViewController *)p didFinishPicking:(NSArray<PHPickerResult *> *)found {
  [p dismissViewControllerAnimated:YES completion:nil];
  NSString *book = self.book;
  taken(found.firstObject.itemProvider, UTTypeImage, ^(NSURL *mine) {
    if (mine) app_tell(^{ ui_cover(book.UTF8String, mine.fileSystemRepresentation); });
  });
}

- (BOOL)dropInteraction:(UIDropInteraction *)i canHandleSession:(id<UIDropSession>)s {
  return [s hasItemsConformingToTypeIdentifiers:@[UTTypeEPUB.identifier, UTTypePDF.identifier]];
}
- (UIDropProposal *)dropInteraction:(UIDropInteraction *)i sessionDidUpdate:(id<UIDropSession>)s {
  return [[UIDropProposal alloc] initWithDropOperation:UIDropOperationCopy];
}
- (void)dropInteraction:(UIDropInteraction *)i performDrop:(id<UIDropSession>)s {
  NSMutableArray<NSURL *> *all = [NSMutableArray new];
  dispatch_group_t here = dispatch_group_create();
  for (UIDragItem *d in s.items)
    for (UTType *t in books()) {
      if (![d.itemProvider hasItemConformingToTypeIdentifier:t.identifier]) continue;
      dispatch_group_enter(here);
      taken(d.itemProvider, t, ^(NSURL *mine) {
        dispatch_async(dispatch_get_main_queue(), ^{
          if (mine) [all addObject:mine];
          dispatch_group_leave(here);
        });
      });
      break;
    }
  dispatch_group_notify(here, dispatch_get_main_queue(), ^{ app_add(all, false); });
}
@end

// ---- what the interface asks for

static void over(UIViewController *c, CGRect r) { // on top of whatever is there; on an iPad beside what it is about
  UIViewController *top = shown;
  while (top.presentedViewController && !top.presentedViewController.beingDismissed) top = top.presentedViewController;
  UIPopoverPresentationController *p = c.popoverPresentationController;
  p.sourceView = app_shown;
  p.sourceRect = CGRectIsEmpty(r) ? CGRectMake(CGRectGetMidX(app_shown.bounds), CGRectGetMidY(app_shown.bounds), 1, 1) : app_place(r);
  [top presentViewController:c animated:!app_testing completion:nil];
}
// The card that Look Up opens everywhere on an iPhone: dictionary, knowledge and the web. Without it, only the dictionary.
static UIViewController *looked_up(NSString *text) {
  dlopen("/System/Library/PrivateFrameworks/DataDetectorsUI.framework/DataDetectorsUI", RTLD_LAZY);
  Class card = NSClassFromString(@"DDParsecCollectionViewController");
  SEL with = NSSelectorFromString(@"initWithString:range:"), then = NSSelectorFromString(@"setDismissCompletionHandler:");
  if (![card instancesRespondToSelector:with]) return [[UIReferenceLibraryViewController alloc] initWithTerm:text];
  UIViewController *c = ((id (*)(id, SEL, id, NSRange))objc_msgSend)([card alloc], with, text, NSMakeRange(0, text.length));
  __weak UIViewController *shown_ = c;
  if ([c respondsToSelector:then]) ((void (*)(id, SEL, id))objc_msgSend)(c, then, ^{ [shown_ dismissViewControllerAnimated:YES completion:nil]; });
  c.modalPresentationStyle = UIModalPresentationPopover;
  return c;
}
void app_do(UiWish wish, NSString *text, CGRect r) {
  static UISelectionFeedbackGenerator *step;
  static UIImpactFeedbackGenerator *grab;
  static UINotificationFeedbackGenerator *notice;
  switch (wish) {
  case UI_PICK_BOOKS: {
    UIDocumentPickerViewController *p = [[UIDocumentPickerViewController alloc] initForOpeningContentTypes:books() asCopy:YES];
    p.allowsMultipleSelection = YES;
    p.delegate = shown;
    return over(p, r);
  }
  case UI_PICK_COVER: {
    PHPickerConfiguration *c = [app_late(@"PhotosUI", @"PHPickerConfiguration") new];
    c.filter = [app_late(@"PhotosUI", @"PHPickerFilter") imagesFilter];
    PHPickerViewController *p = [[app_late(@"PhotosUI", @"PHPickerViewController") alloc] initWithConfiguration:c];
    p.delegate = shown;
    shown.book = text;
    return over(p, r);
  }
  case UI_OPEN_URL: {
    NSURL *u = [NSURL URLWithString:text];
    if (u) [UIApplication.sharedApplication openURL:u options:@{} completionHandler:nil];
    return;
  }
  case UI_SIGN_IN_PAGE: {
    NSURL *u = [NSURL URLWithString:text];
    void (^lost)(BOOL) = ^(BOOL opened) {
      if (!opened) read_sign_in_lost(app_library);
    };
    return u ? [UIApplication.sharedApplication openURL:u options:@{} completionHandler:lost] : lost(NO);
  }
  case UI_COPY: UIPasteboard.generalPasteboard.string = text; return;
  case UI_SHARE:
    return over([[UIActivityViewController alloc] initWithActivityItems:@[[text hasPrefix:@"http"] && ![text containsString:@" "] ? [NSURL URLWithString:text] ?: text : text]
                                                  applicationActivities:nil],
                r);
  case UI_LOOK_UP: return over(looked_up(text), r);
  case UI_TRANSLATE: {
    UIViewController *c = app_translation(text);
    if (c) c.modalPresentationStyle = UIModalPresentationPopover, over(c, r);
    return;
  }
  case UI_FELT:
    step = step ?: [UISelectionFeedbackGenerator new], grab = grab ?: [[UIImpactFeedbackGenerator alloc] initWithStyle:UIImpactFeedbackStyleMedium],
    notice = notice ?: [UINotificationFeedbackGenerator new];
    return [text isEqual:@"grab"] ? [grab impactOccurred]
        : [text isEqual:@"done"]  ? [notice notificationOccurred:UINotificationFeedbackTypeSuccess]
        : [text isEqual:@"no"]    ? [notice notificationOccurred:UINotificationFeedbackTypeWarning]
                                  : [step selectionChanged];
  case UI_BARS: return [shown barsShown:text.length > 0];
  case UI_PLAY: return app_play(text, r);
  case UI_PAUSE: return app_pause(text.length > 0);
  case UI_SEEK: return app_seek(text.doubleValue);
  }
}

// ---- the app

void app_rests(void) {
  UIEdgeInsets m = app_shown.safeAreaInsets;
  app_keep_size(app_shown.window.screen.nativeScale, m.left, m.top, m.right, m.bottom);
}

@interface App : UIResponder <UIApplicationDelegate, UIWindowSceneDelegate>
@property(nonatomic) UIWindow *window;
@end
@implementation App
- (UISceneConfiguration *)application:(UIApplication *)a configurationForConnectingSceneSession:(UISceneSession *)s options:(UISceneConnectionOptions *)o {
  UISceneConfiguration *c = [[UISceneConfiguration alloc] initWithName:nil sessionRole:s.role];
  c.delegateClass = App.class;
  return c;
}
// The system keeps a window's session from one version of the app to the next, and with it who was in charge of it: SwiftUI, before this one. Nobody is asked again, and nothing
// would ever be shown.
- (BOOL)application:(UIApplication *)a didFinishLaunchingWithOptions:(NSDictionary *)o {
  [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(takeOver:) name:UISceneWillConnectNotification object:nil];
  return YES;
}
- (void)takeOver:(NSNotification *)n {
  UIScene *scene = n.object;
  if (![scene isKindOfClass:UIWindowScene.class] || [scene.delegate isKindOfClass:App.class]) return;
  App *own = [App new];
  UISceneConnectionOptions *none = nil;
  scene.delegate = own;
  [own scene:scene willConnectToSession:scene.session options:none];
}
- (void)applicationDidReceiveMemoryWarning:(UIApplication *)a {
  app_tell(^{ ui_warned(); });
}

- (void)scene:(UIScene *)scene willConnectToSession:(UISceneSession *)s options:(UISceneConnectionOptions *)o {
  az_tell("scene");
  if (app_testing) [UIView setAnimationsEnabled:NO];
  self.window = [[UIWindow alloc] initWithWindowScene:(UIWindowScene *)scene];
  self.window.rootViewController = shown = shown ?: [Screen new];
  [self.window makeKeyAndVisible];
  az_tell("window");
  [(UIWindowScene *)scene registerForTraitChanges:@[UITraitUserInterfaceStyle.class]
                                      withHandler:^(UIScene *changed, UITraitCollection *) {
                                        bool is = dark(changed);
                                        app_tell(^{ ui_dark(is); });
                                      }];
  for (UIOpenURLContext *c in o.URLContexts) app_opened(c.URL);
  for (NSUserActivity *a in o.userActivities) [self scene:scene continueUserActivity:a];
#if DEBUG
  checks_begin();
#endif
}
- (void)scene:(UIScene *)s openURLContexts:(NSSet<UIOpenURLContext *> *)all {
  for (UIOpenURLContext *c in all) app_opened(c.URL);
}
- (void)scene:(UIScene *)s continueUserActivity:(NSUserActivity *)a {
  if (a.webpageURL) app_opened(a.webpageURL);
}

- (void)sceneWillEnterForeground:(UIScene *)s {
  if (app_library) read_library_woke(app_library);
}
// All that was changed is written and sent before the system stops the app: it gives half a minute.
- (void)sceneDidEnterBackground:(UIScene *)s {
  UIApplication *a = UIApplication.sharedApplication;
  __block UIBackgroundTaskIdentifier task = [a beginBackgroundTaskWithExpirationHandler:^{ [a endBackgroundTask:task], task = UIBackgroundTaskInvalid; }];
  app_rests();
  app_tell(^{ ui_leaves(); });
  dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
    read_library_flush(app_library, 16384);
    dispatch_async(dispatch_get_main_queue(), ^{
      if (a.applicationState == UIApplicationStateBackground) clear_out();
      if (task != UIBackgroundTaskInvalid) [a endBackgroundTask:task], task = UIBackgroundTaskInvalid;
    });
  });
}

// ---- an iPad's keys, and its menu bar

- (void)command:(UICommand *)c {
  app_command([c.propertyList UTF8String]);
}
- (BOOL)canPerformAction:(SEL)action withSender:(id)sender {
  return action == @selector(command:) ? [self can:sender] : [super canPerformAction:action withSender:sender];
}
- (BOOL)can:(id)sender {
  if (![sender isKindOfClass:UICommand.class]) return YES;
  az_lock();
  bool can = ui_can([((UICommand *)sender).propertyList UTF8String]);
  az_unlock();
  return can;
}
- (void)validateCommand:(UICommand *)c {
  if (c.action == @selector(command:)) c.attributes = [self can:c] ? 0 : UIMenuElementAttributesDisabled;
}
- (void)buildMenuWithBuilder:(id<UIMenuBuilder>)b {
  if (b.system != UIMenuSystem.mainSystem) return;
  UIKeyCommand * (^one)(NSString *, NSString *, NSString *) = ^(NSString *title, NSString *key, NSString *name) {
    UIKeyCommand *k = [UIKeyCommand commandWithTitle:title image:nil action:@selector(command:) input:key modifierFlags:UIKeyModifierCommand propertyList:name];
    k.wantsPriorityOverSystemBehavior = YES;
    return k;
  };
  UIMenu * (^group)(NSArray *) = ^(NSArray *all) { return [UIMenu menuWithTitle:@"" image:nil identifier:nil options:UIMenuOptionsDisplayInline children:all]; };
  for (UIMenuIdentifier i in @[UIMenuFind, UIMenuFormat, UIMenuDocument, UIMenuToolbar, UIMenuPreferences]) [b removeMenuForIdentifier:i];
  [b insertSiblingMenu:group(@[one(@"Settings…", @",", @"settings")]) afterMenuForIdentifier:UIMenuAbout];
  [b insertChildMenu:group(@[one(@"Add Books…", @"o", @"add")]) atStartOfMenuForIdentifier:UIMenuFile];
  [b insertChildMenu:group(@[one(@"Find…", @"f", @"find")]) atEndOfMenuForIdentifier:UIMenuEdit];
  [b insertChildMenu:group(@[one(@"Bigger", @"+", @"bigger"), one(@"Smaller", @"-", @"smaller"), one(@"Actual Size", @"0", @"actual")]) atStartOfMenuForIdentifier:UIMenuView];
  [b insertChildMenu:group(@[one(@"Contents", @"t", @"contents"), one(@"Bookmark This Page", @"d", @"bookmark"), one(@"Back to Library", @"l", @"library")])
      atStartOfMenuForIdentifier:UIMenuView];
}
@end

int main(int argc, char **argv) {
  @autoreleasepool {
    app_begin(true);
    return UIApplicationMain(argc, argv, nil, NSStringFromClass(App.class));
  }
}
