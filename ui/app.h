// Read's interface, in C on aza's engine and Read's core. This is what its parts share; `ui.c` ties them together. All of it runs with az_lock held.
#pragma once
#include "reading/reader.h"
#include "feel.h"
#include "letters.h"
#include "books.h"
#include "read_ui.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ---- the screen, this frame
typedef struct {
  float w, h, scale, top, foot;                                 // top, foot: the island's and the home line's room; 0 in a window
  bool wide;                                                    // a window with a mouse
  bool roomy;                                                   // an iPad, or a window: 700 points and more
  bool dark;
  double now;
  float px, py;                                                 // the mouse, or -1
  bool moving;                                                  // something said that it wants another frame
  bool black;                                                   // in the dark its ground is black: always so on a phone, in a window where that was chosen
  uint32_t accent;                                              // 0xrrggbb, as it was picked; 0xffffff: none, ink itself
  float left, right;                                            // the room the island and round corners need at the sides of a phone that lies on its side; else 0
  bool first;                                                   // nothing was drawn yet: what is opened now is simply there
} Screen;
extern Screen on;
extern ReadLibrary *library;
extern const ReadShelves *shelves;                              // this frame's: held until the next
extern UiHost host;

// ---- colours by role, in light and dark (paint.c). An app has no others: the paper's are the reader's, a highlighter's its own
typedef enum { INK, QUIET, FAINT, GROUND, CARD, LINE, ACCENT, RED, ON_ACCENT } Role;
Color role(Role r);
TextStyle type(float size, float weight, Role r);
TextStyle within(TextStyle t, float max);
TextStyle in_middle(TextStyle t);
TextStyle at_right(TextStyle t);
TextStyle numbers(TextStyle t);
extern const Color tints[READ_TINTS];
extern const char *const tint_names[READ_TINTS];
const char *kept(const char *s);                                // room for labels that must live until the next frame
const char *kept_format(const char *format, ...) __attribute__((format(printf, 1, 2)));

// ---- a page of a book onto the screen (paint.c)
typedef struct { float x, y, scale; Rect seen; float alpha; } Sheet;   // where its corner stands, how large it is, and what of it is seen, in its own points
void sheet_draw(const ReadLeaf *l, const ReadPaper *paper, const ReadMark *marks, int32_t count, Sheet at);
void sheets_frame(void);                                        // lets go of what wasn't shown for a while

// ---- everything that can be touched
enum {
  H_NONE,
  H_BOOK = 1, H_CONTINUE, H_FILTER, H_NEW_SHELF, H_SORT, H_ADD, H_ME, H_SEARCH, H_CLEAR, H_HIT, H_FOUND_BOOK, H_SHELF_ROW, H_SIDE,   // library.c, search.c: from 1
  H_DETAILS = 128,                                              // details.c: from 128
  H_PAGE = 256, H_CLOSE, H_CONTENTS, H_FIND, H_LOOK, H_BOOKMARK, H_SCRUB, H_RETURN, H_FINISHED, H_TINT, H_MARK_OUT, H_COPY, H_SHARE, H_LOOK_UP, H_TRANSLATE, H_NOTE, H_MORE,   // reader.c: from 256
  H_PANEL = 512,                                                // panels.c: from 512
  H_FIRST = 1024,                                               // ui.c: from 1024
};

// ---- the library (library.c, details.c, search.c)
typedef struct { Rect r; float yaw, pitch; bool there; } Spot;  // where a book stands on the screen, for the page that comes out of it
bool library_step(float dt);
void library_draw(float away);                                  // away: 0 to 1, how far something over it has come; at 1 nothing of it is seen, and it only skips its scenes (az_scene_skip)
void library_act(AzHot h, float x, float y);
bool library_hold(AzHot h);
AzGrab library_grab(const AzHand *h);
bool library_key(int key, bool command);
int library_layers(AzLayer *out, int most);
uint64_t library_which(int what, int n);
AzValue library_value(int what, int n);
void library_typed(const char *id, const char *text, bool done);   // every field but those of the panels ("panel…") and of the settings ("settings…")
void library_pinch(AzPhase phase, float scale, float x, float y);
Spot library_spot(const char *book);
AzBook library_book(const char *book);                         // as it stands there: `open` 0
Room library_room(void);                                        // the camera and the lamps it stands under
void library_hide(const char *book);                            // it is away from where it stands; NULL: all are back
void library_find(const char *words);                           // "": the field is there to be typed in, with what was in it
void library_end(void);                                         // everything of it is closed, at once
void covers_forget(void);                                       // the system took their memory while the app was away: each is asked for again (covers.c)
void details_open(const char *book);
void name_shelf(const char *shelf, const char *book);           // shelf NULL: a new one, with the book on it if there is one

