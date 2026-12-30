// Search in the book that is open: every match by chapter as one types, with the words round it. The arrows go from one to the next with the page following beside
// it; return, or a tap, stays there, and a step back is back where one was.
#include "panels_inside.h"
#include "remember.h"

static char words[256];
static const ReadFound *found;                                // held; what was found last, also while the next is looked for
static uint64_t asked;
static char answered[256];                                    // the words `found` is for
static AzScroll list;
static int at = -1;                                           // the one the page shows
static bool went, returns;                                    // the page isn't where it was as this was opened: at `from`, and there was a way back already
static double from;
static uint64_t of;                                           // which book

static const Moment *recalled[3];                             // what was meant, if it was a moment
static int recalled_n;
static void recall(void) { recalled_n = *words && reading() ? remember(words, read_now(reading()).title, recalled, 3) : 0; }
static float recalled_high(float w) {
  float y = 0;
  for (int i = 0; i < recalled_n; i++) y += moment_draw(recalled[i], NULL, (Rect){0, 0, w, 0}, 0, 0, false, 1, false) + 10;
  return y;
}

typedef struct { float y, high; int hit; const char *title; } Row;   // hit -1: a chapter
static AzaArena arena;
static Row *rows;
static int row_n;
static float high_;

static float step_(void) { return on.wide ? 20 : 23; }
static void lay(void) {
  aza_arena_free(&arena);
  int n = found ? found->count : 0;
  rows = AZA_PUTS(&arena, Row, (size_t)n * 2 + 1);
  row_n = 0;
  float y = 6;
  const char *under = NULL;
  bool pdf = reading() && read_is_pdf(reading());
  int32_t part = -1;
  for (int i = 0; i < n; i++) {
    const ReadHit *h = found->hits + i;
    const char *title = NULL;
    if (pdf) title = h->part == part ? under : aza_put_format(&arena, "Page %d", h->part + 1).at;
    else if (reading()) title = read_heading_at(reading(), h->part, h->span.from);
    if (!title) title = h->part == part && under ? under : aza_put_format(&arena, "Chapter %d", h->part + 1).at;
    part = h->part;
    if (!under || strcmp(under, title)) {
      under = aza_put_text(&arena, aza_str(title));
      rows[row_n++] = (Row){y, 36, -1, under};
      y += 36;
    }
    float high = 2 * step_() + (on.wide ? 14 : 18);
    rows[row_n++] = (Row){y, high, i, under};
    y += high;
  }
  high_ = y + 12;
}

static void is_found(void *context, const ReadFound *f) {
  (void)context;
  az_lock();
  if (library && panel_now() == PANEL_FIND && f->asked >= asked && *words) {
    asked = f->asked;
    bool more = found && !strcmp(answered, words);
    aza_snap_hold(f);
    aza_snap_drop(found);
    found = f;
    az_copy_text(answered, sizeof answered, words);
    if (!more) az_scroll_reset(&list), at = -1;
    lay();
    az_wake();
  }
  az_unlock();
}
static void forget(void) {
  aza_snap_drop(found);
  found = NULL;
  *answered = 0;
  at = -1;
  lay();
  az_scroll_reset(&list);
}
static void look(void) {
  recall();
  if (!*words) return forget();
  uint64_t now = read_search(library, read_open_id(reading()), words, is_found, NULL);
  if (now > asked) asked = now;
}

void find_open(void) {
  if (of != book_number()) of = book_number(), *words = 0, forget();
  else if (!az_typing_is("panel.find")) at = -1, went = false, az_scroll_reset(&list), look();   // more may be known by now
  az_type("panel.find", words, false);
}
void find_end(void) {
  aza_snap_drop(found);
  found = NULL;
  aza_arena_free(&arena);
  rows = NULL, row_n = 0;
  *words = *answered = 0;
  went = false, of = 0, at = -1;
  asked = 0;                                                  // another library counts from the start
}
void find_typed(const char *text, bool done) {
  if (done) {
    if (az_returned) find_key('\n');
    return;
  }
  while (*text == ' ') text++;
  if (!strcmp(text, words)) return;
  az_copy_text(words, sizeof words, text);
  look();
}

// ---- going from one to the next

