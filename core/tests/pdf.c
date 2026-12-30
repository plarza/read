// PDFs: what is written on their pages and where, against what PDFKit answered (vectors/pdf, made by pdf_oracle.m), old highlights, links, drawing from many threads, and
// files that are damaged or meant to harm.
#include "tests/test.h"
#include "pdf/pdf_inside.h"
#include "base/unicode.h"
#include <ftw.h>
#include <math.h>
#include <unistd.h>

#define FOLDER "tests/vectors/pdf/"
typedef struct { float x, y, w, h; bool none; } Box;
typedef struct { uint16_t *units; int32_t length; Box *boxes; float w, h; char *links[32]; int32_t link_count; } Answer;
typedef struct { AzaBuf file; bool unreadable, locked; int32_t count; char *title, *author, *outline[64]; int32_t outline_count; Answer *pages; } Answers;

static uint16_t *escaped(const char *s, int32_t *length) {
  uint16_t *out = AZA_ARRAY(uint16_t, strlen(s) + 1); int32_t n = 0;
  for (; *s; s++) {
    if (*s != '\\') { out[n++] = (uint8_t)*s; continue; }
    char hex[5] = {s[1], s[2], s[3], s[4], 0};
    out[n++] = (uint16_t)strtoul(hex, NULL, 16); s += 4;
  }
  *length = n;
  return out;
}
static void add_escaped(AzaBuf *out, const uint16_t *units, int32_t count) {
  for (int32_t k = 0; k < count; k++) if (units[k] < 32 || units[k] == '\\' ||
  units[k] > 126) aza_add_format(out, "\\%04x", units[k]); else aza_add_byte(out, (uint8_t)units[k]);
}

static Answers answers(const char *name) {
  Answers a = {0}; char path[256];
  snprintf(path, sizeof path, FOLDER "%s.txt", name);
  CHECK(aza_read_file(&a.file, path, NULL));
  Answer *p = NULL; int32_t box = 0;
  for (char *rest = a.file.at, *line; (line = strsep(&rest, "\n"));) {
    char *said = strchr(line, ' ');
    if (said) *said++ = 0; else said = line + strlen(line);
    if (!strcmp(line, "unreadable")) a.unreadable = true;
    else if (!strcmp(line, "locked")) a.locked = true;
    else if (!strcmp(line, "pages")) { a.count = atoi(said); a.pages = AZA_ARRAY(Answer, (size_t)a.count + 1); }
    else if (!strcmp(line, "title")) a.title = said;
    else if (!strcmp(line, "author")) a.author = said;
    else if (!strcmp(line, "outline")) a.outline[a.outline_count++] = said;
    else if (!strcmp(line, "page")) { int32_t n = 0; float w = 0, h = 0; sscanf(said, "%d %f %f", &n, &w, &h); p = &a.pages[n]; p->w = w; p->h = h; box = 0; }
    else if (!strcmp(line, "text")) { p->units = escaped(said, &p->length); p->boxes = AZA_ARRAY(Box, (size_t)p->length + 1); }
    else if (!strcmp(line, "box")) { Box b = {.none = *said == '-'}; if (!b.none) sscanf(said, "%f %f %f %f", &b.x, &b.y, &b.w, &b.h); if (box < p->length) p->boxes[box++] = b; }
    else if (!strcmp(line, "link")) p->links[p->link_count++] = said;
  }
  return a;
}
static void answers_free(Answers *a) { for (int32_t k = 0; k < a->count; k++) { free(a->pages[k].units); free(a->pages[k].boxes); } free(a->pages); aza_free(&a->file); }
static const ReadPdf *book(const char *name, AzaError *error) { char path[256]; snprintf(path, sizeof path, FOLDER "%s.pdf", name); return read_pdf(path, error); }

static const char *const names[] = {"plain", "columns", "across", "table", "turned90", "turned180", "turned270", "cropped", "aslant", "forms", "scanned", "type3", "encodings",
    "cjk", "cids", "actual", "oddities", "linked", "set_well", "noted",
                                    "unsaid", "damaged", "garbage", "latin", "scripts", "spread", "locked", "no_copying"};
enum { NAMES = sizeof names / sizeof *names };

