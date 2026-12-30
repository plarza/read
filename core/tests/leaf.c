// A page asked and drawn: that what is touched is what is seen, in every direction of writing, and that a line put together from its words is the line the system would set.
#include "made_book.h"

typedef struct { const void *font; uint16_t glyph; float x, y; uint32_t color; bool turned; } Seen;
typedef struct { AZA_LIST(Seen) glyphs; AZA_LIST(ReadBox) boxes; AZA_LIST(ReadBox) pictures; AZA_LIST(uint32_t) colors; } Sight;

static void see_glyphs(void *context, const void *font, const ReadGlyph *g, int32_t n, float x, float y, float stretch, bool turned, uint32_t color) {
  Sight *s = context;
  for (int32_t k = 0; k < n; k++) AZA_PUSH(&s->glyphs, ((Seen){font, g[k].glyph, turned ? x + g[k].y : x + g[k].x * stretch, turned ? y + g[k].x : y - g[k].y, color, turned}));
}
static void see_box(void *context, ReadBox r, float radius, uint32_t color, float alpha) {
  (void)radius, (void)alpha;
  AZA_PUSH(&((Sight *)context)->colors, color);
  AZA_PUSH(&((Sight *)context)->boxes, r);
}
static void see_picture(void *context, const ReadPicture *p, ReadBox r, float dim) {
  (void)p, (void)dim;
  AZA_PUSH(&((Sight *)context)->pictures, r);
}
static const ReadPaper paper = {0xFFFFFF, 0x1D1D1F, 0x0A66C2, false};
static Sight look_at(const ReadLeaf *l, const ReadMark *marks, int32_t count) {
  Sight s = {0};
  ReadPainter to = {&s, see_glyphs, see_box, see_picture, NULL};
  l->way->draw(l, &to, &paper, (ReadBox){0, 0, l->w, l->h}, marks, count);
  return s;
}
static void forget(Sight *s) {
  free(s->glyphs.items);
  free(s->boxes.items);
  free(s->pictures.items);
  free(s->colors.items);
}

// The same page from its words and shaped whole: every glyph within a quarter of a point.
static void words_or_whole(const char *body, const char *css, const char *language, float most) {
  Made m = made_one(body, css, language);
  CHECK(m.s->pieces);
  for (int32_t p = 0; p < m.page_count; p++) {
    read_setting_forget(m.s, (ReadSpan){1 << 29, 1 << 29});
    const ReadLeaf *l = read_setting_leaf(m.s, p);
    Sight a = look_at(l, NULL, 0);
    ReadSetting *s = (ReadSetting *)m.s;
    const ReadPieces *kept = s->pieces;
    const SetMade **made = s->made;
    s->pieces = NULL;
    s->made = aza_alloc_many((size_t)s->line_count / SET_TOGETHER + 1, sizeof *made);
    Sight b = look_at(l, NULL, 0);
    for (int32_t k = 0; k <= s->line_count / SET_TOGETHER; k++) aza_snap_drop(s->made[k]);
    free(s->made);
    s->pieces = kept;
    s->made = made;
    CHECK(a.glyphs.count > 0);
    CHECK_INT(a.glyphs.count, b.glyphs.count);
    if (a.glyphs.count == b.glyphs.count) {
      // Each has its like in the other, not in the same order where it was joined or runs from the right.
      int32_t alone = 0;
      for (size_t k = 0; k < a.glyphs.count; k++) {
        const Seen *x = &a.glyphs.items[k];
        size_t i = 0;
        for (; i < b.glyphs.count; i++) {
          Seen *y = &b.glyphs.items[i];
          if (y->font != x->font || y->glyph != x->glyph || fabsf(y->x - x->x) > most || fabsf(y->y - x->y) > .1f) continue;
          y->font = NULL;
          break;
        }
        if (i < b.glyphs.count || alone++) continue;
        fprintf(stderr, "page %d glyph %zu: %d at %g %g, not", p, k, x->glyph, (double)x->x, (double)x->y);
        for (i = 0; i < b.glyphs.count; i++) if (b.glyphs.items[i].glyph == x->glyph && fabsf(b.glyphs.items[i].y - x->y) < 3 && fabsf(b.glyphs.items[i].x - x->x) < 9) fprintf(stderr, " %g %g%s", (double)b.glyphs.items[i].x, (double)b.glyphs.items[i].y, b.glyphs.items[i].font ? "" : " (taken)");
        fprintf(stderr, "\n");
      }
      CHECK_INT(alone, 0);
    }
    forget(&a);
    forget(&b);
    aza_snap_drop(l);
  }
  made_end(&m);
}

