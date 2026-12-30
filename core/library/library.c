#include "library_inside.h"
#include <dirent.h>
#include <limits.h>
#include <Network/Network.h>
#include <unistd.h>
#include <uuid/uuid.h>

enum { FIRST_WAIT = 1024, LAST_WAIT = 1 << 16, OPEN_WAIT = 2048, REST_WAIT = 16384 };

void library_raise(ReadLibrary *l) { aza_raise(l->signal); }

static void lock(ReadLibrary *l) { os_unfair_lock_lock(&l->lock); }
static void unlock(ReadLibrary *l) { os_unfair_lock_unlock(&l->lock); }

// ---- files

bool is_file_hash(const char *hash) {
  size_t i = 0;
  for (; hash && i < 64; i++) if (!((hash[i] >= '0' && hash[i] <= '9') || (hash[i] >= 'a' && hash[i] <= 'f'))) return false;
  return hash && !hash[64];
}

void library_file(const ReadLibrary *l, const char *hash, char path[1024]) { snprintf(path, 1024, "%s/%s", l->files, hash); }

bool library_has(const ReadLibrary *l, const char *hash) {
  char path[1024];
  if (!is_file_hash(hash)) return false;
  library_file(l, hash, path);
  return aza_exists(path);
}

bool read_library_file(ReadLibrary *l, const char *hash, char path[1024]) {
  if (!is_file_hash(hash)) return false;
  library_file(l, hash, path);
  if (aza_exists(path)) return true;
  fetching_want(l->fetching, hash);
  return false;
}

static int by_name(const void *a, const void *b) { return strcmp(*(const char *const *)a, *(const char *const *)b); }

// Whether each book's file and its cover are here. Of a whole library the folder is read once rather than asked twice a book.
typedef struct { bool here, cover; } Here;
static Here *look_for_files(const ReadLibrary *l, Look *look) {
  Here *out = AZA_PUTS(&look->arena, Here, (size_t)look->count + 1);
  AZA_LIST(const char *) names = {0};
  DIR *folder = look->count > 64 ? opendir(l->files) : NULL;
  for (struct dirent *entry; folder && (entry = readdir(folder));) if (is_file_hash(entry->d_name)) AZA_PUSH(&names, aza_put_text(&look->arena, aza_str(entry->d_name)));
  if (names.count) qsort(names.items, names.count, sizeof *names.items, by_name);
  for (int32_t i = 0; i < look->count; i++) {
    const char *id = look->books[i].book.id, *cover = look->books[i].book.d.cover;
    if (!(look->books[i].parts & PART_DETAILS)) continue;
    if (folder) {
      out[i].here = names.count && bsearch(&id, names.items, names.count, sizeof *names.items, by_name);
      out[i].cover = cover && names.count && bsearch(&cover, names.items, names.count, sizeof *names.items, by_name);
    } else out[i] = (Here){library_has(l, id), cover && library_has(l, cover)};
  }
  if (folder) closedir(folder);
  free(names.items);
  return out;
}

// ---- what the snapshot says beside its books

void library_settle(ReadLibrary *l) {
  ReadShelves *now = &l->memory.now, was = *now;
  const AzaSyncStatus *s = &l->sync_status;
  bool signed_in = l->following;
  // The engine says so of records; of a book that doesn't fit there are only the node's words.
  bool full = s->state == AZA_SYNC_FULL || strstr(s->problem, "storage limit reached");
  now->sync = READ_OFFLINE;
  if (signed_in && full) now->sync = READ_FULL;
  else if (signed_in && s->state == AZA_SYNC_NEEDS_UPDATE) now->sync = READ_NEWER;
  else if (signed_in && s->state == AZA_SYNC_BUSY) now->sync = READ_SYNCING;
  else if (signed_in && s->state == AZA_SYNC_IDLE) now->sync = READ_SYNCED;
  now->synced = (int64_t)s->last_ms;
  now->files_waiting = signed_in ? (int64_t)s->files_waiting : 0;
  const char *said = l->problem[0] ? l->problem : account_problem(l->account);
  if (!said[0] && signed_in) {
    if (full) said = "Your account is full. Everything stays on this device, and what doesn't fit isn't on your others.";
    else if (now->sync == READ_NEWER) said = "Another device has a newer Read. Update this one.";
    else if (strncmp(s->problem, "can't reach the account", 23)) said = s->problem;   // that is only being offline
  }
  if (!said[0]) said = l->file_problem;
  strlcpy(now->problem, said, sizeof now->problem);
  if (now->sync != was.sync || now->synced != was.synced || now->files_waiting != was.files_waiting || strcmp(now->problem, was.problem) || now->account != was.account ||
      now->indexing != was.indexing || now->waiting != was.waiting) l->memory.dirty = true;
  if (l->memory.dirty) l->tell = true;
  kept_publish(&l->memory);
}

