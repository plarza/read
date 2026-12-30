// The library between its own files. What is where:
//   kept.c      the library in memory, and the snapshots made of it
//   rows.c      the store read into it, and what was done here written to the store
//   library.c   opening, the thread that writes and reads, and every change
//   fetching.c  files that aren't here yet, and what the network and the battery allow
//   adding.c    a new book, a new cover
//   words.c     the words of every book, in the caches; match.c what a search finds in a text; search.c both together
//   account.c   signing in and out; keychain.c, system.c what only the system knows
//
// Threads. A call from outside takes `lock` for a few microseconds: it changes what's in memory, publishes a snapshot and puts what it did in the queue. The
// library's thread writes the queue and then reads what the store says about the rows that were touched, by us or by another device, so that nothing it reads is
// older than what it wrote; what was done meanwhile is still in the queue, and is done again over what was read. Files, words, searches and the account have
// threads of their own. No lock is held during a read, a write, a request or a callback, and none is taken while another is held but `lock` before a pool's,
// and the account's own three before `lock`: those are held through a request and the Keychain.
#pragma once
#include "account/aza.h"
#include "data.h"
#include "library.h"
#include <os/lock.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>

// ---- in memory (kept.c). All of it with `lock` held, but for the snapshots' ends

// Texts and lists of one book that never change once they're made; freed when the last snapshot that shows them is.
typedef struct Piece {
  struct Piece *next;
  size_t used;
  alignas(16) char bytes[];
} Piece;

typedef struct Shelf {
  struct Shelf *next;
  const char *id;
  const char *name;
  int64_t made;
  int32_t at;                                                   // which in the snapshot
  bool there;
} Shelf;

typedef struct {
  char device[24];
  ReadPlace place;                                              // its texts are in `piece`
  Piece *piece;
} Where;

typedef struct Kept {
  ReadBook is;                                                  // as the next snapshot shows it. Its texts are in the pieces
  const char *id;
  bool there;                                                   // else it was taken out, or only rows about it have come yet
  bool finished;
  int32_t at;                                                   // which in the snapshot
  Piece *named, *details, *marks, *beside;                              // beside: its shelves' numbers
  Where *places;  int32_t place_count;
  Shelf **on;     int32_t on_count;                             // in order of their addresses
} Kept;

typedef struct { const char *title, *author, *language, *cover; } Details;
typedef struct Epoch Epoch;
typedef struct Boards Boards;
enum { CHANGES = 256 };

typedef struct {
  Kept **books;                                                 // all, by id
  int32_t count, room;
  Shelf *shelves;
  ReadShelves now;                                              // the next snapshot, but for its books
  AzaPlace place;
  Epoch *epoch;                                                 // of the last snapshot
  Boards *boards;
  Kept *changed[CHANGES];                                       // the last ones, in a circle
  uint64_t changes, shape;                                      // how many ever; goes up when books come or go
  bool dirty, shape_dirty, shelves_dirty, files_dirty;
  Piece *shelf_piece, *who, *approve;
} Memory;

void kept_begin(Memory *m);
void kept_end(Memory *m);
Kept *kept_find(const Memory *m, const char *id);               // there, or NULL
Kept *kept_any(Memory *m, const char *id);                      // there or not: made if it wasn't known
Shelf *kept_shelf(Memory *m, const char *id);                   // the same
void kept_put(Memory *m, Kept *k, bool there, ReadFormat format, int64_t size, int64_t added);
void kept_details(Memory *m, Kept *k, Details d);
void kept_finish(Memory *m, Kept *k, bool finished);
void kept_file(Memory *m, Kept *k, bool here, bool cover_here);
void kept_units(Memory *m, Kept *k, int64_t units);
void kept_places(Memory *m, Kept *k, const Where *all, int32_t count);   // copied
void kept_place(Memory *m, Kept *k, const char *device, const ReadPlace *place);
int32_t kept_shown(const Kept *k);                              // which of its places stands, or -1
void kept_marks(Memory *m, Kept *k, const ReadMarked *highlights, int32_t highlight_count, const ReadMarked *bookmarks, int32_t bookmark_count);   // in any order
void kept_on(Memory *m, Kept *k, Shelf *const *shelves, int32_t count);
void kept_name(Memory *m, Shelf *s, bool there, const char *name, int64_t made);
void kept_say(Memory *m, Piece **where, const char **at[], const char *const texts[], int32_t count);   // what else the snapshot points to; `at` in `now`
void kept_publish(Memory *m);                                   // if anything is other than in the last one

// ---- what was done here (library.c, rows.c)
typedef enum { DO_TITLE, DO_AUTHOR, DO_COVER, DO_FINISH, DO_PLACE, DO_HIGHLIGHT, DO_BOOKMARK, DO_TINT, DO_UNMARK,
               DO_BOOK, DO_REMOVE, DO_SHELF, DO_NAME, DO_NO_SHELF, DO_ON, DO_OFF, DO_TELL } DoKind;
