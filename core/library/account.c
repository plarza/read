// Whose library this is. Signing in asks the aza app for a certificate: `aza:approve#req=…` out, and `https://<app>/aza#aza=…` back, an address only the real app
// receives. A Mac shows a QR code for the phone instead, and collects the answer from the app's server. The client, with its key and its certificate, stays in this
// device's Keychain. The names, the items and the profile's JSON are as AzaUI's: whoever was signed in still is.
#include "library_inside.h"
#include "base/http.h"
#include "base/json.h"
#include <limits.h>
#include <unistd.h>

enum { ASK_FOR = 512 * 1000, HOLD = 32, ASK_EVERY = 2000, SEND_FOR = 8192 };
#define CLIENT "client"
#define PENDING "pending"
#define PROFILE "account"
#define ANSWERED "signInAnswered"                               // the sign-in page doesn't cover the app at launch
#define NOBODY "aza account"                                    // who hasn't said a name

typedef struct { char *name, *handle, *identity, *picture; bool named; } Person;

struct Account {
  ReadLibrary *l;
  AccountNames names;
  bool real;
  char pictures[PATH_MAX];
  AzaPool *pool;
  AzaCancel *cancel;                                            // of everything
  AzaHttp *http;
  pthread_mutex_t connecting;                                   // one follows or lets go of the account at a time
  pthread_mutex_t finishing;                                    // one answer of the aza app's is gone through at a time: a phone may give the same one twice
  pthread_mutex_t items;                                        // the Keychain's go along with who is signed in
  AzaSignal *answered;

  // With the library's lock held:
  ReadAccountState state;
  Person person;                                                // who is signed in, was, or answered
  char *approve;
  char problem[256];
  AzaClient *client, *pending;
  uint64_t turn;                                                // goes up with every sign-in and sign-out, so that an answer that comes late changes nothing
  AzaCancel *asking;                                            // the phone
  bool leaving;                                                 // signed out, but for what is still being sent
  bool locked;                                                  // there may be an item that can't be read before the first unlock
  int8_t mine;                                                  // what was said of who answered: 1 yes, -1 no
};

static void hold(Account *a) { os_unfair_lock_lock(&a->l->lock); }
static void let(Account *a) { os_unfair_lock_unlock(&a->l->lock); }

// ---- people

static char *text_of(const char *s) { return s ? aza_text(aza_str(s)) : NULL; }
static void person_free(Person *p) {
  free(p->name), free(p->handle), free(p->identity), free(p->picture);
  *p = (Person){0};
}
static Person person_copy(const Person *p) { return (Person){text_of(p->name), text_of(p->handle), text_of(p->identity), text_of(p->picture), p->named}; }
static bool same(const char *a, const char *b) { return a == b || (a && b && !strcmp(a, b)); }
static bool same_person(const Person *a, const Person *b) {
  return same(a->name, b->name) && same(a->handle, b->handle) && same(a->identity, b->identity) && same(a->picture, b->picture) && a->named == b->named;
}

static void picture_path(const Account *a, const char *name, char path[PATH_MAX]) { snprintf(path, PATH_MAX, "%s/%s", a->pictures, name); }

static void person_json(const Person *p, AzaBuf *out) {
  AzaJsonOut json = {.buf = out};
  aza_json_open(&json);
  aza_json_key(&json, "name");
  aza_json_put_text(&json, p->name);
  if (!p->named) aza_json_key(&json, "unnamed"), aza_json_put_bool(&json, true);
  if (p->picture) {
    AzaBuf url = {0};
    aza_add_text(&url, "file://");
    for (AzaStr rest = aza_str(p->picture); rest.at && rest.length;) {
      AzaStr part = aza_split(&rest, AZA_STR("/"));
      aza_add_url(&url, part);
      if (rest.at) aza_add_byte(&url, '/');
    }
    aza_json_key(&json, "picture");
    aza_json_put_str(&json, aza_all(&url));
    aza_free(&url);
  }
  if (p->handle) aza_json_key(&json, "handle"), aza_json_put_text(&json, p->handle);
  if (p->identity) aza_json_key(&json, "identity"), aza_json_put_text(&json, p->identity);
  aza_json_close(&json);
}

