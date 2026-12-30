#include "round.h"

#include "base/snap.h"

// ---- what the library holds

void library_free(Library *l) {
  free(l->books.items);
  free(l->marks.items);
  free(l->places.items);
  free(l->shelves.items);
  free(l->shelved.items);
  aza_arena_free(&l->arena);
}

static bool read_rows(AzaDb *db, void *context) {
  Library *l = context;
  AzaArena *in = &l->arena;
#define TEXT(column) aza_put_str(in, aza_col_str(q, column))
  AzaQuery *q = aza_query(db, "SELECT id, ifnull(format, 'epub'), ifnull(title, ''), ifnull(author, ''), ifnull(finished, 0), ifnull(size, 0), ifnull(added, 0) FROM books ORDER BY id", "");
  while (aza_next(q)) AZA_PUSH(&l->books, ((Book){TEXT(0), TEXT(1), TEXT(2), TEXT(3), aza_col_int(q, 4) != 0, aza_col_int(q, 5), aza_col_int(q, 6)}));
  q = aza_query(db, "SELECT ifnull(book, ''), id, ifnull(anchor, ''), ifnull(text, ''), ifnull(tint, 'yellow'), ifnull(progress, 0.0), ifnull(made, 0), ifnull(kind = 'bookmark', 0) "
                    "FROM marks ORDER BY ifnull(book, ''), id", "");
  while (aza_next(q)) AZA_PUSH(&l->marks, ((Mark){TEXT(0), TEXT(1), TEXT(2), TEXT(3), TEXT(4), aza_col_double(q, 5), aza_col_int(q, 6), aza_col_int(q, 7) != 0}));
  q = aza_query(db, "SELECT id, place FROM places ORDER BY id", "");
  while (aza_next(q)) {
    AzaStr device = TEXT(0), book = aza_split(&device, AZA_STR("/"));
    Placed one = {.book = book, .device = device};
    if (device.at && read_place(in, aza_col_str(q, 1), &one.at)) AZA_PUSH(&l->places, one);
  }
  q = aza_query(db, "SELECT ifnull(name, ''), id FROM shelves ORDER BY ifnull(name, ''), made, id", "");
  while (aza_next(q)) AZA_PUSH(&l->shelves, ((Shelf){TEXT(0), TEXT(1)}));
  q = aza_query(db, "SELECT ifnull(shelf, ''), ifnull(book, '') FROM shelved", "");
  while (aza_next(q)) AZA_PUSH(&l->shelved, ((Shelved){TEXT(0), TEXT(1)}));
#undef TEXT
  return aza_db_good(db);
}

bool library_read(AzaSync *sync, Library *l, AzaError *error) {
  *l = (Library){0};
  return read_data_device(sync, l->device, error) && aza_read(aza_sync_store(sync), NULL, read_rows, l, error);
}

const Book *find_book(const Library *l, AzaStr id) {
  int32_t at;
  READ_PARTITION(at, l->books.count, k, aza_compare(l->books.items[k].id, id) < 0);
  return at < (int32_t)l->books.count && aza_same(l->books.items[at].id, id) ? &l->books.items[at] : NULL;
}

const Mark *find_mark(const Library *l, AzaStr book, AzaStr id) {
  int32_t at;
  READ_PARTITION(at, l->marks.count, k, ({ int by = aza_compare(l->marks.items[k].book, book); by < 0 || (by == 0 && aza_compare(l->marks.items[k].id, id) < 0); }));
  const Mark *m = &l->marks.items[at];
  return at < (int32_t)l->marks.count && aza_same(m->book, book) && aza_same(m->id, id) ? m : NULL;
}

int32_t places_of(const Library *l, AzaStr book, ReadPlace **out, int32_t *first, AzaArena *arena) {
  int32_t count = 0;
  READ_PARTITION(*first, l->places.count, k, aza_compare(l->places.items[k].book, book) < 0);
  while ((size_t)(*first + count) < l->places.count && aza_same(l->places.items[*first + count].book, book)) count++;
  *out = AZA_PUTS(arena, ReadPlace, (size_t)count + 1);
  for (int32_t i = 0; i < count; i++) (*out)[i] = l->places.items[*first + i].at;
  return count;
}

// ---- what only this Kindle knows: kindle.json

static int32_t path_at(const Kept *kept, AzaStr id, bool *there) {
  int32_t at;
  READ_PARTITION(at, kept->paths.count, k, aza_compare(kept->paths.items[k].id, id) < 0);
  *there = at < (int32_t)kept->paths.count && aza_same(kept->paths.items[at].id, id);
  return at;
}

AzaStr path_of(const Kept *kept, AzaStr id) {
  bool there;
  int32_t at = path_at(kept, id, &there);
  return there ? kept->paths.items[at].name : AZA_NONE;
}

