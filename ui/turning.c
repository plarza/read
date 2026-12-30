// Pages side by side on an endless strip. The page the reader is on is always 0; what lies on either side of it was asked for before anyone gets there.
// A finger, two fingers, a key or a tap only move the window over them, from wherever it is.
#include "reader_inside.h"

enum { NEAR = 4, HELD = NEAR * 2 + 1, BEHIND = 3 };             // so many are held on either side; the window is never more than so many behind the reader
static const float TIP = 128;                                  // points a second: a finger that was that fast meant the next page
static const float NEXT = .256f;                               // seconds from one page to the next, under a wheel that clicks
static const float SWIPED = 128;                               // points two fingers go up or down for a page

typedef struct { const ReadLeaf *leaf[2]; bool asked, seen; } Side;   // two of a PDF, side by side; seen: its letters are ready
static Side held[HELD];
static Side left;                                              // after a jump, what was left, where it is until it's out of sight
static int left_at;                                            // 0: nothing is
static Spring at;                                              // where the window is
static float raw, began;                                       // as the hand has it, beyond the book's ends too; and where it took it
static int from;                                               // the page that was showing then
static bool in_hand, thrown, unkept, paired;
static float fade_in = 1;                                      // less motion was asked for: the next page comes up in its place
static struct { AzTrack track; float x, y; double last, turned; bool on, across, set; } push;
Closer closer = {.z = 1};

// ---- which page lies where

static float dir(void) { return here.now.backwards ? -1 : 1; }
static float wide(void) { return maxf(on.w, 1); }                // from one page to the next, whatever an island takes at their sides
static int left_page(int page) { return page <= 0 ? -1 : page - (page - 1) % 2; }   // the cover stands alone, as in a book
static int steps_to(int k) { return paired ? left_page(here.now.page) + 2 * k - here.now.page : k; }

static void drop(Side *s) {
  for (int i = 0; i < 2; i++)
    if (s->leaf[i]) aza_snap_drop(s->leaf[i]);
  *s = (Side){};
}
static Side *side(int k) {
  static Side none;
  if (left_at && k == left_at) return &left;
  if (k < -NEAR || k > NEAR || !here.r) return none = (Side){}, &none;
  Side *s = held + (k + NEAR);
  if (s->asked) return s;
  s->asked = true;
  int steps = steps_to(k);
  if (!paired) s->leaf[0] = read_leaf_at(here.r, steps);
  else for (int i = 0; i < 2; i++) s->leaf[i] = here.now.page + steps + i < 0 ? NULL : read_leaf_at(here.r, steps + i);
  return s;
}
static bool exists(int k) { return side(k)->leaf[0] || side(k)->leaf[1]; }

void pages_forget(void) {
  for (int i = 0; i < HELD; i++) drop(held + i);
  drop(&left);
  left_at = 0;
}
static void shift(int by) {                                    // the reader went so many on
  Side was[HELD];
  memcpy(was, held, sizeof was);
  memset(held, 0, sizeof held);
  for (int i = 0; i < HELD; i++) {
    int to = i - by;
    if (to >= 0 && to < HELD) held[to] = was[i];
    else drop(was + i);
  }
  if (left_at) left_at -= by;
  if (!left_at && left.asked) drop(&left);
}

// Two pages of a PDF where there is room for them, each at least four fifths as large as it would be alone.
static bool pairs(void) {
  if (!here.pdf || here.now.scroll || here.page.w < 880 || !typography().spread) return false;
  const ReadLeaf *l = read_leaf_at(here.r, 0);
  if (!l) return false;
  ReadBox p = read_pdf_place(l);
  aza_snap_drop(l);
  return p.w < p.h && 2 * here.page.h * p.w / p.h * .8f <= here.page.w;
}
ReadSpan pages_numbers(void) {
  int p = here.now.page, l = left_page(p);
  return paired ? (ReadSpan){maxf((float)l, 0), minf((float)l + 2, (float)here.now.pages)} : (ReadSpan){p, p + 1};
}

