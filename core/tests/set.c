// Lines and pages: how full they are, what stands alone, tables, floats, frames, readings, and lines that run down.
#include "made_book.h"

static int gaps_over(const Made *m, const ReadSetting *s, float most) {
  int over = 0;
  for (int32_t p = 0; p < m->page_count; p++) {
    const ReadLeaf *l = read_setting_leaf(s, p);
    for (int32_t k = m->pages[p].columns[0].from; k < m->pages[p].columns[m->pages[p].column_count - 1].to; k++) {
      if (m->lines[k].last) continue;
      for (int32_t at = m->lines[k].start; at < m->lines[k].end; at++) {
        ReadBox b[2];
        if (m->c->units[at] == 0x20 && l->way->boxes(l, (ReadSpan){at, at + 1}, b, 2) == 1 && b[0].w > most) over++;
      }
    }
    aza_snap_drop(l);
  }
  return over;
}

static void prose(void) {
  AzaBuf t = {0};
  aza_add_text(&t, "<h2>One</h2>");
  for (size_t k = 0; k < 20; k++) {
    char *p = made_prose(200 + k * 90);
    aza_add_format(&t, "<p>%s</p>", p);
    free(p);
  }
  Made m = made_one(t.at, "p { margin: 0; text-indent: 1.5em }", NULL);
  made_check(m.s);
  CHECK(m.page_count > 5);
  float edge = made_phone().column;
  for (int32_t k = 0; k < m.line_count; k++) {
    const ReadLine *l = &m.lines[k];
    CHECK(l->x >= -.5f && l->x + l->width <= edge + 5);
    if (l->last || l->hard) continue;
    CHECK(l->x + l->width >= edge - .5f);
  }
  CHECK_INT(gaps_over(&m, m.s, 18), 0);
  // Nothing stands alone.
  for (int32_t p = 1; p < m.page_count; p++) {
    int32_t at = m.pages[p].columns[0].from, par = m.lines[at].paragraph, first = m.s->firsts[par], end = m.s->firsts[par + 1];
    if (end - first > 2) CHECK(at == first || (at - first != 1 && end - at != 1));
  }
  made_end(&m);
  aza_free(&t);
}

static void headings(void) {
  AzaBuf t = {0};
  for (size_t k = 0; k < 60; k++) {
    char *p = made_prose(90 + k * 37 % 700);
    aza_add_format(&t, "<h3>A heading of some length %zu</h3><p>%s</p>%s", k, p, k == 30 ? "<p class=\"new\">Here a page begins.</p>" : "");
    free(p);
  }
  Made m = made_one(t.at, ".new { page-break-before: always }", NULL);
  made_check(m.s);
  int32_t fresh = 0;
  for (int32_t p = 0; p < m.page_count; p++) {
    ReadSpan in = m.pages[p].columns[0];
    CHECK(!m.c->paragraphs[m.lines[in.to - 1].paragraph].heading);
    fresh += m.c->paragraphs[m.lines[in.from].paragraph].page_before;
  }
  CHECK_INT(fresh, 1);
  made_end(&m);
  aza_free(&t);
}

static void facing(void) {
  AzaBuf t = {0};
  for (size_t k = 0; k < 90; k++) {
    char *p = made_prose(150 + k * 131 % 900);
    aza_add_format(&t, "<p>%s</p>", p);
    free(p);
  }
  Made m = made_with((MadeBook){.bodies = {t.at}, .css = "p { margin: 0; text-indent: 1em }"}, NULL, read_geometry(1200, 800, 40, 18, true, true, READ_MEASURE), false);
  made_check(m.s);
  int32_t uneven = 0;
  for (int32_t p = 0; p + 1 < m.page_count; p++) {
    CHECK_INT(m.pages[p].column_count, 2);
    float foot[2];
    for (int k = 0; k < 2; k++) {
      const ReadLine *l = &m.lines[m.pages[p].columns[k].to - 1];
      foot[k] = l->y + l->height;
    }
    uneven += fabsf(foot[0] - foot[1]) > 2;
  }
  CHECK(uneven * 8 <= m.page_count);
  made_end(&m);
  aza_free(&t);
}

