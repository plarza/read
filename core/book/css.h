// A book's style sheets, as much of CSS as a page of a book needs. All is worked out as the sheet is read: what a page has no use
// for is dropped. A selector this doesn't understand never matches, so that its rules are left out rather than misapplied.
#pragma once
#include "markup.h"

typedef enum {
  CSS_DISPLAY, CSS_VISIBILITY, CSS_SIZE, CSS_WEIGHT, CSS_STYLE, CSS_VARIANT, CSS_TRANSFORM, CSS_DECORATION, CSS_VERTICAL, CSS_FAMILY, CSS_ALIGN, CSS_SPACE,
  CSS_INDENT, CSS_LIST_STYLE, CSS_DIRECTION, CSS_MARGIN_TOP, CSS_MARGIN_RIGHT, CSS_MARGIN_BOTTOM, CSS_MARGIN_LEFT, CSS_PADDING_TOP, CSS_PADDING_RIGHT,
  CSS_PADDING_BOTTOM, CSS_PADDING_LEFT,
  // new with this engine
  CSS_COLOR, CSS_BACKGROUND, CSS_LEADING, CSS_LETTERS, CSS_WORDS, CSS_WIDTH, CSS_HEIGHT, CSS_MAX_WIDTH, CSS_MAX_HEIGHT, CSS_FLOAT, CSS_CLEAR, CSS_WRITING, CSS_ORIENTATION,
  CSS_COMBINE, CSS_EMPHASIS, CSS_RUBY_POSITION, CSS_BORDER_TOP, CSS_BORDER_RIGHT, CSS_BORDER_BOTTOM, CSS_BORDER_LEFT, CSS_COLOR_TOP, CSS_COLOR_RIGHT, CSS_COLOR_BOTTOM,
  CSS_COLOR_LEFT, CSS_COLLAPSE, CSS_POSITION, CSS_BREAK_BEFORE, CSS_BREAK_AFTER, CSS_BREAK_INSIDE, CSS_HYPHENS, CSS_CONTENT_BEFORE, CSS_CONTENT_AFTER, CSS_FIRST_LETTER,
  CSS_COUNT
} CssProperty;
typedef enum { CSS_EM, CSS_REM, CSS_PIXEL, CSS_PERCENT, CSS_NUMBER } CssUnit;
typedef enum {
  CSS_NONE, CSS_BLOCK, CSS_INLINE, CSS_INLINE_BLOCK, CSS_LIST_ITEM, CSS_TABLE, CSS_TABLE_ROW, CSS_TABLE_CELL, CSS_TABLE_PART, CSS_TABLE_CAPTION, CSS_RUBY, CSS_RUBY_TEXT,
      CSS_HIDDEN, CSS_SHOWN,
  CSS_NORMAL, CSS_BOLD, CSS_ITALIC, CSS_SMALL_CAPS, CSS_UPPERCASE, CSS_LOWERCASE, CSS_CAPITALIZE, CSS_UNDERLINE, CSS_STRIKE, CSS_BOTH, CSS_SMALLER, CSS_LARGER, CSS_RAISED,
      CSS_LOWERED,
  CSS_BASELINE, CSS_TOP, CSS_MIDDLE, CSS_BOTTOM, CSS_LEFT, CSS_RIGHT, CSS_CENTER, CSS_JUSTIFY, CSS_START, CSS_END, CSS_PRE, CSS_PRE_LINE, CSS_NOWRAP, CSS_ROMAN, CSS_UPPER_ROMAN,
  CSS_ALPHA, CSS_UPPER_ALPHA, CSS_DECIMAL, CSS_BULLET, CSS_CIRCLE, CSS_SQUARE, CSS_RTL, CSS_LTR, CSS_XX_SMALL, CSS_X_SMALL, CSS_SMALL, CSS_MEDIUM, CSS_LARGE, CSS_X_LARGE,
  CSS_XX_LARGE, CSS_XXX_LARGE, CSS_AUTO, CSS_ALWAYS, CSS_AVOID, CSS_VERTICAL_RL, CSS_VERTICAL_LR, CSS_UPRIGHT, CSS_SIDEWAYS, CSS_ALL, CSS_DOTS, CSS_SESAME, CSS_OVER, CSS_UNDER,
      CSS_TRANSPARENT,
  CSS_JOINED, CSS_FLEX, CSS_AWAY, CSS_ALL_SMALL_CAPS,
} CssWord;
// What each says, where it isn't plain:
//   DISPLAY        `flex` and `grid` are FLEX, or INLINE_BLOCK in a line. TABLE_PART: a table's head, body, foot, columns
//   SIZE           a word (XX_SMALL to XXX_LARGE, SMALLER, LARGER) or a length above 0
//   DECORATION     UNDERLINE, STRIKE, BOTH, OVER (a line above, or, where lines run down, to the right) or NONE
//   VERTICAL       RAISED, LOWERED, BASELINE, TOP, MIDDLE, BOTTOM, or a length up from the line
//   ALIGN          LEFT, RIGHT, CENTER, JUSTIFY, START, END
//   LIST_STYLE     NONE, BULLET, CIRCLE, SQUARE, DECIMAL, ROMAN, UPPER_ROMAN, ALPHA, UPPER_ALPHA, or a TEXT to put there
//   MARGIN_*       lengths; `auto` is 0 of the unit CSS_NUMBER, which is 0 to who doesn't ask and the middle to who does
//   COLOR, BACKGROUND, COLOR_* (a border's)   RGB, or TRANSPARENT
//   POSITION       AWAY: `absolute` or `fixed`, so that what is beside it in the text doesn't touch it; or NORMAL
//   LEADING        a NUMBER of the size, a length, a percentage or NORMAL. WIDTH, HEIGHT: a length, a percentage or AUTO; MAX_*: or NONE. `vw`, `vh`: a percentage
//   FLOAT, CLEAR   LEFT, RIGHT, NONE, and CLEAR also BOTH
//   WRITING        VERTICAL_RL, VERTICAL_LR or NORMAL. ORIENTATION: UPRIGHT, SIDEWAYS or NORMAL. COMBINE: ALL or NONE. EMPHASIS: DOTS, SESAME or NONE
//   BORDER_*       how thick, as it is drawn: 0 where its style is none, 3 pixels where only a style is given. COLLAPSE: JOINED or NONE
//   BREAK_*        ALWAYS, AVOID or AUTO. HYPHENS: AUTO, NONE or NORMAL
//   CONTENT_*      a TEXT, which may be empty, or NONE. FIRST_LETTER: the size of a `::first-letter` that floats, as SIZE; a NUMBER: so many lines (`initial-letter`)
// `inherit` leaves a property UNSET, over whatever weaker rules say.
typedef struct {
  enum { CSS_UNSET, CSS_LENGTH, CSS_WORD, CSS_FAMILIES, CSS_RGB, CSS_TEXT } kind;   // UNSET is zero
  union { struct { float number; CssUnit unit; }; CssWord word; int32_t list; uint32_t rgb; };   // FAMILIES: which of the sheet's lists; RGB: 0xaarrggbb; TEXT: which of its texts
} CssValue;
typedef struct { CssValue is[CSS_COUNT]; } CssDeclared;
typedef struct { AzaStr family; bool bold, italic; AzaStr path; } CssFace;             // an @font-face: its family in lower case, and the file

