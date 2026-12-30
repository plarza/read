// The library: real books standing on their shelves, with what is being read above them. Only what is seen is looked at, so six thousand cost what sixty do.
#include "shelf.h"

Filter filter;
static Books shown;
static AzScroll list, pills = {.across = true};
static Spring columns;                                        // so many books stand side by side; between two numbers they are on their way
static float want;                                            // how wide a book is to be; 0: as it is at first
static bool pinching, set_up;
static int keyed = -1;                                        // the book the arrow keys are on
static float pinch_from, pinch_y;
static int pinch_on = -1;

// What was here before another shelf took its place, or another order: it goes as a whole while the other comes.
static struct { Books books; Filter filter; int current; float scroll, t; } left = {.t = 1};

// The book that is out of its place, and which of its places it left.
typedef enum { ANYWHERE, CARD_, SHELF_, ROW_ } Where;
static struct { char id[96]; Where from; } hidden, touched;

// ---- measures

#define GUTTER (on.wide ? 28.f : 16.f)
#define BETWEEN (on.wide ? 28.f : on.roomy ? 24.f : 18.f)
#define COVER_HIGH 1.5f                                       // the room a book has, for its width
static const float WORDS = 69, PILLS = 34, CARD_HIGH = 170, CARD_WIDE = 520, NARROW = 300;   // NARROW: a card with large letters on a small screen
static float cell_wide(void) { return want > 0 ? want : on.roomy ? 132 : 100; }
float library_left(void) { return side_wide(); }
float head_high(void) { return on.wide ? 60 : on.top + 56; }
static float foot_high(void) { return on.wide ? 0 : fmaxf(on.foot - 8, 12) + 48; }   // the search field's

typedef struct { float x, w, top, columns; } Grid;            // top: where the first row's books begin, before it is scrolled
typedef struct { float x, foot, wide, high; } Cell;           // the room of one: its left edge, and the board under it
static float inner_left(void) { return library_left() + GUTTER + on.left; }
static float inner_wide(void) { return on.w - on.right - GUTTER - inner_left(); }
static float most_columns(void) { return fmaxf(1, floorf((inner_wide() + BETWEEN) / (64 + BETWEEN))); }
static Cell in_columns(const Grid *g, int i, int n) {
  float wide = fminf((g->w - BETWEEN * (float)(n - 1)) / (float)n, n == 1 ? 256 : 1e9f), high = roundf(wide * COVER_HIGH), step = high + WORDS + (on.wide ? 30 : 24);
  return (Cell){g->x + (float)(i % n) * (wide + BETWEEN), g->top + high + (float)(i / n) * step, wide, high};
}
static Cell cell_at(const Grid *g, int i) {
  int n = (int)floorf(g->columns);
  float t = g->columns - (float)n;
  Cell a = in_columns(g, i, n < 1 ? 1 : n);
  if (t < 1e-3f) return a;
  Cell b = in_columns(g, i, n + 1);
  t = ease(t, 0, 1);
  return (Cell){mixf(a.x, b.x, t), mixf(a.foot, b.foot, t), mixf(a.wide, b.wide, t), mixf(a.high, b.high, t)};
}
static float cells_end(const Grid *g, int count) { return count ? cell_at(g, count - 1).foot + WORDS : g->top; }

// What stands over the books, from the top down. All of it is worked out from what there is, never kept.
typedef struct { float pills, note, note_high, card, section; Grid grid; } Plan;
static const char *note(void) {                               // what keeps the books from being on every device, and won't mend itself
  if (mine->account == READ_TURNED_AWAY) return "This device was signed out in the aza app. Sign in again to keep your books everywhere.";
  if (mine->account != READ_SIGNED_IN) return NULL;
  if (mine->sync == READ_FULL) return "Your aza account is full. New books stay on this device until there’s room.";
  return mine->sync == READ_NEWER ? "Another device has a newer Read. Update this one to go on syncing." : NULL;
}
static TextStyle note_type(void) { return type(13.5f, 450, QUIET); }
static Plan plan(int current) {
  Plan p = {.pills = head_high() + 6};
  float y = on.wide ? head_high() + 8 : p.pills + PILLS + 22, x = inner_left(), w = inner_wide();
  if (note()) {
    p.note = y;
    p.note_high = az_paragraph(0, 0, fminf(w, CARD_WIDE) - 62, note(), note_type(), 18, false) + 26;
    y += p.note_high + (on.wide && current < 0 ? 32 : 20);
  }
  if (current >= 0) p.card = y, y += CARD_HIGH + 28;
  if (!on.wide || current >= 0) p.section = y, y += 20 + 16;
  p.grid = (Grid){x, w, y, clampf(columns.at, 1, most_columns() + .999f)};
  return p;
}
static int card_of(Filter f) { return f.which == ALL_BOOKS ? order_current() : -1; }
static float list_end(void) {
  Plan p = plan(card_of(filter));
  return fmaxf(0, cells_end(&p.grid, shown.count) + 16 + foot_high() + (on.wide ? 16 : 8) - on.h);
}

// ---- another shelf, another order

static void leave(void) {                                     // what is shown now goes; whoever calls this says what comes
  if (!set_up || on.first) return;
  int n = shown.count;
  if (n > left.books.room) left.books.at = aza_grow(left.books.at, aza_times((size_t)n, sizeof *shown.at)), left.books.room = n;
  if (n) memcpy(left.books.at, shown.at, (size_t)n * sizeof *shown.at);
  left.books.count = n, left.filter = filter, left.current = card_of(filter), left.scroll = list.at, left.t = 0;
}
void filter_set(int n) {
  if (n == filter_number(filter) || n < 0) return;
  leave();
  filter = filter_of(n);
  shelf_show(filter.shelf);
  order_of(&shown, filter);
  keyed = -1;
  // The filters stay where the finger is; what is under them begins at its top.
  float at = on.wide ? 0 : clampf(list.at, 0, 40);
  az_scroll_reset(&list);
  list.at = at;
  az_felt(AZ_TICK);
}
static void sort_set(int n) {
  if ((Sort)n == order_now()) return;
  leave();
  order_by((Sort)n);
  order_of(&shown, filter);
  az_scroll_reset(&list);
  keyed = -1;
}
static void look(void) {
  if (!order_look()) return;
  covers_fresh();
  order_moved(&left.books);
  left.current = order_place(left.current);
  int before = shown.count, on_ = keyed >= 0 && keyed < shown.count ? order_place(shown.at[keyed]) : -1;
  order_moved(&shown);                                        // what was here, as it is known now
  Filter was = filter;
  if (filter_number(filter) < 0) filter = (Filter){}, az_scroll_reset(&list);   // that shelf is gone
  static Books next;
  order_of(&next, filter);
  bool same = shown.count == before && next.count == before && (!before || !memcmp(next.at, shown.at, (size_t)before * sizeof *next.at));
  if (!same && left.t >= 1 && reader_in() < .985f) {          // seen, and not only moved about under a page that covers it
    Filter now = filter;
    filter = was;
    leave();
    filter = now;
  }
  Books old = shown;
  shown = next, next = old;
  keyed = -1;
  for (int i = 0; on_ >= 0 && i < shown.count; i++)
    if (shown.at[i] == on_) keyed = i;
  search_changed();
}

