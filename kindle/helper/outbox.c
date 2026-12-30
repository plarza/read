#include "round.h"

#include <unistd.h>

#include "base/unicode.h"

// ---- what the Kindle did: outbox.json

enum { MOST_WORDS = 120 };              // characters of a bookmark's

typedef struct {
  enum { SET_PLACE, SET_FINISHED, SET_MARK, DELETE_MARK, MAKE_SHELF, SHELVE, UNSHELVE } kind;
  AzaStr book, id;                       // of the mark or the shelf
  AzaStr text;                           // or a shelf's name, or a place as it's kept
  const char *tint;
  AzaStr anchor;
  double progress;
  int64_t made, changed;                 // by the node's clock; by this one
  bool on, bookmark;
  Turn turn;
} Change;

typedef struct {
  const Library *library;
  Kept *kept;
  AzaArena arena;
  AZA_LIST(Change) changes;
  AZA_LIST(Shelf) shelves;               // made by this
  int64_t now, skew;
} Taking;

// Lua writes any number as a float when it likes.
static int64_t whole(const AzaJson *value, int64_t otherwise) {
  double n = aza_json_number(value, NAN);
  return n >= -0x1p53 && n <= 0x1p53 ? (int64_t)n : otherwise;
}

// A time by the Kindle's clock as the node's clock had it. Nothing was done later than now: the clock was set back since.
static int64_t by_node(const Taking *t, int64_t time) { return (time < t->now ? time : t->now) + t->skew; }

static void take_mark(Taking *t, const Book *book, const AzaJson *mark, bool bookmark) {
  AzaStr id = aza_json_str(aza_json_get(mark, "id"));
  if (!id.length) return;
  Change c = {.kind = SET_MARK, .book = book->id, .id = id, .bookmark = bookmark, .changed = whole(aza_json_get(mark, "changed"), t->now)};
  if (aza_json_true(aza_json_get(mark, "removed"))) {
    c.kind = DELETE_MARK;
    AZA_PUSH(&t->changes, c);
    return;
  }
  const Mark *was = find_mark(t->library, book->id, id);
  int64_t page = whole(aza_json_get(mark, "page"), 0);
  if (!aza_same(book->format, AZA_STR("pdf"))) {
    c.turn.from = aza_json_str(aza_json_get(mark, bookmark ? "xp" : "pos0"));
    if (!bookmark) c.turn.to = aza_json_str(aza_json_get(mark, "pos1"));
    c.turn.part = bookmark || c.turn.to.at ? xp_part(c.turn.from) : -1;
  } else if (bookmark && page > 0) {
    c.anchor = aza_put_format(&t->arena, "page:%lld", (long long)page - 1);
  }
  if (!c.anchor.at && was) c.anchor = was->anchor;   // unless it can be turned
  c.text = aza_json_str(aza_json_get(mark, "text"));
  if (!c.text.at) c.text = AZA_STR("");
  if (bookmark) {
    AzaStr rest = c.text;
    for (int i = 0; i < MOST_WORDS && rest.length; i++) aza_take_char(&rest);
    c.text = aza_upto(c.text, c.text.length - rest.length);
  }
  c.tint = bookmark ? "yellow" : tint_of(aza_json_str(aza_json_get(mark, "color")));
  c.progress = aza_json_number(aza_json_get(mark, "progress"), 0);
  c.made = was ? was->made : by_node(t, whole(aza_json_get(mark, "made"), t->now));
  AZA_PUSH(&t->changes, c);
}

static AzaStr new_uuid(AzaArena *arena) {
  uint8_t b[16];
  aza_random(b, sizeof b);
  b[6] = (b[6] & 0x0f) | 0x40;
  b[8] = (b[8] & 0x3f) | 0x80;
  return aza_put_format(arena, "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x", b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7], b[8], b[9], b[10], b[11], b[12], b[13],
                        b[14], b[15]);
}

static AzaStr shelf_called(const Taking *t, AzaStr name) {
  for (size_t i = 0; i < t->library->shelves.count; i++) if (aza_same(t->library->shelves.items[i].name, name)) return t->library->shelves.items[i].id;
  for (size_t i = 0; i < t->shelves.count; i++) if (aza_same(t->shelves.items[i].name, name)) return t->shelves.items[i].id;
  return AZA_NONE;
}

