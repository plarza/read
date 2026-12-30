// XML, as every version of Read has had it read: what is well-formed and what isn't has to be decided alike, because a page that
// isn't is read as HTML, and that counts other nodes. A file that describes a book is read as far as it goes (`recover`), and what
// is left out of a damaged one is the same as ever too: that is why some of what follows does odd things after a mistake.
//
// The source ends in zeros, and nothing here goes past one: a zero is the end of what is being read.
#include <ctype.h>
#include <stdlib.h>

#include "markup_inside.h"

typedef enum { INTERNAL, EXTERNAL, UNPARSED } EntityKind;
typedef struct {
  AzaStr content;       // of an internal one, ending in a 0; an unparsed one has its notation's name for it
  EntityKind kind;
  bool less;                    // there's a < in it
  bool checked, valued, busy;   // what it says was looked at, as content or as a value; is being looked at
} Entity;

typedef struct { AzaStr a, b; uint64_t hash; int32_t is; } Slot;
typedef struct { Slot *slots; uint32_t count, room; } Map;    // two texts to a number: hostile files can declare any number of anything

typedef struct { AzaStr name; int32_t prefix, spaces; } Tag;  // an open element as it's written, how long its prefix is, and how many namespaces it declared
typedef struct { int32_t prefix, before; } Space;             // a declared prefix, and where it was declared before this
typedef struct { const uint8_t *p; int32_t base; Entity *of; } Frame;   // an entity's text, read for its mistakes only
typedef struct { const uint8_t *p; int32_t id; } Input;       // where the DTD goes on after a parameter entity

typedef struct {
  const uint8_t *p;
  ReadTree *tree;
  bool recover, well, halted;
  bool outside, spoken, alone;   // it has a DTD elsewhere; it referred to a parameter entity; standalone="yes"
  bool lost, loop;               // in a frame: a mistake; an entity that has itself in it

  Tag *tags;       int32_t depth, tag_room;
  Space *spaces;   int32_t space_count, space_room;
  int32_t *bound;  int32_t bound_room;                        // for each name's number: its place in `spaces` + 1
  int32_t *seen;   int32_t seen_room, element;                // for each name's number: the last element with that attribute
  Frame *frames;   int32_t frame_count, frame_room;

  Entity *entities;   int32_t entity_count, entity_room;
  Map general, parameter, types, defaults;                    // entities; attributes that aren't CDATA; namespaces elements have unsaid
  struct { AzaStr prefix; int32_t next; } *given; int32_t given_count, given_room;
  Input *inputs;   int32_t input_count, input_room, input_id, last_id;
  size_t replaced;                                            // bytes that entities stood for so far
  AzaArena arena;
  Tag first_tags[32];
  Space first_spaces[16];
} Xml;

enum { MOST_NESTED = 1024, MOST_REPLACED = 1 << 24, MOST_CONTENT = 2048, MOST_GIVEN = 256, FEW = 16 };
static const uint8_t nothing[READ_PAD];

#define MORE(items, room) ((room) = (room) ? (room) * 2 : 16, (items) = aza_grow((items), aza_times((size_t)(room), sizeof *(items))))
// The same where the first few have their place in Xml itself: a small page asks for no memory.
#define MORE_THAN(first, items, room)                                                                                    \
  do {                                                                                                                   \
    typeof(items) before_ = (items) == (first) ? NULL : (items);                                                         \
    (items) = aza_grow(before_, aza_times((size_t)(room) * 2, sizeof *(items)));                                          \
    if (!before_) memcpy((items), (first), sizeof (first));                                                              \
    (room) *= 2;                                                                                                         \
  } while (0)

// ---- mistakes -------------------------------------------------------------------------------------

static void halt(Xml *x) {
  x->halted = true;
  x->p = nothing;
  x->input_count = 1;
}

static void bad(Xml *x) {
  if (x->frame_count) {
    x->lost = true;
    x->p = nothing;
    return;
  }
  x->well = false;
  if (!x->recover) halt(x);
}

// ---- texts to numbers -----------------------------------------------------------------------------

static Slot *slot_of(Map *map, AzaStr a, AzaStr b) {
  uint64_t hash = aza_hash(a) * 31 + aza_hash(b);
  for (uint32_t at = (uint32_t)(hash >> 32) & (map->room - 1);; at = (at + 1) & (map->room - 1)) {
    Slot *s = &map->slots[at];
    if (!s->a.at) return s->hash = hash, s;
    if (s->hash == hash && aza_same(s->a, a) && aza_same(s->b, b)) return s;
  }
}

static int32_t map_get(Map *map, AzaStr a, AzaStr b) {
  if (!map->count) return -1;
  Slot *s = slot_of(map, a, b);
  return s->a.at ? s->is : -1;
}

// The first one said counts: false when there was one.
static bool map_put(Map *map, AzaStr a, AzaStr b, int32_t is) {
  if (map->count * 2 >= map->room) {
    Map more = {.count = map->count, .room = map->room ? map->room * 2 : 16};
    more.slots = AZA_ARRAY(Slot, more.room);
    for (uint32_t i = 0; i < map->room; i++) if (map->slots[i].a.at) *slot_of(&more, map->slots[i].a, map->slots[i].b) = map->slots[i];
    free(map->slots);
    *map = more;
  }
  Slot *s = slot_of(map, a, b);
  if (s->a.at) return false;
  s->a = a, s->b = b, s->is = is;
  map->count++;
  return true;
}

// ---- characters and names -------------------------------------------------------------------------

// The character here. A line that ends as Windows ends it is one line end, and so is a lone return.
static uint32_t look(Xml *x, int *length) {
  uint8_t c = *x->p;
  *length = 1;
  if (c >= 0x80) {
    uint32_t is = read_char(x->p, length);
    if (!read_is_char(is)) bad(x);
    return is;
  }
  if (c != '\r') return c;
  if (x->p[1] == '\n') x->p++;
  return '\n';
}
static inline bool good(uint32_t c) { return c && read_is_char(c); }

static bool is_name_start(uint32_t c) {
  if (c < 0x80) return read_letter((uint8_t)c) || c == '_' || c == ':';
  return (c >= 0xc0 && c <= 0x2ff && c != 0xd7 && c != 0xf7) || (c >= 0x370 && c <= 0x1fff && c != 0x37e) || c == 0x200c || c == 0x200d || (c >= 0x2070 && c <= 0x218f) ||
    (c >= 0x2c00 && c <= 0x2fef) || (c >= 0x3001 && c <= 0xd7ff) || (c >= 0xf900 && c <= 0xfdcf) || (c >= 0xfdf0 && c <= 0xfffd) || (c >= 0x10000 && c <= 0xeffff);
}
static bool is_name_part(uint32_t c) {
  return is_name_start(c) || (c < 0x80 && read_digit((uint8_t)c)) || c == '-' || c == '.' || c == 0xb7 || (c >= 0x300 && c <= 0x36f) || c == 0x203f || c == 0x2040;
}

