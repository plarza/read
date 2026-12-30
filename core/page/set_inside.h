// What the files that set a chapter share, and nobody else needs.
// A line is made with numbers alone (breaker.c), found its place among the others (set.c, tables.c, pages.c), and is made ready to draw (line.c) only when somebody
// looks at it. All of it speaks of lines as they are read: `x` along a line, `y` from one to the next. Only leaf.c knows that a vertical page's run down and to the left.
#pragma once
#include "set.h"

#include <math.h>
#include <stdatomic.h>

// What drawing a line needs beside its place: more for each space, and how much its letters are widened. A line without either has {0, 1}.
typedef struct { float each, stretch; } SetFit;

// ---- lines (breaker.c)
typedef struct { float left, right; int32_t lines; } SetRoom;   // so many lines stand so much further in: a float is beside them
typedef struct {
  // A place a line may end.
  int32_t end, next;                                            // where its units end, and where the next line's start
  double x, next_x;                                             // how far along the paragraph that is, on one endless line
  float gaps, next_gaps;                                        // spaces before it; what stands between two characters of Japanese counts for a part of one
  float hang, penalty;
  int32_t piece;                                                // which it is in
  bool hyphen, guess;                                           // guess: nobody knows yet whether the word can be broken there
} SetPoint;
typedef struct { SetPoint at; double cost; int32_t from, line, ladder; int8_t ease; } SetNode;   // line: how many end here or before; ladder: how many of the last end in a hyphen
typedef struct {
  ReadType *type;
  const ReadChapter *chapter;
  const ReadPieces *pieces;                                     // NULL: nothing in it is set as words. They are of the paragraphs from `base` on
  int32_t base;
  bool vertical;
  float high;                                                   // no picture goes further across the lines
  float *widths;                                                // of what each paragraph stands in, to be filled in; or NULL
  bool asides;                                                  // a note is being set: what is one is wanted
  bool marked;                                                  // a style in it puts marks beside its characters
  bool annotated;                                               // it is full of readings: all its lines leave room for them, so that they stand even
  AZA_LIST(ReadLine) lines;
  AZA_LIST(SetFit) fits;
  // To work in.
  AzaArena arena;
  AZA_LIST(SetNode) nodes;
  AZA_LIST(SetPoint) points, inside;
  void *segs;
  AZA_LIST(uint8_t) broken;                                     // of each word that was asked for: how many places, and which
  size_t segs_room;
  size_t head;                                                  // the first node a line can still begin at
  float first, rest, space, loosest;
  int32_t shunned;                                              // no line ends at this unit, or -1
  bool guesses;                                                 // words nobody asked for yet are broken anywhere, for now
  bool by_line;                                                 // ways of as many lines are weighed against one another only
  struct { int32_t style; uint32_t hash; int32_t length; float width; } marker;   // the last bullet that was measured
  struct { int32_t style; float size, leading, times, least; ReadMetrics own; } tall;   // least: how high an ordinary line is; own: of the block's type
} SetBreaker;
void set_breaker_free(SetBreaker *b);
// Adds the lines of one paragraph, their y within it. `width`: of what it stands in. `beside`: of its first lines, of the next, and so on; those after have all of it.
void set_paragraph(SetBreaker *b, int32_t paragraph, float width, const SetRoom *beside, int32_t rooms);
// The same paragraph in so many lines, more than it needs, if none of them comes out looser than a first try allows. False: it can't be, and nothing is added. `cost`: a line's, on average.
bool set_longer(SetBreaker *b, int32_t paragraph, float width, int32_t lines, double *cost);
void set_widths(SetBreaker *b, int32_t paragraph, float width, float *least, float *most);   // its widest word; all of it on one line. With its left and right
float set_blank_before(uint16_t unit);                          // the empty half of a bracket that opens, in its own width: at a line's start it stands before the edge
float set_tab(SetBreaker *b, const ReadParagraph *p, int32_t *after);          // how far from a bullet its text starts, and which unit that is
float set_tab_of(const ReadParagraph *p, float bullet);         // so wide a bullet
float set_hanging(const ReadParagraph *p);                      // how far before its text a bullet starts
float set_gap(uint16_t before, uint16_t after);                 // what of a space's share the room between these two takes, 0 for most
#define SET_READING .5f                                         // a reading's size, of what it stands over
#define SET_READING_ROOM .625f                                  // and the room it stands in
void set_above(const ReadChapter *c, ReadSpan span, float *over, float *under);   // the room readings and marks beside characters need
float set_reading(ReadType *t, const ReadChapter *c, int32_t ruby, bool vertical);   // how long one is
// The room each picture in a stretch takes along its line, and across it. `at`: which of the chapter's the first one is.
const float *set_rooms(const SetBreaker *b, const ReadParagraph *p, float width, ReadSpan span, AzaArena *arena, int32_t *at, int32_t *count, float **across);
#define SET_SQUARE .88f                                         // of the square a Japanese or Chinese character stands in, what is above the line
// How far a run reaches above and below the line (or to the right and left of it): such a character is its square, whatever font stands in for the one asked for.
void set_tall(ReadType *t, const ReadChapter *c, const ReadShapedRun *run, bool vertical, float *ascent, float *descent);
// How wide each unit is, whichever way it runs, with the room its readings need. `whole`: where no line may end within one; may be NULL.
float *set_unit_widths(ReadType *t, const ReadChapter *c, const ReadShaped *s, ReadSpan span, bool vertical, AzaArena *arena, bool **whole);

