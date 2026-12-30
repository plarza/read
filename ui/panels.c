// What comes over the page while a book is read: its contents and marks, the search in it, and how it is set. On a phone a sheet that goes with the finger, in a
// window and on an iPad a card at the right side, so that the page stays in sight and changes under the eye.
#include "panels_inside.h"
#include "reader_inside.h"

static AzSheet sheet;                                         // `in`: 0 away, 1 there, for the card too
static Panel now_, seen;                                      // the one that is open; the one that is drawn, also on its way out
static Spring turned = {1, 1, 0};                             // from one to another of them, on the same card
static uint64_t ready_for;                                    // the book the panels were made ready for
static Spring tall;                                           // it is as high as what is on it, and grows with that

enum { INSET = 8, WIDE = 384 };
static bool beside(void) { return on.roomy; }
Panel panel_now(void) { return now_; }
uint64_t book_number(void) { return reading() ? aza_hash(aza_str(read_open_id(reading()))) | 1 : 0; }
float row_type(void) { return on.wide ? 14.5f : 17; }
float card_head(void) { return beside() ? 16 : 26; }          // clear of the handle on a phone

static float place_wide(void) { return beside() ? fminf(WIDE, fmaxf(on.w * .42f, 320)) : on.w - 2 * INSET; }
static float most_high(void) { return on.h - on.top - (on.wide ? 56 : beside() ? 60 : 12) - (beside() ? fmaxf(on.foot, 16) : INSET); }
static float its_high(void) {                                 // as high as what is on it, within reason
  float w = place_wide(), most = most_high(), least = beside() ? 384 : on.h * .56f;
  if (seen == PANEL_LOOK) return beside() ? fminf(looks_high(w), most) : fminf(fmaxf(looks_cut(w, fmaxf(least, 340)), on.foot + 104), most);   // on a phone the page above it is what it is about
  if (seen == PANEL_FIND && !beside()) return most;           // half of it is under the keyboard
  return fminf(fmaxf(seen == PANEL_CONTENTS ? contents_high(w) + (beside() ? 0 : on.foot) : find_high(), least), most);
}
float panel_top(void) { return on.top + (on.wide ? 56 : 60); }
static Rect place(void) {
  float in = az_still && !sheet.held ? sheet.in.at > 0 : sheet.in.at;   // with less motion it is there, and fades
  float w = place_wide(), high = fminf(tall.at, most_high());
  if (beside()) return (Rect){on.w - (w + 16 + on.right) * in, panel_top(), w, high};
  return (Rect){INSET, on.h - (high + INSET) * in, w, high};
}
float panel_beside(void) { return seen && beside() ? clampf(sheet.in.at, 0, 1) : 0; }
float panel_covers(void) { return seen && beside() ? (place_wide() + 16 + on.right) * clampf(sheet.in.at, 0, 1) : 0; }

void panel_open(Panel p) {
  if (!p || !reader_is_open() || !reading()) return;
  az_hand_ends();
  marking_end();
  note_close();
  az_choices_close();
  if (now_ != p) {
    if (now_) az_type_end();
    if (now_ && seen != p) turned = (Spring){0, 1, 0};
    now_ = seen = p;
    if (p == PANEL_CONTENTS) contents_open();
    if (p == PANEL_LOOK) looks_open();
  }
  if (p == PANEL_FIND) find_open();                           // also when it is there: its field is typed in again
  sheet.in.to = 1;
  az_wake();
}
void panel_close(void) {
  if (!now_) return;
  az_type_end();
  now_ = PANEL_NONE;
  sheet.held = false;
  sheet.in.to = 0;
  az_wake();
}
static void step_back(void) {
  if (now_ == PANEL_FIND) find_left();
  panel_close();
}
void go_and_read(void) {
  panel_close();
  reader_controls(false);
}
void panel_end(void) {
  now_ = seen = PANEL_NONE;
  sheet = (AzSheet){};
  turned = (Spring){1, 1, 0};
  tall = (Spring){};
  ready_for = 0;
  contents_end();
  find_end();
  looks_end();
}

