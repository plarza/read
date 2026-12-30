// A chapter made of markup: its text, what is said of it, and its places. `run-chapter` alone: small pages of our own. With arguments, `chapter <books> <vectors> <name,…>`:
// whole books against what the Swift engine made of them, written out once by its oracle: the same words, and every place it named opens at them. `chapter <book> <part>`: shows
// one.
#include <math.h>
#include <stdlib.h>
#include "page/chapter_inside.h"
#include "page/set.h"
#include "tests/test.h"

// ---- pages of our own

static ReadLook plain_look(void) {
  ReadLook l;
  memset(&l, 0, sizeof l);
  l.face = FACE_ORIGINAL; l.size = 16; l.leading = 1.5f; l.justify = l.hyphens = true;
  memcpy(l.language, "en", 3);
  return l;
}

static const ReadChapter *made_in(const char *css, const char *body, const char *head_attributes, ReadLook look) {
  static ReadPart parts[1];
  ReadNames *names = read_names_new();
  parts[0] = (ReadPart){.path = AZA_STR("text/one.xhtml"), .linear = true};
  ReadEpub *book = aza_snap_new(sizeof *book, NULL);
  book->parts = parts;
  book->part_count = 1;
  book->names = names;
  AzaBuf page = {0};
  aza_add_format(&page, "<html xmlns='http://www.w3.org/1999/xhtml' xmlns:epub='http://www.idpf.org/2007/ops' %s><head><title>t</title></head><body>%s</body></html>",
      head_attributes, body);
  const ReadMarkup *m = read_markup(aza_all(&page), names, false);
  CHECK(m);
  ReadSheet *sheet = read_sheet_new(names);
  read_sheet_add(sheet, aza_str(css), AZA_STR("text"));
  const ReadChapter *c = read_chapter(book, 0, m, sheet, &look);
  aza_free(&page);
  aza_snap_drop(m);
  aza_snap_drop(sheet);
  aza_snap_drop(book);
  aza_snap_drop(names);
  return c;
}
static const ReadChapter *made(const char *css, const char *body) { return made_in(css, body, "", plain_look()); }

static AzaBuf shown;
static const char *utf8(const ReadChapter *c, ReadSpan s) {
  static AzaBuf some;
  aza_clear(&some);
  read_add_utf16(&some, c->units + s.from, (size_t)read_span_length(s));
  return some.length ? some.at : "";
}
// A paragraph a line, what is said of it in brackets before it; ⏎ a line break, → a tab, ▣ a picture.
static const char *text_of(const ReadChapter *c) {
  aza_clear(&shown);
  for (int32_t p = 0; p < c->paragraph_count; p++) {
    const ReadParagraph *q = &c->paragraphs[p];
    char said[128];
    int n = 0;
#define SAY(when, ...) if (when) n += snprintf(said + n, sizeof said - (size_t)n, "%s", n ? " " : ""), n += snprintf(said + n, sizeof said - (size_t)n, __VA_ARGS__)
    SAY(q->heading, "h");
    SAY(q->marker, "m");
    SAY(q->align == READ_CENTER, "center");
    SAY(q->align == READ_END, "end");
    SAY(q->cell >= 0, "c%d,%d", c->cells[q->cell < 0 ? 0 : q->cell].row, c->cells[q->cell < 0 ? 0 : q->cell].column);
    SAY(q->box >= 0, "box%d", q->box);
    SAY(q->beside >= 0, "float%d", q->beside);
    SAY(q->cap, "cap");
    SAY(q->aside, "aside");
    SAY(q->page_before, "page");
    SAY(q->page_after, "ends");
    SAY(q->right_to_left, "rtl");
#undef SAY
    if (n) aza_add_format(&shown, "[%s]", said);
    for (const char *s = utf8(c, (ReadSpan){q->span.from, q->span.to - 1}); *s;) {
      if (!strncmp(s, "\u2028", 3)) aza_add_text(&shown, "⏎"), s += 3;
      else if (!strncmp(s, "\uFFFC", 3)) aza_add_text(&shown, "▣"), s += 3;
      else if (*s == '\t') aza_add_text(&shown, "→"), s++;
      else aza_add_byte(&shown, (uint8_t)*s++);
    }
    aza_add_byte(&shown, '\n');
  }
  return shown.at ? shown.at : "";
}

// Whether a cell is that one, or in a table in it.
static bool within(const ReadChapter *c, int32_t cell, ReadSpan cells) {
  while (cell >= 0 && !read_span_has(cells, cell)) cell = c->tables[c->cells[cell].table].cell;
  return cell >= 0;
}

