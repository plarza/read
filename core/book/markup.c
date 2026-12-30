// The tree both parsers grow, and what is asked of it when it is done.
#include <stdlib.h>

#include "base/unicode.h"
#include "markup_inside.h"

// ---- growing --------------------------------------------------------------------------------------

enum { FIRST_ROOM = 256, FIRST_DEPTH = 32 };

#define MORE(items, room, first) ((room) = (room) ? (room) * 2 : (first), (items) = aza_grow((items), aza_times((size_t)(room), sizeof *(items))))

enum { KEPT_ROOM = 1 << 19 };  // what a very long page needed isn't kept for the next

ReadTree *read_tree_of(ReadNames *names) {
  ReadTree *t = read_names_tree(names, NULL);
  if (!t) t = AZA_NEW(ReadTree);
  t->names = names;
  t->id = read_name(names, AZA_STR("id"));
  t->class = read_name(names, AZA_STR("class"));
  return t;
}

void read_tree_free(ReadTree *t) {
  if (!t) return;
  free(t->nodes);
  free(t->units);
  free(t->pairs);
  free(t->chars);
  free(t->classes);
  free(t->breaks);
  free(t->open);
  aza_free(&t->source);
  free(t);
}

void read_tree_back(ReadTree *t) {
  bool large = t->unit_room > KEPT_ROOM || t->char_room > KEPT_ROOM || t->room > KEPT_ROOM / 16 || t->open_room > KEPT_ROOM / 16 || t->pair_room > KEPT_ROOM / 16 ||
    t->class_room > KEPT_ROOM / 16;
  read_tree_free(large ? t : read_names_tree(t->names, t));
}

void read_tree_start(ReadTree *t, size_t bytes) {
  t->count = t->length = t->pair_count = t->char_count = t->class_count = t->break_count = t->depth = 0;
  if ((size_t)t->unit_room < bytes + READ_PAD) {
    free(t->units);
    t->unit_room = (int32_t)(bytes + READ_PAD);
    t->units = aza_grow(NULL, aza_times((size_t)t->unit_room, sizeof *t->units));
  }
  t->char_spare = (int32_t)(bytes + READ_PAD);
  read_tree_more_chars(t, 0);
}
void read_tree_more_nodes(ReadTree *t) { MORE(t->nodes, t->room, FIRST_ROOM); }
void read_tree_more_open(ReadTree *t) { MORE(t->open, t->open_room, FIRST_DEPTH); }
void read_tree_more_chars(ReadTree *t, size_t more) {
  size_t need = (size_t)t->char_count + (size_t)t->char_spare + more;
  if (need <= (size_t)t->char_room) return;
  if (need < (size_t)t->char_room * 2) need = (size_t)t->char_room * 2;
  if (need > INT32_MAX) need = INT32_MAX;
  t->chars = aza_grow(t->chars, need);
  t->char_room = (int32_t)need;
}

int32_t read_tag_name(ReadNames *names, AzaStr raw) {
  char small[64];
  bool lower = true, ascii = true;
  for (size_t i = 0; i < raw.length; i++) {
    uint8_t c = (uint8_t)raw.at[i];
    lower &= !(c >= 'A' && c <= 'Z');
    ascii &= c < 0x80;
  }
  if (lower && ascii) return read_name(names, raw);
  if (ascii && raw.length <= sizeof small) {
    for (size_t i = 0; i < raw.length; i++) small[i] = (char)(raw.at[i] >= 'A' && raw.at[i] <= 'Z' ? raw.at[i] | 0x20 : raw.at[i]);
    return read_name(names, aza_bytes(small, raw.length));
  }
  AzaBuf buf = {0};
  aza_add_lower(&buf, raw);
  int32_t number = read_name(names, aza_all(&buf));
  aza_free(&buf);
  return number;
}

