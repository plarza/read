// The book's contents, set in the face the book is read in, with a thread down its side that is drawn as far as one has read; and what was marked in it: highlights
// as they are on the page, and bookmarks.
#define Rect MacRect
#include <CoreFoundation/CoreFoundation.h>
#undef Rect
#include "panels_inside.h"

typedef enum { LINES, HIGHLIGHTS, BOOKMARKS, TABS } Tab;
static Tab tab;
static AzTabs tabs;
static AzScroll lists[TABS];
static bool fresh;                                            // just opened: the line one is at is to be in view

// ---- the lines

typedef struct { float y, high, plain; } Row;                 // plain: how high it is while it isn't the one that is read
static struct { uint64_t of; const ReadContent *in; int32_t count, done, current; float w; ReadFace face; Row *rows; float high; } laid;

static Written line_type(void) {
  float size = on.wide ? 15 : 17.5f;
  return (Written){.face = typography().face, .size = size, .step = roundf(size * 1.32f), .lines = 2, .color = role(INK), .even = true};
}
static float indent(const ReadContent *c) { return (float)(c->level < 3 ? c->level : 3) * 16; }
enum { THREAD = 26, WORDS = 52, PERCENT = 58, NOTED = 96 };    // from the card's edge; the room at the right
static float line_high(const ReadContent *c, float w, bool current) {
  Written how = line_type();
  how.weight = current ? 600 : 400;
  float room = w - WORDS - indent(c) - (current ? NOTED : PERCENT);
  bool short_ = (float)strlen(c->title) * how.size * .64f < room;   // most are plainly short enough
  return fmaxf((short_ ? how.step : fmaxf(written(0, 0, room, c->title, &how, false), how.step)) + (on.wide ? 16 : 22), on.wide ? 36 : 48);
}
// `most` lines more are measured; true: there are others left.
static bool lay_lines(float w, int32_t most) {
  const ReadContent *all;
  int32_t n = read_contents(reading(), &all);
  ReadFace face = typography().face;
  if (laid.of != book_number() || laid.in != all || laid.count != n || laid.w != w || laid.face != face) {
    laid.rows = realloc(laid.rows, (size_t)(n + 1) * sizeof *laid.rows);
    laid.of = book_number(), laid.in = all, laid.count = n, laid.w = w, laid.face = face, laid.done = 0, laid.current = -2;
  }
  for (; laid.done < n && most-- > 0; laid.done++) laid.rows[laid.done].plain = line_high(all + laid.done, w, false);
  return laid.done < n;
}
static void place_lines(int32_t current) {
  if (laid.current == current) return;
  laid.current = current;
  float y = 8;
  for (int32_t i = 0; i < laid.count; i++) {
    Row *r = laid.rows + i;
    r->y = y, r->high = i == current ? line_high(laid.in + i, laid.w, true) : r->plain;
    y += r->high;
  }
  laid.high = y + 12;
}
static void lines_draw(Rect card, Rect view, float alpha) {
  ReadNow now = read_now(reading());
  lay_lines(card.w, INT32_MAX);
  place_lines(now.line);
  int32_t n = laid.count;
  if (!n) return nothing(view, AZ_QUEUE, "No contents", alpha);
  AzScroll *list = lists + LINES;
  float end = laid.high + (on.wide ? 0 : on.foot) - view.h;
  if (fresh && now.line >= 0) {
    const Row *r = laid.rows + now.line;
    list->at = clampf(r->y + r->high / 2 - view.h * .42f, 0, fmaxf(end, 0));
  }
  fresh = false;
  float top = view.y - list->at, tx = card.x + THREAD;
  Written how = line_type();
  int32_t first;
  READ_PARTITION(first, n, k, laid.rows[k].y + laid.rows[k].high < list->at);
  az_clip_soft(view, list->at);
  // The thread: all of the book, and as much of it as was read.
  const Row *a = laid.rows, *z = laid.rows + n - 1;
  float from = top + a->y + a->high / 2, to = top + z->y + z->high / 2, here = from;
  if (now.line >= 0) {
    const Row *c = laid.rows + now.line;
    double begins = laid.in[now.line].progress, ends = 1;
    for (int32_t k = now.line + 1; k < n && ends == 1; k++)
      if (laid.in[k].progress > begins) ends = laid.in[k].progress;
    float into = (float)fmin(fmax((now.progress - begins) / fmax(ends - begins, 1e-6), 0), 1), next = now.line + 1 < n ? c[1].y + c[1].high / 2 : c->y + c->high;
    here = top + mixf(c->y + c->high / 2, next, now.line + 1 < n ? into : into * .5f);
    to = fmaxf(to, here);
  }
  az_fill((Rect){tx - 1, from, 2, to - from}, 1, fade(role(INK), .13f * alpha));
  if (now.line >= 0) az_fill((Rect){tx - 1, from, 2, here - from}, 1, fade(role(ACCENT), alpha));
  for (int32_t i = first; i < n; i++) {
    Rect r = {card.x + 8, top + laid.rows[i].y, card.w - 16, laid.rows[i].high};
    if (r.y > view.y + view.h) break;
    const ReadContent *c = laid.in + i;
    bool current = i == now.line, read = !current && c->progress < now.progress;
    float m = r.y + r.h / 2, in = az_press(H_LINE, i), x = card.x + WORDS + indent(c), right = card.x + card.w - 20;
    az_ground((Rect){r.x + 28, r.y + 1, r.w - 28, r.h - 2}, 12, H_LINE, i, false, alpha);
    float dot = current ? 9 : c->level ? 0 : 5;
    if (dot > 0) az_fill((Rect){tx - dot / 2, m - dot / 2, dot, dot}, dot / 2, current || read || !i ? fade(role(ACCENT), alpha) : fade(role(FAINT), alpha));
    Written t = how;
    t.weight = current ? 600 : 400;
    t.color = fade(role(INK), (current ? 1 : (c->level ? .74f : .92f) * (read ? .80f : 1)) * (1 - .3f * in) * alpha);
    float room = right - x - (current ? NOTED - 20 : PERCENT - 20), high = written(x, 0, room, c->title, &t, false);
    written(x, m - high / 2, room, c->title, &t, true);
    char p[8];
    percent_text(p, c->progress);
    TextStyle s = numbers(at_right(type(on.wide ? 12 : 13.5f, current ? 600 : 450, current ? ACCENT : QUIET)));
    s.color.a *= alpha;
    az_text(right, m + s.size * .35f, current ? "You’re here" : p, s);
    if (alpha > .5f && az_clipped(r).h > 24) az_hot(r, H_LINE, i, current ? kept_format("%s, you’re here", c->title) : kept_format("%s, %s", c->title, p));
  }
  az_unclip();
  az_scroll_area(list, view, end);
}