// Whatever a chapter is made of, this holds.
static void sound(const ReadChapter *c) {
  int32_t at = 0;
  for (int32_t p = 0; p < c->paragraph_count; p++) {
    const ReadParagraph *q = &c->paragraphs[p];
    CHECK_INT(q->span.from, at);
    CHECK(q->span.to > q->span.from && c->units[q->span.to - 1] == '\n');
    for (int32_t k = q->span.from; k < q->span.to - 1; k++) CHECK(c->units[k] != '\n');
    CHECK(q->left >= 0 && q->right >= 0 && q->left + q->right <= 16 * 36 && q->first >= -q->left && q->size > 0 && q->before >= 0);
    CHECK(q->cell < c->cell_count && q->box < c->box_count && q->beside < c->float_count);
    if (q->cell >= 0) CHECK(p >= c->cells[q->cell].paragraphs.from && p < c->cells[q->cell].paragraphs.to);
    if (q->box >= 0) CHECK(p >= c->boxes[q->box].paragraphs.from && p < c->boxes[q->box].paragraphs.to);
    if (q->beside >= 0) CHECK(p >= c->floats[q->beside].paragraphs.from && p < c->floats[q->beside].paragraphs.to);
    CHECK(q->style >= 0 && q->style < c->style_count);
    at = q->span.to;
  }
  CHECK_INT(c->length, at);
  int32_t out = 0;
  for (int32_t k = 0; k < c->run_count; k++) {
    const ReadRun *r = &c->runs[k];
    CHECK(r->out >= out && r->length > 0 && r->out + r->length <= c->length && r->dom >= 0 && r->dom + r->length <= c->markup->nodes[r->node].count);
    CHECK(!read_is_element(c->markup, r->node));
    out = r->out + r->length;
  }
  for (int32_t k = 0; k < c->styled_count; k++) CHECK(c->styled[k].style < c->style_count && (k ? c->styled[k].at > c->styled[k - 1].at : c->styled[k].at == 0));
  for (int32_t t = 0; t < c->table_count; t++) {
    const ReadTable *it = &c->tables[t];
    CHECK(it->rows > 0 && it->columns > 0 && it->head_rows < it->rows);
    for (int32_t k = it->cells.from; k < it->cells.to; k++) {
      const ReadCell *cell = &c->cells[k];
      CHECK(cell->table == t && cell->row >= 0 && cell->column >= 0 && cell->rows > 0 && cell->columns > 0 && cell->row + cell->rows <= it->rows &&
          cell->column + cell->columns <= it->columns);
      for (int32_t p = cell->paragraphs.from; p < cell->paragraphs.to; p++) CHECK(within(c, c->paragraphs[p].cell, (ReadSpan){k, k + 1}));
    }
    for (int32_t p = it->paragraphs.from; p < it->paragraphs.to; p++) CHECK(within(c, c->paragraphs[p].cell, it->cells));
    CHECK(it->cell < c->cell_count && it->beside < c->float_count);
  }
  for (int32_t k = 0; k < c->link_count; k++) CHECK(c->links[k].span.from <= c->links[k].span.to && (!k || c->links[k].span.from >= c->links[k - 1].span.from));
  for (int32_t k = 0; k < c->ruby_count; k++) CHECK(c->rubies[k].base.from < c->rubies[k].base.to && c->rubies[k].base.to <= c->length && (!k ||
      c->rubies[k].base.from >= c->rubies[k - 1].base.from));
  for (int32_t n = 0; n < c->markup->count; n++) if (c->starts[n] >= 0) CHECK(c->starts[n] <= c->length && c->ends[n] >= 0 && c->ends[n] <= c->length);   // an empty one starts where the next words do, past its end
  const ReadChapterInside *in = read_chapter_inside(c);
  for (int32_t k = 1; k < in->begun_count; k++) CHECK(c->starts[in->begun[k]] >= c->starts[in->begun[k - 1]]);
  // Every unit of the book's own answers to its place and back.
  for (int32_t k = 0; k < c->run_count; k++) {
    ReadPosition p;
    CHECK(read_chapter_position(c, c->runs[k].out, &p));
    CHECK(p.how == READ_IN_TEXT && p.node == c->runs[k].node && p.at == c->runs[k].dom);
    CHECK_INT(read_chapter_offset(c, p), c->runs[k].out);
  }
}

static void page(int line, const char *css, const char *body, const char *want) {
  const ReadChapter *c = made(css, body);
  sound(c);
  const char *is = text_of(c);
  if (strcmp(is, want)) fprintf(stderr, "chapter.c:%d\n", line);
  CHECK_STR(aza_str(is), want);
  aza_snap_drop(c);
}
#define PAGE(css, body, want) page(__LINE__, css, body, want)

static void words(void) {
  PAGE("", "<p>One  two\n three</p> <p> four <b> five</b></p>", "One two three\nfour five\n");
  PAGE("", "<p>a<br/>b<br/></p><pre>x\n  y</pre>", "a⏎b⏎\nx⏎  y\n");
  PAGE("p{white-space:pre-line}", "<p>a  b\n c</p>", "a b⏎c\n");
  PAGE("", "<h1>H</h1><p align='center'>c</p><p style='text-align:right'>r</p>", "[h]H\n[center]c\n[end]r\n");
  PAGE("", "<p hidden='hidden'>no</p><p>yes</p><script>no</script>", "yes\n");
  PAGE(".x::before{content:'\\2014  '} .x::after{content:'!'}", "<p class='x'>a</p>", "\u2014 a!\n");
  PAGE("p.b{break-before:page} p.a{page-break-after:always}", "<p class='b'>1</p><p class='b'>2</p><p class='a'>3</p>", "1\n[page]2\n[ends]3\n");
  PAGE("", "<p dir='rtl'>abc</p><p>שלום</p>", "[rtl]abc\n[rtl]שלום\n");
}

static void letters(void) {
  PAGE("p{text-transform:uppercase}", "<p>straße 1</p>", "STRASSE 1\n");
  PAGE("p{text-transform:uppercase}", "<p lang='tr'>istanbul ılık</p><p lang='el'>Καλημέρα</p>", "İSTANBUL ILIK\nΚΑΛΗΜΕΡΑ\n");
  PAGE("p{text-transform:capitalize}", "<p>'tis don't <b>s</b>top o\u2019clock “élan” 3rd</p><p lang='nl'>het ijsland</p>",
      "'Tis Don't Stop O\u2019clock “Élan” 3rd\nHet IJsland\n");
  PAGE("p{text-transform:lowercase}", "<p lang='tr'>ISI İL</p><p>ΟΔΟΣ</p>", "ısı il\nοδος\n");
  PAGE("", "<p>He said <q>go <q>now</q></q>.</p><p lang='de'><q>ja</q></p><p lang='fr'><q>«oui»</q></p>", "He said “go ‘now’”.\n„ja“\n«oui»\n");
  PAGE("q::before,q::after{content:''}", "<p><q>x</q></p>", "x\n");
  const ReadChapter *c = made("i{letter-spacing:.1em;color:#a00;text-emphasis:sesame} p{word-spacing:2px}", "<p>a<i>b</i><sup>2</sup></p>");
  const ReadTextStyle *s = &c->styles[c->styled[read_chapter_styled(c, 1)].style];
  CHECK(s->italic && s->letters > 1.59f && s->letters < 1.61f && s->words == 2 && s->emphasis == 2 && (s->color & 0xFFFFFF) == 0xAA0000);
  s = &c->styles[c->styled[read_chapter_styled(c, 2)].style];
  CHECK(s->shift > 5.5f && s->shift < 5.7f && s->size == 12 && !s->italic);
  aza_snap_drop(c);
}

