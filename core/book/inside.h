// What the files of this folder share. First a hash table of numbers: from a hash to whatever it was put in for. Two things with one hash are both in it, and whoever looks
// compares.
#pragma once
#include <stdlib.h>

#include "../read.h"

typedef struct { uint64_t hash; int32_t value; } ReadSlot;     // value -1: empty
typedef struct { ReadSlot *slots; uint32_t room, count; } ReadTable;

static inline uint64_t read_mix(uint64_t a, uint64_t b) {
  a = (a ^ b) * 0x9e3779b97f4a7c15;
  a = (a ^ a >> 32) * 0xd6e8feb86659fd93;
  return a ^ a >> 32;
}
// Its beginning is chosen at random by whoever keeps a table, so that nobody can write a book whose names all fall in one place.
static inline uint64_t read_hash(uint64_t seed, AzaStr s) {
  uint64_t h = seed ^ s.length;
  for (size_t i = 0; i < s.length; i += 8) {
    uint64_t word = 0;
    memcpy(&word, s.at + i, s.length - i < 8 ? s.length - i : 8);
    h = read_mix(h, word);
  }
  return h;
}
// The values put in for `hash`, one after another, in the order they came: start with `at` 0, and end at -1.
static inline int32_t read_table_next(const ReadTable *t, uint64_t hash, uint32_t *at) {
  if (!t->room) return -1;
  for (;; ++*at) {
    const ReadSlot *slot = &t->slots[(hash + *at) & (t->room - 1)];
    if (slot->value < 0) return -1;
    if (slot->hash == hash) { ++*at; return slot->value; }
  }
}
// So that `count` more fit without its moving.
static inline void read_table_room(ReadTable *t, size_t count) {
  uint32_t room = t->room ? t->room : 16;
  while (room < 1u << 30 && room / 2 <= t->count + count) room *= 2;
  if (room <= t->room) return;
  ReadTable more = {.room = room, .count = t->count};
  more.slots = aza_grow(NULL, aza_times(room, sizeof *more.slots));
  memset(more.slots, -1, room * sizeof *more.slots);
  // From an empty place on, so that those of one hash stay in their order.
  uint32_t first = 0;
  while (t->room && t->slots[first].value >= 0) first++;
  for (uint32_t k = 0; k < t->room; k++) {
    ReadSlot slot = t->slots[(first + k) & (t->room - 1)];
    if (slot.value < 0) continue;
    uint32_t at = (uint32_t)slot.hash & (room - 1);
    while (more.slots[at].value >= 0) at = (at + 1) & (room - 1);
    more.slots[at] = slot;
  }
  free(t->slots);
  *t = more;
}
static inline void read_table_put(ReadTable *t, uint64_t hash, int32_t value) {
  if (t->count * 2 >= t->room) read_table_room(t, 1);
  uint32_t at = (uint32_t)hash & (t->room - 1);
  while (t->slots[at].value >= 0) at = (at + 1) & (t->room - 1);
  t->slots[at] = (ReadSlot){hash, value};
  t->count++;
}
static inline void read_table_free(ReadTable *t) { free(t->slots); *t = (ReadTable){0}; }

// bytes for `%20` and its kind, in place of what was in `out`. False: one of them says nothing, and the name is meant as it stands
bool read_unescape(AzaBuf *out, AzaStr s);
