// The library in memory. A snapshot is an array of its books, each of whose texts and lists are pieces it shares with the snapshots before and after it: a page
// turned makes one small piece, and changes one book in an array that nobody looks at any more.
#include "library_inside.h"

// ---- pieces, and when they go
// A piece that was replaced is still shown by every snapshot up to the last one: it goes into that one's epoch. An epoch holds the next, so it ends only after
// all before it have, and a snapshot somebody keeps keeps nothing but the pieces replaced since.
struct Epoch {
  _Atomic uint32_t holds;
  Epoch *next;
  Piece *gone;
};

static void epoch_drop(Epoch *e) {
  while (e && atomic_fetch_sub_explicit(&e->holds, 1, memory_order_acq_rel) == 1) {
    for (Piece *p = e->gone, *next; p; p = next) next = p->next, free(p);
    Epoch *next = e->next;
    free(e);
    e = next;
  }
}

static Piece *piece_new(size_t size) { return aza_alloc(sizeof(Piece) + size); }

static void *piece_put(Piece *p, size_t size) {
  void *at = p->bytes + p->used;
  p->used += (size + 7) & ~(size_t)7;
  return at;
}

static size_t text_size(const char *s) { return s ? (strlen(s) + 8) & ~(size_t)7 : 0; }
static const char *piece_text(Piece *p, const char *s) { return s ? strcpy(piece_put(p, strlen(s) + 1), s) : NULL; }
static size_t str_size(AzaStr s) { return s.at ? (s.length + 8) & ~(size_t)7 : 0; }
static AzaStr piece_str(Piece *p, AzaStr s) {
  if (!s.at) return s;
  char *at = piece_put(p, s.length + 1);
  memcpy(at, s.at, s.length);
  at[s.length] = 0;
  return (AzaStr){at, s.length};
}

static void retire(Memory *m, Piece *p) {
  if (!p) return;
  p->next = m->epoch->gone;
  m->epoch->gone = p;
}

static void replace(Memory *m, Piece **where, Piece *with) {
  retire(m, *where);
  *where = with;
}

// ---- the arrays of books
// One that no snapshot has any more is brought up to date rather than copied: only the books that changed since are written.
typedef struct Board {
  uint64_t at, shape;
  int32_t count;
  ReadBook books[];
} Board;
enum { SPARE = 2 };
struct Boards {
  _Atomic uint32_t holds;
  os_unfair_lock lock;
  Board *spare[SPARE];
};
typedef struct {
  ReadShelves is;
  Board *board;
  Boards *boards;
  Epoch *epoch;
} Snap;

static void boards_drop(Boards *b) {
  if (atomic_fetch_sub(&b->holds, 1) != 1) return;
  for (int i = 0; i < SPARE; i++) free(b->spare[i]);
  free(b);
}

static void board_back(Boards *b, Board *board) {
  os_unfair_lock_lock(&b->lock);
  for (int i = 0; i < SPARE && board; i++) {
    Board *had = b->spare[i];
    if (had && had->at >= board->at) continue;   // the newest are kept: they have the least to catch up with
    b->spare[i] = board;
    board = had;
  }
  os_unfair_lock_unlock(&b->lock);
  free(board);
}

static Board *board_take(Boards *b) {
  os_unfair_lock_lock(&b->lock);
  Board *best = NULL;
  int where = 0;
  for (int i = 0; i < SPARE; i++) if (b->spare[i] && (!best || b->spare[i]->at > best->at)) best = b->spare[i], where = i;
  if (best) b->spare[where] = NULL;
  os_unfair_lock_unlock(&b->lock);
  return best;
}

static void snap_end(void *snap) {
  Snap *s = snap;
  board_back(s->boards, s->board);
  boards_drop(s->boards);
  epoch_drop(s->epoch);
}

