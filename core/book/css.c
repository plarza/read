// The sheets as one tree of selectors, and what they say of a chapter's elements.
//
// Every selector is taken apart into steps from its left to its right: `body p > em` is `body`, somewhere in it `p`, right in it `em`. Selectors that begin alike share those
// steps, so a sheet is a tree of them. An element is told which steps of the tree it completes; which ones it may go on from is known from what it stands in and what stands
// before it, as they were asked first. So nothing is looked for up or down the chapter again and again, however selectors are written and however deep a book nests. And as
// elements of one kind in places alike have the same answer, all of it is worked out once for each kind of place: a book has a few of those, and thousands of elements.
#include "css.h"

#include <pthread.h>

#include "base/unicode.h"
#include "css_inside.h"
#include "epub.h"

typedef enum { INSIDE, RIGHT_INSIDE, LATER, NEXT, JOINTS } Joint;   // ` `, `>`, `~`, `+`
typedef enum { ATTRIBUTE, NTH, NTH_LAST, NTH_TYPE, NTH_LAST_TYPE, EMPTY, ROOT, LANGUAGE, ANY, NOT, LINKS, NEVER } Asks;
typedef struct {
  Asks asks;
  char op;                                                      // of ATTRIBUTE: 0 it is there, or `=`, `~`, `^`, `$`, `*`, `|`
  bool fold;                                                    // whatever the value's case
  bool still;                                                   // the same for all elements of one name, classes and ID
  int32_t name;                                                 // of the attribute
  int32_t a, b;                                                 // of NTH: a times any number, and b. Of ANY and NOT: which of the sheet's numbers are the compounds it lists
  AzaStr value;
} Test;
typedef struct { int32_t tag, id, classes, class_count, tests, test_count; bool still; } Compound;   // -1: any
// Which step it goes on from, or -1, and how; its first rule; the next in its bucket; which joints lead on from it
typedef struct { int32_t before, compound, rule, more; uint8_t joint, leads; } Step;
typedef struct { uint64_t rank; int32_t from, to, next; } Rule;                         // what it says; the next of the same step

typedef struct { int32_t tag, id; AZA_LIST(int32_t) classes, tests; bool any; } Making;   // a compound while it is read. any: something was said of it
typedef struct { int32_t compound; Joint joint; } Part;

struct ReadSheet {
  ReadNames *names;
  AZA_LIST(Step) steps;
  AZA_LIST(Compound) compounds;
  AZA_LIST(Test) tests;
  AZA_LIST(int32_t) numbers;                                    // classes, tests and compounds that others list
  AZA_LIST(Rule) rules;
  CssSaids said;
  CssSaids block; Making making; AZA_LIST(Part) parts;          // what is in hand while it is added to
  AZA_LIST(CssFace) faces;
  AZA_LIST(int32_t) buckets;                                    // the first step of each
  ReadTable step_table, compound_table, test_table, bucket_table;
  int32_t anything;                                             // the first step any element may take
  uint64_t *asked; uint32_t asked_room;                         // a bit for each name some selector has as a class or an ID
  bool languages, floats;                                       // floats: some rule makes something stand at the side
  AzaArena arena;
  // Any thread may add to these.
  pthread_mutex_t lock;
  AzaArena kept;
  struct Families { const AzaStr *names; int32_t count; } **families;   // in blocks that never move
  AzaStr **texts;
  int32_t family_count, text_count;
  ReadTable family_table, text_table;
};
enum { BLOCK = 256, BLOCKS = 256 };

static void end_sheet(void *snap) {
  ReadSheet *s = snap;
  free(s->steps.items), free(s->compounds.items), free(s->tests.items), free(s->numbers.items), free(s->rules.items), free(s->said.items), free(s->block.items),
      free(s->making.classes.items), free(s->making.tests.items), free(s->parts.items), free(s->faces.items), free(s->buckets.items);
  read_table_free(&s->step_table), read_table_free(&s->compound_table), read_table_free(&s->test_table), read_table_free(&s->bucket_table);
  read_table_free(&s->family_table), read_table_free(&s->text_table);
  free(s->asked);
  aza_arena_free(&s->arena), aza_arena_free(&s->kept);
  pthread_mutex_destroy(&s->lock);
}

ReadSheet *read_sheet_new(ReadNames *names) {
  ReadSheet *s = aza_snap_new(sizeof *s, end_sheet);
  aza_snap_also(s, aza_snap_hold(names));
  s->names = names;
  s->anything = -1;
  pthread_mutex_init(&s->lock, NULL);
  s->families = AZA_PUTS(&s->kept, struct Families *, BLOCKS);
  s->texts = AZA_PUTS(&s->kept, AzaStr *, BLOCKS);
  return s;
}

static void *copied(const void *at, size_t size) { return size ? memcpy(aza_grow(NULL, size), at, size) : NULL; }
#define COPY_LIST(name) (s->name.items = copied(from->name.items, from->name.count * sizeof *from->name.items), s->name.count = s->name.room = from->name.count)
#define COPY_TABLE(name) (s->name = from->name, s->name.slots = copied(from->name.slots, from->name.room * sizeof(ReadSlot)))

ReadSheet *read_sheet_copy(const ReadSheet *sheet) {
  ReadSheet *from = (ReadSheet *)sheet, *s = read_sheet_new(from->names);
  aza_snap_also(s, aza_snap_hold(from));                        // for the text its tests and faces point to
  COPY_LIST(steps), COPY_LIST(compounds), COPY_LIST(tests), COPY_LIST(numbers), COPY_LIST(rules), COPY_LIST(said), COPY_LIST(faces), COPY_LIST(buckets);
  COPY_TABLE(step_table), COPY_TABLE(compound_table), COPY_TABLE(test_table), COPY_TABLE(bucket_table);
  s->anything = from->anything;
  s->asked = copied(from->asked, from->asked_room * sizeof *from->asked);
  s->asked_room = from->asked_room;
  s->languages = from->languages;
  s->floats = from->floats;
  pthread_mutex_lock(&from->lock);
  for (int32_t k = 0; k < from->family_count; k += BLOCK) s->families[k / BLOCK] = memcpy(AZA_PUTS(&s->kept, struct Families, BLOCK), from->families[k / BLOCK],
      BLOCK * sizeof(struct Families));
  for (int32_t k = 0; k < from->text_count; k += BLOCK) s->texts[k / BLOCK] = memcpy(AZA_PUTS(&s->kept, AzaStr, BLOCK), from->texts[k / BLOCK], BLOCK * sizeof(AzaStr));
  s->family_count = from->family_count;
  s->text_count = from->text_count;
  COPY_TABLE(family_table), COPY_TABLE(text_table);
  pthread_mutex_unlock(&from->lock);
  return s;
}

// ---- families and texts ---------------------------------------------------------------------------

static bool same_families(const struct Families *a, const AzaStr *names, int32_t count) {
  bool same = a->count == count;
  for (int32_t k = 0; k < count && same; k++) same = aza_same(a->names[k], names[k]);
  return same;
}

int32_t css_keep_families(ReadSheet *s, const AzaStr *names, int32_t count) {
  uint64_t hash = (uint64_t)count;
  for (int32_t k = 0; k < count; k++) hash = read_hash(hash, names[k]);
  pthread_mutex_lock(&s->lock);
  uint32_t at = 0;
  int32_t found;
  while ((found = read_table_next(&s->family_table, hash, &at)) >= 0 && !same_families(&s->families[found / BLOCK][found % BLOCK], names, count)) {}
  if (found < 0 && s->family_count < BLOCK * BLOCKS) {
    found = s->family_count++;
    if (!(found % BLOCK)) s->families[found / BLOCK] = AZA_PUTS(&s->kept, struct Families, BLOCK);
    AzaStr *mine = AZA_PUTS(&s->kept, AzaStr, (size_t)count);
    for (int32_t k = 0; k < count; k++) mine[k] = aza_put_str(&s->kept, names[k]);
    s->families[found / BLOCK][found % BLOCK] = (struct Families){mine, count};
    read_table_put(&s->family_table, hash, found);
  }
  pthread_mutex_unlock(&s->lock);
  return found < 0 ? 0 : found;
}

