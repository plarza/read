// What the parts of the library share: order.c, library.c, search.c, details.c, sidebar.c.
#pragma once
#include "app.h"
#include "covers.h"

// ---- which books, and in which order (order.c). They are numbers into `mine`
extern const ReadShelves *mine;                                 // the snapshot all numbers here are of; order_look takes the next one up
typedef struct { int32_t *at; int count, room; } Books;
typedef enum { BY_RECENT, BY_TITLE, BY_AUTHOR, BY_ADDED, SORTS } Sort;
extern const char *const sort_names[SORTS];
typedef enum { ALL_BOOKS, READING, FINISHED, ON_SHELF } Which;
typedef struct { Which which; char shelf[40]; } Filter;
bool order_look(void);                                          // true: there is another snapshot, and every list has to go through order_moved
void order_moved(Books *b);                                     // the same books where they are now; those that are gone are left out
int order_place(int32_t was);                                   // the same for one: -1 is gone
Sort order_now(void);
void order_by(Sort s);                                          // kept
void order_of(Books *out, Filter f);
bool order_in(const ReadBook *b, Filter f);
int order_current(void);                                        // the book to go on with, or -1
void order_find(Books *out, const char *words);                 // by title and author, the best first; no words: all, the one read last first
void order_end(void);

Filter filter_of(int n);                                        // 0 to 2, and from 3 on the shelves
int filter_number(Filter f);                                    // -1: that shelf is gone
int filter_count(int n);                                        // how many books
const char *filter_name(int n);
enum { SPINES = 4 };
int shelf_first(int n, int32_t out[SPINES]);                    // a few of the books on it; how many

// ---- how things are said (order.c)
const char *percent_of(const ReadBook *b);                      // "24%"; begun is never 0%
const char *ago(int64_t ms);                                    // "2 hours ago"
const char *count_of(int64_t n, const char *one, const char *many);
const char *called(const ReadBook *b);                          // "Title, Author", for a screen reader
AzValue reads_at(const ReadBook *b);                           // "24%", "Finished"

// ---- library.c
extern Filter filter;
void filter_set(int n);
float library_left(void);                                       // where it begins: right of the sidebar
float find_wide(float room);                                    // the search field, of so much
float head_high(void);                                          // what stands over the list
void book_menu(const char *id);                                 // what can be done with it
void shelf_menu(int n);
void shelf_show(const char *id);                                // on a phone its name comes into sight
void open_book(const char *id, int part, ReadSpan span);
int books_begin(Room *r);                                       // a scene over the whole screen for books that stand flat on it: `middle` of what they stand in
typedef struct { const ReadBook *book; float x, foot, high, raised, pressed, deep; } Stand;   // x: its left edge; deep: the board it is on, or 0
int book_stand(const Stand *s, float alpha);                    // in that scene
void book_badge(const ReadBook *b, Rect front, float alpha);

// ---- search.c
bool search_on(void);
float search_in(void);                                          // 0 to 1: how much of what lies under it it covers
bool search_step(float dt);
void search_draw(float alpha);
void search_field(float alpha);
Rect search_rect(void);                                         // where the field is; w 0: there is none
void search_begin(const char *words);
void search_end(void);
void search_act(AzHot h);
bool search_hold(AzHot h);
bool search_key(int key);
uint64_t search_which(int what, int n);
AzValue search_value(int what, int n);
void search_typed(const char *text);
void search_hand(const AzHand *h);
void search_changed(void);                                      // after order_look
void search_close(void);
Spot search_spot(const char *book);

// ---- details.c: over all of it
enum { DETAILS_END = H_DETAILS + 32 };
bool details_step(float dt);
void details_draw(void);
void details_act(AzHot h);
AzGrab details_grab(const AzHand *h);
bool details_key(int key);
int details_layers(AzLayer *out, int most);
AzValue details_value(int what, int n);
void details_typed(const char *id, const char *text, bool done);
float details_over(void);                                       // how far one of them has come, 0 to 1
bool details_on(void);
void details_close(void);                                       // at once
void ask_remove(const char *book);
void ask_remove_shelf(int n);

// ---- sidebar.c: in a window
float side_wide(void);
bool side_step(float dt);
void side_draw(void);
void side_mark(int n);                                          // while drawing: what is carried would go onto that shelf
void side_turn(void);                                           // away, or back
void side_close(void);
void me_draw(float x, float y, float size, float alpha);        // who is signed in, round
