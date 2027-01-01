// The store, read into memory, and what was done here, in memory and in the store. As Shared/Core/Records.swift, but only the rows that were touched.
#include "library_inside.h"

const char *const row_tables[5] = {"books", "places", "marks", "shelved", "shelves"};
enum { BOOKS, PLACES, MARKS, SHELVED, SHELVES };
enum { MOST_BOOKS = 1024 };                                     // touched at once: beyond that it all is read again

// ---- which book a row was about

static uint64_t row_key(int table, int64_t row) { return ((uint64_t)row << 3 | (uint64_t)table) + 1; }
static size_t row_spot(const Rows *map, uint64_t key) {
  size_t at = (size_t)(key * 0x9e3779b97f4a7c15 >> 20) & (map->room - 1);
  while (map->keys[at] && map->keys[at] != key) at = (at + 1) & (map->room - 1);
  return at;
}

static void row_put(Rows *map, uint64_t key, const Kept *book) {
  if (map->count * 2 >= map->room) {
    Rows old = *map;
    map->room = old.room ? old.room * 2 : 256;
    map->keys = AZA_ARRAY(uint64_t, map->room);
    map->books = AZA_ARRAY(const Kept *, map->room);
    for (size_t i = 0; i < old.room; i++) {
      if (!old.keys[i]) continue;
      size_t at = row_spot(map, old.keys[i]);
      map->keys[at] = old.keys[i];
      map->books[at] = old.books[i];
    }
    free(old.keys);
    free(old.books);
  }
  size_t at = row_spot(map, key);
  map->count += !map->keys[at];
  map->keys[at] = key;
  map->books[at] = book;
}

static const char *row_book(const Rows *map, uint64_t key) {
  if (!map->room) return NULL;
  size_t at = row_spot(map, key);
  return map->keys[at] ? map->books[at]->id : NULL;
}

void rows_note(Rows *map, const Look *look, const Kept *const *books) {
  for (int32_t i = 0; i < look->row_count; i++) row_put(map, row_key(look->rows[i].table, look->rows[i].row), books[look->rows[i].book]);
}

void rows_free(Rows *map) {
  free(map->keys);
  free(map->books);
  *map = (Rows){0};
}

void look_free(Look *look) {
  aza_arena_free(&look->arena);
  *look = (Look){0};
}

// ---- reading

#define PUSH(arena, items, count, room, value)                                                           \
  do {                                                                                                   \
    if ((count) == (room)) {                                                                             \
      typeof(items) more_ = aza_put(arena, aza_times((size_t)((room) = (room) ? (room) * 2 : 4), sizeof *(items))); \
      if (count) memcpy(more_, items, (size_t)(count) * sizeof *(items));                                \
      (items) = more_;                                                                                   \
    }                                                                                                    \
    (items)[(count)++] = (value);                                                                        \
  } while (0)

static const char *col_text(Look *look, AzaQuery *q, int column) { return aza_put_text(&look->arena, aza_col_str(q, column)); }
static const char *col_some(Look *look, AzaQuery *q, int column) {
  const char *text = col_text(look, q, column);
  return text ? text : "";
}

static void take_row(Look *look, int table, AzaQuery *q, int32_t book) {
  FoundRow row = {(uint8_t)table, aza_col_int(q, 0), book};
  PUSH(&look->arena, look->rows, look->row_count, look->row_room, row);
}

static void take_book(Look *look, AzaQuery *q, Found *f) {
  AzaStr format = aza_col_str(q, 2);
  f->there = true;
  f->book = (FoundBook){.id = f->book.id, .format = aza_same(format, AZA_STR("pdf")) ? READ_PDF_FILE : READ_EPUB_FILE, .size = aza_col_int(q, 3), .added = aza_col_int(q, 4),
                        .d = {.title = col_some(look, q, 5), .author = col_some(look, q, 6), .language = col_text(look, q, 7), .cover = col_text(look, q, 9)},
                        .finished = aza_col_int(q, 8) != 0};
}

static void take_place(Look *look, AzaQuery *q, Found *f) {
  Where w = {0};
  AzaStr id = aza_col_str(q, 1);
  ptrdiff_t slash = aza_find(id, AZA_STR("/"));
  if (slash < 0 || !read_place(&look->arena, aza_col_str(q, 2), &w.place)) return;
  snprintf(w.device, sizeof w.device, "%.*s", AZA_ARG(aza_from(id, (size_t)slash + 1)));
  if (!(w.place.progress >= 0)) w.place.progress = 0;
  if (w.place.progress > 1) w.place.progress = 1;
  PUSH(&look->arena, f->places, f->place_count, f->place_room, w);
}