static bool person_read(const Account *a, AzaStr text, Person *out) {
  AzaArena arena = {0};
  const AzaJson *all = aza_json_read(&arena, text, NULL);
  AzaStr name = aza_json_str(aza_json_get(all, "name")), picture = aza_json_str(aza_json_get(all, "picture"));
  *out = (Person){.name = aza_text(name), .handle = aza_text(aza_json_str(aza_json_get(all, "handle"))), .identity = aza_text(aza_json_str(aza_json_get(all, "identity"))),
                  .named = !aza_json_true(aza_json_get(all, "unnamed"))};
  if (aza_starts(picture, AZA_STR("file:"))) {
    // An update moves the app's folder: only the file's name is worth keeping.
    AzaBuf last = {0};
    size_t from = picture.length;
    while (from && picture.at[from - 1] != '/') from--;
    aza_from_url(&last, aza_from(picture, from));
    char path[PATH_MAX];
    picture_path(a, last.length ? last.at : "", path);
    if (last.length && !strchr(last.at, '/')) out->picture = text_of(path);
    aza_free(&last);
  }
  aza_arena_free(&arena);
  bool sample = name.at && !strcmp(out->name, "Sample account") && !out->handle && !out->identity && !out->picture && out->named;
  if (name.at && !sample) return true;
  person_free(out);
  return false;
}

static void keep_person(const Person *p) {
  AzaBuf json = {0};
  person_json(p, &json);
  pref_set_bytes(PROFILE, aza_all(&json));
  read_pref_turn(ANSWERED, true);
  aza_free(&json);
}

// ---- what the snapshot says of it, with the lock held

static void settle(Account *a) {
  Memory *m = &a->l->memory;
  ReadShelves *now = &m->now;
  if (now->account != a->state) now->account = a->state, m->dirty = true;
  bool somebody = a->state == READ_SIGNED_IN || a->state == READ_TURNED_AWAY || a->state == READ_CONFIRMING;
  const char *picture = somebody && a->person.picture && aza_exists(a->person.picture) ? a->person.picture : NULL;
  const char **where[] = {&now->name, &now->handle, &now->picture, &now->identity};
  const char *const who[] = {somebody ? a->person.name : NULL, somebody ? a->person.handle : NULL, picture, somebody ? a->person.identity : NULL};
  kept_say(m, &m->who, where, who, 4);
  const char **shown[] = {&now->approve};
  const char *const approve[] = {a->state == READ_ASKING ? a->approve : NULL};
  kept_say(m, &m->approve, shown, approve, 1);
  library_settle(a->l);
}

const char *account_problem(const Account *a) {
  if (!a) return "";
  // What went wrong signing in again is said, and not only that one has to.
  return a->state == READ_TURNED_AWAY && !a->problem[0] ? "This device was signed out in the aza app. Sign in again to keep syncing." : a->problem;
}

static void become(Account *a, ReadAccountState state, Person *person) {   // takes the person over
  a->state = state;
  if (person) person_free(&a->person), a->person = *person;
  settle(a);
}

static void set_text(char **where, const char *text) {
  free(*where);
  *where = text_of(text);
}

static void forget_asking(Account *a) {
  aza_cancel(a->asking);
  aza_cancel_drop(a->asking);
  a->asking = NULL;
  aza_client_drop(a->pending);
  a->pending = NULL;
}

static void fail(Account *a, uint64_t turn, const char *why) {
  hold(a);
  if (a->turn == turn) {
    strlcpy(a->problem, why, sizeof a->problem);
    aza_client_drop(a->pending);
    a->pending = NULL;
    become(a, a->state == READ_ASKING || a->state == READ_CONFIRMING ? READ_NO_ACCOUNT : a->state, NULL);
  }
  let(a);
  library_raise(a->l);
}

