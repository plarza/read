// The ways through the app on a library of its own, and what went wrong once. Part of main.m; under the sanitizers.
static int wrong;
// What isn't so is said, and seen: build/wrong/NAME-LINE.png.
static void not_so(const char *name, int line, const char *what) {
  wrong++;
  const char *on_ = windowed ? "Mac" : W < 600 ? "phone" : "pad";
  printf("%s:%d: %s: not so, on a %s\n", name, line, what, on_);
  save([NSString stringWithFormat:@"build/wrong/%s-%d-%s.png", name, line, on_]);
}
#define SO(what) ((what) ? (void)0 : not_so(__func__, __LINE__, #what))
static bool there(const char *name) {
  AzRect r;
  return named(name, &r);
}
static bool until(bool (^so)(void)) {
  for (int i = 0; i < 512; i++) {
    if (so()) return true;
    run(1 / 60.0), look(), usleep(4000);
  }
  return false;
}
static double place(void) {
  az_lock();
  double p = reader_is_open() && reading() ? read_now(reading()).progress : -1;
  az_unlock();
  return p;
}
static const ReadBook *book(const ReadShelves *s, const char *title) {
  for (int i = 0; i < s->count; i++)
    if (!strcmp(s->books[i].title, title)) return s->books + i;
  return NULL;
}
static bool opened(void) {
  return until(^{ return (bool)(place() >= 0); }) && (go(1), true);
}

// Turned, closed, and the app opened again: the page that was left, from the first frame.
static void a_book_is_where_it_was_left(void) {
  SO(open_book(4));
  SO(opened());
  double from = place();
  for (int i = 0; i < 3; i++) key('r', false), go(.5);
  double left = place();
  SO(left > from);
  again(), stand();
  SO(place() >= 0);
  SO(fabs(place() - left) < 1e-6);
  while (key(27, false)) go(.7);
  SO(until(^{ return (bool)!there("Page"); }));
  again(), stand();
  SO(place() < 0); // and closed it stays closed
  open_book(4);
  SO(opened());
  SO(fabs(place() - left) < 1e-6);
}
static void bigger_letters_stay_at_the_words(void) {
  SO(open_book(0));
  SO(opened());
  az_lock();
  ReadNow n = read_now(reading());
  int part = n.part;
  double at = n.progress, span = n.span;
  bool can = ui_command("bigger");
  az_unlock();
  SO(can);
  go(1);
  az_lock();
  n = read_now(reading());
  az_unlock();
  SO(n.part == part);
  SO(fabs(n.progress - at) <= span * 2);
  az_lock();
  ui_command("actual");
  az_unlock();
  go(1);
}
static void a_page_is_bookmarked_and_unmarked(void) {
  SO(open_book(8));
  SO(opened());
  for (int i = 0; i < 2; i++) {
    az_lock();
    bool was = read_now(reading()).bookmarked;
    ui_command("bookmark");
    az_unlock();
    SO(until(^{
      az_lock();
      bool is = read_now(reading()).bookmarked;
      az_unlock();
      return (bool)(is != was);
    }));
  }
}
// Given by another app: added and opened; the same one again is the same book; what is none says why.
static void a_file_from_elsewhere_opens(void) {
  const ReadShelves *s = read_library(library_);
  int had = s->count;
  aza_snap_drop(s);
  const char *file = made_book(40), *bad = "/etc/hosts";
  for (int i = 0; i < 2; i++) {
    az_lock(), ui_add(&file, 1, true), az_unlock();
    SO(opened());
    s = read_library(library_);
    SO(s->count == had + 1);
    SO(book(s, made_title(40)) != NULL);
    aza_snap_drop(s);
    while (key(27, false)) go(.7);
  }
  az_lock(), ui_add(&bad, 1, true), az_unlock();
  SO(until(^{ return there("OK"); }));
  SO(place() < 0);
  press("OK"), go(1);
  SO(!there("OK"));
}
static void a_word_is_found_in_every_book(void) {
  az_lock();
  bool can = ui_command("find");
  az_unlock();
  SO(can);
  go(1);
  az_lock();
  SO(az_typing());
  az_text_changed("harbour lig");
  az_unlock();
  SO(until(^{ return there(made_title(12)); }));
  while (key(27, false)) go(.7);
}
static void the_light_changes_under_anything(void) {
  for (int i = 0; i < 4; i++) {
    az_lock(), ui_dark(i % 2 == 0), az_unlock(), go(.3);
    if (i == 1) SO(open_book(0)), SO(opened());
  }
}
// Little memory and the way to the background take nothing away that is seen.
static void little_memory_changes_nothing(void) {
  SO(open_book(0));
  SO(opened());
  rest();
  long was = az_drawn_sum();
  double at = place();
  az_lock(), ui_warned(), ui_leaves(), az_unlock();
  read_library_flush(library_, 4096), read_library_woke(library_);
  rest();
  SO(az_drawn_sum() == was);
  SO(place() == at);
}

