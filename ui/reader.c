// A book, open: it comes out of its place on the shelf, its front turns away and the page grows to fill the screen, and back the same way. Over the page, when they are asked for,
// a bar and a slider; and whose a finger is that comes down on it.
#include "reader_inside.h"
#include "base/task.h"

static const float TOP = 34, FOOT = 34, WIDE_TOP = 52, WIDE_FOOT = 40;   // room for the lines above and below a page
static const float TAPPED = .35f;                              // seconds: longer than that a finger rests, and means words
static const float SLACK = 4;                                  // points a finger may move and still have tapped
static const float LINGERS = 2.4f;                             // seconds the controls stay after a mouse has come to rest
static const float ASIDE = .24f;                               // of the width: a tap there turns the page

Here here = {.scale = 1};
static struct {
  char id[128];
  bool on;                                                    // there is a book here, or it is on its way out
  AzOpening out;                                              // out of its place on the shelf
  char problem[256];                                          // why it can't be opened
  bool waits;                                                 // it isn't on this device yet
  struct { char anchor[1024]; int32_t part; ReadSpan span; bool set; } to;   // where it is to be opened
} book;
static ReadTypography set_as;                                  // as the page is
static float page_w, page_h;
static Spring ribbon, way_back, done;
static int read_part, read_page = -1;                          // the page whose time is taken
static double hides;                                           // when a mouse at rest takes the controls with it
static float was_px, was_py;
static AzTurning heading;

ReadReader *reading(void) { return book.on && book.out.card.in.to > 0 ? here.r : NULL; }
bool reader_is_open(void) { return book.on && book.out.card.in.to > 0; }
float reader_in(void) {
  if (!book.on) return 0;
  return az_opening_in(&book.out, on.h);
}
static bool rests(void) { return reader_is_open() && reader_in() == 1; }

static Color of(uint32_t rgb, float a) { return (Color){(float)(rgb >> 16 & 255) / 255, (float)(rgb >> 8 & 255) / 255, (float)(rgb & 255) / 255, a}; }
Color ink(float a) { return of(here.paper.ink, a); }
Color paper_color(float a) { return of(here.paper.page, a); }
void percent(char out[8], double progress) { snprintf(out, 8, "%d%%", (int)lround((progress >= .0005 && progress < .01 ? .01 : progress) * 100)); }   // begun is 1%, never 0

void pane(Rect r, float radius, float solid) {
  Color c = paper_color(1), i = ink(1);
  float up = here.paper.dark ? .11f : 0;                       // on black paper black glass would have no edge: it is raised a little
  az_shadow((Rect){r.x, r.y + 5, r.w, r.h}, radius, 16, fade(BLACK, here.paper.dark ? .30f : .12f));
  az_behind(r);
  az_glass(r, radius, (Glass){.kind = here.paper.dark ? GLASS_DARK : GLASS_LIGHT, .tint = {mixf(c.r, i.r, up), mixf(c.g, i.g, up), mixf(c.b, i.b, up), solid}});
  az_stroke(r, radius, .5f, ink(.10f));
}

// ---- the book

void here_changed(void) {
  if (!here.r) return;
  here.now = read_now(here.r);
  here.paper = read_colours(here.r);
}
static void show(void *context, ReadMove move) {
  (void)context;
  if (!here.r) return;
  here_changed();
  marking_end();
  note_close();
  sound_end();
  pages_lie();
  if (here.now.scroll) pages_forget(), scroll_show(move);
  else scroll_forget(), pages_show(move);
  az_wake();
}
static void again(void *context) {
  (void)context;
  here_changed();
  az_wake();
}
static void outside(void *context, const char *url) {
  (void)context;
  host.wish(UI_OPEN_URL, url, (Rect){});
}
static void screen(void *context, int32_t way) {
  (void)context;
  scroll_go(way);
}

// What is written on a PDF's page is made out from how it is drawn, which may take longer than a frame.
typedef struct { const ReadLeaf *leaf; bool known; } Made;
static Made made[8];
static uint32_t made_n;
static void makes_out(void *context) {
  const ReadLeaf *l = context;
  int32_t length;
  read_leaf_text(l, &length);
  az_lock();
  for (int i = 0; i < 8; i++)
    if (made[i].leaf == l) made[i].known = true;
  aza_snap_drop(l);
  az_unlock();
  az_wake();
}
bool words_known(const ReadLeaf *l) {
  static AzaPool *pool;
  if (!here.pdf) return true;
  for (int i = 0; i < 8; i++)
    if (made[i].leaf == l) return made[i].known;
  if (!pool) pool = aza_pool_new("read words", 1);
  Made *w = made + (made_n++ & 7);
  if (w->leaf) aza_snap_drop(w->leaf);
  *w = (Made){aza_snap_hold(l), false};
  aza_run(pool, makes_out, (void *)aza_snap_hold(l));
  return false;
}
static void words_forget(void) {
  for (int i = 0; i < 8; i++)
    if (made[i].leaf) aza_snap_drop(made[i].leaf);
  memset(made, 0, sizeof made);
}