static void fail_with(Account *a, uint64_t turn, const AzaError *error) {
  char why[256];
  if (error->problem == AZA_CANCELLED) return;
  if (error->problem == AZA_NO_NETWORK) strlcpy(why, "No connection.", sizeof why);
  else if (error->problem == AZA_REFUSED && error->status) snprintf(why, sizeof why, "The server answered %d.", error->status);
  else strlcpy(why, error->message, sizeof why);
  fail(a, turn, why);
}

// ---- following the account

static void save(AzaClient *client, AzaBuf *out) { aza_client_save(client, out); }
static void wipe(AzaBuf *secret) {
  if (secret->at) aza_wipe(secret->at, secret->room);
  aza_free(secret);
}

static AzaClient *client_held(Account *a) {
  hold(a);
  AzaClient *client = a->client ? aza_client_hold(a->client) : NULL;
  let(a);
  return client;
}

// The library and the account go on the same from here on, or not any more: as the state says, whatever it was when somebody asked for this.
static void connect(void *context) {
  Account *a = context;
  pthread_mutex_lock(&a->connecting);
  AzaClient *client = client_held(a);
  AzaBuf identity = {0};
  AzaLog log;
  AzaError error = {0};
  if (client && aza_client_identity(client, &identity) && aza_client_journal(client, &log, a->cancel, &error)) library_follow(a->l, identity.at, log);
  else library_unfollow(a->l);
  if (error.problem) aza_log("sync: couldn't connect");
  aza_free(&identity);
  aza_client_drop(client);
  pthread_mutex_unlock(&a->connecting);
}

static bool person_now(Account *a, AzaClient *client, Person *out, AzaError *error) {
  AzaArena arena = {0};
  AzaProfile p;
  AzaBuf identity = {0};
  bool good = aza_client_profile(client, &arena, &p, a->cancel, error);
  if (good) {
    aza_client_identity(client, &identity);
    *out = (Person){.name = text_of(p.name ? p.name : NOBODY), .named = p.name, .handle = p.verified ? text_of(p.handle) : NULL, .identity = text_of(identity.at)};
    char name[128], path[PATH_MAX];
    snprintf(name, sizeof name, "aza-picture-%s", p.picture_hash ? p.picture_hash : "");
    picture_path(a, name, path);
    if (p.picture_hash) {
      AzaBuf image = {0};
      bool found = false, there = aza_exists(path);
      if (!there && aza_client_picture(client, &image, &found, a->cancel, NULL) && found)
        there = aza_make_folders(a->pictures, NULL) && aza_write_file(path, aza_all(&image), NULL);
      if (there) out->picture = text_of(path);
      aza_free(&image);
    }
  }
  aza_free(&identity);
  aza_arena_free(&arena);
  return good;
}

// The name, the picture or the handle may be others by now. Without a network what was saved stands.
static void refresh(void *context) {
  Account *a = context;
  AzaClient *client = client_held(a);
  Person now = {0};
  if (client && person_now(a, client, &now, NULL)) {
    hold(a);
    bool other = a->client == client && a->state == READ_SIGNED_IN && !a->leaving && !same_person(&now, &a->person);
    if (other) keep_person(&now), become(a, READ_SIGNED_IN, &now);
    let(a);
    if (other) library_raise(a->l);
    else person_free(&now);
  }
  aza_client_drop(client);
}

// ---- at launch

// The client in there, if it's this app's and signed in. On a Mac several apps shared the old name, and one that only asked is saved the same way.
static AzaClient *client_in(const Account *a, AzaStr data, AzaBuf *identity) {
  AzaClient *client = aza_client_load(data, NULL);
  AzaBuf app = {0};
  if (client) aza_client_app(client, &app);
  bool good = client && aza_same(aza_all(&app), aza_str(a->names.app)) && aza_client_identity(client, identity);
  aza_free(&app);
  if (good) return client;
  aza_client_drop(client);
  return NULL;
}