static void status_changed(void *context) {
  ReadLibrary *l = context;
  atomic_store(&l->status_moved, true);
  library_raise(l);
}

static void take_status(ReadLibrary *l) {
  AzaSyncStatus status = aza_sync_status(l->sync);
  lock(l);
  bool other = l->sync_status.state != status.state;
  l->sync_status = status;
  bool following = l->following;
  library_settle(l);
  unlock(l);
  if (!following || !other) return;
  account_synced(l->account, status.state);
  // What was waiting for its device may have come.
  if (status.state == AZA_SYNC_IDLE) fetching_look(l->fetching, true);
}

void library_follow(ReadLibrary *l, const char *identity, AzaLog log) {
  lock(l);
  l->following = true;
  unlock(l);
  aza_sync_follow(l->sync, identity, log, status_changed, l);
  status_changed(l);
  fetching_look(l->fetching, true);
}

void library_unfollow(ReadLibrary *l) {
  aza_sync_stop(l->sync);
  lock(l);
  l->following = false;
  library_settle(l);
  unlock(l);
  library_raise(l);
}

// ---- writing

typedef struct { const Done *first, *end; const char *device; } Batch;
static bool write_batch(AzaTx *tx, void *context) {
  const Batch *b = context;
  for (const Done *d = b->first; d != b->end; d = d->next) if (!done_there(d, b->device, tx)) return false;
  return true;
}

// The disk's fault, not what was to be written: later it may go.
static bool may_go_later(const AzaError *e) {
  switch (e->status & 0xff) {
    case 5: case 6: case 8: case 10: case 13: case 14: case 23: return true;   // busy, locked, read only, input or output, full, can't open, not permitted
    default: return e->problem == AZA_FULL || e->problem == AZA_CLOSED;
  }
}

// Places alone start no round with the account: they go with whatever is sent next.
static bool write_some(ReadLibrary *l, Done *first, Done *end, AzaError *error) {
  Batch batch = {first, end, l->device};
  bool quietly = true;
  for (const Done *d = first; d != end; d = d->next) quietly &= d->kind == DO_PLACE || d->kind == DO_TELL;
  return (quietly ? aza_sync_write_quietly : aza_sync_write)(l->sync, write_batch, &batch, error);
}

static void say_unsaved(ReadLibrary *l, const AzaError *error) {
  lock(l);
  if (error) snprintf(l->problem, sizeof l->problem, "A change couldn't be saved: %s", error->message);
  else l->problem[0] = 0;
  library_settle(l);
  unlock(l);
}

// It stays first in the queue, and everything done here goes on being shown.
static void put_back(ReadLibrary *l, Done *all) {
  lock(l);
  Done **end = &all;
  while (*end) end = &(*end)->next;
  *end = l->queue;
  if (!l->queue) l->queue_end = end;
  l->queue = all;
  unlock(l);
}

// All that was done since the last time, or what of it can be. Answers it, for whoever waits to hear; NULL: nothing was.
static Done *write_queue(ReadLibrary *l, bool *unsure) {
  lock(l);
  Done *all = l->queue;
  l->queue = NULL;
  l->queue_end = &l->queue;
  bool was_stuck = l->stuck;
  unlock(l);
  if (!all) return NULL;
  AzaError error = {0};
  Done **rest = &all;                                           // those that wait for the disk
  if (write_some(l, all, NULL, &error)) {
    rest = NULL;
    if (was_stuck || l->problem[0]) say_unsaved(l, NULL);
  } else if (!may_go_later(&error)) {
    // One of them can't be written at all: the others are.
    AzaError why = error;
    while (*rest) {
      Done *d = *rest;
      error = (AzaError){0};
      if (!write_some(l, d, d->next, &error)) {
        why = error;
        if (may_go_later(&error)) break;                        // the disk's fault from here on
        d->error = error;
      }
      rest = &d->next;
    }
    error = why;
    *unsure = true;   // memory shows what isn't so
  }
  bool stuck = rest && *rest;
  if (stuck) put_back(l, *rest), *rest = NULL;
  lock(l);
  l->stuck = stuck;
  unlock(l);
  if (rest) say_unsaved(l, &error);
  uint64_t count = 0;
  for (const Done *d = all; d; d = d->next) count++;
  if (!count) return NULL;
  pthread_mutex_lock(&l->waiting);
  l->written += count;
  pthread_cond_broadcast(&l->waited);
  pthread_mutex_unlock(&l->waiting);
  return all;
}

