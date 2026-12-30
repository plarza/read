#include "round.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <strings.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include "base/unicode.h"
#include "crypto/sha2.h"

// The books folder: every book of the library is in it under its title, the one read last first, and one taken out of the library is taken off.

enum { MOST_NAME = 96, MOST_NAME_BYTES = 192 };   // characters; the longest name a disk takes is 255 bytes, with what is put after it

static void path_in(char out[PATH], const char *folder, AzaStr name) { snprintf(out, PATH, "%s/%.*s", folder, AZA_ARG(name)); }

static AzaStr stem_of(AzaStr name) {
  while (name.length && name.at[name.length - 1] != '.') name.length--;
  return aza_upto(name, name.length ? name.length - 1 : 0);
}

// A name as a disk that tells no capitals apart takes it.
static bool same_name(AzaStr a, AzaStr b) { return a.length == b.length && strncasecmp(a.at, b.at, a.length) == 0; }

// ---- taking one off

// Its file, and the folder KOReader keeps its settings in beside it, which one of the same title in the other format shares.
static void remove_book(const Dirs *dirs, const Kept *kept, const Path *book) {
  char path[PATH];
  AzaStr stem = stem_of(book->name), end = aza_from(book->name, stem.length + 1);
  path_in(path, dirs->books, book->name);
  unlink(path);
  bool shared = false;
  for (size_t i = 0; i < kept->paths.count; i++) shared |= &kept->paths.items[i] != book && same_name(stem_of(kept->paths.items[i].name), stem);
  if (!shared) {
    snprintf(path, sizeof path, "%s/%.*s.sdr", dirs->books, AZA_ARG(stem));
    aza_remove_tree(path);
    return;
  }
  for (int old = 0; old < 2; old++) {
    snprintf(path, sizeof path, "%s/%.*s.sdr/metadata.%.*s.lua%s", dirs->books, AZA_ARG(stem), AZA_ARG(end), old ? ".old" : "");
    unlink(path);
  }
}

static void remove_gone(const Dirs *dirs, Kept *kept, const Library *l, Outcome *out) {
  size_t stay = 0;
  for (size_t i = 0; i < kept->paths.count; i++) {
    if (find_book(l, kept->paths.items[i].id)) continue;
    remove_book(dirs, kept, &kept->paths.items[i]);
    out->removed++;
  }
  for (size_t i = 0; i < kept->paths.count; i++) if (find_book(l, kept->paths.items[i].id)) kept->paths.items[stay++] = kept->paths.items[i];
  kept->paths.count = stay;
}

// ---- naming one

static bool is_whole(const char *path, const Book *book) {   // KOReader may add to a PDF, and nothing makes one shorter but a power cut
  struct stat is;
  return stat(path, &is) == 0 && is.st_size >= book->size;
}

static bool holds(const char *path, const Book *book) {
  struct stat is;
  int file = open(path, O_RDONLY | O_CLOEXEC);
  bool same = false;
  if (file >= 0 && fstat(file, &is) == 0 && is.st_size > 0 && (!book->size || is.st_size == book->size)) {
    void *bytes = mmap(NULL, (size_t)is.st_size, PROT_READ, MAP_PRIVATE, file, 0);
    if (bytes != MAP_FAILED) {
      uint8_t hash[32], id[32];
      madvise(bytes, (size_t)is.st_size, MADV_SEQUENTIAL);
      aza_sha256(aza_bytes(bytes, (size_t)is.st_size), hash);
      munmap(bytes, (size_t)is.st_size);
      same = aza_from_hex(book->id, id, sizeof id) && memcmp(hash, id, sizeof id) == 0;
    }
  }
  if (file >= 0) close(file);
  return same;
}

