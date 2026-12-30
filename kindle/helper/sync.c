#include "round.h"

#include <errno.h>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

#include "book/cfi.h"

// How places are turned into KOReader's: with another number all of them are turned again, rather than taken from the last `library.json`.
enum { TURNED_BY = 1 };
enum { SIGNED_OUT = 403 };               // what the account says to a client that was
static const char ANOTHERS[] = "this data belongs to another account";   // the engine's words

// ---- for the plugin: library.json, every book on the Kindle as KOReader would name its places

typedef struct {
  AzaStr anchor, start, end;             // the CFI; XPointers, or none
  bool turned;                           // the book was there to turn it with, whatever came of it
  bool tried;
  Turn turn;
} Shown;

typedef struct {
  const Library *library;
  Kept *kept;
  int64_t now;                           // by this Kindle's clock
  AzaArena arena;
  AzaJsonOut json;
  const AzaJson *old;                    // the books as they were last told
  Said *gone;                            // marks removed elsewhere, by book
  size_t gone_count;
  AzaBuf buf;
} Telling;

// When what's said of a thing last changed: always later than what the plugin has when it's new.
static int64_t changed(Telling *t, AzaStr key, AzaStr book, AzaStr what, bool bookmark) {
  bool new;
  Said *s = said_of(t->kept, key, &new);
  bool same = aza_same(s->what, what);
  if (new || !same || s->gone) {
    int64_t after = new || t->now > s->changed ? t->now : s->changed + 1;
    say(t->kept, key, book, what, after, false, bookmark);
  }
  s->bookmark = bookmark;
  return s->changed;
}

static int by_book(const void *a, const void *b) {
  const Said *x = a, *y = b;
  int by = aza_compare(x->book, y->book);
  return by ? by : aza_compare(x->key, y->key);
}

static int by_text(const void *a, const void *b) { return aza_compare(*(const AzaStr *)a, *(const AzaStr *)b); }

static void find_gone(Telling *t) {
  const Library *l = t->library;
  Kept *kept = t->kept;
  AzaStr *here = AZA_PUTS(&t->arena, AzaStr, l->marks.count + 1);
  for (size_t i = 0; i < l->marks.count; i++) here[i] = l->marks.items[i].id;
  qsort(here, l->marks.count, sizeof *here, by_text);
  t->gone = AZA_PUTS(&t->arena, Said, kept->said.count + 1);
  for (size_t i = 0; i < kept->said.count; i++) {
    Said *s = &kept->said.items[i];
    if (memchr(s->key.at, '/', s->key.length) || bsearch(&s->key, here, l->marks.count, sizeof *here, by_text)) continue;
    if (!s->gone) s->changed = t->now > s->changed ? t->now : s->changed + 1;
    s->gone = true;
    t->gone[t->gone_count++] = *s;
  }
  qsort(t->gone, t->gone_count, sizeof *t->gone, by_book);
}

// What was told of the same anchor the last time.
static void remember(Shown *s, const AzaJson *was, bool range) {
  AzaStr anchor = aza_json_str(aza_json_get(was, "anchor"));
  if (!anchor.at || !aza_same(anchor, s->anchor)) return;
  s->start = aza_json_str(aza_json_get(was, range ? "pos0" : "xp"));
  s->end = aza_json_str(aza_json_get(was, "pos1"));
  s->turned = true;
}

// Both are in the order of their IDs, so `list` only goes on.
static const AzaJson *next_with_id(const AzaJson **list, AzaStr id) {
  int by = -1;
  while (*list && (by = aza_compare(aza_json_str(aza_json_get(*list, "id")), id)) < 0) *list = (*list)->next;
  return *list && by == 0 ? *list : NULL;
}

static void tell_page(Telling *t, const Book *book, AzaStr anchor) {   // of a PDF, from 1
  AzaStr rest = aza_from(anchor, 5);
  int64_t page;
  if (!aza_same(book->format, AZA_STR("pdf")) || !aza_starts(anchor, AZA_STR("page:")) || !aza_int(aza_split(&rest, AZA_STR(":")), &page) || page == INT64_MAX) return;
  aza_json_key(&t->json, "page");
  aza_json_put_int(&t->json, page + 1);
}

static void put(Telling *t, const char *key, AzaStr text) {   // left out when there's none: KOReader's JSON reads null as something
  if (!text.at) return;
  aza_json_key(&t->json, key);
  aza_json_put_str(&t->json, text);
}