static Board *board_now(Memory *m) {
  Board *b = board_take(m->boards);
  if (b && b->shape == m->shape && m->changes - b->at <= CHANGES) {
    for (; b->at < m->changes; b->at++) {
      const Kept *k = m->changed[b->at % CHANGES];
      if (k->there) b->books[k->at] = k->is;
    }
    return b;
  }
  if (!b || b->count < m->now.count || b->count > m->now.count * 2) {
    free(b);
    b = aza_alloc(sizeof(Board) + aza_times((size_t)m->now.count + 1, sizeof(ReadBook)));
  }
  for (int32_t i = 0; i < m->count; i++) if (m->books[i]->there) b->books[m->books[i]->at] = m->books[i]->is;
  b->at = m->changes;
  b->shape = m->shape;
  b->count = m->now.count;
  return b;
}

static void touch(Memory *m, Kept *k) {
  m->changed[m->changes++ % CHANGES] = k;
  m->dirty = true;
}

// ---- a book's parts
static int find_place(const Memory *m, const char *id, int32_t *at) {
  READ_PARTITION(*at, m->count, i, strcmp(m->books[i]->id, id) < 0);
  return *at < m->count && !strcmp(m->books[*at]->id, id);
}

Kept *kept_find(const Memory *m, const char *id) {
  int32_t at;
  return id && find_place(m, id, &at) && m->books[at]->there ? m->books[at] : NULL;
}

Kept *kept_any(Memory *m, const char *id) {
  int32_t at;
  if (find_place(m, id, &at)) return m->books[at];
  if (m->count == m->room) m->books = aza_grow(m->books, aza_times((size_t)(m->room = m->room ? m->room * 2 : 64), sizeof *m->books));
  memmove(m->books + at + 1, m->books + at, (size_t)(m->count++ - at) * sizeof *m->books);
  Kept *k = AZA_NEW(Kept);
  k->named = piece_new(text_size(id));
  k->is.id = k->id = piece_text(k->named, id);
  return m->books[at] = k;
}

Shelf *kept_shelf(Memory *m, const char *id) {
  Shelf *s = m->shelves;
  while (s && strcmp(s->id, id)) s = s->next;
  if (s) return s;
  s = AZA_NEW(Shelf);
  *s = (Shelf){.next = m->shelves, .id = aza_text(aza_str(id)), .at = -1};
  return m->shelves = s;
}

void kept_put(Memory *m, Kept *k, bool there, ReadFormat format, int64_t size, int64_t added) {
  if (there != k->there) {
    k->there = there;
    m->shape++;
    m->dirty = m->shape_dirty = m->files_dirty = true;
    if (k->on_count) m->shelves_dirty = true;
  }
  if (!there || (k->is.format == format && k->is.size == size && k->is.added == added)) return;
  k->is.format = format;
  k->is.size = size;
  k->is.added = added;
  m->files_dirty = true;
  touch(m, k);
}

static bool same(const char *a, const char *b) { return a == b || (a && b && !strcmp(a, b)); }

void kept_details(Memory *m, Kept *k, Details d) {
  if (k->details && same(k->is.title, d.title) && same(k->is.author, d.author) && same(k->is.language, d.language) && same(k->is.cover, d.cover)) return;
  Piece *p = piece_new(text_size(d.title) + text_size(d.author) + text_size(d.language) + text_size(d.cover));
  k->is.title = piece_text(p, d.title);
  k->is.author = piece_text(p, d.author);
  k->is.language = piece_text(p, d.language);
  k->is.cover = piece_text(p, d.cover);
  replace(m, &k->details, p);
  touch(m, k);
}

void kept_file(Memory *m, Kept *k, bool here, bool cover_here) {
  if (k->is.here == here && k->is.cover_here == cover_here) return;
  k->is.here = here;
  k->is.cover_here = cover_here;
  m->files_dirty = true;
  touch(m, k);
}

void kept_units(Memory *m, Kept *k, int64_t units) {
  if (k->is.units == units) return;
  k->is.units = units;
  touch(m, k);
}

int32_t kept_shown(const Kept *k) {
  ReadPlace few[16], *all = k->place_count <= 16 ? few : AZA_ARRAY(ReadPlace, (size_t)k->place_count);
  for (int32_t i = 0; i < k->place_count; i++) all[i] = k->places[i].place;
  int32_t shown = read_place_shown(all, k->place_count);
  if (all != few) free(all);
  return shown;
}