static void lies(void) {                                       // where a page stands, and how large it is
  float top = on.wide ? WIDE_TOP : on.top + TOP, foot = on.wide ? WIDE_FOOT : on.foot + FOOT;
  here.page = (Rect){on.left, top, on.w - on.left - on.right, maxf(on.h - top - foot, 40)};
}
static void goes_to(void) {
  if (!book.to.set || !here.r) return;
  book.to.set = false;
  if (*book.to.anchor) read_go_anchor(here.r, book.to.anchor);
  else if (book.to.part >= 0) read_go_hit(here.r, book.to.part, book.to.span);
}
static void from_shelf(void) {                                 // where it stands now
  Spot s = library_spot(book.id);
  book.out.from = s.r, book.out.yaw = s.yaw, book.out.pitch = s.pitch, book.out.there = s.there;
}
static void begins(void) {
  if (here.r || !book.on || on.w <= 0) return;
  const ReadBook *b = shelves ? read_book(shelves, book.id) : NULL;
  lies();
  here.pdf = b && b->format == READ_PDF_FILE;
  here.paper = read_paper(here.pdf ? READ_AUTO : typography().paper, on.dark);
  book.waits = b && !b->here;
  if (book.waits || *book.problem) return;
  AzaError why = {};
  set_as = typography();
  page_w = here.page.w, page_h = here.page.h;
  here.r = read_open(library, book.id, &set_as, on.dark, page_w, page_h, (ReadHost){.show = show, .again = again, .outside = outside, .screen = screen}, &why);
  if (!here.r) return az_copy_text(book.problem, sizeof book.problem, *why.message ? why.message : "It can’t be read.");
  here.pdf = read_is_pdf(here.r);
  read_page = -1;
  read_pace_rests();
  show(NULL, READ_STAYS);
  goes_to();
}
static void shut(void) {                                       // it is back on its shelf
  notes_forget();
  marking_forget();
  pages_forget();
  scroll_forget();
  words_forget();
  read_close(here.r);
  here = (Here){.scale = 1};
  closer = (AzCloser){.z = 1};
  ribbon = way_back = done = (Spring){};
  heading = (AzTurning){};
  book = (typeof(book)){};
  library_hide(NULL);
}

void reader_open(const char *id, const char *anchor, int32_t part, ReadSpan span) {
  bool same = book.on && !strcmp(book.id, id);
  if (book.on && !same) shut();
  if (!same) {
    az_copy_text(book.id, sizeof book.id, id);
    book.on = true;
    if (on.w > 0 && !on.first) from_shelf();
    else book.out = (AzOpening){.card = {.in = {1, 1, 0}, .tall = {1, 1, 0}}, .front = {1, 1, 0}};   // it was left open: there is nothing to come out of
  }
  book.to.part = part, book.to.span = span;
  az_copy_text(book.to.anchor, sizeof book.to.anchor, anchor ? anchor : "");
  book.to.set = anchor || part >= 0;
  az_type_end();
  az_book_opens(&book.out);
  library_hide(book.id);
  if (!on.wide) here.controls.to = 0;
  host.wish(UI_BARS, "", (Rect){});
  if (here.r) goes_to();
  else begins();
  az_wake();
}
static void closes(void) {                                     // it is on its way back
  panel_close();
  note_close();
  picture_close();
  marking_end();
  sound_end();
  here.controls.to = 0;
  if (here.r) read_rested(here.r);
  from_shelf();
  host.wish(UI_BARS, "1", (Rect){});
  az_wake();
}
void reader_close(void) {
  if (!reader_is_open()) return;
  az_book_shuts(&book.out);
  closes();
}
void reader_end(void) {
  if (!book.on) return;
  host.wish(UI_BARS, "1", (Rect){});
  shut();
}
void reader_ready(const char *id) {
  const ReadBook *b = shelves ? read_book(shelves, id) : NULL;
  if (!b || !b->here || on.w <= 0 || (book.on && !strcmp(id, book.id))) return;
  Rect was = here.page;
  lies();
  ReadTypography t = typography();
  read_ready(library, b, &t, here.page.w, here.page.h);
  if (book.on) here.page = was;
}
void reader_library_changed(void) {
  if (here.r) read_library_changed(here.r);
  else if (book.on && book.waits) begins();
}
void reader_moved(const char *id) {
  if (reading() && !strcmp(book.id, id)) read_followed(here.r);
}

void reader_controls(bool shown) {
  if (!book.on || (here.controls.to > 0) == shown) return;
  here.controls.to = shown;
  read_pace_rests();
  if (shown && !on.wide) marking_end();                        // a mouse on its way to the colours brings the controls too
  if (!on.wide) host.wish(UI_BARS, shown ? "1" : "", (Rect){});
  az_wake();
}

// ---- what is on the screen

int stands(Stands *out, int most) { return !here.r ? 0 : here.now.scroll ? scroll_stand(out, most) : pages_stand(out, most); }
bool stands_at(float x, float y, Stands *out) {
  Stands all[8];
  for (int i = 0, n = stands(all, 8); i < n; i++) {
    Vec2 p = on_leaf(all + i, x, y);
    if (p.x >= 0 && p.y >= 0 && p.x < all[i].leaf->w && p.y < all[i].leaf->h) return *out = all[i], true;
  }
  return false;
}
Rect span_on_screen(const Stands *s, ReadSpan span) {
  enum { MOST = 256 };
  ReadBox all[MOST];
  Rect r = {};
  float x1 = 0, y1 = 0;
  for (int32_t i = 0, n = s->leaf->way->boxes(s->leaf, span, all, MOST); i < n; i++) {
    Rect b = off_leaf(s, all[i]);
    if (!i) r = b, x1 = b.x + b.w, y1 = b.y + b.h;
    r.x = minf(r.x, b.x), r.y = minf(r.y, b.y), x1 = maxf(x1, b.x + b.w), y1 = maxf(y1, b.y + b.h);
  }
  return (Rect){r.x, r.y, x1 - r.x, y1 - r.y};
}