static void tell_head(Telling *t, int64_t when, AzaStr id, int64_t made) {
  aza_json_key(&t->json, "changed");
  aza_json_put_int(&t->json, when);
  put(t, "id", id);
  aza_json_key(&t->json, "made");
  aza_json_put_int(&t->json, made);
}

static void tell_tail(Telling *t, double progress, bool removed, AzaStr text) {
  aza_json_key(&t->json, "progress");
  aza_json_put_double(&t->json, progress);
  aza_json_key(&t->json, "removed");
  aza_json_put_bool(&t->json, removed);
  put(t, "text", text.at ? text : AZA_STR(""));
}

// A list of marks, and after them those that are no more. `gone`: from which on they're this book's.
static void tell_marks(Telling *t, const Book *book, const Mark *marks, const Shown *shown, size_t count, bool bookmarks, size_t gone) {
  aza_json_key(&t->json, bookmarks ? "bookmarks" : "highlights");
  aza_json_open_list(&t->json);
  for (size_t i = 0; i < count; i++) {
    const Mark *m = &marks[i];
    const Shown *s = &shown[i];
    if (m->bookmark != bookmarks) continue;
    int64_t when = changed(t, m->id, book->id, what_is_said(&t->buf, m->anchor, m->tint, m->text), m->bookmark);
    aza_json_open(&t->json);
    if (s->turned) put(t, "anchor", s->anchor);
    if (!bookmarks) put(t, "color", aza_str(colour_of(m->tint)));
    tell_head(t, when, m->id, m->made);
    if (bookmarks) tell_page(t, book, s->anchor);
    if (!bookmarks) put(t, "pos0", s->start);
    if (!bookmarks) put(t, "pos1", s->end);
    tell_tail(t, m->progress, false, m->text);
    if (bookmarks) put(t, "xp", s->start);
    aza_json_close(&t->json);
  }
  for (size_t i = gone; i < t->gone_count && aza_same(t->gone[i].book, book->id); i++) {
    if (t->gone[i].bookmark != bookmarks) continue;
    aza_json_open(&t->json);
    tell_head(t, t->gone[i].changed, t->gone[i].key, t->gone[i].changed);
    tell_tail(t, 0, true, AZA_NONE);
    aza_json_close(&t->json);
  }
  aza_json_close_list(&t->json);
}

static bool is_on(const Library *l, AzaStr shelf, AzaStr book) {
  for (size_t i = 0; i < l->shelved.count; i++) if (aza_same(l->shelved.items[i].shelf, shelf) && aza_same(l->shelved.items[i].book, book)) return true;
  return false;
}

static void tell_shelves(Telling *t, const Book *book) {
  const Library *l = t->library;
  aza_json_key(&t->json, "shelves");
  aza_json_open(&t->json);
  for (size_t i = 0; i < l->shelves.count;) {
    AzaStr name = l->shelves.items[i].name;
    bool on = false;
    for (; i < l->shelves.count && aza_same(l->shelves.items[i].name, name); i++) on = on || is_on(l, l->shelves.items[i].id, book->id);   // two of one name are one collection
    aza_json_key_str(&t->json, name);
    aza_json_open(&t->json);
    aza_json_key(&t->json, "value");
    aza_json_put_bool(&t->json, on);
    aza_json_close(&t->json);
  }
  aza_json_close(&t->json);
}

static void turn_shown(Telling *t, const Book *book, const char *file, Shown *shown, size_t count) {
  Turn **turns = AZA_PUTS(&t->arena, Turn *, count + 1);
  size_t some = 0;
  if (!aza_same(book->format, AZA_STR("epub"))) return;
  for (size_t i = 0; i < count; i++) {
    Shown *s = &shown[i];
    if (s->turned || !s->anchor.length) continue;
    s->turn = (Turn){.from = s->anchor, .part = read_cfi_part(s->anchor)};
    s->tried = true;
    turns[some++] = &s->turn;
  }
  if (!turn_all(file, turns, some, to_kindle, &t->arena)) return;
  for (size_t i = 0; i < count; i++) {
    if (!shown[i].tried) continue;
    shown[i].turned = true;
    shown[i].start = shown[i].turn.start;
    shown[i].end = shown[i].turn.end;
  }
}

