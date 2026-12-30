// Search: titles and authors in the frame the letter is typed in, then the words inside every book, each book with what was found in it. With nothing typed yet it is
// every book, the one read last first.
#include "shelf.h"
#include "remember.h"

static const char ID[] = "library.search", HINT[] = "A title, or what you remember";
static AzSheet sheet;
static bool open_;                                            // the field is in use; what was found covers the library once something is typed, on a phone at once
static char query[256];
static AzScroll list;
static int keyed = -1;                                        // the row the arrow keys are on

static Books books;                                           // by their names
static const ReadFound *found;                                // held: the last answer stays until there is another, so that no letter empties the list
static _Atomic uint64_t asked;
static bool answered;

typedef enum { HEAD, BOOK, GROUP, HIT, NOTE, MOMENT } RowKind;
typedef struct { RowKind kind; int32_t n, count; float y; } Row;   // n: a book of `mine`, or a hit; count: a group's hits
static Row *rows;
static int row_n, row_room;
static float rows_end;
static const Moment *recalled[3];                             // what was meant, if it was a moment and not a name
static int recalled_n;
static bool stale;                                            // the rows are of what was there before

bool search_on(void) { return open_; }
float search_in(void) { return clampf(sheet.in.at, 0, 1); }

// ---- asking

static void take(void *context, const ReadFound *f) {          // on the library's thread
  (void)context;
  aza_snap_hold(f);
  az_lock();
  if (open_ && f->asked == asked) {
    aza_snap_drop(found);
    found = f, answered = f->all, stale = true;
    f = NULL;
  }
  az_unlock();
  aza_snap_drop(f);
  az_wake();
}
static bool any_words(void) { return query[strspn(query, " ")] != 0; }
static void look_for(void) {
  order_find(&books, query);
  stale = true;
  if (any_words()) {
    answered = false;
    asked = read_search(library, NULL, query, take, NULL);
    return;
  }
  asked = 0;
  aza_snap_drop(found);
  found = NULL;
}
void search_typed(const char *text) {
  if (!open_ || !strcmp(text, query)) return;
  az_copy_text(query, sizeof query, text);
  az_scroll_reset(&list);
  keyed = -1;
  look_for();
}
void search_begin(const char *words) {
  bool was = open_;
  open_ = true;
  if (words) az_copy_text(query, sizeof query, words);
  if (words || !was) az_scroll_reset(&list), keyed = -1, look_for();
  az_type(ID, query, false);
}
void search_end(void) {
  az_type_end();
  open_ = false;                                              // what it has stays until it is out of sight
}
void search_changed(void) {                                   // a book came, or was read in: what is in it joins the list
  order_moved(&books);
  if (open_) look_for();
  stale = true;
}

// ---- its rows

