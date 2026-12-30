// Invented PDFs of every kind the reader has to read, some by hand and some by Core Graphics. Used by pdf_oracle.m, which keeps them in vectors/pdf.
#pragma once
#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
#include "base/base.h"

// ---- by hand ----------------------------------------------------------------------------------------------------------------------------

typedef struct { AzaBuf out; size_t at[128]; int count; } Hand;
static CGContextRef press(const char *path, const void **keys, const void **values, int count);
static void set_text(CGContextRef c, const char *words, const char *face, double size, CGRect in, CTTextAlignment align, bool vertical);

static void hand_begin(Hand *h) { *h = (Hand){0}; aza_add_text(&h->out, "%PDF-1.7\n%\xe2\xe3\xcf\xd3\n"); }
static int hand_object(Hand *h, const char *format, ...) __attribute__((format(printf, 2, 3)));
static int hand_object(Hand *h, const char *format, ...) {
  h->at[++h->count] = h->out.length;
  aza_add_format(&h->out, "%d 0 obj\n", h->count);
  va_list args; va_start(args, format); aza_add_vformat(&h->out, format, args); va_end(args);
  aza_add_text(&h->out, "\nendobj\n");
  return h->count;
}
static int hand_stream(Hand *h, const char *keys, AzaStr body) {
  h->at[++h->count] = h->out.length;
  aza_add_format(&h->out, "%d 0 obj\n<< /Length %zu %s >>\nstream\n", h->count, body.length, keys);
  aza_add(&h->out, body);
  aza_add_text(&h->out, "\nendstream\nendobj\n");
  return h->count;
}
static void hand_end(Hand *h, const char *trailer) {
  size_t at = h->out.length;
  aza_add_format(&h->out, "xref\n0 %d\n0000000000 65535 f \n", h->count + 1);
  for (int k = 1; k <= h->count; k++) aza_add_format(&h->out, "%010zu 00000 n \n", h->at[k]);
  aza_add_format(&h->out, "trailer\n<< /Size %d /Root 1 0 R %s >>\nstartxref\n%zu\n%%%%EOF\n", h->count + 1, trailer, at);
}
static void hand_save(Hand *h, const char *path) { aza_write_file(path, aza_all(&h->out), NULL); aza_free(&h->out); }

