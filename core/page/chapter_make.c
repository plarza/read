// Makes a chapter's markup into text, styled by the book's sheets under the reader's choices: one walk through the nodes in the document's order, without recursion,
// into arrays that are packed into one arena at the end.
#include "chapter_making.h"

#define ATTRIBUTE(id, text) text,
static const char *const attribute_names[] = {ATTRIBUTES(ATTRIBUTE)};
#undef ATTRIBUTE
#define ELEMENT(id, text) text,
static const char *const element_names[] = {ELEMENTS(ELEMENT)};
#undef ELEMENT

AzaStr make_attribute(const Maker *b, int32_t n, Attribute which) {
  const ReadNode *node = &b->m->nodes[n];
  int32_t name = b->attribute[which];
  if (!node->name || name < 0) return AZA_NONE;
  for (int32_t k = node->start; k < node->start + node->count; k++) if (b->m->attributes[k].name == name) return b->m->attributes[k].value;
  return AZA_NONE;
}

bool make_same_word(AzaStr a, const char *word) { size_t n = strlen(word); return a.at && a.length == n && !strncasecmp(a.at, word, n); }
bool make_says(AzaStr list, const char *word) {               // one of the words in it
  for (AzaStr rest = list; rest.length;) if (make_same_word(aza_trim(aza_split(&rest, AZA_STR(" "))), word)) return true;
  return false;
}
bool make_whole_number(AzaStr s, int32_t low, int32_t high, int32_t *out) {
  int64_t n;
  if (!s.at || !aza_int(aza_trim(s), &n)) return false;
  *out = (int32_t)(n < low ? low : n > high ? high : n);
  return true;
}

// ---- lengths

static bool points(const Maker *b, CssValue v, float em, float whole, float *out) {
  if (v.kind != CSS_LENGTH) return false;
  float n = v.number;
  switch (v.unit) {
    case CSS_REM: n *= b->root; break;
    case CSS_PIXEL: n = n / 16 * b->look->size; break;
    case CSS_PERCENT: n = n / 100 * whole; break;
    default: n *= em;
  }
  *out = bounded(n, -65536, 65536);
  return true;
}
float make_points_or(const Maker *b, CssValue v, float em, float whole, float otherwise) { points(b, v, em, whole, &otherwise); return otherwise; }
static float across(const Maker *b) { return ACROSS * b->look->size; }

// Of a declared length or an attribute in pixels: a share of what it stands in, or points.
void make_how_wide(const Maker *b, CssValue v, AzaStr said, float em, float *share, float *size) {
  *share = *size = 0;
  if (v.kind == CSS_LENGTH) {
    if (v.unit == CSS_PERCENT) *share = bounded(v.number / 100, 0, 1);
    else points(b, v, em, 0, size);
  } else if (said.length) {
    bool percent = aza_ends(aza_trim(said), AZA_STR("%"));
    AzaStr digits = aza_trim(said);
    if (percent) digits.length--;
    else if (aza_ends(digits, AZA_STR("px"))) digits.length -= 2;
    double n;
    if (!aza_double(aza_trim(digits), &n) || !(n > 0)) return;
    if (percent) *share = bounded((float)n / 100, 0, 1);
    else *size = bounded((float)n, 0, 65536) / 16 * b->look->size;
  }
  if (*size < 0) *size = 0;
}

// ---- styles

static bool is_mono(AzaStr name) {
  static const AzaStr all[] = {AZA_STR("monospace"), AZA_STR("courier"), AZA_STR("courier new"), AZA_STR("menlo"), AZA_STR("monaco")};
  for (size_t k = 0; k < sizeof all / sizeof *all; k++) if (aza_same(name, all[k])) return true;
  return false;
}

static float size_of(const Maker *b, CssValue v, float parent, float otherwise) {
  float base = b->look->size;
  if (v.kind == CSS_LENGTH) return make_points_or(b, v, parent, parent, otherwise);
  if (v.kind != CSS_WORD) return otherwise;
  switch (v.word) {
    case CSS_XX_SMALL: return base * 0.6f;
    case CSS_X_SMALL: return base * 0.75f;
    case CSS_SMALL: return base * 0.89f;
    case CSS_LARGE: return base * 1.2f;
    case CSS_X_LARGE: return base * 1.5f;
    case CSS_XX_LARGE: return base * 2;
    case CSS_XXX_LARGE: return base * 3;
    case CSS_SMALLER: return parent * 0.83f;
    case CSS_LARGER: return parent * 1.2f;
    default: return base;
  }
}

static CssWord align_of(AzaStr s) {
  if (!s.length) return CSS_NONE;
  if (make_same_word(s, "center") || make_same_word(s, "middle")) return CSS_CENTER;
  return make_same_word(s, "right") ? CSS_RIGHT : make_same_word(s, "left") ? CSS_LEFT : make_same_word(s, "justify") ? CSS_JUSTIFY : CSS_NONE;
}

// What an element is, as a browser's own sheet would have it, and over that what the book's sheets say.
static void style(Maker *b, int32_t n, int32_t tag, Context *c, const CssDeclared *d) {
  const ReadTextStyle was = c->text;
  float parent = was.size, base = b->look->size;
  switch (tag) {
    case TAG_H1: c->text.size = parent * 1.5f; c->text.bold = c->heading = true; break;
    case TAG_H2: c->text.size = parent * 1.3f; c->text.bold = c->heading = true; break;
    case TAG_H3: c->text.size = parent * 1.15f; c->text.bold = c->heading = true; break;
    case TAG_H4: case TAG_H5: case TAG_H6: c->text.bold = c->heading = true; break;
    case TAG_B: case TAG_STRONG: case TAG_TH: case TAG_DT: c->text.bold = true; break;
    case TAG_I: case TAG_EM: case TAG_CITE: case TAG_VAR: case TAG_DFN: case TAG_ADDRESS: c->text.italic = true; break;
    case TAG_CODE: case TAG_TT: case TAG_KBD: case TAG_SAMP: c->text.mono = true; break;
    case TAG_PRE: c->text.mono = true; c->space = CSS_PRE; break;
    case TAG_U: case TAG_INS: c->text.underline = true; break;
    case TAG_S: case TAG_STRIKE: case TAG_DEL: c->text.strike = true; break;
    case TAG_SMALL: c->text.size = parent * 0.85f; break;
    case TAG_BIG: c->text.size = parent * 1.15f; break;
    case TAG_SUP: c->text.size = parent * 0.75f; c->text.shift += parent * 0.35f; break;
    case TAG_SUB: c->text.size = parent * 0.75f; c->text.shift -= parent * 0.15f; break;
    case TAG_CENTER: case TAG_CAPTION: c->align = CSS_CENTER; break;
    case TAG_MARK: c->text.ground = 0xFFFFF0A0; break;
    default: break;
  }
  const ReadNode *node = &b->m->nodes[n];
  if (node->count) {
    AzaStr dir = make_attribute(b, n, A_DIR), lang = make_attribute(b, n, A_LANG);
    if (dir.at) c->right_to_left = make_same_word(dir, "rtl") ? 1 : make_same_word(dir, "ltr") ? 0 : -1;
    if (lang.length) c->language = make_language(b, lang);
    if (read_tag_block(tag) || tag == TAG_TD || tag == TAG_TH) {
      CssWord align = tag == TAG_TABLE || tag == TAG_HR ? CSS_NONE : align_of(make_attribute(b, n, A_ALIGN));   // a table's says where the table stands
      if (align != CSS_NONE) c->align = align;
    }
  }

  const CssValue *is = d->is;
  c->text.size = bounded(size_of(b, is[CSS_SIZE], parent, c->text.size), base * 0.55f, base * 2.6f);
  if (has_word(d, CSS_WEIGHT)) c->text.bold = word(d, CSS_WEIGHT) == CSS_BOLD;
  if (has_word(d, CSS_STYLE)) c->text.italic = word(d, CSS_STYLE) == CSS_ITALIC;
  if (has_word(d, CSS_VARIANT)) c->text.small_caps = word(d, CSS_VARIANT) == CSS_SMALL_CAPS || word(d, CSS_VARIANT) == CSS_ALL_SMALL_CAPS;
  if (word(d, CSS_VARIANT) == CSS_ALL_SMALL_CAPS) c->change = CSS_LOWERCASE;
  if (has_word(d, CSS_TRANSFORM)) { CssWord k = word(d, CSS_TRANSFORM); c->change = k == CSS_UPPERCASE || k == CSS_LOWERCASE || k == CSS_CAPITALIZE ? k : CSS_NONE; }
  if (has_word(d, CSS_DECORATION)) {
    CssWord k = word(d, CSS_DECORATION);
    c->text.underline = k == CSS_UNDERLINE || k == CSS_BOTH || (k == CSS_OVER && b->vertical);
    c->text.strike = k == CSS_STRIKE || k == CSS_BOTH;
  }
  if (tag != TAG_TD && tag != TAG_TH) {
    CssWord k = word(d, CSS_VERTICAL);
    if (k == CSS_RAISED || k == CSS_LOWERED || k == CSS_BASELINE) {
      c->text.shift = was.shift + (k == CSS_RAISED ? parent * 0.35f : k == CSS_LOWERED ? -parent * 0.15f : 0);
      if (k != CSS_BASELINE && is[CSS_SIZE].kind == CSS_UNSET) c->text.size = parent * 0.75f;
    } else if (is[CSS_VERTICAL].kind == CSS_LENGTH) {
      c->text.shift = was.shift + bounded(make_points_or(b, is[CSS_VERTICAL], c->text.size, c->text.size, 0), -parent, parent);
    }
  }
  if (is[CSS_FAMILY].kind == CSS_FAMILIES) {
    const AzaStr *names;
    int32_t count = css_families(b->sheet, is[CSS_FAMILY].list, &names);
    c->text.family = is[CSS_FAMILY].list;
    for (int32_t k = 0; k < count && !c->text.mono; k++) c->text.mono = is_mono(names[k]);
  }
  if (is[CSS_COLOR].kind == CSS_RGB) c->text.color = is[CSS_COLOR].rgb;
  float size = c->text.size;
  c->text.letters = is[CSS_LETTERS].kind == CSS_WORD ? 0 : bounded(make_points_or(b, is[CSS_LETTERS], size, size, c->text.letters), -size / 16, size / 2);
  c->text.words = is[CSS_WORDS].kind == CSS_WORD ? 0 : bounded(make_points_or(b, is[CSS_WORDS], size, size, c->text.words), -size / 8, size * 2);
  if (has_word(d, CSS_ORIENTATION)) c->text.upright = word(d, CSS_ORIENTATION) == CSS_UPRIGHT;
  if (has_word(d, CSS_COMBINE)) c->text.combine = word(d, CSS_COMBINE) == CSS_ALL;
  if (has_word(d, CSS_EMPHASIS)) { CssWord k = word(d, CSS_EMPHASIS); c->text.emphasis = k == CSS_DOTS ? 1 : k == CSS_SESAME ? 2 : 0; }
  if (has_word(d, CSS_RUBY_POSITION)) c->under = word(d, CSS_RUBY_POSITION) == CSS_UNDER;
  if (has_word(d, CSS_ALIGN)) c->align = word(d, CSS_ALIGN);
  if (has_word(d, CSS_SPACE)) { CssWord k = word(d, CSS_SPACE); c->space = k == CSS_PRE || k == CSS_PRE_LINE ? k : CSS_NONE; }
  points(b, is[CSS_INDENT], c->text.size, across(b), &c->first);
  if (has_word(d, CSS_DIRECTION)) c->right_to_left = word(d, CSS_DIRECTION) == CSS_RTL;
  if (has_word(d, CSS_HYPHENS) && tag != TAG_BODY && tag != TAG_HTML) c->hyphens = word(d, CSS_HYPHENS) != CSS_NONE;
  if (memcmp(&c->text, &was, offsetof(ReadTextStyle, emphasis) + 1)) c->style = -1;
}