static void land(int by) {
  if (!by) return;
  int steps = steps_to(by);
  if (paired) {
    int to = here.now.page + steps;
    if (to < 0 || to + 1 == here.now.pages - 1) steps++;       // the last page is read once it's seen
  }
  read_land(here.r, steps);
  shift(by);
  at.at -= by, raw -= by, began -= by, from -= by;
  unkept = true;
  here_changed();
}

// ---- the window over them

static float ends(float to) {                                  // past them it gives way, less and less
  float lo = 0, hi = 0;
  while (lo > -NEAR && lo > to - 1 && exists((int)lo - 1)) lo--;
  while (hi < NEAR && hi < to + 1 && exists((int)hi + 1)) hi++;
  float out = to < lo ? lo - to : to > hi ? to - hi : 0, give = az_give(out * wide(), wide()) / wide();
  return to < lo ? lo - give : to > hi ? hi + give : to;
}
static void moved_by(float pages) {
  raw += pages;
  at = (Spring){ends(raw), 0, 0};
  while (at.at > .5f && exists(1)) land(1);
  while (at.at < -.5f && exists(-1)) land(-1);
}
static void taken(void) {
  drop(&left);
  left_at = 0;
  in_hand = true;
  raw = began = at.at;
  from = 0;
  at.speed = 0;
  fade_in = 1;
}
static void let_go(float speed) {                              // pages a second
  if (!in_hand) return;
  in_hand = false;
  float went = raw - began;
  int to = fabsf(speed) * wide() > TIP ? went * speed > 0 ? from + (speed > 0 ? 1 : -1) : from : fabsf(went) * wide() < 4 ? from : (int)roundf(at.at);   // only touched, it goes on to where it was going
  while (to && !exists(to)) to += to > 0 ? -1 : 1;
  land(to);
  at.to = 0;
  at.speed = clampf(speed, -16, 16);
  thrown = true;
  if (az_still) at = (Spring){};
}
void pages_hand(const AzHand *h) {
  float k = -dir() / (wide() * here.scale);
  if (h->phase == AZ_TOUCH) return taken();
  if (!in_hand) return;
  if (h->dx) moved_by(h->dx * k);
  if (h->phase >= AZ_UP) let_go(h->phase == AZ_UP ? h->speed.x * k : 0);
}

static void goes(void) {                                       // to the page the reader is on now
  in_hand = thrown = false;
  at.to = 0;
  if (az_still) at = (Spring){}, fade_in = 0;
  else at.at = clampf(at.at, -BEHIND, BEHIND);
}
bool pages_go(int way) {
  if (!here.r) return false;
  if (left_at && way * left_at > 0) drop(&left), left_at = 0;
  if (!exists(way)) {                                          // it leans against its end, and comes back
    if (!az_still) at.speed = way * 1.5f;
    thrown = true;
    az_felt(AZ_NO);
    return false;
  }
  closer = (Closer){.z = 1};
  land(way);
  goes();
  return true;
}

