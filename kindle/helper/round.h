// One round of syncing, for the files that do it: kept.c reads the library and keeps what only this Kindle knows, outbox.c takes in what the plugin saw change here,
// books.c brings the books and takes them off, sync.c does the round and writes `library.json`.
//
// KOReader's side speaks XPointers and pages, the library CFIs.
#pragma once
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "base/json.h"
#include "book/epub.h"
#include "helper.h"
#include "library/data.h"
#include "sync/sync.h"
#include "xp.h"

enum { PATH = 1024, WRONG_CLOCK = 1 << 16 };   // ms the clocks may be apart and nobody calls it wrong

// ---- what the library holds

typedef struct { AzaStr id, format, title, author; bool finished; int64_t size, added; } Book;
typedef struct { AzaStr book, id, anchor, text, tint; double progress; int64_t made; bool bookmark; } Mark;
typedef struct { AzaStr book, device; ReadPlace at; } Placed;
typedef struct { AzaStr name, id; } Shelf;
typedef struct { AzaStr shelf, book; } Shelved;

typedef struct {
  AzaArena arena;
  AZA_LIST(Book) books;                  // by id
  AZA_LIST(Mark) marks;                  // by book, then id
  AZA_LIST(Placed) places;               // by book
  AZA_LIST(Shelf) shelves;               // by name, the oldest of one name first
  AZA_LIST(Shelved) shelved;
  char device[17];
} Library;

void library_free(Library *l);
bool library_read(AzaSync *sync, Library *l, AzaError *error);
const Book *find_book(const Library *l, AzaStr id);
const Mark *find_mark(const Library *l, AzaStr book, AzaStr id);
// Where every device is in a book, one after the other from the `first` of the library's places.
int32_t places_of(const Library *l, AzaStr book, ReadPlace **out, int32_t *first, AzaArena *arena);

// ---- what only this Kindle knows: kindle.json

typedef struct { AzaStr id, name; } Path;                                      // a book's file, by name in the books folder
// What was last said to the plugin of a mark, place or finished book, and when it changed, by the Kindle's own clock: the plugin goes by that.
typedef struct { AzaStr key, book, what; int64_t changed; bool gone, bookmark; } Said;

typedef struct {
  AzaArena arena;
  AZA_LIST(Path) paths;                  // both by their first text
  AZA_LIST(Said) said;
  int64_t skew;                          // the node's clock less this one's, when this one is wrong
  int64_t boot;                          // when the Kindle began by the clock that was held against it: another once somebody has set it
  AzaBuf file;                           // as it lies
} Kept;

void kept_read(Kept *kept, const char *folder);
bool kept_write(Kept *kept, const char *folder, AzaError *error);              // only when something is new: every write wears the flash
void kept_free(Kept *kept);
int64_t kept_skew(const Kept *kept);                                           // 0 when the clock was set since
void keep_skew(Kept *kept, int64_t skew);
AzaStr path_of(const Kept *kept, AzaStr id);
void set_path(Kept *kept, AzaStr id, AzaStr name);
Said *said_of(Kept *kept, AzaStr key, bool *new);
void say(Kept *kept, AzaStr key, AzaStr book, AzaStr what, int64_t changed, bool gone, bool bookmark);
AzaStr what_is_said(AzaBuf *buf, AzaStr anchor, AzaStr tint, AzaStr text);    // of a mark

// ---- places turned

typedef struct { const ReadMarkup *ours, *theirs; XpPart *both; int32_t part; } Opened;   // one part of a book at a time, zeroed at first
bool open_part(Opened *o, const ReadEpub *book, int32_t part);                 // false: there is no such, or nothing in it
void close_part(Opened *o);

// A CFI into XPointers for its start and its end, or one XPointer or two into a CFI: `start` alone.
typedef struct Turn { AzaStr from, to; int32_t part; AzaStr start, end; } Turn;

void to_kindle(Turn *t, const ReadMarkup *m, const XpPart *p, AzaArena *arena);
void from_kindle(Turn *t, const ReadMarkup *m, const XpPart *p, AzaArena *arena);
// Part by part, with one in memory at a time. False when the book can't be opened.
bool turn_all(const char *file, Turn **turns, size_t count, void (*turn)(Turn *t, const ReadMarkup *m, const XpPart *p, AzaArena *arena), AzaArena *arena);
const char *colour_of(AzaStr tint);                                            // Read's five as KOReader's, and back
const char *tint_of(AzaStr colour);

// ---- the round
bool take_outbox(AzaSync *sync, const Dirs *dirs, Kept *kept, AzaError *error);
bool bring_books(AzaSync *sync, const Dirs *dirs, Kept *kept, Outcome *out, AzaError *error);