static const char *const TINTS[READ_TINTS] = {"yellow", "green", "blue", "pink", "purple"};

static void take_mark(Look *look, AzaQuery *q, Found *f) {
  AzaStr kind = aza_col_str(q, 3), tint = aza_col_str(q, 6);
  ReadMarked mark = {.id = col_some(look, q, 1), .anchor = aza_str(col_some(look, q, 4)), .text = aza_str(col_some(look, q, 5)),
                     .progress = aza_col_double(q, 7), .made = aza_col_int(q, 8)};
  for (int t = 0; t < READ_TINTS; t++) if (aza_same(tint, aza_str(TINTS[t]))) mark.tint = (ReadTint)t;
  if (aza_same(kind, AZA_STR("highlight"))) PUSH(&look->arena, f->highlights, f->highlight_count, f->highlight_room, mark);
  else if (aza_same(kind, AZA_STR("bookmark"))) PUSH(&look->arena, f->bookmarks, f->bookmark_count, f->bookmark_room, mark);
}

static void take_shelved(Look *look, AzaQuery *q, Found *f) { PUSH(&look->arena, f->on, f->on_count, f->on_room, col_some(look, q, 1)); }

// Each: the row's number first. For a book of its own `WHERE …`, for all of them `ORDER BY …`, which is their book's ID.
static const struct { const char *sql, *one, *all; int book; void (*take)(Look *look, AzaQuery *q, Found *f); uint8_t part; } PARTS[4] = {
    {"SELECT rowid, id, format, size, added, title, author, language, finished, cover FROM books", " WHERE id = ?1", " ORDER BY id", 1, take_book, PART_DETAILS},
    {"SELECT rowid, id, place FROM places", " WHERE id > ?1 || '/' AND id < ?1 || '0'", " ORDER BY id", 1, take_place, PART_PLACES},
    {"SELECT rowid, id, book, kind, anchor, text, tint, progress, made FROM marks", " WHERE book = ?1", " ORDER BY book", 2, take_mark, PART_MARKS},
    // A book's shelves have no index of their own, and there are few shelves: each is asked for it.
    {"SELECT rowid, shelf, book FROM shelved", " WHERE id IN (SELECT id || '/' || ?1 FROM shelves)", " ORDER BY book", 2, take_shelved, PART_ON},
};

static Found *add_found(Look *look, const char *id) {
  Found f = {.book.id = id};
  PUSH(&look->arena, look->books, look->count, look->room, f);
  return &look->books[look->count - 1];
}

static void read_shelves(AzaDb *db, Look *look) {
  look->with_shelves = true;
  AzaQuery *q = aza_query(db, "SELECT id, ifnull(name, ''), made FROM shelves ORDER BY id", "");
  while (aza_next(q)) {
    FoundShelf shelf = {col_text(look, q, 0), col_text(look, q, 1), aza_col_int(q, 2)};
    PUSH(&look->arena, look->shelves, look->shelf_count, look->shelf_room, shelf);
  }
}

static void read_everything(AzaDb *db, Look *look) {
  look->everything = true;
  for (int t = 0; t < 4; t++) {
    char sql[256];
    snprintf(sql, sizeof sql, "%s%s", PARTS[t].sql, PARTS[t].all);
    AzaQuery *q = aza_query(db, sql, "");
    int32_t at = 0;
    while (aza_next(q)) {
      AzaStr id = aza_col_str(q, PARTS[t].book);
      if (t == BOOKS) at = look->count, add_found(look, aza_put_text(&look->arena, id));
      else if (t == PLACES) id = aza_upto(id, (size_t)(aza_find(id, AZA_STR("/")) < 0 ? 0 : aza_find(id, AZA_STR("/"))));
      // Both are in the same order, so the book is this one or further on. What is about no book stays unread.
      while (at < look->count && aza_compare(aza_str(look->books[at].book.id), id) < 0) at++;
      if (at == look->count || !aza_same(aza_str(look->books[at].book.id), id)) continue;
      PARTS[t].take(look, q, &look->books[at]);
      look->books[at].parts = PART_ALL;
      take_row(look, t, q, at);
    }
  }
  read_shelves(db, look);
}

