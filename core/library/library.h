// The books on this device and everything said about them. The same tables, fields and journal as Read 2.0 in Swift and Rust
// (Libraries/data/src/lib.rs): its store.sqlite is opened as it lies, and devices on either follow each other.
//
// Whoever draws looks at snapshots, which never change; a change here shows in the next one at once, is written behind it, and comes back
// from other devices the same way. No call here waits, unless it says so.
#pragma once
#include "../read.h"

typedef enum { READ_YELLOW, READ_GREEN, READ_BLUE, READ_PINK, READ_PURPLE, READ_TINTS } ReadTint;
typedef enum { READ_EPUB_FILE, READ_PDF_FILE } ReadFormat;
typedef struct { const char *id; AzaStr anchor, text; double progress; int64_t made; ReadTint tint; } ReadMarked;   // a highlight, or a bookmark, whose tint says nothing
typedef struct { const char *id; const char *name; int64_t made; int32_t count; } ReadShelf;

typedef struct {
  const char *id;                                               // its file's SHA-256
  ReadFormat format;
  int64_t size, added, read;                                    // ms; read 0: never
  int64_t units;                                                // how long it is: UTF-16 units of all its text once it's in the index, of a PDF 2048 a page. 0: not known yet
  const char *title, *author, *language, *cover;                // language, cover: or NULL
  bool finished;
  bool here, cover_here;                                        // its file is on this device
  bool placed;
  const char *anchor, *chapter;                                 // where it was left: an EPUB CFI, or "page:12" from 0; chapter or NULL
  double progress;                                              // 0 to 1, 1 once finished
  bool started;                                                 // past its first page
  const ReadMarked *highlights;  int32_t highlight_count;       // in the book's own order
  const ReadMarked *bookmarks;   int32_t bookmark_count;
  const int32_t *shelves;        int32_t shelf_count;           // which of the library's
} ReadBook;

typedef enum { READ_NO_ACCOUNT, READ_ASKING, READ_SIGNED_IN, READ_TURNED_AWAY,
  READ_CONFIRMING,                                              // another device answered the QR code, and anyone who saw it could have: `name`, `handle` and `picture` say who. read_sign_in_answer
} ReadAccountState;
typedef struct {
  const ReadBook *books;         int32_t count;                 // by id
  const ReadShelf *shelves;      int32_t shelf_count;           // the oldest first
  int32_t indexing, waiting;                                    // books whose words aren't in the index yet; whose file no device has sent yet
  uint64_t bytes_here;                                          // what its files take
  char problem[256];                                            // "" for none, in words for people
  ReadAccountState account;
  const char *approve;                                          // ASKING: on an iPhone the address of the aza app; on a Mac what the QR code says
  const char *name, *handle, *picture;                          // or NULL; picture: a file
  const char *identity;                                         // the account's ID in hex, or NULL: how people tell theirs from one with the same name
  enum { READ_SYNCING, READ_SYNCED, READ_OFFLINE, READ_FULL, READ_NEWER } sync;   // NEWER: another device has a newer Read
  int64_t synced;                                               // ms; 0: never
  int64_t files_waiting;                                        // still to be sent
} ReadShelves;                                                  // a snapshot, counted

typedef struct ReadLibrary ReadLibrary;
typedef struct {
  const char *folder, *caches;                                  // the first holds `store.sqlite` and `files`
  bool testing;                                                 // never with an account, nor the Keychain
  bool phone;                                                   // it signs in through the aza app on the same device
  void (*changed)(void *context);                               // there is another snapshot; from any thread, but never from within a call to the library
  void (*moved)(void *context, const char *book);               // another device read on in it
  void *context;
} ReadLibraryOptions;
ReadLibrary *read_library_open(const ReadLibraryOptions *options);   // waits for the first snapshot, 2 seconds at most: nobody ever sees an empty library that isn't
void read_library_close(ReadLibrary *l);
const ReadShelves *read_library(ReadLibrary *l);                // held for you; never NULL
const ReadBook *read_book(const ReadShelves *s, const char *id);   // or NULL
bool read_library_file(ReadLibrary *l, const char *hash, char path[1024]);   // where a book or a cover lies; false: not here, and then it's the next one fetched, whatever the network costs

