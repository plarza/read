// What the parts of the markup reader share: the bytes on their way in, and the tree while it grows.
#pragma once
#include "markup.h"

#if defined(__ARM_NEON) && defined(__aarch64__) && !defined(READ_PLAIN)  // READ_PLAIN: the way for processors without, to test it here
#include <arm_neon.h>
#define READ_NEON 1
#else
#define READ_NEON 0
#endif

// ---- bytes in (encoding.c) ------------------------------------------------------------------------

enum { READ_PAD = 64 };                                       // zeros past the end of what is parsed: nobody has to look where it ends
typedef struct { const uint8_t *at; size_t length; } ReadSource;   // valid UTF-8, READ_PAD zeros after it

// `bytes` itself when it is UTF-8 already: then `room` has a copy, and `and` says whether there's an & in it. Else `room` is empty, and it's in `own`.
AzaStr read_in_utf8(AzaStr bytes, AzaBuf *own, AzaBuf *room, bool *and);
ReadSource read_as_it_is(AzaBuf *room);                       // that copy, for XML: without an & nothing in it has to be written otherwise
// Both write into `room`, which they make as large as they need.
ReadSource read_for_xml(AzaStr utf8, AzaBuf *room);                         // HTML's named characters as numbers, which XML doesn't know
ReadSource read_for_html(AzaStr utf8, AzaBuf *room);                        // <a id="x"/> as <a id="x"></a>: HTML would never close it
bool read_encoding_known(AzaStr name);

static inline bool read_blank(uint8_t b) { return b == ' ' || b == '\t' || b == '\n' || b == '\r'; }
static inline bool read_letter(uint8_t b) { return (uint8_t)((b | 0x20) - 'a') < 26; }
static inline bool read_digit(uint8_t b) { return (uint8_t)(b - '0') < 10; }
static inline bool read_is_char(uint32_t c) { return c < 0x20 ? c == 9 || c == 10 || c == 13 : c != 0xfffe && c != 0xffff; }   // of what UTF-8 can say

// One character of valid UTF-8.
static inline uint32_t read_char(const uint8_t *p, int *length) {
  if (p[0] < 0x80) return *length = 1, p[0];
  if (p[0] < 0xe0) return *length = 2, (uint32_t)(p[0] & 0x1f) << 6 | (p[1] & 0x3f);
  if (p[0] < 0xf0) return *length = 3, (uint32_t)(p[0] & 0x0f) << 12 | (uint32_t)(p[1] & 0x3f) << 6 | (p[2] & 0x3f);
  return *length = 4, (uint32_t)(p[0] & 0x07) << 18 | (uint32_t)(p[1] & 0x3f) << 12 | (uint32_t)(p[2] & 0x3f) << 6 | (p[3] & 0x3f);
}
static inline int read_put_char(char *out, uint32_t c) {
  if (c < 0x80) return out[0] = (char)c, 1;
  if (c < 0x800) return out[0] = (char)(0xc0 | c >> 6), out[1] = (char)(0x80 | (c & 0x3f)), 2;
  if (c < 0x10000) return out[0] = (char)(0xe0 | c >> 12), out[1] = (char)(0x80 | (c >> 6 & 0x3f)), out[2] = (char)(0x80 | (c & 0x3f)), 3;
  return out[0] = (char)(0xf0 | c >> 18), out[1] = (char)(0x80 | (c >> 12 & 0x3f)), out[2] = (char)(0x80 | (c >> 6 & 0x3f)), out[3] = (char)(0x80 | (c & 0x3f)), 4;
}
static inline int read_put_unit(uint16_t *out, uint32_t c) {
  if (c < 0x10000) return out[0] = (uint16_t)c, 1;
  return out[0] = (uint16_t)(0xd7c0 + (c >> 10)), out[1] = (uint16_t)(0xdc00 | (c & 0x3ff)), 2;
}

// What is plain in a text, widened to UTF-16: up to a <, an &, a ], a control character other than a tab or a line end, or one that XML
// doesn't have. `p` is there then, and what follows the text is returned. Writes up to 16 units more than it says.
uint16_t *read_widened(const uint8_t **p, uint16_t *out);

