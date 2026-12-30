// How long someone takes over a page, from their own page turns: the middle of the last 32, so a page left open or one flicked past counts for
// nothing. It starts again when the text's size or shape changes what a page is.
#include "reader_inside.h"

#include "base/json.h"

enum { KEPT = 32, ENOUGH = 8 };
static const double LEAST = 4, MOST = 256;                      // seconds
static const char KEY[] = "pace";

static struct {
  double turns[KEPT];                                           // seconds, the latest last
  int32_t count;
  int32_t page;                                                 // the last one that came up, and when
  double at;
  bool counting, loaded;
} pace;

void read_pace_load(void) {
  pace.count = 0;
  pace.counting = false;
  pace.loaded = true;
  AzaBuf text = {0};
  AzaArena arena = {0};
  if (read_pref(KEY, &text)) {
    const AzaJson *all = aza_json_read(&arena, aza_all(&text), NULL);
    size_t skip = aza_json_is(all, AZA_LISTED) && all->count > KEPT ? all->count - KEPT : 0;
    AZA_EACH(it, aza_json_is(all, AZA_LISTED) ? all : NULL) {
      double seconds = aza_json_number(it, 0);
      if (skip) skip--;
      else if (seconds >= LEAST && seconds <= MOST) pace.turns[pace.count++] = seconds;
    }
  }
  aza_arena_free(&arena);
  aza_free(&text);
}

static void keep(void) {
  AzaBuf text = {0};
  AzaJsonOut out = {.buf = &text};
  aza_json_open_list(&out);
  for (int32_t k = 0; k < pace.count; k++) aza_json_put_double(&out, pace.turns[k]);
  aza_json_close_list(&out);
  read_pref_set(KEY, text.at);
  aza_free(&text);
}

// Only the page after the last one counts, after 4 seconds to 256 on that.
void read_pace_turned_at(int32_t page, double seconds) {
  if (!pace.loaded) read_pace_load();
  bool next = pace.counting && page == pace.page + 1;
  double took = seconds - pace.at;
  pace.page = page;
  pace.at = seconds;
  pace.counting = true;
  if (!next || took < LEAST || took > MOST) return;
  if (pace.count == KEPT) memmove(pace.turns, pace.turns + 1, sizeof *pace.turns * --pace.count);
  pace.turns[pace.count++] = took;
  keep();
}

void read_pace_turned(int32_t page) { read_pace_turned_at(page, (double)aza_ticks_ms() / 1000); }
void read_pace_rests(void) { pace.counting = false; }

void read_pace_reset(void) {
  pace.count = 0;
  pace.counting = false;
  pace.loaded = true;
  read_pref_set(KEY, NULL);
}

static int by_size(const void *a, const void *b) {
  double x = *(const double *)a, y = *(const double *)b;
  return (x > y) - (x < y);
}

int32_t read_pace_minutes(int32_t pages) {
  if (!pace.loaded) read_pace_load();
  if (pace.count < ENOUGH || pages <= 0) return -1;
  double all[KEPT];
  memcpy(all, pace.turns, sizeof *all * (size_t)pace.count);
  qsort(all, (size_t)pace.count, sizeof *all, by_size);
  double minutes = ceil(all[pace.count / 2] * pages / 60);
  return minutes < INT32_MAX ? (int32_t)minutes : INT32_MAX;
}