ReadSpan link_words(const ReadLeaf *l, int32_t link) { return here.pdf ? read_pdf_link_words(l, link) : l->links[link].span; }

Rect beside_words(Rect words, float w, float h) {              // under them if there is room, else over them; in line with their middle
  float gap = on.wide ? 14 : 28, low = on.h - (on.wide ? WIDE_FOOT : on.foot + 8), top = on.wide ? 8 : on.top + 4, y = words.y + words.h + gap;
  if (y + h > low) y = words.y - gap - h;
  if (y < top) y = low - h;                                    // they fill the screen
  float x = clampf(words.x + words.w / 2 - w / 2, on.left + 16, maxf(on.w - on.right - w - 16, on.left + 16));
  return (Rect){roundf(x), roundf(y), w, h};
}
void leaf_draw(const Stands *s, float alpha) {
  enum { MOST = 256 };
  static ReadMark marks[MOST];
  float x0 = maxf(-s->x, 0) / s->scale, y0 = maxf(-s->y, 0) / s->scale, x1 = minf((on.w - s->x) / s->scale, s->leaf->w), y1 = minf((on.h - s->y) / s->scale, s->leaf->h);
  if (x1 <= x0 || y1 <= y0) x0 = y0 = 0, x1 = s->leaf->w, y1 = minf(s->leaf->h, on.h);   // beside the screen: all of it is made ready
  int32_t n = read_marks_on(here.r, s->leaf, marks, MOST - 1);
  n += marking_selects(s->leaf, marks + n);
  sheet_draw(s->leaf, &here.paper, marks, n, (Sheet){s->x, s->y, s->scale, {x0, y0, x1 - x0, y1 - y0}, alpha});
}

// ---- the lines above and below it

static float margin(void) {                                    // the ends of what is written under the text stand under its own
  if (here.pdf) return 24;
  ReadTypography t = typography();
  return read_geometry(here.page.w, here.page.h, t.margin, t.size, !t.scroll, t.spread, t.width).gap / 2;
}
static TextStyle note(float a) { return (TextStyle){.size = 12.5f, .weight = 470, .color = ink(a)}; }
static void left_text(char *out, size_t size) {
  int32_t left = here.now.left, minutes = left > 0 ? read_pace_minutes(left) : -1;
  if (minutes >= 60) snprintf(out, size, "%d h %d min left in the %s", minutes / 60, minutes % 60, here.pdf ? "book" : "chapter");
  else if (minutes >= 0) snprintf(out, size, "%d min left in the %s", minutes, here.pdf ? "book" : "chapter");
  else if (here.pdf) {
    ReadSpan two = pages_numbers();
    if (two.to - two.from > 1) snprintf(out, size, "Pages %d and %d of %d", two.from + 1, two.to, here.now.pages);
    else snprintf(out, size, "Page %d of %d", two.from + 1, here.now.pages);
  } else if (!left) snprintf(out, size, "Last page of the chapter");
  else snprintf(out, size, left == 1 ? "1 page left in the chapter" : "%d pages left in the chapter", left);
}
static void lines_draw(float a) {
  const char *name = here.now.heading ? here.now.heading : here.now.title;
  uint64_t is = 1469598103934665603u;
  for (const char *c = name; *c; c++) is = (is ^ (uint8_t)*c) * 1099511628211u;
  float turned = az_turns(&heading, is, name, ""), y = here.page.y - (on.wide ? 22 : 13), most = on.w - 180;
  if (turned < 1) az_text(on.w / 2, y, heading.was[0], within(in_middle(note(.5f * a * (1 - ease(turned, 0, .5f)))), most));
  az_text(on.w / 2, y, heading.now[0], within(in_middle(note(.5f * a * ease(turned, .4f, 1))), most));
  a *= 1 - clampf(maxf(way_back.at, done.at), 0, 1);
  if (a <= .01f) return;
  char left[96], far[8];
  left_text(left, sizeof left);
  percent(far, here.now.progress);
  float x = margin(), foot = here.page.y + here.page.h + (on.wide ? 22 : 20), wide = az_text(here.page.x + here.page.w - x, foot, far, numbers(at_right(note(.5f * a))));
  az_text(here.page.x + x, foot, left, within(numbers(note(.5f * a)), here.page.w - x * 2 - wide - 16));
}

// A bookmark is a ribbon. It falls in from the top edge, and swings to rest.
static void ribbon_draw(float a) {
  float in = ribbon.at;
  if (in < .004f) return;
  float w = 15, high = on.wide ? 40 : on.top + 25, x = on.w - on.right - (on.wide ? 24 : 54) - w, y = (in - 1) * (high + 8);
  Color c = fade(role(ACCENT), a);
  az_shadow((Rect){x, y - 38, w, high + 38 - w * .3f}, 0, 4, fade(BLACK, .20f * a));
  az_fill((Rect){x, y - 40, w, high + 40 - w * .45f}, 0, c);
  az_clip((Rect){x, y + high - w * .45f - .5f, w, w});          // its end is cut in as a real one's is, so that it doesn't fray
  az_icon(AZ_BOOKMARKED, x + w / 2, y + high - w * .75f, w * 1.62f, c);
  az_unclip();
  az_gradient((Rect){x, y - 40, w / 2, high + 40 - w * .45f}, 0, fade(WHITE, .10f * a), fade(WHITE, 0), 1, 0);
}

