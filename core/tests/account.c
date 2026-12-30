// Signing in and out, against a real node with invented people on it, and a relay of the test's own: AZA_ORACLE and AZA_NODE name the programs (libaza's tests/interop.sh builds
// them); without them only what needs nobody is tried. The Keychain's items, the settings and the pictures are the test's own, by its process number.
#include "library_books.h"

#include <arpa/inet.h>
#include <Security/Security.h>
#include <sys/socket.h>

#include "account/testing.h"
#include "base/json.h"

#define APP "read.example"

// ---- the app's server, that a Mac asks the phone through

typedef struct {
  int listener, port;
  pthread_t thread;
  pthread_mutex_t lock;
  AzaBuf approve, urls;                                         // the request as it was given; the answers, as JSON between brackets
  char fingerprint[128];
  _Atomic int posts, asks, answers;
  _Atomic bool gives_up, broken;
} Relay;
static Relay relay;


static void say(int to, int status, AzaStr body) {
  AzaBuf out = {0};
  aza_add_format(&out, "HTTP/1.1 %d X\r\nContent-Type: application/json\r\nContent-Length: %zu\r\nConnection: close\r\n\r\n", status, body.length);
  aza_add(&out, body);
  (void)!write(to, out.at, out.length);
  aza_free(&out);
}

static void answer_post(int to, AzaStr body) {
  AzaArena arena = {0};
  AzaStr approve = aza_json_str(aza_json_get(aza_json_read(&arena, body, NULL), "approve"));
  AzaBuf qr = {0};
  pthread_mutex_lock(&relay.lock);
  relay.posts++;
  aza_clear(&relay.approve);
  aza_add(&relay.approve, approve);
  aza_add_format(&qr, "{\"qr\":\"code %d\"}", relay.posts);
  bool broken = relay.broken;
  pthread_mutex_unlock(&relay.lock);
  say(to, broken ? 503 : 200, aza_all(&qr));
  aza_free(&qr);
  aza_arena_free(&arena);
}

// Held for a moment while there's nothing past `after`.
static void answer_ask(int to, AzaStr path) {
  ptrdiff_t from = aza_find(path, AZA_STR("/certificate/")), after = aza_find(path, AZA_STR("&after="));
  AzaStr rest = aza_from(path, (size_t)from + 13), fingerprint = aza_split(&rest, AZA_STR("?"));
  int seen = after < 0 ? 0 : atoi(path.at + after + 7);
  AzaBuf out = {0};
  int status = 200;
  for (int i = 0; i < 64; i++) {
    pthread_mutex_lock(&relay.lock);
    snprintf(relay.fingerprint, sizeof relay.fingerprint, "%.*s", AZA_ARG(fingerprint));
    relay.asks += !i;
    status = relay.gives_up ? 410 : 200;
    relay.gives_up = false;
    bool some = relay.answers > seen;
    if (some && !seen) aza_add_format(&out, "{\"urls\":[%s]}", relay.urls.at);
    if (some && seen) {                                         // those after: each is one here
      AzaStr all = aza_all(&relay.urls);
      for (int k = 0; k < seen; k++) aza_split(&all, AZA_STR(","));
      aza_add_format(&out, "{\"urls\":[%.*s]}", AZA_ARG(all));
    }
    pthread_mutex_unlock(&relay.lock);
    if (some || status != 200) break;
    aza_sleep(NULL, 8);
  }
  if (!out.length) aza_add_text(&out, "{\"urls\":[]}");
  say(to, status, aza_all(&out));
  aza_free(&out);
}

static void *take_call(void *context) {
  int to = (int)(intptr_t)context;
  AzaBuf in = {0};
  char part[4096];
  ssize_t got;
  while ((got = read(to, part, sizeof part)) > 0) {
    aza_add(&in, aza_bytes(part, (size_t)got));
    ptrdiff_t head = aza_find(aza_all(&in), AZA_STR("\r\n\r\n"));
    if (head < 0) continue;
    const char *length = strcasestr(in.at, "content-length:");
    size_t body = length && length < in.at + head ? (size_t)atoll(length + 15) : 0;
    if (in.length < (size_t)head + 4 + body) continue;
    AzaStr rest = aza_all(&in);
    AzaStr method = aza_split(&rest, AZA_STR(" ")), path = aza_split(&rest, AZA_STR(" "));
    char *copied = aza_text(path);
    if (aza_same(method, AZA_STR("POST")) && aza_same(path, AZA_STR("/aza/request"))) answer_post(to, aza_from(aza_all(&in), (size_t)head + 4));
    else if (aza_starts(path, AZA_STR("/aza/certificate/"))) answer_ask(to, aza_str(copied));
    else say(to, 404, AZA_STR(""));
    free(copied);
    break;
  }
  aza_free(&in);
  close(to);
  return NULL;
}

