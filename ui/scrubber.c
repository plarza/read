// The book as a bar of its chapters, to go anywhere in it. It moves from where one is, not to where the finger is: on the bar a page at a time; the higher the finger above it, the
// faster, up to the whole book across the bar. A touch goes to a chapter's start.
#include "reader_inside.h"

static const float PAGE = 14;                                  // points to the side for a page, on the bar
static const float LOW = 16, HIGH = 200;                       // so high above it, it begins to go faster; and is as fast as it gets
static const char *const SPEEDS[] = {"Page by page", "Chapter by chapter", "Whole book"};
static struct { bool on, moved, asked; double at; float x, y; int speed, part, page; } held;
static Spring lift;                                            // the bar and its knob, while they are held
static Rect bar;                                               // where it was drawn

bool scrubber_held(void) { return held.on; }
static bool flat(void) { return on.wide || on.h < 512; }        // all in one line: a window's, and a phone's that lies on its side
float scrubber_high(void) { return on.wide ? 36 : flat() ? 56 : 104; }
static double at_now(void) { return held.on && held.moved ? held.at : here.now.progress; }

static int parts_of(const ReadStretch **out) { return read_stretches(here.r, (int32_t)maxf(1, bar.w / 5), out); }
static float gap_of(int count) { return count > 1 ? minf(3, maxf(1, bar.w / (float)count * .25f)) : 0; }   // less, the more there are
static float usable(int count) { return maxf(bar.w - gap_of(count) * (float)(count - 1), 0); }
static float mirrored(float x) { return here.now.backwards ? 2 * bar.x + bar.w - x : x; }   // a book whose pages go from right to left goes so here too
static float x_of(double progress, int part, int count) { return mirrored(bar.x + (float)progress * usable(count) + (float)part * gap_of(count)); }
static int part_at(double progress, const ReadStretch *all, int count) {
  int k = count - 1;
  while (k > 0 && all[k].from > progress + 1e-6) k--;
  return k;
}
static int part_under(float x, const ReadStretch *all, int count) {
  int k = count - 1;
  x = mirrored(x);
  while (k > 0 && mirrored(x_of(all[k].from, k, count)) - gap_of(count) / 2 > x) k--;
  return k;
}
static const char *heading_at(double at) {
  if (!held.on || !held.moved) return here.now.heading ? here.now.heading : here.now.title;
  const ReadContent *all;
  int32_t n;
  n = read_contents(here.r, &all);
  const char *name = here.now.title;
  for (int32_t i = 0; i < n; i++)
    if (all[i].progress <= at + .0001) name = all[i].title;
  return name;
}
static bool page_at(double at, int32_t *page, int32_t *of) {
  if (held.on && held.moved) return read_page_at(here.r, at, page, of);
  return *page = here.now.page, *of = here.now.pages, true;
}
static void where(char *out, size_t size, double at) {
  int32_t page, of;
  char far[8];
  percent(far, at);
  if (page_at(at, &page, &of)) snprintf(out, size, "p %d of %d · %s", page + 1, of, far);
  else snprintf(out, size, "%s", far);
}

// ---- going

static void goes_part(int k) {
  const ReadStretch *all;
  int n = parts_of(&all);
  if (k < 0 || k >= n) return az_felt(AZ_NO);
  read_mark_return(here.r);
  if (all[k].line >= 0) read_go_line(here.r, all[k].line);
  else read_go(here.r, all[k].from);
  az_felt(AZ_TICK);
}
void scrubber_part(int by) {
  const ReadStretch *all;
  int n = parts_of(&all);
  goes_part(part_at(here.now.progress, all, n) + by);
}
static double rate(float high) {                               // how much of the book for a point to the side: smoothly from a page to all of it
  double slow = here.now.span / PAGE, fast = fmax(slow, 1 / fmax(bar.w, 1));
  return slow * pow(fast / fmax(slow, 1e-12), clampf((high - LOW) / (HIGH - LOW), 0, 1));
}
void scrubber_hand(const AzHand *h) {
  if (!here.r) return;
  if (h->phase == AZ_TOUCH) held = (typeof(held)){.on = true, .at = here.now.progress, .x = h->x, .part = -1, .page = -1};
  if (!held.on) return;
  if (!held.moved && h->phase == AZ_MOVE && hypotf(h->x - h->x0, h->y - h->y0) > 4) held.moved = true, az_felt(AZ_GRAB);
  held.y = bar.y + bar.h / 2 - h->y;
  if (held.moved && h->phase <= AZ_MOVE) {
    double by = rate(held.y), across = by * bar.w, to = fmin(fmax(held.at + (h->x - held.x) * by * (here.now.backwards ? -1 : 1), 0), 1);
    held.speed = across < here.now.span * 30 ? 0 : across < .6 ? 1 : 2;
    held.asked |= to != held.at;
    held.at = to;
  }
  held.x = h->x;
  if (h->phase < AZ_UP) return;
  bool moved = held.moved;
  double at = held.at;
  float x = h->x;
  held.on = false;
  if (moved) return read_scrubbed(here.r, at);
  if (h->phase == AZ_GONE) return;
  const ReadStretch *all;
  int n = parts_of(&all);
  goes_part(part_under(x, all, n));
}
bool scrubber_step(float dt) {
  if (held.on && held.moved && here.r) {
    if (held.asked) held.asked = false, read_scrub(here.r, held.at);   // once a frame, however many the finger sends
    const ReadStretch *all;
    int32_t page = -1, of, count = parts_of(&all), part = part_at(held.at, all, count);
    if (held.speed || !read_page_at(here.r, held.at, &page, &of)) page = -1;
    if (held.part >= 0 && part != held.part) az_felt(AZ_GRAB);
    else if (held.page >= 0 && page >= 0 && page != held.page) az_felt(AZ_TICK);
    held.part = part, held.page = page;
  }
  lift.to = !held.on ? 0 : held.moved ? 1 : .5f;                // it answers as soon as it is touched
  return az_moves(&lift, dt, lift.to ? AZ_FEEL_TOUCH : AZ_FEEL_LETS_GO);
}