int32_t css_keep_text(ReadSheet *s, AzaStr text) {
  uint64_t hash = read_hash(0, text);
  pthread_mutex_lock(&s->lock);
  uint32_t at = 0;
  int32_t found;
  while ((found = read_table_next(&s->text_table, hash, &at)) >= 0 && !aza_same(s->texts[found / BLOCK][found % BLOCK], text)) {}
  if (found < 0 && s->text_count < BLOCK * BLOCKS) {
    found = s->text_count++;
    if (!(found % BLOCK)) s->texts[found / BLOCK] = AZA_PUTS(&s->kept, AzaStr, BLOCK);
    s->texts[found / BLOCK][found % BLOCK] = aza_put_str(&s->kept, text.at ? text : AZA_STR(""));
    read_table_put(&s->text_table, hash, found);
  }
  pthread_mutex_unlock(&s->lock);
  return found < 0 ? 0 : found;
}

int32_t css_families(const ReadSheet *sheet, int32_t list, const AzaStr **out) {
  ReadSheet *s = (ReadSheet *)sheet;
  struct Families found = {0};
  pthread_mutex_lock(&s->lock);
  if (list >= 0 && list < s->family_count) found = s->families[list / BLOCK][list % BLOCK];
  pthread_mutex_unlock(&s->lock);
  *out = found.names;
  return found.count;
}

AzaStr css_text(const ReadSheet *sheet, int32_t text) {
  ReadSheet *s = (ReadSheet *)sheet;
  AzaStr found = AZA_NONE;
  pthread_mutex_lock(&s->lock);
  if (text >= 0 && text < s->text_count) found = s->texts[text / BLOCK][text % BLOCK];
  pthread_mutex_unlock(&s->lock);
  return found;
}

int32_t css_faces(const ReadSheet *sheet, const CssFace **out) {
  *out = sheet->faces.items;
  return (int32_t)sheet->faces.count;
}

// ---- selectors ------------------------------------------------------------------------------------

enum { NESTING = 4 };                                           // `:not(:is(…))` and so on, so deep and no deeper

