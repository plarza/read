// A chapter's text as it is set: units and where they came from, styles, paragraphs, letters changed as the book asks, readings over characters, and mathematics.
#include "base/unicode.h"
#include "chapter_making.h"
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

// ---- languages

static const char *primary(AzaStr name, char out[3]) {
  memset(out, 0, 3);
  for (size_t k = 0; k < 2 && k < name.length && ((name.at[k] | 0x20) >= 'a' && (name.at[k] | 0x20) <= 'z'); k++) out[k] = (char)(name.at[k] | 0x20);
  return out;
}

int32_t make_language(Maker *b, AzaStr name) {
  name = aza_upto(aza_trim(name), 32);
  size_t from = b->languages.count > 16 ? b->languages.count - 16 : 0;
  for (size_t k = from; k < b->languages.count; k++) if (aza_same(b->languages.items[k].name, name)) return (int32_t)k;
  Language l = {.name = name};
  char own[3];
  primary(name, l.kind);
  l.other = name.length && strcmp(l.kind, primary(aza_str(b->look->language), own)) != 0;
  AZA_PUSH(&b->languages, l);
  return (int32_t)b->languages.count - 1;
}

static CFLocaleRef locale(Maker *b, int32_t which) {
  Language *l = &b->languages.items[which];
  if (!l->locale) {
    CFStringRef name = CFStringCreateWithBytes(NULL, (const UInt8 *)(l->name.at ? l->name.at : ""), (CFIndex)l->name.length, kCFStringEncodingUTF8, false);
    if (name) { l->locale = CFLocaleCreate(NULL, name); CFRelease(name); }
  }
  return l->locale;
}

// Which marks a language quotes with, the outer pair and the inner.
const uint16_t *make_quotation(AzaStr name) {
  static const struct { char name[8]; uint16_t marks[5]; } all[] = {
    {"fr-ch", u"«»‹›"}, {"de-ch", u"«»‹›"}, {"de-li", u"«»‹›"}, {"pt-pt", u"«»“”"}, {"zh-hant", u"「」『』"}, {"zh-tw", u"「」『』"}, {"zh-hk", u"「」『』"},
    {"ja", u"「」『』"}, {"de", u"„“‚‘"}, {"fr", u"«»«»"}, {"es", u"«»“”"}, {"it", u"«»“”"}, {"ca", u"«»“”"}, {"el", u"«»“”"}, {"ru", u"«»„“"}, {"uk", u"«»„“"},
    {"be", u"«»„“"}, {"pl", u"„”«»"}, {"cs", u"„“‚‘"}, {"sk", u"„“‚‘"}, {"sl", u"„“‚‘"}, {"hr", u"„“‚‘"}, {"is", u"„“‚‘"}, {"lt", u"„“‚‘"}, {"bg", u"„“‚‘"}, {"ka", u"„“«»"},
    {"et", u"„“«»"}, {"hu", u"„”»«"}, {"ro", u"„”«»"}, {"sv", u"””’’"}, {"fi", u"””’’"}, {"nb", u"«»‘’"}, {"nn", u"«»‘’"}, {"no", u"«»‘’"}, {"fa", u"«»‹›"}, {"hy", u"«»«»"},
    {"ar", u"”“’‘"}, {"he", u"””’’"}, {"en", u"“”‘’"},
  };
  for (size_t k = 0; k < sizeof all / sizeof *all; k++) {
    size_t n = strlen(all[k].name);
    if (name.length >= n && !strncasecmp(name.at, all[k].name, n) && (name.length == n || name.at[n] == '-' || name.at[n] == '_')) return all[k].marks;
  }
  return all[sizeof all / sizeof *all - 1].marks;
}

// ---- text

void make_room(Maker *b, int32_t more) {
  if (b->room - b->length >= more) return;
  int64_t least = (int64_t)b->length + more, need = least * 3 / 2 + 64;
  if (least > INT32_MAX) abort();   // as when there is no memory: no text is that long
  if (need > INT32_MAX) need = INT32_MAX;
  b->units = aza_grow(b->units, (size_t)need * sizeof *b->units);
  b->room = (int32_t)need;
}

