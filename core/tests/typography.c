// How a book is set, as it is kept: vectors/typography.txt is what Read 2.0 makes of each text, and writes for it ("-": nothing, and so all is as it is at first). And the
// paper's colours, and the pace.
#include "reading/reader_inside.h"
#include "tests/test.h"
#include <CoreFoundation/CoreFoundation.h>

static AzaBuf file;

static void as_it_was_kept(void) {
  AzaError error = {0};
  CHECK(aza_read_file(&file, "tests/vectors/typography.txt", &error));
  AzaStr rest = aza_all(&file), line;
  ReadTypography first = read_typography(false);
  int count = 0;
  while ((line = aza_split(&rest, AZA_STR("\n"))).at) {
    if (!line.length) continue;
    AzaStr should = line, given = aza_split(&should, AZA_STR("\t"));
    char *text = aza_text(given), *want = aza_text(should);
    read_pref_set("typography", text);
    ReadTypography t = read_typography(false);
    if (strcmp(want, "-") == 0) CHECK(memcmp(&t, &first, sizeof t) == 0);
    else {
      AzaBuf out = {0};
      read_typography_keep(&t);
      CHECK(read_pref("typography", &out));
      CHECK_STR(aza_all(&out), want);
      aza_free(&out);
      ReadTypography again = read_typography(true);
      CHECK(memcmp(&t, &again, sizeof t) == 0);
    }
    free(text);
    free(want);
    count++;
  }
  CHECK(count > 128);
  aza_free(&file);
  read_pref_set("typography", NULL);
}

static void at_first(void) {
  ReadTypography mac = read_typography(false), phone = read_typography(true);
  CHECK(mac.size == 19 && mac.margin == 64 && phone.size == 18 && phone.margin == 26);
  CHECK(mac.leading == 1.5f && mac.width == 34 && !mac.scroll && mac.justify && mac.hyphens && mac.spread && mac.paper == READ_AUTO && mac.face == FACE_ORIGINAL);
}

static void colours(void) {
  static const struct { ReadPaperKind kind; bool dark; uint32_t page, ink, link; bool is; } ALL[] = {
      {READ_AUTO, false, 0xFFFFFF, 0x1D1D1F, 0x0A66C2, false}, {READ_AUTO, true, 0x000000, 0xC9C9CE, 0x6CB0FF, true},   {READ_WHITE, true, 0xFFFFFF, 0x1D1D1F, 0x0A66C2, false},
      {READ_SEPIA, true, 0xF6EEDC, 0x4A3B2A, 0x8A5A1F, false}, {READ_GREY, false, 0x3A3A3C, 0xE3E3E6, 0x7DB7FF, true}, {READ_BLACK, false, 0x000000, 0xC9C9CE, 0x6CB0FF, true}};
  for (size_t k = 0; k < sizeof ALL / sizeof *ALL; k++) {
    ReadPaper p = read_paper(ALL[k].kind, ALL[k].dark);
    CHECK(p.page == ALL[k].page && p.ink == ALL[k].ink && p.link == ALL[k].link && p.dark == ALL[k].is);
  }
  CHECK_STR(aza_str(read_paper_names[READ_AUTO]), "Auto");
  CHECK_STR(aza_str(read_paper_names[READ_BLACK]), "Black");
}

static void the_pace(void) {
  read_pace_reset();
  CHECK_INT(read_pace_minutes(12), -1);
  double now = 1000;
  read_pace_turned_at(0, now);
  for (int k = 1; k <= 7; k++) read_pace_turned_at(k, now += 30);
  CHECK_INT(read_pace_minutes(12), -1);                         // seven are too few
  read_pace_turned_at(8, now += 30);
  CHECK_INT(read_pace_minutes(12), 6);
  CHECK_INT(read_pace_minutes(0), -1);
  CHECK_INT(read_pace_minutes(1), 1);                           // rounded up
  for (int k = 9; k < 15; k++) read_pace_turned_at(k, now += 3);        // flicked past
  read_pace_turned_at(15, now += 257);                          // left open
  read_pace_turned_at(14, now += 60);                           // back
  read_pace_turned_at(20, now += 60);                           // a jump
  read_pace_rests();
  read_pace_turned_at(21, now += 60);                           // after something else
  CHECK_INT(read_pace_minutes(12), 6);
  for (int k = 22; k < 22 + 32; k++) read_pace_turned_at(k, now += 60);
  CHECK_INT(read_pace_minutes(12), 12);                         // the last 32 are all there is
  read_pace_load();                                             // and so they are when Read starts again
  CHECK_INT(read_pace_minutes(12), 12);
  CHECK_INT(read_pace_minutes(INT32_MAX), INT32_MAX);
  CFArrayRef kept = CFPreferencesCopyAppValue(CFSTR("pace"), CFSTR("network.aza.read.test-typography"));   // Read 2.0 looks for a list of numbers, and would begin again
  CHECK(kept && CFGetTypeID(kept) == CFArrayGetTypeID() && CFArrayGetCount(kept) == 32 && CFGetTypeID(CFArrayGetValueAtIndex(kept, 0)) == CFNumberGetTypeID());
  if (kept) CFRelease(kept);
  read_pref_set("pace", "[4,256.0,3,\"x\",10.5,10.5,10.5,10.5,10.5,10.5]");
  read_pace_load();
  CHECK_INT(read_pace_minutes(6), 2);
  read_pref_set("pace", "nonsense");
  read_pace_load();
  CHECK_INT(read_pace_minutes(6), -1);
  read_pace_reset();
  AzaBuf out = {0};
  CHECK(!read_pref("pace", &out));
  aza_free(&out);
}

int main(void) {
  read_prefs_apart("network.aza.read.test-typography");         // one name, so that runs leave one empty file and not many
  RUN(at_first);
  RUN(as_it_was_kept);
  RUN(colours);
  RUN(the_pace);
  read_pref_set("typography", NULL);
  return DONE();
}