static void jumps(int way, Side was) {                         // what was showing goes out on one side as the other comes in, however far it is
  closer = (Closer){.z = 1};
  in_hand = false;
  if (!way || az_still || !was.asked) {
    drop(&was);
    if (way && az_still) fade_in = 0;
    at = (Spring){};
    return;
  }
  left_at = -way;
  left = was;
  left.asked = true;
  at = (Spring){-way, 0, 0};
  goes();
}
static Side showing(void) {                                    // held once more
  Side s = held[NEAR];
  for (int i = 0; i < 2; i++)
    if (s.leaf[i]) aza_snap_hold(s.leaf[i]);
  return s;
}
float pages_width(void) { return paired ? floorf(here.page.w / 2) : here.page.w; }
void pages_lie(void) {
  bool two = pairs();
  if (two == paired) return;
  paired = two;
  read_resize(here.r, pages_width(), here.page.h);
}
void pages_show(ReadMove move) {
  Side was = showing();
  pages_forget();
  jumps(move == READ_ON ? 1 : move == READ_BACK ? -1 : 0, was);
}
void pages_go_far(bool end) {
  if (!here.r) return;
  int steps = end ? here.now.left : -here.now.page, way = end ? 1 : -1;
  Side was = showing();
  if (!steps) {                                                // there already: the chapter beside it
    if (!exists(way)) return drop(&was), (void)pages_go(way);
    read_land(here.r, steps_to(way));
    here_changed();
    steps = end ? here.now.left : -here.now.page;
  }
  if (steps) read_land(here.r, steps);
  here_changed();
  pages_forget();
  unkept = true;
  jumps(way, was);
}
bool pages_move(void) { return in_hand || fabsf(at.at) > .002f; }

// ---- two fingers, or a wheel

void pages_wheel(AzWheel how, float dx, float dy) {
  if (how == AZ_LIFTED || how == AZ_STILL || how == AZ_MOMENTUM) {
    if (push.on) let_go(how == AZ_LIFTED ? az_pace_of(&push.track, on.now).x : 0);
    push = (typeof(push)){.turned = push.turned};
    return;
  }
  if (closer.z > 1.03f) return closer_by(&closer, pages_bounds(), -dx, -dy);
  if (how == AZ_NOTCH) {
    float by = fabsf(dx) > fabsf(dy) ? dx * dir() : dy;
    if (on.now - push.turned > NEXT && by) push.turned = on.now, pages_go(by > 0 ? 1 : -1);
    return;
  }
  if (on.now - push.last > .5) push = (typeof(push)){.turned = push.turned};
  push.last = on.now;
  push.y += dy;
  if (!push.set) {
    push.x += dx * dir() / wide();
    float x = fabsf(push.x) * wide();
    if (x + fabsf(push.y) < 4) return;
    push.set = true;
    push.across = x > fabsf(push.y);
    if (push.across) push.on = true, taken(), dx = 0;
  }
  if (push.across) {
    push.x += dx * dir() / wide();
    az_pace_add(&push.track, push.x, 0, on.now);
    moved_by(dx * dir() / wide());
  } else if (fabsf(push.y) > SWIPED) pages_go(push.y > 0 ? 1 : -1), push.y = 0;
}

// ---- a frame

Bounds pages_bounds(void) {                                    // of the page, or of two, as they lie at rest
  Rect r = here.page;
  Side *s = side(0);
  if (here.pdf && s->leaf[0] && !paired) {
    ReadBox p = read_pdf_place(s->leaf[0]);
    r = (Rect){r.x + p.x, r.y + p.y, p.w, p.h};
  }
  return (Bounds){r, {0, 0, on.w, on.h}};
}
bool pages_step(float dt) {
  if (!here.r) return false;
  bool moving = closer_step(&closer, pages_bounds(), dt);
  if (fade_in < 1) fade_in = minf(fade_in + dt / .192f, 1), moving = true;
  if (in_hand) return moving;                                  // each touch wakes the screen by itself
  if (at.at || at.speed) {
    if (az_moves(&at, dt, thrown ? AZ_FEEL_SHEET : AZ_FEEL_QUICK)) return true;
  }
  if (left_at) drop(&left), left_at = 0;
  if (unkept) unkept = false, read_rested(here.r);
  if (moving) return true;
  static const int8_t order[] = {1, -1, 2, -2, 3, -3};          // one a frame, so that none is late for it
  for (int i = 0; i < (int)sizeof order; i++)
    if (!held[order[i] + NEAR].asked) return side(order[i]), true;
  return !held[NEAR + 1].seen || !held[NEAR - 1].seen;
}

