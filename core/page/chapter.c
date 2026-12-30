// A chapter that is made, asked: what stands where, and how its text and its markup answer to each other. Making it is chapter_make.c's.
#include "chapter_inside.h"

#define NOTE_MOST 2048            // units of a note the book doesn't say is one
#define MARKED_MOST 16384         // and of one it does: past that it is a chapter, to go to
#define LEADS_MOST 16             // links looked at from either end of a note, for the way back

int32_t read_chapter_styled(const ReadChapter *c, int32_t at) {
  int32_t k;
  READ_PARTITION(k, c->styled_count, i, c->styled[i].at <= at);
  return k > 0 ? k - 1 : 0;
}

int32_t read_chapter_paragraph(const ReadChapter *c, int32_t at) {
  int32_t k;
  READ_PARTITION(k, c->paragraph_count, i, c->paragraphs[i].span.from <= at);
  return k > 0 ? k - 1 : 0;
}

int32_t read_chapter_link(const ReadChapter *c, int32_t at) {
  return c->styled_count ? c->styles[c->styled[read_chapter_styled(c, at)].style].link : -1;
}

static ReadSpan within(const ReadChapter *c, ReadSpan s) {
  if (s.from < 0) s.from = 0;
  if (s.to > c->length) s.to = c->length;
  if (s.to < s.from) s.to = s.from;
  return s;
}

// The first run that ends after a unit.
static int32_t run_after(const ReadChapter *c, int32_t at) {
  int32_t k;
  READ_PARTITION(k, c->run_count, i, c->runs[i].out + c->runs[i].length <= at);
  return k;
}

// Whether the word of large first letters goes on in the paragraph after them: nothing stands between the two in the markup.
static bool goes_on(const ReadChapter *c, int32_t paragraph) {
  int32_t end = c->paragraphs[paragraph].span.to, k = run_after(c, end);
  if (!k || k >= c->run_count || c->runs[k].out != end) return false;
  const ReadRun *a = &c->runs[k - 1], *b = &c->runs[k];
  return a->node == b->node ? a->dom + a->length == b->dom : b->dom == 0 && a->dom + a->length == c->markup->nodes[a->node].count;
}

void read_chapter_text(const ReadChapter *c, ReadSpan span, AzaBuf *out) {
  span = within(c, span);
  if (span.from == span.to) return;
  uint16_t some[256];
  size_t count = 0;
  for (int32_t p = read_chapter_paragraph(c, span.from), at = span.from; at < span.to; p++) {
    const ReadParagraph *its = &c->paragraphs[p];
    for (; at < span.to && at < its->span.to; at++) {
      uint16_t u = c->units[at];
      if (at == its->span.to - 1) {
        bool beside = its->cell >= 0 && p + 1 < c->paragraph_count && c->paragraphs[p + 1].cell != its->cell && c->paragraphs[p + 1].cell >= 0 &&
                      c->cells[c->paragraphs[p + 1].cell].row == c->cells[its->cell].row && c->cells[c->paragraphs[p + 1].cell].table == c->cells[its->cell].table;
        if (its->cap && goes_on(c, p)) continue;
        u = beside ? '\t' : its->cap ? ' ' : '\n';
      } else if (u == 0xFFFC || u == 0xAD) {
        continue;
      } else if (u == 0x2028) {
        u = '\n';
      }
      some[count++] = u;
      // Not between the two halves of one character.
      if (count == 256 || (count == 255 && (u & 0xFC00) != 0xD800)) read_add_utf16(out, some, count), count = 0;
    }
  }
  read_add_utf16(out, some, count);
}

void read_chapter_words(const ReadChapter *c, ReadSpan span, uint16_t *out) {
  span = within(c, span);
  for (int32_t at = span.from; at < span.to; at++) {
    uint16_t u = c->units[at];
    out[at - span.from] = u < 0x20 || u == 0x2028 || u == 0xFFFC ? 0x20 : u;
  }
  int32_t k;
  READ_PARTITION(k, c->made_count, i, c->made[i].to <= span.from);
  for (; k < c->made_count && c->made[k].from < span.to; k++) {
    int32_t to = c->made[k].to < span.to ? c->made[k].to : span.to;
    for (int32_t at = c->made[k].from > span.from ? c->made[k].from : span.from; at < to; at++) out[at - span.from] = 0x20;
  }
  for (k = 0; k < c->float_count; k++) {
    int32_t p = c->floats[k].paragraphs.to - 1, end = c->paragraphs[p].span.to - 1;
    if (c->paragraphs[p].cap && read_span_has(span, end) && goes_on(c, p)) out[end - span.from] = 0xAD;
  }
}