static int32_t number(Maker *b, Context *c) {
  if (c->style >= 0) return c->style;
  enum { SIZE = offsetof(ReadTextStyle, emphasis) + 1 };        // no hole before it
  uint32_t at = (uint32_t)aza_hash(aza_bytes(&c->text, SIZE)) & b->style_mask;
  while (b->style_table[at] >= 0 && memcmp(&b->styles.items[b->style_table[at]], &c->text, SIZE)) at = (at + 1) & b->style_mask;
  if (b->style_table[at] < 0) {
    b->style_table[at] = (int32_t)b->styles.count;
    AZA_PUSH(&b->styles, c->text);
    if (b->styles.count * 2 > b->style_mask) {
      b->style_mask = b->style_mask * 2 + 1;
      b->style_table = aza_grow(b->style_table, aza_times((size_t)b->style_mask + 1, sizeof(int32_t)));
      memset(b->style_table, 0xFF, ((size_t)b->style_mask + 1) * sizeof(int32_t));
      for (size_t k = 0; k < b->styles.count; k++) {
        at = (uint32_t)aza_hash(aza_bytes(&b->styles.items[k], SIZE)) & b->style_mask;
        while (b->style_table[at] >= 0) at = (at + 1) & b->style_mask;
        b->style_table[at] = (int32_t)k;
      }
    }
    return c->style = (int32_t)b->styles.count - 1;
  }
  return c->style = b->style_table[at];
}

static void set(Maker *b, int32_t style) {
  if (!b->styled.count || b->styled.items[b->styled.count - 1].style != style) AZA_PUSH(&b->styled, ((ReadStyled){b->length, style}));
}

// The block's settings, as the paragraph's: when its first unit comes, and again when a block begins right after a bullet.
static void settle(Maker *b) {
  Open *o = &b->open.items[b->block];
  Context *c = &o->c;
  b->settled = b->block;
  b->align = c->align;
  b->p.left = read_most(0, c->left);
  b->p.right = read_most(0, c->right);
  b->p.first = bounded(c->first, -b->p.left, 8 * b->look->size);
  b->p.before = read_most(b->p.before, b->gap);
  b->p.size = c->text.size;
  b->p.leading = c->heading ? 1.25f : b->look->leading;
  b->p.style = number(b, c);
  b->p.box = b->box;
  b->p.heading = c->heading;
  b->p.pre = c->space == CSS_PRE;
  b->p.hyphens = b->look->hyphens && c->hyphens && !c->heading && !b->p.pre && !b->languages.items[c->language].other;
  b->p.right_to_left = c->right_to_left == 1;
  b->gap = 0;
}

static void begin(Maker *b) {
  if (!b->is_open) {
    b->is_open = true;
    b->only_marker = b->has_text = b->ink = false;
    b->p = (ReadParagraph){.span = {b->length, b->length}, .cell = make_cell(b), .beside = b->beside, .plain = true, .aside = b->aside, .clear = b->clear};
    b->clear = 0;
    b->apart = 0;
    b->p.page_before = b->page && b->p.cell < 0 && b->paragraphs.count > 0;
    if (b->p.cell < 0) b->page = false;
    // Something in a table that is in none of its cells: that's no table.
    if (b->t.on && b->t.any && b->cell < 0) b->t.broken = true;
    settle(b);
  } else if (b->only_marker && b->settled != b->block) {
    settle(b);
    b->p.first = 0;   // its first line begins after the bullet
  }
  for (size_t k = 0; k < b->waiting.count; k++) b->starts[b->waiting.items[k]] = b->length;
  b->waiting.count = 0;
}

// Whether the first letter that has a direction runs from the right.
static bool starts_from_right(const uint16_t *units, int32_t count) {
  for (int32_t k = 0; k < count; k++) {
    uint16_t u = units[k];
    if (u < 0x41) continue;
    if ((u >= 0x590 && u <= 0x8FF) || (u >= 0xFB1D && u <= 0xFDFF) || (u >= 0xFE70 && u <= 0xFEFE)) return true;
    if (u <= 0x7A ? (u | 0x20) >= 0x61 : (u >= 0xC0 && u < 0x2000) || u >= 0x2C00) return false;
  }
  return false;
}