static void narrow(void) {
  static const char *const words[] = {"keeper", "mirror", "1234567890123", "orchard", "ledger", "98765432109876", "lantern", "amber", "55555555555", "signal"};
  AzaBuf t = {0};
  aza_add_text(&t, "<p>");
  for (int k = 0; k < 160; k++) aza_add_format(&t, "%s ", words[(k * 7 + k / 3) % 10]);
  aza_add_text(&t, "</p><p>https://example.com/a/very/long/address/that/no/line/here/could/ever/hold/without/being/broken/somewhere.html</p>");
  ReadGeometry g = read_geometry(240, 740, 26, 18, true, true, READ_MEASURE);
  Made m = made_with((MadeBook){.bodies = {t.at}}, NULL, g, false);
  made_check(m.s);
  int32_t less = 0;
  for (int32_t k = 0; k < m.line_count; k++) {
    CHECK(m.lines[k].width <= g.column + 5);
    less += !m.lines[k].last && m.lines[k].width < g.column - 8;
  }
  CHECK(less > 0);
  CHECK_INT(gaps_over(&m, m.s, 18 * .75f), 0);
  made_end(&m);
  aza_free(&t);
}

static void bullets(void) {
  char *p = made_prose(300);
  AzaBuf t = {0};
  aza_add_format(&t, "<ul><li>%s</li></ul><ol style=\"list-style: none\"><li>Bare</li></ol>", p);
  Made m = made_one(t.at, NULL, NULL);
  made_check(m.s);
  const ReadLeaf *l = read_setting_leaf(m.s, 0);
  int32_t start = 0;
  while (m.c->units[start] != 9) start++;
  CHECK(m.lines[0].x < m.lines[1].x);
  ReadBox a = l->way->caret(l, start + 1), b = l->way->caret(l, m.lines[1].start);
  CHECK(fabsf(a.x - b.x) < .6f);
  aza_snap_drop(l);
  made_end(&m);
  aza_free(&t);
  free(p);
}

static void from_the_right(void) {
  AzaBuf t = {0};
  aza_add_text(&t, "<p dir=\"rtl\">");
  for (int k = 0; k < 30; k++) aza_add_text(&t, "في البحر سفينة كبيرة والفانوس على الطريق القديم ");
  aza_add_text(&t, "</p>");
  Made m = made_one(t.at, NULL, "ar");
  made_check(m.s);
  float edge = made_phone().column;
  CHECK(m.line_count > 20);
  for (int32_t k = 0; k < m.line_count; k++) {
    CHECK(m.lines[k].x > -6 && fabsf(m.lines[k].x + m.lines[k].width - edge) < .6f);
    const ReadLeaf *l = read_setting_leaf(m.s, read_setting_page(m.s, m.lines[k].start));
    CHECK(l->way->caret(l, m.lines[k].start).x > l->way->caret(l, m.lines[k].end).x);
    CHECK(l->way->from_right(l, m.lines[k].start));
    aza_snap_drop(l);
  }
  made_end(&m);
  aza_free(&t);
}

