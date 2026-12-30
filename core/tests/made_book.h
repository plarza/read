// Small books for the tests of pages: chapters' bodies in, an open EPUB out.
#pragma once
#include "page/set_inside.h"
#include "tests/test.h"

#include <stdlib.h>
#include <unistd.h>
#include <zlib.h>

typedef struct { AzaBuf out, directory; int count; } MadeZip;
static inline void made_le(AzaBuf *b, uint64_t n, int bytes) { for (int k = 0; k < bytes; k++) aza_add_byte(b, (uint8_t)(k < 8 ? n >> 8 * k : 0)); }
static inline void made_file(MadeZip *z, const char *path, AzaStr body) {
  uint32_t at = (uint32_t)z->out.length, crc = (uint32_t)crc32(0, (const Bytef *)body.at, (uInt)body.length), size = (uint32_t)body.length, name = (uint32_t)strlen(path);
  made_le(&z->out, 0x04034B50, 4); made_le(&z->out, 20, 2); made_le(&z->out, 0, 8); made_le(&z->out, crc, 4); made_le(&z->out, size, 4); made_le(&z->out, size, 4); made_le(&z->out, name, 2); made_le(&z->out, 0, 2);
  aza_add_text(&z->out, path);
  aza_add(&z->out, body);
  AzaBuf *d = &z->directory;
  made_le(d, 0x02014B50, 4); made_le(d, 20, 2); made_le(d, 20, 2); made_le(d, 0, 8); made_le(d, crc, 4); made_le(d, size, 4); made_le(d, size, 4); made_le(d, name, 2); made_le(d, 0, 12); made_le(d, at, 4);
  aza_add_text(d, path);
  z->count++;
}

typedef struct { const char *bodies[8]; const char *css, *language; const char *files[4][2]; } MadeBook;   // files: name, text

static inline const ReadEpub *made_book(MadeBook of) {
  MadeZip z = {0};
  AzaBuf t = {0};
  int n = 0;
  const char *language = of.language ? of.language : "en";
  while (n < 8 && of.bodies[n]) n++;
  made_file(&z, "mimetype", AZA_STR("application/epub+zip"));
  made_file(&z, "META-INF/container.xml", AZA_STR("<?xml version=\"1.0\"?><container version=\"1.0\" xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\"><rootfiles><rootfile full-path=\"b.opf\" media-type=\"application/oebps-package+xml\"/></rootfiles></container>"));
  aza_add_format(&t, "<?xml version=\"1.0\"?><package xmlns=\"http://www.idpf.org/2007/opf\" version=\"3.0\" unique-identifier=\"i\"><metadata xmlns:dc=\"http://purl.org/dc/elements/1.1/\"><dc:identifier id=\"i\">x</dc:identifier><dc:title>T</dc:title><dc:language>%s</dc:language></metadata><manifest><item id=\"s\" href=\"s.css\" media-type=\"text/css\"/>", language);
  for (int k = 0; k < n; k++) aza_add_format(&t, "<item id=\"c%d\" href=\"c%d.xhtml\" media-type=\"application/xhtml+xml\"/>", k, k);
  aza_add_text(&t, "</manifest><spine>");
  for (int k = 0; k < n; k++) aza_add_format(&t, "<itemref idref=\"c%d\"/>", k);
  aza_add_text(&t, "</spine></package>");
  made_file(&z, "b.opf", aza_all(&t));
  made_file(&z, "s.css", aza_str(of.css ? of.css : ""));
  for (int k = 0; k < 4 && of.files[k][0]; k++) made_file(&z, of.files[k][0], aza_str(of.files[k][1]));
  for (int k = 0; k < n; k++) {
    char name[32];
    snprintf(name, sizeof name, "c%d.xhtml", k);
    aza_clear(&t);
    aza_add_format(&t, "<?xml version=\"1.0\"?><html xmlns=\"http://www.w3.org/1999/xhtml\" xmlns:epub=\"http://www.idpf.org/2007/ops\" xml:lang=\"%s\"><head><title>C</title><link rel=\"stylesheet\" href=\"s.css\"/></head><body>", language);
    aza_add_text(&t, of.bodies[k]);
    aza_add_text(&t, "</body></html>");
    made_file(&z, name, aza_all(&t));
  }
  uint32_t at = (uint32_t)z.out.length;
  aza_add(&z.out, aza_all(&z.directory));
  made_le(&z.out, 0x06054B50, 4); made_le(&z.out, 0, 4); made_le(&z.out, (uint64_t)z.count, 2); made_le(&z.out, (uint64_t)z.count, 2); made_le(&z.out, z.directory.length, 4); made_le(&z.out, at, 4); made_le(&z.out, 0, 2);
  char path[] = "/tmp/read-made-XXXXXX";
  int file = mkstemp(path);
  AzaError error = {0};
  CHECK(file >= 0 && write(file, z.out.at, z.out.length) == (ssize_t)z.out.length);
  close(file);
  const ReadEpub *book = read_epub(path, &error);
  if (!book) fprintf(stderr, "%s\n", error.message);
  CHECK(book);
  unlink(path);
  aza_free(&t);
  aza_free(&z.out);
  aza_free(&z.directory);
  return book;
}