// ---- what was marked

typedef struct { float y, high; bool head; const char *text, *note; double progress; ReadTint tint; char id[64]; uint64_t key; const char *anchor; } Mark;
typedef struct { uint64_t of; float w; AzaArena arena; Mark *marks; int count; float high; } Marks;
static Marks marks[TABS];
static AzSwipe swiped;
static int hovered;                                           // the one the mouse is on

static const char *day_of(AzaArena *in, int64_t ms) {         // "3 Dec 2026", as is said where one lives
  static CFDateFormatterRef says;
  if (!says) {
    CFLocaleRef here = CFLocaleCopyCurrent();
    CFStringRef how = CFDateFormatterCreateDateFormatFromTemplate(NULL, CFSTR("dMMMy"), 0, here);
    says = CFDateFormatterCreate(NULL, here, kCFDateFormatterNoStyle, kCFDateFormatterNoStyle);
    if (how) CFDateFormatterSetFormat(says, how), CFRelease(how);
    CFRelease(here);
  }
  char out[64] = "";
  CFStringRef s = CFDateFormatterCreateStringWithAbsoluteTime(NULL, says, (double)ms / 1000 - kCFAbsoluteTimeIntervalSince1970);
  if (s) CFStringGetCString(s, out, sizeof out, kCFStringEncodingUTF8), CFRelease(s);
  return aza_put_text(in, aza_str(out));
}
static const ReadBook *book_now(void) { return read_book(shelves, read_open_id(reading())); }
static Written mark_type(Tab t) {
  float size = on.wide ? 14.5f : 16.5f;
  return (Written){.face = typography().face, .size = size, .step = roundf(size * 1.42f), .lines = t == HIGHLIGHTS ? 6 : 2, .color = role(INK)};
}
enum { EDGE = 24 };
static const char *words_of(const ReadMarked *m, Tab t, AzaArena *in) {
  AzaStr words = aza_trim(m->text);
  if (words.length > 2048) {                                  // more is never seen; and not cut in the middle of a letter
    words.length = 2048;
    while (words.length && ((uint8_t)words.at[words.length] & 0xc0) == 0x80) words.length--;
  }
  return words.length ? aza_put_text(in, words) : t == HIGHLIGHTS ? "Highlight" : "Bookmark";
}
static float mark_high(const char *text, Tab t, float w) {
  Written how = mark_type(t);
  if (t == HIGHLIGHTS) how.to = (int)strlen(text);
  return written(0, 0, w - 2 * EDGE - (t == BOOKMARKS ? 22 : 0), text, &how, false);
}
static void lay_marks(Tab t, float w) {
  const ReadBook *b = book_now();
  const ReadMarked *all = !b ? NULL : t == HIGHLIGHTS ? b->highlights : b->bookmarks;
  int32_t n = !b ? 0 : t == HIGHLIGHTS ? b->highlight_count : b->bookmark_count;
  Marks *m = marks + t;
  uint64_t of = (uint64_t)n + 1;
  for (int32_t i = 0; i < n; i++) of = (of ^ aza_hash(aza_str(all[i].id))) * 0x9e3779b97f4a7c15u + all[i].tint;
  of += (uint64_t)typography().face;
  if (m->of == of && m->w == w) return;
  aza_arena_free(&m->arena);
  *m = (Marks){.of = of, .w = w};
  m->marks = AZA_PUTS(&m->arena, Mark, (size_t)n * 2 + 1);
  float y = 4;
  const char *under = NULL;
  for (int32_t i = 0; i < n; i++) {
    const char *anchor = aza_put_text(&m->arena, all[i].anchor), *heading = read_heading_of(reading(), anchor);
    if (!under || strcmp(under, heading ? heading : "")) {    // under the chapter they are in
      under = aza_put_text(&m->arena, aza_str(heading ? heading : ""));
      float high = !*under ? 8 : i ? 38 : 28;
      m->marks[m->count++] = (Mark){.y = y, .high = high, .head = true, .text = under};
      y += high;
    }
    char p[8];
    percent_text(p, all[i].progress);
    Mark one = {.y = y, .text = words_of(all + i, t, &m->arena), .progress = all[i].progress, .tint = all[i].tint, .key = aza_hash(aza_str(all[i].id)) | 1, .anchor = anchor};
    one.note = aza_put_format(&m->arena, "%s · %s", p, day_of(&m->arena, all[i].made)).at;
    az_copy_text(one.id, sizeof one.id, all[i].id);
    one.high = 10 + mark_high(one.text, t, w) + 28 + 6;
    m->marks[m->count++] = one;
    y += one.high;
  }
  m->high = y + 12;
}
static const Mark *mark_at(Tab t, int n) { return (t == HIGHLIGHTS || t == BOOKMARKS) && n >= 0 && n < marks[t].count && !marks[t].marks[n].head ? marks[t].marks + n : NULL; }