typedef enum { A_NAME, WITHOUT_COLON, A_TOKEN } Kind;

// Past the name that begins at `p`, or `p`: there's none.
static const uint8_t *name_end(const uint8_t *p, Kind kind) {
  for (bool first = kind != A_TOKEN;; first = false) {
    int length;
    uint32_t c = read_char(p, &length);
    if (!(first ? is_name_start(c) : is_name_part(c)) || (c == ':' && kind == WITHOUT_COLON)) return p;
    p += length;
  }
}

static AzaStr name(Xml *x, Kind kind) {
  const uint8_t *from = x->p, *to = name_end(from, kind);
  int length;
  x->p = to;
  if (*to >= 0x80) look(x, &length);  // a character no file may have is a mistake here too
  return to > from ? aza_bytes(from, (size_t)(to - from)) : AZA_NONE;
}

static bool is_word(const uint8_t *p, const char *word) {
  while (*word) if (*p++ != (uint8_t)*word++) return false;
  return true;
}
static bool word(Xml *x, const char *is) { return is_word(x->p, is) ? x->p += strlen(is), true : false; }
static inline bool next_is(const Xml *x, char a, char b) { return x->p[0] == (uint8_t)a && x->p[1] == (uint8_t)b; }

static void parameter_here(Xml *x);

// How many blanks were skipped. In a parameter entity's text others may stand between words, and where one ends counts as a blank.
static int blanks(Xml *x) {
  bool within = x->input_count > 1;  // and once it was, to the end of these blanks
  int count = 0;
  for (;; count++) {
    if (read_blank(*x->p)) x->p++;
    else if (!within) return count;
    else if (*x->p == '%' && !read_blank(x->p[1]) && x->p[1]) parameter_here(x);
    else if (!*x->p && x->input_count > 1) {
      x->input_count--;
      x->p = x->inputs[x->input_count - 1].p;
      x->input_id = x->inputs[x->input_count - 1].id;
    } else return count;
  }
}

// The number of `&#…;`, or 0 after a mistake. `p` is past it.
static uint32_t number_of(const uint8_t **at, bool *wrong) {
  const uint8_t *p = *at + 2;
  bool hex = *p == 'x';
  uint32_t is = 0;
  *wrong = false;
  for (p += hex; *p != ';'; p++) {
    uint32_t digit = read_digit(*p) ? *p - '0' : hex && read_letter(*p) && (*p | 0x20) <= 'f' ? (*p | 0x20) - 'a' + 10u : 99;
    if (digit == 99) {
      *wrong = true;
      is = 0;
      break;
    }
    is = is * (hex ? 16 : 10) + digit;
    if (is > 0x110000) is = 0x110000;
  }
  if (*p == ';') p++;
  *at = p;
  if (is >= 0x110000 || !good(is) || (is >= 0xd800 && is < 0xe000)) return *wrong = true, 0;
  return is;
}

static uint32_t number(Xml *x) {
  bool wrong;
  uint32_t is = number_of(&x->p, &wrong);
  if (wrong) bad(x);
  return is;
}

static uint32_t own_entity(AzaStr s) {  // the five everybody has
  if (s.length == 2 && s.at[1] == 't') return s.at[0] == 'l' ? '<' : s.at[0] == 'g' ? '>' : 0;
  if (aza_same(s, AZA_STR("amp"))) return '&';
  if (aza_same(s, AZA_STR("quot"))) return '"';
  return aza_same(s, AZA_STR("apos")) ? '\'' : 0;
}

// ---- entities -------------------------------------------------------------------------------------

static bool undeclared_is_wrong(const Xml *x) { return x->frame_count || x->alone || (!x->outside && !x->spoken); }

// `&name;`: one of the five as its character, or one the file declares.
static uint32_t entity(Xml *x, bool in_value, Entity **own) {
  *own = NULL;
  x->p++;
  AzaStr is = name(x, A_NAME);
  if (!is.at) return bad(x), 0;
  if (*x->p != ';') return bad(x), 0;
  x->p++;
  uint32_t c = own_entity(is);
  if (c) return c;
  int32_t at = map_get(&x->general, is, AZA_NONE);
  if (at < 0) {
    if (undeclared_is_wrong(x)) bad(x);
    return 0;
  }
  Entity *e = &x->entities[at];
  *own = e;
  if (e->kind == UNPARSED || (in_value && (e->kind == EXTERNAL || e->less))) bad(x);
  return 0;
}

static void empty(Entity *e) {
  if (e->content.at) *(char *)(uintptr_t)e->content.at = 0;  // its own: in the arena
  e->content.length = 0;
  e->less = false;
}

// What an entity says may stand in an attribute when every one it names in turn is there, whole, without a <, and isn't itself. After a
// wrong number, or one that has itself in it, nothing is left of any it was found in.
static void look_into(Xml *x, Entity *first) {
  AZA_LIST(Frame) on = {0};
  first->checked = true;
  if (first->kind != INTERNAL) return;
  first->busy = true;
  AZA_PUSH(&on, ((Frame){(const uint8_t *)first->content.at, 0, first}));
  while (on.count) {
    Frame *f = &on.items[on.count - 1];
    f->p = (const uint8_t *)strchr((const char *)f->p, '&');
    bool broken = false;
    if (!f->p) {
      f->of->busy = false;
      f->of->valued = true;
      on.count--;
      continue;
    }
    if (f->p[1] == '#') number_of(&f->p, &broken);
    else {
      const uint8_t *from = ++f->p, *to = name_end(from, A_NAME);
      AzaStr is = aza_bytes(from, (size_t)(to - from));
      f->p = to;
      if (to == from || *to != ';') {
        bad(x);
        continue;
      }
      f->p++;
      if (own_entity(is)) continue;
      int32_t at = map_get(&x->general, is, AZA_NONE);
      if (at < 0) {
        if (undeclared_is_wrong(x)) bad(x);
        continue;
      }
      Entity *e = &x->entities[at];
      if (e->kind != INTERNAL || e->less) bad(x);
      if (e->kind != INTERNAL || !e->content.at || e->valued) continue;
      broken = e->busy || on.count >= MOST_NESTED;
      if (!broken) {
        e->busy = true;
        AZA_PUSH(&on, ((Frame){(const uint8_t *)e->content.at, 0, e}));
      }
    }
    if (!broken) continue;
    bad(x);
    while (on.count) {
      Entity *of = on.items[--on.count].of;
      of->busy = false;
      of->valued = true;
      empty(of);
    }
  }
  free(on.items);
}

// ---- attributes -----------------------------------------------------------------------------------

static inline void put(ReadTree *t, uint32_t c) {
  t->char_count += read_put_char(t->chars + t->char_count, c);
}