typedef struct Done {
  struct Done *next;
  AzaArena arena;                                               // of its texts
  DoKind kind;
  const char *id;                                               // the book, the mark or the shelf
  const char *other;                                            // the mark's book; the shelf a book goes on; a cover
  AzaStr text;                                                  // a title, an author, a name
  bool on;
  ReadMarked mark;
  ReadPlace place;
  struct { ReadFormat format; int64_t size, added; Details d; } book;
  ReadDone done;
  void *context;
  AzaError error;                                               // for DO_TELL, and what went wrong writing it
} Done;
Done *done_new(DoKind kind, const char *id);
void done_free(Done *d);
void done_here(ReadLibrary *l, const Done *d);                  // in memory, with `lock` held; twice is as good as once
bool done_there(const Done *d, const char *device, AzaTx *tx);  // in the store
void library_do(ReadLibrary *l, Done *d);                       // takes it over. Without `lock`
void library_do_held(ReadLibrary *l, Done *d);                  // with it

// ---- the store, read (rows.c)
typedef struct { const char *id; Details d; ReadFormat format; int64_t size, added; bool finished; } FoundBook;
typedef struct {
  FoundBook book;                                               // book.id always
  uint8_t parts;                                                // which of these were read
  bool there;
  Where *places;          int32_t place_count, place_room;
  ReadMarked *highlights; int32_t highlight_count, highlight_room;
  ReadMarked *bookmarks;  int32_t bookmark_count, bookmark_room;
  const char **on;        int32_t on_count, on_room;
} Found;
enum { PART_DETAILS = 1, PART_PLACES = 2, PART_MARKS = 4, PART_ON = 8, PART_ALL = 15 };
typedef struct { const char *id, *name; int64_t made; } FoundShelf;
typedef struct { uint8_t table; int64_t row; int32_t book; } FoundRow;
typedef struct {
  AzaArena arena;
  Found *books;           int32_t count, room;                  // by id
  FoundShelf *shelves;    int32_t shelf_count, shelf_room;
  FoundRow *rows;         int32_t row_count, row_room;
  bool everything;                                              // a book that isn't in it isn't there
  bool with_shelves;
} Look;
extern const char *const row_tables[5];                         // books, places, marks, shelved, shelves

// Which book each row was about: a row that's gone says nothing any more. The library's thread's own.
typedef struct { uint64_t *keys; const Kept **books; size_t room, count; } Rows;
bool rows_read(AzaStore *store, Rows *map, const AzaRow *rows, size_t count, bool everything, Look *out, AzaError *error);
void rows_note(Rows *map, const Look *look, const Kept *const *books);   // `books`: as the look has them
void rows_free(Rows *map);
void look_free(Look *look);

// ---- files (fetching.c)
typedef struct Fetching Fetching;
Fetching *fetching_new(ReadLibrary *l);
void fetching_stop(Fetching *f);
void fetching_free(Fetching *f);
void fetching_look(Fetching *f, bool again);                    // something may be missing; again: what wasn't to be had may be by now
void fetching_want(Fetching *f, const char *hash);              // somebody waits for it: first, and on any network
void fetching_rest(Fetching *f, bool rests);
void fetching_network(Fetching *f, bool expensive, bool constrained);
bool library_has(const ReadLibrary *l, const char *hash);       // on the disk
void library_file(const ReadLibrary *l, const char *hash, char path[1024]);
bool is_file_hash(const char *hash);

// ---- the words of books (words.c)
typedef struct Words Words;                                     // of one book, counted: its parts' texts one after the other
typedef struct { uint32_t at, length; } WordsPart;              // where in the text, in bytes
int32_t words_parts(const Words *w);
int64_t words_units(const Words *w, bool pdf);                  // how long the book is
AzaStr words_text(const Words *w, int32_t part);
bool words_have(const Words *w, const uint64_t *keys, int32_t count);   // false: certainly not all of them
void words_make(AzaBuf *out, const AzaBuf *text, const WordsPart *parts, int32_t count);   // the bytes of a file of them
const Words *words_open(const char *path);                      // NULL: none, or not whole, or another version's
const Words *words_of(AzaBuf *whole);                           // takes them over

typedef struct Index Index;
Index *index_new(ReadLibrary *l, const char *caches);
void index_stop(Index *x);
void index_free(Index *x);
void index_look(Index *x);                                      // a book came or went, or there's power again
void index_rest(Index *x, bool rests);
void index_hurry(Index *x, const char *first, bool on);         // somebody waits: the rest are read at once, this one before all. On, and off again
const Words *index_words(Index *x, const char *id, AzaCancel *wait);   // held; NULL: it isn't read yet. `wait` waits until it is, or it's called off
void index_forget(Index *x, const char *id);

