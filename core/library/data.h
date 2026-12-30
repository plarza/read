// What Read keeps, for the library here and for the Kindle's helper: the collections, and which of a book's places stands.
#pragma once
#include "../read.h"
#include "sync/sync.h"

AzaSync *read_data_open(const char *folder, AzaFetch covers);   // NULL: in memory
bool read_data_device(AzaSync *sync, char device[17], AzaError *error);   // this device's name in `places`: made once

// Where one device is in a book. Libraries/data/src/place.rs has the rules and their tests.
typedef struct { AzaStr anchor, chapter; int64_t at, knew; double progress; } ReadPlace;   // chapter: or none
bool read_place(AzaArena *arena, AzaStr json, ReadPlace *out);
void read_place_json(const ReadPlace *place, AzaBuf *out);      // the same bytes as the Rust
int32_t read_place_shown(const ReadPlace *all, int32_t count);  // which one stands, or -1
ReadPlace read_place_next(AzaStr anchor, double progress, AzaStr chapter, int64_t now, const ReadPlace *all, int32_t count);