// The value, at the end of the tree's `chars`; how long, or -1: there's none. `words`: it isn't CDATA, so its blanks count as in a list of words.
static int32_t value(Xml *x, bool words) {
  ReadTree *t = x->tree;
  int32_t from = t->char_count;
  uint8_t quote = *x->p;
  if (quote != '"' && quote != '\'') return bad(x), -1;
  x->p++;
  for (;;) {
    t->char_count = (int32_t)(read_copied(&x->p, t->chars + t->char_count, quote) - t->chars);
    int length;
    uint32_t c = look(x, &length);
    if (*x->p == quote || !good(c) || c == '<') break;
    if (c == '&' && x->p[1] == '#') {
      uint32_t is = number(x);
      if (is) put(t, is);
    } else if (c == '&') {
      Entity *own;
      uint32_t is = entity(x, true, &own);
      if (is) put(t, is);
      if (!own || !own->content.at) continue;
      if (!own->checked) look_into(x, own);
      // What it says goes in as it's written there: up to a limit, for a short name can stand for much, and be said often.
      if (own->content.length && (x->replaced += own->content.length) <= MOST_REPLACED) {
        read_tree_more_chars(t, own->content.length);
        memcpy(t->chars + t->char_count, own->content.at, own->content.length);
        t->char_count += (int32_t)own->content.length;
      }
    } else {
      put(t, c == '\n' || c == '\t' ? ' ' : c);
      x->p += length;
    }
  }
  if (*x->p == quote && !x->halted) x->p++;
  else bad(x);
  if (words) {
    int32_t to = from;
    for (int32_t i = from; i < t->char_count; i++) if (t->chars[i] != ' ' || (to > from && t->chars[to - 1] != ' ')) t->chars[to++] = t->chars[i];
    while (to > from && t->chars[to - 1] == ' ') to--;
    t->char_count = to;
  }
  return t->char_count - from;
}

// A name with its prefix. Where the colons are odd it's all name, or all after the first is.
static bool full_name(Xml *x, AzaStr *whole, int32_t *prefix) {
  const uint8_t *from = x->p;
  *prefix = 0;
  if (read_letter(*from)) {
    int n = read_name_run(from);
    if (from[n] == ':' && read_letter(from[n + 1])) {
      *prefix = n;
      n += 1 + read_name_run(from + n + 1);
    }
    if (from[n] < 0x80 && from[n] != ':' && n - *prefix < 16) {  // as nearly all are
      x->p += n;
      return *whole = aza_bytes(from, (size_t)n), true;
    }
    *prefix = 0;
  }
  AzaStr first = name(x, WITHOUT_COLON);
  if (!first.at) {
    if (*x->p != ':') return false;
    *whole = name(x, A_NAME);
    return whole->at != NULL;
  }
  if (*x->p == ':') {
    x->p++;
    if (!name(x, WITHOUT_COLON).at) name(x, A_TOKEN);
    else {
      *prefix = (int32_t)first.length;
      if (*x->p == ':') {
        x->p++;
        name(x, A_NAME);
      }
    }
  }
  if (x->p < from || x->halted || x->lost) return false;
  *whole = aza_bytes(from, (size_t)(x->p - from));
  return true;
}

static void space_push(Xml *x, int32_t prefix) {
  if (x->space_count == x->space_room) MORE_THAN(x->first_spaces, x->spaces, x->space_room);
  int32_t *bound = read_mark_of(&x->bound, &x->bound_room, prefix);
  x->spaces[x->space_count++] = (Space){prefix, *bound};
  *bound = x->space_count;
}
static void spaces_pop(Xml *x, int32_t count) {
  while (count--) {
    Space *s = &x->spaces[--x->space_count];
    x->bound[s->prefix] = s->before;
  }
}
static bool is_declared(Xml *x, AzaStr prefix) {
  if (aza_same(prefix, AZA_STR("xml"))) return true;
  int32_t number = read_name_known(x->tree->names, prefix);
  return number >= 0 && number < x->bound_room && x->bound[number];
}

// xmlns="…" and xmlns:prefix="…". Some may not be said, and then nothing is.
static void declare(Xml *x, AzaStr prefix, AzaStr uri, int32_t before, bool *plain) {
  bool xml = aza_same(uri, AZA_STR("http://www.w3.org/XML/1998/namespace"));
  if (aza_same(prefix, AZA_STR("xml")) || xml || aza_same(prefix, AZA_STR("xmlns")) || aza_same(uri, AZA_STR("http://www.w3.org/2000/xmlns/"))) return;
  if (!prefix.at) {
    if (*plain) bad(x);
    *plain = true;
    return;
  }
  if (!uri.length) return;
  int32_t number = read_name(x->tree->names, prefix);
  if (*read_mark_of(&x->bound, &x->bound_room, number) > before) bad(x);
  else space_push(x, number);
}

static inline void tag_push(Xml *x, Tag tag) {
  if (x->depth == x->tag_room) MORE_THAN(x->first_tags, x->tags, x->tag_room);
  x->tags[x->depth++] = tag;
}

