// What is selected on a page, and the five colours it can be marked in. The system selects (its handles, its loupe, a mouse's double click); it is told where the words are.
#include "reader_inside.h"

static struct { const ReadLeaf *leaf; ReadSpan span; bool done; char id[64]; } mark;   // held; id: a highlight that was touched, or "": words that are selected
static const ReadLeaf *text;                                   // the one that is said, held
static Stands said;                                            // and where it was then
static Vec2 near = {-1, -1};
static Spring in;
static Rect at;                                                // where the colours stand, and the words they are for
static Rect words;

bool marks_shown(void) { return mark.leaf; }
static bool touched(void) { return mark.leaf && *mark.id; }
static void put(const ReadLeaf *l, ReadSpan span, const char *id, bool done) {
  if (l) aza_snap_hold(l);
  if (mark.leaf) aza_snap_drop(mark.leaf);
  bool other = l && (!mark.leaf || !done != !mark.done || strcmp(mark.id, id));
  mark = (typeof(mark)){.leaf = l, .span = span, .done = done};
  az_copy_text(mark.id, sizeof mark.id, id);
  if (other && done) in = (Spring){.5f, 1, 0};
}
void marking_end(void) {
  bool selected = mark.leaf && !*mark.id;
  if (mark.leaf) put(NULL, (ReadSpan){}, "", false);
  if (selected) az_words_select(-1, -1);
}
void marking_forget(void) {
  marking_end();
  if (text) aza_snap_drop(text);
  text = NULL;
  in = (Spring){};
}
void marking_near(float x, float y) { near = (Vec2){x, y}; }

// ---- the words on the page, for the system

static bool stands_now(const ReadLeaf *l, Stands *out) {
  Stands all[8];
  for (int i = 0, n = stands(all, 8); i < n; i++)
    if (all[i].leaf == l) return *out = all[i], true;
  return false;
}
static int nearest(float x, float y) {
  Vec2 p = on_leaf(&said, x, y);
  return text ? text->way->nearest(text, p.x, p.y) : 0;
}
static int boxes(int from, int to, Rect *out, int most) {
  ReadBox some[256];
  if (!text) return 0;
  int n = text->way->boxes(text, (ReadSpan){from, to}, some, most < 256 ? most : 256);
  for (int i = 0; i < n; i++) out[i] = off_leaf(&said, some[i]);
  return n;
}
static Rect caret(int unit) { return text ? off_leaf(&said, text->way->caret(text, unit)) : (Rect){}; }
static bool from_right(int unit) { return text && text->way->from_right(text, unit); }
static void selected(int from, int to, bool done) {
  if (from == to || !text) {
    if (mark.leaf && !*mark.id) put(NULL, (ReadSpan){}, "", false);
    return;
  }
  if (!on.wide) reader_controls(false);                        // the colours stand beside the words on a page of its own size
  put(text, (ReadSpan){from, to}, "", done);
  if (done) az_felt(AZ_TICK);
}
static char *copied(int from, int to) {
  AzaBuf out = {};
  if (text) text->way->copied(text, (ReadSpan){from, to}, &out);
  return out.at;
}
static void translate(void) { marking_act((AzHot){.what = H_TRANSLATE}); }
ReadSpan marking_seen(const Stands *s, int32_t length) {
  const ReadLeaf *l = s->leaf;
  if (!here.now.scroll) return (ReadSpan){l->span.from, l->span.to < length ? l->span.to : length};
  float top = maxf(s->y, here.page.y), foot = minf(s->y + l->h * s->scale, here.page.y + here.page.h);
  Vec2 a = on_leaf(s, 0, top), b = on_leaf(s, 0, foot);
  if (l->vertical) a.y = l->w - on_leaf(s, on.w, 0).x, b.y = l->w - on_leaf(s, 0, 0).x;
  ReadSpan seen = {l->way->at_y(l, a.y), l->way->at_y(l, b.y)};
  seen.to = length < seen.to + 256 ? length : seen.to + 256;   // the line it ends in, too
  return seen;
}
void marking_say(void) {
  bool can = here.r && reader_in() == 1 && !note_open() && !picture_open() && (on.wide ? here.scale == 1 : here.controls.at < .002f) && (!here.now.scroll || !scroll_moves() || mark.leaf);
  Stands all[8], best = {};
  int n = can ? stands(all, 8) : 0;
  Vec2 to = on.wide && on.px >= 0 ? (Vec2){on.px, on.py} : near;
  float most = 0;
  for (int i = 0; i < n; i++) {                                // where words are selected already; else under the finger; else what there is most of
    const ReadLeaf *l = all[i].leaf;
    float top = maxf(all[i].y, 0), high = minf(all[i].y + l->h * all[i].scale, on.h) - top;
    bool under = to.x >= all[i].x && to.x < all[i].x + l->w * all[i].scale && to.y >= top && to.y < top + high;
    if (mark.leaf && !*mark.id ? l == mark.leaf : under) high = 1e9f;
    if (high > most) most = high, best = all[i];
  }
  if (best.leaf != text) {
    if (text) aza_snap_drop(text);
    text = best.leaf ? aza_snap_hold(best.leaf) : NULL;
  }
  said = best;
  const ReadLeaf *l = text;
  int32_t length = 0;
  const uint16_t *units = l && words_known(l) ? read_leaf_text(l, &length) : NULL;
  if (!units || !length) return az_words(NULL);
  Rect r = {maxf(said.x, 0), maxf(said.y, here.page.y), l->w * said.scale, l->h * said.scale};
  r.w = minf(said.x + l->w * said.scale, on.w) - r.x, r.h = minf(said.y + l->h * said.scale, here.page.y + here.page.h) - r.y;
  ReadSpan seen = marking_seen(&said, length);
  az_words(&(AzWords){.is = (uint64_t)(uintptr_t)l, .r = r, .units = units, .length = length, .from = seen.from, .to = seen.to, .nearest = nearest, .boxes = boxes, .caret = caret,
                      .from_right = from_right, .selected = selected, .copied = copied, .translate = translate, .upright = l->vertical});
}

