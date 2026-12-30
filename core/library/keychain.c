// One service's items in the Keychain, by name: to be read once the device was unlocked, and only on it. A service's name, an item's, and when it can be
// read are what every signed-in device already holds: changing any signs people out.
#include "library_inside.h"
#include <Security/Security.h>
#include <TargetConditionals.h>

static bool failed(KeychainError *error, OSStatus status) {
  if (!error) return false;
  error->status = status;
  CFStringRef text = SecCopyErrorMessageString(status, NULL);
  if (!text || !CFStringGetCString(text, error->message, sizeof error->message, kCFStringEncodingUTF8))
    snprintf(error->message, sizeof error->message, "Keychain error %d", (int)status);
  if (text) CFRelease(text);
  return false;
}

static CFMutableDictionaryRef query(const char *service, const char *name) {
  CFMutableDictionaryRef q = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
  CFStringRef of = CFStringCreateWithCString(NULL, service, kCFStringEncodingUTF8), called = CFStringCreateWithCString(NULL, name, kCFStringEncodingUTF8);
  CFDictionarySetValue(q, kSecClass, kSecClassGenericPassword);
  CFDictionarySetValue(q, kSecAttrService, of);
  CFDictionarySetValue(q, kSecAttrAccount, called);
  CFRelease(of);
  CFRelease(called);
  return q;
}

// Whether a Mac may put up a window that asks for a password. Deprecated with the whole login keychain, which has nothing newer.
static bool dialogs(bool allowed) {
#if TARGET_OS_OSX
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
  Boolean before = true;
  SecKeychainGetUserInteractionAllowed(&before);
  SecKeychainSetUserInteractionAllowed(allowed);
  return before;
#pragma clang diagnostic pop
#else
  return allowed;
#endif
}

static OSStatus read_item(const char *service, const char *name, AzaBuf *out) {
  CFMutableDictionaryRef q = query(service, name);
  CFDictionarySetValue(q, kSecReturnData, kCFBooleanTrue);
  CFTypeRef found = NULL;
  OSStatus status = SecItemCopyMatching(q, &found);
  if (status == errSecSuccess && found && CFGetTypeID(found) == CFDataGetTypeID()) aza_add(out, aza_bytes(CFDataGetBytePtr(found), (size_t)CFDataGetLength(found)));
  if (found) CFRelease(found);
  CFRelease(q);
  return status;
}

// `shared`: a name other apps use too. Asking for another app's item puts up a window on a Mac: there it's as if there were none.
bool keychain_read(const char *service, const char *name, bool shared, AzaBuf *out, KeychainError *error) {
  size_t before = out->length;
  bool asked = shared && dialogs(false);
  OSStatus status = read_item(service, name, out);
  if (shared) dialogs(asked);
  if (status == errSecSuccess) return out->length > before;     // empty: deleted, as well as a Mac could
  if (status == errSecItemNotFound || (shared && status == errSecAuthFailed)) return false;
  // There may be one that can't be read, such as before the first unlock: that isn't being signed out.
  return failed(error, status);
}

// In its place, so that one that fails leaves the old item.
bool keychain_write(const char *service, const char *name, AzaStr data, KeychainError *error) {
  CFMutableDictionaryRef q = query(service, name), new = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
  CFDataRef bytes = CFDataCreate(NULL, (const uint8_t *)data.at, (CFIndex)data.length);
  CFDictionarySetValue(new, kSecValueData, bytes);
  CFDictionarySetValue(new, kSecAttrAccessible, kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly);
  OSStatus status = SecItemUpdate(q, new);
  if (status == errSecItemNotFound) {
    CFDictionarySetValue(q, kSecValueData, bytes);
    CFDictionarySetValue(q, kSecAttrAccessible, kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly);
    status = SecItemAdd(q, NULL);
  }
  CFRelease(bytes);
  CFRelease(new);
  CFRelease(q);
#if TARGET_OS_OSX
  // A Mac lets an app overwrite an item it can't read, and says it went well.
  AzaBuf back = {0};
  bool asked = dialogs(false);
  if (status == errSecSuccess && (read_item(service, name, &back) != errSecSuccess || !aza_same(aza_all(&back), data))) status = errSecAuthFailed;
  dialogs(asked);
  if (back.at) aza_wipe(back.at, back.length);
  aza_free(&back);
#endif
  return status == errSecSuccess || failed(error, status);
}

bool keychain_delete(const char *service, const char *name, KeychainError *error) {
  CFMutableDictionaryRef q = query(service, name);
  OSStatus status = SecItemDelete(q);
#if TARGET_OS_OSX
  // On a Mac only the very build that made an item may delete it. A later one may still empty it.
  if (status == errSecInvalidOwnerEdit) {
    CFMutableDictionaryRef none = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFDataRef empty = CFDataCreate(NULL, NULL, 0);
    CFDictionarySetValue(none, kSecValueData, empty);
    status = SecItemUpdate(q, none);
    CFRelease(empty);
    CFRelease(none);
  }
#endif
  CFRelease(q);
  return status == errSecSuccess || status == errSecItemNotFound || failed(error, status);
}