static void lists(void) {
  PAGE("", "<ul><li>a<ul><li>b</li></ul></li><li><p>c</p><p>d</p></li></ul>", "[m]•→a\n[m]◦→b\n[m]•→c\nd\n");
  const ReadChapter *c = made("", "<ul><li>a<ul><li>b</li></ul></li></ul><p>c</p>");
  CHECK(c->paragraphs[0].before == 16 && c->paragraphs[1].before == 0 && c->paragraphs[2].before == 16);
  aza_snap_drop(c);
  PAGE("", "<ol start='3' type='A'><li>a</li><li value='28'>b</li></ol><ol type='i'><li>x</li><li>y</li></ol>", "[m]C.→a\n[m]AB.→b\n[m]i.→x\n[m]ii.→y\n");
  PAGE("", "<ol reversed='reversed'><li>a</li><li>b<ol><li>n</li></ol></li><li>c</li></ol>", "[m]3.→a\n[m]2.→b\n[m]1.→n\n[m]1.→c\n");
  PAGE("ul{list-style:none}", "<ul><li>a</li></ul>", "a\n");
}

static void tables(void) {
  PAGE("", "<table><caption>Cap</caption><thead><tr><th>A</th><th>B</th></tr></thead>"
           "<tbody><tr><td rowspan='2'>1</td><td><p>2</p><p>3</p></td></tr><tr><td>4</td></tr></tbody></table>",
       "[center]Cap\n[center c0,0]A\n[center c0,1]B\n[c1,0]1\n[c1,1]2\n[c1,1]3\n[c2,1]4\n");
  // One for the layout only, one that says so, and one in another: blocks.
  PAGE("", "<table><tr><td><h2>T</h2></td><td>x</td></tr></table>", "[h]T\nx\n");
  PAGE("", "<table role='presentation'><tr><td>a</td><td>b</td></tr></table>", "a\nb\n");
  PAGE("", "<table><tr><td><table><tr><th>a</th><td>b</td></tr></table></td><td>c</td></tr></table>", "[center c0,0]a\n[c0,1]b\nc\n");
  // A table in a table, and in a float; one deeper is blocks.
  PAGE("", "<table><tr><th>a</th><td>b<table border='1'><tr><td>c</td><td>d</td></tr></table>e</td></tr></table>", "[center c0,0]a\n[c0,1]b\n[c0,0]c\n[c0,1]d\n[c0,1]e\n");
  PAGE(".s{float:right}", "<div class='s'><table border='1'><tr><td>a</td><td>b</td></tr></table></div><p>c</p>", "[c0,0 float0]a\n[c0,1 float0]b\nc\n");
  PAGE("", "<table border='1'><tr><td><table border='1'><tr><td><table border='1'><tr><td>a</td><td>b</td></tr></table></td><td>c</td></tr></table></td></tr></table>", "[c0,0]a\n[c0,0]b\n[c0,1]c\n");
  PAGE("div{display:table} p{display:table-cell}", "<div><p>a</p><p>b</p></div>", "[c0,0]a\n[c0,1]b\n");
  const ReadChapter *c = made("td{border:1px solid;vertical-align:top} th{background:#eee}",
      "<table style='width:50%'><tr><th colspan='2'>x</th></tr><tr><td>a</td><td align='right'>b</td></tr></table>");
  sound(c);
  CHECK_INT(c->table_count, 1);
  CHECK(c->tables[0].rows == 2 && c->tables[0].columns == 2 && c->tables[0].head_rows == 1 && c->tables[0].wide == 0.5f);
  CHECK(c->cells[0].columns == 2 && c->cells[0].head && (c->cells[0].ground & 0xFFFFFF) == 0xEEEEEE && c->cells[1].edges == 15 && c->cells[1].middle == 0 &&
      c->cells[2].align == READ_END);
  AzaBuf out = {0};
  read_chapter_text(c, (ReadSpan){0, c->length}, &out);
  CHECK_STR(aza_all(&out), "x\na\tb\n");
  aza_free(&out);
  aza_snap_drop(c);
  // Lines round every cell, as the table's `border` asks, unless a cell says otherwise; and only round the table, if that is all it has.
  c = made(".o{border:1px solid}", "<table border='1'><tr><td>a</td><td style='border:none'>b</td></tr></table><table class='o'><tr><td>a</td><td>b</td></tr></table>");
  CHECK(c->cells[0].edges == 15 && c->cells[1].edges == 0 && c->cells[2].edges == (1 | 4 | 8) && c->cells[3].edges == (1 | 2 | 4));
  aza_snap_drop(c);
}