// The title without what a disk won't have in a name.
static void add_stem(AzaBuf *out, const Book *book) {
  AzaBuf clean = {0};
  for (AzaStr rest = book->title; rest.length;) {
    AzaStr before = rest;
    uint32_t c = aza_take_char(&rest);
    bool bad = c < 0x20 || (c >= 0x7f && c < 0xa0) || (c < 0x80 && strchr("/\\:*?\"<>|", (int)c));
    if (bad) aza_add_byte(&clean, '_');
    else aza_add(&clean, aza_upto(before, before.length - rest.length));
  }
  AzaStr name = aza_trim(aza_all(&clean));
  while (aza_starts(name, AZA_STR("."))) name = aza_from(name, 1);
  AzaStr rest = name;
  for (int i = 0; i < MOST_NAME && rest.length; i++) {
    AzaStr more = rest;
    aza_take_char(&more);
    if (name.length - more.length > MOST_NAME_BYTES) break;
    rest = more;
  }
  name = aza_upto(name, name.length - rest.length);
  aza_add(out, name.length ? name : aza_upto(book->id, 16));
  aza_free(&clean);
}

// `Title.epub`, or the first `Title (2).epub` that nobody else has: neither another book of the library's nor a file he put there himself. `there`: the book itself
// lies under it already.
static AzaStr name_for(const Dirs *dirs, const Kept *kept, const Book *book, AzaArena *arena, bool *there) {
  AzaBuf stem = {0};
  add_stem(&stem, book);
  const char *end = aza_same(book->format, AZA_STR("pdf")) ? "pdf" : "epub";
  for (int n = 1;; n++) {
    char more[16] = "", path[PATH];
    if (n > 1) snprintf(more, sizeof more, " (%d)", n);
    AzaStr name = aza_put_format(arena, "%s%s.%s", stem.at, more, end);
    bool taken = false;
    for (size_t i = 0; i < kept->paths.count && !taken; i++) taken = same_name(kept->paths.items[i].name, name);
    path_in(path, dirs->books, name);
    if (taken || (aza_exists(path) && !(*there = holds(path, book)))) continue;
    aza_free(&stem);
    return name;
  }
}

// ---- bringing one

