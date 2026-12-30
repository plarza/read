// The program itself, as the plugin runs it, at a real node: signing in by the QR code, books, marks and places both ways, signing out. AZA_ORACLE and AZA_NODE name
// the two programs that play the account (account/testing.h of libaza); without them it's passed over. READSYNC: the program, or two with a space between that take
// turns on the same folders, so that what one left the other goes on from.
#include <arpa/inet.h>
#include <pthread.h>
#include <sys/socket.h>

#include "../round.h"
#include "account/testing.h"
#include "tests/test.h"

static AzaWorld world;
static char root[64], *programs[2];
static int turn;

// ---- read.aza.network: hosts a request, and the certificate once the aza app has posted it

static struct {
  int listener;
  char url[64];
  pthread_t thread;
  pthread_mutex_t lock;
  char approve[8192], certificate[65536];
  char fingerprint[65];                  // of the client that asks for its certificate
} host = {.lock = PTHREAD_MUTEX_INITIALIZER};

static void answer(int one, int status, const char *body) {
  AzaBuf buf = {0};
  aza_add_format(&buf, "HTTP/1.1 %d X\r\ncontent-type: application/json\r\ncontent-length: %zu\r\nconnection: close\r\n\r\n%s", status, strlen(body), body);
  for (size_t done = 0; done < buf.length;) {
    ssize_t wrote = write(one, buf.at + done, buf.length - done);
    if (wrote <= 0) break;
    done += (size_t)wrote;
  }
  aza_free(&buf);
}

static void hear(int one) {
  static char text[1 << 16];
  size_t length = 0;
  char *body = NULL;
  long left = 0;
  while (!body || (long)strlen(body) < left) {
    ssize_t got = read(one, text + length, sizeof text - 1 - length);
    if (got <= 0) break;
    text[length += (size_t)got] = 0;
    if (body || !(body = strstr(text, "\r\n\r\n"))) continue;
    body += 4;
    char *said = strcasestr(text, "content-length:");
    left = said && said < body ? atol(said + 15) : 0;
  }
  if (!body) return;
  pthread_mutex_lock(&host.lock);
  if (strncmp(text, "POST /aza/request ", 18) == 0) {
    AzaArena arena = {0};
    snprintf(host.approve, sizeof host.approve, "%.*s", AZA_ARG(aza_json_str(aza_json_get(aza_json_read(&arena, aza_str(body), NULL), "approve"))));
    aza_arena_free(&arena);
    answer(one, 200, "{\"qr\":\"aza:invented\"}");
  } else if (strncmp(text, "GET /aza/certificate/", 21) == 0 && host.certificate[0]) {
    snprintf(host.fingerprint, sizeof host.fingerprint, "%.64s", text + 21);
    static char json[sizeof host.certificate + 16];
    snprintf(json, sizeof json, "{\"url\":\"%s\"}", host.certificate);
    answer(one, 200, json);
  } else {
    answer(one, 404, "");
  }
  pthread_mutex_unlock(&host.lock);
}

static void *serve(void *context) {
  (void)context;
  for (int one; (one = accept(host.listener, NULL, NULL)) >= 0; close(one)) hear(one);
  return NULL;
}

static void start_host(void) {
  struct sockaddr_in at = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
  socklen_t length = sizeof at;
  host.listener = socket(AF_INET, SOCK_STREAM, 0);
  CHECK(bind(host.listener, (struct sockaddr *)&at, sizeof at) == 0 && listen(host.listener, 16) == 0);
  getsockname(host.listener, (struct sockaddr *)&at, &length);
  snprintf(host.url, sizeof host.url, "http://127.0.0.1:%d", ntohs(at.sin_port));
  pthread_create(&host.thread, NULL, serve, NULL);
}

// ---- the program

static AzaArena said;                    // the answer, until the next

static const AzaJson *readsync(const char *words) {
  AzaBuf command = {0}, out = {0};
  aza_add_format(&command, "READ_NODE=%s '%s' '%s/state' '%s/keys' '%s/books' %s", host.url, programs[turn % 2], root, root, root, words);
  FILE *run = popen(command.at, "r");
  char piece[4096];
  for (size_t got; run && (got = fread(piece, 1, sizeof piece, run)) > 0;) aza_add(&out, aza_bytes(piece, got));
  if (run) pclose(run);
  aza_arena_free(&said);
  const AzaJson *all = aza_json_read(&said, aza_all(&out), NULL);
  if (!all || aza_json_get(all, "error")) fprintf(stderr, "  %s: %s", words, out.at ? out.at : "nothing\n");
  aza_free(&command);
  aza_free(&out);
  return all;
}

static const AzaJson *library(void) {
  AzaBuf file = {0}, path = {0};
  aza_add_format(&path, "%s/state/library.json", root);
  aza_arena_free(&said);
  CHECK(aza_read_file(&file, path.at, NULL));
  const AzaJson *all = aza_json_read(&said, aza_all(&file), NULL);
  aza_free(&file);
  aza_free(&path);
  return aza_json_get(all, "books");
}