// Objects 1 and 2 are the catalog and the pages; whatever `resources` names comes from 4 on, after the only page's own.
static void one_page(const char *path, const char *page, const char *resources, const char *content, int more, const char *const *objects) {
  Hand h; hand_begin(&h);
  hand_object(&h, "<< /Type /Catalog /Pages 2 0 R >>");
  hand_object(&h, "<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
  hand_object(&h, "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] %s /Resources << %s >> /Contents 4 0 R >>", page, resources);
  hand_stream(&h, "", aza_str(content));
  for (int k = 0; k < more; k++) {
    const char *body = strstr(objects[k], "|stream|");
    if (!body) { hand_object(&h, "%s", objects[k]); continue; }
    char keys[1024]; snprintf(keys, sizeof keys, "%.*s", (int)(body - objects[k]), objects[k]);
    hand_stream(&h, keys, aza_str(body + 8));
  }
  hand_end(&h, "");
  hand_save(&h, path);
}
#define PAGE(path, page, resources, content, ...) \
  do { const char *const more_[] = {__VA_ARGS__}; one_page(path, page, resources, content, (int)(sizeof more_ / sizeof *more_), more_); } while (0)

#define TIMES "<< /Type /Font /Subtype /Type1 /BaseFont /Times-Roman /Encoding /WinAnsiEncoding >>"
#define HELVETICA "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding >>"

static void plain(const char *path) {
  PAGE(path, "", "/Font << /F1 5 0 R /F2 6 0 R >>",
       "BT /F1 12 Tf 72 720 Td 16 TL (The harbour was quiet that night.) Tj T* (Nobody had lit the lamps, and the boats lay still.) Tj T* "
       "[(K) 80 (erned) -300 (words) -250 (stand) 20 ( apart) -1200 (or far.)] TJ T* (Caf\\351 na\\357ve \\223quoted\\224 \\226 dash \\227 done\\205) Tj T* "
       "2 Tc (Spaced) Tj 0 Tc T* 10 Tw (wide words here) Tj 0 Tw T* 50 Tz (Half as wide) Tj 100 Tz T* (raised) Tj 5 Ts /F1 7 Tf (2) Tj 0 Ts /F1 12 Tf ( and on) Tj "
       "(A line by the quote) ' 3 1 (another by two) \" 0 Tw 0 Tc T* T* /F2 24 Tf (A Heading) Tj /F1 12 Tf 0 -30 Td (After the heading.) Tj "
       "0 -40 Td (A paragraph some way below.) Tj ET",
       TIMES, HELVETICA);
}

static void columns(const char *path) {
  AzaBuf b = {0};
  const char *left[] = {"The keeper climbed the stair", "each evening at the same", "hour, a lantern in one hand", "and the log in the other. He", "wrote down the weather, the",
      "ships and whatever the sea", "had left upon the step."};
  const char *right[] = {"In the morning his daugh-", "ter read it aloud to the", "gulls, who had no opinion,", "and to the cat, who had sev-", "eral. Then she went down to",
      "the water to see for herself", "what was true of it."};
  aza_add_text(&b, "BT /F1 18 Tf 1 0 0 1 200 740 Tm (A Title Across Both) Tj /F1 11 Tf ");
  for (int k = 0; k < 7; k++) aza_add_format(&b, "1 0 0 1 72 %d Tm (%s) Tj ", 700 - k * 14, left[k]);
  for (int k = 0; k < 7; k++) aza_add_format(&b, "1 0 0 1 324 %d Tm (%s) Tj ", 700 - k * 14, right[k]);
  aza_add_text(&b, "/F1 9 Tf 1 0 0 1 300 40 Tm (17) Tj ET");
  PAGE(path, "", "/Font << /F1 5 0 R >>", b.at, TIMES);
  aza_free(&b);
}

// The same, but drawn line by line across both.
static void across(const char *path) {
  AzaBuf b = {0};
  const char *left[] = {"Left column first line", "goes on in the second", "and ends in the third"}, *right[] = {"Right column begins", "and carries on here", "until it is "
      "done"};
  aza_add_text(&b, "BT /F1 11 Tf ");
  for (int k = 0; k < 3; k++) aza_add_format(&b, "1 0 0 1 72 %d Tm (%s) Tj 1 0 0 1 324 %d Tm (%s) Tj ", 700 - k * 14, left[k], 700 - k * 14, right[k]);
  aza_add_text(&b, "ET");
  PAGE(path, "", "/Font << /F1 5 0 R >>", b.at, TIMES);
  aza_free(&b);
}

static void table(const char *path) {
  PAGE(path, "", "/Font << /F1 5 0 R >>",
       "BT /F1 11 Tf 1 0 0 1 72 700 Tm (Port) Tj 1 0 0 1 200 700 Tm (Ships) Tj 1 0 0 1 300 700 Tm (Tons) Tj "
       "1 0 0 1 72 684 Tm (Aber) Tj 1 0 0 1 200 684 Tm (12) Tj 1 0 0 1 300 684 Tm (4,096) Tj "
       "1 0 0 1 72 668 Tm (Brine) Tj 1 0 0 1 200 668 Tm (7) Tj 1 0 0 1 300 668 Tm (512) Tj ET",
       TIMES);
}

static const char TURNED[] = "BT /F1 12 Tf 100 500 Td (A page that is turned.) Tj 0 -16 Td (Its second line.) Tj ET";
static void turned90(const char *path) { PAGE(path, "/Rotate 90", "/Font << /F1 5 0 R >>", TURNED, TIMES); }
static void turned180(const char *path) { PAGE(path, "/Rotate 180 /CropBox [50 60 500 700]", "/Font << /F1 5 0 R >>", TURNED, TIMES); }
static void turned270(const char *path) { PAGE(path, "/Rotate 270 /CropBox [50 60 500 700]", "/Font << /F1 5 0 R >>", TURNED, TIMES); }
static void cropped(const char *path) {
  PAGE(path, "/CropBox [50 60 500 700]", "/Font << /F1 5 0 R >>",
      "BT /F1 12 Tf 100 500 Td (Inside the box.) Tj 0 -470 Td (Outside of it.) Tj 380 200 Td (Half in and half out of it) Tj ET", TIMES);
}

// Words written up, down and aslant on a page that is upright.
static void aslant(const char *path) {
  PAGE(path, "", "/Font << /F1 5 0 R >>",
       "BT /F1 12 Tf 72 700 Td (Upright text first.) Tj ET BT /F1 12 Tf 0 1 -1 0 100 300 Tm (Up the side) Tj ET BT /F1 12 Tf 0 -1 1 0 500 600 Tm (Down the side) Tj ET "
       "BT /F1 12 Tf .866 .5 -.5 .866 200 300 Tm (On the slant) Tj ET BT /F1 12 Tf -1 0 0 -1 400 200 Tm (Upside down) Tj ET BT /F1 12 Tf 72 100 Td (Upright text last.) Tj ET",
       TIMES);
}

static void forms(const char *path) {
  PAGE(path, "", "/Font << /F1 5 0 R >> /XObject << /X1 6 0 R /X2 7 0 R >>",
       "BT /F1 12 Tf 72 700 Td (Before the form.) Tj ET q 1 0 0 1 72 600 cm /X1 Do Q q 1 0 0 1 72 500 cm /X2 Do Q BT /F1 12 Tf 72 400 Td (After the forms.) Tj ET",
       TIMES,
       "/Type /XObject /Subtype /Form /BBox [0 0 400 50] /Resources << /Font << /F1 8 0 R >> >>|stream|BT /F1 12 Tf 0 10 Td (Inside a form.) Tj ET",
       "/Type /XObject /Subtype /Form /BBox [0 0 400 50] /Matrix [2 0 0 2 0 0] /Resources << /Font << /F1 5 0 R >> /XObject << /X1 6 0 R /X2 7 0 R >> >>|stream|q 1 0 0 1 0 20 "
       "cm /X1 Do Q /X2 Do BT /F1 6 Tf 0 0 Td (Small in a large one.) Tj ET",
       HELVETICA);
}

// A picture of a page with the words it was read as under it, unseen.
static void scanned(const char *path) {
  PAGE(path, "", "/Font << /F1 5 0 R >> /XObject << /I 6 0 R >>",
       "q 612 0 0 792 0 0 cm /I Do Q BT 3 Tr /F1 14 Tf 100 Tz 72 700 Td (Words) Tj 45 0 Td (under) Tj 40 0 Td (a) Tj 12 0 Td (picture) Tj /F1 13 Tf -97 -18.5 Td (second) Tj 47 "
       ".5 Td (line) Tj 30 -.7 Td (of) Tj 16 0 Td (them) Tj ET",
       TIMES, "/Type /XObject /Subtype /Image /Width 2 /Height 2 /BitsPerComponent 8 /ColorSpace /DeviceGray|stream|\xf0\xe0\xe8\xf8");
}

static void type3(const char *path) {
  PAGE(path, "", "/Font << /T 5 0 R /U 8 0 R >>", "BT /T 20 Tf 72 700 Td (ab ba) Tj 0 -30 Td /U 20 Tf (ab ba) Tj ET",
       "<< /Type /Font /Subtype /Type3 /FontBBox [0 0 750 750] /FontMatrix [.001 0 0 .001 0 0] /CharProcs << /a 6 0 R /b 7 0 R >> /Encoding << /Type /Encoding /Differences [97 "
       "/a /b] >> /FirstChar 97 /LastChar 98 /Widths [800 600] /Resources << >> >>",
       "|stream|800 0 0 0 750 750 d1 0 0 750 750 re f", "|stream|600 0 0 0 500 750 d1 0 0 m 250 750 l 500 0 l f",
       "<< /Type /Font /Subtype /Type3 /FontBBox [0 0 750 750] /FontMatrix [.001 0 0 .001 0 0] /CharProcs << /g1 6 0 R /g2 7 0 R >> /Encoding << /Type /Encoding /Differences "
       "[97 /g1 /g2] >> /FirstChar 97 /LastChar 98 /Widths [800 600] /ToUnicode 9 0 R /Resources << >> >>",
       "|stream|/CIDInit /ProcSet findresource begin 12 dict begin begincmap 1 begincodespacerange <00> <ff> endcodespacerange 1 beginbfrange <61> <62> <0058> endbfrange 1 "
       "beginbfchar <20> <0020> endbfchar endcmap end end");
}

static void encodings(const char *path) {
  PAGE(path, "", "/Font << /A 5 0 R /B 6 0 R /C 7 0 R /D 8 0 R /E 9 0 R /F 10 0 R >>",
       "BT /A 12 Tf 72 700 Td (A \\001\\002\\003 B) Tj 0 -20 Td /B 12 Tf (Mac: \\216\\212\\320 \\336) Tj 0 -20 Td /C 12 Tf (abgd \\245 \\262) Tj 0 -20 Td /D 12 Tf (abc \\063) "
       "Tj "
       "0 -20 Td /E 12 Tf (of\\001ce a\\002ord \\003) Tj 0 -20 Td /F 12 Tf (standard ' ` \\256 \\257) Tj ET",
       "<< /Type /Font /Subtype /Type1 /BaseFont /Times-Roman /Encoding << /BaseEncoding /WinAnsiEncoding /Differences [1 /fi /Euro /uni0141] >> >>",
       "<< /Type /Font /Subtype /TrueType /BaseFont /Times-Roman /Encoding /MacRomanEncoding >>",
       "<< /Type /Font /Subtype /Type1 /BaseFont /Symbol >>", "<< /Type /Font /Subtype /Type1 /BaseFont /ZapfDingbats >>",
       "<< /Type /Font /Subtype /Type1 /BaseFont /Times-Roman /Encoding << /BaseEncoding /WinAnsiEncoding /Differences [1 /fi /fl /smile] >> /ToUnicode 11 0 R >>",
       "<< /Type /Font /Subtype /Type1 /BaseFont /Times-Roman >>",
       "|stream|/CIDInit /ProcSet findresource begin 12 dict begin begincmap 1 begincodespacerange <00> <ff> endcodespacerange 2 beginbfchar <01> <006600660069> <02> <00660066> "
       "endbfchar "
       "1 beginbfchar <03> <D83DDE00> endbfchar 2 beginbfrange <20> <7e> <0020> <a0> <a2> [<0041> <0042> <0043>] endbfrange endcmap end end");
}

static void cjk(const char *path) {
  PAGE(path, "", "/Font << /A 5 0 R /B 6 0 R /C 7 0 R /D 8 0 R /E 9 0 R /V 10 0 R >>",
       "BT /A 16 Tf 72 700 Td <6e2f306e706f53f0> Tj 0 -24 Td /B 16 Tf <8d608ccc93948126> Tj 0 -24 Td /C 16 Tf <b8dbbfdab5c6cba7> Tj 0 -24 Td /D 16 Tf <b4e4a466bf4fa5fa> Tj 0 "
       "-24 Td /E 16 Tf <c7d7b1b8c0c720b5eeb4eb> Tj ET "
       "BT /V 16 Tf 400 700 Td <6e2f306e706f53f0> Tj -24 0 Td <7e2666f83067> Tj ET",
       "<< /Type /Font /Subtype /Type0 /BaseFont /HiraMinProN-W3 /Encoding /UniJIS-UCS2-H /DescendantFonts [11 0 R] >>",
       "<< /Type /Font /Subtype /Type0 /BaseFont /HiraMinProN-W3 /Encoding /90ms-RKSJ-H /DescendantFonts [11 0 R] >>",
       "<< /Type /Font /Subtype /Type0 /BaseFont /STSong-Light /Encoding /GBK-EUC-H /DescendantFonts [12 0 R] >>",
       "<< /Type /Font /Subtype /Type0 /BaseFont /MSung-Light /Encoding /ETen-B5-H /DescendantFonts [13 0 R] >>",
       "<< /Type /Font /Subtype /Type0 /BaseFont /HYSMyeongJo-Medium /Encoding /KSCms-UHC-H /DescendantFonts [14 0 R] >>",
       "<< /Type /Font /Subtype /Type0 /BaseFont /HiraMinProN-W3 /Encoding /UniJIS-UCS2-V /DescendantFonts [11 0 R] >>",
       "<< /Type /Font /Subtype /CIDFontType0 /BaseFont /HiraMinProN-W3 /CIDSystemInfo << /Registry (Adobe) /Ordering (Japan1) /Supplement 2 >> /DW 1000 >>",
       "<< /Type /Font /Subtype /CIDFontType0 /BaseFont /STSong-Light /CIDSystemInfo << /Registry (Adobe) /Ordering (GB1) /Supplement 2 >> /DW 1000 >>",
       "<< /Type /Font /Subtype /CIDFontType0 /BaseFont /MSung-Light /CIDSystemInfo << /Registry (Adobe) /Ordering (CNS1) /Supplement 0 >> /DW 1000 >>",
       "<< /Type /Font /Subtype /CIDFontType0 /BaseFont /HYSMyeongJo-Medium /CIDSystemInfo << /Registry (Adobe) /Ordering (Korea1) /Supplement 1 >> /DW 1000 >>");
}

// Numbers of Adobe's Japanese collection, with nothing that says what they stand for; and a CMap of the file's own.
static void cids(const char *path) {
  PAGE(path, "", "/Font << /A 5 0 R /B 7 0 R >>", "BT /A 16 Tf 72 700 Td <0022002300240c1d02b30842> Tj 0 -24 Td /B 16 Tf <41425a> Tj ET",
       "<< /Type /Font /Subtype /Type0 /BaseFont /HiraMinProN-W3 /Encoding /Identity-H /DescendantFonts [6 0 R] >>",
       "<< /Type /Font /Subtype /CIDFontType0 /BaseFont /HiraMinProN-W3 /CIDSystemInfo << /Registry (Adobe) /Ordering (Japan1) /Supplement 2 >> /DW 1000 /W [1 [278 300] 34 60 "
       "600] >>",
       "<< /Type /Font /Subtype /Type0 /BaseFont /HiraMinProN-W3 /Encoding 8 0 R /DescendantFonts [6 0 R] >>",
       "/Type /CMap /CMapName /Own /CIDSystemInfo << /Registry (Adobe) /Ordering (Japan1) /Supplement 2 >>|stream|/CIDInit /ProcSet findresource begin 12 dict begin begincmap 1 "
       "begincodespacerange <00> <ff> endcodespacerange "
       "1 begincidrange <41> <5a> 34 endcidrange endcmap end end");
}

static void actual(const char *path) {
  PAGE(path, "", "/Font << /F1 5 0 R >>",
       "BT /F1 12 Tf 72 700 Td (The ) Tj /Span << /ActualText (lantern) >> BDC (L@NT) Tj EMC ( was lit.) Tj 0 -20 Td (Broken at the lan) Tj /Span << /ActualText "
       "(\\376\\377\\000\\255) >> BDC (-) Tj EMC 0 -14 Td (tern line.) Tj "
       "0 -20 Td /Artifact BMC (A running head) Tj EMC 0 -20 Td /Span /P1 BDC (By name) Tj EMC ET",
       TIMES);
}

// Text said twice to make it bold, words touching, marks over letters, and spaces that are only gaps.
static void oddities(const char *path) {
  PAGE(path, "", "/Font << /F1 5 0 R >>",
       "BT /F1 12 Tf 72 700 Td (Bold by twice) Tj .3 0 Td (Bold by twice) Tj ET BT /F1 12 Tf 72 670 Td (e) Tj .7 0 Td (\\264) Tj 4.7 0 Td (tude) Tj ET "
       "BT /F1 12 Tf 72 640 Td (gap) Tj 21 0 Td (of) Tj 14 0 Td (little) Tj 27.5 0 Td (ones) Tj ET BT /F1 12 Tf 72 610 Td (tight) Tj ET BT /F1 12 Tf 94.1 610 Td (ened) Tj ET "
       "BT /F1 12 Tf 300 580 Td (second) Tj ET BT /F1 12 Tf 72 580 Td (first) Tj ET BT /F1 12 Tf 72 560 Td (   led and trailed   ) Tj ET BT /F1 12 Tf 72 540 Td (a  two  spaces) "
       "Tj ET "
       "BT /F1 12 Tf 72 500 Td (x) Tj /F1 8 Tf 6 -3 Td (i) Tj /F1 12 Tf 4 3 Td ( + y) Tj /F1 8 Tf 21 5 Td (2) Tj ET BT /F1 12 Tf 72 460 Td (Soft\\255hyphen and hard-) Tj 0 -14 "
       "Td (hyphen at the end) Tj ET",
       TIMES);
}

// A large first letter, a head set wide, words parted by moves alone, and a tall page of columns whose heads and foot are no part of them.
static void set_well(const char *path) {
  AzaBuf b = {0};
  aza_add_text(&b, "BT /F1 14 Tf 72 760 Td [(C) -300 (H) -300 (A) -300 (P) -300 (T) -300 (E) -300 (R) -900 (O) -300 (N) -300 (E)] TJ ET BT /F1 36 Tf 72 700 Td (T) Tj ET BT /F1 "
                   "12 Tf 96 716 Td 14 TL (he lamps were lit at six, and the) Tj T* (harbour lay quite still, as if it) Tj T* "
                   "-24 0 Td (listened for a ship that was late.) Tj T* [(Every)-320(word)-320(of)-320(this)-320(is)-320(moved)] TJ ET BT /F1 11 Tf ");
  for (int k = 0; k < 6; k++) aza_add_format(&b, "1 0 0 1 72 %d Tm (Column one has line %d of six) Tj 1 0 0 1 240 %d Tm (Column two has line %d of six) Tj 1 0 0 1 410 %d Tm "
                                                 "(Column three, line %d of six) Tj ", 600 - k * 13, k + 1, 600 - k * 13, k + 1, 600 - k * 13, k + 1);
  aza_add_text(&b, "1 0 0 1 72 60 Tm (The Keeper's Log) Tj 1 0 0 1 500 60 Tm (128) Tj ET");
  PAGE(path, "", "/Font << /F1 5 0 R >>", b.at, TIMES);
  aza_free(&b);
}

static void noted(const char *path) {
  Hand h; hand_begin(&h);
  hand_object(&h, "<< /Type /Catalog /Pages 2 0 R /AcroForm << /Fields [7 0 R 8 0 R] >> >>");
  hand_object(&h, "<< /Type /Pages /Kids [5 0 R] /Count 1 /MediaBox [0 0 300 300] /Resources << /Font << /F1 3 0 R >> >> >>");
  hand_object(&h, TIMES);
  hand_stream(&h, "", AZA_STR("BT /F1 14 Tf 20 270 Td (Marked by hand, and struck out.) Tj ET"));
  hand_object(&h, "<< /Type /Page /Parent 2 0 R /Contents 4 0 R /Annots [6 0 R 7 0 R 8 0 R 9 0 R 10 0 R 11 0 R 12 0 R 13 0 R 14 0 R 15 0 R] >>");
  hand_object(&h, "<< /Type /Annot /Subtype /Highlight /Rect [18 264 90 284] /C [1 .9 0] /QuadPoints [20 282 88 282 20 266 88 266] >>");
  hand_object(&h, "<< /Type /Annot /Subtype /Widget /FT /Tx /T (name) /V (Filled in) /Rect [20 200 140 220] /AP << /N 16 0 R >> >>");
  hand_object(&h, "<< /Type /Annot /Subtype /Widget /FT /Btn /T (yes) /AS /On /Rect [20 170 36 186] /AP << /N << /On 17 0 R /Off 18 0 R >> >> >>");
  hand_object(&h, "<< /Type /Annot /Subtype /StrikeOut /Rect [120 264 210 284] /C [1 0 0] /QuadPoints [120 282 208 282 120 266 208 266] >>");
  hand_object(&h, "<< /Type /Annot /Subtype /Ink /Rect [180 160 280 220] /C [0 0 1] /BS << /W 3 >> /InkList [[182 162 220 218 278 162]] >>");
  hand_object(&h, "<< /Type /Annot /Subtype /Circle /Rect [20 60 100 140] /C [0 .5 0] /BS << /W 2 >> /CA .5 >>");
  hand_object(&h, "<< /Type /Annot /Subtype /Line /Rect [120 60 200 140] /L [122 62 198 138] /C [0 0 0] >>");
  hand_object(&h, "<< /Type /Annot /Subtype /Link /Rect [220 60 280 100] /Border [0 0 1] /C [1 0 0] /A << /S /URI /URI (mailto:keeper@example.org) >> >>");
  hand_object(&h, "<< /Type /Annot /Subtype /Popup /Rect [220 110 280 150] >>");
  hand_object(&h, "<< /Type /Annot /Subtype /Underline /Rect [90 264 118 284] /C [0 0 1] /QuadPoints [90 282 118 282 90 266 118 266] >>");
  hand_stream(&h, "/Type /XObject /Subtype /Form /BBox [0 0 120 20] /Resources << /Font << /F1 3 0 R >> >>",
      AZA_STR("/Tx BMC .9 .95 1 rg 0 0 120 20 re f 0 g BT /F1 12 Tf 4 6 Td (Filled in) Tj ET EMC"));
  hand_stream(&h, "/Type /XObject /Subtype /Form /BBox [0 0 16 16]", AZA_STR("0 0 16 16 re S 2 w 3 8 m 7 3 l 13 13 l S"));
  hand_stream(&h, "/Type /XObject /Subtype /Form /BBox [0 0 16 16]", AZA_STR("0 0 16 16 re S"));
  hand_end(&h, "");
  hand_save(&h, path);
}

// Fonts whose letters only the font's own file names: what Core Graphics wrote beside it is taken away.
static void unsaid(const char *path) {
  CGContextRef c = press(path, NULL, NULL, 0);
  static const char *const faces[] = {"STIXGeneral-Regular", "Hoefler Text", "Hiragino Mincho ProN"};
  for (int k = 0; k < 3; k++) {
    CGPDFContextBeginPage(c, NULL);
    set_text(c, k < 2 ? "Nobody says what these letters are, 1923." : "港の灯台には、毎晩ひとりの男が。", faces[k], 14, CGRectMake(40, 40, 340, 515), kCTTextAlignmentNatural, false);
    CGPDFContextEndPage(c);
  }
  CGPDFContextClose(c); CGContextRelease(c);
  AzaBuf all = {0};
  aza_read_file(&all, path, NULL);
  for (char *at = all.at, *end = all.at + all.length; (at = memmem(at, (size_t)(end - at), "/ToUnicode", 10));) memcpy(at, "/ToNothing", 10);
  aza_write_file(path, aza_all(&all), NULL);
  aza_free(&all);
}

static void linked(const char *path) {
  Hand h; hand_begin(&h);
  hand_object(&h, "<< /Type /Catalog /Pages 2 0 R /Outlines 8 0 R /Names << /Dests << /Names [(later) [6 0 R /XYZ 0 700 0] (last) << /D [7 0 R /Fit] >>] >> >> /Dests << /Old [7 "
                  "0 R /FitH 700] >> >>");
  hand_object(&h, "<< /Type /Pages /Kids [5 0 R 6 0 R 7 0 R] /Count 3 /MediaBox [0 0 612 792] /Resources << /Font << /F1 3 0 R >> >> >>");
  hand_object(&h, TIMES);
  hand_stream(&h, "", AZA_STR("BT /F1 12 Tf 72 700 Td (To the web, to a page, by name, by an old name.) Tj ET"));
  hand_object(&h, "<< /Type /Page /Parent 2 0 R /Contents 4 0 R /Annots [16 0 R 17 0 R 18 0 R 19 0 R 20 0 R 21 0 R 22 0 R 23 0 R] >>");
  hand_object(&h, "<< /Type /Page /Parent 2 0 R /Contents 4 0 R /Rotate 90 /Annots [16 0 R] >>");
  hand_object(&h, "<< /Type /Page /Parent 2 0 R /Contents 4 0 R /CropBox [50 50 500 750] /Annots [16 0 R] >>");
  hand_object(&h, "<< /Type /Outlines /First 9 0 R /Last 14 0 R /Count 5 >>");
  hand_object(&h, "<< /Title (Part One) /Parent 8 0 R /Dest [5 0 R /Fit] /First 10 0 R /Last 12 0 R /Next 13 0 R /Count 3 >>");
  hand_object(&h, "<< /Title (\\376\\377\\000C\\000h\\000\\351) /Parent 9 0 R /A << /S /GoTo /D [6 0 R /Fit] >> /Next 11 0 R >>");
  hand_object(&h, "<< /Title (By name) /Parent 9 0 R /Dest (last) /Prev 10 0 R /Next 12 0 R >>");
  hand_object(&h, "<< /Title (By an old name) /Parent 9 0 R /Dest /Old /Prev 11 0 R >>");
  hand_object(&h, "<< /Title (Nowhere) /Parent 8 0 R /First 15 0 R /Last 15 0 R /Prev 9 0 R /Next 14 0 R /Count 1 >>");
  hand_object(&h, "<< /Title (Round again) /Parent 8 0 R /Dest [1 /Fit] /Prev 13 0 R /Next 9 0 R >>");
  hand_object(&h, "<< /Title (Under nowhere) /Parent 13 0 R /Dest [7 0 R /Fit] >>");
  hand_object(&h, "<< /Type /Annot /Subtype /Link /Rect [72 695 140 712] /A << /S /URI /URI (https://example.org/a%%20b?c=d) >> >>");
  hand_object(&h, "<< /Type /Annot /Subtype /Link /Rect [140 695 200 712] /Dest [7 0 R /Fit] >>");
  hand_object(&h, "<< /Type /Annot /Subtype /Link /Rect [200 695 250 712] /Dest (later) >>");
  hand_object(&h, "<< /Type /Annot /Subtype /Link /Rect [250 695 330 712] /A << /S /GoTo /D /Old >> >>");
  hand_object(&h, "<< /Type /Annot /Subtype /Link /Rect [72 600 100 580] /A << /S /Named /N /NextPage >> >>");
  hand_object(&h, "<< /Type /Annot /Subtype /Square /Rect [300 300 400 400] /C [1 0 0] /IC [1 .9 .9] /BS << /W 4 >> >>");
  hand_object(&h, "<< /Type /Annot /Subtype /Stamp /Rect [100 300 200 350] /F 4 /AP << /N 24 0 R >> >>");
  hand_object(&h, "<< /Type /Annot /Subtype /Stamp /Rect [100 200 200 250] /F 2 /AP << /N 24 0 R >> >>");
  hand_stream(&h, "/Type /XObject /Subtype /Form /BBox [0 0 50 50] /Resources << /Font << /F1 3 0 R >> >>",
      AZA_STR("0 .5 0 rg 0 0 50 50 re f 1 g BT /F1 12 Tf 4 20 Td (Stamped) Tj ET"));
  hand_object(&h, "<< /Title (  The Lantern\\\\Harbour  ) /Author (\\376\\377\\000Z\\000o\\000\\353) >>");
  hand_end(&h, "/Info 25 0 R");
  hand_save(&h, path);
}

static void damaged(const char *path) {  // no table of where its objects are, and cut off
  Hand h; hand_begin(&h);
  hand_object(&h, "<< /Type /Catalog /Pages 2 0 R >>");
  hand_object(&h, "<< /Type /Pages /Kids [4 0 R] /Count 1 >>");
  hand_object(&h, TIMES);
  hand_object(&h, "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Resources << /Font << /F1 3 0 R >> >> /Contents 5 0 R >>");
  hand_stream(&h, "", AZA_STR("BT /F1 12 Tf 72 700 Td (Still here.) Tj ET"));
  hand_save(&h, path);
}
static void garbage(const char *path) { aza_write_file(path, AZA_STR("%PDF-1.4\nnothing of the kind\n%%EOF\n"), NULL); }

// ---- by Core Graphics -------------------------------------------------------------------------------------------------------------------

static CGContextRef press(const char *path, const void **keys, const void **values, int count) {
  CFURLRef url = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)path, (CFIndex)strlen(path), false);
  CFDictionaryRef about = CFDictionaryCreate(NULL, keys, values, count, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
  CGRect box = CGRectMake(0, 0, 420, 595);
  CGContextRef c = CGPDFContextCreateWithURL(url, &box, about);
  CFRelease(about); CFRelease(url);
  return c;
}