// ---- one book, as it stands

Room library_room(void) {
  Room r = {.distance = fmaxf(fmaxf(on.w * 1.05f, on.h * 1.6f), 1100), .light = 1, .dark = on.dark ? .7f : .1f, .lamps = 4};
  r.before.x = (library_left() + on.w) / 2 - on.w / 2;        // the camera stands before the books, wherever in the window those are
  return r;
}
int books_begin(Room *r) {
  *r = library_room();
  return az_scene_begin(on.w, on.h, *r);
}
static const float TURNED = .30f;                             // a little to the right, so that its spine is seen
// What stands before the wall is seen larger and further out: it is laid out by so much less, and is seen where it belongs.
static float front_of(float deep) { return deep > 0 ? deep / 2 - 3 - (deep - 8) * .22f : 0; }
static float nearer(float deep) { return 1 - front_of(deep) / library_room().distance; }
static Pose stands(const Stand *s, const AzBook *b) {
  float wide = s->high * b->shape, up = s->raised, k = nearer(s->deep);
  Room r = library_room();
  Pose p = {.at = {r.before.x + (s->x + wide / 2 - on.w / 2 - r.before.x) * k, (on.h / 2 - s->foot) * k, front_of(s->deep) - b->thick * s->high / 2}, .yaw = TURNED};   // its front near the edge of the board, however thick it is
  p.yaw -= atan2f(p.at.x - r.before.x, r.distance) * .75f;    // all of them nearly alike, wherever they stand
  p.at.z += (up * .14f + s->pressed * .20f) * s->high;
  p.yaw *= 1 - .45f * s->pressed;
  if (up > .001f && on.px >= 0 && !az_still) {
    p.yaw += clampf((on.px - s->x - wide / 2) / wide, -.6f, .6f) * .42f * up;
    p.pitch += clampf((on.py - s->foot + s->high / 2) / s->high, -.6f, .6f) * .22f * up;
  }
  return p;
}
static float deep_of(float high) { return roundf(high * .45f) + 8; }   // a board has room for the thickest book, turned as they are
static float edge_of(float foot, float deep) {                 // where the upper edge of a board is seen that books stand on at `foot`
  float far = library_room().distance;
  return on.h / 2 + (foot - on.h / 2) * nearer(deep) * far / (far - deep / 2);
}
static void size_of(const ReadBook *b, float wide, float high, float *w, float *h) {   // as large as it goes into its room, standing on its foot
  float shape = book_shape(b);
  *w = fminf(wide, high * shape), *h = *w / shape;
}
int book_stand(const Stand *s, float light) {
  AzBook b = book_of(s->book, s->high, true);
  return az_book(&b, stands(s, &b), s->high * nearer(s->deep), light);
}

// On a corner of its front: still to come, finished, or how far in. Nothing on one that wasn't begun.
void book_badge(const ReadBook *b, Rect front, float alpha) {
  bool words = b->here && !b->finished;
  if (words && !b->started) return;
  const char *text = words ? percent_of(b) : NULL;
  TextStyle t = numbers((TextStyle){.size = 11.5f, .weight = 640, .color = fade(WHITE, .96f * alpha)});
  float wide = words ? az_text_width(text, t) + 14 : 22, x = roundf((front.x + front.w - wide - 5) * on.scale) / on.scale, y = roundf((front.y + front.h - 22 - 5) * on.scale) / on.scale;
  az_fill((Rect){x, y, wide, 22}, 11, (Color){.05f, .05f, .06f, .72f * alpha});
  az_stroke((Rect){x, y, wide, 22}, 11, .5f, fade(WHITE, .16f * alpha));
  if (words) az_text(x + wide / 2, y + 15.2f, text, in_middle(t));
  else az_icon(b->here ? AZ_CHECK : AZ_SAVE, x + 11, y + 11, 10.5f, t.color);
}

// ---- where each was drawn last, for the page that comes out of it

typedef struct { int book; Where where; Rect r; float yaw, pitch; } Drawn;
static Drawn drawn[256];
static int drawn_n;
static double drawn_at = -1;
static void was_drawn(int book, Where where, int body, const Pose *p) {
  if (drawn_n < 256) drawn[drawn_n++] = (Drawn){book, where, az_book_front(body), p->yaw, p->pitch};
}

// ---- drawing

static bool away(const ReadBook *b, Where w) { return *hidden.id && (hidden.from == w || hidden.from == ANYWHERE) && !strcmp(hidden.id, b->id); }
typedef struct { const Books *books; Filter filter; int current; float scroll; bool live; } Side;   // one of the two that are there while another shelf comes
typedef struct { int i; int body; } Body_;

