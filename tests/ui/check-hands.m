// How it answers a hand: what a finger does the moment it does it, whatever is moving just then. Part of check.m.
static float y_of(const char *name) {                          // where it stands now, without waiting for anything
  AzRect r;
  return named(name, &r) ? r.y : -1;
}
static void moves(float x, float y, float dx, float dy, int frames) {   // from there, the finger being down
  for (int i = 1; i <= frames; i++) run(1 / 120.0), touch(AZ_MOVE, x + dx * i / frames, y + dy * i / frames);
}
static void passes(double seconds) {                            // with every frame drawn, as in the app: what can be touched is what was drawn last
  for (int n = (int)(seconds * 120 + .5); n--;) run(1 / 120.0), stand();
}
static bool controls_shown(void) { AzRect r; return named("Appearance", &r) && r.y > 8; }

static void taps_count_while_a_book_still_opens(void) {
  if (windowed) return;
  for (int wait = 0; wait < 5; wait++) {
    AzRect r;
    if (!until(^{ return there("Continue reading"); }) || !named("Continue reading", &r)) return SO(!"the book is there");
    tap(r.x + r.w / 2, r.y + r.h / 2), passes(.05 + wait * .08);
    tap(W / 2, H / 2), passes(.35);
    SO(controls_shown());                                      // the page stepped back at once, and not once all had come to rest
    tap(W / 2, H / 2), passes(.05), tap(W / 2, H / 2), passes(.35);  // two more, one right after the other
    SO(controls_shown());
    while (key(27, false)) go(.7);
    until(^{ return (bool)(place() < 0); }), go(.5);
  }
}
static void a_book_on_its_way_home_comes_back_when_touched(void) {
  if (windowed) return;
  open_pages(4);
  drag(W / 2, 300, 6, 300, true), passes(.10);
  SO(place() < 0);
  tap(W / 2, H * .6f), go(1);
  SO(place() >= 0);
}
// Wherever the finger comes down on it: its handle, what can be pressed, a row that goes sideways, a slider, the ground between them.
static void a_sheet_is_pulled_down_from_anywhere(void) {
  if (windowed || W >= 700) return;
  open_pages(4);
  static const char *const from[] = {NULL, "Pages", "Sepia", "Iowan", "Margins", "Line spacing"};
  for (int i = 0; i < 6; i++) {
    tap(W / 2, H / 2), go(.6);
    if (!press("Appearance")) return SO(!"there are controls");
    go(.8);
    AzRect r;
    float top = y_of("Pages");
    if (!from[i]) r = (AzRect){W / 2 - 10, top - 26, 20, 10};
    else if (!named(from[i], &r)) { SO(!"it is on the sheet"); break; }
    float x = r.x + r.w * .5f, y = r.y + r.h / 2;
    touch(AZ_TOUCH, x, y), moves(x, y, 6, 120, 30);
    float went = y_of("Pages") - top;
    if (went < 104 || went > 121) printf("  from %s it went %.1f of 120\n", from[i] ?: "its handle", went);
    SO(went >= 104 && went <= 121);                            // under the finger, but for what it takes to know where that goes
    moves(x + 6, y + 120, 0, 90, 10), touch(AZ_UP, x + 6, y + 210), go(.8);
    SO(y_of("Pages") < 0);
    tap(W / 2, H / 2), go(.6);
  }
}
static void one_drag_goes_from_a_list_to_its_sheet_and_back(void) {
  if (windowed || W >= 700) return;
  open_pages(4);
  tap(W / 2, H / 2), go(.6), press("Appearance"), go(.8);
  float x = 30, top = y_of("Pages"), row = y_of("Margins");
  float y = row + 20;
  drag(x, y, 0, -60, true), go(1);
  float scrolled = row - y_of("Margins");
  SO(scrolled > 8 && fabsf(y_of("Pages") - top) < 1);           // the list went, and the sheet stayed
  y = y_of("Margins") + 20;
  touch(AZ_TOUCH, x, y), moves(x, y, 0, scrolled + 120, 40);
  float pulled = y_of("Pages") - top;
  SO(pulled > 60 && fabsf(y_of("Margins") - pulled - row) < 2); // the list came to its top, and the sheet went on
  moves(x, y + scrolled + 120, 0, -pulled - scrolled - 20, 40);
  SO(fabsf(y_of("Pages") - top) < 1 && y_of("Margins") < row - 4);   // and the other way round
  touch(AZ_UP, x, y), go(.8);
  SO(fabsf(y_of("Pages") - top) < 1);
}
static void a_sheet_is_caught_on_its_way(void) {
  if (windowed || W >= 700) return;
  open_pages(4);
  tap(W / 2, H / 2), go(.6), press("Appearance"), passes(.12);
  float was = y_of("Pages");
  touch(AZ_TOUCH, W / 2, was - 20), moves(W / 2, was - 20, 0, 40, 6);
  float now_ = y_of("Pages");
  passes(.3);
  SO(now_ > 0 && fabsf(y_of("Pages") - now_) < 1);              // held, it stands still
  touch(AZ_UP, W / 2, was + 20), go(.8);
  SO(y_of("Pages") > 0);
}
