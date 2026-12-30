// Fonts, words and glyphs, on Core Text. A word is shaped once for each font and remembered by its width, where each of its units starts and the glyphs
// it is made of: lines are broken with numbers alone, and a line of plain words is drawn from its words without being shaped again.
#pragma once
#include "chapter.h"

typedef struct ReadType ReadType;                               // counted: everything known about type for one look of one book. Any thread
ReadType *read_type(const ReadEpub *book, const ReadSheet *faces, const ReadLook *look);   // faces: a sheet with every @font-face of the book, or NULL

typedef struct { uint16_t glyph; float x, y; } ReadGlyph;       // from where the word or the line starts on the baseline, y up
typedef struct { float space, ascent, descent, leading, hyphen, hang; } ReadMetrics;
int32_t read_font(ReadType *t, const ReadChapter *c, int32_t style);      // a number for the font a style is set in
const void *read_font_ref(ReadType *t, int32_t font);           // its CTFontRef, which lives as long as `t`: one font is one ref, for all books
int32_t read_font_sized(ReadType *t, int32_t font, float times);           // the same font, so many times as large: a reading, a table made to fit
ReadMetrics read_metrics(ReadType *t, int32_t font);

typedef struct {
  float width, ascent, descent;
  float hang;                                                   // how far its last character may hang past the edge
  int32_t carets, glyphs, glyph_count;                          // in the table's: where each unit starts; its glyphs, in runs
  uint64_t text;                                                // the same word in any font
  bool breaks;                                                  // a dash a line may end after, or soft hyphens
  int8_t way;                                                   // 1 right to left, 0 left to right, -1 both
  // How much wider (mostly narrower) the space before it and the one after it are, by the letter that stands there: some faces kern with spaces. Only between words,
  // so not at a line's ends; for the measure to be exactly the line's.
  float before, after;
  int32_t runs, run_count;
} ReadWord;
// A line can be drawn from its words when all of them run the paragraph's own way (`way` 0, or 1 in one that runs from the right); any other is shaped whole.
// A number in a paragraph from the right is -1.
typedef struct { int32_t font, start, count; } ReadGlyphRun;    // `font`: what drew them, which may stand in for the one that was asked for. `start`: of the word's glyphs
// A stretch without a space in one style, and the spaces after it.
typedef struct { int32_t start, length, word, spaces, font; } ReadPiece;
typedef struct { const ReadPiece *pieces; int32_t count; const ReadSpan *paragraphs; } ReadPieces;   // of each paragraph; empty: it isn't words between spaces
const ReadPieces *read_pieces(ReadType *t, const ReadChapter *c);   // counted. New words are shaped here, on every core
const ReadWord *read_word(ReadType *t, int32_t word);           // these four never move once made
const float *read_word_carets(ReadType *t, const ReadWord *w);
int32_t read_word_runs(ReadType *t, const ReadWord *w, const ReadGlyphRun **runs, const ReadGlyph **glyphs);
const void *read_face_font(ReadFace face, float size, float weight);   // a CTFontRef by itself, for no book: ORIGINAL is New York; weight 400 or 600. It lives for ever
float read_hang(uint16_t unit);                                 // the part of a light character that may hang

// Units a word can be broken before, rising; `key` is ReadWord's `text`. How many.
int32_t read_hyphens(ReadType *t, const uint16_t *units, int32_t length, uint64_t key, uint8_t *at, int32_t most);
int32_t read_hyphens_known(ReadType *t, const uint16_t *units, int32_t length, uint64_t key, uint8_t *at, int32_t most);   // -1: nobody has asked for that word yet, and it isn't asked now
int32_t read_word_hyphens(ReadType *t, int32_t word, const uint8_t **at);   // the same of a word of the table, worked out once and kept with it; -1: as read_hyphens_known
// A place no break may stand before or after, for text without spaces (kinsoku), and the places one may.
int32_t read_breaks(ReadType *t, const uint16_t *units, int32_t length, int32_t *at, int32_t most);

// A stretch shaped whole: what isn't plain words, runs both ways, or has room between its letters.
// All along the line counts from its start, 0, which is its left, or its top in vertical text; `units` and `carets` count from the span's first unit. Runs stand in the
// order they are seen, `from` to `to`; a caret is where a unit begins as it is read: in a run from the right, at its right. A picture, a tab and a line break have a run
// without glyphs. In vertical text what stands upright is x across from the middle of the line and y minus how far down; what is turned has x along the line and y up in
// its own frame, moved so that it stands in the middle of the line: so every run is painted from one point. Its ascent and descent are to the right and left of the middle.
typedef struct { int32_t font; ReadGlyph *glyphs; int32_t *units; int32_t count; float from, to; bool right_to_left, turned; int32_t style; ReadSpan span; } ReadShapedRun;   // turned: a quarter to the right, in vertical text
typedef struct { ReadShapedRun *runs; int32_t run_count; float width, ascent, descent; float *carets; } ReadShaped;   // carets: one for each unit and one for the end
// `tab`: where text after a tab goes on, 0: at the next eight spaces. `room`: so wide is each picture in the span, in order; `spaces`: more for each space, beside
// what its style says. Styles' room between letters is in it. In `arena`.
const ReadShaped *read_shape(ReadType *t, const ReadChapter *c, ReadSpan span, bool right_to_left, bool vertical, float tab, float spaces, const float *room, AzaArena *arena);
const ReadShaped *read_shape_text(ReadType *t, const uint16_t *units, int32_t length, int32_t font, bool vertical, AzaArena *arena);   // a hyphen, a reading, a marker
