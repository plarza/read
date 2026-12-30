// EPUB CFIs: a place in a book named by counting. Every version of Read has counted this way, on the Kindle too.
// `epubcfi(/6/14!/4/2/1:12)` is the seventh part, its body, that one's first element, the text before its first child, 12 units in.
#pragma once
#include "markup.h"

typedef struct { enum { READ_IN_TEXT, READ_BEFORE, READ_AT_END } how; int32_t node, at; } ReadPosition;   // `at` units into a text; just before an element; after its last child
typedef struct { int32_t index, offset; } ReadStep;             // offset -1: none said
typedef struct { int32_t part; const ReadStep *start; int32_t start_count; const ReadStep *end; int32_t end_count; } ReadCfi;   // part -1: none said; end NULL: a point

bool read_cfi(AzaArena *arena, AzaStr text, ReadCfi *out);
int32_t read_cfi_part(AzaStr text);                             // without reading the rest; -1
void read_cfi_point(AzaBuf *out, int32_t part, ReadPosition at, const ReadMarkup *m);
void read_cfi_range(AzaBuf *out, int32_t part, ReadPosition from, ReadPosition to, const ReadMarkup *m);
ReadPosition read_cfi_resolve(const ReadStep *steps, int32_t count, const ReadMarkup *m);   // as near as the markup allows