static void set_text(CGContextRef c, const char *words, const char *face, double size, CGRect in, CTTextAlignment align, bool vertical) {
  CFStringRef text = CFStringCreateWithCString(NULL, words, kCFStringEncodingUTF8), name = CFStringCreateWithCString(NULL, face, kCFStringEncodingUTF8);
  CTFontRef font = CTFontCreateWithName(name, size, NULL);
  CTParagraphStyleSetting setting = {kCTParagraphStyleSpecifierAlignment, sizeof align, &align};
  CTParagraphStyleRef style = CTParagraphStyleCreate(&setting, 1);
  const void *keys[] = {kCTFontAttributeName, kCTParagraphStyleAttributeName, kCTVerticalFormsAttributeName}, *values[] = {font, style, vertical
      ? kCFBooleanTrue : kCFBooleanFalse};
  CFDictionaryRef look = CFDictionaryCreate(NULL, keys, values, 3, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
  CFAttributedStringRef all = CFAttributedStringCreate(NULL, text, look);
  CTFramesetterRef setter = CTFramesetterCreateWithAttributedString(all);
  CGPathRef shape = CGPathCreateWithRect(in, NULL);
  int way = kCTFrameProgressionRightToLeft;
  CFNumberRef number = CFNumberCreate(NULL, kCFNumberIntType, &way);
  const void *frame_keys[] = {kCTFrameProgressionAttributeName}, *frame_values[] = {number};
  CFDictionaryRef down = vertical ? CFDictionaryCreate(NULL, frame_keys, frame_values, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks) : NULL;
  CTFrameRef frame = CTFramesetterCreateFrame(setter, CFRangeMake(0, 0), shape, down);
  CTFrameDraw(frame, c);
  if (down) CFRelease(down);
  CFRelease(number); CFRelease(frame); CGPathRelease(shape); CFRelease(setter); CFRelease(all); CFRelease(look); CFRelease(style); CFRelease(font); CFRelease(name);
      CFRelease(text);
}

#define PROSE "The affair of the flying offices began on a windy afternoon, fifty fishermen after the first ferry. “Nothing fits,” said the warden — naïvely — and shuffled off. " \
              "The coffee was cold; the efficient clerk had left at half past four, as he always did when the wind was from the west."

static void latin(const char *path) {
  CGContextRef c = press(path, (const void *[]){kCGPDFContextTitle, kCGPDFContextAuthor}, (const void *[]){CFSTR("The Flying Offices"), CFSTR("A. Warden")}, 2);
  const char *faces[] = {"Hoefler Text", "Times New Roman", "Helvetica Neue", "New York", "Baskerville"};
  for (int k = 0; k < 5; k++) {
    CGPDFContextBeginPage(c, NULL);
    set_text(c, "Chapter " PROSE "\n" PROSE, faces[k], 12, CGRectMake(40, 40, 340, 515), k == 1 ? kCTTextAlignmentJustified : kCTTextAlignmentNatural, false);
    CGPDFContextEndPage(c);
  }
  CGPDFContextClose(c); CGContextRelease(c);
}

static void scripts(const char *path) {
  CGContextRef c = press(path, NULL, NULL, 0);
  static const struct { const char *face, *words; bool vertical; } pages[] = {
    {"Geeza Pro", "وقف الحارس عند باب الميناء ينتظر السفينة الأخيرة.\nكان الليل هادئا، ولم يكن في المكان أحد سواه.\nفي عام 1923 وصلت (السفينة) إلى الميناء.", false},
    {"Arial Hebrew", "השומר עמד בשער הנמל וחיכה לספינה האחרונה.\nהלילה היה שקט, ואיש לא היה שם מלבדו.\nבשנת 1923 הגיעה Lantern לנמל.", false},
    {"Hiragino Mincho ProN", "港の灯台には、毎晩ひとりの男がのぼっていった。風の強い夜も、雨の夜も、灯りをともすためである。\n「今日も静かだ」と彼は言った。", false},
    {"Hiragino Mincho ProN", "港の灯台には、毎晩ひとりの男がのぼっていった。風の強い夜も、雨の夜も、灯りをともすためである。", true},
    {"PingFang SC", "港口的灯塔每晚都有一个人上去点灯。风大的夜里也是，下雨的夜里也是。\n“今天也很安静。”他说。", false},
    {"Apple SD Gothic Neo", "항구의 등대에는 매일 밤 한 남자가 올라갔다. 바람이 센 밤에도, 비가 오는 밤에도.", false},
    {"Thonburi", "ยามเฝ้าประตูท่าเรือรอเรือลำสุดท้าย คืนนั้นเงียบมาก", false},
    {"Kohinoor Devanagari", "पहरेदार बंदरगाह के द्वार पर आखिरी जहाज़ की प्रतीक्षा कर रहा था।", false},
    {"Times New Roman", "Ελληνικά και Русский текст, zażółć gęślą jaźń, e\xcc\x81tude, 𝒜 and 😀 end.", false},
  };
  for (size_t k = 0; k < sizeof pages / sizeof *pages; k++) {
    CGPDFContextBeginPage(c, NULL);
    set_text(c, pages[k].words, pages[k].face, 14, CGRectMake(40, 40, 340, 515), kCTTextAlignmentNatural, pages[k].vertical);
    CGPDFContextEndPage(c);
  }
  CGPDFContextClose(c); CGContextRelease(c);
}

static void spread(const char *path) {
  CGContextRef c = press(path, NULL, NULL, 0);
  CGPDFContextBeginPage(c, NULL);
  set_text(c, "Two Columns, Set Properly", "Hoefler Text", 18, CGRectMake(40, 530, 340, 30), kCTTextAlignmentCenter, false);
  set_text(c, PROSE "\n" PROSE, "Hoefler Text", 10, CGRectMake(40, 40, 160, 470), kCTTextAlignmentJustified, false);
  set_text(c, PROSE "\n" PROSE, "Hoefler Text", 10, CGRectMake(220, 40, 160, 470), kCTTextAlignmentJustified, false);
  CGPDFContextEndPage(c);
  CGPDFContextBeginPage(c, NULL);
  set_text(c, PROSE, "Hoefler Text", 10, CGRectMake(40, 340, 160, 170), kCTTextAlignmentNatural, false);
  set_text(c, PROSE, "Hoefler Text", 10, CGRectMake(220, 300, 160, 210), kCTTextAlignmentNatural, false);
  set_text(c, "A figure stands here, and what it says is set across the whole of the page in one long line or two.", "Hoefler Text", 10, CGRectMake(40, 220, 340, 40),
      kCTTextAlignmentNatural, false);
  set_text(c, PROSE, "Hoefler Text", 10, CGRectMake(40, 40, 160, 170), kCTTextAlignmentNatural, false);
  set_text(c, PROSE, "Hoefler Text", 10, CGRectMake(220, 40, 160, 170), kCTTextAlignmentNatural, false);
  CGPDFContextEndPage(c);
  CGPDFContextClose(c); CGContextRelease(c);
}

static void with_password(const char *path, CFStringRef user) {
  CGContextRef c = press(path, (const void *[]){kCGPDFContextOwnerPassword, kCGPDFContextUserPassword, kCGPDFContextTitle}, (const void *[]){CFSTR("keeper"), user,
      CFSTR("Kept Shut")}, 3);
  CGPDFContextBeginPage(c, NULL);
  set_text(c, "Behind a password.", "Helvetica", 12, CGRectMake(40, 40, 340, 515), kCTTextAlignmentNatural, false);
  CGPDFContextEndPage(c);
  CGPDFContextClose(c); CGContextRelease(c);
}
static void locked(const char *path) { with_password(path, CFSTR("lantern")); }
static void no_copying(const char *path) { with_password(path, CFSTR("")); }

static const struct { const char *name; void (*make)(const char *path); } books[] = {
  {"plain", plain}, {"columns", columns}, {"across", across}, {"table", table}, {"turned90", turned90}, {"turned180", turned180}, {"turned270", turned270}, {"cropped", cropped},
  {"aslant", aslant}, {"forms", forms}, {"scanned", scanned}, {"type3", type3}, {"encodings", encodings}, {"cjk", cjk}, {"cids", cids}, {"actual", actual}, {"oddities", oddities},
  {"linked", linked}, {"set_well", set_well}, {"noted", noted}, {"unsaid", unsaid}, {"damaged", damaged}, {"garbage", garbage}, {"latin", latin}, {"scripts", scripts}, {"spread",
      spread}, {"locked", locked}, {"no_copying", no_copying},
};
