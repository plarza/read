// What setting and drawing take, by steps, in milliseconds of CPU and of waiting: bench/set <book.epub> [chapter] [runs]. And how long a book opened cold keeps one waiting for its page.
#include <stdio.h>
#include <stdlib.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>

#include "page/set_inside.h"

static double cpu(void) {
  struct rusage u;
  getrusage(RUSAGE_SELF, &u);
  return (double)(u.ru_utime.tv_sec + u.ru_stime.tv_sec) * 1000 + (double)(u.ru_utime.tv_usec + u.ru_stime.tv_usec) / 1000;
}
static double wall(void) { return (double)clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1e6; }
static int rising(const void *a, const void *b) { return (*(const double *)a > *(const double *)b) - (*(const double *)a < *(const double *)b); }

enum { RUNS = 32, STEPS = 16 };
static struct { const char *name; double cpu[RUNS], wall[RUNS]; int runs; } steps[STEPS];
static double c0, w0;
static void begin(void) {
  c0 = cpu();
  w0 = wall();
}
static void end(const char *name) {
  double c = cpu() - c0, w = wall() - w0;
  int k = 0;
  while (steps[k].name && strcmp(steps[k].name, name)) k++;
  steps[k].name = name;
  steps[k].cpu[steps[k].runs] = c;
  steps[k].wall[steps[k].runs++] = w;
}

static int32_t seen;
static void glyphs(void *context, const void *font, const ReadGlyph *g, int32_t n, float x, float y, float stretch, bool turned, uint32_t color) {
  (void)context, (void)font, (void)g, (void)x, (void)y, (void)stretch, (void)turned, (void)color;
  seen += n;
}
static void box(void *context, ReadBox r, float radius, uint32_t color, float alpha) { (void)context, (void)r, (void)radius, (void)color, (void)alpha; }
static void picture(void *context, const ReadPicture *p, ReadBox r, float dim) { (void)context, (void)p, (void)r, (void)dim; }

int main(int argc, char **argv) {
  if (argc < 2) return 1;
  static const ReadPaper paper = {0xFFFFFF, 0x1D1D1F, 0x0A66C2, false};
  int runs = argc > 3 ? atoi(argv[3]) : 5;
  int32_t lines_all = 0, pages_all = 0, units = 0;
  uint8_t *pixels = aza_alloc(1206 * 2220 * 4);
  for (int run = 0; run < runs && run < RUNS; run++) {
    AzaError error = {0};
    begin();
    const ReadEpub *book = read_epub(argv[1], &error);
    end("open");
    if (!book) return fprintf(stderr, "%s\n", error.message), 1;
    ReadLook look = {.size = 18, .leading = 1.5f, .justify = true, .hyphens = true};
    snprintf(look.language, sizeof look.language, "%.*s", book->language.length >= 2 ? 2 : 0, book->language.length ? book->language.at : "");
    if (!look.language[0]) memcpy(look.language, "en", 3);
    int32_t part = argc > 2 && atoi(argv[2]) >= 0 ? atoi(argv[2]) : book->part_count / 2;
    const ReadSource *source = read_source(book, 1);
    begin();
    const ReadChapter *c = read_source_chapter(source, part, &look);
    end("text");
    begin();
    ReadType *t = set_type(source, &look);
    end("fonts");
    begin();
    aza_snap_drop(read_pieces(t, c));
    end("words, cold");
    begin();
    aza_snap_drop(read_pieces(t, c));
    end("words again");
    ReadGeometry g = read_geometry(402, 740, 26, 18, true, true, READ_MEASURE);
    begin();
    const ReadSetting *s = read_set(t, c, &g, false);
    end("lines, hyphens asked");
    begin();
    aza_snap_drop(read_set(t, c, &g, false));
    end("lines again");
    const ReadLine *lines;
    const ReadPage *pages;
    lines_all = read_setting_lines(s, &lines);
    pages_all = read_setting_pages(s, &pages);
    units = c->length;
    const ReadLeaf *l = read_setting_leaf(s, pages_all / 2);
    ReadPainter to = {NULL, glyphs, box, picture, NULL};
    begin();
    l->way->draw(l, &to, &paper, (ReadBox){0, 0, l->w, l->h}, NULL, 0);
    end("page's lines made");
    begin();
    for (int k = 0; k < 64; k++) l->way->draw(l, &to, &paper, (ReadBox){0, 0, l->w, l->h}, NULL, 0);
    end("page told 64 times");
    begin();
    read_leaf_pixels(l, &paper, NULL, 0, 3, pixels, 1206, 2220, 1206 * 4);
    end("onto pixels");
    begin();
    read_leaf_pixels(l, &paper, NULL, 0, 3, pixels, 1206, 2220, 1206 * 4);
    end("onto pixels again");
    aza_snap_drop(l);
    begin();
    look.size = 20;
    const ReadChapter *c2 = read_source_chapter(source, part, &look);
    ReadType *t2 = set_type(source, &look);
    aza_snap_drop(read_set(t2, c2, &g, false));
    end("larger, all of it");
    aza_snap_drop(t2);
    aza_snap_drop(c2);
    aza_snap_drop(s);
    aza_snap_drop(t);
    aza_snap_drop(c);
    aza_snap_drop(source);
    aza_snap_drop(book);

    // As a reader opens it: the file, the page, and then all the rest.
    look.size = 18;
    begin();
    book = read_epub(argv[1], &error);
    source = read_source(book, 1);
    const ReadEdition *e = read_edition(source, &look, &g, false, NULL);
    s = read_edition_at(e, part, units / 2);
    l = read_setting_leaf(s, read_setting_page(s, units / 2));
    l->way->draw(l, &to, &paper, (ReadBox){0, 0, l->w, l->h}, NULL, 0);
    end("cold to the page");
    read_edition_near(e, part);
    int32_t count = book->part_count;
    for (int32_t k = 0; k < count; k++) {
      const ReadSetting *one = read_edition_ready(e, k);
      if (!one) {
        usleep(200);
        k--;
      }
      aza_snap_drop(one);
    }
    end("cold to the whole book");
    aza_snap_drop(l);
    aza_snap_drop(s);
    aza_snap_drop(e);
    aza_snap_drop(source);
    aza_snap_drop(book);
  }
  printf("%s: %d units, %d lines, %d pages, %d glyphs seen\n", argv[1], units, lines_all, pages_all, seen);
  for (int k = 0; steps[k].name; k++) {
    qsort(steps[k].cpu, (size_t)steps[k].runs, sizeof(double), rising);
    qsort(steps[k].wall, (size_t)steps[k].runs, sizeof(double), rising);
    printf("  %-24s cpu %8.3f  wait %8.3f\n", steps[k].name, steps[k].cpu[steps[k].runs / 2], steps[k].wall[steps[k].runs / 2]);
  }
  free(pixels);
  return 0;
}
