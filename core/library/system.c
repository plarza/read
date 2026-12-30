// What only the system knows, through the C side of its own runtime.
#include "library_inside.h"
#include "base/unicode.h"
#include <CoreFoundation/CoreFoundation.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <TargetConditionals.h>
#include <unicode/uchar.h>

static id ask(id of, const char *what) { return of ? ((id(*)(id, SEL))objc_msgSend)(of, sel_registerName(what)) : NULL; }
static id shared(const char *class, const char *what) { return ask((id)objc_getClass(class), what); }

bool system_saves_power(void) {
  id info = shared("NSProcessInfo", "processInfo");
  return ((bool (*)(id, SEL))objc_msgSend)(info, sel_registerName("isLowPowerModeEnabled"));
}

typedef struct Listener {
  struct Listener *next;
  void (*changed)(void *context);
  void *context;
} Listener;
static pthread_mutex_t listening = PTHREAD_MUTEX_INITIALIZER;   // held while they're told: once one is taken off it isn't told any more
static Listener *listeners;

static void power_changed(CFNotificationCenterRef center, void *observer, CFNotificationName name, const void *object, CFDictionaryRef more) {
  (void)center, (void)observer, (void)name, (void)object, (void)more;
  pthread_mutex_lock(&listening);
  for (Listener *each = listeners; each; each = each->next) each->changed(each->context);
  pthread_mutex_unlock(&listening);
}

void system_on_power(void (*changed)(void *context), void *context) {
  static bool observing;
  pthread_mutex_lock(&listening);
  if (changed) {
    Listener *new = AZA_NEW(Listener);
    *new = (Listener){listeners, changed, context};
    listeners = new;
    CFStringRef what = CFSTR("NSProcessInfoPowerStateDidChangeNotification");
    if (!observing) CFNotificationCenterAddObserver(CFNotificationCenterGetLocalCenter(), &observing, power_changed, what, NULL, CFNotificationSuspensionBehaviorDeliverImmediately);
    observing = true;
  } else {
    for (Listener **at = &listeners; *at;) {
      Listener *each = *at;
      if (each->context != context) {
        at = &each->next;
        continue;
      }
      *at = each->next;
      free(each);
    }
  }
  pthread_mutex_unlock(&listening);
  if (changed) system_saves_power();                            // it's only told of once somebody asked
}

void system_name(AzaBuf *out) {
#if TARGET_OS_OSX
  id name = ask(shared("NSHost", "currentHost"), "localizedName");
  const char *otherwise = "Mac";
#else
  id name = ask(shared("UIDevice", "currentDevice"), "model");
  const char *otherwise = "iPhone";
#endif
  const char *said = name ? (const char *)ask(name, "UTF8String") : NULL;
  AzaStr rest = aza_str(said ? said : otherwise);
  size_t before = out->length, count = 0;
  while (rest.length && count < 64) {
    uint32_t c = aza_take_char(&rest);
    int8_t kind = u_charType((UChar32)c);
    if (kind == U_CONTROL_CHAR || kind == U_FORMAT_CHAR || u_hasBinaryProperty((UChar32)c, UCHAR_DEFAULT_IGNORABLE_CODE_POINT)) continue;
    if (out->length == before && aza_is_space(c)) continue;
    aza_add_char(out, c);
    count++;
  }
  while (out->length > before && out->at[out->length - 1] == ' ') out->at[--out->length] = 0;
}

void system_home(AzaBuf *out) {
  extern id NSHomeDirectory(void);                              // the app's own, where it has one to itself
  aza_add_text(out, (const char *)ask(NSHomeDirectory(), "UTF8String"));
}

void system_stays(void (*work)(void *context), void *context) {
#if TARGET_OS_IPHONE
  id info = shared("NSProcessInfo", "processInfo");
  dispatch_semaphore_t over = dispatch_semaphore_create(0);
  __block _Atomic bool begun = false;
  ((void (*)(id, SEL, CFStringRef, void (^)(bool expired)))objc_msgSend)(info, sel_registerName("performExpiringActivityWithReason:usingBlock:"), CFSTR("sync"), ^(bool expired) {
    // Called again, from elsewhere, when the time is over: the work has a limit of its own.
    if (atomic_exchange(&begun, true)) return;
    if (!expired) work(context);
    dispatch_semaphore_signal(over);
  });
  dispatch_semaphore_wait(over, DISPATCH_TIME_FOREVER);
  dispatch_release(over);
#else
  work(context);
#endif
}
