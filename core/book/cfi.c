#include "cfi.h"

#include <stdlib.h>

// ---- writing --------------------------------------------------------------------------------------

// The way from the chapter's root element down to a place, and how far into its text, or -1.
typedef struct { AZA_LIST(int32_t) nodes; int32_t offset; } Way;

static Way way_to(ReadPosition at, const ReadMarkup *m) {
  Way way = {.offset = -1};
  int32_t node = at.node;
  if (at.how == READ_IN_TEXT) way.offset = at.at;
  if (at.how == READ_AT_END) {
    // After the last child: the end of its text, when it ends in text.
    int32_t last = -1;
    for (int32_t k = m->nodes[node].first; k >= 0; k = m->nodes[k].next) last = k;
    if (last >= 0 && !read_is_element(m, last)) node = last, way.offset = m->nodes[last].count;
  }
  for (; m->nodes[node].parent >= 0; node = m->nodes[node].parent) AZA_PUSH(&way.nodes, node);
  for (size_t a = 0, b = way.nodes.count; a + 1 < b; a++) {
    int32_t held = way.nodes.items[a];
    way.nodes.items[a] = way.nodes.items[--b];
    way.nodes.items[b] = held;
  }
  return way;
}

static void add_steps(AzaBuf *out, const Way *way, size_t from, size_t to, const ReadMarkup *m) {
  for (size_t k = from; k < to; k++) {
    const ReadNode *node = &m->nodes[way->nodes.items[k]];
    aza_add_format(out, "/%d", node->step);
    if (node->id < 0) continue;
    AzaStr id = read_attribute(m, way->nodes.items[k], "id");
    aza_add_byte(out, '[');
    for (size_t i = 0; i < id.length; i++) {
      if (strchr("[]^,();", id.at[i]) && id.at[i]) aza_add_byte(out, '^');
      aza_add_byte(out, (uint8_t)id.at[i]);
    }
    aza_add_byte(out, ']');
  }
}

static void add_offset(AzaBuf *out, const Way *way) { if (way->offset >= 0) aza_add_format(out, ":%d", way->offset); }

void read_cfi_point(AzaBuf *out, int32_t part, ReadPosition at, const ReadMarkup *m) {
  Way way = way_to(at, m);
  aza_add_format(out, "epubcfi(/6/%lld!", ((long long)part + 1) * 2);
  add_steps(out, &way, 0, way.nodes.count, m);
  add_offset(out, &way);
  aza_add_byte(out, ')');
  free(way.nodes.items);
}

void read_cfi_range(AzaBuf *out, int32_t part, ReadPosition from, ReadPosition to, const ReadMarkup *m) {
  Way a = way_to(from, m), b = way_to(to, m);
  size_t shared = 0;
  while (shared < a.nodes.count && shared < b.nodes.count && a.nodes.items[shared] == b.nodes.items[shared]) shared++;
  aza_add_format(out, "epubcfi(/6/%lld!", ((long long)part + 1) * 2);
  add_steps(out, &a, 0, shared, m);
  aza_add_byte(out, ',');
  add_steps(out, &a, shared, a.nodes.count, m);
  add_offset(out, &a);
  aza_add_byte(out, ',');
  add_steps(out, &b, shared, b.nodes.count, m);
  add_offset(out, &b);
  aza_add_byte(out, ')');
  free(a.nodes.items);
  free(b.nodes.items);
}

// ---- reading --------------------------------------------------------------------------------------

static bool digit(char c) { return c >= '0' && c <= '9'; }

int32_t read_cfi_part(AzaStr text) {
  AzaStr start = AZA_STR("epubcfi(/6/");
  if (!aza_starts(text, start)) return -1;
  uint64_t step = 0;
  for (size_t k = start.length; k < text.length && digit(text.at[k]); k++) if (step < UINT32_MAX) step = step * 10 + (uint64_t)(text.at[k] - '0');
  if (step < 2) return -1;
  step = step / 2 - 1;
  return step < INT32_MAX ? (int32_t)step : INT32_MAX;
}

typedef AZA_LIST(ReadStep) Steps;

