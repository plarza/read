// In a window: every shelf with how many books are on it, and at its foot who is signed in and how things stand with the other devices.
#include "shelf.h"

static Spring slid = {-1, -1, 0};                             // 0 away, 1 there; -1: not known yet
static AzScroll list;
static const float WIDE = 232, ROW = 34, HEAD = 34;

float side_wide(void) { return on.wide ? roundf(WIDE * clampf(slid.at < 0 ? 1 : slid.at, 0, 1)) : 0; }
bool side_step(float dt) {
  if (slid.at < 0) slid.at = slid.to = read_pref_on("sidebar", true);
  return az_moves(&slid, dt, AZ_FEEL_SHEET);
}
void side_turn(void) {
  slid.to = slid.to > 0 ? 0 : 1;
  read_pref_turn("sidebar", slid.to > 0);
}
void side_close(void) {
  slid = (Spring){-1, -1, 0};
  az_scroll_reset(&list);
}

void me_draw(float x, float y, float size, float alpha) {
  float small = size * .04f * az_sprung(H_ME, 0);
  Rect r = {x + small, y + small, size - 2 * small, size - 2 * small};
  if (!mine || !face_picture(r, mine->picture, alpha)) {
    if (size > 40) az_panel(r, r.h / 2, alpha);
    else az_fill(r, r.h / 2, fade(role(LINE), alpha));
    char first[8] = "";
    if (mine && mine->account == READ_SIGNED_IN && mine->name && *mine->name) {   // somebody without a picture is their first letter
      size_t n = 1;
      while ((mine->name[n] & 0xc0) == 0x80 && n < 4) n++;
      memcpy(first, mine->name, n), first[n] = 0;
      if (*first >= 'a' && *first <= 'z') *first -= 32;
    }
    TextStyle t = in_middle(type(size * .42f, 640, INK));
    t.color.a *= alpha;
    if (*first) az_text(x + size / 2, y + size / 2 + size * .15f, first, t);
    else az_icon(AZ_PERSON, x + size / 2, y + size / 2, size * .42f, fade(role(INK), .85f * alpha));
  }
  az_stroke(r, r.h / 2, .5f, fade(role(INK), .14f * alpha));
  if (alpha > .5f) az_hot((Rect){x - 2, y - 2, size + 4, size + 4}, H_ME, 0, "Settings");
}
static const char *stands(void) {
  if (mine->account != READ_SIGNED_IN) return mine->account == READ_TURNED_AWAY ? "Signed out: sign in again" : "Keep your books everywhere";
  switch (mine->sync) {
  case READ_FULL: return "Your account is full";
  case READ_NEWER: return "Another device has a newer Read";
  case READ_OFFLINE: return mine->synced ? kept_format("Offline · synced %s", ago(mine->synced)) : "Offline";
  case READ_SYNCING: return mine->files_waiting ? kept_format("Sending %s", count_of(mine->files_waiting, "file", "files")) : "Syncing…";
  default: break;
  }
  if (*mine->problem) return "Not syncing: see Settings";
  if (!mine->synced) return "Not synced yet";
  az_wake_in(32);                                             // "2 minutes ago" is another in a while
  return kept_format("Synced %s", ago(mine->synced));
}

