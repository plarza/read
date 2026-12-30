// Which books are shown, in which order, and how what is known of them is said. Everything is a number into one snapshot of the library; when the next one comes the lists
// go along, so that nothing is sorted from the beginning but once.
#include "shelf.h"
#include "base/unicode.h"
#include <dispatch/dispatch.h>
#include <time.h>

const ReadShelves *mine;
const char *const sort_names[SORTS] = {"Recently read", "Title", "Author", "Date added"};
static const char *const sort_keys[SORTS] = {"recent", "title", "author", "added"};
static Books sorted[SORTS];                                   // all of them; count 0: not yet
static uint32_t edition;                                      // of the snapshot
static Sort now_ = SORTS;                                     // SORTS: not read yet
static int32_t *went;                                         // where each book of the last snapshot is in this one, or -1
static int32_t went_n;
static char *folded;                                          // every title and author without case or accents, one after the other
static int32_t *folded_at;
static bool folded_is;
static bool arrived;                                          // an order that was made elsewhere is there

// ---- sorting

static _Thread_local const ReadBook *of;
static int64_t last_read(const ReadBook *b) { return b->read ? b->read : b->added; }
static int by_time(int64_t a, int64_t b, const ReadBook *p, const ReadBook *q) { return a != b ? (a < b) - (a > b) : strcmp(q->id, p->id); }
static int by_recent(const void *a, const void *b) {
  const ReadBook *p = of + *(const int32_t *)a, *q = of + *(const int32_t *)b;
  return by_time(last_read(p), last_read(q), p, q);
}
static int by_added(const void *a, const void *b) {
  const ReadBook *p = of + *(const int32_t *)a, *q = of + *(const int32_t *)b;
  return by_time(p->added, q->added, p, q);
}
static int by_title(const void *a, const void *b) {
  const ReadBook *p = of + *(const int32_t *)a, *q = of + *(const int32_t *)b;
  int k = read_compare_titles(p->title, q->title);
  return k ? k : strcmp(p->id, q->id);
}
static int by_author(const void *a, const void *b) {
  const ReadBook *p = of + *(const int32_t *)a, *q = of + *(const int32_t *)b;
  int k = read_compare_authors(p->author, q->author);
  return k ? k : by_title(a, b);
}
static int (*const compares[SORTS])(const void *, const void *) = {by_recent, by_title, by_author, by_added};

static void room_in(Books *b, int n) {
  if (n > b->room) b->at = aza_grow(b->at, aza_times((size_t)n, sizeof *b->at)), b->room = n;
}
static void sort_list(int32_t *at, int n, Sort s, const ReadShelves *in) {   // what is in order already costs no more than looking
  of = in->books;
  if (n > 1) mergesort(at, (size_t)n, sizeof *at, compares[s]);
}
// A name is slow to compare. A large library is put in order by its names on another thread, before anybody asks for it.
typedef struct { const ReadShelves *in; int32_t *at; uint32_t edition; Sort sort; } Sorting;
static bool sorting[SORTS];
static void sort_away(Sort s);
static void sort_done(void *context) {
  Sorting *j = context;
  sort_list(j->at, j->in->count, j->sort, j->in);
  az_lock();
  sorting[j->sort] = false;
  if (mine && j->edition == edition && !sorted[j->sort].count) {
    sorted[j->sort] = (Books){j->at, j->in->count, j->in->count}, j->at = NULL;
    if (now_ == j->sort) arrived = true, az_wake();
  }
  else if (mine && !sorted[j->sort].count) sort_away(j->sort);
  az_unlock();
  free(j->at);
  aza_snap_drop(j->in);
  free(j);
}
static void sort_away(Sort s) {
  if (sorting[s] || !mine->count) return;
  Sorting *j = AZA_NEW(Sorting);
  *j = (Sorting){aza_snap_hold(mine), aza_alloc_many((size_t)mine->count, sizeof(int32_t)), edition, s};
  for (int32_t i = 0; i < mine->count; i++) j->at[i] = i;
  sorting[s] = true;
  free(sorted[s].at);
  sorted[s] = (Books){};
  dispatch_async_f(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), j, sort_done);
}
static void fold_all(void);
static int by_letters(const void *a, const void *b) {
  const char *p = folded + folded_at[*(const int32_t *)a], *q = folded + folded_at[*(const int32_t *)b];
  if (now_ == BY_AUTHOR) p = strchr(p, '\n'), q = strchr(q, '\n');
  else p += strncmp(p, "the ", 4) ? 0 : 4, q += strncmp(q, "the ", 4) ? 0 : 4;
  int k = strcmp(p, q);
  return k ? k : strcmp(of[*(const int32_t *)a].id, of[*(const int32_t *)b].id);
}
enum { FEW = 256, MANY = 1024 };
static const Books *all_by(Sort s) {
  Books *b = sorted + s;
  if (b->count == mine->count) return b;
  if ((s == BY_TITLE || s == BY_AUTHOR) && mine->count > MANY) {   // by its letters alone for the first frames, which is nearly the same
    static Books rough;
    sort_away(s);
    fold_all();
    room_in(&rough, mine->count);
    for (int32_t i = 0; i < mine->count; i++) rough.at[i] = i;
    of = mine->books;
    mergesort(rough.at, (size_t)mine->count, sizeof *rough.at, by_letters);
    rough.count = mine->count;
    return &rough;
  }
  room_in(b, mine->count);
  for (int32_t i = 0; i < mine->count; i++) b->at[i] = i;
  sort_list(b->at, mine->count, s, mine);
  b->count = mine->count;
  return b;
}

