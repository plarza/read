// A search of the books: which have the words is known from what's in memory, those are looked through on all cores at once, and what isn't read yet is read for it.
#include "library_inside.h"
#include "base/unicode.h"

enum { A_BOOK = 12, IN_ONE = 512, HANDS = 8, FIRST_ROUND = 32, TELL_AFTER = 8, TELL_AGAIN = 64, UNITS_BEFORE = 60, UNITS_AFTER = 90 };

typedef struct { int32_t book, count; int64_t when; ReadHit *hits; } Group;

typedef struct Asked {
  ReadLibrary *l;
  uint64_t number;
  AzaCancel *cancel;
  const ReadShelves *in;
  char *book, *words;
  void (*found)(void *context, const ReadFound *f);
  void *context;
  Query query;
  int32_t *order;                                               // which books, the one read last first
  Group *groups;                                                // of each of them
  int32_t count, most;
} Asked;

struct Searching {
  ReadLibrary *l;
  os_unfair_lock lock;
  uint64_t number;
  AzaCancel *last;
  AzaPool *lane, *hands;
};

// ---- the words around a match

static size_t step_back(AzaStr text, size_t at, int32_t units) {
  while (at > 0 && units > 0) {
    size_t from = at - 1;
    while (from > 0 && ((uint8_t)text.at[from] & 0xc0) == 0x80 && at - from < 4) from--;
    units -= (uint8_t)text.at[from] >= 0xf0 ? 2 : 1;
    if (units >= 0) at = from;
  }
  return at;
}

static size_t step_on(AzaStr text, size_t at, int32_t units) {
  while (at < text.length && units > 0) {
    size_t to = at + 1;
    while (to < text.length && ((uint8_t)text.at[to] & 0xc0) == 0x80) to++;
    units -= (uint8_t)text.at[at] >= 0xf0 ? 2 : 1;
    if (units >= 0) at = to;
  }
  return at;
}

// One space where there were several, or a line's end; those at its ends are kept as one.
static AzaStr tidy(AzaArena *arena, const char *before, AzaStr s, const char *after) {
  char *out = aza_put(arena, s.length + 8);
  size_t length = strlen(before);
  memcpy(out, before, length);
  bool gap = false;
  while (s.length) {
    AzaStr from = s;
    uint32_t c = (uint8_t)*s.at;
    if (c < 0x80) s = aza_from(s, 1);
    else c = aza_take_char(&s);
    if (aza_is_space(c)) {
      gap = true;
      continue;
    }
    if (gap) out[length++] = ' ';
    gap = false;
    memcpy(out + length, from.at, from.length - s.length);
    length += from.length - s.length;
  }
  if (gap && !after[0]) out[length++] = ' ';
  size_t more = strlen(after);
  memcpy(out + length, after, more + 1);
  return (AzaStr){out, length + more};
}

static void put_around(AzaArena *arena, AzaStr text, size_t start, size_t end, ReadHit *hit) {
  size_t from = step_back(text, start, UNITS_BEFORE), to = step_on(text, end, UNITS_AFTER);
  const char *before = "", *after = "";
  // Whole words at both ends.
  const char *space = from ? memchr(text.at + from, ' ', start - from) : NULL;
  if (space) from = (size_t)(space - text.at) + 1, before = "…";
  if (to < text.length) {
    size_t at = to;
    while (at > end && text.at[at - 1] != ' ') at--;
    if (at > end) to = at - 1, after = "…";
  }
  hit->before = tidy(arena, before, (AzaStr){text.at + from, start - from}, "");
  hit->match = tidy(arena, "", (AzaStr){text.at + start, end - start}, "");
  hit->after = tidy(arena, "", (AzaStr){text.at + end, to - end}, after);
}

// ---- one book