static inline ReadLook made_look(const char *language) {
  ReadLook look = {.size = 18, .leading = 1.5f, .justify = true, .hyphens = true};
  snprintf(look.language, sizeof look.language, "%s", language ? language : "en");
  return look;
}
static inline ReadGeometry made_phone(void) { return read_geometry(402, 740, 26, 18, true, true, READ_MEASURE); }

typedef struct { const ReadEpub *book; const ReadSource *source; ReadLook look; const ReadChapter *c; ReadType *type; const ReadSetting *s; const ReadLine *lines; int32_t line_count; const ReadPage *pages; int32_t page_count; } Made;
static inline Made made_with(MadeBook of, const ReadLook *look, ReadGeometry g, bool scroll) {
  Made m = {.book = made_book(of), .look = look ? *look : made_look(of.language)};
  m.source = read_source(m.book, 1);
  m.c = read_source_chapter(m.source, 0, &m.look);
  CHECK(m.c);
  m.type = set_type(m.source, &m.look);
  m.s = read_set(m.type, m.c, &g, scroll);
  m.line_count = read_setting_lines(m.s, &m.lines);
  m.page_count = read_setting_pages(m.s, &m.pages);
  return m;
}
static inline Made made_one(const char *body, const char *css, const char *language) { return made_with((MadeBook){.bodies = {body}, .css = css, .language = language}, NULL, made_phone(), false); }
static inline void made_end(Made *m) {
  aza_snap_drop(m->s);
  aza_snap_drop(m->type);
  aza_snap_drop(m->c);
  aza_snap_drop(m->source);
  aza_snap_drop(m->book);
}

static const char *const made_words = "The keeper of the harbour lamp had not slept for three nights, and the ledger lay open before him; every ship that passed was written there in a small, "
  "patient hand. Nobody asked him why he went on. The orchard behind the house had been let go years ago, although apples still fell in October, unremarked and extraordinarily sweet. "
  "When the wind came round to the north he would close the shutters, light the amber lantern and listen: to the water, to the stones, and to whatever it was that walked between them. "
  "\"You will understand it by and by,\" his grandmother had said — she who understood everything — and then she had died, which explained nothing whatsoever. ";
// So many characters of it, over and over; to be freed.
static inline char *made_prose(size_t length) {
  char *out = aza_alloc(length + 1);
  size_t all = strlen(made_words), n = 0;
  while (n < length) {
    size_t more = length - n < all ? length - n : all;
    memcpy(out + n, made_words, more);
    n += more;
  }
  while (n && ((uint8_t)out[n - 1] >= 0x80 || out[n - 1] == ' ')) out[--n] = 0;
  return out;
}

// What must be so of every setting, whatever is in it.
static inline void made_check(const ReadSetting *s) {
  const ReadChapter *c = read_setting_chapter(s);
  const ReadLine *lines;
  const ReadPage *pages;
  int32_t n = read_setting_lines(s, &lines), count = read_setting_pages(s, &pages), line = 0, bad = 0;
  CHECK(count >= 1);
  CHECK(pages[0].span.from == 0 && pages[count - 1].span.to == c->length);
  for (int32_t p = 0; p < count; p++) {
    if (p && pages[p].span.from != pages[p - 1].span.to) bad++;
    for (int32_t k = 0; k < pages[p].column_count; k++) {
      if (pages[p].columns[k].from != line) bad++;
      line = pages[p].columns[k].to;
    }
  }
  CHECK(line == n);
  for (int32_t k = 0; k < n; k++) {
    const ReadLine *l = &lines[k];
    bool order = l->end < l->start || l->end > c->length || (k && l->start < lines[k - 1].end);
    bool odd = !(l->height > 0) || !isfinite(l->x) || !isfinite(l->y) || !isfinite(l->width) || l->y < -.01f, over = !s->scroll && s->across > 200 && l->y + l->height > s->across + .5f && k && l->y > .5f;
    if ((order || odd || over) && !bad++) {
      const ReadParagraph *p = &c->paragraphs[l->paragraph];
      fprintf(stderr, "line %d of %d [%d %d) in paragraph %d (cell %d, float %d, box %d) x %g y %g w %g h %g of %g:%s%s%s\n", k, n, l->start, l->end, l->paragraph, p->cell, p->beside, p->box, (double)l->x, (double)l->y, (double)l->width, (double)l->height,
              (double)s->across, order ? " out of order" : "", odd ? " odd" : "", over ? " past the foot" : "");
    }
  }
  CHECK_INT(bad, 0);
}