static void tell_book(Telling *t, const Dirs *dirs, const Book *book, AzaStr name, const AzaJson *old, const Mark *marks, size_t count, size_t gone) {
  AzaJsonOut *json = &t->json;
  AzaStr file = aza_put_format(&t->arena, "%s/%.*s", dirs->books, AZA_ARG(name));
  Shown *shown = AZA_PUTS(&t->arena, Shown, count + 1), *here = &shown[count];
  const AzaJson *lists[2];
  for (int k = 0; k < 2; k++) {
    const AzaJson *list = aza_json_get(old, k ? "bookmarks" : "highlights");
    lists[k] = list ? list->first : NULL;
  }
  for (size_t i = 0; i < count; i++) {
    shown[i].anchor = marks[i].anchor;
    remember(&shown[i], next_with_id(&lists[marks[i].bookmark], marks[i].id), !marks[i].bookmark);
  }
  // Only another device's place: KOReader knows its own.
  ReadPlace *places;
  int32_t first, known = places_of(t->library, book->id, &places, &first, &t->arena), stands = read_place_shown(places, known);
  const ReadPlace *place = stands >= 0 && !aza_same(t->library->places.items[first + stands].device, aza_str(t->library->device)) ? &places[stands] : NULL;
  if (place) {
    here->anchor = place->anchor;
    remember(here, aza_json_get(old, "place"), false);
  }
  turn_shown(t, book, file.at, shown, count + (place != NULL));

  char key[PATH];
  aza_json_key_str(json, book->id);
  aza_json_open(json);
  put(t, "author", book->author);
  tell_marks(t, book, marks, shown, count, true, gone);
  aza_json_key(json, "finished");
  aza_json_open(json);
  snprintf(key, sizeof key, "finished/%s", book->id.at);
  aza_json_key(json, "time");
  aza_json_put_int(json, changed(t, aza_str(key), book->id, book->finished ? AZA_STR("true") : AZA_STR("false"), false));
  aza_json_key(json, "value");
  aza_json_put_bool(json, book->finished);
  aza_json_close(json);
  put(t, "format", book->format);
  tell_marks(t, book, marks, shown, count, false, gone);
  put(t, "path", file);
  if (place) {
    aza_json_key(json, "place");
    aza_json_open(json);
    if (here->turned) put(t, "anchor", here->anchor);
    tell_page(t, book, here->anchor);
    aza_json_key(json, "progress");
    aza_json_put_double(json, place->progress);
    snprintf(key, sizeof key, "place/%s", book->id.at);
    aza_clear(&t->buf);
    aza_add_format(&t->buf, "%lld ", (long long)place->at);
    aza_add(&t->buf, place->anchor);
    aza_json_key(json, "time");
    aza_json_put_int(json, changed(t, aza_str(key), book->id, aza_all(&t->buf), false));
    put(t, "xp", here->start);
    aza_json_close(json);
  }
  tell_shelves(t, book);
  put(t, "title", book->title);
  aza_json_close(json);
}

// Most rounds bring nothing: then the time alone is written over, in its place.
static bool write_time(const char *path, AzaStr old, AzaStr new) {
  static const char mark[] = "\"synced\":";
  size_t digits = 0;
  while (digits + 1 < new.length && new.at[new.length - 2 - digits] >= '0' && new.at[new.length - 2 - digits] <= '9') digits++;
  size_t head = new.length - 1 - digits;
  if (old.length != new.length || head < sizeof mark || memcmp(old.at, new.at, head) != 0 || old.at[old.length - 1] != '}') return false;
  int file = open(path, O_WRONLY | O_CLOEXEC);
  bool good = file >= 0 && pwrite(file, new.at + head, digits, (off_t)head) == (ssize_t)digits;
  if (file >= 0) close(file);
  return good;
}

