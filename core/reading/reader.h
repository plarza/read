// The book being read, an EPUB or a PDF: where the reader is in it, going to other places, and what is marked there. It has no screen: it says which page is
// showing, and what is beside it. All of it is called with the app's lock held, and none of it waits, but for a chapter that isn't set yet: that takes
// less than a frame.
#pragma once
#include "../library/library.h"
#include "../page/set.h"
#include "../pdf/pdf.h"

typedef enum { READ_AUTO, READ_WHITE, READ_SEPIA, READ_GREY, READ_BLACK, READ_PAPERS } ReadPaperKind;
typedef struct {
  bool scroll;                                                  // else pages
  ReadFace face;
  float size, leading, margin, width;                           // width: in ems; 0 to the margins
  bool justify, hyphens, spread;
  ReadPaperKind paper;
} ReadTypography;                                               // compare with memcmp: zero it first
#define READ_SIZE_LEAST 12.f
#define READ_SIZE_MOST 36.f
ReadTypography read_typography(bool phone);                     // as it was kept (the preference "typography", JSON as Typography.swift writes it), or as it is at first
void read_typography_keep(const ReadTypography *t);
ReadPaper read_paper(ReadPaperKind kind, bool dark);            // the colours, for AUTO by the app's own
extern const char *const read_paper_names[READ_PAPERS];

typedef struct ReadReader ReadReader;
typedef enum { READ_STAYS, READ_ON, READ_BACK } ReadMove;       // how the page showing becomes the next: in place, or it comes in from that side
typedef struct {
  void (*show)(void *context, ReadMove move);                   // another page is showing
  void (*again)(void *context);                                 // the same one, drawn again: marks, a match, colours
  void (*outside)(void *context, const char *url);              // a link out of the book
  void *context;
  void (*screen)(void *context, int32_t direction);             // in a scroll a turn is a screen on (1) or back (-1), and the scroll is the host's. May be NULL
} ReadHost;                                                     // none of it is called from inside read_open

// What was made ready before it was asked for: the four books read last from launch, any other from the finger going down (desk.c). Any thread.
void read_ready(ReadLibrary *l, const ReadBook *b, const ReadTypography *t, float w, float h);
void read_ready_forget(void);                                   // the system wants its memory

ReadReader *read_open(ReadLibrary *l, const char *book, const ReadTypography *t, bool dark, float w, float h, ReadHost host, AzaError *error);
void read_close(ReadReader *r);                                 // it is there at once when it is opened again
const char *read_open_id(const ReadReader *r);
bool read_is_pdf(const ReadReader *r);
void read_restyle(ReadReader *r, const ReadTypography *t, bool dark);   // back at the same words, whatever changed
void read_resize(ReadReader *r, float w, float h);
void read_library_changed(ReadReader *r);                       // look at the marks again
void read_followed(ReadReader *r);                              // another device read on: goes there, unless the slider is in hand; the way back is a tap away

// ---- what is showing
typedef struct {
  int32_t part, page, pages;                                    // from 0; of how many: in the chapter, or in a PDF. About so many while a chapter of megabytes is still laid out behind its page
  int32_t left;                                                 // pages to the chapter's end (to the next line of the contents), or a PDF's
  double progress;                                              // through the whole book
  double span;                                                  // how much of it a page is
  const char *title, *author, *heading;                         // heading: the contents line it is under, or NULL
  int32_t line;                                                 // which one, or -1
  bool bookmarked, at_end, backwards, scroll;                   // backwards: its pages go from right to left
  bool can_return;                                              // there is a place to go back to
  bool matched;                                                 // a search's match is lit
  bool no_words;                                                // a PDF of pictures
} ReadNow;
ReadNow read_now(const ReadReader *r);                          // good until the next call that changes something
ReadPaper read_colours(const ReadReader *r);
const ReadLeaf *read_leaf_at(ReadReader *r, int32_t steps);     // held: the page so many on, through as many chapters as it takes; NULL past the ends
void read_land(ReadReader *r, int32_t steps);                   // the reader is on that one now: under a finger that carries the pages, all goes along. As far as there are pages
void read_rested(ReadReader *r);                                // and here it came to rest: the place is kept
int32_t read_marks_on(ReadReader *r, const ReadLeaf *l, ReadMark *out, int32_t most);
const char *read_mark_id(const ReadReader *r, int32_t mark);    // which highlight a ReadMark is, or NULL: a match
// A scroll is leaves as tall as their chapters, one under the other.
const ReadLeaf *read_scroll_start(ReadReader *r, float *y);     // held; and how far down it the top of the screen is (on a vertical one, from its right edge to the left)
const ReadLeaf *read_scroll_beside(ReadReader *r, const ReadLeaf *l, int32_t direction);   // held, or NULL
void read_scrolled(ReadReader *r, const ReadLeaf *l, float y, float screen, bool end, bool by_hand);

// ---- going places
void read_turn(ReadReader *r, int32_t direction);
void read_go(ReadReader *r, double progress);
void read_go_line(ReadReader *r, int32_t line);
void read_go_anchor(ReadReader *r, const char *anchor);
void read_go_hit(ReadReader *r, int32_t part, ReadSpan span);
void read_go_link(ReadReader *r, const ReadLeaf *l, int32_t link);
void read_scrub(ReadReader *r, double progress);                // the slider is in hand: the page follows it
void read_scrubbed(ReadReader *r, double progress);             // and was let go of
bool read_scrubbing(const ReadReader *r);
void read_mark_return(ReadReader *r);                           // before a jump; forgotten once three more pages were read
void read_go_back(ReadReader *r);
void read_forget_return(ReadReader *r);
void read_unmatch(ReadReader *r);
bool read_page_at(ReadReader *r, double progress, int32_t *page, int32_t *of);   // what the slider says under the finger

typedef struct { const char *title; int32_t level; double progress; } ReadContent;
int32_t read_contents(const ReadReader *r, const ReadContent **out);
// Of the slider: the book's chapters, small ones joined until they fit in `most`. line: where in the contents it begins, for read_go_line, or -1: before the first.
typedef struct { const char *title; double from, to; int32_t line; } ReadStretch;
int32_t read_stretches(ReadReader *r, int32_t most, const ReadStretch **out);
const char *read_heading_of(ReadReader *r, const char *anchor); // the contents line a mark is under
const char *read_heading_at(ReadReader *r, int32_t part, int32_t at);   // or a match

// ---- marking
void read_bookmark_page(ReadReader *r);                         // or unmarks it
bool read_mark_span(ReadReader *r, const ReadLeaf *l, ReadSpan span, ReadTint tint);
const ReadLeaf *read_note_of(ReadReader *r, const ReadLeaf *l, int32_t link, float wide);   // held; the note it leads to, to be shown in place, or NULL

// ---- how long it takes: from one's own page turns, the middle of the last 32 (pace.c)
void read_pace_turned(int32_t page);
void read_pace_rests(void);
void read_pace_reset(void);
int32_t read_pace_minutes(int32_t pages);                       // or -1: too little to go on