static float left_edge(void) { return on.wide ? library_left() + fmaxf(28, (on.w - library_left() - 760) / 2) : on.left; }
static float width(void) { return on.wide ? fminf(760, on.w - library_left() - 56) : on.w - on.left - on.right; }
static float list_top(void) { return on.wide ? head_high() + 4 : on.top + 8; }
static const float BOOK_ROW = 68, HEAD_ROW = 40, GROUP_ROW = 76, NOTE_ROW = 56;
static int lines(void) { return width() > 640 ? 1 : 2; }
static float hit_row(void) { return (float)lines() * 22 + 20; }
static Row *add(RowKind kind, int n, int count, float high) {
  if (row_n == row_room) rows = aza_grow(rows, aza_times((size_t)(row_room = row_room ? row_room * 2 : 256), sizeof *rows));
  rows[row_n] = (Row){kind, n, count, rows_end};
  rows_end += high;
  return rows + row_n++;
}
typedef struct { int32_t from, count, book; } Group;
static int by_count(const void *a, const void *b) {
  const Group *p = a, *q = b;
  return p->count != q->count ? (p->count < q->count) - (p->count > q->count) : (p->from > q->from) - (p->from < q->from);
}
static void lay_out(void) {
  static float w;
  if (!stale && w == width()) return;
  stale = false, w = width();
  row_n = 0, rows_end = 0;
  recalled_n = 0;
  const Moment *likely[3];
  for (int i = 0, n = any_words() ? remember(query, NULL, likely, 3) : 0; i < n; i++)
    if (moment_here(likely[i])) recalled[recalled_n++] = likely[i];
  for (int i = 0; i < recalled_n; i++) add(MOMENT, i, 0, moment_draw(recalled[i], recalled[i]->book, (Rect){0, 0, width() - 24, 0}, 0, 0, false, 1, false) + 12);
  if (books.count) add(HEAD, any_words(), 0, HEAD_ROW);
  for (int i = 0; i < books.count; i++) add(BOOK, books.at[i], 0, BOOK_ROW);
  int group_n = 0;
  Group *groups = found && found->count ? aza_alloc_many((size_t)found->count, sizeof *groups) : NULL;
  for (int32_t i = 0; groups && i < found->count; i++) {
    if (group_n && groups[group_n - 1].book == found->hits[i].book) groups[group_n - 1].count++;
    else groups[group_n++] = (Group){i, 1, found->hits[i].book};
  }
  if (group_n) mergesort(groups, (size_t)group_n, sizeof *groups, by_count);
  for (int g = 0; g < group_n; g++) {
    const ReadBook *b = read_book(mine, found->in->books[groups[g].book].id);
    if (!b) continue;                                         // it was removed since
    add(GROUP, (int)(b - mine->books), groups[g].count, GROUP_ROW);
    for (int i = 0; i < groups[g].count; i++) add(HIT, groups[g].from + i, i, hit_row());
  }
  free(groups);
  int spaces = 0;
  for (const char *c = query; *c; c++) spaces += *c == ' ';
  if (any_words() && spaces < 3 && ((!row_n && answered) || mine->indexing)) add(NOTE, row_n == 0, 0, NOTE_ROW);
  if (keyed >= row_n) keyed = -1;
}
static float row_high(int i) { return (i + 1 < row_n ? rows[i + 1].y : rows_end) - rows[i].y; }
static bool can_open(int i) { return i >= 0 && i < row_n && rows[i].kind != HEAD && rows[i].kind != NOTE; }
static const ReadBook *book_at(int i) {
  if (stale || !can_open(i)) return NULL;                     // the rows are of another snapshot until they are laid out again
  if (rows[i].kind == MOMENT) return NULL;
  return rows[i].kind == HIT ? read_book(mine, found->in->books[found->hits[rows[i].n].book].id) : mine->books + rows[i].n;
}

// ---- drawing

static Color found_color(void) { return on.dark ? (Color){.96f, .78f, .20f, .34f} : (Color){1, .84f, .20f, .55f}; }

static void draw_hit(const ReadHit *h, float x, float y, float w, float alpha) {   // the match is always in the first line
  int most = (int)(w / 8 * (lines() > 1 ? .8f : .45f)), from = 0, before = (int)h->before.length;
  if (before > most) {
    from = before - most;
    while (from < before && h->before.at[from] != ' ') from++;
    if (from == before) from = before - most;
    while (from < before && ((uint8_t)h->before.at[from] & 0xc0) == 0x80) from++;
    while (from < before && h->before.at[from] == ' ') from++;
  }
  char text[1024];
  int n = snprintf(text, sizeof text, "%s%.*s", from ? "…" : "", before - from, h->before.at ? h->before.at + from : "");
  n = n < 0 ? 0 : n >= (int)sizeof text ? (int)sizeof text - 1 : n;
  char rest[768];
  snprintf(rest, sizeof rest, "%.*s%.*s", AZA_ARG(h->match), AZA_ARG(h->after));
  az_copy_text(text + n, sizeof text - (size_t)n, rest);
  int whole = (int)strlen(text), to = n + (int)h->match.length;
  Written how = {.face = FACE_NEW_YORK, .size = 16, .step = 22, .lines = lines(), .color = fade(role(INK), .72f * alpha), .from = n, .to = to < whole ? to : whole, .behind = fade(found_color(), alpha), .lit = fade(role(INK), alpha)};
  written(x, y, w, text, &how, true);
}
static float below(int k) { return on.wide || az_still ? 0 : (1 - search_in()) * (on.h * .10f + 7 * fminf((float)k, 12)); }   // they come up from below, one a little behind the other

