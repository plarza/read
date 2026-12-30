// Pages side by side on an endless strip. The page the reader is on is always 0; what lies on either side of it was asked for before anyone gets there.
// A finger, two fingers, a key or a tap only move the window over them, from wherever it is.
#include "reader_inside.h"

enum { NEAR = 4, HELD = NEAR * 2 + 1, BEHIND = 3 };             // so many are held on either side; the window is never more than so many behind the reader
static const float NEXT = .256f;                               // seconds from one page to the next, under a wheel that clicks
static const float SWIPED = 128;                               // points two fingers go up or down for a page

typedef struct { const ReadLeaf *leaf[2]; bool asked, seen; } Side;   // two of a PDF, side by side; seen: its letters are ready
static Side held[HELD];
static Side left;                                              // after a jump, what was left, where it is until it's out of sight
static int left_at;                                            // 0: nothing is
static AzPager turn;                                           // where the window is
static bool unkept, paired;
static float fade_in = 1;                                      // less motion was asked for: the next page comes up in its place
static struct { AzTrack track; float x, y; double last, turned; bool on, across, set; } push;
AzCloser closer = {.z = 1};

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
  unkept = true;
  here_changed();
}

// ---- the window over them

static AzPages pages(void) { return (AzPages){wide(), exists, land}; }
void pages_hand(const AzHand *h) {
  AzPages p = pages();
  if (h->phase == AZ_TOUCH) drop(&left), left_at = 0, fade_in = 1;
  az_pager_hand(&turn, &p, h, dir() * here.scale);
}
static void comes(void) {                                      // the page the reader is on now
  az_pager_comes(&turn);
  if (az_still) fade_in = 0;
}
bool pages_go(int way) {
  if (!here.r) return false;
  AzPages p = pages();
  if (left_at && way * left_at > 0) drop(&left), left_at = 0;
  if (!az_pager_goes(&turn, &p, way)) return false;
  closer = (AzCloser){.z = 1};
  if (az_still) fade_in = 0;
  return true;
}

static void jumps(int way, Side was) {                         // what was showing goes out on one side as the other comes in, however far it is
  closer = (AzCloser){.z = 1};
  turn.held = false;
  if (!way || az_still || !was.asked) {
    drop(&was);
    if (way && az_still) fade_in = 0;
    turn.at = (Spring){};
    return;
  }
  left_at = -way;
  left = was;
  left.asked = true;
  turn.at = (Spring){-way, 0, 0};
  comes();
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

// ---- two fingers, or a wheel

void pages_wheel(AzWheel how, float dx, float dy) {
  if (how == AZ_LIFTED || how == AZ_STILL || how == AZ_MOMENTUM) {
    AzPages p = pages();
    if (push.on) az_pager_drop(&turn, &p, how == AZ_LIFTED ? az_pace_of(&push.track, on.now).x : 0);
    push = (typeof(push)){.turned = push.turned};
    return;
  }
  if (!az_closer_flat(&closer)) return az_closer_by(&closer, pages_bounds(), -dx, -dy);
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
    if (push.across) push.on = true, drop(&left), left_at = 0, fade_in = 1, az_pager_take(&turn), dx = 0;
  }
  if (push.across) {
    push.x += dx * dir() / wide();
    az_pace_add(&push.track, push.x, 0, on.now);
    AzPages p = pages();
    az_pager_moves(&turn, &p, dx * dir() / wide());
  } else if (fabsf(push.y) > SWIPED) pages_go(push.y > 0 ? 1 : -1), push.y = 0;
}

// ---- a frame

AzCloserIn pages_bounds(void) {                                    // of the page, or of two, as they lie at rest
  Rect r = here.page;
  Side *s = side(0);
  if (here.pdf && s->leaf[0] && !paired) {
    ReadBox p = read_pdf_place(s->leaf[0]);
    r = (Rect){r.x + p.x, r.y + p.y, p.w, p.h};
  }
  return (AzCloserIn){r, {0, 0, on.w, on.h}};
}
bool pages_step(float dt) {
  if (!here.r) return false;
  bool moving = az_closer_step(&closer, pages_bounds(), dt);
  if (fade_in < 1) fade_in = minf(fade_in + dt / .192f, 1), moving = true;
  if (turn.held) return moving;                                // each touch wakes the screen by itself
  if (az_pager_step(&turn, dt)) return true;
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
  int n = !az_pager_rests(&turn) ? 0 : places(0, 0, two);
  n = n > most ? most : n;
  memcpy(out, two, (size_t)n * sizeof *out);
  return n;
}
bool pages_where(const ReadLeaf *l, Stands *out) {
  for (int k = (int)floorf(turn.at.at); k <= (int)ceilf(turn.at.at); k++) {
    Stands two[2];
    for (int i = 0, n = places(k, (k - turn.at.at) * dir() * wide(), two); i < n; i++)
      if (two[i].leaf == l) return *out = two[i], true;
  }
  return false;
}
static void draw(int k, float alpha) {
  float x = roundf((k - turn.at.at) * dir() * wide() * on.scale) / on.scale;   // on whole pixels: sharp, and each letter is the one it was
  Stands two[2];
  for (int i = 0, n = places(k, x, two); i < n; i++) leaf_draw(two + i, alpha);
  side(k)->seen = true;
}
void pages_draw(float alpha) {
  if (!here.r) return;
  int first = (int)floorf(turn.at.at + .001f), last = (int)ceilf(turn.at.at - .001f);
  for (int k = first; k <= last; k++)
    if (!k || az_closer_flat(&closer)) draw(k, alpha * (az_still && !turn.held ? fade_in : 1));   // looked at closer it is alone
  if (first != last) return;
  for (int k = -1; k <= 1; k += 2) {                            // beside the screen, once: every letter on it is there before it comes
    Side *s = held + NEAR + k;
    if (s->asked && !s->seen) return draw(first + k, 1);
  }
}