static int first_seen(const Grid *g, int n, float scroll) {   // the first whose label isn't gone over the top yet
  int k;
  READ_PARTITION(k, n, m, cell_at(g, m).foot + WORDS - scroll < 0);
  int row = (int)ceilf(g->columns) + 1;                       // between two sizes they aren't quite in order
  return k > row ? k - row : 0;
}
static void titled(const ReadBook *b, float x, float y, float w, float alpha) {
  float size = w < 88 ? 12.5f : 14;
  TextStyle name = type(size, 600, INK), by = type(size - 1, 430, QUIET);
  name.color.a *= alpha, by.color.a *= alpha;
  const char *title = *b->title ? b->title : "Untitled";
  int first = az_text_line(title, w, name);
  const char *rest = title + first;
  while (*rest == ' ') rest++;
  if (*rest) {
    char line[256];
    snprintf(line, sizeof line, "%.*s", first, title);
    az_text(x, y, line, within(name, w));
    az_text(x, y += size + 4, rest, within(name, w));
  } else az_text(x, y, title, within(name, w));
  if (*b->author) az_text(x, y + size + 5, b->author, within(by, w));
}
static void draw_card(const ReadBook *b, Rect r, float alpha, bool live) {
  az_fill(r, 24, fade(role(CARD), alpha));
  if (live) az_ground(r, 24, H_CONTINUE, 0, false, alpha);
  bool narrow = r.w < NARROW;
  float x = r.x + 16 + (narrow ? 72 + 14 : 92 + 20), w = r.x + r.w - (narrow ? 16 : 20) - x, foot = r.y + r.h - 16;
  TextStyle small = type(13.5f, 560, QUIET), quiet = type(13, 430, QUIET), part = at_right(numbers(type(13.5f, 660, INK)));
  small.color.a *= alpha, quiet.color.a *= alpha, part.color.a *= alpha;
  const char *when = ago(b->read ? b->read : b->added);
  const char *line = kept_format("Continue · %s", when);
  az_text(x, r.y + 30, az_text_width(line, small) <= w ? line : "Continue", within(small, w));
  Written name = {.face = FACE_NEW_YORK, .size = narrow ? 17 : 20, .step = narrow ? 21 : 25, .lines = 2, .color = fade(role(INK), alpha), .weight = 600};
  float high = written(x, r.y + 37, w, *b->title ? b->title : "Untitled", &name, true);
  if (*b->author) {
    TextStyle by = type(15, 430, QUIET);
    by.color.a *= alpha;
    az_text(x, r.y + 37 + high + 16, b->author, within(by, w));
  }
  const char *percent = percent_of(b);
  float wide = az_text(x + w, foot - 15, percent, part);
  az_text(x, foot - 15, b->chapter && *b->chapter ? b->chapter : kept_format("Read %s", when), within(quiet, w - wide - 14));
  az_progress((Rect){x, foot - 6, w, 6}, (float)b->progress, fade(role(INK), alpha));
}
static Stand card_stand(const ReadBook *b, Rect r) {
  Stand s = {.book = b, .foot = r.y + r.h - 16};
  float w;
  float room = r.w < NARROW ? 72 : 92;
  size_of(b, room, 138, &w, &s.high);
  s.x = r.x + 16 + (room - w) / 2;
  s.foot -= (138 - s.high) / 2;                               // one that lies stands in the middle of it
  return s;
}
static Stand cell_stand(const ReadBook *b, Cell c, float scroll) {
  Stand s = {.book = b, .x = c.x, .foot = c.foot - scroll, .deep = deep_of(c.high)};
  float w;
  size_of(b, c.wide, c.high, &w, &s.high);
  return s;
}

static void side_draw_books(const Side *s, float alpha, float leaving) {
  Plan p = plan(s->current);
  const Grid *g = &p.grid;
  float x = inner_left(), up = -s->scroll;
  bool live = s->live && leaving < .01f, touch = s->live && leaving < .985f && alpha > .5f;
  int n = s->books->count;
  Rect card = {x, p.card + up, fminf(inner_wide(), CARD_WIDE), CARD_HIGH};
  bool carded = s->current >= 0 && card.y + card.h > 0;
  const ReadBook *current = s->current >= 0 ? mine->books + s->current : NULL;

  // Everything that will be drawn is asked for first, so that what is kept is there in this frame.
  int first = first_seen(g, n, s->scroll), last = first;
  for (; last < n; last++) {
    Cell c = cell_at(g, last);
    if (c.foot - c.high * 1.25f + up > on.h) break;
    book_of(mine->books + s->books->at[last], cell_stand(mine->books + s->books->at[last], c, 0).high, true);
  }
  if (carded) book_of(current, 138, true);
  books_wait();

  if (p.note && s->live) {
    Rect r = {x, p.note + up, fminf(inner_wide(), CARD_WIDE), p.note_high};
    az_fill(r, 18, fade(role(CARD), alpha));
    if (live) az_ground(r, 18, H_ME, 1, false, alpha);
    az_icon(AZ_WARN, r.x + 27, r.y + r.h / 2, 16, fade(role(QUIET), alpha));
    TextStyle t = note_type();
    t.color.a *= alpha;
    az_paragraph(r.x + 48, r.y + 26, r.w - 62, note(), t, 18, true);
    if (touch) az_hot(r, H_ME, 1, note());
  }
  if (carded) {
    draw_card(current, card, alpha, live);
    if (touch) az_hot(card, H_CONTINUE, 0, kept_format("Continue reading %s", called(current)));
  }
  if (p.section && n) {
    TextStyle t = type(14, 600, QUIET), many = at_right(numbers(type(13, 430, QUIET)));
    t.color.a *= alpha, many.color.a *= alpha;
    float wide = on.wide ? 0 : az_text(x + inner_wide(), p.section + up + 15, count_of(filter_count(filter_number(s->filter)), "book", "books"), many);   // in a window it stands beside the title
    az_text(x, p.section + up + 15, filter_name(filter_number(s->filter)), within(t, inner_wide() - wide - 16));
  }

  static Body_ bodies[512];
  int body_n = 0, card_body = -1;
  Room room;
  int scene = books_begin(&room);
  if (s->live) drawn_n = 0, drawn_at = az_time();
  if (carded && !away(current, CARD_)) {
    Stand it = card_stand(current, card);
    it.pressed = live ? az_sprung(H_CONTINUE, 0) * .3f : 0;
    it.raised = on.wide && live ? az_raised(H_CONTINUE, 0, az_under_mouse(H_CONTINUE, 0)) * .5f : 0;
    AzBook book = book_of(current, it.high, true);
    Pose pose = stands(&it, &book);
    card_body = az_book(&book, pose, it.high, 1);
    az_book_shade(card_body, it.high * .03f, on.dark ? .8f : .45f);
    if (s->live) was_drawn(s->current, CARD_, card_body, &pose);
  }
  for (int i = first; i < last; i++) {
    const ReadBook *b = mine->books + s->books->at[i];
    Cell c = cell_at(g, i);
    Stand it = cell_stand(b, c, s->scroll);
    if (it.foot < -40 || away(b, SHELF_)) continue;
    if (s->live) {
      bool pointed = live && (i == keyed || az_under_mouse(H_BOOK, i));
      it.raised = on.wide || i == keyed ? az_raised(H_BOOK, i, pointed) : 0;
      it.pressed = az_sprung(H_BOOK, i);
    }
    AzBook book = book_of(b, it.high, true);
    Pose pose = stands(&it, &book);
    int body = az_book(&book, pose, it.high * nearer(it.deep), 1 - .12f * clampf(it.pressed, 0, 1));
    if (s->live) was_drawn(s->books->at[i], SHELF_, body, &pose);
    if (body_n < 512) bodies[body_n++] = (Body_){i, body};
  }
  // The boards run from side to side, under every row that is seen.
  int across = (int)roundf(g->columns);
  if (n && fabsf(g->columns - (float)across) < .03f) {        // while they go to other rows there is none for them to stand on
    for (int i = first / across * across; i < last; i += across) {
      float y = cell_at(g, i).foot + up;
      if (y > -20 && y < on.h + 60) az_board((on.h / 2 - y) * nearer(deep_of(cell_at(g, i).high)), library_left() - on.w / 2 - 40, on.w / 2 + 40, deep_of(cell_at(g, i).high), on.dark ? RGB(0x26262a) : RGB(0xe9e9ee));
    }
  }
  Rect fronts[512], card_front = card_body >= 0 ? az_book_front(card_body) : (Rect){};
  for (int k = 0; k < body_n; k++) fronts[k] = az_book_front(bodies[k].body);
  az_scene_end();
  az_scene_image((Rect){0, 0, on.w, on.h}, scene, alpha);

  if (card_body >= 0 && !current->here) book_badge(current, card_front, alpha);
  for (int k = 0; k < body_n; k++) {
    Cell c = cell_at(g, bodies[k].i);
    float edge = edge_of(c.foot + up, deep_of(c.high));       // seen from below it hides a book's foot
    fronts[k].h = fminf(fronts[k].h, edge - fronts[k].y);
    book_badge(mine->books + s->books->at[bodies[k].i], fronts[k], alpha);
  }
  float between = g->columns - floorf(g->columns), words = fabsf(between - .5f) * 2;
  for (int i = first; i < last; i++) {
    const ReadBook *b = mine->books + s->books->at[i];
    Cell c = cell_at(g, i);
    float foot = c.foot + up;
    if (foot + WORDS > 0 && foot < on.h) titled(b, c.x, foot + 30, c.wide, alpha * words);
    if (touch) az_hot((Rect){c.x - 4, foot - c.high, c.wide + 8, c.high + WORDS}, H_BOOK, i, called(b));
  }
  // What comes next into sight is fetched before it does, further ahead the faster it goes.
  if (!s->live) return;
  static float was;
  float speed = s->scroll - was;
  was = s->scroll;
  int ahead = across * (fabsf(speed) > 24 ? 6 : 2);
  for (int i = 1; i <= ahead; i++) {
    int k = speed < 0 ? first - i : last - 1 + i;
    if (k >= 0 && k < n) books_soon(mine->books + s->books->at[k], cell_at(g, k).high);
  }
}

