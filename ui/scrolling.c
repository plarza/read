// The whole book as one list: its chapters below one another, those near the window, and more of them as it moves. Where they stand is told from a place that is moved along
// with the reader, so that the numbers stay small however long the book is.
#include "reader_inside.h"

enum { MOST = 32, FAR = 1 << 20, LONG = 1 << 16 };             // chapters held; as far as a book may go; from here on places are told from another point
static const float HEAD = 22, FOOT = 128, EDGE = 4096;         // over its first line; under its last; points a chapter may be out of sight and still held
typedef struct { const ReadLeaf *leaf; float top; } Item;      // top: at its own size
static Item all[MOST];
static int count;
static bool first, last;                                       // the book begins, or ends, with these
static bool across;                                            // set in columns that run down: the next chapter is to the left
static AzScroll list;
static float zoom = 1, side;                                   // looked at closer, and how far to the side then
static Spring back;                                            // on its way to its own size
static float pinched;                                          // how large it was as the fingers came
static Vec2 focus;
static float shows = 1;                                        // another place comes up where there is no way to go there
static bool in_hand, moved, unkept;
static float told;                                             // where the list was when the reader last heard

float scroll_zoom(void) { return zoom; }
bool scroll_at_top(void) { return first && !across && list.at <= minf(list.from, 0) + .5f; }
static float gap(void) { return here.pdf ? 16 : 64; }
static float view(void) { return across ? here.page.w : here.page.h; }
static float length(const ReadLeaf *l) { return across ? l->w : l->h; }
static float foot(const Item *i) { return i->top + length(i->leaf); }

static void empties(void) {
  while (count) aza_snap_drop(all[--count].leaf);
  first = last = false;
}
void scroll_forget(void) {
  empties();
  zoom = 1, side = 0;
}
static void put(int at, const ReadLeaf *l, float top) {
  memmove(all + at + 1, all + at, (size_t)(count - at) * sizeof *all);
  all[at] = (Item){l, top};
  count++;
}
static const ReadLeaf *next_to(const ReadLeaf *l, int way) {    // none, too, where the other way of setting begins
  const ReadLeaf *next = read_scroll_beside(here.r, l, way);
  if (next && next->vertical == across) return next;
  if (next) aza_snap_drop(next);
  return NULL;
}
static void reach(float top, float bottom) {                    // chapters everywhere between the two
  while (count > 1 && all[0].leaf && foot(all) < top - EDGE) {
    aza_snap_drop(all[0].leaf);
    memmove(all, all + 1, (size_t)--count * sizeof *all);
    first = false;
  }
  while (count > 1 && all[count - 1].top > bottom + EDGE) aza_snap_drop(all[--count].leaf), last = false;
  while (count && count < MOST && !first && all[0].top > top) {
    const ReadLeaf *l = next_to(all[0].leaf, -1);
    if (!l) first = true;
    else put(0, l, all[0].top - gap() - length(l));
  }
  while (count && count < MOST && !last && foot(all + count - 1) < bottom) {
    const ReadLeaf *l = next_to(all[count - 1].leaf, 1);
    if (!l) last = true;
    else put(count, l, foot(all + count - 1) + gap());
  }
}
static void moves_over(float by) {                              // the point all of it is told from
  list.at -= by, list.to -= by, list.raw -= by, list.was_raw -= by, list.was -= by, list.rim -= by, list.from -= by, list.end -= by, told -= by;
  for (int i = 0; i < count; i++) all[i].top -= by / zoom;
}
static void settles(void) {
  if (!count) return;
  float up = list.at / zoom, high = view() / zoom;
  reach(up - high, up + high * 2);
  if (fabsf(list.at) > LONG) moves_over(roundf(list.at));
  list.from = first ? minf((all[0].top - HEAD) * zoom, 0) : list.at - FAR;
  list.end = last ? maxf((foot(all + count - 1) + FOOT) * zoom - view(), 0) : list.at + FAR;
}
static const Item *over(float y) {                              // the chapter there; between two, the one that comes
  int i = count - 1;
  while (i > 0 && all[i].top - gap() > y) i--;
  return all + i;
}
static void tell(bool by_hand) {                                // what is at the top of the screen is the place
  told = list.at;
  if (!count) return;
  float up = list.at / zoom, high = view() / zoom;
  const Item *own = over(up + 8);
  read_scrolled(here.r, own->leaf, up - own->top, high, last && up + high >= foot(all + count - 1) + FOOT - 4, by_hand);
  here_changed();
}

static void begins(const ReadLeaf *l, float y) {                // held for us
  empties();
  across = l->vertical;
  put(0, l, 0);
  list = (AzScroll){.at = y * zoom};
  moves_over(list.at);
  settles();
  list.at = clampf(list.at, minf(list.from, 0), maxf(list.end, 0));
}
void scroll_show(ReadMove move) {
  float y = 0;
  const ReadLeaf *l = read_scroll_start(here.r, &y);
  if (!l) return scroll_forget();
  int i = 0;
  while (i < count && all[i].leaf != l) i++;
  if (i < count) {
    list = (AzScroll){.at = (all[i].top + y) * zoom};
    aza_snap_drop(l);
    settles();
    list.at = clampf(list.at, minf(list.from, 0), maxf(list.end, 0));
  } else begins(l, y);
  if (move != READ_STAYS) shows = 0;
  tell(false);
}