static void look_through(const Asked *a, AzaArena *arena, const Words *w, Group *g) {
  if (!words_have(w, a->query.keys, a->query.count)) return;
  AZA_LIST(ReadHit) hits = {0};
  for (int32_t part = 0; part < words_parts(w) && (int32_t)hits.count < a->most && !aza_cancelled(a->cancel); part++) {
    AzaStr text = words_text(w, part);
    size_t at = 0, start, end, units = 0;
    while ((int32_t)hits.count < a->most && query_next(&a->query, text, at, &start, &end)) {
      ReadHit hit = {.book = g->book, .part = part};
      units += text_units((AzaStr){text.at + at, start - at});
      hit.span.from = (int32_t)units;
      units += text_units((AzaStr){text.at + start, end - start});
      hit.span.to = (int32_t)units;
      put_around(arena, text, start, end, &hit);
      AZA_PUSH(&hits, hit);
      at = end;
    }
  }
  g->hits = AZA_PUTS(arena, ReadHit, hits.count + 1);
  if (hits.count) memcpy(g->hits, hits.items, hits.count * sizeof *hits.items);
  g->count = (int32_t)hits.count;
  free(hits.items);
}

typedef struct { const Asked *a; _Atomic int32_t *next; int32_t end; _Atomic bool *missing; AzaArena arena; } Hand;

static void lend_a_hand(void *context) {
  Hand *h = context;
  const Asked *a = h->a;
  for (int32_t i; (i = atomic_fetch_add(h->next, 1)) < h->end && !aza_cancelled(a->cancel);) {
    const Words *w = index_words(a->l->index, a->in->books[a->order[i]].id, NULL);
    if (w) look_through(a, &h->arena, w, &a->groups[i]);
    else if (a->in->books[a->order[i]].here) atomic_store(&h->missing[i], true);
    aza_snap_drop(w);
  }
}

// ---- telling

static int most_first(const void *x, const void *y) {
  const Group *a = *(const Group *const *)x, *b = *(const Group *const *)y;
  if (a->count != b->count) return b->count - a->count;
  return a->when != b->when ? (a->when < b->when) - (a->when > b->when) : a->book - b->book;
}

static AzaStr copy(AzaArena *arena, AzaStr s) { return aza_put_str(arena, s); }

static void tell(const Asked *a, int32_t upto, bool all) {
  if (aza_cancelled(a->cancel)) return;
  const Group **some = AZA_ARRAY(const Group *, (size_t)upto + 1);
  int32_t count = 0, hits = 0;
  for (int32_t i = 0; i < upto; i++) if (a->groups[i].count) some[count++] = &a->groups[i], hits += a->groups[i].count;
  qsort(some, (size_t)count, sizeof *some, most_first);
  AzaArena *arena;
  ReadFound *f = aza_snap_with_arena(sizeof *f, &arena);
  aza_snap_also(f, aza_snap_hold(a->in));
  ReadHit *put = AZA_PUTS(arena, ReadHit, (size_t)hits + 1);
  *f = (ReadFound){.hits = put, .asked = a->number, .all = all, .in = a->in};
  for (int32_t i = 0; i < count; i++) {
    for (int32_t j = 0; j < some[i]->count; j++) {
      ReadHit hit = some[i]->hits[j];
      hit.before = copy(arena, hit.before);
      hit.match = copy(arena, hit.match);
      hit.after = copy(arena, hit.after);
      put[f->count++] = hit;
    }
  }
  free(some);
  a->found(a->context, f);
  aza_snap_drop(f);
}

// ---- a search

typedef struct { int64_t when; int32_t book; } Read;
static int last_read(const void *x, const void *y) {
  const Read *a = x, *b = y;
  return a->when != b->when ? (a->when < b->when) - (a->when > b->when) : a->book - b->book;
}

static void put_in_order(Asked *a) {
  Read *all = AZA_ARRAY(Read, (size_t)a->in->count + 1);
  for (int32_t i = 0; i < a->in->count; i++) {
    const ReadBook *b = &a->in->books[i];
    if (!a->book || !strcmp(b->id, a->book)) all[a->count++] = (Read){b->read ? b->read : b->added, i};
  }
  qsort(all, (size_t)a->count, sizeof *all, last_read);
  a->order = AZA_ARRAY(int32_t, (size_t)a->count + 1);
  a->groups = AZA_ARRAY(Group, (size_t)a->count + 1);
  for (int32_t i = 0; i < a->count; i++) a->order[i] = all[i].book, a->groups[i] = (Group){.book = all[i].book, .when = all[i].when};
  free(all);
}

