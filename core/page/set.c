// A chapter for a column: its paragraphs broken into lines on every core, tables (tables.c) and what floats (floats.c) put in their places, and all of it stacked into pages or one
// tall column (pages.c).
#include "set_inside.h"

#include <os/lock.h>
#include <stdlib.h>

#include <dispatch/dispatch.h>

enum {
  SHARE = 1 << 13,                                              // units a thread is worth waking for
  SHARES = 64,
  LONG = 1 << 18,                                               // units that take longer than a frame
  SECTION = 1 << 15,                                            // and how many are at least in a section of such a chapter
  BESIDE = 32,                                                  // so many paragraphs after a float are set with it: none is beside it any more after them
};

#define SMALLER .625f                                           // as small as what is written out by hand may be made

// ---- stacking

float set_begins(const SetShare *s, int32_t paragraph) {
  const ReadParagraph *all = s->b.chapter->paragraphs;
  int32_t before = paragraph - 1;
  while (before >= 0 && all[before].aside) before--;
  if (before < 0) return 0;
  if (s->cuts && s->cuts[paragraph]) return SET_SECTION;
  if (all[paragraph].page_before || all[before].page_after) return SET_BREAK;
  return all[before].heading || all[before].with_next ? SET_APART : 0;
}

void set_stack(SetShare *s, int32_t number, float x, float gap, size_t line) {
  const ReadParagraph *p = &s->b.chapter->paragraphs[number];
  ReadLine *lines = s->b.lines.items + line;
  int32_t n = (int32_t)(s->b.lines.count - line);
  float begins = set_begins(s, number), all = 0;
  for (int32_t k = 0; k < n; k++) {
    float cost = begins;
    if (k > 0) {
      cost = set_goes_on(p);
      // The first line isn't left alone at a column's foot, nor the last at the next one's head. Of two they may be, if a page comes out a line longer for it.
      if (k == 1) cost += n > 2 || begins >= SET_APART ? SET_ALONE : 5;
      else if (k == n - 1) cost += SET_ALONE;
      if (lines[k - 1].hyphen) cost += 8;
    }
    lines[k].x += x;
    lines[k].y = k ? 0 : set_before(s, number);
    all += lines[k].height;
    SetBand band = {.line = (int32_t)line + k, .gap = k ? 0 : gap, .high = lines[k].y + lines[k].height, .cost = cost, .table = -1};
    if (k == n - 1) band.high += read_most(0, p->high - all) + set_after(s, number);
    AZA_PUSH(&s->bands, band);
  }
}

// ---- pieces

void set_move(SetShare *s, const SetPiece *p, float x, float y) {
  for (size_t i = p->line; i < s->b.lines.count; i++) s->b.lines.items[i].x += x, s->b.lines.items[i].y += y;
  for (size_t i = p->cell; i < s->cells.count; i++) s->cells.items[i].x += x, s->cells.items[i].y += y;
  for (int32_t k = p->paragraphs.from; s->lefts && k < p->paragraphs.to; k++) s->lefts[k] += x;
}

void set_shrink(SetShare *s, const SetPiece *p, float scale) {
  if (scale == 1) return;
  set_scale(&s->b, p->line, scale);
  for (size_t i = p->cell; i < s->cells.count; i++) {
    SetCell *cell = &s->cells.items[i];
    cell->x *= scale, cell->y *= scale, cell->w *= scale, cell->h *= scale;
  }
  for (int32_t k = p->paragraphs.from; k < p->paragraphs.to; k++) s->scales[k] *= scale, s->lefts[k] *= scale;
}

void set_undo(SetShare *s, const SetPiece *p) {
  s->b.lines.count = s->b.fits.count = p->line;
  s->cells.count = p->cell;
  for (int32_t k = p->paragraphs.from; k < p->paragraphs.to; k++) {
    if (s->lefts) s->lefts[k] = 0;
    if (s->scales) s->scales[k] = 1;
  }
}

int32_t set_table_at(const ReadChapter *c, int32_t cell, int32_t in) {
  int32_t t = c->cells[cell].table;
  while (c->tables[t].cell >= 0 && c->tables[t].cell != in) t = c->cells[c->tables[t].cell].table;
  return t;
}