// ---- reading

typedef struct { AZA_LIST(char *) moved; AZA_LIST(char *) gone; bool wants, came; } News;   // gone: a book, then its cover or NULL

static bool cover_is_shared(const Memory *m, const char *cover) {
  for (int32_t i = 0; i < m->count; i++) if (m->books[i]->there && m->books[i]->is.cover && !strcmp(m->books[i]->is.cover, cover)) return true;
  return false;
}

static void leave(Memory *m, Kept *k, News *news) {
  kept_put(m, k, false, k->is.format, 0, 0);
  char *cover = k->is.cover && !cover_is_shared(m, k->is.cover) ? aza_text(aza_str(k->is.cover)) : NULL;
  AZA_PUSH(&news->gone, aza_text(aza_str(k->id)));
  AZA_PUSH(&news->gone, cover);
}

static void take_in(ReadLibrary *l, const Found *f, Here here, Kept *k, bool first, News *news) {
  Memory *m = &l->memory;
  if ((f->parts & PART_DETAILS) && !f->there) {
    if (k->there) leave(m, k, news);
    return;
  }
  ReadBook was = k->is;
  bool had = k->there;
  if (f->parts & PART_DETAILS) {
    // A download may have ended since the folder was looked through.
    here.here |= k->is.here && library_has(l, k->id);
    here.cover |= k->is.cover_here && f->book.d.cover && library_has(l, f->book.d.cover);
    kept_details(m, k, f->book.d);
    kept_file(m, k, here.here, here.cover);
    kept_put(m, k, true, f->book.format, f->book.size, f->book.added);
    kept_finish(m, k, f->book.finished);
    news->wants |= !here.here || (f->book.d.cover && !here.cover);
    news->came |= !had && here.here;
  }
  if (!k->there) return;
  if (f->parts & PART_PLACES) kept_places(m, k, f->places, f->place_count);
  if (f->parts & PART_MARKS) kept_marks(m, k, f->highlights, f->highlight_count, f->bookmarks, f->bookmark_count);
  if (f->parts & PART_ON) {
    Shelf **on = AZA_ARRAY(Shelf *, (size_t)f->on_count + 1);
    for (int32_t i = 0; i < f->on_count; i++) on[i] = kept_shelf(m, f->on[i]);
    kept_on(m, k, on, f->on_count);
    free(on);
  }
  int32_t shown = kept_shown(k);
  bool other = k->is.placed && (!was.placed || was.anchor != k->is.anchor) && k->is.read != was.read;
  if (!first && had && other && shown >= 0 && strcmp(k->places[shown].device, l->device)) AZA_PUSH(&news->moved, aza_text(aza_str(k->id)));
}

static void take_shelves(Memory *m, const Look *look) {
  for (int32_t i = 0; i < look->shelf_count; i++) kept_name(m, kept_shelf(m, look->shelves[i].id), true, look->shelves[i].name, look->shelves[i].made);
  for (Shelf *s = m->shelves; s; s = s->next) {
    int32_t at;   // by ID, as they were read
    READ_PARTITION(at, look->shelf_count, i, strcmp(look->shelves[i].id, s->id) < 0);
    if (at == look->shelf_count || strcmp(look->shelves[at].id, s->id)) kept_name(m, s, false, NULL, 0);
  }
}

static void take_look(ReadLibrary *l, Look *look, bool first, News *news) {
  Here *here = look_for_files(l, look);
  const Kept **books = AZA_PUTS(&look->arena, const Kept *, (size_t)look->count + 1);
  Memory *m = &l->memory;
  lock(l);
  if (look->with_shelves) take_shelves(m, look);
  for (int32_t i = 0; i < look->count; i++) {
    Kept *k = kept_any(m, look->books[i].book.id);
    books[i] = k;
    take_in(l, &look->books[i], here[i], k, first, news);
  }
  for (int32_t i = 0, at = 0; look->everything && i < m->count; i++) {
    while (at < look->count && strcmp(look->books[at].book.id, m->books[i]->id) < 0) at++;
    if (m->books[i]->there && (at == look->count || strcmp(look->books[at].book.id, m->books[i]->id))) leave(m, m->books[i], news);
  }
  // What was done here since it was written isn't in what was read: done again.
  for (const Done *d = l->queue; d; d = d->next) done_here(l, d);
  library_settle(l);
  unlock(l);
  rows_note(&l->rows, look, books);
}