// ---- one after the other (set.c), what stands at the side (floats.c), tables (tables.c), pages (pages.c)
// What stands between two places a column may end: a line; a row of a table; a float and all that is beside it. A line's `y` is from its band's top until that has its place.
typedef struct {
  int32_t line;                                                 // its first
  float gap, high;                                              // room above it that a column's head swallows; and all of it
  float again;                                                  // a table's head, that stands above it if it begins a column
  float cost;                                                   // of a column that ends before it, in lines a column is short, squared, times ten; SET_BREAK: it must
  int32_t table;                                                // or -1
} SetBand;
#define SET_BREAK (-1.f)
#define SET_SECTION (-2.f)                                      // and a page: of a very long chapter a stretch begins here that is set by itself
static inline bool set_ends(float cost) { return cost < 0; }
typedef struct { int32_t cell, band; float x, y, w, h; bool back; } SetCell;   // y from its band's top; back: of a table from the right. band: in its share, until the shares are put together. By where their paragraphs begin
// Paragraphs that are set by one thread.
typedef struct {
  SetBreaker b;
  ReadSpan paragraphs;
  float along;                                                  // how long lines are
  bool scroll;
  float across;                                                 // how far a column goes from line to line; what is torn otherwise must fit in it
  AZA_LIST(SetBand) bands;
  AZA_LIST(SetCell) cells;
  int32_t *firsts;                                              // of each paragraph of the chapter's: its first line, in this share
  float *scales, *lefts;                                        // of each paragraph's type; where what it stands in begins, from the column's edge
  int32_t begun; float less;                                    // the frames round a float that begin with it take so much, which isn't its own
  bool quick;                                                   // it is only tried how high something comes out
  const atomic_bool *stop;
  const bool *cuts;                                             // paragraphs a section begins with, or NULL
  const float *above, *below;                                   // of each: what the edges of the frames that begin and end there take; or NULL
} SetShare;
typedef struct { int32_t cell, beside; } SetIn;                  // what paragraphs stand in: a cell, a float, or -1
// Paragraphs, tables and floats one after the other, as bands, in a column so wide that begins at `x`. `gap`: the room above the first, or below 0: its own.
void set_blocks(SetShare *s, ReadSpan paragraphs, float x, float width, float gap, SetIn in);
// The same as one piece, for a cell or a float: lines and cells from its own corner. How high it is.
float set_piece(SetShare *s, ReadSpan paragraphs, float width, SetIn in);
int32_t set_beside(SetShare *s, int32_t paragraph, int32_t limit, float x, float width, float gap, SetIn in);   // a float that begins there and what is beside it; the paragraph after
void set_table(SetShare *s, int32_t table, float x, float width, float gap);
float set_table_piece(SetShare *s, int32_t table, float width);
void set_table_widths(SetShare *s, int32_t table, float width, float *least, float *most);
void set_stack(SetShare *s, int32_t paragraph, float x, float gap, size_t line);   // the lines from `line` on, as bands
typedef struct { size_t line, cell; ReadSpan paragraphs; } SetPiece;           // what was set since there was so much
static inline SetPiece set_since(const SetShare *s, ReadSpan paragraphs) { return (SetPiece){s->b.lines.count, s->cells.count, paragraphs}; }
void set_move(SetShare *s, const SetPiece *p, float x, float y);
void set_shrink(SetShare *s, const SetPiece *p, float scale);
void set_undo(SetShare *s, const SetPiece *p);
#define SET_PAD .4f                                             // beside a cell's text, in its size
int32_t set_table_at(const ReadChapter *c, int32_t cell, int32_t in);   // the table a cell belongs to, or the one around that: the one that stands in cell `in`
// What a column costs that ends in a block that should be whole; after a heading; and leaves a line alone.
#define SET_TOGETHER_COST 30000.f
#define SET_APART 100000.f
#define SET_ALONE 10000.f
static inline float set_goes_on(const ReadParagraph *p) { return p->heading ? SET_APART : p->together ? SET_TOGETHER_COST : 0; }
float set_begins(const SetShare *s, int32_t paragraph);         // what a column costs that ends before it
void set_scale(SetBreaker *b, size_t line, float scale);        // makes the lines from there on so much smaller, or larger
static inline float set_before(const SetShare *s, int32_t paragraph) { return s->above ? s->above[paragraph] - (paragraph == s->begun ? s->less : 0) : 0; }
static inline float set_after(const SetShare *s, int32_t paragraph) { return s->below ? s->below[paragraph] : 0; }