// ---- a share of the chapter

// What the book has written out in columns by hand, a poem or a table, keeps its lines whole if letters somewhat smaller do it. The room at its sides stays: how far that moves it.
static float set_by_hand(SetShare *s, int32_t p, float width) {
  const ReadParagraph *own = &s->b.chapter->paragraphs[p];
  float least, most, sides = own->left + own->right, room = width - sides;
  set_widths(&s->b, p, width, &least, &most);
  float scale = room / read_most(1, most - sides + 1);
  if (scale >= 1 || scale < SMALLER) scale = 1;
  SetPiece piece = set_since(s, (ReadSpan){p, p + 1});
  set_paragraph(&s->b, p, room / scale + sides, NULL, 0);
  set_shrink(s, &piece, scale);
  return own->left * (1 - scale);
}

void set_blocks(SetShare *s, ReadSpan paragraphs, float x, float width, float gap, SetIn in) {
  const ReadChapter *c = s->b.chapter;
  for (int32_t p = paragraphs.from; p < paragraphs.to; gap = -1) {
    if (s->stop && atomic_load_explicit(s->stop, memory_order_relaxed)) return;
    const ReadParagraph *own = &c->paragraphs[p];
    size_t line = s->b.lines.count;
    s->firsts[p] = (int32_t)line;
    if (own->aside && !s->b.asides) {
      p++;
      continue;
    }
    if (own->cell >= 0 && own->cell != in.cell) {
      int32_t number = set_table_at(c, own->cell, in.cell);
      const ReadTable *t = &c->tables[number];
      if (t->paragraphs.from == p && t->paragraphs.to <= paragraphs.to) {
        // One that begins with something at the side of its words: theirs is the room above.
        int32_t first = p;
        while (first + 1 < paragraphs.to && c->paragraphs[first].beside >= 0 && c->paragraphs[first].beside != in.beside) first = c->floats[c->paragraphs[first].beside].paragraphs.to;
        set_table(s, number, x, width, gap >= 0 ? gap : first < paragraphs.to ? c->paragraphs[first].before : 0);
        p = t->paragraphs.to;
        continue;
      }
      // Else it is part of one, a note that begins or ends in it: as a block.
    } else if (own->beside >= 0 && own->beside != in.beside && c->floats[own->beside].paragraphs.from == p && c->floats[own->beside].paragraphs.to <= paragraphs.to) {
      p = set_beside(s, p, paragraphs.to, x, width, gap, in);
      continue;
    }
    if (s->lefts) s->lefts[p] = 0;
    if (s->scales) s->scales[p] = 1;
    float moved = x;
    if (own->pre && s->scales && !s->b.vertical) moved += set_by_hand(s, p, width);
    else set_paragraph(&s->b, p, width, NULL, 0);
    if (s->lefts) s->lefts[p] += moved;
    set_stack(s, p, moved, gap >= 0 ? gap : own->before, line);
    p++;
  }
}

static void set_share(SetShare *s) { set_blocks(s, s->paragraphs, 0, s->along, -1, (SetIn){-1, -1}); }

static void one_share(void *context, size_t k) {
  SetShare *shares = context;
  set_share(&shares[k]);
}

// Where a share may end: not in a table, a float or what may stand beside one.
static bool parts(const ReadChapter *c, int32_t p) {
  if (c->paragraphs[p].cell >= 0 || c->paragraphs[p].beside >= 0) return false;
  int32_t k;
  READ_PARTITION(k, c->float_count, i, c->floats[i].paragraphs.from < p);
  return k == 0 || p > c->floats[k - 1].paragraphs.to + BESIDE;
}

bool *set_cuts(const ReadChapter *c) {
  if (c->length < LONG) return NULL;
  bool *cuts = AZA_ARRAY(bool, c->paragraph_count + 1);
  for (int32_t p = 1, begun = 0; p < c->paragraph_count; p++) {
    const ReadParagraph *own = &c->paragraphs[p], *before = own - 1;
    int32_t units = own->span.from - c->paragraphs[begun].span.from;
    if (units < SECTION || (units < SECTION * 4 && !own->heading && !own->page_before)) continue;
    if (before->heading || before->with_next || before->aside || own->aside || !parts(c, p) || (own->box >= 0 && c->boxes[own->box].paragraphs.from < p)) continue;
    cuts[p] = true;
    begun = p;
  }
  return cuts;
}