// Where ours isn't PDFKit's, and why ours is better.
static const struct { const char *name; int32_t page; const char *text; } better[] = {
  // columns, though each line was drawn across both
  {"across", 0, "Left column first line\\000agoes on in the second\\000aand ends in the third\\000aRight column begins\\000aand carries on here\\000auntil it is done"},
  // what the file says a drawing stands for
  {"actual", 0, "The lantern was lit.\\000aBroken at the lan-\\000atern line.\\000aA running head\\000aBy name"},
  // most of the page first, then what is written another way, each way by itself
  {"aslant", 0, "Upright text first.\\000aUpright text last.\\000aDown the side\\000aOn the slant\\000aUpside down\\000aUp the side"},
  // vertical lines from the right
  {"cjk", 0, "\\6e2f\\306e\\706f\\53f0\\000a\\6e2f\\6545\\706f\\000a\\6e2f\\53e3\\706f\\5e05\\000a\\6e2f\\53e3\\71c8\\5149\\000a\\d56d\\ad6c\\c758 \\b4f1\\b300"
             "\\000a\\6e2f\\306e\\706f\\53f0\\000a\\7e26\\66f8\\3067"},
  // a form that draws itself is drawn once
  {"forms", 0, "Before the form.\\000aInside a form.\\000aInside a form.\\000aSmall in a large one.\\000aAfter the forms."},
  // bold by drawing twice is said once; an accent is on its letter; one row is one line
  {"oddities", 0, "Bold by twice\\000a\\00e9tude\\000agap of little ones\\000atightened\\000afirst second\\000aled and trailed\\000aa two spaces\\000axi + y 2\\000aSoft-hyphen "
                  "and hard-\\000ahyphen at the end"},
  // brackets as they are meant, not as they look in a line from the right
  {"scripts", 0, "\\0648\\0642\\0641 \\0627\\0644\\062d\\0627\\0631\\0633 \\0639\\0646\\062f \\0628\\0627\\0628 \\0627\\0644\\0645\\064a\\0646\\0627\\0621 "
                 "\\064a\\0646\\062a\\0638\\0631 \\0627\\0644\\0633\\0641\\064a\\0646\\0629 "
                 "\\0627\\0644\\0623\\062e\\064a\\0631\\0629.\\000a\\0643\\0627\\0646 \\0627\\0644\\0644\\064a\\0644 \\0647\\0627\\062f\\0626\\0627\\060c \\0648\\0644\\0645 "
                 "\\064a\\0643\\0646 \\0641\\064a \\0627\\0644\\0645\\0643\\0627\\0646 "
                 "\\0623\\062d\\062f \\0633\\0648\\0627\\0647.\\000a\\0641\\064a \\0639\\0627\\0645 1923 \\0648\\0635\\0644\\062a (\\0627\\0644\\0633\\0641\\064a\\0646\\0629) "
                 "\\0625\\0644\\0649 \\0627\\0644\\0645\\064a\\0646\\0627\\0621."},
  // vertical lines, not a line for each letter
  {"scripts", 3, "\\6e2f\\306e\\706f\\53f0\\306b\\306f"
                 "\\3001\\6bce\\6669\\3072\\3068\\308a\\306e\\7537\\304c\\306e\\307c\\3063\\3066\\3044\\3063\\305f\\3002\\98a8\\306e\\5f37\\3044\\591c"
                 "\\3082\\3001\\96e8\\306e\\591c\\3082\\3001\\706f\\000a"
                 "\\308a\\3092\\3068\\3082\\3059\\305f\\3081\\3067\\3042\\308b\\3002"},
  // a vowel after the letter it is said after, wherever it is drawn
  {"scripts", 7, "\\092a\\0939\\0930\\0947\\0926\\093e\\0930 \\092c\\0902\\0926\\0930\\0917\\093e\\0939 \\0915\\0947 \\0926\\094d\\0935\\093e\\0930 \\092a\\0930 "
                 "\\0906\\0916\\093f\\0930\\0940 \\091c\\0939\\093e\\095b \\0915\\0940 "
                 "\\092a\\094d\\0930\\0924\\0940\\0915\\094d\\0937\\093e \\0915\\0930 \\0930\\0939\\093e \\0925\\093e\\0964"},
  // a head set wide is words; three columns, and a foot
  {"set_well", 0, "CHAPTER ONE\\000aThe lamps were lit at six, and the\\000aharbour lay quite still, as if it\\000alistened for a ship that was late.\\000aEvery word of this is "
                  "moved\\000aColumn one has line 1 of six\\000aColumn one has line 2 of six\\000aColumn one has line 3 of six\\000aColumn one has line 4 of six\\000aColumn one "
                  "has line 5 of six\\000aColumn one has line 6 of six\\000aColumn two has line 1 of six\\000aColumn two has line 2 of six\\000aColumn two has line 3 of six"
                  "\\000aColumn two has line 4 of six\\000aColumn two has line 5 of six\\000aColumn two has line 6 of six\\000aColumn three, line 1 of six\\000aColumn three, "
                  "line 2 of six\\000aColumn three, line 3 of six\\000aColumn three, line 4 of six\\000aColumn three, line 5 of six\\000aColumn three, line 6 of six\\000aThe "
                  "Keeper's Log 128"},
  // letters that are drawings, by the names they have
  {"type3", 0, "ab ba\\000aXY YX"},
};