static bool tell_all(AzaSync *sync, const Dirs *dirs, Kept *kept, AzaError *error) {
  Library l;
  Telling t = {.library = &l, .kept = kept, .now = aza_now_ms()};
  AzaBuf before = {0}, out = {0};
  char path[PATH];
  snprintf(path, sizeof path, "%s/library.json", dirs->state);
  bool good = library_read(sync, &l, error);
  if (good) {
    const AzaJson *old = aza_read_file(&before, path, NULL) ? aza_json_read(&t.arena, aza_all(&before), NULL) : NULL;
    const AzaJson *was = aza_json_int(aza_json_get(old, "by"), 0) == TURNED_BY ? aza_json_get(old, "books") : NULL;
    was = was ? was->first : NULL;
    find_gone(&t);
    t.json.buf = &out;
    aza_json_open(&t.json);
    aza_json_key(&t.json, "books");
    aza_json_open(&t.json);
    size_t mark = 0, gone = 0;
    for (size_t i = 0; i < l.books.count; i++) {
      const Book *book = &l.books.items[i];
      AzaStr name = path_of(kept, book->id);
      size_t first;
      while (mark < l.marks.count && aza_compare(l.marks.items[mark].book, book->id) < 0) mark++;
      for (first = mark; mark < l.marks.count && aza_same(l.marks.items[mark].book, book->id); mark++) {}
      while (gone < t.gone_count && aza_compare(t.gone[gone].book, book->id) < 0) gone++;
      while (was && aza_compare(was->key, book->id) < 0) was = was->next;
      if (name.at) tell_book(&t, dirs, book, name, was && aza_same(was->key, book->id) ? was : NULL, &l.marks.items[first], mark - first, gone);
    }
    aza_json_close(&t.json);
    aza_json_key(&t.json, "by");
    aza_json_put_int(&t.json, TURNED_BY);
    aza_json_key(&t.json, "shelves");
    aza_json_open_list(&t.json);
    for (size_t i = 0; i < l.shelves.count; i++) if (!i || !aza_same(l.shelves.items[i - 1].name, l.shelves.items[i].name)) aza_json_put_str(&t.json, l.shelves.items[i].name);
    aza_json_close_list(&t.json);
    aza_json_key(&t.json, "synced");
    aza_json_put_int(&t.json, t.now);
    aza_json_close(&t.json);
    good = write_time(path, aza_all(&before), aza_all(&out)) || keep_file(dirs->state, "library.json", aza_all(&out), error);
  }
  aza_free(&before);
  aza_free(&out);
  aza_free(&t.buf);
  aza_arena_free(&t.arena);
  library_free(&l);
  return good;
}

// ---- the round

static bool do_round(const Dirs *dirs, const char *identity, AzaLog log, Outcome *out, AzaError *error) {
  char folder[PATH];
  snprintf(folder, sizeof folder, "%s/library", dirs->state);
  AzaSync *sync = read_data_open(folder, AZA_FETCH_ON_DEMAND);   // no covers: KOReader makes its own
  Kept kept = {0};
  AzaError why = {0};
  bool good = aza_sync_ready(sync, error);
  if (good) {
    kept_read(&kept, dirs->state);
    good = take_outbox(sync, dirs, &kept, error);
  }
  if (!good) {
    if (log.free) log.free(log.context);
  } else {
    // Connected for as long as the records and then the books take.
    aza_sync_follow(sync, identity, log, NULL, NULL);
    good = aza_sync_flush(sync, NULL, &why);
    if (good) {
      keep_skew(&kept, (int64_t)log.now(log.context) - aza_now_ms());
      good = bring_books(sync, dirs, &kept, out, &why);
    }
    out->signed_out = !good && why.problem == AZA_REFUSED && why.status == SIGNED_OUT;
    out->anothers = !good && strcmp(aza_sync_status(sync).problem, ANOTHERS) == 0;
    aza_sync_stop(sync);
    // Without a network, the plugin still gets what's known here.
    good = (out->anothers || (tell_all(sync, dirs, &kept, error) && kept_write(&kept, dirs->state, error))) && (good || aza_failed_with(error, why));
  }
  kept_free(&kept);
  aza_sync_close(sync);
  return good;
}

bool sync_round(const Dirs *dirs, const char *identity, AzaLog log, Outcome *out, AzaError *error) {
  *out = (Outcome){0};
  char lock[PATH];
  // One at a time: KOReader's file browser and its reader each ask for themselves.
  snprintf(lock, sizeof lock, "%s/lock", dirs->state);
  int file = aza_make_folders(dirs->state, error) && aza_make_folders(dirs->books, error) ? open(lock, O_WRONLY | O_CREAT | O_CLOEXEC, 0600) : -1;
  while (file >= 0 && flock(file, LOCK_EX) != 0 && errno == EINTR) {}
  bool good = do_round(dirs, identity, log, out, error);
  if (file >= 0) close(file);
  return good;
}