static void marks_draw(Tab t, Rect card, Rect view, float alpha) {
  lay_marks(t, card.w);
  Marks *m = marks + t;
  if (!m->count) return nothing(view, t == HIGHLIGHTS ? AZ_MARKER : AZ_BOOKMARK, t == HIGHLIGHTS ? "No highlights" : "No bookmarks", alpha);
  AzScroll *list = lists + t;
  float top = view.y - list->at;
  int first;
  READ_PARTITION(first, m->count, k, m->marks[k].y + m->marks[k].high < list->at);
  Written how = mark_type(t);
  az_clip_soft(view, list->at);
  for (int i = first; i < m->count; i++) {
    const Mark *k = m->marks + i;
    Rect r = {card.x + 8, top + k->y, card.w - 16, k->high};
    if (r.y > view.y + view.h) break;
    if (k->head) {
      head_text(card.x + EDGE, r.y + r.h - 10, card.w - 2 * EDGE, k->text, alpha);
      continue;
    }
    float aside = az_swipe_row(&swiped, H_MARKED, i, r, (AzSide){AZ_TRASH, role(RED), WHITE}, (AzSide){}), x = card.x + EDGE + aside, w = card.w - 2 * EDGE;
    if (!aside) az_ground((Rect){r.x + 4, r.y + 1, r.w - 8, r.h - 2}, 14, H_MARKED, i, false, alpha);
    how.color = fade(role(INK), alpha * (1 - .2f * az_press(H_MARKED, i)));
    if (t == HIGHLIGHTS) how.to = (int)strlen(k->text), how.behind = fade(tints[k->tint], (on.dark ? .34f : .36f) * alpha);
    else x += 22, w -= 22, az_icon(AZ_BOOKMARKED, x - 15, r.y + 10 + how.step / 2, 13, fade(role(ACCENT), alpha));
    float high = written(x, r.y + 10, w, k->text, &how, true), foot = r.y + 10 + high + 20;
    TextStyle s = numbers(type(on.wide ? 12 : 13.5f, 450, QUIET));
    s.color.a *= alpha;
    float note = x;
    Rect dot = {};
    if (t == HIGHLIGHTS) {
      float big = 10 * (1 - .12f * az_sprung(H_MARK_TINT, i)), reach = on.wide ? 12 : 22;
      az_fill((Rect){x + 5 - big / 2, foot - s.size * .35f - big / 2, big, big}, big / 2, fade(tints[k->tint], alpha));
      dot = (Rect){x + 5 - reach, foot - s.size * .35f - reach, reach * 2, reach * 2};
      note += 18;
    }
    az_text(note, foot, k->note, s);
    if (alpha < .5f || az_clipped(r).h < 24) continue;         // what is left of it under an edge is no row
    az_hot(r, H_MARKED, i, kept_format("%s, %s%s", k->text, t == HIGHLIGHTS ? kept_format("%s, ", tint_names[k->tint]) : "", k->note));
    if (dot.w > 0) az_hot(dot, H_MARK_TINT, i, "Change colour");
    if (on.wide && az_over(r)) az_button((Rect){r.x + r.w - 38, foot - 20, 32, 30}, AZ_TRASH, 12.5f, role(QUIET), H_MARK_AWAY, t == HIGHLIGHTS ? "Remove highlight" : "Remove bookmark"), hovered = i;
  }
  az_unclip();
  az_scroll_area(list, view, m->high + (on.wide ? 0 : on.foot) - view.h);
}

