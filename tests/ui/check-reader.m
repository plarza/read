// What a finger, two fingers and the keys do to a page. Part of check.m.
static ReadNow told_(void) { az_lock(); ReadNow n = read_now(reading()); az_unlock(); return n; }
static int pages_on(int part, int page) {                       // so many pages from there to where the reader is, through the chapters between
  ReadNow n = told_();
  int at = n.page - page;
  for (int back = 0; back < 4096 && (n.part != part || back == 0); back++) {
    az_lock();
    const ReadLeaf *l = read_leaf_at(reading(), -back);
    int its = l ? l->part : -1, p = l ? l->page : 0;
    if (l) aza_snap_drop(l);
    az_unlock();
    if (its < 0) return -1;
    if (its == part && p == page) return back;
  }
  return at;
}
static void flick(float by) {                                   // three frames long, and not waited for
  float x = W / 2 - by / 2, y = H / 2;
  touch(AZ_TOUCH, x, y);
  for (int i = 1; i <= 3; i++) run(1 / 120.0), touch(AZ_MOVE, x + by * i / 3, y);
  run(1 / 240.0), touch(AZ_UP, x + by, y);
}
void reader_open(const char *book, const char *anchor, int32_t part, ReadSpan span);
static void open_pages(int i) {                                 // wherever on the shelf it stands
  const ReadShelves *s = read_library(library_);
  const ReadBook *b = book(s, made_title(i));
  SO(b != NULL);
  az_lock(); if (b) reader_open(b->id, NULL, -1, (ReadSpan){0, 0}); az_unlock();
  aza_snap_drop(s);
  SO(opened());
}

static void each_flick_is_a_page_however_fast(void) {
  if (windowed) return;
  open_pages(4);
  ReadNow n = told_();
  int part = n.part, page = n.page;
  for (int i = 0; i < 24; i++) flick(-140), run(.06);
  go(1);
  int went = pages_on(part, page);
  SO(went == 24);
  for (int i = 0; i < 24; i++) flick(140), run(.06);
  go(1);
  n = told_();
  SO(n.part == part && n.page == page);
}
static void a_touch_while_pages_move_sends_them_on(void) {
  open_pages(4);
  ReadNow n = told_();
  int part = n.part, page = n.page;
  for (int i = 0; i < 5; i++) tap(W * .92f, H / 2), run(.03);
  go(1);
  SO(pages_on(part, page) == 5);
  key('l', false), go(.5);
  SO(pages_on(part, page) == 4);
}
static void a_page_put_back_is_still_there(void) {
  if (windowed) return;
  open_pages(4);
  double at = place();
  touch(AZ_TOUCH, 300, 400);
  for (int i = 1; i <= 20; i++) run(1 / 120.0), touch(AZ_MOVE, 300 - i * 12, 400);
  for (int i = 1; i <= 20; i++) run(1 / 120.0), touch(AZ_MOVE, 60 + i * 11, 400);
  run(.2), touch(AZ_UP, 280, 400), go(1);
  SO(place() == at);
  drag(200, 300, 6, 500, true), go(1);                         // down: it goes back to its shelf
  SO(place() < 0);
}
static void a_long_press_turns_nothing(void) {
  if (windowed) return;
  open_pages(4);
  double at = place();
  hold(W * .92f, H / 2), go(1);
  SO(place() == at);
}
static void a_scroll_and_its_pages_agree(void) {
  open_pages(4);
  for (int i = 0; i < 3; i++) key('r', false), go(.3);
  double at = place();
  az_lock(); ReadTypography t = typography(); t.scroll = true; typography_set(t); az_unlock();
  go(1);
  SO(fabs(place() - at) < .004);
  key('N', false), go(1);
  double on_ = place();
  SO(on_ > at);
  key('P', false), go(1);
  SO(fabs(place() - at) < .004);
  for (int i = 0; i < 40; i++) key('N', false), go(.1);
  go(1);
  SO(place() > on_ + .05);
  az_lock(); t.scroll = false; typography_set(t); az_unlock();
  go(1);
}
static void a_jump_has_a_way_back(void) {
  open_pages(4);
  double at = place();
  az_lock(); read_mark_return(reading()), read_go(reading(), .7); az_unlock();
  go(1);
  SO(place() > .6); SO(press("Back to your page")); go(1);
  SO(fabs(place() - at) < 1e-6); SO(!there("Back to your page"));
}
static void the_keys_go_to_a_chapters_ends(void) {
  open_pages(4);
  key('E', false), go(1);
  ReadNow n = told_();
  int part = n.part;
  SO(n.left == 0);
  key('H', false), go(1), n = told_();
  SO(n.part == part && n.page == 0);
  key('r', false), go(1), key('l', false), go(1), n = told_();
  SO(n.part == part && n.page == 0);
}
static bool letter(uint16_t u) { return (u | 32) >= 'a' && (u | 32) <= 'z'; }
static void a_selection_is_marked_and_taken_back(void) {
  open_pages(4);
  __block bool can = false;
  SO(until(^{ az_lock(); can = az_words_now() != NULL; az_unlock(); return can; }));
  az_lock(); const AzWords *w = az_words_now(); int from = w->from;
  AzRect r = {};
  for (int k = from + 48; w && k < from + 88 && !r.w; k++) if (letter(w->units[k - 1]) && letter(w->units[k]) && letter(w->units[k + 1])) w->boxes(k, k + 1, &r, 1);   // in a word: beside one there is no mark to touch
  SO(r.w > 0); az_words_picked(from + 40, from + 90, true); az_unlock();
  go(1);
  SO(there("Highlight Green")); SO(press("Highlight Green")); go(1);
  SO(!there("Highlight Green"));
  tap(r.x + r.w / 2, r.y + r.h / 2), go(1);
  SO(there("Remove")); SO(press("Remove")); go(1);
  SO(!there("Remove"));
}

