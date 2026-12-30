// What the PDF's own files share: the open file, its fonts, and what is written on a page.
#pragma once
#include "pdf.h"
#include <CoreGraphics/CoreGraphics.h>
#include <os/lock.h>

// ---- fonts (fonts.c)
typedef struct { uint32_t *page[256]; } PdfPages;                // a number for each of 65,536 codes, in arenas; 0 is none
static inline uint32_t pdf_page_of(const PdfPages *p, uint32_t code) { return code < 0x10000 && p->page[code >> 8] ? p->page[code >> 8][code & 255] : 0; }

typedef struct PdfFont PdfFont;
typedef struct {
  const uint16_t *units; int32_t count;                         // what it stands for; 0: nobody says
  float wide;                                                   // how far on the next one is, of the font's size; down, if the font writes so
} PdfLetter;
typedef struct PdfFonts PdfFonts;                               // all of a file's, each read once. For one thread at a time
PdfFonts *pdf_fonts_new(void);
void pdf_fonts_free(PdfFonts *f);
PdfFont *pdf_font(PdfFonts *f, CGPDFDictionaryRef dictionary);
int32_t pdf_letter(PdfFont *f, const uint8_t *at, size_t left, uint32_t *code, PdfLetter *out);   // takes one off the front: how many bytes, at least 1
bool pdf_font_down(const PdfFont *f);
void pdf_font_heights(const PdfFont *f, float *above, float *below);   // of its size, both over 0
int32_t pdf_unicode(const uint16_t *units, int32_t count, uint32_t *c);

// ---- the words on a page (text.c, lines.c)
typedef struct {
  float x, y, dx, dy;                                           // where it stands on the page as it is read (points, y down), and how far on the next one is
  float size, above, below, em;                                 // points: the font's, up and down the letter; em: along the line
  int32_t text;                                                 // in the letters' units
  uint8_t count;                                                // 0: a space, or nobody says what it is
  bool space, gone;                                             // gone: said once already
  int16_t way;                                                  // which way it is written, in degrees to the right
} PdfGlyph;
typedef struct {
  AZA_LIST(PdfGlyph) glyphs;
  AZA_LIST(uint16_t) units;
  float w, h;                                                   // the page
} PdfLetters;
enum { PDF_GLYPHS = 1 << 18, PDF_UNITS = 1 << 20 };              // a page says no more than this

typedef struct {
  ReadSpan span;                                                // without its line feed
  ReadBox box;
  int16_t way;                                                  // 0: across, 90: down the page, and so on
  bool from_right;
} PdfLine;
typedef struct {
  const uint16_t *units;
  const ReadBox *boxes;                                         // a unit each; a line feed's has no width
  const bool *from_right;
  int32_t length;
  const PdfLine *lines;
  int32_t line_count;
} PdfText;                                                      // counted
void pdf_letters(PdfLetters *out, CGPDFPageRef page, CGAffineTransform turn, PdfFonts *fonts);
void pdf_letters_free(PdfLetters *l);
const PdfText *pdf_set_lines(PdfLetters *l);

// ---- the file (pdf.c)
CGAffineTransform pdf_turn(CGPDFPageRef page, CGRect *crop, float *w, float *h);   // from the page's own space to the page as it is read, y down
uint64_t pdf_number(const ReadPdf *p);                          // which of all that were opened, from 1
const PdfText *pdf_text(const ReadPdf *p, int32_t page);        // held
int32_t pdf_links(const ReadPdf *p, int32_t page, AzaArena *arena, const ReadLink **links, const ReadBox **boxes);

bool pdf_draw(const ReadPdf *p, int32_t page, ReadBox part, uint8_t *pixels, int32_t w, int32_t h, size_t stride, AzaCancel *cancel);

// ---- what is laid over a page (notes.c): its annotations as a PDF of two pages as large, the first to be multiplied with it, or false if it has none to be seen
bool pdf_notes(CGPDFPageRef page, AzaBuf *out);
// ---- a file whose table is lost (mend.c): the same with a table at its end, or false
bool pdf_mend(AzaBuf *file);