static void find_client(void *context) {
  Account *a = context;
  hold(a);
  uint64_t turn = a->turn;
  Person saved = person_copy(&a->person);
  let(a);
  AzaBuf data = {0}, identity = {0};
  KeychainError error = {0};
  AzaClient *client = keychain_read(a->names.service, CLIENT, false, &data, &error) ? client_in(a, aza_all(&data), &identity) : NULL;
  if (!client && !error.status) {
    wipe(&data);
    aza_clear(&identity);
    if (keychain_read(a->names.shared, CLIENT, true, &data, &error)) client = client_in(a, aza_all(&data), &identity);
    if (client && saved.identity && strcmp(saved.identity, identity.at)) aza_client_drop(client), client = NULL;
    // Not copied this time (a full disk, say): signed in all the same, and copied at the next launch.
    if (client) keychain_write(a->names.service, CLIENT, aza_all(&data), NULL);
  }
  hold(a);
  bool still = a->turn == turn && a->state == READ_SIGNED_IN && !a->client;
  if (still && client) {
    a->client = aza_client_hold(client);
    a->locked = false;
    // The client is the truth; a profile saved for somebody else is what's out of date.
    if (saved.identity && strcmp(saved.identity, identity.at)) person_free(&saved), saved = (Person){.name = text_of(NOBODY)};
    set_text(&saved.identity, identity.at);
    become(a, READ_SIGNED_IN, &saved);
    saved = (Person){0};
  } else if (still) {
    a->locked = error.status != 0;                              // there may be one: that isn't being signed out
    if (!a->locked) become(a, READ_NO_ACCOUNT, NULL);
  }
  let(a);
  library_raise(a->l);
  person_free(&saved);
  aza_free(&identity);
  wipe(&data);
  aza_client_drop(client);
  if (still && client) aza_run(a->pool, connect, a), aza_run(a->pool, refresh, a);
}

static bool invented(Person *out) {                             // for pictures: SAMPLE_ACCOUNT="Mira Osei|mira.example|9557a8…"
  AzaStr rest = aza_str(getenv("SAMPLE_ACCOUNT"));
  if (!rest.at) return false;
  AzaStr name = aza_split(&rest, AZA_STR("|")), handle = aza_split(&rest, AZA_STR("|"));
  *out = rest.at ? (Person){.name = aza_text(name), .handle = aza_text(handle), .identity = aza_text(rest), .named = true}
                 : (Person){.name = text_of("Sample account"), .named = true};
  return true;
}

void account_begin(Account *a) {
  AzaBuf text = {0};
  Person saved = {0};
  bool sample = a->l->testing && !a->real && invented(&saved);
  // Without a saved profile, what's in the Keychain is from an install that was deleted: not signed in.
  bool there = sample || (a->real && read_pref(PROFILE, &text) && person_read(a, aza_all(&text), &saved));
  aza_free(&text);
  hold(a);
  become(a, there ? READ_SIGNED_IN : READ_NO_ACCOUNT, &saved);  // shown at once, and the client is looked for behind it
  let(a);
  if (there && !sample) aza_run(a->pool, find_client, a);
}

void account_woke(Account *a) {
  hold(a);
  bool again = a->locked && a->state == READ_SIGNED_IN && !a->client;
  let(a);
  if (again) aza_run(a->pool, find_client, a);
}

// ---- signing in

static bool is_turn(Account *a, uint64_t turn) {
  hold(a);
  bool is = a->turn == turn;
  let(a);
  return is;
}

// Signed in only once the Keychain has it: a session that is gone at the next launch is worse than none.
static bool keep(Account *a, AzaClient *client, Person *person, uint64_t turn) {
  AzaBuf saved = {0};
  KeychainError error = {0};
  save(client, &saved);
  pthread_mutex_lock(&a->items);
  bool still = is_turn(a, turn), good = still && keychain_write(a->names.service, CLIENT, aza_all(&saved), &error);
  wipe(&saved);
  if (!good) {
    pthread_mutex_unlock(&a->items);
    if (still) fail(a, turn, error.message);
    return false;
  }
  keychain_delete(a->names.service, PENDING, NULL);
  hold(a);
  still = a->turn == turn;
  if (still) {
    a->leaving = false;
    keep_person(person);
    aza_client_drop(a->client);
    a->client = aza_client_hold(client);
    aza_client_drop(a->pending);
    a->pending = NULL;
    a->problem[0] = 0;
    become(a, READ_SIGNED_IN, person);
    *person = (Person){0};
  }
  let(a);
  if (!still) keychain_delete(a->names.service, CLIENT, NULL);  // called off meanwhile
  pthread_mutex_unlock(&a->items);
  library_raise(a->l);
  if (still) aza_run(a->pool, connect, a);
  return still;
}