static void readings(void) {
  static const struct { const char *body, *text, *want; } all[] = {
    {"<p><ruby>漢<rt>かん</rt>字<rt>じ</rt></ruby>だ</p>", "漢字だ\n", "漢=かん 字=じ"},
    {"<p>あ<ruby><rb>漢</rb><rb>字</rb><rp>(</rp><rt>かん</rt><rt>じ</rt><rp>)</rp></ruby></p>", "あ漢字\n", "漢=かん 字=じ"},
    {"<p><ruby><rb>漢</rb><rb>字</rb><rt>かんじ</rt></ruby></p>", "漢字\n", "漢字=かんじ"},
    {"<p><ruby>東<rb>京</rb><rtc><rt>とう</rt><rt>きょう</rt></rtc><rtc>Tokyo</rtc></ruby></p>", "東京\n", "東京_Tokyo 東=とう 京=きょう"},
    {"<p><ruby><ruby>東<rt>とう</rt>京<rt>きょう</rt></ruby><rt>Tokyo</rt></ruby></p>", "東京\n", "東京_Tokyo 東=とう 京=きょう"},
    {"<p>x <ruby>\n 漢 <rt> か ん </rt></ruby>\ny</p>", "x 漢 y\n", "漢=か ん"},
  };
  for (size_t k = 0; k < sizeof all / sizeof *all; k++) {
    const ReadChapter *c = made("", all[k].body);
    sound(c);
    CHECK_STR(aza_str(text_of(c)), all[k].text);
    AzaBuf is = {0};
    for (int32_t r = 0; r < c->ruby_count; r++) {
      if (r) aza_add_byte(&is, ' ');
      aza_add_text(&is, utf8(c, c->rubies[r].base));
      aza_add_byte(&is, c->rubies[r].under ? '_' : '=');
      read_add_utf16(&is, c->readings + c->rubies[r].text.from, (size_t)read_span_length(c->rubies[r].text));
    }
    CHECK_STR(aza_all(&is), all[k].want);
    aza_free(&is);
    aza_snap_drop(c);
  }
}

static void beside(void) {
  PAGE(".d{float:left;font-size:3em}", "<p><span class='d'>T</span>he end</p><p>x</p>", "[float0 cap]T\nhe end\nx\n");
  PAGE("p.f::first-letter{float:left;font-size:300%}", "<p class='f'>“The end</p>", "[float0 cap]“T\nhe end\n");
  PAGE(".s{float:right;width:40%}", "<div class='s'><p>a</p><p>b</p></div><p>c</p>", "[float0]a\n[float0]b\nc\n");
  PAGE(".s{float:left;width:100%}", "<div class='s'>a</div><p>c</p>", "a\nc\n");
  PAGE(".n{background:#eee;padding:1em} h2{border-bottom:1px solid}", "<div class='n'><p>a</p><p>b</p></div><h2>c</h2><p>d</p>", "[box0]a\n[box0]b\n[h box1]c\nd\n");
  // What floats in a paragraph's words is set before them, and knows where it stood; its own numbers are small and no large letters. Hidden with what it is in, it is nothing.
  PAGE(".s{float:right;width:40%}", "<p>One <i>two <span class='s'>side</span>three</i></p><p>x</p>", "[float0]side\nOne two three\nx\n");
  PAGE(".n{float:right;font-size:.7em}", "<p><span class='n'>5</span>But thee</p>", "[float0]5\nBut thee\n");
  PAGE(".s{float:left;width:30%}", "<ul><li><span class='s'>a</span>b</li></ul>", "[float0]a\n[m]•→b\n");
  PAGE(".s{float:left}", "<table><tr><th>a</th><td>b <span class='s'>c</span>d</td></tr></table>", "[center c0,0]a\n[c0,1 float0]c\n[c0,1]b d\n");
  PAGE(".s{float:left}", "<p>a <b style='display:none'><i class='s'>b</i></b>c</p>", "a c\n");
  const ReadChapter *in = made(".s{float:right;width:40%}", "<p>One <i>two <span class='s'>side</span>three</i></p><h2>x</h2>");
  CHECK(in->floats[0].inside && in->floats[0].at == 1 && !strcmp(utf8(in, (ReadSpan){in->floats[0].from, in->floats[0].from + 6}), " three"));
  // A stretch marked across it, and one that ends in it.
  ReadSpan marked;
  CHECK(read_chapter_find(in, AZA_STR("epubcfi(/6/2!/4/2,/1:0,/2/3:5)"), &marked) && !strcmp(utf8(in, marked), "One two three"));
  CHECK(read_chapter_find(in, AZA_STR("epubcfi(/6/2!/4/2,/1:0,/2/2/1:4)"), &marked) && marked.to > marked.from);
  aza_snap_drop(in);
  // Side by side without a space, but far from each other.
  PAGE(".p{position:absolute;right:0}", "<p><span class='p'>[Pg 2]</span>She had</p><p>re<span class='p'>[Pg 3]</span>ason</p>", "[Pg 2] She had\nre [Pg 3] ason\n");
  PAGE(".t{display:inline-block;width:27px}", "<p><span class='t'>1.</span>Find it</p>", "1. Find it\n");
  PAGE("div{display:flex}", "<div><span>Serves 4</span><span>40 min</span></div>", "Serves 4 \u2003 40 min\n");
  PAGE("abbr{font-variant:all-small-caps}", "<p>400 <abbr>BC</abbr></p>", "400 bc\n");
  const ReadChapter *c = made(".d{float:left;font-size:3em}", "<p><span class='d'>T</span>he <i>end</i></p><p><span class='d'>I</span> am</p>");
  uint16_t said[64];
  AzaBuf out = {0};
  read_chapter_words(c, (ReadSpan){0, c->length}, said);
  read_add_utf16(&out, said, (size_t)c->length);
  CHECK_STR(aza_all(&out), "T\u00ADhe end I am ");
  aza_clear(&out);
  read_chapter_text(c, (ReadSpan){0, c->length}, &out);
  CHECK_STR(aza_all(&out), "The end\nI am\n");
  aza_free(&out);
  CHECK(c->styles[c->styled[0].style].size == 48 && c->floats[0].at == 1 && c->floats[0].wide == 0);
  aza_snap_drop(c);
  c = made(".n{border:2px solid #00f;margin:0 1em;padding:8px}", "<div class='n'><p>a</p></div>");
  CHECK(c->boxes[0].edges == 15 && c->boxes[0].thick[3] == 2 && c->boxes[0].over == 8 && c->boxes[0].left == 16 && c->paragraphs[0].left == 26 &&
      (c->boxes[0].edge[3] & 0xFFFFFF) == 0xFF);
  aza_snap_drop(c);
  // A border at one side is as thick and as coloured as it alone; a bar at the side has no room above it.
  c = made(".n{border:1px solid #bbb;border-left:6px solid #00f;padding:0 1em} blockquote{border-left:3px solid;padding-left:1em}", "<div class='n'><p>a</p></div><blockquote><p>b</p></blockquote>");
  CHECK(c->boxes[0].thick[3] == 6 * 16 / 16.f && c->boxes[0].thick[0] == 1 && (c->boxes[0].edge[3] & 0xFFFFFF) == 0xFF && (c->boxes[0].edge[1] & 0xFFFFFF) == 0xBBBBBB);
  CHECK(c->boxes[1].edges == 8 && c->boxes[1].over == 0 && c->boxes[1].under == 0);
  aza_snap_drop(c);
  // Verse isn't filled out, nor are its words broken.
  c = made("p{text-align:left;padding-left:2em;text-indent:-2em}", "<p>The wind came over the water</p>");
  CHECK(c->paragraphs[0].align == READ_START && !c->paragraphs[0].hyphens);
  aza_snap_drop(c);
}

