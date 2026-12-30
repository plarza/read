// A PDF, open: its pages, what is written on them and where, its outline and links. Pages are drawn by Core Graphics, in C; the words are read from
// what a page is drawn with, by us.
#pragma once
#include "../page/leaf.h"

typedef struct { AzaStr title; int32_t level, page; } ReadOutline;
typedef struct ReadPdf ReadPdf;                                 // counted
const ReadPdf *read_pdf(const char *path, AzaError *error);     // in words for people: damaged, or it needs a password
int32_t read_pdf_pages(const ReadPdf *p);
void read_pdf_size(const ReadPdf *p, int32_t page, float *w, float *h);   // as it is turned and cropped
int32_t read_pdf_outline(const ReadPdf *p, const ReadOutline **out);
AzaStr read_pdf_title(const ReadPdf *p);
AzaStr read_pdf_author(const ReadPdf *p);
// A page fitted into w × h (high 0: as wide as w, as tall as it comes). Its units are the page's text, a line feed after each line.
// The words of a page are read when they're first asked for, never to show it: the leaf's own `units` are NULL, its `length` 0 and its `span` everything there could be.
// `read_leaf_text` has them, of any leaf. Its `links` are there, but for their `span`: `read_pdf_link_words` has that. A page of the file is "page:12" in `path`, from 0.
const ReadLeaf *read_pdf_leaf(const ReadPdf *p, int32_t page, float w, float h);
const uint16_t *read_leaf_text(const ReadLeaf *l, int32_t *length);   // good as long as the leaf
ReadSpan read_pdf_link_words(const ReadLeaf *l, int32_t link);
ReadBox read_pdf_place(const ReadLeaf *l);                      // where on the leaf the page itself is
uint64_t read_pdf_key(const ReadLeaf *l);                       // the same for every leaf of this page of this open file, and never for another: what its pixels are remembered by
// `part` of a leaf's page, 0 to 1 each way, into BGRA pixels, premultiplied. Any thread; false: called off or it can't be.
// It is ink without its paper: white is clear, so that over white it is the page to the last bit, and over a highlight it lies as ink does. The leaf's
// `draw` puts white under it first.
bool read_pdf_draw(const ReadLeaf *l, ReadBox part, uint8_t *pixels, int32_t w, int32_t h, size_t stride, AzaCancel *cancel);
const uint16_t *read_pdf_text(const ReadPdf *p, int32_t page, int32_t *length);   // good as long as `p`
bool read_pdf_cover(const ReadPdf *p, AzaBuf *jpeg);            // its first page, 1200 on the longer side
// Highlights are kept as "page:12:340-410", and those of Read 2.0 counted units as PDFKit did. Mostly that is what ours are; where not, `text`, what was kept with the
// highlight, says which words they were. Any highlight may be asked about: one of ours stays as it is.
ReadSpan read_pdf_old_span(const ReadPdf *p, int32_t page, ReadSpan span, AzaStr text);
