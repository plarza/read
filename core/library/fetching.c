// The files of books that aren't on this device yet: what somebody waits for first, then covers, then the book read last. As few on a network that costs as will do.
#include "library_inside.h"

enum { WANTED = 8, AT_ONCE = 4 };

typedef struct { uint64_t *items; size_t room, count; } Tried;  // hashes, by their first 16 digits

struct Fetching {
  ReadLibrary *l;
  pthread_mutex_t lock;                                         // of all that follows
  char wanted[WANTED][65];                                      // the last one asked for first
  Tried tried;                                                  // on their way, or not to be had until something is new
  uint64_t looks;
  int32_t running;
  bool away;                                                    // the network, or no room: not until something is new
  bool resting, stopping, expensive, constrained;
  AzaPool *pool;
  AzaCancel *cancel;
};

static uint64_t number_of(const char *hash) {
  uint64_t n = 0;
  for (int i = 0; i < 16; i++) n = n << 4 | (uint64_t)(hash[i] <= '9' ? hash[i] - '0' : hash[i] - 'a' + 10);
  return n ? n : 1;
}

static size_t spot(const Tried *t, uint64_t n) {
  size_t at = (size_t)n & (t->room - 1);
  while (t->items[at] && t->items[at] != n) at = (at + 1) & (t->room - 1);
  return at;
}

static bool was_tried(const Tried *t, const char *hash) { return t->room && t->items[spot(t, number_of(hash))]; }

static void note_tried(Tried *t, uint64_t n) {
  if (t->count * 2 >= t->room) {
    Tried old = *t;
    *t = (Tried){.room = old.room ? old.room * 2 : 64};
    t->items = AZA_ARRAY(uint64_t, t->room);
    for (size_t i = 0; i < old.room; i++) if (old.items[i]) note_tried(t, old.items[i]);
    free(old.items);
  }
  size_t at = spot(t, n);
  t->count += !t->items[at];
  t->items[at] = n;
}

static bool is_named(const ReadShelves *s, const char *hash) {   // by a book that isn't gone
  if (read_book(s, hash)) return true;
  for (int32_t i = 0; i < s->count; i++) if (s->books[i].cover && !strcmp(s->books[i].cover, hash)) return true;
  return false;
}

// What comes next, with the lock held.
static bool pick(Fetching *f, const ReadShelves *s, bool saves, char hash[65]) {
  if (f->away || f->resting || f->stopping) return false;
  for (int i = 0; i < WANTED; i++) {
    if (!f->wanted[i][0] || was_tried(&f->tried, f->wanted[i]) || !is_named(s, f->wanted[i])) continue;
    strlcpy(hash, f->wanted[i], 65);
    return true;
  }
  const char *best = NULL;
  int64_t newest = 0;
  bool best_cover = false;
  for (int32_t i = 0; i < s->count; i++) {
    const ReadBook *b = &s->books[i];
    int64_t when = b->read ? b->read : b->added;
    if (b->cover && !b->cover_here && is_file_hash(b->cover) && !was_tried(&f->tried, b->cover) && (!best_cover || when > newest))
      best = b->cover, newest = when, best_cover = true;
    if (best_cover || b->here || !is_file_hash(b->id)) continue;
    // Where data costs, the books being read; where it's to be saved, or the battery is, none that nobody asked for.
    if (f->constrained || saves || (f->expensive && !(b->started && !b->finished))) continue;
    if ((!best || when > newest) && !was_tried(&f->tried, b->id)) best = b->id, newest = when;
  }
  if (best) strlcpy(hash, best, 65);
  return best != NULL;
}

// It's on this device now.
static void say_here(ReadLibrary *l, const char *hash) {
  const ReadShelves *s = read_library(l);
  AZA_LIST(const char *) books = {0};
  if (read_book(s, hash)) AZA_PUSH(&books, hash);
  else for (int32_t i = 0; i < s->count; i++) if (s->books[i].cover && !strcmp(s->books[i].cover, hash)) AZA_PUSH(&books, s->books[i].id);
  os_unfair_lock_lock(&l->lock);
  l->file_problem[0] = 0;
  for (size_t i = 0; i < books.count; i++) {
    Kept *k = kept_find(&l->memory, books.items[i]);
    if (k) kept_file(&l->memory, k, k->is.here || books.items[i] == hash, k->is.cover_here || (k->is.cover && !strcmp(k->is.cover, hash)));
  }
  library_settle(l);
  os_unfair_lock_unlock(&l->lock);
  bool book = books.count && books.items[0] == hash;
  free(books.items);
  aza_snap_drop(s);
  library_raise(l);
  if (book) index_look(l->index);
}

