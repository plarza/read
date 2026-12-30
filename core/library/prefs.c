// Settings, in the preferences where the app has always kept them.
#include "library_inside.h"
#include <CoreFoundation/CoreFoundation.h>

static char apart[128];                                         // "" : the app's own

void read_prefs_apart(const char *name) { strlcpy(apart, name ? name : "", sizeof apart); }

static CFStringRef text_of(const char *s) {
  CFStringRef text = CFStringCreateWithCString(NULL, s, kCFStringEncodingUTF8);
  return text ? text : CFSTR("");
}

static CFStringRef domain(void) { return apart[0] ? text_of(apart) : (CFStringRef)CFRetain(kCFPreferencesCurrentApplication); }

static CFPropertyListRef copy(const char *key) {
  CFStringRef app = domain(), name = text_of(key);
  CFPropertyListRef value = CFPreferencesCopyAppValue(name, app);
  CFRelease(name);
  CFRelease(app);
  return value;
}

static void keep(void *app) {
  CFPreferencesAppSynchronize(app);
  CFRelease(app);
}

static void set(const char *key, CFPropertyListRef value) {     // takes it over; NULL: none
  CFStringRef app = domain(), name = text_of(key);
  CFPreferencesSetAppValue(name, value, app);
  CFRelease(name);
  if (value) CFRelease(value);
  dispatch_async_f(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), (void *)app, keep);   // it's set already, and written behind whoever set it
}

static void add_number(AzaBuf *out, CFNumberRef number) {
  int64_t whole = 0;
  double n = 0;
  if (!CFNumberIsFloatType(number) && CFNumberGetValue(number, kCFNumberSInt64Type, &whole)) return aza_add_format(out, "%lld", whole);
  CFNumberGetValue(number, kCFNumberDoubleType, &n);
  char text[32];
  for (int digits = 1; digits <= 17; digits++) {                // the fewest that say the same
    snprintf(text, sizeof text, "%.*g", digits, n);
    if (strtod(text, NULL) == n) break;
  }
  aza_add_text(out, text);
}

static void add_text(AzaBuf *out, CFStringRef text) {
  CFIndex length = CFStringGetLength(text), used = 0;
  aza_room(out, (size_t)length * 3);
  CFStringGetBytes(text, CFRangeMake(0, length), kCFStringEncodingUTF8, '?', false, (uint8_t *)out->at + out->length, length * 3, &used);
  out->length += (size_t)used;
  out->at[out->length] = 0;
}

static bool add_value(AzaBuf *out, CFPropertyListRef value) {
  CFTypeID type = CFGetTypeID(value);
  if (type == CFStringGetTypeID()) add_text(out, value);
  else if (type == CFBooleanGetTypeID()) aza_add_text(out, CFBooleanGetValue(value) ? "1" : "0");
  else if (type == CFNumberGetTypeID()) add_number(out, value);
  else if (type == CFDataGetTypeID()) aza_add(out, aza_bytes(CFDataGetBytePtr(value), (size_t)CFDataGetLength(value)));
  else if (type == CFArrayGetTypeID()) {                        // of numbers: "[4.5,8]"
    for (CFIndex i = 0; i < CFArrayGetCount(value); i++) {
      aza_add_text(out, i ? "," : "[");
      if (!add_value(out, CFArrayGetValueAtIndex(value, i))) return false;
    }
    aza_add_text(out, CFArrayGetCount(value) ? "]" : "[]");
  } else return false;
  return true;
}

bool read_pref(const char *key, AzaBuf *out) {
  CFPropertyListRef value = copy(key);
  bool good = value && add_value(out, value);
  if (value) CFRelease(value);
  return good;
}

void read_pref_set(const char *key, const char *text) { set(key, text ? text_of(text) : NULL); }
void read_pref_set_numbers(const char *key, const double *all, int32_t count) {
  CFMutableArrayRef list = CFArrayCreateMutable(NULL, count, &kCFTypeArrayCallBacks);
  for (int32_t i = 0; i < count; i++) {
    CFNumberRef number = CFNumberCreate(NULL, kCFNumberDoubleType, &all[i]);
    CFArrayAppendValue(list, number);
    CFRelease(number);
  }
  set(key, list);
}
void pref_set_bytes(const char *key, AzaStr bytes) { set(key, bytes.at ? CFDataCreate(NULL, (const uint8_t *)bytes.at, (CFIndex)bytes.length) : NULL); }

bool read_pref_on(const char *key, bool otherwise) {
  AzaBuf text = {0};
  bool on = otherwise;
  if (read_pref(key, &text)) on = text.length && strchr("1tTyY", text.at[0]);   // as UserDefaults reads one that is text
  aza_free(&text);
  return on;
}

void read_pref_turn(const char *key, bool on) { set(key, CFRetain(on ? kCFBooleanTrue : kCFBooleanFalse)); }
