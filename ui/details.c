// One book, to read about and to correct: its cover, title and author, how far through it is, what was marked, its shelves, its file. And the name of a shelf. On a phone a
// sheet that goes with the finger, in a window a card in the middle.
#include "shelf.h"
#include <time.h>

enum { D_DONE = H_DETAILS, D_COVER, D_TITLE, D_AUTHOR, D_SHELF, D_FINISHED, D_REMOVE, D_GROUND, N_FIELD, N_SAVE, N_CANCEL, N_GROUND };
static const char TITLE[] = "library.title", AUTHOR[] = "library.author", SHELF_NAME[] = "library.shelf";

static struct { char id[96], title[1024], author[1024]; AzSheet sheet; AzScroll list; bool open; } its;
static struct { char shelf[40], book[96], text[256]; Spring in; bool open; } naming;

// The switches: each stands as things are when the page opens, and moves only once it is changed.
enum { KNOBS = 64 };
static struct { int i; Spring at; } knobs[KNOBS];
static float knob(int i, bool on_) {
  typeof(*knobs) *k = knobs + (i & (KNOBS - 1));
  if (k->i != i + 1) *k = (typeof(*knobs)){i + 1, {on_, on_, 0}};
  if (k->at.to != on_) k->at.to = on_, on.moving = true;
  return clampf(k->at.at, 0, 1);
}

bool details_on(void) { return its.open || naming.open; }
float details_over(void) { return clampf(fmaxf(its.sheet.in.at, naming.in.at), 0, 1); }

// ---- the book's

static void save(void) {
  const ReadBook *b = read_book(mine, its.id);
  if (!b) return;
  AzaStr t = aza_trim(aza_str(its.title)), a = aza_trim(aza_str(its.author));
  char title[1024], author[1024];
  snprintf(title, sizeof title, "%.*s", AZA_ARG(t));
  snprintf(author, sizeof author, "%.*s", AZA_ARG(a));
  if (*title && strcmp(title, b->title)) read_set_title(library, b->id, title);
  if (strcmp(author, b->author)) read_set_author(library, b->id, author);
}
static void close_(void) {
  if (!its.open) return;
  if (az_typing_is(TITLE) || az_typing_is(AUTHOR)) az_type_end();
  save();
  its.open = false;
  its.sheet.in.to = 0;
}
void details_open(const char *id) {
  if (!mine) order_look();
  const ReadBook *b = read_book(mine, id);
  if (!b) return;
  az_type_end();
  az_copy_text(its.id, sizeof its.id, b->id);
  az_copy_text(its.title, sizeof its.title, b->title);
  az_copy_text(its.author, sizeof its.author, b->author);
  az_scroll_reset(&its.list);
  memset(knobs, 0, sizeof knobs);
  its.open = true;
  its.sheet.in.to = 1;
  az_wake();
}
static char removing[96];
static void remove_(bool yes) {
  if (!yes) return;
  if (its.open && !strcmp(its.id, removing)) az_type_end(), its.open = false, its.sheet.in.to = 0;
  read_remove(library, removing);
  az_felt(AZ_DONE);
}
void ask_remove(const char *id) {
  const ReadBook *b = read_book(mine, id);
  if (!b) return;
  az_copy_text(removing, sizeof removing, b->id);
  question(&(Question){.title = kept_format("Remove “%s”?", b->title), .words = mine->account == READ_SIGNED_IN ? "It’s removed from all your devices, with its highlights and bookmarks." : "Its highlights and bookmarks go with it.", .yes = "Remove", .no = "Cancel", .red = true, .did = remove_});
}
static void remove_shelf(bool yes) {
  if (yes) read_remove_shelf(library, removing), az_felt(AZ_DONE);
}
void ask_remove_shelf(int n) {
  az_copy_text(removing, sizeof removing, mine->shelves[n - ON_SHELF].id);
  question(&(Question){.title = kept_format("Delete “%s”?", filter_name(n)), .words = "The books stay in your library.", .yes = "Delete", .no = "Cancel", .red = true, .did = remove_shelf});
}