#include "check-panels.m"
#include "check-reader.m"
#include "check-hands.m"
#include "check-shelf.m"
#include "check-paint.m"
static int check(int only) { // the device, or -1
  static const struct {
    const char *name;
    void (*all)(void);
  } checks[] = {
#define ONE(f) {#f, f}
      ONE(a_book_is_where_it_was_left),
      ONE(bigger_letters_stay_at_the_words),
      ONE(a_page_is_bookmarked_and_unmarked),
      ONE(a_file_from_elsewhere_opens),
      ONE(a_word_is_found_in_every_book),
      ONE(the_light_changes_under_anything),
      ONE(little_memory_changes_nothing),
      ONE(a_line_of_the_contents_goes_there),
      ONE(a_mark_is_taken_out_and_put_back),
      ONE(a_search_left_goes_back),
      ONE(type_is_set_at_every_step_and_kept),
      ONE(each_flick_is_a_page_however_fast),
      ONE(a_touch_while_pages_move_sends_them_on),
      ONE(a_page_put_back_is_still_there),
      ONE(a_long_press_turns_nothing),
      ONE(taps_count_while_a_book_still_opens),
      ONE(a_book_on_its_way_home_comes_back_when_touched),
      ONE(a_sheet_is_pulled_down_from_anywhere),
      ONE(one_drag_goes_from_a_list_to_its_sheet_and_back),
      ONE(a_sheet_is_caught_on_its_way),
      ONE(a_scroll_and_its_pages_agree),
      ONE(a_jump_has_a_way_back),
      ONE(the_keys_go_to_a_chapters_ends),
      ONE(a_selection_is_marked_and_taken_back),
      ONE(nothing_covers_the_page),
      ONE(a_sound_is_played_by_its_page),
      ONE(a_page_on_its_way_can_be_pinched),
      ONE(a_book_from_the_right_has_its_slider_so),
      ONE(a_shelf_is_made_named_and_taken_away),
      ONE(nothing_is_removed_unasked),
      ONE(a_title_is_changed_where_it_stands),
      ONE(an_order_is_kept),
      ONE(a_name_is_found_at_once),
      ONE(the_arrows_reach_every_book),
      ONE(a_kept_cover_is_there_in_its_first_frame),
      ONE(signing_in_goes_to_its_end),
      ONE(settings_stand_where_they_are_read),
      ONE(a_page_is_what_core_graphics_draws),
      ONE(labels_last_until_the_next_frame),
  };
  quiet = true;
  int n = sizeof checks / sizeof *checks;
  for (int d = 0; d < 3; d++)
    for (int i = 0; (only < 0 || d == only) && i < n; i++) @autoreleasepool {
        if (getenv("ONLY") && !strstr(checks[i].name, getenv("ONLY")) && !strstr(getenv("ONLY"), checks[i].name)) continue; // a part of one, or several whole
        device(@(devices[d].name), d == 1), rest(), checks[i].all();
      }
  printf("the interface on a %s, %d checks: %s\n", only < 0 ? "phone, a pad and a Mac" : devices[only].name, n, wrong ? "wrong" : "all is as it should be");
  return wrong != 0;
}