static void draw_empty(float alpha) {                         // there is nothing at all yet
  float x = (library_left() + on.w) / 2, y = on.h * .44f;
  TextStyle big = in_middle(type(22, 700, INK)), small = in_middle(type(15.5f, 430, QUIET));
  big.color.a *= alpha, small.color.a *= alpha;
  az_icon(AZ_BOOKS, x, y - 66, 46, fade(role(FAINT), alpha));
  az_text(x, y, "No books", big);
  float w = fminf(on.w - library_left() - 64, 320), high = az_paragraph(x, y + 27, w, on.wide ? "Drop EPUBs and PDFs here, or add them from a folder." : "EPUBs and PDFs, from Files or another app.", small, 21, true);
  float wide = az_pill_wide("Add books", AZ_PLUS) + 12;
  az_pill((Rect){x - wide / 2, y + 27 + high + 14, wide, 48}, AZ_PLUS, "Add books", true, alpha, H_ADD, 1);
}
static void draw_none(Filter f, float y, float alpha) {       // nothing on this shelf
  static const char *const words[] = {"No books", "Nothing in progress", "Nothing finished yet", "This shelf is empty"};
  static const char *const more[] = {"", "A book you begin is here until you finish it.", "A book is here once you reach its last page.", "Hold a book to put it here."};
  float x = (library_left() + on.w) / 2, w = fminf(on.w - library_left() - 64, 320);
  TextStyle big = in_middle(type(17, 640, INK)), small = in_middle(type(14.5f, 430, QUIET));
  big.color.a *= alpha, small.color.a *= alpha;
  az_icon(f.which == READING ? AZ_OPENED : f.which == FINISHED ? AZ_FINISHED : AZ_BOOKS, x, y, 30, fade(role(FAINT), alpha));
  az_text(x, y + 46, words[f.which], big);
  az_paragraph(x, y + 69, w, f.which == ON_SHELF && on.wide ? "Click a book with the other button to put it here." : more[f.which], small, 20, true);
}

static char reveal[40];                                       // a shelf whose name is to be brought into sight
void shelf_show(const char *id) { az_copy_text(reveal, sizeof reveal, id); }
static void draw_pills(float y, float alpha) {
  float x = inner_left() - pills.at;
  float show_from = 0, show_to = 0;
  int now = filter_number(filter), all = ON_SHELF + mine->shelf_count;
  for (int i = 0; i < all; i++) {
    const char *name = i ? filter_name(i) : "All";
    bool is = i == now;
    TextStyle t = type(14.5f, is ? 640 : 520, is ? GROUND : INK);
    t.color.a *= alpha;
    t.max = 200;
    float wide = fminf(az_text_width(name, t), 200) + 28, small = az_sprung(H_FILTER, i) * 1.5f;
    Rect r = {x, y, wide, PILLS}, in = {x + small, y + small, wide - 2 * small, PILLS - 2 * small};
    if (x + wide > 0 && x < on.w) {
      az_fill(in, PILLS / 2, fade(role(is ? INK : CARD), alpha));
      if (!is) az_ground(in, PILLS / 2, H_FILTER, i, false, alpha);
      az_text(x + 14, y + 22.2f, name, t);
    }
    if (alpha > .5f) az_hot((Rect){r.x - 4, r.y - 5, r.w + 8, r.h + 10}, H_FILTER, i, name);
    if (*reveal && i >= ON_SHELF && !strcmp(mine->shelves[i - ON_SHELF].id, reveal)) show_from = x + pills.at, show_to = show_from + wide, *reveal = 0;
    x += wide + 8;
  }
  float small = az_sprung(H_NEW_SHELF, 0) * 1.5f;
  Rect r = {x + small, y + small, PILLS - 2 * small, PILLS - 2 * small};
  az_fill(r, r.h / 2, fade(role(CARD), alpha));
  az_ground(r, r.h / 2, H_NEW_SHELF, 0, false, alpha);
  az_icon(AZ_PLUS, x + PILLS / 2, y + PILLS / 2, 13, fade(role(QUIET), alpha));
  if (alpha > .5f) az_hot((Rect){x - 4, y - 5, PILLS + 8, PILLS + 10}, H_NEW_SHELF, 0, "New shelf");
  x += PILLS;
  if (alpha > .5f) az_scroll_area(&pills, (Rect){0, y - 6, on.w, PILLS + 12}, x + pills.at + GUTTER + on.right - on.w);
  if (show_to > 0) az_scroll_show(&pills, show_from - 40, show_to + 60);
}

