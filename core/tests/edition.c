// A whole book set behind the page that is read: any chapter at once, the rest nearest first, stopped when another edition takes its place, and notes by themselves.
#include "made_book.h"

#include <pthread.h>

static MadeBook eight(char *texts[8]) {
  MadeBook of = {0};
  for (size_t k = 0; k < 8; k++) {
    AzaBuf t = {0};
    char *p = made_prose(3000 + k * 700);
    for (int i = 0; i < 6; i++) aza_add_format(&t, "<p>%s</p>", p);
    free(p);
    of.bodies[k] = texts[k] = t.at;
  }
  return of;
}

static int32_t ready(const ReadEdition *e, int32_t count) {
  int32_t n = 0;
  for (int32_t k = 0; k < count; k++) {
    const ReadSetting *s = read_edition_ready(e, k);
    n += s != NULL;
    aza_snap_drop(s);
  }
  return n;
}
static void until(const ReadEdition *e, int32_t count) { for (int k = 0; k < 20000 && ready(e, count) < count; k++) usleep(1000); }

typedef struct { const ReadEdition *e; const ReadSetting *got[8]; uint32_t seed; } Asker;
static void *ask(void *context) {
  Asker *a = context;
  for (int k = 0; k < 64; k++) {
    a->seed = a->seed * 1664525u + 1013904223u;
    int32_t part = (int32_t)(a->seed >> 29);
    const ReadSetting *s = read_edition_part(a->e, part);
    if (k % 8 == 0) read_edition_near(a->e, part);
    const ReadLeaf *l = read_setting_leaf(s, (int32_t)((a->seed >> 8) % 3));
    if (l) l->way->nearest(l, 100, 100);
    aza_snap_drop(l);
    if (k % 16 == 5) read_setting_forget(s, (ReadSpan){0, 10});
    if (a->got[part]) CHECK(a->got[part] == s);
    aza_snap_drop(a->got[part]);
    a->got[part] = s;
  }
  return NULL;
}

// A chapter too long for a frame: the section round a place is there first, and in the whole of it they are the same ones, line for line.
static void round_a_place(ReadGeometry g, bool tables) {
  AzaBuf t = {0};
  for (size_t k = 0; t.length < 640000; k++) {
    char *p = made_prose(200 + k * 577 % 1900);
    aza_add_format(&t, "%s<p>%s</p>", k % 37 == 5 ? "<h2>So it goes on</h2>" : "", p);
    if (tables && k % 11 == 3) aza_add_format(&t, "<table><tr><th>One</th><th>Two</th></tr><tr><td>%.60s</td><td>%zu</td></tr></table><div class=\"box\"><p>%.200s</p></div>", p, k, p);
    free(p);
  }
  const ReadEpub *book = made_book((MadeBook){.bodies = {t.at}, .css = "p { margin: 0; text-indent: 1em } .box { border: 1px solid; padding: 4px } td { border: 1px solid }"});
  const ReadSource *source = read_source(book, 1);
  ReadLook look = made_look("en");
  const ReadEdition *e = read_edition(source, &look, &g, false, NULL);
  int32_t at = 311111;
  const ReadSetting *some = read_edition_at(e, 0, at);
  CHECK(some && !read_setting_whole(some));
  const ReadPage *a, *b;
  int32_t n = read_setting_pages(some, &a);
  CHECK(n >= 3 && a[0].span.from <= at && a[n - 1].span.to > at);
  // The same again, not others.
  const ReadSetting *same = read_edition_at(e, 0, a[1].span.from);
  CHECK(same == some);
  aza_snap_drop(same);
  const ReadSetting *all = read_edition_part(e, 0);
  CHECK(read_setting_whole(all));
  made_check(all);
  int32_t m = read_setting_pages(all, &b), first = read_setting_page(all, a[0].span.from), other = 0;
  CHECK(m > n);
  const ReadLine *x, *y;
  read_setting_lines(some, &x);
  read_setting_lines(all, &y);
  for (int32_t k = 0; k < n; k++) {
    const ReadPage *p = &a[k], *q = &b[first + k];
    if (p->span.from != q->span.from || p->span.to != q->span.to || p->column_count != q->column_count) {
      other++;
      continue;
    }
    for (int32_t c = 0; c < p->column_count; c++) {
      if (read_span_length(p->columns[c]) != read_span_length(q->columns[c])) {
        other++;
        continue;
      }
      for (int32_t i = 0; i < read_span_length(p->columns[c]); i++) other += memcmp(&x[p->columns[c].from + i], &y[q->columns[c].from + i], sizeof *x) != 0;
    }
    const ReadLeaf *l = read_setting_leaf(some, k);
    CHECK(l->way->nearest(l, 200, 200) >= l->span.from);
    aza_snap_drop(l);
  }
  CHECK_INT(other, 0);
  same = read_edition_at(e, 0, 5);
  CHECK(same == all);
  aza_snap_drop(same);
  // Opened somewhere else, or all of it at once, its pages are the same ones: these are of no place.
  const ReadEdition *anew = read_edition(source, &look, &g, false, NULL);
  const ReadSetting *there = read_edition_at(anew, 0, 9999), *near = read_edition_part(anew, 0);
  const ReadPage *w;
  int32_t others = read_setting_pages(there, &w);
  for (int32_t k = 0; k < others; k++) CHECK(!memcmp(&w[k].span, &b[k].span, sizeof w->span));
  others = read_setting_pages(near, &w);
  CHECK_INT(others, m);
  for (int32_t k = 0; k < others && k < m; k++) CHECK(!memcmp(&w[k].span, &b[k].span, sizeof w->span));
  aza_snap_drop(near);
  aza_snap_drop(there);
  aza_snap_drop(anew);
  aza_snap_drop(all);
  aza_snap_drop(some);
  aza_snap_drop(e);
  aza_snap_drop(source);
  aza_snap_drop(book);
  aza_free(&t);
}

