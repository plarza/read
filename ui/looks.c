// How a book is set: pages or a scroll, the paper, the typeface, its size, the room between lines and beside them. Whatever is touched here changes the page
// beside it at every step, in the frame it is touched in; there is nothing to confirm.
#include "panels_inside.h"

// ---- as it is now

static ReadTypography now_;
static bool known;
ReadTypography typography(void) {
  if (!known) now_ = read_typography(!on.wide), known = true;
  return now_;
}
void typography_set(ReadTypography t) {
  t.size = clampf(t.size, READ_SIZE_LEAST, READ_SIZE_MOST);
  ReadTypography was = typography();
  if (!memcmp(&was, &t, sizeof t)) return;
  now_ = t;
  read_typography_keep(&t);
  if (reading()) read_restyle(reading(), &t, on.dark);
  az_wake();
}
static float first_size(void) { return on.wide ? 19 : 18; }
void type_larger(int by) {
  ReadTypography t = typography();
  t.size = by ? roundf(t.size) + (float)by : first_size();
  typography_set(t);
}
bool type_can(int by) {
  float size = typography().size;
  return by > 0 ? size < READ_SIZE_MOST : by < 0 ? size > READ_SIZE_LEAST : size != first_size();
}

// ---- amounts that stop at a few places

typedef enum { SIZE, LEADING, MARGIN, WIDTH, AMOUNTS } Amount;
static const float leadings[] = {1.2f, 1.3f, 1.4f, 1.5f, 1.65f, 1.8f, 2}, widths[] = {16, 20, 24, 28, 34, 40, 48, 60, 0};
static const float margins_wide[] = {16, 24, 32, 48, 64, 88, 120, 160}, margins_small[] = {6, 10, 14, 20, 26, 34, 44};
static const char *const amount_names[AMOUNTS] = {"Size", "Line spacing", "Margins", "Width"};
static int steps(Amount a) { return a == SIZE ? (int)(READ_SIZE_MOST - READ_SIZE_LEAST) + 1 : a == LEADING ? 7 : a == MARGIN ? on.wide ? 8 : 7 : 9; }
static float step_at(Amount a, int i) { return a == SIZE ? READ_SIZE_LEAST + (float)i : a == LEADING ? leadings[i] : a == MARGIN ? on.wide ? margins_wide[i] : margins_small[i] : widths[i]; }
static float *field_of(ReadTypography *t, Amount a) { return a == SIZE ? &t->size : a == LEADING ? &t->leading : a == MARGIN ? &t->margin : &t->width; }
static int step_now(Amount a) {                               // the one nearest to what was kept
  ReadTypography t = typography();
  float v = *field_of(&t, a), least = 1e9f;
  int best = 0;
  if (a == WIDTH && v <= 0) return steps(a) - 1;
  for (int i = 0; i < steps(a); i++) {
    if (a == WIDTH && !widths[i]) continue;
    float d = fabsf(step_at(a, i) - v);
    if (d < least) least = d, best = i;
  }
  return best;
}
static void step_to(Amount a, int i) {
  i = i < 0 ? 0 : i >= steps(a) ? steps(a) - 1 : i;
  if (i == step_now(a)) return;
  ReadTypography t = typography();
  *field_of(&t, a) = step_at(a, i);
  typography_set(t);
  az_felt(AZ_TICK);
}
static void step_text(char out[8], Amount a, int i) {
  float v = step_at(a, i);
  if (a == LEADING) snprintf(out, 8, fabsf(v * 10 - roundf(v * 10)) > .01f ? "%.2f" : "%.1f", v);
  else if (a == WIDTH) v > 0 ? snprintf(out, 8, "%d", (int)v * 2) : snprintf(out, 8, "Full");   // about so many letters
  else snprintf(out, 8, "%d", (int)v);
}

// ---- switches