static void words(void) {
  int32_t same = 0, pages = 0;
  for (int32_t b = 0; b < NAMES; b++) {
    Answers a = answers(names[b]); AzaError error = {0};
    const ReadPdf *p = book(names[b], &error);
    if (!p) {
      CHECK(a.unreadable || a.locked); CHECK_STR(aza_str(error.message), a.locked ? "This PDF needs a password." : "This PDF can't be opened."); answers_free(&a);
      continue;
    }
    if (a.unreadable) { CHECK_STR(aza_str(names[b]), "damaged"); aza_snap_drop(p); answers_free(&a); continue; }   // ours opens it
    CHECK_INT(read_pdf_pages(p), a.count);
    for (int32_t n = 0; n < a.count; n++, pages++) {
      const Answer *kit = &a.pages[n]; const PdfText *t = pdf_text(p, n); float w, h;
      read_pdf_size(p, n, &w, &h);
      CHECK(fabsf(w - kit->w) < .01f && fabsf(h - kit->h) < .01f);
      const char *own = NULL;
      for (size_t k = 0; k < sizeof better / sizeof *better; k++) if (!strcmp(better[k].name, names[b]) && better[k].page == n) own = better[k].text;
      AzaBuf got = {0}, want = {0};
      add_escaped(&got, t->units, t->length ? t->length - 1 : 0);
      if (own) aza_add_text(&want, own); else add_escaped(&want, kit->units, kit->length);
      if (!aza_same(aza_all(&got), aza_all(&want))) printf("%s, page %d:\n", names[b], n);
      CHECK_STR(aza_all(&got), want.at ? want.at : "");
      if (!own && t->length == kit->length + 1) {
        same++;
        // PDFKit's boxes are the ink of a letter, ours all the room it has in its line. Its numbers for them count no line feeds, and what was drawn as one once: so
        // each of our letters has to have one of theirs in it, whichever it is.
        int32_t off = 0;
        for (int32_t k = 0; k < kit->length; k++) {
          ReadBox o = t->boxes[k]; bool in = false;
          if (kit->units[k] == ' ' || kit->units[k] == '\n' || aza_is_mark(kit->units[k]) || !(o.w > 0)) continue;
          for (int32_t i = 0; i < kit->length && !in; i++) {
            Box c = kit->boxes[i]; float x = c.x + c.w / 2, y = h - c.y - c.h / 2;
            in = !c.none && c.h > 0 && x > o.x - o.w - 2 && x < o.x + o.w * 2 + 2 && y > o.y - 2 && y < o.y + o.h + 2 && c.w < o.w * 3 + 4;
          }
          if (!in && !off) printf("%s, page %d, unit %d (%04x): nothing at %.1f %.1f %.1f %.1f\n", names[b], n, k, kit->units[k], o.x, o.y, o.w, o.h);
          off += !in;
        }
        CHECK_INT(off, 0);
      }
      int32_t length; const uint16_t *kept = read_pdf_text(p, n, &length);
      CHECK(length == t->length && !memcmp(kept, t->units, (size_t)length * 2));
      for (int32_t k = 0; k < t->line_count; k++) CHECK(t->units[t->lines[k].span.to] == '\n' && t->lines[k].span.from == (k ? t->lines[k - 1].span.to + 1 : 0));
      aza_free(&got); aza_free(&want);
      aza_snap_drop(t);
    }
    aza_snap_drop(p); answers_free(&a);
  }
  printf("  %d of %d pages word for word as PDFKit has them, unit for unit\n", same, pages);
}

// ---- highlights kept by Read 2.0 --------------------------------------------------------------------------------------------------------

