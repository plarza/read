// The settings, as rows for aza's menu, and signing in: on a Mac with a QR code the aza app reads, on a phone through the aza app itself.
#define Rect MacRect
#include <CoreFoundation/CoreFoundation.h>
#undef Rect
#include "panels_inside.h"
#include "covers.h"
#include "qr.h"

#define IS(a, b) !strcmp(a, b)

// ---- how things are said

static const char *size_of(uint64_t bytes) {
  double b = (double)bytes;
  return b >= 1e9 ? kept_format("%.1f GB", b / 1e9) : b >= 1e6 ? kept_format("%.0f MB", b / 1e6) : b >= 1 ? kept_format("%.0f KB", ceil(b / 1e3)) : "Nothing yet";
}
static const char *since(int64_t ms) {
  int64_t s = (aza_now_ms() - ms) / 1000;
  if (!ms || s < 60) return "Up to date";
  if (s < 3600) return kept_format("%d min ago", (int)(s / 60));
  if (s < 86400) return kept_format(s < 7200 ? "%d hour ago" : "%d hours ago", (int)(s / 3600));
  return kept_format(s < 172800 ? "%d day ago" : "%d days ago", (int)(s / 86400));
}
static const char *count_text(int64_t n) {                    // 12,480
  if (n < 1000) return kept_format("%d", (int)n);
  return n < 1000000 ? kept_format("%d,%03d", (int)(n / 1000), (int)(n % 1000)) : kept_format("%d,%03d,%03d", (int)(n / 1000000), (int)(n / 1000 % 1000), (int)(n % 1000));
}
static const char *version(void) {
  static char says[32];
  if (*says) return says;
  CFTypeRef v = CFBundleGetValueForInfoDictionaryKey(CFBundleGetMainBundle(), CFSTR("CFBundleShortVersionString"));
  if (!v || CFGetTypeID(v) != CFStringGetTypeID() || !CFStringGetCString(v, says, sizeof says, kCFStringEncodingUTF8)) strcpy(says, "3.0");
  return says;
}
static void short_id(char out[24], const char *id) {          // 9557 a8a8 b00e d7ed
  size_t n = 0;
  for (int i = 0; id[i] && i < 16; i++) {
    if (i && i % 4 == 0) out[n++] = ' ';
    out[n++] = id[i];
  }
  out[n] = 0;
}

// ---- rows

static AzRow rows[64];
static int count;
static float theme_high(void);
static float colour_high(void);
static AzRow *row(AzRowKind kind, const char *id, const char *title) {
  AzRow *r = rows + (count < 64 ? count++ : 63);
  *r = (AzRow){.kind = kind, .id = id, .title = title, .value = "", .detail = "", .art = ""};
  return r;
}
static void head(const char *title) { row(AZ_ROW_HEAD, "", title); }
static AzRow *value(const char *title, const char *v) {
  AzRow *r = row(AZ_ROW_VALUE, title, title);
  r->value = v;
  return r;
}
static AzRow *action(const char *id, const char *title, const char *v) {
  AzRow *r = row(AZ_ROW_ACTION, id, title);
  r->value = v;
  return r;
}

static const struct { const char *key, *title; } themes[] = {{"system", "System"}, {"light", "Light"}, {"dark", "Dark"}, {"oledDark", "Black"}};
static const struct { uint32_t hex; const char *name; } colours[] = {{0xffffff, "Black and white"}, {0xff375f, "Pink"}, {0xff9f0a, "Orange"}, {0x30d158, "Green"}, {0x12b8b4, "Teal"}, {0x0a84ff, "Blue"}, {0x5e5ce6, "Indigo"}};
enum { COLOURS = sizeof colours / sizeof *colours };
static int theme_now(void) {
  AzaBuf b = {};
  int is = 0;
  if (read_pref("appearance", &b) && b.length)
    for (int i = 0; i < 4; i++)
      if (IS(themes[i].key, b.at)) is = i;
  aza_free(&b);
  return is == 3 && !on.wide ? 2 : is;
}
static int colour_now(void) {
  for (int i = 0; i < COLOURS; i++)
    if (colours[i].hex == on.accent) return i;
  return -1;                                                  // one that was mixed
}