static void check_said(const AzaJson *value, const char *path, const char *should) {
  AzaBuf buf = {0};
  AzaJsonOut out = {.buf = &buf};
  aza_json_put(&out, aza_json_path(value, path));
  if (!aza_same(aza_all(&buf), aza_str(should))) fprintf(stderr, "  turn %d, at %s:\n", turn, path);
  CHECK_STR(aza_all(&buf), should);
  aza_free(&buf);
}

static void plugin_writes(const char *json) {
  AzaBuf path = {0};
  aza_add_format(&path, "%s/state/outbox.json", root);
  CHECK(aza_write_file(path.at, aza_str(json), NULL));
  aza_free(&path);
}

// ---- the phone

static AzaSync *phone;
static AzaClient *client;

static bool sync_phone(void) {
  AzaError error = {0};
  AzaBuf who = {0};
  AzaLog log;
  bool good = aza_client_identity(client, &who) && aza_client_journal(client, &log, NULL, &error);
  if (good) {
    aza_sync_follow(phone, who.at, log, NULL, NULL);
    good = aza_sync_flush(phone, NULL, &error);
    AzaOutgoing left = {.files = 1};
    for (int i = 0; good && i < 1024 && left.files && aza_sync_outgoing(phone, &left, &error); i++) aza_sleep(NULL, 8);
    good = good && aza_sync_flush(phone, NULL, &error);
    aza_sync_stop(phone);
  }
  if (!good) CHECK_STR(aza_str(error.message), "");
  aza_free(&who);
  return good;
}

typedef struct { const char *sql, *id; } Doing;

static bool write_book(AzaTx *tx, void *context) {
  const Doing *book = context;
  AzaStr id = aza_str(book->id);
  aza_insert(tx, "books", id, (const AzaSet[]){{"title", aza_value_str(aza_str(book->sql))}, {"format", aza_value_str(AZA_STR("epub"))}, {"file", aza_value_str(id)}, {"added", aza_value_int(5)}}, 4);
  aza_insert(tx, "marks", AZA_STR("m0"), (const AzaSet[]){{"book", aza_value_str(id)}, {"kind", aza_value_str(AZA_STR("highlight"))}, {"anchor", aza_value_str(AZA_STR("epubcfi(/6/2!/4/2/1,:0,:4)"))},
                                                          {"tint", aza_value_str(AZA_STR("pink"))}, {"text", aza_value_str(AZA_STR("quote \" and\nline"))}, {"progress", aza_value_real(0.25)}, {"made", aza_value_int(3)}}, 7);
  return true;
}

static bool unmark(AzaTx *tx, void *context) {
  aza_delete(tx, "marks", aza_str(context));
  return true;
}

static bool count_rows(AzaDb *db, void *context) {
  Doing *ask = context;
  static char out[1024];
  AzaArena arena = {0};
  snprintf(out, sizeof out, "%.*s", AZA_ARG(aza_one_str(db, &arena, ask->sql, "")));
  aza_arena_free(&arena);
  ask->id = out;
  return aza_db_good(db);
}

static void check_phone(const char *sql, const char *should) {
  Doing ask = {.sql = sql};
  CHECK(aza_read(aza_sync_store(phone), NULL, count_rows, &ask, NULL));
  CHECK_STR(aza_str(ask.id), should);
}

// ---- the test

static void sign_in(void) {
  AzaBuf words = {0}, who = {0};
  host.certificate[0] = 0;
  check_said(readsync("signin-start Kindle"), "qr", "\"aza:invented\"");
  turn++;                                // what one began the other ends
  CHECK(aza_world_ask(&world, &words, "approve 0 %s", host.approve));
  pthread_mutex_lock(&host.lock);
  snprintf(host.certificate, sizeof host.certificate, "%s", words.at);
  pthread_mutex_unlock(&host.lock);
  aza_clear(&words);
  aza_client_identity(client, &who);
  aza_add_format(&words, "\"%s\"", who.at);
  check_said(readsync("signin-wait"), "identity", words.at);
  aza_free(&words);
  aza_free(&who);
}

