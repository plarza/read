// A file somebody adds: what it is goes by its bytes, not its name. It's kept first and read then, so that what's said of a book is said of the very file that has its name.
#include "library_inside.h"
#include "page/picture.h"
#include "pdf/pdf.h"
#include <fcntl.h>
#include <unistd.h>

typedef struct {
  ReadLibrary *l;
  char *path, *id;                                              // id: the book a cover is for
  ReadDone done;
  void *context;
} Adding;

static AzaStr name_of(const char *path) {
  const char *slash = strrchr(path, '/');
  return aza_str(slash ? slash + 1 : path);
}

static AzaStr extension_of(AzaStr name) {
  for (size_t i = name.length; i > 1; i--) if (name.at[i - 1] == '.') return aza_from(name, i);
  return AZA_STR("");
}

static bool format_of(const char *path, ReadFormat *format, AzaError *error) {
  int file = open(path, O_RDONLY | O_CLOEXEC);
  if (file < 0) return aza_fail(error, AZA_FAILED, "This file can't be read.");
  char head[4] = {0};
  ssize_t got = read(file, head, sizeof head);
  close(file);
  if (got == 4 && !memcmp(head, "%PDF", 4)) return *format = READ_PDF_FILE, true;
  if (got >= 2 && !memcmp(head, "PK", 2)) return *format = READ_EPUB_FILE, true;
  if (!got) return aza_fail(error, AZA_FAILED, "This file is empty.");
  AzaStr extension = extension_of(name_of(path));
  if (!extension.length) return aza_fail(error, AZA_FAILED, "Read opens EPUB and PDF files.");
  char lower[32];
  size_t i = 0;
  for (; i < extension.length && i < sizeof lower - 1; i++) lower[i] = (char)(extension.at[i] >= 'A' && extension.at[i] <= 'Z' ? extension.at[i] + 32 : extension.at[i]);
  lower[i] = 0;
  if (!strcmp(lower, "epub")) return aza_fail(error, AZA_FAILED, "This file isn't an EPUB, only called one.");
  if (!strcmp(lower, "pdf")) return aza_fail(error, AZA_FAILED, "This file isn't a PDF, only called one.");
  return aza_fail(error, AZA_FAILED, "Read opens EPUB and PDF files, not .%s.", lower);
}

// What the file says of itself. NULL: it can't be read, and `error` says why.
static Done *look_inside(const char *path, const char *id, ReadFormat format, AzaStr name, AzaBuf *cover, AzaError *error) {
  Done *d = done_new(DO_BOOK, id);
  AzaBuf title = {0}, author = {0}, language = {0};
  AzaStr extension = extension_of(name);
  AzaStr plain = extension.length ? aza_upto(name, name.length - extension.length - 1) : name;
  bool good;
  if (format == READ_EPUB_FILE) {
    const ReadEpub *book = read_epub(path, error);
    good = book != NULL;
    if (good) {
      read_tidy_title(&title, book->title, plain);
      read_tidy_authors(&author, book->authors, book->author_count);
      if (read_tidy_language(&language, book->language)) d->book.d.language = aza_put_text(&d->arena, aza_all(&language));
      if (cover) read_cover(book, cover);
    }
    aza_snap_drop(book);
  } else {
    const ReadPdf *pdf = read_pdf(path, error);
    good = pdf && (read_pdf_pages(pdf) > 0 || aza_fail(error, AZA_MALFORMED, "This PDF can't be opened."));
    if (good) {
      AzaStr by = read_pdf_author(pdf);
      read_tidy_title(&title, read_pdf_title(pdf), plain);
      read_tidy_authors(&author, &by, 1);
      if (cover) read_pdf_cover(pdf, cover);
    }
    aza_snap_drop(pdf);
  }
  d->book.format = format;
  d->book.added = aza_now_ms();
  d->book.d.title = aza_put_text(&d->arena, aza_all(&title));
  d->book.d.author = aza_put_text(&d->arena, aza_all(&author));
  aza_free(&title);
  aza_free(&author);
  aza_free(&language);
  if (good) return d;
  done_free(d);
  return NULL;
}

// In words, where it's the disk's fault.
static void say_why(AzaError *error) {
  if (error->problem == AZA_FULL) strlcpy(error->message, "There's no room left on this device.", sizeof error->message);
}

static bool is_here_already(ReadLibrary *l, const char *id) {
  const ReadShelves *s = read_library(l);
  const ReadBook *b = read_book(s, id);
  bool here = b && b->cover;
  aza_snap_drop(s);
  return here;
}

static Done *add(const Adding *a, AzaError *error) {
  ReadFormat format;
  char hash[65], picture[65], kept[1024];
  if (!format_of(a->path, &format, error)) return NULL;
  // One that can't be read isn't kept at all.
  Done *d = look_inside(a->path, "", format, name_of(a->path), NULL, error);
  if (!d) return NULL;
  done_free(d);
  if (!aza_sync_add_file(a->l->sync, a->path, hash, error)) return NULL;
  library_file(a->l, hash, kept);
  AzaBuf cover = {0};
  // The same file again is the same book: it has a cover already.
  d = look_inside(kept, hash, format, name_of(a->path), is_here_already(a->l, hash) ? NULL : &cover, NULL);
  if (!d) {
    aza_fail(error, AZA_FAILED, "The file changed while it was being added.");
  } else {
    d->book.size = aza_file_size(kept);
    if (cover.length && aza_sync_add_bytes(a->l->sync, aza_all(&cover), picture, NULL)) d->book.d.cover = aza_put_text(&d->arena, aza_str(picture));
  }
  aza_free(&cover);
  return d;
}

static void end(Adding *a) {
  free(a->path);
  free(a->id);
  free(a);
}

static void add_behind(void *context) {
  Adding *a = context;
  AzaError error = {0};
  Done *d = add(a, &error);
  if (d) {
    d->done = a->done;
    d->context = a->context;
    library_do(a->l, d);
  } else {
    say_why(&error);
    library_tell_done(a->l, a->done, a->context, NULL, &error);
  }
  end(a);
}

static void cover_behind(void *context) {
  Adding *a = context;
  AzaError error = {0};
  AzaBuf bytes = {0}, cover = {0};
  char hash[65];
  bool good = aza_read_file(&bytes, a->path, &error) && (read_cover_jpeg(aza_all(&bytes), &cover) || aza_fail(&error, AZA_MALFORMED, "This picture can't be opened.")) &&
              aza_sync_add_bytes(a->l->sync, aza_all(&cover), hash, &error);
  if (good) {
    Done *d = done_new(DO_COVER, a->id);
    d->other = aza_put_text(&d->arena, aza_str(hash));
    d->done = a->done;
    d->context = a->context;
    library_do(a->l, d);
  } else {
    say_why(&error);
    library_tell_done(a->l, a->done, a->context, NULL, &error);
  }
  aza_free(&bytes);
  aza_free(&cover);
  end(a);
}

static void begin(ReadLibrary *l, const char *path, const char *id, ReadDone done, void *context, AzaWork work) {
  Adding *a = AZA_NEW(Adding);
  *a = (Adding){l, aza_text(aza_str(path)), aza_text(aza_str(id)), done, context};
  if (!aza_run(l->pool, work, a)) end(a);
}

void read_add(ReadLibrary *l, const char *path, ReadDone done, void *context) { begin(l, path, NULL, done, context, add_behind); }
void read_set_cover(ReadLibrary *l, const char *id, const char *picture, ReadDone done, void *context) { begin(l, picture, id, done, context, cover_behind); }
