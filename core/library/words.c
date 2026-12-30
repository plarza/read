// The words of every book on this device, a file each in the caches: made from the books whenever one is missing. A file has a book's text as UTF-8, where its
// chapters or pages are in it, and a filter of how its words begin, so that a book without what's searched for isn't looked through at all.
#include "library_inside.h"
#include "page/set.h"
#include "pdf/pdf.h"
#include <dirent.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

// ---- a file
// Another version when a chapter gives other text, or places in it are counted otherwise.
typedef struct {
  char magic[8];
  uint32_t parts, filter;                                       // the filter: how many times 64 bits, a power of two
  uint64_t text, units;                                         // its bytes, and UTF-16 units
} Head;                                                         // then the parts, the filter and the text
static const char MAGIC[8] = "Words03";
enum { PROBES = 4, MOST_TEXT = 1 << 30 };

struct Words {
  const Head *head;
  size_t size;
  bool mapped;
};

static size_t whole_size(const Head *h) { return sizeof *h + (size_t)h->parts * sizeof(WordsPart) + (size_t)h->filter * 8 + h->text; }
static const WordsPart *parts_of(const Head *h) { return (const WordsPart *)(h + 1); }
static const uint64_t *filter_of(const Head *h) { return (const uint64_t *)(parts_of(h) + h->parts); }

int32_t words_parts(const Words *w) { return (int32_t)w->head->parts; }
AzaStr words_text(const Words *w, int32_t part) {
  const WordsPart *p = parts_of(w->head) + part;
  return aza_bytes((const char *)(filter_of(w->head) + w->head->filter) + p->at, p->length);
}

int64_t words_units(const Words *w, bool pdf) { return pdf ? words_parts(w) * (int64_t)2048 : (int64_t)w->head->units; }

static uint64_t probe(uint64_t key, int k) { return (key >> 32) + (uint64_t)k * ((key & UINT32_MAX) | 1); }

bool words_have(const Words *w, const uint64_t *keys, int32_t count) {
  const uint64_t *filter = filter_of(w->head), mask = (uint64_t)w->head->filter * 64 - 1;
  for (int32_t i = 0; i < count; i++) {
    for (int k = 0; k < PROBES; k++) if (!(filter[(probe(keys[i], k) & mask) >> 6] >> (probe(keys[i], k) & 63) & 1)) return false;
  }
  return true;
}

typedef struct { uint64_t *items; size_t room, count; } Keys;
static void add_key(void *context, uint64_t key) {
  Keys *keys = context;
  if (!key) key = 1;
  if (keys->count * 2 >= keys->room) {
    Keys old = *keys;
    keys->room = old.room ? old.room * 2 : 1 << 12;
    keys->items = AZA_ARRAY(uint64_t, keys->room);
    keys->count = 0;
    for (size_t i = 0; i < old.room; i++) if (old.items[i]) add_key(keys, old.items[i]);
    free(old.items);
  }
  size_t at = (size_t)key & (keys->room - 1);
  while (keys->items[at] && keys->items[at] != key) at = (at + 1) & (keys->room - 1);
  keys->count += !keys->items[at];
  keys->items[at] = key;
}

void words_make(AzaBuf *out, const AzaBuf *text, const WordsPart *parts, int32_t count) {
  Keys keys = {0};
  for (int32_t i = 0; i < count; i++) text_keys(aza_bytes(aza_all(text).at + parts[i].at, parts[i].length), add_key, &keys);
  Head head = {.parts = (uint32_t)count, .filter = 1, .text = text->length, .units = text_units(aza_all(text))};
  memcpy(head.magic, MAGIC, sizeof head.magic);
  while (head.filter * 64ull < keys.count * 8) head.filter *= 2;
  aza_clear(out);
  aza_room(out, whole_size(&head));
  aza_add(out, aza_bytes(&head, sizeof head));
  if (count) aza_add(out, aza_bytes(parts, (size_t)count * sizeof *parts));
  uint64_t *filter = aza_add_space(out, (size_t)head.filter * 8), mask = head.filter * 64ull - 1;
  for (size_t i = 0; i < keys.room; i++) {
    for (int k = 0; keys.items[i] && k < PROBES; k++) filter[(probe(keys.items[i], k) & mask) >> 6] |= 1ull << (probe(keys.items[i], k) & 63);
  }
  aza_add(out, aza_all(text));
  free(keys.items);
}

