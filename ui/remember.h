// A moment in a book, found by what somebody remembers of it (remember.c).
#pragma once
#include "app.h"
typedef struct { const char *book, *words, *lead, *passage; } Moment;   // the book's title; what may be said of it; how the passage begins, to be searched for; and as it is read
int remember(const char *said, const char *book, const Moment **out, int most);   // the likeliest first; `book` a title, or NULL: all
bool moment_here(const Moment *m);                               // its book is
void moment_go(const Moment *m);                                // to that very place, in its book
float moment_draw(const Moment *m, const char *over, Rect r, int what, int n, bool chosen, float alpha, bool draw);   // gives back how high it is; `over`: which book, or NULL