static void tables(void) {
  AzaBuf t = {0};
  aza_add_text(&t, "<p>Before it.</p><table><thead><tr><th>Name</th><th>What it is</th><th>Count</th></tr></thead><tbody>");
  for (int k = 0; k < 80; k++) aza_add_format(&t, "<tr><td>Lamp %d</td><td>A lantern of brass, kept in the harbour house and lit when the fog comes in</td><td>%d</td></tr>", k, k * 37);
  aza_add_text(&t, "</tbody></table><p>After it.</p><table><tr>");
  for (int k = 0; k < 9; k++) aza_add_format(&t, "<td>Column%d</td>", k);
  aza_add_text(&t, "</tr><tr><td rowspan=\"2\">two rows</td><td colspan=\"8\">across all the others, which is a long way</td></tr><tr><td>x</td></tr></table>");
  Made m = made_one(t.at, "td, th { border: 1px solid black }", NULL);
  made_check(m.s);
  CHECK_INT(m.c->table_count, 2);
  float edge = made_phone().column;
  for (int32_t k = 0; k < m.line_count; k++) CHECK(m.lines[k].x >= 0 && m.lines[k].x + m.lines[k].width <= edge + 1);
  // Its columns stand at the same places in every row, and each page after the first has the head again.
  CHECK(m.page_count > 2 && m.s->head_count >= 1);
  float at = -1;
  for (int32_t k = 0; k < m.line_count; k++) {
    int32_t cell = m.c->paragraphs[m.lines[k].paragraph].cell;
    if (cell < 0 || m.c->cells[cell].table != 0 || m.c->cells[cell].column != 1 || m.c->cells[cell].head) continue;
    if (at < 0) at = m.lines[k].x;
    CHECK(fabsf(m.lines[k].x - at) < .01f);
  }
  // No row is torn.
  for (int32_t p = 1; p < m.page_count; p++) {
    int32_t a = m.c->paragraphs[m.lines[m.pages[p].columns[0].from - 1].paragraph].cell, b = m.c->paragraphs[m.lines[m.pages[p].columns[0].from].paragraph].cell;
    if (a >= 0 && b >= 0 && m.c->cells[a].table == m.c->cells[b].table) CHECK(m.c->cells[a].row < m.c->cells[b].row);
  }
  CHECK(m.s->plates && m.s->column_plates);
  made_end(&m);
  aza_free(&t);
}

static void floats(void) {
  char *p = made_prose(900);
  AzaBuf t = {0};
  aza_add_format(&t, "<div style=\"float: left; width: 40%%\"><p>A word or two that stands beside.</p></div><p>%s</p><p class=\"cap\">%s</p>", p, p);
  Made m = made_one(t.at, ".cap::first-letter { float: left; font-size: 3.2em; line-height: .8 }", NULL);
  made_check(m.s);
  CHECK(m.c->float_count >= 1);
  float edge = made_phone().column, foot = 0, wide = 0;
  int32_t beside = 0, in = m.c->floats[0].paragraphs.from;
  for (int32_t k = m.s->firsts[in]; k < m.s->firsts[m.c->floats[0].paragraphs.to]; k++) {
    foot = read_most(foot, m.lines[k].y + m.lines[k].height);
    wide = read_most(wide, m.lines[k].x + m.lines[k].width);
  }
  for (int32_t k = m.s->firsts[m.c->floats[0].at]; k < m.s->firsts[m.c->floats[0].at + 1]; k++) {
    if (m.lines[k].y < foot - 1 && k < m.pages[0].columns[0].to) {
      CHECK(m.lines[k].x >= wide);
      beside++;
    }
    CHECK(m.lines[k].x + m.lines[k].width <= edge + 5);
  }
  CHECK(beside >= 2);
  if (m.c->float_count == 2) {
    const ReadLine *cap = &m.lines[m.s->firsts[m.c->floats[1].paragraphs.from]], *first = &m.lines[m.s->firsts[m.c->floats[1].at]];
    CHECK(m.c->paragraphs[cap->paragraph].cap && cap->end - cap->start >= 1);
    CHECK(first->x > cap->x + cap->width);
    // It stands on the foot of a later line.
    CHECK(fabsf(cap->y + cap->top - (first->y + first->top + first->height)) < .5f);
  }
  CHECK_INT(m.c->float_count, 2);
  made_end(&m);
  aza_free(&t);
  free(p);
}

static void frames(void) {
  char *p = made_prose(2600);
  AzaBuf t = {0};
  aza_add_format(&t, "<p>Before.</p><div class=\"box\"><p>%s</p><p>Its end.</p></div><p>After.</p>", p);
  Made m = made_one(t.at, ".box { border: 2px solid #884422; padding: 10px; background: #ffeecc }", NULL);
  made_check(m.s);
  CHECK(m.page_count >= 2 && m.s->plates);
  int32_t first = m.s->firsts[1];
  const SetPlate *a = &m.s->plates[m.s->column_plates[0]];
  CHECK(a->y < m.lines[first].y - 5 && a->y >= m.lines[0].y + m.lines[0].height);
  CHECK(!(a->edges & 4) && (a->edges & 1));
  CHECK(m.lines[first].x > a->x + 5);
  const ReadLine *after = &m.lines[m.line_count - 1];
  const SetPlate *z = &m.s->plates[m.s->column_plates[m.page_count] - 1];
  CHECK((z->edges & 4) && z->y + z->h <= after->y + .5f && z->y + z->h > after[-1].y + after[-1].height + 5);
  made_end(&m);
  aza_free(&t);
  free(p);
}