// Books whose device hasn't sent them.
static void count_waiting(ReadLibrary *l, const ReadShelves *s) {
  int32_t waiting = 0;
  for (int32_t i = 0; i < s->count; i++) {
    AzaFileState state;
    if (!s->books[i].here && aza_sync_file(l->sync, s->books[i].id, &state, NULL)) waiting += state.kind == AZA_FILE_WAITING;
  }
  os_unfair_lock_lock(&l->lock);
  bool other = l->memory.now.waiting != waiting;
  if (other) {
    l->memory.now.waiting = waiting;
    l->memory.dirty = true;
    library_settle(l);
  }
  os_unfair_lock_unlock(&l->lock);
  if (other) library_raise(l);
}

static void fetch(Fetching *f, const char *hash) {
  ReadLibrary *l = f->l;
  char path[1024];
  AzaError error = {0};
  if (aza_sync_fetch(l->sync, hash, path, f->cancel, &error)) {
    pthread_mutex_lock(&f->lock);
    for (int i = 0; i < WANTED; i++) if (!strcmp(f->wanted[i], hash)) f->wanted[i][0] = 0;
    pthread_mutex_unlock(&f->lock);
    return say_here(l, hash);
  }
  if (error.problem == AZA_MISSING || error.problem == AZA_CANCELLED) return;   // its device hasn't sent it
  pthread_mutex_lock(&f->lock);
  f->away = true;
  pthread_mutex_unlock(&f->lock);
  if (error.problem != AZA_FULL) return;
  os_unfair_lock_lock(&l->lock);
  strlcpy(l->file_problem, "There's no room left on this device. The books that aren't here yet stay in your account.", sizeof l->file_problem);
  library_settle(l);
  os_unfair_lock_unlock(&l->lock);
  library_raise(l);
}

static void go_on(void *context);

// With the lock held.
static void run_one(Fetching *f) {
  if (f->running == AT_ONCE || f->stopping) return;
  f->running++;
  if (!aza_run(f->pool, go_on, f)) f->running--;
}

static void go_on(void *context) {
  Fetching *f = context;
  ReadLibrary *l = f->l;
  for (;;) {
    char hash[65];
    const ReadShelves *s = read_library(l);
    bool saves = system_saves_power();
    os_unfair_lock_lock(&l->lock);
    bool following = l->following, began = l->began;
    os_unfair_lock_unlock(&l->lock);
    pthread_mutex_lock(&f->lock);
    uint64_t looks = f->looks;
    bool some = following && pick(f, s, saves, hash), last = f->running == 1, stopping = f->stopping;
    if (some) note_tried(&f->tried, number_of(hash)), run_one(f);   // there may be more
    pthread_mutex_unlock(&f->lock);
    if (some) fetch(f, hash);
    else if (last && began && !stopping) count_waiting(l, s);
    aza_snap_drop(s);
    pthread_mutex_lock(&f->lock);
    bool over = f->stopping || (!some && f->looks == looks);
    if (over) f->running--;
    pthread_mutex_unlock(&f->lock);
    if (over) return;
  }
}

static void look(Fetching *f) {
  f->looks++;
  run_one(f);
}

void fetching_look(Fetching *f, bool again) {
  pthread_mutex_lock(&f->lock);
  if (again) {
    f->away = false;
    if (f->tried.count) memset(f->tried.items, 0, f->tried.room * sizeof *f->tried.items);
    f->tried.count = 0;
  }
  look(f);
  pthread_mutex_unlock(&f->lock);
}

void fetching_want(Fetching *f, const char *hash) {
  pthread_mutex_lock(&f->lock);
  int at = 0;
  while (at < WANTED && strcmp(f->wanted[at], hash)) at++;
  if (at) {
    if (at == WANTED) at = WANTED - 1;
    memmove(f->wanted[1], f->wanted[0], (size_t)at * sizeof *f->wanted);
    strlcpy(f->wanted[0], hash, sizeof *f->wanted);
    if (!was_tried(&f->tried, hash)) look(f);
  }
  pthread_mutex_unlock(&f->lock);
}

void fetching_rest(Fetching *f, bool rests) {
  pthread_mutex_lock(&f->lock);
  f->resting = rests;
  pthread_mutex_unlock(&f->lock);
  if (!rests) fetching_look(f, true);
}

void fetching_network(Fetching *f, bool expensive, bool constrained) {
  pthread_mutex_lock(&f->lock);
  f->expensive = expensive;
  f->constrained = constrained;
  pthread_mutex_unlock(&f->lock);
  fetching_look(f, true);
}

Fetching *fetching_new(ReadLibrary *l) {
  Fetching *f = AZA_NEW(Fetching);
  f->l = l;
  pthread_mutex_init(&f->lock, NULL);
  f->pool = aza_pool_new("files", AT_ONCE);
  f->cancel = aza_cancel_new(NULL);
  return f;
}

void fetching_stop(Fetching *f) {
  pthread_mutex_lock(&f->lock);
  f->stopping = true;
  pthread_mutex_unlock(&f->lock);
  aza_cancel(f->cancel);
  aza_pool_stop(f->pool);
}

void fetching_free(Fetching *f) {
  aza_pool_close(f->pool);
  aza_cancel_drop(f->cancel);
  pthread_mutex_destroy(&f->lock);
  free(f->tried.items);
  free(f);
}