// The middle of every character's box is on that character, a caret stands at its edge, and the nearest place to a caret is where it stands.
static void there_and_back(const char *body, const char *css, const char *language, bool both) {
  Made m = made_one(body, css, language);
  int32_t wrong = 0, lost = 0, astray = 0, all = 0;
  for (int32_t p = 0; p < m.page_count; p++) {
    const ReadLeaf *l = read_setting_leaf(m.s, p);
    for (int32_t k = m.pages[p].columns[0].from; k < m.pages[p].columns[0].to; k++) {
      for (int32_t at = m.lines[k].start; at < m.lines[k].end; at++) {
        ReadBox b[2];
        int32_t n = l->way->boxes(l, (ReadSpan){at, at + 1}, b, 2);
        uint16_t u = m.c->units[at];
        if (n == 0) {
          lost++;
          continue;
        }
        float w = l->vertical ? b[0].h : b[0].w;
        // One drawn as a part of another's glyph has no room of its own.
        if (w <= 1 || (u >= 0xDC00 && u <= 0xDFFF)) continue;
        all++;
        bool on;
        int32_t found = l->way->under(l, b[0].x + b[0].w / 2, b[0].y + b[0].h / 2, &on);
        wrong += found != at || !on;
        ReadBox c = l->way->caret(l, at);
        int32_t near = l->way->nearest(l, c.x + (l->vertical ? c.w / 2 : 0), c.y + (l->vertical ? 0 : c.h / 2));
        astray += near != at && !both;
      }
    }
    aza_snap_drop(l);
  }
  CHECK(all > 40);
  CHECK_INT(wrong, 0);
  CHECK_INT(astray, 0);
  CHECK_INT(lost, 0);
  made_end(&m);
}

static void marks(void) {
  char *p = made_prose(700);
  AzaBuf t = {0};
  aza_add_format(&t, "<p>%s <a href=\"https://example.com/\">a link out of the book, long enough for more than a line</a> and on.</p><p><u>under</u> and <s>struck</s></p>", p);
  Made m = made_one(t.at, NULL, NULL);
  const ReadLeaf *l = read_setting_leaf(m.s, 0);
  ReadMark mark = {{40, 160}, 0xFFCC00, .4f, 7};
  Sight none = look_at(l, NULL, 0), with = look_at(l, &mark, 1);
  CHECK(with.boxes.count >= none.boxes.count + 2 && none.boxes.count == 2);
  int32_t blue = 0;
  for (size_t k = 0; k < none.glyphs.count; k++) blue += none.glyphs.items[k].color == paper.link;
  CHECK(blue > 40);
  CHECK_INT(l->link_count, 1);
  ReadBox b[8];
  int32_t n = l->way->boxes(l, l->links[0].span, b, 8);
  CHECK(n >= 2 && l->way->link(l, b[0].x + 4, b[0].y + 4) == 0 && l->way->link(l, b[1].x + 4, b[1].y + 4) == 0);
  CHECK_INT(l->way->link(l, 60, b[0].y - 60), -1);
  AzaBuf copied = {0};
  l->way->copied(l, (ReadSpan){4, 10}, &copied);
  CHECK_STR(aza_all(&copied), "keeper");
  aza_free(&copied);
  forget(&none);
  forget(&with);
  aza_snap_drop(l);
  made_end(&m);
  aza_free(&t);
  free(p);
}