static void read_store(ReadLibrary *l, bool everything, bool first, bool *again) {
  AzaRow *rows = NULL;
  size_t count = 0;
  if (!aza_watch_take(l->watch, &rows, &count)) everything = true;
  if (!everything && !count) return;
  Look look = {0};
  AzaError error = {0};
  *again = !rows_read(aza_sync_store(l->sync), &l->rows, rows, count, everything, &look, &error);
  free(rows);
  if (*again) {
    aza_log("library: a read failed (%d)", error.status);
    look_free(&look);
    return;
  }
  News news = {0};
  take_look(l, &look, first, &news);
  look_free(&look);
  for (size_t i = 0; i < news.moved.count; i++) {
    if (l->moved) l->moved(l->context, news.moved.items[i]);
    free(news.moved.items[i]);
  }
  for (size_t i = 0; i < news.gone.count; i += 2) {
    library_discard(l, news.gone.items[i], news.gone.items[i + 1]);
    free(news.gone.items[i]);
    free(news.gone.items[i + 1]);
  }
  free(news.moved.items);
  free(news.gone.items);
  if (news.wants) fetching_look(l->fetching, false);
  if (news.came) index_look(l->index);
}

// ---- the thread

static void rows_changed(void *context) {
  ReadLibrary *l = context;
  atomic_store(&l->touched, true);
  library_raise(l);
}
static void files_changed(void *context) { fetching_look(((ReadLibrary *)context)->fetching, false); }
static void account_files_changed(void *context) { fetching_look(((ReadLibrary *)context)->fetching, true); }

static bool watch_those(AzaDb *db, void *context) {
  ReadLibrary *l = context;
  aza_watch_reads(l->watch_files, db, "SELECT hash FROM _sync_files");
  aza_watch_reads(l->watch_account, db, "SELECT id, ref FROM _files");
  return aza_db_good(db);
}

// Whatever was in the way may be gone the next time.
static bool open_store(ReadLibrary *l) {
  AzaError error = {0};
  AzaStore *store = aza_sync_store(l->sync);
  if (aza_sync_ready(l->sync, &error) && read_data_device(l->sync, l->device, &error)) {
    l->watch = aza_watch_new(store, rows_changed, l);
    for (int i = 0; i < 5; i++) aza_watch_rows(l->watch, row_tables[i]);
    l->watch_files = aza_watch_new(store, files_changed, l);
    l->watch_account = aza_watch_new(store, account_files_changed, l);
    aza_read(store, NULL, watch_those, l, NULL);
    lock(l);
    l->problem[0] = 0;
    unlock(l);
    return true;
  }
  lock(l);
  snprintf(l->problem, sizeof l->problem, "Your library can't be opened: %s", error.message);
  library_settle(l);
  unlock(l);
  return false;
}

static void say_opened(ReadLibrary *l) {
  pthread_mutex_lock(&l->waiting);
  l->opened = true;
  pthread_cond_broadcast(&l->waited);
  pthread_mutex_unlock(&l->waiting);
}

static void tell_changed(ReadLibrary *l) {
  lock(l);
  bool tell = l->tell && l->opened;
  l->tell = false;
  unlock(l);
  if (tell && l->changed) l->changed(l->context);
}

// What of a book is here may be other than its row says: a file added that was waited for changes no row.
static void look_at_files(ReadLibrary *l, const char *id) {
  lock(l);   // all the while: a download that ends now says so after it
  Kept *k = kept_find(&l->memory, id);
  if (k) kept_file(&l->memory, k, library_has(l, id), k->is.cover && library_has(l, k->is.cover));
  library_settle(l);
  unlock(l);
}

static void tell_done(ReadLibrary *l, Done *all) {
  for (Done *d = all, *next; d; d = next) {
    next = d->next;
    bool good = d->error.problem == AZA_OK;
    if (d->kind == DO_REMOVE && good) library_discard(l, d->id, d->other);
    if (d->kind == DO_BOOK && good) look_at_files(l, d->id);
    if (d->kind == DO_BOOK || d->kind == DO_COVER) fetching_look(l->fetching, false), index_look(l->index);
    if (d->done) d->done(d->context, good && d->id[0] ? d->id : NULL, good ? NULL : &d->error);
    done_free(d);
  }
}