#if READ_NEON
// Bytes of some kinds: the first half of one is its row, and `high` has a bit for each kind of row; `low` says for the second half in which
// rows it is one of them.
static inline uint8x16_t read_rows(uint8x16_t in, uint8x16_t low, uint8x16_t high) {
  return vtstq_u8(vqtbl1q_u8(low, vandq_u8(in, vdupq_n_u8(15))), vqtbl1q_u8(high, vshrq_n_u8(in, 4)));
}
static inline uint64_t read_where(uint8x16_t is) { return vget_lane_u64(vreinterpret_u64_u8(vshrn_n_u16(vreinterpretq_u16_u8(is), 4)), 0); }   // four bits for each byte
#endif

// How many of the bytes here are ASCII's letters and digits, - _ and . (at most 16).
static inline int read_name_run(const uint8_t *p) {
#if READ_NEON
  static const uint8_t low[16] = {26, 30, 30, 30, 30, 30, 30, 30, 30, 30, 28, 4, 4, 5, 5, 12}, high[16] = {0, 0, 1, 2, 4, 8, 4, 16};
  uint64_t not = ~read_where(read_rows(vld1q_u8(p), vld1q_u8(low), vld1q_u8(high)));
  return not ? __builtin_ctzll(not) >> 2 : 16;
#else
  int n = 0;
  while (n < 16 && (read_letter(p[n]) || read_digit(p[n]) || p[n] == '-' || p[n] == '_' || p[n] == '.')) n++;
  return n;
#endif
}

// Copies what is plain in an attribute's value: up to `quote`, an &, a <, a control character, or a byte of 0xef, which may begin one that
// XML doesn't have. Writes up to 16 bytes more than it says.
static inline char *read_copied(const uint8_t **at, char *out, uint8_t quote) {
  const uint8_t *p = *at;
#if READ_NEON
  static const uint8_t low[16] = {1, 1, 1, 1, 1, 1, 3, 1, 1, 1, 1, 1, 5, 1, 1, 9}, high[16] = {1, 1, 2, 4, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 8, 0};
  for (;;) {
    uint8x16_t in = vld1q_u8(p);
    vst1q_u8((uint8_t *)out, in);
    uint64_t stops = read_where(vorrq_u8(vceqq_u8(in, vdupq_n_u8(quote)), read_rows(in, vld1q_u8(low), vld1q_u8(high))));
    if (stops) {
      int n = __builtin_ctzll(stops) >> 2;
      return *at = p + n, out + n;
    }
    p += 16;
    out += 16;
  }
#else
  while (*p >= 0x20 && *p != quote && *p != '&' && *p != '<' && *p != 0xef) *out++ = (char)*p++;
  return *at = p, out;
#endif
}

// The place for a name's number in an array that has one for each, 0 at first.
static inline int32_t *read_mark_of(int32_t **marks, int32_t *room, int32_t number) {
  if (number >= *room) {
    int32_t more = *room ? *room : 256;
    while (more <= number) more *= 2;
    *marks = aza_grow(*marks, (size_t)more * sizeof **marks);
    memset(*marks + *room, 0, (size_t)(more - *room) * sizeof **marks);
    *room = more;
  }
  return &(*marks)[number];
}

// ---- the tree while it grows (markup.c) -----------------------------------------------------------

typedef struct { int32_t node, last, elements; } ReadOpen;    // an open element, its last child so far, and how many elements it has
typedef struct { int32_t name, at, length; } ReadPair;        // an attribute, its value in `chars`

typedef struct {
  ReadNames *names;      int32_t id, class;                   // the numbers of those two
  ReadNode *nodes;       int32_t count, room;
  uint16_t *units;       int32_t length, unit_room;           // room for as many as the source has bytes: no text needs more
  ReadPair *pairs;       int32_t pair_count, pair_room;
  char *chars;           int32_t char_count, char_room, char_spare;   // always room for `char_spare` more, which is all the source has
  int32_t *classes;      int32_t class_count, class_room;
  ReadBreak *breaks;     int32_t break_count, break_room;
  ReadOpen *open;        int32_t depth, open_room;
  AzaBuf source;                                              // what is read, for the parsers
  struct { uint64_t name; int32_t number; } tags[64], names_met[1024];   // short names met before, as they are written: the first in small letters
} ReadTree;