// What a book says of its places: where it was left, and how far that is.
static void settle(Memory *m, Kept *k) {
  int32_t shown = kept_shown(k);
  ReadBook was = k->is;
  const ReadPlace *p = shown < 0 ? NULL : &k->places[shown].place;
  k->is.finished = k->finished;
  k->is.placed = p != NULL;
  k->is.anchor = p ? p->anchor.at : NULL;
  k->is.chapter = p ? p->chapter.at : NULL;
  k->is.read = p ? p->at : 0;
  k->is.progress = k->finished ? 1 : p ? p->progress : 0;
  k->is.started = k->finished || (p && p->progress >= 0.0005);   // one that was only opened isn't
  if (was.finished != k->is.finished || was.placed != k->is.placed || was.anchor != k->is.anchor || was.chapter != k->is.chapter || was.read != k->is.read ||
      was.progress != k->is.progress || was.started != k->is.started) touch(m, k);
}

void kept_finish(Memory *m, Kept *k, bool finished) {
  if (k->finished == finished) return;
  k->finished = finished;
  settle(m, k);
}

static bool same_place(const ReadPlace *a, const ReadPlace *b) {
  return a->at == b->at && a->knew == b->knew && a->progress == b->progress && aza_same(a->anchor, b->anchor) &&
         !a->chapter.at == !b->chapter.at && aza_same(a->chapter, b->chapter);
}

static Where where_new(const char *device, const ReadPlace *place) {
  Where w = {.place = *place, .piece = piece_new(str_size(place->anchor) + str_size(place->chapter))};
  strlcpy(w.device, device, sizeof w.device);
  w.place.anchor = piece_str(w.piece, place->anchor);
  w.place.chapter = piece_str(w.piece, place->chapter);
  return w;
}

void kept_place(Memory *m, Kept *k, const char *device, const ReadPlace *place) {
  int32_t i = 0;
  while (i < k->place_count && strcmp(k->places[i].device, device)) i++;
  if (i < k->place_count && same_place(&k->places[i].place, place)) return;
  if (i == k->place_count) {
    k->places = aza_grow(k->places, aza_times((size_t)++k->place_count, sizeof *k->places));
    k->places[i] = (Where){0};
  }
  retire(m, k->places[i].piece);
  k->places[i] = where_new(device, place);
  settle(m, k);
}

void kept_places(Memory *m, Kept *k, const Where *all, int32_t count) {
  bool other = count != k->place_count;
  for (int32_t i = 0; i < count && !other; i++) {
    int32_t j = 0;
    while (j < count && strcmp(k->places[j].device, all[i].device)) j++;
    other = j == count || !same_place(&k->places[j].place, &all[i].place);
  }
  if (!other) return;
  for (int32_t i = 0; i < k->place_count; i++) retire(m, k->places[i].piece);
  free(k->places);
  k->places = count ? AZA_ARRAY(Where, (size_t)count) : NULL;
  k->place_count = count;
  for (int32_t i = 0; i < count; i++) k->places[i] = where_new(all[i].device, &all[i].place);
  settle(m, k);
}

static bool same_marks(const ReadMarked *a, const ReadMarked *b, int32_t count) {
  for (int32_t i = 0; i < count; i++) {
    if (a[i].progress != b[i].progress || a[i].made != b[i].made || a[i].tint != b[i].tint || strcmp(a[i].id, b[i].id) ||
        !aza_same(a[i].anchor, b[i].anchor) || !aza_same(a[i].text, b[i].text)) return false;
  }
  return true;
}

static int in_the_book(const void *a, const void *b) {
  const ReadMarked *x = a, *y = b;
  return x->progress != y->progress ? (x->progress > y->progress) - (x->progress < y->progress) : strcmp(x->id, y->id);
}

static ReadMarked *sorted(const ReadMarked *marks, int32_t count) {
  if (!count) return NULL;
  ReadMarked *all = AZA_ARRAY(ReadMarked, (size_t)count);
  memcpy(all, marks, (size_t)count * sizeof *all);
  qsort(all, (size_t)count, sizeof *all, in_the_book);
  return all;
}

static size_t marks_size(const ReadMarked *all, int32_t count) {
  size_t size = (size_t)count * sizeof *all;
  for (int32_t i = 0; i < count; i++) size += text_size(all[i].id) + str_size(all[i].anchor) + str_size(all[i].text);
  return size;
}