static void take_shelf(Taking *t, const Book *book, AzaStr name, bool on, int64_t time) {
  AzaStr shelf = shelf_called(t, name);
  if (!shelf.at) {
    if (!on) return;
    shelf = new_uuid(&t->arena);
    AZA_PUSH(&t->shelves, ((Shelf){name, shelf}));
    AZA_PUSH(&t->changes, ((Change){.kind = MAKE_SHELF, .id = shelf, .text = name, .made = by_node(t, time)}));
  }
  AZA_PUSH(&t->changes, ((Change){.kind = on ? SHELVE : UNSHELVE, .book = book->id, .id = shelf}));
}

static void take_place(Taking *t, const Book *book, const AzaJson *place) {
  Change c = {.kind = SET_PLACE, .book = book->id, .progress = aza_json_number(aza_json_get(place, "progress"), 0), .made = by_node(t, whole(aza_json_get(place, "time"), t->now))};
  int64_t page = whole(aza_json_get(place, "page"), 0);
  if (aza_same(book->format, AZA_STR("pdf"))) {
    if (page > 0) c.anchor = aza_put_format(&t->arena, "page:%lld", (long long)page - 1);
  } else {
    c.turn.from = aza_json_str(aza_json_get(place, "xp"));
    c.turn.part = xp_part(c.turn.from);
  }
  AZA_PUSH(&t->changes, c);
}

// What it becomes in the library, once its places are turned.
static void settle(Taking *t, Change *c) {
  if (c->turn.start.at) c->anchor = c->turn.start;
  if (c->kind != SET_PLACE || !c->anchor.at) return;
  AzaBuf json = {0};
  ReadPlace *known;
  int32_t first, count = places_of(t->library, c->book, &known, &first, &t->arena);
  double progress = c->progress < 0 ? 0 : c->progress > 1 ? 1 : c->progress;
  ReadPlace next = read_place_next(c->anchor, progress, AZA_NONE, c->made, known, count);
  read_place_json(&next, &json);
  c->text = aza_put_str(&t->arena, aza_all(&json));
  aza_free(&json);
}

static void take_book(Taking *t, const Dirs *dirs, const Book *book, const AzaJson *did) {
  size_t first = t->changes.count, count = 0;
  const AzaJson *place = aza_json_get(did, "place"), *finished = aza_json_get(did, "finished");
  if (aza_json_is(place, AZA_OBJECT)) take_place(t, book, place);
  if (aza_json_is(finished, AZA_OBJECT)) {
    AZA_PUSH(&t->changes, ((Change){.kind = SET_FINISHED, .book = book->id, .on = aza_json_true(aza_json_get(finished, "value")), .changed = whole(aza_json_get(finished, "time"), t->now)}));
  }
  AZA_EACH(mark, aza_json_get(did, "highlights")) take_mark(t, book, mark, false);
  AZA_EACH(mark, aza_json_get(did, "bookmarks")) take_mark(t, book, mark, true);
  AZA_EACH(shelf, aza_json_get(did, "shelves")) take_shelf(t, book, shelf->key, aza_json_true(aza_json_get(shelf, "value")), whole(aza_json_get(shelf, "time"), t->now));
  Turn **turns = AZA_PUTS(&t->arena, Turn *, t->changes.count - first + 1);
  for (size_t i = first; i < t->changes.count; i++) if (t->changes.items[i].turn.from.at && t->changes.items[i].turn.part >= 0) turns[count++] = &t->changes.items[i].turn;
  AzaStr name = path_of(t->kept, book->id);
  if (name.at) turn_all(aza_put_format(&t->arena, "%s/%s", dirs->books, name.at).at, turns, count, from_kindle, &t->arena);
  for (size_t i = first; i < t->changes.count; i++) settle(t, &t->changes.items[i]);
}