static const float TOP = 56, BOOK_HIGH = 198, BOOK_WIDE = 150, ROW = 52, GAP = 20, FIGURES = 80;
static Rect card(void) {                                      // where it stands once it is there
  if (!on.wide && !on.roomy) return (Rect){0, on.top, on.w, on.h - on.top};
  float w = 460, h = fminf(720, on.h - on.top - on.foot - 48);
  return (Rect){roundf((on.w - w) / 2), roundf(on.top + (on.h - on.top - on.foot - h) / 2), w, h};
}
static bool sheets(void) { return !on.wide && !on.roomy; }
static TextStyle faded(TextStyle t, float a) {
  t.color.a *= a;
  return t;
}
static Color raised(int n) { return az_ground_color(n); }
static const char *size_text(int64_t bytes) {
  double n = (double)bytes;
  if (n < 1e6) return kept_format("%.0f KB", fmax(1, n / 1e3));
  if (n < 1e9) return kept_format(n < 1e8 ? "%.1f MB" : "%.0f MB", n / 1e6);
  return kept_format("%.2f GB", n / 1e9);
}
static const char *day_text(int64_t ms) {
  time_t t = (time_t)(ms / 1000);
  struct tm day;
  char out[48];
  localtime_r(&t, &day);
  strftime(out, sizeof out, "%-d %b %Y", &day);
  return kept(out);
}

// Words that can be changed where they stand. Not touched they are what they are; touched they are a field.
static float words_at(const char *id, const char *text, const char *hint, float x, float y, float w, TextStyle t, float step, int lines, int what, float a, bool draw) {
  bool typing = az_typing_is(id);
  float high = step;
  if (typing) {
    high = step + 14;
    if (!draw) return high;
    Rect r = {x, y, w, high};
    az_fill(r, 12, fade(raised(2), a));
    t.flags = 0, t.max = w - 28;
    float wide = fminf(az_text_width(text, (TextStyle){.size = t.size, .weight = t.weight}), w - 28);
    az_field(x + fmaxf(14, (w - wide) / 2), y + high / 2 + t.size * .35f, text, t);
    az_hot(r, what, 0, hint);
    return high;
  }
  bool none = !*text;
  if (none) t.color = role(FAINT);
  char line[512];
  const char *rest = none ? hint : text;
  int n = 0;
  for (; n < lines && *rest; n++) {
    int k = az_text_line(rest, w - 8, t);
    bool last = n == lines - 1;
    if (draw) {
      if (last) az_copy_text(line, sizeof line, rest);
      else snprintf(line, sizeof line, "%.*s", k, rest);
      az_text(x + w / 2, y + (float)n * step + step * .5f + t.size * .36f, line, faded(in_middle(within(t, w - 8)), a));
    }
    rest += k;
    while (*rest == ' ') rest++;
  }
  high = (float)(n ? n : 1) * step;
  if (draw) {
    Rect r = {x, y - 4, w, high + 8};
    if (r.h < 44) r.y -= (44 - r.h) / 2, r.h = 44;            // room for a finger
    az_ground(r, 14, what, 0, false, a);
    az_hot(r, what, 0, kept_format("%s: %s", hint, text));
  }
  return high;
}

