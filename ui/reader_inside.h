// What reader.c, turning.c, scrolling.c, scrubber.c, marking.c and notes.c tell each other.
#pragma once
#include "app.h"

enum { H_LINK = 288, H_FLIES, H_NOTE_GO, H_PICTURE, H_COLORS, H_THING, H_SOUND };   // of the reader's own, up to 319

// ---- the book that is open (reader.c)
typedef struct {
  ReadReader *r;                                                // or NULL: it can't be opened, or isn't here yet
  ReadNow now;                                                  // as of this frame
  ReadPaper paper;
  bool pdf;
  Rect page;                                                    // where a page stands: the screen but for the lines above and below it
  Spring controls;                                              // how far the bar and the slider have come
  float scale;                                                  // the page stepped back: so large it is seen
} Here;
extern Here here;
void here_changed(void);                                        // another page, another place: look again
Color ink(float alpha);                                         // the paper's
Color paper_color(float alpha);
void pane(Rect r, float radius, float solid);                   // glass in the paper's colour; `solid`: so much of the paper is in it, for words to be read on
void percent(char out[8], double progress);
bool marks_shown(void);                                         // something is marked or about to be: a tap or a turn puts that away first
Rect as_seen(Rect r);                                           // a place on the page, where it is while the page is stepped back
Rect beside_words(Rect words, float w, float h);                // where a bar so large stands next to them, whole on the screen

// ---- a leaf as it stands on the screen now
typedef struct { const ReadLeaf *leaf; float x, y, scale; } Stands;
static inline Vec2 on_leaf(const Stands *s, float x, float y) { return (Vec2){(x - s->x) / s->scale, (y - s->y) / s->scale}; }
static inline Rect off_leaf(const Stands *s, ReadBox b) { return (Rect){s->x + b.x * s->scale, s->y + b.y * s->scale, b.w * s->scale, b.h * s->scale}; }
int stands(Stands *out, int most);                              // what is showing, not what is on its way out
bool stands_at(float x, float y, Stands *out);
Rect span_on_screen(const Stands *s, ReadSpan span);            // round all of it; w 0: none of it
bool words_known(const ReadLeaf *l);                             // a PDF's are read on another thread, once its page is seen; false: not yet
ReadSpan link_words(const ReadLeaf *l, int32_t link);
void leaf_draw(const Stands *s, float alpha);                   // with its marks

// ---- pages side by side (turning.c). A place among them is told in turns from the page the reader is on, on as he reads: 1 is the next one.
void pages_show(ReadMove move);
void pages_lie(void);                                           // one page at a time, or two of a PDF: whenever the screen or the book is another
float pages_width(void);                                        // how wide each is to be
void pages_forget(void);                                        // what is held; they are asked for again
bool pages_step(float dt);
void pages_draw(float alpha);
void pages_hand(const AzHand *h);
bool pages_go(int way);                                         // a turn; false: the book ends there
void pages_go_far(bool end);                                    // to the chapter's first page or its last, or on to the next one's
bool pages_move(void);
void pages_wheel(AzWheel how, float dx, float dy);
int pages_stand(Stands *out, int most);
bool pages_where(const ReadLeaf *l, Stands *out);               // also while they move
ReadSpan pages_numbers(void);                                   // [from, to) of those seen together, two of a PDF

// ---- the whole book one below the other (scrolling.c); or, set in columns that run down, one beside the other
void scroll_show(ReadMove move);
void scroll_forget(void);
bool scroll_step(float dt);
void scroll_draw(float alpha);
void scroll_hand(const AzHand *h);
bool scroll_go(int way);                                        // a screen
void scroll_go_far(bool end);
void scroll_by(float points);
bool scroll_moves(void);
int scroll_stand(Stands *out, int most);
void scroll_pinch(AzPhase phase, float scale, float x, float y);
bool scroll_wheel(AzWheel how, float dx, float dy);             // sideways, where it is looked at closer; false: the list has it
float scroll_zoom(void);
bool scroll_at_top(void);                                       // where the book begins: pulled down from here it goes back to its shelf

// ---- anything looked at closer: a PDF's page, a picture (turning.c)
typedef struct {
  float z, x, y;                                                // so many times as large, and where its corner is then, from where it is at 1
  enum { CLOSER_RESTS, CLOSER_PINCHED, CLOSER_DRAGGED, CLOSER_GOES } how;
  Vec2 focus, was, to;
  float z0, z1;
  Spring there;
  AzScroll pan[2];
} Closer;
typedef struct { Rect thing, seen; } Bounds;                     // where it stands at 1, and where it may be seen
Bounds pages_bounds(void);
void closer_pinch(Closer *c, Bounds b, AzPhase phase, float scale, float x, float y);
void closer_hand(Closer *c, Bounds b, const AzHand *h);
void closer_by(Closer *c, Bounds b, float dx, float dy);
void closer_to(Closer *c, Bounds b, float z, float x, float y); // in a moment, about there
bool closer_step(Closer *c, Bounds b, float dt);
extern Closer closer;                                           // the page's

// ---- the slider (scrubber.c)
void scrubber_draw(float in);                                   // 0 to 1: how far it has come
float scrubber_high(void);
void scrubber_hand(const AzHand *h);
bool scrubber_held(void);
bool scrubber_step(float dt);
void scrubber_part(int by);                                     // to the chapter after, or before
AzValue scrubber_value(void);

// ---- what is selected, and what a mark can be (marking.c)
void marking_say(void);                                         // while drawing: the words on the page, for the system to select
void marking_draw(void);
ReadSpan marking_seen(const Stands *s, int32_t length);         // what of its text, so long, is on the screen
bool marking_step(float dt);
bool marking_tap(const Stands *s, float x, float y);            // a highlight there: its colours
void marking_end(void);
void marking_forget(void);
void marking_near(float x, float y);                            // a finger comes down there: that is the text it may select in
void marking_act(AzHot h);
bool marking_copy(void);
bool marking_selects(const ReadLeaf *l, ReadMark *out);         // what is selected on it, as it is drawn under a mouse: a phone does that itself

// ---- what a link, a picture, a sound opens (notes.c)
bool notes_tap(const Stands *s, float x, float y);              // there was something to open
void notes_link(int n);                                         // the n-th that was said to be on the page
void notes_thing(int n);                                        // or the n-th picture, sound or film
void notes_say(void);                                           // while drawing: the links, pictures, sounds and films there are, for the keys and a screen reader
void notes_draw(void);
bool notes_step(float dt);
void notes_act(AzHot h, float x, float y);
void note_close(void);
bool note_open(void);
void picture_close(void);
bool picture_open(void);
bool picture_pinch(AzPhase phase, float scale, float x, float y);   // true: it was for a picture
void picture_hand(const AzHand *h);
void picture_nudge(float dx, float dy);
void sound_end(void);
void sound_hand(const AzHand *h);                               // the one that plays: a touch lets it rest or go on, a drag goes to another place in it
void sound_nudge(int by);
AzValue sound_value(void);
void grown(int card, Rect r, float fx, float fy, float k);      // what was drawn from az_card_begin on comes out of a point (marking.c)
void notes_forget(void);                                        // all of it, at once