static void a_life(const char *book_path) {
  AzaBuf words = {0};
  AzaError error = {0};
  char id[65], path[256];
  CHECK(aza_world_ask(&world, &words, "node") && aza_world_ask(&world, &words, "person %s", words.at));
  client = aza_world_client(&world, 0, "read.aza.network");
  snprintf(path, sizeof path, "%s/phone", root);
  phone = read_data_open(path, AZA_FETCH_ALWAYS);
  CHECK(client && aza_sync_ready(phone, &error) && aza_sync_add_file(phone, book_path, id, &error));
  CHECK(aza_sync_write(phone, write_book, &(Doing){"Whole", id}, &error) && sync_phone());

  check_said(readsync("status"), "signedIn", "false");
  check_said(readsync("sync"), "signedOut", "true");
  sign_in();
  turn++;
  check_said(readsync("status"), "signedIn", "true");
  const AzaJson *out = readsync("sync");
  check_said(out, "downloaded", "1");
  check_said(out, "removed", "0");
  check_said(out, "waiting", "0");
  snprintf(path, sizeof path, "%s.highlights.0.pos1", id);
  char started[128];
  snprintf(started, sizeof started, "%.*s", AZA_ARG(aza_json_str(aza_json_path(library(), path))));
  CHECK(strlen(started) > 20);

  // Rounds in turns: each goes on from what the other left.
  for (int k = 1; k <= 4; k++) {
    char text[1024], should[256];
    turn++;
    snprintf(text, sizeof text, "{\"books\": {\"%s\": {\"highlights\": [{\"id\": \"k%d\", \"pos0\": \"/body/DocFragment[1]/body.0\", \"pos1\": \"%s\", \"text\": \"t%d\", \"color\": \"green\", \"progress\": 0.5, \"made\": %d, "
             "\"changed\": %d, \"removed\": false}], \"finished\": {\"value\": %s, \"time\": %d}, \"shelves\": {\"Shelf %d\": {\"value\": true, \"time\": 9}}}}}", id, k, started, k, k, 100 + k, k % 2 ? "true" : "false", k, k / 2);
    plugin_writes(text);
    out = readsync("sync");
    check_said(out, "downloaded", "0");
    CHECK(sync_phone());
    snprintf(should, sizeof should, "%d %d %d %d", k % 2, k, k / 2 + 1, k / 2 + 1);
    check_phone("SELECT (SELECT finished FROM books) || ' ' || (SELECT count(*) FROM marks WHERE id GLOB 'k*' AND tint = 'green') || ' ' || (SELECT count(*) FROM shelves) || ' ' || (SELECT count(*) FROM shelved)", should);
    const AzaJson *b = library();
    b = aza_json_get(b, id);
    CHECK_INT(aza_json_get(b, "highlights")->count, k + 1);
    snprintf(should, sizeof should, "%d", 100 + k);
    snprintf(text, sizeof text, "highlights.%d.changed", k - 1);
    check_said(b, text, should);
    check_said(b, "highlights.0.changed", "101");   // nobody says again what was said
    snprintf(text, sizeof text, "highlights.%d.text", k);
    check_said(b, text, "\"quote \\\" and\\nline\"");
  }
  CHECK(aza_sync_write(phone, unmark, "k1", &error) && sync_phone());
  turn++;
  readsync("sync");
  turn++;
  readsync("sync");
  snprintf(path, sizeof path, "%s.highlights.4.removed", id);
  check_said(library(), path, "true");
  // Signed out in the aza app, and in again: what was marked meanwhile isn't lost, and nothing is fetched twice.
  if (programs[0] == programs[1]) {
    char text[512];
    snprintf(text, sizeof text, "{\"books\": {\"%s\": {\"bookmarks\": [{\"id\": \"z\", \"xp\": \"/body/DocFragment[1]/body.0\", \"changed\": 9}]}}}", id);
    plugin_writes(text);
    CHECK(aza_world_ask(&world, &words, "revoke 0 %s", host.fingerprint));
    check_said(readsync("sync"), "signedOut", "true");
    check_said(readsync("status"), "signedIn", "false");
    sign_in();
    check_said(readsync("sync"), "downloaded", "0");
    CHECK(sync_phone());
    check_phone("SELECT kind FROM marks WHERE id = 'z'", "bookmark");
  }
  check_said(readsync("signout"), "signedIn", "false");
  snprintf(path, sizeof path, "%s/books/Whole.epub", root);
  CHECK(aza_exists(path));
  aza_free(&words);
  aza_sync_close(phone);
  aza_client_drop(client);
}

int main(int count, char **words) {
  if (!aza_world_start(&world)) return puts("0 checks, 0 failed: AZA_ORACLE and AZA_NODE aren't named"), 0;
  strcpy(root, "/tmp/readsync-XXXXXX");
  CHECK(mkdtemp(root) != NULL);
  programs[0] = getenv("READSYNC") ? strdup(getenv("READSYNC")) : strdup("build/release/readsync");
  char *second = strchr(programs[0], ' ');
  if (second) *second++ = 0;
  programs[1] = second ? second : programs[0];
  start_host();
  a_life(count > 1 ? words[1] : "../../.build/books/novel.epub");
  if (getenv("KEEP")) printf("kept in %s\n", root);
  else aza_remove_tree(root);
  aza_world_end(&world);
  aza_arena_free(&said);
  free(programs[0]);
  return DONE();
}
