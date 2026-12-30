// What makes a chapter, shared by the files that do: chapter_make.c walks through the markup, chapter_text.c sets text, chapter_table.c keeps count of rows and columns.
#pragma once
#include <CoreFoundation/CoreFoundation.h>
#include "chapter_inside.h"

#define ACROSS 16                 // ems a percentage of a page's width is of: the page isn't known here, and must not change the text
#define ROOM_MOST 4               // ems between two blocks
#define SIDES_MOST 12             // ems both sides of a block take, however deep it is nested
#define COLUMNS_MOST 64           // of a table; one with more is set as blocks
#define TABLES_DEEP 2             // a table in a table; the cells of any deeper are blocks
#define LOOKED_MOST 16            // inline elements between a block and what floats in its text
#define TOGETHER_MOST 64          // paragraphs that are kept on a page
#define RUBY_MOST 4               // <ruby> in <ruby>; the readings of any deeper have no place
#define CAP_MOST 8                // units of large first letters, and how many times the text's size

// ---- names

#define ATTRIBUTES(A) \
  A(SRC, "src") A(HREF, "href") A(ALT, "alt") A(TYPE, "type") A(ROLE, "role") A(DIR, "dir") A(LANG, "lang") A(HIDDEN, "hidden") A(START, "start") A(VALUE, "value") \
  A(REVERSED, "reversed") A(COLSPAN, "colspan") A(ROWSPAN, "rowspan") A(WIDTH, "width") A(HEIGHT, "height") A(ALIGN, "align") A(VALIGN, "valign") A(BORDER, "border") \
  A(POSTER, "poster") A(DATA, "data") A(DISPLAY, "display") A(OPEN, "open") A(CLOSE, "close") A(SEPARATORS, "separators") \
  A(NAME, "name") A(NAMESPACE, "required-namespace") A(SPAN, "span") A(STYLE, "style")
#define ATTRIBUTE(id, text) A_##id,
typedef enum { ATTRIBUTES(ATTRIBUTE) A_COUNT } Attribute;
#undef ATTRIBUTE

#define ELEMENTS(E) \
  E(MI, "mi") E(MO, "mo") E(MSUP, "msup") E(MSUB, "msub") E(MSUBSUP, "msubsup") E(MUNDER, "munder") E(MOVER, "mover") E(MUNDEROVER, "munderover") E(MFRAC, "mfrac") \
  E(MSQRT, "msqrt") E(MROOT, "mroot") E(MFENCED, "mfenced") E(MTABLE, "mtable") E(MTR, "mtr") E(MTD, "mtd") E(MSPACE, "mspace") E(MTEXT, "mtext") E(ANNOTATION, "annotation") \
  E(ANNOTATION_XML, "annotation-xml") E(MPHANTOM, "mphantom") E(MROW, "mrow") E(SWITCH, "switch") E(CASE, "case") E(DEFAULT, "default") E(DESC, "desc") E(DEFS, "defs") \
  E(METADATA, "metadata") E(G, "g")
#define ELEMENT(id, text) E_##id,
typedef enum { ELEMENTS(ELEMENT) E_COUNT } Element;
#undef ELEMENT

// ---- what a walk knows

// What goes down the tree.
typedef struct {
  ReadTextStyle text;
  float left, right, first;
  int32_t style;                  // its text's number, once some of it is set; -1
  int32_t language;               // which of `languages`
  uint32_t ground;                // a table's or a row's, for its cells
  CssWord align;                  // or CSS_NONE
  CssWord change;                 // UPPERCASE, LOWERCASE, CAPITALIZE, or NONE
  CssWord space;                  // PRE, PRE_LINE, or NONE
  int8_t right_to_left;           // -1: nobody said
  int8_t under;                   // readings; -1: nobody said
  uint8_t quotes;                 // how deep in <q>
  bool heading, hyphens, math;
} Context;

#define LIST(type) struct { type *items; size_t count, room; }
typedef enum { FLOW, TABLE, PART, ROW, CELL, CAPTION } Role;