// ---- markup and text

// A node with nothing in the text (white space, something hidden): where the next thing that has starts.
static int32_t beyond(const ReadChapter *c, int32_t node) {
  const ReadNode *nodes = c->markup->nodes;
  for (int32_t at = node; nodes[at].parent >= 0; at = nodes[at].parent) {
    for (int32_t next = nodes[at].next; next >= 0; next = nodes[next].next) {
      if (c->starts[next] >= 0) return c->starts[next];
      if (c->first_run[next] >= 0) return c->runs[c->first_run[next]].out;
    }
    if (c->ends[nodes[at].parent] >= 0) return c->ends[nodes[at].parent];
  }
  return 0;
}

int32_t read_chapter_offset(const ReadChapter *c, ReadPosition at) {
  if (at.node < 0 || at.node >= c->markup->count) return 0;
  if (at.how == READ_BEFORE) return c->starts[at.node] >= 0 ? c->starts[at.node] : beyond(c, at.node);
  if (at.how == READ_AT_END) return c->ends[at.node] >= 0 ? c->ends[at.node] : beyond(c, at.node);
  int32_t first = c->first_run[at.node], count;
  if (first < 0) return beyond(c, at.node);
  // The node's runs stand side by side: the last that begins at or before the place, or the first of them.
  READ_PARTITION(count, c->run_count - first, i, c->runs[first + i].node == at.node && c->runs[first + i].dom <= at.at);
  if (!count) return c->runs[first].out;
  const ReadRun *run = &c->runs[first + count - 1];
  if (at.at <= run->dom + run->length) return run->out + at.at - run->dom;
  bool more = first + count < c->run_count && c->runs[first + count].node == at.node;
  return more ? c->runs[first + count].out : run->out + run->length;
}

bool read_chapter_position(const ReadChapter *c, int32_t at, ReadPosition *out) {
  if (!c->run_count) return false;
  int32_t k;
  READ_PARTITION(k, c->run_count, i, c->runs[i].out <= at);
  if (k > 0) k--;
  ReadRun run = c->runs[k];
  if (at >= run.out && at < run.out + run.length) { *out = (ReadPosition){READ_IN_TEXT, run.node, run.dom + at - run.out}; return true; }
  // In something made (a picture, a bullet, a paragraph's end): the innermost element that starts there or on the way to the next words, else those words.
  const ReadChapterInside *in = read_chapter_inside(c);
  int32_t next = at < run.out ? run.out : k + 1 < c->run_count ? c->runs[k + 1].out : c->length, first, last;
  READ_PARTITION(first, in->begun_count, i, c->starts[in->begun[i]] < at);
  if (first < in->begun_count && c->starts[in->begun[first]] < (at + 1 > next ? at + 1 : next)) {
    int32_t there = c->starts[in->begun[first]];
    READ_PARTITION(last, in->begun_count, i, c->starts[in->begun[i]] <= there);
    *out = (ReadPosition){READ_BEFORE, in->begun[last - 1], 0};
  } else if (at < run.out) {
    *out = (ReadPosition){READ_IN_TEXT, run.node, run.dom};
  } else if (k + 1 < c->run_count) {
    *out = (ReadPosition){READ_IN_TEXT, c->runs[k + 1].node, c->runs[k + 1].dom};
  } else {
    *out = (ReadPosition){READ_IN_TEXT, run.node, run.dom + run.length};
  }
  return true;
}

void read_chapter_anchor(const ReadChapter *c, int32_t at, AzaBuf *out) {
  ReadPosition p;
  if (read_chapter_position(c, at, &p)) read_cfi_point(out, c->part, p, c->markup);
  else aza_add_format(out, "epubcfi(/6/%d!/4)", (c->part + 1) * 2);
}

bool read_chapter_anchor_of(const ReadChapter *c, ReadSpan span, AzaBuf *out) {
  ReadPosition from, to;
  if (span.from >= span.to || !read_chapter_position(c, span.from, &from) || !read_chapter_position(c, span.to - 1, &to)) return false;
  if (to.how == READ_IN_TEXT) to.at++;   // just after the last unit
  read_cfi_range(out, c->part, from, to, c->markup);
  return true;
}