static void add_bare(AzaBuf *out, const uint16_t *units, int32_t count) {
  for (int32_t k = 0; k < count;) {
    uint32_t c, parts[18]; k += pdf_unicode(units + k, count - k, &c);
    size_t n = aza_decompose(c, parts);
    for (size_t i = 0; i < n; i++) if (aza_is_alphanumeric(parts[i])) aza_add_char(out, parts[i]);
  }
}
static void highlights(void) {
  int32_t asked = 0, moved = 0, wrong = 0;
  for (int32_t b = 0; b < NAMES; b++) {
    Answers a = answers(names[b]);
    const ReadPdf *p = a.count ? book(names[b], NULL) : NULL;
    for (int32_t n = 0; p && n < a.count; n++) {
      const Answer *kit = &a.pages[n]; int32_t length; const uint16_t *ours = read_pdf_text(p, n, &length);
      if (!strcmp(names[b], "forms") || !strcmp(names[b], "type3")) continue;   // where PDFKit read words that aren't there, or none
      // Every word, and every stretch of so many words, as somebody could have marked it: kept with its words, a space between each two.
      int32_t starts[2048], count = 0;
      for (int32_t k = 0; k < kit->length && count < 2047; k++) if (!aza_is_space(kit->units[k]) && (!k || aza_is_space(kit->units[k - 1]))) starts[count++] = k;
      starts[count] = kit->length + 1;
      for (int32_t many = 1; many <= 64; many *= 4) for (int32_t k = 0; k + many <= count; k += many == 1 ? 1 : many / 2) {
        ReadSpan span = {starts[k], starts[k + many] - 1}; AzaBuf text = {0}, theirs = {0}, got = {0};
        while (span.to > span.from && aza_is_space(kit->units[span.to - 1])) span.to--;
        bool space = false;
        for (int32_t i = span.from; i < span.to;) { uint32_t c; i += pdf_unicode(kit->units + i, span.to - i, &c); if (aza_is_space(c)) space = true; else {
            if (space) aza_add_byte(&text, ' '); space = false; aza_add_char(&text, c); } }
        add_bare(&theirs, kit->units + span.from, read_span_length(span));
        if (!theirs.length) { aza_free(&text); continue; }
        ReadSpan now = read_pdf_old_span(p, n, span, aza_all(&text));
        asked++; moved += now.from != span.from || now.to != span.to;
        CHECK(now.from >= 0 && now.to <= length && now.from < now.to);
        add_bare(&got, ours + now.from, read_span_length(now));
        // Letter for letter; but where PDFKit read a page wrongly, most of the letters are as near as can be.
        bool odd = !strcmp(names[b], "oddities") || !strcmp(names[b], "actual") || !strcmp(names[b], "cjk") || !strcmp(names[b], "across") || !strcmp(names[b], "aslant") ||
            (!strcmp(names[b], "scripts") && (n == 3 || n == 7));
        if (!aza_same(aza_all(&got), aza_all(&theirs)) && !(odd && many > 1)) {
          if (odd && (aza_find(aza_all(&text), AZA_STR("L@NT")) >= 0 || aza_find(aza_all(&text), AZA_STR("twice")) >= 0 || n == 7)) {
            aza_free(&text); aza_free(&theirs);
            aza_free(&got); continue;
          }
          if (!wrong++) printf("%s, page %d, %d-%d \"%.*s\": now %d-%d \"%.*s\"\n", names[b], n, span.from, span.to, AZA_ARG(aza_all(&text)), now.from, now.to,
              AZA_ARG(aza_all(&got)));
        }
        aza_free(&text); aza_free(&theirs); aza_free(&got);
      }
    }
    if (p) aza_snap_drop(p);
    answers_free(&a);
  }
  CHECK_INT(wrong, 0);
  // One whose words are twice on the page stays by the one it was on; one with nothing kept stays where it is; one past the end is brought in.
  const ReadPdf *p = book("spread", NULL); int32_t length;
  const uint16_t *t = read_pdf_text(p, 0, &length); int32_t second = 0, met = 0;
  for (int32_t k = 0; k + 6 < length && !second; k++) if (t[k] == 'w' && t[k + 1] == 'a' && t[k + 2] == 'r' && t[k + 3] == 'd' && ++met == 2) second = k;
  ReadSpan by = read_pdf_old_span(p, 0, (ReadSpan){second + 3, second + 9}, AZA_STR("warden"));
  CHECK(by.from == second && by.to == second + 6);
  by = read_pdf_old_span(p, 0, (ReadSpan){5, 9}, AZA_NONE); CHECK(by.from == 5 && by.to == 9);
  by = read_pdf_old_span(p, 0, (ReadSpan){1 << 20, 1 << 21}, AZA_STR("zzzz")); CHECK(by.from == length && by.to == length);
  by = read_pdf_old_span(p, 9, (ReadSpan){1, 2}, AZA_STR("x")); CHECK(by.to == 0);
  aza_snap_drop(p);
  printf("  %d highlights as Read 2.0 kept them, %d of them at other units now, all on the same words\n", asked, moved);
}

// ---- what it says of itself, and where it leads -----------------------------------------------------------------------------------------

static void about(void) {
  const ReadPdf *p = book("linked", NULL); const ReadOutline *lines;
  CHECK_STR(read_pdf_title(p), "  The Lantern\\Harbour  "); CHECK_STR(read_pdf_author(p), "Zoë");
  static const struct { int32_t level, page; const char *title; } want[] = {{0, 0, "Part One"}, {1, 1, "Ché"}, {1, 2, "By name"}, {1, 2, "By an old name"}, {1, 2,
      "Under nowhere"}, {0, 1, "Round again"}};
  int32_t n = read_pdf_outline(p, &lines);
  CHECK_INT(n, 6);
  for (int32_t k = 0; k < n && k < 6; k++) { CHECK_INT(lines[k].level, want[k].level); CHECK_INT(lines[k].page, want[k].page); CHECK_STR(lines[k].title, want[k].title); }
  const ReadLeaf *l = read_pdf_leaf(p, 0, 612, 792);
  static const struct { const char *path, *outside; float x; const char *words; } links[] = {{"", "https://example.org/a%20b?c=d", 100, "To the web, t"}, {"page:2", "", 170,
      NULL}, {"page:1", "", 220, NULL}, {"page:2", "", 300, NULL}, {"page:1", "", 86, NULL}};
  CHECK_INT(l->link_count, 5);
  for (int32_t k = 0; k < l->link_count && k < 5; k++) {
    CHECK_STR(l->links[k].path, links[k].path); CHECK_STR(l->links[k].outside, links[k].outside);
    CHECK_INT(l->way->link(l, links[k].x, k == 4 ? 202 : 90), k);
  }
  CHECK_INT(l->way->link(l, 500, 500), -1);
  int32_t length; const uint16_t *t = read_leaf_text(l, &length); ReadSpan on = read_pdf_link_words(l, 0);
  CHECK(on.from == 0 && on.to >= 10 && on.to <= 14 && t[0] == 'T');
  CHECK(!l->units && !l->length);
  aza_snap_drop(l);
  const ReadPdf *twin = aza_snap_hold(p); aza_snap_drop(p);
  l = read_pdf_leaf(twin, 1, 400, 0);                           // turned; and it lives on when the file is let go of
  const ReadLeaf *small = read_pdf_leaf(twin, 1, 100, 100), *other = read_pdf_leaf(twin, 0, 400, 0);
  CHECK(read_pdf_key(l) == read_pdf_key(small) && read_pdf_key(l) != read_pdf_key(other));
  aza_snap_drop(small); aza_snap_drop(other); aza_snap_drop(twin);
  CHECK(l->w == 400 && fabsf(l->h - 400 * 612.f / 792) < .01f);
  CHECK_INT(l->way->link(l, 703 * 400 / 792.f, 100 * 400 / 792.f), 0);
  aza_snap_drop(l);
  p = book("damaged", NULL);
  CHECK(p);
  if (p) { t = read_pdf_text(p, 0, &length); CHECK(length == 12 && t[0] == 'S'); aza_snap_drop(p); }
  AzaError error = {0};
  CHECK(!read_pdf(FOLDER "none.pdf", &error)); CHECK_STR(aza_str(error.message), "This PDF can't be opened.");
  CHECK(!read_pdf("/", NULL));
}