static bool copy_file(const char *from, const char *to) {
  int in = open(from, O_RDONLY | O_CLOEXEC), out = in < 0 ? -1 : open(to, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
  bool good = out >= 0;
  AzaBuf buf = {0};
  aza_room(&buf, 1 << 16);
  while (good) {
    ssize_t got = read(in, buf.at, 1 << 16);
    if (got <= 0) {
      good = got == 0;
      break;
    }
    good = write(out, buf.at, (size_t)got) == got;
  }
  int code = errno;
  aza_free(&buf);
  if (in >= 0) close(in);
  if (out >= 0) close(out);
  if (!good) unlink(to);
  errno = code;
  return good;
}

// Out of the library's own folder to its name: written once, not twice, when both are on one disk, as they are on a Kindle.
static bool move_file(const char *from, const char *to) {
  if (rename(from, to) == 0) return true;
  if (errno != EXDEV) return false;
  char part[PATH];
  // It appears under its name only once it's whole.
  snprintf(part, sizeof part, "%s.part", to);
  return copy_file(from, part) && rename(part, to) == 0 && (unlink(from) == 0 || errno == ENOENT);
}

static bool fail_file(AzaError *error, AzaStr name) {
  return aza_fail(error, errno == ENOSPC ? AZA_FULL : AZA_FAILED, "%.*s can't be written: %s", AZA_ARG(name), strerror(errno));
}

// False without an error when no device has sent it yet.
static bool bring(AzaSync *sync, const Dirs *dirs, Kept *kept, const Book *book, AzaStr name, AzaError *error) {
  char to[PATH], from[PATH];
  path_in(to, dirs->books, name);
  for (int again = 0; again < 2; again++) {
    AzaFileState state;
    if (!aza_sync_file(sync, book->id.at, &state, error)) return false;
    if (state.kind == AZA_FILE_WAITING) return false;
    AzaError why = {0};
    if (!aza_sync_fetch(sync, book->id.at, from, NULL, &why)) return why.problem == AZA_MISSING ? false : aza_failed_with(error, why);
    // Kept first, so that a run cut short knows what it finds.
    set_path(kept, book->id, name);
    if (!kept_write(kept, dirs->state, error)) return false;
    if (move_file(from, to)) return true;
    // One that was moved before and has gone since: the library is told, and it's fetched again.
    bool removed;
    if (errno != ENOENT || again || !aza_sync_unload(sync, &book->id.at, 1, &removed, NULL, &why) || !removed) break;
  }
  return fail_file(error, name);
}

// Books that lie in the books folder aren't kept a second time, nor counted as here by the library.
static void let_go(AzaSync *sync, const Dirs *dirs, const Kept *kept, const Library *l, const bool *moved) {
  AzaArena arena = {0};
  AZA_LIST(const char *) ids = {0};
  char folder[PATH];
  snprintf(folder, sizeof folder, "%s/library/files", dirs->state);
  for (size_t i = 0; i < l->books.count; i++) if (moved[i]) AZA_PUSH(&ids, l->books.items[i].id.at);
  DIR *all = opendir(folder);
  for (struct dirent *one; all && (one = readdir(all));) {
    AzaStr name = path_of(kept, aza_str(one->d_name));
    char path[PATH];
    if (!name.at) continue;
    path_in(path, dirs->books, name);
    if (aza_exists(path)) AZA_PUSH(&ids, aza_put_text(&arena, aza_str(one->d_name)));
  }
  if (all) closedir(all);
  if (ids.count) aza_sync_unload(sync, ids.items, ids.count, AZA_PUTS(&arena, bool, ids.count), NULL, NULL);
  free(ids.items);
  aza_arena_free(&arena);
}

typedef struct { const Book *book; int64_t read; } Next;

static int later(const void *a, const void *b) {
  const Next *x = a, *y = b;
  if (x->read != y->read) return x->read > y->read ? -1 : 1;
  if (x->book->added != y->book->added) return x->book->added > y->book->added ? -1 : 1;
  return aza_compare(x->book->id, y->book->id);
}

static Next *in_order(const Library *l, AzaArena *arena) {
  Next *all = AZA_PUTS(arena, Next, l->books.count + 1);
  for (size_t i = 0; i < l->books.count; i++) {
    ReadPlace *places;
    int32_t first, count = places_of(l, l->books.items[i].id, &places, &first, arena);
    all[i].book = &l->books.items[i];
    for (int32_t k = 0; k < count; k++) if (places[k].at > all[i].read) all[i].read = places[k].at;
  }
  qsort(all, l->books.count, sizeof *all, later);
  return all;
}

bool bring_books(AzaSync *sync, const Dirs *dirs, Kept *kept, Outcome *out, AzaError *error) {
  Library l;
  AzaArena arena = {0};
  AzaError first = {0};
  bool good = library_read(sync, &l, error);
  if (good) remove_gone(dirs, kept, &l, out);
  const Next *all = in_order(&l, &arena);
  bool *moved = AZA_PUTS(&arena, bool, l.books.count + 1);
  for (size_t i = 0; good && i < l.books.count; i++) {
    const Book *book = all[i].book;
    char path[PATH];
    AzaStr name = path_of(kept, book->id);
    bool there = false;
    path_in(path, dirs->books, name);
    if (name.at && is_whole(path, book)) continue;
    if (!name.at) name = name_for(dirs, kept, book, &arena, &there);
    if (there) {
      set_path(kept, book->id, name);
      continue;
    }
    AzaError why = {0};
    if (bring(sync, dirs, kept, book, name, &why)) {
      moved[book - l.books.items] = true;
      out->downloaded++;
    } else if (why.problem == AZA_OK) {
      out->waiting++;
    } else {
      // One that is damaged keeps none of the others away; without a network or any room nothing comes.
      if (first.problem == AZA_OK) first = why;
      good = why.problem == AZA_FAILED || why.problem == AZA_MALFORMED;
    }
  }
  if (out->downloaded || good) let_go(sync, dirs, kept, &l, moved);
  library_free(&l);
  aza_arena_free(&arena);
  if (first.problem != AZA_OK) aza_failed_with(error, first);
  return good && first.problem == AZA_OK;
}