void make_finish(Maker *b) {
  b->space.node = -1;
  if (!b->is_open) return;
  b->is_open = b->only_marker = b->has_text = b->ink = false;
  make_room(b, 1);
  b->units[b->length++] = 0x0A;
  b->p.span.to = b->length;
  if (!b->p.right_to_left) b->p.right_to_left = starts_from_right(b->units + b->p.span.from, b->length - b->p.span.from);
  bool rtl = b->p.right_to_left;
  // A line that hangs, in verse, a play or a list by hand, ends where the book ends it; and a column as narrow as a float's would be full of holes.
  bool ragged = b->align == CSS_LEFT && !rtl && b->p.first < 0 && !b->p.marker;
  if (ragged) b->p.hyphens = false;
  b->p.align = b->align == CSS_CENTER ? READ_CENTER : b->align == CSS_END || b->align == (rtl ? CSS_LEFT : CSS_RIGHT) ? READ_END
             : b->p.heading || b->p.pre || !b->look->justify || b->p.cell >= 0 || b->beside >= 0 || ragged ? READ_START : READ_JUSTIFIED;
  AZA_PUSH(&b->paragraphs, b->p);
}

// One more run, or more of the last where the text goes straight on.
static void run(Maker *b, int32_t node, int32_t dom, int32_t length) {
  ReadRun *last = b->runs.count ? &b->runs.items[b->runs.count - 1] : NULL;
  if (last && last->node == node && last->dom + last->length == dom && last->out + last->length == b->length) { last->length += length; return; }
  if (b->first_run[node] < 0) b->first_run[node] = (int32_t)b->runs.count;
  AZA_PUSH(&b->runs, ((ReadRun){node, dom, b->length, length}));
}

static void put_space(Maker *b) {
  if (b->space.node < 0) return;
  make_room(b, 1);
  run(b, b->space.node, b->space.dom, 1);
  set(b, b->space.style);
  b->units[b->length++] = 0x20;
  b->space.node = -1;
}

// Copies text up to where two blanks come together or it ends in one; a blank alone becomes a space. How much. The first unit is no blank.
static int32_t copy_tidy(const uint16_t *restrict from, int32_t count, uint16_t *restrict to) {
  int32_t k = 0;
#ifdef __ARM_NEON
  for (; k + 9 <= count; k += 8) {
    uint16x8_t u = vld1q_u16(from + k), v = vld1q_u16(from + k + 1), space = vdupq_n_u16(0x20), nine = vdupq_n_u16(9), four = vdupq_n_u16(4), tab = vdupq_n_u16(0x0B);
    uint16x8_t here = vorrq_u16(vceqq_u16(u, space), vbicq_u16(vcleq_u16(vsubq_u16(u, nine), four), vceqq_u16(u, tab)));
    uint16x8_t next = vorrq_u16(vceqq_u16(v, space), vbicq_u16(vcleq_u16(vsubq_u16(v, nine), four), vceqq_u16(v, tab)));
    vst1q_u16(to + k, vbslq_u16(here, space, u));
    uint64_t both = vget_lane_u64(vreinterpret_u64_u8(vshrn_n_u16(vandq_u16(here, next), 4)), 0);
    if (both) return k + (int32_t)__builtin_ctzll(both) / 8;
  }
#endif
  for (; k < count; k++) {
    bool blank = read_blank(from[k]);
    if (blank && (k + 1 == count || read_blank(from[k + 1]))) return k;
    to[k] = blank ? 0x20 : from[k];
  }
  return k;
}

static bool in_word(uint16_t u) {
  if (u < 0x80) return (u >= '0' && u <= '9') || ((u | 0x20) >= 'a' && (u | 0x20) <= 'z') || u == '\'';
  return u == 0x2019 || u == 0xAD || (u & 0xF800) == 0xD800 || aza_is_alphanumeric(u) || aza_is_mark(u);
}

// A character, or a stretch, in other letters. To be released.
static CFMutableStringRef changed(Maker *b, const uint16_t *units, int32_t count, CssWord how, int32_t lang) {
  CFMutableStringRef s = CFStringCreateMutable(NULL, 0);
  CFStringAppendCharacters(s, units, count);
  if (how == CSS_LOWERCASE) CFStringLowercase(s, locale(b, lang));
  else CFStringUppercase(s, locale(b, lang));
  return s;
}

