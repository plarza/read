// What a new book says of itself, tidied, and the order on a shelf: against what Read 2.0 answered to the same (vectors/tidy.txt).
#include "library/library.h"
#include "tests/test.h"

static AzaBuf put_back(AzaStr s) {   // a line feed is a 2 in the file
  AzaBuf out = {0};
  aza_add(&out, s);
  for (size_t i = 0; i < out.length; i++) if (out.at[i] == 2) out.at[i] = '\n';
  aza_add_byte(&out, 0);
  out.length--;
  return out;
}
static int sign(int n) { return (n > 0) - (n < 0); }

static void as_before(void) {
  const char *path = getenv("TIDY") ? getenv("TIDY") : "tests/vectors/tidy.txt";
  AzaBuf all = {0};
  CHECK(aza_read_file(&all, path, NULL));
  AzaStr rest = aza_all(&all);
  for (AzaStr line; (line = aza_split(&rest, AZA_STR("\n"))).length;) {
    AzaStr kind = aza_split(&line, AZA_STR("\1")), first = aza_split(&line, AZA_STR("\1")), second = aza_split(&line, AZA_STR("\1"));
    AzaBuf a = put_back(first), b = put_back(second), want = put_back(line), got = {0};
    switch (kind.at[0]) {
      case 't': read_tidy_title(&got, aza_all(&a), aza_all(&b)); break;
      case 'a': {
        AzaStr names[16], left = aza_all(&a);
        int32_t count = 0;
        if (second.at[0] == '1') while (left.at) names[count++] = aza_split(&left, AZA_STR("\3"));
        read_tidy_authors(&got, names, count);
        break;
      }
      case 'l': if (!read_tidy_language(&got, aza_all(&a))) aza_add_text(&got, "-"); break;
      case 'c': aza_add_format(&got, "%d", sign(read_compare_titles(a.at, b.at))); break;
      default: aza_add_format(&got, "%d", sign(read_compare_authors(a.at, b.at)));
    }
    if (!aza_same(aza_all(&got), aza_all(&want))) fprintf(stderr, "%c \"%s\" \"%s\"\n", kind.at[0], a.at, b.at);
    CHECK_STR(aza_all(&got), want.at);
    aza_free(&a), aza_free(&b), aza_free(&want), aza_free(&got);
  }
  aza_free(&all);
}

static void by_name(void) {
  AzaBuf out = {0};
  read_tidy_authors(&out, (AzaStr[]){AZA_STR("Okonkwo, Ada")}, 1);
  CHECK_STR(aza_all(&out), "Ada Okonkwo");
  aza_clear(&out);
  read_tidy_authors(&out, (AzaStr[]){AZA_STR("Pearl, Judea; Mackenzie, Dana"), AZA_STR("Marcus Aurelius (Emperor of Rome)")}, 2);
  CHECK_STR(aza_all(&out), "Judea Pearl, Dana Mackenzie and Marcus Aurelius");
  aza_clear(&out);
  read_tidy_title(&out, AZA_STR("Tide Tables (Harbour Classics eBook)"), AZA_STR("tide"));
  CHECK_STR(aza_all(&out), "Tide Tables");
  aza_free(&out);
  CHECK(read_compare_titles("Book 9", "Book 10") < 0);
  CHECK(read_compare_titles("The Republic", "Sea") < 0);
  CHECK(read_compare_authors("Zoe Adams", "Ada Brown") < 0);
  CHECK_INT(read_compare_titles(NULL, ""), 0);
}

static int by_title(const void *a, const void *b) { return read_compare_titles(*(const char *const *)a, *(const char *const *)b); }
static void a_large_shelf(void) {
  enum { MANY = 4096 };
  static char titles[MANY][64];
  static const char *sorted[MANY];
  for (int i = 0; i < MANY; i++) snprintf(titles[i], 64, "%s%s %d", i % 3 ? "" : "The ", (const char *[]){"Émile", "sea", "Book", "Ångström", "ＡＢＣ", "ähre", "Zoo"}[i % 7], i * 31 % 512), sorted[i] = titles[i];
  qsort(sorted, MANY, sizeof *sorted, by_title);
  int wrong = 0;
  for (int i = 1; i < MANY; i++) wrong += read_compare_titles(sorted[i - 1], sorted[i]) > 0 || read_compare_titles(sorted[i], sorted[i - 1]) < 0;
  CHECK_INT(wrong, 0);
}

static void long_ones(void) {   // what a hostile book can say, in no more than its length
  AzaBuf s = {0}, out = {0};
  for (int i = 0; i < 1 << 18; i++) aza_add_text(&s, i % 3 ? "(" : "a;");
  uint64_t since = aza_ticks_ms();
  read_tidy_title(&out, aza_all(&s), AZA_STR("x"));
  aza_clear(&out);
  read_tidy_authors(&out, (AzaStr[]){aza_all(&s)}, 1);
  CHECK(aza_ticks_ms() - since < 8192);
  aza_free(&s), aza_free(&out);
}

int main(void) {
  RUN(as_before);
  RUN(by_name);
  RUN(a_large_shelf);
  RUN(long_ones);
  return DONE();
}