static void words_end(void *snap) {
  Words *w = snap;
  if (w->mapped) munmap((void *)w->head, w->size);
  else free((void *)w->head);
}

// Whole, and nothing in it points outside.
static bool is_whole(const Head *h, size_t size) {
  if (size < sizeof *h || memcmp(h->magic, MAGIC, sizeof h->magic) || !h->filter || (h->filter & (h->filter - 1)) || h->text > size || whole_size(h) != size) return false;
  for (uint32_t i = 0; i < h->parts; i++) if ((uint64_t)parts_of(h)[i].at + parts_of(h)[i].length > h->text) return false;
  return true;
}

static const Words *words_new(const void *at, size_t size, bool mapped) {
  Words *w = aza_snap_new(sizeof *w, words_end);
  *w = (Words){at, size, mapped};
  return w;
}

const Words *words_open(const char *path) {
  int file = open(path, O_RDONLY | O_CLOEXEC);
  struct stat about;
  if (file < 0) return NULL;
  void *at = fstat(file, &about) == 0 && about.st_size >= (off_t)sizeof(Head) ? mmap(NULL, (size_t)about.st_size, PROT_READ, MAP_PRIVATE, file, 0) : MAP_FAILED;
  close(file);
  if (at == MAP_FAILED) return NULL;
  size_t size = (size_t)about.st_size;
  if (is_whole(at, size)) return words_new(at, size, true);
  munmap(at, size);
  return NULL;
}

const Words *words_of(AzaBuf *whole) {
  const Words *w = words_new(whole->at, whole->length, false);
  *whole = (AzaBuf){0};
  return w;
}

// ---- a book as text, by chapter or by PDF page

static void read_epub_words(const char *path, AzaBuf *text, WordsPart **parts, int32_t *count, AzaCancel *cancel) {
  const ReadEpub *book = read_epub(path, NULL);
  if (!book) return;
  const ReadSource *source = read_source(book, 0);
  ReadLook look;
  memset(&look, 0, sizeof look);
  look.size = 16;
  look.leading = 1.5f;
  *count = book->part_count;
  *parts = AZA_ARRAY(WordsPart, (size_t)*count + 1);
  AzaBuf units = {0};
  for (int32_t i = 0; i < *count && !aza_cancelled(cancel) && text->length < MOST_TEXT; i++) {
    const ReadChapter *c = read_source_chapter(source, i, &look);
    uint32_t from = (uint32_t)text->length;
    if (c && c->length) {
      aza_clear(&units);
      uint16_t *at = aza_add_space(&units, (size_t)c->length * 2);
      read_chapter_words(c, (ReadSpan){0, c->length}, at);
      text_add_units(text, at, c->length);
    }
    (*parts)[i] = (WordsPart){from, (uint32_t)text->length - from};
    aza_snap_drop(c);
  }
  aza_free(&units);
  aza_snap_drop(source);
  aza_snap_drop(book);
}

static void read_pdf_words(const char *path, AzaBuf *text, WordsPart **parts, int32_t *count, AzaCancel *cancel) {
  const ReadPdf *pdf = read_pdf(path, NULL);
  if (!pdf) return;
  *count = read_pdf_pages(pdf);
  *parts = AZA_ARRAY(WordsPart, (size_t)*count + 1);
  for (int32_t i = 0; i < *count && !aza_cancelled(cancel) && text->length < MOST_TEXT; i++) {
    int32_t length = 0;
    const uint16_t *units = read_pdf_text(pdf, i, &length);
    uint32_t from = (uint32_t)text->length;
    if (units && length > 0) text_add_units(text, units, length);
    (*parts)[i] = (WordsPart){from, (uint32_t)text->length - from};
  }
  aza_snap_drop(pdf);
}

// ---- all of them

