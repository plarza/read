// What making a chapter and asking it share, and nobody else needs.
#pragma once
#include "chapter.h"

typedef struct { int32_t id, node; } ReadNamed;
typedef struct {
  ReadChapter c;                 // first: what everybody sees
  const int32_t *begun;          int32_t begun_count;           // elements that start somewhere in the text, by where, and those that start at one place in the document's order
  const ReadNamed *named;        int32_t named_count;           // elements with an ID, by its number; of alike ones the first
  AzaStr path;                   // of its own file
} ReadChapterInside;

static inline const ReadChapterInside *read_chapter_inside(const ReadChapter *c) { return (const ReadChapterInside *)c; }
static inline bool read_blank(uint16_t u) { return u == 0x20 || (u >= 9 && u <= 13 && u != 0x0B); }
int32_t read_chapter_named(const ReadChapter *c, int32_t id);   // the node, or -1
// The block a note's ID stands in, as paragraphs. False: nothing of it is in the text, or it's too long for a note.
bool read_chapter_note_at(const ReadChapter *c, int32_t node, bool marked, ReadSpan *paragraphs);
// Whether a link in those paragraphs leads to `path`; `back`: to this paragraph of that part, or -1 for anywhere in it.
bool read_chapter_leads(const ReadChapter *c, ReadSpan paragraphs, AzaStr path, int32_t back);
