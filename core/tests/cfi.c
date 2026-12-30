// Places, to the letter as every version of Read has written them.
#include "../book/cfi.h"
#include "tests/test.h"

static const char PAGE[] = "<html><head><title>t</title></head><body id=\"b[1]\"><p>one<!-- c --> two<em id=\"e\">three</em><i/></p>\n<p id=\"p,2\">four<br/>five</p><div/></body></html>";

typedef struct { ReadNames *names; const ReadMarkup *m; } Page;
static Page page(void) { Page p = {.names = read_names_new()}; p.m = read_markup(aza_str(PAGE), p.names, false); return p; }
static void page_end(Page *p) { aza_snap_drop(p->m), aza_snap_drop(p->names); }

static int32_t text_in(const ReadMarkup *m, int32_t n, int32_t which) {   // the `which`th text right in it
  for (int32_t k = m->nodes[n].first; k >= 0; k = m->nodes[k].next) if (!read_is_element(m, k) && !which--) return k;
  return -1;
}

static void writes(void) {
  Page p = page();
  const ReadMarkup *m = p.m;
  int32_t first = read_first(m, 0, "p"), second = read_after(m, 0, first, "p"), em = read_first(m, 0, "em"), body = read_first(m, 0, "body");
  struct { ReadPosition at; const char *is; } CASES[] = {
    {{READ_IN_TEXT, text_in(m, first, 0), 5}, "epubcfi(/6/14!/4[b^[1^]]/2/1:5)"},
    {{READ_IN_TEXT, text_in(m, em, 0), 0}, "epubcfi(/6/14!/4[b^[1^]]/2/2[e]/1:0)"},
    {{READ_BEFORE, em, 0}, "epubcfi(/6/14!/4[b^[1^]]/2/2[e])"},
    {{READ_IN_TEXT, text_in(m, second, 1), 4}, "epubcfi(/6/14!/4[b^[1^]]/4[p^,2]/3:4)"},
    {{READ_AT_END, second, 0}, "epubcfi(/6/14!/4[b^[1^]]/4[p^,2]/3:4)"},
    {{READ_AT_END, first, 0}, "epubcfi(/6/14!/4[b^[1^]]/2)"},
    {{READ_BEFORE, 0, 0}, "epubcfi(/6/14!)"},
    {{READ_AT_END, body, 0}, "epubcfi(/6/14!/4[b^[1^]])"},
  };
  AzaBuf out = {0};
  for (size_t k = 0; k < sizeof CASES / sizeof *CASES; k++) {
    aza_clear(&out);
    read_cfi_point(&out, 6, CASES[k].at, m);
    CHECK_STR(aza_all(&out), CASES[k].is);
  }
  static const struct { int from, to; const char *is; } RANGES[] = {
    {0, 1, "epubcfi(/6/14!/4[b^[1^]]/2,/1:5,/2[e]/1:0)"},
    {0, 0, "epubcfi(/6/14!/4[b^[1^]]/2/1,:5,:5)"},
    {0, 3, "epubcfi(/6/14!/4[b^[1^]],/2/1:5,/4[p^,2]/3:4)"},
    {2, 1, "epubcfi(/6/14!/4[b^[1^]]/2/2[e],,/1:0)"},
    {6, 0, "epubcfi(/6/14!,,/4[b^[1^]]/2/1:5)"},
  };
  for (size_t k = 0; k < sizeof RANGES / sizeof *RANGES; k++) {
    aza_clear(&out);
    read_cfi_range(&out, 6, CASES[RANGES[k].from].at, CASES[RANGES[k].to].at, m);
    CHECK_STR(aza_all(&out), RANGES[k].is);
    // And back.
    AzaArena arena = {0};
    ReadCfi c;
    CHECK(read_cfi(&arena, aza_all(&out), &c) && c.part == 6 && c.end);
    ReadPosition from = read_cfi_resolve(c.start, c.start_count, m), to = read_cfi_resolve(c.end, c.end_count, m), a = CASES[RANGES[k].from].at, b = CASES[RANGES[k].to].at;
    CHECK(from.how == a.how && from.node == a.node && from.at == a.at && to.how == b.how && to.node == b.node && to.at == b.at);
    aza_arena_free(&arena);
  }
  aza_free(&out), page_end(&p);
}