typedef struct { float x, y, w, h; uint32_t ground, edge[4]; uint8_t edges; float thick[4]; uint32_t written; } SetPlate;   // behind the text: a frame's or a cell's ground, and its borders. edge 0: the ink, thin; written: the colour of the text on it, as the book has it
typedef struct { ReadSpan lines; float down; int32_t column; } SetHead;         // a table's head once more in a column: its lines, moved so much

typedef struct SetMade SetMade;
enum { SET_TOGETHER = 32 };                                     // so many lines are made ready to draw at once
struct ReadSetting {
  ReadType *type;                                               // held
  const ReadChapter *chapter;                                   // held
  ReadGeometry geometry;
  ReadSpan paragraphs;                                          // of the chapter's: all of them, or a note's
  const ReadPieces *pieces;                                     // held; NULL in a vertical one. Of `paragraphs` only
  bool whole;                                                   // all of the chapter, or all of a note
  bool scroll, marked;                                          // marked: there are marks beside characters
  float high;                                                   // no picture goes further across the lines
  float height, along, across;                                  // of a scroll; how long lines are; how far a column goes from line to line
  const ReadLine *lines;         int32_t line_count;
  const SetFit *fits;
  const float *scales;                                          // of each paragraph's type, or NULL
  const float *widths, *lefts;                                  // of what each paragraph stands in, and where it begins; NULL: the column
  const int32_t *firsts;                                        // each paragraph's first line, and after the last one's
  const SetBand *bands;          int32_t band_count;            // NULL: each line is one. `gap` is where it is by now
  const ReadPage *pages;         int32_t page_count;
  const SetPlate *plates;                                       // in the order they lie on one another
  const int32_t *column_plates;                                 // where each column's begin, and the end; NULL: there are none
  const SetHead *heads;          int32_t head_count;            // by column
  AzaArena arena;
  uint32_t lock;
  const SetMade **made;                                         // each SET_TOGETHER lines, or NULL
};
typedef struct {
  ReadSpan paragraphs;
  bool note;                                                    // what it is asked for is set though it is an aside
  bool part;                                                    // a section of the chapter, to be shown until all of it is there
  const atomic_bool *stop;                                      // once it is true, NULL comes back
} SetOnly;
// The arrays may be others afterwards.
void set_pages(ReadSetting *s, SetBand **bands, int32_t *count, ReadLine **lines, SetFit **fits, const SetCell *cells, int32_t cell_count);
const ReadSetting *set_part(ReadType *t, const ReadChapter *c, const ReadGeometry *g, bool scroll, const SetOnly *only);
// A chapter too long to be set within a frame is set in sections, which begin where it would begin a page anyhow, or else after so many pages: so they are the same
// wherever it is opened. Which paragraphs begin one, to be freed; NULL: it is one. And the paragraphs of the one a unit is in.
bool *set_cuts(const ReadChapter *c);
ReadSpan set_section(const ReadChapter *c, int32_t at);
uint32_t set_written(const ReadChapter *c, ReadSpan paragraphs);                 // the colour their first words are written in, or 0
ReadType *set_type(const ReadSource *s, const ReadLook *look);  // held; the same for the same look
int32_t set_line_of(const ReadSetting *s, int32_t at);          // the line a unit is on

// ---- lines ready to draw (line.c)
typedef struct { const void *font; const ReadGlyph *glyphs; int32_t count, style; float up; bool turned; } SetInk;   // from the line's start; up: raised by so much
typedef struct { ReadSpan span; float from, to; bool right_to_left; } SetStretch;   // one way, from its left to its right, along the line
typedef struct { ReadBox box; int32_t style; bool ground; } SetRule;            // an underline, or what lies behind the text: y down from the baseline
typedef struct { int32_t picture; ReadBox box; } SetPicture;
typedef struct {
  const SetInk *inks;            int32_t ink_count;
  const SetStretch *stretches;   int32_t stretch_count;
  const SetRule *rules;          int32_t rule_count;
  const SetPicture *pictures;    int32_t picture_count;
  const float *carets;                                          // where each unit starts, as it is read, and the last one's end
} SetLine;
struct SetMade { SetLine lines[SET_TOGETHER]; };                // counted
const SetMade *set_make(const ReadSetting *s, int32_t group);
const SetMade *set_made(const ReadSetting *s, int32_t group);   // held: made now, or kept from before
