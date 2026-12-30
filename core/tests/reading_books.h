// Books made up for the reader's tests, as files: an EPUB of numbered paragraphs, and a PDF with a line or two a page.
#pragma once
#include "read.h"
#include "tests/test.h"
#include <stdio.h>
#include <zlib.h>

typedef struct { const char *title; int level, part, para; } Line;   // para -1: the chapter itself; part -1: a file that isn't there
typedef struct {
  const char *name, *language;
  int parts, paras[16];                                         // of each chapter; 0: there is nothing in its file
  bool aside[16];                                               // not of the main flow
  bool from_right, down;
  Line lines[32];
  int line_count;
  const char *links[4];                                         // the first paragraphs of the second chapter
  int link_count;
  const char *said;                                             // the first paragraph of the last chapter, or NULL
  bool pictures;                                                // a PDF without words
} Spec;

static const char *paragraph(const Spec *s, int part, int k, bool *link) {   // plain ASCII, and the same length for all but the special ones
  static _Thread_local char text[512];
  *link = part == 1 && k < s->link_count;
  if (*link) return snprintf(text, sizeof text, "Link number %d", k), text;
  if (s->said && part == s->parts - 1 && k == 0) return s->said;
  int n = snprintf(text, sizeof text, "Here chapter %d has its paragraph %03d.", part, k);
  while (n < 320) n += snprintf(text + n, sizeof text - (size_t)n, " Then c%dp%dw%d walks on.", part, k, n);
  return text;
}

typedef struct { AzaBuf out, directory; int count; } Zip;
static void put_le(AzaBuf *b, uint32_t n, int bytes) { for (; bytes--; n >>= 8) aza_add_byte(b, (uint8_t)n); }
static void zip_add(Zip *z, const char *path, AzaStr body) {
  uint32_t at = (uint32_t)z->out.length, crc = (uint32_t)crc32(0, (const Bytef *)body.at, (uInt)body.length), size = (uint32_t)body.length, name = (uint32_t)strlen(path);
  put_le(&z->out, 0x04034B50, 4); put_le(&z->out, 20, 2); put_le(&z->out, 0, 8); put_le(&z->out, crc, 4); put_le(&z->out, size, 4); put_le(&z->out, size, 4); put_le(&z->out, name, 2); put_le(&z->out, 0, 2);
  aza_add_text(&z->out, path);
  aza_add(&z->out, body);
  put_le(&z->directory, 0x02014B50, 4); put_le(&z->directory, 20, 2); put_le(&z->directory, 20, 2); put_le(&z->directory, 0, 8); put_le(&z->directory, crc, 4); put_le(&z->directory, size, 4);
  put_le(&z->directory, size, 4); put_le(&z->directory, name, 2); put_le(&z->directory, 0, 12); put_le(&z->directory, at, 4);
  aza_add_text(&z->directory, path);
  z->count++;
}
static void zip_text(Zip *z, const char *path, AzaBuf *text) { zip_add(z, path, aza_all(text)); aza_clear(text); }

static void write_epub(const Spec *s, const char *path) {
  Zip z = {0};
  AzaBuf t = {0};
  zip_add(&z, "mimetype", AZA_STR("application/epub+zip"));
  zip_add(&z, "META-INF/container.xml", AZA_STR("<?xml version=\"1.0\"?><container version=\"1.0\" xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\"><rootfiles>"
                                                "<rootfile full-path=\"book.opf\" media-type=\"application/oebps-package+xml\"/></rootfiles></container>"));
  aza_add_format(&t, "<?xml version=\"1.0\"?><package xmlns=\"http://www.idpf.org/2007/opf\" version=\"3.0\" unique-identifier=\"id\"><metadata xmlns:dc=\"http://purl.org/dc/elements/1.1/\">"
                     "<dc:identifier id=\"id\">%s</dc:identifier><dc:title>A Book</dc:title><dc:creator>Ada Okonkwo</dc:creator><dc:language>%s</dc:language></metadata><manifest>"
                     "<item id=\"nav\" href=\"nav.xhtml\" properties=\"nav\" media-type=\"application/xhtml+xml\"/>", s->name, s->language ? s->language : "en");
  for (int k = 0; k < s->parts; k++) aza_add_format(&t, "<item id=\"c%d\" href=\"c%d.xhtml\" media-type=\"application/xhtml+xml\"/>", k, k);
  aza_add_format(&t, "</manifest><spine%s>", s->from_right ? " page-progression-direction=\"rtl\"" : "");
  for (int k = 0; k < s->parts; k++) aza_add_format(&t, "<itemref idref=\"c%d\"%s/>", k, s->aside[k] ? " linear=\"no\"" : "");
  aza_add_text(&t, "</spine></package>");
  zip_text(&z, "book.opf", &t);
  aza_add_text(&t, "<?xml version=\"1.0\"?><html xmlns=\"http://www.w3.org/1999/xhtml\" xmlns:epub=\"http://www.idpf.org/2007/ops\"><head><title>C</title></head><body><nav epub:type=\"toc\">");
  int level = -1;
  for (int k = 0; k < s->line_count; k++) {
    const Line *l = &s->lines[k];
    if (l->level > level) aza_add_text(&t, "<ol>");
    else aza_add_text(&t, "</li>");
    for (; level > l->level; level--) aza_add_text(&t, "</ol></li>");
    level = l->level;
    aza_add_format(&t, "<li><a href=\"c%d.xhtml", l->part < 0 ? 99 : l->part);
    if (l->para >= 0) aza_add_format(&t, "#s%d", l->para);
    aza_add_format(&t, "\">%s</a>", l->title);
  }
  for (; level >= 0; level--) aza_add_text(&t, "</li></ol>");
  aza_add_text(&t, "</nav></body></html>");
  zip_text(&z, "nav.xhtml", &t);
  for (int k = 0; k < s->parts; k++) {
    char name[32];
    snprintf(name, sizeof name, "c%d.xhtml", k);
    if (!s->paras[k]) {
      zip_add(&z, name, AZA_STR(""));
      continue;
    }
    aza_add_format(&t, "<?xml version=\"1.0\"?><html xmlns=\"http://www.w3.org/1999/xhtml\"><head><title>C</title>%s</head><body>", s->down ? "<style>body { writing-mode: vertical-rl }</style>" : "");
    for (int p = 0; p < s->paras[k]; p++) {
      bool link;
      const char *text = paragraph(s, k, p, &link);
      if (link) aza_add_format(&t, "<p id=\"s%d\"><a href=\"%s\">%s</a></p>", p, s->links[p], text);
      else aza_add_format(&t, "<p id=\"s%d\">%s</p>", p, text);
    }
    aza_add_text(&t, "</body></html>");
    zip_text(&z, name, &t);
  }
  uint32_t at = (uint32_t)z.out.length, size = (uint32_t)z.directory.length;
  aza_add(&z.out, aza_all(&z.directory));
  put_le(&z.out, 0x06054B50, 4); put_le(&z.out, 0, 4); put_le(&z.out, (uint32_t)z.count, 2); put_le(&z.out, (uint32_t)z.count, 2); put_le(&z.out, size, 4); put_le(&z.out, at, 4); put_le(&z.out, 0, 2);
  CHECK(aza_write_file(path, aza_all(&z.out), NULL));
  aza_free(&z.out);
  aza_free(&z.directory);
  aza_free(&t);
}