// Past the <. True: it is open. The element is there even when its tag is broken off.
static bool start(Xml *x) {
  ReadTree *t = x->tree;
  bool mute = x->frame_count;
  AzaStr tag;
  int32_t prefix, spaces = x->space_count;
  if (!full_name(x, &tag, &prefix)) return bad(x), false;
  AzaStr tag_prefix = prefix ? aza_upto(tag, (size_t)prefix) : AZA_NONE, local = aza_from(tag, prefix ? (size_t)prefix + 1 : 0);
  if (*x->p == '>' && !prefix && !mute && !x->defaults.count) {  // as most are
    read_tree_begin(t, read_met_tag(t, tag));
    x->p++;
    tag_push(x, (Tag){tag, 0, 0});
    return true;
  }
  if (!mute) read_tree_begin(t, 1);
  int32_t node = t->count - 1, few[FEW], count = 0;
  bool plain = false;
  x->element++;
  // Attributes as nearly all are: a blank, a plain name, and a value that is as it's written.
  if (!mute && !x->types.count) {
    const uint8_t *p = x->p;
    while (count < FEW && *p == ' ' && read_letter(p[1])) {
      int n = read_name_run(p + 1);
      const uint8_t *from = p + 1, *v = from + n + 2;
      uint8_t quote = v[-1];
      if (v[-2] != '=' || (quote != '"' && quote != '\'') || (n == 5 && is_word(from, "xmlns"))) break;
      int32_t length = (int32_t)(read_copied(&v, t->chars + t->char_count, quote) - (t->chars + t->char_count));
      if (*v != quote) break;
      int32_t number = read_met(t, aza_bytes(from, (size_t)n));
      for (int32_t i = 0; i < count; i++) if (few[i] == number) bad(x);
      if (x->halted) return false;
      few[count++] = number;
      t->char_count += length;
      read_tree_attribute(t, number, length);
      p = v + 1;
    }
    x->p = p;
  }
  bool on = !count || read_blank(*x->p) || *x->p == '>' || next_is(x, '/', '>');
  if (!on) bad(x);
  else blanks(x);
  while (on && *x->p != '>' && !next_is(x, '/', '>') && (*x->p >= 0x20 || read_blank(*x->p))) {
    AzaStr whole;
    int32_t own_prefix, length = -1, chars = t->char_count;
    if (!full_name(x, &whole, &own_prefix)) bad(x);
    else {
      bool words = x->types.count && map_get(&x->types, tag, whole) > 0;
      blanks(x);
      if (*x->p == '=') {
        x->p++;
        blanks(x);
        length = value(x, words);
      } else bad(x);
    }
    if (length >= 0) {
      AzaStr is = aza_from(whole, own_prefix ? (size_t)own_prefix + 1 : 0), said = {t->chars + chars, (size_t)length};
      if (!own_prefix && aza_same(is, AZA_STR("xmlns"))) declare(x, AZA_NONE, said, spaces, &plain);
      else if (own_prefix == 5 && is_word((const uint8_t *)whole.at, "xmlns")) declare(x, is, said, spaces, &plain);
      else {
        // The same one twice. A few are compared with each other, many are marked.
        int32_t number = read_met(t, whole);
        if (count < FEW) {
          for (int32_t i = 0; i < count; i++) if (few[i] == number) bad(x);
          few[count] = number;
        } else {
          if (count == FEW) for (int32_t i = 0; i < FEW; i++) *read_mark_of(&x->seen, &x->seen_room, few[i]) = x->element;
          int32_t *seen = read_mark_of(&x->seen, &x->seen_room, number);
          if (*seen == x->element) bad(x);
          *seen = x->element;
        }
        count++;
        if (!mute && !x->halted) {
          for (size_t i = whole.length; i-- > 0;) if (whole.at[i] == ':') { number = read_met(t, aza_from(whole, i + 1)); break; }
          read_tree_attribute(t, number, length);
          chars = t->char_count;
        }
      }
    }
    t->char_count = chars;
    if (*x->p == '>' || next_is(x, '/', '>')) break;
    if (!blanks(x)) {
      bad(x);
      break;
    }
  }
  if (x->defaults.count) {
    // Namespaces the DTD gives this element, where it doesn't say so itself.
    for (int32_t i = map_get(&x->defaults, tag, AZA_NONE); i >= 0; i = x->given[i].next) {
      int32_t number = read_name(t->names, x->given[i].prefix);
      if (*read_mark_of(&x->bound, &x->bound_room, number) <= spaces) space_push(x, number);
    }
  }
  if (!mute && !x->halted) t->nodes[node].name = read_met_tag(t, prefix && !is_declared(x, tag_prefix) ? tag : local);
  if (*x->p == '>') {
    x->p++;
    tag_push(x, (Tag){tag, prefix, x->space_count - spaces});
    return true;
  }
  if (next_is(x, '/', '>')) x->p += 2;
  else bad(x);
  if (!mute) read_tree_end(t);
  spaces_pop(x, x->space_count - spaces);
  return false;
}

// Whether `p` goes on as a name does.
static inline bool goes_on(const uint8_t *p, AzaStr name) {
  if (name.length > 8) return strncmp((const char *)p, name.at, name.length) == 0;
  return (aza_le64(p) ^ aza_le64(name.at)) << (64 - name.length * 8) == 0;
}

// `</`: whatever it names, the innermost element ends here.
static void end(Xml *x) {
  const Tag *tag = &x->tags[x->depth - 1];
  x->p += 2;
  if (goes_on(x->p, tag->name) && (x->p[tag->name.length] == '>' || read_blank(x->p[tag->name.length]))) x->p += tag->name.length;
  else {
    AzaStr whole;
    int32_t prefix = 0;
    bool same;
    if (tag->prefix) same = full_name(x, &whole, &prefix) && prefix == tag->prefix;
    else same = (whole = name(x, A_NAME)).at != NULL;
    if (!same || !aza_same(whole, tag->name)) {
      blanks(x);
      if (*x->p == '>') x->p++;
      bad(x);
      goto over;
    }
  }
  blanks(x);
  if (*x->p == '>') x->p++;
  else bad(x);
over:
  spaces_pop(x, tag->spaces);
  x->depth--;
  if (!x->frame_count) read_tree_end(x->tree);
}

// ---- content --------------------------------------------------------------------------------------

// What nobody has to look at any more: every character in it is one.
static void say(Xml *x, const uint8_t *from, const uint8_t *to) {
  if (x->frame_count || x->halted || !x->tree->depth) return;
  uint16_t *out = x->tree->units + x->tree->length, *at = out;
  while (from < to) {
    int length;
    uint32_t c = read_char(from, &length);
    at += read_put_unit(at, c);
    from += length;
  }
  read_tree_said(x->tree, (int32_t)(at - out));
}

static void say_char(Xml *x, uint32_t c) {
  char bytes[4];
  int length = read_put_char(bytes, c);
  say(x, (const uint8_t *)bytes, (const uint8_t *)bytes + length);
}

static inline bool is_plain(uint8_t c) { return (c >= 0x20 && c < 0x80 && c != '<' && c != '&' && c != ']') || c == '\t' || c == '\n'; }

static void text(Xml *x) {
  const uint8_t *in = x->p;
  do {
    for (;; in++) {
      while (is_plain(*in)) in++;
      if (*in != ']') break;
      if (in[1] == ']' && in[2] == '>') {
        // Everything since the last piece goes with it: so it always has.
        x->p = in + 1;
        bad(x);
        return;
      }
    }
    say(x, x->p, in);
    x->p = in;
    if (*in == '\r' && in[1] == '\n') {
      x->p = ++in;
      in++;
      continue;
    }
    if (*in == '<' || *in == '&') return;
  } while ((*in >= 0x20 && *in < 0x80) || *in == '\t' || *in == '\n');
  // From here on character by character: something in it isn't ASCII, or is a lone return.
  int length;
  uint32_t c = look(x, &length);
  const uint8_t *from = x->p;
  while (c != '<' && c != '&' && good(c)) {
    if (c == ']' && x->p[1] == ']' && x->p[2] == '>') bad(x);
    if (x->halted || x->lost) return;
    if (*x->p == '\r') {
      say(x, from, x->p);
      say_char(x, '\n');
      from = x->p + 1;
    }
    x->p += length;
    const uint8_t *here = x->p;
    c = look(x, &length);
    if (x->p != here) {  // the return before a line end is no character
      say(x, from, here);
      from = x->p;
    }
    if (x->halted || x->lost) return;
  }
  say(x, from, x->p);
  if (c && !good(c)) {
    const uint8_t *past = x->p + length;
    bad(x);
    if (!x->halted && !x->lost) x->p = past;
  }
}