// ---- seen

static void bar_draw(double at) {
  const ReadStretch *all;
  int n = parts_of(&all), now = part_at(at, all, n);
  float m = bar.y + bar.h / 2, wide = usable(n), up = clampf(lift.at, 0, 1);
  for (int k = 0; k < n; k++) {
    float x = x_of(all[k].from, k, n), w = (float)(all[k].to - all[k].from) * wide, high = (k == now ? 8 : 6) + 2 * up;
    Rect r = {here.now.backwards ? x - maxf(w, 1) : x, m - high / 2, maxf(w, 1), high};
    float part = k < now ? 1 : k > now ? 0 : clampf((float)((at - all[k].from) / fmax(all[k].to - all[k].from, 1e-6)), 0, 1);
    if (part < 1) az_fill(r, high / 2, ink(k == now ? .24f : .16f));
    if (part <= 0) continue;
    az_clip((Rect){here.now.backwards ? x - w * part : x, r.y, w * part, high});
    az_fill(r, high / 2, ink(.92f));
    az_unclip();
  }
  float x = x_of(at, now, n), big = 11 * (1 + .2f * lift.at);
  az_shadow((Rect){x - big, m - big + 1.5f, big * 2, big * 2}, big, 5, fade(BLACK, .26f));
  az_fill((Rect){x - big, m - big, big * 2, big * 2}, big, WHITE);
  az_stroke((Rect){x - big, m - big, big * 2, big * 2}, big, .5f, fade(BLACK, .08f));
  az_hot((Rect){bar.x - 10, bar.y - (on.wide ? 1 : 7), bar.w + 20, bar.h + (on.wide ? 2 : 14)}, H_SCRUB, 0, "Position");
  Rect over = {bar.x, bar.y, bar.w, bar.h};
  if (!on.wide || held.on || !az_over(over)) return;
  int k = part_under(on.px, all, n);                           // under a mouse a chapter says its name
  float from = x_of(all[k].from, k, n), w = maxf((float)(all[k].to - all[k].from) * wide, 1);
  az_tip((Rect){here.now.backwards ? from - w : from, bar.y, w, bar.h}, kept(all[k].title));
}
void scrubber_draw(float in) {
  if (!here.r || in < .004f) return;
  double at = at_now();
  char text[64];
  float room = on.w - on.left - on.right - panel_covers();
  if (flat()) {
    float high = on.wide ? 32 : 48, w = minf(room - 32, 880), y = (on.wide ? on.h - 36 : on.h - maxf(on.foot, 8) - high - 2) + (1 - in) * (high + on.foot + 24), m = y + high / 2 + 4.5f;
    Rect r = {roundf(on.left + (room - w) / 2), roundf(y), w, high};
    az_hot(r, H_COLORS, 0, NULL);
    pane(r, high / 2, on.wide ? .8f : .55f);
    float side = w > 620 ? 160 : w > 440 ? 96 : 0, before = 16 + side + (side > 0 ? 16 : 6);   // where there is little room the chapter's name makes way
    bar = (Rect){r.x + before, r.y + high / 2 - 15, w - before - 128 - 16, 30};
    where(text, sizeof text, at);
    if (side > 0) az_text(r.x + 16, m, held.on && held.moved ? SPEEDS[held.speed] : heading_at(at), within((TextStyle){.size = 12.5f, .weight = 520, .color = ink(.9f)}, side));
    az_text(r.x + w - 16, m, text, numbers(at_right((TextStyle){.size = 12.5f, .weight = 470, .color = ink(.6f)})));
    return bar_draw(at);
  }
  float w = minf(room - 28, 560), high = 96, y = on.h - maxf(on.foot, 8) - high - 2 + (1 - in) * (high + on.foot + 24);
  Rect r = {roundf(on.left + (room - w) / 2), roundf(y), w, high};
  az_hot(r, H_COLORS, 0, NULL);                                 // nothing under it is touched
  pane(r, 28, .55f);
  bar = (Rect){r.x + 20, r.y + 56, w - 40, 30};
  where(text, sizeof text, at);
  float wide = az_text(r.x + w - 20, r.y + 28, text, numbers(at_right((TextStyle){.size = 13, .weight = 470, .color = ink(.6f)})));
  az_text(r.x + 20, r.y + 28, heading_at(at), within((TextStyle){.size = 15, .weight = 640, .color = ink(.95f)}, w - 40 - wide - 16));
  if (held.on && held.moved) az_text(r.x + 20, r.y + 46, SPEEDS[held.speed], (TextStyle){.size = 12.5f, .weight = 520, .color = ink(.6f)});
  bar_draw(at);
}
AzValue scrubber_value(void) {
  AzValue v = {.kind = AZ_SLIDER};
  char far[8], text[96];
  double at = at_now();
  int32_t page, of;
  percent(far, at);
  char name[25];
  az_copy_text(name, sizeof name, heading_at(at));
  if (page_at(at, &page, &of)) snprintf(text, sizeof text, "%s, page %d of %d, %s", name, page + 1, of, far);
  else snprintf(text, sizeof text, "%s, %s", name, far);
  az_copy_text(v.text, sizeof v.text, text);
  return v;
}
