// Broken pages, mended. There are many ways to, and the only right one here is the one every place and highlight kept until now was
// counted in: what ends what, what is there though nobody wrote it, what is dropped. HTML 4's rules, and some no one ever meant.
//
// The source ends in zeros. A zero inside of it ends it too, but for in text, comments and instructions, where it's a space.
#include <stdlib.h>

#include "markup_inside.h"

// ---- the elements ---------------------------------------------------------------------------------

// Those only a parser has to know, after those that mean something to a page.
#define ONLY_HERE(T) \
  T(ACRONYM, "acronym") T(AREA, "area") T(BASE, "base") T(BASEFONT, "basefont") T(BDO, "bdo") T(DIR, "dir") T(FONT, "font") T(FRAME, "frame") T(FRAMESET, "frameset") \
  T(IFRAME, "iframe") T(INPUT, "input") T(ISINDEX, "isindex") T(LEGEND, "legend") T(LISTING, "listing") T(MAP, "map") T(MENU, "menu") T(NOFRAMES, "noframes") \
  T(OPTGROUP, "optgroup") T(OPTION, "option") T(PARAM, "param") T(XMP, "xmp")
#define KIND(name, text) TAG_##name,
enum { BEFORE_THEM = READ_TAG_COUNT - 1, ONLY_HERE(KIND) KINDS, OTHER = 0 };  // OTHER: text has no tag, so its number is free for what HTML 4 doesn't know
#undef KIND

typedef unsigned _BitInt(128) Set;
static_assert(KINDS <= 128);
#define A(name) ((Set)1 << TAG_##name)
#define HEADINGS (A(H1) | A(H2) | A(H3) | A(H4) | A(H5) | A(H6))
#define CELLS (A(TD) | A(TH))

static const Set never_ends = A(AREA) | A(BASE) | A(BASEFONT) | A(BR) | A(COL) | A(FRAME) | A(HR) | A(IMG) | A(INPUT) | A(ISINDEX) | A(LINK) | A(META) | A(PARAM);
static const Set of_head = A(SCRIPT) | A(STYLE) | A(META) | A(LINK) | A(TITLE) | A(BASE);