static void live(void *context) {
  ReadLibrary *l = context;
  bool open = false, everything = true, first = true;
  uint32_t wait = 0;
  for (;;) {
    lock(l);
    bool closing = l->closing;
    unlock(l);
    if (!open && !closing) open = open_store(l);
    tell_changed(l);   // what was done here is on the screen before it's on the disk
    bool again = false;
    Done *done = NULL;
    if (open) {
      atomic_store(&l->touched, false);
      done = write_queue(l, &everything);
      if (!closing) read_store(l, everything, first, &again);
      everything = again;
      if (first && !again) {
        first = false;
        lock(l);
        l->began = true;
        unlock(l);
        account_begin(l->account);
        index_look(l->index);
      }
    }
    if (!l->opened) say_opened(l);
    if (atomic_exchange(&l->status_moved, false) && open) take_status(l);
    tell_changed(l);
    tell_done(l, done);
    lock(l);
    bool stuck = l->stuck || !open || again;
    unlock(l);
    if (closing) return;
    wait = !stuck ? 0 : !wait ? FIRST_WAIT : wait * 2 > LAST_WAIT ? LAST_WAIT : wait * 2;
    aza_wait(l->signal, NULL, stuck ? wait : AZA_FOREVER);
  }
}

// ---- opening and closing

static void begin_network(ReadLibrary *l);
static void end_network(ReadLibrary *l);

static void power_changed(void *context) {
  ReadLibrary *l = context;
  index_look(l->index);
  fetching_look(l->fetching, false);
}

ReadLibrary *library_open(const ReadLibraryOptions *options, const AccountNames *names) {
  ReadLibrary *l = AZA_NEW(ReadLibrary);
  AzaBuf path = {0};
  l->folder = aza_text(aza_str(options->folder));
  l->caches = aza_text(aza_str(options->caches));
  aza_add_format(&path, "%s/files", l->folder);
  l->files = path.at;
  l->testing = options->testing;
  l->phone = options->phone;
  l->changed = options->changed;
  l->moved = options->moved;
  l->context = options->context;
  l->lock = OS_UNFAIR_LOCK_INIT;
  l->queue_end = &l->queue;
  l->signal = aza_signal_new();
  l->pool = aza_pool_new("library", 4);
  pthread_mutex_init(&l->waiting, NULL);
  pthread_cond_init(&l->waited, NULL);
  kept_begin(&l->memory);
  l->sync = read_data_open(l->folder, AZA_FETCH_ALWAYS);
  l->fetching = fetching_new(l);
  l->index = index_new(l, l->caches);
  l->searching = searching_new(l);
  l->account = account_new(l, names);
  l->thread = aza_thread_new("library-rows", AZA_QUICK, live, l);
  if (!l->testing) begin_network(l);
  uint64_t until = aza_ticks_ms() + OPEN_WAIT;
  pthread_mutex_lock(&l->waiting);
  for (uint64_t now; !l->opened && (now = aza_ticks_ms()) < until;) {
    struct timespec left = {.tv_sec = (time_t)((until - now) / 1000), .tv_nsec = (long)((until - now) % 1000) * 1000000};
    pthread_cond_timedwait_relative_np(&l->waited, &l->waiting, &left);
  }
  pthread_mutex_unlock(&l->waiting);
  system_on_power(power_changed, l);
  return l;
}

ReadLibrary *read_library_open(const ReadLibraryOptions *options) {
  // Frozen names: devices already hold them.
  static const AccountNames real = {.app = "read.aza.network", .service = "aza.read.aza.network", .shared = "aza", .relay = "https://read.aza.network/aza"};
  return library_open(options, options->testing ? NULL : &real);
}

void read_library_close(ReadLibrary *l) {
  if (!l) return;
  system_on_power(NULL, l);
  end_network(l);
  account_stop(l->account);
  searching_stop(l->searching);
  fetching_stop(l->fetching);
  index_stop(l->index);
  aza_pool_stop(l->pool);
  aza_sync_stop(l->sync);
  lock(l);
  l->closing = true;
  unlock(l);
  library_raise(l);
  aza_thread_join(l->thread);
  aza_watch_free(l->watch);
  aza_watch_free(l->watch_files);
  aza_watch_free(l->watch_account);
  aza_sync_close(l->sync);
  aza_pool_close(l->pool);
  account_free(l->account);
  searching_free(l->searching);
  fetching_free(l->fetching);
  index_free(l->index);
  rows_free(&l->rows);
  for (Done *d = l->queue, *next; d; d = next) next = d->next, done_free(d);
  kept_end(&l->memory);
  aza_signal_free(l->signal);
  pthread_mutex_destroy(&l->waiting);
  pthread_cond_destroy(&l->waited);
  free(l->folder);
  free(l->files);
  free(l->caches);
  free(l);
}

const ReadShelves *read_library(ReadLibrary *l) { return aza_look(&l->memory.place); }