// A part that starts with an offset goes on from the last step they share.
static const ReadStep *joined(AzaArena *arena, const Steps *shared, const Steps *own, int32_t *count) {
  bool goes_on = own->count && own->items[0].index < 0;
  ReadStep *all = AZA_PUTS(arena, ReadStep, shared->count + own->count + 1);
  size_t n = 0;
  for (size_t k = 0; k < shared->count; k++) all[n++] = shared->items[k];
  if (goes_on && n) all[n - 1].offset = own->items[0].offset;
  for (size_t k = goes_on; k < own->count; k++) all[n++] = own->items[k];
  *count = (int32_t)n;
  return all;
}

bool read_cfi(AzaArena *arena, AzaStr text, ReadCfi *out) {
  while (text.length && text.at[0] == ' ') text = aza_from(text, 1);
  AzaStr open = AZA_STR("epubcfi(");
  *out = (ReadCfi){.part = -1};
  size_t close = text.length;
  while (close > open.length && text.at[close - 1] != ')') close--;
  if (!aza_starts(text, open) || close-- <= open.length) return false;
  // Steps, in up to three parts (commas split a range); `!` ends the reading order's part. What's in brackets is a hint, with `^` before any of these it holds.
  Steps parts[3] = {0}, spine = {0}, over = {0};
  Steps *now = &parts[0];
  int32_t count = 1;
  bool broken = false;
  for (size_t i = open.length; i < close;) {
    char c = text.at[i++];
    int64_t n = 0;
    size_t from = i;
    if (c == '/' || c == ':') for (; i < close && digit(text.at[i]); i++) n = n * 10 + (text.at[i] - '0') < INT32_MAX ? n * 10 + (text.at[i] - '0') : INT32_MAX;
    if (c == '/') {
      if (i > from) AZA_PUSH(now, ((ReadStep){(int32_t)n, -1}));
      else broken = true;
    } else if (c == ':' && i > from) {
      if (now->count) now->items[now->count - 1].offset = (int32_t)n;
      else AZA_PUSH(now, ((ReadStep){-1, (int32_t)n}));
    } else if (c == '!' && count == 1) {
      free(spine.items);
      spine = parts[0];
      parts[0] = (Steps){0};
    } else if (c == ',') {
      now = count < 3 ? &parts[count] : &over;
      count += count < 4;
    } else if (c == '[') {
      while (i < close && text.at[i] != ']') i += text.at[i] == '^' ? 2 : 1;
      i++;
    }
  }
  // Steps before the `!` don't make up for a broken one after it.
  bool good = !broken || parts[0].count || parts[1].count || parts[2].count || over.count;
  if (good) {
    if (spine.count >= 2 && spine.items[1].index >= 2) out->part = spine.items[1].index / 2 - 1;
    static const Steps NONE = {0};
    out->start = joined(arena, &parts[0], count == 3 ? &parts[1] : &NONE, &out->start_count);
    if (count == 3) out->end = joined(arena, &parts[0], &parts[2], &out->end_count);
  }
  free(parts[0].items), free(parts[1].items), free(parts[2].items), free(spine.items), free(over.items);
  return good;
}

ReadPosition read_cfi_resolve(const ReadStep *steps, int32_t count, const ReadMarkup *m) {
  int32_t node = 0;
  for (int32_t s = 0; s < count; s++) {
    // Every child has its step written on it, and they rise.
    int32_t k = m->nodes[node].first, index = steps[s].index;
    while (k >= 0 && m->nodes[k].step < index) k = m->nodes[k].next;
    bool found = k >= 0 && m->nodes[k].step == index;
    if (index % 2 == 0) {
      if (!found) break;
      node = k;
      continue;
    }
    if (!found) return k >= 0 ? (ReadPosition){READ_BEFORE, k, 0} : (ReadPosition){READ_AT_END, node, 0};
    int32_t at = steps[s].offset > 0 ? steps[s].offset : 0;
    return (ReadPosition){READ_IN_TEXT, k, at < m->nodes[k].count ? at : m->nodes[k].count};
  }
  return (ReadPosition){READ_BEFORE, node, 0};
}