// The `count` units that lie past the end in other letters, as `how` says; they are the book's own from `dom` on. One that becomes two (ß) has one of them for its place.
static void add_changed(Maker *b, int32_t node, int32_t dom, int32_t count, CssWord how, int32_t lang) {
  uint16_t *u = b->units + b->length;
  const char *kind = b->languages.items[lang].kind;
  uint16_t all = 0;
  for (int32_t k = 0; k < count; k++) all |= u[k];
  bool special = !strcmp(kind, "tr") || !strcmp(kind, "az") || !strcmp(kind, "lt"), dutch = !strcmp(kind, "nl");
  if (all < 0x80 && !special && how != CSS_CAPITALIZE) {
    if (how == CSS_UPPERCASE) { for (int32_t k = 0; k < count; k++) if (u[k] >= 'a' && u[k] <= 'z') u[k] ^= 0x20; }
    else for (int32_t k = 0; k < count; k++) if (u[k] >= 'A' && u[k] <= 'Z') u[k] ^= 0x20;
    run(b, node, dom, count);
    b->length += count;
    return;
  }
  if (how != CSS_CAPITALIZE) {
    CFMutableStringRef s = changed(b, u, count, how, lang);
    bool even = CFStringGetLength(s) == count;
    if (even) {
      CFStringGetCharacters(s, CFRangeMake(0, count), u);
      run(b, node, dom, count);
      b->length += count;
    }
    CFRelease(s);
    if (even) return;
  }
  // A character at a time.
  uint16_t few[64], *own = count <= 64 ? few : aza_alloc_many((size_t)count, sizeof *own);
  memcpy(own, u, (size_t)count * sizeof *own);
  CFStringRef text = CFStringCreateWithCharactersNoCopy(NULL, own, count, kCFAllocatorNull);
  bool within = b->has_text && b->length > b->p.span.from && in_word(b->units[b->length - 1]);
  for (int32_t k = 0; k < count;) {
    CFRange one = CFStringGetRangeOfComposedCharactersAtIndex(text, k);
    int32_t n = (int32_t)(one.location + one.length) - k;
    bool letter = in_word(own[k]);
    if (how != CSS_CAPITALIZE || (letter && !within)) {
      if (how == CSS_CAPITALIZE && dutch && (own[k] | 0x20) == 'i' && k + 1 < count && own[k + 1] == 'j') n = 2;
      CFMutableStringRef s = changed(b, own + k, n, how == CSS_CAPITALIZE ? CSS_UPPERCASE : how, lang);
      int32_t is = (int32_t)CFStringGetLength(s);
      // Fewer than there were would leave a place without its unit.
      if (is >= n && is <= n * 3) {
        uint16_t made[128];
        uint16_t *to = is <= 128 ? made : aza_alloc_many((size_t)is, sizeof *to);
        CFStringGetCharacters(s, CFRangeMake(0, is), to);
        make_room(b, is + count - k);
        run(b, node, dom + k, n);
        memcpy(b->units + b->length, to, (size_t)is * sizeof *to);
        b->length += is;
        if (to != made) free(to);
        CFRelease(s);
        within = letter && (within || (own[k] != '\'' && own[k] != 0x2019));
        k += n;
        continue;
      }
      CFRelease(s);
    }
    make_room(b, n + count - k);
    run(b, node, dom + k, n);
    memcpy(b->units + b->length, own + k, (size_t)n * sizeof *own);
    b->length += n;
    within = letter && (within || (own[k] != '\'' && own[k] != 0x2019));
    k += n;
  }
  CFRelease(text);
  if (own != few) free(own);
}

// Room between what the book has side by side without a space, but far from each other: its page numbers in the margin, boxes in a row.
static void keep_apart(Maker *b, Context *c) {
  uint8_t how = b->apart;
  b->apart = 0;
  if (!how || !b->is_open || !b->has_text || read_blank(b->units[b->length - 1])) return;
  if (how == 1) make_put(b, u" ", 1, c, false);
  else make_put(b, u" \u2003 ", 3, c, false);
}

// Sets a text node's units from `at` on, which isn't a blank, as far as they go without two blanks side by side. How many.
static int32_t flow(Maker *b, int32_t node, int32_t at, int32_t most, Context *c) {
  int32_t style = number(b, c);
  begin(b);
  put_space(b);
  keep_apart(b, c);
  make_room(b, most + 8);
  const uint16_t *from = b->m->units + b->m->nodes[node].start + at;
  set(b, style);
  int32_t count = copy_tidy(from, most, b->units + b->length);
  if (c->change != CSS_NONE) {
    add_changed(b, node, at, count, c->change, c->language);
  } else {
    run(b, node, at, count);
    b->length += count;
  }
  b->only_marker = false;
  b->has_text = true;
  if (!b->ink) for (int32_t k = 0; k < count && !b->ink; k++) b->ink = from[k] != 0xA0 && from[k] != 0x20;
  return count;
}