static bool post(Account *a, const char *approve, char **qr, AzaCancel *cancel, AzaError *error) {
  AzaBuf body = {0}, url = {0};
  AzaJsonOut json = {.buf = &body};
  aza_json_open(&json);
  aza_json_key(&json, "approve");
  aza_json_put_text(&json, approve);
  aza_json_close(&json);
  aza_add_format(&url, "%s/request", a->names.relay);
  AzaAnswer answer = {0};
  AzaHeader type = {"Content-Type", "application/json"};
  bool good = aza_http(a->http, &(AzaAsk){.method = "POST", .url = url.at, .headers = &type, .header_count = 1, .body = aza_all(&body), .cancel = cancel}, &answer, error);
  if (good && answer.status != 200) {
    good = aza_fail(error, AZA_REFUSED, "The server answered %d.", answer.status);
    if (error) error->status = answer.status;
  }
  if (good) {
    AzaArena arena = {0};
    *qr = aza_text(aza_json_str(aza_json_get(aza_json_read(&arena, aza_all(&answer.body), NULL), "qr")));
    aza_arena_free(&arena);
    good = *qr || aza_fail(error, AZA_MALFORMED, "The server's answer has no code to show.");
  }
  aza_answer_free(&answer);
  aza_free(&body);
  aza_free(&url);
  return good;
}

static bool show_code(Account *a, uint64_t turn, const char *code) {
  hold(a);
  bool still = a->turn == turn;
  if (still) set_text(&a->approve, code), become(a, READ_ASKING, NULL);
  let(a);
  library_raise(a->l);
  return still;
}

// Shows whose account answered, and keeps it if the person says it's theirs. True: it's over, one way or the other.
static bool offer(Account *a, AzaClient *client, uint64_t turn, AzaCancel *cancel) {
  Person person = {0};
  AzaBuf identity = {0};
  if (!person_now(a, client, &person, NULL)) {
    aza_client_identity(client, &identity);
    person = (Person){.name = text_of(NOBODY), .identity = text_of(identity.at)};
    aza_free(&identity);
  }
  Person shown = person_copy(&person);
  hold(a);
  bool still = a->turn == turn;
  if (still) a->mine = 0, become(a, READ_CONFIRMING, &shown);
  let(a);
  library_raise(a->l);
  if (!still) person_free(&shown);
  int8_t mine = 0;
  while (still && !mine && aza_wait(a->answered, cancel, AZA_FOREVER)) {
    hold(a);
    still = a->turn == turn;
    mine = a->mine;
    if (still && mine < 0) become(a, READ_ASKING, NULL);
    let(a);
  }
  bool over = mine >= 0;                                        // called off too
  if (mine > 0 && still) keep(a, client, &person, turn);
  else library_raise(a->l);
  person_free(&person);
  return over;
}

// One of the answers there are. Each on a copy: one that isn't an answer to our request leaves nothing behind.
static bool take_answer(Account *a, AzaStr asked, const char *url, uint64_t turn, AzaCancel *cancel) {
  AzaClient *client = aza_client_load(asked, NULL);
  AzaBuf identity = {0};
  bool over = client && aza_client_receive(client, url, cancel, NULL) && aza_client_identity(client, &identity) && offer(a, client, turn, cancel);
  aza_free(&identity);
  aza_client_drop(client);
  return over;
}