// Once the page stands still the panels are made ready behind it, a little in each frame, so that none of them ever takes one.
static bool get_ready(void) {
  static bool contents, looks = true, begins;
  if (ready_for != book_number()) ready_for = book_number(), contents = true, begins = true;
  if (!ready_for || reader_in() < 1 || az_hand_down()) return false;
  if (contents) contents = contents_ready(place_wide(), begins), begins = false;
  else if (looks) looks = looks_ready();
  return contents || looks;
}
bool panel_step(float dt) {
  if (!seen) return get_ready();
  if (now_ && (!reader_is_open() || !reading())) panel_close();
  bool moving = az_sheet_step(&sheet, dt);
  moving |= az_moves(&turned, dt, AZ_FEEL_QUICK);
  if (reading()) {
    tall.to = its_high();
    if (tall.at <= 0 || sheet.in.at < .01f) tall = (Spring){tall.to, tall.to, 0};
    moving |= az_moves(&tall, dt, AZ_FEEL_ROW);
  }
  if (now_ && sheet.in.to == 0 && !sheet.held) step_back();   // the finger put it away
  if (reading()) moving |= seen == PANEL_CONTENTS ? contents_step(dt) : seen == PANEL_LOOK && looks_step(dt);
  if (!now_ && !moving) seen = PANEL_NONE;
  return moving;
}

void panel_draw(void) {
  float in = clampf(sheet.in.at, 0, 1);
  if (!seen || in < .003f || !reading()) return;
  bool live = now_ != PANEL_NONE, dark = on.dark, light = az_light;
  on.dark = read_colours(reading()).dark;                     // it lies on the page, and is as light as the paper, as the bar over it is
  az_light = !on.dark;
  Color accent = az_menu_accent;
  az_menu_accent = role(ACCENT);
  if (live) az_cover(true);
  AzMark before = az_mark();
  Rect card = place();
  float round = beside() ? 26 : 38, alpha = az_still ? in : 1;
  if (!beside() && seen != PANEL_LOOK) az_fill((Rect){0, 0, on.w, on.h}, 0, fade(BLACK, (on.dark ? .45f : .20f) * in));
  az_shadow((Rect){card.x, card.y + 10, card.w, card.h}, round, 40, fade(BLACK, (on.dark ? .55f : .20f) * in));
  az_behind(card);
  az_panel(card, round, alpha);
  int begun = az_card_begin();
  az_hot(card, H_BODY, 0, "");
  float comes = alpha * ease(turned.at, 0, 1);
  if (seen == PANEL_CONTENTS) contents_draw(card, comes);
  else if (seen == PANEL_FIND) find_draw(card, comes);
  else looks_draw(card, comes);
  if (!beside()) az_fill((Rect){card.x + card.w / 2 - 18, card.y + 8, 36, 5}, 2.5f, fade(role(INK), .22f * alpha));
  az_card_end(begun, card, round, 1, (Vec2){});
  if (!live) az_unmark(before);                               // on its way out there is nothing on it to be touched
  on.dark = dark, az_light = light, az_menu_accent = accent;
}

// ---- what is done on it

void panel_act(AzHot h, float x, float y) {
  (void)y;
  if (!now_) return;
  if (h.what == H_BODY) return az_type_end();
  if (now_ == PANEL_CONTENTS) contents_act(h);
  else if (now_ == PANEL_FIND) find_act(h);
  else looks_act(h, x);
}
bool panel_hold(AzHot h) { return now_ == PANEL_CONTENTS && contents_hold(h); }

static void down(const AzHand *h) {
  if (h->phase == AZ_TOUCH) az_type_end();
  az_sheet_hand(&sheet, h, place().h + INSET);
}
static void aside(const AzHand *h) {                          // on an iPad the card goes back to the side it came from
  AzHand turned_ = *h;
  turned_.dy = h->dx, turned_.speed.y = h->speed.x;
  if (h->phase == AZ_TOUCH) az_type_end();
  az_sheet_hand(&sheet, &turned_, place().w + 16);
}
AzGrab panel_grab(const AzHand *h) {
  AzGrab its = now_ == PANEL_CONTENTS ? contents_grab(h) : now_ == PANEL_LOOK ? looks_grab(h) : NULL;
  if (its || on.wide || h->way == AZ_AT_ONCE) return its;
  return beside() ? h->way == AZ_RIGHTWARD ? aside : NULL : h->way == AZ_PULLED ? down : NULL;
}