static float content(const ReadBook *b, float x, float y, float w, float a, bool draw) {   // gives back how high it is
  float from = y;
  y += BOOK_HIGH + 26;                                        // the book itself is drawn by whoever calls
  y += words_at(TITLE, its.title, "Title", x, y, w, type(22, 740, INK), 28, 4, D_TITLE, a, draw) + 4;
  y += words_at(AUTHOR, its.author, "Author", x, y, w, type(16, 450, QUIET), 24, 2, D_AUTHOR, a, draw) + GAP + 4;

  if (draw) {
    az_fill((Rect){x, y, w, FIGURES}, 18, fade(raised(2), a));
    const char *values[] = {b->finished ? "Done" : percent_of(b), count_of(b->highlight_count, "", ""), count_of(b->bookmark_count, "", "")}, *names[] = {"Progress", b->highlight_count == 1 ? "Highlight" : "Highlights", b->bookmark_count == 1 ? "Bookmark" : "Bookmarks"};
    for (int i = 0; i < 3; i++) {
      float m = x + w * ((float)i * 2 + 1) / 6;
      az_text(m, y + 38, values[i], faded(in_middle(numbers(type(20, 700, INK))), a));
      az_text(m, y + 59, names[i], faded(in_middle(type(12.5f, 460, QUIET)), a));
      if (i) az_fill((Rect){x + w * (float)i / 3, y + 24, .5f, 32}, 0, fade(role(LINE), a));
    }
  }
  y += FIGURES + GAP;

  if (mine->shelf_count) {
    if (draw) az_text(x + 4, y + 13, "Shelves", faded(type(14, 600, QUIET), a));
    y += 26;
    float high = ROW * (float)mine->shelf_count;
    if (draw) az_fill((Rect){x, y, w, high}, 18, fade(raised(2), a));
    for (int i = 0; draw && i < mine->shelf_count; i++) {
      bool there = false;
      for (int32_t k = 0; k < b->shelf_count; k++) there |= b->shelves[k] == i;
      float m = y + ROW * ((float)i + .5f);
      if (m < -ROW || m > on.h + ROW) continue;
      if (i) az_fill((Rect){x + 16, y + ROW * (float)i, w - 16, .5f}, 0, fade(role(LINE), a));
      az_text(x + 16, m + 5.5f, mine->shelves[i].name, faded(within(type(15.5f, 480, INK), w - 100), a));
      az_switch(x + w - 16 - 52, m, knob(i + 1, there), a, az_pressed(D_SHELF, i));
      az_hot((Rect){x, m - ROW / 2, w, ROW}, D_SHELF, i, mine->shelves[i].name);
    }
    y += high + GAP;
  }

  const char *facts[5][2] = {{"Finished", NULL}, {"Format", b->format == READ_PDF_FILE ? "PDF" : "EPUB"}, {"Size", size_text(b->size)}, {"Added", day_text(b->added)}, {"Last read", b->read && b->started ? ago(b->read) : NULL}};
  int n = facts[4][1] ? 5 : 4;
  if (draw) az_fill((Rect){x, y, w, ROW * (float)n}, 18, fade(raised(2), a));
  for (int i = 0; draw && i < n; i++) {
    float m = y + ROW * ((float)i + .5f);
    if (i) az_fill((Rect){x + 16, y + ROW * (float)i, w - 16, .5f}, 0, fade(role(LINE), a));
    az_text(x + 16, m + 5.5f, facts[i][0], faded(type(15.5f, 480, INK), a));
    if (i) az_text(x + w - 16, m + 5.5f, facts[i][1], faded(at_right(numbers(type(15, 430, QUIET))), a));
    else {
      az_switch(x + w - 16 - 52, m, knob(0, b->finished), a, az_pressed(D_FINISHED, 0));
      az_hot((Rect){x, m - ROW / 2, w, ROW}, D_FINISHED, 0, "Finished");
    }
  }
  y += ROW * (float)n + GAP;
  if (draw) {
    Rect r = {x, y, w, ROW};
    az_fill(r, 18, fade(raised(2), a));
    az_ground(r, 18, D_REMOVE, 0, false, a);
    az_text(x + 16, y + ROW / 2 + 5.5f, "Remove from library", faded(type(15.5f, 520, RED), a));
    az_hot(r, D_REMOVE, 0, "Remove from library");
  }
  return y + ROW + GAP - from;
}