Sort order_now(void) {
  if (now_ == SORTS) {
    AzaBuf key = {};
    now_ = BY_RECENT;
    if (read_pref("sort", &key))
      for (int i = 0; i < SORTS; i++)
        if (!strcmp(sort_keys[i], key.at ? key.at : "")) now_ = (Sort)i;
    aza_free(&key);
  }
  return now_;
}
void order_by(Sort s) {
  now_ = s;
  read_pref_set("sort", sort_keys[s]);
}

// ---- from one snapshot to the next

int order_place(int32_t was) { return was >= 0 && was < went_n ? went[was] : -1; }
void order_moved(Books *b) {
  int n = 0;
  for (int i = 0; i < b->count; i++) {
    int at = order_place(b->at[i]);
    if (at >= 0) b->at[n++] = at;
  }
  b->count = n;
}
bool order_look(void) {
  if (mine == shelves) {
    if (!arrived) return false;
    arrived = false;
    went_n = mine->count;
    went = aza_grow(went, aza_times((size_t)went_n + 1, sizeof *went));
    for (int32_t i = 0; i < went_n; i++) went[i] = i;
    return true;
  }
  arrived = false;
  const ReadShelves *was = mine;
  mine = aza_snap_hold(shelves);
  edition++;
  folded_is = false;
  went_n = was ? was->count : 0;
  went = aza_grow(went, aza_times((size_t)went_n + 1, sizeof *went));
  uint8_t *had = aza_alloc((size_t)mine->count + 1);          // 1: under another name now; 2: as it was
  for (int32_t i = 0, k = 0; i < went_n; i++) {               // both are in the order of their ids
    int way = 1;
    while (k < mine->count && (way = strcmp(mine->books[k].id, was->books[i].id)) < 0) k++;
    went[i] = k < mine->count && !way ? k : -1;
    if (went[i] >= 0) had[k] = strcmp(was->books[i].title, mine->books[k].title) || strcmp(was->books[i].author, mine->books[k].author) ? 1 : 2;
  }
  int others = 0;
  for (int32_t i = 0; i < mine->count; i++) others += had[i] != 2;
  for (int s = 0; s < SORTS; s++) {
    Books *b = sorted + s;
    if (!b->count) continue;
    order_moved(b);
    room_in(b, mine->count);
    bool names = s == BY_TITLE || s == BY_AUTHOR;
    int n = 0;
    for (int i = 0; names && i < b->count; i++)
      if (had[b->at[i]] == 2) b->at[n++] = b->at[i];
    if (names) b->count = n;
    of = mine->books;
    for (int32_t i = 0; i < mine->count; i++) {
      if (names ? had[i] == 2 : had[i] != 0) continue;
      int at = b->count;
      if (names && others <= FEW) READ_PARTITION(at, b->count, k, compares[s](b->at + k, &i) < 0);   // a few find their places; many are put in order together
      memmove(b->at + at + 1, b->at + at, (size_t)(b->count++ - at) * sizeof *b->at);
      b->at[at] = i;
    }
    if (!names || others > FEW) sort_list(b->at, b->count, (Sort)s, mine);
  }
  free(had);
  if (was) aza_snap_drop(was);
  for (int s = BY_TITLE; s <= BY_AUTHOR; s++)
    if (!sorted[s].count && mine->count > FEW && order_now() != (Sort)s) sort_away((Sort)s);
  return true;
}