// ---- blocks

// Above, below and at the side reading starts, in ems, as a browser's own sheet has them.
static void room_of(int32_t tag, float *above, float *below, float *in) {
  *above = *below = *in = 0;
  switch (tag) {
    case TAG_P: case TAG_DL: case TAG_PRE: case TAG_FIGURE: *above = *below = 1; break;
    case TAG_BLOCKQUOTE: *above = *below = 1; *in = 1.5f; break;
    case TAG_UL: case TAG_OL: *above = *below = 1; *in = 1.6f; break;
    case TAG_DD: *in = 1.6f; break;
    case TAG_H1: case TAG_H2: case TAG_H3: *above = 0.8f; *below = 0.5f; break;
    case TAG_H4: case TAG_H5: case TAG_H6: *above = 1.2f; *below = 0.5f; break;
    case TAG_HR: *above = *below = 0.5f; break;
    default: break;
  }
}

// A bullet that has nothing after it yet waits for the block that begins in its item.
static void finish_block(Maker *b) { if (!b->only_marker) make_finish(b); }

// White is what paper is already.
static uint32_t ground_of(const CssDeclared *d) {
  CssValue v = d->is[CSS_BACKGROUND];
  return v.kind == CSS_RGB && v.rgb >> 24 && (v.rgb & 0xFFFFFF) != 0xFFFFFF ? v.rgb : 0;
}

static void start_block(Maker *b, Open *o, int32_t tag, const CssDeclared *d) {
  finish_block(b);
  o->paragraph = (int32_t)b->paragraphs.count;
  Context *c = &o->c;
#define SIDE(property, k) d->is[(property) + side(b, k)]
  float em = c->text.size, whole = across(b), base = b->look->size, above, below, in_from;
  room_of(tag, &above, &below, &in_from);
  if ((tag == TAG_UL || tag == TAG_OL) && b->open.count && b->m->nodes[b->open.items[b->block].node].name == TAG_LI) above = below = 0;
  float before = make_points_or(b, SIDE(CSS_MARGIN_TOP, 0), em, whole, above * em);
  o->below = make_points_or(b, SIDE(CSS_MARGIN_TOP, 2), em, whole, below * em);
  // The page's sides are the reader's: a book's own margin on its body (often on one side only) would push the text off the middle of the page.
  if (tag == TAG_BODY || tag == TAG_HTML) { b->gap = read_most(b->gap, bounded(before, 0, em * ROOM_MOST)); return; }
  in_from *= em;
  bool rtl = c->right_to_left == 1, both = tag == TAG_BLOCKQUOTE, list = tag == TAG_UL || tag == TAG_OL;
  float left = make_points_or(b, SIDE(CSS_MARGIN_TOP, 3), em, whole, both || (!rtl && tag == TAG_DD) ? in_from : 0);
  float right = make_points_or(b, SIDE(CSS_MARGIN_TOP, 1), em, whole, both || (rtl && tag == TAG_DD) ? in_from : 0);
  // A quarter of a page at most: more is there to hold a column of its own beside something, and it is beside it here without.
  left = SIDE(CSS_MARGIN_TOP, 3).kind == CSS_LENGTH && SIDE(CSS_MARGIN_TOP, 3).unit == CSS_PERCENT ? read_least(left, whole / 4) : left;
  right = SIDE(CSS_MARGIN_TOP, 1).kind == CSS_LENGTH && SIDE(CSS_MARGIN_TOP, 1).unit == CSS_PERCENT ? read_least(right, whole / 4) : right;
  float in[4];
  for (int32_t k = 0; k < 4; k++) in[k] = read_most(0, make_points_or(b, SIDE(CSS_PADDING_TOP, k), em, whole, list && k == (rtl ? 1 : 3) ? in_from : 0));
  // A ground or a border makes a frame: whatever has one stands off from it, at each side for itself.
  ReadFrame f = {.cell = make_cell(b), .beside = b->beside};
  float inside[4] = {in[0], in[1], in[2], in[3]};
  if (o->role == FLOW && tag != TAG_HR && !b->aside) {
    f.ground = ground_of(d);
    for (int32_t k = 0; k < 4; k++) {
      float thick = make_points_or(b, SIDE(CSS_BORDER_TOP, k), em, 0, 0);
      CssValue edge = SIDE(CSS_COLOR_TOP, k);
      if (thick > 0) { f.edges |= (uint8_t)(1 << k); f.thick[k] = bounded(thick, 0.5f, ROOM_MOST * 2); }
      if (edge.kind == CSS_RGB) f.edge[k] = edge.rgb;
    }
    for (int32_t k = 0; k < 4; k++) inside[k] = (f.ground || (f.edges & 1 << k && f.edges & 10) ? read_most(in[k], em / 2) : in[k]) + f.thick[k];
  }
  bool framed = f.ground || f.edges;
  if (framed) {
    f.over = read_least(inside[0] - f.thick[0], em * 2);
    f.under = read_least(inside[2] - f.thick[2], em * 2);
    if (o->floats) left = right = 0;
  } else {
    before = read_most(before, 0) + in[0];
    o->below = read_most(o->below, 0) + in[2];
  }
  if (o->floats) c->left = c->right = 0;
  b->gap = read_most(b->gap, bounded(before, 0, em * ROOM_MOST));
  if (framed) {
    c->left += bounded(left, -c->left, em * 8);
    c->right += bounded(right, 0, em * 6);
    f.left = c->left;
    f.right = c->right;
    left = inside[3];
    right = inside[1];
  } else {
    left += in[3];
    right += in[1];
    if (o->floats) left = right = 0;
  }
  c->left += bounded(left, -c->left, em * 8);
  c->right += bounded(right, 0, em * (rtl ? 8 : 6));
  // However deep, a phone's page has room for the words.
  if (c->left + c->right > base * SIDES_MOST) {
    c->right = read_least(c->right, base * SIDES_MOST / 2);
    c->left = read_least(c->left, base * SIDES_MOST - c->right);
  }
  if (framed) {
    f.left = read_least(f.left, c->left);
    f.right = read_least(f.right, c->right);
    f.paragraphs.from = (int32_t)b->paragraphs.count;
    o->frame = b->box = (int32_t)b->boxes.count;
    AZA_PUSH(&b->boxes, f);
  }
  // A height of its own holds the room of a block with nothing in it, or little.
  CssValue high = d->is[CSS_HEIGHT];
  if (high.kind == CSS_LENGTH && high.unit != CSS_PERCENT && o->role == FLOW) o->high = bounded(make_points_or(b, high, em, 0, 0), 0, base * ACROSS);
#undef SIDE
}

