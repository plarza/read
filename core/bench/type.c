// What shaping takes, in microseconds of CPU over all cores and of waiting: bench/type <text.txt> <language> [r]. Each line of the file is a paragraph; r: they run from the right.
// Cold is the first time in the process, new the next size of type; warm: every word is known.
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "page/type_inside.h"

int32_t css_families(const ReadSheet *s, int32_t list, const AzaStr **out) { return (void)s, (void)list, (void)out, 0; }
int32_t css_faces(const ReadSheet *s, const CssFace **out) { return (void)s, (void)out, 0; }
bool read_epub_file(const ReadEpub *b, AzaStr path, size_t most, AzaBuf *out) { return (void)b, (void)path, (void)most, (void)out, false; }
int32_t read_chapter_styled(const ReadChapter *c, int32_t at) { return (void)c, (void)at, 0; }

static uint64_t cpu, wall;
static void begin(void) { cpu = clock_gettime_nsec_np(CLOCK_PROCESS_CPUTIME_ID), wall = clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }
static void end(const char *what) {
  uint64_t c = clock_gettime_nsec_np(CLOCK_PROCESS_CPUTIME_ID) - cpu, w = clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - wall;
  printf("%-28s cpu %8.0f  wait %8.0f\n", what, (double)c / 1e3, (double)w / 1e3);
}

int main(int argc, char **argv) {
  if (argc < 3) return 1;
  AzaBuf file = {0};
  if (!aza_read_file(&file, argv[1], NULL)) return 1;
  bool right = argc > 3;
  CFStringRef text = CFStringCreateWithBytes(NULL, (const UInt8 *)file.at, (CFIndex)file.length, kCFStringEncodingUTF8, false);
  int32_t n = (int32_t)CFStringGetLength(text), count = 0;
  uint16_t *units = malloc((size_t)n * 2 + 2);
  CFStringGetCharacters(text, CFRangeMake(0, n), units);
  units[n++] = '\n';
  ReadParagraph *paragraphs = calloc((size_t)n, sizeof *paragraphs);
  for (int32_t i = 0, from = 0; i < n; i++) if (units[i] == '\n') paragraphs[count++] = (ReadParagraph){.span = {from, i + 1}, .plain = true, .right_to_left = right}, from = i + 1;
  ReadStyled styled = {0};
  ReadLook look = {.face = FACE_NEW_YORK, .size = 18, .hyphens = true};
  strlcpy(look.language, argv[2], sizeof look.language);
  begin();
  ReadType *t = read_type(NULL, NULL, &look);
  end("a type");
  for (int size = 18; size < 22; size++) {
    ReadTextStyle style = {.size = (float)size, .family = -1, .link = -1};
    ReadChapter c = {.units = units, .length = n, .styles = &style, .style_count = 1, .styled = &styled, .styled_count = 1, .paragraphs = paragraphs, .paragraph_count = count};
    begin();
    const ReadPieces *p = read_pieces(t, &c);
    end(size == 18 ? "words, cold" : "words, new");
    begin();
    const ReadPieces *again = read_pieces(t, &c);
    end("words, warm");
    if (size == 18) printf("%d units, %d paragraphs, %d pieces\n", n, count, p->count);
    for (int turn = 0; turn < 2; turn++) {
      for (int down = 0; down < (right ? 1 : 2); down++) {
        AzaArena arena = {0};
        begin();
        for (int32_t k = 0; k < count; k++) read_shape(t, &c, (ReadSpan){paragraphs[k].span.from, paragraphs[k].span.to - 1}, right, down, 0, 0, NULL, &arena);
        end(down ? "all of it whole, vertical" : "all of it whole");
        aza_arena_free(&arena);
      }
    }
    if (size == 18) {
      uint8_t at[256];
      int32_t asked = 0, places = 0;
      begin();
      for (int32_t k = 0; k < p->count; k += 1, asked++) places += read_hyphens(t, units + p->pieces[k].start, p->pieces[k].length, read_word(t, p->pieces[k].word)->text, at, 256);
      end("hyphens of every word, cold");
      begin();
      for (int32_t k = 0; k < p->count; k += 1) places += read_hyphens(t, units + p->pieces[k].start, p->pieces[k].length, read_word(t, p->pieces[k].word)->text, at, 256);
      end("hyphens of every word, warm");
      printf("%d words, %d places\n", asked, places / 2);
      int32_t *may = malloc((size_t)n * sizeof *may), all = 0;
      begin();
      for (int32_t k = 0; k < count; k++) all += read_breaks(t, units + paragraphs[k].span.from, read_span_length(paragraphs[k].span) - 1, may, n);
      end("where lines may end");
      printf("%d places\n", all);
      free(may);
    }
    aza_snap_drop(p), aza_snap_drop(again);
  }
  aza_snap_drop(t);
  return 0;
}