static void draw_book(const ReadBook *b, Rect r, float a) {   // it stands at the head of the card, and scrolls with it
  float shape = book_shape(b), high = fminf(BOOK_HIGH, BOOK_WIDE / shape), x = r.x + r.w / 2, foot = r.y + TOP + BOOK_HIGH - its.list.at - (BOOK_HIGH - high) / 2;
  Room room = library_room();
  room.before = (Vec2){x - on.w / 2, 0};
  book_of(b, high, true);
  books_wait();
  int scene = az_scene_begin(on.w, on.h, room);
  Rect front = {x - high * shape / 2, foot - high, high * shape, high};
  if (foot > r.y - 20) {
    AzBook book = book_of(b, high, true);
    float in = az_sprung(D_COVER, 0), up = on.wide ? az_raised(D_COVER, 0, az_under_mouse(D_COVER, 0)) : 0;
    Pose p = {.at = {x - on.w / 2, on.h / 2 - foot, (in * .10f + up * .06f) * high}, .yaw = .30f * (1 - .4f * in)};
    if (up > 0 && on.px >= 0 && !az_still) p.yaw += clampf((on.px - x) / front.w, -.6f, .6f) * .4f * up, p.pitch += clampf((on.py - foot + high / 2) / high, -.6f, .6f) * .2f * up;
    int body = az_book(&book, p, high, 1);
    az_book_shade(body, high * .05f, 1);
    front = az_book_front(body);
  }
  az_scene_end();
  az_scene_image((Rect){0, 0, on.w, on.h}, scene, a);
  float cx = front.x + front.w, cy = front.y + front.h;
  Rect round_ = {cx - 19, cy - 19, 32, 32};
  az_shadow((Rect){round_.x, round_.y + 2, 32, 32}, 16, 8, fade(BLACK, .28f * a));
  az_fill(round_, 16, fade(role(INK), a));
  az_icon(AZ_PENCIL, cx - 3, cy - 3, 13.5f, fade(role(GROUND), a));
  az_hot((Rect){front.x - 6, front.y - 6, front.w + 24, front.h + 24}, D_COVER, 0, "Change cover");
}

static void draw_details(void) {
  const ReadBook *b = read_book(mine, its.id);
  float in = its.sheet.in.at;
  if (!b || in < .004f) return az_scene_skip();
  Rect r = card();
  bool sheet = sheets();
  float a = sheet && !az_still ? 1 : ease(in, 0, 1), q = clampf(in, 0, 1);
  if (sheet && !(az_still && !its.sheet.held)) r.y += az_sheet_top(&its.sheet, r.h + 10);
  else if (!az_still) r.y += (1 - q) * 14;
  az_fill((Rect){0, 0, on.w, on.h}, 0, fade(BLACK, (on.dark ? .55f : .30f) * q));
  if (its.open) az_cover(true);
  AzMark before = az_mark();
  if (!sheet) az_shadow((Rect){r.x, r.y + 18, r.w, r.h}, 28, 56, fade(BLACK, (on.dark ? .6f : .24f) * a));
  Rect body = sheet ? (Rect){r.x, r.y, r.w, r.h + 64} : r;    // its lower corners are never seen
  az_fill(body, 32, fade(raised(1), a));
  az_hot(r, D_GROUND, 0, "");
  Rect view = {r.x, r.y, r.w, r.h};
  int begun = az_card_begin();
  float x = r.x + 20, w = r.w - 40;
  draw_book(b, r, a);                                         // its shadow lies under the words
  float high = content(b, x, r.y + TOP - its.list.at, w, a, true);
  Rect strip = {r.x, r.y, r.w, TOP};
  float over_ = ease(its.list.at, 0, 24) * a;
  az_fill(strip, 0, fade(raised(1), over_));
  az_gradient((Rect){r.x, r.y + TOP, r.w, 14}, 0, fade(raised(1), over_), fade(raised(1), 0), 0, 1);
  if (sheet) az_fill((Rect){r.x + r.w / 2 - 18, r.y + 8, 36, 5}, 2.5f, fade(role(FAINT), a));
  TextStyle done = type(16, 640, INK);
  float wide = az_text_width("Done", done);
  Rect end = {r.x + r.w - 20 - wide - 24, r.y + 14, wide + 24, 34};
  az_fill(end, 17, fade(raised(2), a));
  az_ground(end, 17, D_DONE, 0, false, a);
  az_text(end.x + 12, end.y + 22.6f, "Done", faded(done, a));
  az_hot((Rect){end.x - 6, end.y - 5, end.w + 12, 44}, D_DONE, 0, "Done");
  if (its.open) az_scroll_area(&its.list, (Rect){view.x, view.y + TOP, view.w, view.h - TOP}, high + TOP + (sheet ? on.foot : 4) - r.h);
  az_card_end(begun, body, 32, 1, (Vec2){0, 0});
  if (!its.open) az_unmark(before);
}