// The open element on the left ends where one of those on the right begins.
#define IN_HEADING (A(FIELDSET) | A(FORM) | A(LI) | A(P) | A(TABLE))
#define IN_PLAIN (A(DD) | A(DL) | A(DT) | A(FIELDSET) | A(FORM) | A(LI) | A(TABLE) | A(UL))
#define IN_LIST (A(DD) | A(DL) | A(DT) | A(FORM) | A(UL))
static const Set ended_by[KINDS] = {
  [TAG_A] = A(A) | A(FIELDSET) | A(TABLE) | CELLS,
  [TAG_ADDRESS] = A(DD) | A(DL) | A(DT) | A(FORM) | A(LI) | A(UL),
  [TAG_B] = A(CENTER) | A(P) | CELLS,
  [TAG_BIG] = A(P),
  [TAG_CAPTION] = A(COL) | A(COLGROUP) | A(TBODY) | A(TFOOT) | A(THEAD) | A(TR),
  [TAG_COL] = A(COL) | A(COLGROUP) | A(TBODY) | A(TFOOT) | A(THEAD) | A(TR),
  [TAG_COLGROUP] = A(COLGROUP) | A(TBODY) | A(TFOOT) | A(THEAD) | A(TR),
  [TAG_DD] = A(DT),
  [TAG_DIR] = IN_LIST,
  [TAG_DL] = A(FORM) | A(LI),
  [TAG_DT] = A(DD) | A(DL),
  [TAG_FONT] = A(CENTER) | CELLS,
  [TAG_FORM] = A(FORM),
  [TAG_H1] = IN_HEADING, [TAG_H2] = IN_HEADING, [TAG_H3] = IN_HEADING, [TAG_H4] = IN_HEADING, [TAG_H5] = IN_HEADING, [TAG_H6] = IN_HEADING,
  [TAG_HEAD] = A(A) | A(ABBR) | A(ACRONYM) | A(ADDRESS) | A(B) | A(BDO) | A(BIG) | A(BLOCKQUOTE) | A(BODY) | A(BR) | A(CENTER) | A(CITE) | A(CODE) | A(DD) | A(DFN) | A(DIR) |
    A(DIV) | A(DL) |
    A(DT) | A(EM) | A(FIELDSET) | A(FONT) | A(FORM) | A(FRAMESET) | HEADINGS | A(HR) | A(I) | A(IFRAME) | A(IMG) | A(KBD) | A(LI) | A(LISTING) | A(MAP) | A(MENU) | A(OL) |
      A(P) | A(PRE) |
    A(Q) | A(S) | A(SAMP) | A(SMALL) | A(SPAN) | A(STRIKE) | A(STRONG) | A(SUB) | A(SUP) | A(TABLE) | A(TT) | A(U) | A(UL) | A(VAR) | A(XMP),
  [TAG_HR] = A(FORM),
  [TAG_I] = A(CENTER) | A(P) | CELLS,
  [TAG_LEGEND] = A(FIELDSET),
  [TAG_LI] = A(LI),
  [TAG_LINK] = A(BODY) | A(FRAMESET),
  [TAG_LISTING] = IN_PLAIN,
  [TAG_MENU] = IN_LIST,
  [TAG_OL] = A(FORM) | A(UL),
  [TAG_OPTION] = A(OPTGROUP) | A(OPTION),
  [TAG_P] = A(ADDRESS) | A(BLOCKQUOTE) | A(BODY) | A(CAPTION) | A(CENTER) | A(COL) | A(COLGROUP) | A(DD) | A(DIR) | A(DIV) | A(DL) | A(DT) | A(FIELDSET) | A(FORM) |
    A(FRAMESET) | HEADINGS |
    A(HEAD) | A(HR) | A(LI) | A(LISTING) | A(MENU) | A(OL) | A(P) | A(PRE) | A(TABLE) | A(TBODY) | CELLS | A(TFOOT) | A(TITLE) | A(TR) | A(UL) | A(XMP),
  [TAG_PRE] = IN_PLAIN,
  [TAG_S] = A(P),
  [TAG_SCRIPT] = A(NOSCRIPT),
  [TAG_SMALL] = A(P),
  [TAG_SPAN] = CELLS,
  [TAG_STRIKE] = A(P),
  [TAG_STYLE] = A(BODY) | A(FRAMESET),
  [TAG_TBODY] = A(TBODY) | A(TFOOT),
  [TAG_TD] = A(TBODY) | A(TFOOT) | CELLS | A(TR),
  [TAG_TFOOT] = A(TBODY),
  [TAG_TH] = A(TBODY) | A(TFOOT) | CELLS | A(TR),
  [TAG_THEAD] = A(TBODY) | A(TFOOT),
  [TAG_TITLE] = A(BODY) | A(FRAMESET),
  [TAG_TR] = A(TBODY) | A(TFOOT) | A(TR),
  [TAG_TT] = A(P),
  [TAG_U] = A(P) | CELLS,
  [TAG_UL] = A(ADDRESS) | A(FORM) | A(MENU) | A(OL) | A(PRE),
  [TAG_XMP] = IN_PLAIN,
};

// An end tag that isn't the innermost element's ends all inside of its own, unless one of them holds more than it does.
enum { HOLDS = 8 };
static const uint8_t holds[KINDS] = {[TAG_DIV] = 1, [TAG_TD] = 2, [TAG_TH] = 2, [TAG_TR] = 3, [TAG_THEAD] = 4, [TAG_TBODY] = 4, [TAG_TFOOT] = 4, [TAG_TABLE] = 5,
  [TAG_HEAD] = 6, [TAG_BODY] = 6, [TAG_HTML] = 7};

static int kind_of(int32_t number, AzaStr name) {
  if (number >= 0 && number < READ_TAG_COUNT) return number;
#define TEXT(name, text) text,
  static const char texts[][16] = {ONLY_HERE(TEXT)};
#undef TEXT
  if (name.length < 3 || name.length > 8) return OTHER;
  char padded[8] = {0};
  memcpy(padded, name.at, name.length);
  for (int i = 0; i < KINDS - READ_TAG_COUNT; i++) if (aza_le64(texts[i]) == aza_le64(padded)) return READ_TAG_COUNT + i;
  return OTHER;
}