// ---- which of them

bool order_in(const ReadBook *b, Filter f) {
  switch (f.which) {
  case ALL_BOOKS: return true;
  case READING: return b->started && !b->finished;
  case FINISHED: return b->finished;
  case ON_SHELF:
    for (int32_t i = 0; i < b->shelf_count; i++)
      if (!strcmp(mine->shelves[b->shelves[i]].id, f.shelf)) return true;
  }
  return false;
}
int order_current(void) {
  static uint32_t seen;
  static int best;
  if (seen == edition) return best;
  seen = edition, best = -1;
  for (int32_t i = 0; i < mine->count; i++) {
    const ReadBook *b = mine->books + i;
    if (b->started && !b->finished && (best < 0 || last_read(b) >= last_read(mine->books + best))) best = i;   // of two at the same moment the one that sorts first
  }
  return best;
}
// The book to go on with stands above, so the list by last read begins with the one after it. By title or author every book is where its name is looked for.
void order_of(Books *out, Filter f) {
  const Books *all = all_by(order_now());
  int skip = f.which == ALL_BOOKS && order_now() == BY_RECENT ? order_current() : -1;
  out->count = 0;
  room_in(out, all->count);
  for (int i = 0; i < all->count; i++)
    if (all->at[i] != skip && order_in(mine->books + all->at[i], f)) out->at[out->count++] = all->at[i];
}

Filter filter_of(int n) {
  Filter f = {.which = n < ON_SHELF ? (Which)n : ON_SHELF};
  if (n >= ON_SHELF && n - ON_SHELF < mine->shelf_count) az_copy_text(f.shelf, sizeof f.shelf, mine->shelves[n - ON_SHELF].id);
  return f;
}
int filter_number(Filter f) {
  if (f.which != ON_SHELF) return (int)f.which;
  for (int32_t i = 0; mine && i < mine->shelf_count; i++)
    if (!strcmp(mine->shelves[i].id, f.shelf)) return ON_SHELF + i;
  return -1;
}
int filter_count(int n) {
  if (n < 0) return 0;
  static uint32_t seen;
  static int reading, finished;
  if (seen != edition) {
    seen = edition, reading = finished = 0;
    for (int32_t i = 0; i < mine->count; i++) reading += order_in(mine->books + i, (Filter){READING, ""}), finished += mine->books[i].finished;
  }
  return n == READING ? reading : n == FINISHED ? finished : n == ALL_BOOKS ? mine->count : n - ON_SHELF < mine->shelf_count ? mine->shelves[n - ON_SHELF].count : 0;
}
int shelf_first(int n, int32_t out[SPINES]) {
  static uint32_t seen;
  static struct { int32_t at[SPINES]; int count; } *all;
  if (seen != edition) {
    seen = edition;
    all = aza_grow(all, aza_times((size_t)mine->shelf_count + 1, sizeof *all));
    memset(all, 0, (size_t)(mine->shelf_count + 1) * sizeof *all);
    for (int32_t i = 0; i < mine->count; i++)
      for (int32_t k = 0; k < mine->books[i].shelf_count; k++) {
        typeof(*all) *s = all + mine->books[i].shelves[k];
        if (s->count < SPINES) s->at[s->count++] = i;
      }
  }
  if (n < ON_SHELF || n - ON_SHELF >= mine->shelf_count) return 0;
  memcpy(out, all[n - ON_SHELF].at, sizeof all->at);
  return all[n - ON_SHELF].count;
}
const char *filter_name(int n) {
  static const char *const names[] = {"All books", "Reading", "Finished"};
  return n < 0 ? "" : n < ON_SHELF ? names[n] : n - ON_SHELF < mine->shelf_count ? mine->shelves[n - ON_SHELF].name : "";
}