static Stand stand_in(const ReadBook *b, float x, float middle) {
  Stand s = {.book = b, .x = x};
  float shape = book_shape(b);
  s.high = fminf(52, 40 / shape);
  s.x += (36 - s.high * shape) / 2;
  s.foot = middle + s.high / 2;
  return s;
}
static void seen_rows(float y0, int *first, int *last) {
  READ_PARTITION(*first, row_n, k, rows[k].y + row_high(k) + y0 < 0);
  READ_PARTITION(*last, row_n, k, rows[k].y + y0 < on.h);
}
static struct { char id[96]; Rect r; } stood[64];
static int stood_n;
void search_draw(float whole) {
  lay_out();
  float in = search_in(), a = whole * ease(in, on.wide ? .15f : .35f, 1), left = left_edge(), w = width(), y0 = list_top() - list.at, x = left + (on.wide ? 12 : 20), right = left + w - (on.wide ? 12 : 20);
  Rect all = {library_left(), 0, on.w - library_left(), on.h};
  az_fill(all, 0, fade(role(GROUND), ease(in, 0, on.wide ? .6f : .45f) * whole));   // the one is gone before the other comes: two lists are never read through each other
  if (open_) az_cover(false);
  int first, last;
  seen_rows(y0, &first, &last);
  az_clip(all);
  for (int i = first; i < last; i++)
    if (rows[i].kind == BOOK || rows[i].kind == GROUP) book_of(mine->books + rows[i].n, 52, true);
  books_wait();
  Room room;
  int scene = books_begin(&room);
  stood_n = 0;
  for (int i = first; i < last && stood_n < 64; i++) {
    if (rows[i].kind != BOOK && rows[i].kind != GROUP) continue;
    const ReadBook *b = mine->books + rows[i].n;
    float high = rows[i].kind == GROUP ? 60 : BOOK_ROW, y = rows[i].y + y0 + row_high(i) - high + below(i - first);
    Stand s = stand_in(b, x, y + high / 2);
    int body = book_stand(&s, 1);
    az_book_shade(body, s.high * .04f, .8f);
    az_copy_text(stood[stood_n].id, sizeof stood->id, b->id);
    stood[stood_n].r = az_book_front(body);
    stood_n++;
  }
  az_scene_end();
  for (int i = first; i < last; i++) {
    const Row *r = rows + i;
    float y = r->y + y0 + below(i - first), high = row_high(i), text = x + 36 + 16;
    Rect at = {left + (on.wide ? 0 : 6), y + 2, w - (on.wide ? 0 : 12), high - 4};
    if (r->kind == MOMENT) {
      moment_draw(recalled[r->n], recalled[r->n]->book, (Rect){left + 12, y + 2, w - 24, 0}, H_HIT, i, i == keyed, a, true);
      continue;
    }
    if (r->kind == HEAD) {
      TextStyle t = type(14, 600, QUIET);
      t.color.a *= a;
      az_text(x, y + 25, r->n ? "Books" : "Recent", t);
      continue;
    }
    if (r->kind == NOTE) {
      TextStyle t = type(14.5f, 430, QUIET);
      t.color.a *= a;
      const char *left_ = !mine->indexing ? "" : mine->indexing == 1 ? "1 book is still to be searched" : kept_format("%s are still to be searched", count_of(mine->indexing, "book", "books"));
      if (r->n) {
        TextStyle big = in_middle(type(17, 640, INK)), small = in_middle(t);
        big.color.a *= a;
        az_text(left + w / 2, y + 72, "No results", big);
        az_text(left + w / 2, y + 96, left_, within(small, w - 40));
      } else az_text(x, y + 33, left_, within(t, w - 40));
      continue;
    }
    const ReadBook *b = book_at(i);
    if (!b) continue;
    bool group = r->kind == GROUP;
    if (group) at.y += high - 60, at.h = 56;
    if (group && i) az_fill((Rect){x, y + 6, right - x, .5f}, 0, fade(role(LINE), a));
    az_ground(at, 14, r->kind == HIT ? H_HIT : H_FOUND_BOOK, i, i == keyed, a);
    float m = at.y + at.h / 2;
    if (r->kind == HIT) draw_hit(found->hits + r->n, text, y + 9, right - text, a);
    else {
      TextStyle name = type(16, 600, INK), by = type(13.5f, 430, QUIET);
      name.color.a *= a, by.color.a *= a;
      bool most = r->count >= 12;                             // there may be more of them in it
      const char *under = group ? kept_format("%d%s %s", r->count, most ? "+" : "", r->count == 1 ? "match" : "matches") : b->author;
      float end = right;
      if (!group && (b->started || b->finished)) end -= az_text(right, m + 5, b->finished ? "Finished" : percent_of(b), at_right(numbers(by))) + 14;
      az_text(text, *under ? m - 2.5f : m + 5.5f, *b->title ? b->title : "Untitled", within(name, end - text));
      if (*under) az_text(text, m + 16, under, within(by, end - text));
    }
    if (a > .5f && open_) az_hot(at, r->kind == HIT ? H_HIT : H_FOUND_BOOK, i, r->kind == HIT ? kept_format("%.*s%.*s%.*s", AZA_ARG(found->hits[r->n].before), AZA_ARG(found->hits[r->n].match), AZA_ARG(found->hits[r->n].after)) : called(b));
  }
  az_scene_image((Rect){0, 0, on.w, on.h}, scene, a);
  az_unclip();
  if (open_) az_scroll_area(&list, (Rect){library_left(), list_top(), on.w - library_left(), on.h - list_top()}, rows_end + list_top() + (on.wide ? on.foot + 24 : on.h - search_rect().y + 16) - on.h);
  Rect strip = {library_left(), 0, on.w - library_left(), list_top() + 14};
  float solid = list_top() - 8;
  az_fill((Rect){strip.x, 0, strip.w, solid}, 0, fade(role(GROUND), a));
  az_gradient((Rect){strip.x, solid, strip.w, strip.h - solid}, 0, fade(role(GROUND), a), fade(role(GROUND), 0), 0, 1);
  if (on.wide) return;
  float under = search_rect().y + 24;                          // and at the field it ends as softly
  az_gradient((Rect){0, under - 56, on.w, 56}, 0, fade(role(GROUND), 0), fade(role(GROUND), a), 0, 1);
  az_fill((Rect){0, under, on.w, on.h - under}, 0, fade(role(GROUND), a));
}