const ReadBook *read_book(const ReadShelves *s, const char *id) {
  if (!id) return NULL;
  int32_t at;
  READ_PARTITION(at, s->count, i, strcmp(s->books[i].id, id) < 0);
  return at < s->count && !strcmp(s->books[at].id, id) ? &s->books[at] : NULL;
}

// ---- changing

void library_do_held(ReadLibrary *l, Done *d) {
  done_here(l, d);
  *l->queue_end = d;
  l->queue_end = &d->next;
  pthread_mutex_lock(&l->waiting);
  l->asked++;
  pthread_mutex_unlock(&l->waiting);
}

static void publish(ReadLibrary *l) {
  if (l->memory.dirty) l->tell = true;
  kept_publish(&l->memory);
}

void library_do(ReadLibrary *l, Done *d) {
  lock(l);
  library_do_held(l, d);
  publish(l);
  unlock(l);
  library_raise(l);
}

void library_tell_done(ReadLibrary *l, ReadDone done, void *context, const char *id, const AzaError *error) {
  Done *d = done_new(DO_TELL, id ? id : "");
  d->done = done;
  d->context = context;
  if (error) d->error = *error;
  library_do(l, d);
}

static void do_text(ReadLibrary *l, DoKind kind, const char *id, const char *text) {
  lock(l);
  const Kept *k = kept_find(&l->memory, id);
  bool other = k && text && strcmp(kind == DO_TITLE ? k->is.title : k->is.author, text);
  if (other) {
    Done *d = done_new(kind, id);
    d->text = aza_put_str(&d->arena, aza_str(text));
    library_do_held(l, d);
    publish(l);
  }
  unlock(l);
  if (other) library_raise(l);
}

void read_set_title(ReadLibrary *l, const char *id, const char *title) { do_text(l, DO_TITLE, id, title); }
void read_set_author(ReadLibrary *l, const char *id, const char *author) { do_text(l, DO_AUTHOR, id, author); }

static void finish(ReadLibrary *l, const char *id, bool finished) {
  Done *d = done_new(DO_FINISH, id);
  d->on = finished;
  library_do_held(l, d);
}

void read_set_finished(ReadLibrary *l, const char *id, bool finished) {
  lock(l);
  const Kept *k = kept_find(&l->memory, id);
  bool other = k && k->finished != finished;
  if (other) finish(l, id, finished), publish(l);
  unlock(l);
  if (other) library_raise(l);
}

void read_keep_place(ReadLibrary *l, const char *id, AzaStr anchor, double progress, AzaStr chapter, bool finished) {
  progress = progress > 1 ? 1 : progress > 0 ? progress : 0;
  bool other = false;
  lock(l);
  const Kept *k = kept_find(&l->memory, id);
  // Still at the same words (opened there, laid out again, followed from another device): the place stands as it was set, so it never replaces one another device
  // moved on to since.
  if (k && (!k->is.placed || !anchor.length || !aza_same(aza_str(k->is.anchor), anchor))) {
    ReadPlace few[16], *all = k->place_count <= 16 ? few : AZA_ARRAY(ReadPlace, (size_t)k->place_count);
    for (int32_t i = 0; i < k->place_count; i++) all[i] = k->places[i].place;
    Done *d = done_new(DO_PLACE, id);
    d->place = read_place_next(aza_put_str(&d->arena, anchor.at ? anchor : AZA_STR("")), progress, aza_put_str(&d->arena, chapter), aza_now_ms(), all, k->place_count);
    if (all != few) free(all);
    library_do_held(l, d);
    other = true;
  }
  // Reaching the last page finishes a book. Going back doesn't undo it.
  if (k && finished && !k->finished) finish(l, id, true), other = true;
  publish(l);
  unlock(l);
  if (other) library_raise(l);
}

static void new_id(char id[37]) {
  uuid_t bytes;
  uuid_generate_random(bytes);
  uuid_unparse_lower(bytes, id);
}

static void mark(ReadLibrary *l, DoKind kind, const char *book, AzaStr anchor, AzaStr text, double progress, ReadTint tint) {
  if (!book) return;
  char id[37];
  new_id(id);
  Done *d = done_new(kind, id);
  d->other = aza_put_text(&d->arena, aza_str(book));
  d->mark = (ReadMarked){.id = d->id, .anchor = aza_put_str(&d->arena, anchor.at ? anchor : AZA_STR("")), .text = aza_put_str(&d->arena, text.at ? text : AZA_STR("")),
                         .progress = progress > 0 ? progress : 0, .made = aza_now_ms(), .tint = tint < READ_TINTS ? tint : READ_YELLOW};
  lock(l);
  bool there = kept_find(&l->memory, book);
  if (there) library_do_held(l, d), publish(l);
  unlock(l);
  if (there) library_raise(l);
  else done_free(d);
}