// An element that is open.
typedef struct {
  int32_t node, next;             // next: the child that comes next, or -1
  Context c;
  Role role;                      // single: only `next` of its children; chosen: a <switch> has shown its mathematics
  bool block, list, keeps, breaks_after, joins_after, floats, aside, ruby, base, quotes, row_made, single, chosen, cap, apart, flex;
  CssWord marks;                  // LIST_STYLE, as a list says it for its items
  int32_t marks_text;             // or a text for all of them, or -1
  int32_t counter, step;          // the list's around this one, to go back to
  int32_t frame, box;             // the frame it made, or -1; the box around it
  int32_t outer;                  // the block around this one, as a place on the stack
  int32_t paragraph;              // paragraphs there were before it
  int32_t children;               // elements so far
  int32_t after;                  // a text of the sheet's to put at its end, or -1
  int32_t element;                // which of ELEMENTS, in mathematics; or -1
  const char *closes;             // mathematics: what ends it
  float below, high;
} Open;

typedef struct { int32_t from; int32_t bases, texts; int32_t anonymous; int32_t level; bool nested; } Ruby;   // from: units; bases, texts: how many there were as its segment began
typedef struct { ReadSpan text; int32_t level; int8_t under; } Reading;
typedef struct { ReadSpan span; int32_t paragraph; } Base;
typedef struct { AzaStr name; bool other; char kind[3]; CFLocaleRef locale; } Language;    // other: not the one the reader's look breaks words in

typedef struct { int32_t node, is; } Lifted;
typedef struct { int32_t table, at, is; } Placed;                // a cell: which of all tables it is in, by the order they begin; its place there; and its number in the chapter, or, of a table that isn't one, -1, or -2 less the cell around it

typedef struct {
  LIST(ReadCell) its;
  int32_t number, first, tables, floats, outer, beside;         // number: by the order they begin; first: its first cell in `placed`; tables, floats: as `cells`; outer: the cell around it, or -1
  bool on, any, broken, plain, told, long_cells, headed, collapsed, back, ruled;   // any: a cell came; plain: it says itself it's for the layout; told: it has heads, rules or a caption; back: from the right; ruled: lines round every cell
  bool heads, all_heads;          // in a <thead>; so far this row's cells are all <th>
  int32_t paragraphs, frames;     // how many there were before it
  int32_t row, column, rows, columns, head_rows, group, wides;
  uint8_t edges;
  float left, right, wide;
  uint32_t busy[COLUMNS_MOST];    // rows a cell from above still reaches down through this column
  float columns_wide[COLUMNS_MOST];
} Table;

typedef struct {
  const ReadEpub *book;
  const ReadMarkup *m;
  const ReadSheet *sheet;
  const ReadLook *look;
  CssMemory *memory;
  ReadChapterInside *made;        // what comes of it, and its arena
  AzaArena *arena;
  AzaStr folder;
  int32_t attribute[A_COUNT], element[E_COUNT];
  int32_t *starts, *ends, *first_run;
  bool vertical, from_left;
  float root;                     // a `rem`

  uint16_t *units; int32_t length, room;
  LIST(uint16_t) readings;
  LIST(ReadTextStyle) styles;
  LIST(ReadStyled) styled;
  LIST(ReadParagraph) paragraphs;
  LIST(ReadRun) runs;
  LIST(const ReadPicture *) pictures;
  LIST(int32_t) picture_at;
  LIST(ReadAsked) asked;
  LIST(ReadLink) links;
  LIST(struct { int32_t node; bool marked; }) linked;           // of each link
  LIST(ReadCell) cells;
  LIST(ReadTable) tables;
  LIST(ReadFrame) boxes;
  LIST(ReadFloat) floats;
  LIST(ReadRuby) rubies;
  LIST(ReadSpan) made_spans;
  LIST(ReadNote) notes;
  LIST(ReadNamed) named;
  LIST(Placed) placed;
  LIST(Table) around;             // the tables round the one that is being read
  LIST(Open) open;
  LIST(Lifted) lifted;            // what floats in a paragraph's text is set before it: which nodes, and which of `floats`. In the document's order
  int32_t looked;                 // floats were looked for as far as this node
  bool lifting;                   // what is entered now floats
  LIST(int32_t) waiting;          // elements begun with nothing set yet: they start where the next unit goes
  LIST(Ruby) ruby;
  LIST(Base) bases;
  LIST(Reading) texts;
  LIST(Language) languages;
  LIST(int32_t) targets;          // IDs that links in this part lead to, by number: made when first asked for
  bool targets_made;
  int32_t unled;                  // no link leads to any node before it that wasn't looked at yet
  int32_t *style_table; uint32_t style_mask;

  // The paragraph being set.
  ReadParagraph p;
  bool is_open, only_marker, has_text, ink;                     // ink: something in it can be seen
  int32_t marker_block, settled;                                // the block a marker alone stands for; the one the paragraph is set as
  CssWord align;
  struct { int32_t node, dom, style; } space;                   // node -1: none waits
  float gap;                      // room between blocks, collapsed as CSS does: the larger wins
  bool page;                      // the next paragraph begins a page
  uint8_t apart;                  // what comes next doesn't touch what is before it: 1 a space, 2 a wide one
  uint8_t clear;
  int32_t block, box, cell, beside;
  float set_aside;                // `gap` as it was before a float or a note
  bool aside, page_aside;
  int32_t tables_begun;
  int32_t keeps;
  int32_t counter, step;
  bool counts;
  struct { int32_t block; float size; } first_letter;           // block -1: none waits
  bool operand;                   // mathematics: what was set last can be added to
  Table t;
} Maker;

