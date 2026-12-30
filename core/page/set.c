// A chapter for a column: its paragraphs broken into lines on every core, tables and what floats put in their places, and all of it stacked into pages or one
// tall column (pages.c).
#include "set_inside.h"

#include <os/lock.h>
#include <stdlib.h>

#include <CoreText/CoreText.h>
#include <dispatch/dispatch.h>

enum {
  SHARE = 1 << 15,                                              // units a thread is worth waking for
  SHARES = 64,
  BESIDE = 32,                                                  // paragraphs that may stand beside one float
};
// What a column costs that ends in a block that should be whole; after a heading; and leaves a line alone.
#define TOGETHER 30000.f
#define APART 100000.f
#define ALONE 10000.f
#define SHORT_WORDS 9.f                                         // so many ems must be left beside a float

// ---- stacking

float set_begins(const SetShare *s, int32_t paragraph) {
  const ReadParagraph *all = s->b.chapter->paragraphs;
  int32_t before = paragraph - 1;
  while (before >= 0 && all[before].aside) before--;
  if (before < 0) return 0;
  if (all[paragraph].page_before || all[before].page_after) return SET_BREAK;
  return all[before].heading || all[before].with_next ? APART : 0;
}

void set_stack(SetShare *s, int32_t number, float x, float gap, size_t line) {
  const ReadParagraph *p = &s->b.chapter->paragraphs[number];
  ReadLine *lines = s->b.lines.items + line;
  int32_t n = (int32_t)(s->b.lines.count - line);
  float begins = set_begins(s, number), all = 0;
  for (int32_t k = 0; k < n; k++) {
    float cost = begins;
    if (k > 0) {
      cost = p->heading ? APART : p->together ? TOGETHER : 0;
      // The first line isn't left alone at a column's foot, nor the last at the next one's head. Of two they may be, if a page comes out a line longer for it.
      if (k == 1) cost += n > 2 || begins >= APART ? ALONE : 5;
      else if (k == n - 1) cost += ALONE;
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

// ---- what stands at the side

// How much larger a first letter is drawn so that it stands from the top of the first line's letters to the foot of a later one: `lines` of them.
static float cap_scale(SetShare *s, int32_t cap, int32_t beside, const ReadLine *line, int32_t *lines) {
  const ReadChapter *c = s->b.chapter;
  float large = (float)CTFontGetCapHeight(read_font_ref(s->b.type, read_font(s->b.type, c, c->styled[read_chapter_styled(c, c->paragraphs[cap].span.from)].style)));
  float small = (float)CTFontGetCapHeight(read_font_ref(s->b.type, read_font(s->b.type, c, c->paragraphs[beside].style)));
  *lines = (int32_t)read_most(2, 1 + roundf((large - small) / line->height));
  return ((float)(*lines - 1) * line->height + small) / read_most(1, large);
}

// A float and the paragraphs that run round it. What is beside it is one band with it; what goes on below are bands like any other. The paragraph after.
static int32_t set_float(SetShare *s, int32_t number, int32_t limit) {
  SetBreaker *b = &s->b;
  const ReadChapter *c = b->chapter;
  const ReadFloat *f = &c->floats[number];
  int32_t from = f->paragraphs.from, at = f->paragraphs.to;
  size_t line = b->lines.count;
  bool cap = c->paragraphs[from].cap && at < limit && !c->paragraphs[at].aside;
  float size = c->paragraphs[at < limit ? at : from].size, wide = f->wide > 0 ? f->wide * s->along : f->points, scale = 1, first_high = 0;
  int32_t cap_lines = 0;
  if (wide <= 0) {
    for (int32_t p = from; p < at; p++) {
      float least, most;
      set_widths(b, p, s->along, &least, &most);
      wide = read_most(wide, most + .5f);
    }
    if (!cap) wide = read_least(wide, s->along * .5f);
  }
  wide = read_least(wide, s->along);
  if (cap) {
    // How high the lines beside it will be.
    size_t probe = b->lines.count;
    set_paragraph(b, at, s->along, NULL);
    ReadLine first = b->lines.items[probe];
    scale = cap_scale(s, from, at, &first, &cap_lines);
    first_high = first.height;
    b->lines.count = b->fits.count = probe;
    if (s->scales) s->scales[from] = scale;
    set_paragraph(b, from, wide, NULL);
    set_scale(b, line, scale);
    s->firsts[from] = (int32_t)line;
    // It takes the lines it stands beside, and nothing above or below them.
    ReadLine *own = &b->lines.items[line];
    own->y = 0;
    own->height = (float)cap_lines * first_high;
    own->top = first.top + (float)(cap_lines - 1) * first_high;
    own->ascent = read_least(own->ascent, own->top);
    own->descent = read_least(own->descent, own->height - own->top);
    wide *= scale;
  }
  float apart = cap ? size * .1f : size * .75f, left = s->along - wide - apart, high = 0;
  bool block = at >= limit || c->paragraphs[at].beside >= 0 || c->paragraphs[at].cell >= 0 || c->paragraphs[at].clear || c->paragraphs[at].heading || left < size * SHORT_WORDS;
  if (!cap) {
    for (int32_t p = from; p < at; p++) {
      size_t own = b->lines.count;
      s->firsts[p] = (int32_t)own;
      set_paragraph(b, p, wide, NULL);
      if (p > from) high += c->paragraphs[p].before;
      high += set_before(s, p);
      for (size_t i = own; i < b->lines.count; i++) {
        b->lines.items[i].y = high;
        high += b->lines.items[i].height;
      }
      high += set_after(s, p);
    }
    if (!s->scroll && high > s->across * .5f) block = true;
  } else {
    high = (float)cap_lines * first_high;
  }
  if (block) {
    // Nothing fits beside it: it stands between what is before and after it, where its side is.
    if (cap && s->scales) s->scales[from] = 1;
    b->lines.count = b->fits.count = line;
    for (int32_t p = from; p < at; p++) {
      size_t own = b->lines.count;
      s->firsts[p] = (int32_t)own;
      set_paragraph(b, p, wide, NULL);
      set_stack(s, p, f->right ? s->along - wide : 0, c->paragraphs[p].before, own);
    }
    return at;
  }
  float shift = f->right ? s->along - wide : 0;
  for (size_t i = line; i < b->lines.count; i++) b->lines.items[i].x += shift;
  size_t band = s->bands.count;
  float gap = read_most(c->paragraphs[from].before, c->paragraphs[at].before), y = 0;
  AZA_PUSH(&s->bands, ((SetBand){.line = (int32_t)line, .gap = gap, .cost = set_begins(s, from), .table = -1}));
  int32_t p = at;
  while (p < limit && p < at + BESIDE && y < high - 1) {
    const ReadParagraph *own = &c->paragraphs[p];
    if (own->aside) {
      s->firsts[p++] = (int32_t)b->lines.count;
      continue;
    }
    if (p > at && (own->beside >= 0 || own->cell >= 0 || own->heading || own->page_before || (own->clear & (f->right ? 2 : 1)))) break;
    if (p > at) y += own->before;
    if (y >= high - 1) {
      y -= own->before;
      break;
    }
    y += set_before(s, p);
    size_t first = b->lines.count;
    s->firsts[p] = (int32_t)first;
    SetRoom room = {.left = f->right ? 0 : wide + apart, .right = f->right ? wide + apart : 0};
    if (cap && p == at) {
      room.lines = cap_lines;
    } else {
      // As many lines as begin beside it: all of them are about as high as the first.
      set_paragraph(b, p, s->along, NULL);
      float one = b->lines.items[first].height;
      b->lines.count = b->fits.count = first;
      room.lines = (int32_t)ceilf((high - 1 - y) / read_most(1, one));
    }
    set_paragraph(b, p, s->along, &room);
    size_t i = first;
    for (; i < b->lines.count && y < high - 1; i++) {
      b->lines.items[i].y = y;
      y += b->lines.items[i].height;
    }
    if (i < b->lines.count) {
      // The rest of it is below.
      int32_t n = (int32_t)(b->lines.count - i);
      for (int32_t k = 0; k < n; k++) {
        ReadLine *l = &b->lines.items[i + (size_t)k];
        l->y = 0;
        float cost = (own->together ? TOGETHER : 0) + (k == n - 1 && (k > 0 || i - first > 1) ? ALONE : 0) + (l[-1].hyphen ? 8 : 0);
        AZA_PUSH(&s->bands, ((SetBand){.line = (int32_t)i + k, .high = l->height + (k == n - 1 ? set_after(s, p) : 0), .cost = cost, .table = -1}));
      }
      p++;
      break;
    }
    y += read_most(0, own->high - (float)(b->lines.count - first) * b->lines.items[first].height) + set_after(s, p);
    p++;
  }
  s->bands.items[band].high = read_most(high, y);
  return p;
}

// ---- a share of the chapter

static void set_share(SetShare *s) {
  const ReadChapter *c = s->b.chapter;
  for (int32_t p = s->paragraphs.from; p < s->paragraphs.to;) {
    if (s->stop && atomic_load_explicit(s->stop, memory_order_relaxed)) return;
    const ReadParagraph *own = &c->paragraphs[p];
    size_t line = s->b.lines.count;
    s->firsts[p] = (int32_t)line;
    if (own->aside && !s->b.asides) {
      p++;
    } else if (own->cell >= 0) {
      const ReadTable *t = &c->tables[c->cells[own->cell].table];
      if (t->paragraphs.from != p || t->paragraphs.to > s->paragraphs.to) {
        // Part of a table (a note begins or ends in it): as a block.
        set_paragraph(&s->b, p, s->along, NULL);
        set_stack(s, p, 0, own->before, line);
        p++;
        continue;
      }
      set_table(s, c->cells[own->cell].table);
      p = t->paragraphs.to;
    } else if (own->beside >= 0 && c->floats[own->beside].paragraphs.from == p && c->floats[own->beside].paragraphs.to <= s->paragraphs.to) {
      p = set_float(s, own->beside, s->paragraphs.to);
    } else {
      set_paragraph(&s->b, p, s->along, NULL);
      set_stack(s, p, 0, own->before, line);
      p++;
    }
  }
}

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

ReadSpan set_round(const ReadChapter *c, int32_t at, int32_t units) {
  if (!c->paragraph_count) return (ReadSpan){0, 0};
  int32_t from = read_chapter_paragraph(c, at), to = from;
  // Not in a table or beside a float, nor after a heading, which goes with it.
  while (from > 0 && (!parts(c, from) || c->paragraphs[from].aside || c->paragraphs[from - 1].aside || c->paragraphs[from - 1].heading || c->paragraphs[from - 1].with_next)) from--;
  while (to < c->paragraph_count && (c->paragraphs[to].span.from < at + units || !parts(c, to))) to++;
  // Nor in a frame.
  for (int32_t k = 0; k < c->box_count; k++) {
    ReadSpan box = c->boxes[k].paragraphs;
    if (box.from < from && box.to > from) from = box.from;
    if (box.from < to && box.to > to) to = box.to;
  }
  return (ReadSpan){from, to};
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
  s->geometry.vertical |= c->vertical;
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
      above[f->paragraphs.from] += f->inside + (f->edges & 1 ? f->thick : 0);
      below[f->paragraphs.to - 1] += f->inside + (f->edges & 4 ? f->thick : 0);
    }
  }
  // On a page so small that they would leave no room for a line, they take less.
  for (int32_t k = 0; above && !scroll && k < c->paragraph_count; k++) {
    above[k] = read_least(above[k], s->across / 4);
    below[k] = read_least(below[k], s->across / 4);
  }
  bool scaled = c->table_count > 0;
  for (int32_t k = 0; k < c->float_count && !scaled; k++) scaled = c->paragraphs[c->floats[k].paragraphs.from].cap;
  int32_t *firsts = AZA_ARRAY(int32_t, c->paragraph_count + 1);
  float *scales = NULL, *widths = c->table_count || c->float_count ? AZA_ARRAY(float, c->paragraph_count) : NULL;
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
                                 .along = s->along, .across = s->across, .scroll = scroll, .firsts = firsts, .scales = scales, .above = above, .below = below, .stop = stop};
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
  band = (int32_t)band_count;
  bool stopped = stop && atomic_load_explicit(stop, memory_order_relaxed);
  if (!stopped) set_pages(s, &bands, &band, &lines, &fits, cells, (int32_t)cell_count, above, only);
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