typedef struct Entry {
  char id[65];
  const Words *words;
  bool busy;                                                    // being read
  bool seen;                                                    // still in the library
} Entry;

enum { READERS = 4 };
struct Index {
  ReadLibrary *l;
  char *folder;
  pthread_mutex_t lock;                                         // of all that follows
  pthread_cond_t changed;
  Entry **entries;                                              // by ID
  int32_t count, room;
  int32_t running, hurries;
  char first[65];                                               // whom somebody waits for
  uint64_t looks;
  bool resting, stopping, loading, loaded;
  AzaPool *pool;
  AzaCancel *cancel;
};

static Entry *entry_of(Index *x, const char *id, bool make) {
  int32_t at;
  READ_PARTITION(at, x->count, i, strcmp(x->entries[i]->id, id) < 0);
  if (at < x->count && !strcmp(x->entries[at]->id, id)) return x->entries[at];
  if (!make) return NULL;
  if (x->count == x->room) x->entries = aza_grow(x->entries, aza_times((size_t)(x->room = x->room ? x->room * 2 : 64), sizeof *x->entries));
  memmove(x->entries + at + 1, x->entries + at, (size_t)(x->count++ - at) * sizeof *x->entries);
  Entry *e = AZA_NEW(Entry);
  strlcpy(e->id, id, sizeof e->id);
  return x->entries[at] = e;
}

static void entry_path(const Index *x, const char *id, char path[1024]) { snprintf(path, 1024, "%s/%s", x->folder, id); }

// What there is from before. Until it's looked through nobody asks for a book to be read again.
static void load(Index *x) {
  aza_make_folders(x->folder, NULL);
  DIR *folder = opendir(x->folder);
  AZA_LIST(Entry) found = {0};
  for (struct dirent *entry; folder && (entry = readdir(folder));) {
    char path[1024];
    if (!is_file_hash(entry->d_name)) continue;
    Entry e = {0};
    strlcpy(e.id, entry->d_name, sizeof e.id);
    entry_path(x, e.id, path);
    e.words = words_open(path);
    if (!e.words) unlink(path);
    else AZA_PUSH(&found, e);
  }
  if (folder) closedir(folder);
  pthread_mutex_lock(&x->lock);
  for (size_t i = 0; i < found.count; i++) {
    Entry *e = entry_of(x, found.items[i].id, true);
    e->words = found.items[i].words;
  }
  x->loaded = true;
  pthread_cond_broadcast(&x->changed);
  pthread_mutex_unlock(&x->lock);
  free(found.items);
}

// How long books are is known with their words.
static void say_units(Index *x, const Words *words, const char *id) {   // words NULL: of all there are
  ReadLibrary *l = x->l;
  AZA_LIST(Entry) all = {0};
  if (words) {
    Entry e = {.words = words};
    strlcpy(e.id, id, sizeof e.id);
    AZA_PUSH(&all, e);
  } else {
    pthread_mutex_lock(&x->lock);
    for (int32_t i = 0; i < x->count; i++) {
      if (!aza_snap_hold(x->entries[i]->words)) continue;
      AZA_PUSH(&all, *x->entries[i]);
    }
    pthread_mutex_unlock(&x->lock);
  }
  os_unfair_lock_lock(&l->lock);
  for (size_t i = 0; i < all.count; i++) {
    Kept *k = kept_find(&l->memory, all.items[i].id);
    if (k) kept_units(&l->memory, k, words_units(all.items[i].words, k->is.format == READ_PDF_FILE));
  }
  library_settle(l);
  os_unfair_lock_unlock(&l->lock);
  library_raise(l);
  for (size_t i = 0; !words && i < all.count; i++) aza_snap_drop(all.items[i].words);
  free(all.items);
}

