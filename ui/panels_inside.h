// What panels.c, contents.c, find.c and looks.c share: one sheet, or card, and what each of the three puts on it.
#pragma once
#include "app.h"

enum { H_TAB = H_PANEL, H_LINE, H_MARKED, H_MARK_TINT, H_MARK_AWAY, H_FIELD, H_FIELD_CLEAR, H_MATCH, H_LAYOUT, H_PAPER, H_FACE, H_LETTER, H_AMOUNT, H_TURN, H_BODY };

uint64_t book_number(void);                                       // which one is open: a number of its own, where a pointer may be another's by now
void go_and_read(void);                                         // something was chosen: the panel goes, and the page is there to be read
float row_type(void);                                           // how large the words of a row are: a finger's, or a mouse's
void tabs(Rect r, const char *const *names, int n, int on_, Spring *at, float alpha, int what);   // one of a few, on a track
bool tabs_step(Spring *at, int on_, float dt);
void nothing(Rect r, AzIcon icon, const char *words, float alpha);
float card_head(void);                                          // so far under its upper edge what is on it begins
void percent_text(char out[8], double progress);                // begun is never 0%
void head_text(float x, float baseline, float w, const char *title, float alpha);   // over a group in a list

void contents_open(void);
float contents_high(float wide);                                // all of what is on it now
bool contents_step(float dt);
void contents_draw(Rect card, float alpha);
void contents_act(AzHot h);
bool contents_hold(AzHot h);
AzGrab contents_grab(const AzHand *h);
uint64_t contents_which(int what, int n);
AzValue contents_value(int what, int n);
void contents_end(void);
bool contents_ready(float wide, bool again);                               // makes a little of what it will need first, before it is opened; true: there is more

void find_open(void);
float find_high(void);
void find_draw(Rect card, float alpha);
void find_act(AzHot h);
bool find_key(int key);
void find_typed(const char *text, bool done);
void find_left(void);                                           // without anything chosen: back to where one was
void find_end(void);

void looks_open(void);
float looks_high(float wide);                                   // all of it
float looks_cut(float wide, float about);                       // about so much of it: its last row is seen to go on
bool looks_step(float dt);
void looks_draw(Rect card, float alpha);
void looks_act(AzHot h, float x);
AzGrab looks_grab(const AzHand *h);
bool looks_key(int key);
AzValue looks_value(int what, int n);
void looks_nudge(int what, int n, int by);
void looks_end(void);
bool looks_ready(void);