float find_wide(float room) { return clampf(room * .34f, 160, 304); }
static void draw_head(float alpha) {
  float left_ = library_left(), high = head_high(), over_ = ease(list.at, 0, 28) * (1 - search_in());
  if (over_ > 0 && alpha > 0) {                               // nothing is read through its words: what goes under them is gone, softly, before it comes there
    float solid = high - 6;
    az_fill((Rect){left_, 0, on.w - left_, solid}, 0, fade(role(GROUND), over_ * alpha));
    az_gradient((Rect){left_, solid, on.w - left_, 26}, 0, fade(role(GROUND), over_ * alpha), fade(role(GROUND), 0), 0, 1);
  }
  if (alpha <= .002f) return;
  // All that is glass here looks through what is there now, kept once: the buttons and the field.
  Rect field_ = search_rect();
  az_behind(on.wide ? (Rect){left_, 0, on.w - left_, high} : (Rect){on.w * .4f, on.top, on.w * .6f, high - on.top});
  if (!on.wide && field_.w > 0) az_behind(field_);
  if (!on.wide) {
    float y = on.top + 26, right = on.w - on.right - 16, a = alpha * (1 - ease(search_in(), 0, .5f));
    if (a <= .002f) return;
    me_draw(right - 44, y - 22, 44, a);
    Rect two = {right - 44 - 10 - 92, y - 22, 92, 44};
    az_panel(two, 22, a);
    Color c = fade(role(INK), a);
    az_button((Rect){two.x, two.y, 46, 44}, AZ_SORT, 17, c, H_SORT, "Sort");
    az_button((Rect){two.x + 46, two.y, 46, 44}, AZ_PLUS, 17, c, H_ADD, "Add books");
    TextStyle t = type(34, 760, INK);
    float room = two.x - 12 - inner_left(), wide = az_text_width("Library", t);
    for (; wide > room && t.size > 13; wide = az_text_width("Library", t)) t.size *= fminf(room / wide, .97f);   // large letters on a small screen
    t.color.a *= a;
    if (room > 48) az_text(inner_left(), y + t.size * .355f, "Library", within(t, room));
    return;
  }
  float x = left_ + GUTTER, y = high / 2, right = on.w - GUTTER;
  if (left_ < 1) x = 84 + 44;                                 // the window's own buttons, and the one that brings the sidebar back
  if (left_ < 1) az_button((Rect){84, y - 18, 36, 36}, AZ_SIDEBAR, 17, fade(role(QUIET), alpha), H_SIDE, "Show sidebar");
  if (left_ < 1) me_draw(right - 32, y - 16, 32, alpha), right -= 42;
  float wide = mine->count ? find_wide(right - x) : -10;       // nothing to be found, nothing to look with
  Rect field = {right - wide, y - 17, wide, 34};
  Rect two = {field.x - 10 - 76, y - 17, 76, 34};
  az_panel(two, 17, alpha);
  Color c = fade(role(INK), alpha);
  az_button((Rect){two.x, two.y, 38, 34}, AZ_SORT, 14, c, H_SORT, "Sort");
  az_button((Rect){two.x + 38, two.y, 38, 34}, AZ_PLUS, 14, c, H_ADD, "Add books");
  int n = filter_number(filter);
  TextStyle t = type(22, 740, INK), many = numbers(type(14, 440, QUIET));
  t.color.a *= alpha, many.color.a *= alpha;
  const char *name = search_in() > .5f ? "Search" : n == ALL_BOOKS ? "Library" : filter_name(n);
  float room = two.x - 16 - x, own = fminf(az_text(x, y + 8, name, within(t, room)), room);
  if (search_in() <= .5f && mine->count && room - own > 90) az_text(x + own + 12, y + 8, count_of(filter_count(n), "book", "books"), within(many, room - own - 12));
}

static void draw_foot(float alpha) {                          // on a phone the books end softly before the field
  if (on.wide || alpha <= .002f) return;
  float y = on.h - foot_high() - 8, a = alpha * (1 - search_in());
  Color c = role(GROUND);
  az_gradient((Rect){0, y - 32, on.w, 40}, 0, fade(c, 0), fade(c, a), 0, 1);
  az_fill((Rect){0, y + 8, on.w, on.h - y - 8}, 0, fade(c, a));
}

static void draw_load(void);
void library_draw(float leaving) {
  enum { SCENES = 4 };                                        // the shelf that goes, the shelf that is here, what was found, the details
  look();
  if (leaving >= 1) {
    for (int i = 0; i < SCENES; i++) az_scene_skip();
    return;
  }
  az_fill((Rect){0, 0, on.w, on.h}, 0, role(GROUND));
  float found = search_in();
  if (found < .985f) {
    float gone = az_still ? 1 : ease(left.t, 0, .45f), t = az_still ? 1 : ease(left.t, .2f, 1), a = 1 - found;   // the one goes a little before the other comes: two of a book are never read through each other
    az_clip((Rect){library_left(), 0, on.w - library_left(), on.h});
    if (left.t < 1) {
      Side was = {&left.books, left.filter, left.current, left.scroll, false};
      side_draw_books(&was, a * (1 - gone), leaving);
      on.moving = true;
    } else az_scene_skip();
    Side now = {&shown, filter, card_of(filter), list.at, true};
    if (mine->count) side_draw_books(&now, a * (left.t < 1 ? t : 1), leaving);
    else az_scene_skip(), draw_empty(a);
    if (mine->count && !shown.count && now.current < 0) draw_none(filter, fmaxf(on.h * .42f, plan(-1).grid.top + 60) - list.at, a * t);
    if (!on.wide && (mine->count || mine->shelf_count)) draw_pills(plan(now.current).pills - list.at, a);
    az_unclip();
    az_scroll_area(&list, (Rect){library_left(), head_high(), on.w - library_left(), on.h - head_high() - foot_high()}, mine->count ? list_end() : 0);
    draw_foot(1);
  } else az_scene_skip(), az_scene_skip();
  if (on.wide) side_draw();
  if (found > .003f) search_draw(1);
  else az_scene_skip();
  draw_head(1);
  search_field(1);
  draw_load();
  if (details_over() > .002f) details_draw();
  else az_scene_skip();
}

// ---- what can be done with a book, or a shelf

