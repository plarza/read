#include <stdlib.h>

#include "base/unicode.h"
#include "book/markup_inside.h"
#include "book/entities.inc"
#include "xp.h"

// A part as KOReader's engine has it. That repairs nothing: an element is closed by its own end tag, or by that of one around it, and by nothing else; so after a <br>
// nobody closed all the rest is inside it. Whatever isn't a tag as it takes them is skipped up to the next >. Every piece of text between two tags, comments or
// CDATA sections is a node of its own, and one longer than 8,192 characters several: here they are one, with breaks in it.

enum { LONGEST = 8192, LONGEST_NAME = 32 };

typedef struct {
  const uint8_t *p, *end;
  ReadTree *t;
  int32_t *open, open_room;              // for each name's number: how many of that name are open
  int32_t area;                          // the number of `textarea`
  bool inside;                           // the body has begun
  AzaBuf name, raw;                      // of the tag; of the element whose text is all until its end tag
} Reader;

static bool skip_blank(Reader *r) {
  while (r->p < r->end && read_blank(*r->p)) r->p++;
  return r->p < r->end;
}

static bool skip_to(Reader *r, char c) {
  const uint8_t *at = memchr(r->p, c, (size_t)(r->end - r->p));
  r->p = at ? at : r->end;
  return at != NULL;
}

static void pass(Reader *r, int32_t bytes) { r->p = r->end - r->p < bytes ? r->end : r->p + bytes; }

// A name, in small letters and without its prefix. False: it isn't one, though what was read of it is gone.
static bool take_name(Reader *r) {
  aza_clear(&r->name);
  if (r->p == r->end || !read_letter(*r->p)) return false;
  bool prefixed = false;
  for (; r->p < r->end; r->p++) {
    uint8_t c = *r->p;
    if (c == ':') {
      if (prefixed) break;
      prefixed = true;
      aza_clear(&r->name);
    } else if (read_letter(c) || read_digit(c) || c == '-' || c == '_' || c == '.') {
      aza_add_byte(&r->name, c >= 'A' && c <= 'Z' ? c | 0x20 : c);
    } else {
      break;
    }
  }
  return r->name.length && (r->p == r->end || strchr(" />?=\r\n", *r->p));
}

static bool is_open(const Reader *r, int32_t name) { return name >= 0 && name < r->open_room && r->open[name]; }

// ---- text

static uint32_t named(const uint8_t *name, size_t length) {
  size_t low = 0, high = sizeof characters / sizeof *characters;
  if (length > sizeof characters->name) return 0;
  while (low < high) {
    size_t middle = (low + high) / 2;
    int by = strncmp((const char *)name, characters[middle].name, length);
    if (!by && length < sizeof characters->name && characters[middle].name[length]) by = -1;
    if (!by) return characters[middle].is;
    if (by < 0) high = middle;
    else low = middle + 1;
  }
  return 0;
}

// What stands at an &, past which `p` goes; 0: nothing.
static uint32_t take_reference(const uint8_t **p, const uint8_t *end) {
  const uint8_t *at = *p + 1, *from = at;
  if (at < end && *at == '#') {
    bool hex = ++at < end && *at == 'x';
    uint32_t c = 0;
    for (at += hex; at < end && (read_digit(*at) || (hex && ((*at | 0x20) >= 'a' && (*at | 0x20) <= 'f'))); at++) {
      if (c < 0x110000) c = c * (hex ? 16 : 10) + (read_digit(*at) ? *at - '0' : (*at | 0x20) - 'a' + 10);
    }
    bool good = at < end && *at == ';' && c < 0x110000 && (c < 0xd800 || c > 0xdfff);
    *p = at + (at < end);
    return good ? c : 0;
  }
  if (at < end && !read_letter(*at)) {   // that by itself is taken for nothing, with what follows it
    int length;
    read_char(at, &length);
    *p = at + length < end ? at + length : end;
    return 0;
  }
  while (at < end && at - from < LONGEST_NAME && *at != ';' && *at != ' ') at++;
  uint32_t c = at < end && (*at == ';' || *at == ' ') ? named(from, (size_t)(at - from)) : 0;
  if (at - from == 4 && !memcmp(from, "apos", 4)) c = '\'';
  *p = c ? at + 1 : from;
  return c ? c : '&';
}

static bool takes_text(const Reader *r, int32_t name) {
  switch (name) {
    case TAG_TABLE: case TAG_COLGROUP: case TAG_COL: case TAG_THEAD: case TAG_TBODY: case TAG_TFOOT: case TAG_TR: case TAG_IMG: case TAG_AUDIO: case TAG_SOURCE: case TAG_LINK:
    case TAG_META: return false;
    default: break;
  }
  if (name < READ_TAG_COUNT) return true;
  static const char *const none[] = {"area", "base", "embed", "input", "param", "track"};
  AzaStr text = read_name_text(r->t->names, name);
  for (size_t i = 0; i < sizeof none / sizeof *none; i++) if (aza_same(text, aza_str(none[i]))) return false;
  return true;
}