// The field: at the foot of a phone, by the thumb, and on the keyboard once it is used; in a window it stays where it is.
Rect search_rect(void) {
  if (!mine->count && !open_) return (Rect){};
  if (on.wide) {
    float x = library_left() + 28, right = on.w - 28 - (library_left() < 1 ? 42 : 0);
    if (library_left() < 1) x = 128;
    float wide = find_wide(right - x);
    return (Rect){right - wide, head_high() / 2 - 17, wide, 34};
  }
  float side = 20 - 8 * clampf(az_keyboard() / 128, 0, 1);
  Rect r = {on.left + side, on.h - fmaxf(fmaxf(on.foot - 8, 12), az_keyboard() + 10) - 48, on.w - on.left - on.right - 2 * side, 48};
  if (r.w > 560) r.x += (r.w - 560) / 2, r.w = 560;
  return r;
}
void search_field(float alpha) {                              // library.c has kept what is behind it
  Rect r = search_rect();
  if (r.w <= 0) return;
  az_panel(r, r.h / 2, alpha);
  az_find_field(r, ID, query, r.w < 284 ? "Search" : HINT, alpha, H_SEARCH, open_ ? H_CLEAR : 0, "Close search");
}

Spot search_spot(const char *id) {
  if (search_in() < .5f) return (Spot){};
  for (int i = 0; i < stood_n; i++)
    if (!strcmp(stood[i].id, id)) return (Spot){stood[i].r, .30f, 0, stood[i].r.y > list_top() - 40 && stood[i].r.y < on.h};
  return (Spot){};
}

