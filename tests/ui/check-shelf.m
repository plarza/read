// What is done with books on their shelves. Part of check.m.
static void menu_of_(const char *title) {                       // a long press, or the other button
  AzRect r;
  SO(named(title, &r));
  float x = r.x + r.w / 2, y = r.y + r.h / 2;
  if (windowed) az_lock(), app.secondary(x, y), az_unlock();
  else hold(x, y);
  go(.6);
}
static const ReadBook *now_(const char *title, const ReadShelves **s) { aza_snap_drop(*s), *s = read_library(library_); return book(*s, title); }
static bool until_book(const char *title, bool (^so)(const ReadBook *b, const ReadShelves *s)) {
  return until(^{ const ReadShelves *s = NULL; const ReadBook *b = now_(title, &s); bool is = so(b, s); aza_snap_drop(s); return is; });
}
static void the_library(void) { while (key(27, false)) go(.5); az_lock(), app.wheel(AZ_FINGERS, 0, -4000, W / 2, H / 2), app.wheel(AZ_LIFTED, 0, 0, W / 2, H / 2), app.wheel(AZ_STILL, 0, 0, W / 2, H / 2), az_unlock(); go(1); }
static int in_order(const char **out, int most) {               // the books that are on the screen, as they stand
  stand(), az_lock();
  int n = 0, k;
  const AzHot *all = az_hots(&n);
  k = 0;
  for (int i = 0; i < n && k < most; i++) if (all[i].what == 1 && all[i].label) out[k++] = strdup(all[i].label);
  az_unlock();
  return k;
}

static const char *shown_(int k) {                              // what the k-th book on the screen is called
  const char *seen[8], *title = "";
  if (in_order(seen, 8) <= k) return title;
  const ReadShelves *s = read_library(library_);
  for (int i = 0; i < s->count; i++) if (!strncmp(seen[k], s->books[i].title, strlen(s->books[i].title)) && strlen(s->books[i].title) > strlen(title)) title = strdup(s->books[i].title);
  aza_snap_drop(s);
  return title;
}

static void a_shelf_is_made_named_and_taken_away(void) {
  the_library();
  const char *title = shown_(0);
  menu_of_(title); SO(press("Shelves")); go(.6); SO(press("New shelf…")); go(.6);
  az_lock(); SO(az_typing_is("library.shelf")); az_text_changed("  Attic  "); az_unlock();
  SO(press("Save")); go(.6);
  SO(until_book(title, ^(const ReadBook *b, const ReadShelves *s) { for (int i = 0; b && i < b->shelf_count; i++) if (!strcmp(s->shelves[b->shelves[i]].name, "Attic")) return (bool)true; return (bool)false; }));
  SO(press("Attic")); go(.6);
  const char *seen[8];
  SO(in_order(seen, 8) == 1 && !strncmp(seen[0], title, strlen(title)));
  AzRect r;
  SO(named("Attic", &r));
  if (windowed) az_lock(), app.secondary(r.x + r.w / 2, r.y + r.h / 2), az_unlock();
  else hold(r.x + r.w / 2, r.y + r.h / 2);
  go(.6); SO(press("Delete shelf")); go(.6); SO(there("Attic")); SO(press("Delete")); go(1);
  SO(until(^{ return (bool)!there("Attic"); }));
  SO(there(title));                                             // its books stay, and all of them are shown again
}
static void nothing_is_removed_unasked(void) {
  the_library();
  const char *title = shown_(1);
  menu_of_(title); SO(press("Remove from library")); go(.6); SO(press("Cancel")); go(.6);
  SO(there(title));
  menu_of_(title); SO(press("Remove from library")); go(.6); SO(press("Remove")); go(.6);
  SO(until(^{ return (bool)!there(title); }));
}
static void a_title_is_changed_where_it_stands(void) {
  the_library();
  const char *title = shown_(0);
  menu_of_(title); SO(press("Details")); go(1);
  SO(press("Title: ")); go(.3);
  az_lock(); SO(az_typing_is("library.title")); az_text_changed("Another Almanac"), az_text_done(); az_unlock();
  go(.3); SO(press("Finished")); go(.3); SO(press("Done")); go(1);
  SO(until_book("Another Almanac", ^(const ReadBook *b, const ReadShelves *s) { (void)s; return (bool)(b && b->finished); }));
  menu_of_("Another Almanac"); SO(press("Details")); go(1);
  SO(press("Title: ")); go(.3);
  az_lock(), az_text_changed("   "), az_text_done(), az_unlock(), go(.3);   // no book is called nothing
  SO(there("Title: Another Almanac"));
  key(27, false), go(1); SO(!there("Done"));
}
static void an_order_is_kept(void) {
  the_library();
  SO(press("Sort")); go(.6); SO(press("Title")); go(.6);
  for (int turn = 0; turn < 2; turn++) {
    const char *seen[8];
    int n = in_order(seen, 8);
    SO(n > 1);
    for (int i = 1; i < n; i++) SO(read_compare_titles(seen[i - 1], seen[i]) <= 0);
    if (!turn) again(), rest();
  }
  SO(press("Sort")); go(.6); SO(press("Recently read")); go(.6);
}
// The first answers are there in the frame after the letter.
static void a_name_is_found_at_once(void) {
  the_library();
  az_lock(), ui_command("find"), az_unlock(), go(1);
  az_lock(), az_text_changed("almanac fenwick"), az_unlock();
  run(1 / 120.0); SO(there(made_title(0))); go(1); SO(!there(made_title(6)));
  az_lock(), az_text_changed("ÁLMANAC"), az_unlock();
  run(1 / 120.0); SO(there(made_title(0)));
  SO(key('\n', false)); SO(opened());
}
static void the_arrows_reach_every_book(void) {
  the_library();
  if (!windowed) return;
  for (int i = 0; i < 200; i++) key('r', false), run(1 / 60.0);
  go(1);
  const char *seen[64];
  int n = in_order(seen, 64);
  const ReadShelves *s = read_library(library_);
  SO(n > 0 && n < s->count + 1);
  aza_snap_drop(s);
  SO(key('\n', false)); SO(opened());
}