// ---- finding them by name

static const char *plain(uint32_t c) {                        // letters of their own that people type as others
  switch (c) {
  case 0xdf: case 0x1e9e: return "ss";
  case 0xc6: case 0xe6: return "ae";
  case 0x152: case 0x153: return "oe";
  case 0xd8: case 0xf8: return "o";
  case 0x141: case 0x142: return "l";
  case 0x110: case 0x111: return "d";
  case 0x2018: case 0x2019: return "'";
  default: return NULL;
  }
}
static void fold(AzaBuf *out, const char *s) {                // é is e, É too
  for (; *s && (uint8_t)*s < 0x80; s++) aza_add_byte(out, (uint8_t)(*s >= 'A' && *s <= 'Z' ? *s + 32 : *s));
  AzaStr rest = aza_str(s);
  while (rest.length) {
    uint32_t c = aza_take_char(&rest), parts[18], low[3];
    const char *as = plain(c);
    size_t n = as ? 0 : aza_decompose(c, parts);
    if (as) aza_add_text(out, as);
    for (size_t i = 0; i < n; i++) {
      if (aza_is_mark(parts[i])) continue;
      size_t k = aza_lower(parts[i], low);
      for (size_t j = 0; j < k; j++) aza_add_char(out, low[j]);
    }
  }
}
static void fold_all(void) {
  if (folded_is) return;
  AzaBuf all = {};
  folded_at = aza_grow(folded_at, aza_times((size_t)mine->count + 1, sizeof *folded_at));
  for (int32_t i = 0; i < mine->count; i++) {
    folded_at[i] = (int32_t)all.length;
    fold(&all, mine->books[i].title);
    aza_add_byte(&all, '\n');
    fold(&all, mine->books[i].author);
    aza_add_byte(&all, 0);
  }
  free(folded);
  folded = all.at;
  folded_is = true;
}
static bool begins_word(const char *at, const char *from) { return at == from || !((uint8_t)at[-1] >= 0x80 || (at[-1] >= 'a' && at[-1] <= 'z') || (at[-1] >= '0' && at[-1] <= '9')); }
enum { RANKS = 4 };
static int rank(const char *in, const char *needle, char *const *words, int n) {   // -1: it isn't it. 0: the title begins so; 1: a word of it does; 2: one of the author's; 3: it is in there
  const char *author = strchr(in, '\n');
  if (!strncmp(in, needle, strlen(needle))) return 0;
  if (!strncmp(in, "the ", 4) && !strncmp(in + 4, needle, strlen(needle))) return 0;
  int worst = 0;
  for (int i = 0; i < n; i++) {
    int best = -1;
    for (const char *at = in; (at = strstr(at, words[i])); at++) {
      int k = !begins_word(at, in) ? 3 : at < author ? 1 : 2;
      if (best < 0 || k < best) best = k;
      if (best == 1) break;
    }
    if (best < 0) return -1;
    worst = best > worst ? best : worst;
  }
  return worst;
}
void order_find(Books *out, const char *text) {
  AzaBuf needle = {};
  fold(&needle, text);
  AzaStr trimmed = aza_trim(aza_all(&needle));
  char *words[16], all[1024];
  int n = 0;
  az_copy_text(all, sizeof all, trimmed.length ? trimmed.at : "");
  if (trimmed.length < sizeof all) all[trimmed.length] = 0;
  char whole[1024];
  memcpy(whole, all, sizeof whole);
  for (char *rest = all, *w; n < 16 && (w = strsep(&rest, " \n\t"));)
    if (*w) words[n++] = w;
  aza_free(&needle);
  out->count = 0;
  room_in(out, mine->count);
  if (!n) {
    const Books *last = all_by(BY_RECENT);
    memcpy(out->at, last->at, (size_t)last->count * sizeof *out->at);
    out->count = last->count;
    return;
  }
  fold_all();
  const Books *by = sorted[BY_TITLE].count == mine->count || mine->count <= 1024 ? all_by(BY_TITLE) : all_by(BY_RECENT);   // by their names, once those are in order
  static int8_t *ranks;
  static int ranks_room;
  if (mine->count > ranks_room) ranks = aza_grow(ranks, (size_t)mine->count), ranks_room = mine->count;
  for (int32_t i = 0; i < mine->count; i++) ranks[i] = (int8_t)rank(folded + folded_at[i], whole, words, n);
  for (int r = 0; r < RANKS; r++)
    for (int i = 0; i < by->count; i++)
      if (ranks[by->at[i]] == r) out->at[out->count++] = by->at[i];
}