// ---- all of it

void contents_open(void) {
  fresh = true;
  tab = LINES;
  tabs = (AzTabs){};
  for (int i = 0; i < TABS; i++) az_scroll_reset(lists + i);
}
void contents_end(void) {
  for (int i = 0; i < TABS; i++) aza_arena_free(&marks[i].arena), marks[i] = (Marks){};
  free(laid.rows);
  memset(&laid, 0, sizeof laid);
  swiped = (AzSwipe){};
}
bool contents_step(float dt) {
  bool moving = az_tabs_step(&tabs, (int)tab, dt);
  return az_swipe_step(&swiped, dt, swiped.what ? contents_which(swiped.what, swiped.n) : 0) || moving;
}
static float above(void) { return card_head() + (on.wide ? 30 : 36) + 12; }
float contents_high(float w) {
  if (tab != LINES) return lay_marks(tab, w), above() + (marks[tab].count ? marks[tab].high : 0);
  lay_lines(w, INT32_MAX);
  place_lines(read_now(reading()).line);
  return above() + (laid.count ? laid.high : 0);
}
void contents_draw(Rect card, float alpha) {
  const ReadBook *b = book_now();
  const char *names[TABS] = {"Contents", b && b->highlight_count ? kept_format("Highlights %d", b->highlight_count) : "Highlights", b && b->bookmark_count ? kept_format("Bookmarks %d", b->bookmark_count) : "Bookmarks"};
  float high = on.wide ? 30 : 36, head = above();
  Rect view = {card.x, card.y + head, card.w, card.h - head};
  if (tab == LINES) lines_draw(card, view, alpha);
  else marks_draw(tab, card, view, alpha);
  az_tabs(&tabs, (Rect){card.x + 16, card.y + card_head(), card.w - 32, high}, names, TABS, (int)tab, alpha, H_TAB);
}
bool contents_ready(float w, bool again) {                    // a little of what it will need first; true: there is more
  static int at;                                              // of the marks: how many were set
  if (again) at = -1;
  if (at < 0) {
    AzaArena arena = {};
    day_of(&arena, 0);
    aza_arena_free(&arena);
    return at = 0, true;
  }
  if (lay_lines(w, 64)) return true;
  const ReadBook *b = book_now();
  AzaArena arena = {};
  for (int k = 0; b && k < 8 && at < b->highlight_count; k++, at++) mark_high(words_of(b->highlights + at, HIGHLIGHTS, &arena), HIGHLIGHTS, w);
  aza_arena_free(&arena);
  return b && at < b->highlight_count;
}
uint64_t contents_which(int what, int n) {
  const Mark *k = what == H_MARKED || what == H_MARK_TINT ? mark_at(tab, n) : NULL;
  return k ? k->key : 0;
}
AzValue contents_value(int what, int n) { return what == H_TAB ? (AzValue){.kind = AZ_SWITCH, .on = n == (int)tab} : (AzValue){}; }

// ---- what is done with a mark