static void say(Reader *r, const uint8_t *from, const uint8_t *to, bool raw) {
  ReadTree *t = r->t;
  if (!r->inside || from == to) return;
  ReadOpen *in = &t->open[t->depth - 1];
  int32_t name = t->nodes[in->node].name, last = in->last;
  if (!takes_text(r, name)) return;
  bool pre = is_open(r, TAG_PRE) || is_open(r, r->area);
  int32_t count = 0, column = 0;         // in <pre>: a tab is as many spaces as are left to every eighth, a line end being one before the first
  if ((name == TAG_PRE || name == r->area) && last < 0) {   // HTML has no line end right after <pre>, but it was counted
    const uint8_t *was = from;
    if (from < to && *from == '\r') from++;
    if (from < to && *from == '\n') from++;
    column = from > was;
  }
  if (last >= 0 && t->nodes[last].name == 0) read_tree_mark(t, false);
  uint16_t *units = t->units + t->length;
  while (from < to) {
    uint32_t c;
    int length = 1;
    if (*from == '&' && !raw) {
      c = take_reference(&from, to);
      length = 0;
    } else if (*from == '\r') {
      c = from + 1 < to && from[1] == '\n' ? 0 : '\n';
    } else {
      c = read_char(from, &length);
    }
    from += length;
    if (!c) continue;
    if (c == '\n') column = 0;
    if (c == '\t' && pre) {
      do units[count++] = ' '; while (++column % 8);
      continue;
    }
    count += read_put_unit(units + count, c);
    column++;
  }
  read_tree_said(t, count);
}

// One piece, or as many as it is too long for one.
static void say_all(Reader *r, const uint8_t *from, const uint8_t *to, bool raw) {
  while (to - from >= LONGEST) {
    const uint8_t *at = from, *space = NULL;
    int32_t count = 0;
    for (; at < to && count < LONGEST; count++) {
      int length;
      read_char(at, &length);
      bool alone = (*at == '\r' && !(at + 1 < to && at[1] == '\n')) || (*at == '\n' && !(at + 1 < to && at[1] == '\r'));
      if (*at == ' ' || alone) space = at + 1;
      at += length;
    }
    if (count < LONGEST) break;
    if (space) at = space;
    say(r, from, at, raw);
    from = at;
  }
  say(r, from, to, raw);
}

static const uint8_t *find(const uint8_t *from, const uint8_t *end, AzaStr what) {
  ptrdiff_t at = aza_find(aza_bytes(from, (size_t)(end - from)), what);
  return at < 0 ? end : from + at;
}

// The < of `</style` and its kind, for the element in `raw`.
static const uint8_t *end_of_raw(const Reader *r) {
  const uint8_t *at = r->p;
  size_t length = r->raw.length;
  while ((at = memchr(at, '<', (size_t)(r->end - at)))) {
    if ((size_t)(r->end - at) > length + 2 && at[1] == '/' && (at[length + 2] == '>' || read_blank(at[length + 2]))) {
      size_t k = 0;
      while (k < length && (at[2 + k] | 0x20) == r->raw.at[k]) k++;
      if (k == length) return at;
    }
    at++;
  }
  return r->end;
}

static void take_text(Reader *r) {
  const uint8_t *from = r->p;
  if (r->raw.length) {
    r->p = end_of_raw(r);
    aza_clear(&r->raw);
  } else {
    skip_to(r, '<');
  }
  say_all(r, from, r->p, false);
  pass(r, 1);
}

// ---- tags

// An end tag; true: the body's, after which nothing counts.
static bool close_one(Reader *r) {
  if (!r->inside) return false;
  int32_t name = read_name_known(r->t->names, aza_all(&r->name));
  if (name == TAG_BODY) return true;
  if (name <= 0 || !is_open(r, name)) return false;
  for (bool closed = false; !closed;) {
    int32_t last = r->t->nodes[r->t->open[r->t->depth - 1].node].name;
    r->open[last]--;
    read_tree_end(r->t);
    closed = last == name;
  }
  return false;
}

