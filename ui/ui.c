// The whole of it: what is on the screen from the bottom up, and which of its parts a finger, a wheel, a key or a command is for.
#include "app.h"

Screen on = {.px = -1, .py = -1};
ReadLibrary *library;
const ReadShelves *shelves;
UiHost host;

static const ReadShelves *drawn;                              // what the frame drawn last shows: its strings are still pointed to
static bool wide_, dark_;                                     // a window; the system's own light is dark
static int frames;

static void set_well(char *out, size_t room, const char *text) {   // can't: can’t
  size_t n = 0;
  for (const char *s = text; *s && n + 4 < room; s++) {
    bool inside = *s == '\'' && s > text && ((s[-1] | 32) >= 'a' && (s[-1] | 32) <= 'z') && ((s[1] | 32) >= 'a' && (s[1] | 32) <= 'z');
    if (inside) memcpy(out + n, "’", 3), n += 3;
    else out[n++] = *s;
  }
  while (n && n + 4 >= room && ((uint8_t)out[n - 1] & 0xc0) == 0x80) n--;   // cut short: not inside a letter
  out[n] = 0;
}
const char *well_set(const char *text) {
  char out[2048];
  set_well(out, sizeof out, text);
  return kept(out);
}
void say(const char *text) { az_say(well_set(text), NULL, NULL); }

// ---- how all of it looks: the theme and the colour, kept under the keys every aza app has

static bool is(const char *a, const char *b) { return !strcmp(a, b); }
static void look_again(void) {
  AzaBuf mode = {}, accent = {};
  read_pref("appearance", &mode);
  read_pref("accent", &accent);
  const char *m = mode.length ? mode.at : "system";
  bool was = on.dark, black = is(m, "oledDark");
  on.dark = is(m, "light") ? false : is(m, "dark") || black ? true : dark_;
  on.black = on.dark && (!wide_ || black);
  unsigned hex = 0xffffff;
  if (accent.length != 6 || sscanf(accent.at, "%6x", &hex) != 1) hex = 0xffffff;
  on.accent = hex;
  az_skin_plain(!on.dark);
  aza_free(&mode);
  aza_free(&accent);
  ReadTypography now = typography();
  if (was != on.dark && reading()) read_restyle(reading(), &now, on.dark);   // paper that follows the theme
  az_wake();
}
void theme_changed(void) { look_again(); }
void ui_dark(bool dark) {
  dark_ = dark;
  if (library) look_again();
}

// The status bar, the window's buttons and the system's own sheets are as light as what is seen: the paper, while a book is open. They are told again when that turns.
static UiHost real;                                           // `host` goes through here
static char bars[4];
static bool told_light;
static void wish(UiWish w, const char *text, Rect r) {
  if (w != UI_BARS) return real.wish(w, text ? text : "", r);
  bool was = az_light;
  az_copy_text(bars, sizeof bars, text ? text : "");
  told_light = reader_in() > .5f && reading() ? !read_colours(reading()).dark : !on.dark;
  az_skin_plain(told_light);
  real.wish(w, bars, r);
  az_skin_plain(was);
}
static void bars_again(void) {
  if (told_light != (reader_in() > .5f && reading() ? !read_colours(reading()).dark : !on.dark)) wish(UI_BARS, bars, (Rect){});
}

// ---- a question, or something that has to be said

enum { H_YES = H_FIRST, H_NO, H_ASKED };
static struct {
  Question q;
  char title[512], words[2048], yes[64], no[64];
  Spring in;
} asked;
bool question_on(void) { return asked.in.to > 0; }
void question(const Question *q) {
  az_hand_ends();
  az_type_end();
  az_choices_close();
  az_menu_close();
  Question own = *q;                                          // its words may be the last one's
  set_well(asked.title, sizeof asked.title, q->title ? q->title : "");
  set_well(asked.words, sizeof asked.words, q->words ? q->words : "");
  az_copy_text(asked.yes, sizeof asked.yes, q->yes ? q->yes : "OK");
  az_copy_text(asked.no, sizeof asked.no, q->no ? q->no : "");
  own.title = asked.title, own.words = asked.words, own.yes = asked.yes, own.no = q->no ? asked.no : NULL;
  asked.q = own;
  asked.in.to = 1;
  az_wake();
}
void question_away(void) { asked.in.to = 0; }
static void answer(bool yes) {
  if (!question_on()) return;
  asked.in.to = 0;                                            // first: what it does may ask something else
  if (asked.q.did) asked.q.did(yes);
}
static void answer_no(void) { answer(!asked.q.no); }          // where there is only one button every way out is that one

