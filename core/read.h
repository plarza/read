// What every part of Read's core shares. C on libaza (aza/protocol, c/); `book/` also runs on the Kindle and asks
// nothing of the system. Text is UTF-16 units once it is a chapter's, as every CFI ever written counts it; UTF-8 before.
#pragma once
#include "base/base.h"
#include "base/snap.h"
#include "base/task.h"

typedef struct { int32_t from, to; } ReadSpan;                // [from, to)
typedef struct { float x, y, w, h; } ReadBox;                 // points, y down
static inline int32_t read_span_length(ReadSpan s) { return s.to - s.from; }
static inline bool read_span_has(ReadSpan s, int32_t at) { return at >= s.from && at < s.to; }
static inline bool read_span_meets(ReadSpan a, ReadSpan b) { return a.from < b.to && b.from < a.to; }
static inline float read_most(float a, float b) { return a > b ? a : b; }
static inline float read_least(float a, float b) { return a < b ? a : b; }

// How many of the first `count` (which hold for the first so many and for none after) hold: the index of the first that doesn't.
#define READ_PARTITION(out, count, k, holds)                                                                     \
  do {                                                                                                           \
    int32_t lo_ = 0, hi_ = (int32_t)(count);                                                                     \
    while (lo_ < hi_) { int32_t k = (lo_ + hi_) / 2; if (holds) lo_ = k + 1; else hi_ = k; }                      \
    (out) = lo_;                                                                                                 \
  } while (0)

// Everything made here that is `const X *` is counted (base/snap.h): aza_snap_hold, aza_snap_drop. It never changes once
// it is made, so any thread may read it.