static void notes(void) {
  const char *body = "<p>Word<a epub:type='noteref' href='#n1'>1</a> more<sup><a id='r2' href='one.xhtml#n2'>2</a></sup> and <a href='#n3'>plain</a>, "
                     "<sup><a href='two.xhtml#x'>3</a></sup>.</p>"
                     "<aside epub:type='footnote' id='n1'><p>First.</p></aside><ol><li id='n2'><p>Second. <a href='#r2'>back</a></p></li><li id='n3'>Third.</li></ol>"
                     "<aside epub:type='footnote' id='n9'>Nobody asks.</aside>";
  const ReadChapter *c = made("aside{display:none}", body);
  sound(c);
  CHECK_STR(aza_str(text_of(c)), "Word1 more2 and plain, 3.\n[aside]First.\n[m]1.→Second. back\n[m]2.→Third.\n");
  CHECK_INT(c->note_count, 3);
  CHECK(c->notes[0].link == 0 && c->notes[0].marked && c->notes[0].part == 0 && c->notes[0].paragraphs.from == 1 && c->notes[0].paragraphs.to == 2);
  CHECK(c->notes[1].link == 1 && !c->notes[1].marked && c->notes[1].paragraphs.from == 2 && c->notes[1].paragraphs.to == 3);
  CHECK(c->notes[2].link == 3 && c->notes[2].part == -1);
  CHECK_STR(c->links[0].path, "text/one.xhtml");
  CHECK_STR(c->links[0].fragment, "n1");
  CHECK(c->links[0].span.from == 4 && c->links[0].span.to == 5 && read_chapter_link(c, 4) == 0 && read_chapter_link(c, 5) < 0);
  ReadSpan p;
  CHECK(read_chapter_note(c, AZA_STR("n2"), AZA_STR("text/one.xhtml"), &p) && p.from == 2);
  CHECK(!read_chapter_note(c, AZA_STR("n3"), AZA_STR("text/one.xhtml"), &p) && read_chapter_note(c, AZA_STR("n3"), AZA_NONE, &p));
  CHECK(!read_chapter_note(c, AZA_STR("r2"), AZA_STR("text/one.xhtml"), &p));
  CHECK_INT(read_chapter_id(c, AZA_STR("n1")), c->paragraphs[1].span.from);
  CHECK_INT(read_chapter_id(c, AZA_STR("nowhere")), -1);
  aza_snap_drop(c);
  // One hidden that is no <aside>, and an <aside> nobody hides that nobody leads to.
  PAGE("", "<p><a epub:type='noteref' href='#a'>*</a></p><div hidden='hidden' id='a' role='doc-footnote'>Said.</div><div hidden='hidden' role='doc-footnote'>No.</div>", "*\n[aside]Said.\n");
  c = made("", "<p>x</p><p><a name='old'/>y</p>");
  CHECK_INT(read_chapter_id(c, AZA_STR("old")), 2);
  aza_snap_drop(c);
}

static void mathematics(void) {
  PAGE("", "<p>So <math><mi>x</mi><mo>=</mo><msup><mi>y</mi><mn>2</mn></msup></math>.</p>", "So x\u2009=\u2009y2.\n");
  PAGE("", "<math display='block'><mfrac><mrow><mi>a</mi><mo>+</mo><mi>b</mi></mrow><mn>2</mn></mfrac></math>", "(a\u2009+\u2009b)/2\n");
  PAGE("", "<p><math><semantics><mrow><mo>-</mo><msqrt><mi>x</mi></msqrt></mrow><annotation>-\\sqrt x</annotation></semantics></math></p>", "-√(x)\n");
}

static void upright(void) {
  const ReadChapter *c = made(".t{text-combine-upright:all} b{text-orientation:upright} p{margin:1em 0 2em 0} html,body{writing-mode:vertical-rl}",
      "<p>昭和<span class='t'>52</span>年<b>A</b></p>");
  sound(c);
  CHECK(c->vertical && c->paragraphs[0].left == 16 && c->paragraphs[0].right == 32 && c->paragraphs[0].before == 0);
  CHECK(c->styles[c->styled[read_chapter_styled(c, 2)].style].combine && c->styles[c->styled[read_chapter_styled(c, 5)].style].upright);
  aza_snap_drop(c);
}