bool marking_selects(const ReadLeaf *l, ReadMark *out) {
  if (!on.wide || mark.leaf != l || *mark.id) return false;
  Color c = az_words_color();
  *out = (ReadMark){mark.span, (uint32_t)lroundf(c.r * 255) << 16 | (uint32_t)lroundf(c.g * 255) << 8 | (uint32_t)lroundf(c.b * 255), c.a, -1};
  return true;
}

// ---- a highlight that is touched

bool marking_tap(const Stands *s, float x, float y) {
  ReadMark all[256];
  bool on_it = false;
  Vec2 p = on_leaf(s, x, y);
  int32_t unit = s->leaf->way->under(s->leaf, p.x, p.y, &on_it);
  if (unit < 0 || !on_it) return false;
  for (int32_t i = read_marks_on(here.r, s->leaf, all, 256); i--;) {
    const char *id = read_mark_id(here.r, all[i].mark);
    if (!id || !read_span_has(all[i].span, unit)) continue;
    put(s->leaf, all[i].span, id, true);
    az_felt(AZ_TICK);
    return true;
  }
  return false;
}
static int tint_now(void) {                                    // of the one that was touched; -1: it was taken away meanwhile
  const ReadBook *b = shelves && here.r ? read_book(shelves, read_open_id(here.r)) : NULL;
  for (int32_t i = 0; b && i < b->highlight_count; i++)
    if (!strcmp(b->highlights[i].id, mark.id)) return (int)b->highlights[i].tint;
  return -1;
}

// ---- the colours

typedef struct { const char *name; int what; } Does;
static const Does WORDS[] = {{"Copy", H_COPY}, {"Look Up", H_LOOK_UP}, {"Translate", H_TRANSLATE}, {"Share", H_SHARE}}, MARKED[] = {{"Copy", H_COPY}, {"Look Up", H_LOOK_UP}, {"Share", H_SHARE}, {"Remove", H_MARK_OUT}};
static TextStyle does(Color c) { return (TextStyle){.size = 14.5f, .weight = 560, .color = c}; }
static const float DOT = 42, ROW = 48;