// Objects: 1 the catalogue, 2 the pages, 3 the font, 4 the outline, then two a page, then the outline's lines. The first page has a link to the last.
static void write_pdf(const Spec *s, const char *path) {
  AzaBuf t = {0};
  uint32_t at[256] = {0};
  int count = 4 + s->parts * 2 + s->line_count;
#define OBJECT(n) (at[n] = (uint32_t)t.length, aza_add_format(&t, "%d 0 obj\n", n))
  aza_add_text(&t, "%PDF-1.4\n");
  OBJECT(1);
  aza_add_format(&t, "<</Type/Catalog/Pages 2 0 R%s>>\nendobj\n", s->line_count ? "/Outlines 4 0 R" : "");
  OBJECT(2);
  aza_add_format(&t, "<</Type/Pages/Count %d/Kids[", s->parts);
  for (int k = 0; k < s->parts; k++) aza_add_format(&t, "%d 0 R ", 5 + 2 * k);
  aza_add_text(&t, "]>>\nendobj\n");
  OBJECT(3);
  aza_add_text(&t, "<</Type/Font/Subtype/Type1/BaseFont/Helvetica/Encoding/WinAnsiEncoding>>\nendobj\n");
  int first = 5 + 2 * s->parts;
  OBJECT(4);
  if (s->line_count) aza_add_format(&t, "<</Type/Outlines/First %d 0 R/Last %d 0 R/Count %d>>\nendobj\n", first, first + s->line_count - 1, s->line_count);
  else aza_add_text(&t, "null\nendobj\n");
  for (int k = 0; k < s->parts; k++) {
    OBJECT(5 + 2 * k);
    aza_add_format(&t, "<</Type/Page/Parent 2 0 R/MediaBox[0 0 400 500]/Resources<</Font<</F 3 0 R>>>>/Contents %d 0 R", 6 + 2 * k);
    if (!k && !s->pictures) aza_add_format(&t, "/Annots[<</Type/Annot/Subtype/Link/Rect[40 380 360 420]/Dest[%d 0 R/Fit]>>]", 5 + 2 * (s->parts - 1));
    aza_add_text(&t, ">>\nendobj\n");
    char body[256];
    int n = s->pictures ? snprintf(body, sizeof body, "0.5 g 40 40 320 420 re f") : snprintf(body, sizeof body, "BT /F 16 Tf 50 400 Td (Page number %d is here) Tj ET", k + 1);
    OBJECT(6 + 2 * k);
    aza_add_format(&t, "<</Length %d>>\nstream\n%s\nendstream\nendobj\n", n, body);
  }
  for (int k = 0; k < s->line_count; k++) {
    OBJECT(first + k);
    aza_add_format(&t, "<</Title(%s)/Parent 4 0 R/Dest[%d 0 R/Fit]", s->lines[k].title, 5 + 2 * s->lines[k].part);
    if (k) aza_add_format(&t, "/Prev %d 0 R", first + k - 1);
    if (k + 1 < s->line_count) aza_add_format(&t, "/Next %d 0 R", first + k + 1);
    aza_add_text(&t, ">>\nendobj\n");
  }
#undef OBJECT
  uint32_t table = (uint32_t)t.length;
  aza_add_format(&t, "xref\n0 %d\n0000000000 65535 f \n", count + 1);
  for (int k = 1; k <= count; k++) aza_add_format(&t, "%010u 00000 n \n", at[k]);
  aza_add_format(&t, "trailer\n<</Size %d/Root 1 0 R>>\nstartxref\n%u\n%%%%EOF\n", count + 1, table);
  CHECK(aza_write_file(path, aza_all(&t), NULL));
  aza_free(&t);
}