static void places(void) {
  const ReadChapter *c = made("", "<p>One <i>two</i> three</p><hr/><p>four</p>");
  AzaBuf out = {0};
  read_chapter_anchor(c, 5, &out);
  CHECK_STR(aza_all(&out), "epubcfi(/6/2!/4/2/2/1:1)");
  ReadSpan s;
  CHECK(read_chapter_find(c, aza_all(&out), &s) && s.from == 5 && s.to == 5);
  aza_clear(&out);
  CHECK(read_chapter_anchor_of(c, (ReadSpan){2, 10}, &out));
  CHECK_STR(aza_all(&out), "epubcfi(/6/2!/4/2,/1:2,/3:3)");
  CHECK(read_chapter_find(c, aza_all(&out), &s) && s.from == 2 && s.to == 10);
  aza_clear(&out);
  read_chapter_anchor(c, 14, &out);
  CHECK_STR(aza_all(&out), "epubcfi(/6/2!/4/4)");
  CHECK(!read_chapter_find(c, AZA_STR("epubcfi(/6/4!/4/2/1:0)"), &s));
  CHECK(!read_chapter_find(c, AZA_STR("nonsense"), &s));
  CHECK(read_chapter_find(c, AZA_STR("epubcfi(/6/2!/4/88/7:99)"), &s) && s.from >= 0 && s.from <= c->length);
  aza_free(&out);
  aza_snap_drop(c);
}

// Whatever a book nests or repeats takes no more than its size: deep, wide, and made of noise.
static void hostile(void) {
  static const char *const bits[] = {"<p>", "</p>", "<table>", "</table>", "<tr>", "</tr>", "<td colspan='900' rowspan='0'>", "<td rowspan='9'>", "</td>", "<ruby>", "</ruby>",
      "<rb>", "</rb>", "<rt>", "</rt>", "<rtc>",
    "<ul>", "<li>", "</li>", "</ul>", "<div class='f'>", "</div>", "<span class='f'>", "</span>", "<q>", "</q>", "a b", " ", "漢", "&#x301;", "<br/>",
        "<aside epub:type='footnote' id='a'>", "</aside>",
    "<a href='#a'>", "</a>", "<math>", "<mfrac>", "<mi>x</mi>", "</mfrac>", "</math>", "<pre>\n", "</pre>", "<div class='b'>", "<hr/>", "<svg>", "<image/>", "</svg>",
        "<caption>", "</caption>", "ß", "\n", "<h1>", "</h1>"};
  int32_t rounds = getenv("ROUNDS") ? atoi(getenv("ROUNDS")) : 512;   // more of them once, under the sanitizers
  uint64_t seed = 1;
  for (int32_t round = 0; round < rounds; round++) {
    AzaBuf body = {0};
    for (int32_t k = 0; k < 128; k++) {
      seed = seed * 6364136223846793005u + 1442695040888963407u;
      aza_add_text(&body, bits[(seed >> 33) % (sizeof bits / sizeof *bits)]);
    }
    const ReadChapter *c = made(".f{float:left;width:30%} .b{border:1px solid;background:#ddd;margin:-3em 0 0 40em} p::first-letter{float:left;font-size:4em} "
                                "li{text-transform:uppercase} td{text-transform:capitalize}"
                                "div{display:table} span{display:table-cell} q{writing-mode:vertical-rl}", body.at);
    sound(c);
    if (aza_failures) { fprintf(stderr, "%s\n", body.at); exit(1); }
    aza_free(&body);
    aza_snap_drop(c);
  }
  // A page that is no page: without a body, or only a drawing.
  static const char *const bare[] = {"<foo>a<b style='float:left'>b</b><ul><li>c</li></ul></foo>", "<svg xmlns='http://www.w3.org/2000/svg'><image/></svg>", "<img/>", "<br/>", "<math><mi>x</mi></math>"};
  for (size_t k = 0; k < sizeof bare / sizeof *bare; k++) {
    ReadNames *names = read_names_new();
    static ReadPart part = {.path = AZA_STR("a.svg"), .linear = true};
    ReadEpub *book = aza_snap_new(sizeof *book, NULL);
    book->parts = &part, book->part_count = 1, book->names = names;
    const ReadMarkup *m = read_markup(aza_str(bare[k]), names, false);
    ReadSheet *sheet = read_sheet_new(names);
    ReadLook look = plain_look();
    const ReadChapter *c = read_chapter(book, 0, m, sheet, &look);
    if (c) sound(c);
    aza_snap_drop(c), aza_snap_drop(sheet), aza_snap_drop(m), aza_snap_drop(book), aza_snap_drop(names);
  }
  static const char *const deep[][2] = {{"<div>", "</div>"}, {"<table><tr><td>", "</td></tr></table>"}, {"<ruby>x<rt>y</rt>", "</ruby>"}, {"<ul><li>", "</li></ul>"},
      {"<span class='f'>", "</span>"}, {"<b><img alt='w'/>", "</b>"}, {"<blockquote class='b'>", "</blockquote>"}};
  for (size_t k = 0; k < sizeof deep / sizeof *deep; k++) {
    AzaBuf body = {0};
    for (int32_t i = 0; i < 4096; i++) aza_add_text(&body, deep[k][0]);
    aza_add_text(&body, "word");
    for (int32_t i = 0; i < 4096; i++) aza_add_text(&body, deep[k][1]);
    const ReadChapter *c = made(".f{float:left} .b{border:1px solid}", body.at);
    sound(c);
    aza_free(&body);
    aza_snap_drop(c);
  }
}

// ---- whole books, beside the Swift's

typedef struct { const int32_t *at, *end; } Words;
static int32_t next_of(Words *w) { CHECK(w->at < w->end); return *w->at++; }
static float real_of(Words *w) { int32_t n = next_of(w); float f; memcpy(&f, &n, 4); return f; }

// The next so many units that are the book's own words: no white space, picture or bullet.
static int32_t ahead(const uint16_t *units, int32_t length, int32_t at, int32_t to, uint16_t *out, int32_t most) {
  int32_t n = 0;
  for (; at < length && at < to && n < most; at++) {
    uint16_t u = units[at];
    if (u > 0x20 && u != 0xA0 && u != 0x2028 && u != 0x2029 && u != 0xFFFC && u != 0x2022 && u != 0x25E6 && u != 0x25AA && u != 0x3000 && u != 0x85 && !(u >= 0x2000 &&
        u <= 0x200A)) out[n++] = u;
  }
  return n;
}