// As it is written, but for the lines' ends.
static void copy_as_is(Maker *b, int32_t node, int32_t at, int32_t count, Context *c) {
  if (!count) return;
  int32_t style = number(b, c);
  begin(b);
  put_space(b);
  keep_apart(b, c);
  make_room(b, count);
  const uint16_t *from = b->m->units + b->m->nodes[node].start + at;
  uint16_t *to = b->units + b->length;
  set(b, style);
  for (int32_t k = 0; k < count; k++) {
    uint16_t u = from[k];
    if (u < 0x20) { b->p.plain = false; u = u == '\n' ? 0x2028 : u == '\t' ? u : 0x20; }
    else if (u != 0x20 && u != 0xA0) b->ink = true;
    to[k] = u;
  }
  if (c->change != CSS_NONE) add_changed(b, node, at, count, c->change, c->language);
  else { run(b, node, at, count); b->length += count; }
  b->only_marker = false;
  b->has_text = true;
}

// Words the book's markup doesn't have. `space`: what waits is put before them.
void make_put(Maker *b, const uint16_t *units, int32_t count, Context *c, bool space) {
  if (!count) return;
  int32_t style = number(b, c);
  begin(b);
  if (space) put_space(b);
  b->space.node = -1;
  make_room(b, count);
  set(b, style);
  AZA_PUSH(&b->made_spans, ((ReadSpan){b->length, b->length + count}));
  memcpy(b->units + b->length, units, (size_t)count * sizeof *units);
  b->length += count;
  b->only_marker = false;
  b->has_text = b->ink = true;
}
static void put_text(Maker *b, const char *ascii, Context *c) {
  uint16_t units[16];
  int32_t n = 0;
  for (; ascii[n] && n < 16; n++) units[n] = (uint8_t)ascii[n];
  make_put(b, units, n, c, true);
}
void make_put_utf8(Maker *b, AzaStr text, Context *c, bool space) {
  size_t n = read_to_utf16(text, NULL);
  if (!n || n > INT32_MAX / 8) return;
  uint16_t few[64], *units = n <= 64 ? few : aza_alloc_many(n, sizeof *units);
  read_to_utf16(text, units);
  // A line's end is one where the book keeps them, and else a space.
  bool breaks = false;
  for (size_t k = 0; k < n; k++) if (units[k] < 0x20) { units[k] = units[k] == '\n' && c->space != CSS_NONE ? 0x2028 : 0x20; breaks |= units[k] == 0x2028; }
  make_put(b, units, (int32_t)n, c, space);
  if (breaks) b->p.plain = false;
  if (units != few) free(units);
}

void make_line_break(Maker *b, Context *c) {
  make_put(b, (uint16_t[]){0x2028}, 1, c, false);
  b->p.plain = b->has_text = false;
}

void make_put_picture(Maker *b, const ReadPicture *picture, ReadAsked asked, Context *c) {
  int32_t style = number(b, c);
  begin(b);
  b->space.node = b->first_letter.block = -1;
  make_room(b, 1);
  set(b, style);
  AZA_PUSH(&b->pictures, picture);
  AZA_PUSH(&b->picture_at, b->length);
  AZA_PUSH(&b->asked, asked);
  aza_snap_also(b->made, picture);
  b->units[b->length++] = 0xFFFC;
  b->p.plain = b->only_marker = false;
  b->has_text = b->ink = true;
}

// ---- floats, and large first letters

void make_begin_float(Maker *b, bool right, float wide, float size, const Context *in) {
  make_finish(b);
  b->beside = (int32_t)b->floats.count;
  AZA_PUSH(&b->floats, ((ReadFloat){.paragraphs = {(int32_t)b->paragraphs.count, 0}, .wide = wide, .points = size, .right = right, .cell = make_cell(b), .box = b->box, .inset = {read_most(0, in->left), read_most(0, in->right)}}));
  b->set_aside = b->gap;
  b->gap = 0;
}

void make_end_float(Maker *b) {
  make_finish(b);
  ReadFloat *f = &b->floats.items[b->beside];
  f->at = f->paragraphs.to = (int32_t)b->paragraphs.count;
  f->from = b->length;
  f->inside = b->p.cap;
  if (f->paragraphs.from == f->paragraphs.to) b->floats.count--;
  b->beside = -1;
  b->gap = b->set_aside;
}