// As ` part steps | steps`, each step with its offset if it has one.
static const char *taken(const char *text) {
  static char out[512];
  AzaArena arena = {0};
  ReadCfi c;
  if (!read_cfi(&arena, aza_str(text), &c)) return "no";
  size_t n = (size_t)snprintf(out, sizeof out, "%d", c.part);
  for (int turn = 0; turn < (c.end ? 2 : 1); turn++) {
    if (turn) n += (size_t)snprintf(out + n, sizeof out - n, " |");
    for (int32_t k = 0; k < (turn ? c.end_count : c.start_count); k++) {
      ReadStep s = (turn ? c.end : c.start)[k];
      n += (size_t)snprintf(out + n, sizeof out - n, s.offset < 0 ? " %d" : " %d:%d", s.index, s.offset);
    }
  }
  aza_arena_free(&arena);
  return out;
}

static void reads(void) {
  static const char *const CASES[][2] = {
    {"epubcfi(/6/14!/4/2/1:12)", "6 4 2 1:12"}, {"  epubcfi(/6/14[x^]!]!/4[a/b]/2)", "6 4 2"}, {"epubcfi(/6/14!/4/2,/1:1,/3:4)", "6 4 2 1:1 | 4 2 3:4"},
    {"epubcfi(/6/14!/4/2/1,:1,:4)", "6 4 2 1:1 | 4 2 1:4"}, {"epubcfi(/6/14!,:1,/2)", "6 | 2"}, {"epubcfi(/4/2/1:3)", "-1 4 2 1:3"}, {"epubcfi(/6!/4)", "-1 4"},
    {"epubcfi(/6/1!/4)", "-1 4"}, {"epubcfi(/6/14!/4/2/1:12~3@4:5)", "6 4 2 1:5"}, {"epubcfi()", "-1"}, {"epubcfi(", "no"}, {"epubcfi(/)", "no"}, {"epubcfi(/6/14!/)", "no"},
    {"epubcfi(/6/14!/4/)", "6 4"}, {"epubcfi(/99999999999/4!/4)", "1 4"}, {"epubcfi(/6/14!/99999999999:99999999999)", "6 2147483647:2147483647"}, {"epubcfi(/6/14!/4", "no"},
    {"epubcfi(/6/14!/4,/2)", "6 4"}, {"epubcfi(/6/14!/4,/2,/3,/4)", "6 4"}, {"epubcfi(/6/14!/4:)", "6 4"}, {"epubcfi(:5)", "-1 -1:5"}, {"epubcfi(/6/14!/4[)", "6 4"},
    {"epubcfi(/6/14!/4[^", "no"}, {"book", "no"}, {"", "no"}, {"epubcfi)", "no"}, {"epubcfi(/2/4!/6/8!/4)", "3 4"}, {"epubcfi(/6/14!/4)x)", "6 4"},
  };
  for (size_t k = 0; k < sizeof CASES / sizeof *CASES; k++) {
    const char *is = taken(CASES[k][0]);
    if (strcmp(is, CASES[k][1])) fprintf(stderr, "%s: %s, not %s\n", CASES[k][0], is, CASES[k][1]);
    CHECK(!strcmp(is, CASES[k][1]));
  }
  CHECK_INT(read_cfi_part(AZA_STR("epubcfi(/6/14!/4)")), 6);
  CHECK_INT(read_cfi_part(AZA_STR("epubcfi(/6/2")), 0);
  CHECK_INT(read_cfi_part(AZA_STR("epubcfi(/6/1!)")), -1);
  CHECK_INT(read_cfi_part(AZA_STR("epubcfi(/4/2!)")), -1);
  CHECK_INT(read_cfi_part(AZA_STR("epubcfi(/6/")), -1);
  CHECK(read_cfi_part(AZA_STR("epubcfi(/6/99999999999999999999999!)")) > 1 << 30);
}