static void end_block(Maker *b, Open *o) {
  if (!b->only_marker || b->marker_block >= b->block) make_finish(b);
  float em = o->c.text.size;
  int32_t count = (int32_t)b->paragraphs.count, made = count - o->paragraph;
  if (o->frame >= 0) {
    b->boxes.items[o->frame].paragraphs.to = count;
    if (b->boxes.items[o->frame].paragraphs.from == count) b->boxes.count = (size_t)o->frame;   // empty, and so is any in it
  }
  if (o->high > 0 && made == 1 && !b->is_open) b->paragraphs.items[count - 1].high = o->high;
  if (o->high > 0 && !made) b->gap = read_most(b->gap, read_least(o->high, em * ROOM_MOST));
  if (made > 0) {
    ReadParagraph *last = &b->paragraphs.items[count - 1];
    if (o->breaks_after && last->cell < 0) last->page_after = true;
    if (o->joins_after) last->with_next = true;
    for (int32_t k = o->paragraph; o->keeps && made <= TOGETHER_MOST && k < count; k++) {
      b->paragraphs.items[k].together = true;
      if (k + 1 < count) b->paragraphs.items[k].with_next = true;
    }
  }
  b->gap = read_most(b->gap, bounded(o->below, 0, em * ROOM_MOST));
}

// ---- lists

static int32_t letters(int32_t n, bool upper, char *out) {
  char back[8];
  int32_t count = 0, k = 0;
  for (n = n < 1 ? 1 : n; n > 0 && count < 8; n = (n - 1) / 26) back[count++] = (char)((upper ? 'A' : 'a') + (n - 1) % 26);
  while (count) out[k++] = back[--count];
  return k;
}

static int32_t roman(int32_t n, bool upper, char *out) {
  static const struct { int32_t value; char text[3]; } all[] = {{1000, "m"}, {900, "cm"}, {500, "d"}, {400, "cd"}, {100, "c"}, {90, "xc"}, {50, "l"}, {40, "xl"},
                                                                {10, "x"}, {9, "ix"}, {5, "v"}, {4, "iv"}, {1, "i"}};
  int32_t k = 0;
  for (size_t i = 0; i < sizeof all / sizeof *all; i++) {
    for (; n >= all[i].value; n -= all[i].value) for (const char *s = all[i].text; *s; s++) out[k++] = upper ? (char)(*s & ~0x20) : *s;
  }
  return k;
}

static CssWord marks_of(AzaStr type) {
  if (type.length != 1) return make_same_word(type, "circle") ? CSS_CIRCLE : make_same_word(type, "square") ? CSS_SQUARE : make_same_word(type, "disc") ? CSS_BULLET : CSS_AUTO;
  switch (type.at[0]) {
    case '1': return CSS_DECIMAL;
    case 'a': return CSS_ALPHA;
    case 'A': return CSS_UPPER_ALPHA;
    case 'i': return CSS_ROMAN;
    case 'I': return CSS_UPPER_ROMAN;
    default: return CSS_AUTO;
  }
}

static void put_marker(Maker *b, int32_t n, const CssDeclared *d, const Open *list) {
  CssWord type = list ? list->marks : CSS_AUTO;
  int32_t own = list ? list->marks_text : -1, tag = list ? b->m->nodes[list->node].name : 0;
  AzaStr said = make_attribute(b, n, A_TYPE);
  if (said.at && marks_of(said) != CSS_AUTO) { type = marks_of(said); own = -1; }
  if (has_word(d, CSS_LIST_STYLE)) { type = word(d, CSS_LIST_STYLE); own = -1; }
  if (d->is[CSS_LIST_STYLE].kind == CSS_TEXT) own = d->is[CSS_LIST_STYLE].list;
  make_whole_number(make_attribute(b, n, A_VALUE), INT32_MIN / 2, INT32_MAX / 2, &b->counter);
  Context *c = &top(b)->c;
  if (own < 0 && type == CSS_NONE) { if (b->counts) b->counter += b->step; return; }
  if (b->only_marker) make_finish(b);
  uint16_t text[40];
  int32_t count = 0;
  bool bullet = type == CSS_BULLET || type == CSS_CIRCLE || type == CSS_SQUARE;
  if (own >= 0) {
    AzaStr mark = css_text(b->sheet, own);
    if (read_to_utf16(mark, NULL) <= 32) count = (int32_t)read_to_utf16(mark, text);
    while (count && read_blank(text[count - 1])) count--;
    if (b->counts) b->counter += b->step;
  } else if (!bullet && b->counts && (tag == TAG_OL || type != CSS_AUTO)) {
    int32_t is = b->counter;
    char digits[40];
    b->counter += b->step;
    if ((type == CSS_ROMAN || type == CSS_UPPER_ROMAN) && is > 0 && is < 4000) count = roman(is, type == CSS_UPPER_ROMAN, digits);
    else if ((type == CSS_ALPHA || type == CSS_UPPER_ALPHA) && is > 0) count = letters(is, type == CSS_UPPER_ALPHA, digits);
    else count = snprintf(digits, sizeof digits, "%d", is);
    digits[count++] = '.';
    for (int32_t k = 0; k < count; k++) text[k] = (uint8_t)digits[k];
  } else {
    text[count++] = type == CSS_CIRCLE ? 0x25E6 : type == CSS_SQUARE ? 0x25AA : 0x2022;
  }
  if (!count) return;
  text[count++] = '\t';
  make_put(b, text, count, c, false);
  b->has_text = b->ink = false;
  b->p.marker = b->only_marker = true;
  b->marker_block = b->block;
}

// ---- pictures

static bool blank_text(const ReadMarkup *m, int32_t n) {
  const uint16_t *u = m->units + m->nodes[n].start;
  for (int32_t k = 0; k < m->nodes[n].count; k++) if (!read_blank(u[k]) && u[k] != 0xA0) return false;
  return true;
}

// Whether a picture stands by itself: nothing before it in its block, nor after it until the block ends or another begins.
static bool is_alone(const Maker *b, int32_t n) {
  if (open_paragraph(b) && b->ink) return false;
  const ReadMarkup *m = b->m;
  for (int32_t at = n; at >= 0; at = m->nodes[at].parent) {
    for (int32_t next = m->nodes[at].next; next >= 0; next = m->nodes[next].next) {
      int32_t tag = m->nodes[next].name;
      if (!tag) { if (!blank_text(m, next)) return false; continue; }
      if (read_tag_hidden(tag) || tag == TAG_SOURCE || tag == TAG_COL || tag == b->element[E_DESC]) continue;
      if (read_tag_block(tag) && tag != TAG_MATH) return true;
      bool empty = m->nodes[next].first < 0 && (tag == TAG_A || tag == TAG_SPAN);
      if (!empty) return false;
    }
    int32_t parent = m->nodes[at].parent;
    if (parent < 0 || read_tag_block(m->nodes[parent].name) || m->nodes[parent].name == TAG_TD || m->nodes[parent].name == TAG_TH) return true;
  }
  return true;
}