// ---- the bar

static void tool(Rect r, AzIcon icon, float size, const char *name, int what, Color c) {
  float lit = maxf(az_over(r) ? .07f : 0, .12f * az_press(what, 0)), k = 1 - .10f * az_sprung(what, 0);
  if (lit > .002f) az_fill((Rect){r.x + 4, r.y + 4, r.w - 8, r.h - 8}, 18, ink(lit));
  az_icon(icon, r.x + r.w / 2, r.y + r.h / 2, size * k, c);
  az_hot(r, what, 0, name);
  if (az_over(r)) az_tip(r, name);
}
static float bar_middle(void) { return on.wide ? 28 : maxf(on.top + 21, 32); }
static void bar_draw(float in) {
  if (in < .004f) return;
  float y = bar_middle() - (1 - in) * (bar_middle() + 40), x = on.wide ? 78 : on.left + 14, end = on.w - on.right - 14 - panel_covers();
  Rect back = {x, y - 22, 44, 44}, tools = {end - 140, y - 22, 140, 44};
  az_behind((Rect){back.x - 24, back.y - 24, 92, 92});
  pane(back, 22, .35f);
  tool(back, AZ_LEFT, 18, "Library", H_CLOSE, ink(.92f));
  if (!here.r) return;
  pane(tools, 22, .35f);
  static const struct { AzIcon icon; float size; const char *name; int what; Panel panel; } all[] = {
      {AZ_QUEUE, 18, "Contents", H_CONTENTS, PANEL_CONTENTS}, {AZ_SEARCH, 17, "Search", H_FIND, PANEL_FIND}};
  for (int i = 0; i < 2; i++) {                                // how it is set isn't asked: it is right, and two fingers make it larger
    Rect r = {tools.x + 4 + i * 44, tools.y, 44, 44};
    if (panel_now() == all[i].panel) az_fill((Rect){r.x + 4, r.y + 4, 36, 36}, 18, ink(.12f));
    tool(r, all[i].icon, all[i].size, all[i].name, all[i].what, ink(.92f));
  }
  bool has = here.now.bookmarked;
  tool((Rect){tools.x + 92, tools.y, 44, 44}, has ? AZ_BOOKMARKED : AZ_BOOKMARK, 18, has ? "Remove bookmark" : "Bookmark this page", H_BOOKMARK, has ? role(ACCENT) : ink(.92f));
  if (!on.wide || on.w < 640) return;
  float most = minf(300, 2 * minf(on.w / 2 - back.x - 60, tools.x - on.w / 2 - 16)), m = on.w / 2;
  if (most < 80) return;
  TextStyle title = within(in_middle((TextStyle){.size = 14, .weight = 620, .color = ink(.95f)}), most);
  const char *under = here.now.heading && strcmp(here.now.heading, here.now.title) ? here.now.heading : NULL;
  az_text(m, y + (under ? -2 : 5), here.now.title, title);
  if (under) az_text(m, y + 14, under, within(in_middle(note(.55f)), most));
}

// ---- pills at the foot: the way back after a jump, and the end of the book

static float pill(float in, float y, const char *text, const char *more, AzIcon icon, bool shines, int what) {
  if (in < .004f) return 0;
  float high = shines ? 48 : 40;
  TextStyle t = {.size = 15, .weight = 620, .color = ink(.95f)}, u = {.size = 15, .weight = 450, .color = ink(.6f)};
  float words = az_text_width(text, t) + (more ? az_text_width(more, u) + 7 : 0), w = words + (shines ? 72 : 58);
  y += (1 - in) * (on.h - y + 24);
  float small = high * .03f * az_sprung(what, 0);
  Rect r = {roundf((on.w - panel_covers() - w) / 2), roundf(y), w, high}, drawn = {r.x + small, r.y + small, r.w - small * 2, r.h - small * 2};
  pane(drawn, high / 2, .45f);
  float lit = maxf(az_over(r) ? .05f : 0, .10f * az_press(what, 0)), m = r.y + high / 2, x = r.x + (shines ? 12 : 16);
  if (lit > .002f) az_fill(drawn, high / 2, ink(lit));
  if (shines) {                                                // the check comes last, and a little past its size
    float k = ease(in, .5f, 1) * (in > 1 ? 1 + (in - 1) * 3 : 1);
    az_fill((Rect){x + 13 - 13 * k, m - 13 * k, 26 * k, 26 * k}, 13 * k, role(ACCENT));
    az_icon(icon, x + 13, m, 13 * k, role(ON_ACCENT));
    x += 37;
  } else az_icon(icon, x + 8, m, 15, ink(.9f)), x += 25;
  float at = az_text(x, m + 5.2f, text, t);
  if (more) az_text(x + at + 7, m + 5.2f, more, u);
  if (in > .5f) az_hot(r, what, 0, more ? kept_format("%s. %s", text, more) : text);
  return high;
}

// ---- nothing to read yet, or ever