typedef struct { const char *id; uint8_t parts; } Touched;
typedef struct { Touched *items; int32_t count, room; } Those;
static void touch(Look *look, Those *all, const char *id, uint8_t parts) { PUSH(&look->arena, all->items, all->count, all->room, ((Touched){id, parts})); }

// That a book is on a shelf may have come before the shelf, and wasn't shown then.
static void touch_shelved(AzaDb *db, Look *look, Those *all, int64_t shelf) {
  AzaQuery *q = aza_query(db, "SELECT shelved.book FROM shelves JOIN shelved ON shelved.id > shelves.id || '/' AND shelved.id < shelves.id || '0' WHERE shelves.rowid = ?1", "i", shelf);
  while (aza_next(q)) touch(look, all, col_some(look, q, 0), PART_ON);
}

static int by_book(const void *a, const void *b) { return strcmp(((const Touched *)a)->id, ((const Touched *)b)->id); }

static void read_one(AzaDb *db, Look *look, Touched t) {
  int32_t at = look->count;
  add_found(look, t.id)->parts = t.parts;
  for (int k = 0; k < 4; k++) {
    if (!(t.parts & PARTS[k].part)) continue;
    char sql[256];
    snprintf(sql, sizeof sql, "%s%s", PARTS[k].sql, PARTS[k].one);
    AzaQuery *q = aza_query(db, sql, "t", t.id);
    while (aza_next(q)) {
      PARTS[k].take(look, q, &look->books[at]);
      take_row(look, k, q, at);
    }
  }
}

typedef struct { const Rows *map; const AzaRow *rows; size_t count; bool everything; Look *look; } Ask;

static bool read_touched(AzaDb *db, void *context) {
  Ask *ask = context;
  Look *look = ask->look;
  static const char *const WHOSE[4] = {"SELECT id FROM books WHERE rowid = ?1", "SELECT substr(id, 1, instr(id, '/') - 1) FROM places WHERE rowid = ?1",
                                       "SELECT book FROM marks WHERE rowid = ?1", "SELECT book FROM shelved WHERE rowid = ?1"};
  Those those = {0};
  bool shelves = false;
  for (size_t i = 0; i < ask->count && !ask->everything; i++) {
    int t = 0;
    while (t < 5 && strcmp(ask->rows[i].table, row_tables[t])) t++;
    if (t >= SHELVES) {
      shelves = true;
      touch_shelved(db, look, &those, ask->rows[i].row);
      continue;
    }
    // A number may have been another row's before.
    const char *was = row_book(ask->map, row_key(t, ask->rows[i].row)), *is = aza_one_str(db, &look->arena, WHOSE[t], "i", ask->rows[i].row).at;
    // A book that comes back comes with all that was ever said of it.
    uint8_t parts = t == BOOKS ? PART_ALL : PARTS[t].part;
    if (was) touch(look, &those, was, parts);
    if (is && (!was || strcmp(is, was))) touch(look, &those, is, parts);
  }
  if (!aza_db_good(db)) return false;
  Touched *all = those.items;
  if (those.count) qsort(all, (size_t)those.count, sizeof *all, by_book);
  size_t kept = 0;
  for (int32_t i = 0; i < those.count; i++) {
    if (kept && !strcmp(all[kept - 1].id, all[i].id)) all[kept - 1].parts |= all[i].parts;
    else all[kept++] = all[i];
  }
  if (ask->everything || kept > MOST_BOOKS) {
    read_everything(db, look);
    return aza_db_good(db);
  }
  for (size_t i = 0; i < kept; i++) read_one(db, look, all[i]);
  if (shelves) read_shelves(db, look);
  return aza_db_good(db);
}

bool rows_read(AzaStore *store, Rows *map, const AzaRow *rows, size_t count, bool everything, Look *out, AzaError *error) {
  *out = (Look){0};
  return aza_read(store, NULL, read_touched, &(Ask){map, rows, count, everything, out}, error);
}

// ---- what was done here

Done *done_new(DoKind kind, const char *id) {
  Done *d = AZA_NEW(Done);
  d->kind = kind;
  d->id = aza_put_text(&d->arena, aza_str(id));
  return d;
}