static AzaStr resolved(Maker *b, AzaStr href) {
  AzaStr path = AZA_NONE, fragment;
  if (href.length) read_resolve(b->arena, aza_trim(href), b->folder, &path, &fragment);
  return path;
}

// An SVG that only wraps one picture (a cover, mostly): that picture; else -1.
static int32_t only_image(const Maker *b, int32_t svg) {
  int32_t found = -1, skipped = -1;
  for (int32_t k = svg + 1; inside(b->m, svg, k); k++) {
    int32_t tag = b->m->nodes[k].name;
    if (!tag || tag == b->element[E_G] || (skipped >= 0 && inside(b->m, skipped, k))) continue;
    if (tag == TAG_TITLE || tag == b->element[E_DESC] || tag == b->element[E_DEFS] || tag == b->element[E_METADATA]) { skipped = k; continue; }
    if (tag != TAG_IMAGE || found >= 0) return -1;
    found = k;
  }
  return found;
}

// The picture, drawing, sound or film an element is, or NULL.
static const ReadPicture *picture_of(Maker *b, int32_t n, int32_t tag, bool alone) {
  AzaStr words = make_attribute(b, n, A_ALT);
  if (tag == TAG_IMG || tag == TAG_IMAGE) {
    AzaStr source = make_attribute(b, n, A_SRC);
    if (!source.at) source = make_attribute(b, n, A_HREF);
    AzaStr path = resolved(b, source);
    return path.length ? read_picture_image(b->book, path, words, alone) : NULL;
  }
  if (tag == TAG_SVG) return read_picture_drawing(b->book, b->folder, b->m, n, alone);
  if (tag == TAG_OBJECT) {
    AzaStr path = resolved(b, make_attribute(b, n, A_DATA)), type = make_attribute(b, n, A_TYPE);
    if (!path.length || (type.at && !aza_starts(type, AZA_STR("image/")))) return NULL;
    return read_picture_image(b->book, path, words, alone);
  }
  AzaStr source = make_attribute(b, n, A_SRC);
  for (int32_t k = b->m->nodes[n].first; k >= 0 && !source.length; k = b->m->nodes[k].next) if (b->m->nodes[k].name == TAG_SOURCE) source = make_attribute(b, k, A_SRC);
  AzaStr path = resolved(b, source);
  return path.length ? read_picture_media(b->book, path, resolved(b, make_attribute(b, n, A_POSTER)), tag == TAG_VIDEO, alone) : NULL;
}

static ReadAsked asked_of(const Maker *b, int32_t n, const CssDeclared *d, float em) {
  ReadAsked a = {0};
  float share, wide, high, most_share, most;
  make_how_wide(b, d->is[CSS_WIDTH], has_word(d, CSS_WIDTH) ? AZA_NONE : make_attribute(b, n, A_WIDTH), em, &a.share, &a.wide);
  make_how_wide(b, d->is[CSS_HEIGHT], has_word(d, CSS_HEIGHT) ? AZA_NONE : make_attribute(b, n, A_HEIGHT), em, &share, &a.high);
  make_how_wide(b, d->is[CSS_MAX_WIDTH], AZA_NONE, em, &most_share, &most);
  make_how_wide(b, d->is[CSS_MAX_HEIGHT], AZA_NONE, em, &share, &high);
  if (most_share > 0 && a.share > most_share) a.share = most_share;
  wide = a.wide;
  if (most > 0 && wide > most) { a.wide = most; if (a.high > 0) a.high *= most / wide; }
  if (high > 0 && a.high > high) { if (a.wide > 0) a.wide *= high / a.high; a.high = high; }
  return a;
}

// ---- links and notes

static void add_link(Maker *b, int32_t n, AzaStr href, bool marked) {
  ReadLink l = {0};
  href = aza_trim(href);
  static const char *const outside[] = {"http:", "https:", "mailto:"};
  for (size_t k = 0; k < 3; k++) if (href.length >= strlen(outside[k]) && !strncasecmp(href.at, outside[k], strlen(outside[k]))) l.outside = aza_put_str(b->arena, href);
  if (!l.outside.at) {
    read_resolve(b->arena, href, b->folder, &l.path, &l.fragment);
    if (!l.path.length) l.path = b->made->path;
  }
  AZA_PUSH(&b->links, l);
  AZA_PUSH(&b->linked, ((typeof(*b->linked.items)){n, marked}));
}

static int by_number(const void *a, const void *b) { int32_t x = *(const int32_t *)a, y = *(const int32_t *)b; return (x > y) - (x < y); }

// Whether a link in this part leads to an ID in there. The links are looked through once, when the first note asks.
static bool led_to(Maker *b, int32_t n) {
  if (!b->targets_made) {
    b->targets_made = true;
    AzaStr own = aza_from(b->made->path, b->folder.length);
    if (aza_starts(own, AZA_STR("/"))) own = aza_from(own, 1);
    for (int32_t k = 0; k < b->m->count; k++) {
      if (b->m->nodes[k].name != TAG_A) continue;
      AzaStr href = aza_trim(make_attribute(b, k, A_HREF));
      ptrdiff_t hash = aza_find(href, AZA_STR("#"));
      if (hash < 0 || (hash > 0 && !aza_same(aza_upto(href, (size_t)hash), own))) continue;
      int32_t id = read_name_known(b->m->names, aza_from(href, (size_t)hash + 1));
      if (id >= 0) AZA_PUSH(&b->targets, id);
    }
    qsort(b->targets.items, b->targets.count, sizeof(int32_t), by_number);
  }
  if (!b->targets.count || n < b->unled) return false;
  int32_t k = n;
  do {
    int32_t id = b->m->nodes[k].id;
    if (id >= 0 && bsearch(&id, b->targets.items, b->targets.count, sizeof(int32_t), by_number)) return true;
  } while (inside(b->m, n, ++k));
  b->unled = k;
  return false;
}

static bool is_note(const Maker *b, int32_t n) {
  AzaStr type = make_attribute(b, n, A_TYPE), role = make_attribute(b, n, A_ROLE);
  return make_says(type, "footnote") || make_says(type, "endnote") || make_says(type, "rearnote") || make_says(role, "doc-footnote") || make_says(role, "doc-endnote");
}

// ---- the walk

static Role role_of(int32_t tag, const CssDeclared *d, Role around) {
  Role role = FLOW;
  if (has_word(d, CSS_DISPLAY)) {
    switch (word(d, CSS_DISPLAY)) {
      case CSS_TABLE: return TABLE;
      case CSS_TABLE_PART: role = PART; break;
      case CSS_TABLE_ROW: role = ROW; break;
      case CSS_TABLE_CELL: role = CELL; break;
      case CSS_TABLE_CAPTION: role = CAPTION; break;
      default: return FLOW;
    }
  } else {
    switch (tag) {
      case TAG_TABLE: return TABLE;
      case TAG_THEAD: case TAG_TBODY: case TAG_TFOOT: case TAG_COLGROUP: role = PART; break;
      case TAG_TR: role = ROW; break;
      case TAG_TD: case TAG_TH: role = CELL; break;
      case TAG_CAPTION: role = CAPTION; break;
      default: return FLOW;
    }
  }
  bool fits = role == PART || role == CAPTION ? around == TABLE : role == ROW ? around == TABLE || around == PART : around != FLOW && around != CELL && around != CAPTION;
  return fits ? role : FLOW;
}

// A few letters, and nothing else: the first ones of a chapter, made large.
static bool few_letters(const ReadMarkup *m, int32_t n) {
  int32_t count = 0;
  for (int32_t k = n + 1; inside(m, n, k); k++) {
    int32_t tag = m->nodes[k].name;
    if (k - n > CAP_MOST) return false;
    if (tag == TAG_IMG || tag == TAG_SVG || tag == TAG_BR || tag == TAG_IMAGE) return false;
    if (tag) continue;
    for (int32_t i = m->nodes[k].start; i < m->nodes[k].start + m->nodes[k].count; i++) count += !read_blank(m->units[i]);
    if (count > CAP_MOST) return false;
  }
  return count > 0;
}

static void columns_of(Maker *b, int32_t n, const CssDeclared *d) {
  int32_t span = 1;
  float share, size;
  make_how_wide(b, d->is[CSS_WIDTH], make_attribute(b, n, A_WIDTH), b->look->size, &share, &size);
  make_whole_number(make_attribute(b, n, A_SPAN), 1, COLUMNS_MOST, &span);
  while (b->t.on && span-- > 0 && b->t.wides < COLUMNS_MOST) b->t.columns_wide[b->t.wides++] = share;
}