static bool in_name(char c) { return (uint8_t)c >= 0x80 || (css_small(c) >= 'a' && css_small(c) <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '\\'; }

// The name at the front, with its escapes undone in `plain` if it has any. Empty: none.
static AzaStr take_name(AzaStr *rest, AzaBuf *plain) {
  AzaStr s = *rest;
  size_t end = 0;
  bool escaped = false;
  while (end < s.length && in_name(s.at[end])) {
    if (s.at[end] != '\\') { end++; continue; }
    escaped = true;
    size_t digits = ++end;
    while (end < s.length && end - digits < 6 && ((s.at[end] >= '0' && s.at[end] <= '9') || (css_small(s.at[end]) >= 'a' && css_small(s.at[end]) <= 'f'))) end++;
    if (end == digits || (end < s.length && css_blank(s.at[end]))) end++;
  }
  if (end > s.length) end = s.length;
  *rest = aza_from(s, end);
  s = aza_upto(s, end);
  if (!escaped) return s;
  aza_clear(plain);
  css_unescape(plain, s);
  return aza_all(plain);
}

static int32_t small_name(ReadSheet *s, AzaStr name) {
  char plain[32];
  size_t k = 0;
  for (; k < name.length && k < sizeof plain && (uint8_t)name.at[k] < 0x80; k++) plain[k] = css_small(name.at[k]);
  if (k == name.length) return read_name(s->names, (AzaStr){plain, k});
  AzaBuf small = {0};
  aza_add_lower(&small, name);
  int32_t number = read_name(s->names, aza_all(&small));
  aza_free(&small);
  return number;
}

static void ask_name(ReadSheet *s, int32_t name) {
  uint32_t word = (uint32_t)name / 64;
  if (word >= s->asked_room) {
    uint32_t room = s->asked_room ? s->asked_room : 8;
    while (room <= word) room *= 2;
    s->asked = aza_grow(s->asked, room * sizeof *s->asked);
    memset(s->asked + s->asked_room, 0, (room - s->asked_room) * sizeof *s->asked);
    s->asked_room = room;
  }
  s->asked[word] |= 1ull << (name & 63);
}
static inline bool asks_name(const ReadSheet *s, int32_t name) { return (uint32_t)name / 64 < s->asked_room && s->asked[(uint32_t)name / 64] >> (name & 63) & 1; }

static int32_t keep_test(ReadSheet *s, Test t) {
  uint64_t hash = read_mix(read_mix((uint64_t)t.asks << 16 | (uint64_t)(uint8_t)t.op << 8 | t.fold, (uint64_t)(uint32_t)t.a << 32 | (uint32_t)t.b), read_hash((uint64_t)t.name,
      t.value));
  uint32_t at = 0;
  for (int32_t k; (k = read_table_next(&s->test_table, hash, &at)) >= 0;) {
    const Test *is = &s->tests.items[k];
    if (is->asks == t.asks && is->op == t.op && is->fold == t.fold && is->name == t.name && is->a == t.a && is->b == t.b && aza_same(is->value, t.value)) return k;
  }
  t.value = aza_put_str(&s->arena, t.value);
  read_table_put(&s->test_table, hash, (int32_t)s->tests.count);
  AZA_PUSH(&s->tests, t);
  return (int32_t)s->tests.count - 1;
}

static int32_t keep_compound(ReadSheet *s, const Making *m) {
  uint64_t hash = read_mix((uint64_t)(uint32_t)m->tag << 32 | (uint32_t)m->id, m->classes.count << 16 | m->tests.count);
  for (size_t k = 0; k < m->classes.count; k++) hash = read_mix(hash, (uint64_t)m->classes.items[k]);
  for (size_t k = 0; k < m->tests.count; k++) hash = read_mix(hash, (uint64_t)m->tests.items[k]);
  uint32_t at = 0;
  for (int32_t k; (k = read_table_next(&s->compound_table, hash, &at)) >= 0;) {
    const Compound *c = &s->compounds.items[k];
    if (c->tag == m->tag && c->id == m->id && (size_t)c->class_count == m->classes.count && (size_t)c->test_count == m->tests.count &&
        (!c->class_count || !memcmp(&s->numbers.items[c->classes], m->classes.items, m->classes.count * sizeof(int32_t))) &&
        (!c->test_count || !memcmp(&s->numbers.items[c->tests], m->tests.items, m->tests.count * sizeof(int32_t)))) return k;
  }
  Compound c = {.tag = m->tag, .id = m->id, .class_count = (int32_t)m->classes.count, .test_count = (int32_t)m->tests.count, .still = true};
  c.classes = (int32_t)s->numbers.count;
  for (size_t k = 0; k < m->classes.count; k++) AZA_PUSH(&s->numbers, m->classes.items[k]);
  c.tests = (int32_t)s->numbers.count;
  for (size_t k = 0; k < m->tests.count; k++) {
    AZA_PUSH(&s->numbers, m->tests.items[k]);
    c.still &= s->tests.items[m->tests.items[k]].still;
  }
  read_table_put(&s->compound_table, hash, (int32_t)s->compounds.count);
  AZA_PUSH(&s->compounds, c);
  return (int32_t)s->compounds.count - 1;
}

// What is up to the bracket that closes; `rest` goes on after it.
static bool take_inside(AzaStr *rest, char close, AzaStr *inside) {
  int32_t deep = 1;
  size_t at = 0;
  for (; at < rest->length; at = css_step(*rest, at)) {
    char c = rest->at[at];
    if (c == close && !--deep) {
      *inside = aza_upto(*rest, at);
      *rest = aza_from(*rest, at + 1);
      return true;
    }
    if (close == ')' && c == '(') deep++;
  }
  return false;
}

// The next of a list with commas, those inside brackets not counted. None: no more.
static AzaStr next_of_list(AzaStr *rest) {
  if (!rest->at) return AZA_NONE;
  AzaStr all = *rest;
  int32_t deep = 0;
  for (size_t at = 0; at < all.length; at = css_step(all, at)) {
    char c = all.at[at];
    if (c == '(' || c == '[') deep++;
    if ((c == ')' || c == ']') && deep) deep--;
    if (c != ',' || deep) continue;
    *rest = aza_from(all, at + 1);
    return aza_upto(all, at);
  }
  *rest = AZA_NONE;
  return all;
}

// `[epub|type~="footnote" i]`: a prefix says nothing, as attributes are known without theirs.
static bool read_attribute_test(ReadSheet *s, AzaStr text, Making *m) {
  AzaBuf plain = {0};
  text = css_trim(text);
  AzaStr name = take_name(&text, &plain);
  if (text.length > 1 && (text.at[0] == '|' || text.at[0] == ':') && text.at[1] != '=') {
    text = aza_from(text, 1);
    name = take_name(&text, &plain);
  } else if (text.length > 1 && text.at[0] == '*' && text.at[1] == '|') {
    text = aza_from(text, 2);
    name = take_name(&text, &plain);
  }
  // Or with the prefix's colon escaped.
  while (name.length && memchr(name.at, ':', name.length)) name = aza_from(name, (size_t)((const char *)memchr(name.at, ':', name.length) - name.at) + 1);
  Test t = {.asks = ATTRIBUTE};
  bool good = name.length > 0;
  if (good) t.name = read_name(s->names, name);
  text = css_trim(text);
  if (good && text.length) {
    if (text.at[0] != '=') {
      good = text.length > 1 && strchr("~^$*|", text.at[0]) && text.at[1] == '=';
      t.op = text.at[0];
      text = aza_from(text, 1);
    } else {
      t.op = '=';
    }
    text = css_trim(aza_from(text, 1));
    AzaStr value = text;
    if (good && text.length && (text.at[0] == '"' || text.at[0] == '\'')) {
      size_t end = css_step(text, 0);
      value = (AzaStr){text.at + 1, end - 1 - (end > 1 && text.at[end - 1] == text.at[0])};
      text = css_trim(aza_from(text, end));
    } else if (good) {
      size_t end = 0;
      while (end < text.length && !css_blank(text.at[end])) end++;
      value = aza_upto(text, end);
      text = css_trim(aza_from(text, end));
    }
    if (text.length) good = good && (css_is(text, "i") || css_is(text, "s"));
    t.fold = text.length && css_is(text, "i");
    aza_clear(&plain);
    css_unescape(&plain, value);
    t.value = aza_all(&plain);
  }
  if (good) AZA_PUSH(&m->tests, keep_test(s, t));
  aza_free(&plain);
  return good;
}

// `odd`, `even`, `3`, `2n + 1`, `-n+4`.
static bool read_nth(AzaStr s, int32_t *a, int32_t *b) {
  s = css_trim(s);
  if (css_is(s, "odd")) { *a = 2, *b = 1; return true; }
  if (css_is(s, "even")) { *a = 2, *b = 0; return true; }
  int64_t part[2] = {0, 0};
  bool has_n = false, any = false;
  while (s.length) {
    int64_t sign = 1, n = 0;
    if (s.at[0] == '+' || s.at[0] == '-') {
      sign = s.at[0] == '-' ? -1 : 1;
      s = css_trim(aza_from(s, 1));
    } else if (any) {
      return false;
    }
    bool digits = false;
    for (; s.length && s.at[0] >= '0' && s.at[0] <= '9'; s = aza_from(s, 1)) if (digits = true, n < 1 << 24) n = n * 10 + (s.at[0] - '0');
    bool of_n = s.length && css_small(s.at[0]) == 'n';
    if ((!digits && !of_n) || (of_n && has_n) || (any && !has_n) || (any && of_n)) return false;
    if (of_n) s = aza_from(s, 1), has_n = true, part[0] = sign * (digits ? n : 1);
    else part[1] = sign * n, any = true;
    s = css_trim(s);
    if (!of_n && s.length) return false;
  }
  *a = (int32_t)part[0], *b = (int32_t)part[1];
  return has_n || any;
}

typedef enum { ITSELF, BEFORE, AFTER, LETTER, NOWHERE } Pseudo;   // NOWHERE: a pseudo-element no page here has
enum { CLASS_RANK = 1 << 10, ID_RANK = 1 << 20 };

static bool read_compound(ReadSheet *s, AzaStr *rest, Making *m, uint32_t *rank, Pseudo *pseudo, int32_t deep);

static bool read_pseudo(ReadSheet *s, AzaStr *rest, Making *m, uint32_t *rank, Pseudo *pseudo, int32_t deep) {
  bool element = rest->length && rest->at[0] == ':';
  if (element) *rest = aza_from(*rest, 1);
  AzaBuf plain = {0};
  AzaStr name = take_name(rest, &plain), inside = AZA_NONE;
  aza_free(&plain);                                             // no name here is ever written with escapes
  if (rest->length && rest->at[0] == '(') {
    *rest = aza_from(*rest, 1);
    if (!take_inside(rest, ')', &inside)) return false;
  }
  Pseudo which = css_is(name, "before") ? BEFORE : css_is(name, "after") ? AFTER : css_is(name, "first-letter") ? LETTER : css_is(name, "first-line") ? NOWHERE : ITSELF;
  if (which != ITSELF && pseudo) { *pseudo = which; *rank += 1; return true; }
  if (element || which != ITSELF) return false;

  Test t = {.b = 1};
  *rank += CLASS_RANK;
  bool nth = false;
  if (css_is(name, "first-child")) t.asks = NTH;
  else if (css_is(name, "last-child")) t.asks = NTH_LAST;
  else if (css_is(name, "first-of-type")) t.asks = NTH_TYPE;
  else if (css_is(name, "last-of-type")) t.asks = NTH_LAST_TYPE;
  else if (css_is(name, "nth-child")) t.asks = NTH, nth = true;
  else if (css_is(name, "nth-last-child")) t.asks = NTH_LAST, nth = true;
  else if (css_is(name, "nth-of-type")) t.asks = NTH_TYPE, nth = true;
  else if (css_is(name, "nth-last-of-type")) t.asks = NTH_LAST_TYPE, nth = true;
  else if (css_is(name, "only-child") || css_is(name, "only-of-type")) {
    bool type = css_is(name, "only-of-type");
    t.asks = type ? NTH_TYPE : NTH;
    AZA_PUSH(&m->tests, keep_test(s, t));
    t.asks = type ? NTH_LAST_TYPE : NTH_LAST;
  } else if (css_is(name, "empty")) t = (Test){.asks = EMPTY};
  else if (css_is(name, "root")) t = (Test){.asks = ROOT};
  else if (css_is(name, "link") || css_is(name, "any-link")) t = (Test){.asks = LINKS};
  // Nobody was there before, and a page of a book is nowhere pointed at.
  else if (css_is(name, "visited") || css_is(name, "hover") || css_is(name, "active") || css_is(name, "focus") || css_is(name, "target") || css_is(name, "focus-within"))
      t = (Test){.asks = NEVER, .still = true};
  else if (css_is(name, "lang")) {
    AzaStr language = css_trim(inside);
    if (language.length > 1 && (language.at[0] == '"' || language.at[0] == '\'')) language = (AzaStr){language.at + 1, language.length - 2};
    if (!language.length || memchr(language.at, ',', language.length)) return false;
    t = (Test){.asks = LANGUAGE, .value = language};
    s->languages = true;
  } else if (css_is(name, "not") || css_is(name, "is") || css_is(name, "where") || css_is(name, "matches") || css_is(name, "any") || css_is(name, "-webkit-any")) {
    if (deep >= NESTING || !inside.at) return false;
    t = (Test){.asks = css_is(name, "not") ? NOT : ANY, .still = true};
    AZA_LIST(int32_t) list = {0};
    uint32_t most = 0;
    bool good = true;
    for (AzaStr one; good && (one = next_of_list(&inside)).at;) {
      Making other = {.tag = -1, .id = -1};
      uint32_t its = 0;
      one = css_trim(one);
      good = read_compound(s, &one, &other, &its, NULL, deep + 1) && !one.length;
      // `:is` forgives one it doesn't know; `:not` can't, or it would hold for too many.
      if (good) {
        int32_t k = keep_compound(s, &other);
        t.still &= s->compounds.items[k].still;
        if (its > most) most = its;
        AZA_PUSH(&list, k);
      }
      if (t.asks == ANY) good = true;
      free(other.classes.items), free(other.tests.items);
    }
    *rank += (css_is(name, "where") ? 0 : most) - CLASS_RANK;
    t.a = (int32_t)s->numbers.count, t.b = (int32_t)list.count;
    for (size_t k = 0; k < list.count; k++) AZA_PUSH(&s->numbers, list.items[k]);
    good = good && list.count;
    free(list.items);
    if (!good) return false;
  } else {
    return false;
  }
  if (nth && !read_nth(inside, &t.a, &t.b)) return false;
  AZA_PUSH(&m->tests, keep_test(s, t));
  return true;
}

// One compound at the front of `rest`: `p.first[lang]:not(.x)`. False: it holds something not understood.
static bool read_compound(ReadSheet *s, AzaStr *rest, Making *m, uint32_t *rank, Pseudo *pseudo, int32_t deep) {
  AzaBuf plain = {0};
  bool good = true;
  while (good && rest->length && !css_blank(rest->at[0]) && !strchr(">+~", rest->at[0])) {
    char c = rest->at[0];
    if (pseudo && *pseudo != ITSELF) { good = false; break; }
    if (c == '*') {
      *rest = aza_from(*rest, 1);
      if (rest->length && rest->at[0] == '|') { *rest = aza_from(*rest, 1); continue; }
    } else if (c == '.' || c == '#') {
      *rest = aza_from(*rest, 1);
      AzaStr name = take_name(rest, &plain);
      if (!(good = name.length > 0)) break;
      int32_t number = read_name(s->names, name);
      ask_name(s, number);
      if (c == '.') {
        bool there = false;
        for (size_t k = 0; k < m->classes.count; k++) there |= m->classes.items[k] == number;
        if (!there) AZA_PUSH(&m->classes, number);
        *rank += CLASS_RANK;
      } else {
        good = m->id < 0 || m->id == number;
        m->id = number;
        *rank += ID_RANK;
      }
    } else if (c == '[') {
      AzaStr inside;
      *rest = aza_from(*rest, 1);
      good = take_inside(rest, ']', &inside) && read_attribute_test(s, inside, m);
      *rank += CLASS_RANK;
    } else if (c == ':') {
      *rest = aza_from(*rest, 1);
      good = read_pseudo(s, rest, m, rank, pseudo, deep);
    } else {
      AzaStr name = in_name(c) && !(c >= '0' && c <= '9') && !m->any ? take_name(rest, &plain) : AZA_NONE;
      if (rest->length && rest->at[0] == '|') *rest = aza_from(*rest, 1), name = take_name(rest, &plain);
      if (!(good = name.length > 0)) break;
      m->tag = small_name(s, name);
      *rank += 1;
    }
    m->any = true;
  }
  aza_free(&plain);
  return good && m->any;
}

static int32_t keep_step(ReadSheet *s, int32_t before, Joint joint, int32_t compound) {
  uint64_t hash = read_mix((uint64_t)(uint32_t)before << 32 | (uint32_t)compound, joint);
  uint32_t at = 0;
  for (int32_t k; (k = read_table_next(&s->step_table, hash, &at)) >= 0;) {
    const Step *is = &s->steps.items[k];
    if (is->before == before && is->joint == joint && is->compound == compound) return k;
  }
  int32_t made = (int32_t)s->steps.count;
  const Compound *c = &s->compounds.items[compound];
  // Found by what is rarest of what the element itself must have.
  int32_t *head = &s->anything;
  if (c->id >= 0 || c->class_count || c->tag >= 0) {
    uint64_t key = c->id >= 0 ? (uint64_t)c->id * 4 : c->class_count ? (uint64_t)s->numbers.items[c->classes] * 4 + 1 : (uint64_t)c->tag * 4 + 2;
    uint32_t from = 0;
    int32_t bucket = read_table_next(&s->bucket_table, read_mix(key, 0), &from);
    if (bucket < 0) {
      bucket = (int32_t)s->buckets.count;
      read_table_put(&s->bucket_table, read_mix(key, 0), bucket);
      AZA_PUSH(&s->buckets, -1);
    }
    head = &s->buckets.items[bucket];
  }
  read_table_put(&s->step_table, hash, made);
  AZA_PUSH(&s->steps, ((Step){before, compound, -1, *head, (uint8_t)joint, 0}));
  *head = made;
  if (before >= 0) s->steps.items[before].leads |= (uint8_t)(1 << joint);
  return made;
}

// One selector for the declarations from `from` to `to`.
static void add_selector(ReadSheet *s, AzaStr text, const int32_t from[LETTER + 1], const int32_t to[LETTER + 1]) {
  text = css_trim(text);
  int32_t step = -1;
  Joint joint = INSIDE;
  uint32_t rank = 0;
  Pseudo pseudo = ITSELF;
  Making *m = &s->making;
  s->parts.count = 0;
  bool good = text.length > 0;
  while (good) {
    m->tag = m->id = -1;
    m->any = false;
    m->classes.count = m->tests.count = 0;
    if (!(good = read_compound(s, &text, m, &rank, &pseudo, 0))) break;
    AZA_PUSH(&s->parts, ((Part){keep_compound(s, m), joint}));
    if (!text.length) break;
    if (!(good = pseudo == ITSELF)) break;
    joint = INSIDE;
    for (; text.length && (css_blank(text.at[0]) || strchr(">+~", text.at[0])); text = aza_from(text, 1)) {
      if (!css_blank(text.at[0])) joint = text.at[0] == '>' ? RIGHT_INSIDE : text.at[0] == '+' ? NEXT : LATER;
    }
    good = text.length > 0;
  }
  if (good && pseudo != NOWHERE && from[pseudo] < to[pseudo]) {
    for (size_t k = 0; k < s->parts.count; k++) step = keep_step(s, step, s->parts.items[k].joint, s->parts.items[k].compound);
    // How much it says, then where it came: later wins between equals.
    Rule rule = {(uint64_t)rank << 32 | (uint32_t)s->rules.count, from[pseudo], to[pseudo], s->steps.items[step].rule};
    s->steps.items[step].rule = (int32_t)s->rules.count;
    AZA_PUSH(&s->rules, rule);
  }
}

// ---- sheets ---------------------------------------------------------------------------------------

// Comments mean a space. What is in a string is none.
static AzaStr without_comments(AzaStr css, AzaBuf *out) {
  size_t copied = 0, at = 0;
  while ((at = css_run(css, at, STOP_QUOTE | STOP_SLASH)) < css.length) {
    if (css.at[at] != '/') { at = css_step(css, at); continue; }
    if (at + 1 >= css.length || css.at[at + 1] != '*') { at++; continue; }
    aza_add(out, (AzaStr){css.at + copied, at - copied});
    aza_add_byte(out, ' ');
    ptrdiff_t end = aza_find(aza_from(css, at + 2), AZA_STR("*/"));
    at = copied = end < 0 ? css.length : at + 2 + (size_t)end + 2;
  }
  if (!copied) return css;
  aza_add(out, aza_from(css, copied));
  return aza_all(out);
}

static bool starts_with(AzaStr s, const char *word) { size_t length = strlen(word); return s.length >= length && css_is(aza_upto(s, length), word); }

static size_t past_blanks(AzaStr css, size_t at) {
  for (;;) {
    while (at < css.length && css_blank(css.at[at])) at++;
    // `<!--` and `-->` around an old sheet mean nothing.
    if (aza_starts(aza_from(css, at), AZA_STR("<!--"))) at += 4;
    else if (aza_starts(aza_from(css, at), AZA_STR("-->"))) at += 3;
    else return at;
  }
}

// Whether a screen that shows a book is meant. What is asked of the screen itself holds: how large it is nobody here knows.
static bool for_screen(AzaStr queries) {
  queries = css_trim(queries);
  if (!queries.length) return true;
  for (AzaStr one; (one = next_of_list(&queries)).at;) {
    AzaBuf plain = {0};
    one = css_trim(one);
    bool holds = true, not = false;
    while (one.length) {
      if (one.at[0] == '(') {
        AzaStr inside;
        one = aza_from(one, 1);
        if (!take_inside(&one, ')', &inside)) break;
        inside = css_trim(inside);
        AzaStr name = take_name(&inside, &plain);
        if (css_is(name, "prefers-color-scheme") && aza_find(inside, AZA_STR("dark")) >= 0) holds = false;
        if (css_is(name, "monochrome")) holds = false;
      } else {
        AzaStr name = take_name(&one, &plain);
        if (!name.length) { one = aza_from(one, 1); continue; }
        if (css_is(name, "not")) not = true;
        else if (!css_is(name, "only") && !css_is(name, "and") && !css_is(name, "or") && !css_is(name, "screen") && !css_is(name, "all")) holds = false;
      }
      one = css_trim(one);
    }
    aza_free(&plain);
    if (holds != not) return true;
  }
  return false;
}

static void add_face(ReadSheet *s, AzaStr block, AzaStr folder) {
  AzaStr family = AZA_NONE, source = AZA_NONE, weight = AZA_NONE, style = AZA_NONE;
  for (CssPair pair; css_next_pair(&block, &pair);) {
    if (css_is(pair.name, "font-family")) family = pair.value;
    else if (css_is(pair.name, "src")) source = pair.value;
    else if (css_is(pair.name, "font-weight")) weight = pair.value;
    else if (css_is(pair.name, "font-style")) style = pair.value;
  }
  // The first file of a kind that can be read, or whatever is first.
  AzaStr file = AZA_NONE;
  for (AzaStr one; (one = next_of_list(&source)).at;) {
    AzaStr url = css_url(one), path = aza_upto(url, url.length && memchr(url.at, '?', url.length) ? (size_t)((const char *)memchr(url.at, '?', url.length) - url.at) : url.length);
    if (!url.length) continue;
    bool old = aza_find(one, AZA_STR("embedded-opentype")) >= 0 || aza_find(one, AZA_STR("format(\"svg")) >= 0 || aza_find(one, AZA_STR("format('svg")) >= 0 || starts_with(url,
        "data:") ||
               (path.length > 4 && (css_is(aza_from(path, path.length - 4), ".eot") || css_is(aza_from(path, path.length - 4), ".svg")));
    if (!file.at || !old) file = url;
    if (!old) break;
  }
  if (!family.at || !file.at) return;
  AzaBuf plain = {0}, small = {0};
  css_unescape(&plain, family);
  AzaStr name = css_trim(aza_all(&plain));
  while (name.length && (strchr("\"'", name.at[0]) || css_blank(name.at[0]))) name = aza_from(name, 1);
  while (name.length && (strchr("\"'", name.at[name.length - 1]) || css_blank(name.at[name.length - 1]))) name.length--;
  aza_add_lower(&small, name);
  uint64_t heavy = 400;
  aza_uint(weight, &heavy);
  CssFace face = {.family = aza_put_str(&s->arena, aza_all(&small)), .bold = css_is(weight, "bold") || css_is(weight, "bolder") || heavy >= 600, .italic = css_is(style, "italic") ||
      starts_with(style, "oblique")};
  AzaStr fragment;
  read_resolve(&s->arena, file, folder, &face.path, &fragment);
  AZA_PUSH(&s->faces, face);
  aza_free(&plain), aza_free(&small);
}

// What a rule says, once as it is said of an element, and what of it is a pseudo-element's as a property of the element's own. From the end of `said` on.
static void add_block(ReadSheet *s, AzaStr block, int32_t from[LETTER + 1], int32_t to[LETTER + 1]) {
  s->block.count = 0;
  css_read_block(s, block, &s->block);
  CssSaids all = s->block;
  bool shown = true, floats = false, own = false;
  for (size_t k = 0; k < all.count; k++) {
    own |= all.items[k].property >= CSS_ALL_COUNT || all.items[k].property == CSS_DISPLAY || all.items[k].property == CSS_SIZE;
    if (all.items[k].property == CSS_DISPLAY) shown = all.items[k].value.word != CSS_NONE;
    if (all.items[k].property == CSS_FLOAT) floats = all.items[k].value.kind == CSS_WORD && all.items[k].value.word != CSS_NONE;
  }
  s->floats |= floats;
  for (Pseudo p = ITSELF; p <= LETTER; p++) {
    from[p] = (int32_t)s->said.count;
    for (size_t k = 0; k < all.count && (p == ITSELF || own); k++) {
      CssSaid one = all.items[k];
      if (p == ITSELF && one.property >= CSS_ALL_COUNT) continue;
      if (p == BEFORE || p == AFTER) {
        if (one.property == CSS_DISPLAY && !shown) one.value = (CssValue){.kind = CSS_WORD, .word = CSS_NONE};
        else if (one.property != CSS_CONTENT || !shown) continue;
        one.property = p == BEFORE ? CSS_CONTENT_BEFORE : CSS_CONTENT_AFTER;
      }
      if (p == LETTER) {
        if (one.property != CSS_CAPITAL && (one.property != CSS_SIZE || !floats)) continue;
        one.property = CSS_FIRST_LETTER;
      }
      AZA_PUSH(&s->said, one);
    }
    to[p] = (int32_t)s->said.count;
  }
}

// To the end of a head: the `{`, `}` or `;` after it.
static size_t past_head(AzaStr css, size_t at) {
  while ((at = css_run(css, at, STOP_QUOTE | STOP_BLOCK)) < css.length && css_stops[(uint8_t)css.at[at]] == STOP_QUOTE) at = css_step(css, at);
  return at;
}

void read_sheet_add(ReadSheet *s, AzaStr css, AzaStr folder) {
  AzaBuf plain = {0};
  css = without_comments(css, &plain);
  // A rule is seldom shorter than this.
  read_table_room(&s->step_table, css.length / 64), read_table_room(&s->compound_table, css.length / 64), read_table_room(&s->bucket_table, css.length / 128);
  // Blocks with rules in them (`@media`) that are gone into; their end is passed over like any other `}`.
  for (size_t at = past_blanks(css, 0); at < css.length; at = past_blanks(css, at)) {
    size_t start = at;
    at = past_head(css, at);
    if (at >= css.length) break;
    AzaStr head = {css.at + start, at - start};
    if (css.at[at++] != '{') continue;
    if (head.length && head.at[0] == '@') {
      bool within = starts_with(head, "@media") ? for_screen(aza_from(head, 6)) : starts_with(head, "@supports") ? !starts_with(css_trim(aza_from(head, 9)), "not")
          : starts_with(head, "@layer");
      if (within) continue;
      bool face = starts_with(head, "@font-face");
      size_t from = at;
      for (int32_t deep = 1; at < css.length && deep;) {
        deep += css.at[at] == '{' ? 1 : css.at[at] == '}' ? -1 : 0;
        at = css_step(css, at);
        if (face && !deep) break;
      }
      if (face) add_face(s, (AzaStr){css.at + from, at - from - (at > from && css.at[at - 1] == '}')}, folder);
      continue;
    }
    size_t from = at;
    while ((at = css_run(css, at, STOP_QUOTE | STOP_BLOCK)) < css.length && css.at[at] != '}') at = css_step(css, at);
    int32_t begin[LETTER + 1], end[LETTER + 1];
    add_block(s, (AzaStr){css.at + from, at - from}, begin, end);
    if (at < css.length) at++;
    if (begin[ITSELF] == end[LETTER]) continue;
    for (AzaStr one; (one = next_of_list(&head)).at;) add_selector(s, one, begin, end);
  }
  aza_free(&plain);
}

int32_t css_imports(AzaArena *arena, AzaStr css, AzaStr folder, const AzaStr **out) {
  AzaBuf plain = {0};
  AZA_LIST(AzaStr) found = {0};
  css = without_comments(css, &plain);
  // They come before anything else.
  for (size_t at = past_blanks(css, 0); at < css.length; at = past_blanks(css, at)) {
    AzaStr rest = aza_from(css, at);
    if (!starts_with(rest, "@import") && !starts_with(rest, "@charset") && !starts_with(rest, "@layer")) break;
    size_t end = at;
    while (end < css.length && css.at[end] != ';' && css.at[end] != '{') {
      // An address without quotes may hold a semicolon.
      if (css.at[end] == '(') while (end < css.length && css.at[end] != ')') end = css_step(css, end);
      else end = css_step(css, end);
    }
    if (end < css.length && css.at[end] == '{') break;
    at = end + 1;
    if (!starts_with(rest, "@import")) continue;
    AzaStr text = css_trim(aza_from((AzaStr){rest.at, end - (size_t)(rest.at - css.at)}, 7)), href;
    if (text.length && (text.at[0] == '"' || text.at[0] == '\'')) {
      size_t close = css_step(text, 0);
      href = (AzaStr){text.at + 1, close - 1 - (close > 1 && text.at[close - 1] == text.at[0])};
      text = aza_from(text, close);
    } else {
      href = css_url(text);
      size_t close = 0;
      while (close < text.length && text.at[close] != ')') close = css_step(text, close);
      text = aza_from(text, close + 1);
    }
    text = css_trim(text);
    if (starts_with(text, "layer")) {
      text = aza_from(text, 5);
      AzaStr inside;
      if (text.length && text.at[0] == '(') text = aza_from(text, 1), take_inside(&text, ')', &inside);
    }
    if (!href.length || !for_screen(text)) continue;
    AzaStr path, fragment;
    read_resolve(arena, css_trim(href), folder, &path, &fragment);
    AZA_PUSH(&found, path);
  }
  AzaStr *all = AZA_PUTS(arena, AzaStr, found.count);
  if (found.count) memcpy(all, found.items, found.count * sizeof *all);
  *out = all;
  free(found.items);
  aza_free(&plain);
  return (int32_t)found.count;
}

// ---- asking ---------------------------------------------------------------------------------------

// All that is said of an element, borders still in their two parts. The first of it is what is handed out.
typedef struct {
  union { CssDeclared declared; CssValue is[CSS_ALL_COUNT]; };
  uint64_t important[2];
  CssDeclared final;
} Full;
static_assert(CSS_ALL_COUNT <= 64);

// a list of numbers kept once: `up` is another it goes on from, or what it is for; `value` what was made of it, or -1
typedef struct { int32_t up, from, count, value; } List;
enum { VARIANTS = -2, RULES = -3, KINDS = -4 };
typedef struct { int32_t plain, plain_count, tested, tested_count; } Kind;   // the steps whose compound it is, and those that also depend on more than its kind, in `steps`
typedef struct { int32_t kind, variant, inside, right, later, next; } Where;  // what it is, and which steps those round it lead on from
typedef struct { Where where; int32_t inside, right, later, next, answer; } State;   // and what those in it and after it may go on from
typedef struct { int32_t state, tail; } Known;                 // of an element, and of the last of its children so far

struct CssMemory {
  ReadSheet *sheet;
  const ReadMarkup *m;
  Known *known;
  int32_t done;                                                 // all elements before this one are known
  AZA_LIST(int32_t) numbers;
  AZA_LIST(List) lists;                                         // the first is empty
  AZA_LIST(Kind) kinds;
  AZA_LIST(int32_t) steps;
  AZA_LIST(State) states;                                       // the first is of what stands nowhere
  AZA_LIST(Full *) answers;                                     // the first says nothing
  ReadTable list_table, state_table;
  // Which steps can be gone on from here: marked with the turn's number, the four kinds of joint apart.
  uint32_t *marks, turn[JOINTS];
  int32_t marked[JOINTS];                                       // the list that is
  uint32_t *test_turns, test_turn; bool *test_holds;
  uint64_t *seen;                                               // a bit for each class of the element in hand, as in the sheet's `asked`; else all 0
  int32_t (*places)[3];                                         // of each element among its kin: from the end; among those of its name; of those from the end
  int32_t *languages;                                           // the element that says which language it is in, or -1
  AZA_LIST(int32_t) made[JOINTS], matched;
  AZA_LIST(uint64_t) order;
  CssSaids own;
  Full *few; uint32_t few_at;                                   // elements with a `style` of their own, the last 64
  int32_t style, lang, href;
  AzaArena arena;
};
enum { FEW = 64 };

CssMemory *css_memory_new(const ReadSheet *sheet, const ReadMarkup *m) {
  CssMemory *c = AZA_NEW(CssMemory);
  c->sheet = (ReadSheet *)aza_snap_hold(sheet);
  c->m = aza_snap_hold(m);
  c->known = AZA_ARRAY(Known, (size_t)m->count);
  c->marks = AZA_ARRAY(uint32_t, sheet->steps.count * JOINTS);
  c->test_turns = AZA_ARRAY(uint32_t, sheet->tests.count);
  c->test_holds = AZA_ARRAY(bool, sheet->tests.count);
  c->seen = AZA_ARRAY(uint64_t, sheet->asked_room);
  if (sheet->languages) c->languages = AZA_ARRAY(int32_t, (size_t)m->count);
  AZA_PUSH(&c->lists, ((List){-1, 0, 0, -1}));
  AZA_PUSH(&c->states, (State){0});
  AZA_PUSH(&c->answers, AZA_PUT(&c->arena, Full));
  c->style = read_name(m->names, AZA_STR("style"));
  c->lang = read_name(m->names, AZA_STR("lang"));
  c->href = read_name(m->names, AZA_STR("href"));
  return c;
}

bool css_floats(const CssMemory *c) { return c->sheet->floats; }

void css_memory_free(CssMemory *c) {
  if (!c) return;
  free(c->known), free(c->marks), free(c->test_turns), free(c->test_holds), free(c->seen), free(c->languages), free(c->places), free(c->few);
  free(c->numbers.items), free(c->lists.items), free(c->kinds.items), free(c->steps.items), free(c->states.items), free(c->answers.items), free(c->matched.items),
      free(c->order.items), free(c->own.items);
  for (int32_t k = 0; k < JOINTS; k++) free(c->made[k].items);
  read_table_free(&c->list_table), read_table_free(&c->state_table);
  aza_arena_free(&c->arena);
  aza_snap_drop(c->m);
  aza_snap_drop(c->sheet);
  free(c);
}

static const ReadAttribute *attribute(const ReadMarkup *m, int32_t n, int32_t name) {
  const ReadNode *node = &m->nodes[n];
  for (const ReadAttribute *a = m->attributes + node->start, *end = a + node->count; a < end; a++) if (a->name == name) return a;
  return NULL;
}

static bool holds_value(const Test *t, AzaStr value) {
  AzaStr want = t->value;
  if (!t->op) return true;
  if (t->op != '=' && t->op != '|' && !want.length) return false;
  #define ALIKE(a, b) (t->fold ? (a).length == (b).length && strncasecmp((a).at, (b).at, (b).length) == 0 : aza_same(a, b))
  switch (t->op) {
    case '=': return ALIKE(value, want);
    case '^': return value.length >= want.length && ALIKE(aza_upto(value, want.length), want);
    case '$': return value.length >= want.length && ALIKE(aza_from(value, value.length - want.length), want);
    case '|': return value.length >= want.length && ALIKE(aza_upto(value, want.length), want) && (value.length == want.length || value.at[want.length] == '-');
    case '*':
      if (!t->fold) return aza_find(value, want) >= 0;
      for (; value.length >= want.length; value = aza_from(value, 1)) if (ALIKE(aza_upto(value, want.length), want)) return true;
      return false;
    case '~':
      for (size_t at = 0; at < value.length;) {
        while (at < value.length && css_blank(value.at[at])) at++;
        size_t end = at;
        while (end < value.length && !css_blank(value.at[end])) end++;
        AzaStr word = {value.at + at, end - at};
        if (word.length && ALIKE(word, want)) return true;
        at = end;
      }
      return false;
    default: return false;
  }
  #undef ALIKE
}

// Where every element stands among its kin, all at once: asked for one after another they would be counted again and again.
static void count_places(CssMemory *c) {
  const ReadMarkup *m = c->m;
  c->places = aza_alloc_many((size_t)m->count, sizeof *c->places);
  int32_t names = 0;
  for (int32_t n = 0; n < m->count; n++) if (m->nodes[n].name >= names) names = m->nodes[n].name + 1;
  int32_t *seen = AZA_ARRAY(int32_t, (size_t)names);
  for (int32_t p = 0; p < m->count; p++) {
    if (!read_is_element(m, p)) continue;
    int32_t all = 0;
    for (int32_t n = m->nodes[p].first; n >= 0; n = m->nodes[n].next) if (read_is_element(m, n)) all++, c->places[n][1] = ++seen[m->nodes[n].name];
    for (int32_t n = m->nodes[p].first, at = 0; n >= 0; n = m->nodes[n].next) {
      if (!read_is_element(m, n)) continue;
      c->places[n][0] = all - at++;
      c->places[n][2] = seen[m->nodes[n].name] - c->places[n][1] + 1;
    }
    for (int32_t n = m->nodes[p].first; n >= 0; n = m->nodes[n].next) seen[m->nodes[n].name] = 0;
  }
  c->places[0][0] = c->places[0][1] = c->places[0][2] = 1;
  free(seen);
}

static bool is_nth(int32_t at, int32_t a, int32_t b) { return a == 0 ? at == b : (at - b) % a == 0 && (at - b) / a >= 0; }

static bool compound_holds(CssMemory *c, int32_t compound, int32_t n, bool tests);

static bool find_out(CssMemory *c, const Test *t, int32_t n) {
  const ReadMarkup *m = c->m;
  const ReadNode *node = &m->nodes[n];
  switch (t->asks) {
    case ATTRIBUTE: {
      const ReadAttribute *a = attribute(m, n, t->name);
      return a && holds_value(t, a->value);
    }
    case NTH: return is_nth(node->step / 2, t->a, t->b);
    case NTH_LAST: case NTH_TYPE: case NTH_LAST_TYPE:
      if (!c->places) count_places(c);
      return is_nth(c->places[n][t->asks - NTH_LAST], t->a, t->b);
    case EMPTY:
      for (int32_t k = node->first; k >= 0; k = m->nodes[k].next) {
        if (read_is_element(m, k)) return false;
        for (int32_t u = 0; u < m->nodes[k].count; u++) if (m->units[m->nodes[k].start + u] > 0x20) return false;
      }
      return true;
    case ROOT: return node->parent < 0;
    case LANGUAGE: {
      if (c->languages[n] < 0) return false;
      const ReadAttribute *a = attribute(m, c->languages[n], c->lang);
      return a && holds_value(&(Test){.op = '|', .fold = true, .value = t->value}, a->value);
    }
    case ANY: case NOT:
      for (int32_t k = 0; k < t->b; k++) if (compound_holds(c, c->sheet->numbers.items[t->a + k], n, true)) return t->asks == ANY;
      return t->asks == NOT;
    case LINKS: return node->name == TAG_A && attribute(m, n, c->href);
    case NEVER: return false;
  }
  return false;
}

// Asked once of an element, however many selectors ask it.
static bool test_holds(CssMemory *c, int32_t test, int32_t n) {
  if (c->test_turns[test] != c->test_turn) {
    bool holds = find_out(c, &c->sheet->tests.items[test], n);
    c->test_turns[test] = c->test_turn;
    c->test_holds[test] = holds;
  }
  return c->test_holds[test];
}

// `tests` false: only what is the same for all of its kind.
static bool compound_holds(CssMemory *c, int32_t compound, int32_t n, bool tests) {
  const ReadSheet *s = c->sheet;
  const Compound *is = &s->compounds.items[compound];
  const ReadNode *node = &c->m->nodes[n];
  if ((is->tag >= 0 && is->tag != node->name) || (is->id >= 0 && is->id != node->id)) return false;
  for (int32_t k = 0; k < is->class_count; k++) {
    bool there = false;
    for (int32_t i = 0; i < node->class_count && !there; i++) there = c->m->classes[node->classes + i] == s->numbers.items[is->classes + k];
    if (!there) return false;
  }
  for (int32_t k = 0; k < is->test_count; k++) {
    int32_t test = s->numbers.items[is->tests + k];
    if ((tests || s->tests.items[test].still) && !test_holds(c, test, n)) return false;
  }
  return true;
}

static int32_t keep_list(CssMemory *c, int32_t up, const int32_t *items, int32_t count) {
  if (!count && up >= 0) return up;
  uint64_t hash = read_mix((uint64_t)(uint32_t)up << 32 | (uint32_t)count, 1);
  for (int32_t k = 0; k < count; k++) hash = read_mix(hash, (uint64_t)items[k]);
  uint32_t at = 0;
  for (int32_t k; (k = read_table_next(&c->list_table, hash, &at)) >= 0;) {
    const List *is = &c->lists.items[k];
    if (is->up == up && is->count == count && (!count || !memcmp(c->numbers.items + is->from, items, (size_t)count * sizeof *items))) return k;
  }
  List list = {up, (int32_t)c->numbers.count, count, -1};
  for (int32_t k = 0; k < count; k++) AZA_PUSH(&c->numbers, items[k]);
  read_table_put(&c->list_table, hash, (int32_t)c->lists.count);
  AZA_PUSH(&c->lists, list);
  return (int32_t)c->lists.count - 1;
}

static void gather(CssMemory *c, int32_t first, int32_t n) {
  const ReadSheet *s = c->sheet;
  for (int32_t k = first; k >= 0; k = s->steps.items[k].more) {
    int32_t compound = s->steps.items[k].compound;
    if (!compound_holds(c, compound, n, false)) continue;
    if (s->compounds.items[compound].still) AZA_PUSH(&c->steps, k);
    else AZA_PUSH(&c->matched, k);
  }
}

static int32_t bucket(const ReadSheet *s, uint64_t key) {
  uint32_t at = 0;
  int32_t k = read_table_next(&s->bucket_table, read_mix(key, 0), &at);
  return k < 0 ? -1 : s->buckets.items[k];
}

// Its name, and the classes and ID some selector asks for.
static int32_t kind_of(CssMemory *c, int32_t n) {
  const ReadSheet *s = c->sheet;
  const ReadNode *node = &c->m->nodes[n];
  c->matched.count = 0;
  AZA_PUSH(&c->matched, node->name);
  AZA_PUSH(&c->matched, node->id >= 0 && asks_name(s, node->id) ? node->id : -1);
  for (int32_t k = 0; k < node->class_count; k++) {
    int32_t class = c->m->classes[node->classes + k];
    if (!asks_name(s, class)) continue;
    // Said twice it would be found twice.
    uint64_t *seen = &c->seen[(uint32_t)class / 64], bit = 1ull << (class & 63);
    if (!(*seen & bit)) AZA_PUSH(&c->matched, class);
    *seen |= bit;
  }
  for (size_t k = 2; k < c->matched.count; k++) c->seen[(uint32_t)c->matched.items[k] / 64] = 0;
  int32_t list = keep_list(c, KINDS, c->matched.items, (int32_t)c->matched.count);
  if (c->lists.items[list].value >= 0) return c->lists.items[list].value;
  Kind kind = {.plain = (int32_t)c->steps.count};
  c->matched.count = 0;
  gather(c, s->anything, n);
  gather(c, bucket(s, (uint64_t)node->name * 4 + 2), n);
  if (c->numbers.items[c->lists.items[list].from + 1] >= 0) gather(c, bucket(s, (uint64_t)node->id * 4), n);
  for (int32_t k = 2; k < c->lists.items[list].count; k++) gather(c, bucket(s, (uint64_t)c->numbers.items[c->lists.items[list].from + k] * 4 + 1), n);
  kind.plain_count = (int32_t)c->steps.count - kind.plain;
  kind.tested = (int32_t)c->steps.count;
  kind.tested_count = (int32_t)c->matched.count;
  for (size_t k = 0; k < c->matched.count; k++) AZA_PUSH(&c->steps, c->matched.items[k]);
  AZA_PUSH(&c->kinds, kind);
  return c->lists.items[list].value = (int32_t)c->kinds.count - 1;
}

static void take(Full *f, const CssSaid *said) {
  uint64_t bit = 1ull << (said->property & 63), *important = &f->important[said->property >> 6];
  if (!said->important && *important & bit) return;
  if (said->important) *important |= bit;
  f->is[said->property] = said->value;
}

static void finish(Full *f) {
  f->final = f->declared;
  for (int32_t k = 0; k < 4; k++) {
    CssValue thick = f->is[CSS_THICK + k], edge = f->is[CSS_EDGE + k], none = {.kind = CSS_LENGTH, .number = 0, .unit = CSS_PIXEL}, usual = {.kind = CSS_LENGTH, .number = 3,
        .unit = CSS_PIXEL};
    if (!thick.kind && !edge.kind) continue;
    f->final.is[CSS_BORDER_TOP + k] = edge.kind != CSS_WORD || edge.word != CSS_SHOWN ? none : thick.kind ? thick : usual;
  }
}

static int up(const void *a, const void *b) {
  uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
  return (x > y) - (x < y);
}

// What the rules of the steps an element completes say, the strongest last.
static int32_t answer_of(CssMemory *c, const int32_t *steps, int32_t count) {
  const ReadSheet *s = c->sheet;
  if (!count) return 0;
  int32_t list = keep_list(c, RULES, steps, count);
  if (c->lists.items[list].value >= 0) return c->lists.items[list].value;
  c->order.count = 0;
  // A rule's rank ends with its number.
  for (int32_t k = 0; k < count; k++) for (int32_t r = s->steps.items[steps[k]].rule; r >= 0; r = s->rules.items[r].next) AZA_PUSH(&c->order, s->rules.items[r].rank);
  if (c->order.count > 1) qsort(c->order.items, c->order.count, sizeof *c->order.items, up);
  Full *f = AZA_PUT(&c->arena, Full);
  for (size_t k = 0; k < c->order.count; k++) {
    const Rule *rule = &s->rules.items[(uint32_t)c->order.items[k]];
    for (int32_t i = rule->from; i < rule->to; i++) take(f, &s->said.items[i]);
  }
  finish(f);
  AZA_PUSH(&c->answers, f);
  return c->lists.items[list].value = (int32_t)c->answers.count - 1;
}

static void mark(CssMemory *c, Joint joint, int32_t list) {
  if (c->marked[joint] == list && c->turn[joint]) return;
  c->marked[joint] = list;
  uint32_t turn = ++c->turn[joint];
  for (int32_t k = list; k > 0; k = c->lists.items[k].up)
    for (int32_t i = 0; i < c->lists.items[k].count; i++) c->marks[(uint32_t)c->numbers.items[c->lists.items[k].from + i] * JOINTS + joint] = turn;
}

static int32_t state_of(CssMemory *c, Where w) {
  uint64_t hash = read_mix(read_mix((uint64_t)w.kind << 32 | (uint32_t)w.variant, (uint64_t)w.inside << 32 | (uint32_t)w.right), (uint64_t)w.later << 32 | (uint32_t)w.next);
  uint32_t at = 0;
  for (int32_t k; (k = read_table_next(&c->state_table, hash, &at)) >= 0;) {
    const Where *is = &c->states.items[k].where;
    if (is->kind == w.kind && is->variant == w.variant && is->inside == w.inside && is->right == w.right && is->later == w.later && is->next == w.next) return k;
  }
  const ReadSheet *s = c->sheet;
  const Kind *kind = &c->kinds.items[w.kind];
  mark(c, INSIDE, w.inside), mark(c, RIGHT_INSIDE, w.right), mark(c, LATER, w.later), mark(c, NEXT, w.next);
  for (int32_t j = 0; j < JOINTS; j++) c->made[j].count = 0;
  c->matched.count = 0;
  const List *variant = &c->lists.items[w.variant];
  for (int32_t turn = 0; turn < 2; turn++) {
    const int32_t *steps = turn ? c->numbers.items + variant->from : c->steps.items + kind->plain;
    for (int32_t k = 0, count = turn ? variant->count : kind->plain_count; k < count; k++) {
      const Step *step = &s->steps.items[steps[k]];
      if (step->before >= 0 && c->marks[(uint32_t)step->before * JOINTS + step->joint] != c->turn[step->joint]) continue;
      if (step->rule >= 0) AZA_PUSH(&c->matched, steps[k]);
      for (int32_t j = 0; j < JOINTS && step->leads >> j; j++) {
        if (!(step->leads >> j & 1)) continue;
        // What goes on being so all the way in, or all the way on, is said once.
        if ((j == INSIDE || j == LATER) && c->marks[(uint32_t)steps[k] * JOINTS + (uint32_t)j] == c->turn[j]) continue;
        AZA_PUSH(&c->made[j], steps[k]);
      }
    }
  }
  State made = {.where = w};
  made.answer = answer_of(c, c->matched.items, (int32_t)c->matched.count);
  made.inside = keep_list(c, w.inside, c->made[INSIDE].items, (int32_t)c->made[INSIDE].count);
  made.right = keep_list(c, 0, c->made[RIGHT_INSIDE].items, (int32_t)c->made[RIGHT_INSIDE].count);
  made.later = keep_list(c, w.later, c->made[LATER].items, (int32_t)c->made[LATER].count);
  made.next = keep_list(c, 0, c->made[NEXT].items, (int32_t)c->made[NEXT].count);
  read_table_put(&c->state_table, hash, (int32_t)c->states.count);
  AZA_PUSH(&c->states, made);
  return (int32_t)c->states.count - 1;
}

static void know(CssMemory *c, int32_t n) {
  const ReadMarkup *m = c->m;
  int32_t parent = m->nodes[n].parent;
  c->test_turn++;
  if (c->languages) c->languages[n] = attribute(m, n, c->lang) ? n : parent < 0 ? -1 : c->languages[parent];
  Where w = {.kind = kind_of(c, n)};
  const Kind *kind = &c->kinds.items[w.kind];
  if (kind->tested_count) {
    c->matched.count = 0;
    for (int32_t k = 0; k < kind->tested_count; k++) {
      int32_t step = c->steps.items[kind->tested + k];
      if (compound_holds(c, c->sheet->steps.items[step].compound, n, true)) AZA_PUSH(&c->matched, step);
    }
    if (c->matched.count) w.variant = keep_list(c, VARIANTS, c->matched.items, (int32_t)c->matched.count);
  }
  if (parent >= 0) {
    const State *above = &c->states.items[c->known[parent].state], *before = &c->states.items[c->known[parent].tail];
    w.inside = above->inside, w.right = above->right, w.later = before->later, w.next = before->next;
  }
  int32_t state = state_of(c, w);
  c->known[n].state = state;
  if (parent >= 0) c->known[parent].tail = state;
}

// `content: "Note " attr(title)`, with what the element has.
static CssValue filled(CssMemory *c, int32_t n, CssValue value) {
  AzaStr text = css_text(c->sheet, value.list), rest = text;
  if (!text.length || !memchr(text.at, 1, text.length)) return value;
  AzaBuf out = {0};
  while (rest.length) {
    const char *name = memchr(rest.at, 1, rest.length), *end = name ? memchr(name, 2, rest.length - (size_t)(name - rest.at)) : NULL;
    if (!end) { aza_add(&out, rest); break; }
    aza_add(&out, aza_upto(rest, (size_t)(name - rest.at)));
    AzaStr own = {name + 1, (size_t)(end - name) - 1};
    const char *prefix = memchr(own.at, '|', own.length);
    if (prefix) own = aza_from(own, (size_t)(prefix - own.at) + 1);
    const ReadAttribute *a = attribute(c->m, n, read_name(c->m->names, own));
    if (a) aza_add(&out, a->value);
    rest = aza_from(rest, (size_t)(end - rest.at) + 1);
  }
  value.list = css_keep_text(c->sheet, aza_all(&out));
  aza_free(&out);
  return value;
}

const CssDeclared *css_declared(CssMemory *c, int32_t n) {
  if (n < 0 || n >= c->m->count || !read_is_element(c->m, n)) return &c->answers.items[0]->final;
  // Those before it first: what it stands in and after is among them.
  for (; c->done <= n; c->done++) if (read_is_element(c->m, c->done)) know(c, c->done);
  const Full *f = c->answers.items[c->states.items[c->known[n].state].answer];
  const ReadAttribute *style = attribute(c->m, n, c->style);
  bool fill = f->final.is[CSS_CONTENT_BEFORE].kind == CSS_TEXT || f->final.is[CSS_CONTENT_AFTER].kind == CSS_TEXT;
  if (!style && !fill) return &f->final;
  if (!c->few) c->few = AZA_ARRAY(Full, FEW);
  Full *own = &c->few[c->few_at++ % FEW];
  *own = *f;
  if (style) {
    c->own.count = 0;
    css_read_block(c->sheet, style->value, &c->own);
    for (size_t k = 0; k < c->own.count; k++) if (c->own.items[k].property < CSS_ALL_COUNT) take(own, &c->own.items[k]);
    finish(own);
  }
  for (int32_t p = CSS_CONTENT_BEFORE; p <= CSS_CONTENT_AFTER; p++) if (own->final.is[p].kind == CSS_TEXT) own->final.is[p] = filled(c, n, own->final.is[p]);
  return &own->final;
}
