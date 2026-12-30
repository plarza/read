// THE PROTOTYPE'S: what is understood here was written down by hand (next/remember.py), so that it can be felt what it is like to ask a book. What finds it is still to come.
#include "remember.h"
#include <ctype.h>

static const Moment moments[] = {
#include "../next/remember.inc"
};
enum { MANY = sizeof moments / sizeof *moments, WORDS = 32 };

typedef struct { char at[WORDS][24]; int n; bool open; } Said;
static bool small(const char *w) {
  static const char *const all[] = {"the", "a", "an", "bit", "part", "scene", "where", "when", "that", "and", "of", "to", "in", "on", "is", "his", "her", "he", "she", "it", "they", "with", "for", "at", "by", "from", "their", "was", "who",
                                    "i", "one", "guy", "man", "girl", "chapter", "book", "remember", "them", "him", "gets", "get", "how", "about", "what", "be", "as", "all", "so", "then", "its", "chapter", "find", "me", "moment", "there"};
  for (size_t i = 0; i < sizeof all / sizeof *all; i++)
    if (!strcmp(w, all[i])) return true;
  return false;
}
static void stem(char *w) {                                    // walks, walked and walking are one
  static const char *const ends[] = {"ing", "ied", "ies", "ed", "es", "s", "e", "y"};
  size_t n = strlen(w);
  for (size_t i = 0; i < sizeof ends / sizeof *ends; i++) {
    size_t k = strlen(ends[i]);
    if (n >= k + 3 && !strcmp(w + n - k, ends[i])) { w[n - k] = 0; break; }
  }
}
static Said said_in(const char *s) {
  Said to = {};
  while (*s && to.n < WORDS) {
    char w[24];
    size_t n = 0;
    while (*s && !isalpha((uint8_t)*s)) s++;
    for (; *s && (isalpha((uint8_t)*s) || *s == '\'' || (uint8_t)*s >= 0x80); s++)
      if (isalpha((uint8_t)*s) && n < sizeof w - 1) w[n++] = (char)tolower((uint8_t)*s);
    w[n] = 0;
    if (!n || small(w)) continue;
    to.open = !*s;                                             // still being written
    if (!to.open) stem(w);
    strcpy(to.at[to.n++], w);
  }
  return to;
}
int remember(const char *text, const char *book, const Moment **out, int most) {
  static Said known[MANY];
  static float rare[MANY][WORDS];
  static bool ready;
  if (!ready) {
    for (int i = 0; i < MANY; i++) {
      char all[1024];
      snprintf(all, sizeof all, "%s.", moments[i].words);
      known[i] = said_in(all);
    }
    for (int i = 0; i < MANY; i++)
      for (int k = 0; k < known[i].n; k++) {
        int in = 0;
        for (int j = 0; j < MANY; j++)
          for (int m = 0; m < known[j].n; m++)
            if (!strcmp(known[i].at[k], known[j].at[m])) { in++; break; }
        rare[i][k] = logf(1 + (float)MANY / (float)in);
      }
    ready = true;
  }
  Said q = said_in(text);
  if (q.n < 2) return 0;
  float best[8] = {};
  int n = 0;
  if (most > 8) most = 8;
  for (int i = 0; i < MANY; i++) {
    if (book && strcmp(book, moments[i].book)) continue;
    float sum = 0;
    int met = 0;
    for (int w = 0; w < q.n; w++)
      for (int k = 0; k < known[i].n; k++) {
        size_t len = strlen(q.at[w]);
        bool last = q.open && w == q.n - 1;
        char whole[24];
        strcpy(whole, q.at[w]);
        if (last) stem(whole);
        if (strcmp(whole, known[i].at[k]) && !(last && len >= 3 && !strncmp(q.at[w], known[i].at[k], len))) continue;
        sum += rare[i][k], met++;
        break;
      }
    if (met < 2 || met * 5 < q.n * 2) continue;
    float is = sum * (float)met / (float)q.n;
    int at = n < most ? n++ : most;
    while (at > 0 && best[at - 1] < is) {
      if (at < most) best[at] = best[at - 1], out[at] = out[at - 1];
      at--;
    }
    if (at < most) best[at] = is, out[at] = moments + i;
  }
  while (n > 1 && best[n - 1] < best[0] * .55f) n--;            // the others only where they are nearly as likely
  return n;
}

float moment_draw(const Moment *m, const char *over, Rect r, int what, int n, bool chosen, float alpha, bool draw) {
  float x = r.x + 20, w = r.w - 40, top = over ? 38 : 18;
  Written how = {.face = FACE_NEW_YORK, .size = on.wide ? 17 : 18, .step = on.wide ? 25 : 27, .lines = 8, .color = fade(role(INK), alpha)};
  float high = written(x, 0, w, m->passage, &how, false);
  if (!draw) return top + high + 20;
  Rect all = {r.x, r.y, r.w, top + high + 20};
  float small = 3 * az_sprung(what, n);
  all = (Rect){all.x + small, all.y + small, all.w - 2 * small, all.h - 2 * small};
  az_fill(all, 24, fade(role(CARD), alpha));
  az_ground(all, 24, what, n, chosen, alpha);
  if (over) {
    TextStyle t = within(type(13.5f, 600, QUIET), w);
    t.color.a *= alpha;
    az_text(x, r.y + 27, over, t);
  }
  written(x, r.y + top, w, m->passage, &how, true);
  if (alpha > .5f) az_hot(all, what, n, kept(m->passage));
  return top + high + 20;
}

// ---- going there

typedef struct { char book[128]; } Going;
static const ReadBook *book_of_it(const Moment *m) {
  for (int32_t i = 0; shelves && i < shelves->count; i++)
    if (!strcmp(shelves->books[i].title, m->book)) return shelves->books + i;
  return NULL;
}
bool moment_here(const Moment *m) { return book_of_it(m) != NULL; }
static void there(void *context, const ReadFound *f) {
  Going *g = context;
  az_lock();
  if (*g->book && f->count) {
    ReadHit h = f->hits[0];
    if (reader_is_open() && reading() && !strcmp(read_open_id(reading()), g->book)) {
      panel_close();
      reader_controls(false);
      read_mark_return(reading());
      read_go_hit(reading(), h.part, h.span);
    } else reader_open(g->book, NULL, h.part, h.span);
    *g->book = 0;
    az_wake();
  }
  az_unlock();
}
void moment_go(const Moment *m) {
  static Going going;
  const ReadBook *b = book_of_it(m);
  if (!b) return az_felt(AZ_NO);
  az_type_end();
  az_felt(AZ_TICK);
  az_copy_text(going.book, sizeof going.book, b->id);
  read_search(library, b->id, m->lead, there, &going);
}