// The server holds each question until there's an answer past those it gave.
static void collect(Account *a, const char *approve, const char *fingerprint, AzaStr asked, uint64_t turn, AzaCancel *cancel) {
  uint64_t until = aza_ticks_ms() + ASK_FOR;
  size_t had = 0;
  while (aza_ticks_ms() < until && !aza_cancelled(cancel)) {
    uint64_t began = aza_ticks_ms();
    AzaBuf url = {0};
    aza_add_format(&url, "%s/certificate/%s?wait=%d", a->names.relay, fingerprint, HOLD);
    if (had) aza_add_format(&url, "&after=%zu", had);
    AzaAnswer answer = {0};
    AzaError error = {0};
    bool came = aza_http(a->http, &(AzaAsk){.url = url.at, .cancel = cancel}, &answer, NULL), over = false, failed = false;
    if (came && answer.status == 200) {
      AzaArena arena = {0};
      const AzaJson *all = aza_json_read(&arena, aza_all(&answer.body), NULL), *urls = aza_json_get(all, "urls");
      AzaStr one = aza_json_str(aza_json_get(all, "url"));      // what servers said before
      if (aza_json_is(urls, AZA_LISTED)) {
        had += urls->count;
        AZA_EACH(each, urls) if (!over && aza_json_str(each).at) over = take_answer(a, asked, aza_json_str(each).at, turn, cancel);
      } else if (one.at && !had) {
        had = 1;
        over = take_answer(a, asked, one.at, turn, cancel);
      }
      aza_arena_free(&arena);
    } else if (came && answer.status == 410) {
      // The server started again, or gave the request up: a new code for the same request.
      char *qr = NULL;
      failed = !post(a, approve, &qr, cancel, &error);
      over = failed || !show_code(a, turn, qr);
      had = 0;
      free(qr);
    }
    aza_answer_free(&answer);
    aza_free(&url);
    if (failed) fail_with(a, turn, &error);
    if (over) return;
    uint64_t now = aza_ticks_ms();
    if (now < began + ASK_EVERY) aza_sleep(cancel, (uint32_t)(began + ASK_EVERY - now));   // one that answers at once isn't asked again at once
  }
  if (!aza_cancelled(cancel)) fail(a, turn, "The code expired.");
}

typedef struct { Account *a; uint64_t turn; AzaCancel *cancel; char *url; } Step;

static void step_free(Step *s) {
  aza_cancel_drop(s->cancel);
  free(s->url);
  free(s);
}

static void ask(void *context) {
  Step *s = context;
  Account *a = s->a;
  static const char *const SCOPES[] = {"sign-in", "read", "write"};
  AzaBuf back = {0}, label = {0}, approve = {0}, asked = {0}, fingerprint = {0};
  AzaError error = {0};
  aza_add_format(&back, "https://%s/aza", a->names.app);
  system_name(&label);
  AzaClient *client = aza_client_new(a->names.app, SCOPES, 3, back.at, label.length ? label.at : NULL, &error);
  bool good = client && (aza_client_approve_url(client, &approve) || aza_fail(&error, AZA_FAILED, "No request"));
  if (good) save(client, &asked);
  if (good && a->l->phone) {
    // iOS may end this app while the aza app is open: the client that asked comes back from the Keychain.
    KeychainError why = {0};
    if (!keychain_write(a->names.service, PENDING, aza_all(&asked), &why)) good = aza_fail(&error, AZA_FAILED, "%s", why.message);
    hold(a);
    if (good && a->turn == s->turn) aza_client_drop(a->pending), a->pending = aza_client_hold(client);
    let(a);
    if (good) show_code(a, s->turn, approve.at);
  } else if (good) {
    char *qr = NULL;
    good = post(a, approve.at, &qr, s->cancel, &error);
    aza_client_fingerprint(client, &fingerprint);
    if (good && show_code(a, s->turn, qr)) collect(a, approve.at, fingerprint.at, aza_all(&asked), s->turn, s->cancel);
    free(qr);
  }
  if (!good) fail_with(a, s->turn, &error);
  aza_client_drop(client);
  wipe(&asked);
  aza_free(&back), aza_free(&label), aza_free(&approve), aza_free(&fingerprint);
  step_free(s);
}

static Step *new_step(Account *a, const char *url) {            // with the lock held
  Step *s = AZA_NEW(Step);
  *s = (Step){a, ++a->turn, aza_cancel_new(a->cancel), text_of(url)};
  forget_asking(a);
  a->asking = aza_cancel_hold(s->cancel);
  return s;
}