enum { DO_DETAILS, DO_FINISHED, DO_SHELVES, DO_REMOVE, BOOK_ROWS };
static char menu_of[96];                                      // the book, or the shelf
static const ReadBook *menu_book(void) { return read_book(mine, menu_of); }
static AzChoice book_row(int i) {
  const ReadBook *b = menu_book();
  switch (i) {
  case DO_DETAILS: return (AzChoice){AZ_INFO, "Details", false, false, false};
  case DO_FINISHED: return (AzChoice){b && b->finished ? AZ_CIRCLE : AZ_FINISHED, b && b->finished ? "Mark as unfinished" : "Mark as finished", false, false, false};
  case DO_SHELVES: return (AzChoice){AZ_BOOKS, "Shelves", false, false, false};
  default: return (AzChoice){AZ_TRASH, "Remove from library", true, false, false};
  }
}
static void menu_picture(Rect r, float alpha) {
  const ReadBook *b = menu_book();
  if (b) book_flat(r, b, alpha);
}
static AzChoice shelf_row(int i) {
  if (i >= mine->shelf_count) return (AzChoice){AZ_PLUS, "New shelf…", false, false, false};
  const ReadBook *b = menu_book();
  bool there = false;
  for (int32_t k = 0; b && k < b->shelf_count; k++) there |= b->shelves[k] == i;
  return (AzChoice){there ? AZ_CHECK : AZ_BOOKS, mine->shelves[i].name, false, there, false};
}
static void shelf_did(int i) {
  const ReadBook *b = menu_book();
  if (!b) return;
  if (i >= mine->shelf_count) return name_shelf(NULL, b->id);
  bool there = false;
  for (int32_t k = 0; k < b->shelf_count; k++) there |= b->shelves[k] == i;
  read_put_on_shelf(library, b->id, mine->shelves[i].id, !there);
  say(kept_format(there ? "Off “%s”" : "On “%s”", mine->shelves[i].name));
  az_felt(AZ_DONE);
}
static void menu_again(void) { book_menu(kept(menu_of)); }
static void book_did(int i) {
  const ReadBook *b = menu_book();
  if (!b) return;
  if (i == DO_DETAILS) details_open(b->id);
  else if (i == DO_FINISHED) read_set_finished(library, b->id, !b->finished), az_felt(AZ_DONE);
  else if (i == DO_SHELVES) az_choices_open(&(AzChoices){.title = b->title, .detail = b->author, .count = mine->shelf_count + 1, .at = shelf_row, .picture = menu_picture, .did = shelf_did, .back = menu_again});
  else ask_remove(b->id);
}
void book_menu(const char *id) {
  const ReadBook *b = read_book(mine, id);
  if (!b) return;
  az_copy_text(menu_of, sizeof menu_of, b->id);
  az_choices_open(&(AzChoices){.title = b->title, .detail = b->author, .count = BOOK_ROWS, .at = book_row, .picture = menu_picture, .did = book_did});
}
static AzChoice kept_shelf_row(int i) { return i ? (AzChoice){AZ_TRASH, "Delete shelf", true, false, false} : (AzChoice){AZ_PENCIL, "Rename", false, false, false}; }
static void kept_shelf_did(int i) {
  Filter f = {.which = ON_SHELF};
  az_copy_text(f.shelf, sizeof f.shelf, menu_of);
  int n = filter_number(f);
  if (n < 0) return;
  if (i) ask_remove_shelf(n);
  else name_shelf(f.shelf, NULL);
}
void shelf_menu(int n) {
  if (n < ON_SHELF || n - ON_SHELF >= mine->shelf_count) return;
  az_copy_text(menu_of, sizeof menu_of, mine->shelves[n - ON_SHELF].id);
  az_choices_open(&(AzChoices){.title = filter_name(n), .count = 2, .at = kept_shelf_row, .did = kept_shelf_did});
}
static AzChoice sort_row(int i) { return (AzChoice){order_now() == (Sort)i ? AZ_CHECK : (AzIcon[]){AZ_CLOCK, AZ_SORT, AZ_PERSON, AZ_PLUS}[i], sort_names[i], false, order_now() == (Sort)i, order_now() != (Sort)i}; }

// ---- opening one

static void ready(const char *id) {                           // a finger is on it, or the mouse: its page is made before it is asked for
  static char last[96];
  if (!strcmp(last, id)) return;
  az_copy_text(last, sizeof last, id);
  reader_ready(id);
  library_book(id);
}
static void open_from(const ReadBook *b, Where from, int part, ReadSpan span) {
  if (!b) return;
  if (!b->here) return say(mine->account == READ_SIGNED_IN ? kept_format("“%s” is still on its way from your aza account", b->title) : "This book’s file isn’t on this device"), az_felt(AZ_NO);
  az_type_end();
  az_copy_text(touched.id, sizeof touched.id, b->id);
  touched.from = from;
  reader_open(b->id, NULL, part, span);
}
void open_book(const char *id, int part, ReadSpan span) { open_from(read_book(mine, id), ROW_, part, span); }
static const ReadBook *shown_book(int n) { return n >= 0 && n < shown.count ? mine->books + shown.at[n] : NULL; }
static void open_at(const ReadBook *b, Where from) { open_from(b, from, -1, (ReadSpan){}); }

// Where it stands on the screen. The place it was touched at last, if that is still in sight; else the card, its row in a search, its place on the shelf.
static bool on_screen(Rect r) { return r.y + r.h > head_high() * .5f && r.y < on.h - foot_high() * .5f; }
static bool spot_in(const ReadBook *b, Where where, Spot *out) {
  int number = (int)(b - mine->books);
  if (where == ROW_) return *out = search_spot(b->id), out->there;
  if (search_on() && search_in() > .5f) return false;
  for (int i = 0; drawn_at == az_time() && i < drawn_n; i++)
    if (drawn[i].book == number && drawn[i].where == where) return *out = (Spot){drawn[i].r, drawn[i].yaw, drawn[i].pitch, on_screen(drawn[i].r)}, out->there;
  int current = card_of(filter);
  Plan p = plan(current);
  Stand s;
  if (where == CARD_) {
    if (current != number) return false;
    s = card_stand(b, (Rect){inner_left(), p.card - list.at, fminf(inner_wide(), CARD_WIDE), CARD_HIGH});
  } else {
    int i = 0;
    while (i < shown.count && shown.at[i] != number) i++;
    if (i == shown.count) return false;
    s = cell_stand(b, cell_at(&p.grid, i), list.at);
  }
  AzBook book = book_of(b, s.high, false);
  Pose pose = stands(&s, &book);
  *out = (Spot){{s.x, s.foot - s.high, s.high * book.shape, s.high}, pose.yaw, pose.pitch, false};
  return out->there = on_screen(out->r);
}
Spot library_spot(const char *id) {
  Spot s = {};
  look();
  const ReadBook *b = id ? read_book(mine, id) : NULL;
  if (!b || on.w <= 0) return s;
  if (!strcmp(touched.id, b->id) && spot_in(b, touched.from, &s)) return s;
  for (Where w = CARD_; w <= ROW_; w++)
    if (spot_in(b, w, &s)) return touched.from = w, az_copy_text(touched.id, sizeof touched.id, b->id), s;
  return s;
}
AzBook library_book(const char *id) {
  look();
  const ReadBook *b = id ? read_book(mine, id) : NULL;
  if (!b) return (AzBook){.front = {-1, 1, role(CARD)}, .shape = 2 / 3.f, .cloth = role(CARD), .thick = az_book_thick(.25f), .page = -1, .paper = role(CARD)};
  Spot s = library_spot(id);
  return book_of(b, fmaxf(s.there ? s.r.h : 0, AZ_COVER / on.scale), true);   // it will be larger soon
}
void library_hide(const char *id) {
  hidden.from = id && !strcmp(touched.id, id) ? touched.from : ANYWHERE;
  az_copy_text(hidden.id, sizeof hidden.id, id ? id : "");
}