static void *serve(void *context) {
  (void)context;
  for (int one; (one = accept(relay.listener, NULL, NULL)) >= 0;) {
    pthread_t thread;
    if (pthread_create(&thread, NULL, take_call, (void *)(intptr_t)one) == 0) pthread_detach(thread);
  }
  return NULL;
}

static void open_relay(void) {
  pthread_mutex_init(&relay.lock, NULL);
  relay.listener = socket(AF_INET, SOCK_STREAM, 0);
  struct sockaddr_in at = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
  socklen_t length = sizeof at;
  CHECK(bind(relay.listener, (struct sockaddr *)&at, sizeof at) == 0 && listen(relay.listener, 16) == 0);
  getsockname(relay.listener, (struct sockaddr *)&at, &length);
  relay.port = ntohs(at.sin_port);
  pthread_create(&relay.thread, NULL, serve, NULL);
}
static void close_relay(void) {
  shutdown(relay.listener, SHUT_RDWR);
  close(relay.listener);
  pthread_join(relay.thread, NULL);
}
static void give(const char *url) {
  pthread_mutex_lock(&relay.lock);
  aza_add_format(&relay.urls, "%s\"%s\"", relay.answers++ ? "," : "", url);
  pthread_mutex_unlock(&relay.lock);
}
static void forget_answers(void) {
  pthread_mutex_lock(&relay.lock);
  aza_clear(&relay.urls);
  relay.answers = 0;
  pthread_mutex_unlock(&relay.lock);
}

// ---- people

static AzaWorld world;
static AzaBuf said;
#define ASK(...) CHECK(aza_world_ask(&world, &said, __VA_ARGS__))

static char service[64], shared[64], address[64], settings[64];
static ReadLibrary *open_library(const char *name, bool phone) {
  static char folder[512], caches[512], pictures[512];
  snprintf(folder, sizeof folder, "%s", test_path("%s", name));
  snprintf(caches, sizeof caches, "%s", test_path("%s-caches", name));
  snprintf(pictures, sizeof pictures, "%s", test_path("pictures of people"));
  AccountNames names = {.app = APP, .service = service, .shared = shared, .relay = address, .pictures = pictures};
  return library_open(&(ReadLibraryOptions){.folder = folder, .caches = caches, .testing = true, .phone = phone}, &names);
}

static ReadAccountState state_of(ReadLibrary *l) {
  const ReadShelves *s = read_library(l);
  ReadAccountState state = s->account;
  aza_snap_drop(s);
  return state;
}
static bool shows(ReadLibrary *l, const char *name, const char *problem, const char *approve) {
  const ReadShelves *s = read_library(l);
  bool is = (!name || (s->name && !strcmp(s->name, name))) && (!problem || !strcmp(s->problem, problem)) && (!approve || (s->approve && aza_starts(aza_str(s->approve), aza_str(approve))));
  aza_snap_drop(s);
  return is;
}
static bool has_item(const char *of, const char *name) {
  AzaBuf data = {0};
  bool has = keychain_read(of, name, false, &data, NULL);
  aza_free(&data);
  return has;
}
static bool has_shelf(ReadLibrary *l, const char *name) {
  const ReadShelves *s = read_library(l);
  bool has = false;
  for (int32_t i = 0; i < s->shelf_count; i++) has |= !strcmp(s->shelves[i].name, name);
  aza_snap_drop(s);
  return has;
}

static void approve_by(int person) {                            // the phone answers what the relay was given
  AzaBuf approve = {0};
  pthread_mutex_lock(&relay.lock);
  aza_add(&approve, aza_all(&relay.approve));
  pthread_mutex_unlock(&relay.lock);
  ASK("approve %d %s", person, approve.at);
  give(said.at);
  aza_free(&approve);
}

// ---- what needs nobody