// ---- a shelf's name

void name_shelf(const char *shelf, const char *book) {
  if (!mine) order_look();
  naming.open = true;
  naming.in.to = 1;
  az_copy_text(naming.shelf, sizeof naming.shelf, shelf ? shelf : "");
  az_copy_text(naming.book, sizeof naming.book, book ? book : "");
  *naming.text = 0;
  for (int32_t i = 0; shelf && i < mine->shelf_count; i++)
    if (!strcmp(mine->shelves[i].id, shelf)) az_copy_text(naming.text, sizeof naming.text, mine->shelves[i].name);
  az_type(SHELF_NAME, naming.text, false);
  az_wake();
}
static void naming_away(void) {
  naming.open = false;
  naming.in.to = 0;
  if (az_typing_is(SHELF_NAME)) az_type_end();
}
static bool can_name(void) { return aza_trim(aza_str(naming.text)).length > 0; }
static void name_it(void) {
  AzaStr t = aza_trim(aza_str(naming.text));
  if (!t.length) return az_felt(AZ_NO);
  char name[256], id[37];
  snprintf(name, sizeof name, "%.*s", AZA_ARG(t));
  if (*naming.shelf) read_rename_shelf(library, naming.shelf, name);
  else {
    read_add_shelf(library, name, *naming.book ? naming.book : NULL, id);
    shelf_show(id);
    if (*naming.book) say(kept_format("On “%s”", name));
  }
  az_felt(AZ_DONE);
  naming_away();
}
static void draw_naming(void) {
  float q = clampf(naming.in.at, 0, 1), a = ease(q, 0, 1);
  if (q < .004f) return;
  float w = fminf(on.w - 32, 360), h = 188;
  Rect r = {roundf((on.w - w) / 2), roundf(on.wide ? on.h * .42f - h / 2 : on.top + fminf(72, on.h * .08f)) + (az_still ? 0 : (1 - q) * 12), w, h};   // above the keyboard, however high that is
  az_fill((Rect){0, 0, on.w, on.h}, 0, fade(BLACK, (on.dark ? .5f : .28f) * a));
  if (naming.open) az_cover(true);
  AzMark before = az_mark();
  az_shadow((Rect){r.x, r.y + 14, r.w, r.h}, 28, 44, fade(BLACK, (on.dark ? .6f : .22f) * a));
  az_fill(r, 28, fade(raised(1), a));
  az_hot(r, N_GROUND, 0, "");
  float x = r.x + 20, in = r.w - 40;
  az_text(x + 4, r.y + 37, *naming.shelf ? "Rename shelf" : "New shelf", faded(type(19, 700, INK), a));
  Rect field = {x, r.y + 56, in, 48};
  az_fill(field, 24, fade(raised(2), a));
  TextStyle t = faded(type(16.5f, 500, INK), a);
  t.max = in - 40;
  if (!*naming.text) az_text(field.x + 22, field.y + 30, "By the sea", faded(type(16.5f, 460, FAINT), a));
  if (az_typing_is(SHELF_NAME)) az_field(field.x + 20, field.y + 30, naming.text, t);
  else if (*naming.text) az_text(field.x + 20, field.y + 30, naming.text, t);
  az_hot(field, N_FIELD, 0, "Name");
  float half = (in - 10) / 2, y = r.y + h - 20 - 44;
  az_pill((Rect){x, y, half, 44}, AZ_NONE, "Cancel", false, a, N_CANCEL, 0);
  az_pill((Rect){x + half + 10, y, half, 44}, AZ_NONE, "Save", true, a * (can_name() ? 1 : .4f), N_SAVE, 0);
  if (!naming.open) az_unmark(before);
}

// ---- what library.c asks