int main(void) {
  round_a_place(made_phone(), false);
  round_a_place(read_geometry(1200, 800, 40, 18, true, true, READ_MEASURE), false);
  round_a_place(made_phone(), true);
  char *texts[8];
  MadeBook of = eight(texts);
  const ReadEpub *book = made_book(of);
  const ReadSource *source = read_source(book, 1);
  ReadLook look = made_look("en");
  ReadGeometry g = made_phone();
  const ReadEdition *e = read_edition(source, &look, &g, false, NULL);
  CHECK_INT(ready(e, 8), 0);
  const ReadSetting *s = read_edition_part(e, 3);
  CHECK(s && read_setting_chapter(s)->part == 3);
  CHECK(!read_edition_part(e, 8) && !read_edition_part(e, -1));
  aza_snap_drop(s);
  read_edition_near(e, 3);
  until(e, 8);
  CHECK_INT(ready(e, 8), 8);

  // The same look in another shape: its text is the same one.
  ReadGeometry wide = read_geometry(1200, 800, 40, 18, true, true, READ_MEASURE);
  const ReadEdition *next = read_edition(source, &look, &wide, false, e);
  read_edition_stop(e);
  const ReadSetting *a = read_edition_part(e, 2), *b = read_edition_part(next, 2);
  CHECK(read_setting_chapter(a) == read_setting_chapter(b) && read_setting_geometry(b)->columns == 2);
  aza_snap_drop(a);
  aza_snap_drop(b);
  read_edition_near(next, 7);
  read_edition_stop(next);
  aza_snap_drop(e);
  // One that was stopped still answers.
  s = read_edition_part(next, 0);
  CHECK(s);
  aza_snap_drop(s);
  aza_snap_drop(next);

  // Many at once are given the same pages.
  look.size = 21;
  e = read_edition(source, &look, &g, false, NULL);
  pthread_t threads[6];
  Asker askers[6] = {0};
  for (uint32_t k = 0; k < 6; k++) {
    askers[k] = (Asker){.e = e, .seed = k * 977 + 1};
    pthread_create(&threads[k], NULL, ask, &askers[k]);
  }
  for (int k = 0; k < 6; k++) pthread_join(threads[k], NULL);
  for (int32_t part = 0; part < 8; part++) for (int k = 1; k < 6; k++) if (askers[0].got[part] && askers[k].got[part]) CHECK(askers[0].got[part] == askers[k].got[part]);
  for (int k = 0; k < 6; k++) for (int32_t part = 0; part < 8; part++) aza_snap_drop(askers[k].got[part]);
  read_edition_stop(e);
  aza_snap_drop(e);
  aza_snap_drop(source);
  aza_snap_drop(book);
  for (int k = 0; k < 8; k++) free(texts[k]);

  // Notes: one in the same file, one in another, and a link that isn't one.
  Made m = made_with((MadeBook){.bodies = {"<p>Here<a epub:type=\"noteref\" href=\"#n1\">1</a> and there<a epub:type=\"noteref\" href=\"c1.xhtml#n2\">2</a>, and <a href=\"c1.xhtml\">all of it</a>.</p><aside epub:type=\"footnote\" id=\"n1\"><p>The first note, short.</p></aside><p>On.</p>",
                                           "<p>Notes</p><aside epub:type=\"footnote\" id=\"n2\"><p>The second note, which is a good deal longer than the first was, and takes more than a line of it.</p></aside>"}}, NULL, made_phone(), false);
  made_check(m.s);
  const ReadLeaf *n = read_source_note(m.source, m.c, 0, &m.look, 300);
  CHECK(n && n->w < 300 && n->h > 15 && n->h < 60 && n->part == 0);
  if (n) {
    AzaBuf t = {0};
    n->way->copied(n, n->span, &t);
    CHECK(aza_find(aza_all(&t), AZA_STR("The first note")) >= 0);
    aza_free(&t);
  }
  aza_snap_drop(n);
  n = read_source_note(m.source, m.c, 1, &m.look, 300);
  CHECK(n && n->part == 1 && n->h > 60);
  aza_snap_drop(n);
  CHECK(!read_source_note(m.source, m.c, 2, &m.look, 300) && !read_source_note(m.source, m.c, 9, &m.look, 300));
  // In the flow the first one takes no line.
  for (int32_t k = 0; k < m.line_count; k++) CHECK(!m.c->paragraphs[m.lines[k].paragraph].aside);
  made_end(&m);
  printf("%d checks, %d failed\n", aza_checks, aza_failures);
  return aza_failures != 0;
}
