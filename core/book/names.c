// Names as numbers. Looking one up takes no lock: a slot of the table holds a number and 32 bits of the name's hash in one word,
// and is only ever written once. Adding one takes the lock, and a table grown full is followed by one twice its size, which
// holds the same; the old one stays until the end, for whoever is still looking in it. What a number says never moves.
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>

#include "markup_inside.h"

typedef struct Table {
  struct Table *before;
  uint32_t mask;
  _Atomic uint64_t slots[];  // hash << 32 | number + 1; 0 is an empty one
} Table;

enum { FIRST_PART = 256, PARTS = 23, FIRST_TABLE = 1024 };  // the texts are in parts, each twice the one before it: 2^31 in all

struct ReadNames {
  _Atomic(Table *) table;
  _Atomic(AzaStr *) parts[PARTS];
  _Atomic int32_t count;
  _Atomic(ReadTree *) tree;
  uint64_t seed;  // nobody can write a book whose names all fall into one slot
  pthread_mutex_t lock;
  AzaArena texts;
};

static inline uint64_t mixed(uint64_t h) {
  h ^= h >> 32;
  h *= 0xd6e8feb86659fd93;
  return h ^ h >> 29;
}

// Short names, as nearly all are, are two words that may overlap: nothing is read past the end, and two of the same length are
// the same if the words are.
static inline void words_of(const char *at, size_t length, uint64_t *low, uint64_t *high) {
  if (length >= 8) {
    *low = aza_le64(at);
    *high = aza_le64(at + length - 8);
  } else if (length >= 4) {
    *low = aza_le32(at);
    *high = aza_le32(at + length - 4);
  } else {
    *low = length ? (uint64_t)(uint8_t)at[0] | (uint64_t)(uint8_t)at[length >> 1] << 8 | (uint64_t)(uint8_t)at[length - 1] << 16 : 0;
    *high = 0;
  }
}

static uint32_t hash_of(uint64_t seed, AzaStr s) {
  uint64_t h = seed ^ s.length * 0x9e3779b97f4a7c15, low, high;
  size_t at = 0;
  for (; s.length - at > 16; at += 16) h = mixed(mixed(h ^ aza_le64(s.at + at)) ^ aza_le64(s.at + at + 8));
  words_of(s.at + at, s.length - at, &low, &high);
  return (uint32_t)(mixed(mixed(h ^ low) ^ high) >> 16);
}

static inline bool same(AzaStr a, AzaStr b) {
  if (a.length != b.length) return false;
  if (a.length > 16) return memcmp(a.at, b.at, a.length) == 0;
  uint64_t al, ah, bl, bh;
  words_of(a.at, a.length, &al, &ah);
  words_of(b.at, b.length, &bl, &bh);
  return al == bl && ah == bh;
}

static inline void place_of(int32_t number, int *part, uint32_t *at) {
  uint32_t n = (uint32_t)number + FIRST_PART;
  *part = 31 - __builtin_clz(n) - 8;
  *at = n - ((uint32_t)FIRST_PART << *part);
}

AzaStr read_name_text(ReadNames *names, int32_t number) {
  int part;
  uint32_t at;
  place_of(number, &part, &at);
  return atomic_load_explicit(&names->parts[part], memory_order_acquire)[at];
}

// Its number, or -1 and the empty slot it would go into.
static inline int32_t find(ReadNames *names, const Table *table, AzaStr text, uint32_t hash, uint32_t *slot) {
  for (uint32_t at = hash & table->mask;; at = (at + 1) & table->mask) {
    uint64_t is = atomic_load_explicit(&table->slots[at], memory_order_acquire);
    if (!is) {
      *slot = at;
      return -1;
    }
    if ((uint32_t)(is >> 32) == hash && same(read_name_text(names, (int32_t)(uint32_t)is - 1), text)) return (int32_t)(uint32_t)is - 1;
  }
}

static Table *table_new(uint32_t room, Table *before) {
  Table *made = aza_alloc(sizeof(Table) + room * sizeof(uint64_t));
  made->before = before;
  made->mask = room - 1;
  return made;
}

// Under the lock.
static int32_t add(ReadNames *names, AzaStr text, uint32_t hash) {
  Table *table = atomic_load_explicit(&names->table, memory_order_relaxed);
  uint32_t slot;
  int32_t number = find(names, table, text, hash, &slot);
  if (number >= 0) return number;
  number = atomic_load_explicit(&names->count, memory_order_relaxed);
  if ((uint32_t)number >= table->mask / 2) {
    Table *next = table_new((table->mask + 1) * 2, table);
    for (uint32_t i = 0; i <= table->mask; i++) {
      uint64_t is = atomic_load_explicit(&table->slots[i], memory_order_relaxed);
      if (!is) continue;
      uint32_t at = (uint32_t)(is >> 32) & next->mask;
      while (atomic_load_explicit(&next->slots[at], memory_order_relaxed)) at = (at + 1) & next->mask;
      atomic_store_explicit(&next->slots[at], is, memory_order_relaxed);
    }
    atomic_store_explicit(&names->table, next, memory_order_release);
    table = next;
    find(names, table, text, hash, &slot);
  }
  int part;
  uint32_t at;
  place_of(number, &part, &at);
  AzaStr *texts = atomic_load_explicit(&names->parts[part], memory_order_relaxed);
  if (!texts) {
    texts = AZA_ARRAY(AzaStr, (size_t)FIRST_PART << part);
    atomic_store_explicit(&names->parts[part], texts, memory_order_release);
  }
  texts[at] = aza_put_str(&names->texts, (AzaStr){text.at ? text.at : "", text.length});
  atomic_store_explicit(&names->count, number + 1, memory_order_relaxed);
  atomic_store_explicit(&table->slots[slot], (uint64_t)hash << 32 | (uint32_t)(number + 1), memory_order_release);
  return number;
}

int32_t read_name_known(ReadNames *names, AzaStr text) {
  uint32_t slot;
  return find(names, atomic_load_explicit(&names->table, memory_order_acquire), text, hash_of(names->seed, text), &slot);
}

int32_t read_name(ReadNames *names, AzaStr text) {
  uint32_t slot, hash = hash_of(names->seed, text);
  int32_t number = find(names, atomic_load_explicit(&names->table, memory_order_acquire), text, hash, &slot);
  if (number >= 0) return number;
  pthread_mutex_lock(&names->lock);
  number = add(names, text, hash);
  pthread_mutex_unlock(&names->lock);
  return number;
}

ReadTree *read_names_tree(ReadNames *names, ReadTree *put) { return atomic_exchange_explicit(&names->tree, put, memory_order_acq_rel); }

static void names_end(void *snap) {
  ReadNames *names = snap;
  read_tree_free(atomic_load(&names->tree));
  for (Table *t = atomic_load(&names->table), *before; t; t = before) {
    before = t->before;
    free(t);
  }
  for (int i = 0; i < PARTS; i++) free(atomic_load(&names->parts[i]));
  aza_arena_free(&names->texts);
  pthread_mutex_destroy(&names->lock);
}

ReadNames *read_names_new(void) {
#define READ_TAG_TEXT(name, text) AZA_STR(text),
  static const AzaStr tags[] = {READ_TAGS(READ_TAG_TEXT)};
#undef READ_TAG_TEXT
  ReadNames *names = aza_snap_new(sizeof *names, names_end);
  pthread_mutex_init(&names->lock, NULL);
  names->seed = aza_random_u64();
  atomic_store_explicit(&names->table, table_new(FIRST_TABLE, NULL), memory_order_release);
  for (int i = 0; i < READ_TAG_COUNT; i++) read_name(names, tags[i]);
  return names;
}