static bool signed_in(void) { return shelves->account == READ_SIGNED_IN; }
static void sync_rows(void) {
  const ReadShelves *s = shelves;
  if (!signed_in()) return (void)(value("Sync", "Sign in to sync"), value("On this device", size_of(s->bytes_here)));
  const char *why = NULL;
  switch (*s->problem && s->sync != READ_OFFLINE && s->sync != READ_FULL ? READ_NEWER : s->sync) {
  case READ_SYNCING: value("Sync", "Syncing")->busy = true; break;
  case READ_SYNCED: value("Sync", since(s->synced)); break;
  case READ_OFFLINE: value("Sync", "Offline")->detail = s->files_waiting ? "Changes are kept and sent when you’re back" : ""; break;
  case READ_FULL: value("Sync", "Your account is full")->detail = "Nothing is lost: what’s new stays on this device"; break;
  case READ_NEWER:
    value("Sync", "Not syncing");
    why = *s->problem ? s->problem : "Another device has a newer Read. Update this one.";
    break;
  }
  if (s->files_waiting) value("Still to send", count_text(s->files_waiting));
  value("On this device", size_of(s->bytes_here));
  if (why) row(AZ_ROW_NOTE, "", well_set(why));
}
static void first_page(void) {
  const ReadShelves *s = shelves;
  bool in = signed_in(), asks = s->account == READ_ASKING || s->account == READ_CONFIRMING;
  AzRow *who = row(AZ_ROW_PROFILE, "account", in ? s->name && *s->name ? s->name : "Your account" : s->account == READ_TURNED_AWAY ? "Sign in again" : on.w < 360 ? "Sign in" : "Sign in with aza");   // large text leaves less room
  who->value = in ? s->handle ? s->handle : "" : asks ? "Waiting for the aza app" : s->account == READ_TURNED_AWAY ? "Signed out in the aza app" : on.w < 360 ? "On every device" : "Your books on every device";
  who->art = in && s->picture ? s->picture : "";
  who->on = in;                                                // its first letter, where there is no picture
  head("Library");
  value("Books", count_text(s->count));
  if (s->waiting) value("Still to come", count_text(s->waiting))->detail = "From the device they were added on";
  head("Sync and storage");
  sync_rows();
  head("Appearance");
  row(AZ_ROW_DRAWN, "theme", "Theme")->high = theme_high();
  row(AZ_ROW_DRAWN, "colour", "Colour")->high = colour_high();
  if (!on.wide) row(AZ_ROW_TOGGLE, "haptics", "Haptics")->on = read_pref_on("haptics", true);
  head("");
  value("Version", version());
}
static void account_page(void) {
  const ReadShelves *s = shelves;
  static char id[24];
  if (!signed_in()) {
    head("");
    if (s->account == READ_ASKING || s->account == READ_CONFIRMING) {
      row(AZ_ROW_VALUE, "waiting", "Waiting for the aza app")->busy = true;
      action("signin", on.wide ? "Show the QR code" : "Open the aza app", "");
      action("signin.end", "Cancel", "");
    } else action("signin", "Sign in with aza", "");
    if (*s->problem) row(AZ_ROW_NOTE, "", well_set(s->problem));
    return;
  }
  head("");
  if (s->name && *s->name) value("Name", s->name);
  if (s->handle && *s->handle) value("Handle", s->handle);
  if (s->identity && *s->identity) short_id(id, s->identity), action("id", "Account ID", id);
  if (!on.wide) action("aza", "Devices and apps", "")->detail = "Where you’re signed in, in the aza app";
  head("");
  action("signout", "Sign out", "")->red = true;
  row(AZ_ROW_NOTE, "", s->files_waiting ? kept_format(s->files_waiting == 1 ? "%s file is still to be sent. Signed out now, it stays on this device and isn’t in your account." :
                                                                               "%s files are still to be sent. Signed out now, they stay on this device and aren’t in your account.", count_text(s->files_waiting))
                                        : "Your books stay on this device.");
}

// ---- signing in

static enum { NOT, BEGINS, CODE, AWAY, WHO } signing;         // the QR code is shown; the aza app has it; it asks whose account that is
static bool from_menu, asked;                                 // asked: since it began the library has said that it asks
static bool begun;                                            // just now: this frame’s snapshot is from before it
static bool said_whose;                                       // the library was told whose it is, and hasn’t got to it yet: it isn’t asked again
static char before[256];                                      // what was wrong before