static int places(int k, float x, Stands out[2]) {
  Side *s = side(k);
  int n = 0;
  for (int i = 0; i < 2; i++) {
    const ReadLeaf *l = s->leaf[i];
    if (!l) continue;
    Stands q = {l, here.page.x + x, here.page.y, 1};
    if (paired) {                                               // they meet in the middle
      ReadBox p = read_pdf_place(l);
      bool alone = !s->leaf[!i];                                // the first page, and maybe the last: a cover lies in the middle
      q.x += here.page.w / 2 - (alone ? p.x + p.w / 2 : i ? p.x : p.x + p.w);
    }
    if (!k && closer.z != 1) q = (Stands){l, closer.x + q.x * closer.z, closer.y + q.y * closer.z, closer.z};
    out[n++] = q;
  }
  return n;
}
int pages_stand(Stands *out, int most) {
  Stands two[2];
  int n = in_hand || fabsf(at.at) > .002f ? 0 : places(0, 0, two);
  n = n > most ? most : n;
  memcpy(out, two, (size_t)n * sizeof *out);
  return n;
}
bool pages_where(const ReadLeaf *l, Stands *out) {
  for (int k = (int)floorf(at.at); k <= (int)ceilf(at.at); k++) {
    Stands two[2];
    for (int i = 0, n = places(k, (k - at.at) * dir() * wide(), two); i < n; i++)
      if (two[i].leaf == l) return *out = two[i], true;
  }
  return false;
}
static void draw(int k, float alpha) {
  float x = roundf((k - at.at) * dir() * wide() * on.scale) / on.scale;   // on whole pixels: sharp, and each letter is the one it was
  Stands two[2];
  for (int i = 0, n = places(k, x, two); i < n; i++) leaf_draw(two + i, alpha);
  side(k)->seen = true;
}
void pages_draw(float alpha) {
  if (!here.r) return;
  int first = (int)floorf(at.at + .001f), last = (int)ceilf(at.at - .001f);
  for (int k = first; k <= last; k++)
    if (!k || closer.z < 1.03f) draw(k, alpha * (az_still && !in_hand ? fade_in : 1));   // looked at closer it is alone
  if (first != last) return;
  for (int k = -1; k <= 1; k += 2) {                            // beside the screen, once: every letter on it is there before it comes
    Side *s = held + NEAR + k;
    if (s->asked && !s->seen) return draw(first + k, 1);
  }
}

// ---- closer