void read_sign_in(ReadLibrary *l) {
  Account *a = l->account;
  if (!a->real) return;
  hold(a);
  a->problem[0] = 0;
  Step *s = new_step(a, NULL);
  settle(a);
  let(a);
  library_raise(l);
  if (!aza_run(a->pool, ask, s)) step_free(s);
}

static void forget_pending(void *context) { keychain_delete(((Account *)context)->names.service, PENDING, NULL); }

void read_sign_in_end(ReadLibrary *l) {
  Account *a = l->account;
  if (!a->real) return;
  hold(a);
  a->turn++;
  a->problem[0] = 0;
  forget_asking(a);
  become(a, a->state == READ_ASKING || a->state == READ_CONFIRMING ? READ_NO_ACCOUNT : a->state, NULL);
  let(a);
  library_raise(l);
  aza_run(a->pool, forget_pending, a);
}

void read_sign_in_answer(ReadLibrary *l, bool mine) {
  Account *a = l->account;
  hold(a);
  bool asked = a->state == READ_CONFIRMING;
  if (asked) a->mine = mine ? 1 : -1;
  let(a);
  if (asked) aza_raise(a->answered);
}

void read_sign_in_lost(ReadLibrary *l) {
  Account *a = l->account;
  hold(a);
  uint64_t turn = a->turn;
  let(a);
  fail(a, turn, "Signing in needs the aza app on this device.");
}

static void finish(void *context) {
  Step *s = context;
  Account *a = s->a;
  pthread_mutex_lock(&a->finishing);
  AzaBuf data = {0}, app = {0}, identity = {0};
  hold(a);
  AzaClient *client = a->pending ? aza_client_hold(a->pending) : NULL;
  let(a);
  AzaError error = {0};
  if (!client && keychain_read(a->names.service, PENDING, false, &data, NULL)) client = aza_client_load(aza_all(&data), NULL);
  if (client) aza_client_app(client, &app);
  bool ours = client && aza_same(aza_all(&app), aza_str(a->names.app));   // an answer nobody asked for changes nothing
  hold(a);
  ours = ours && a->turn == s->turn;                            // else it was called off, or the same answer came before
  if (ours) s->turn = ++a->turn;
  let(a);
  if (ours) {
    Person person = {.name = text_of(NOBODY)};
    bool good = aza_client_receive(client, s->url, s->cancel, &error) && (aza_client_identity(client, &identity) || aza_fail(&error, AZA_FAILED, "No identity"));
    if (good) person.identity = text_of(identity.at);
    if (!good) fail_with(a, s->turn, &error);
    else if (keep(a, client, &person, s->turn)) aza_run(a->pool, refresh, a);
    person_free(&person);
  }
  pthread_mutex_unlock(&a->finishing);
  aza_client_drop(client);
  aza_free(&app);
  aza_free(&identity);
  wipe(&data);
  step_free(s);
}

bool read_came_back(ReadLibrary *l, const char *url) {
  Account *a = l->account;
  AzaStr rest = aza_str(url);
  if (!a->real || !aza_starts(rest, AZA_STR("https://"))) return false;
  rest = aza_from(rest, 8);
  AzaStr app = aza_str(a->names.app);
  if (rest.length < app.length || strncasecmp(rest.at, app.at, app.length) || !aza_starts(aza_from(rest, app.length), AZA_STR("/aza"))) return false;
  rest = aza_from(rest, app.length + 4);
  ptrdiff_t fragment = aza_find(rest, AZA_STR("#"));
  if (fragment < 0 || (fragment > 0 && rest.at[0] != '?') || !aza_starts(aza_from(rest, (size_t)fragment), AZA_STR("#aza="))) return false;
  hold(a);
  Step *s = AZA_NEW(Step);
  *s = (Step){a, a->turn, aza_cancel_new(a->cancel), text_of(url)};   // who asked goes on being asked for: `finish` takes it up
  let(a);
  if (!aza_run(a->pool, finish, s)) step_free(s);
  return true;
}

// ---- and out