// What the aza app is to read, or whose account it answered with.
static float code_draw(Rect r, float alpha, bool draw) {
  static uint8_t cells[QR_MOST * QR_MOST];
  static char is[2048];
  static int n;
  float side = fminf(r.w, 296);
  if (!draw) return side;
  const char *text = shelves->account == READ_ASKING && shelves->approve ? shelves->approve : "";
  if (strcmp(is, text)) az_copy_text(is, sizeof is, text), n = qr_make(text, strlen(text), cells);
  // Four cells of white round it, and whole pixels for each cell, or some would be wider than others. It is always dark on white: that is what is read best.
  Rect card = {r.x + (r.w - side) / 2, r.y, side, side};
  az_fill(card, 22, fade(WHITE, alpha));
  if (!n || !*text) return side;
  float px = 1 / on.scale, cell = floorf(side / (float)(n + 8) / px) * px, x = roundf((card.x + (side - cell * (float)n) / 2) / px) * px, y = roundf((card.y + (side - cell * (float)n) / 2) / px) * px;
  for (int i = 0; i < n; i++)
    for (int k = 0; k < n;) {
      int from = k;
      while (k < n && cells[i * n + k]) k++;
      if (k > from) az_fill((Rect){x + (float)from * cell, y + (float)i * cell, (float)(k - from) * cell, cell}, 0, fade(BLACK, alpha));
      else k++;
    }
  az_hot(card, H_NONE, 0, "QR code to sign in to Read");
  return side;
}
static float who_draw(Rect r, float alpha, bool draw) {
  const ReadShelves *s = shelves;
  bool has_id = s->identity && *s->identity;
  float high = 88 + 14 + 26 + (s->handle && *s->handle ? 20 : 0) + (has_id ? 74 : 0);
  if (!draw) return high;
  float x = r.x + r.w / 2, y = r.y;
  Rect face = {x - 44, y, 88, 88};
  if (!s->picture || !face_picture(face, s->picture, alpha)) {
    az_fill(face, 44, fade(role(ACCENT), alpha));
    az_icon(AZ_PERSON, x, y + 44, 40, fade(role(ON_ACCENT), alpha));
  }
  y += 88 + 14;
  TextStyle name = within(in_middle(type(21, 700, INK)), r.w), handle = within(in_middle(type(15, 450, QUIET)), r.w);
  name.color.a *= alpha, handle.color.a *= alpha;
  az_text(x, y + 19, s->name && *s->name ? s->name : "No name", name);
  y += 26;
  if (s->handle && *s->handle) az_text(x, y + 15, s->handle, handle), y += 20;
  if (!has_id) return high;
  // To be held against the other screen: in four groups, each letter as wide as the next.
  char id[24];
  short_id(id, s->identity);
  Rect box = {r.x, y + 14, r.w, 60};                          // a capsule: its words stand in its middle
  az_fill(box, 16, fade(role(INK), .07f * alpha));
  TextStyle small = in_middle(type(12, 560, QUIET)), big = numbers(in_middle(type(17, 640, INK)));
  small.color.a *= alpha, big.color.a *= alpha;
  az_text(x, box.y + 20, "Account ID", small);
  for (int g = 0; g < 4; g++) {
    char four[5] = "";
    for (int k = 0; k < 4 && strlen(id) > (size_t)(g * 5 + k); k++) four[k] = id[g * 5 + k], four[k + 1] = 0;
    az_text(box.x + 14 + (box.w - 28) * ((float)g + .5f) / 4, box.y + 45, four, big);
  }
  return high;
}
static void sign_in_ends(bool again) {
  signing = NOT;
  if (again && from_menu) settings_open("");
}
static void code_away(bool yes) {
  (void)yes;
  read_sign_in_end(library);
  sign_in_ends(true);
}
static void who_answered(bool yes) {
  read_sign_in_answer(library, yes);
  said_whose = true;
  signing = BEGINS;                                           // signed in it ends; else the code is there again
}
static void sign_in(bool menu) {
  from_menu = menu;
  signing = BEGINS;
  asked = said_whose = false;
  if (shelves->account != READ_ASKING && shelves->account != READ_CONFIRMING) read_sign_in(library);
  // What was wrong the last time is taken back by now, and the same may go wrong again.
  const ReadShelves *now = read_library(library);
  az_copy_text(before, sizeof before, now->problem);
  aza_snap_drop(now);
  begun = true;
  az_wake();
}
static void sign_in_step(void) {
  if (signing == NOT) return;
  if (begun) return (void)(begun = false, on.moving = true);
  const ReadShelves *s = shelves;
  if (signing == BEGINS && s->account == READ_ASKING) asked = true;
  if (s->account != READ_CONFIRMING) said_whose = false;
  switch (s->account) {
  case READ_ASKING:
    if (!s->approve || !*s->approve) break;
    if (!on.wide) {
      if (signing == BEGINS) signing = AWAY, host.wish(UI_SIGN_IN_PAGE, s->approve, (Rect){});
    } else if (signing != CODE) {
      signing = CODE;
      question(&(Question){.title = "Scan with the aza app", .yes = "Cancel", .did = code_away, .more = code_draw});
    }
    break;
  case READ_CONFIRMING:
    if (signing == WHO || said_whose) break;
    signing = WHO;
    question(&(Question){.title = "Is this your account?", .yes = "Yes, sign in", .no = "No", .did = who_answered, .more = who_draw});
    break;
  case READ_SIGNED_IN:
    if (signing == CODE || signing == WHO) question_away();
    asked = false;
    az_felt(AZ_DONE);
    say(s->name && *s->name ? kept_format("Signed in as %s", s->name) : "Signed in");
    sign_in_ends(false);
    break;
  case READ_NO_ACCOUNT:
  case READ_TURNED_AWAY:
    if (!asked && (!*s->problem || IS(s->problem, before))) break;                        // it hasn't begun yet
    asked = false;
    if (signing == CODE || signing == WHO) question_away();
    signing = NOT;
    if (*s->problem) question(&(Question){.title = "Couldn’t sign in", .words = s->problem}), az_felt(AZ_NO);
    break;
  }
}