bool make_opens_quote(uint16_t u) {
  return u == '"' || u == '\'' || u == '(' || u == '[' || u == 0xAB || u == 0xBB || u == 0xBF || u == 0xA1 || (u >= 0x2018 && u <= 0x201F) || u == 0x2039 || u == 0x203A ||
         (u >= 0x300C && u <= 0x300F);
}

// `::first-letter`: a mark before it, the letter, and its accents. How many units of the node were set.
static int32_t put_first_letter(Maker *b, int32_t node, int32_t at, int32_t most, Context *c) {
  float size = b->first_letter.size;
  b->first_letter.block = -1;
  const uint16_t *u = b->m->units + b->m->nodes[node].start + at;
  int32_t n = 0;
  while (n < most && n < 2 && make_opens_quote(u[n])) n++;
  if (n >= most || read_blank(u[n])) return 0;
  n += (u[n] & 0xFC00) == 0xD800 && n + 1 < most ? 2 : 1;
  while (n < most && n < CAP_MOST && aza_is_mark(u[n])) n++;
  Context large = *c;
  large.style = -1;
  large.text.size = size;
  if (size <= b->look->size * 1.5f || b->is_open || b->beside >= 0 || b->cell >= 0 || b->vertical) return flow(b, node, at, n, &large);
  make_begin_float(b, false, 0, 0, c);
  n = flow(b, node, at, n, &large);
  make_finish(b);
  ReadParagraph *cap = &b->paragraphs.items[b->paragraphs.count - 1];
  cap->cap = true;
  cap->left = cap->right = cap->first = 0;                      // its float is where the paragraph is
  make_end_float(b);
  return n;
}

static bool operates(uint16_t u) {
  if (u < 0x100) return u == '=' || u == '+' || u == '-' || u == '<' || u == '>' || u == 0xB1 || u == 0xD7 || u == 0xF7;
  return (u >= 0x2190 && u <= 0x21FF) || u == 0x2212 || u == 0x2213 || (u >= 0x2208 && u <= 0x220D) || (u >= 0x2227 && u <= 0x222A) || (u >= 0x223C && u <= 0x22A5);
}

// Mathematics: spaces between its elements mean nothing, and an operator between two things has room on either side.
static void put_token(Maker *b, int32_t node, int32_t from, int32_t to, Context *c, int32_t element) {
  const uint16_t *u = b->m->units + b->m->nodes[node].start;
  while (from < to && read_blank(u[from])) from++;
  while (from < to && read_blank(u[to - 1])) to--;
  if (from == to) return;
  bool apart = element == E_MO && to - from == 1 && operates(u[from]) && b->operand && c->text.shift == 0;
  Context own = *c;
  if (element == E_MI && to - from == 1 && !own.text.italic) { own.text.italic = true; own.style = -1; }
  if (apart) make_put(b, (uint16_t[]){0x2009}, 1, c, true);
  while (from < to) {
    while (from < to && read_blank(u[from])) { if (b->space.node < 0) { b->space.node = node; b->space.dom = from; b->space.style = number(b, &own); } from++; }
    if (from < to) from += flow(b, node, from, to - from, &own);
  }
  if (apart) make_put(b, (uint16_t[]){0x2009}, 1, c, true);
  uint16_t last = u[to - 1];
  b->operand = element != E_MO || last == ')' || last == ']' || last == '}' || last == '|' || last == '!' || last == 0x2032;
}

void make_text(Maker *b, int32_t n, Open *o) {
  const ReadNode *node = &b->m->nodes[n];
  const uint16_t *u = b->m->units + node->start;
  int32_t count = node->count, k = 0;
  Context *c = &o->c;
  if (c->math) { put_token(b, n, 0, count, c, o->element); return; }
  if (c->space == CSS_PRE) { copy_as_is(b, n, 0, count, c); return; }
  while (k < count) {
    if (!read_blank(u[k])) {
      if (b->first_letter.block >= 0 && !open_paragraph(b)) {
        int32_t did = put_first_letter(b, n, k, count - k, c);
        if (did) { k += did; continue; }
      }
      k += flow(b, n, k, count - k, c);
      continue;
    }
    if (c->space == CSS_PRE_LINE && u[k] == '\n') {
      if (b->has_text || b->is_open) { b->space.node = -1; copy_as_is(b, n, k, 1, c); b->has_text = false; }
    } else if (b->has_text && b->space.node < 0) {
      b->space.style = number(b, c);
      b->space.node = n;
      b->space.dom = k;
    }
    k++;
  }
}