static int marked = -1;
void side_mark(int n) { marked = n, on.moving = true; }
// A shelf is known by the backs of its own books.
static void spines(float x, float m, int n) {
  static const float high[SPINES] = {13, 15, 11.5f, 14};
  int32_t at[SPINES];
  int count = shelf_first(n, at);
  float left = x - 8, foot = m + 7;
  for (int i = 0; i < SPINES; i++) {
    Rect r = {left + (float)i * 4.1f, foot - high[i], 3.4f, high[i]};
    az_fill(r, 0, i < count ? book_color(mine->books + at[i]) : fade(role(FAINT), .45f));
    if (i < count) az_stroke(r, 0, .5f, fade(role(INK), .22f));
  }
}
static void row(float x, float y, float w, int n, int icon, const char *name, int count) {
  bool is = n == filter_number(filter) && search_in() < .5f;
  Rect r = {x + 10, y + 1, w - 20, ROW - 2};
  az_ground(r, 9, H_SHELF_ROW, n, is, 1);
  if (n == marked) az_stroke(r, 9, 1.5f, role(INK)), marked = -1;
  float m = y + ROW / 2;
  if (icon == AZ_NONE) spines(x + 30, m, n);
  else az_icon((AzIcon)icon, x + 30, m, 14.5f, role(is ? INK : QUIET));
  float end = x + w - 22;
  if (count) end -= az_text(end, m + 4.8f, count_of(count, "", ""), at_right(numbers(type(12.5f, 450, QUIET)))) + 10;
  az_text(x + 48, m + 5, name, within(type(14, is ? 640 : 480, INK), end - x - 48));
  az_hot(r, H_SHELF_ROW, n, name);
}
void side_draw(void) {
  float w = WIDE, x = side_wide() - w, foot = 68;
  if (x <= -w) return;
  Rect all = {x, 0, w, on.h};
  az_fill(all, 0, az_ground_color(1));
  az_fill((Rect){x + w - .5f, 0, .5f, on.h}, 0, role(LINE));
  az_hot(all, H_NONE, 0, NULL);
  if (slid.to > 0) az_button((Rect){x + w - 46, 12, 36, 36}, AZ_SIDEBAR, 17, role(QUIET), H_SIDE, "Hide sidebar");
  Rect view = {x, 60, w, on.h - 60 - foot};
  az_clip_soft(view, list.at);
  float y = view.y + 4 - list.at;
  az_text(x + 22, y + 20, "Library", type(12.5f, 640, QUIET));
  y += HEAD - 4;
  static const AzIcon icons[] = {AZ_BOOKS, AZ_OPENED, AZ_FINISHED};
  for (int i = 0; i < ON_SHELF; i++, y += ROW) row(x, y, w, i, icons[i], filter_name(i), filter_count(i));
  y += 18;
  az_text(x + 22, y + 20, "Shelves", type(12.5f, 640, QUIET));
  y += HEAD - 4;
  for (int i = 0; i < mine->shelf_count; i++, y += ROW)
    if (y > view.y - ROW && y < view.y + view.h) row(x, y, w, ON_SHELF + i, AZ_NONE, filter_name(ON_SHELF + i), filter_count(ON_SHELF + i));
  Rect r = {x + 10, y + 1, w - 20, ROW - 2};
  az_ground(r, 9, H_NEW_SHELF, 0, false, 1);
  az_icon(AZ_PLUS, x + 30, y + ROW / 2, 12.5f, role(QUIET));
  az_text(x + 48, y + ROW / 2 + 5, "New shelf", type(14, 480, QUIET));
  az_hot(r, H_NEW_SHELF, 0, "New shelf");
  y += ROW + 12;
  az_unclip();
  az_scroll_area(&list, view, y + list.at - view.y - view.h);

  Rect you = {x + 8, on.h - foot + 6, w - 16, foot - 14};
  az_fill((Rect){x + 16, on.h - foot, w - 32, .5f}, 0, role(LINE));
  az_ground(you, 12, H_ME, 0, false, 1);
  me_draw(you.x + 10, you.y + you.h / 2 - 16, 32, 1);
  bool in = mine->account == READ_SIGNED_IN;
  float tx = you.x + 53, m = you.y + you.h / 2, room = you.x + you.w - 10 - tx;
  az_text(tx, m - 2.5f, in && mine->name && *mine->name ? mine->name : in && mine->handle ? mine->handle : "Sign in", within(type(14, 600, INK), room));
  az_text(tx, m + 14.5f, stands(), within(type(12, 430, QUIET), room));
  az_hot(you, H_ME, 0, "Account and settings");
}