static inline bool inside(const ReadMarkup *m, int32_t in, int32_t k) { return k < m->nodes[in].end; }
static inline CssWord word(const CssDeclared *d, CssProperty p) { return d->is[p].kind == CSS_WORD ? d->is[p].word : CSS_NONE; }
static inline bool has_word(const CssDeclared *d, CssProperty p) { return d->is[p].kind == CSS_WORD; }
// Which of a property's four a side is, from above on: where lines run down, the side a block begins at is the right one, or the left, and a line's is above.
static inline int32_t side(const Maker *b, int32_t k) { return b->from_left ? 3 - k : b->vertical ? (k + 1) & 3 : k; }
static inline Open *top(Maker *b) { return &b->open.items[b->open.count - 1]; }
static inline float bounded(float n, float low, float high) { return !(n > low) ? low : n > high ? high : n; }
static inline bool open_paragraph(const Maker *b) { return b->is_open && !b->only_marker; }

// ---- chapter_make.c
AzaStr make_attribute(const Maker *b, int32_t n, Attribute which);
bool make_same_word(AzaStr a, const char *word);
bool make_says(AzaStr list, const char *word);
bool make_whole_number(AzaStr s, int32_t low, int32_t high, int32_t *out);
float make_points_or(const Maker *b, CssValue v, float em, float whole, float otherwise);
void make_how_wide(const Maker *b, CssValue v, AzaStr said, float em, float *share, float *size);

// ---- chapter_text.c
int32_t make_language(Maker *b, AzaStr name);
const uint16_t *make_quotation(AzaStr name);
void make_room(Maker *b, int32_t more);
void make_finish(Maker *b);
void make_put(Maker *b, const uint16_t *units, int32_t count, Context *c, bool space);
void make_put_utf8(Maker *b, AzaStr text, Context *c, bool space);
void make_line_break(Maker *b, Context *c);
void make_put_picture(Maker *b, const ReadPicture *picture, ReadAsked asked, Context *c);
void make_begin_float(Maker *b, bool right, float wide, float size, const Context *in);
void make_end_float(Maker *b);
bool make_opens_quote(uint16_t u);
void make_text(Maker *b, int32_t n, Open *o);
void make_add_base(Maker *b, int32_t from);
void make_pair(Maker *b, Ruby *r);
void make_close_anonymous(Maker *b, Ruby *r);
void make_ruby_goes_on(Maker *b);
void make_reading(Maker *b, int32_t n, int32_t tag, const Context *c, const CssDeclared *d);
bool make_enter_math(Maker *b, Open *up, int32_t nth, int32_t n, int32_t tag, Open *o);
void make_leave_math(Maker *b, Open *o);

// ---- chapter_table.c
bool make_begin_table(Maker *b, int32_t n, const Context *c, const CssDeclared *d);   // false: it's too deep to be one
static inline int32_t make_cell(const Maker *b) { return b->cell < 0 && b->t.on ? b->t.outer : b->cell; }   // what is set now is in
void make_place(Maker *b);        // the numbers cells have in the chapter, for all that is in one
void make_begin_group(Maker *b, bool heads);
void make_end_group(Maker *b);
void make_begin_row(Maker *b);
void make_end_row(Maker *b);
void make_begin_cell(Maker *b, int32_t n, int32_t tag, Context *c, const CssDeclared *d);
void make_end_cell(Maker *b, int32_t paragraph);
void make_end_table(Maker *b);