static void unopened_draw(float a) {
  const ReadBook *b = shelves ? read_book(shelves, book.id) : NULL;
  const char *title = book.waits ? "Not on this device yet" : "Can’t open this book", *words = book.problem;
  if (book.waits && b) words = kept_format(shelves->account == READ_SIGNED_IN ? "“%s” is on its way from your aza account." : "“%s” downloads once the device it was added on has sent it.", b->title);
  if (!book.waits && !*book.problem) return;
  float w = minf(on.w - 64, 320), y = on.h * .42f;
  az_text(on.w / 2, y, title, in_middle((TextStyle){.size = 21, .weight = 680, .color = ink(.95f * a)}));
  TextStyle t = {.size = 15.5f, .weight = 430, .color = ink(.6f * a), .flags = TEXT_CENTER};
  float high = az_paragraph(on.w / 2, y + 30, w, words, t, 22, true), wide = az_pill_wide("Back to library", AZ_NONE);
  az_pill((Rect){(on.w - wide) / 2, y + 30 + high + 12, wide, 46}, AZ_NONE, "Back to library", false, a, H_CLOSE, 0);
}

// ---- all of it, as it lies when it is open

static float back_by(void);
static void page_draw(float a) {
  float near = 1 - ease(here.now.scroll ? scroll_zoom() : closer.z, 1, 1.12f);
  az_hot((Rect){0, 0, on.w, on.h}, H_PAGE, 0, on.wide ? NULL : "Page");   // a mouse has the bar without it
  if (here.now.scroll) scroll_draw(a);
  else pages_draw(a);
  if (back_by() < .001f && rests()) notes_say();
  lines_draw(a * near * (on.wide ? maxf(1 - clampf(here.controls.at * 2, 0, 1), back_by()) : 1));
  if (!on.wide || here.controls.at < .5f || back_by() > .5f) ribbon_draw(a * near);
}
static float back_by(void) { return here.r ? maxf(on.wide ? 0 : clampf(here.controls.at, 0, 1), panel_beside()) : 0; }
// Where the screen is while the controls are there: between the bar and the slider, all of it seen. And while a card is open beside it, in the room that leaves: nothing one looks for,
// or changes, is ever under it.
static Rect stepped(float c, float *k) {
  float room = on.w - on.left - on.right - panel_covers(), top = on.wide ? 0 : bar_middle() + 32, foot = on.wide ? on.h : on.h - maxf(on.foot, 8) - scrubber_high() - 12;
  float whole = clampf(minf((foot - top) / on.h, (room - (panel_covers() > 0 ? 32 : 0)) / on.w), .25f, 1), x = on.left + (room - on.w * whole) / 2, y = mixf((top + foot - on.h * whole) / 2, panel_top(), panel_beside());
  *k = mixf(1, whole, c);
  return (Rect){x * c, y * c, on.w * *k, on.h * *k};
}
Rect as_seen(Rect r) {
  float k;
  Rect to = stepped(back_by(), &k);
  return (Rect){to.x + r.x * k, to.y + r.y * k, r.w * k, r.h * k};
}
static void whole_draw(float w, float h, float a) {            // the page and its paper, w by h of it
  az_fill((Rect){0, 0, w, h}, 0, paper_color(1));
  if (here.r) page_draw(a);
  else unopened_draw(a);
}
static void ground_draw(float c, float solid) {                // round a page that stepped back
  az_fill((Rect){0, 0, on.w, on.h}, 0, paper_color(minf(solid, 1)));
  az_fill((Rect){0, 0, on.w, on.h}, 0, ink((here.paper.dark ? .125f : .06f) * c));
}
static void open_draw(float a) {
  float c = back_by(), k;
  if (c <= .001f) return whole_draw(on.w, on.h, a);
  Rect to = stepped(c, &k);                                    // whole, and nothing on it is covered
  float round = (on.wide ? 20 : 46) * minf(c * 4, 1) * k;
  ground_draw(c, 1);
  az_shadow((Rect){to.x, to.y + 8, to.w, to.h}, round, 24, fade(BLACK, (here.paper.dark ? .4f : .14f) * c));
  int card = az_card_begin();
  whole_draw(on.w, on.h, a);
  az_card_end(card, to, round, k, (Vec2){to.x, to.y});
  az_stroke(to, round, .5f, ink(.10f * c));
}
static void over_draw(void) {
  if (!here.r) return;
  float c = clampf(here.controls.at, 0, 1), foot = on.h - (on.wide ? 4 : on.foot + 2), over = foot - (scrubber_high() + (on.wide ? 10 : 22)) * c;   // well within the page that stepped back
  marking_say();
  marking_draw();
  bar_draw(here.controls.at);
  scrubber_draw(here.controls.at * (1 - panel_over()));
  pill(done.at, foot - 52, "Finished", "Back to library", AZ_CHECK, true, H_FINISHED);
  pill(way_back.at, over - 42, "Back to your page", NULL, AZ_RETURN, false, H_RETURN);
  notes_draw();
}