ReadSpan set_section(const ReadChapter *c, int32_t at) {
  bool *cuts = set_cuts(c);
  int32_t from = c->paragraph_count ? read_chapter_paragraph(c, at) : 0, to = from + 1;
  while (cuts && from > 0 && !cuts[from]) from--;
  while (cuts && to < c->paragraph_count && !cuts[to]) to++;
  ReadSpan all = cuts ? (ReadSpan){from, to} : (ReadSpan){0, c->paragraph_count};
  free(cuts);
  return all;
}

// ---- all of it

static void end_setting(void *snap) {
  ReadSetting *s = snap;
  int32_t groups = (s->line_count + SET_TOGETHER - 1) / SET_TOGETHER;
  for (int32_t k = 0; k < groups; k++) aza_snap_drop(s->made[k]);
  free(s->made);
  free((void *)s->lines);
  free((void *)s->fits);
  free((void *)s->firsts);
  free((void *)s->scales);
  free((void *)s->bands);
  aza_arena_free(&s->arena);
  free((void *)s->widths);
  free((void *)s->lefts);
  aza_snap_drop(s->pieces);
  aza_snap_drop(s->chapter);
  aza_snap_drop(s->type);
}

const ReadSetting *set_part(ReadType *t, const ReadChapter *c, const ReadGeometry *g, bool scroll, const SetOnly *only) {
  const ReadSpan paragraphs = only->paragraphs;
  const atomic_bool *stop = only->stop;
  ReadSetting *s = aza_snap_new(sizeof *s, end_setting);
  s->type = (ReadType *)aza_snap_hold(t);
  s->chapter = aza_snap_hold(c);
  s->geometry = *g;
  s->paragraphs = paragraphs;
  s->geometry.vertical |= c->vertical && !(scroll && c->from_left);
  g = &s->geometry;
  s->scroll = scroll;
  float high = read_column_high(g);
  s->along = g->vertical ? high : g->column;
  s->across = g->vertical ? g->column : high;
  s->whole = !only->part;
  // Of a part, only its own words.
  ReadChapter some = *c;
  some.paragraphs += paragraphs.from;
  some.paragraph_count = read_span_length(paragraphs);
  const ReadPieces *pieces = g->vertical ? NULL : read_pieces(t, &some);
  s->pieces = pieces;
  s->high = scroll && !g->vertical ? g->height * .85f : s->across - 8;
  bool marked = false;
  for (int32_t k = 0; k < c->style_count; k++) marked |= c->styles[k].emphasis != 0;
  s->marked = marked;

  // What the frames that begin and end at each paragraph take.
  float *above = NULL, *below = NULL;
  if (c->box_count) {
    above = AZA_ARRAY(float, c->paragraph_count + 1);
    below = AZA_ARRAY(float, c->paragraph_count + 1);
    for (int32_t k = 0; k < c->box_count; k++) {
      const ReadFrame *f = &c->boxes[k];
      if (read_span_length(f->paragraphs) <= 0) continue;
      above[f->paragraphs.from] += f->over + f->thick[0];
      below[f->paragraphs.to - 1] += f->under + f->thick[2];
    }
  }
  // On a page so small that they would leave no room for a line, they take less.
  for (int32_t k = 0; above && !scroll && k < c->paragraph_count; k++) {
    above[k] = read_least(above[k], s->across / 4);
    below[k] = read_least(below[k], s->across / 4);
  }
  bool scaled = c->table_count > 0, columned = scaled || c->float_count;
  for (int32_t k = 0; k < c->paragraph_count && !scaled; k++) if (c->paragraphs[k].pre) scaled = columned = true;
  for (int32_t k = 0; k < c->float_count && !scaled; k++) scaled = c->paragraphs[c->floats[k].paragraphs.from].cap;
  bool *cuts = scroll ? NULL : set_cuts(c);
  int32_t *firsts = AZA_ARRAY(int32_t, c->paragraph_count + 1);
  float *scales = NULL, *widths = columned ? AZA_ARRAY(float, c->paragraph_count) : NULL, *lefts = widths ? AZA_ARRAY(float, c->paragraph_count) : NULL;
  if (scaled) {
    scales = AZA_ARRAY(float, c->paragraph_count);
    for (int32_t k = 0; k < c->paragraph_count; k++) scales[k] = 1;
  }

  SetShare shares[SHARES];
  int32_t from = paragraphs.from < paragraphs.to ? c->paragraphs[paragraphs.from].span.from : 0, to = paragraphs.from < paragraphs.to ? c->paragraphs[paragraphs.to - 1].span.to : 0, count = 0;
  int32_t most = (to - from) / SHARE, begun = paragraphs.from;
  most = most < 1 ? 1 : most > SHARES ? SHARES : most;
  for (int32_t k = 0; k < most; k++) {
    int32_t end = paragraphs.to;
    if (k + 1 < most) {
      end = read_chapter_paragraph(c, from + (int32_t)((int64_t)(to - from) * (k + 1) / most));
      while (end < paragraphs.to && !parts(c, end)) end++;
    }
    if (end <= begun) continue;
    shares[count++] = (SetShare){.b = {.type = t, .chapter = c, .pieces = pieces, .vertical = g->vertical, .high = s->high, .marked = marked, .annotated = c->ruby_count * 4 >= c->paragraph_count && c->ruby_count, .asides = only->note, .widths = widths, .base = paragraphs.from}, .paragraphs = {begun, end},
                                 .along = s->along, .across = s->across, .scroll = scroll, .firsts = firsts, .scales = scales, .lefts = lefts, .begun = -1, .cuts = cuts, .above = above, .below = below, .stop = stop};
    begun = end;
  }
  if (count == 1) set_share(&shares[0]);
  else if (count > 1) dispatch_apply_f((size_t)count, DISPATCH_APPLY_AUTO, shares, one_share);

  // The shares, one after the other.
  size_t line_count = 0, band_count = 0, cell_count = 0;
  for (int32_t k = 0; k < count; k++) {
    line_count += shares[k].b.lines.count;
    band_count += shares[k].bands.count;
    cell_count += shares[k].cells.count;
  }
  ReadLine *lines = count == 1 ? shares[0].b.lines.items : aza_alloc_many(line_count + 1, sizeof *lines);
  SetFit *fits = count == 1 ? shares[0].b.fits.items : aza_alloc_many(line_count + 1, sizeof *fits);
  SetBand *bands = count == 1 ? shares[0].bands.items : aza_alloc_many(band_count + 1, sizeof *bands);
  SetCell *cells = count == 1 ? shares[0].cells.items : aza_alloc_many(cell_count + 1, sizeof *cells);
  int32_t line = 0, band = 0, cell = 0;
  for (int32_t k = 0; k < count; k++) {
    SetShare *one = &shares[k];
    if (count > 1) {
      if (one->b.lines.count) memcpy(lines + line, one->b.lines.items, one->b.lines.count * sizeof *lines);
      if (one->b.fits.count) memcpy(fits + line, one->b.fits.items, one->b.fits.count * sizeof *fits);
      for (size_t i = 0; i < one->bands.count; i++) {
        bands[(size_t)band + i] = one->bands.items[i];
        bands[(size_t)band + i].line += line;
      }
      for (size_t i = 0; i < one->cells.count; i++) {
        cells[(size_t)cell + i] = one->cells.items[i];
        cells[(size_t)cell + i].band += band;
      }
      for (int32_t p = one->paragraphs.from; p < one->paragraphs.to; p++) firsts[p] += line;
      line += (int32_t)one->b.lines.count;
      band += (int32_t)one->bands.count;
      cell += (int32_t)one->cells.count;
    } else {
      // What grew by doubling is cut to what it holds.
      lines = aza_grow(lines, (line_count + 1) * sizeof *lines);
      fits = aza_grow(fits, (line_count + 1) * sizeof *fits);
      one->b.lines.items = NULL;
      one->b.fits.items = NULL;
      one->bands.items = NULL;
      one->cells.items = NULL;
    }
    set_breaker_free(&one->b);
    free(one->bands.items);
    free(one->cells.items);
  }
  for (int32_t p = paragraphs.to; p <= c->paragraph_count; p++) firsts[p] = (int32_t)line_count;
  s->lines = lines;
  s->line_count = (int32_t)line_count;
  s->fits = fits;
  s->firsts = firsts;
  s->scales = scales;
  s->widths = widths;
  s->lefts = lefts;
  band = (int32_t)band_count;
  bool stopped = stop && atomic_load_explicit(stop, memory_order_relaxed);
  if (!stopped) set_pages(s, &bands, &band, &lines, &fits, cells, (int32_t)cell_count);
  s->made = aza_alloc_many((size_t)s->line_count / SET_TOGETHER + 1, sizeof *s->made);
  // A line by itself says where it is; only what holds several has to be kept.
  if (c->table_count || c->float_count) {
    s->bands = bands;
    s->band_count = band;
  } else {
    free(bands);
  }
  free(cells);
  free(above);
  free(below);
  free(cuts);
  if (stopped) {
    // Another edition took its place: nobody will look at this one.
    aza_snap_drop(s);
    return NULL;
  }
  return s;
}