void details_draw(void) {
  if (its.sheet.in.at > .002f) draw_details();
  else az_scene_skip();
  draw_naming();
}
bool details_step(float dt) {
  if (its.open && mine && !read_book(mine, its.id)) its.open = false, its.sheet.in.to = 0;   // another device removed it
  bool moving = az_sheet_step(&its.sheet, dt);
  for (int i = 0; i < KNOBS && its.sheet.in.at > 0; i++) moving |= knobs[i].i && az_moves(&knobs[i].at, dt, AZ_FEEL_ROW);
  return az_moves(&naming.in, dt, AZ_FEEL_ALERT) || moving;
}
int details_layers(AzLayer *out, int most) {
  int n = 0;
  if (its.open && n < most) out[n++] = (AzLayer){"Details", close_, NULL, true};
  if (its.open && (az_typing_is(TITLE) || az_typing_is(AUTHOR)) && n < most) out[n++] = (AzLayer){"Words", az_type_end, NULL, false};
  if (naming.open && n < most) out[n++] = (AzLayer){"Name", naming_away, NULL, false};
  return n;
}
static void pulled(const AzHand *h) {
  az_sheet_hand(&its.sheet, h, card().h + 10);
  if (h->phase >= AZ_UP && its.sheet.in.to <= 0) its.sheet.in.to = 1, close_();
}
AzGrab details_grab(const AzHand *h) { return its.open && !naming.open && sheets() && h->way == AZ_PULLED ? pulled : NULL; }
void details_act(AzHot h) {
  const ReadBook *b = read_book(mine, its.id);
  switch (h.what) {
  case D_DONE: close_(); break;
  case D_COVER: host.wish(UI_PICK_COVER, its.id, h.r); break;
  case D_TITLE: az_type(TITLE, its.title, false); break;
  case D_AUTHOR: az_type(AUTHOR, its.author, false); break;
  case D_SHELF:
    if (!b || h.n >= mine->shelf_count) break;
    bool there = false;
    for (int32_t k = 0; k < b->shelf_count; k++) there |= b->shelves[k] == h.n;
    read_put_on_shelf(library, b->id, mine->shelves[h.n].id, !there);
    az_felt(AZ_TICK);
    break;
  case D_FINISHED:
    if (b) read_set_finished(library, b->id, !b->finished), az_felt(AZ_TICK);
    break;
  case D_REMOVE: ask_remove(its.id); break;
  case N_FIELD: az_type(SHELF_NAME, naming.text, false); break;
  case N_SAVE: name_it(); break;
  case N_CANCEL: naming_away(); break;
  default: az_type_end();
  }
}
bool details_key(int key) {
  if (naming.open) return key == '\n' && (name_it(), true);
  return false;
}
AzValue details_value(int what, int n) {
  const ReadBook *b = read_book(mine, its.id);
  bool there = false;
  for (int32_t k = 0; b && what == D_SHELF && k < b->shelf_count; k++) there |= b->shelves[k] == n;
  if (what == D_SHELF || what == D_FINISHED) return (AzValue){.kind = AZ_SWITCH, .on = what == D_SHELF ? there : b && b->finished};
  return (AzValue){};
}
void details_typed(const char *id, const char *text, bool done) {
  if (!strcmp(id, SHELF_NAME)) {
    az_copy_text(naming.text, sizeof naming.text, text);
    if (done && az_returned && naming.open) {
      if (can_name()) name_it();
      else az_type(SHELF_NAME, naming.text, false);
    }
    return;
  }
  bool title = !strcmp(id, TITLE);
  if (!title && strcmp(id, AUTHOR)) return;
  az_copy_text(title ? its.title : its.author, sizeof its.title, text);
  if (!done) return;
  const ReadBook *b = read_book(mine, its.id);
  if (title && b && !aza_trim(aza_str(its.title)).length) az_copy_text(its.title, sizeof its.title, b->title);   // no book is called nothing
  save();
}
void details_close(void) {
  if (naming.open) naming_away();
  close_();
  its.sheet = (AzSheet){};
  naming.in = (Spring){};
}