static float axis(Rect r, int i) { return i ? r.y : r.x; }
static float side_of(Rect r, int i) { return i ? r.h : r.w; }
static void limits(Bounds b, float z, int i, float *lo, float *hi, float *view) {
  float a = axis(b.thing, i), l = side_of(b.thing, i), v0 = axis(b.seen, i), v1 = v0 + side_of(b.seen, i), mid = a + l / 2, half = minf(mid - v0, v1 - mid), e = ease(z, 1, 1.25f);
  v0 = mixf(mid - half, v0, e), v1 = mixf(mid + half, v1, e);
  *view = v1 - v0;
  if (l * z <= v1 - v0) *lo = *hi = (v0 + v1) / 2 - z * mid;
  else *lo = v1 - z * (a + l), *hi = v0 - z * a;
}
static float held_in(Bounds b, float z, int i, float o, bool gives) {
  float lo, hi, view;
  limits(b, z, i, &lo, &hi, &view);
  if (!gives || (o >= lo && o <= hi)) return clampf(o, lo, hi);
  return o < lo ? lo - az_give(lo - o, view) : hi + az_give(o - hi, view);
}
static void sets_out(Closer *c, Bounds b, float z, float x, float y) {
  Vec2 p = {(x - c->x) / c->z, (y - c->y) / c->z};
  c->z0 = c->z, c->z1 = z = clampf(z, 1, 8) < 1.03f ? 1 : clampf(z, 1, 8);
  c->was = (Vec2){c->x, c->y};
  c->to = z == 1 ? (Vec2){} : (Vec2){held_in(b, z, 0, x - z * p.x, false), held_in(b, z, 1, y - z * p.y, false)};
  c->there = (Spring){0, 1, 0};
  c->how = CLOSER_GOES;
}
void closer_to(Closer *c, Bounds b, float z, float x, float y) { sets_out(c, b, z, x, y); }
void closer_pinch(Closer *c, Bounds b, AzPhase phase, float scale, float x, float y) {
  if (phase == AZ_TOUCH) c->how = CLOSER_PINCHED, c->z0 = c->z, c->was = (Vec2){c->x, c->y}, c->focus = (Vec2){x, y};
  if (c->how != CLOSER_PINCHED) return;
  float z = c->z0 * maxf(scale, .01f);
  z = z < 1 ? 1 / (1 + az_give(1 / z - 1, 1)) : z > 8 ? 8 * (1 + az_give(z / 8 - 1, 1)) : z;
  Vec2 p = {(c->focus.x - c->was.x) / c->z0, (c->focus.y - c->was.y) / c->z0};
  c->z = z;
  c->x = z > 1 ? held_in(b, z, 0, x - z * p.x, true) : x - z * p.x;
  c->y = z > 1 ? held_in(b, z, 1, y - z * p.y, true) : y - z * p.y;
  if (phase >= AZ_UP) sets_out(c, b, z, x, y);
}
void closer_hand(Closer *c, Bounds b, const AzHand *h) {
  float lo[2], hi[2], view;
  for (int i = 0; i < 2; i++) limits(b, c->z, i, lo + i, hi + i, &view), c->pan[i].end = hi[i] - lo[i], c->pan[i].view = view;
  if (h->phase == AZ_TOUCH) {
    for (int i = 0; i < 2; i++) c->pan[i] = (AzScroll){.at = hi[i] - (i ? c->y : c->x), .end = c->pan[i].end, .view = c->pan[i].view, .how = c->how == CLOSER_DRAGGED ? c->pan[i].how : AZ_RESTS, .speed = c->pan[i].speed}, az_scroll_catch(&c->pan[i]);
    c->how = CLOSER_DRAGGED;
  }
  if (c->how != CLOSER_DRAGGED) return;
  az_scroll_drag(&c->pan[0], h->dx), az_scroll_drag(&c->pan[1], h->dy);
  if (h->phase >= AZ_UP) az_scroll_drop(&c->pan[0], h->speed.x), az_scroll_drop(&c->pan[1], h->speed.y);
  c->x = hi[0] - c->pan[0].at, c->y = hi[1] - c->pan[1].at;
}
void closer_by(Closer *c, Bounds b, float dx, float dy) {
  c->how = CLOSER_RESTS;
  c->x = held_in(b, c->z, 0, c->x + dx, false), c->y = held_in(b, c->z, 1, c->y + dy, false);
}
bool closer_step(Closer *c, Bounds b, float dt) {
  if (c->how == CLOSER_GOES) {
    bool moving = az_moves(&c->there, dt, AZ_FEEL_SHEET);
    c->z = mixf(c->z0, c->z1, c->there.at), c->x = mixf(c->was.x, c->to.x, c->there.at), c->y = mixf(c->was.y, c->to.y, c->there.at);
    if (!moving) c->how = CLOSER_RESTS;
    return true;
  }
  if (c->how != CLOSER_DRAGGED) return false;
  bool moving = false, taken = false;
  for (int i = 0; i < 2; i++) {
    float lo, hi, view;
    limits(b, c->z, i, &lo, &hi, &view);
    moving |= az_scroll_step(&c->pan[i], dt);
    taken |= az_scroll_held(&c->pan[i]);
    *(i ? &c->y : &c->x) = hi - c->pan[i].at;
  }
  if (!moving && !taken) c->how = CLOSER_RESTS;
  return moving;
}