// A few places of every invented book (bench/books.py makes them), as the Swift named them, and the words it opened them at.
static void kept(void) {
  const char *books = getenv("BOOKS") ? getenv("BOOKS") : "../.build/books";
  AzaBuf all = {0};
  CHECK(aza_read_file(&all, "tests/vectors/chapter.txt", NULL));
  if (!aza_exists(books)) return;
  ReadLook look = plain_look();
  const ReadEpub *book = NULL;
  const ReadSource *source = NULL;
  const ReadChapter *c = NULL;
  AzaStr open = AZA_NONE, rest = aza_all(&all);
  int64_t part = -1;
  for (AzaStr line; (line = aza_split(&rest, AZA_STR("\n"))).length;) {
    AzaStr name = aza_split(&line, AZA_STR("\t")), number = aza_split(&line, AZA_STR("\t")), cfi = aza_split(&line, AZA_STR("\t"));
    if (!aza_same(name, open)) {
      aza_snap_drop(c), aza_snap_drop(source), aza_snap_drop(book);
      char path[1024];
      AzaError error = {0};
      snprintf(path, sizeof path, "%s/%.*s.epub", books, AZA_ARG(name));
      book = read_epub(path, &error);
      CHECK(book);
      if (!book) return;
      source = read_source(book, 1);
      open = name;
      c = NULL;
    }
    int64_t of = -1;
    CHECK(aza_int(number, &of));
    if (!c || of != part) { aza_snap_drop(c); c = read_source_chapter(source, (int32_t)of, &look); part = of; }
    ReadSpan at = {0};
    uint16_t words_[16];
    CHECK(c && read_chapter_find(c, cfi, &at));
    AzaBuf is = {0};
    read_add_utf16(&is, words_, (size_t)ahead(c->units, c->length, at.from, c->length, words_, (int32_t)read_to_utf16(line, NULL)));
    CHECK(aza_same(aza_all(&is), line));
    aza_free(&is);
  }
  aza_snap_drop(c), aza_snap_drop(source), aza_snap_drop(book);
  aza_free(&all);
}