typedef enum { TWO_PAGES, JUSTIFY, HYPHENS, TURNS } Turn;
static const char *const turn_names[TURNS] = {"Two pages", "Justify text", "Hyphenate"};
static bool *switch_of(ReadTypography *t, Turn i) { return i == TWO_PAGES ? &t->spread : i == JUSTIFY ? &t->justify : &t->hyphens; }
static bool turned(Turn i) {
  ReadTypography t = typography();
  return *switch_of(&t, i);
}

// ---- what moves

static AzScroll list, strip = {.across = true};
static Spring at_layout, knobs[AMOUNTS], switches[TURNS];
static int held = -1;                                         // the slider in the hand
static float grip;                                            // how far beside the middle of its knob the finger has it
static Rect tracks[AMOUNTS];                                  // where they were drawn
static bool fresh;
static double opened;
static float ring_of(int what, int n, bool chosen) {           // it comes round what is chosen; as the panel opens it is there already
  float in = az_raised(what, n, chosen);
  return on.now - opened < .5 ? chosen : in;
}
static struct { int n; double since, next; bool repeated; } letter = {.n = -1};   // the A that is held down
static int by_keys = -1;                                      // the slider the keys have

void looks_open(void) {
  az_scroll_reset(&list);
  fresh = true;
  opened = on.now;
  held = by_keys = -1;
  at_layout.at = typography().scroll;
  for (int i = 0; i < AMOUNTS; i++) knobs[i] = (Spring){(float)step_now((Amount)i), 0, 0};
  for (int i = 0; i < TURNS; i++) switches[i] = (Spring){turned((Turn)i), 0, 0};
}
void looks_end(void) { known = false, held = by_keys = -1; }
bool looks_step(float dt) {
  bool moving = tabs_step(&at_layout, typography().scroll, dt);
  for (int i = 0; i < AMOUNTS; i++) {
    if (held == i) continue;
    knobs[i].to = (float)step_now((Amount)i);
    moving |= az_moves(knobs + i, dt, AZ_FEEL_QUICK);
  }
  for (int i = 0; i < TURNS; i++) switches[i].to = turned((Turn)i), moving |= az_moves(switches + i, dt, AZ_FEEL_QUICK);
  int n = az_pressed(H_LETTER, 0) ? 0 : az_pressed(H_LETTER, 1) ? 1 : -1;
  if (n != letter.n) letter = (typeof(letter)){.n = n, .since = on.now, .next = on.now + .5};
  if (n < 0) return moving;
  if (on.now >= letter.next) {                                // held down it goes on, eight a second
    letter.repeated = true;
    letter.next = on.now + .125;
    step_to(SIZE, step_now(SIZE) + (n ? 1 : -1));
  }
  return true;
}

// ---- how it looks

static Color hex(uint32_t c) { return RGB(c); }