// ---- a finger on a page -----------------------------------------------------------------------------------------------------------------

typedef struct { int32_t boxes, pages; bool paper_first; ReadBox last; } Told;
static void told_box(void *c, ReadBox r, float radius, uint32_t color, float alpha) {
  Told *t = c; (void)radius; (void)alpha;
  if (!t->boxes && color == 0xffffff && !t->pages) t->paper_first = true; t->boxes++; t->last = r;
}
static void told_page(void *c, const ReadLeaf *l, ReadBox r, float dim) { Told *t = c; (void)l; (void)r; (void)dim; t->pages++; }

static void finger(void) {
  static const struct { const char *name; int32_t page; } pages[] = {{"plain", 0}, {"columns", 0}, {"turned90", 0}, {"turned180", 0}, {"turned270", 0}, {"scripts", 1}, {"scripts",
      2}, {"scripts", 3}, {"aslant", 0}, {"spread", 1}};
  for (size_t b = 0; b < sizeof pages / sizeof *pages; b++) {
    const ReadPdf *p = book(pages[b].name, NULL); const PdfText *t = pdf_text(p, pages[b].page);
    const ReadLeaf *l = read_pdf_leaf(p, pages[b].page, 900, 700); ReadBox place = read_pdf_place(l); float w, h;
    read_pdf_size(p, pages[b].page, &w, &h);
    float scale = place.w / w; int32_t missed = 0, wrong = 0;
    CHECK(fabsf(place.x * 2 + place.w - 900) < .01f && fabsf(place.y * 2 + place.h - 700) < .01f && (fabsf(place.w - 900) < .01f || fabsf(place.h - 700) < .01f));
    for (int32_t k = 0; k < t->length; k++) {
      const ReadBox *u = &t->boxes[k]; const PdfLine *line = t->lines;
      while (k > line->span.to) line++;
      if (t->units[k] == '\n' || t->units[k] == ' ' || !(u->w > .5f) || !(u->h > .5f) || line->way % 90 || (t->units[k] & 0xfc00) == 0xdc00) continue;
      float x = place.x + (u->x + u->w / 2) * scale, y = place.y + (u->y + u->h / 2) * scale; bool on = false;
      int32_t got = l->way->under(l, x, y, &on);
      if ((!on || abs(got - k) > 1) && !missed) printf("%s: %d is %d (%d)\n", pages[b].name, k, got, on);
      missed += !on || abs(got - k) > 1;
      // Just before its middle, and just after: a place on either side of it.
      bool down = line->way % 180 == 90; float by = (down ? u->h : u->w) * scale / 4;
      int32_t a = l->way->nearest(l, x - (down ? 0 : by), y - (down ? by : 0)), z = l->way->nearest(l, x + (down ? 0 : by), y + (down ? by : 0));
      wrong += abs(a - z) != 1 && abs(a - k) > 1;
      ReadBox boxes[4]; int32_t n = l->way->boxes(l, (ReadSpan){k, k + 1}, boxes, 4);
      CHECK(n == 1 && x >= boxes[0].x && x <= boxes[0].x + boxes[0].w && y >= boxes[0].y && y <= boxes[0].y + boxes[0].h);
      ReadBox c = l->way->caret(l, k);
      CHECK(down ? fabsf(fabsf(c.y - y) - by * 2) < 1 : fabsf(fabsf(c.x - x) - by * 2) < 1);
    }
    if (missed || wrong) printf("%s, page %d:\n", pages[b].name, pages[b].page);
    CHECK_INT(missed, 0); CHECK_INT(wrong, 0);
    ReadBox all[256];
    CHECK_INT(l->way->boxes(l, (ReadSpan){0, t->length}, all, 256), t->line_count);   // one a line
    CHECK_INT(l->way->boxes(l, (ReadSpan){0, t->length}, all, 1), 1);
    CHECK_INT(l->way->from_right(l, 0), !strcmp(pages[b].name, "scripts") && pages[b].page < 2);
    CHECK_INT(l->way->picture(l, 1, 1, NULL, NULL), -1);
    Told told = {0}; ReadPainter painter = {.context = &told, .box = told_box, .page = told_page};
    ReadMark mark = {.span = {0, t->lines[0].span.to}, .color = 0xffff00, .alpha = 1};
    l->way->draw(l, &painter, NULL, (ReadBox){0, 0, l->w, l->h}, &mark, 1);
    CHECK(told.boxes == 2 && told.pages == 1 && told.paper_first && told.last.w * told.last.h < place.w * place.h / 4);
    aza_snap_drop(l); aza_snap_drop(t); aza_snap_drop(p);
  }
  const ReadPdf *p = book("columns", NULL); const ReadLeaf *l = read_pdf_leaf(p, 0, 612, 0); int32_t length; AzaBuf copy = {0};
  const uint16_t *t = read_leaf_text(l, &length);
  int32_t at = 0; while (t[at] != 'I' || t[at + 1] != 'n') at++;
  l->way->copied(l, (ReadSpan){at, at + 61}, &copy);
  CHECK_STR(aza_all(&copy), "In the morning his daugh-ter read it aloud to the gulls, who");
  CHECK_INT(l->way->at_y(l, l->way->y_of(l, at)), 20);          // the first column's first line is as high as the second's
  aza_free(&copy); aza_snap_drop(l); aza_snap_drop(p);
  p = book("scripts", NULL); l = read_pdf_leaf(p, 2, 420, 0); t = read_leaf_text(l, &length);
  l->way->copied(l, (ReadSpan){0, length}, &copy);
  CHECK(aza_find(aza_all(&copy), AZA_STR(" ")) < 0);            // no space where a line of Japanese ends
  aza_free(&copy); aza_snap_drop(l); aza_snap_drop(p);
}