#include "entities.inc"
#include "letters.inc"

// ---- the parser -----------------------------------------------------------------------------------

typedef struct { int32_t name, kind, same, holds; } Tag;      // an open element, the one of its name before it + 1, and the one that holds as much

typedef struct {
  const uint8_t *p, *end;
  ReadTree *tree;
  Tag *open;       int32_t depth, room;
  int32_t *last;   int32_t last_room;                         // for each name's number: its innermost open element + 1
  int32_t *seen;   int32_t seen_room, element;                // for each name's number: the last tag with that attribute
  int32_t holding[HOLDS];                                     // the innermost that holds so much + 1
  int32_t ignored;                                            // tags of html, head and body that were dropped: so are as many end tags
  bool head, body;                                            // there was one
  bool root, under;                                           // there is a first element; another one goes into it, as nothing stands before it in the file
  bool lost;                                                  // what is open now is in no tree
} Html;

#define MORE(items, room) ((room) = (room) ? (room) * 2 : 32, (items) = aza_grow((items), aza_times((size_t)(room), sizeof *(items))))

static inline int inner(const Html *h) { return h->depth ? h->open[h->depth - 1].kind : OTHER; }
static inline bool is_open(const Html *h, int32_t number) { return number >= 0 && number < h->last_room && h->last[number]; }

// An element is there from here on, `known` in the tree without its prefix. Its attributes are said after.
static void push_as(Html *h, int32_t number, int kind, int32_t known) {
  if (!h->depth) h->lost = h->root && !h->under;
  if (!h->lost) read_tree_begin(h->tree, known);
  h->root = true;
  h->head |= kind == TAG_HEAD || kind == TAG_BODY;
  h->body |= kind == TAG_BODY;
  if (h->depth == h->room) MORE(h->open, h->room);
  int32_t *last = read_mark_of(&h->last, &h->last_room, number);
  h->open[h->depth++] = (Tag){number, kind, *last, h->holding[holds[kind]]};
  *last = h->holding[holds[kind]] = h->depth;
}

static void push(Html *h, int tag) { push_as(h, tag, tag, tag); }

static void pop(Html *h) {
  const Tag *tag = &h->open[--h->depth];
  h->last[tag->name] = tag->same;
  h->holding[holds[tag->kind]] = tag->holds;
  if (!h->lost && (h->depth || h->tree->depth > 1)) read_tree_end(h->tree);  // the first element stays open: more may come under it
}
static void close_all(Html *h) { while (h->depth) pop(h); }

static inline bool ends(int open, int next) { return ended_by[open] >> next & 1; }
static void make_way(Html *h, int kind) { while (h->depth && ends(inner(h), kind)) pop(h); }

// html, head and body are there though nobody wrote them.
static void implied(Html *h, int kind) {
  if (kind == TAG_HTML) return;
  if (!h->depth) push(h, TAG_HTML);
  if (kind == TAG_BODY || kind == TAG_HEAD) return;
  if (h->depth <= 1 && of_head >> kind & 1) {
    if (!h->head) push(h, TAG_HEAD);
  } else if (kind != TAG_NOFRAMES && kind != TAG_FRAME && kind != TAG_FRAMESET) {
    if (!h->body && !is_open(h, TAG_BODY) && !is_open(h, TAG_HEAD)) push(h, TAG_BODY);
  }
}

// Words right in html or in head, or in nothing, are a paragraph's.
static void words_come(Html *h) {
  int in = inner(h);
  if (h->depth && in != TAG_HTML && in != TAG_HEAD) return;
  make_way(h, TAG_P);
  implied(h, TAG_P);
  push(h, TAG_P);
}

static void blanks(Html *h) { while (read_blank(*h->p)) h->p++; }
static inline bool begins(const Html *h, char a, char b) { return h->p[0] == (uint8_t)a && h->p[1] == (uint8_t)b; }
static bool is_word(const uint8_t *p, const char *word) {  // in capitals, whatever it's written in
  for (; *word; p++, word++) if ((read_letter(*p) ? *p & 0xdf : *p) != (uint8_t)*word) return false;
  return true;
}

