// Contents, marks, search and how a book is set. Part of check.m.
#define Rect AzRect
#include "app.h"
#undef Rect
static int marks_of(const char *title, bool highlights) { const ReadShelves *s = read_library(library_); const ReadBook *b = book(s, title); int n = !b ? -1 : highlights ? b->highlight_count : b->bookmark_count; aza_snap_drop(s); return n; }
static void a_line_of_the_contents_goes_there(void) {
  open_book(0); SO(opened());
  az_lock(); ui_command("contents"); az_unlock(); go(1);
  const ReadContent *all;
  az_lock(); int n = read_contents(reading(), &all); int to = n / 2; char name[300]; strlcpy(name, all[to].title, sizeof name); double at = all[to].progress; az_unlock();
  SO(n > 2); SO(press(name)); go(1);
  SO(fabs(place() - at) < .01); SO(!panel_now());
  az_lock(); SO(read_now(reading()).can_return); az_unlock();
}
static void a_mark_is_taken_out_and_put_back(void) {
  open_book(0); SO(opened());
  int had = marks_of(made_title(0), true);
  SO(had > 0);
  az_lock(); ui_command("contents"); az_unlock(); go(1);
  SO(press("Highlights")); go(1);
  if (windowed) { AzRect r; SO(named("Change colour", &r)); az_lock(), app.secondary(r.x + 60, r.y), az_unlock(); }
  else { SO(press("Change colour")); }
  go(1); SO(press("Remove highlight")); go(.5);
  SO(until(^{ return (bool)(marks_of(made_title(0), true) == had - 1); }));
  SO(press("Undo")); SO(until(^{ return (bool)(marks_of(made_title(0), true) == had); }));
}
static void a_search_left_goes_back(void) {                   // the arrows show each match; escape is back where one was, return stays
  open_book(0); SO(opened());
  double from = place();
  for (int i = 0; i < 2; i++) {
    az_lock(), ui_command("find"), az_unlock(), go(1);
    az_lock(), az_text_changed("kettle"), az_unlock();
    SO(until(^{ az_lock(); int n, found = 0; const AzHot *all = az_hots(&n); for (int k = 0; k < n; k++) found |= all[k].label && strcasestr(all[k].label, "kettle") != NULL; az_unlock(); stand(); return (bool)found; }));
    for (int k = 0; k < 24; k++) key('d', false), run(.05);   // so far that it is another page
    go(1);
    SO(place() != from);
    key(i ? '\n' : 27, false), go(1);
    if (!i && !windowed && panel_now()) key(27, false), go(1);
    az_lock(); double page = read_now(reading()).span; az_unlock();
    SO(!panel_now()); SO(i ? place() != from : fabs(place() - from) < page);
  }
}
static void type_is_set_at_every_step_and_kept(void) {
  open_book(0); SO(opened());
  az_lock(); ui_command("actual"); float size = typography().size; panel_open(PANEL_LOOK); az_unlock(); go(1);
  SO(press("Larger text")); go(.3); SO(typography().size == size + 1);
  AzRect r; SO(named("Larger text", &r)); touch(AZ_TOUCH, r.x + 20, r.y + 20), go(1.1), touch(AZ_UP, r.x + 20, r.y + 20), go(.3);
  float held = typography().size; SO(held >= size + 4 && held <= size + 7);
  az_lock(); ReadTypography kept = read_typography(!windowed); SO(kept.size == held); ui_command("actual"); az_unlock(); go(.5);
  SO(typography().size == size);
}