// A sheet of that paper, with the shade there is towards a book's spine, and letters on it in its own ink.
static void sheet_of_paper(Rect r, const ReadPaper *p, const char *letters, float alpha, bool shaded) {
  az_fill(r, 0, fade(hex(p->page), alpha));
  if (shaded) az_gradient((Rect){r.x, r.y, r.w * .38f, r.h}, 0, fade(BLACK, (p->dark ? .20f : .085f) * alpha), fade(BLACK, 0), 1, 0);
  az_gradient((Rect){r.x, r.y, r.w, r.h}, 0, fade(WHITE, (p->dark ? .05f : 0) * alpha), fade(BLACK, (p->dark ? 0 : .035f) * alpha), .4f, 1);
  written_name(r.x + r.w / 2, r.y + r.h / 2 + 7.5f, r.w + 8, letters, typography().face, 22, fade(hex(p->ink), alpha), TEXT_CENTER);
}
static float papers(Rect r, float alpha, bool draw) {
  float gap = 10, wide = (r.w - gap * (READ_PAPERS - 1)) / READ_PAPERS, high = roundf(fminf(wide * 1.12f, 72));
  if (!draw) return high + 24;
  ReadTypography t = typography();
  for (int i = 0; i < READ_PAPERS; i++) {
    bool chosen = t.paper == (ReadPaperKind)i;
    float small = 2 * az_sprung(H_PAPER, i), x = r.x + (float)i * (wide + gap);
    float up = az_over((Rect){x, r.y, wide, high}) ? 2 : 0;    // the mouse lifts it a little
    Rect s = {x + small, r.y + small - up, wide - 2 * small, high - 2 * small};
    float ring = ring_of(H_PAPER, i, chosen);
    az_shadow((Rect){s.x, s.y + 3, s.w, s.h}, 8, 9, fade(BLACK, (on.dark ? .55f : .20f) * alpha));
    int card = az_card_begin();
    if (i == READ_AUTO) {                                     // by day and by night
      ReadPaper day = read_paper(READ_WHITE, false), night = read_paper(READ_BLACK, true);
      Rect left = {s.x, s.y, s.w / 2, s.h}, right = {s.x + s.w / 2, s.y, s.w / 2, s.h};
      sheet_of_paper(left, &day, "A", alpha, true);
      sheet_of_paper(right, &night, "a", alpha, false);
    } else {
      ReadPaper p = read_paper((ReadPaperKind)i, on.dark);
      sheet_of_paper(s, &p, "Aa", alpha, true);
    }
    az_card_end(card, s, 8, 1, (Vec2){});
    az_stroke(s, 8, 1 / on.scale, fade(role(INK), .22f * alpha));
    if (ring > .01f) az_stroke((Rect){s.x - 3.5f, s.y - 3.5f, s.w + 7, s.h + 7}, 11, 2, fade(role(INK), ring * alpha));
    TextStyle name = within(in_middle(type(on.wide ? 12 : 12.5f, chosen ? 640 : 460, chosen ? INK : QUIET)), wide + 8);
    name.color.a *= alpha;
    az_text(x + wide / 2, r.y + high + 19, read_paper_names[i], name);
    if (alpha > .5f) az_hot((Rect){x - gap / 2, r.y - 4, wide + gap, high + 30}, H_PAPER, i, kept_format("%s paper", read_paper_names[i]));
  }
  return high + 24;
}

enum { FACE_WIDE = 128 };                                     // the most a name may take: each is set once for all the places it stands in
bool looks_ready(void) {
  static int f;
  if (f < FACE_COUNT) {
    written(0, 0, FACE_WIDE, "Aa", &(Written){.face = (ReadFace)f, .size = 25, .step = 25, .lines = 1}, false);
    written(0, 0, FACE_WIDE, read_face_name((ReadFace)f), &(Written){.face = (ReadFace)f, .size = 12.5f, .step = 12.5f, .lines = 1}, false);
    f++;
  }
  return f < FACE_COUNT;
}
static void face_draw(Rect r, ReadFace f, float alpha) {      // a typeface, shown and named in itself
  bool chosen = typography().face == f;
  float in = az_press(H_FACE, (int)f), ring = ring_of(H_FACE, (int)f, chosen);
  az_fill(r, 14, fade(role(INK), ((on.dark ? .075f : .045f) + (az_over(r) ? .04f : 0) + .06f * in) * alpha));
  if (ring > .01f) az_stroke(r, 14, 2, fade(role(INK), ring * alpha));
  written_name(r.x + r.w / 2, r.y + r.h * .54f, FACE_WIDE, "Aa", f, 25, fade(role(INK), alpha), TEXT_CENTER);
  written_name(r.x + r.w / 2, r.y + r.h - 12, FACE_WIDE, read_face_name(f), f, 12.5f, fade(role(INK), (chosen ? 1 : .66f) * alpha), TEXT_CENTER);
  Rect seen = az_clipped(r);
  if (alpha > .5f && seen.h > 24 && seen.w > 24) az_hot(r, H_FACE, (int)f, read_face_name(f));
}
static float faces_strip(Rect card, float y, float alpha, bool draw) {   // on a phone one row of them, that goes on beyond its sides
  const float wide = 92, high = 78, gap = 8;                    // higher than 76: lower ones would be capsules
  if (!draw) return high;
  Rect view = {card.x, y, card.w, high};
  float whole = 32 + FACE_COUNT * (wide + gap) - gap, end = whole - card.w;
  if (fresh) strip.at = clampf(16 + (float)typography().face * (wide + gap) + wide / 2 - card.w / 2, 0, end);
  for (int f = 0; f < FACE_COUNT; f++) {
    Rect r = {card.x + 16 + (float)f * (wide + gap) - strip.at, y, wide, high};
    if (r.x > card.x - wide && r.x < card.x + card.w) face_draw(r, (ReadFace)f, alpha);
  }
  az_scroll_area(&strip, view, end);
  return high;
}
static float faces_grid(Rect r, float alpha, bool draw) {
  const float gap = 8, high = 78;
  int across = r.w > 460 ? 4 : 3, lines = (FACE_COUNT + across - 1) / across;
  float wide = (r.w - gap * (float)(across - 1)) / (float)across;
  for (int f = 0; f < FACE_COUNT && draw; f++) face_draw((Rect){r.x + (float)(f % across) * (wide + gap), r.y + (float)(f / across) * (high + gap), wide, high}, (ReadFace)f, alpha);
  return (float)lines * (high + gap) - gap;
}

