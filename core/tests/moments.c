// Moments between two threads that come once in ten thousand times: what each of them does is done here one after the other, in the worst order. It has the library's
// own file in it, for what nobody else can call.
#include "library/library.c"

#include "library_books.h"

static bool put_book(AzaTx *tx, void *context) {
  const AzaSet fields[] = {{"format", aza_value_str(AZA_STR("epub"))}, {"title", aza_value_str(AZA_STR("Far"))}, {"author", aza_value_str(AZA_STR(""))}, {"file", aza_value_str(aza_str(context))}};
  aza_insert(tx, "books", aza_str(context), fields, 4);
  return aza_db_good(aza_tx_db(tx));
}

static bool is_here(ReadLibrary *l, const char *id) {
  const ReadShelves *s = read_library(l);
  const ReadBook *b = read_book(s, id);
  bool here = b && b->here;
  aza_snap_drop(s);
  return here;
}

// The folder was looked through, then the download ended and said so, and then what was found is taken in.
static void a_book_that_comes_while_the_store_is_read_is_here(void) {
  ReadLibrary *l = test_library("comes", NULL, NULL, NULL);
  char hash[65];
  CHECK(aza_sync_add_bytes(l->sync, AZA_STR("the words of a book"), hash, NULL) && aza_sync_write(l->sync, put_book, hash, NULL));
  UNTIL(is_here(l, hash));
  Found f = {.book = {.id = hash, .d = {.title = "Far", .author = ""}}, .parts = PART_DETAILS, .there = true};
  News news = {0};
  lock(l);
  take_in(l, &f, (Here){0}, kept_find(&l->memory, hash), false, &news);
  library_settle(l);
  unlock(l);
  CHECK(is_here(l, hash));
  read_library_close(l);
}

int main(void) {
  if (!test_begin()) return 1;
  RUN(a_book_that_comes_while_the_store_is_read_is_here);
  aza_remove_tree(test_folder);
  return DONE();
}