static Context first_context(const ReadLook *look) {
  return (Context){.text = {.size = look->size, .family = -1, .link = -1}, .style = -1, .align = CSS_NONE, .right_to_left = -1, .under = -1, .hyphens = true};
}

static bool is_block(int32_t tag, const CssDeclared *d, Role role) {
  if (tag == TAG_BODY) return true;
  if (!has_word(d, CSS_DISPLAY)) return read_tag_block(tag) || role != FLOW || tag == TAG_TD || tag == TAG_TH;
  CssWord display = word(d, CSS_DISPLAY);
  return display != CSS_INLINE && display != CSS_INLINE_BLOCK && display != CSS_RUBY && display != CSS_RUBY_TEXT;
}

static bool leads_to_note(const Maker *b, int32_t n) {
  return make_says(make_attribute(b, n, A_TYPE), "noteref") || make_says(make_attribute(b, n, A_ROLE), "doc-noteref");
}

// Nothing of it is shown.
static bool is_hidden(const Maker *b, int32_t n, const CssDeclared *d) {
  bool hidden = has_word(d, CSS_DISPLAY) ? word(d, CSS_DISPLAY) == CSS_NONE : b->m->nodes[n].count && make_attribute(b, n, A_HIDDEN).at;
  return hidden || word(d, CSS_VISIBILITY) == CSS_HIDDEN;
}

// What of a thing that floats a page has room for: none of what stands alone and says no size, nor of what is nearly as wide as the page.
static bool may_float(const Maker *b, int32_t n, const CssDeclared *d, bool begun) {
  int32_t tag = b->m->nodes[n].name;
  CssWord floats = word(d, CSS_FLOAT);
  if ((floats != CSS_LEFT && floats != CSS_RIGHT) || tag == TAG_HR || tag == TAG_BR) return false;
  bool picture = tag == TAG_IMG || tag == TAG_SVG || tag == TAG_IMAGE || tag == TAG_OBJECT;
  float share, size;
  make_how_wide(b, d->is[CSS_WIDTH], picture ? make_attribute(b, n, A_WIDTH) : AZA_NONE, b->look->size, &share, &size);
  return share <= 0.75f && !(picture && !begun && share <= 0 && size <= 0 && is_alone(b, n));
}

static void look_ahead(Maker *b, int32_t child);