// The same where a mistake ends it all: straight into the tree, and everybody's five entities with it. False: here is one that isn't.
static bool text_at_once(Xml *x) {
  ReadTree *t = x->tree;
  uint16_t *from = t->units + t->length, *out = from;
  const uint8_t *p = x->p;
  bool on = true, fine = true;
  while (on) {
    out = read_widened(&p, out);
    if (*p == '&') {
      uint32_t c = 0;
      const uint8_t *next = p;
      if (p[1] == '#') {
        bool wrong;
        c = number_of(&next, &wrong);
      } else if (is_word(p + 1, "amp;")) c = '&', next += 5;
      else if (is_word(p + 1, "lt;")) c = '<', next += 4;
      else if (is_word(p + 1, "gt;")) c = '>', next += 4;
      else if (is_word(p + 1, "quot;")) c = '"', next += 6;
      else if (is_word(p + 1, "apos;")) c = '\'', next += 6;
      if (!c) fine = on = false;
      else out += read_put_unit(out, c), p = next;
    } else if (*p == '\r') {
      *out++ = '\n';
      p += p[1] == '\n' ? 2 : 1;
    } else if (*p == ']' && !(p[1] == ']' && p[2] == '>')) *out++ = *p++;
    else on = false;
  }
  x->p = p;
  read_tree_said(t, (int32_t)(out - from));
  if (fine && *p && *p != '<') bad(x);
  return fine;
}

static void comment(Xml *x) {
  x->p += 4;
  const uint8_t *in = x->p;
  for (;;) {
    while ((*in >= 0x20 && *in < 0x80 && *in != '-') || *in == '\t' || *in == '\n') in++;
    if (*in == '\r' && in[1] == '\n') {
      in += 2;
      continue;
    }
    if (*in != '-') break;
    if (in[1] == '-') {
      if (in[2] == '>') {
        x->p = in + 3;
        if (!x->frame_count) read_tree_mark(x->tree, true);
        return;
      }
      bad(x);
      if (x->halted || x->lost) return;
      in++;
    }
    in++;
  }
  // Something else than ASCII: from here on in threes.
  x->p = in;
  uint32_t three[3];
  int length = 0;
  for (int i = 0; i < 3; i++) {
    x->p += length;
    three[i] = look(x, &length);
    if (x->halted || x->lost) return;
    if (!good(three[i])) return bad(x);
  }
  while (good(three[2]) && !(three[2] == '>' && three[1] == '-' && three[0] == '-')) {
    if (three[1] == '-' && three[0] == '-') bad(x);
    if (x->halted || x->lost) return;
    three[0] = three[1];
    three[1] = three[2];
    x->p += length;
    three[2] = look(x, &length);
  }
  if (!good(three[2])) return bad(x);
  x->p++;
  if (!x->frame_count) read_tree_mark(x->tree, true);
}

static void instruction(Xml *x) {
  x->p += 2;
  AzaStr target = name(x, A_NAME);
  if (!target.at) return bad(x);
  if (target.length == 3 && (target.at[0] | 0x20) == 'x' && (target.at[1] | 0x20) == 'm' && (target.at[2] | 0x20) == 'l') bad(x);
  if (!next_is(x, '?', '>')) {
    if (!blanks(x)) bad(x);
    int length;
    uint32_t c = look(x, &length);
    while (good(c) && !(c == '?' && x->p[1] == '>')) {
      x->p += length;
      c = look(x, &length);
    }
    if (c != '?') return bad(x);
  }
  x->p += 2;
  if (!x->frame_count && !x->halted) read_tree_mark(x->tree, false);
}

static void cdata(Xml *x) {
  x->p += 9;
  int length = 0;
  uint32_t three[3];
  const uint8_t *from = x->p;
  for (int i = 0; i < 3; i++) {
    x->p += length;
    three[i] = look(x, &length);
    if (i < 2 && !good(three[i])) return bad(x);
    if (!i) from = x->p;
  }
  while (good(three[2]) && !(three[0] == ']' && three[1] == ']' && three[2] == '>')) {
    three[0] = three[1];
    three[1] = three[2];
    x->p += length;
    three[2] = look(x, &length);
  }
  if (three[2] != '>') return bad(x);
  // It is there whole: only now it's said.
  const uint8_t *to = x->p - 2;
  x->p++;
  while (from < to) {
    const uint8_t *stop = memchr(from, '\r', (size_t)(to - from));
    say(x, from, stop ? stop : to);
    if (!stop) break;
    from = stop + 1;
    if (from >= to || *from != '\n') say_char(x, '\n');
  }
}

static void reference(Xml *x) {
  if (x->p[1] == '#') {
    uint32_t c = number(x);
    if (c) say_char(x, c);
    return;
  }
  Entity *own;
  uint32_t c = entity(x, false, &own);
  if (!x->well) return;  // after any mistake even &amp; is left out
  if (c) return say_char(x, c);
  if (!own || own->checked || own->kind != INTERNAL) return;
  // What the file declares itself isn't shown, but the first time it's named it has to be well-formed.
  if (own->busy || x->frame_count >= MOST_NESTED) {
    x->loop = true;
    return bad(x);
  }
  if (!own->content.at) return bad(x);
  if (x->frame_count == x->frame_room) MORE(x->frames, x->frame_room);
  x->frames[x->frame_count++] = (Frame){x->p, x->depth, own};
  read_tree_more_chars(x->tree, own->content.length);
  own->busy = true;
  x->p = (const uint8_t *)own->content.at;
}

// Everything in the element that is open, or in an entity, until neither goes on.
static void content(Xml *x) {
  int32_t base = x->depth;
  bool at_once = !x->recover;
  for (;;) {
    while (*x->p) {
      const uint8_t *before = x->p;
      if (*x->p == '<') {
        if (read_letter(x->p[1])) {
          x->p++;
          start(x);
        } else if (x->p[1] == '?') instruction(x);
        else if (is_word(x->p, "<![CDATA[")) cdata(x);
        else if (is_word(x->p, "<!--")) comment(x);
        else if (x->p[1] == '/') {
          if (x->depth <= (x->frame_count ? x->frames[x->frame_count - 1].base : base)) break;
          end(x);
        } else {
          x->p++;
          start(x);
        }
      } else if (at_once && !x->frame_count) {
        if (!text_at_once(x)) reference(x);
      } else if (*x->p == '&') reference(x);
      else text(x);
      if (x->p == before) {
        bad(x);
        halt(x);
      }
    }
    if (!x->frame_count) return;
    Frame *f = &x->frames[x->frame_count - 1];
    bool fine = !x->lost && !*x->p && x->depth == f->base;
    while (x->depth > f->base) spaces_pop(x, x->tags[--x->depth].spaces);
    f->of->busy = false;
    f->of->checked = true;
    x->p = f->p;
    x->frame_count--;
    if (fine) continue;
    empty(f->of);  // whoever names it from now on names nothing
    if (x->frame_count) {
      bad(x);
      continue;
    }
    bool loop = x->loop;
    x->lost = x->loop = false;
    bad(x);
    if (loop) halt(x);
  }
}