static void question_draw(void) {
  float in = clampf(asked.in.at, 0, 1), a = ease(in, 0, 1);
  if (in < .004f) return;
  const Question *q = &asked.q;
  float wide = fminf(on.w - 40, 344), inner = wide - 48, step = 20;
  TextStyle title = within(type(19, 700, INK), inner), words = type(15, 430, QUIET), button = type(16, 620, INK);
  bool two = q->no != NULL, stacked = two && fmaxf(az_text_width(q->yes, button), az_text_width(q->no, button)) + 36 > (inner - 10) / 2;
  float said = *q->words ? az_paragraph(0, 0, inner, q->words, words, step, false) : 0;
  float titled = *q->title ? az_paragraph(0, 0, inner, q->title, title, 24, false) : 0;
  float more = q->more ? q->more((Rect){0, 0, inner, 0}, 1, false) : 0, buttons = stacked ? 104 : 48;
  float most = on.h - on.top - on.foot - 32, high = fminf(24 + titled + (said ? 8 + said : 0) + (more ? 18 + more : 0) + 22 + buttons + 20, most);
  Rect r = {roundf((on.w - wide) / 2), roundf(on.top + (on.h - on.top - on.foot - high) / 2), wide, high};
  if (question_on()) az_cover(true);
  AzMark before = az_mark();
  az_fill((Rect){0, 0, on.w, on.h}, 0, fade(BLACK, (on.dark ? .5f : .28f) * a));
  az_shadow((Rect){r.x, r.y + 16, r.w, r.h}, 30, 48, fade(BLACK, (on.dark ? .6f : .22f) * a));
  float scale = az_still ? 1 : .94f + .06f * in;
  int card = az_card_begin();
  az_behind(r);
  az_panel(r, 30, a);
  az_hot(r, H_ASKED, 0, "");
  float x = r.x + 24, y = r.y + 24;
  title.color.a *= a, words.color.a *= a;
  if (*q->title && q->more && titled < 30) az_text(r.x + r.w / 2, y + 18, q->title, in_middle(title)), y += titled;   // over a picture, in its middle
  else if (*q->title) az_paragraph(x, y + 18, inner, q->title, title, 24, true), y += titled;
  if (said) az_paragraph(x, y + 8 + 15, inner, q->words, words, step, true), y += 8 + said;
  if (more) q->more((Rect){x, y + 18, inner, more}, a, true), y += 18 + more;
  y = r.y + r.h - 20 - buttons;
  float half = two && !stacked ? (inner - 10) / 2 : inner;
  Rect yes = {two && !stacked ? x + half + 10 : x, y, half, 48}, no = {x, stacked ? y + 56 : y, half, 48};
  if (q->red) {
    float pressed = az_press(H_YES, 0), small = 48 * .04f * az_sprung(H_YES, 0);
    az_fill((Rect){yes.x + small, yes.y + small, yes.w - 2 * small, 48 - 2 * small}, 24, fade(role(RED), (1 - .24f * pressed) * a));
    TextStyle t = in_middle(within(button, yes.w - 24));
    t.color = fade(WHITE, a);
    az_text(yes.x + yes.w / 2, yes.y + 29.5f, q->yes, t);
    if (a > .5f) az_hot(yes, H_YES, 0, q->yes);
  } else az_pill(yes, AZ_NONE, q->yes, two || !q->more, a, H_YES, 0);   // alone under a picture it is only the way out
  if (two) az_pill(no, AZ_NONE, q->no, false, a, H_NO, 0);
  if (scale < .9995f || scale > 1.0005f) {
    Vec2 middle = {r.x + r.w / 2, r.y + r.h / 2};
    Rect to = {middle.x - r.w * scale / 2, middle.y - r.h * scale / 2, r.w * scale, r.h * scale};
    az_card_end(card, to, 30 * scale, scale, (Vec2){middle.x * (1 - scale), middle.y * (1 - scale)});
  } else az_card_keep(card);
  if (!question_on()) az_unmark(before);                           // on its way out there is nothing on it to be touched
}

// ---- the book that is open is opened again next time

