// A style sheet taken apart: what the reading of values (css_values.c) and the matching (css.c) share.
#pragma once
#include "css.h"
#include "inside.h"

// A border's thickness and whether it is drawn at all come from two properties, and are kept apart until all rules have spoken. CONTENT is `content`, before it is known of which
// pseudo-element; CAPITAL is `initial-letter`.
enum { CSS_THICK = CSS_COUNT, CSS_EDGE = CSS_THICK + 4, CSS_ALL_COUNT = CSS_EDGE + 4, CSS_CONTENT = CSS_ALL_COUNT, CSS_CAPITAL };

typedef struct { uint8_t property; bool important; CssValue value; } CssSaid;
typedef AZA_LIST(CssSaid) CssSaids;

void css_read_block(ReadSheet *sheet, AzaStr block, CssSaids *out);    // `a: b; c: d !important`
// Goes over a block's declarations. False: none is left.
typedef struct { AzaStr name, value; bool important; } CssPair;
bool css_next_pair(AzaStr *block, CssPair *out);

// Kept by the sheet, alike ones once. They can come from any thread: an element's own `style` names families too.
int32_t css_keep_families(ReadSheet *sheet, const AzaStr *names, int32_t count);
int32_t css_keep_text(ReadSheet *sheet, AzaStr text);

static inline bool css_blank(char c) { return c == ' ' || (c >= '\t' && c <= '\r'); }
static inline char css_small(char c) { return c >= 'A' && c <= 'Z' ? (char)(c | 0x20) : c; }
// What a scan may have to stop at, so that it runs over all else.
enum { STOP_QUOTE = 1, STOP_BLOCK = 2, STOP_SLASH = 4, STOP_PAIR = 8 };   // `"'\\`; `{};`; `/`; `:(!`
extern const uint8_t css_stops[256];
static inline size_t css_run(AzaStr css, size_t at, uint8_t stops) {
  while (at < css.length && !(css_stops[(uint8_t)css.at[at]] & stops)) at++;
  return at;
}
AzaStr css_trim(AzaStr s);
bool css_is(AzaStr s, const char *word);                               // whatever its case; `word` in small letters
size_t css_step(AzaStr css, size_t at);                                // past one character, a string, or what a backslash escapes
void css_unescape(AzaBuf *out, AzaStr s);                              // adds it with its escapes undone
AzaStr css_url(AzaStr s);                                              // what is in the first `url(…)`, or none
