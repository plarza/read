// KOReader's places: crengine's XPointers, normalized (DOM version 20200223 and later), as
// `/body/DocFragment[7]/body/div/p[3]/text()[2].15`. `DocFragment[k]` is part k of the reading order, the inner `body` is that part's own, each step is the n-th
// child element of that name (left out when it's the only one; from DOM version 20260812 on KOReader writes `[1]` there too), `text()[j]` the j-th run of text, and
// the offset counts characters, each run of white space as one. crengine's boxing elements never appear in normalized XPointers.
//
// crengine's runs of text aren't Read's: a comment or processing instruction starts a new one, and one of nothing but white space is dropped at the beginning of a
// block, and beside another block. `readsync check` holds this against crengine itself.
//
// Its tree isn't Read's either where a part isn't well-formed: Read repairs that as a browser does, and crengine doesn't (theirs.c). So there are both, and a place
// goes from one to the other by the letters of the text, which they have in common.
#pragma once
#include "book/cfi.h"

const ReadMarkup *read_as_theirs(AzaStr bytes, ReadNames *names);              // the same file as crengine has it; NULL: it has no body

typedef struct XpPart XpPart;            // a part of a book in both
XpPart *xp_open(const ReadMarkup *ours, const ReadMarkup *theirs);             // both held by the caller for as long. theirs NULL: as if it were the same
void xp_close(XpPart *p);
bool xp_resolve(const XpPart *p, AzaStr xp, ReadPosition *out);                // where in Read's
void xp_write(AzaBuf *out, const XpPart *p, int32_t part, ReadPosition at);    // a place in Read's

int32_t xp_part(AzaStr xp);                                                    // counting from 0; -1: it isn't one
// The same with one tree for both.
bool xp_resolve_in(const ReadMarkup *m, AzaStr xp, ReadPosition *out);
void xp_write_in(AzaBuf *out, const ReadMarkup *m, int32_t part, ReadPosition at);
void xp_text(AzaBuf *out, const ReadMarkup *m, ReadPosition at, int32_t most);   // the characters there, to see that a place lands on the same words
bool xp_same(AzaStr a, AzaStr b);                                              // however either writes a step that is the only one of its name