static void items_are_kept_and_go(void) {
  AzaBuf data = {0};
  KeychainError error = {0};
  CHECK(!keychain_read(service, "client", false, &data, &error) && !error.status);
  CHECK(keychain_write(service, "client", AZA_STR("one"), &error) && keychain_write(service, "client", AZA_STR("two\0three"), &error));
  CHECK(keychain_read(service, "client", false, &data, &error) && data.length == 9 && !memcmp(data.at, "two\0three", 9));
  CHECK(keychain_delete(service, "client", &error) && keychain_delete(service, "client", &error) && !error.status && !has_item(service, "client"));
  aza_free(&data);
}

static void settings_are_as_userdefaults_has_them(void) {
  AzaBuf out = {0};
  CFStringRef app = CFStringCreateWithCString(NULL, settings, kCFStringEncodingUTF8);
  double turns[] = {4.5, 8, 0.1};
  CFTypeRef numbers[3];
  for (int i = 0; i < 3; i++) numbers[i] = CFNumberCreate(NULL, kCFNumberDoubleType, &turns[i]);
  CFArrayRef pace = CFArrayCreate(NULL, numbers, 3, &kCFTypeArrayCallBacks);
  CFPreferencesSetAppValue(CFSTR("pace"), pace, app);
  CHECK(read_pref("pace", &out));
  CHECK_STR(aza_all(&out), "[4.5,8,0.1]");
  aza_clear(&out);
  read_pref_set("sort", "recent — ünï");
  CHECK(read_pref("sort", &out));
  CHECK_STR(aza_all(&out), "recent — ünï");
  read_pref_turn("switch", true);
  CFTypeRef kept = CFPreferencesCopyAppValue(CFSTR("switch"), app);
  CHECK(kept == kCFBooleanTrue && read_pref_on("switch", false) && !read_pref_on("other", false) && read_pref_on("other", true));
  if (kept) CFRelease(kept);
  read_pref_set("sort", NULL), read_pref_set("pace", NULL), read_pref_set("switch", NULL);
  aza_clear(&out);
  CHECK(!read_pref("sort", &out));
  for (int i = 0; i < 3; i++) CFRelease(numbers[i]);
  CFRelease(pace);
  CFRelease(app);
  aza_free(&out);
}

// A profile as Swift's JSONEncoder left it, from an app whose folder was another then; and without its item in the Keychain that's nobody.
static void a_saved_profile_shows_at_once(void) {
  static const char kept[] = "{\"identity\":\"9557a8a8\",\"picture\":\"file:\\/\\/\\/var\\/old%20one\\/Library\\/Application%20Support\\/aza\\/aza-picture-ab12\",\"name\":\"Mira Osei\",\"handle\":\"mira.example\"}";
  pref_set_bytes("account", aza_bytes(kept, sizeof kept - 1));
  aza_make_folders(test_path("pictures of people"), NULL);
  aza_write_file(test_path("pictures of people/aza-picture-ab12"), AZA_STR("png"), NULL);
  ReadLibrary *l = open_library("nobody", false);
  UNTIL(state_of(l) == READ_NO_ACCOUNT);                        // it was somebody for as long as it took to look
  read_library_close(l);
  setenv("SAMPLE_ACCOUNT", "Mira Osei|mira.example|9557a8", 1);
  l = test_library("sample", NULL, NULL, NULL);
  const ReadShelves *s = read_library(l);
  CHECK(s->account == READ_SIGNED_IN && !strcmp(s->name, "Mira Osei") && !strcmp(s->handle, "mira.example") && !strcmp(s->identity, "9557a8") && !s->picture);
  aza_snap_drop(s);
  read_sign_in(l), read_sign_out(l), read_sign_in_end(l);       // never with an account
  CHECK(!read_came_back(l, "https://" APP "/aza#aza=x"));
  read_library_close(l);
  unsetenv("SAMPLE_ACCOUNT");
  pref_set_bytes("account", AZA_NONE);
}