enum { KNOB = 44 };
static float knob_x(Rect t, Amount a, float at) { return t.x + KNOB / 2.f + (t.w - KNOB) * at / (float)(steps(a) - 1); }
static float part_at(Rect t, Amount a, float x) { return clampf((x - t.x - KNOB / 2.f) / fmaxf(t.w - KNOB, 1), 0, 1) * (float)(steps(a) - 1); }
static void amount(Rect t, Amount a, float alpha) {           // the number is on what one moves
  tracks[a] = t;
  float y = t.y + t.h / 2, at = knobs[a].at, x = knob_x(t, a, clampf(at, 0, (float)(steps(a) - 1)));
  bool lit = held == (int)a || by_keys == (int)a || az_chosen(H_AMOUNT, a) || az_pressed(H_AMOUNT, a), near = lit || az_over(t);
  float thick = near ? 6 : 4;
  Rect line = {t.x + KNOB / 2.f - 3, y - thick / 2, t.w - KNOB + 6, thick};
  az_fill(line, thick / 2, fade(role(INK), .14f * alpha));
  az_fill((Rect){line.x, line.y, x - line.x, thick}, thick / 2, fade(role(ACCENT), .9f * alpha));
  if (steps(a) < 16)
    for (int i = 0; i < steps(a); i++) {                      // where it stops
      float px = knob_x(t, a, (float)i);
      if (px > x + 4) az_fill((Rect){px - 3, y - 3, 6, 6}, 3, fade(on.dark ? RGB(0x77777c) : RGB(0xb4b4ba), alpha));
    }
  float grown = az_raised(H_AMOUNT, a, lit), w = KNOB + 6 * grown, h = 28 + 4 * grown;
  Rect k = {x - w / 2, y - h / 2, w, h};
  az_shadow((Rect){k.x, k.y + 2, k.w, k.h}, h / 2, 6, fade(BLACK, .28f * alpha));
  az_fill(k, h / 2, fade(role(ACCENT), alpha));
  char s[8];
  step_text(s, a, (int)lroundf(clampf(at, 0, (float)(steps(a) - 1))));
  TextStyle n = numbers(in_middle(type(13.5f, 650, ON_ACCENT)));
  n.color.a *= alpha;
  az_text(x, y + 4.8f, s, n);
  if (alpha > .5f && az_clipped(t).h > 24) az_hot((Rect){t.x - 6, t.y, t.w + 12, t.h}, H_AMOUNT, a, amount_names[a]);
}
static void letter_button(Rect r, int n, float size, float alpha) {
  bool can = type_can(n ? 1 : -1);
  float in = az_press(H_LETTER, n), wide = 38;
  az_fill((Rect){r.x + r.w / 2 - wide / 2, r.y + r.h / 2 - wide / 2, wide, wide}, wide / 2, fade(role(INK), (.13f * in + (az_over(r) && can ? .07f : 0)) * alpha));
  written_name(r.x + r.w / 2, r.y + r.h / 2 + size * .36f, r.w, "A", typography().face, size, fade(role(INK), (can ? 1 : .3f) * alpha), TEXT_CENTER);
  if (alpha > .5f) az_hot(r, H_LETTER, n, n ? "Larger text" : "Smaller text");
}