void done_free(Done *d) {
  aza_arena_free(&d->arena);
  free(d);
}

static void with_mark(Memory *m, Kept *k, bool bookmark, const ReadMarked *add, const char *without) {
  const ReadMarked *had = bookmark ? k->is.bookmarks : k->is.highlights;
  int32_t count = bookmark ? k->is.bookmark_count : k->is.highlight_count, kept = 0;
  ReadMarked *all = AZA_ARRAY(ReadMarked, (size_t)count + 1);
  for (int32_t i = 0; i < count; i++) if (strcmp(had[i].id, without)) all[kept++] = had[i];
  if (add) all[kept++] = *add;
  if (bookmark) kept_marks(m, k, k->is.highlights, k->is.highlight_count, all, kept);
  else kept_marks(m, k, all, kept, k->is.bookmarks, k->is.bookmark_count);
  free(all);
}

static void put_on(Memory *m, Kept *k, Shelf *shelf, bool on) {
  Shelf **all = AZA_ARRAY(Shelf *, (size_t)k->on_count + 1);
  int32_t count = 0;
  for (int32_t i = 0; i < k->on_count; i++) if (k->on[i] != shelf) all[count++] = k->on[i];
  if (on) all[count++] = shelf;
  kept_on(m, k, all, count);
  free(all);
}

static const ReadMarked *find_mark(const ReadMarked *all, int32_t count, const char *id) {
  for (int32_t i = 0; i < count; i++) if (!strcmp(all[i].id, id)) return &all[i];
  return NULL;
}

void done_here(ReadLibrary *l, const Done *d) {
  Memory *m = &l->memory;
  if (d->kind == DO_SHELF || d->kind == DO_NAME || d->kind == DO_NO_SHELF) {
    Shelf *s = kept_shelf(m, d->id);
    if (d->kind == DO_SHELF) kept_name(m, s, true, d->text.at, d->book.added);
    else if (d->kind == DO_NAME) kept_name(m, s, s->there, d->text.at, s->made);
    else {
      kept_name(m, s, false, NULL, 0);
      for (int32_t i = 0; i < m->count; i++) if (m->books[i]->on_count) put_on(m, m->books[i], s, false);
    }
    return;
  }
  Kept *k = kept_find(m, d->other && d->kind >= DO_HIGHLIGHT && d->kind <= DO_UNMARK ? d->other : d->id);
  if (!k) return;
  Details details = {k->is.title, k->is.author, k->is.language, k->is.cover};
  switch (d->kind) {
    case DO_TITLE: details.title = d->text.at; kept_details(m, k, details); break;
    case DO_AUTHOR: details.author = d->text.at; kept_details(m, k, details); break;
    case DO_COVER: details.cover = d->other; kept_details(m, k, details); kept_file(m, k, k->is.here, true); break;
    case DO_FINISH: kept_finish(m, k, d->on); break;
    case DO_PLACE: kept_place(m, k, l->device, &d->place); break;
    case DO_HIGHLIGHT:
    case DO_BOOKMARK: with_mark(m, k, d->kind == DO_BOOKMARK, &d->mark, d->id); break;
    case DO_TINT: {
      const ReadMarked *had = find_mark(k->is.highlights, k->is.highlight_count, d->id);
      if (!had) break;
      ReadMarked mark = *had;
      mark.tint = d->mark.tint;
      with_mark(m, k, false, &mark, d->id);
      break;
    }
    case DO_UNMARK:
      if (find_mark(k->is.highlights, k->is.highlight_count, d->id)) with_mark(m, k, false, NULL, d->id);
      if (find_mark(k->is.bookmarks, k->is.bookmark_count, d->id)) with_mark(m, k, true, NULL, d->id);
      break;
    case DO_REMOVE: kept_put(m, k, false, k->is.format, 0, 0); break;
    case DO_ON:
    case DO_OFF: put_on(m, k, kept_shelf(m, d->other), d->kind == DO_ON); break;
    case DO_BOOK: case DO_SHELF: case DO_NAME: case DO_NO_SHELF: case DO_TELL: break;   // a book added shows once the store has it: it may be one that comes back
  }
}

static AzaValue text(const char *s) { return aza_value_str(aza_str(s)); }