// ---- names ----------------------------------------------------------------------------------------

enum { LONGEST_NAME = 100 };  // the rest of a longer one is something else

static inline bool in_name(uint8_t c) { return read_letter(c) || read_digit(c) || c == ':' || c == '-' || c == '_'; }

// A tag's or an attribute's, into `out` in small letters. How long, 0: there's none.
static size_t small_name(const uint8_t *p, char *out, bool dots) {
  if (!read_letter(*p) && *p != '_' && *p != ':' && !(dots && *p == '.')) return 0;
  size_t n = 0;
  for (; n < LONGEST_NAME && (in_name(p[n]) || (dots && p[n] == '.')); n++) out[n] = (char)(p[n] >= 'A' && p[n] <= 'Z' ? p[n] | 0x20 : p[n]);
  return n;
}

static bool in_ranges(const uint16_t (*ranges)[2], size_t count, uint32_t c) {
  int32_t at;
  READ_PARTITION(at, count, k, ranges[k][1] < c);
  return (size_t)at < count && ranges[at][0] <= c;
}
static bool is_letter(uint32_t c) { return c < 0x80 ? read_letter((uint8_t)c) : in_ranges(letters, sizeof letters / sizeof *letters, c); }

// Any other name: of an entity, an instruction, a document's type. False: there's none.
static bool name(Html *h) {
  const uint8_t *p = h->p;
  if (read_letter(*p) || *p == '_' || *p == ':') {
    while (in_name(*p) || *p == '.') p++;
    if (p == h->end) return false;
    if (*p && *p < 0x80) return h->p = p, true;
  }
  p = h->p;
  for (bool first = true;; first = false) {
    int length;
    uint32_t c = read_char(p, &length);
    bool in = is_letter(c) || c == '_' || c == ':';
    if (!first) in |= c < 0x80 ? read_digit((uint8_t)c) || c == '.' || c == '-' : in_ranges(others, sizeof others / sizeof *others, c);
    if (!in) return first ? false : (h->p = p, true);
    p += length;
  }
}

// ---- text -----------------------------------------------------------------------------------------

// What no text may have is left out, and a zero is a space.
static void say(Html *h, const uint8_t *from, const uint8_t *to) {
  if (h->lost || !h->depth) return;
  uint16_t *out = h->tree->units + h->tree->length, *at = out;
  while (from < to) {
    int length;
    uint32_t c = read_char(from, &length);
    from += length;
    if (!c) c = ' ';
    if (read_is_char(c)) at += read_put_unit(at, c);
  }
  read_tree_said(h->tree, (int32_t)(at - out));
}

// All up to `to` at once, or up to the next tag or entity when there's none: `h->p` is there then.
static void say_all(Html *h, const uint8_t *to) {
  uint16_t *out = h->tree->units + h->tree->length, *at = out;
  for (;;) {
    at = read_widened(&h->p, at);
    if (to ? h->p >= to : *h->p == '<' || *h->p == '&' || h->p == h->end) break;
    int length;
    uint32_t c = read_char(h->p, &length);
    if (!c) *at++ = ' ';
    else if (read_is_char(c)) *at++ = (uint16_t)c;
    h->p += length;
  }
  if (h->depth && !h->lost) read_tree_said(h->tree, (int32_t)(at - out));
}

static void say_char(Html *h, uint32_t c) {
  if (h->lost || !h->depth) return;
  read_tree_said(h->tree, read_put_unit(h->tree->units + h->tree->length, c));
}

// Up to the next tag or entity. Blanks between tags are no words, unless there are a thousand of them.
static void text(Html *h) {
  int in = inner(h);
  if (h->depth && in != TAG_HTML && in != TAG_HEAD) return say_all(h, NULL);
  const uint8_t *piece = h->p, *p = piece;
  int count = 0, length;
  for (; *p != '<' && *p != '&' && p < h->end; p += length) {
    uint32_t c = read_char(p, &length);
    if (c && !read_is_char(c)) continue;
    count += length;
    bool blank = !c || (c < 0x80 && read_blank((uint8_t)c));
    if (blank && (count < 1000 || !c)) {
      if (count < 1000) continue;
      say(h, piece, p + 1);
      piece = p + 1;
      count = 0;
      continue;
    }
    // Words: from the start of this piece on they are in a paragraph.
    words_come(h);
    h->p = piece;
    return;
  }
  h->p = p;
  if (count && *p == '&') words_come(h);
  say(h, piece, p);
}