static void open_one(Reader *r, bool instruction, bool ended) {
  ReadTree *t = r->t;
  AzaStr name = aza_all(&r->name);
  if (!r->inside) {
    if (ended || instruction || !aza_same(name, AZA_STR("body"))) return;
    r->inside = true;
    read_tree_begin(t, TAG_BODY);
    return;
  }
  if (instruction && ended) {
    read_tree_mark(t, false);
    return;
  }
  if (instruction) {                     // <?this>: nothing says it's over
    AzaBuf asked = {0};
    aza_add_format(&asked, "?%.*s", AZA_ARG(name));
    aza_clear(&r->name);
    aza_add(&r->name, aza_all(&asked));
    aza_free(&asked);
    name = aza_all(&r->name);
  }
  int32_t number = read_name(t->names, name);
  read_tree_begin(t, number);
  if (ended) read_tree_end(t);
  else ++*read_mark_of(&r->open, &r->open_room, number);
}

// To the end of a tag. True: it ended in /> or ?>. `text`: what follows is text, and not the next tag already.
static bool pass_attributes(Reader *r, bool *text) {
  *text = true;
  while (skip_blank(r)) {
    if (*r->p == '>') return pass(r, 1), false;
    if (r->p + 1 < r->end && r->p[1] == '>' && (*r->p == '/' || *r->p == '?')) return pass(r, 2), true;
    if (!take_name(r)) {
      skip_to(r, '<');
      pass(r, 2);
      *text = false;
      return false;
    }
    if (!skip_blank(r) || *r->p != '=') continue;
    pass(r, 1);
    if (!skip_blank(r)) break;
    if (*r->p == '"' || *r->p == '\'') {
      char quote = (char)*r->p++;
      skip_to(r, quote);
      pass(r, 1);
    } else {
      while (r->p < r->end && *r->p != '>' && !read_blank(*r->p)) r->p++;
    }
  }
  return false;
}

// What follows a <. False at the body's end; `text`: text comes next.
static bool take_tag(Reader *r, bool *text) {
  uint8_t first = r->p < r->end ? *r->p : 0;
  *text = true;
  if (!skip_blank(r)) return true;
  AzaStr rest = aza_bytes(r->p, (size_t)(r->end - r->p));
  if (first == '!' && aza_starts(rest, AZA_STR("!--"))) {
    r->p = find(r->p + 3, r->end, AZA_STR("-->"));
    pass(r, 3);
    if (r->inside) read_tree_mark(r->t, true);
    return true;
  }
  if (first == '!' && aza_starts(rest, AZA_STR("![CDATA["))) {
    const uint8_t *from = r->p + 8;
    r->p = find(from, r->end, AZA_STR("]]>"));
    say_all(r, from, r->p, true);
    pass(r, 3);
    return true;
  }
  bool end = first == '/', instruction = first == '?';
  if (end || instruction) pass(r, 1);
  if (!take_name(r) || (r->p < r->end && *r->p == '=')) {
    skip_to(r, '>');
    pass(r, 1);
    return true;
  }
  if (end) {
    bool over = close_one(r);
    skip_to(r, '>');
    pass(r, 1);
    return !over;
  }
  AzaStr name = aza_all(&r->name);
  bool raw = aza_same(name, AZA_STR("style")) || aza_same(name, AZA_STR("script"));
  AzaBuf held = {0};
  aza_add(&held, name);                  // the attributes' names go where it was
  bool ended = pass_attributes(r, text);
  aza_clear(&r->name);
  aza_add(&r->name, aza_all(&held));
  if (raw && !ended) aza_add(&r->raw, aza_all(&held));
  aza_free(&held);
  open_one(r, instruction, ended);
  return true;
}

const ReadMarkup *read_as_theirs(AzaStr bytes, ReadNames *names) {
  AzaBuf own = {0}, room = {0};
  bool and, text = false;
  AzaStr utf8 = read_in_utf8(bytes, &own, &room, &and);
  if (!utf8.length || utf8.length > INT32_MAX / 16) {
    aza_free(&own);
    aza_free(&room);
    return NULL;
  }
  Reader r = {.p = (const uint8_t *)utf8.at, .t = read_tree_of(names), .area = read_name(names, AZA_STR("textarea"))};
  r.end = r.p + utf8.length;
  size_t tabs = 0;
  for (size_t i = 0; i < utf8.length; i++) tabs += utf8.at[i] == '\t';
  read_tree_start(r.t, utf8.length + tabs * 7);
  read_tree_begin(r.t, TAG_HTML);
  skip_to(&r, '<');
  pass(&r, 1);
  while (r.p < r.end && take_tag(&r, &text)) if (text) take_text(&r);
  while (r.t->depth) read_tree_end(r.t);
  const ReadMarkup *m = r.inside ? read_tree_finish(r.t) : NULL;
  read_tree_back(r.t);
  free(r.open);
  aza_free(&r.name);
  aza_free(&r.raw);
  aza_free(&own);
  aza_free(&room);
  return m;
}