static void finds(void) {
  Page p = page();
  int32_t first = read_first(p.m, 0, "p"), second = read_after(p.m, 0, first, "p"), body = read_first(p.m, 0, "body");
  struct { const char *cfi; ReadPosition at; } CASES[] = {
    {"epubcfi(/6/2!/4/2/1:99)", {READ_IN_TEXT, text_in(p.m, first, 0), 7}},
    {"epubcfi(/6/2!/4/2/1)", {READ_IN_TEXT, text_in(p.m, first, 0), 0}},
    {"epubcfi(/6/2!/4/2/3:1)", {READ_BEFORE, read_first(p.m, 0, "i"), 0}},   // no text there: the element after it
    {"epubcfi(/6/2!/4/2/5:1)", {READ_AT_END, first, 0}},
    {"epubcfi(/6/2!/4/4/99:1)", {READ_AT_END, second, 0}},
    {"epubcfi(/6/2!/4/40/1:1)", {READ_BEFORE, body, 0}},
    {"epubcfi(/6/2!/8)", {READ_BEFORE, 0, 0}},
    {"epubcfi(/6/2!)", {READ_BEFORE, 0, 0}},
    {"epubcfi(:3)", {READ_BEFORE, read_first(p.m, 0, "head"), 0}},
  };
  for (size_t k = 0; k < sizeof CASES / sizeof *CASES; k++) {
    AzaArena arena = {0};
    ReadCfi c;
    CHECK(read_cfi(&arena, aza_str(CASES[k].cfi), &c));
    ReadPosition is = read_cfi_resolve(c.start, c.start_count, p.m);
    if (is.how != CASES[k].at.how || is.node != CASES[k].at.node || is.at != CASES[k].at.at) fprintf(stderr, "%s: %d %d %d\n", CASES[k].cfi, is.how, is.node, is.at);
    CHECK(is.how == CASES[k].at.how && is.node == CASES[k].at.node && is.at == CASES[k].at.at);
    aza_arena_free(&arena);
  }
  page_end(&p);
}

static uint64_t seed = 0x2545f4914f6cdd1d;
static uint64_t chance(uint64_t end) { return seed ^= seed << 13, seed ^= seed >> 7, seed ^= seed << 17, seed % end; }

static void survives_noise(void) {
  Page p = page();
  for (uint64_t n = getenv("FUZZ") ? strtoull(getenv("FUZZ"), NULL, 10) : 16384; n--;) {
    AzaBuf text = {0};
    aza_add_text(&text, "epubcfi(");
    for (uint64_t k = chance(40); k--;) aza_add_byte(&text, (uint8_t)("/:!,[]^()0123456789426 "[chance(23)]));
    if (chance(8)) aza_add_byte(&text, ')');
    char *exact = memcpy(aza_grow(NULL, text.length), text.at, text.length);
    AzaArena arena = {0};
    ReadCfi c;
    if (read_cfi(&arena, aza_bytes(exact, text.length), &c)) {
      ReadPosition from = read_cfi_resolve(c.start, c.start_count, p.m), to = read_cfi_resolve(c.end, c.end_count, p.m);
      AzaBuf out = {0};
      read_cfi_range(&out, 0, from, to, p.m);
      ReadCfi again;
      CHECK(read_cfi(&arena, aza_all(&out), &again));
      ReadPosition back = read_cfi_resolve(again.start, again.start_count, p.m);
      // The same place, or the end of what it stood at the end of, written as its text's.
      CHECK(back.node == from.node ? back.at == from.at : from.how == READ_AT_END);
      aza_free(&out);
    }
    read_cfi_part(aza_bytes(exact, text.length));
    aza_arena_free(&arena), aza_free(&text), free(exact);
  }
  page_end(&p);
}

int main(void) {
  RUN(writes);
  RUN(reads);
  RUN(finds);
  RUN(survives_noise);
  return DONE();
}