// ---- the DTD --------------------------------------------------------------------------------------

static void literal(Xml *x) {
  uint8_t quote = *x->p;
  if (quote != '"' && quote != '\'') return bad(x);
  x->p++;
  int length;
  uint32_t c = look(x, &length);
  while (good(c) && c != quote) {
    x->p += length;
    c = look(x, &length);
  }
  if (!good(c)) bad(x);
  else x->p++;
}

static bool public_literal(Xml *x) {
  uint8_t quote = *x->p;
  if (quote != '"' && quote != '\'') return false;
  x->p++;
  while (*x->p && *x->p != quote && (read_letter(*x->p) || read_digit(*x->p) || strchr(" \r\n-'()+,./:=?;!*#@$_%", *x->p))) x->p++;
  if (*x->p != quote) bad(x);
  else x->p++;
  return true;
}

// SYSTEM "…" or PUBLIC "…" "…": whether there's any. `strict`: the second is needed.
static bool elsewhere(Xml *x, bool strict, AzaStr *uri) {
  *uri = AZA_NONE;
  bool some = false;
  if (word(x, "PUBLIC")) {
    if (!blanks(x)) bad(x);
    if (!public_literal(x)) bad(x);
    else some = true;
    int blank = blanks(x);
    if (!strict && (!blank || (*x->p != '"' && *x->p != '\''))) return some;
    if (!blank) bad(x);
  } else if (word(x, "SYSTEM")) {
    if (!blanks(x)) bad(x);
  } else return false;
  const uint8_t *from = x->p + 1;
  if (*x->p != '"' && *x->p != '\'') return bad(x), some;
  literal(x);
  if (x->p > from) *uri = aza_bytes(from, (size_t)(x->p - from));
  return true;
}

static void parameter_here(Xml *x) {
  x->p++;
  AzaStr is = name(x, A_NAME);
  if (!is.at) return bad(x);
  if (*x->p != ';') return bad(x);
  x->p++;
  int32_t at = map_get(&x->parameter, is, AZA_NONE);
  if (at < 0) {
    if (undeclared_is_wrong(x)) bad(x);
    x->spoken = true;
    return;
  }
  const Entity *e = &x->entities[at];
  if (e->kind != INTERNAL) return;
  x->spoken = true;
  x->replaced += e->content.length + 64;
  if (x->input_count > MOST_NESTED || x->replaced > MOST_REPLACED) {
    bad(x);
    if (!x->halted) halt(x);
    return;
  }
  if (x->input_count >= x->input_room) MORE(x->inputs, x->input_room);
  x->inputs[x->input_count - 1] = (Input){x->p, x->input_id};
  x->input_id = ++x->last_id;
  x->inputs[x->input_count++] = (Input){NULL, x->input_id};
  x->p = (const uint8_t *)e->content.at;
}

// An entity's text with the numbers and parameter entities in it put in their place. False: a mistake.
static bool replaced(Xml *x, AzaBuf *out, AzaStr in) {
  AZA_LIST(const char *) on = {0};
  bool fine = true;
  AZA_PUSH(&on, in.at);
  while (on.count && fine) {
    const char *from = on.items[on.count - 1], *p = from + strcspn(from, "&%");
    while (*p == '&' && p[1] != '#') p += 1 + strcspn(p + 1, "&%");
    aza_add(out, aza_bytes(from, (size_t)(p - from)));
    if (!*p) {
      on.count--;
      continue;
    }
    if (*p == '&') {
      bool wrong;
      const uint8_t *at = (const uint8_t *)p;
      char bytes[4];
      uint32_t c = number_of(&at, &wrong);
      on.items[on.count - 1] = (const char *)at;
      fine = !wrong;
      if (fine) aza_add(out, aza_bytes(bytes, (size_t)read_put_char(bytes, c)));
      continue;
    }
    const uint8_t *name_at = (const uint8_t *)p + 1, *to = name_end(name_at, A_NAME);
    fine = to > name_at && *to == ';';
    if (!fine) break;
    on.items[on.count - 1] = (const char *)to + 1;
    int32_t at = map_get(&x->parameter, aza_bytes(name_at, (size_t)(to - name_at)), AZA_NONE);
    bool wrong = at < 0 && undeclared_is_wrong(x);
    x->spoken = true;
    if (at < 0) fine = !wrong;
    else {
      const Entity *e = &x->entities[at];
      x->replaced += e->content.length + 64;
      fine = e->kind == INTERNAL && on.count < MOST_NESTED && x->replaced <= MOST_REPLACED;
      if (fine) AZA_PUSH(&on, e->content.at);
    }
  }
  free(on.items);
  return fine;
}

// The quoted text of an entity, or none after a mistake.
static AzaStr entity_text(Xml *x) {
  uint8_t quote = *x->p++;
  AzaBuf raw = {0}, out = {0};
  int length;
  uint32_t c = look(x, &length);
  while (good(c) && c != quote) {
    char bytes[4];
    aza_add(&raw, aza_bytes(bytes, (size_t)read_put_char(bytes, c)));
    x->p += length;
    c = look(x, &length);
  }
  AzaStr is = AZA_NONE;
  if (!good(c)) bad(x);
  else {
    x->p++;
    bool fine = true;
    AzaStr text = aza_all(&raw);
    for (const char *p = text.at; fine && *(p += strcspn(p, "&%"));) {
      const uint8_t *from = (const uint8_t *)p + 1, *to = name_end(from, A_NAME);
      if (*p == '&' && p[1] == '#') to = from;
      else fine = to > from && *to == ';' && (*p == '&' || x->input_count > 1);
      p = (const char *)to + (to > from);
    }
    if (fine && replaced(x, &out, text)) {
      char *at = aza_put(&x->arena, out.length + READ_PAD);
      if (out.length) memcpy(at, out.at, out.length);
      is = aza_bytes(at, out.length);
    } else bad(x);
  }
  aza_free(&raw);
  aza_free(&out);
  return is;
}

// Whether an address, up to its quote, names a place in a file: no entity's may. One that is no address at all may be anything.
static bool has_fragment(AzaStr uri, uint8_t quote) {
  bool found = false;
  for (size_t i = 0; i < uri.length && (uint8_t)uri.at[i] != quote; i++) {
    uint8_t c = (uint8_t)uri.at[i];
    if (read_letter(c) || read_digit(c) || (c && strchr("-._~!$&'()*+,;=:@/?", c)) || (found && (c == '[' || c == ']'))) continue;
    if (c == '#' && !found) found = true;
    else if (c != '%' || !isxdigit((uint8_t)uri.at[i + 1]) || !isxdigit((uint8_t)uri.at[i + 2])) return false;
  }
  return found;
}