// Offered once, as the app is opened for the first time; signed in or not, it is the same app.
static const char ANSWERED[] = "signInAnswered";
static void welcomed(bool yes) {
  read_pref_turn(ANSWERED, true);
  if (yes) sign_in(false);
}
void ui_welcome(void) {
  if (!library || read_pref_on(ANSWERED, false)) return;
  if (shelves->account != READ_NO_ACCOUNT) return read_pref_turn(ANSWERED, true);
  question(&(Question){.title = "Read", .words = "Sign in and your books, your place in them and what you marked are on every device.", .yes = "Sign in with aza", .no = "Skip", .did = welcomed});
}

// ---- its pages

static char open_pages[4][32];
static int open_n;
static bool dirty, begins;
static void make(const char *p) {
  count = 0;
  if (IS(p, "account")) account_page();
  else first_page();
  az_menu_rows(p, rows, count);
}
static void opened(const char *p) {
  bool there = false;
  for (int i = 0; i < open_n; i++) there |= IS(open_pages[i], p);
  if (!there && open_n < 4) az_copy_text(open_pages[open_n++], sizeof *open_pages, p);
  if (IS(p, "account") && (shelves->account == READ_NO_ACCOUNT || shelves->account == READ_TURNED_AWAY)) begins = true;   // that is what the row says it does
  make(p);
}

// ---- how the apps look: the theme on a track, and the colours as they are