static const ReadMarked *put_marks(Piece *p, const ReadMarked *all, int32_t count) {
  ReadMarked *put = piece_put(p, (size_t)count * sizeof *put);
  for (int32_t i = 0; i < count; i++) {
    put[i] = all[i];
    put[i].id = piece_text(p, all[i].id);
    put[i].anchor = piece_str(p, all[i].anchor);
    put[i].text = piece_str(p, all[i].text);
  }
  return put;
}

void kept_marks(Memory *m, Kept *k, const ReadMarked *highlights, int32_t highlight_count, const ReadMarked *bookmarks, int32_t bookmark_count) {
  ReadMarked *h = sorted(highlights, highlight_count), *b = sorted(bookmarks, bookmark_count);
  if (highlight_count != k->is.highlight_count || bookmark_count != k->is.bookmark_count || !same_marks(h, k->is.highlights, highlight_count) ||
      !same_marks(b, k->is.bookmarks, bookmark_count)) {
    Piece *p = piece_new(marks_size(h, highlight_count) + marks_size(b, bookmark_count));
    k->is.highlights = put_marks(p, h, highlight_count);
    k->is.bookmarks = put_marks(p, b, bookmark_count);
    k->is.highlight_count = highlight_count;
    k->is.bookmark_count = bookmark_count;
    replace(m, &k->marks, p);
    touch(m, k);
  }
  free(h);
  free(b);
}

// ---- shelves
static int by_address(const void *a, const void *b) {
  uintptr_t x = (uintptr_t) * (Shelf *const *)a, y = (uintptr_t) * (Shelf *const *)b;
  return (x > y) - (x < y);
}

void kept_on(Memory *m, Kept *k, Shelf *const *shelves, int32_t count) {
  Shelf **all = count ? AZA_ARRAY(Shelf *, (size_t)count) : NULL;
  if (count) memcpy(all, shelves, (size_t)count * sizeof *all);
  qsort(all, (size_t)count, sizeof *all, by_address);
  int32_t kept = 0;
  for (int32_t i = 0; i < count; i++) if (!kept || all[kept - 1] != all[i]) all[kept++] = all[i];
  if (kept == k->on_count && (!kept || !memcmp(all, k->on, (size_t)kept * sizeof *all))) {
    free(all);
    return;
  }
  free(k->on);
  k->on = all;
  k->on_count = kept;
  k->is.shelf_count = -1;   // numbered again below
  m->dirty = m->shelves_dirty = true;
}

void kept_name(Memory *m, Shelf *s, bool there, const char *name, int64_t made) {
  if (s->there == there && (!there || (same(s->name, name) && s->made == made))) return;
  s->there = there;
  if (there) {
    free((void *)s->name);
    s->name = aza_text(aza_str(name));
    s->made = made;
  }
  m->dirty = m->shelves_dirty = true;
}

static int by_age(const void *a, const void *b) {
  const Shelf *x = *(Shelf *const *)a, *y = *(Shelf *const *)b;
  return x->made != y->made ? (x->made > y->made) - (x->made < y->made) : strcmp(x->id, y->id);
}

static int by_number(const void *a, const void *b) { return *(const int32_t *)a - *(const int32_t *)b; }

static void number_book(Memory *m, Kept *k) {
  int32_t count = 0;
  Piece *p = piece_new((size_t)k->on_count * sizeof(int32_t) + 8);
  int32_t *numbers = piece_put(p, (size_t)k->on_count * sizeof *numbers);
  for (int32_t i = 0; i < k->on_count; i++) if (k->on[i]->there) numbers[count++] = k->on[i]->at;
  qsort(numbers, (size_t)count, sizeof *numbers, by_number);
  k->is.shelves = numbers;
  k->is.shelf_count = count;
  replace(m, &k->beside, p);
  touch(m, k);
}