void set_path(Kept *kept, AzaStr id, AzaStr name) {
  bool there;
  int32_t at = path_at(kept, id, &there);
  if (!there) {
    AZA_PUSH(&kept->paths, (Path){0});
    memmove(&kept->paths.items[at + 1], &kept->paths.items[at], (kept->paths.count - 1 - (size_t)at) * sizeof(Path));
    kept->paths.items[at].id = aza_put_str(&kept->arena, id);
  }
  kept->paths.items[at].name = aza_put_str(&kept->arena, name);
}

Said *said_of(Kept *kept, AzaStr key, bool *new) {
  int32_t at;
  READ_PARTITION(at, kept->said.count, k, aza_compare(kept->said.items[k].key, key) < 0);
  *new = at == (int32_t)kept->said.count || !aza_same(kept->said.items[at].key, key);
  if (*new) {
    AZA_PUSH(&kept->said, (Said){0});
    memmove(&kept->said.items[at + 1], &kept->said.items[at], (kept->said.count - 1 - (size_t)at) * sizeof(Said));
    kept->said.items[at] = (Said){.key = aza_put_str(&kept->arena, key), .what = AZA_STR("")};
  }
  return &kept->said.items[at];
}

void say(Kept *kept, AzaStr key, AzaStr book, AzaStr what, int64_t changed, bool gone, bool bookmark) {
  bool new;
  Said *s = said_of(kept, key, &new);
  *s = (Said){s->key, aza_put_str(&kept->arena, book), aza_put_str(&kept->arena, what), changed, gone, bookmark};
}

void kept_read(Kept *kept, const char *folder) {
  char path[PATH];
  snprintf(path, sizeof path, "%s/kindle.json", folder);
  if (!aza_read_file(&kept->file, path, NULL)) return;
  const AzaJson *all = aza_json_read(&kept->arena, aza_all(&kept->file), NULL);
  AZA_EACH(one, aza_json_get(all, "paths")) if (aza_json_str(one).at) set_path(kept, one->key, one->text);
  AZA_EACH(one, aza_json_get(all, "said")) {
    say(kept, one->key, aza_json_str(aza_json_get(one, "book")), aza_json_str(aza_json_get(one, "what")), aza_json_int(aza_json_get(one, "changed"), 0),
        aza_json_true(aza_json_get(one, "gone")), aza_json_true(aza_json_get(one, "bookmark")));
  }
  kept->skew = aza_json_int(aza_json_get(all, "skew"), 0);
  kept->boot = aza_json_int(aza_json_get(all, "boot"), 0);
}

static bool near(int64_t a, int64_t b) { return a - b < WRONG_CLOCK && b - a < WRONG_CLOCK; }

static int64_t boot_now(void) { return aza_now_ms() - (int64_t)aza_ticks_ms(); }

int64_t kept_skew(const Kept *kept) { return near(boot_now(), kept->boot) ? kept->skew : 0; }

void keep_skew(Kept *kept, int64_t skew) {
  int64_t boot = boot_now();
  if (near(skew, 0)) skew = boot = 0;
  if (skew && near(skew, kept->skew) && near(boot, kept->boot)) return;
  kept->skew = skew;
  kept->boot = boot;
}

static void put_text(AzaJsonOut *json, const char *key, AzaStr text) {
  aza_json_key(json, key);
  aza_json_put_str(json, text.at ? text : AZA_STR(""));
}
static void put_int(AzaJsonOut *json, const char *key, int64_t n) {
  aza_json_key(json, key);
  aza_json_put_int(json, n);
}
static void put_bool(AzaJsonOut *json, const char *key, bool on) {
  aza_json_key(json, key);
  aza_json_put_bool(json, on);
}

bool kept_write(Kept *kept, const char *folder, AzaError *error) {
  AzaBuf buf = {0};
  AzaJsonOut json = {.buf = &buf};
  aza_json_open(&json);
  aza_json_key(&json, "paths");
  aza_json_open(&json);
  for (size_t i = 0; i < kept->paths.count; i++) {
    aza_json_key_str(&json, kept->paths.items[i].id);
    aza_json_put_str(&json, kept->paths.items[i].name);
  }
  aza_json_close(&json);
  aza_json_key(&json, "said");
  aza_json_open(&json);
  for (size_t i = 0; i < kept->said.count; i++) {
    const Said *s = &kept->said.items[i];
    aza_json_key_str(&json, s->key);
    aza_json_open(&json);
    put_text(&json, "book", s->book);
    put_text(&json, "what", s->what);
    put_int(&json, "changed", s->changed);
    put_bool(&json, "gone", s->gone);
    put_bool(&json, "bookmark", s->bookmark);
    aza_json_close(&json);
  }
  aza_json_close(&json);
  if (kept->skew) {
    put_int(&json, "skew", kept->skew);
    put_int(&json, "boot", kept->boot);
  }
  aza_json_close(&json);
  bool good = aza_same(aza_all(&buf), aza_all(&kept->file)) || keep_file(folder, "kindle.json", aza_all(&buf), error);
  if (good) {
    aza_free(&kept->file);
    kept->file = buf;
  } else {
    aza_free(&buf);
  }
  return good;
}