static void entity_declared(Xml *x) {
  int32_t id = x->input_id;
  x->p += 8;
  if (!blanks(x)) bad(x);
  bool parameter = *x->p == '%';
  if (parameter) {
    x->p++;
    if (!blanks(x)) bad(x);
  }
  AzaStr is = name(x, A_NAME);
  if (!is.at) return bad(x);
  if (!blanks(x)) bad(x);
  Entity e = {0};
  bool keep = true;
  if (*x->p == '"' || *x->p == '\'') {
    e.content = entity_text(x);
    e.less = e.content.length && memchr(e.content.at, '<', e.content.length);
    keep = e.content.at || !parameter;
  } else {
    AzaStr uri;
    if (!elsewhere(x, true, &uri)) bad(x);
    e.kind = EXTERNAL;
    keep = uri.at || !parameter;
    if (uri.at && has_fragment(uri, (uint8_t)uri.at[-1])) bad(x);
    if (!parameter) {
      if (*x->p != '>' && !blanks(x)) bad(x);
      if (word(x, "NDATA")) {
        if (!blanks(x)) bad(x);
        e.content = name(x, A_NAME);
        e.kind = UNPARSED;
      }
    }
  }
  if (keep && !x->halted && map_put(parameter ? &x->parameter : &x->general, is, AZA_NONE, x->entity_count)) {
    if (x->entity_count == x->entity_room) MORE(x->entities, x->entity_room);
    x->entities[x->entity_count++] = e;
  }
  blanks(x);
  if (*x->p != '>') {
    bad(x);
    halt(x);
    return;
  }
  if (id != x->input_id) bad(x);
  x->p++;
}

// (a | b): names of notations, or tokens.
static bool choices(Xml *x, Kind kind) {
  if (*x->p != '(') return bad(x), false;
  bool some = false;
  do {
    x->p++;
    blanks(x);
    if (!name(x, kind).at) return bad(x), some && kind == A_TOKEN;
    some = true;
    blanks(x);
  } while (*x->p == '|');
  if (*x->p != ')') return bad(x), kind == A_TOKEN;
  x->p++;
  return true;
}

static void attributes_declared(Xml *x) {
  int32_t id = x->input_id;
  ReadTree *t = x->tree;
  x->p += 9;
  if (!blanks(x)) bad(x);
  AzaStr element = name(x, A_NAME);
  if (!element.at) return bad(x);
  blanks(x);
  while (*x->p != '>' && !x->halted) {
    AzaStr is = name(x, A_NAME);
    if (!is.at || !blanks(x)) {
      bad(x);
      break;
    }
    static const char *const kinds[] = {"CDATA", "IDREFS", "IDREF", "ID", "ENTITY", "ENTITIES", "NMTOKENS", "NMTOKEN"};
    size_t kind = 0;
    while (kind < 8 && !word(x, kinds[kind])) kind++;
    if (kind == 8) {
      if (word(x, "NOTATION")) {
        if (!blanks(x)) {
          bad(x);
          break;
        }
        if (!choices(x, A_NAME)) break;
      } else if (!choices(x, A_TOKEN)) break;
    }
    if (!blanks(x)) {
      bad(x);
      break;
    }
    int32_t length = -1, chars = t->char_count;
    if (!word(x, "#REQUIRED") && !word(x, "#IMPLIED")) {
      if (word(x, "#FIXED") && !blanks(x)) bad(x);
      length = value(x, kind > 0);
    }
    AzaStr said = length >= 0 ? aza_put_str(&x->arena, (AzaStr){t->chars + chars, (size_t)length}) : AZA_NONE;
    t->char_count = chars;
    if (*x->p != '>' && !blanks(x)) {
      bad(x);
      break;
    }
    // What was said of this attribute first is what holds, even that it's CDATA.
    bool first = map_put(&x->types, element, is, (int32_t)kind);
    if (!first || !said.at || !(is.length > 6 && is_word((const uint8_t *)is.at, "xmlns:")) || x->given_count == MOST_GIVEN) continue;
    AzaStr prefix = aza_from(is, 6);
    int32_t before = map_get(&x->defaults, element, AZA_NONE);
    if (x->given_count == x->given_room) MORE(x->given, x->given_room);
    x->given[x->given_count].prefix = prefix;
    x->given[x->given_count].next = -1;
    if (before < 0) map_put(&x->defaults, element, AZA_NONE, x->given_count);
    else {
      x->given[x->given_count].next = x->given[before].next;
      x->given[before].next = x->given_count;
    }
    x->given_count++;
  }
  if (*x->p == '>') {
    if (id != x->input_id) bad(x);
    x->p++;
  }
}

static void how_often(Xml *x) { if (*x->p == '?' || *x->p == '*' || *x->p == '+') x->p++; }

// What an element may have in it, past the (. Only its form counts.
static void content_declared(Xml *x, int32_t id) {
  if (word(x, "#PCDATA")) {
    blanks(x);
    if (*x->p == ')') {
      if (id != x->input_id) bad(x);
      x->p++;
      if (*x->p == '*') x->p++;
      return;
    }
    while (*x->p == '|') {
      x->p++;
      blanks(x);
      if (!name(x, A_NAME).at) return bad(x);
      blanks(x);
    }
    if (!next_is(x, ')', '*')) return bad(x);
    if (id != x->input_id) bad(x);
    x->p += 2;
    return;
  }
  struct { int32_t id; uint8_t by; } *in = AZA_ARRAY(typeof(*in), MOST_CONTENT + 1);
  int32_t depth = 0;
  in[0].id = id;
  for (;;) {
    blanks(x);
    if (*x->p == '(') {
      if (++depth >= MOST_CONTENT) {
        bad(x);
        break;
      }
      in[depth].id = x->input_id;
      in[depth].by = 0;
      x->p++;
      continue;
    }
    if (!name(x, A_NAME).at) {
      bad(x);
      break;
    }
    how_often(x);
    blanks(x);
    while (depth >= 0 && *x->p == ')') {
      if (in[depth--].id != x->input_id) bad(x);
      x->p++;
      how_often(x);
      if (depth >= 0) blanks(x);
    }
    if (depth < 0) break;
    if ((*x->p != ',' && *x->p != '|') || (in[depth].by && in[depth].by != *x->p)) {
      bad(x);
      break;
    }
    in[depth].by = *x->p++;
  }
  free(in);
}

static void element_declared(Xml *x) {
  int32_t id = x->input_id;
  x->p += 9;
  if (!blanks(x)) return bad(x);
  if (!name(x, A_NAME).at) return bad(x);
  if (!blanks(x)) bad(x);
  if (*x->p == '(') {
    int32_t inside = x->input_id;
    x->p++;
    blanks(x);
    content_declared(x, inside);
  } else if (!word(x, "EMPTY") && !word(x, "ANY")) return bad(x);
  blanks(x);
  if (*x->p != '>') return bad(x);
  if (id != x->input_id) bad(x);
  x->p++;
}