// The number of `&#…;`, 0: none a text may have.
static uint32_t number(Html *h) {
  h->p += 2;
  uint32_t base = (*h->p | 0x20) == 'x' ? 16 : 10, is = 0;
  h->p += base == 16;
  for (; *h->p != ';'; h->p++) {
    uint8_t c = *h->p;
    uint32_t digit = read_digit(c) ? c - '0' : base == 16 && read_letter(c) && (c | 0x20) <= 'f' ? (c | 0x20) - 'a' + 10u : 99;
    if (digit == 99) break;
    if (is < 0x110000) is = is * base + digit;
  }
  if (*h->p == ';') h->p++;
  return is >= 0x110000 || (is >= 0xd800 && is < 0xe000) || !read_is_char(is) ? 0 : is;
}

// Past the name after an &, and past its ; if HTML knows it: then its character, else 0, and what was written stands.
static uint32_t entity(Html *h) {
  const uint8_t *from = ++h->p;
  if (!name(h) || *h->p != ';' || h->p - from > 8) return 0;
  char padded[8] = {0};
  memcpy(padded, from, (size_t)(h->p - from));
  uint64_t is = aza_be64(padded);
  int32_t at, count = (int32_t)(sizeof characters / sizeof *characters);
  READ_PARTITION(at, count, k, aza_be64(characters[k].name) < is);
  if (at == count || aza_be64(characters[at].name) != is) return 0;
  h->p++;
  return characters[at].is;
}

static void reference(Html *h) {
  const uint8_t *from = h->p;
  uint32_t c;
  if (h->p[1] == '#') {
    if (!(c = number(h))) return;
  } else c = entity(h);
  words_come(h);
  if (c) say_char(h, c);
  else say(h, from, h->p);
}

// All in it is text, but for its own end tag.
static void script(Html *h) {
  const uint8_t *p = h->p;
  AzaStr own = read_name_text(h->tree->names, h->open[h->depth - 1].name);
  while ((p = memchr(p, '<', (size_t)(h->end - p)))) {
    if (p[1] == '/') {
      size_t i = 0;
      while (i < own.length && (p[2 + i] | 0x20) == own.at[i]) i++;
      if (i == own.length) break;
    }
    p++;
  }
  say_all(h, p ? p : h->end);
}

// ---- what isn't shown -----------------------------------------------------------------------------

static void mark(Html *h, bool comment) {
  if (!h->depth) h->under &= h->root;
  else if (!h->lost) read_tree_mark(h->tree, comment);
}

static void comment(Html *h) {
  const uint8_t *from = h->p += 4, *p = from;
  while ((p = memchr(p, '>', (size_t)(h->end - p)))) {
    if (p - from >= 2 && p[-1] == '-' && p[-2] == '-') break;
    if (p - from >= 3 && p[-1] == '!' && p[-2] == '-' && p[-3] == '-') break;
    p++;
  }
  h->p = p ? p + 1 : h->end;
  if (p) mark(h, true);
}

static void instruction(Html *h) {
  h->p += 2;
  if (!name(h)) return;
  const uint8_t *p = memchr(h->p, '>', (size_t)(h->end - h->p));
  h->p = p ? p + 1 : h->end;
  if (p) mark(h, false);
}

static bool literal(Html *h) {
  uint8_t quote = *h->p;
  if (quote != '"' && quote != '\'') return false;
  h->p++;
  while (*h->p && *h->p != quote) h->p++;
  if (*h->p) h->p++;
  return true;
}

static bool is_doctype(const Html *h) { return begins(h, '<', '!') && is_word(h->p + 2, "DOCTYPE"); }