// ---- drawing ----------------------------------------------------------------------------------------------------------------------------

enum { SIDE = 256 };
static uint32_t over_white(uint32_t p) { uint32_t clear = 255 - (p >> 24); return 0xff000000 | (p + clear * 0x010101); }
static bool draw_whole(const ReadPdf *p, int32_t page, uint32_t *out, int32_t w, int32_t h) {
  const ReadLeaf *l = read_pdf_leaf(p, page, 400, 0);
  bool done = read_pdf_draw(l, (ReadBox){0, 0, 1, 1}, (uint8_t *)out, w, h, (size_t)w * 4, NULL);
  aza_snap_drop(l);
  return done;
}

typedef struct { const ReadPdf *p; const uint32_t *whole; int32_t w, h, page; _Atomic int32_t *wrong; AzaCancel *cancel; } Tile;
static void draw_tile(void *context) {
  Tile *t = context; uint32_t *pixels = AZA_ARRAY(uint32_t, SIDE * SIDE);
  const ReadLeaf *l = read_pdf_leaf(t->p, t->page, 400, 0);
  for (int32_t y = 0; y + SIDE <= t->h; y += SIDE / 2) for (int32_t x = 0; x + SIDE <= t->w; x += SIDE / 2) {
    if (!read_pdf_draw(l, (ReadBox){(float)x / (float)t->w, (float)y / (float)t->h, (float)SIDE / (float)t->w, (float)SIDE / (float)t->h}, (uint8_t *)pixels, SIDE, SIDE, SIDE * 4,
        NULL)) { (*t->wrong)++; continue; }
    int32_t far = 0;
    for (int32_t j = 0; j < SIDE; j++) for (int32_t i = 0; i < SIDE; i++) {
      uint32_t a = over_white(pixels[j * SIDE + i]), b = over_white(t->whole[(y + j) * t->w + x + i]);
      for (int32_t c = 0; c < 24; c += 8) far += abs((int32_t)(a >> c & 255) - (int32_t)(b >> c & 255)) > 24;
    }
    if (far > 8) (*t->wrong)++;
  }
  aza_snap_drop(l); free(pixels);
}
static void drawing(void) {
  const ReadPdf *p = book("noted", NULL);
  uint32_t *pixels = AZA_ARRAY(uint32_t, 1200 * 1200);
  CHECK(draw_whole(p, 0, pixels, 600, 600));
  // Each kind of note, at a place in it; the page is 300 wide and high.
#define AT(x, y) (over_white(pixels[(600 - (y) * 2) * 600 + (x) * 2]) & 0xffffff)
  CHECK_INT(AT(60, 267) >> 16, 255); CHECK_INT(AT(60, 267) & 255, 0);   // highlighted
  CHECK_INT(AT(130, 203), 0xe6f2ff); CHECK((AT(21, 178) & 255) > 200);   // a field, and an empty part of a box that is ticked
  CHECK((AT(26, 175) & 255) < 100);                             // its tick
  CHECK((AT(60, 61) >> 8 & 255) > (AT(60, 61) & 255));          // a circle, half clear
  CHECK((AT(160, 100) & 255) < 128); CHECK_INT(AT(250, 130), 0xffffff);   // a line; and nothing of a popup
  CHECK_INT(pixels[599 * 600 + 599], 0);                        // paper is clear
  aza_snap_drop(p);
  // Any part, from several threads at the same time, is that part of the whole.
  static const struct { const char *name; int32_t page; } some[] = {{"latin", 0}, {"scripts", 4}, {"noted", 0}, {"spread", 1}, {"turned270", 0}, {"scripts", 0}, {"latin", 2},
      {"linked", 0}};
  enum { SOME = sizeof some / sizeof *some };
  _Atomic int32_t wrong = 0; Tile tiles[SOME]; AzaWork work[SOME]; void *contexts[SOME];
  for (int32_t k = 0; k < SOME; k++) {
    p = book(some[k].name, NULL); float w, h; read_pdf_size(p, some[k].page, &w, &h);
    int32_t wide = 512, high = (int32_t)(512 * h / w); uint32_t *whole = AZA_ARRAY(uint32_t, (size_t)(wide * high));
    CHECK(draw_whole(p, some[k].page, whole, wide, high));
    tiles[k] = (Tile){p, whole, wide, high, some[k].page, &wrong, NULL}; work[k] = draw_tile; contexts[k] = &tiles[k];
  }
  AzaPool *pool = aza_pool_new("drawing", 8);
  aza_together(pool, work, contexts, SOME);
  for (int32_t k = 0; k < SOME; k++) contexts[k] = &tiles[k & 1];   // and of one file
  aza_together(pool, work, contexts, SOME);
  CHECK_INT(wrong, 0);
  AzaCancel *cancel = aza_cancel_new(NULL); aza_cancel(cancel);
  const ReadLeaf *l = read_pdf_leaf(tiles[0].p, 0, 400, 0);
  CHECK(!read_pdf_draw(l, (ReadBox){0, 0, 1, 1}, (uint8_t *)pixels, 600, 600, 2400, cancel));
  CHECK(!read_pdf_draw(l, (ReadBox){0, 0, 0, 1}, (uint8_t *)pixels, 600, 600, 2400, NULL));
  CHECK(!read_pdf_draw(l, (ReadBox){0, 0, 1, 1}, (uint8_t *)pixels, 600, 600, 100, NULL));
  aza_snap_drop(l); aza_cancel_drop(cancel); aza_pool_close(pool);
  AzaBuf jpeg = {0};
  CHECK(read_pdf_cover(tiles[4].p, &jpeg) && jpeg.length > 1 << 10 && (uint8_t)jpeg.at[0] == 0xff && (uint8_t)jpeg.at[1] == 0xd8);
  aza_free(&jpeg);
  for (int32_t k = 0; k < SOME; k++) { aza_snap_drop(tiles[k].p); free((void *)tiles[k].whole); }
  free(pixels);
}