static float sheet_(Rect card, float y, float alpha, bool draw) {   // all of it, from y down; gives back where it ends
  bool pdf = reading() && read_is_pdf(reading()), scroll = typography().scroll;
  float x = card.x + 16, w = card.w - 32, row = on.wide ? 42 : 50;
  Color rule = role(LINE);
  rule.a *= alpha;
  if (!pdf) {
    y += papers((Rect){x, y, w, 0}, alpha, draw) + 16;
    if (!on.roomy) y += faces_strip(card, y, alpha, draw) + 10;
    for (int a = 0; a < AMOUNTS; a++) {
      if (draw && a) {
        TextStyle s = within(type(on.wide ? 14 : 15.5f, 480, INK), 100);
        s.color.a *= alpha;
        az_text(x + 4, y + row / 2 + 5.2f, amount_names[a], s);
        amount((Rect){x + 108, y, w - 108, row}, (Amount)a, alpha);
      } else if (draw) {
        letter_button((Rect){x - 4, y, 44, row}, 0, 15, alpha);
        letter_button((Rect){x + w - 40, y, 44, row}, 1, 25, alpha);
        amount((Rect){x + 46, y, w - 92, row}, SIZE, alpha);
      }
      y += row;
    }
    y += 6;
  }
  for (int i = 0; i < TURNS; i++) {
    if (i == TWO_PAGES ? !on.roomy || scroll : pdf) continue;
    if (draw) {
      Rect r = {card.x + 8, y, card.w - 16, row};
      az_fill((Rect){x + 4, y, w - 8, 1 / on.scale}, 0, rule);
      az_ground((Rect){r.x, r.y + 2, r.w, r.h - 4}, 12, H_TURN, i, false, alpha);
      TextStyle s = within(type(on.wide ? 14 : 15.5f, 480, INK), w - 80);
      s.color.a *= alpha;
      az_text(x + 4, y + row / 2 + 5.2f, turn_names[i], s);
      az_switch(x + w - 56, y + row / 2, switches[i].at, alpha, az_pressed(H_TURN, i));
      if (alpha > .5f && az_clipped(r).h > 24) az_hot(r, H_TURN, i, turn_names[i]);   // not the sliver of one under the edge
    }
    y += row;
  }
  if (!pdf && on.roomy) {
    y += 8;
    y += faces_grid((Rect){x, y, w, 0}, alpha, draw);
  }
  return y;
}
static float above(void) { return card_head() + (on.wide ? 30 : 36) + 16; }
float looks_high(float wide) { return sheet_((Rect){0, 0, wide, 0}, above(), 1, false) + 18; }
float looks_cut(float wide, float about) {                     // about so high, and never at a row's end, where it would look as if there were no more
  float whole = looks_high(wide), row = 50, last = whole - 18 - row / 2;
  return about >= last ? whole : last - row * roundf((last - about) / row);
}
void looks_draw(Rect card, float alpha) {
  static const char *const layouts[] = {"Pages", "Scroll"};
  Rect view = {card.x, card.y + above() - 8, card.w, card.h - above() + 8};
  az_clip_soft(view, list.at);
  float end = sheet_(card, card.y + above() - list.at, alpha, true) + list.at;
  az_unclip();
  fresh = false;
  az_scroll_area(&list, view, end + (on.roomy ? 18 : fmaxf(on.foot - 8, 18)) - card.y - card.h);
  bool alone = !on.roomy && reading() && read_is_pdf(reading());   // a PDF has nothing else to choose here: they stand in the middle
  tabs((Rect){card.x + 16, card.y + (alone ? fmaxf(card_head(), (card.h - 24) / 2) : card_head()), card.w - 32, on.wide ? 30 : 36}, layouts, 2, typography().scroll, &at_layout, alpha, H_LAYOUT);
}