void read_highlight(ReadLibrary *l, const char *book, AzaStr anchor, AzaStr text, double progress, ReadTint tint) { mark(l, DO_HIGHLIGHT, book, anchor, text, progress, tint); }
void read_bookmark(ReadLibrary *l, const char *book, AzaStr anchor, AzaStr text, double progress) { mark(l, DO_BOOKMARK, book, anchor, text, progress, READ_YELLOW); }

static const Kept *book_of_mark(const Memory *m, const char *id, const ReadMarked **mark) {
  for (int32_t i = 0; id && i < m->count; i++) {
    const Kept *k = m->books[i];
    if (!k->there) continue;
    for (int32_t j = 0; j < k->is.highlight_count + k->is.bookmark_count; j++) {
      *mark = j < k->is.highlight_count ? &k->is.highlights[j] : &k->is.bookmarks[j - k->is.highlight_count];
      if (!strcmp((*mark)->id, id)) return k;
    }
  }
  return NULL;
}

static void change_mark(ReadLibrary *l, DoKind kind, const char *id, ReadTint tint) {
  lock(l);
  const ReadMarked *had = NULL;
  const Kept *k = book_of_mark(&l->memory, id, &had);
  bool other = k && (kind == DO_UNMARK || had->tint != tint);
  if (other) {
    Done *d = done_new(kind, id);
    d->other = aza_put_text(&d->arena, aza_str(k->id));
    d->mark.tint = tint;
    library_do_held(l, d);
    publish(l);
  }
  unlock(l);
  if (other) library_raise(l);
}

void read_recolor(ReadLibrary *l, const char *mark, ReadTint tint) { if (tint < READ_TINTS) change_mark(l, DO_TINT, mark, tint); }
void read_unmark(ReadLibrary *l, const char *mark) { change_mark(l, DO_UNMARK, mark, READ_YELLOW); }

void read_remove(ReadLibrary *l, const char *id) {
  lock(l);
  Kept *k = kept_find(&l->memory, id);
  if (k) {
    Done *d = done_new(DO_REMOVE, id);
    library_do_held(l, d);
    if (k->is.cover && !cover_is_shared(&l->memory, k->is.cover)) d->other = aza_put_text(&d->arena, aza_str(k->is.cover));   // to go with it
    publish(l);
  }
  unlock(l);
  if (k) library_raise(l);
}

static void put_on(ReadLibrary *l, const char *book, const char *shelf, bool on) {
  Done *d = done_new(on ? DO_ON : DO_OFF, book);
  d->other = aza_put_text(&d->arena, aza_str(shelf));
  library_do_held(l, d);
}

void read_add_shelf(ReadLibrary *l, const char *name, const char *book, char id[37]) {
  new_id(id);
  Done *d = done_new(DO_SHELF, id);
  d->text = aza_put_str(&d->arena, aza_str(name ? name : ""));
  d->book.added = aza_now_ms();
  lock(l);
  library_do_held(l, d);
  if (kept_find(&l->memory, book)) put_on(l, book, id, true);
  publish(l);
  unlock(l);
  library_raise(l);
}

static Shelf *shelf_there(Memory *m, const char *id) {
  Shelf *s = m->shelves;
  while (s && (!id || strcmp(s->id, id))) s = s->next;
  return s && s->there ? s : NULL;
}

void read_rename_shelf(ReadLibrary *l, const char *id, const char *name) {
  lock(l);
  const Shelf *s = shelf_there(&l->memory, id);
  bool other = s && name && strcmp(s->name, name);
  if (other) {
    Done *d = done_new(DO_NAME, id);
    d->text = aza_put_str(&d->arena, aza_str(name));
    library_do_held(l, d);
    publish(l);
  }
  unlock(l);
  if (other) library_raise(l);
}

void read_remove_shelf(ReadLibrary *l, const char *id) {
  lock(l);
  bool there = shelf_there(&l->memory, id);
  if (there) library_do_held(l, done_new(DO_NO_SHELF, id)), publish(l);
  unlock(l);
  if (there) library_raise(l);
}

void read_put_on_shelf(ReadLibrary *l, const char *book, const char *shelf, bool on) {
  lock(l);
  const Kept *k = kept_find(&l->memory, book);
  const Shelf *s = shelf_there(&l->memory, shelf);
  bool is = false;
  for (int32_t i = 0; k && i < k->on_count; i++) is |= k->on[i] == s;
  bool other = k && s && is != on;
  if (other) put_on(l, book, shelf, on), publish(l);
  unlock(l);
  if (other) library_raise(l);
}

