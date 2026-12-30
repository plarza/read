// Invented books, up to 256: a title, an author, a cover drawn here, and eight chapters of prose nobody wrote before.
#pragma once
#include <stdbool.h>
enum { MADE_CHAPTERS = 8, MADE_PARAGRAPHS = 64 };
extern int made_count;
const char *made_title(int i);
const char *made_author(int i);
const char *made_words(int book, int chapter, int paragraph); // from 0; good until 16 more were asked for
const char *made_book(int i);                                 // its file, in $MADE, written the first time