// Covers that were kept are there in the very frame they are wanted in, whatever took them from memory.
#define Rect AzRect
#include "covers.h"
#undef Rect
static bool all_printed(void) {                                 // each book on the screen has its picture, whole
  const ReadShelves *s = read_library(library_);
  const char *seen[8];
  int n = in_order(seen, 8), there_ = 0;
  for (int i = 0; i < n; i++) {
    const ReadBook *b = NULL;
    for (int k = 0; k < s->count; k++) if (!strncmp(seen[i], s->books[k].title, strlen(s->books[k].title)) && (!b || strlen(s->books[k].title) > strlen(b->title))) b = s->books + k;
    if (!b) continue;
    az_lock(); AzBook as = book_of(b, 160, false); az_unlock();
    there_ += as.front.layer >= 0 && as.front.in >= 1;
  }
  aza_snap_drop(s);
  return n > 2 && there_ == n;
}
static void a_kept_cover_is_there_in_its_first_frame(void) {
  the_library();
  SO(until(^{ return all_printed(); }));                        // made, and kept
  usleep(256 * 1024);                                           // the last of them is written once it is shown
  az_lock(), covers_forget(), az_unlock();
  look();
  SO(all_printed());
}

static bool says(const char *words) {                           // the settings and the questions are drawn, not touched: what is drawn is looked for by its letters
  AzRect r;
  return named(words, &r);
}
// Signed out elsewhere the library itself says so, and a touch on that begins signing in; then whose account it is is asked, and nothing is signed in unasked.
static void signing_in_goes_to_its_end(void) {
  the_library();
  pretend(library_, "away"), go(.5);
  SO(press("This device was signed out in the aza app")); go(1);
  pretend(library_, "asking"), go(1);
  if (windowed) SO(says("QR code to sign in to Read"));
  pretend(library_, "whose"), go(1);
  SO(says("No")); SO(press("Yes, sign in")); go(1);
  SO(!there("Yes, sign in"));
  pretend(library_, "in"), pretend(library_, "synced"), go(1);
  SO(!there("This device was signed out in the aza app"));
  pretend(library_, "full"), go(.5); SO(there("Your aza account is full."));
  pretend(library_, "newer"), go(.5); SO(there("Another device has a newer Read."));
  pretend(library_, "synced"), go(.5); SO(!there("Another device has a newer Read."));
  // One that comes to nothing says why, and leaves the library as it was.
  pretend(library_, "out"), go(.5);
  az_lock(), settings_open("account"), az_unlock(), go(1);
  pretend(library_, "asking"), go(1), pretend(library_, "failed"), go(1);
  SO(press("OK")); go(1);
  SO(there("Sort"));
  // And the next time it is begun anew, whatever went wrong the last time.
  az_lock(), settings_open("account"), az_unlock(), go(1);
  pretend(library_, "out"), go(1), pretend(library_, "asking"), go(1), pretend(library_, "whose"), go(1);
  SO(there("Yes, sign in")); SO(press("No")); go(1); SO(!there("Yes, sign in"));
}
// The settings keep clear of an island and of long rows, and there is a way out of them wherever there is room for one.
static void settings_stand_where_they_are_read(void) {
  the_library();
  az_lock(), ui_command("settings"), az_unlock(), go(1);
  AzRect row, out;
  SO(named("Sign in with aza", &row) && row.w <= 592 && row.x >= safe().x);
  if (W >= 700) SO(named("Close", &out) && out.w >= 36), press("Close"), go(1), SO(!there("Sign in with aza"));
}
