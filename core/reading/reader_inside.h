// What the parts of the reader share: a book of either kind, opened, and what each kind does its own way.
#pragma once
#include "reader.h"
#include "base/unicode.h"
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <strings.h>

typedef struct ReadKind ReadKind;

// A page kept, so that asking for it again is the same leaf.
typedef struct { const void *set; int32_t part, page; const ReadLeaf *leaf; } ReadNear;
enum { READ_NEAR = 8 };                                         // a power of two

// Where the lines of the contents that lead somewhere inside a chapter begin: found out behind the first page, as each of those chapters has to be laid out for it.
typedef struct { _Atomic bool done; int32_t count; int32_t *at; double *through; } ReadDeep;   // counted. through: how far into the chapter, 0 to 1

// A book's file, open and laid out for one size of page: all that is made before a book is asked for, and stays when it is closed.
typedef struct {
  const ReadKind *kind;
  int32_t parts, first, last;                                   // of an EPUB its chapters, and the first and last of the main flow; a PDF's pages are parts of one page
  float w, h;
  bool scroll;
  bool backwards;                                               // its pages go from right to left

  const ReadEpub *epub;                                         // an EPUB
  const ReadSource *source;
  const ReadEdition *edition;
  ReadLook look;
  ReadGeometry geometry;
  const ReadDeep *deep;                                         // NULL: there are no such lines, or nobody asked yet

  const ReadPdf *pdf;                                           // a PDF
  _Atomic int *words;                                           // counted: whether it has any. 0: nobody knows yet, 1: it has, -1: only pictures

  ReadNear near[READ_NEAR];
  uint32_t nears;
} ReadOpened;

// What a kind of book does its own way. A `set` is a part laid out, held by whoever took it.
struct ReadKind {
  bool exact;                                                   // a place in it is a word, not a page: the anchor gone to stays as it was written
  bool (*open)(ReadOpened *o, const char *path, const char *id, const char *language, AzaError *error);
  void (*close)(ReadOpened *o);
  bool (*lay)(ReadOpened *o, const ReadTypography *t, float w, float h);   // true: its pages are others now
  int32_t (*contents)(const ReadOpened *o, int32_t k, AzaStr *title, int32_t *level, bool *deep);   // the part a line is in, or -1; deep: somewhere inside it. title NULL: only how many lines
  void (*deepen)(ReadOpened *o);                                // finds out where the deep ones are
  const void *(*set)(const ReadOpened *o, int32_t part);        // held; NULL: that part of the file can't be read
  const void *(*some)(const ReadOpened *o, int32_t part, int32_t at);   // the same, or of a very long part only the pages round a unit, where all of it takes longer than a frame
  const void *(*all)(const ReadOpened *o, int32_t part, bool wait);   // held; all of it, or NULL while it isn't there
  bool (*whole)(const void *set);
  void (*near)(const ReadOpened *o, const void *set, int32_t part, ReadSpan shown);   // the reader is there
  int32_t (*pages)(const void *set);
  int32_t (*page_of)(const void *set, int32_t at);
  ReadSpan (*units)(const void *set, int32_t page);
  const uint16_t *(*text)(const void *set, int32_t part, int32_t *length);
  const ReadLeaf *(*leaf)(const ReadOpened *o, const void *set, int32_t part, int32_t page);   // held
  int32_t (*part_of)(AzaStr anchor);                            // or -1
  bool (*find)(const void *set, AzaStr anchor, AzaStr text, ReadSpan *out);   // a point is an empty span. text: what was kept with a highlight, or none
  void (*anchor)(const void *set, int32_t part, int32_t at, AzaBuf *out);
  bool (*anchor_of)(const void *set, int32_t part, ReadSpan span, AzaBuf *out);
  int32_t (*line_at)(const ReadOpened *o, const void *set, int32_t line);   // where a deep line of the contents starts
  int32_t (*link_part)(const ReadOpened *o, AzaStr path);       // or -1
  int32_t (*link_at)(const void *set, AzaStr fragment);
  const ReadLeaf *(*note)(const ReadOpened *o, const void *set, int32_t link, float wide);   // held, or NULL
  double (*progress)(const ReadOpened *o, int32_t part, double through);   // `through` the part, 0 to 1
  int32_t (*part_at)(const ReadOpened *o, double progress, double *through);
  double (*share)(const ReadOpened *o, int32_t part);           // how much of the book a part is
};
extern const ReadKind read_epub_kind, read_pdf_kind;

bool read_opened(ReadOpened *o, ReadFormat format, const char *path, const char *id, const char *language, AzaError *error);
void read_opened_end(ReadOpened *o);
bool read_opened_lay(ReadOpened *o, const ReadTypography *t, float w, float h);
const ReadLeaf *read_opened_leaf(ReadOpened *o, const void *set, int32_t part, int32_t page);   // not held for you: good until eight others were asked for
int32_t read_opened_begins(const ReadOpened *o, const ReadBook *b, double *through);   // the part a book opens in; through: how far into it, or -1 where its anchor says

// ---- the desk (desk.c)
bool read_desk_take(const char *id, ReadOpened *out);           // waits for what is left of making it, not for all of it again
void read_desk_keep(const char *id, ReadOpened *o);             // takes it over
void read_desk_work(AzaWork work, void *context);               // on a thread of its own
bool read_desk_has(const char *id);                             // for a test

// ---- the pace, with the time told (pace.c)
void read_pace_turned_at(int32_t page, double seconds);
void read_pace_load(void);                                      // looks at the preference again