static struct { char book[128], id[64], title[128]; AzaBuf anchor, text; double progress; ReadTint tint; Tab tab; } held;   // the one that is asked about, or was just taken out: whole
static bool hold_on_to(const Mark *k) {
  const ReadBook *b = k ? book_now() : NULL;
  const ReadMarked *all = !b ? NULL : tab == HIGHLIGHTS ? b->highlights : b->bookmarks;
  int32_t n = !b ? 0 : tab == HIGHLIGHTS ? b->highlight_count : b->bookmark_count, i = 0;
  while (i < n && strcmp(all[i].id, k->id)) i++;
  if (i == n) return false;
  az_copy_text(held.book, sizeof held.book, b->id);
  memcpy(held.id, k->id, sizeof held.id);
  az_copy_text(held.title, sizeof held.title, k->text);
  aza_clear(&held.anchor), aza_add(&held.anchor, all[i].anchor);
  aza_clear(&held.text), aza_add(&held.text, all[i].text);
  held.progress = all[i].progress, held.tint = all[i].tint, held.tab = tab;
  return true;
}
static void put_back(void) {
  if (!library) return;
  if (held.tab == HIGHLIGHTS) read_highlight(library, held.book, aza_all(&held.anchor), aza_all(&held.text), held.progress, held.tint);
  else read_bookmark(library, held.book, aza_all(&held.anchor), aza_all(&held.text), held.progress);
}
static void take_out(void) {
  read_unmark(library, held.id);
  az_say(held.tab == HIGHLIGHTS ? "Highlight removed" : "Bookmark removed", "Undo", put_back);
  az_felt(AZ_DONE);
}
enum { COPY = READ_TINTS, SHARE, TAKE_OUT, ALL };
static AzChoice choice(int i) {
  if (held.tab == BOOKMARKS) return (AzChoice){.icon = AZ_TRASH, .title = "Remove bookmark", .red = true};
  if (i < READ_TINTS) return (AzChoice){.icon = i == (int)held.tint ? AZ_CHECK : AZ_MARKER, .title = tint_names[i], .ticked = i == (int)held.tint, .color = tints[i]};
  if (i == COPY) return (AzChoice){.icon = AZ_SHELVES, .title = "Copy"};
  if (i == SHARE) return (AzChoice){.icon = AZ_SHARE, .title = "Share"};
  return (AzChoice){.icon = AZ_TRASH, .title = "Remove highlight", .red = true};
}
static void chose(int i) {
  if (!library) return;
  if (held.tab == BOOKMARKS || i == TAKE_OUT) return take_out();
  if (i < READ_TINTS) read_recolor(library, held.id, (ReadTint)i), az_felt(AZ_TICK);
  else host.wish(i == COPY ? UI_COPY : UI_SHARE, held.text.at ? held.text.at : "", (Rect){on.w / 2, on.h / 2, 1, 1});
}
static bool asks(int n) {
  if (!hold_on_to(mark_at(tab, n))) return false;
  az_choices_open(&(AzChoices){.title = held.title, .count = tab == HIGHLIGHTS ? ALL : 1, .at = choice, .did = chose});
  return true;
}
bool contents_hold(AzHot h) {
  if ((h.what != H_MARKED && h.what != H_MARK_TINT) || !asks(h.n)) return false;
  az_felt(AZ_GRAB);
  return true;
}
void contents_act(AzHot h) {
  const Mark *k = h.what == H_MARK_AWAY ? mark_at(tab, hovered) : mark_at(tab, h.n);
  switch (h.what) {
  case H_TAB:
    if ((int)tab != h.n) az_felt(AZ_TICK);
    tab = (Tab)h.n;
    break;
  case H_LINE:
    read_mark_return(reading());
    read_go_line(reading(), h.n);
    go_and_read();
    break;
  case H_MARKED:
    if (!k) break;
    read_mark_return(reading());
    read_go_anchor(reading(), k->anchor);
    go_and_read();
    break;
  case H_MARK_TINT: asks(h.n); break;
  case H_MARK_AWAY:
    if (hold_on_to(k)) take_out();
    break;
  }
}
static void pull(const AzHand *h) {
  az_swipe_hand(&swiped, h, h->phase == AZ_TOUCH ? h->which : contents_which(swiped.what, swiped.n), true, false);
  int n = swiped.n;
  if (az_swiped(&swiped, h) < 0 && hold_on_to(mark_at(tab, n))) take_out();
}
static void along(const AzHand *h) {
  int to = az_tabs_hand(&tabs, h);
  if (to >= 0) contents_act((AzHot){.what = H_TAB, .n = to});
}
AzGrab contents_grab(const AzHand *h) {
  if (h->on.what == H_TAB) return az_tabs_take(&tabs, h) ? along : NULL;
  return !on.wide && h->way == AZ_LEFTWARD && h->on.what == H_MARKED && mark_at(tab, h->on.n) ? pull : NULL;
}