// ---- what is touched

void looks_act(AzHot h, float x) {
  ReadTypography t = typography();
  by_keys = -1;
  switch (h.what) {
  case H_LAYOUT: t.scroll = h.n; break;
  case H_PAPER: t.paper = (ReadPaperKind)h.n; break;
  case H_FACE: t.face = (ReadFace)h.n; break;
  case H_TURN: *switch_of(&t, (Turn)h.n) = !turned((Turn)h.n); break;
  case H_LETTER:
    if (!letter.repeated) step_to(SIZE, step_now(SIZE) + (h.n ? 1 : -1));
    letter.repeated = false;
    return;
  case H_AMOUNT: step_to((Amount)h.n, (int)lroundf(part_at(tracks[h.n], (Amount)h.n, x))); return;
  default: return;
  }
  ReadTypography was = typography();
  if (memcmp(&t, &was, sizeof t)) az_felt(AZ_TICK);
  typography_set(t);
}
static void slide(const AzHand *h) {
  Amount a = (Amount)h->on.n;
  Rect t = tracks[a];
  if (h->phase == AZ_TOUCH) {
    held = a, by_keys = -1;
    float k = knob_x(t, a, knobs[a].at);
    grip = fabsf(h->x0 - k) <= KNOB / 2.f + 6 ? h->x0 - k : 0;   // off its knob it comes to the finger
  }
  if (held != (int)a) return;
  if (h->phase != AZ_GONE) {
    knobs[a] = (Spring){part_at(t, a, h->x - grip), 0, 0};
    step_to(a, (int)lroundf(knobs[a].at));
  }
  if (h->phase >= AZ_UP) held = -1;
}
AzGrab looks_grab(const AzHand *h) {
  if (h->on.what != H_AMOUNT) return NULL;
  Amount a = (Amount)h->on.n;
  if (h->way == AZ_AT_ONCE) return on.wide || fabsf(h->x0 - knob_x(tracks[a], a, knobs[a].at)) <= KNOB / 2.f + 6 ? slide : NULL;
  return h->way == AZ_LEFTWARD || h->way == AZ_RIGHTWARD ? slide : NULL;
}

bool looks_key(int key) {
  if (key == '\t' || key == 25) return by_keys = -1, false;
  if (key != 'l' && key != 'r') return false;
  for (int i = 0; i < AMOUNTS; i++)
    if (az_chosen(H_AMOUNT, i)) by_keys = i;
  if (by_keys < 0) return false;
  step_to((Amount)by_keys, step_now((Amount)by_keys) + (key == 'r' ? 1 : -1));
  return true;
}
AzValue looks_value(int what, int n) {
  ReadTypography t = typography();
  switch (what) {
  case H_LAYOUT: return (AzValue){.kind = AZ_SWITCH, .on = n == t.scroll};
  case H_PAPER: return (AzValue){.kind = AZ_SWITCH, .on = n == (int)t.paper};
  case H_FACE: return (AzValue){.kind = AZ_SWITCH, .on = n == (int)t.face};
  case H_TURN: return (AzValue){.kind = AZ_SWITCH, .on = turned((Turn)n)};
  case H_AMOUNT: {
    AzValue v = {.kind = AZ_SLIDER};
    char s[8];
    step_text(s, (Amount)n, step_now((Amount)n));
    snprintf(v.text, sizeof v.text, "%s", s);
    return v;
  }
  default: return (AzValue){};
  }
}
void looks_nudge(int what, int n, int by) {
  if (what == H_AMOUNT) step_to((Amount)n, step_now((Amount)n) + by);
}