// ---- changing. `done` is called on the library's own thread.
typedef void (*ReadDone)(void *context, const char *id, const AzaError *error);   // error NULL: it went well
void read_add(ReadLibrary *l, const char *path, ReadDone done, void *context);     // the same file again is the same book, back with its marks
void read_remove(ReadLibrary *l, const char *id);               // everywhere
void read_set_title(ReadLibrary *l, const char *id, const char *title);
void read_set_author(ReadLibrary *l, const char *id, const char *author);
void read_set_cover(ReadLibrary *l, const char *id, const char *picture, ReadDone done, void *context);   // a file with any picture
void read_set_finished(ReadLibrary *l, const char *id, bool finished);
void read_keep_place(ReadLibrary *l, const char *id, AzaStr anchor, double progress, AzaStr chapter, bool finished);   // with every page: sent quietly
void read_highlight(ReadLibrary *l, const char *book, AzaStr anchor, AzaStr text, double progress, ReadTint tint);
void read_recolor(ReadLibrary *l, const char *mark, ReadTint tint);
void read_bookmark(ReadLibrary *l, const char *book, AzaStr anchor, AzaStr text, double progress);
void read_unmark(ReadLibrary *l, const char *mark);             // either kind
void read_add_shelf(ReadLibrary *l, const char *name, const char *book, char id[37]);   // book: to be on it, or NULL
void read_rename_shelf(ReadLibrary *l, const char *id, const char *name);
void read_remove_shelf(ReadLibrary *l, const char *id);         // the books stay
void read_put_on_shelf(ReadLibrary *l, const char *book, const char *shelf, bool on);
bool read_library_flush(ReadLibrary *l, uint32_t ms);           // waits until all is written and, with a network, sent
void read_library_woke(ReadLibrary *l);                         // the app came forward, or the network back
void read_library_rests(ReadLibrary *l);                        // it goes to the background: commits, sends, lets go of the file's locks

// ---- the account
void read_sign_in(ReadLibrary *l);                              // then `approve` says what to show
void read_sign_in_end(ReadLibrary *l);                          // never mind
void read_sign_in_answer(ReadLibrary *l, bool mine);            // CONFIRMING: this is my account; or it isn't, and it goes on waiting for the right one
void read_sign_in_lost(ReadLibrary *l);                         // nothing on this phone opened the address in `approve`: `problem` says it takes the aza app
bool read_came_back(ReadLibrary *l, const char *url);           // the aza app's answer; false: that address is something else
void read_sign_out(ReadLibrary *l);                             // sends what waits first, 8 seconds at most

// ---- searching
typedef struct { int32_t book, part; ReadSpan span; AzaStr before, match, after; } ReadHit;   // book: which of the snapshot it was asked with; span: in the part's units
typedef struct { const ReadHit *hits; int32_t count; uint64_t asked; bool all; const ReadShelves *in; } ReadFound;   // counted. all: nothing is still being read for it
// Words in order, whatever stands between them, the last one perhaps unfinished; case and accents don't matter. The next one asked overtakes the last. `book` NULL: all
// of them, 12 a book. A book whose words aren't in the index yet is read itself. `found` may be told more than once, each time with more.
uint64_t read_search(ReadLibrary *l, const char *book, const char *words, void (*found)(void *context, const ReadFound *f), void *context);
int32_t read_search_in(const uint16_t *words, int32_t length, AzaStr query, ReadSpan *out, int32_t most);   // the same rules, in one text

// ---- what a new book says of itself, tidied (tidy.c)
void read_tidy_title(AzaBuf *out, AzaStr title, AzaStr file);
void read_tidy_authors(AzaBuf *out, const AzaStr *names, int32_t count);
bool read_tidy_language(AzaBuf *out, AzaStr language);          // "en-GB"; false: that is no language
int read_compare_titles(const char *a, const char *b);          // "The" left out, numbers by their size, as the Finder sorts
int read_compare_authors(const char *a, const char *b);         // by family name

// ---- settings, where the app has always kept them (the preferences of network.aza.read), and never synced: a phone and a Mac want different sizes (prefs.c)
bool read_pref(const char *key, AzaBuf *out);                   // text, or a number or a switch as text
void read_pref_set(const char *key, const char *text);          // NULL: as it was at first
void read_pref_set_numbers(const char *key, const double *all, int32_t count);   // as a list, which read_pref gives as "[4.5,8]"
bool read_pref_on(const char *key, bool otherwise);
void read_pref_turn(const char *key, bool on);
void read_prefs_apart(const char *name);                        // for a test: settings of its own