static float does_wide(const Does *all) {
  float w = 0;
  for (int i = 0; i < 4; i++) w += az_text_width(all[i].name, does(WHITE)) + 24;
  return w;
}
static Rect size_of(const Does *all) {
  float actions = does_wide(all), colors = DOT * READ_TINTS;
  return on.wide ? (Rect){0, 0, colors + actions + 25, ROW} : (Rect){0, 0, maxf(colors, actions) + 16, ROW * 2 - 2};
}
static void colors_draw(const Does *all, bool live) {
  int now = touched() ? tint_now() : -1;
  float side = on.wide ? DOT : (at.w - 16) / READ_TINTS, y = at.y + ROW / 2 + (on.wide ? 0 : 1);
  for (int i = 0; i < READ_TINTS; i++) {
    float x = at.x + 8 + side * ((float)i + .5f), r = 12.5f * (1 - .14f * az_sprung(H_TINT, i));
    Color c = tints[i], up = {mixf(c.r, 1, .14f), mixf(c.g, 1, .14f), mixf(c.b, 1, .14f), 1};
    Rect hot = {x - side / 2, at.y, side, ROW};
    if (az_over(hot)) az_fill((Rect){x - 18, y - 18, 36, 36}, 18, ink(.07f));
    if (i == now) az_stroke((Rect){x - r - 4, y - r - 4, r * 2 + 8, r * 2 + 8}, r + 4, 2, ink(.9f));
    az_gradient((Rect){x - r, y - r, r * 2, r * 2}, r, up, c, 0, 1);
    az_stroke((Rect){x - r, y - r, r * 2, r * 2}, r, .5f, fade(WHITE, .35f));
    if (live) az_hot(hot, H_TINT, i, touched() ? tint_names[i] : kept_format("Highlight %s", tint_names[i]));
  }
  float x = at.x + 8, top = at.y, spare = 0;
  if (on.wide) {
    x += DOT * READ_TINTS + 9;
    az_fill((Rect){x - 5, at.y + 13, 1, ROW - 26}, 0, ink(.14f));
  } else {
    top += ROW - 1;
    spare = (at.w - 16 - does_wide(all)) / 4;
    az_fill((Rect){at.x + 16, top, at.w - 32, .5f}, 0, ink(.16f));
  }
  for (int i = 0; i < 4; i++) {
    float w = az_text_width(all[i].name, does(WHITE)) + 24 + spare, lit;
    Rect r = {x, top, w, ROW - 1};
    lit = maxf(az_over(r) ? .07f : 0, .12f * az_press(all[i].what, 0));
    if (lit > .002f) az_fill((Rect){r.x + 2, r.y + 6, r.w - 4, r.h - 12}, 14, ink(lit));
    az_text(r.x + w / 2, r.y + r.h / 2 + 5, all[i].name, in_middle(does(all[i].what == H_MARK_OUT ? role(RED) : ink(.94f))));
    if (live) az_hot(r, all[i].what, 0, all[i].name);
    x += w;
  }
}
void grown(int card, Rect r, float fx, float fy, float k) {
  if (fabsf(k - 1) < .001f) return az_card_keep(card);
  az_card_end(card, (Rect){fx + (r.x - 40 - fx) * k, fy + (r.y - 40 - fy) * k, (r.w + 80) * k, (r.h + 80) * k}, 0, k, (Vec2){fx * (1 - k), fy * (1 - k)});   // with its shadow
}
void marking_draw(void) {
  static const Does *all = WORDS;
  bool live = mark.leaf && mark.done;
  if (live) {
    Stands s;
    if (!stands_now(mark.leaf, &s)) return;
    words = span_on_screen(&s, mark.span);
    all = touched() ? MARKED : WORDS;
    Rect big = size_of(all);
    at = beside_words(words, minf(big.w, on.w - 24), big.h);
  }
  if (in.at < .02f || at.w <= 0) return;
  float k = in.at, fx = clampf(words.x + words.w / 2, at.x + 24, at.x + at.w - 24), fy = at.y > words.y ? at.y : at.y + at.h;   // it grows out of the words
  int card = az_card_begin();
  if (live) az_hot(at, H_COLORS, 0, "");
  pane(at, on.wide ? 24 : 26, .94f);                           // nearly the paper's own colour: it lies on words, and they mustn't be read through it
  colors_draw(all, live);
  grown(card, at, fx, fy, k);
}
bool marking_step(float dt) {
  if (touched() && tint_now() < 0) marking_end();              // from another device
  in.to = mark.leaf && mark.done;
  return az_moves(&in, dt, in.to ? AZ_FEEL_MENU : AZ_FEEL_QUICK);
}

// ---- what they do

static char *its_words(void) {
  AzaBuf out = {};
  mark.leaf->way->copied(mark.leaf, mark.span, &out);
  return out.at ? out.at : NULL;
}
bool marking_copy(void) {
  char *s = mark.leaf ? its_words() : NULL;
  if (!s) return false;
  host.wish(UI_COPY, s, words);
  free(s);
  return true;
}
void marking_act(AzHot h) {
  if (!mark.leaf || !here.r) return;
  if (h.what == H_TINT && h.n >= 0 && h.n < READ_TINTS) {
    if (!touched()) read_mark_span(here.r, mark.leaf, mark.span, (ReadTint)h.n);
    else if (tint_now() != h.n) read_recolor(library, mark.id, (ReadTint)h.n);
    az_felt(AZ_TICK);
    return marking_end();
  }
  if (h.what == H_MARK_OUT) {
    read_unmark(library, mark.id);
    az_felt(AZ_TICK);
    return marking_end();
  }
  if (h.what == H_COPY) marking_copy(), az_felt(AZ_TICK);
  else {
    char *s = its_words();
    if (s) host.wish(h.what == H_SHARE ? UI_SHARE : h.what == H_LOOK_UP ? UI_LOOK_UP : UI_TRANSLATE, s, words);
    free(s);
  }
  if (h.what == H_COPY || touched()) marking_end();
}