static void doctype(Html *h) {
  h->p += 9;
  blanks(h);
  name(h);
  blanks(h);
  if (is_word(h->p, "SYSTEM")) {
    h->p += 6;
    blanks(h);
    literal(h);
  } else if (is_word(h->p, "PUBLIC")) {
    h->p += 6;
    blanks(h);
    literal(h);
    blanks(h);
    literal(h);
  }
  while (*h->p && *h->p != '>') h->p++;
  if (*h->p) h->p++;
  h->under = false;  // wherever it's written, it stands before all else
}

// ---- tags -----------------------------------------------------------------------------------------

static inline void put(ReadTree *t, uint32_t c) {
  t->char_count += read_put_char(t->chars + t->char_count, c);
}

// An attribute's value, at the end of the tree's `chars`.
static void value(Html *h) {
  ReadTree *t = h->tree;
  uint8_t quote = *h->p == '"' || *h->p == '\'' ? *h->p++ : 0;
  int32_t cut = -1;  // a character that is none ends the value, not the reading of it
  while (*h->p && (quote ? *h->p != quote : *h->p != '>' && !read_blank(*h->p))) {
    if (*h->p != '&') {
      t->chars[t->char_count++] = (char)*h->p++;
      if (quote) t->char_count = (int32_t)(read_copied(&h->p, t->chars + t->char_count, quote) - t->chars);
      continue;
    }
    const uint8_t *from = h->p;
    bool counted = h->p[1] == '#';
    uint32_t c = counted ? number(h) : entity(h);
    if (c) put(t, c);
    else if (counted) cut = cut < 0 ? t->char_count : cut;
    else {
      memcpy(t->chars + t->char_count, from, (size_t)(h->p - from));
      t->char_count += (int32_t)(h->p - from);
    }
  }
  if (quote && *h->p) h->p++;
  if (cut >= 0) t->char_count = cut;
}

// Those that say something without a value have their own name for one.
static bool speaks_alone(AzaStr name) {
  static const char all[][12] = {"checked", "compact", "declare", "defer", "disabled", "ismap", "multiple", "nohref", "noresize", "noshade", "nowrap", "readonly", "selected"};
  for (size_t i = 0; i < sizeof all / sizeof *all; i++) if (aza_same(name, aza_str(all[i]))) return true;
  return false;
}

static void attributes(Html *h, bool kept) {
  ReadTree *t = h->tree;
  char small[LONGEST_NAME + 8];
  h->element++;
  blanks(h);
  while (*h->p && *h->p != '>' && !begins(h, '/', '>')) {
    size_t length = small_name(h->p, small, true);
    if (!length) {
      while (*h->p && !read_blank(*h->p) && *h->p != '>' && !begins(h, '/', '>')) h->p++;
      blanks(h);
      continue;
    }
    h->p += length;
    AzaStr name = {small, length};
    int32_t number = read_met(t, name), *seen = read_mark_of(&h->seen, &h->seen_room, number), from = t->char_count;
    blanks(h);
    if (*h->p == '=') {
      h->p++;
      blanks(h);
      value(h);
    } else if (speaks_alone(name)) {
      memcpy(t->chars + from, small, length);
      t->char_count += (int32_t)length;
    }
    if (kept && *seen != h->element) {
      for (size_t i = length; i-- > 0;) if (small[i] == ':') { number = read_met(t, aza_from(name, i + 1)); break; }
      read_tree_attribute(t, number, t->char_count - from);
    } else t->char_count = from;
    *seen = h->element;
    blanks(h);
  }
}