static bool insert_book(const Done *d, AzaTx *tx) {
  AzaStr id = aza_str(d->id);
  AzaDb *db = aza_tx_db(tx);
  bool there = aza_one_int(db, 0, "SELECT 1 FROM books WHERE id = ?1", "s", id) || aza_restore(tx, "books", id);
  if (there) {
    // Back as it was, with its marks. A cover only if it had none.
    if (d->book.d.cover && aza_one_int(db, 0, "SELECT cover IS NULL FROM books WHERE id = ?1", "s", id)) aza_set_field(tx, "books", id, "cover", text(d->book.d.cover));
    return aza_db_good(db);
  }
  if (!aza_db_good(db)) return false;
  const AzaSet fields[] = {{"format", text(d->book.format == READ_PDF_FILE ? "pdf" : "epub")}, {"size", aza_value_int(d->book.size)}, {"added", aza_value_int(d->book.added)},
                           {"title", text(d->book.d.title)}, {"author", text(d->book.d.author)}, {"finished", aza_value_int(0)}, {"language", text(d->book.d.language)},
                           {"cover", text(d->book.d.cover)}, {"file", text(d->id)}};
  aza_insert(tx, "books", id, fields, sizeof fields / sizeof *fields);
  return aza_db_good(db);
}

static bool insert_mark(const Done *d, AzaTx *tx) {
  bool bookmark = d->kind == DO_BOOKMARK;
  const AzaSet fields[] = {{"book", text(d->other)}, {"kind", text(bookmark ? "bookmark" : "highlight")}, {"anchor", aza_value_str(d->mark.anchor)},
                           {"text", aza_value_str(d->mark.text)},
                           {"tint", bookmark ? text(NULL) : text(TINTS[d->mark.tint])}, {"progress", aza_value_real(d->mark.progress)}, {"made", aza_value_int(d->mark.made)}};
  aza_insert(tx, "marks", aza_str(d->id), fields, sizeof fields / sizeof *fields);
  return aza_db_good(aza_tx_db(tx));
}

bool done_there(const Done *d, const char *device, AzaTx *tx) {
  AzaStr id = aza_str(d->id);
  AzaBuf buf = {0};
  switch (d->kind) {
    case DO_TITLE: aza_set_field(tx, "books", id, "title", aza_value_str(d->text)); break;
    case DO_AUTHOR: aza_set_field(tx, "books", id, "author", aza_value_str(d->text)); break;
    case DO_COVER: aza_set_field(tx, "books", id, "cover", text(d->other)); break;
    case DO_FINISH: aza_set_field(tx, "books", id, "finished", aza_value_int(d->on)); break;
    case DO_PLACE: {
      AzaBuf json = {0};
      aza_add_format(&buf, "%s/%s", d->id, device);
      read_place_json(&d->place, &json);
      aza_insert(tx, "places", aza_all(&buf), &(AzaSet){"place", aza_value_str(aza_all(&json))}, 1);
      aza_free(&json);
      break;
    }
    case DO_HIGHLIGHT:
    case DO_BOOKMARK: insert_mark(d, tx); break;
    case DO_TINT: aza_set_field(tx, "marks", id, "tint", text(TINTS[d->mark.tint])); break;
    case DO_UNMARK: aza_delete(tx, "marks", id); break;
    case DO_BOOK: insert_book(d, tx); break;
    case DO_REMOVE: aza_delete(tx, "books", id); break;
    case DO_SHELF: {
      const AzaSet fields[] = {{"name", aza_value_str(d->text)}, {"made", aza_value_int(d->book.added)}};
      aza_insert(tx, "shelves", id, fields, 2);
      break;
    }
    case DO_NAME: aza_set_field(tx, "shelves", id, "name", aza_value_str(d->text)); break;
    case DO_NO_SHELF:
      aza_delete(tx, "shelves", id);
      aza_clear_under(tx, "shelved", id);
      break;
    case DO_ON:
    case DO_OFF: {
      aza_add_format(&buf, "%s/%s", d->other, d->id);
      const AzaSet fields[] = {{"shelf", text(d->other)}, {"book", aza_value_str(id)}};
      if (d->kind == DO_ON) aza_insert(tx, "shelved", aza_all(&buf), fields, 2);
      else aza_delete(tx, "shelved", aza_all(&buf));
      break;
    }
    case DO_TELL: break;
  }
  aza_free(&buf);
  return aza_db_good(aza_tx_db(tx));
}