static void search(void *context) {
  Asked *a = context;
  Searching *s = a->l->searching;
  uint64_t told = aza_ticks_ms();
  AzaArena rest = {0};
  Hand hands[HANDS] = {0};
  _Atomic int32_t next = 0;
  bool some = !aza_cancelled(a->cancel) && query_make(&a->query, aza_str(a->words));
  a->most = a->book ? IN_ONE : A_BOOK;
  if (some) put_in_order(a);
  _Atomic bool *missing = aza_alloc((size_t)a->count + 1);
  for (int32_t done = 0, round = FIRST_ROUND; done < a->count && !aza_cancelled(a->cancel); round *= 2) {
    int32_t end = a->count - done < round ? a->count : done + round, count = end - done < HANDS ? end - done : HANDS;
    AzaWork work[HANDS];
    void *contexts[HANDS];
    atomic_store(&next, done);
    for (int i = 0; i < count; i++) {
      hands[i].a = a, hands[i].next = &next, hands[i].end = end, hands[i].missing = missing;
      work[i] = lend_a_hand;
      contexts[i] = &hands[i];
    }
    aza_together(s->hands, work, contexts, (size_t)count);
    done = end;
    uint64_t now = aza_ticks_ms();
    if (done < a->count && now - told >= TELL_AFTER) tell(a, done, false), told = now;
  }
  // Books just added, whose words aren't known yet: they're read now.
  int32_t left = 0;
  for (int32_t i = 0; i < a->count; i++) left += atomic_load(&missing[i]);
  if (left && !aza_cancelled(a->cancel)) {
    tell(a, a->count, false);
    index_hurry(a->l->index, a->book, true);
    for (int32_t i = 0; i < a->count && !aza_cancelled(a->cancel); i++) {
      if (!atomic_load(&missing[i])) continue;
      const Words *w = index_words(a->l->index, a->in->books[a->order[i]].id, a->cancel);
      if (w) look_through(a, &rest, w, &a->groups[i]);
      aza_snap_drop(w);
      uint64_t now = aza_ticks_ms();
      if (a->groups[i].count && now - told >= TELL_AGAIN) tell(a, a->count, false), told = now;
    }
    index_hurry(a->l->index, NULL, false);
  }
  tell(a, a->count, true);
  for (int i = 0; i < HANDS; i++) aza_arena_free(&hands[i].arena);
  aza_arena_free(&rest);
  aza_snap_drop(a->in);
  aza_cancel_drop(a->cancel);
  free((void *)missing);
  free(a->order);
  free(a->groups);
  free(a->book);
  free(a->words);
  free(a);
}

uint64_t read_search(ReadLibrary *l, const char *book, const char *words, void (*found)(void *context, const ReadFound *f), void *context) {
  Searching *s = l->searching;
  Asked *a = AZA_NEW(Asked);
  a->l = l;
  a->in = read_library(l);
  a->book = aza_text(aza_str(book));
  a->words = aza_text(aza_str(words ? words : ""));
  a->found = found;
  a->context = context;
  a->cancel = aza_cancel_new(NULL);
  os_unfair_lock_lock(&s->lock);
  uint64_t number = a->number = ++s->number;
  AzaCancel *before = s->last;
  s->last = aza_cancel_hold(a->cancel);
  os_unfair_lock_unlock(&s->lock);
  aza_cancel(before);
  aza_cancel_drop(before);
  if (!aza_run(s->lane, search, a)) {
    aza_snap_drop(a->in);
    aza_cancel_drop(a->cancel);
    free(a->book);
    free(a->words);
    free(a);
  }
  return number;
}

Searching *searching_new(ReadLibrary *l) {
  Searching *s = AZA_NEW(Searching);
  s->l = l;
  s->lock = OS_UNFAIR_LOCK_INIT;
  s->lane = aza_pool_new("search", 2);
  s->hands = aza_pool_new("searching", HANDS - 1);
  return s;
}

void searching_stop(Searching *s) {
  os_unfair_lock_lock(&s->lock);
  AzaCancel *last = s->last;
  s->last = NULL;
  os_unfair_lock_unlock(&s->lock);
  aza_cancel(last);
  aza_cancel_drop(last);
  aza_pool_stop(s->lane);
  aza_pool_stop(s->hands);
}

void searching_free(Searching *s) {
  aza_pool_close(s->lane);
  aza_pool_close(s->hands);
  free(s);
}
