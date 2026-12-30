// An EPUB, open: what it says about itself, and any file in it.
#pragma once
#include "css.h"
#include "markup.h"
#include "zip.h"

typedef struct { AzaStr path, type; bool linear; uint64_t size; } ReadPart;            // one file of the reading order. linear false: only a link opens it
typedef struct { AzaStr title, path, fragment; int32_t level, part; } ReadEntry;       // a line of the contents page, and which part it is in

typedef struct {
  AzaStr title, language, identifier, cover;                    // cover: its picture's path
  const AzaStr *authors;       int32_t author_count;            // as it spells them
  const ReadPart *parts;       int32_t part_count;
  const ReadEntry *contents;   int32_t content_count;
  const double *starts;                                         // how far through the book each part begins, by length, and then 1
  int32_t first, last;                                          // of the main flow
  bool right_to_left;                                           // its pages turn the other way
  bool fixed;                                                   // rendition:layout pre-paginated
  bool incomplete;                                              // some of the file is missing: what is left reads
  ReadNames *names;
  const ReadZip *zip;
} ReadEpub;                                                     // counted

const ReadEpub *read_epub(const char *path, AzaError *error);   // in words for people: not an EPUB, or copy-protected
bool read_epub_file(const ReadEpub *book, AzaStr path, size_t most, AzaBuf *out);      // scrambled fonts come unscrambled
AzaStr read_epub_type(const ReadEpub *book, AzaStr path);       // its media type, as the package has it
const ReadMarkup *read_epub_markup(const ReadEpub *book, int32_t part);
int32_t read_epub_part(const ReadEpub *book, AzaStr path);      // which part a file is, or -1
int32_t read_epub_entry(const ReadEpub *book, int32_t part);    // the contents line it falls under, or -1
void read_epub_sheet(const ReadEpub *book, AzaStr path, ReadSheet *sheet);   // adds a style sheet, after those it imports
// A link as it is written in a file in `folder`, as a path in the archive and what follows the #.
void read_resolve(AzaArena *arena, AzaStr href, AzaStr folder, AzaStr *path, AzaStr *fragment);
AzaStr read_folder(AzaStr path);