static char left_open[128];
static void keep_what_is_open(void) {
  ReadReader *r = reader_is_open() ? reading() : NULL;
  const char *id = r ? read_open_id(r) : reader_is_open() ? left_open : "";   // still on its way here: as it was
  if (is(id, left_open)) return;
  az_copy_text(left_open, sizeof left_open, id);
  read_pref_set("reading", *id ? id : NULL);
}
static void open_what_was_left(void) {
  AzaBuf id = {};
  read_pref("reading", &id);
  const ReadBook *b = id.length ? read_book(shelves, id.at) : NULL;
  if (b && b->here && !b->finished) {
    az_copy_text(left_open, sizeof left_open, b->id);
    reader_open(left_open, NULL, -1, (ReadSpan){});
  }
  aza_free(&id);
}
// The four read last are ready before anybody asks: the one read last first.
static void make_ready(void) {
  const ReadBook *last[4] = {};
  for (int32_t i = 0; i < shelves->count; i++) {
    const ReadBook *b = shelves->books + i;
    if (!b->started || b->finished || !b->here || is(b->id, left_open)) continue;
    for (int k = 0; k < 4; k++)
      if (!last[k] || b->read > last[k]->read) {
        memmove(last + k + 1, last + k, (size_t)(3 - k) * sizeof *last);
        last[k] = b;
        break;
      }
  }
  for (int k = 0; k < 4 && last[k]; k++) reader_ready(last[k]->id);
}

// ---- a frame

static void look_at_shelves(void) {
  const ReadShelves *now = read_library(library);
  bool other = shelves && now != shelves;
  aza_snap_drop(shelves);
  shelves = now;
  if (other) reader_library_changed();
}
static bool step(float dt, double now) {
  if (!library) return false;
  bool moving = on.moving;
  on.moving = false;
  on.now = now;
  on.px = az_mouse().x, on.py = az_mouse().y;
  look_at_shelves();
  settings_frame();
  if (!frames) return true;
  if (frames++ == 2) make_ready();                            // the first one is on the screen
  moving |= library_step(dt);
  moving |= reader_step(dt);
  moving |= panel_step(dt);
  moving |= settings_step(dt);
  moving |= az_moves(&asked.in, dt, AZ_FEEL_ALERT);
  keep_what_is_open();
  bars_again();
  return moving || on.moving || frames < 3;
}
static void draw(float w, float h, float scale, double now, Rect safe) {
  if (!library) return;
  if (!shelves) look_at_shelves();
  if (drawn != shelves) aza_snap_drop(drawn), drawn = aza_snap_hold(shelves);
  on.w = w, on.h = h, on.scale = scale, on.now = now;
  on.wide = wide_;
  on.roomy = w >= 700;
  on.top = wide_ ? 0 : safe.y;
  on.foot = wide_ ? 0 : h - safe.y - safe.h;
  on.left = wide_ ? 0 : safe.x;
  on.right = wide_ ? 0 : w - safe.x - safe.w;
  on.px = az_mouse().x, on.py = az_mouse().y;
  on.first = !frames;
  if (on.first) open_what_was_left(), frames = 1;
  sheets_frame();
  float page = clampf(reader_in(), 0, 1);
  if (page > 0 && page < 1 && !az_still) {                     // it steps back as a book comes out of it
    float k = 1 - .06f * page;
    az_fill((Rect){0, 0, w, h}, 0, role(GROUND));
    int under = az_card_begin();
    library_draw(page);
    az_card_end(under, (Rect){w * (1 - k) / 2, h * (1 - k) / 2, w * k, h * k}, 0, k, (Vec2){w * (1 - k) / 2, h * (1 - k) / 2});
    az_fill((Rect){0, 0, w, h}, 0, fade(BLACK, (on.dark ? .40f : .12f) * page));
  } else library_draw(page);
  if (page > 0) reader_draw();
  panel_draw();
  question_draw();
  on.first = false;
  az_say_over((on.w - panel_covers()) / 2, on.h - (on.wide ? 32 : maxf(on.foot + 72, az_keyboard() + 88)), false);
}

// ---- whose it is

static bool of_library(int what) { return what < H_PAGE; }
static bool of_reader(int what) { return what >= H_PAGE && what < H_PANEL; }
static bool of_panel(int what) { return what >= H_PANEL && what < H_FIRST; }