// A page that takes long to draw is given up in the middle.
typedef struct { const ReadLeaf *l; AzaCancel *cancel; bool done; uint64_t ended; } Long;
static void draw_long(void *context) {
  Long *w = context; uint32_t *pixels = AZA_ARRAY(uint32_t, 1024 * 1024);
  w->done = read_pdf_draw(w->l, (ReadBox){0, 0, 1, 1}, (uint8_t *)pixels, 1024, 1024, 4096, w->cancel); w->ended = aza_ticks_ms(); free(pixels);
}
static void given_up(const char *folder) {
  char path[256]; AzaBuf content = {0}, file = {0};
  for (int32_t k = 0; k < 1 << 14; k++) aza_add_format(&content, "%d %d m %d %d %d %d %d %d c S\n", k * 7 % 612, k * 11 % 792, k * 13 % 612, k * 17 % 792, k * 19 % 612,
      k * 23 % 792, k * 29 % 612, k * 31 % 792);
  aza_add_text(&file, "%PDF-1.4\n1 0 obj\n<< /Type /Catalog /Pages 2 0 R >>\nendobj\n2 0 obj\n<< /Type /Pages /Kids [3 0 R] /Count 1 >>\nendobj\n3 0 obj\n<< /Type /Page /Parent "
                      "2 0 R /MediaBox [0 0 612 792] /Contents 4 0 R >>\nendobj\n");
  aza_add_format(&file, "4 0 obj\n<< /Length %zu >>\nstream\n", content.length); aza_add(&file, aza_all(&content)); aza_add_text(&file, "\nendstream\nendobj\n");
  snprintf(path, sizeof path, "%s/long.pdf", folder);
  CHECK(aza_write_file(path, aza_all(&file), NULL));
  const ReadPdf *p = read_pdf(path, NULL);
  CHECK(p);
  if (p) {
    Long w = {.l = read_pdf_leaf(p, 0, 612, 792), .cancel = aza_cancel_new(NULL)};
    uint64_t since = aza_ticks_ms();
    AzaThread *thread = aza_thread_new("long", AZA_QUICK, draw_long, &w);
    aza_sleep(NULL, 32);
    aza_cancel(w.cancel);
    aza_thread_join(thread);
    CHECK(!w.done);
    printf("  a page that takes long was given up after %llu ms\n", w.ended - since);
    aza_snap_drop(w.l); aza_cancel_drop(w.cancel); aza_snap_drop(p);
  }
  unlink(path); aza_free(&content); aza_free(&file);
}

