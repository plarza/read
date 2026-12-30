// One chapter as text: what the pages show, and how each unit of it maps back to the markup, so that a CFI finds its words and the words
// on a page give their CFI.
#pragma once
#include "../book/cfi.h"
#include "../book/css.h"
#include "look.h"
#include "picture.h"

// Where text came from unchanged: `length` units of a node, from `dom` in it, stand at `out`.
typedef struct { int32_t node, dom, out, length; } ReadRun;

// Everything about a run of text that a font and a drawing need. Alike ones are one, in `styles`.
typedef struct {
  float size, shift;                                            // shift: raised by so much
  float letters, words;                                         // more room between them
  int32_t family;                                               // which of the sheet's lists, or -1
  int32_t link;                                                 // which of the chapter's links, or -1
  uint32_t color, ground;                                       // 0xaarrggbb; a 0: none said. Only used with "Original", and only where it can be read on the paper: whoever draws sees to it
  bool bold, italic, mono, small_caps, underline, strike;
  bool upright, combine;                                        // in vertical text: letters that stand; a few digits side by side
  uint8_t emphasis;                                             // 0 none, 1 dots, 2 sesame: marks beside each character
} ReadTextStyle;
typedef struct { int32_t at, style; } ReadStyled;               // a style begins here, and goes on to the next one

typedef enum { READ_START, READ_CENTER, READ_END, READ_JUSTIFIED } ReadAlign;   // END: the side reading ends on

// A block's settings. Its text ends with a line feed that isn't drawn.
typedef struct {
  ReadSpan span;
  float left, right;                                            // from the column's edges
  float first;                                                  // more for the first line, where reading starts
  float before;                                                 // room above, collapsed as CSS does
  float size, leading;
  float high;                                                   // at least so tall, or 0
  int32_t style;                                                // the block's own
  int32_t cell;                                                 // which of `cells` it is in, or -1: the innermost
  int32_t box;                                                  // the innermost of `boxes` it is in, or -1
  int32_t beside;                                               // which of `floats` it is the inside of, or -1
  ReadAlign align;
  bool hyphens, heading, pre, right_to_left;
  bool marker;                                                  // starts with a bullet or number and a tab, which hang beside the text
  bool plain;                                                   // words and spaces only: no picture, line break or tab in it but its marker's
  bool page_before, page_after, together;                       // a page begins here; ends here; its lines stay on one
  bool with_next;                                               // it stays on the page with the paragraph after it, as a heading does: a picture and its words
  bool aside;                                                   // a note a link here leads to: it isn't in the flow, only shown in place. It takes no room and no line there
  bool cap;                                                     // large first letters, standing in a float: the paragraph after goes on where they end
  uint8_t clear;                                                // below the floats at the left (1), at the right (2)
} ReadParagraph;
// A cell and a float are columns of their own: `left`, `right` and `first` of what is in one, paragraphs and frames, are from its edges, not from the chapter's. A cell's
// room to its edges is up to whoever sets it. Each cell is one paragraph at least, unless it is empty (its span is, too). A cell may hold floats and one more table, whose cells come
// before its own in `cells`; a float holds no float. What is deeper is set as blocks, and so is a table that only lays out a page. A table's caption is a paragraph before it.
// A paragraph's `left` and `right` have the room of its frames in them already; `before` hasn't: those are added above a frame's first line and below its last.
// In a chapter that is `vertical`, left is above, right is below, and before is to the right (`from_left`: to the left); `edges` are turned the same way: 1 is the right side, 2 below.