static void act(AzHot h, float x, float y) {
  if (!library) return;
  if (h.what == H_YES || h.what == H_NO) return answer(h.what == H_YES);
  if (question_on()) return;
  if (h.what >= H_FIRST) return settings_act(h, x);
  if (of_panel(h.what)) return panel_act(h, x, y);
  if (of_reader(h.what)) return reader_act(h, x, y);
  if (h.what || !reader_is_open()) library_act(h, x, y);
}
static bool hold(AzHot h) {
  if (!library || question_on()) return false;
  return of_panel(h.what) ? panel_hold(h) : of_reader(h.what) ? reader_hold(h) : of_library(h.what) && library_hold(h);
}
static AzGrab grab(const AzHand *h) {
  if (!library || question_on()) return NULL;
  if (h->on.what >= H_FIRST) return settings_grab(h);
  if (panel_now()) return panel_grab(h);
  return reader_is_open() || of_reader(h->on.what) ? reader_grab(h) : library_grab(h);   // a book on its way back to its shelf can be caught
}
static bool wheel(const AzHot *h, AzWheel how, float dx, float dy) {
  return library && !question_on() && of_reader(h->what) && reader_wheel(h, how, dx, dy);
}
static void pinch(AzPhase phase, float scale, float x, float y) {
  if (!library || question_on() || panel_now()) return;
  if (reader_is_open()) reader_pinch(phase, scale, x, y);
  else library_pinch(phase, scale, x, y);
}
static uint64_t which(int what, int n) { return !library ? 0 : of_library(what) ? library_which(what, n) : of_panel(what) ? panel_which(what, n) : 0; }
static bool once(int what) { return what == H_BOOK || what == H_CONTINUE || what == H_HIT || what == H_FOUND_BOOK; }   // two clicks on a book are one: the second isn't for its page
static AzValue value(int what, int n) {
  if (!library) return (AzValue){};
  if (what >= H_FIRST) return settings_value(what, n);
  return of_panel(what) ? panel_value(what, n) : of_reader(what) ? reader_value(what, n) : library_value(what, n);
}
static void nudge(int what, int n, int by) {
  if (!library) return;
  if (of_panel(what)) panel_nudge(what, n, by);
  else if (of_reader(what)) reader_nudge(what, n, by);
}

static int layers(AzLayer *out, int most) {
  if (!library) return 0;
  int n = library_layers(out, most);
  n += reader_layers(out + n, most - n);
  n += panel_layers(out + n, most - n);
  if (question_on() && n < most) out[n++] = (AzLayer){asked.title, answer_no, NULL, false};
  return n;
}

// ---- keys and commands

static bool key(int k, bool command) {
  if (!library) return false;
  if (command) {
    static const struct { char key; const char *name; } all[] = {{'f', "find"}, {'o', "add"}, {'l', "library"}, {',', "settings"}, {'+', "bigger"}, {'=', "bigger"}, {'-', "smaller"}, {'0', "actual"}, {'d', "bookmark"}, {'t', "contents"}};
    for (size_t i = 0; i < sizeof all / sizeof *all; i++)
      if (all[i].key == k) return ui_command(all[i].name);
  }
  if (question_on()) return k == '\n' && (answer(true), true);
  if (panel_now()) return panel_key(k, command);
  return reader_is_open() ? reader_key(k, command) : library_key(k, command);
}

static bool sets_type(void) { return reader_is_open() && reading() && !read_is_pdf(reading()); }
bool ui_can(const char *name) {
  if (!library) return false;
  if (is(name, "find") || is(name, "add") || is(name, "settings")) return true;
  if (is(name, "bigger")) return sets_type() && type_can(1);
  if (is(name, "smaller")) return sets_type() && type_can(-1);
  if (is(name, "actual")) return sets_type() && type_can(0);
  if (is(name, "library")) return reader_is_open();
  return (is(name, "bookmark") || is(name, "contents")) && reader_is_open() && reading();
}
static void clear_over(void) {                                // what lies over the page or the library
  az_choices_close();
  az_menu_close();
  if (question_on()) answer_no();
}
bool ui_command(const char *name) {
  if (!ui_can(name)) return false;
  az_wake();
  if (is(name, "bigger")) return type_larger(1), true;
  if (is(name, "smaller")) return type_larger(-1), true;
  if (is(name, "actual")) return type_larger(0), true;
  clear_over();
  if (is(name, "settings")) settings_open("");
  else if (is(name, "add")) host.wish(UI_PICK_BOOKS, "", (Rect){});
  else if (is(name, "bookmark")) read_bookmark_page(reading()), az_felt(AZ_TICK);
  else if (is(name, "contents")) panel_now() == PANEL_CONTENTS ? panel_close() : panel_open(PANEL_CONTENTS);
  else if (is(name, "library")) panel_close(), reader_close();
  else if (reader_is_open()) panel_open(PANEL_FIND);
  else library_find("");
  return true;
}

// ---- files that arrive

