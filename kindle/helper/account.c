#include "helper.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include "account/aza.h"
#include "account/cbor.h"
#include "base/http.h"
#include "base/json.h"
#include "crypto/aes_gcm.h"

// A Kindle has no aza app, so it signs in as a machine beside the phone does: read.aza.network hosts its request, the Kindle shows the QR code, the aza app on the
// phone approves it and posts the certificate back there, and the Kindle collects it.
#define APP "read.aza.network"
static const char *const SCOPES[] = {"sign-in", "read", "write"};
static const char SEALED_AS[] = "aza saved client v1";
enum { KEY = 32, NONCE = 12, ASK_EVERY = 2048, ASK_FOR = 1 << 19 };   // ms

bool keep_file(const char *folder, const char *name, AzaStr bytes, AzaError *error) {
  char to[1024], fresh[1024];
  if (!aza_make_folders(folder, error)) return false;
  int stem = (int)(strrchr(name, '.') ? strrchr(name, '.') - name : (ptrdiff_t)strlen(name));
  snprintf(to, sizeof to, "%s/%s", folder, name);
  snprintf(fresh, sizeof fresh, "%s/%.*s.tmp", folder, stem, name);
  int file = open(fresh, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
  bool good = file >= 0;
  for (size_t done = 0; good && done < bytes.length;) {
    ssize_t wrote = write(file, bytes.at + done, bytes.length - done);
    if (wrote > 0) done += (size_t)wrote;
    else good = wrote < 0 && errno == EINTR;
  }
  good = good && fsync(file) == 0;
  int code = errno;
  if (file >= 0) close(file);
  if (good && rename(fresh, to) == 0) return true;
  if (good) code = errno;
  unlink(fresh);
  return aza_fail(error, code == ENOSPC ? AZA_FULL : AZA_FAILED, "%s can't be written: %s", name, strerror(code));
}

// ---- kept sealed

static bool read_state(AzaBuf *out, const char *folder, const char *name) {
  char path[1024];
  snprintf(path, sizeof path, "%s/%s", folder, name);
  return aza_read_file(out, path, NULL);
}

static bool read_key(const Dirs *dirs, uint8_t key[static KEY], AzaError *error) {
  AzaBuf held = {0};
  bool there = read_state(&held, dirs->keys, "storage-key"), good = held.length == KEY;
  if (good) memcpy(key, held.at, KEY);
  aza_wipe(held.at, held.length);
  aza_free(&held);
  if (there) return good || aza_fail(error, AZA_MALFORMED, "the storage key is damaged");
  aza_random(key, KEY);
  return keep_file(dirs->keys, "storage-key", aza_bytes(key, KEY), error);
}

static bool save_client(const Dirs *dirs, const char *name, AzaClient *client, AzaError *error) {
  uint8_t key[KEY], nonce[NONCE];
  if (!read_key(dirs, key, error)) return false;
  AzaBuf plain = {0}, sealed = {0}, out = {0};
  aza_client_save(client, &plain);
  aza_random(nonce, sizeof nonce);
  aza_gcm_seal(key, nonce, aza_str(SEALED_AS), aza_all(&plain), aza_add_space(&sealed, plain.length + AZA_GCM_TAG));
  aza_wipe(plain.at, plain.length);
  aza_wipe(key, sizeof key);
  AzaCborMap map = aza_cbor_put_map(&out);
  aza_cbor_key_bytes(&map, "nonce", aza_bytes(nonce, sizeof nonce));
  aza_cbor_key_uint(&map, "format", 1);
  aza_cbor_key_bytes(&map, "ciphertext", aza_all(&sealed));
  bool good = keep_file(dirs->state, name, aza_all(&out), error);
  aza_free(&plain);
  aza_free(&sealed);
  aza_free(&out);
  return good;
}

// NULL without an error when there is none.
static AzaClient *load_client(const Dirs *dirs, const char *name, AzaError *error) {
  AzaBuf held = {0}, plain = {0};
  AzaArena arena = {0};
  AzaClient *client = NULL;
  uint8_t key[KEY];
  if (read_state(&held, dirs->state, name) && read_key(dirs, key, error)) {
    const AzaCbor *all = aza_cbor_read(&arena, aza_all(&held));
    AzaStr nonce = aza_cbor_bytes(aza_cbor_get(all, "nonce")), sealed = aza_cbor_bytes(aza_cbor_get(all, "ciphertext"));
    uint64_t format;
    if (aza_cbor_uint(aza_cbor_get(all, "format"), &format) && format == 1 && nonce.length == NONCE && sealed.length > AZA_GCM_TAG &&
        aza_gcm_open(key, (const uint8_t *)nonce.at, aza_str(SEALED_AS), sealed, aza_add_space(&plain, sealed.length - AZA_GCM_TAG))) {
      client = aza_client_load(aza_all(&plain), error);
    } else {
      aza_fail(error, AZA_MALFORMED, "the saved sign-in is damaged");
    }
    aza_wipe(plain.at, plain.length);
    aza_wipe(key, sizeof key);
  }
  aza_arena_free(&arena);
  aza_free(&held);
  aza_free(&plain);
  return client;
}

bool account_is_in(const Dirs *dirs) {
  AzaClient *client = load_client(dirs, "client", NULL);
  aza_client_drop(client);
  return client != NULL;
}

bool account_open(const Dirs *dirs, AzaBuf *identity, AzaLog *log, AzaError *error) {
  AzaClient *client = load_client(dirs, "client", error);
  if (!client) return aza_fail(error, AZA_MISSING, "signed out");
  bool good = (aza_client_identity(client, identity) || aza_fail(error, AZA_MISSING, "signed out")) && aza_client_journal(client, log, NULL, error);
  aza_client_drop(client);
  return good;
}

static void remove_from(const Dirs *dirs, const char *name) {
  char path[1024];
  snprintf(path, sizeof path, "%s/%s", dirs->state, name);
  if (unlink(path) != 0) aza_remove_tree(path);
}

void account_forget(const Dirs *dirs) {
  remove_from(dirs, "client");
  remove_from(dirs, "pending");
}

void account_forget_library(const Dirs *dirs) {
  remove_from(dirs, "kindle.json");
  remove_from(dirs, "library");
}

// ---- signing in

static void add_address(AzaBuf *out, const char *path) {
  const char *other = getenv("READ_NODE");
  aza_add_format(out, "%s%s", other ? other : "https://" APP, path);
}

static AzaAsk ask_of(const char *url) {
  return (AzaAsk){.url = url, .connect_ms = 1 << 14, .quiet_ms = 1 << 16};
}

bool account_begin(const Dirs *dirs, const char *label, AzaBuf *qr, AzaError *error) {
  AzaClient *client = aza_client_new(APP, SCOPES, 3, "https://" APP "/aza", label, error);
  if (!client) return false;
  AzaBuf url = {0}, approve = {0}, body = {0};
  AzaArena arena = {0};
  AzaHttp *http = aza_http_new("read-kindle");
  AzaAnswer answer = {0};
  add_address(&url, "/aza/request");
  aza_client_approve_url(client, &approve);
  AzaJsonOut json = {.buf = &body};
  aza_json_open(&json);
  aza_json_key(&json, "approve");
  aza_json_put_str(&json, aza_all(&approve));
  aza_json_close(&json);
  AzaAsk ask = ask_of(url.at);
  const AzaHeader kind = {"content-type", "application/json"};
  ask.headers = &kind;
  ask.header_count = 1;
  ask.body = aza_all(&body);
  bool good = aza_http(http, &ask, &answer, error) &&
              ((answer.status >= 200 && answer.status < 300) || aza_fail(error, AZA_REFUSED, APP " didn't take the request (%d)", answer.status));
  if (good) {
    AzaStr said = aza_json_str(aza_json_get(aza_json_read(&arena, aza_all(&answer.body), NULL), "qr"));
    aza_add(qr, said);
    good = (said.length || aza_fail(error, AZA_MALFORMED, APP " didn't answer with a code to show")) && save_client(dirs, "pending", client, error);
  }
  aza_answer_free(&answer);
  aza_http_free(http);
  aza_client_drop(client);
  aza_arena_free(&arena);
  aza_free(&url);
  aza_free(&approve);
  aza_free(&body);
  return good;
}

// The certificate's address, once it's there. Nothing yet, and no network either, is no error: it's asked again.
static bool collect(AzaHttp *http, const char *url, AzaBuf *certificate) {
  AzaAnswer answer = {0};
  AzaArena arena = {0};
  AzaAsk ask = ask_of(url);
  if (aza_http(http, &ask, &answer, NULL) && answer.status == 200) aza_add(certificate, aza_json_str(aza_json_get(aza_json_read(&arena, aza_all(&answer.body), NULL), "url")));
  aza_arena_free(&arena);
  aza_answer_free(&answer);
  return certificate->length > 0;
}

bool account_wait(const Dirs *dirs, AzaBuf *identity, AzaError *error) {
  AzaClient *client = load_client(dirs, "pending", error);
  if (!client) return aza_fail(error, AZA_MISSING, "no sign-in is waiting");
  AzaBuf url = {0}, certificate = {0};
  add_address(&url, "/aza/certificate/");
  aza_client_fingerprint(client, &url);
  AzaHttp *http = aza_http_new("read-kindle");
  uint64_t since = aza_ticks_ms();
  bool came = false;
  while (!(came = collect(http, url.at, &certificate)) && aza_ticks_ms() - since < ASK_FOR) aza_sleep(NULL, ASK_EVERY);
  bool good = (came || aza_fail(error, AZA_FAILED, "the aza app didn't approve the Kindle in time")) && aza_client_receive(client, certificate.at, NULL, error) &&
              save_client(dirs, "client", client, error);
  if (good) {
    remove_from(dirs, "pending");
    good = aza_client_identity(client, identity);
  }
  aza_http_free(http);
  aza_client_drop(client);
  aza_free(&url);
  aza_free(&certificate);
  return good;
}