// ---- the hand

void library_act(AzHot h, float x, float y) {
  (void)x, (void)y;
  look();
  if (h.what >= H_DETAILS && h.what < DETAILS_END) return details_act(h);
  switch (h.what) {
  case H_BOOK: open_at(shown_book(h.n), SHELF_); break;
  case H_CONTINUE: open_at(card_of(filter) >= 0 ? mine->books + card_of(filter) : NULL, CARD_); break;
  case H_FILTER:
  case H_SHELF_ROW:
    if (search_on()) search_end();
    filter_set(h.n);
    break;
  case H_NEW_SHELF: name_shelf(NULL, NULL); break;
  case H_SORT: az_choices_open(&(AzChoices){.title = "Sort by", .count = SORTS, .at = sort_row, .did = sort_set}); break;
  case H_ADD: host.wish(UI_PICK_BOOKS, "", h.r); break;
  case H_ME: settings_open(h.n && mine->account == READ_TURNED_AWAY ? "account" : ""); break;
  case H_SIDE: side_turn(); break;
  case H_SEARCH:
  case H_CLEAR:
  case H_HIT:
  case H_FOUND_BOOK: search_act(h); break;
  default: az_type_end();
  }
}
bool library_hold(AzHot h) {
  look();
  const ReadBook *b = h.what == H_BOOK ? shown_book(h.n) : h.what == H_CONTINUE && card_of(filter) >= 0 ? mine->books + card_of(filter) : NULL;
  if (b) book_menu(b->id);
  else if ((h.what == H_FILTER || h.what == H_SHELF_ROW) && h.n >= ON_SHELF) shelf_menu(h.n);
  else if (h.what != H_FOUND_BOOK || !search_hold(h)) return false;
  az_felt(AZ_GRAB);
  return true;
}
// With a mouse a book is carried to a shelf in the sidebar.
static struct { char id[96]; float x, y; bool on; } load;
static int shelf_under(void) {
  const AzHot *h = az_hot_at(load.x, load.y);
  return h && h->what == H_SHELF_ROW && h->n >= ON_SHELF && h->n - ON_SHELF < mine->shelf_count ? h->n : -1;
}
static void carry(const AzHand *h) {
  load.x = h->x, load.y = h->y;
  if (h->phase == AZ_TOUCH) {
    const ReadBook *b = h->which == library_which(h->on.what, h->on.n) ? shown_book(h->on.n) : NULL;
    load.on = b != NULL;
    if (b) az_copy_text(load.id, sizeof load.id, b->id);
  }
  if (h->phase < AZ_UP) return;
  int n = load.on && h->phase == AZ_UP ? shelf_under() : -1;
  const AzHot *there = az_hot_at(h->x, h->y);
  if (n >= 0) read_put_on_shelf(library, load.id, mine->shelves[n - ON_SHELF].id, true), say(kept_format("On “%s”", filter_name(n))), az_felt(AZ_DONE);
  else if (h->phase == AZ_UP && there && there->what == h->on.what && there->n == h->on.n) library_act(*there, h->x, h->y);   // a long and shaky click is a click
  load.on = false;
}
static void draw_load(void) {
  const ReadBook *b = load.on ? read_book(mine, load.id) : NULL;
  if (!b) return;
  int n = shelf_under();
  Rect r = {load.x - 26, load.y - 40, 52, 78};
  if (n >= 0) side_mark(n);
  az_shadow((Rect){r.x, r.y + 8, r.w, r.h}, 3, 18, fade(BLACK, .40f));
  book_flat(r, b, 1);
}
AzGrab library_grab(const AzHand *h) {
  AzGrab g = details_grab(h);
  if (g || details_on()) return g;
  if (h->way == AZ_CARRIED) return h->on.what == H_BOOK && side_wide() > 0 ? carry : NULL;
  return !on.wide && search_on() && h->way == AZ_PULLED ? search_hand : NULL;
}
uint64_t library_which(int what, int n) {
  look();
  const ReadBook *b = what == H_BOOK ? shown_book(n) : what == H_CONTINUE && card_of(filter) >= 0 ? mine->books + card_of(filter) : NULL;
  if (b) return aza_hash(aza_str(b->id));
  if ((what == H_FILTER || what == H_SHELF_ROW) && n >= ON_SHELF && n - ON_SHELF < mine->shelf_count) return aza_hash(aza_str(mine->shelves[n - ON_SHELF].id));
  return search_which(what, n);
}
AzValue library_value(int what, int n) {
  look();
  const ReadBook *b = what == H_BOOK ? shown_book(n) : what == H_CONTINUE && card_of(filter) >= 0 ? mine->books + card_of(filter) : NULL;
  if (b) return reads_at(b);
  AzValue v = {};
  if (what == H_FILTER || what == H_SHELF_ROW) {
    snprintf(v.text, sizeof v.text, "%s%s", n == filter_number(filter) ? "Selected, " : "", count_of(filter_count(n), "book", "books"));
    return v;
  }
  if (what == H_SORT) return snprintf(v.text, sizeof v.text, "%s", sort_names[order_now()]), v;
  if (what >= H_DETAILS && what < DETAILS_END) return details_value(what, n);
  return search_value(what, n);
}