static bool beside_swift(const char *books, const char *vectors, AzaStr name) {
  char path[1024];
  AzaError error = {0};
  AzaBuf bytes = {0};
  snprintf(path, sizeof path, "%s/%.*s.bin", vectors, AZA_ARG(name));
  CHECK(aza_read_file(&bytes, path, NULL));
  Words w = {(const int32_t *)(const void *)bytes.at, (const int32_t *)(const void *)(bytes.at + bytes.length)};
  snprintf(path, sizeof path, "%s/%.*s.epub", books, AZA_ARG(name));
  const ReadEpub *book = read_epub(path, &error);
  CHECK(book);
  const ReadSource *source = read_source(book, 1);
  ReadLook look = plain_look();
  look.size = 18;
  snprintf(look.language, sizeof look.language, "%.2s", book->language.length ? book->language.at : "en");
  int32_t parts = next_of(&w), places_ = 0, moved = 0, renamed = 0, texts = 0, same = 0, blocks = 0, other_blocks = 0, styles = 0, tell = 0;
  CHECK_INT(book->part_count, parts);
  for (int32_t part = 0; part < parts; part++) {
    int32_t length = next_of(&w);
    const ReadChapter *c = read_source_chapter(source, part, &look);
    if (length < 0) { aza_snap_drop(c); continue; }   // the Swift couldn't read it
    CHECK(c);
    sound(c);
    const uint16_t *units = (const uint16_t *)(const void *)w.at;
    w.at += (length + 1) / 2;
    uint16_t *a = aza_alloc_many((size_t)length + 1, 2), *b = aza_alloc_many((size_t)c->length + 1, 2);
    int32_t an = ahead(units, length, 0, length, a, length), bn = ahead(c->units, c->length, 0, c->length, b, c->length);
    if (an != bn || memcmp(a, b, (size_t)an * 2)) {
      texts++;
      int32_t k = 0;
      while (k < an && k < bn && a[k] == b[k]) k++;
      if (tell++ < 8) fprintf(stderr, "  part %d: other words from %d of %d, %d: %04x %04x\n", part, k, an, bn, k < an ? a[k] : 0, k < bn ? b[k] : 0);
    }
    free(a), free(b);
    bool exact = length == c->length && !memcmp(units, c->units, (size_t)length * 2);
    int32_t runs = next_of(&w);
    exact &= runs == c->run_count && !memcmp(w.at, c->runs, (size_t)runs * sizeof(ReadRun));
    w.at += runs * 4;
    int32_t nodes = next_of(&w);
    CHECK_INT(nodes, c->markup->count);
    exact &= !memcmp(w.at, c->starts, (size_t)nodes * 4) && !memcmp(w.at + nodes, c->ends, (size_t)nodes * 4);
    w.at += nodes * 2;
    same += exact;
    if (!exact && tell++ < 8) fprintf(stderr, "  part %d: not to the unit the same (%d units, %d)\n", part, length, c->length);
    int32_t paragraphs = next_of(&w);
    for (int32_t p = 0; p < paragraphs; p++) {
      int32_t from = next_of(&w), to = next_of(&w), align = next_of(&w);
      float left = real_of(&w), right = real_of(&w), first = real_of(&w), before = real_of(&w), size = real_of(&w), leading = real_of(&w);
      int32_t flags = next_of(&w);
      if (paragraphs != c->paragraph_count) continue;
      const ReadParagraph *q = &c->paragraphs[p];
      int32_t mine = (q->hyphens ? 1 : 0) | (q->marker ? 2 : 0) | (q->heading ? 4 : 0) | (q->pre ? 8 : 0) | (q->right_to_left ? 16 : 0) | (q->plain ? 32 : 0);
      static const int32_t aligns[] = {READ_START, READ_CENTER, READ_END, READ_JUSTIFIED};
#define NEAR(x, y) (fabsf((x) - (y)) < 0.01f)
      blocks++;
      if (from != q->span.from || to != q->span.to || aligns[align] != (int32_t)q->align || !NEAR(left, q->left) || !NEAR(right, q->right) || !NEAR(first, q->first) ||
          !NEAR(before, q->before) ||
          !NEAR(size, q->size) || !NEAR(leading, q->leading) || flags != mine) {
        other_blocks++;
        if (tell++ < 8) fprintf(stderr, "  part %d paragraph %d: %d-%d align %d left %g right %g first %g before %g size %g leading %g flags %d, "
                                        "now %d-%d %d %g %g %g %g %g %g %d\n", part, p, from, to, align, (double)left,
                                (double)right, (double)first, (double)before, (double)size, (double)leading, flags, q->span.from, q->span.to, q->align, (double)q->left,
                                    (double)q->right, (double)q->first, (double)q->before,
                                (double)q->size, (double)q->leading, mine);
      }
    }
    int32_t styled = next_of(&w);
    for (int32_t k = 0; k < styled; k++) {
      int32_t at = next_of(&w);
      float size = real_of(&w), shift = real_of(&w);
      int32_t flags = next_of(&w);
      if (!exact || !c->styled_count) continue;
      const ReadTextStyle *s = &c->styles[c->styled[read_chapter_styled(c, at)].style];
      int32_t mine = (s->bold ? 1 : 0) | (s->italic ? 2 : 0) | (s->mono ? 4 : 0) | (s->small_caps ? 8 : 0) | (s->underline ? 16 : 0) |
                     (s->strike ? 32 : 0) | (s->link >= 0 ? 64 : 0);
      if (!NEAR(size, s->size) || !NEAR(shift, s->shift) || flags != mine) { styles++; if (tell++ < 8) fprintf(stderr, "  part %d style at %d: %g %g %d, now %g %g %d\n", part,
          at, (double)size, (double)shift, flags, (double)s->size, (double)s->shift, mine); }
    }
    int32_t pictures = next_of(&w);
    w.at += pictures;
    int32_t found = next_of(&w);
    for (int32_t k = 0; k < found; k++) {
      int32_t n = next_of(&w);
      AzaStr cfi = aza_bytes(w.at, (size_t)n);
      w.at += (n + 3) / 4;
      int32_t from = next_of(&w), to = next_of(&w);
      ReadSpan now;
      uint16_t x[128], y[128];
      places_++;
      if (!read_chapter_find(c, cfi, &now)) { moved++; continue; }
      int32_t most = to < 0 ? 20 : 128, xn = ahead(units, length, from, to < 0 ? length : to, x, most), yn = ahead(c->units, c->length, now.from, to < 0 ? c->length : now.to, y,
          most);
      if (xn != yn || memcmp(x, y, (size_t)xn * 2)) {
        moved++;
        if (tell++ < 8) fprintf(stderr, "  part %d %.*s moved: %d-%d, now %d-%d\n", part, AZA_ARG(cfi), from, to, now.from,
          now.to);
        continue;
      }
      AzaBuf again = {0};
      if (to < 0) read_chapter_anchor(c, now.from, &again); else read_chapter_anchor_of(c, now, &again);
      if (!aza_same(aza_all(&again), cfi)) { renamed++; if (tell++ < 8) fprintf(stderr, "  part %d %.*s is now %.*s\n", part, AZA_ARG(cfi), AZA_ARG(aza_all(&again))); }
      aza_free(&again);
    }
    aza_snap_drop(c);
  }
  printf("%.*s: %d places, %d moved, %d named otherwise; %d chapters, %d with other words, %d the same to the unit; %d paragraphs, %d set otherwise; %d styles otherwise\n",
      AZA_ARG(name), places_, moved, renamed, parts, texts, same,
         blocks, other_blocks, styles);
  aza_snap_drop(source);
  aza_snap_drop(book);
  aza_free(&bytes);
  return !moved && !texts;
}

// One part of a book, a paragraph a line, with where it stands: to be looked at.
static void look_at(const char *path, int32_t part) {
  AzaError error = {0};
  const ReadEpub *book = read_epub(path, &error);
  if (!book) { fprintf(stderr, "%s\n", error.message); return; }
  const ReadSource *source = read_source(book, 1);
  ReadLook look = plain_look();
  const ReadChapter *c = read_source_chapter(source, part, &look);
  if (c) {
    AzaStr rest = aza_str(text_of(c));
    for (int32_t p = 0; p < c->paragraph_count; p++) {
      const ReadParagraph *q = &c->paragraphs[p];
      AzaStr line = aza_split(&rest, AZA_STR("\n"));
      printf("%3d %6g %4g %4g %5g %4g %d  %.*s\n", p, (double)q->before, (double)q->left, (double)q->right, (double)q->first, (double)q->size, q->align,
          (int)(line.length > 90 ? 90 : line.length), line.at);
    }
  }
  aza_snap_drop(c), aza_snap_drop(source), aza_snap_drop(book);
}

int main(int count, char **arguments) {
  if (count == 3) { look_at(arguments[1], atoi(arguments[2])); return 0; }
  if (count == 4) {
    bool well = true;
    for (AzaStr rest = aza_str(arguments[3]); rest.length;) well &= beside_swift(arguments[1], arguments[2], aza_split(&rest, AZA_STR(",")));
    return DONE() || !well;
  }
  RUN(words);
  RUN(letters);
  RUN(lists);
  RUN(tables);
  RUN(readings);
  RUN(beside);
  RUN(notes);
  RUN(mathematics);
  RUN(upright);
  RUN(places);
  RUN(hostile);
  RUN(kept);
  aza_free(&shown);
  return DONE();
}