// ---- what a search finds in a text (match.c). Text is UTF-8, places in it bytes
enum { QUERY_WORDS = 32, QUERY_LETTERS = 256, WORD_KEY = 8 };
typedef struct { int32_t from, to; bool open; } QueryWord;      // of `letters`. open: ends in a script without spaces, where words begin and end anywhere
typedef struct Query {
  uint32_t letters[QUERY_LETTERS];                              // of all its words, folded
  QueryWord words[QUERY_WORDS];
  int32_t count;
  uint64_t keys[QUERY_WORDS];                                   // each word's first letters, as an index keeps them
  uint8_t low[3][16], high[3][16];                              // which first three bytes a match may begin with, by their halves: a bit for each kind of beginning
  bool anywhere;                                                // it may begin inside a word
} Query;
bool query_make(Query *q, AzaStr typed);                        // false: no words in it
bool query_next(const Query *q, AzaStr text, size_t from, size_t *start, size_t *end);
void text_keys(AzaStr text, void (*key)(void *context, uint64_t key), void *context);   // of every beginning of every word in it, some of them often
size_t text_units(AzaStr text);                                 // how many UTF-16 units it is
void text_add_units(AzaBuf *out, const uint16_t *units, int32_t length);   // as UTF-8, a surrogate alone too
void match_warm(void);                                          // makes the tables of letters, so that nobody waits for them

typedef struct Searching Searching;                             // search.c
Searching *searching_new(ReadLibrary *l);
void searching_stop(Searching *s);
void searching_free(Searching *s);

// ---- the account (account.c)
typedef struct Account Account;
typedef struct {
  const char *app;                                              // "read.aza.network"
  const char *service, *shared;                                 // of the Keychain: "aza.read.aza.network", and "aza", which every app used once
  const char *relay;                                            // "https://read.aza.network/aza"
  const char *pictures;                                         // the folder pictures of people are kept in
} AccountNames;
Account *account_new(ReadLibrary *l, const AccountNames *names);
void account_begin(Account *a);                                 // who was signed in; the library is open
void account_woke(Account *a);
void account_stop(Account *a);
void account_free(Account *a);
void account_synced(Account *a, AzaSyncState state);            // the sync's state is another
const char *account_problem(const Account *a);                  // with `lock` held; "" for none

typedef struct { int32_t status; char message[200]; } KeychainError;   // keychain.c. status 0: none
bool keychain_read(const char *service, const char *name, bool shared, AzaBuf *out, KeychainError *error);   // false: none, or it can't be read, and then `error` says why
bool keychain_write(const char *service, const char *name, AzaStr data, KeychainError *error);
bool keychain_delete(const char *service, const char *name, KeychainError *error);

void pref_set_bytes(const char *key, AzaStr bytes);             // prefs.c: as UserDefaults keeps Data; none: as it was at first
bool system_saves_power(void);                                  // system.c
void system_on_power(void (*changed)(void *context), void *context);   // changed NULL: no more for this context
void system_name(AzaBuf *out);                                  // what the aza app calls this device: 64 plain characters at most
void system_home(AzaBuf *out);
void system_stays(void (*work)(void *context), void *context);  // answers when it's done, and has iOS wait for it before it puts the app to sleep

// ---- all of it
struct ReadLibrary {
  char *folder, *files, *caches;
  bool testing, phone;
  void (*changed)(void *context);
  void (*moved)(void *context, const char *book);
  void *context;

  os_unfair_lock lock;                                          // of all that follows here
  Memory memory;
  Done *queue, **queue_end;
  uint64_t asked, written;                                      // things done here ever, and how many are in the store
  char device[17];
  bool opened, tell, closing, resting;
  bool began;                                                   // what the store has is in memory
  bool stuck;                                                   // the store took nothing the last time
  char problem[256];                                            // the store's
  char file_problem[256];                                       // a download's
  AzaSyncStatus sync_status;
  bool following;                                               // an account

  AzaSync *sync;
  AzaWatch *watch, *watch_files, *watch_account;
  AzaThread *thread;
  AzaSignal *signal;
  _Atomic bool touched, status_moved;
  pthread_mutex_t waiting;                                      // for `opened` and `written`
  pthread_cond_t waited;
  Rows rows;
  AzaPool *pool;                                                // what blocks: adding, letting go of files, flushing
  Fetching *fetching;
  Index *index;
  Searching *searching;
  Account *account;
  void *monitor;                                                // the network
};
ReadLibrary *library_open(const ReadLibraryOptions *options, const AccountNames *names);   // for a test: an account of its own, never the real one
void library_settle(ReadLibrary *l);                            // with `lock` held: what the snapshot says of the account and what's wrong, and publishes it
void library_raise(ReadLibrary *l);
void library_follow(ReadLibrary *l, const char *identity, AzaLog log);   // the account's journal; from one thread at a time
void library_unfollow(ReadLibrary *l);
void library_discard(ReadLibrary *l, const char *id, const char *cover);   // a book is gone: its words, and its files if the account has them
void library_tell_done(ReadLibrary *l, ReadDone done, void *context, const char *id, const AzaError *error);   // on the library's thread
