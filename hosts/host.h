// What the iPhone's app and the Mac's have in common: where the library is, opening it beside the GPU, and what the interface asks for. The rest is ios.m's and mac.m's.
#pragma once
#import "gpu.h"
#import "view.h"
#define Rect AzRect
#include "books.h"
#include "read_ui.h"
#undef Rect

extern ReadLibrary *app_library; // open from app_view on
extern AzView *app_shown;
extern AzApp app_ways;   // what the interface is given a touch and a key by
extern bool app_light;   // what is on the screen is light, as it was when UI_BARS was asked last
extern bool app_testing; // `-uiTesting`, or a library of its own: no account, nothing of his, and never in front

NSString *app_setting(NSString *name);  // READ_… of the environment, or of the arguments (`-READ_LIBRARY <path>`), or nil
void app_begin(bool phone);             // first thing in main: the GPU and the library are made while the system says hello
AzView *app_view(bool dark); // waits for them, and for the interface. From here on there is something to be seen
void app_rests(void); // each host's: it is left, and says how large it was
void app_keep_size(CGFloat scale, CGFloat left, CGFloat top, CGFloat right, CGFloat foot); // its margins: what an island and a home line take
void app_tell(void (^what)(void));      // with the lock, and a frame after it
bool app_command(const char *name);
void app_add(NSArray<NSURL *> *files, bool open);
void app_opened(NSURL *url);                        // from another app: a book, or an address of ours
Class app_late(NSString *framework, NSString *name); // a class of something that is only loaded once it is asked for: at launch nothing of it is there
CGRect app_place(CGRect r);                         // the interface's points as the view's
void app_do(UiWish wish, NSString *text, CGRect r); // each host's own; on the main thread
void app_play(NSString *file, CGRect r);            // a film out of a book, over the page where it stands; r empty: a sound, only heard. "" ends it
void app_pause(bool rests);                         // the sound
void app_seek(double to);
id app_translation(NSString *text);                 // the system's view controller for it, or nil: it has none