// The book it comes out of: as it stands on its shelf, then larger and larger while its front turns away. The page in it is this one, live, and answers from its first frame on.
static AzCut place(void) {                                     // where the page is, between its place on the shelf and the whole screen, or under the finger
  Rect f = book.out.from;
  if (!book.out.there) f = (Rect){on.w * .06f, on.h * 1.02f, on.w * .88f, on.h * .88f};   // it stands nowhere that is seen: it comes from below
  AzCut cut = az_card_cut(&book.out.card, on.w, on.h, f, 46, (Vec2){}, (Vec2){f.x, f.y}, maxf(f.w / on.w, f.h / on.h));
  float k, c = back_by();
  Rect to = stepped(c, &k);
  cut.cut = as_seen(cut.cut), cut.scale *= k, cut.move = (Vec2){to.x + cut.move.x * k, to.y + cut.move.y * k};
  cut.round = maxf(cut.round * k, (on.wide ? 20 : 46) * minf(c * 4, 1) * k * ease(book.out.front.at, .93f, 1));   // as it comes off its book it is a sheet with corners of its own
  return cut;
}
static void flat_draw(const AzCut *cut) {                      // a sheet of paper, under the finger or from below
  az_scene_skip();
  az_cut_shade(cut, here.paper.dark ? 1 : .6f);
  int card = az_card_begin();
  whole_draw(on.w, on.h, 1);
  az_cut_end(card, cut, here.paper.dark ? 1 : 0);
}
static void book_draw(AzCut cut, bool dark, bool light) {      // the last two: the app's own, for a book stands in its light, not in the paper's
  float s = maxf(cut.scale, .001f);
  on.dark = dark;
  AzBook b = library_book(book.id);
  on.dark = here.paper.dark;
  b.paper = paper_color(1);
  b.page = az_leaf_begin(cut.cut.w / s, cut.cut.h / s);
  whole_draw(cut.cut.w / s, cut.cut.h / s, 1);
  az_leaf_end();
  bool paper_dark = on.dark;
  on.dark = dark, az_skin_plain(light);
  az_opening_draw(&book.out, b, cut, on.w, on.h, library_room());
  on.dark = paper_dark, az_skin_plain(!paper_dark);
}
void reader_draw(void) {
  if (!book.on) return;
  begins();
  here_changed();
  bool dark = on.dark, light = az_light, stays = reader_is_open();
  on.dark = here.paper.dark, az_skin_plain(!on.dark);
  stepped(back_by(), &here.scale);
  float in = reader_in();
  AzMark before = az_mark();
  az_cover(false);
  if (in == 1) {
    az_scene_skip();
    open_draw(1);
  } else if (az_still && !book.out.card.held && fabsf(book.out.card.y.at) < 1) {   // less motion: the paper comes, and then what is on it
    az_scene_skip();
    az_fill((Rect){0, 0, on.w, on.h}, 0, paper_color(minf(book.out.card.in.at * 2, 1)));
    if (book.out.card.in.at > .5f) open_draw(book.out.card.in.at * 2 - 1);
  } else {
    AzCut cut = place();
    if (back_by() > .001f) ground_draw(back_by(), clampf(back_by() * 2.5f, 0, 1));   // the shelf is gone before the page has stepped back
    if (book.out.there && book.out.front.at < .95f) book_draw(cut, dark, light);
    else flat_draw(&cut);
    az_unmark(before);
    if (stays) az_cover(false);
    az_hot(stays ? (Rect){0, 0, on.w, on.h} : cut.cut, H_FLIES, 0, NULL);   // opening, all of the screen is the page's already; on its way home it can be caught at any moment
  }
  if (stays) over_draw();
  else {
    if (in == 1 || az_still) az_unmark(before);
    before = az_mark();
    over_draw();                                               // on its way off the screen, and nothing on it is touched
    az_unmark(before);
  }
  on.dark = dark, az_skin_plain(light);
}

// ---- a frame

bool reader_step(float dt) {
  if (!book.on) return false;
  if (on.w <= 0) return true;
  begins();
  bool moving = az_opening_step(&book.out, dt);
  if (book.out.card.in.to <= 0 && book.out.card.in.at < .004f && !book.out.card.held) return shut(), true;
  if (here.r) {
    here_changed();
    ReadTypography t = typography();
    static bool dark;
    bool other = memcmp(&t, &set_as, sizeof t);
    if (other || dark != on.dark) {
      if (other) read_pace_reset();
      set_as = t, dark = on.dark;
      read_restyle(here.r, &t, dark);
    }
    lies();
    if (page_w != here.page.w || page_h != here.page.h) {
      page_w = here.page.w, page_h = here.page.h;
      read_resize(here.r, pages_width(), page_h);
      pages_lie();
    }
    here_changed();
    moving |= here.now.scroll ? scroll_step(dt) : pages_step(dt);
    if (here.now.part != read_part || here.now.page != read_page) {
      read_part = here.now.part, read_page = here.now.page;
      if (here.controls.to <= 0) read_pace_turned(read_page);
    }
  }
  if (on.wide && reader_is_open() && rests()) {                // on a Mac the controls come with the mouse, and go a moment after it stops
    bool here_ = on.px >= 0;
    if (here_ && (on.px != was_px || on.py != was_py) && was_px >= 0) hides = on.now + LINGERS, reader_controls(true);
    was_px = on.px, was_py = on.py;
    bool over = here_ && (on.py < WIDE_TOP + 20 || on.py > on.h - WIDE_FOOT);
    if (here.controls.to > 0) {
      if (over || panel_now() || scrubber_held()) hides = on.now + LINGERS;
      else if (on.now >= hides) reader_controls(false);
      else az_wake_in((float)(hides - on.now) + .004f);
    }
  }
  moving |= az_moves(&here.controls, dt, AZ_FEEL_QUICK);
  bool ends = here.r && here.now.at_end && here.now.progress >= 1 && !here.now.can_return;
  if (ends && !done.to && done.at < .01f) az_felt(AZ_DONE);
  done.to = ends && (on.wide || here.controls.to <= 0) && !(on.wide && here.controls.at > .01f);
  way_back.to = here.r && here.now.can_return && !marks_shown() && !scrubber_held();
  ribbon.to = here.r && here.now.bookmarked;
  moving |= az_moves(&done, dt, done.to ? AZ_FEEL_COMES_OUT : AZ_FEEL_QUICK);
  moving |= az_moves(&way_back, dt, AZ_FEEL_SHEET);
  moving |= az_moves(&ribbon, dt, ribbon.to ? AZ_FEEL_LIVELY : AZ_FEEL_QUICK);
  moving |= scrubber_step(dt);
  moving |= marking_step(dt);
  moving |= notes_step(dt);
  return moving;
}

