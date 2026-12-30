// `readsync`: aza Read's sync for KOReader on a Kindle. The plugin runs it; every command prints one line of JSON.
//
//   readsync <state dir> <key dir> <books dir> signin-start [name]   {"qr": …}: show it, the aza app scans it
//   readsync <state dir> <key dir> <books dir> signin-wait           {"identity": …} once the aza app approves
//   readsync <state dir> <key dir> <books dir> sync                  {"downloaded": …, "removed": …, "waiting": …}
//   readsync <state dir> <key dir> <books dir> status                {"signedIn": …}
//   readsync <state dir> <key dir> <books dir> signout
//   readsync check <epub> <words.tsv>                                XPointer <-> CFI against crengine's own words
#include <stdio.h>
#include <stdlib.h>

#include "base/json.h"
#include "base/snap.h"
#include "base/unicode.h"
#include "round.h"

static bool do_sync(const Dirs *dirs, Outcome *out, AzaError *error) {
  AzaBuf identity = {0};
  AzaLog log = {0};
  bool good = false;
  for (int again = 0; again < 2 && !good; again++) {
    *error = (AzaError){0};
    aza_clear(&identity);
    if (!account_open(dirs, &identity, &log, error)) {
      out->signed_out = error->problem == AZA_MISSING;
      break;
    }
    good = sync_round(dirs, identity.at, log, out, error);
    if (!out->anothers) break;
    account_forget_library(dirs);
  }
  aza_free(&identity);
  // Signed out in the aza app: this sign-in is over.
  if (out->signed_out) account_forget(dirs);
  return good;
}

static int command(const Dirs *dirs, const char *what, const char *name) {
  AzaBuf line = {0}, text = {0};
  AzaJsonOut json = {.buf = &line};
  AzaError error = {0};
  Outcome out = {0};
  bool good = true;
  aza_json_open(&json);
  if (strcmp(what, "signin-start") == 0) {
    good = account_begin(dirs, name ? name : "Kindle", &text, &error);
    if (good) {
      aza_json_key(&json, "qr");
      aza_json_put_str(&json, aza_all(&text));
    }
  } else if (strcmp(what, "signin-wait") == 0) {
    good = account_wait(dirs, &text, &error);
    if (good) {
      aza_json_key(&json, "identity");
      aza_json_put_str(&json, aza_all(&text));
    }
  } else if (strcmp(what, "status") == 0 || strcmp(what, "signout") == 0) {
    if (strcmp(what, "signout") == 0) {
      account_forget(dirs);
      account_forget_library(dirs);
    }
    aza_json_key(&json, "signedIn");
    aza_json_put_bool(&json, account_is_in(dirs));
  } else if (strcmp(what, "sync") == 0) {
    good = do_sync(dirs, &out, &error);
    if (good) {
      aza_json_key(&json, "downloaded");
      aza_json_put_int(&json, out.downloaded);
      aza_json_key(&json, "removed");
      aza_json_put_int(&json, out.removed);
      aza_json_key(&json, "waiting");
      aza_json_put_int(&json, out.waiting);
    }
  } else {
    good = aza_fail(&error, AZA_FAILED, "unknown command %s", what);
  }
  if (!good) {
    aza_json_key(&json, "error");
    aza_json_put_text(&json, error.message);
    aza_json_key(&json, "signedOut");
    aza_json_put_bool(&json, out.signed_out);
  }
  aza_json_close(&json);
  puts(line.at);
  aza_free(&line);
  aza_free(&text);
  return good ? 0 : 1;
}

// ---- against crengine

static void add_letters(AzaBuf *out, AzaStr text) {
  while (text.length) {
    uint32_t c = aza_take_char(&text);
    if (aza_is_alphanumeric(c)) aza_add_char(out, c);
  }
}

// XPointer -> CFI -> XPointer gives the same one, and the CFI's place holds the word. `said`: what it was turned into.
static const char *check_word(const Opened *o, AzaStr xp, AzaStr word, AzaBuf *said) {
  if (!o->both) return "NO TREE";
  const ReadMarkup *m = o->ours;
  ReadPosition at;
  if (!xp_resolve(o->both, xp, &at)) return "UNRESOLVED";
  AzaArena arena = {0};
  AzaBuf cfi = {0}, back = {0}, here = {0}, has = {0}, should = {0};
  ReadCfi read;
  read_cfi_point(&cfi, xp_part(xp), at, m);
  bool good = read_cfi(&arena, aza_all(&cfi), &read);
  if (good) {
    ReadPosition again = read_cfi_resolve(read.start, read.start_count, m);
    xp_write(&back, o->both, read.part, again);
    xp_text(&here, m, again, (int32_t)aza_count_chars(word));
    add_letters(&has, aza_all(&here));
    add_letters(&should, word);
    good = xp_same(aza_all(&back), xp) && aza_same(aza_all(&has), aza_all(&should));
  }
  aza_clear(said);
  aza_add_format(said, "\n      -> %s\n      -> %s\n      word %.*s here %s", cfi.at, back.at, AZA_ARG(word), here.at);
  aza_arena_free(&arena);
  aza_free(&cfi);
  aza_free(&back);
  aza_free(&here);
  aza_free(&has);
  aza_free(&should);
  return good ? NULL : "MISMATCH";
}

// Each of crengine's words, as `xpointer<TAB>word`, in the book's order.
static int check(const char *file, const char *words) {
  AzaError error = {0};
  AzaBuf all = {0}, said = {0};
  const ReadEpub *book = aza_read_file(&all, words, &error) ? read_epub(file, &error) : NULL;
  Opened o = {0};
  int32_t good = 0, bad = 0;
  for (AzaStr rest = aza_all(&all); book && rest.length;) {
    AzaStr word = aza_split(&rest, AZA_STR("\n")), xp = aza_split(&word, AZA_STR("\t"));
    int32_t part = xp_part(xp);
    if (!word.at || part < 0) continue;
    open_part(&o, book, part);
    aza_clear(&said);
    const char *wrong = check_word(&o, xp, word, &said);
    good += !wrong;
    bad += wrong != NULL;
    if (wrong && bad < 20) printf("%s %.*s%s\n", wrong, AZA_ARG(xp), said.at ? said.at : "");
  }
  if (book) printf("%d ok, %d bad, %d chapters\n", good, bad, book->part_count);
  else fprintf(stderr, "%s\n", error.message);
  close_part(&o);
  aza_snap_drop(book);
  aza_free(&all);
  aza_free(&said);
  return book && !bad ? 0 : 1;
}

int main(int count, char **words) {
  if (count == 4 && strcmp(words[1], "check") == 0) return check(words[2], words[3]);
  if (count >= 5) return command(&(Dirs){words[1], words[2], words[3]}, words[4], count > 5 ? words[5] : NULL);
  fprintf(stderr, "usage: readsync <state dir> <key dir> <books dir> signin-start|signin-wait|sync|status|signout\n");
  return 2;
}