static void notation_declared(Xml *x) {
  int32_t id = x->input_id;
  x->p += 10;
  if (!blanks(x)) return bad(x);
  if (!name(x, A_NAME).at) return bad(x);
  if (!blanks(x)) return bad(x);
  AzaStr uri;
  elsewhere(x, false, &uri);
  blanks(x);
  if (*x->p != '>') return bad(x);
  if (id != x->input_id) bad(x);
  x->p++;
}

static void dtd_inside(Xml *x) {
  x->p++;
  while ((*x->p != ']' || x->input_count > 1) && !x->halted) {
    const uint8_t *before = x->p;
    blanks(x);
    if (is_word(x->p, "<!ELEMENT")) element_declared(x);
    else if (is_word(x->p, "<!ENTITY")) entity_declared(x);
    else if (is_word(x->p, "<!ATTLIST")) attributes_declared(x);
    else if (is_word(x->p, "<!NOTATION")) notation_declared(x);
    else if (is_word(x->p, "<!--")) comment(x);
    else if (next_is(x, '<', '?')) instruction(x);
    if (*x->p == '%') parameter_here(x);
    if (x->p != before) continue;
    bad(x);
    if (x->input_count <= 1) break;
    x->input_count--;
    x->p = x->inputs[x->input_count - 1].p;
    x->input_id = x->inputs[x->input_count - 1].id;
  }
  if (*x->p == ']') {
    x->p++;
    blanks(x);
  }
}

static void dtd(Xml *x) {
  x->p += 9;
  blanks(x);
  if (!name(x, A_NAME).at) bad(x);
  blanks(x);
  AzaStr uri;
  x->outside = elsewhere(x, true, &uri);
  blanks(x);
  if (*x->p != '[') {
    if (*x->p != '>') bad(x);
    int length;
    if (*x->p) read_char(x->p, &length), x->p += length;
  }
  if (*x->p != '[') return;
  dtd_inside(x);
  if (*x->p == '>') x->p++;
  else bad(x);
}

// ---- the file -------------------------------------------------------------------------------------

// Up to its value, past the quote; 0: something is missing.
static uint8_t equals(Xml *x) {
  blanks(x);
  if (*x->p != '=') return bad(x), 0;
  x->p++;
  blanks(x);
  uint8_t quote = *x->p;
  if (quote != '"' && quote != '\'') return bad(x), 0;
  x->p++;
  return quote;
}
static void closed(Xml *x, uint8_t quote) {
  if (*x->p != quote) bad(x);
  else x->p++;
}

static bool is_unicode(AzaStr encoding) {
  char small[8] = {0};
  if (encoding.length > 6) return false;
  for (size_t i = 0; i < encoding.length; i++) small[i] = (char)(encoding.at[i] | (read_letter((uint8_t)encoding.at[i]) ? 0x20 : 0));
  return !strcmp(small, "utf-8") || !strcmp(small, "utf8") || !strcmp(small, "utf-16") || !strcmp(small, "utf16");
}

// <?xml version="1.0" encoding="…" standalone="…"?>
static void declaration(Xml *x) {
  x->p += 5;
  blanks(x);
  uint8_t quote;
  if (!word(x, "version")) bad(x);
  else if ((quote = equals(x))) {
    if (!read_digit(x->p[0]) || x->p[1] != '.') {
      x->p += read_digit(x->p[0]);
      bad(x);
    } else {
      if (*x->p != '1') bad(x);
      for (x->p += 2; read_digit(*x->p);) x->p++;
    }
    closed(x, quote);
  }
  if (!read_blank(*x->p)) {
    if (next_is(x, '?', '>')) {
      x->p += 2;
      return;
    }
    bad(x);
  }
  blanks(x);
  bool other = false;  // than Unicode's own
  if (word(x, "encoding") && (quote = equals(x))) {
    const uint8_t *from = x->p;
    if (read_letter(*x->p)) while (read_letter(*x->p) || read_digit(*x->p) || *x->p == '.' || *x->p == '_' || *x->p == '-') x->p++;
    else bad(x);
    AzaStr encoding = aza_bytes(from, (size_t)(x->p - from));
    if (*x->p == quote) {
      // The bytes are UTF-8 by now, whatever it says. One nobody knows never was well-formed, but describes its book all the same.
      other = !is_unicode(encoding);
      if (other && !x->recover && !read_encoding_known(encoding)) bad(x);
    }
    closed(x, quote);
  }
  if (other && !read_blank(*x->p)) {
    if (next_is(x, '?', '>')) {
      x->p += 2;
      return;
    }
    bad(x);
  }
  blanks(x);
  if (word(x, "standalone") && (quote = equals(x))) {
    if (word(x, "yes")) x->alone = true;
    else if (!word(x, "no")) bad(x);
    closed(x, quote);
  }
  blanks(x);
  if (next_is(x, '?', '>')) {
    x->p += 2;
    return;
  }
  const uint8_t *at = x->p;
  bad(x);
  if (x->halted) return;
  while (*at && *at != '>') at++;
  x->p = at + (*at == '>');
}

static void between(Xml *x) {
  for (;;) {
    blanks(x);
    if (next_is(x, '<', '?')) instruction(x);
    else if (is_word(x->p, "<!--")) comment(x);
    else return;
  }
}

bool read_xml(ReadTree *t, ReadSource source, bool recover) {
  Xml x;
  memset(&x, 0, offsetof(Xml, first_tags));
  x.p = source.at;
  x.tree = t;
  x.recover = recover;
  x.well = true;
  x.input_count = 1;
  x.tags = x.first_tags;
  x.tag_room = sizeof x.first_tags / sizeof *x.first_tags;
  x.spaces = x.first_spaces;
  x.space_room = sizeof x.first_spaces / sizeof *x.first_spaces;
  if (is_word(x.p, "\xef\xbb\xbf")) x.p += 3;
  if (is_word(x.p, "<?xml") && read_blank(x.p[5])) declaration(&x);
  between(&x);
  if (is_word(x.p, "<!DOCTYPE")) {
    dtd(&x);
    between(&x);
  }
  if (*x.p != '<') bad(&x);
  else {
    x.p++;
    if (start(&x)) {
      content(&x);
      if (*x.p) end(&x);
      else bad(&x);
    }
    between(&x);
    if (*x.p) bad(&x);
  }
  if (x.tags != x.first_tags) free(x.tags);
  if (x.spaces != x.first_spaces) free(x.spaces);
  free(x.bound);
  free(x.seen);
  free(x.frames);
  free(x.entities);
  free(x.general.slots);
  free(x.parameter.slots);
  free(x.types.slots);
  free(x.defaults.slots);
  free(x.given);
  free(x.inputs);
  aza_arena_free(&x.arena);
  return x.well || recover;
}