const ReadSetting *read_set(ReadType *t, const ReadChapter *c, const ReadGeometry *g, bool scroll) { return set_part(t, c, g, scroll, &(SetOnly){.paragraphs = {0, c->paragraph_count}}); }

// ---- asking

const ReadChapter *read_setting_chapter(const ReadSetting *s) { return s->chapter; }
const ReadGeometry *read_setting_geometry(const ReadSetting *s) { return &s->geometry; }
float read_setting_height(const ReadSetting *s) { return s->height; }
bool read_setting_whole(const ReadSetting *s) { return s->whole; }

int32_t read_setting_lines(const ReadSetting *s, const ReadLine **out) {
  *out = s->lines;
  return s->line_count;
}

int32_t read_setting_pages(const ReadSetting *s, const ReadPage **out) {
  *out = s->pages;
  return s->page_count;
}

int32_t read_setting_page(const ReadSetting *s, int32_t at) {
  int32_t k;
  READ_PARTITION(k, s->page_count, i, s->pages[i].span.from <= at);
  return k > 0 ? k - 1 : 0;
}

int32_t set_line_of(const ReadSetting *s, int32_t at) {
  int32_t k;
  READ_PARTITION(k, s->line_count, i, s->lines[i].start <= at);
  return k > 0 ? k - 1 : 0;
}