static void add_classes(ReadTree *t, ReadNode *node, AzaStr value) {
  node->classes = t->class_count;
  const char *p = value.at, *end = p + value.length;
  while (p < end) {
    const char *from = p;
    size_t blank = 0;
    int run = read_name_run((const uint8_t *)p);
    p += run < end - p ? run : end - p;
    for (; p < end; p++) {
      uint8_t c = (uint8_t)*p;
      if (c == ' ' || (c >= 9 && c <= 13)) blank = 1;
      else if (c >= 0xc2) {
        int length;
        if (aza_is_space(read_char((const uint8_t *)p, &length))) blank = (size_t)length;
      }
      if (blank) break;
    }
    if (p > from) {
      if (t->class_count == t->class_room) MORE(t->classes, t->class_room, FIRST_ROOM);
      t->classes[t->class_count++] = read_met(t, aza_bytes(from, (size_t)(p - from)));
    }
    p += blank;
  }
  node->class_count = t->class_count - node->classes;
}

void read_tree_attribute(ReadTree *t, int32_t name, int32_t length) {
  ReadNode *node = &t->nodes[t->open[t->depth - 1].node];
  AzaStr value = {t->chars + t->char_count - length, (size_t)length};
  if (name == t->id) node->id = read_name(t->names, value);
  else if (name == t->class) add_classes(t, node, value);
  if (t->pair_count == t->pair_room) MORE(t->pairs, t->pair_room, FIRST_ROOM);
  t->pairs[t->pair_count++] = (ReadPair){name, t->char_count - length, length};
  node->count++;
}

void read_tree_mark(ReadTree *t, bool comment) {
  if (!t->depth) return;
  int32_t last = t->open[t->depth - 1].last;
  if (last < 0 || t->nodes[last].name) return;
  if (t->break_count == t->break_room) MORE(t->breaks, t->break_room, FIRST_DEPTH);
  t->breaks[t->break_count++] = (ReadBreak){last, t->nodes[last].count, comment};
}

typedef struct { ReadMarkup is; void *all; } Whole;

static void let_go(void *snap) {
  free(((Whole *)snap)->all);
  aza_snap_drop(((Whole *)snap)->is.names);
}

const ReadMarkup *read_tree_finish(ReadTree *t) {
  if (!t->count) return NULL;
  while (t->depth) read_tree_end(t);
  // A comment after a text's last word parts nothing.
  int32_t breaks = 0;
  for (int32_t i = 0; i < t->break_count; i++) if (t->breaks[i].at < t->nodes[t->breaks[i].node].count) t->breaks[breaks++] = t->breaks[i];
  size_t nodes = (size_t)t->count * sizeof(ReadNode), units = (size_t)t->length * sizeof(uint16_t), attributes = (size_t)t->pair_count * sizeof(ReadAttribute);
  size_t classes = (size_t)t->class_count * sizeof(int32_t), marks = (size_t)breaks * sizeof(ReadBreak);
  // All of it in one piece, what needs the widest places first.
  char *all = aza_grow(NULL, attributes + nodes + classes + marks + units + (size_t)t->char_count + 1), *at = all;
  ReadAttribute *pairs = (ReadAttribute *)at;
  ReadNode *own = (ReadNode *)(at += attributes);
  int32_t *numbers = (int32_t *)(at += nodes);
  ReadBreak *parted = (ReadBreak *)(at += classes);
  uint16_t *text = (uint16_t *)(at += marks);
  char *chars = at + units;
  memcpy(own, t->nodes, nodes);
  if (classes) memcpy(numbers, t->classes, classes);
  if (marks) memcpy(parted, t->breaks, marks);
  memcpy(text, t->units, units);
  memcpy(chars, t->chars, (size_t)t->char_count);
  for (int32_t i = 0; i < t->pair_count; i++) pairs[i] = (ReadAttribute){t->pairs[i].name, {chars + t->pairs[i].at, (size_t)t->pairs[i].length}};
  Whole *m = aza_snap_new(sizeof *m, let_go);
  m->all = all;
  m->is = (ReadMarkup){.names = (ReadNames *)aza_snap_hold(t->names), .nodes = own, .count = t->count, .units = text, .length = t->length, .attributes = pairs, .classes = numbers,
    .breaks = parted, .break_count = breaks};
  return &m->is;
}