// ---- a finger, or a mouse, on the page

static double since;                                            // when it came down
static bool stopped;                                            // it came down on a book that scrolled, and that was all it did

static void turns(int way) {
  marking_end();
  if (here.now.scroll) scroll_go(way);
  else pages_go(way);
}
// A tap always counts, also while a page turns, while the book still opens, and one right after the other: only what a finger drags is caught by it.
static void tapped(float x, float y) {
  if (!reader_is_open()) return;
  if (panel_now()) return panel_close();
  if (note_open()) return note_close();
  if (marks_shown()) return marking_end();
  if (!on.wide && here.controls.to > 0) return reader_controls(false);
  Stands s;
  if (rests() && here.r && stands_at(x, y, &s) && (notes_tap(&s, x, y) || marking_tap(&s, x, y))) return;
  if (here.r) read_unmatch(here.r);
  float at = x / maxf(on.w, 1);
  if (here.r && !here.now.scroll && (at < ASIDE || at > 1 - ASIDE)) return turns((at < ASIDE) != here.now.backwards ? -1 : 1);
  reader_controls(here.controls.to <= 0);
}
static void take_card(const AzHand *h) {
  bool was = reader_is_open();
  if (az_card_hand(&book.out.card, h, on.w, on.h)) {
    if (was) az_book_shuts(&book.out), closes();
  } else if (h->phase == AZ_UP && !was && h->speed.y < -64) {   // thrown back up on its way out
    az_book_opens(&book.out);
    host.wish(UI_BARS, "", (Rect){});
  }
}
static void take_turn(const AzHand *h) {
  if (h->phase == AZ_TOUCH && marks_shown()) marking_end();
  pages_hand(h);
}
static void take_nearer(const AzHand *h) { az_closer_hand(&closer, pages_bounds(), h); }
// A book that scrolls has the finger at once: it stands still under it, as any list does.
static void take_scroll(const AzHand *h) {
  static bool away, moved;                                     // it is pulled back to its shelf
  if (h->phase == AZ_TOUCH) {
    since = h->t, away = moved = false, stopped = scroll_moves();
    marking_near(h->x, h->y);
    return scroll_hand(h);
  }
  if (away) return take_card(h);
  float x = h->x - h->x0, y = h->y - h->y0;
  if (!moved && h->phase != AZ_GONE && hypotf(x, y) > (on.wide ? 8 : SLACK)) {
    moved = true;
    if (marks_shown()) marking_end();
    bool sideways = fabsf(x) > fabsf(y), flat = scroll_zoom() < 1.03f;
    AzHand own = *h;
    own.phase = AZ_TOUCH, own.dx = own.dy = 0;
    if (on.wide && flat) scroll_hand(&(AzHand){.phase = AZ_GONE});   // a mouse selects, and scrolls with its wheel
    else if (flat && (sideways ? x > 0 && h->x0 < 24 : y > 0 && scroll_at_top())) return away = true, scroll_hand(&(AzHand){.phase = AZ_GONE}), take_card(&own);   // in from the side, or down from the top: back
    else scroll_hand(&own);
    return;
  }
  bool ends = h->phase >= AZ_UP;
  if (moved || ends) scroll_hand(h);
  if (h->phase == AZ_UP && !moved && !stopped && (on.wide || h->t - since < TAPPED)) tapped(h->x, h->y);
}
static void take_picture(const AzHand *h) { picture_hand(h); }
static void take_scrubber(const AzHand *h) { scrubber_hand(h); }

AzGrab reader_grab(const AzHand *h) {
  int what = h->on.what;
  bool now = h->way == AZ_AT_ONCE, down = h->way == AZ_DOWNWARD || h->way == AZ_PULLED, sideways = h->way == AZ_LEFTWARD || h->way == AZ_RIGHTWARD;
  if (picture_open()) return now && what == H_PICTURE ? take_picture : NULL;
  if (now && what == H_SCRUB) return take_scrubber;
  if (note_open()) return NULL;
  if (now && what == H_SOUND) return sound_hand;
  if (what != H_PAGE && what != H_LINK && what != H_THING && what != H_FLIES) return NULL;
  if (reader_is_open() && here.r && here.now.scroll && what != H_FLIES) return now ? take_scroll : NULL;
  if (now) return marking_near(h->x, h->y), closer.how != AZ_CLOSER_RESTS && what != H_FLIES ? take_nearer : NULL;
  if (!reader_is_open()) return h->way == AZ_CARRIED ? NULL : take_card;   // on its way back it can be caught, and thrown up again
  if (!az_closer_flat(&closer)) return h->way == AZ_CARRIED ? NULL : take_nearer;
  if (down) return take_card;
  return sideways && here.r && !here.now.scroll ? take_turn : NULL;
}
bool reader_hold(AzHot h) {
  (void)h;
  return false;                                                // the system has the finger that rests: it selects words
}