// ---- leaving and coming back

static void call_off(void *cancel) {
  aza_cancel(cancel);
  aza_cancel_drop(cancel);
}

bool read_library_flush(ReadLibrary *l, uint32_t ms) {
  uint64_t until = aza_ticks_ms() + ms;
  pthread_mutex_lock(&l->waiting);
  uint64_t asked = l->asked;
  for (uint64_t now; l->written < asked && (now = aza_ticks_ms()) < until;) {
    struct timespec left = {.tv_sec = (time_t)((until - now) / 1000), .tv_nsec = (long)((until - now) % 1000) * 1000000};
    pthread_cond_timedwait_relative_np(&l->waited, &l->waiting, &left);
  }
  bool good = l->written >= asked;
  pthread_mutex_unlock(&l->waiting);
  lock(l);
  bool following = l->following;
  unlock(l);
  uint64_t now = aza_ticks_ms();
  if (!good || !following) return good;
  AzaCancel *cancel = aza_cancel_new(NULL);
  if (!aza_run_later(l->pool, now < until ? (uint32_t)(until - now) : 0, call_off, aza_cancel_hold(cancel))) call_off(cancel);
  good = aza_sync_flush(l->sync, cancel, NULL);
  aza_cancel_drop(cancel);
  return good;
}

static bool is_resting(ReadLibrary *l) {
  lock(l);
  bool resting = l->resting;
  unlock(l);
  return resting;
}

static void rest(void *context) {
  ReadLibrary *l = context;
  read_library_flush(l, REST_WAIT);
  if (l->phone && is_resting(l)) aza_store_release(aza_sync_store(l->sync), NULL);
}

static void rest_behind(void *context) { system_stays(rest, context); }

void read_library_rests(ReadLibrary *l) {
  lock(l);
  l->resting = true;
  unlock(l);
  // A Mac's app that isn't in front goes on with its work.
  if (l->phone) {
    fetching_rest(l->fetching, true);
    index_rest(l->index, true);
  }
  aza_run(l->pool, rest_behind, l);
}

void read_library_woke(ReadLibrary *l) {
  lock(l);
  l->resting = false;
  unlock(l);
  aza_sync_wake(l->sync);
  fetching_rest(l->fetching, false);
  index_rest(l->index, false);
  account_woke(l->account);
  library_raise(l);
}

// ---- what a book leaves behind

typedef struct { ReadLibrary *l; char *id, *cover; } Left;

static void let_go(void *context) {
  Left *left = context;
  ReadLibrary *l = left->l;
  index_forget(l->index, left->id);
  const char *hashes[2] = {left->id, left->cover};
  bool removed[2];
  lock(l);   // it may be back already
  bool back = kept_find(&l->memory, left->id);
  unlock(l);
  // Without the account the files stay a day, and then the engine clears them.
  if (!back) {
    aza_sync_unload(l->sync, hashes, left->cover ? 2 : 1, removed, NULL, NULL);
    look_at_files(l, left->id);                                 // added again at that very moment, it's to be fetched
    fetching_look(l->fetching, false);
  }
  free(left->id);
  free(left->cover);
  free(left);
}

void library_discard(ReadLibrary *l, const char *id, const char *cover) {
  Left *left = AZA_NEW(Left);
  *left = (Left){l, aza_text(aza_str(id)), cover ? aza_text(aza_str(cover)) : NULL};
  if (!aza_run(l->pool, let_go, left)) free(left->id), free(left->cover), free(left);
}

// ---- the network

static void begin_network(ReadLibrary *l) {
  nw_path_monitor_t monitor = nw_path_monitor_create();
  nw_path_monitor_set_queue(monitor, dispatch_get_global_queue(QOS_CLASS_UTILITY, 0));
  nw_path_monitor_set_update_handler(monitor, ^(nw_path_t path) {
    fetching_network(l->fetching, nw_path_is_expensive(path), nw_path_is_constrained(path));
    if (nw_path_get_status(path) == nw_path_status_satisfied) aza_sync_wake(l->sync);
  });
  nw_path_monitor_start(monitor);
  l->monitor = monitor;
}

static void end_network(ReadLibrary *l) {
  if (!l->monitor) return;
  dispatch_semaphore_t over = dispatch_semaphore_create(0);
  nw_path_monitor_set_cancel_handler(l->monitor, ^{ dispatch_semaphore_signal(over); });
  nw_path_monitor_cancel(l->monitor);
  dispatch_semaphore_wait(over, DISPATCH_TIME_FOREVER);
  dispatch_release(over);
  nw_release(l->monitor);
}
