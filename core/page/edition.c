// A whole book set for one look and one size of page. Any chapter is there when it is asked for: set already, or on the spot. The rest are made behind it, on
// every core, the nearest first, so that after a moment the whole book is.
#include "set_inside.h"

#include <os/lock.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <unistd.h>

#include <dispatch/dispatch.h>

enum {
  MOST = 1 << 24,                                               // units held, at some six bytes each. Past that the chapters farthest from the reader go, and are set again if they are come to
  LONG = 1 << 18,                                               // units that take longer than a frame
  ROUND = 1 << 15,                                              // and how many are set round a place first
  NEAR = 2,                                                     // but never those so near
  WORKERS = 16,
};

typedef struct {
  const ReadSetting *set;
  const ReadChapter *text;                                      // from an edition of the same look, or made for `round`: only its lines are to be made
  const ReadSetting *round;                                     // the pages somebody was shown before all of it was there: it will have the same ones
  bool bad, taken;
} Slot;
struct ReadEdition {
  const ReadSource *source;                                     // held
  ReadLook look;
  ReadGeometry geometry;
  bool scroll;
  ReadType *type;                                               // held
  os_unfair_lock lock;
  Slot *slots;
  int32_t count, around, working;
  int64_t weight;
  atomic_bool stopped;
};

static void end_edition(void *snap) {
  ReadEdition *e = snap;
  for (int32_t k = 0; k < e->count; k++) {
    aza_snap_drop(e->slots[k].set);
    aza_snap_drop(e->slots[k].text);
    aza_snap_drop(e->slots[k].round);
  }
  free(e->slots);
  aza_snap_drop(e->type);
  aza_snap_drop(e->source);
}

static ReadEdition *own(const ReadEdition *e) { return (ReadEdition *)e; }

const ReadEdition *read_edition(const ReadSource *s, const ReadLook *look, const ReadGeometry *g, bool scroll, const ReadEdition *after) {
  ReadEdition *e = aza_snap_new(sizeof *e, end_edition);
  e->source = aza_snap_hold(s);
  e->look = *look;
  e->geometry = *g;
  e->scroll = scroll;
  e->type = set_type(s, look);
  e->count = read_source_book(s)->part_count;
  e->slots = AZA_ARRAY(Slot, e->count + 1);
  if (after && after->source == s && memcmp(&after->look, look, sizeof *look) == 0) {
    ReadEdition *a = own(after);
    os_unfair_lock_lock(&a->lock);
    e->around = a->around;
    for (int32_t k = 0; k < e->count; k++) {
      e->slots[k].text = aza_snap_hold(a->slots[k].set ? read_setting_chapter(a->slots[k].set) : a->slots[k].text);
      e->slots[k].bad = a->slots[k].bad;
      if (e->slots[k].text) e->weight += e->slots[k].text->length;
    }
    os_unfair_lock_unlock(&a->lock);
  }
  return e;
}

static int32_t away(const ReadEdition *e, int32_t part) { return part > e->around ? part - e->around : e->around - part; }

// What is too far goes. What has to be let go of outside the lock is put in `gone`.
static void lighten(ReadEdition *e, const void **gone, int32_t *count, int32_t most) {
  while (e->weight > MOST && *count + 3 <= most) {
    int32_t far = -1;
    // The farthest stands at one end or the other of those that are held.
    for (int32_t k = 0; k < e->count && far < 0; k++) if (e->slots[k].set || e->slots[k].text) far = k;
    for (int32_t k = e->count - 1; k > far && far >= 0; k--) {
      if (!e->slots[k].set && !e->slots[k].text) continue;
      if (away(e, k) > away(e, far)) far = k;
      break;
    }
    if (far < 0 || away(e, far) <= NEAR) return;
    Slot *slot = &e->slots[far];
    e->weight -= slot->set ? read_setting_chapter(slot->set)->length : slot->text->length;
    gone[(*count)++] = slot->set;
    gone[(*count)++] = slot->text;
    gone[(*count)++] = slot->round;
    slot->round = NULL;
    slot->set = NULL;
    slot->text = NULL;
  }
}

// Its text, held; kept with the slot if `keep`. NULL: its file can't be read.
static const ReadChapter *text_of(ReadEdition *e, int32_t part, bool keep) {
  Slot *slot = &e->slots[part];
  os_unfair_lock_lock(&e->lock);
  const ReadChapter *text = aza_snap_hold(slot->set ? read_setting_chapter(slot->set) : slot->text);
  bool bad = slot->bad;
  os_unfair_lock_unlock(&e->lock);
  if (text || bad) return text;
  text = read_source_chapter(e->source, part, &e->look);
  os_unfair_lock_lock(&e->lock);
  if (!text) {
    slot->bad = true;
  } else if (keep && !slot->set && !slot->text) {
    slot->text = aza_snap_hold(text);
    e->weight += text->length;
  }
  os_unfair_lock_unlock(&e->lock);
  return text;
}

