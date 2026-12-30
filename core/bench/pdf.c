// A PDF from its file to its first page, and what comes after: `make bench-pdf`, or with another file as its argument. What PDFKit takes for the same: tests/pdf_oracle.m, `time`.
#include "pdf/pdf_inside.h"
#include <mach/mach.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static double megabytes(void) {
  task_vm_info_data_t info; mach_msg_type_number_t n = TASK_VM_INFO_COUNT;
  task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&info, &n);
  return (double)info.phys_footprint / (1 << 20);
}
static double cpu(void) { return (double)clock_gettime_nsec_np(CLOCK_PROCESS_CPUTIME_ID) / 1e6; }
static double wall(void) { return (double)clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1e6; }

int main(int count, char **words) {
  const char *path = count > 1 ? words[1] : "../.build/books/large.pdf";
  uint8_t *pixels = aza_alloc_many(1224 * 1584, 4); AzaError error = {0};
  double a = cpu(), b = wall();
  const ReadPdf *p = read_pdf(path, &error);
  if (!p) return fprintf(stderr, "%s\n", error.message), 1;
  double open = cpu() - a;
  const ReadLeaf *l = read_pdf_leaf(p, 0, 612, 792);
  read_pdf_draw(l, (ReadBox){0, 0, 1, 1}, pixels, 1224, 1584, 1224 * 4, NULL);
  aza_snap_drop(l);
  printf("Read: the first page %.1f ms of CPU, %.1f waited (open %.1f)\n", cpu() - a, wall() - b, open);
  int32_t pages = read_pdf_pages(p), n = pages < 256 ? pages : 256, length; int64_t units = 0;
  a = cpu();
  for (int32_t k = 1; k <= 32 && k < pages; k++) {
    l = read_pdf_leaf(p, k, 612, 792); read_pdf_draw(l, (ReadBox){0, 0, 1, 1}, pixels, 1224, 1584, 1224 * 4, NULL);
    aza_snap_drop(l);
  }
  printf("  a page more %.2f\n", (cpu() - a) / 32);
  a = cpu();
  for (int32_t k = 0; k < n; k++) { read_pdf_text(p, k, &length); units += length; }
  printf("  a page's text and where it is %.3f (%lld units a page)\n", (cpu() - a) / n, units / n);
  const ReadOutline *lines;
  a = cpu();
  int32_t outline = read_pdf_outline(p, &lines);
  printf("  the outline %.2f (%d lines)\n", cpu() - a, outline);
  a = cpu();
  for (int32_t k = 0; k < 64; k++) { l = read_pdf_leaf(p, k % pages, 612, 792); aza_snap_drop(l); }
  printf("  a leaf %.4f\n", (cpu() - a) / 64);
  printf("  memory %.0f MB\n", megabytes());
  aza_snap_drop(p);
  free(pixels);
  return 0;
}