// ---- reading (reader.c, turning.c, scrubber.c)
void reader_open(const char *book, const char *anchor, int32_t part, ReadSpan span);   // anchor, or a match (part -1: none), or where it was left
void reader_close(void);
bool reader_is_open(void);                                      // to stay
float reader_in(void);                                          // 0 to 1
void media_draw(const ReadPicture *p, Rect r, Color ink);        // a sound or a film on a page, waiting to be touched (notes.c)
ReadReader *reading(void);                                      // or NULL
bool reader_step(float dt);
void reader_draw(void);
void reader_act(AzHot h, float x, float y);
bool reader_hold(AzHot h);
AzGrab reader_grab(const AzHand *h);
bool reader_wheel(const AzHot *on, AzWheel how, float dx, float dy);
void reader_pinch(AzPhase phase, float scale, float x, float y);
bool reader_key(int key, bool command);
int reader_layers(AzLayer *out, int most);
AzValue reader_value(int what, int n);
void reader_nudge(int what, int n, int by);
void reader_library_changed(void);
void reader_moved(const char *book);
void reader_controls(bool shown);
void reader_end(void);                                          // it is closed at once, without a movement
void reader_ready(const char *book);                            // makes it ready to be opened, as large as its page will be: after the first frame, and as a finger comes down on it

// ---- its panels (panels.c, looks.c): contents and marks; search; how the text is set. A sheet on a phone, a card beside the page in a window
typedef enum { PANEL_NONE, PANEL_CONTENTS, PANEL_FIND, PANEL_LOOK } Panel;
void panel_open(Panel p);
void panel_close(void);
void panel_end(void);                                           // at once, without a movement
Panel panel_now(void);
bool panel_step(float dt);
void panel_draw(void);
void panel_act(AzHot h, float x, float y);
bool panel_hold(AzHot h);
AzGrab panel_grab(const AzHand *h);
bool panel_key(int key, bool command);
int panel_layers(AzLayer *out, int most);
float panel_over(void);                                         // the same for a phone's sheet: what stands at the page's foot makes way for it
float panel_beside(void);                                       // 0 to 1: how far its card has come beside the page; 0 on a phone
float panel_top(void);
float panel_covers(void);                                       // so much of the screen's right side its card takes just now, as it comes and goes: the page may make way. 0 on a phone
uint64_t panel_which(int what, int n);
AzValue panel_value(int what, int n);
void panel_nudge(int what, int n, int by);
void panel_typed(const char *id, const char *text, bool done);
ReadTypography typography(void);                                // as it is now
void typography_set(ReadTypography t);                          // here, on the page and kept
void type_larger(int by);                                       // 0: as it is at first
bool type_can(int by);                                          // false: it can't be larger, or smaller, or is as it was at first

// ---- words set in a font of the book's or the reader's choice (written.c): lines, as many as `lines`, the last one ending in … if there is more
typedef struct { ReadFace face; float size, step; int lines; Color color; int from, to; Color behind, lit; float weight; bool even; } Written;   // the bytes from `from` to `to` lie on `behind`, as under a marker, in the colour `lit`; its a 0: in `color`. weight 0: 400. even: its lines about as long as each other, as a title's are
float written(float x, float y, float w, const char *text, const Written *how, bool draw);   // y: the top of its first line. Gives back how high it is
void written_name(float x, float baseline, float max, const char *text, ReadFace face, float size, Color c, int flags);   // one line of it: TEXT_CENTER, TEXT_RIGHT

// ---- settings (settings.c), the engine's menu
void theme_changed(void);                                       // ui.c: the preferences "appearance" or "accent" were set
void settings_open(const char *page);
void settings_frame(void);
bool settings_step(float dt);
void settings_act(AzHot h, float x);                            // what is drawn here on the menu's own rows: from H_FIRST + 16
AzGrab settings_grab(const AzHand *h);
AzValue settings_value(int what, int n);
void settings_typed(const char *id, const char *text, bool done);

void say(const char *text);
const char *well_set(const char *text);                         // what comes from below with a typewriter’s apostrophes, with a printer’s; kept until the next frame

// ---- a question over everything, or something that has to be said (ui.c). A step back, or a click beside it, is no
typedef struct {
  const char *title, *words;                                    // copied; words may be several lines
  const char *yes, *no;                                         // no NULL: there is only the one button
  bool red;                                                     // it can't be undone
  void (*did)(bool yes);
  float (*more)(Rect r, float alpha, bool draw);                // stands between the words and the buttons; gives back how high it is. Or NULL
} Question;
void question(const Question *q);
void question_away(void);                                       // without an answer
bool question_on(void);