// Which book to read next, with the lock held: the one waited for, then the one read last. Answers how many there are.
static int32_t pick(Index *x, const ReadShelves *s, const ReadBook **out) {
  int32_t left = 0;
  int64_t newest = 0;
  *out = NULL;
  for (int32_t i = 0; i < x->count; i++) x->entries[i]->seen = false;
  for (int32_t i = 0; i < s->count; i++) {
    const ReadBook *b = &s->books[i];
    Entry *e = entry_of(x, b->id, false);
    if (e) e->seen = true;
    if (!b->here || !is_file_hash(b->id) || (e && e->words)) continue;
    left++;
    if (e && e->busy) continue;
    int64_t when = !strcmp(b->id, x->first) ? INT64_MAX : b->read ? b->read : b->added;
    if (!*out || when > newest) *out = b, newest = when;
  }
  return left;
}

// Books that are gone, with the lock held.
static void clear_gone(Index *x) {
  int32_t kept = 0;
  for (int32_t i = 0; i < x->count; i++) {
    Entry *e = x->entries[i];
    if (e->seen || e->busy) {
      x->entries[kept++] = e;
      continue;
    }
    char path[1024];
    entry_path(x, e->id, path);
    unlink(path);
    aza_snap_drop(e->words);
    free(e);
  }
  x->count = kept;
}

static void say_left(ReadLibrary *l, int32_t left) {
  os_unfair_lock_lock(&l->lock);
  bool other = l->memory.now.indexing != left;
  if (other) {
    l->memory.now.indexing = left;
    l->memory.dirty = true;
    library_settle(l);
  }
  os_unfair_lock_unlock(&l->lock);
  if (other) library_raise(l);
}

static const Words *read_words(Index *x, const char *id, ReadFormat format) {
  char path[1024];
  AzaBuf text = {0}, whole = {0};
  WordsPart *parts = NULL;
  int32_t count = 0;
  library_file(x->l, id, path);
  if (format == READ_PDF_FILE) read_pdf_words(path, &text, &parts, &count, x->cancel);
  else read_epub_words(path, &text, &parts, &count, x->cancel);
  const Words *words = NULL;
  if (!aza_cancelled(x->cancel)) {
    words_make(&whole, &text, parts, count);
    entry_path(x, id, path);
    // With no room on the disk they stay in memory. One that can't be read has none, and isn't tried again.
    if (aza_write_file(path, aza_all(&whole), NULL)) words = words_open(path);
    if (!words) words = words_of(&whole);
  }
  aza_free(&whole);
  aza_free(&text);
  free(parts);
  return words;
}

static void go_on(void *context);

// With the lock held.
static void run_some(Index *x) {
  int32_t most = x->hurries ? READERS : 1;
  while (x->running < most && !x->stopping) {
    x->running++;
    if (!aza_run(x->pool, go_on, x)) {
      x->running--;
      return;
    }
  }
}

static void go_on(void *context) {
  Index *x = context;
  pthread_mutex_lock(&x->lock);
  bool load_now = !x->loading;
  x->loading = true;
  pthread_mutex_unlock(&x->lock);
  if (load_now) load(x), say_units(x, NULL, NULL), match_warm();
  for (;;) {
    bool saves = system_saves_power(), opened;
    os_unfair_lock_lock(&x->l->lock);
    opened = x->l->began;
    os_unfair_lock_unlock(&x->l->lock);
    const ReadBook *book = NULL;
    pthread_mutex_lock(&x->lock);
    const ReadShelves *s = read_library(x->l);                  // no older than any words there are: what isn't in it is gone
    uint64_t looks = x->looks;
    int32_t left = x->loaded && opened ? pick(x, s, &book) : 0;
    if (x->loaded && opened) clear_gone(x);
    // Someone who searches is answered, whatever the battery says.
    if (x->stopping || x->resting || (saves && !x->hurries)) book = NULL;
    if (book) entry_of(x, book->id, true)->busy = true;
    bool hurries = x->hurries > 0;
    if (book && hurries) run_some(x);
    pthread_mutex_unlock(&x->lock);
    say_left(x->l, left);
    // For nobody unless somebody waits.
    pthread_set_qos_class_self_np(hurries ? QOS_CLASS_USER_INITIATED : QOS_CLASS_UTILITY, 0);
    const Words *words = book ? read_words(x, book->id, book->format) : NULL;
    if (words) say_units(x, words, book->id);
    pthread_mutex_lock(&x->lock);
    if (book) {
      Entry *e = entry_of(x, book->id, true);
      e->busy = false;
      if (words && !e->words) e->words = words, words = NULL;
      pthread_cond_broadcast(&x->changed);
    }
    bool over = x->stopping || (!book && x->looks == looks);
    if (over) x->running--, pthread_cond_broadcast(&x->changed);
    pthread_mutex_unlock(&x->lock);
    aza_snap_drop(words);
    aza_snap_drop(s);
    if (over) return;
  }
}