typedef struct { int left, failed; bool open; char id[128]; AzaBuf why; } Arriving;
typedef struct { Arriving *all; char name[256]; } Arrival;
static void added(void *context, const char *id, const AzaError *error) {
  Arrival *one = context;
  Arriving *all = one->all;
  az_lock();
  if (error) {
    aza_add_format(&all->why, "%s%s: %s", all->failed++ ? "\n" : "", one->name, *error->message ? error->message : "It can’t be read.");
  } else az_copy_text(all->id, sizeof all->id, id ? id : "");
  if (!--all->left) {
    if (library && all->failed) {
      char title[64];
      snprintf(title, sizeof title, all->failed == 1 ? "Couldn’t add the book" : "Couldn’t add %d books", all->failed);
      question(&(Question){.title = title, .words = all->why.at});
      az_felt(AZ_NO);
    } else if (library && all->open && *all->id) {
      look_at_shelves();                                      // it is in there by now
      panel_close();
      clear_over();
      reader_open(all->id, NULL, -1, (ReadSpan){});
    }
    aza_free(&all->why);
    free(all);
  }
  free(one);
  az_unlock();
  az_wake();
}
void ui_add(const char *const *paths, int count, bool open) {
  if (!library || count < 1) return;
  Arriving *all = AZA_NEW(Arriving);
  all->left = count;
  all->open = open && count == 1;
  for (int i = 0; i < count; i++) {
    Arrival *one = AZA_NEW(Arrival);
    const char *name = strrchr(paths[i], '/');
    one->all = all;
    az_copy_text(one->name, sizeof one->name, name && name[1] ? name + 1 : paths[i]);
    read_add(library, paths[i], added, one);
  }
}
static void covered(void *context, const char *id, const AzaError *error) {
  (void)context, (void)id;
  if (!error) return;
  az_lock();
  say(*error->message ? error->message : "That picture can’t be read");
  az_unlock();
}
void ui_cover(const char *book, const char *path) {
  if (library && book && path) read_set_cover(library, book, path, covered, NULL);
}

// ---- from outside

bool ui_url(const char *url) {
  if (!library || !url) return false;
  if (read_came_back(library, url)) return az_wake(), true;
  static const char own[] = "network-aza-read://";
  if (strncmp(url, own, sizeof own - 1)) return false;
  if (is(url + sizeof own - 1, "reset")) {                    // between tests: the library, with nothing over it
    clear_over();
    panel_close();
    library_end();
    reader_close();
  }
  az_wake();
  return true;
}
void ui_library_changed(void) { az_wake(); }
void ui_book_moved(const char *book) {
  if (library) reader_moved(book), az_wake();
}
void ui_leaves(void) {
  if (!library) return;
  az_hand_ends();
  read_pace_rests();
  if (reading()) read_rested(reading());
  read_library_rests(library);
}
void ui_warned(void) {
  read_ready_forget();
  az_plate_forget(0);
  az_glyphs_forget(NULL);
  az_wake();
}
static void felt(AzFelt what) {
  if (read_pref_on("haptics", true)) host.wish(UI_FELT, what == AZ_GRAB ? "grab" : what == AZ_DONE ? "done" : what == AZ_NO ? "no" : "tick", (Rect){});
}
static void typed(const char *id, const char *text, bool done) {
  if (!library) return;
  if (!strncmp(id, "panel", 5)) panel_typed(id, text, done);
  else if (!strncmp(id, "settings", 8)) settings_typed(id, text, done);
  else library_typed(id, text, done);
}

AzApp ui_open(ReadLibrary *l, UiHost h, bool wide, bool dark) {
  library = l;
  real = h;
  host = (UiHost){wish};
  strcpy(bars, "1");
  wide_ = wide;
  dark_ = dark;
  on = (Screen){.wide = wide, .px = -1, .py = -1};
  frames = 0;
  az_on_text = typed;
  az_feels_it = felt;
  look_at_shelves();
  look_again();
  wish(UI_BARS, bars, (Rect){});
  return az_stage((AzStage){.wide = wide, .step = step, .draw = draw, .layers = layers, .act = act, .hold = hold, .grab = grab, .wheel = wheel, .which = which, .once = once, .key = key, .pinch = pinch,
                            .forgot = covers_forget, .value = value, .nudge = nudge});
}
// Nothing of the library is held or shown any more, and nothing is drawn until there is another.
void ui_close(void) {
  if (!library) return;
  keep_what_is_open();
  az_type_end();
  az_menu_close();
  while (az_menu_step(1)) {}
  az_choices_reset();
  asked.in = (Spring){};
  panel_end();
  reader_end();
  library_end();
  az_stage_reset();
  aza_snap_drop(shelves);
  aza_snap_drop(drawn);
  shelves = drawn = NULL;
  *left_open = 0;
  library = NULL;
}