// ---- readings over characters

static ReadSpan add_reading(Maker *b, int32_t n) {
  int32_t from = (int32_t)b->readings.count, hidden = -1;
  bool blank = false;
  for (int32_t k = n + 1; inside(b->m, n, k); k++) {
    const ReadNode *node = &b->m->nodes[k];
    if (hidden >= 0 && inside(b->m, hidden, k)) continue;
    hidden = read_tag_hidden(node->name) ? k : -1;
    if (!node->name) for (int32_t i = node->start; i < node->start + node->count; i++) {
      uint16_t u = b->m->units[i];
      if (read_blank(u)) { blank = (int32_t)b->readings.count > from; continue; }
      if (blank) AZA_PUSH(&b->readings, (uint16_t)0x20);
      blank = false;
      AZA_PUSH(&b->readings, u);
    }
  }
  return (ReadSpan){from, (int32_t)b->readings.count};
}

// What was set since `from` is something readings stand over: without the spaces round it, and if it's in the paragraph that is open.
void make_add_base(Maker *b, int32_t from) {
  int32_t to = b->length;
  if (b->is_open) {
    if (from < b->p.span.from) from = b->p.span.from;
    while (from < to && b->units[from] == 0x20) from++;
    while (to > from && b->units[to - 1] == 0x20) to--;
    if (b->p.marker && from < to) for (int32_t k = b->p.span.from; k < to && k < b->p.span.from + 32; k++) if (b->units[k] == '\t') { if (from <= k) from = k + 1; break; }
  } else {
    from = to;
  }
  if (from < to) AZA_PUSH(&b->bases, ((Base){{from, to}, (int32_t)b->paragraphs.count}));
}

// Characters and readings that belong together: the first to the first. One alone is for all of them, and what is left over for the last.
void make_pair(Maker *b, Ruby *r) {
  int32_t bases = (int32_t)b->bases.count - r->bases, texts = (int32_t)b->texts.count - r->texts;
  const Base *base = b->bases.items + r->bases;
  for (int32_t k = 0; bases > 0 && k < texts && b->ruby.count <= RUBY_MOST;) {
    const Reading *t = b->texts.items + r->texts + k;
    int32_t count = 1;
    while (k + count < texts && t[count].level == t->level) count++;
    int8_t said = t->under;
    bool under = said >= 0 ? said : ((t->level + r->nested) & 1) != 0;
    for (int32_t i = 0; i < count && i < bases; i++) {
      ReadSpan over = base[i].span, reading = t[i].text;
      if (count == 1 && base[bases - 1].paragraph == base[i].paragraph) over.to = base[bases - 1].span.to;
      if (i == bases - 1) reading.to = t[count - 1].text.to;
      if (reading.from < reading.to) AZA_PUSH(&b->rubies, ((ReadRuby){over, reading, under}));
    }
    k += count;
  }
  if (bases && texts) r->nested = false;
  b->bases.count = (size_t)r->bases;
  b->texts.count = (size_t)r->texts;
  r->level = 0;
}

void make_close_anonymous(Maker *b, Ruby *r) {
  if (r->anonymous >= 0 && b->length > r->anonymous) make_add_base(b, r->anonymous);
  r->anonymous = -1;
}

// A child of a <ruby> that isn't a reading: what came before it is whole if it had its readings.
void make_ruby_goes_on(Maker *b) {
  Ruby *r = &b->ruby.items[b->ruby.count - 1];
  if ((int32_t)b->texts.count > r->texts) make_pair(b, r);
  if (r->anonymous < 0) r->anonymous = b->length;
}

void make_reading(Maker *b, int32_t n, int32_t tag, const Context *c, const CssDeclared *d) {
  if (!b->ruby.count) return;
  Ruby *r = &b->ruby.items[b->ruby.count - 1];
  make_close_anonymous(b, r);
  int8_t under = has_word(d, CSS_RUBY_POSITION) ? word(d, CSS_RUBY_POSITION) == CSS_UNDER : c->under;
  if (tag != TAG_RTC) {
    AZA_PUSH(&b->texts, ((Reading){.text = add_reading(b, n), .level = r->level, .under = under}));
    return;
  }
  // A container of its own is a level of its own.
  if ((int32_t)b->texts.count > r->texts) r->level++;
  bool any = false;
  for (int32_t k = b->m->nodes[n].first; k >= 0; k = b->m->nodes[k].next) {
    if (b->m->nodes[k].name != TAG_RT) continue;
    AZA_PUSH(&b->texts, ((Reading){.text = add_reading(b, k), .level = r->level, .under = under}));
    any = true;
  }
  if (!any) AZA_PUSH(&b->texts, ((Reading){.text = add_reading(b, n), .level = r->level, .under = under}));
}