static void go(int hit) {
  const ReadHit *h = found->hits + hit;
  if (!went) went = true, from = read_now(reading()).progress, returns = read_now(reading()).can_return;
  read_mark_return(reading());                                // each time: many of these are one jump
  at = hit;
  read_go_hit(reading(), h->part, h->span);
}
bool find_key(int key) {
  int n = found && !strcmp(answered, words) ? found->count : 0;
  if (key == '\n' && recalled_n) return moment_go(recalled[0]), true;
  if (key == '\n') {
    if (!n) return true;
    if (at < 0) go(0);
    went = false;
    go_and_read();
    return true;
  }
  if ((key != 'u' && key != 'd') || !n) return false;
  int to = at < 0 ? key == 'd' ? 0 : n - 1 : at + (key == 'd' ? 1 : -1);
  if (to < 0 || to >= n) return az_felt(AZ_NO), true;
  go(to);
  for (int i = 0; i < row_n; i++)
    if (rows[i].hit == to) az_scroll_show(&list, rows[i ? i - 1 : 0].hit < 0 ? rows[i - 1].y : rows[i].y - 8, rows[i].y + rows[i].high + 8);
  return true;
}
void find_left(void) {
  if (went && reading()) {
    read_unmatch(reading());
    read_go(reading(), from);
    if (!returns) read_forget_return(reading());
  }
  went = false;
  at = -1;
}
void find_act(AzHot h) {
  if (h.what == H_FIELD) az_type("panel.find", words, false);
  else if (h.what == H_FIELD_CLEAR) *words = 0, forget(), az_type("panel.find", "", false);
  else if (h.what == H_MOMENT && h.n < recalled_n) moment_go(recalled[h.n]);
  else if (h.what == H_MATCH && found && h.n < found->count) {
    go(h.n);
    went = false;
    go_and_read();
  }
}

// ---- how it looks

static float above(void) { return card_head() + (on.wide ? 32 : 42) + 12; }
float find_high(void) { return above() + (recalled_n ? recalled_high(360) + 12 : found && found->count ? high_ : 0); }
void find_draw(Rect card, float alpha) {
  float tall = on.wide ? 32 : 42, head = above();
  Rect field = {card.x + 16, card.y + card_head(), card.w - 32, tall}, view = {card.x, card.y + head, card.w, card.h - head};
  bool here = found && !strcmp(answered, words), typing = az_typing_is("panel.find");
  if (reading() && read_now(reading()).no_words) nothing(view, AZ_SEARCH, "No text to search", alpha);
  else if (recalled_n) {
    float y = view.y - list.at, w = card.w - 24;
    az_clip_soft(view, list.at);
    for (int i = 0; i < recalled_n; i++) y += moment_draw(recalled[i], NULL, (Rect){card.x + 12, y, w, 0}, H_MOMENT, i, false, alpha, true) + 10;
    az_unclip();
    az_scroll_area(&list, view, recalled_high(w) + (on.wide ? 0 : typing ? az_keyboard() : on.foot) - view.h);
  }
  else if (*words && here && !found->count && found->all && !strchr(words, ' ')) nothing(view, AZ_SEARCH, "No results", alpha);
  else if (found && found->count) {
    float top = view.y - list.at, size = on.wide ? 14.5f : 16.5f, x = card.x + 24, w = card.w - 48;
    int first;
    READ_PARTITION(first, row_n, k, rows[k].y + rows[k].high < list.at);
    az_clip_soft(view, list.at);
    for (int i = first; i < row_n; i++) {
      Rect r = {card.x + 8, top + rows[i].y, card.w - 16, rows[i].high};
      if (r.y > view.y + view.h) break;
      if (rows[i].hit < 0) {
        head_text(x, r.y + r.h - 9, i ? w : w - 92, rows[i].title, alpha);
        if (i) continue;
        TextStyle s = numbers(at_right(type(on.wide ? 12 : 13.5f, 450, QUIET)));   // how many, at the top of them all
        s.color.a *= alpha;
        az_text(card.x + card.w - 24, r.y + r.h - 9, kept_format(found->count == 1 ? "%d match" : "%d matches", found->count), s);
        continue;
      }
      int hit = rows[i].hit;
      const ReadHit *h = found->hits + hit;
      const char *all = kept_format("%.*s%.*s%.*s", AZA_ARG(h->before), AZA_ARG(h->match), AZA_ARG(h->after));
      Written how = {.face = typography().face, .size = size, .step = step_(), .lines = 2, .from = (int)h->before.length, .to = (int)(h->before.length + h->match.length),
                     .color = fade(role(INK), (hit == at ? 1 : .78f) * alpha), .lit = fade(role(INK), alpha), .behind = fade(tints[READ_YELLOW], (on.dark ? .40f : .55f) * alpha)};
      az_ground((Rect){r.x, r.y + 1, r.w, r.h - 2}, 14, H_MATCH, hit, hit == at, alpha);
      float tall_ = written(x, 0, w, all, &how, false);
      written(x, r.y + (r.h - tall_) / 2, w, all, &how, true);
      if (alpha > .5f && az_clipped(r).h > 24) az_hot(r, H_MATCH, hit, all);
    }
    az_unclip();
    az_scroll_area(&list, view, high_ + (on.wide ? 0 : typing ? 336 : on.foot) - view.h);   // over the keyboard too
  }
  az_fill(field, tall / 2, fade(role(INK), .075f * alpha));
  az_find_field(field, "panel.find", words, "What do you remember?", alpha, H_FIELD, *words ? H_FIELD_CLEAR : 0, "Clear");
}
