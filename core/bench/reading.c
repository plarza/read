// How long reading takes, without a screen: a book opened from nothing, and one made ready before; a page turned, with the place kept; another size of type; the slider.
// bench/reading.c's program <book.epub or .pdf> …
#include "reading/reader.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

extern void (*malloc_logger)(uint32_t type, uintptr_t zone, uintptr_t a, uintptr_t b, uintptr_t result, uint32_t skip);
static _Atomic uint64_t asked;
static _Atomic(pthread_t) counting;                          // the thread that is counted
static void count_one(uint32_t type, uintptr_t zone, uintptr_t a, uintptr_t b, uintptr_t result, uint32_t skip) {
  (void)zone, (void)a, (void)b, (void)result, (void)skip;
  if (type & 2 && counting == pthread_self()) asked++;                            // an allocation, on this thread
}

static double now(void) { return (double)clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID) / 1000; }   // microseconds of this thread's work: the machine is never quiet
static int by_size(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return (x > y) - (x < y); }
static void say(const char *what, double *all, int count) {
  qsort(all, (size_t)count, sizeof *all, by_size);
  printf("  %-28s middle %9.1f us   99 of 100 %9.1f us   most %9.1f us   (%d)\n", what, all[count / 2], all[count * 99 / 100], all[count - 1], count);
}

static char added[80];
static _Atomic bool there;
static void done(void *context, const char *id, const AzaError *error) {
  (void)context;
  if (error) fprintf(stderr, "%s\n", error->message);
  else strlcpy(added, id, sizeof added);
  there = true;
}

int main(int count, char **words) {
  enum { TIMES = 1 << 9 };
  char folder[64];
  snprintf(folder, sizeof folder, "/tmp/read-bench-%d", getpid());
  aza_make_folders(folder, NULL);
  read_prefs_apart(folder + 5);
  ReadLibrary *l = read_library_open(&(ReadLibraryOptions){.folder = folder, .caches = folder, .testing = true});
  ReadTypography t = read_typography(true);
  static double all[TIMES];
  for (int k = 1; k < count; k++) {
    there = false;
    added[0] = 0;
    read_add(l, words[k], done, NULL);
    while (!there) aza_sleep(NULL, 1);
    if (!added[0]) continue;
    printf("%s\n", strrchr(words[k], '/') ? strrchr(words[k], '/') + 1 : words[k]);
    AzaError error = {0};
    double since = now();
    ReadReader *r = read_open(l, added, &t, false, 390, 760, (ReadHost){0}, &error);
    if (!r) {
      printf("  %s\n", error.message);
      continue;
    }
    printf("  opened from nothing          %9.1f us\n", now() - since);
    read_go(r, 0.4);
    aza_sleep(NULL, 2048);                                      // the rest of it is laid out behind
    ReadNow was = read_now(r);
    for (int i = 0; i < 4; i++) read_turn(r, 1);
    asked = 0;
    malloc_logger = count_one;
    counting = pthread_self();
    for (int i = 0; i < TIMES; i++) {
      since = now();
      read_turn(r, i / 32 % 2 ? -1 : 1);
      all[i] = now() - since;
    }
    counting = NULL;
    malloc_logger = NULL;
    say("a page turned", all, TIMES);
    printf("  %.1f allocations a page\n", (double)asked / (double)TIMES);
    for (int i = 0; i < TIMES; i++) {
      since = now();
      read_scrub(r, (double)i / (double)TIMES);
      all[i] = now() - since;
    }
    say("the slider", all, TIMES);
    read_scrubbed(r, was.progress);
    for (int i = 0; i < 24; i++) {
      t.size = 13 + (float)i;
      since = now();
      read_restyle(r, &t, false);
      all[i] = now() - since;
    }
    say("another size of type", all, 24);
    t.size = 18;
    read_restyle(r, &t, false);
    since = now();
    read_close(r);
    printf("  closed                       %9.1f us\n", now() - since);
    since = now();
    r = read_open(l, added, &t, false, 390, 760, (ReadHost){0}, NULL);
    printf("  opened, closed before        %9.1f us\n", now() - since);
    read_close(r);
    read_ready_forget();
    const ReadShelves *s = read_library(l);
    since = now();
    read_ready(l, read_book(s, added), &t, 390, 760);
    printf("  a finger comes down          %9.1f us\n", now() - since);
    aza_sleep(NULL, 512);
    since = now();
    r = read_open(l, added, &t, false, 390, 760, (ReadHost){0}, NULL);
    printf("  opened, made ready before    %9.1f us\n", now() - since);
    read_close(r);
    aza_snap_drop(s);
  }
  read_ready_forget();
  read_library_close(l);
  aza_remove_tree(folder);
  return 0;
}