bool read_chapter_find(const ReadChapter *c, AzaStr anchor, ReadSpan *out) {
  AzaArena arena = {0};
  ReadCfi cfi = {0};
  bool here = read_cfi(&arena, anchor, &cfi) && (cfi.part < 0 || cfi.part == c->part);
  if (here) {
    out->from = read_chapter_offset(c, read_cfi_resolve(cfi.start, cfi.start_count, c->markup));
    out->to = cfi.end ? read_chapter_offset(c, read_cfi_resolve(cfi.end, cfi.end_count, c->markup)) : out->from;
    // What floats in a paragraph stands before it here, though the book has it in its middle.
    if (out->to < out->from && c->float_count && cfi.end) *out = (ReadSpan){out->to, out->from};
    if (out->to < out->from) out->to = out->from;
  }
  aza_arena_free(&arena);
  return here;
}

int32_t read_chapter_named(const ReadChapter *c, int32_t id) {
  const ReadChapterInside *in = read_chapter_inside(c);
  int32_t k;
  if (id < 0) return -1;
  READ_PARTITION(k, in->named_count, i, in->named[i].id < id);
  return k < in->named_count && in->named[k].id == id ? in->named[k].node : -1;
}

int32_t read_chapter_id(const ReadChapter *c, AzaStr id) {
  int32_t node = read_chapter_named(c, read_name_known(c->markup->names, id));
  return node < 0 ? -1 : read_chapter_offset(c, (ReadPosition){READ_BEFORE, node, 0});
}

// ---- notes

static bool block(const ReadMarkup *m, int32_t n) { int32_t t = m->nodes[n].name; return read_tag_block(t) || t == TAG_TD || t == TAG_TH; }

bool read_chapter_note_at(const ReadChapter *c, int32_t node, bool marked, ReadSpan *paragraphs) {
  const ReadMarkup *m = c->markup;
  int32_t n = node;
  while (n >= 0 && !block(m, n)) n = m->nodes[n].parent;
  if (n < 0 || m->nodes[n].name == TAG_BODY) return false;
  // `<li><p id="n1">`: the first in an item stands for all of it.
  int32_t up = m->nodes[n].parent, tag = up < 0 ? 0 : m->nodes[up].name;
  if ((tag == TAG_LI || tag == TAG_ASIDE || tag == TAG_DD) && m->nodes[n].step == 2) n = up;
  int32_t from = c->starts[n], to = c->ends[n];
  // A term, and what is said of it.
  if (m->nodes[n].name == TAG_DT) {
    int32_t next = m->nodes[n].next;
    while (next >= 0 && !read_is_element(m, next)) next = m->nodes[next].next;
    if (next >= 0 && m->nodes[next].name == TAG_DD && c->ends[next] > to) to = c->ends[next];
  }
  if (from < 0 || to <= from || to - from > (marked ? MARKED_MOST : NOTE_MOST)) return false;
  *paragraphs = (ReadSpan){read_chapter_paragraph(c, from), read_chapter_paragraph(c, to - 1) + 1};
  if (marked) return true;
  // A number in the text may lead to the note, and the note's own number back into the middle of a paragraph: that one is no note.
  int32_t at = read_chapter_offset(c, (ReadPosition){READ_BEFORE, node, 0});
  const ReadParagraph *first = &c->paragraphs[paragraphs->from];
  int32_t begins = first->span.from;
  if (first->marker) while (begins < first->span.to && c->units[begins] != '\t') begins++;
  return at <= begins + 1;
}

bool read_chapter_leads(const ReadChapter *c, ReadSpan paragraphs, AzaStr path, int32_t back) {
  if (paragraphs.from >= paragraphs.to) return false;
  ReadSpan units = {c->paragraphs[paragraphs.from].span.from, c->paragraphs[paragraphs.to - 1].span.to};
  int32_t from, to;
  READ_PARTITION(from, c->link_count, i, c->links[i].span.from < units.from);
  READ_PARTITION(to, c->link_count, i, c->links[i].span.from < units.to);
  for (int32_t k = from; k < to; k++) {
    if (k == from + LEADS_MOST && to - LEADS_MOST > k) k = to - LEADS_MOST;
    const ReadLink *l = &c->links[k];
    if (l->outside.at || !aza_same(l->path, path)) continue;
    if (back < 0) return true;
    int32_t node = read_chapter_named(c, read_name_known(c->markup->names, l->fragment));
    if (node >= 0 && read_chapter_paragraph(c, read_chapter_offset(c, (ReadPosition){READ_BEFORE, node, 0})) == back) return true;
  }
  return false;
}

bool read_chapter_note(const ReadChapter *c, AzaStr id, AzaStr from, ReadSpan *paragraphs) {
  int32_t node = read_chapter_named(c, read_name_known(c->markup->names, id));
  return node >= 0 && read_chapter_note_at(c, node, !from.at, paragraphs) && (!from.at || read_chapter_leads(c, *paragraphs, from, -1));
}