static void what_goes_wrong_is_said(void) {
  ReadLibrary *l = open_library("wrong", false);
  relay.broken = true;
  read_sign_in(l);
  UNTIL(shows(l, NULL, "The server answered 503.", NULL));
  CHECK(state_of(l) == READ_NO_ACCOUNT);
  relay.broken = false;
  read_sign_in(l);
  UNTIL(shows(l, NULL, "", "code "));
  // The server started again: another code for the same request.
  int posts = relay.posts;
  relay.gives_up = true;
  UNTIL(relay.posts == posts + 1 && state_of(l) == READ_ASKING);
  char code[32];
  snprintf(code, sizeof code, "code %d", posts + 1);
  UNTIL(shows(l, NULL, "", code));
  // An answer nobody asked for here changes nothing: it goes on being asked.
  CHECK(read_came_back(l, "https://" APP "/aza#aza=stale"));
  aza_sleep(NULL, 64);
  relay.gives_up = true;
  snprintf(code, sizeof code, "code %d", posts + 2);
  UNTIL(shows(l, NULL, "", code));
  read_sign_in_end(l);
  CHECK(state_of(l) == READ_NO_ACCOUNT && shows(l, NULL, "", NULL));
  read_library_close(l);
  l = open_library("wrong", true);
  read_sign_in(l);
  UNTIL(shows(l, NULL, "", "aza:approve#req="));
  UNTIL(has_item(service, "pending"));
  read_sign_in_lost(l);
  CHECK(state_of(l) == READ_NO_ACCOUNT && shows(l, NULL, "Signing in needs the aza app on this device.", NULL));
  static const char *const others[] = {"https://" APP "/", "http://" APP "/aza#aza=1", "https://other.example/aza#aza=1", "https://" APP "/aza#x", "https://" APP "/azalea#aza=1", "read://x", ""};
  for (size_t i = 0; i < sizeof others / sizeof *others; i++) CHECK(!read_came_back(l, others[i]));
  CHECK(!read_came_back(l, NULL));
  read_sign_in_end(l);
  UNTIL(!has_item(service, "pending"));
  read_library_close(l);
}

// ---- with people

static void a_mac_signs_in_by_its_code(void) {
  AzaArena arena = {0};
  ASK("node");
  AzaStr node = aza_put_str(&arena, aza_all(&said));
  ASK("person %s", node.at);
  AzaStr mira = aza_put_str(&arena, aza_all(&said));
  ASK("person %s", node.at);
  AzaBuf png = {0}, hex = {0};
  test_png(&png, 4, 4, 9);
  aza_add_hex(&hex, aza_all(&png));
  ASK("name 0 4d697261204f736569");                             // Mira Osei
  ASK("picture 0 %s", hex.at);
  ASK("name 1 53747261");                                       // Stra
  aza_free(&png), aza_free(&hex);
  ReadLibrary *l = open_library("mac", false);
  char id[37];
  read_add_shelf(l, "Before the account", NULL, id);
  read_sign_in(l);
  UNTIL(state_of(l) == READ_ASKING);
  give("https://" APP "/aza#aza=nothing");                      // no answer at all, and then somebody else's
  approve_by(1);
  UNTIL(state_of(l) == READ_CONFIRMING);
  CHECK(shows(l, "Stra", "", NULL) && !has_item(service, "client"));
  read_sign_in_answer(l, false);
  UNTIL(state_of(l) == READ_ASKING);
  approve_by(0);
  UNTIL(state_of(l) == READ_CONFIRMING && shows(l, "Mira Osei", "", NULL));
  read_sign_in_answer(l, true);
  UNTIL(state_of(l) == READ_SIGNED_IN);
  const ReadShelves *s = read_library(l);
  CHECK(s->picture && aza_file_size(s->picture) > 0 && s->identity && aza_same(aza_str(s->identity), mira) && !s->approve);
  aza_snap_drop(s);
#define SYNCED(l) ({ const ReadShelves *s_ = read_library(l); bool is_ = s_->sync == READ_SYNCED && s_->synced > 0; aza_snap_drop(s_); is_; })
  UNTIL(SYNCED(l));
  CHECK(has_item(service, "client") && read_pref_on("signInAnswered", false));
  read_library_close(l);
  // The next launch shows who it is in its first picture, and goes on.
  l = open_library("mac", false);
  CHECK(state_of(l) == READ_SIGNED_IN && shows(l, "Mira Osei", NULL, NULL));
  UNTIL(SYNCED(l));
  // What's done last is sent before it signs out.
  read_add_shelf(l, "Last thing", NULL, id);
  read_sign_out(l);
  read_sign_in_end(l);                                          // the page it was asked for on is closed
  UNTIL(state_of(l) == READ_NO_ACCOUNT);
  UNTIL(!has_item(service, "client"));
  AzaBuf kept = {0};
  CHECK(!read_pref("account", &kept) && has_shelf(l, "Last thing"));   // the books stay
  s = read_library(l);
  CHECK(!s->name && !s->picture && s->sync == READ_OFFLINE);
  aza_snap_drop(s);
  read_library_close(l);
  forget_answers();
  aza_arena_free(&arena);
}