// ---- lines made ready to draw

static os_unfair_lock *lock_of(const ReadSetting *s) { return (os_unfair_lock *)&((ReadSetting *)s)->lock; }

const SetMade *set_made(const ReadSetting *s, int32_t group) {
  os_unfair_lock_lock(lock_of(s));
  const SetMade *made = aza_snap_hold(s->made[group]);
  os_unfair_lock_unlock(lock_of(s));
  if (made) return made;
  const SetMade *mine = set_make(s, group);
  os_unfair_lock_lock(lock_of(s));
  // Made twice at once, one of them stays.
  if (!s->made[group]) s->made[group] = aza_snap_hold(mine);
  made = aza_snap_hold(s->made[group]);
  os_unfair_lock_unlock(lock_of(s));
  aza_snap_drop(mine);
  return made;
}

void read_setting_forget(const ReadSetting *s, ReadSpan near) {
  if (!s->line_count) return;
  int32_t groups = (s->line_count + SET_TOGETHER - 1) / SET_TOGETHER, from = set_line_of(s, near.from) / SET_TOGETHER - 8, to = set_line_of(s, near.to) / SET_TOGETHER + 8;
  AZA_LIST(const SetMade *) gone = {0};
  os_unfair_lock_lock(lock_of(s));
  for (int32_t k = 0; k < groups; k++) {
    if (k >= from && k <= to) continue;
    if (s->made[k]) AZA_PUSH(&gone, s->made[k]);
    s->made[k] = NULL;
  }
  os_unfair_lock_unlock(lock_of(s));
  for (size_t k = 0; k < gone.count; k++) aza_snap_drop(gone.items[k]);
  free(gone.items);
}
