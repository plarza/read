#include "xp.h"

#include <stdlib.h>

#include "base/unicode.h"

// One of crengine's runs of text: a piece of one text node, in units from the node's start.
typedef struct { int32_t node, from, to; } Run;

static bool space(uint16_t c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

static const uint16_t *units_of(const ReadMarkup *m, int32_t node) { return m->units + m->nodes[node].start; }

// How many units the character at `i` takes.
static int32_t step_at(const uint16_t *units, int32_t i, int32_t to) {
  return (units[i] & 0xfc00) == 0xd800 && i + 1 < to && (units[i + 1] & 0xfc00) == 0xdc00 ? 2 : 1;
}

static bool is_inline(const ReadMarkup *m, int32_t node) {
  int32_t name = m->nodes[node].name;
  switch (name) {
    case TAG_A: case TAG_ABBR: case TAG_B: case TAG_BIG: case TAG_BR: case TAG_CITE: case TAG_CODE: case TAG_DFN: case TAG_EM: case TAG_I: case TAG_IMG: case TAG_INS:
    case TAG_DEL: case TAG_KBD: case TAG_MARK: case TAG_Q: case TAG_S: case TAG_SAMP: case TAG_SMALL: case TAG_SPAN: case TAG_STRIKE: case TAG_STRONG: case TAG_SUB:
    case TAG_SUP: case TAG_TT: case TAG_U: case TAG_VAR: case TAG_WBR: case TAG_IMAGE: case TAG_SVG: case TAG_RUBY: case TAG_MATH: return true;
    default: break;
  }
  if (name < READ_TAG_COUNT) return false;
  AzaStr text = read_name_text(m->names, name);
  static const char *const more[] = {"acronym", "bdi", "bdo", "data", "font", "label", "nobr", "option", "time"};
  for (size_t i = 0; i < sizeof more / sizeof *more; i++) if (aza_same(text, aza_str(more[i]))) return true;
  return false;
}

// The sibling just before `node`, or -1: what stands before it in the document is that one, or inside it.
static int32_t before(const ReadMarkup *m, int32_t node) {
  int32_t parent = m->nodes[node].parent;
  if (parent < 0 || m->nodes[parent].first == node) return -1;
  int32_t at = node - 1;
  while (m->nodes[at].parent != parent) at = m->nodes[at].parent;
  return at;
}

static bool preformatted(const ReadMarkup *m, int32_t node) {
  for (int32_t n = node, far = 0; n >= 0 && far < 1 << 8; n = m->nodes[n].parent, far++) {   // deeper than any book that means it
    int32_t name = m->nodes[n].name;
    if (name == TAG_PRE || (name >= READ_TAG_COUNT && aza_same(read_name_text(m->names, name), AZA_STR("textarea")))) return true;
  }
  return false;
}

// Goes through the runs of a text node: starts zeroed but for `m` and `node`.
typedef struct { const ReadMarkup *m; int32_t node, from, mark, first, last; bool begun; Run run; } Runs;

// Whether white space there is kept. Not at the beginning of a block; and where a block has blocks in it, not beside one, nor at the end.
static bool keeps_space(const Runs *r, int32_t from, int32_t to) {
  const ReadMarkup *m = r->m;
  if (r->first < from && r->last >= to) return true;    // between words of the same text
  int32_t parent = m->nodes[r->node].parent, last = before(m, r->node), next = m->nodes[r->node].next;
  bool kept = r->first < from || (last >= 0 ? is_inline(m, last) : is_inline(m, parent));
  if (kept && r->last < to) {
    if (next >= 0) kept = is_inline(m, next);
    else for (int32_t n = m->nodes[parent].first; n >= 0 && kept; n = m->nodes[n].next) kept = !read_is_element(m, n) || is_inline(m, n);
  }
  return kept || preformatted(m, parent);
}

static bool next_run(Runs *r) {
  const ReadMarkup *m = r->m;
  const uint16_t *units = units_of(m, r->node);
  int32_t count = m->nodes[r->node].count;
  if (!r->begun) {
    r->begun = true;
    r->last = count - 1;
    while (r->first < count && space(units[r->first])) r->first++;
    while (r->last >= 0 && space(units[r->last])) r->last--;
    READ_PARTITION(r->mark, m->break_count, k, m->breaks[k].node < r->node);
  }
  while (r->from < count) {
    int32_t from = r->from, to = count, i = from;
    for (; r->mark < m->break_count && m->breaks[r->mark].node == r->node; r->mark++) if (m->breaks[r->mark].at > from) { to = m->breaks[r->mark].at; break; }
    if (to > count) to = count;
    r->from = to;
    while (i < to && space(units[i])) i++;
    if (i < to || keeps_space(r, from, to)) {
      r->run = (Run){r->node, from, to};
      return true;
    }
  }
  return false;
}

// crengine's offset into a run for `at` units into its node.
static int32_t characters_to(const ReadMarkup *m, Run run, int32_t at) {
  const uint16_t *units = units_of(m, run.node);
  bool pre = preformatted(m, run.node), spaced = false;
  int32_t count = 0;
  for (int32_t i = run.from; i < run.to && i < at; i += step_at(units, i, run.to)) {
    bool is = !pre && space(units[i]);
    if (!is || !spaced) count++;
    spaced = is;
  }
  return count;
}

// The units into the run's node for crengine's offset into the run.
static int32_t units_to(const ReadMarkup *m, Run run, int32_t characters) {
  const uint16_t *units = units_of(m, run.node);
  bool pre = preformatted(m, run.node), spaced = false;
  int32_t count = 0;
  for (int32_t i = run.from; i < run.to; i += step_at(units, i, run.to)) {
    bool is = !pre && space(units[i]);
    if ((!is || !spaced) && count++ == characters) return i;
    spaced = is;
  }
  return run.to;
}

static int32_t body_of(const ReadMarkup *m) {
  int32_t body = read_first(m, 0, "body");
  return body < 0 ? 0 : body;
}

// ---- reading one

static bool take(AzaStr *s, const char *start) {
  AzaStr with = aza_str(start);
  if (!aza_starts(*s, with)) return false;
  *s = aza_from(*s, with.length);
  return true;
}

// `[12]`, which may be left out: then 1. False for anything else in brackets.
static bool take_index(AzaStr *s, int32_t *index) {
  *index = 1;
  if (!take(s, "[")) return true;
  ptrdiff_t end = aza_find(*s, AZA_STR("]"));
  int64_t n;
  if (end < 0 || !aza_int(aza_upto(*s, (size_t)end), &n) || n < 1 || n > INT32_MAX) return false;
  *index = (int32_t)n;
  *s = aza_from(*s, (size_t)end + 1);
  return true;
}

static bool take_part(AzaStr *xp, int32_t *part) {
  int32_t only;
  return take(xp, "/body") && take_index(xp, &only) && take(xp, "/DocFragment") && take_index(xp, part);
}

int32_t xp_part(AzaStr xp) {
  int32_t part;
  return take_part(&xp, &part) ? part - 1 : -1;
}

// `.15` at the end.
static int32_t take_offset(AzaStr *path) {
  size_t digits = 0;
  while (digits < path->length && path->at[path->length - 1 - digits] >= '0' && path->at[path->length - 1 - digits] <= '9') digits++;
  if (!digits || digits == path->length || path->at[path->length - 1 - digits] != '.') return 0;
  int64_t n;
  bool good = aza_int(aza_from(*path, path->length - digits), &n) && n <= INT32_MAX;
  *path = aza_upto(*path, path->length - digits - 1);
  return good ? (int32_t)n : 0;
}

static bool is_box(AzaStr name) {
  static const char *const boxes[] = {"autoBoxing", "floatBox", "inlineBox", "rubyBox", "mathBox", "tabularBox"};
  for (size_t i = 0; i < sizeof boxes / sizeof *boxes; i++) if (aza_same(name, aza_str(boxes[i]))) return true;
  return false;
}

static bool find_text(const ReadMarkup *m, int32_t in, int32_t index, int32_t offset, ReadPosition *out) {
  for (int32_t child = m->nodes[in].first; child >= 0; child = m->nodes[child].next) {
    if (read_is_element(m, child)) continue;
    for (Runs r = {.m = m, .node = child}; next_run(&r);) {
      if (--index) continue;
      *out = (ReadPosition){READ_IN_TEXT, child, units_to(m, r.run, offset)};
      return true;
    }
  }
  return false;
}

static int32_t find_element(const ReadMarkup *m, int32_t in, AzaStr name, int32_t index) {
  AzaBuf lower = {0};
  aza_add_lower(&lower, name);
  int32_t number = read_name_known(m->names, aza_all(&lower)), found = -1;
  aza_free(&lower);
  if (number <= 0) return -1;
  for (int32_t child = m->nodes[in].first; child >= 0 && found < 0; child = m->nodes[child].next) if (m->nodes[child].name == number && !--index) found = child;
  return found;
}

bool xp_resolve_in(const ReadMarkup *m, AzaStr xp, ReadPosition *out) {
  int32_t part;
  if (!take_part(&xp, &part)) return false;
  int32_t offset = take_offset(&xp), node = body_of(m);
  *out = (ReadPosition){READ_BEFORE, node, 0};
  bool inside = false;
  while (xp.length) {
    AzaStr step = aza_split(&xp, AZA_STR("/"));
    if (!step.length) continue;
    ptrdiff_t bracket = aza_find(step, AZA_STR("["));
    AzaStr name = bracket < 0 ? step : aza_upto(step, (size_t)bracket), rest = aza_from(step, name.length);
    int32_t index;
    if (!take_index(&rest, &index) || rest.length) return false;
    if (!inside) {
      if (!aza_same(name, AZA_STR("body"))) return false;
      inside = true;
    } else if (aza_same(name, AZA_STR("text()"))) {
      return find_text(m, node, index, offset, out);
    } else if (!is_box(name)) {
      node = find_element(m, node, name, index);
      if (node < 0) return false;
      *out = (ReadPosition){READ_BEFORE, node, 0};
    }
  }
  return true;
}

// ---- writing one

// The first run in [from, to) of the nodes, in the document's order; or the last.
static bool first_run(const ReadMarkup *m, int32_t from, int32_t to, Run *out) {
  for (int32_t n = from; n < to; n++) {
    if (read_is_element(m, n)) continue;
    Runs r = {.m = m, .node = n};
    if (!next_run(&r)) continue;
    *out = r.run;
    return true;
  }
  return false;
}

static bool last_run(const ReadMarkup *m, int32_t from, int32_t to, Run *out) {
  bool found = false;
  for (int32_t n = to - 1; n >= from && !found; n--) {
    if (read_is_element(m, n)) continue;
    for (Runs r = {.m = m, .node = n}; next_run(&r); found = true) *out = r.run;
  }
  return found;
}

// `/body/div/p[3]`: from the part's body down to `node`.
static void add_path(AzaBuf *out, const ReadMarkup *m, int32_t node) {
  int32_t body = body_of(m), depth = 0, i = 0;
  for (int32_t n = node; n != body && m->nodes[n].parent >= 0; n = m->nodes[n].parent) depth++;
  AzaArena arena = {0};
  int32_t *steps = AZA_PUTS(&arena, int32_t, (size_t)depth + 1);
  for (int32_t n = node; i < depth; n = m->nodes[n].parent) steps[i++] = n;
  aza_add_text(out, "/body");
  while (i--) {
    const ReadNode *is = &m->nodes[steps[i]];
    int32_t same = 0, index = 0;
    for (int32_t n = m->nodes[is->parent].first; n >= 0 && (same < 2 || !index); n = m->nodes[n].next) {
      same += m->nodes[n].name == is->name;
      if (n == steps[i]) index = same;
    }
    aza_add_byte(out, '/');
    aza_add(out, read_name_text(m->names, is->name));
    if (same > 1) aza_add_format(out, "[%d]", index);
  }
  aza_arena_free(&arena);
}

// crengine names places in text: an element's place is the start of its first words, an end the end of its last ones, and a place in a dropped run of white space the
// start of what follows.
static bool run_at(const ReadMarkup *m, ReadPosition at, Run *run, int32_t *characters) {
  *characters = 0;
  bool found = false;
  switch (at.how) {
    case READ_IN_TEXT:
      // At a break it's the start of the run after it, and only at the very end that of the one before.
      for (Runs r = {.m = m, .node = at.node}; next_run(&r) && r.run.from <= at.at;) {
        if (at.at > r.run.to) continue;
        *run = r.run;
        found = true;
      }
      if (found) *characters = characters_to(m, *run, at.at);
      break;
    case READ_BEFORE: found = first_run(m, at.node, read_inside_end(m, at.node), run); break;
    case READ_AT_END:
      if (last_run(m, at.node, read_inside_end(m, at.node), run)) *characters = characters_to(m, *run, run->to);
      else return false;
      return true;
  }
  return found || first_run(m, read_inside_end(m, at.node), m->count, run);
}

void xp_write_in(AzaBuf *out, const ReadMarkup *m, int32_t part, ReadPosition at) {
  aza_add_format(out, "/body/DocFragment[%d]", part + 1);
  Run run;
  int32_t characters;
  if (!run_at(m, at, &run, &characters)) {
    add_path(out, m, at.how == READ_IN_TEXT ? m->nodes[at.node].parent : at.node);
    aza_add_text(out, ".0");
    return;
  }
  int32_t parent = m->nodes[run.node].parent, all = 0, index = 0;
  for (int32_t n = m->nodes[parent].first; n >= 0 && (all < 2 || !index); n = m->nodes[n].next) {
    if (read_is_element(m, n)) continue;
    for (Runs r = {.m = m, .node = n}; next_run(&r);) {
      all++;
      if (n == run.node && r.run.from == run.from) index = all;
    }
  }
  add_path(out, m, parent);
  aza_add_text(out, "/text()");
  if (all > 1) aza_add_format(out, "[%d]", index);
  aza_add_format(out, ".%d", characters);
}

// ---- between the two trees

// The text of a tree by its letters, which are all units but white space: both have the same ones in the same order, but for what one of them drops.
typedef struct { int32_t node, first; } Text;                                  // the number of its first letter, or of the next one
typedef struct { const ReadMarkup *m; Text *texts; uint16_t *letters; int32_t count, letter_count; } Letters;
typedef struct { int32_t ours, theirs, count; } Same;
struct XpPart { Letters ours, theirs; AzaArena arena; AZA_LIST(Same) same; };

enum { NEAR = 16, ALIKE_NEAR = 4, ALIKE = 16, FURTHEST = 1 << 10 };   // so many letters the same are the same place, fewer where little is between; so far it's looked for

static Letters letters_of(const ReadMarkup *m, AzaArena *arena) {
  int32_t body = body_of(m), end = read_inside_end(m, body), length = 0, count = 0;
  for (int32_t n = body; n < end; n++) if (!read_is_element(m, n)) count++, length += m->nodes[n].count;
  Letters l = {.m = m, .texts = AZA_PUTS(arena, Text, (size_t)count + 1), .letters = AZA_PUTS(arena, uint16_t, (size_t)length + 1)};
  for (int32_t n = body; n < end; n++) {
    if (read_is_element(m, n)) continue;
    l.texts[l.count++] = (Text){n, l.letter_count};
    const uint16_t *units = units_of(m, n);
    for (int32_t i = 0; i < m->nodes[n].count; i++) if (!space(units[i])) l.letters[l.letter_count++] = units[i];
  }
  return l;
}

static bool alike(const Letters *a, int32_t i, const Letters *b, int32_t j, int32_t most) {
  int32_t left = a->letter_count - i, other = b->letter_count - j, count = left < other ? left : other;
  if (count > most) count = most;
  return count > 0 && !memcmp(a->letters + i, b->letters + j, (size_t)count * sizeof *a->letters);
}

static void align(XpPart *p) {
  const Letters *a = &p->ours, *b = &p->theirs;
  int32_t i = 0, j = 0;
  while (i < a->letter_count && j < b->letter_count) {
    int32_t count = 0;
    while (i + count < a->letter_count && j + count < b->letter_count && a->letters[i + count] == b->letters[j + count]) count++;
    if (count) AZA_PUSH(&p->same, ((Same){i, j, count}));
    i += count;
    j += count;
    int32_t d = 1;
    for (; d < FURTHEST; d++) {
      int32_t most = d < NEAR ? ALIKE_NEAR : ALIKE;
      if (alike(a, i + d, b, j, most)) { i += d; break; }
      if (alike(a, i, b, j + d, most)) { j += d; break; }
      if (alike(a, i + d, b, j + d, most)) { i += d, j += d; break; }
    }
    if (d == FURTHEST) i += d, j += d;
  }
}

XpPart *xp_open(const ReadMarkup *ours, const ReadMarkup *theirs) {
  XpPart *p = AZA_NEW(XpPart);
  p->ours = letters_of(ours, &p->arena);
  if (theirs) p->theirs = letters_of(theirs, &p->arena);
  align(p);
  return p;
}

void xp_close(XpPart *p) {
  if (!p) return;
  free(p->same.items);
  aza_arena_free(&p->arena);
  free(p);
}

// The number of the same letter in the other tree, or of the first one after it that both have.
static int32_t across(const XpPart *p, int32_t letter, bool to_theirs) {
  int32_t at;
#define FROM(k) (to_theirs ? p->same.items[k].ours : p->same.items[k].theirs)
#define TO(k) (to_theirs ? p->same.items[k].theirs : p->same.items[k].ours)
  READ_PARTITION(at, p->same.count, k, FROM(k) <= letter);
  if (at > 0 && letter - FROM(at - 1) < p->same.items[at - 1].count) return TO(at - 1) + letter - FROM(at - 1);
  if (at < (int32_t)p->same.count) return TO(at);
#undef FROM
#undef TO
  return to_theirs ? p->theirs.letter_count : p->ours.letter_count;
}

static int32_t letters_in(const Letters *l, int32_t text) { return (text + 1 < l->count ? l->texts[text + 1].first : l->letter_count) - l->texts[text].first; }

static ReadPosition at_letter(const Letters *l, int32_t letter) {
  int32_t text;
  READ_PARTITION(text, l->count, k, l->texts[k].first <= letter);
  if (!text--) return (ReadPosition){READ_BEFORE, 0, 0};
  int32_t node = l->texts[text].node, left = letter - l->texts[text].first, at = 0, count = l->m->nodes[node].count;
  const uint16_t *units = units_of(l->m, node);
  for (; at < count; at++) if (!space(units[at]) && !left--) break;
  return (ReadPosition){READ_IN_TEXT, node, at};
}

// White space alone: the same one of as many between the same two letters.
static ReadPosition between(const XpPart *p, const Letters *x, const Letters *y, int32_t text, int32_t at, bool to_theirs) {
  int32_t letter = x->texts[text].first, other = across(p, letter, to_theirs), from = text, to = text, first, last;
  while (from > 0 && x->texts[from - 1].first == letter) from--;
  while (to + 1 < x->count && x->texts[to + 1].first == letter && !letters_in(x, to)) to++;
  READ_PARTITION(first, y->count, k, y->texts[k].first < other);
  for (last = first; last + 1 < y->count && y->texts[last + 1].first == other && !letters_in(y, last);) last++;
  if (last - first != to - from || first + text - from >= y->count || letters_in(y, first + text - from)) return at_letter(y, other);
  int32_t node = y->texts[first + text - from].node, count = y->m->nodes[node].count;
  return (ReadPosition){READ_IN_TEXT, node, at < count ? at : count};
}

static ReadPosition carry(const XpPart *p, ReadPosition from, bool to_theirs) {
  const Letters *x = to_theirs ? &p->ours : &p->theirs, *y = to_theirs ? &p->theirs : &p->ours;
  int32_t text;
  READ_PARTITION(text, x->count, k, x->texts[k].node < from.node);
  if (text == x->count || x->texts[text].node != from.node) return at_letter(y, 0);   // outside the body
  int32_t all = letters_in(x, text), before = 0, count = x->m->nodes[from.node].count, off = 0;
  if (!all) return between(p, x, y, text, from.at, to_theirs);
  const uint16_t *units = units_of(x->m, from.node);
  for (int32_t i = 0; i < from.at && i < count; i++) before += !space(units[i]);
  // From the letter after it in the same text, or else the last one before.
  if (before < all) {
    while (space(units[from.at + off])) off++;
    ReadPosition at = at_letter(y, across(p, x->texts[text].first + before, to_theirs));
    if (at.how != READ_IN_TEXT) return at;
    const uint16_t *there = units_of(y->m, at.node);
    while (off-- && at.at && space(there[at.at - 1])) at.at--;
    return at;
  }
  while (space(units[from.at - 1 - off])) off++;
  ReadPosition at = at_letter(y, across(p, x->texts[text].first + all - 1, to_theirs));
  if (at.how != READ_IN_TEXT) return at;
  const uint16_t *there = units_of(y->m, at.node);
  if (at.at < y->m->nodes[at.node].count) at.at++;
  while (off-- && at.at < y->m->nodes[at.node].count && space(there[at.at])) at.at++;
  return at;
}

void xp_write(AzaBuf *out, const XpPart *p, int32_t part, ReadPosition at) {
  const ReadMarkup *m = p->ours.m;
  Run run;
  int32_t characters;
  // Of an element's place its words are looked for here, where it is.
  if (at.how != READ_IN_TEXT && p->theirs.m && run_at(m, at, &run, &characters)) at = (ReadPosition){READ_IN_TEXT, run.node, at.how == READ_BEFORE ? run.from : run.to};
  if (!p->theirs.m || at.how != READ_IN_TEXT) xp_write_in(out, m, part, at);
  else xp_write_in(out, p->theirs.m, part, carry(p, at, true));
}

bool xp_resolve(const XpPart *p, AzaStr xp, ReadPosition *out) {
  const ReadMarkup *theirs = p->theirs.m;
  ReadPosition direct;
  if (!theirs) return xp_resolve_in(p->ours.m, xp, out);
  if (!xp_resolve_in(theirs, xp, out)) return false;
  Run run;
  int32_t characters;
  if (out->how != READ_IN_TEXT) {
    bool same = xp_resolve_in(p->ours.m, xp, &direct) && direct.how == out->how;
    if (!run_at(theirs, *out, &run, &characters)) {
      *out = same ? direct : (ReadPosition){READ_BEFORE, body_of(p->ours.m), 0};
      return true;
    }
    ReadPosition words = carry(p, (ReadPosition){READ_IN_TEXT, run.node, run.from}, false);
    // The element itself, where both have it before the same words.
    if (same && run_at(p->ours.m, direct, &run, &characters) && words.how == READ_IN_TEXT && run.node == words.node && run.from == words.at) words = direct;
    *out = words;
    return true;
  }
  *out = carry(p, *out, false);
  return true;
}

// ---- for checking

void xp_text(AzaBuf *out, const ReadMarkup *m, ReadPosition at, int32_t most) {
  Run run = {at.node, at.at, m->nodes[at.node].count};
  if (at.how == READ_AT_END || (at.how == READ_BEFORE && !first_run(m, at.node, read_inside_end(m, at.node), &run))) return;
  const uint16_t *units = units_of(m, run.node);
  int32_t end = run.from;
  while (most-- > 0 && end < run.to) end += step_at(units, end, run.to);
  read_add_utf16(out, units + run.from, (size_t)(end - run.from));
}

bool xp_same(AzaStr a, AzaStr b) {
  while (a.length && b.length) {
    if (*a.at == *b.at) {
      a = aza_from(a, 1);
      b = aza_from(b, 1);
    } else if (!take(&a, "[1]") && !take(&b, "[1]")) {
      return false;
    }
  }
  return !a.length && !b.length;
}