static bool keys_are_on_something(void) {                     // the keys have chosen something here: the arrows are for that
  int n;
  const AzHot *all = az_hots(&n);
  for (int i = az_hots_above(); i < n; i++)
    if (all[i].what >= H_PANEL && all[i].what < H_FIRST && az_chosen(all[i].what, all[i].n)) return true;
  return false;
}
bool panel_key(int key, bool command) {
  if (command) return reader_key(key, true);
  if (now_ == PANEL_FIND) return find_key(key);
  if (now_ != PANEL_LOOK) return false;
  if (looks_key(key)) return true;
  return (key == 'l' || key == 'r' || key == 'P' || key == 'N') && !keys_are_on_something() && reader_key(key, false);   // the pages go on being turned beside it
}
int panel_layers(AzLayer *out, int most) {
  static const char *const names[] = {"", "Contents", "Search", "Appearance"};
  if (!now_ || most < 1) return 0;
  *out = (AzLayer){names[now_], step_back, NULL, now_ == PANEL_CONTENTS};
  return 1;
}
uint64_t panel_which(int what, int n) { return now_ == PANEL_CONTENTS ? contents_which(what, n) : 0; }
AzValue panel_value(int what, int n) { return now_ == PANEL_CONTENTS ? contents_value(what, n) : now_ == PANEL_LOOK ? looks_value(what, n) : (AzValue){}; }
void panel_nudge(int what, int n, int by) {
  if (now_ == PANEL_LOOK) looks_nudge(what, n, by);
}
void panel_typed(const char *id, const char *text, bool done) {
  (void)id;
  if (now_ == PANEL_FIND) find_typed(text, done);
}

// ---- what they are made of

void percent_text(char out[8], double progress) {
  double p = progress >= .0005 && progress < .01 ? .01 : progress;
  snprintf(out, 8, "%d%%", (int)lround(fmin(fmax(p, 0), 1) * 100));
}

static float tab_wide(Rect r, int n) { return (r.w - 6) / (float)n; }
void tabs(Rect r, const char *const *names, int n, int on_, Spring *at, float alpha, int what) {
  float wide = tab_wide(r, n), x = r.x + 3 + at->at * wide;
  az_fill(r, r.h / 2, fade(role(INK), .075f * alpha));
  Rect thumb = {x, r.y + 3, wide, r.h - 6};
  if (!on.dark) az_shadow((Rect){thumb.x, thumb.y + 1, thumb.w, thumb.h}, thumb.h / 2, 5, fade(BLACK, .14f * alpha));
  az_fill(thumb, thumb.h / 2, on.dark ? fade(WHITE, .17f * alpha) : fade(WHITE, alpha));   // raised in the dark too: lighter than its track, not a hole in it
  if (az_over(thumb)) az_fill(thumb, thumb.h / 2, fade(role(INK), .05f * alpha));
  float size = on.wide ? 13 : 14.5f;                          // all of them as large as the longest can be
  for (int i = 0; i < n; i++)
    while (size > 11 && az_text_width(names[i], (TextStyle){.size = size, .weight = 640}) > wide - 10) size -= .5f;
  for (int i = 0; i < n; i++) {
    Rect t = {r.x + 3 + (float)i * wide, r.y, wide, r.h};
    float is_on = clampf(1 - fabsf(at->at - (float)i), 0, 1);
    TextStyle s = within(in_middle(type(size, i == on_ ? 640 : 500, INK)), wide - 10);
    s.color.a *= (.62f + .38f * is_on) * (1 - .35f * az_press(what, i)) * alpha;
    if (i != on_ && az_over(t)) s.color.a = fmaxf(s.color.a, .85f * alpha);
    az_text(t.x + t.w / 2, r.y + r.h / 2 + s.size * .35f, names[i], s);
    if (alpha > .5f) az_hot((Rect){t.x, t.y - (on.wide ? 0 : 5), t.w, t.h + (on.wide ? 0 : 10)}, what, i, names[i]);
  }
}
bool tabs_step(Spring *at, int on_, float dt) {
  at->to = (float)on_;
  return az_moves(at, dt, AZ_FEEL_QUICK);
}
void nothing(Rect r, AzIcon icon, const char *words, float alpha) {
  float x = r.x + r.w / 2, y = r.y + r.h * .42f;
  az_icon(icon, x, y - 14, 26, fade(role(FAINT), alpha));
  TextStyle t = in_middle(within(type(15.5f, 500, QUIET), r.w - 48));
  t.color.a *= alpha;
  az_text(x, y + 26, words, t);
}
void head_text(float x, float baseline, float w, const char *title, float alpha) {
  TextStyle t = within(type(on.wide ? 12 : 13.5f, 640, QUIET), w);
  t.color.a *= alpha;
  az_text(x, baseline, title, t);
}