static void a_phone_signs_in_though_it_was_ended_meanwhile(void) {
  ReadLibrary *l = open_library("phone", true);
  read_sign_in(l);
  UNTIL(shows(l, NULL, "", "aza:approve#req="));
  const ReadShelves *s = read_library(l);
  ASK("approve 0 %s", s->approve);
  aza_snap_drop(s);
  read_library_close(l);
  l = open_library("phone", true);
  CHECK(state_of(l) == READ_NO_ACCOUNT);
  CHECK(read_came_back(l, said.at) && read_came_back(l, said.at));   // the system may give an address twice
  UNTIL(state_of(l) == READ_SIGNED_IN && shows(l, "Mira Osei", NULL, NULL));
  UNTIL(has_shelf(l, "Last thing") && has_shelf(l, "Before the account"));
  CHECK(!has_item(service, "pending") && has_item(service, "client"));
  read_library_close(l);
}

static void turned_away_it_says_so_and_signs_in_again(void) {
  ReadLibrary *l = open_library("phone", true);
  UNTIL(SYNCED(l));
  AzaBuf data = {0}, fingerprint = {0};
  CHECK(keychain_read(service, "client", false, &data, NULL));
  AzaClient *client = aza_client_load(aza_all(&data), NULL);
  aza_client_fingerprint(client, &fingerprint);
  aza_client_drop(client);
  ASK("revoke 0 %s", fingerprint.at);
  char id[37];
  read_add_shelf(l, "After it", NULL, id);
  UNTIL(state_of(l) == READ_TURNED_AWAY);
  CHECK(shows(l, "Mira Osei", "This device was signed out in the aza app. Sign in again to keep syncing.", NULL));
  read_sign_in(l);
  UNTIL(shows(l, NULL, "", "aza:approve#req="));
  const ReadShelves *s = read_library(l);
  ASK("approve 0 %s", s->approve);
  aza_snap_drop(s);
  CHECK(read_came_back(l, said.at));
  UNTIL(state_of(l) == READ_SIGNED_IN && SYNCED(l));
  // Somebody else's account isn't mixed with this library.
  read_sign_out(l);
  UNTIL(state_of(l) == READ_NO_ACCOUNT);
  UNTIL(!has_item(service, "client"));
  read_sign_in(l);
  UNTIL(shows(l, NULL, "", "aza:approve#req="));
  s = read_library(l);
  ASK("approve 1 %s", s->approve);
  aza_snap_drop(s);
  CHECK(read_came_back(l, said.at));
  UNTIL(shows(l, NULL, "this data belongs to another account", NULL));
  read_sign_out(l);
  UNTIL(state_of(l) == READ_NO_ACCOUNT);
  UNTIL(!has_item(service, "client"));
  read_library_close(l);
  aza_free(&data), aza_free(&fingerprint);
}

int main(void) {
  if (!test_begin()) return 1;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
  SecKeychainSetUserInteractionAllowed(false);                  // whatever goes wrong, no window
#pragma clang diagnostic pop
  int own = getpid();
  snprintf(service, sizeof service, "read-test-%d", own);
  snprintf(shared, sizeof shared, "read-test-shared-%d", own);
  snprintf(settings, sizeof settings, "network.aza.read.test-%d", own);
  read_prefs_apart(settings);
  open_relay();
  snprintf(address, sizeof address, "http://127.0.0.1:%d/aza", relay.port);
  RUN(items_are_kept_and_go);
  RUN(settings_are_as_userdefaults_has_them);
  RUN(a_saved_profile_shows_at_once);
  RUN(what_goes_wrong_is_said);
  if (aza_world_start(&world)) {
    RUN(a_mac_signs_in_by_its_code);
    RUN(a_phone_signs_in_though_it_was_ended_meanwhile);
    RUN(turned_away_it_says_so_and_signs_in_again);
    aza_world_end(&world);
  } else {
    printf("passed over: nobody to sign in with\n");
  }
  close_relay();
  keychain_delete(service, "client", NULL), keychain_delete(service, "pending", NULL);
  read_pref_set("signInAnswered", NULL), pref_set_bytes("account", AZA_NONE);
  char path[512];
  snprintf(path, sizeof path, "%s/Library/Preferences/%s.plist", getenv("HOME"), settings);
  unlink(path);
  aza_free(&said);
  aza_remove_tree(test_folder);
  return DONE();
}