typedef struct { int32_t table, row, column, rows, columns; ReadAlign align; uint8_t middle; bool head; ReadSpan paragraphs; uint32_t ground; uint8_t edges; float wide; } ReadCell;   // middle: 0 top, 1 middle, 2 bottom; edges: top 1, right 2, bottom 4, left 8; wide: a share of the table, or 0
typedef struct { ReadSpan cells; int32_t rows, columns, head_rows; float left, right, wide; bool edges, collapsed; ReadSpan paragraphs; int32_t cell, beside; } ReadTable;   // wide: a share of the column, or 0: as it needs; cell, beside: what it is in, as of a paragraph
// A block with a ground or a border round it. over, under: the room between that and its text, above and below; thick and edge, from the top on, are its borders'. cell, beside: what it is in
typedef struct { ReadSpan paragraphs; float left, right, over, under; uint32_t ground, edge[4]; uint8_t edges; float thick[4]; int32_t cell, beside; } ReadFrame;
// from: the unit beside which the book has it, in the paragraph `at`; inset: of what it is in, at its left and right; below: the room it wants under it; inside: it is in that paragraph's text, which may be below the floats before it; cell, box: which it is in, or -1
typedef struct { ReadSpan paragraphs; int32_t at; float wide; bool right, inside; float points; int32_t from, cell, box; float inset[2], below; } ReadFloat;   // stands at the side while the paragraphs from `at` on run round it; wide: a share of the column, or 0: `points`, or if that is 0 too as much as it needs. Where too little is left beside it, it is set as a block
typedef struct { ReadSpan base; ReadSpan text; bool under; } ReadRuby;   // `text`: in `readings`, set small over `base`, which is in one paragraph. Side by side they are one word (jukugo). By where they begin, the longer first
typedef struct { ReadSpan span; AzaStr path, fragment; AzaStr outside; } ReadLink;       // in the book; or outside: a web or mail address
typedef struct { int32_t link; ReadSpan paragraphs; int32_t part; bool marked; } ReadNote;            // that link leads to a note (epub:type noteref, or a raised number to a short block that leads back): in this part these paragraphs, or part -1 until it is looked for: read_chapter_note in the part it leads to, which may say it is none. marked: the book says it is one
typedef struct { float wide, high, share; } ReadAsked;          // how large the book wants a picture, in points, or how wide as a share of the column; 0: it doesn't say

typedef struct ReadChapter {
  int32_t part;
  const ReadMarkup *markup;      // held, as is the next
  const ReadSheet *sheet;
  const uint16_t *units;         int32_t length;                // U+FFFC stands for a picture, U+2028 for a line break, in `pre` too. One just before a paragraph's end makes no line
  const ReadTextStyle *styles;   int32_t style_count;
  const ReadStyled *styled;      int32_t styled_count;
  const ReadParagraph *paragraphs; int32_t paragraph_count;
  const ReadRun *runs;           int32_t run_count;
  const ReadPicture *const *pictures; const int32_t *picture_at; int32_t picture_count;
  const ReadLink *links;         int32_t link_count;
  const ReadCell *cells;         int32_t cell_count;
  const ReadTable *tables;       int32_t table_count;
  const ReadFrame *boxes;        int32_t box_count;
  const ReadFloat *floats;       int32_t float_count;
  const ReadRuby *rubies;        int32_t ruby_count;
  const uint16_t *readings;
  const ReadSpan *made;          int32_t made_count;            // what the book doesn't say itself: bullets, tabs, a picture's place
  const int32_t *starts, *ends;                                 // where each node starts and ends in the text; -1: it isn't shown
  const int32_t *first_run;                                     // of each node, or -1
  bool vertical, from_left;                                     // it asks to be set so; from_left: its lines follow one another to the right, as in Mongolian. In a scroll such a one runs across
  const ReadNote *notes;         int32_t note_count;            // by link, rising
  const ReadAsked *asked;                                       // of each picture
} ReadChapter;                                                  // counted

const ReadChapter *read_chapter(const ReadEpub *book, int32_t part, const ReadMarkup *m, const ReadSheet *sheet, const ReadLook *look);

int32_t read_chapter_styled(const ReadChapter *c, int32_t at);     // which of `styled` covers it
int32_t read_chapter_paragraph(const ReadChapter *c, int32_t at);
int32_t read_chapter_link(const ReadChapter *c, int32_t at);       // or -1
void read_chapter_text(const ReadChapter *c, ReadSpan span, AzaBuf *out);     // as someone copies it
void read_chapter_words(const ReadChapter *c, ReadSpan span, uint16_t *out);  // as a search reads it: as many units, what is made up as spaces; a soft hyphen where large first letters part a word
// Places. The rules are those of Chapter.swift, to the unit: 22,204 places in invented books are held against it.
int32_t read_chapter_offset(const ReadChapter *c, ReadPosition at);
bool read_chapter_position(const ReadChapter *c, int32_t at, ReadPosition *out);
void read_chapter_anchor(const ReadChapter *c, int32_t at, AzaBuf *out);
bool read_chapter_anchor_of(const ReadChapter *c, ReadSpan span, AzaBuf *out);
bool read_chapter_find(const ReadChapter *c, AzaStr anchor, ReadSpan *out);   // a point is an empty span
int32_t read_chapter_id(const ReadChapter *c, AzaStr id);          // where it starts, or -1
// The paragraphs of the note that stands at an id. `from`: the path of the part a link leads here from, when the book doesn't say that it is a note: then it must be short and lead back there.
bool read_chapter_note(const ReadChapter *c, AzaStr id, AzaStr from, ReadSpan *paragraphs);