static void scroll(void) {
  char *p = made_prose(9000);
  AzaBuf t = {0};
  aza_add_format(&t, "<p>%s</p><p>%s</p>", p, p);
  Made m = made_with((MadeBook){.bodies = {t.at}}, NULL, made_phone(), true);
  made_check(m.s);
  const ReadLeaf *l = read_setting_leaf(m.s, 0);
  CHECK(l->h > 2000 && fabsf(l->h - read_setting_height(m.s)) < 1);
  for (int32_t k = 0; k < m.line_count; k += 3) {
    CHECK_INT(l->way->at_y(l, l->way->y_of(l, m.lines[k].start) + 1), m.lines[k].start);
    CHECK_INT(l->way->at_y(l, l->way->y_of(l, m.lines[k].start)), m.lines[k].start);
  }
  // Only what is seen is drawn.
  Sight s = {0};
  ReadPainter to = {&s, see_glyphs, see_box, see_picture, NULL};
  l->way->draw(l, &to, &paper, (ReadBox){0, 1000, l->w, 300}, NULL, 0);
  float least = INFINITY, most = 0;
  for (size_t k = 0; k < s.glyphs.count; k++) {
    least = read_least(least, s.glyphs.items[k].y);
    most = read_most(most, s.glyphs.items[k].y);
  }
  CHECK(s.glyphs.count > 300 && least > 960 && most < 1340);
  forget(&s);
  aza_snap_drop(l);
  made_end(&m);
  aza_free(&t);
  free(p);
}

static void pictures(void) {
  static const char svg[] = "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"120\" height=\"80\" viewBox=\"0 0 120 80\"><rect width=\"120\" height=\"80\" fill=\"#cc3300\"/></svg>";
  AzaBuf t = {0};
  aza_add_format(&t, "<p>Before it.</p><div>%s</div><hr/><p>After it.</p>", svg);
  Made m = made_one(t.at, NULL, NULL);
  made_check(m.s);
  const ReadLeaf *l = read_setting_leaf(m.s, 0);
  Sight s = look_at(l, NULL, 0);
  CHECK_INT(s.pictures.count, 1);
  if (s.pictures.count) {
    ReadBox r = s.pictures.items[0], box;
    const ReadPicture *found = NULL;
    CHECK(r.w > 100 && r.h > 60 && fabsf(r.x + r.w / 2 - l->w / 2) < 1);
    CHECK(l->way->picture(l, r.x + 5, r.y + 5, &found, &box) >= 0 && found && found->kind == READ_DRAWING);
    CHECK_INT(l->way->picture(l, r.x + 5, r.y + r.h + 40, &found, &box), -1);
  }
  forget(&s);
  aza_snap_drop(l);
  made_end(&m);
  aza_free(&t);
}

// White on red stays so, with whatever the words on it say themselves; and red under black ink, which nobody could read, is only a shade.
static void dark_grounds(void) {
  Made m = made_one("<div style=\"background: #a6192e; color: #fff\"><p>Light words</p></div><div style=\"background: #400010\"><p>Dark words</p></div>", NULL, NULL);
  const ReadLeaf *l = read_setting_leaf(m.s, 0);
  Sight s = look_at(l, NULL, 0);
  CHECK(s.colors.count == 2 && s.colors.items[0] == 0xA6192E && s.colors.items[1] == paper.ink);
  for (size_t k = 0; k < s.glyphs.count; k++) CHECK((s.glyphs.items[k].color & 0xFFFFFF) == (k < 10 ? 0xFFFFFF : paper.ink));
  forget(&s);
  aza_snap_drop(l);
  made_end(&m);
}