// ---- reading --------------------------------------------------------------------------------------

typedef enum { AS_XML, AS_FAR_AS_XML, AS_HTML } How;

static const ReadMarkup *read_as(ReadSource source, ReadTree *t, How how) {
  if (source.length > INT32_MAX / 2) return NULL;
  read_tree_start(t, source.length);
  if (how == AS_HTML) read_html(t, source);
  else if (!read_xml(t, source, how == AS_FAR_AS_XML)) return NULL;
  return read_tree_finish(t);
}

static const ReadMarkup *read_either(AzaStr bytes, ReadNames *names, How first, How then) {
  if (!bytes.length) return NULL;
  AzaBuf own = {0};
  ReadTree *t = read_tree_of(names);
  bool and = true;
  AzaStr utf8 = read_in_utf8(bytes, &own, &t->source, &and);
  ReadSource source = first == AS_HTML ? read_for_html(utf8, &t->source) : and ? read_for_xml(utf8, &t->source) : read_as_it_is(&t->source);
  const ReadMarkup *m = read_as(source, t, first);
  if (!m && then == AS_HTML && first != then) source = read_for_html(utf8, &t->source);
  if (!m && then != first) m = read_as(source, t, then);
  read_tree_back(t);
  aza_free(&own);
  return m;
}

const ReadMarkup *read_markup(AzaStr bytes, ReadNames *names, bool html) { return read_either(bytes, names, html ? AS_HTML : AS_XML, AS_HTML); }
const ReadMarkup *read_markup_description(AzaStr bytes, ReadNames *names) { return read_either(bytes, names, AS_XML, AS_FAR_AS_XML); }

// ---- asking ---------------------------------------------------------------------------------------

AzaStr read_attribute(const ReadMarkup *m, int32_t n, const char *name) {
  const ReadNode *node = &m->nodes[n];
  if (!node->name || !node->count) return AZA_NONE;
  int32_t number = read_name_known(m->names, aza_str(name));
  for (int32_t i = node->start; number >= 0 && i < node->start + node->count; i++) if (m->attributes[i].name == number) return m->attributes[i].value;
  return AZA_NONE;
}

int32_t read_inside_end(const ReadMarkup *m, int32_t n) { return m->nodes[n].end; }

int32_t read_after(const ReadMarkup *m, int32_t in, int32_t last, const char *tag) {
  int32_t name = read_name_known(m->names, aza_str(tag));
  if (name <= 0) return -1;
  for (int32_t n = last + 1, end = m->nodes[in].end; n < end; n++) if (m->nodes[n].name == name) return n;
  return -1;
}

int32_t read_first(const ReadMarkup *m, int32_t in, const char *tag) { return read_after(m, in, in, tag); }

int32_t read_child(const ReadMarkup *m, int32_t n, const char *tag) {
  int32_t name = read_name_known(m->names, aza_str(tag));
  if (name <= 0) return -1;
  for (int32_t child = m->nodes[n].first; child >= 0; child = m->nodes[child].next) if (m->nodes[child].name == name) return child;
  return -1;
}

void read_content(const ReadMarkup *m, int32_t n, AzaBuf *out) {
  bool blank = false, some = false;
  for (int32_t k = n, end = m->nodes[n].end; k < end; k++) {
    if (read_is_element(m, k)) continue;
    const uint16_t *p = m->units + m->nodes[k].start, *stop = p + m->nodes[k].count;
    while (p < stop) {
      const uint16_t *from = p;
      while (p < stop && !(*p == ' ' || (*p >= 9 && *p <= 13) || *p == 0xa0)) p++;
      if (p > from) {
        if (blank) aza_add_byte(out, ' ');
        read_add_utf16(out, from, (size_t)(p - from));
        blank = false;
        some = true;
      }
      for (; p < stop && (*p == ' ' || (*p >= 9 && *p <= 13) || *p == 0xa0); p++) blank = some;
    }
  }
}