#define Rect AzRect
#include "reader_inside.h"
#undef Rect
static void open_file(const char *name) {                       // one of .build/books, as another app gives it
  const char *f = strdup([NSString stringWithFormat:@"%s/%s", getenv("BOOKS") ?: ".build/books", name].UTF8String);
  az_lock(), ui_add(&f, 1, true), az_unlock();
  SO(opened());
}
static bool has(int what) {                                     // something of that kind is said to be there
  stand(), az_lock();
  int n;
  const AzHot *all = az_hots(&n);
  bool found = false;
  for (int i = az_hots_above(); i < n; i++) found |= all[i].what == what;
  az_unlock();
  return found;
}
static void nothing_covers_the_page(void) {                     // the bar, the slider or a card beside it: the page steps back into what they leave
  open_pages(4);
  look();
  act(@"middle"), go(1);
  az_lock(); panel_open(PANEL_LOOK); az_unlock(); go(1);
  az_lock();
  AzRect r = as_seen((AzRect){0, 0, W, H});
  SO(r.x >= 0 && r.x + r.w <= W - panel_covers() + .5f);
  if (W >= 700) SO(panel_covers() > 0 && r.y + r.h <= H + .5f);
  else SO(r.y > 0 && r.y + r.h <= H - scrubber_high());
  panel_close(); az_unlock(); go(1);
}
static void a_sound_is_played_by_its_page(void) {
  open_file("complete.epub");
  key('E', false), go(.6), key('r', false), go(.6);
  for (int scroll = 0; scroll < 2; scroll++) {
    az_lock(); ReadTypography t = typography(); t.scroll = scroll; typography_set(t); az_unlock(); go(1);
    SO(has(H_THING)); SO(has(H_LINK));                          // for the keys and a screen reader, in a scroll too
  }
  az_lock(); ReadTypography t = typography(); t.scroll = false; typography_set(t); az_unlock(); go(1);
  AzRect r = {};
  SO(named("Listen", &r));
  tap(r.x + 24, r.y + r.h / 2), go(2);
  SO(has(H_SOUND));
  az_lock(); AzValue v = sound_value(); az_unlock();
  SO(!strncmp(v.text, "Playing, 0:0", 12));
  float x = r.x + r.w / 4, y = r.y + r.h / 2;
  double page = place();
  drag(x, y, r.w / 2, 0, true), go(.2);
  az_lock(); v = sound_value(); az_unlock();
  SO(!strncmp(v.text, "Playing, 1:3", 12)); SO(place() == page);   // half of three minutes on, and no page turned
  tap(x, y), go(.2);
  az_lock(); v = sound_value(); az_unlock();
  SO(!strncmp(v.text, "Paused", 6));
  key('l', false), go(1), key('r', false), go(1);
  SO(!has(H_SOUND));                                            // it ended with its page
}
static void a_page_on_its_way_can_be_pinched(void) {
  open_file("large.pdf");
  key('r', false);
  act([NSString stringWithFormat:@"pinch 2.5 %f %f", W / 2, H / 2]), go(1);
  SO(closer.z > 1.5f);
  act([NSString stringWithFormat:@"pinch .3 %f %f", W / 2, H / 2]), go(1);
  SO(closer.z == 1);
}
static void a_book_from_the_right_has_its_slider_so(void) {
  open_file("hebrew.epub");
  double was = place();
  act(@"middle"), go(1);
  AzRect r;
  SO(named("Position", &r));
  drag(r.x + r.w - 24, r.y + r.h / 2, -80, 0, true), go(1);
  SO(place() > was);
}
