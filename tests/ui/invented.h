// Invented books, up to 256: a title, an author, a cover drawn here, and eight chapters of prose nobody wrote before.
#pragma once
#include <stdbool.h>
enum { MADE_CHAPTERS = 8, MADE_PARAGRAPHS = 64 };
extern int made_count;
const char *made_title(int i);
const char *made_author(int i);
const char *made_words(int book, int chapter, int paragraph); // from 0; good until 16 more were asked for
const char *made_book(int i);                                 // its file, in $MADE, written the first time
const char *made_small(int i);                                // one of thousands: as little of a book as there can be, with a cover
extern const int made_odd_count;
const char *made_odd(int i);                                  // one that isn't as books are: no cover, a cover as wide as a street, a title without end, none at all
