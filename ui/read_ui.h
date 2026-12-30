// Read's interface as the system's side of it sees it (hosts/): what it needs from there, and what it is told. Call all of it with az_lock held.
#pragma once
#include "library/library.h"
#include "ui.h"

// What only the system can do. Called with the lock held, from any thread: nothing here may wait.
typedef enum {
  UI_PICK_BOOKS,          // files, to be added: ui_add
  UI_PICK_COVER,          // a picture, for the book in `text`: ui_cover
  UI_OPEN_URL,            // text: a web or mail address, or the aza app's
  UI_COPY, UI_SHARE,      // text
  UI_LOOK_UP, UI_TRANSLATE,   // text, at `r`
  UI_FELT,                // in the hand: "tick", "grab", "done", "no"
  UI_BARS,                // "" hides the status bar and the home line, "1" shows them
  UI_SIGN_IN_PAGE,        // a Mac: nothing to do, the QR code is drawn here; a phone: opens the aza app
  UI_PLAY,                // a sound or a film: text is its file, "" stops it. A film stands at `r`, with the system's own controls, and is told again when that moves; a sound is only heard, `r` is
                          // empty, and the page draws it: tell ui_playing how far it is
  UI_PAUSE,               // a sound: "1" it rests, "" it goes on
  UI_SEEK,                // a sound: text is the second it goes on from
} UiWish;
typedef struct { void (*wish)(UiWish wish, const char *text, Rect r); } UiHost;

AzApp ui_open(ReadLibrary *library, UiHost host, bool wide, bool dark);
void ui_welcome(void);                                          // after ui_open, in the app itself and never in a test: signing in is offered once to somebody who has no account
void ui_dark(bool dark);                                        // the system's, for a theme that follows it
void ui_library_changed(void);
void ui_book_moved(const char *book);
void ui_add(const char *const *paths, int count, bool open);    // open: one came from elsewhere, to be read
void ui_cover(const char *book, const char *path);
bool ui_url(const char *url);                                   // network-aza-read://…, or the aza app's answer
bool ui_command(const char *name);                              // from the menus of a Mac and an iPad's keys: "find" "add" "library" "settings" "bigger" "smaller" "actual" "bookmark" "contents"; false: it can't be now
bool ui_can(const char *name);                                  // for greying it
void ui_playing(double at, double length, bool going);          // a sound, in seconds: as it begins or stops, once it is known how long it is, after a jump, and four times a second meanwhile. At its end: at == length, not going
void ui_leaves(void);                                           // to the background
void ui_warned(void);                                           // memory
void ui_close(void);