bool reader_wheel(const AzHot *h, AzWheel how, float dx, float dy) {
  if (!reading() || !rests()) return false;
  if (picture_open()) return picture_nudge(-dx, -dy), true;
  if (h->what != H_PAGE && h->what != H_LINK && h->what != H_THING && h->what != H_SOUND) return false;
  if (marks_shown() && (dx || dy)) marking_end();
  if (here.now.scroll) return scroll_wheel(how, dx, dy);
  pages_wheel(how, dx, dy);
  return true;
}
void reader_pinch(AzPhase phase, float scale, float x, float y) {
  if (!reading() || !rests()) return;
  if (picture_pinch(phase, scale, x, y)) return;
  if (phase == AZ_TOUCH) {
    marking_end();
    if (!on.wide) reader_controls(false);
  }
  if (here.pdf) {
    if (here.now.scroll) scroll_pinch(phase, scale, x, y);
    else az_closer_pinch(&closer, pages_bounds(), phase, scale, x, y);   // also one that is still on its way
    return;
  }
  static int steps;                                            // a book's words grow under two fingers, a size at a time
  if (phase == AZ_TOUCH) steps = 0;
  int to = (int)lroundf(logf(maxf(scale, .01f)) / logf(1.0625f));
  while (to != steps) {
    int by = to > steps ? 1 : -1;
    if (type_can(by)) type_larger(by), az_felt(AZ_TICK);
    steps += by;
  }
}

bool reader_key(int k, bool command) {
  if (!reading()) return false;
  if (command) return k == 'c' && marking_copy();
  if (picture_open() || note_open()) return false;
  int way = 0;
  bool scroll = here.now.scroll;
  switch (k) {
  case 'l': way = here.now.backwards ? 1 : -1; break;
  case 'r': way = here.now.backwards ? -1 : 1; break;
  case 'P': way = -1; break;
  case 'N': way = 1; break;
  case ' ': way = az_shift ? -1 : 1; break;
  case 'H':
  case 'E': marking_end(), scroll ? scroll_go_far(k == 'E') : pages_go_far(k == 'E'); break;
  case '\t':
  case 25:                                                     // by the keys alone there is no other way to them
    reader_controls(true);
    hides = on.now + 8;
    return false;
  case 'u':
  case 'd':
    if (!scroll) return false;
    scroll_by(k == 'd' ? 64 : -64);
    break;
  default: return false;
  }
  if (way) turns(way);
  if (on.wide) hides = fmin(hides, on.now + .256);   // he reads on: what the mouse brought goes
  else reader_controls(false);
  return true;
}

// ---- what is touched

static void toggles(Panel p) { panel_now() == p ? panel_close() : panel_open(p); }
void reader_act(AzHot h, float x, float y) {
  switch (h.what) {
  case H_CLOSE:
  case H_FINISHED: reader_close(); break;
  case H_CONTENTS: toggles(PANEL_CONTENTS); break;
  case H_FIND: toggles(PANEL_FIND); break;
  case H_LOOK: toggles(PANEL_LOOK); break;
  case H_BOOKMARK:
    if (here.r) read_bookmark_page(here.r), az_felt(AZ_TICK);
    break;
  case H_RETURN:
    if (here.r) read_go_back(here.r);
    break;
  case H_FLIES:
    if (!reader_is_open()) {                                   // touched on its way home, it is opened again
      az_book_opens(&book.out);
      library_hide(book.id);
      host.wish(UI_BARS, "", (Rect){});
      break;
    }
    [[fallthrough]];
  case H_PAGE:
    if (on.wide || az_hand_lasted() < TAPPED) tapped(x, y);    // longer than that a finger rests, and means words
    break;
  case H_LINK:
  case H_THING:
  case H_SOUND:
    if (!on.wide && (here.controls.to > 0 || marks_shown())) return tapped(x, y);
    if (h.what == H_LINK) notes_link(h.n);
    else notes_thing(h.n);
    break;
  case H_TINT:
  case H_MARK_OUT:
  case H_COPY:
  case H_SHARE:
  case H_LOOK_UP:
  case H_TRANSLATE: marking_act(h); break;
  default: notes_act(h, x, y);
  }
}

static void controls_away(void) { reader_controls(false); }
static bool controls_layer(void) { return !on.wide && here.controls.to > 0; }
int reader_layers(AzLayer *out, int most) {
  int n = 0;
  if (!reader_is_open()) return 0;
  if (n < most) out[n++] = (AzLayer){"Reading", reader_close, NULL, false};
  if (n < most && controls_layer()) out[n++] = (AzLayer){"Controls", controls_away, NULL, false};
  if (n < most && marks_shown()) out[n++] = (AzLayer){"Marks", marking_end, NULL, false};
  if (n < most && note_open()) out[n++] = (AzLayer){"Note", note_close, NULL, false};
  if (n < most && picture_open()) out[n++] = (AzLayer){"Picture", picture_close, NULL, false};
  return n;
}

AzValue reader_value(int what, int n) {
  if (what == H_SCRUB && here.r) return scrubber_value();
  if (what == H_PAGE) {                                        // of a screen reader, for whom nothing is a middle
    AzValue v = {};
    az_copy_text(v.text, sizeof v.text, here.controls.to > 0 ? "Hides the controls" : "Shows the controls");
    return v;
  }
  if (what == H_SOUND) return sound_value();
  if (what == H_BOOKMARK) return (AzValue){.kind = AZ_SWITCH, .on = here.now.bookmarked};
  (void)n;
  return (AzValue){};
}
void reader_nudge(int what, int n, int by) {
  (void)n;
  if (what == H_SCRUB && here.r) turns(by > 0 ? 1 : -1);
  if (what == H_SOUND) sound_nudge(by);
}