typedef struct ReadSheet ReadSheet;                             // counted. It is only added to by whoever makes it
ReadSheet *read_sheet_new(ReadNames *names);
ReadSheet *read_sheet_copy(const ReadSheet *sheet);             // to add what one chapter has of its own
void read_sheet_add(ReadSheet *sheet, AzaStr css, AzaStr folder);   // folder: what its addresses start from. What it imports isn't read: see read_epub_sheet
int32_t css_imports(AzaArena *arena, AzaStr css, AzaStr folder, const AzaStr **out);   // the sheets a screen is to read before this one, in order
// What the sheets and its own `style` say of an element, the strongest of each. Nothing is inherited here. `memory` is for one chapter and one thread:
// it answers alike elements once.
typedef struct CssMemory CssMemory;
CssMemory *css_memory_new(const ReadSheet *sheet, const ReadMarkup *m);
void css_memory_free(CssMemory *memory);
bool css_floats(const CssMemory *memory);                       // whether any rule of its sheet makes something stand at the side; what an element says itself isn't in it
const CssDeclared *css_declared(CssMemory *memory, int32_t node);   // good until the next but 64 is asked for
int32_t css_families(const ReadSheet *sheet, int32_t list, const AzaStr **out);   // in lower case, the first one first
AzaStr css_text(const ReadSheet *sheet, int32_t text);
int32_t css_faces(const ReadSheet *sheet, const CssFace **out);