static void enter(Maker *b, int32_t n) {
  const ReadMarkup *m = b->m;
  int32_t tag = m->nodes[n].name, nth = 0;
  Role around = FLOW;
  if (b->open.count) { Open *up = top(b); nth = up->children++; around = up->role; }
  const bool lifting = b->lifting;
  b->lifting = false;
  if (read_tag_hidden(tag)) return;
  if (!lifting && b->lifted.count && n <= b->lifted.items[b->lifted.count - 1].node) {
    size_t k;
    READ_PARTITION(k, b->lifted.count, i, b->lifted.items[i].node < n);
    if (b->lifted.items[k].node == n) {
      // It was set before the paragraph it is in: it stands beside this place.
      int32_t is = b->lifted.items[k].is;
      if (is >= 0 && b->is_open) b->floats.items[is].from = b->length;
      return;
    }
  }
  const CssDeclared *d = css_declared(b->memory, n);
  CssWord display = word(d, CSS_DISPLAY);
  bool said = has_word(d, CSS_DISPLAY);
  if (tag == TAG_RT || tag == TAG_RTC) {
    if (!(said && display == CSS_NONE)) make_reading(b, n, tag, &top(b)->c, d);
    return;
  }
  bool hidden = is_hidden(b, n, d);
  // A book that hides its notes counts on them being shown in place.
  bool note = (tag == TAG_ASIDE || hidden) && !b->aside && is_note(b, n) && led_to(b, n);
  if (hidden && !note) return;
  if (tag == TAG_COL) { columns_of(b, n, d); return; }
  if (b->open.count) {
    Open *up = top(b);
    int32_t in = m->nodes[up->node].name;
    // A choice of two: mathematics, if it's there, else what stands for it.
    if (in == b->element[E_SWITCH] && in >= 0) {
      if (up->chosen || (tag == b->element[E_CASE] && !aza_ends(make_attribute(b, n, A_NAMESPACE), AZA_STR("MathML")))) return;
      up->chosen = tag == b->element[E_CASE];
    }
  }

  Open o = {.node = n, .next = m->nodes[n].first, .c = b->open.count ? top(b)->c : first_context(b->look), .frame = -1, .box = b->box, .outer = b->block,
            .paragraph = (int32_t)b->paragraphs.count, .after = -1, .element = -1, .marks_text = -1};
  AZA_PUSH(&b->waiting, n);
  Context *c = &o.c;
  if (c->math) {
    if (!make_enter_math(b, top(b), nth, n, tag, &o)) { b->waiting.count--; return; }
  }
  style(b, n, tag, c, d);
  o.role = role_of(tag, d, around);
  o.block = is_block(tag, d, o.role);

  bool alone = false;
  const ReadPicture *picture = NULL;
  switch (tag) {
    case TAG_SVG: {
      int32_t image = only_image(b, n);
      if (image >= 0) {
        o.next = image;
        o.single = true;
        o.block = false;
        break;
      }
    } [[fallthrough]];
    case TAG_IMG: case TAG_IMAGE: case TAG_OBJECT: case TAG_AUDIO: case TAG_VIDEO:
      alone = !lifting && (is_alone(b, n) || (said && display == CSS_BLOCK));
      picture = picture_of(b, n, tag, alone);
      if (picture || tag == TAG_IMG || tag == TAG_IMAGE || tag == TAG_SVG) { o.next = -1; o.block = picture && alone; }
      break;
    case TAG_HR: o.block = alone = true; o.next = -1; picture = read_picture_rule(); break;
    case TAG_BR: o.next = -1; o.block = false; break;
    case TAG_MATH:
      c->math = true;
      b->operand = false;
      o.block = said ? o.block : make_same_word(make_attribute(b, n, A_DISPLAY), "block") || is_alone(b, n);
      break;
    default: break;
  }

  if (!b->open.count) o.block = true;                           // a page without a body has its first element for one
  if (lifting && !note) {
    CssWord floats = word(d, CSS_FLOAT);
    float share, size, usual = b->open.count ? top(b)->c.text.size : b->look->size;
    make_how_wide(b, d->is[CSS_WIDTH], picture ? make_attribute(b, n, A_WIDTH) : AZA_NONE, c->text.size, &share, &size);
    o.floats = true;
    // A few letters much larger than the text are its first ones; smaller ones are the number of a line or a verse.
    o.cap = !o.block && !picture && (c->right_to_left == 1 ? floats == CSS_RIGHT : floats == CSS_LEFT) && few_letters(m, n);
    if (o.cap) {
      float large = bounded(size_of(b, d->is[CSS_SIZE], usual, c->text.size), b->look->size * 0.55f, b->look->size * CAP_MOST);
      if ((o.cap = large > usual * 1.25f)) {
        c->text.size = large;
        c->style = -1;
      }
    }
    make_begin_float(b, floats == CSS_RIGHT, o.cap ? 0 : share, o.cap ? 0 : size, c);
    o.paragraph = (int32_t)b->paragraphs.count;
    o.block = true;
    c->first = 0;
    c->left = c->right = 0;
  }
  if (note) {
    make_finish(b);
    b->set_aside = b->gap;
    b->page_aside = b->page;
    b->gap = 0;
    b->page = false;
    b->aside = o.aside = o.block = true;
    c->left = c->right = c->first = 0;
  }
  if (has_word(d, CSS_CLEAR)) { CssWord k = word(d, CSS_CLEAR); if (o.block) b->clear |= k == CSS_LEFT ? 1 : k == CSS_RIGHT ? 2 : k == CSS_BOTH ? 3 : 0; }

  if (o.block) {
    bool cell = o.role == CELL;
    if (cell) {
      Open *up = top(b);
      // A cell without a row makes one.
      if (up->role != ROW && !up->row_made) { up->row_made = true; if (b->t.on) make_begin_row(b); }
      if (d->is[CSS_BACKGROUND].kind == CSS_RGB) c->ground = ground_of(d);
      make_begin_cell(b, n, tag, c, d);
      if (b->cell >= 0) c->ground = 0;
      o.paragraph = (int32_t)b->paragraphs.count;
    } else {
      if (!o.cap) start_block(b, &o, tag, d);
      if ((o.role == PART || o.role == ROW) && top(b)->row_made) {
        top(b)->row_made = false;
        if (b->t.on) make_end_row(b);
      }
      if (o.role == TABLE || o.role == PART || o.role == ROW) {
        if (d->is[CSS_BACKGROUND].kind == CSS_RGB) c->ground = ground_of(d);
        if (o.role == TABLE) {
          c->first = 0;
          make_finish(b);
          if (!make_begin_table(b, n, c, d)) o.role = FLOW;     // blocks, as its rows and cells are then
        }
        else if (b->t.on && o.role == PART && tag != TAG_COLGROUP) make_begin_group(b, tag == TAG_THEAD);
        else if (b->t.on && o.role == ROW) make_begin_row(b);
      }
      if (o.role == CAPTION && b->t.on) b->t.told = true;
    }
    if (c->heading && b->t.on && b->cell >= 0) b->t.headed = true;
    // Pages.
    CssWord before = word(d, CSS_BREAK_BEFORE), after = word(d, CSS_BREAK_AFTER);
    if (!note && before == CSS_ALWAYS && make_cell(b) < 0 && b->beside < 0) b->page = true;
    if (before == CSS_AVOID && !b->is_open && b->paragraphs.count) b->paragraphs.items[b->paragraphs.count - 1].with_next = true;
    o.breaks_after = after == CSS_ALWAYS;
    o.joins_after = after == CSS_AVOID || o.role == CAPTION;
    o.keeps = !b->keeps && (word(d, CSS_BREAK_INSIDE) == CSS_AVOID || tag == TAG_FIGURE);
    if (o.keeps) b->keeps++;
    CssValue large = d->is[CSS_FIRST_LETTER];
    if (large.kind != CSS_UNSET) {
      float size = large.kind == CSS_LENGTH && large.unit == CSS_NUMBER ? large.number * b->look->leading * c->text.size : size_of(b, large, c->text.size, c->text.size);
      b->first_letter.block = (int32_t)b->open.count;
      b->first_letter.size = bounded(size, b->look->size * 0.55f, b->look->size * CAP_MOST);
    }
  } else if (d->is[CSS_BACKGROUND].kind == CSS_RGB) {
    uint32_t ground = ground_of(d);
    if (ground != c->text.ground) { c->text.ground = ground; c->style = -1; }
  }
  if (picture && alone && !o.floats) c->align = CSS_CENTER;
  o.flex = display == CSS_FLEX;
  if (!o.block) {
    CssValue wide = d->is[CSS_WIDTH];
    if (b->open.count && top(b)->flex) b->apart = 2;
    o.apart = word(d, CSS_POSITION) == CSS_AWAY || (display == CSS_INLINE_BLOCK && !picture && wide.kind == CSS_LENGTH && wide.number > 0);
    if (o.apart && !b->apart) b->apart = 1;
  }

  // What a list says for its items.
  if ((o.list = (tag == TAG_OL || tag == TAG_UL) && o.block)) {
    o.counter = b->counter;
    o.step = b->counts ? b->step : 0;
    AzaStr type = make_attribute(b, n, A_TYPE);
    o.marks = type.at ? marks_of(type) : CSS_AUTO;
    if (tag == TAG_UL && o.marks == CSS_AUTO) {
      int32_t deep = 0;
      for (int32_t k = m->nodes[n].parent, looked = 0; k >= 0 && deep < 2 && looked < 16; k = m->nodes[k].parent, looked++) {
        deep += m->nodes[k].name == TAG_UL || m->nodes[k].name == TAG_OL;
      }
      o.marks = deep == 0 ? CSS_BULLET : deep == 1 ? CSS_CIRCLE : CSS_SQUARE;
    }
    b->counts = true;
    b->step = 1;
    b->counter = 1;
    if (make_attribute(b, n, A_REVERSED).at) {
      b->step = -1;
      b->counter = 0;
      for (int32_t k = m->nodes[n].first; k >= 0; k = m->nodes[k].next) b->counter += m->nodes[k].name == TAG_LI;
    }
    make_whole_number(make_attribute(b, n, A_START), INT32_MIN / 2, INT32_MAX / 2, &b->counter);
  }
  if (has_word(d, CSS_LIST_STYLE)) o.marks = word(d, CSS_LIST_STYLE);
  else if (!o.list) o.marks = CSS_AUTO;
  if (d->is[CSS_LIST_STYLE].kind == CSS_TEXT) o.marks_text = d->is[CSS_LIST_STYLE].list;

  AzaStr href = tag == TAG_A ? make_attribute(b, n, A_HREF) : AZA_NONE;
  if (href.at) {
    bool marked = leads_to_note(b, n) || (b->open.count && leads_to_note(b, top(b)->node));
    c->text.link = (int32_t)b->links.count;
    c->style = -1;
    add_link(b, n, href, marked);
  }

  // Readings: what kind of child of its <ruby> this is.
  if (b->ruby.count && b->open.count && top(b)->ruby) {
    make_ruby_goes_on(b);
    if (tag == TAG_RB) { Ruby *r = &b->ruby.items[b->ruby.count - 1]; make_close_anonymous(b, r); o.base = true; r->from = b->length; }
  }
  if (tag == TAG_RUBY || display == CSS_RUBY) {
    o.ruby = true;
    if (b->ruby.count) b->ruby.items[b->ruby.count - 1].nested = true;
    AZA_PUSH(&b->ruby, ((Ruby){.from = b->length, .bases = (int32_t)b->bases.count, .texts = (int32_t)b->texts.count, .anonymous = b->length}));
  }

  AZA_PUSH(&b->open, o);
  Open *me = top(b);
  if (o.block) b->block = (int32_t)b->open.count - 1;
  c = &me->c;

  CssDeclared kept;
  if ((tag == TAG_LI && (o.block || display == CSS_LIST_ITEM)) || (said && display == CSS_LIST_ITEM)) {
    const Open *list = NULL;
    kept = *d;
    if (o.next >= 0 && b->beside < 0) look_ahead(b, o.next);    // before its bullet
    if (b->open.count > 1) list = &b->open.items[b->open.count - 2];
    put_marker(b, n, d = &kept, list);
    me = top(b);
    c = &me->c;
  }
  // What the sheets put before and after it. A <q> has its marks, unless they say otherwise or the book has written them out.
  CssValue first = d->is[CSS_CONTENT_BEFORE], last = d->is[CSS_CONTENT_AFTER];
  if (o.next >= 0 || tag == TAG_SPAN || o.block) {
    if (first.kind == CSS_TEXT) make_put_utf8(b, css_text(b->sheet, first.list), c, true);
    if (last.kind == CSS_TEXT) me->after = last.list;
  }
  if (tag == TAG_Q && first.kind == CSS_UNSET && last.kind == CSS_UNSET) {
    int32_t inside = m->nodes[n].first;
    for (int32_t deep = 0; deep < 8 && inside >= 0 && m->nodes[inside].name; deep++) inside = m->nodes[inside].first;
    int32_t k = inside < 0 ? 0 : m->nodes[inside].start, end = inside < 0 || m->nodes[inside].name ? k : k + (m->nodes[inside].count < 256 ? m->nodes[inside].count : 256);
    while (k < end && read_blank(m->units[k])) k++;
    if (k == end || !make_opens_quote(m->units[k]) || m->units[k] == '(' || m->units[k] == '[') {
      AzaStr name = b->languages.items[c->language].name;
      if (!name.length) name = aza_str(b->look->language);
      make_put(b, make_quotation(name) + (c->quotes & 1) * 2, 1, c, true);
      me->quotes = true;
      c->quotes++;
    }
  }
  if (tag == TAG_BR) make_line_break(b, c);
  if (picture) {
    ReadAsked asked = asked_of(b, n, d, c->text.size);
    if (o.floats) asked.share = 0;   // its float is so wide
    make_put_picture(b, picture, asked, c);
  }
  else if (tag == TAG_IMG || tag == TAG_IMAGE) make_put_utf8(b, make_attribute(b, n, A_ALT), c, false);
}