bool scroll_moves(void) { return in_hand || az_scroll_moves(&list); }
void scroll_by(float points) {
  if (count) az_scroll_to(&list, (list.how == AZ_GOES ? list.to : list.at) + points), moved = true;
}
bool scroll_go(int way) {
  if (!count) return false;
  float was = list.how == AZ_GOES ? list.to : list.at, to = clampf(was + way * (view() - 60) * .92f, minf(list.from, 0), maxf(list.end, 0));
  if (fabsf(to - was) < 1) {
    const ReadLeaf *l = read_scroll_beside(here.r, all[way > 0 ? count - 1 : 0].leaf, way);
    if (!l) return az_felt(AZ_NO), false;
    begins(l, way > 0 ? -8 : maxf(length(l) - view(), -8));     // set the other way: there is no way there but to go there
    shows = 0;
    tell(true);
    unkept = true;
    return true;
  }
  scroll_by(to - was);
  return true;
}
void scroll_go_far(bool end) {
  if (!count) return;
  float up = (list.how == AZ_GOES ? list.to : list.at) / zoom, high = view() / zoom;
  int i = (int)(over(up + 8) - all);
  float to = end ? foot(all + i) + 24 - high : all[i].top - 8;
  if (end ? up >= to - 4 : up <= to + 4) {
    i += end ? 1 : -1;
    if (i < 0 || i >= count) return (void)scroll_go(end ? 1 : -1);
    to = end ? foot(all + i) + 24 - high : all[i].top - 8;
  }
  scroll_by(to * zoom - (list.how == AZ_GOES ? list.to : list.at));
}

void scroll_hand(const AzHand *h) {
  float k = 1 / here.scale;
  if (h->phase == AZ_TOUCH) in_hand = true, az_scroll_catch(&list);
  if (!in_hand) return;
  if (h->dx || h->dy) {
    az_scroll_drag(&list, (across ? -h->dx : h->dy) * k);
    if (zoom > 1) side = clampf(side + h->dx * k, here.page.w * (1 - zoom), 0);
    list.by_hand = on.now, moved = true;
  }
  if (h->phase < AZ_UP) return;
  in_hand = false;
  az_scroll_drop(&list, (across ? -h->speed.x : h->speed.y) * k);
  unkept = true;
}
bool scroll_wheel(AzWheel how, float dx, float dy) {
  if (how != AZ_FINGERS || fabsf(dx) <= fabsf(dy)) return false;
  if (across) az_scroll_wheel(&list, AZ_FINGERS, -dx), list.by_hand = on.now, moved = true;
  else if (zoom > 1) side = clampf(side - dx, here.page.w * (1 - zoom), 0);
  return across || zoom > 1;
}

static void sized(float z, float x, float y) {                  // about a point on the screen
  x -= here.page.x, y -= here.page.y;
  side = clampf(x - (x - side) * z / zoom, here.page.w * minf(1 - z, 0), 0);
  float to = (list.at + y) * z / zoom - y;
  zoom = z;
  list = (AzScroll){.at = to};
  settles();
  list.at = clampf(list.at, minf(list.from, 0), maxf(list.end, 0));
}
void scroll_pinch(AzPhase phase, float scale, float x, float y) {
  if (!here.pdf || !count) return;
  if (phase == AZ_TOUCH) pinched = zoom, back = (Spring){1, 1, 0};
  focus = (Vec2){x, y};
  sized(clampf(pinched * scale, .75f, 8), x, y);
  moved = true;
  if (phase >= AZ_UP && zoom < 1.03f) back = (Spring){zoom, 1, 0};
}

bool scroll_step(float dt) {
  if (!here.r) return false;
  bool moving = az_scroll_moves(&list);
  if (shows < 1) shows = minf(shows + dt / .128f, 1), moving = true;
  if (back.at != back.to || back.speed) {
    moving |= az_moves(&back, dt, AZ_FEEL_SHEET);
    sized(back.at, focus.x, focus.y);
  }
  settles();
  if (moved || fabsf(list.at - told) > .01f) {
    tell(true);
    moved = false, unkept = true;
  }
  if (unkept && !moving && !in_hand && !az_scroll_held(&list)) unkept = false, read_rested(here.r);
  return moving;
}

static Stands stand(const Item *i) {
  float to = i->top * zoom - list.at;
  if (across) return (Stands){i->leaf, roundf((here.page.x + here.page.w - to - i->leaf->w * zoom) * on.scale) / on.scale, here.page.y, zoom};
  return (Stands){i->leaf, here.page.x + side, roundf((here.page.y + to) * on.scale) / on.scale, zoom};
}
int scroll_stand(Stands *out, int most) {
  int n = 0;
  float up = list.at / zoom, high = view() / zoom;
  for (int i = 0; i < count && n < most; i++)
    if (foot(all + i) > up && all[i].top < up + high) out[n++] = stand(all + i);
  return n;
}
void scroll_draw(float alpha) {
  if (!count) return;
  Stands seen[MOST];
  Rect r = here.page;
  bool soft = !across && zoom == 1;                            // closer, all of the screen is the page's
  if (soft) az_clip_soft((Rect){0, r.y, on.w, r.h}, list.at - list.from);
  for (int i = 0, n = scroll_stand(seen, MOST); i < n; i++) leaf_draw(seen + i, alpha * shows);
  if (soft) {
    az_unclip();
    az_gradient((Rect){0, r.y + r.h - AZ_SOFT, on.w, AZ_SOFT}, 0, paper_color(0), paper_color(alpha), 0, 1);
  }
  list.seen = list.at;                                          // it has no bar: the line under the page says how far down it is
  az_scroll_area(&list, (Rect){0, 0, on.w, on.h}, list.end);
  list.view = view();
}