// A sign that reaches out past its word, as the last vowel of an Arabic one may; and the words after a picture on its line.
static void nothing_lost(void) {
  Made m = made_one("<p dir=\"rtl\">مبكراً الرِّيحِ ماءِ</p>", NULL, "ar");
  const ReadLeaf *l = read_setting_leaf(m.s, 0);
  Sight s = look_at(l, NULL, 0);
  const SetMade *made = set_made(m.s, 0);
  int32_t all = 0;
  for (int32_t k = 0; k < made->lines[0].ink_count; k++) all += made->lines[0].inks[k].count;
  aza_snap_drop(made);
  int32_t shaped = 0;
  AzaArena arena = {0};
  const ReadShaped *whole = read_shape(m.type, m.c, (ReadSpan){0, m.c->length - 1}, true, false, 0, 0, NULL, &arena);
  for (int32_t k = 0; k < whole->run_count; k++) shaped += whole->runs[k].count;
  CHECK_INT(all, shaped);
  aza_arena_free(&arena);
  forget(&s);
  aza_snap_drop(l);
  made_end(&m);
  m = made_with((MadeBook){.bodies = {"<p>One <img src=\"p.svg\" alt=\"\"/> two three.</p>"}, .files = {{"p.svg", "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"20\" height=\"20\"><rect width=\"20\" height=\"20\"/></svg>"}}}, NULL, made_phone(), false);
  l = read_setting_leaf(m.s, 0);
  s = look_at(l, NULL, 0);
  CHECK(s.pictures.count == 1 && s.glyphs.count >= 12);
  forget(&s);
  aza_snap_drop(l);
  made_end(&m);
}

// A sheet that a sheet asks for.
static void imported(void) {
  Made m = made_with((MadeBook){.bodies = {"<p>One</p>"}, .css = "@import url(\"more.css\");", .files = {{"more.css", "p { text-align: center }"}}}, NULL, made_phone(), false);
  CHECK(m.c->paragraphs[0].align == READ_CENTER);
  made_end(&m);
}

int main(void) {
  dark_grounds();
  nothing_lost();
  imported();
  char *p = made_prose(5000);
  AzaBuf t = {0};
  aza_add_format(&t, "<p>%s</p>", p);
  // A hair's breadth apart at most: where a word is broken, its last letter still stands as near to the next one as in the word, and the hyphen there too.
  words_or_whole(t.at, NULL, NULL, .75f);
  // And a space between two faces is measured in the first one's.
  aza_add_format(&t, "<p>%.300s <i>%.200s</i> <b>%.100s</b> %.400s</p>", p, p, p, p);
  words_or_whole(t.at, NULL, NULL, .75f);
  there_and_back(t.at, NULL, NULL, false);
  aza_clear(&t);
  aza_add_text(&t, "<p dir=\"rtl\">");
  for (int k = 0; k < 30; k++) aza_add_text(&t, "في البحر سفينة كبيرة والفانوس على الطريق القديم ");
  aza_add_text(&t, "</p>");
  words_or_whole(t.at, NULL, "ar", .05f);
  there_and_back(t.at, NULL, "ar", false);
  aza_clear(&t);
  aza_add_text(&t, "<p dir=\"rtl\">");
  for (int k = 0; k < 20; k++) aza_add_text(&t, "في البحر 1987 سفينة (Lantern Road 12) كبيرة، والفانوس ");
  aza_add_text(&t, "</p>");
  there_and_back(t.at, NULL, "ar", true);
  aza_clear(&t);
  for (int k = 0; k < 12; k++) aza_add_text(&t, "<p>これは灯台の物語で、海はいつも静かだった。「長い夜」が明けると、船が一隻、岬の向こうに見えた。Lantern 12 と書いてある。</p>");
  there_and_back(t.at, NULL, "ja", false);
  there_and_back(t.at, "html { writing-mode: vertical-rl }", "ja", false);
  aza_free(&t);
  free(p);
  marks();
  scroll();
  pictures();
  printf("%d checks, %d failed\n", aza_checks, aza_failures);
  return aza_failures != 0;
}