static void readings(void) {
  static const char *const body = "<p>これは<ruby>灯台<rt>とうだい</rt></ruby>の物語で、<ruby>海<rt>わだつみのうみ</rt></ruby>はいつも静かだった。長い夜が明けると、<ruby>船<rt>ふね</rt></ruby>が一隻、岬の向こうに見えた。</p><p>次の段落には何もない。</p>";
  Made m = made_one(body, "p { margin: 0 }", "ja");
  made_check(m.s);
  CHECK(m.c->ruby_count == 3 && m.line_count >= 3);
  // Room is made for one that is longer than what it stands over.
  const ReadLeaf *l = read_setting_leaf(m.s, 0);
  ReadBox b[2];
  CHECK(l->way->boxes(l, m.c->rubies[1].base, b, 2) == 1 && b[0].w > 18 * 3);
  aza_snap_drop(l);
  made_end(&m);
  Made v = made_one(body, "html { writing-mode: vertical-rl } p { margin: 0 }", "ja");
  made_check(v.s);
  CHECK(read_setting_geometry(v.s)->vertical);
  l = read_setting_leaf(v.s, 0);
  CHECK(l->vertical);
  ReadBox first = l->way->caret(l, 0), second = l->way->caret(l, v.lines[1].start);
  CHECK(second.x + second.w <= first.x + .5f && fabsf(second.y - first.y) < 1);
  aza_snap_drop(l);
  made_end(&v);
}

// ---- anything at all

static uint32_t seed = 1;
static uint32_t roll(uint32_t end) {
  seed = seed * 1664525u + 1013904223u;
  return (uint32_t)((uint64_t)seed * end >> 32);
}

static void some(AzaBuf *t, int depth) {
  static const char *const words[] = {"a", "keeper", "extraordinarily", "灯台の物語", "سفينة", "12", "—", "x-y-z", "‘so’", "ﬁn", "e\xCC\x81t\xCC\x81", "😀", "honorificabilitudinitatibus", "ภาษาไทยง่าย"};
  int n = (int)roll(5);
  for (int k = 0; k < n && t->length < 1 << 14; k++) {
    uint32_t what = depth > 5 ? 0 : roll(18);
    if (what < 7) {
      aza_add_format(t, "<p%s>", roll(5) == 0 ? " style=\"page-break-before: always\"" : roll(5) == 0 ? " dir=\"rtl\"" : roll(6) == 0 ? " style=\"border: 1px solid red; padding: 3px\"" : "");
      for (uint32_t i = roll(90); i > 0; i--) {
        uint32_t w = roll(40);
        if (w == 0) aza_add_text(t, "<br/>");
        else if (w == 1) aza_add_text(t, "<i>so</i>");
        else if (w == 2) aza_add_text(t, "<ruby>海<rt>わだつみ</rt></ruby>");
        else if (w == 3) aza_add_text(t, "<span style=\"letter-spacing: .1em\">wide</span>");
        else aza_add_text(t, words[w % 14]);
        if (roll(12)) aza_add_text(t, " ");
      }
      aza_add_text(t, "</p>");
    } else if (what < 9) {
      aza_add_text(t, "<table>");
      for (uint32_t r = roll(6); r > 0; r--) {
        aza_add_text(t, "<tr>");
        for (uint32_t i = roll(9); i > 0; i--) {
          aza_add_format(t, "<td rowspan=\"%u\" colspan=\"%u\">", roll(4), roll(4));
          some(t, depth + 1);
          aza_add_text(t, "</td>");
        }
        aza_add_text(t, "</tr>");
      }
      aza_add_text(t, "</table>");
    } else if (what < 11) {
      aza_add_format(t, "<div style=\"float: %s; width: %u%%\">", roll(2) ? "left" : "right", roll(100));
      some(t, depth + 1);
      aza_add_text(t, "</div>");
    } else if (what < 13) {
      aza_add_format(t, "<div style=\"border: %upx solid; padding: %upx; margin: %dpx\">", roll(9), roll(30), (int)roll(200) - 50);
      some(t, depth + 1);
      aza_add_text(t, "</div>");
    } else if (what == 13) {
      aza_add_text(t, "<ol><li>");
      some(t, depth + 1);
      aza_add_text(t, "</li><li>x</li></ol>");
    } else if (what == 14) {
      aza_add_text(t, "<h2>So it goes</h2>");
    } else if (what == 15) {
      aza_add_text(t, "<pre>a\n\n  b\tc\n</pre><hr/>");
    } else if (what == 16) {
      aza_add_text(t, "<p class=\"cap\">Once and again it was so</p>");
    } else {
      aza_add_text(t, "<div></div><p></p>");
    }
  }
}