// Where a tree grows is used for the next one too: each of a book's names has one, for whoever comes first.
ReadTree *read_tree_of(ReadNames *names);
void read_tree_back(ReadTree *t);
void read_tree_free(ReadTree *t);
ReadTree *read_names_tree(ReadNames *names, ReadTree *put);   // (names.c) takes out what is there and puts this in

void read_tree_start(ReadTree *t, size_t bytes);              // empties it, with room for what so many bytes can say
const ReadMarkup *read_tree_finish(ReadTree *t);              // NULL: it's empty

void read_tree_more_nodes(ReadTree *t);
void read_tree_more_open(ReadTree *t);
void read_tree_more_chars(ReadTree *t, size_t more);
// An attribute, its value the last `length` bytes of `chars`; `name` is its local one's number.
void read_tree_attribute(ReadTree *t, int32_t name, int32_t length);
int32_t read_tag_name(ReadNames *names, AzaStr raw);          // in lower case

// The number of a name eight bytes can be read of, whatever its length.
static inline int32_t read_met(ReadTree *t, AzaStr name) {
  if (name.length - 1 > 7) return read_name(t->names, name);
  uint64_t is = aza_le64(name.at) << (64 - name.length * 8), at = is * 0x9e3779b97f4a7c15 >> 54;
  if (t->names_met[at].name != is) t->names_met[at].name = is, t->names_met[at].number = read_name(t->names, name);
  return t->names_met[at].number;
}
static inline int32_t read_met_tag(ReadTree *t, AzaStr name) {
  if (name.length - 1 > 7) return read_tag_name(t->names, name);
  uint64_t is = aza_le64(name.at) << (64 - name.length * 8), at = is * 0x9e3779b97f4a7c15 >> 58;
  if (t->tags[at].name != is) t->tags[at].name = is, t->tags[at].number = read_tag_name(t->names, name);
  return t->tags[at].number;
}

static inline int32_t read_tree_node(ReadTree *t, ReadNode node) {
  if (t->count == t->room) read_tree_more_nodes(t);
  int32_t k = t->count++;
  if (t->depth) {
    ReadOpen *in = &t->open[t->depth - 1];
    if (in->last >= 0) t->nodes[in->last].next = k; else t->nodes[in->node].first = k;
    in->last = k;
  }
  t->nodes[k] = node;
  return k;
}

static inline void read_tree_begin(ReadTree *t, int32_t name) {
  int32_t parent = -1, step = 2;
  if (t->depth) {
    ReadOpen *in = &t->open[t->depth - 1];
    parent = in->node;
    step = ++in->elements * 2;
  }
  int32_t k = read_tree_node(t, (ReadNode){.name = name, .parent = parent, .first = -1, .next = -1, .step = step, .start = t->pair_count, .id = -1});
  if (t->depth == t->open_room) read_tree_more_open(t);
  t->open[t->depth++] = (ReadOpen){k, -1, 0};
}

static inline void read_tree_end(ReadTree *t) { t->nodes[t->open[--t->depth].node].end = t->count; }

// `count` more units, already written at the end of `units`, are said in the innermost open element. More text where the last ended is one node with it.
static inline void read_tree_said(ReadTree *t, int32_t count) {
  if (!count) return;
  ReadOpen *in = &t->open[t->depth - 1];
  int32_t start = t->length;
  t->length += count;
  if (in->last >= 0 && t->nodes[in->last].name == 0) {
    t->nodes[in->last].count += count;
    return;
  }
  int32_t k = read_tree_node(t, (ReadNode){.parent = in->node, .first = -1, .next = -1, .step = in->elements * 2 + 1, .start = start, .count = count, .id = -1});
  t->nodes[k].end = k + 1;
}

void read_tree_mark(ReadTree *t, bool comment);               // a comment stands here, or a processing instruction

// ---- the parsers ----------------------------------------------------------------------------------

bool read_xml(ReadTree *t, ReadSource source, bool recover);  // false: it isn't well-formed, and nobody asked for what there is
void read_html(ReadTree *t, ReadSource source);