static bool write_changes(AzaTx *tx, void *context) {
  Taking *t = context;
#define TEXT(field, text) {field, aza_value_str(text)}
#define INT(field, n) {field, aza_value_int(n)}
  for (size_t i = 0; i < t->changes.count; i++) {
    const Change *c = &t->changes.items[i];
    switch (c->kind) {
      case SET_PLACE:
        if (c->anchor.at) aza_insert(tx, "places", aza_put_format(&t->arena, "%s/%s", c->book.at, t->library->device), &(AzaSet)TEXT("place", c->text), 1);
        break;
      case SET_FINISHED: aza_set(tx, "books", c->book, "finished", aza_value_int(c->on)); break;
      case SET_MARK: {
        const AzaSet fields[] = {TEXT("book", c->book),     TEXT("kind", c->bookmark ? AZA_STR("bookmark") : AZA_STR("highlight")), TEXT("anchor", c->anchor),
                                 TEXT("text", c->text),     {"progress", aza_value_real(c->progress)},                              INT("made", c->made),
                                 TEXT("tint", aza_str(c->tint))};
        if (c->anchor.at) aza_insert(tx, "marks", c->id, fields, c->bookmark ? 6 : 7);
        break;
      }
      case DELETE_MARK: aza_delete(tx, "marks", c->id); break;
      case MAKE_SHELF: aza_insert(tx, "shelves", c->id, (const AzaSet[]){TEXT("name", c->text), INT("made", c->made)}, 2); break;
      case SHELVE:
      case UNSHELVE: {
        AzaStr row = aza_put_format(&t->arena, "%s/%s", c->id.at, c->book.at);
        if (c->kind == SHELVE) aza_insert(tx, "shelved", row, (const AzaSet[]){TEXT("shelf", c->id), TEXT("book", c->book)}, 2);
        else aza_delete(tx, "shelved", row);
        break;
      }
    }
  }
#undef TEXT
#undef INT
  return aza_db_good(aza_tx_db(tx));
}

// What a write leaves in the store's log is on the flash itself once a later one is, so a power cut after the outbox is gone takes nothing back.
static bool touch(AzaDb *db, void *context) {
  (void)context;
  aza_sql(db, "UPDATE own SET value = value WHERE key = 'device'", "");
  return aza_db_good(db);
}

static void say_changes(Taking *t) {
  AzaBuf buf = {0};
  char key[PATH];
  for (size_t i = 0; i < t->changes.count; i++) {
    const Change *c = &t->changes.items[i];
    if (c->kind == SET_FINISHED) {
      snprintf(key, sizeof key, "finished/%s", c->book.at);
      say(t->kept, aza_str(key), c->book, c->on ? AZA_STR("true") : AZA_STR("false"), c->changed, false, false);
    } else if (c->kind == DELETE_MARK) {
      say(t->kept, c->id, c->book, AZA_STR(""), c->changed, true, c->bookmark);
    } else if (c->kind == SET_MARK && c->anchor.at) {
      say(t->kept, c->id, c->book, what_is_said(&buf, c->anchor, aza_str(c->tint), c->text), c->changed, false, c->bookmark);
    }
  }
  aza_free(&buf);
}

static bool take(AzaSync *sync, const Dirs *dirs, const char *path, Kept *kept, AzaError *error) {
  AzaBuf file = {0};
  if (!aza_read_file(&file, path, NULL)) return true;
  Library library;
  Taking t = {.library = &library, .kept = kept, .now = aza_now_ms(), .skew = kept_skew(kept)};
  bool good = library_read(sync, &library, error);
  if (good) {
    AZA_EACH(did, aza_json_get(aza_json_read(&t.arena, aza_all(&file), NULL), "books")) {
      const Book *book = find_book(&library, did->key);
      if (book) take_book(&t, dirs, book, did);
    }
    if (t.changes.count) {
      good = aza_sync_write(sync, write_changes, &t, error) && aza_write_durable(aza_sync_store(sync), touch, NULL, error);
      if (good) say_changes(&t);
    }
    good = good && kept_write(kept, dirs->state, error);
  }
  free(t.changes.items);
  free(t.shelves.items);
  aza_arena_free(&t.arena);
  library_free(&library);
  aza_free(&file);
  return good;
}

// The plugin's outbox, moved aside so that the plugin can start a new one, and dropped once it's in the library. One a run cut short left is taken first.
bool take_outbox(AzaSync *sync, const Dirs *dirs, Kept *kept, AzaError *error) {
  char fresh[PATH], taking[PATH];
  snprintf(fresh, sizeof fresh, "%s/outbox.json", dirs->state);
  snprintf(taking, sizeof taking, "%s/outbox.taking.json", dirs->state);
  if (!take(sync, dirs, taking, kept, error)) return false;
  if (rename(fresh, taking) == 0 && !take(sync, dirs, taking, kept, error)) return false;
  unlink(taking);
  return true;
}