static void start_tag(Html *h) {
  char small[LONGEST_NAME + 8];
  h->p++;
  size_t length = small_name(h->p, small, true);
  if (!length) {
    while (*h->p && *h->p != '>') h->p++;
    if (*h->p) h->p++;
    return;
  }
  h->p += length;
  AzaStr name = {small, length};
  int32_t number = read_met(h->tree, name);
  int kind = kind_of(number, name);
  make_way(h, kind);
  implied(h, kind);
  // There is one html, one head in it, and one body.
  bool dropped = (kind == TAG_HTML && h->depth) || (kind == TAG_HEAD && h->depth != 1) || (kind == TAG_BODY && is_open(h, TAG_BODY));
  if (dropped) h->ignored++;
  else {
    const char *colon = memchr(small, ':', length);
    bool prefixed = colon && colon > small && colon < small + length - 1;
    push_as(h, number, kind, prefixed ? read_name(h->tree->names, aza_from(name, (size_t)(colon + 1 - small))) : number);
  }
  attributes(h, !dropped && !h->lost);
  if (!h->depth) {
    if (*h->p == '>') h->p++;
    return;
  }
  // From here on it's about the innermost element, whether this tag is it or was dropped.
  if (begins(h, '/', '>')) h->p += 2;
  else if (*h->p == '>') {
    h->p++;
    if (!(never_ends >> inner(h) & 1)) return;
  }
  pop(h);
}

// Whether the innermost element ended.
static bool end_tag(Html *h) {
  char small[LONGEST_NAME + 8];
  h->p += 2;
  size_t length = small_name(h->p, small, true);
  if (!length) return false;
  h->p += length;
  while (*h->p && *h->p != '>') h->p++;
  if (*h->p) h->p++;
  AzaStr name = {small, length};
  int32_t number = read_name_known(h->tree->names, name);
  int kind = kind_of(number, name);
  if (h->ignored && (kind == TAG_HTML || kind == TAG_BODY || kind == TAG_HEAD)) return h->ignored--, false;
  if (!is_open(h, number)) return false;
  int32_t at = h->last[number];
  for (int i = holds[kind] + 1; i < HOLDS; i++) if (h->holding[i] > at) return false;
  while (h->depth >= at) pop(h);
  return true;
}

// ---- the page -------------------------------------------------------------------------------------

static void before_all(Html *h) {
  for (;;) {
    if (begins(h, '<', '!') && h->p[2] == '-' && h->p[3] == '-') comment(h);
    else if (!begins(h, '<', '?')) return;
    if (begins(h, '<', '?')) instruction(h);
    blanks(h);
  }
}

static void page(Html *h) {
  int32_t current = -1, depth = 0;  // the element whose content this is, as far as it was noticed
  for (;;) {
    if (begins(h, '<', '/')) {
      if (end_tag(h) && (current >= 0 || !h->depth)) current = h->depth ? h->open[h->depth - 1].name : -1, depth = h->depth;
      continue;
    }
    if (*h->p == '<' && h->depth && ended_by[inner(h)] && (read_letter(h->p[1]) || h->p[1] == '_' || h->p[1] == ':')) {
      char small[LONGEST_NAME + 8];
      AzaStr name = {small, small_name(h->p + 1, small, false)};
      int kind = kind_of(read_name_known(h->tree->names, name), name);
      if (ends(inner(h), kind)) {
        make_way(h, kind);
        continue;
      }
    }
    if (h->depth && depth >= h->depth && current != h->open[h->depth - 1].name) {
      if (!*h->p) close_all(h);
      current = h->depth ? h->open[h->depth - 1].name : -1;
      depth = h->depth;
      continue;
    }
    if (*h->p && (current == TAG_SCRIPT || current == TAG_STYLE)) {
      script(h);
      continue;
    }
    if (is_doctype(h)) doctype(h);
    if (is_word(h->p, "<!--")) comment(h);
    else if (begins(h, '<', '?')) instruction(h);
    else if (*h->p == '<') {
      start_tag(h);
      current = h->depth ? h->open[h->depth - 1].name : -1;
      depth = h->depth;
    } else if (*h->p == '&') reference(h);
    else if (*h->p) text(h);
    else break;
  }
}

void read_html(ReadTree *t, ReadSource source) {
  Html h = {.p = source.at, .end = source.at + source.length, .tree = t, .under = true};
  for (int marks = 0; marks < 2 && is_word(h.p, "\xef\xbb\xbf") && (!marks || h.end - h.p >= 4); marks++) h.p += 3;
  blanks(&h);
  before_all(&h);
  if (is_doctype(&h)) doctype(&h);
  blanks(&h);
  before_all(&h);
  page(&h);
  free(h.open);
  free(h.last);
  free(h.seen);
}