enum { H_THEME = H_FIRST + 16, H_COLOUR, H_MIXED };
static AzTabs themes_;
static bool mixing;                                           // a colour of his own: all of them stand under the others
static Rect hues;
static void colour_set(uint32_t to) {
  char hex[8];
  snprintf(hex, sizeof hex, "%06X", to);
  read_pref_set("accent", hex);
  theme_changed();
  az_felt(AZ_TICK);
}
static uint32_t hue_at(float h) {                             // from red round to red, all about as bright
  static const uint32_t round[] = {0xff453a, 0xff9f0a, 0xffd60a, 0x30d158, 0x12b8b4, 0x0a84ff, 0x5e5ce6, 0xbf5af2, 0xff375f, 0xff453a};
  float at = clampf(h, 0, 1) * 9, t = at - floorf(fminf(at, 8));
  Color a = RGB(round[(int)fminf(at, 8)]), b = RGB(round[(int)fminf(at, 8) + 1]);
  return (uint32_t)lroundf(mixf(a.r, b.r, t) * 255) << 16 | (uint32_t)lroundf(mixf(a.g, b.g, t) * 255) << 8 | (uint32_t)lroundf(mixf(a.b, b.b, t) * 255);
}
static float theme_high(void) { return on.wide ? 50 : 58; }
static void theme_draw(Rect r, float alpha) {
  static const char *const names[] = {"System", "Light", "Dark", "Black"};
  float high = theme_high(), track = on.wide ? 32 : 38;
  az_tabs(&themes_, (Rect){r.x + 12, r.y + (high - track) / 2, r.w - 24, track}, names, on.wide ? 4 : 3, theme_now(), alpha, H_THEME);
}
static float colour_high(void) { return mixing || colour_now() < 0 ? 104 : 62; }   // with the strip of all colours, or without
static void colour_draw(Rect r, float alpha) {
  int now = colour_now(), n = COLOURS + 1;
  bool strip = mixing || now < 0;
  float wide = (r.w - 16) / (float)n, y = r.y + 31;
  for (int i = 0; i < n; i++) {
    float x = r.x + 8 + ((float)i + .5f) * wide, big = fminf(30, wide - 8) * (az_over((Rect){x - wide / 2, y - 24, wide, 48}) ? 1.08f : 1) * (1 - .12f * az_sprung(H_COLOUR, i)), ring = az_raised(H_COLOUR, i, i == COLOURS ? now < 0 : i == now);
    Rect c = {x - big / 2, y - big / 2, big, big};
    if (i < COLOURS) az_fill(c, big / 2, fade(i ? RGB(colours[i].hex) : role(INK), alpha));
    else {                                                    // all of them at once
      float px = 1 / on.scale;
      for (float at = 0; at < big; at += px) {                // pixel by pixel, round
        float d = at + px / 2 - big / 2, half = sqrtf(fmaxf(big * big / 4 - d * d, 0));
        az_fill((Rect){c.x + at, y - half, px, half * 2}, 0, fade(RGB(hue_at((at + px / 2) / big)), alpha));
      }
    }
    if (ring > .01f) az_stroke((Rect){c.x - 4, c.y - 4, big + 8, big + 8}, big / 2 + 4, 2, fade(role(INK), ring * alpha));
    if (alpha > .9f) az_hot((Rect){x - wide / 2, y - 24, wide, 48}, H_COLOUR, i, i < COLOURS ? colours[i].name : "Another colour");
  }
  if (!strip) return;
  hues = (Rect){r.x + 18, r.y + 66, r.w - 36, 22};
  int card = az_card_begin();
  for (int k = 0; k < 9; k++) az_gradient((Rect){hues.x + hues.w * (float)k / 9, hues.y, hues.w / 9 + 1 / on.scale, hues.h}, 0, fade(RGB(hue_at((float)k / 9)), alpha), fade(RGB(hue_at((float)(k + 1) / 9)), alpha), 1, 0);
  az_card_end(card, hues, hues.h / 2, 1, (Vec2){});
  if (az_over(hues) || az_pressed(H_MIXED, 0)) az_stroke((Rect){hues.x - 1, hues.y - 1, hues.w + 2, hues.h + 2}, 12, 2, fade(role(INK), .5f * alpha));
  if (now < 0) {                                              // the one it is
    float best = 0, least = 1e9f;
    for (int k = 0; k <= 256; k++) {
      Color a = RGB(hue_at((float)k / 256)), b = RGB(on.accent);
      float d = powf(a.r - b.r, 2) + powf(a.g - b.g, 2) + powf(a.b - b.b, 2);
      if (d < least) least = d, best = (float)k / 256;
    }
    float x = hues.x + 11 + (hues.w - 22) * best;
    az_shadow((Rect){x - 13, hues.y - 1, 26, 26}, 13, 5, fade(BLACK, .3f * alpha));
    az_fill((Rect){x - 13, hues.y - 2, 26, 26}, 13, fade(WHITE, alpha));
    az_fill((Rect){x - 10, hues.y + 1, 20, 20}, 10, fade(RGB(on.accent), alpha));
  }
  if (alpha > .9f) az_hot((Rect){hues.x - 6, hues.y - 11, hues.w + 12, 44}, H_MIXED, 0, "Another colour");
}
static void own(const char *page, const char *id, Rect r, float alpha, bool live) {
  (void)page;
  if (!live) alpha = fminf(alpha, .5f);                       // nothing on it is touched then
  if (IS(id, "theme")) theme_draw(r, alpha);
  else colour_draw(r, alpha);
}
void settings_act(AzHot h, float x) {
  if (h.what == H_THEME) read_pref_set("appearance", themes[h.n].key), theme_changed(), az_felt(AZ_TICK);
  else if (h.what == H_COLOUR && h.n < COLOURS) mixing = false, colour_set(colours[h.n].hex);
  else if (h.what == H_COLOUR) mixing = !mixing;
  else if (h.what == H_MIXED) colour_set(hue_at((x - hues.x - 11) / fmaxf(hues.w - 22, 1)));
  dirty = true;
}
static void along(const AzHand *h) {
  int to = az_tabs_hand(&themes_, h);
  if (to >= 0) settings_act((AzHot){.what = H_THEME, .n = to}, 0);
}
static void mixes(const AzHand *h) {                           // the colour under the finger, as it goes
  if (h->phase != AZ_GONE) settings_act((AzHot){.what = H_MIXED}, h->x);
}
AzGrab settings_grab(const AzHand *h) {
  if (h->on.what == H_THEME) return az_tabs_take(&themes_, h) ? along : NULL;
  return h->on.what == H_MIXED && (on.wide ? h->way == AZ_AT_ONCE : h->way == AZ_LEFTWARD || h->way == AZ_RIGHTWARD) ? mixes : NULL;
}
AzValue settings_value(int what, int n) {
  bool is = what == H_THEME ? n == theme_now() : what == H_COLOUR && n == (colour_now() < 0 ? COLOURS : colour_now());
  return what == H_THEME || what == H_COLOUR ? (AzValue){.kind = AZ_SWITCH, .on = is} : (AzValue){};
}