static void leave(Maker *b) {
  Open *o = top(b);
  Context *c = &o->c;
  if (c->math) make_leave_math(b, o);
  if (o->quotes) {
    AzaStr name = b->languages.items[c->language].name;
    if (!name.length) name = aza_str(b->look->language);
    c->quotes--;
    make_put(b, make_quotation(name) + (c->quotes & 1) * 2 + 1, 1, c, false);
  }
  if (o->after >= 0) make_put_utf8(b, css_text(b->sheet, o->after), c, true);
  if (o->apart && !b->apart) b->apart = 1;
  if (o->ruby) {
    Ruby *r = &b->ruby.items[b->ruby.count - 1];
    make_close_anonymous(b, r);
    make_pair(b, r);
    b->ruby.count--;
  }
  if (o->base) make_add_base(b, b->ruby.items[b->ruby.count - 1].from);
  if (o->list) {
    b->counter = o->counter;
    b->counts = o->step != 0;
    b->step = o->step;
  }
  if (o->block) {
    if (o->row_made && b->t.on) make_end_row(b);
    if (o->role == CELL) make_end_cell(b, o->paragraph);
    else {
      if (o->role != FLOW) make_finish(b);
      if (o->role == ROW && b->t.on) make_end_row(b);
      if (o->role == PART && b->t.on && b->m->nodes[o->node].name != TAG_COLGROUP) make_end_group(b);
      if (o->role == TABLE) make_end_table(b);
      end_block(b, o);
    }
    if (o->keeps) b->keeps--;
    if (b->first_letter.block == b->block) b->first_letter.block = -1;
    b->block = o->outer;
    b->box = o->box;
  }
  if (o->floats) {
    if (o->cap && (int32_t)b->paragraphs.count == b->floats.items[b->beside].paragraphs.from + 1) b->paragraphs.items[b->paragraphs.count - 1].cap = true;
    b->floats.items[b->beside].below = bounded(o->below, 0, c->text.size * 2);
    make_end_float(b);
  }
  if (o->aside) {
    b->aside = false;
    b->gap = b->set_aside;
    b->page = b->page_aside;
  }
  b->ends[o->node] = b->length;
  b->open.count--;
}

// Goes on until everything that was opened since is closed.
static void go(Maker *b, size_t open) {
  while (b->open.count > open) {
    Open *o = top(b);
    int32_t child = o->next;
    if (child < 0) { leave(b); continue; }
    if (child >= b->looked && b->beside < 0 && !b->is_open) {
      look_ahead(b, child);
      o = top(b);
    }
    o->next = o->single ? -1 : b->m->nodes[child].next;
    if (b->m->nodes[child].name) { enter(b, child); continue; }
    if ((o->role == TABLE || o->role == PART || o->role == ROW) && blank_text(b->m, child)) continue;
    if (o->ruby) {
      // White space between a character and its reading is nothing.
      const Ruby *r = &b->ruby.items[b->ruby.count - 1];
      if (!blank_text(b->m, child)) make_ruby_goes_on(b);
      else if (r->anonymous < 0 || (int32_t)b->texts.count > r->texts) { make_text(b, child, o); continue; }
    }
    make_text(b, child, o);
  }
}

// What floats in the paragraph that may begin at a node is set before it, wherever in its text it is: only there does it have lines beside it.
static void look_ahead(Maker *b, int32_t child) {
  if (child < b->looked) return;
  const ReadMarkup *m = b->m;
  const Open *o = top(b);
  int32_t end = m->nodes[b->open.items[b->block].node].end, in = o->node;
  bool any = css_floats(b->memory), begun = false;
  const size_t lifted = b->lifted.count;
  if (!any && b->attribute[A_STYLE] < 0) { b->looked = m->count; return; }   // nothing floats in here
  if (b->vertical || b->aside || o->c.math || o->ruby || o->single || (b->t.on && b->cell < 0)) { b->looked = child + 1; return; }
  int32_t k = child;
  while (k < end) {
    const ReadNode *node = &m->nodes[k];
    int32_t tag = node->name;
    if (!tag) { begun |= !blank_text(m, k++); continue; }
    if (read_tag_hidden(tag) || tag == TAG_RUBY || tag == TAG_MATH || tag == b->element[E_SWITCH]) { k = node->end; continue; }
    if (!any && !(node->count && make_attribute(b, k, A_STYLE).at)) {
      if (read_tag_block(tag) || tag == TAG_TD || tag == TAG_TH) break;
      bool picture = tag == TAG_IMG || tag == TAG_SVG || tag == TAG_IMAGE;
      begun |= picture;
      k = picture ? node->end : k + 1;
      continue;
    }
    const CssDeclared *d = css_declared(b->memory, k);
    if (is_hidden(b, k, d)) { k = node->end; continue; }
    if (is_note(b, k)) break;
    if (may_float(b, k, d, begun)) {
      // As if all it is in had been opened.
      int32_t up[LOOKED_MOST], deep = 0, at = node->parent;
      for (; at >= 0 && at != in && deep < LOOKED_MOST; at = m->nodes[at].parent) up[deep++] = at;
      if (at == in) {
        size_t open = b->open.count, floats = b->floats.count;
        const Context kept = top(b)->c;
        const int32_t children = top(b)->children;
        Context c = kept;
        while (deep) { int32_t n = up[--deep]; style(b, n, m->nodes[n].name, &c, css_declared(b->memory, n)); }
        top(b)->c = c;
        const typeof(b->first_letter) letter = b->first_letter;
        const uint8_t clear = b->clear;
        b->first_letter.block = -1;
        b->lifting = true;
        enter(b, k);
        b->lifting = false;
        go(b, open);
        b->first_letter = letter;
        b->clear = clear;
        top(b)->c = kept;
        top(b)->children = children;
        AZA_PUSH(&b->lifted, ((Lifted){k, b->floats.count > floats ? (int32_t)floats : -1}));
        k = m->nodes[k].end;
        continue;
      }
    }
    if (is_block(tag, d, FLOW)) break;
    bool picture = tag == TAG_IMG || tag == TAG_SVG || tag == TAG_IMAGE;
    begun |= picture;
    k = picture ? node->end : k + 1;
  }
  for (size_t i = lifted; i < b->lifted.count; i++) if (b->lifted.items[i].is >= 0) b->floats.items[b->lifted.items[i].is].inside = begun;
  b->looked = k > child ? k : child + 1;
}

static void walk(Maker *b, int32_t root) {
  enter(b, root);
  go(b, 0);
  make_finish(b);
  for (size_t k = 0; k < b->waiting.count; k++) b->starts[b->waiting.items[k]] = b->length;
}

// ---- the end of it

static int by_base(const void *a, const void *b) {
  const ReadRuby *x = a, *y = b;
  return x->base.from != y->base.from ? (x->base.from > y->base.from) - (x->base.from < y->base.from) : (x->base.to < y->base.to) - (x->base.to > y->base.to);
}
static int by_start(void *starts, const void *a, const void *b) {
  int32_t x = *(const int32_t *)a, y = *(const int32_t *)b, p = ((const int32_t *)starts)[x], q = ((const int32_t *)starts)[y];
  return p != q ? (p > q) - (p < q) : (x > y) - (x < y);
}
static int by_id(const void *a, const void *b) {
  const ReadNamed *x = a, *y = b;
  return x->id != y->id ? (x->id > y->id) - (x->id < y->id) : (x->node > y->node) - (x->node < y->node);
}

// IDs, and the names of old books' anchors (`<a name="x">`) that no element has for its ID.
static void name_nodes(Maker *b) {
  const ReadMarkup *m = b->m;
  int32_t name = b->attribute[A_NAME];
  for (int32_t k = 0; k < m->count; k++) if (m->nodes[k].id >= 0) AZA_PUSH(&b->named, ((ReadNamed){m->nodes[k].id, k}));
  if (name >= 0) for (int32_t k = 0; k < m->count; k++) {
    if (m->nodes[k].name != TAG_A || !m->nodes[k].count) continue;
    AzaStr is = make_attribute(b, k, A_NAME);
    if (is.length) AZA_PUSH(&b->named, ((ReadNamed){read_name(m->names, is), k + m->count}));   // after every ID
  }
  qsort(b->named.items, b->named.count, sizeof(ReadNamed), by_id);
  size_t kept = 0;
  for (size_t k = 0; k < b->named.count; k++) {
    if (kept && b->named.items[kept - 1].id == b->named.items[k].id) continue;
    b->named.items[kept] = b->named.items[k];
    if (b->named.items[kept].node >= m->count) b->named.items[kept].node -= m->count;
    kept++;
  }
  b->named.count = kept;
}

#define KEEP(field, number, list) \
  do { \
    c->number = (int32_t)b->list.count; \
    if (b->list.count) { \
      void *to_ = AZA_PUTS(b->arena, typeof(*b->list.items), b->list.count); \
      memcpy(to_, b->list.items, b->list.count * sizeof *b->list.items); \
      c->field = to_; \
    } \
    free(b->list.items); \
    b->list.items = NULL; \
  } while (0)

