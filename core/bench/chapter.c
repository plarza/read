// What a chapter costs to make: each book's own, markup already read, as Swift's Builder was timed (the thread's own time, the best of so many). `bench-chapter`, or `chapter
// <books> <name,…>`.
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "page/set.h"

static double now(void) { return (double)clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID) / 1e6; }
static int by_size(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return (x > y) - (x < y); }

static void book(const char *folder, AzaStr name) {
  char path[1024];
  snprintf(path, sizeof path, "%s/%.*s.epub", folder, AZA_ARG(name));
  AzaError error = {0};
  const ReadEpub *e = read_epub(path, &error);
  if (!e) { printf("%.*s: %s\n", AZA_ARG(name), error.message); return; }
  const ReadSource *s = read_source(e, 1);
  ReadLook look;
  memset(&look, 0, sizeof look);
  look.size = 18; look.leading = 1.5f; look.justify = look.hyphens = true;
  memcpy(look.language, "en", 3);
  double *took = AZA_ARRAY(double, (size_t)e->part_count), all = 0;
  int64_t units = 0;
  for (int32_t k = 0; k < e->part_count; k++) {
    const ReadChapter *c = read_source_chapter(s, k, &look);
    if (!c) continue;
    units += c->length;
    aza_snap_drop(c);
    took[k] = 1e9;
    for (int32_t run = 0; run < 16; run++) {
      double from = now();
      c = read_source_chapter(s, k, &look);
      double is = now() - from;
      aza_snap_drop(c);
      if (is < took[k]) took[k] = is;
    }
    all += took[k];
  }
  double middle = took[e->part_count / 2];
  qsort(took, (size_t)e->part_count, sizeof *took, by_size);
  printf("%-10.*s %5d chapters %9lld units  the middle one %8.3f ms, the longest %8.3f, all %8.3f, %5.2f ns a unit\n", AZA_ARG(name), e->part_count, units, middle,
      took[e->part_count - 1], all, all * 1e6 / (double)(units ? units : 1));
  free(took);
  aza_snap_drop(s);
  aza_snap_drop(e);
}

int main(int count, char **arguments) {
  const char *folder = count > 1 ? arguments[1] : "../.build/books";
  for (AzaStr rest = aza_str(count > 2 ? arguments[2] : "novel,css,german,arabic,hebrew,japanese,broken,mixed,many,pictures,long,onefile"); rest.length;) book(folder,
      aza_split(&rest, AZA_STR(",")));
  return 0;
}