// ---- moving it, and the hand

bool search_step(float dt) {
  sheet.in.to = open_ && (!on.wide || any_words() || sheet.in.to > 0);   // in a window the books stay until there is something to look for
  bool moving = az_sheet_step(&sheet, dt);
  if (!open_ && sheet.in.at < .004f && (*query || found)) *query = 0, aza_snap_drop(found), found = NULL, books.count = 0, stale = true;
  if (!on.wide && az_scroll_held(&list) && fabsf(list.raw - list.was_raw) > 2 && az_typing_is(ID)) az_type_end();   // the keyboard makes room
  list.was_raw = list.raw;
  return moving;
}
void search_hand(const AzHand *h) {
  az_sheet_hand(&sheet, h, on.h * .5f);
  if (h->phase >= AZ_UP && sheet.in.to <= 0) search_end();
}
static void open_row(int i) {
  if (!stale && i >= 0 && i < row_n && rows[i].kind == MOMENT) return moment_go(recalled[rows[i].n]);
  const ReadBook *b = book_at(i);
  if (!b) return;
  if (rows[i].kind != HIT) return open_book(b->id, -1, (ReadSpan){});
  const ReadHit *h = found->hits + rows[i].n;
  open_book(b->id, h->part, h->span);
}
void search_act(AzHot h) {
  switch (h.what) {
  case H_SEARCH: search_begin(NULL); break;
  case H_CLEAR: search_end(); break;
  default: open_row(h.n); break;
  }
}
bool search_hold(AzHot h) {
  const ReadBook *b = book_at(h.n);
  if (b) book_menu(b->id);
  return b != NULL;
}
bool search_key(int key) {
  if (sheet.in.to <= 0) return false;                         // in a window, and nothing was typed yet
  lay_out();
  if (key == '\n') {
    int i = keyed;
    if (i < 0 && any_words())
      while (++i < row_n && !can_open(i)) {}
    open_row(i);
    return true;
  }
  if (key != 'u' && key != 'd') return false;
  int by = key == 'd' ? 1 : -1, to = keyed;
  do to += by;
  while (to >= 0 && to < row_n && !can_open(to));
  if (to >= row_n) return true;
  keyed = to < 0 ? -1 : to;
  float y = keyed < 0 ? 0 : rows[keyed].y;
  az_scroll_show(&list, y - 12, y + (keyed < 0 ? 0 : row_high(keyed)) + 24);
  az_mouse_away();
  return true;
}
uint64_t search_which(int what, int n) {
  if ((what != H_FOUND_BOOK && what != H_HIT) || stale || !can_open(n)) return 0;
  const ReadBook *b = book_at(n);
  return b ? aza_hash(aza_str(b->id)) * 31 + (uint64_t)(what == H_HIT ? found->hits[rows[n].n].span.from + 1 : 0) : 0;
}
AzValue search_value(int what, int n) {
  const ReadBook *b = what == H_FOUND_BOOK ? book_at(n) : NULL;
  return b ? reads_at(b) : (AzValue){};
}
void search_close(void) {
  if (az_typing_is(ID)) az_type_end();
  open_ = false;
  asked = 0;
  aza_snap_drop(found);
  found = NULL;
  *query = 0;
  free(books.at), books = (Books){};
  row_n = 0, rows_end = 0, stale = true, keyed = -1;
  sheet = (AzSheet){};
  az_scroll_reset(&list);
  stood_n = 0;
}