// A few signs that stand for a note: a number, a letter, a star, brackets round them.
static bool looks_like_note(const ReadChapter *c, ReadSpan s) {
  while (s.from < s.to && read_blank(c->units[s.from])) s.from++;
  while (s.to > s.from && read_blank(c->units[s.to - 1])) s.to--;
  if (s.from == s.to || s.to - s.from > 8) return false;
  // The number of a note stands at its paragraph's start, and leads back.
  if (s.from <= c->paragraphs[read_chapter_paragraph(c, s.from)].span.from) return false;
  if (c->styles[c->styled[read_chapter_styled(c, s.from)].style].shift > 0) return true;
  uint16_t first = c->units[s.from], last = c->units[s.to - 1];
  return (first == '[' && last == ']') || (first == '(' && last == ')') || first == '*' || first == 0x2020 || first == 0x2021;
}

static void find_notes(Maker *b, const ReadChapter *c) {
  for (int32_t k = 0; k < c->link_count; k++) {
    const ReadLink *l = &c->links[k];
    bool marked = b->linked.items[k].marked, own = aza_same(l->path, b->made->path);
    if (l->outside.at || !l->fragment.length || (!marked && !looks_like_note(c, l->span))) continue;
    ReadNote note = {.link = k, .part = -1, .marked = marked};
    if (own) {
      int32_t node = read_chapter_named(c, read_name_known(c->markup->names, l->fragment));
      if (node < 0 || !read_chapter_note_at(c, node, marked, &note.paragraphs)) continue;
      int32_t here = read_chapter_paragraph(c, l->span.from);
      if (!marked && !read_chapter_leads(c, note.paragraphs, b->made->path, here)) continue;
      note.part = c->part;
    }
    AZA_PUSH(&b->notes, note);
  }
}

const ReadChapter *read_chapter(const ReadEpub *book, int32_t part, const ReadMarkup *m, const ReadSheet *sheet, const ReadLook *look) {
  if (!m || !m->count) return NULL;
  AzaArena *arena;
  ReadChapterInside *made = aza_snap_with_arena(sizeof *made, &arena);
  Maker *b = AZA_NEW(Maker);
  *b = (Maker){.book = book, .m = m, .sheet = sheet, .look = look, .made = made, .arena = arena, .memory = css_memory_new(sheet, m), .root = look->size, .style_mask = 63,
               .space = {.node = -1}, .block = -1, .box = -1, .cell = -1, .beside = -1, .first_letter = {.block = -1}};
  ReadChapter *c = &made->c;
  c->part = part;
  c->markup = aza_snap_hold(m);
  c->sheet = aza_snap_hold(sheet);
  aza_snap_also(made, m);
  aza_snap_also(made, sheet);
  made->path = part >= 0 && part < book->part_count ? aza_put_str(arena, book->parts[part].path) : AZA_STR("");
  b->folder = read_folder(made->path);
  for (int32_t k = 0; k < A_COUNT; k++) b->attribute[k] = read_name_known(m->names, aza_str(attribute_names[k]));
  for (int32_t k = 0; k < E_COUNT; k++) b->element[k] = read_name_known(m->names, aza_str(element_names[k]));
  size_t nodes = (size_t)m->count;
  b->starts = AZA_PUTS(arena, int32_t, nodes * 3);
  memset(b->starts, 0xFF, nodes * 3 * sizeof(int32_t));
  b->ends = b->starts + nodes;
  b->first_run = b->ends + nodes;
  b->style_table = aza_alloc_many(64, sizeof(int32_t));
  memset(b->style_table, 0xFF, 64 * sizeof(int32_t));
  AZA_PUSH(&b->languages, ((Language){.name = AZA_NONE}));
  snprintf(b->languages.items[0].kind, 3, "%.2s", look->language);
  make_room(b, m->length + 64);

  // The body, with what its <html> hands down to it.
  int32_t root = -1;
  for (int32_t k = 0; k < m->count && root < 0; k++) if (m->nodes[k].name == TAG_BODY) root = k;
  CssWord way = CSS_NONE;
  for (int32_t n = root < 0 ? 0 : root; n >= 0 && !(way == CSS_VERTICAL_RL || way == CSS_VERTICAL_LR); n = m->nodes[n].parent) way = word(css_declared(b->memory, n), CSS_WRITING);
  if (root >= 0 && !(way == CSS_VERTICAL_RL || way == CSS_VERTICAL_LR)) {
    // Many books say it on the one element that holds the page.
    int32_t only = -1, count = 0;
    for (int32_t k = m->nodes[root].first; k >= 0 && count < 2; k = m->nodes[k].next) if (m->nodes[k].name) { only = k; count++; }
    if (count == 1) way = word(css_declared(b->memory, only), CSS_WRITING);
  }
  b->from_left = c->from_left = way == CSS_VERTICAL_LR;
  b->vertical = c->vertical = way == CSS_VERTICAL_RL || way == CSS_VERTICAL_LR;
  if (root > 0) {
    Open html = {.node = 0, .next = -1, .c = first_context(look), .frame = -1, .box = -1, .outer = -1, .after = -1, .element = -1, .marks_text = -1, .block = true};
    style(b, 0, m->nodes[0].name, &html.c, css_declared(b->memory, 0));
    b->root = html.c.text.size;
    AZA_PUSH(&b->open, html);
    b->block = 0;
  }
  walk(b, root < 0 ? 0 : root);
  make_place(b);
  if (root > 0) b->ends[0] = -1;   // it isn't shown: its body is

  if (b->rubies.count > 1) qsort(b->rubies.items, b->rubies.count, sizeof(ReadRuby), by_base);
  for (size_t k = 0; k < b->links.count; k++) {
    int32_t n = b->linked.items[k].node;
    int32_t from = b->starts[n] < 0 ? b->length : b->starts[n];
    b->links.items[k].span = (ReadSpan){from, b->ends[n] > from ? b->ends[n] : from};
  }
  name_nodes(b);
  uint16_t *units = AZA_PUTS(arena, uint16_t, (size_t)b->length + 1);
  memcpy(units, b->units, (size_t)b->length * sizeof *units);
  free(b->units);
  c->units = units;
  c->length = b->length;
  c->starts = b->starts;
  c->ends = b->ends;
  c->first_run = b->first_run;
  KEEP(styles, style_count, styles);
  KEEP(styled, styled_count, styled);
  KEEP(paragraphs, paragraph_count, paragraphs);
  KEEP(runs, run_count, runs);
  KEEP(picture_at, picture_count, picture_at);
  KEEP(asked, picture_count, asked);
  KEEP(pictures, picture_count, pictures);
  KEEP(links, link_count, links);
  KEEP(cells, cell_count, cells);
  KEEP(tables, table_count, tables);
  KEEP(boxes, box_count, boxes);
  KEEP(floats, float_count, floats);
  KEEP(rubies, ruby_count, rubies);
  KEEP(made, made_count, made_spans);
  if (b->readings.count) { uint16_t *to = AZA_PUTS(arena, uint16_t, b->readings.count); memcpy(to, b->readings.items, b->readings.count * sizeof *to); c->readings = to; }
  made->named_count = (int32_t)b->named.count;
  if (b->named.count) { ReadNamed *to = AZA_PUTS(arena, ReadNamed, b->named.count); memcpy(to, b->named.items, b->named.count * sizeof *to); made->named = to; }
  int32_t *begun = AZA_PUTS(arena, int32_t, nodes), count = 0;
  for (int32_t k = 0; k < m->count; k++) if (c->starts[k] >= 0) begun[count++] = k;
  if (b->lifted.count) qsort_r(begun, (size_t)count, sizeof *begun, (void *)c->starts, by_start);
  made->begun = begun;
  made->begun_count = count;
  find_notes(b, c);
  KEEP(notes, note_count, notes);

  css_memory_free(b->memory);
  for (size_t k = 0; k < b->languages.count; k++) if (b->languages.items[k].locale) CFRelease(b->languages.items[k].locale);
  free(b->readings.items);
  free(b->linked.items);
  free(b->named.items);
  free(b->open.items);
  free(b->waiting.items);
  free(b->ruby.items);
  free(b->bases.items);
  free(b->texts.items);
  free(b->languages.items);
  free(b->targets.items);
  free(b->style_table);
  free(b->placed.items);
  free(b->around.items);
  free(b->lifted.items);
  free(b);
  return c;
}