static void did(const char *page, const char *id, bool now, const char *text) {
  (void)page, (void)text;
  if (!library) return;
  if (IS(id, "haptics")) read_pref_turn("haptics", now), az_felt(AZ_TICK);
  else if (IS(id, "signin")) sign_in(true);
  else if (IS(id, "signin.end")) read_sign_in_end(library), signing = NOT;
  else if (IS(id, "id") && shelves->identity) host.wish(UI_COPY, shelves->identity, (Rect){}), say("Account ID copied"), az_felt(AZ_DONE);
  else if (IS(id, "aza")) host.wish(UI_OPEN_URL, "aza:app/read.aza.network", (Rect){});
  else if (IS(id, "signout")) {
    read_sign_out(library);
    az_menu_close();
    say("Signed out");
  }
  dirty = true;
}

void settings_typed(const char *id, const char *text, bool done) { (void)id, (void)text, (void)done; }
static int picture(const char *file) { return face_layer(file); }
void settings_open(const char *p) {
  az_hand_ends();
  az_type_end();
  az_menu_open("", "Settings");
  if (p && *p) az_menu_open(p, IS(p, "account") ? "Account" : p);
}
bool settings_step(float dt) {
  if (!az_menu_is_open()) return themes_.at.at = (float)theme_now(), mixing = false;
  return az_tabs_step(&themes_, theme_now(), dt);
}
void settings_frame(void) {
  static const ReadShelves *was;                              // only told apart by it, never looked into
  static double made;
  az_menu_ask = opened;
  az_menu_did = did;
  az_menu_drawn = own;
  az_menu_picture = picture;
  az_menu_accent = role(ACCENT);
  if (begins) begins = false, sign_in(true);
  sign_in_step();
  if (!az_menu_is_open()) return (void)(open_n = 0);
  if (was == shelves && !dirty && on.now - made < 32) return az_wake_in(32);   // "5 min ago" goes on by itself
  was = shelves;
  made = on.now;
  dirty = false;
  for (int i = 0; i < open_n; i++) make(open_pages[i]);
}