void account_synced(Account *a, AzaSyncState state) {
  if (state != AZA_SYNC_SIGNED_OUT) return;
  hold(a);
  bool turned = a->state == READ_SIGNED_IN && a->client;
  if (turned) {
    a->turn++;
    aza_client_drop(a->client);
    a->client = NULL;
    become(a, READ_TURNED_AWAY, NULL);
  }
  let(a);
  if (turned) library_raise(a->l), aza_run(a->pool, connect, a);
}

// Once it was asked for it's done, though the app is ended or the page is closed meanwhile. Only signing in again overtakes it.
static void leave(void *context) {
  Account *a = context;
  // First what says that somebody is signed in: without it nothing else counts at the next launch.
  hold(a);
  if (a->leaving) pref_set_bytes(PROFILE, AZA_NONE), read_pref_turn(ANSWERED, true);
  let(a);
  read_library_flush(a->l, SEND_FOR);
  pthread_mutex_lock(&a->items);
  hold(a);
  bool still = a->leaving, asks = a->asking;                    // asks: signing in again already
  if (still) {
    a->leaving = false;
    aza_client_drop(a->client);
    a->client = NULL;
    a->l->following = false;                                    // at once, though its threads end below
  }
  if (still && (!asks || (a->state != READ_ASKING && a->state != READ_CONFIRMING))) {
    if (a->person.picture) unlink(a->person.picture);
    a->problem[0] = 0;
    become(a, READ_NO_ACCOUNT, &(Person){0});
  }
  let(a);
  if (still) {
    if (!asks) keychain_delete(a->names.service, PENDING, NULL);
    keychain_delete(a->names.service, CLIENT, NULL);
    // The copy under the old name too, if it's this app's: signed out means gone.
    AzaBuf data = {0}, identity = {0};
    AzaClient *client = keychain_read(a->names.shared, CLIENT, true, &data, NULL) ? client_in(a, aza_all(&data), &identity) : NULL;
    if (client) keychain_delete(a->names.shared, CLIENT, NULL);
    aza_client_drop(client);
    aza_free(&identity);
    wipe(&data);
  }
  pthread_mutex_unlock(&a->items);
  if (!still) return;
  library_raise(a->l);
  connect(a);
}

void read_sign_out(ReadLibrary *l) {
  Account *a = l->account;
  if (!a->real) return;
  hold(a);
  bool begun = a->leaving;
  a->leaving = true;
  if (!begun) a->turn++, forget_asking(a);
  let(a);
  if (!begun) aza_run(a->pool, leave, a);
}

// ---- opening and closing

Account *account_new(ReadLibrary *l, const AccountNames *names) {
  Account *a = AZA_NEW(Account);
  a->l = l;
  a->real = names != NULL;
  if (names) a->names = *names;
  if (names && names->pictures) {
    strlcpy(a->pictures, names->pictures, sizeof a->pictures);
  } else {
    // With the app's data, where every aza app keeps it.
    AzaBuf home = {0};
    system_home(&home);
    snprintf(a->pictures, sizeof a->pictures, "%s/Library/Application Support/aza", home.at);
    aza_free(&home);
  }
  a->pool = aza_pool_new("account", 4);
  a->cancel = aza_cancel_new(NULL);
  a->http = aza_http_new("Read");
  a->answered = aza_signal_new();
  pthread_mutex_init(&a->connecting, NULL);
  pthread_mutex_init(&a->finishing, NULL);
  pthread_mutex_init(&a->items, NULL);
  return a;
}

void account_stop(Account *a) {
  aza_cancel(a->cancel);
  aza_pool_stop(a->pool);
}

void account_free(Account *a) {
  forget_asking(a);
  aza_client_drop(a->client);
  aza_pool_close(a->pool);
  aza_cancel_drop(a->cancel);
  aza_http_free(a->http);
  aza_signal_free(a->answered);
  pthread_mutex_destroy(&a->connecting);
  pthread_mutex_destroy(&a->finishing);
  pthread_mutex_destroy(&a->items);
  person_free(&a->person);
  free(a->approve);
  free(a);
}
