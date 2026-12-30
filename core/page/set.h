// Lines, pages, and a whole book of them. Justified, a paragraph is broken as a whole (Knuth and Plass); any chapter is there when it is asked for:
// set already, or on the spot, which takes less than a frame. The rest are made behind it, the nearest first.
#pragma once
#include "chapter.h"
#include "leaf.h"
#include "type.h"

// A line as numbers: all that is kept of the lines nobody looks at. On a vertical page `x` and `width` run down and `y` to the left, from the column's top right corner.
// Lines stand in the order of the text; those of a table's row, or of a float and what is beside it, stand side by side.
typedef struct {
  int32_t start, end;                                           // without the spaces it ends in
  int32_t paragraph;
  float x, y, width;                                            // from its column's corner (in a scroll, from the chapter's)
  float height, top, ascent, descent;                           // spacing included; the baseline is `top` below its top
  bool hyphen, last, hard;                                      // ends in a hyphen the book doesn't have; ends its paragraph; ends where the book breaks it
} ReadLine;
typedef struct { ReadSpan columns[2]; int32_t column_count; ReadSpan span; } ReadPage;   // each column's lines; its units, the whole chapter's being on one page or another

typedef struct ReadSetting ReadSetting;                         // a chapter, set. Counted
const ReadSetting *read_set(ReadType *t, const ReadChapter *c, const ReadGeometry *g, bool scroll);
const ReadChapter *read_setting_chapter(const ReadSetting *s);
const ReadGeometry *read_setting_geometry(const ReadSetting *s);
int32_t read_setting_lines(const ReadSetting *s, const ReadLine **out);
int32_t read_setting_pages(const ReadSetting *s, const ReadPage **out);   // a scroll has one
float read_setting_height(const ReadSetting *s);                // of a scroll
int32_t read_setting_page(const ReadSetting *s, int32_t at);    // the page a unit is on
const ReadLeaf *read_setting_leaf(const ReadSetting *s, int32_t page);   // counted; it holds the setting
void read_setting_forget(const ReadSetting *s, ReadSpan near);  // what was made to draw lines far from there

// ---- a book, open: its chapters as text, for a look
typedef struct ReadSource ReadSource;                           // counted
const ReadSource *read_source(const ReadEpub *book, uint64_t key);
const ReadEpub *read_source_book(const ReadSource *s);
const ReadChapter *read_source_chapter(const ReadSource *s, int32_t part, const ReadLook *look);   // NULL: its file can't be read
// The note a link leads to, as a page of its own no wider than `wide`; NULL: it isn't one. For showing it in place.
const ReadLeaf *read_source_note(const ReadSource *s, const ReadChapter *c, int32_t link, const ReadLook *look, float wide);

// ---- all of it, for one look and one size of page
typedef struct ReadEdition ReadEdition;                         // counted
const ReadEdition *read_edition(const ReadSource *s, const ReadLook *look, const ReadGeometry *g, bool scroll, const ReadEdition *after);   // after: what is known from the last one is taken over; or NULL
const ReadSetting *read_edition_part(const ReadEdition *e, int32_t part);    // held; NULL only when the book's file for it can't be read
// As read_edition_part, but of a chapter too long to be set within a frame, that isn't there yet, only the pages from the paragraph `at` is in on. The whole one has
// the same pages there once it is ready, and more before and after them. In a scroll it is always all of it.
const ReadSetting *read_edition_at(const ReadEdition *e, int32_t part, int32_t at);
bool read_setting_whole(const ReadSetting *s);                  // false: it is only such pages, numbered from the first of them
const ReadSetting *read_edition_ready(const ReadEdition *e, int32_t part);   // only if it is there already
void read_edition_near(const ReadEdition *e, int32_t part);     // the reader is there now: the rest is made round it
void read_edition_stop(const ReadEdition *e);                   // another took its place