static void anything(void) {
  static const float sizes[][2] = {{402, 740}, {90, 120}, {1200, 700}, {320, 90}};
  static const uint32_t ink = 0x1D1D1F;
  for (uint32_t k = 0; k < 64; k++) {
    seed = k + 1;
    AzaBuf t = {0};
    aza_add_text(&t, "<p>.</p>");
    for (int i = 0; i < 6; i++) some(&t, 0);
    ReadLook look = made_look("en");
    look.size = k % 3 == 0 ? 36 : k % 3 == 1 ? 12 : 18;
    look.justify = k % 5 != 0;
    const float *size = sizes[k % 4];
    char css[128];
    snprintf(css, sizeof css, ".cap::first-letter { float: left; font-size: 3em } %s", k % 6 == 5 ? "html { writing-mode: vertical-rl }" : "");
    Made m = made_with((MadeBook){.bodies = {t.at}, .css = css}, &look, read_geometry(size[0], size[1], 26, look.size, k % 7 != 6, true, READ_MEASURE), k % 7 == 6);
    made_check(m.s);
    // And drawn, and asked about everywhere.
    for (int32_t p = 0; p < m.page_count; p += 1 + m.page_count / 6) {
      const ReadLeaf *l = read_setting_leaf(m.s, p);
      int32_t w = 200, h = 200;
      uint8_t *pixels = aza_alloc((size_t)w * (size_t)h * 4);
      ReadPaper paper = {0xFFFFFF, ink, 0x0A66C2, false};
      ReadMark mark = {l->span, 0xFFCC00, .4f, 0};
      CHECK(read_leaf_pixels(l, &paper, &mark, 1, .5f, pixels, w, h, (size_t)w * 4));
      free(pixels);
      for (int i = 0; i < 12; i++) {
        float x = (float)roll((uint32_t)l->w + 40) - 20, y = (float)roll((uint32_t)read_least(l->h, 4000) + 40) - 20;
        int32_t at = l->way->nearest(l, x, y);
        CHECK(at >= l->span.from && at <= l->span.to);
        bool on;
        at = l->way->under(l, x, y, &on);
        CHECK(at >= -1 && at < m.c->length);
        ReadBox some_boxes[16];
        l->way->boxes(l, (ReadSpan){at < 0 ? 0 : at, (at < 0 ? 0 : at) + 40}, some_boxes, 16);
        l->way->caret(l, at < 0 ? 0 : at);
        l->way->link(l, x, y);
      }
      aza_snap_drop(l);
    }
    if (aza_failures) {
      fprintf(stderr, "with the seed %u\n%s\n", k + 1, t.at);
      exit(1);
    }
    made_end(&m);
    aza_free(&t);
  }
}

int main(void) {
  prose();
  headings();
  facing();
  narrow();
  bullets();
  from_the_right();
  tables();
  floats();
  frames();
  readings();
  anything();
  printf("%d checks, %d failed\n", aza_checks, aza_failures);
  return aza_failures != 0;
}