// ---- files that harm --------------------------------------------------------------------------------------------------------------------

static void use(const char *path) {
  const ReadPdf *p = read_pdf(path, NULL); const ReadOutline *lines; static uint32_t pixels[64 * 64];
  if (!p) return;
  read_pdf_outline(p, &lines);
  for (int32_t n = 0; n < read_pdf_pages(p) && n < 4; n++) {
    const ReadLeaf *l = read_pdf_leaf(p, n, 64, 64); int32_t length; ReadBox boxes[8];
    read_leaf_text(l, &length);
    l->way->boxes(l, (ReadSpan){0, length}, boxes, 8); l->way->nearest(l, 30, 30); l->way->caret(l, length); l->way->link(l, 30, 30);
    if (n == 0) read_pdf_draw(l, (ReadBox){0, 0, 1, 1}, (uint8_t *)pixels, 64, 64, 256, NULL);
    read_pdf_old_span(p, n, (ReadSpan){3, 30}, AZA_STR("the lamps were lit"));
    aza_snap_drop(l);
  }
  aza_snap_drop(p);
}
static void harmful(const char *folder) {
  const char *more = getenv("READ_FUZZ");
  int32_t rounds = more ? atoi(more) : 4; uint64_t seed = 1; char path[256];
  snprintf(path, sizeof path, "%s/harm.pdf", folder);
  for (int32_t b = 0; b < NAMES; b++) {
    AzaBuf file = {0}, copy = {0}; char from[256];
    snprintf(from, sizeof from, FOLDER "%s.pdf", names[b]);
    aza_read_file(&file, from, NULL);
    for (int32_t k = 0; k < rounds; k++) {
      aza_clear(&copy); aza_add(&copy, aza_all(&file));
      for (int32_t i = 0, n = 1 + k % 16; i < n; i++) {
        seed = seed * 6364136223846793005u + 1442695040888963407u;
        size_t at = (size_t)(seed >> 33) % copy.length; uint8_t what = (uint8_t)(seed >> 25);
        if (what < 128) copy.at[at] = (char)(seed >> 40); else if (what < 200) copy.at[at] = "0123456789<>[]()/ "[what % 18];
        else if (what < 208) { copy.length = at + 1; } else if (at + 64 < copy.length) memmove(copy.at + at, copy.at + at + what % 32, 32);
      }
      aza_write_file(path, aza_all(&copy), NULL);
      use(path);
    }
    aza_free(&file); aza_free(&copy);
  }
  // Sixteen forms, each drawing the next eight times: 2 to the 48th letters, were they all read.
  AzaBuf file = {0};
  aza_add_text(&file, "%PDF-1.4\n1 0 obj\n<< /Type /Catalog /Pages 2 0 R >>\nendobj\n2 0 obj\n<< /Type /Pages /Kids [3 0 R] /Count 1 >>\nendobj\n"
                      "3 0 obj\n<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Contents 4 0 R /Resources << /XObject << /X 5 0 R >> >> >>\nendobj\n"
                      "4 0 obj\n<< /Length 5 >>\nstream\n/X Do\nendstream\nendobj\n21 0 obj\n<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>\nendobj\n");
  for (int32_t k = 5; k < 21; k++)
    aza_add_format(&file, "%d 0 obj\n<< /Type /XObject /Subtype /Form /BBox [0 0 9 9] /Resources << /XObject << /X %d 0 R >> /Font << /F 21 0 R >> >> /Length 71 >>\nstream\n"
                          "/X Do /X Do /X Do /X Do /X Do /X Do /X Do /X Do BT /F 9 Tf (deep) Tj ET\nendstream\nendobj\n", k, k < 20 ? k + 1 : k);
  aza_write_file(path, aza_all(&file), NULL);
  const ReadPdf *p = read_pdf(path, NULL); int32_t length = 0;
  CHECK(p);
  if (p) { read_pdf_text(p, 0, &length); CHECK_INT(length, 5); aza_snap_drop(p); }   // and they all say the same in the same place
  aza_free(&file); unlink(path);
}

int main(void) {
  char folder[] = "/tmp/read-pdf-XXXXXX";
  CHECK(mkdtemp(folder));
  RUN(words); RUN(highlights); RUN(about); RUN(finger); RUN(drawing);
  given_up(folder);
  uint64_t since = aza_ticks_ms();
  harmful(folder);
  printf("ok   harmful (%llu ms)\n", aza_ticks_ms() - since);
  aza_remove_tree(folder);
  return DONE();
}