// Two fingers bring the books nearer or push them back, round the one between them.
static int nearest(float x, float y) {
  Plan p = plan(card_of(filter));
  int first = first_seen(&p.grid, shown.count, list.at), best = -1;
  float least = 1e9f;
  for (int i = first; i < shown.count; i++) {
    Cell c = cell_at(&p.grid, i);
    if (c.foot - c.high - list.at > on.h) break;
    float d = hypotf(c.x + c.wide / 2 - x, c.foot - c.high / 2 - list.at - y);
    if (d < least) least = d, best = i;
  }
  return best;
}
static void zoom_to(float to) {
  Plan p = plan(card_of(filter));
  bool round_ = pinch_on >= 0 && pinch_on < shown.count && list.at > 1;
  float before = round_ ? cell_at(&p.grid, pinch_on).foot : 0;
  columns.at = to;
  p.grid.columns = to;
  if (round_) list.at = fmaxf(0, list.at + cell_at(&p.grid, pinch_on).foot - before);
}
void library_pinch(AzPhase phase, float scale, float x, float y) {
  if (phase == AZ_TOUCH) {
    if (search_on() || details_on() || !shown.count) return;
    pinching = true, pinch_from = columns.at, pinch_y = y, pinch_on = nearest(x, y);
    az_scroll_catch(&list);
  }
  if (!pinching) return;
  float most = most_columns(), c = pinch_from / fmaxf(scale, .05f);
  if (c < 1) c = 1;
  if (c > most) c = most + (c - most) * .25f;
  zoom_to(clampf(c, 1, most + .9f));
  list.at -= y - pinch_y, pinch_y = y;
  columns.speed = 0;
  if (phase < AZ_UP) return;
  pinching = false;
  az_scroll_drop(&list, 0);
  float n = clampf(roundf(columns.at), 1, most);
  if (n != columns.to) az_felt(AZ_TICK);
  columns.to = n;
  want = floorf((inner_wide() + BETWEEN) / n - BETWEEN);
  read_pref_set(on.wide ? "booksWindow" : "books", kept_format("%d", (int)want));
}

// ---- the keys

bool library_key(int key, bool command) {
  look();
  if (command) return false;
  if (details_on()) return details_key(key);
  if (key == '?') return search_begin(NULL), true;           // a letter typed where no field is
  if (search_on()) return search_key(key);
  if (key == '\n' && keyed >= 0) return open_at(shown_book(keyed), SHELF_), true;
  if (key == 127 && keyed >= 0 && shown_book(keyed)) return ask_remove(shown_book(keyed)->id), true;
  int across = (int)columns.to, by = key == 'l' ? -1 : key == 'r' ? 1 : key == 'u' ? -across : key == 'd' ? across : 0;
  if (!by || !shown.count) return false;
  Plan p = plan(card_of(filter));
  if (keyed < 0) {                                            // from what is seen
    keyed = first_seen(&p.grid, shown.count, list.at);
    while (keyed < shown.count - 1 && cell_at(&p.grid, keyed).foot - list.at < head_high() + 40) keyed++;
  } else if (keyed + by >= 0 && keyed + by < shown.count) keyed += by;
  else if (key == 'd' && keyed / across < (shown.count - 1) / across) keyed = shown.count - 1;
  Cell c = cell_at(&p.grid, keyed);
  float top = keyed < across ? 0 : c.foot - c.high - head_high() - 24;
  az_scroll_show(&list, top, c.foot + WORDS - head_high() + 16);
  az_mouse_away();
  ready(shown_book(keyed)->id);
  return true;
}
static void beside_search(void) { search_end(); }
int library_layers(AzLayer *out, int most) {
  int n = 0;
  if (search_on() && n < most) out[n++] = (AzLayer){"Search", beside_search, NULL, false};
  return n + details_layers(out + n, most - n);
}
void library_typed(const char *id, const char *text, bool done) {
  look();
  if (!strcmp(id, "library.search")) search_typed(text);
  else details_typed(id, text, done);
}
void library_find(const char *words) {
  look();
  details_close();
  search_begin(words && *words ? words : NULL);
}

// ---- a frame

// Every cover is made and kept before anybody comes to it, a few at a time: each that is done draws a frame, and that asks for the next.
enum { MOST_KEPT = 1024 };                                    // more than those wait until they are looked at
static void prepare(void) {
  static const ReadShelves *of_;
  static int at;
  static Books all;
  if (of_ != mine) of_ = mine, at = 0, order_find(&all, "");
  if (on.first || az_hand_down() || reader_is_open()) return;
  for (int asked = 0; at < all.count && at < MOST_KEPT && asked < 2; at++) asked += book_prepare(mine->books + all.at[at]);
}

bool library_step(float dt) {
  look();
  bool moving = pinching;
  if (!set_up && on.w > 0) {
    AzaBuf kept_ = {};
    want = read_pref(on.wide ? "booksWindow" : "books", &kept_) ? clampf((float)atof(kept_.at ? kept_.at : ""), 0, 512) : 0;
    aza_free(&kept_);
  }
  if (on.w > 0 && !pinching) {                                // as many as go beside each other at that size
    float n = clampf(floorf((inner_wide() + BETWEEN + .5f) / (cell_wide() + BETWEEN)), 1, most_columns());
    if (columns.at < 1 || !set_up || az_still) columns = (Spring){n, n, 0};
    else if (columns.to != n) pinch_on = nearest((library_left() + on.w) / 2, on.h / 2), columns.to = n;
    set_up = true;
    Spring c = columns;
    moving |= az_moves(&c, dt, AZ_FEEL_SHEET);
    if (c.at != columns.at) zoom_to(c.at);
    columns.speed = c.speed;
  }
  if (left.t < 1) left.t = fminf(1, left.t + dt / .16f), moving = true;
  const AzHot *under = on.wide ? az_under() : NULL;
  if (under && (under->what == H_BOOK || under->what == H_CONTINUE)) {
    keyed = -1;
    static double since;
    static int last;
    int is = under->what * 100000 + under->n;
    if (is != last) last = is, since = on.now;
    const ReadBook *b = under->what == H_BOOK ? shown_book(under->n) : card_of(filter) >= 0 ? mine->books + card_of(filter) : NULL;
    if (on.now - since < .128) az_wake_in(.13f);
    else if (b && b->here) ready(b->id);
  }
  int count;
  const AzHot *all = az_hots(&count);
  for (int i = 0; i < count && az_hand_down(); i++) {
    if ((all[i].what != H_BOOK && all[i].what != H_CONTINUE) || !az_pressed(all[i].what, all[i].n)) continue;
    const ReadBook *b = all[i].what == H_BOOK ? shown_book(all[i].n) : card_of(filter) >= 0 ? mine->books + card_of(filter) : NULL;
    if (b && b->here) ready(b->id);
  }
  prepare();
  moving |= search_step(dt);
  moving |= details_step(dt);
  if (on.wide) moving |= side_step(dt);
  return moving;
}
void library_end(void) {
  details_close();
  search_close();
  side_close();
  covers_close();
  free(shown.at), free(left.books.at);
  shown = left.books = (Books){};
  left.t = 1;
  filter = (Filter){};
  az_scroll_reset(&list), az_scroll_reset(&pills);
  columns = (Spring){};
  keyed = pinch_on = -1;
  pinching = set_up = false;
  *hidden.id = *touched.id = 0;
  drawn_n = 0;
  order_end();
}