void order_end(void) {
  for (int s = 0; s < SORTS; s++) free(sorted[s].at), sorted[s] = (Books){};
  free(went), free(folded), free(folded_at);
  went = folded_at = NULL, folded = NULL;
  went_n = 0;
  folded_is = arrived = false;
  now_ = SORTS;
  edition++;
  aza_snap_drop(mine);
  mine = NULL;
}

// ---- how things are said

const char *percent_of(const ReadBook *b) {
  double p = b->finished ? 1 : b->progress;
  int n = (int)lround(p * 100);
  if (b->started && n < 1) n = 1;
  return kept_format("%d%%", n < 0 ? 0 : n > 100 ? 100 : n);
}
const char *count_of(int64_t n, const char *one, const char *many) {
  char digits[32], out[48];
  snprintf(digits, sizeof digits, "%lld", (long long)n);
  int k = 0, all = (int)strlen(digits);
  for (int i = 0; i < all; i++) {                             // 6,000
    if (i && (all - i) % 3 == 0 && digits[i - 1] != '-') out[k++] = ',';
    out[k++] = digits[i];
  }
  out[k] = 0;
  return *one || *many ? kept_format("%s %s", out, n == 1 ? one : many) : kept(out);
}
static int days_between(time_t from, time_t until) {
  struct tm a, b;
  localtime_r(&from, &a), localtime_r(&until, &b);
  a.tm_hour = b.tm_hour = 12, a.tm_min = a.tm_sec = b.tm_min = b.tm_sec = 0;
  a.tm_isdst = b.tm_isdst = -1;
  return (int)lround(difftime(mktime(&b), mktime(&a)) / 86400);
}
const char *ago(int64_t ms) {
  int64_t now = aza_now_ms(), s = (now - ms) / 1000;
  if (s < 60) return "just now";
  int days = days_between((time_t)(ms / 1000), (time_t)(now / 1000));
  if (s < 3600) return count_of(s / 60, "minute ago", "minutes ago");
  if (days < 1 || s < 3600 * 6) return count_of(s / 3600, "hour ago", "hours ago");
  if (days == 1) return "yesterday";
  if (days < 7) return count_of(days, "day ago", "days ago");
  if (days < 14) return "last week";
  if (days < 31) return count_of(days / 7, "week ago", "weeks ago");
  if (days < 61) return "last month";
  if (days < 365) return count_of(days * 12 / 365, "month ago", "months ago");
  return days < 730 ? "last year" : count_of(days / 365, "year ago", "years ago");
}
const char *called(const ReadBook *b) { return *b->author ? kept_format("%s, %s", b->title, b->author) : kept(*b->title ? b->title : "Untitled"); }
AzValue reads_at(const ReadBook *b) {
  AzValue v = {.kind = AZ_BUTTON};
  snprintf(v.text, sizeof v.text, "%s%s", b->finished ? "Finished" : b->started ? percent_of(b) : "Not started", b->here ? "" : ", still to come");
  return v;
}