// ---- mathematics: its text in order, with what the layout would have said put into signs and raised or lowered letters

static int32_t elements_in(const ReadMarkup *m, int32_t n) {
  int32_t count = 0;
  for (int32_t k = m->nodes[n].first; k >= 0 && count < 2; k = m->nodes[k].next) count += m->nodes[k].name != 0;
  return count;
}
// Whether it needs brackets to be read as one thing: a row of several, or a fraction.
static bool is_many(const Maker *b, int32_t n) {
  const ReadMarkup *m = b->m;
  int32_t tag = m->nodes[n].name;
  static const Element single[] = {E_MFENCED, E_MSUP, E_MSUB, E_MSUBSUP};
  for (size_t k = 0; k < sizeof single / sizeof *single; k++) if (tag == b->element[single[k]]) return false;
  return tag == b->element[E_MFRAC] || elements_in(m, n) > 1;
}

static void put_raised(Maker *b, Context *c, bool up) {
  float size = c->text.size;
  c->text.shift += up ? size * 0.35f : -size * 0.15f;
  c->text.size = read_most(size * 0.75f, b->look->size * 0.5f);
  c->style = -1;
}

// What stands before a child of a mathematical element, and how the child is set. False: it isn't shown.
bool make_enter_math(Maker *b, Open *up, int32_t nth, int32_t n, int32_t tag, Open *o) {
  int32_t in = up->element;
  Context *around = &up->c;
  o->element = -1;
  for (int32_t k = 0; k <= E_MROW; k++) if (tag == b->element[k]) { o->element = k; break; }
  if (o->element == E_ANNOTATION || o->element == E_ANNOTATION_XML || o->element == E_MPHANTOM) return false;
  bool second = nth == 1, raised = false, lowered = false;
  switch (in) {
    case E_MSUP: case E_MOVER: raised = second; break;
    case E_MSUB: case E_MUNDER: lowered = second; break;
    case E_MSUBSUP: case E_MUNDEROVER: lowered = second; raised = nth == 2; break;
    case E_MROOT:
      if (second) { put_text(b, ")", around); raised = true; }
      break;
    case E_MFRAC:
      if (second) put_text(b, "/", around);
      if (is_many(b, n)) { put_text(b, "(", around); o->closes = ")"; }
      b->operand = false;
      break;
    case E_MFENCED: if (nth > 0) {
      AzaStr between = make_attribute(b, up->node, A_SEPARATORS);
      put_text(b, between.at && !between.length ? "" : ", ", around);
      b->operand = false;
    } break;
    case E_MTABLE: if (nth > 0) make_line_break(b, around); b->operand = false; break;
    case E_MTR: if (nth > 0) put_text(b, "  ", around); break;
    default: break;
  }
  if (raised || lowered) { put_raised(b, &o->c, raised); b->operand = false; }
  if (in == E_MROOT && second) put_text(b, "1/", &o->c);
  switch (o->element) {
    case E_MSQRT: make_put(b, (uint16_t[]){0x221A, '('}, 2, &o->c, true); o->closes = ")"; b->operand = false; break;
    case E_MROOT: put_text(b, "(", &o->c); b->operand = false; break;
    case E_MFENCED: {
      AzaStr first = make_attribute(b, n, A_OPEN);
      if (first.at) make_put_utf8(b, first, &o->c, true); else put_text(b, "(", &o->c);
      b->operand = false;
    } break;
    case E_MSPACE: make_put(b, (uint16_t[]){0x2009}, 1, &o->c, true); break;
    default: break;
  }
  return true;
}

void make_leave_math(Maker *b, Open *o) {
  if (o->closes) { put_text(b, o->closes, &o->c); b->operand = true; }
  if (o->element == E_MFENCED) {
    AzaStr last = make_attribute(b, o->node, A_CLOSE);
    if (last.at) make_put_utf8(b, last, &o->c, true); else put_text(b, ")", &o->c);
  }
  if (o->element != E_MO && o->element >= 0) b->operand = true;
}