void kept_free(Kept *kept) {
  free(kept->paths.items);
  free(kept->said.items);
  aza_free(&kept->file);
  aza_arena_free(&kept->arena);
}

AzaStr what_is_said(AzaBuf *buf, AzaStr anchor, AzaStr tint, AzaStr text) {
  aza_clear(buf);
  aza_add_format(buf, "%.*s\n%.*s\n", AZA_ARG(anchor), AZA_ARG(tint));
  aza_add(buf, text);
  return aza_all(buf);
}

// ---- places turned

static int by_part(const void *a, const void *b) {
  int32_t x = (*(Turn *const *)a)->part, y = (*(Turn *const *)b)->part;
  return (x > y) - (x < y);
}

void to_kindle(Turn *t, const ReadMarkup *m, const XpPart *p, AzaArena *arena) {
  AzaArena own = {0};
  AzaBuf buf = {0};
  ReadCfi cfi;
  if (read_cfi(&own, t->from, &cfi)) {
    ReadPosition start = read_cfi_resolve(cfi.start, cfi.start_count, m);
    xp_write(&buf, p, t->part, start);
    t->start = t->end = aza_put_str(arena, aza_all(&buf));
    if (cfi.end) {
      aza_clear(&buf);
      xp_write(&buf, p, t->part, read_cfi_resolve(cfi.end, cfi.end_count, m));
      t->end = aza_put_str(arena, aza_all(&buf));
    }
  }
  aza_free(&buf);
  aza_arena_free(&own);
}

void from_kindle(Turn *t, const ReadMarkup *m, const XpPart *p, AzaArena *arena) {
  AzaBuf buf = {0};
  ReadPosition start, end;
  if (!xp_resolve(p, t->from, &start) || (t->to.at && (xp_part(t->to) != t->part || !xp_resolve(p, t->to, &end)))) return;
  if (t->to.at) read_cfi_range(&buf, t->part, start, end, m);
  else read_cfi_point(&buf, t->part, start, m);
  t->start = aza_put_str(arena, aza_all(&buf));
  aza_free(&buf);
}

bool open_part(Opened *o, const ReadEpub *book, int32_t part) {
  if (o->both && o->part == part) return true;
  close_part(o);
  o->part = part;
  if (part < 0 || part >= book->part_count || !(o->ours = read_epub_markup(book, part))) return false;
  AzaBuf bytes = {0};
  if (read_epub_file(book, book->parts[part].path, SIZE_MAX, &bytes)) o->theirs = read_as_theirs(aza_all(&bytes), book->names);
  aza_free(&bytes);
  o->both = xp_open(o->ours, o->theirs);
  return true;
}

void close_part(Opened *o) {
  xp_close(o->both);
  aza_snap_drop(o->ours);
  aza_snap_drop(o->theirs);
  *o = (Opened){0};
}

bool turn_all(const char *file, Turn **turns, size_t count, void (*turn)(Turn *t, const ReadMarkup *m, const XpPart *p, AzaArena *arena), AzaArena *arena) {
  if (!count) return true;
  const ReadEpub *book = read_epub(file, NULL);
  if (!book) return false;
  qsort(turns, count, sizeof *turns, by_part);
  Opened o = {0};
  for (size_t i = 0; i < count; i++) if (open_part(&o, book, turns[i]->part)) turn(turns[i], o.ours, o.both, arena);
  close_part(&o);
  aza_snap_drop(book);
  return true;
}

typedef struct { const char *koreader, *read; } Colour;
static const Colour COLOURS[] = {{"yellow", "yellow"}, {"green", "green"}, {"blue", "blue"}, {"red", "pink"}, {"purple", "purple"}, {"olive", "green"}, {"cyan", "blue"}, {"orange", "pink"}};

const char *colour_of(AzaStr tint) {
  for (size_t i = 0; i < 5; i++) if (aza_same(tint, aza_str(COLOURS[i].read))) return COLOURS[i].koreader;
  return "yellow";
}

const char *tint_of(AzaStr colour) {
  for (size_t i = 0; i < sizeof COLOURS / sizeof *COLOURS; i++) if (aza_same(colour, aza_str(COLOURS[i].koreader))) return COLOURS[i].read;
  return "yellow";
}