static void settle_shelves(Memory *m) {
  Shelf **all = NULL;
  int32_t count = 0;
  size_t size = 0;
  for (Shelf *s = m->shelves; s; s = s->next) count += s->there;
  all = AZA_ARRAY(Shelf *, (size_t)count + 1);
  count = 0;
  for (Shelf *s = m->shelves; s; s = s->next) if (s->there) all[count++] = s, size += text_size(s->id) + text_size(s->name) + sizeof(ReadShelf);
  qsort(all, (size_t)count, sizeof *all, by_age);
  bool moved = false;
  for (Shelf *s = m->shelves; s; s = s->next) {
    int32_t at = -1;
    for (int32_t i = 0; s->there && i < count; i++) if (all[i] == s) at = i;
    moved |= at != s->at;
    s->at = at;
  }
  Piece *p = piece_new(size);
  ReadShelf *put = piece_put(p, (size_t)count * sizeof *put);
  for (int32_t i = 0; i < count; i++) put[i] = (ReadShelf){.id = piece_text(p, all[i]->id), .name = piece_text(p, all[i]->name), .made = all[i]->made};
  for (int32_t i = 0; i < m->count; i++) {
    Kept *k = m->books[i];
    if (k->is.shelf_count < 0 || (moved && k->on_count)) number_book(m, k);
    for (int32_t j = 0; k->there && j < k->is.shelf_count; j++) put[k->is.shelves[j]].count++;
  }
  m->now.shelves = put;
  m->now.shelf_count = count;
  replace(m, &m->shelf_piece, p);
  free(all);
  m->shelves_dirty = false;
}

// ---- snapshots
void kept_say(Memory *m, Piece **where, const char **at[], const char *const texts[], int32_t count) {
  size_t size = 0;
  bool other = false;
  for (int32_t i = 0; i < count; i++) size += text_size(texts[i]), other |= !same(*at[i], texts[i]);
  if (!other) return;
  Piece *p = piece_new(size);
  for (int32_t i = 0; i < count; i++) *at[i] = piece_text(p, texts[i]);
  replace(m, where, p);
  m->dirty = true;
}

void kept_publish(Memory *m) {
  if (!m->dirty) return;
  if (m->shape_dirty) {
    int32_t at = 0;
    for (int32_t i = 0; i < m->count; i++) if (m->books[i]->there) m->books[i]->at = at++;
    m->now.count = at;
    m->shape_dirty = false;
  }
  if (m->files_dirty) {
    m->now.bytes_here = 0;
    for (int32_t i = 0; i < m->count; i++) if (m->books[i]->there && m->books[i]->is.here && m->books[i]->is.size > 0) m->now.bytes_here += (uint64_t)m->books[i]->is.size;
    m->files_dirty = false;
  }
  if (m->shelves_dirty) settle_shelves(m);
  Snap *s = aza_snap_new(sizeof *s, snap_end);
  Epoch *next = AZA_NEW(Epoch);
  next->holds = 2;   // the snapshot's, and the epoch before it
  m->epoch->next = next;
  m->epoch = next;
  s->epoch = next;
  s->boards = m->boards;
  atomic_fetch_add(&m->boards->holds, 1);
  s->board = board_now(m);
  s->is = m->now;
  s->is.books = s->board->books;
  m->dirty = false;
  aza_publish(&m->place, s);
}

void kept_begin(Memory *m) {
  m->boards = AZA_NEW(Boards);
  m->boards->holds = 1;
  m->epoch = AZA_NEW(Epoch);
  m->epoch->holds = 1;   // until the first snapshot, which is right below
  Epoch *first = m->epoch;
  m->dirty = true;
  kept_publish(m);
  epoch_drop(first);
}

void kept_end(Memory *m) {
  for (int32_t i = 0; i < m->count; i++) {
    Kept *k = m->books[i];
    Piece *all[] = {k->named, k->details, k->marks, k->beside};
    for (int j = 0; j < 4; j++) retire(m, all[j]);
    for (int32_t j = 0; j < k->place_count; j++) retire(m, k->places[j].piece);
    free(k->places);
    free(k->on);
    free(k);
  }
  retire(m, m->shelf_piece);
  retire(m, m->who);
  retire(m, m->approve);
  aza_publish(&m->place, NULL);   // whoever still has a snapshot has all of these with it
  boards_drop(m->boards);
  free(m->books);
  for (Shelf *s = m->shelves, *next; s; s = next) {
    next = s->next;
    free((void *)s->id);
    free((void *)s->name);
    free(s);
  }
}