// Sets one, unless `quiet` and the edition is stopped meanwhile. Held, or NULL.
static const ReadSetting *make(ReadEdition *e, int32_t part, bool quiet) {
  Slot *slot = &e->slots[part];
  for (;;) {
    os_unfair_lock_lock(&e->lock);
    const ReadSetting *set = aza_snap_hold(slot->set), *round = aza_snap_hold(slot->round);
    os_unfair_lock_unlock(&e->lock);
    const ReadChapter *text = set ? NULL : text_of(e, part, false);
    if (!text) {
      aza_snap_drop(round);
      return set;
    }
    set = set_part(e->type, text, &e->geometry, e->scroll,
                   &(SetOnly){.paragraphs = {0, text->paragraph_count}, .starts = round ? round->starts : NULL, .start_count = round ? round->start_count : 0, .stop = quiet ? &e->stopped : NULL});
    aza_snap_drop(text);
    if (!set) {
      aza_snap_drop(round);
      return NULL;
    }
    const void *gone[64];
    int32_t count = 0;
    os_unfair_lock_lock(&e->lock);
    // Other pages were shown meanwhile, which this one doesn't have: once more.
    bool again = !slot->set && slot->round != round;
    if (again || slot->set) {
      // Made twice at once, the first stays: two would be two different pages.
      gone[count++] = set;
      set = aza_snap_hold(slot->set);
    } else {
      slot->set = aza_snap_hold(set);
      if (slot->text) gone[count++] = slot->text;
      else e->weight += read_setting_chapter(set)->length;
      gone[count++] = slot->round;
      slot->text = NULL;
      slot->round = NULL;
      lighten(e, gone, &count, 64);
    }
    os_unfair_lock_unlock(&e->lock);
    for (int32_t k = 0; k < count; k++) aza_snap_drop(gone[k]);
    aza_snap_drop(round);
    if (!again) return set;
  }
}

const ReadSetting *read_edition_at(const ReadEdition *edition, int32_t part, int32_t at) {
  ReadEdition *e = own(edition);
  if (part < 0 || part >= e->count) return NULL;
  Slot *slot = &e->slots[part];
  os_unfair_lock_lock(&e->lock);
  const ReadSetting *found = aza_snap_hold(slot->set);
  if (!found && slot->round && at >= slot->round->starts[0] && at < slot->round->starts[slot->round->start_count - 1]) found = aza_snap_hold(slot->round);
  os_unfair_lock_unlock(&e->lock);
  if (found) return found;
  const ReadChapter *text = e->scroll ? NULL : text_of(e, part, true);
  if (!text || text->length < LONG) {
    aza_snap_drop(text);
    return make(e, part, false);
  }
  const ReadSetting *round = set_part(e->type, text, &e->geometry, false, &(SetOnly){.paragraphs = set_round(text, at, ROUND), .part = true}), *gone = NULL;
  aza_snap_drop(text);
  // One paragraph longer than all that: there is nothing to be shown before the rest.
  if (round->start_count < 2 || at < round->starts[0] || (at >= round->starts[round->start_count - 1] && round->starts[round->start_count - 1] < read_setting_chapter(round)->length)) {
    aza_snap_drop(round);
    return make(e, part, false);
  }
  os_unfair_lock_lock(&e->lock);
  if (slot->set) {
    gone = round;
    round = aza_snap_hold(slot->set);
  } else {
    gone = slot->round;
    slot->round = aza_snap_hold(round);
  }
  os_unfair_lock_unlock(&e->lock);
  aza_snap_drop(gone);
  return round;
}

const ReadSetting *read_edition_part(const ReadEdition *e, int32_t part) { return part >= 0 && part < e->count ? make(own(e), part, false) : NULL; }

const ReadSetting *read_edition_ready(const ReadEdition *edition, int32_t part) {
  ReadEdition *e = own(edition);
  if (part < 0 || part >= e->count) return NULL;
  os_unfair_lock_lock(&e->lock);
  const ReadSetting *set = aza_snap_hold(e->slots[part].set);
  os_unfair_lock_unlock(&e->lock);
  return set;
}

static bool wanted(const ReadEdition *e, int32_t part) { return part >= 0 && part < e->count && !e->slots[part].set && !e->slots[part].bad && !e->slots[part].taken; }

// The nearest one nobody has or is making, or -1.
static int32_t next(const ReadEdition *e) {
  if (atomic_load_explicit(&e->stopped, memory_order_relaxed)) return -1;
  for (int32_t d = 0; d <= e->count; d++) {
    if (e->weight > MOST / 2 && d > NEAR) return -1;
    if (wanted(e, e->around + d)) return e->around + d;
    if (wanted(e, e->around - d)) return e->around - d;
  }
  return -1;
}

static void work(void *context) {
  ReadEdition *e = context;
  for (;;) {
    os_unfair_lock_lock(&e->lock);
    int32_t part = next(e);
    if (part < 0) e->working--;
    else e->slots[part].taken = true;
    os_unfair_lock_unlock(&e->lock);
    if (part < 0) break;
    aza_snap_drop(make(e, part, true));
    os_unfair_lock_lock(&e->lock);
    e->slots[part].taken = false;
    os_unfair_lock_unlock(&e->lock);
  }
  aza_snap_drop(e);
}

void read_edition_near(const ReadEdition *edition, int32_t part) {
  ReadEdition *e = own(edition);
  int32_t cores = (int32_t)sysconf(_SC_NPROCESSORS_ONLN), more = 0;
  cores = cores < 1 ? 1 : cores > WORKERS ? WORKERS : cores;
  os_unfair_lock_lock(&e->lock);
  e->around = part < 0 ? 0 : part >= e->count ? e->count - 1 : part;
  if (next(e) >= 0) {
    more = cores - e->working;
    if (more > e->count) more = e->count;
    e->working += more;
  }
  os_unfair_lock_unlock(&e->lock);
  for (int32_t k = 0; k < more; k++) dispatch_async_f(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), (void *)aza_snap_hold(e), work);
}

void read_edition_stop(const ReadEdition *e) { atomic_store_explicit(&own(e)->stopped, true, memory_order_relaxed); }