void index_look(Index *x) {
  pthread_mutex_lock(&x->lock);
  x->looks++;
  run_some(x);
  pthread_mutex_unlock(&x->lock);
}

void index_rest(Index *x, bool rests) {
  pthread_mutex_lock(&x->lock);
  x->resting = rests;
  pthread_mutex_unlock(&x->lock);
  if (!rests) index_look(x);
}

void index_hurry(Index *x, const char *first, bool on) {
  pthread_mutex_lock(&x->lock);
  x->hurries += on ? 1 : -1;
  if (on && first) strlcpy(x->first, first, sizeof x->first);
  if (on) x->looks++, run_some(x);
  pthread_mutex_unlock(&x->lock);
}

static void wake_all(void *context) {
  Index *x = context;
  pthread_mutex_lock(&x->lock);
  pthread_cond_broadcast(&x->changed);
  pthread_mutex_unlock(&x->lock);
}

const Words *index_words(Index *x, const char *id, AzaCancel *wait) {
  AzaStop stop = {.stop = wake_all, .context = x};
  if (wait) aza_on_cancel(wait, &stop);
  pthread_mutex_lock(&x->lock);
  for (;;) {
    const Entry *e = entry_of(x, id, false);
    const Words *words = e ? aza_snap_hold(e->words) : NULL;
    // With nobody at work it won't come: it isn't here, or the app rests.
    if (words || !wait || aza_cancelled(wait) || x->stopping || !x->running) {
      pthread_mutex_unlock(&x->lock);
      if (wait) aza_uncancel(wait, &stop);
      return words;
    }
    pthread_cond_wait(&x->changed, &x->lock);
  }
}

void index_forget(Index *x, const char *id) {
  char path[1024];
  entry_path(x, id, path);
  pthread_mutex_lock(&x->lock);
  Entry *e = entry_of(x, id, false);
  const Words *words = e ? e->words : NULL;
  if (e) e->words = NULL;
  unlink(path);
  pthread_mutex_unlock(&x->lock);
  aza_snap_drop(words);
  index_look(x);
}

Index *index_new(ReadLibrary *l, const char *caches) {
  Index *x = AZA_NEW(Index);
  x->l = l;
  AzaBuf folder = {0};
  aza_add_format(&folder, "%s/words", caches);
  x->folder = folder.at;
  pthread_mutex_init(&x->lock, NULL);
  pthread_cond_init(&x->changed, NULL);
  x->pool = aza_pool_new("words", READERS);
  x->cancel = aza_cancel_new(NULL);
  // The index before this one: as large as all the books' text, and nobody else would ever clear it.
  static const char *const before[] = {"words.sqlite", "words.sqlite-wal", "words.sqlite-shm"};
  for (int i = 0; i < 3; i++) {
    char path[1024];
    snprintf(path, sizeof path, "%s/%s", caches, before[i]);
    unlink(path);
  }
  return x;
}

void index_stop(Index *x) {
  pthread_mutex_lock(&x->lock);
  x->stopping = true;
  pthread_cond_broadcast(&x->changed);
  pthread_mutex_unlock(&x->lock);
  aza_cancel(x->cancel);
  aza_pool_stop(x->pool);
}

void index_free(Index *x) {
  for (int32_t i = 0; i < x->count; i++) {
    aza_snap_drop(x->entries[i]->words);
    free(x->entries[i]);
  }
  aza_pool_close(x->pool);
  aza_cancel_drop(x->cancel);
  pthread_mutex_destroy(&x->lock);
  pthread_cond_destroy(&x->changed);
  free(x->entries);
  free(x->folder);
  free(x);
}
