// Pages: where each column of a chapter ends, all of them weighed together, so that no line is left alone, a heading stays with its text, and the two columns of
// a spread end level, even if a page before has to end a line early for it. And what lies under the lines: grounds and borders.
#include "set_inside.h"

#include <stdlib.h>

#include <dispatch/dispatch.h>

typedef struct { double cost; int32_t from, middle; } Way;       // the best way for a page to begin at a band: where the one before began, and where its second column did
typedef struct {
  const SetBand *bands;
  int32_t count;
  const int32_t *breaks;                                        // how far on the next band after each is that must begin a column
  const double *tops, *gaps;                                    // how far down each stands if nothing is broken; and the gaps up to it
  float across, line;                                           // line: how high an ordinary one is
} Stack;

enum { BACK = 64, TRIES = 3 };                                  // how far back from a full column an end is looked for, and how many that cost little are enough
#define GIVE .25f                                               // what the room between blocks may grow by, so that a column ends where it should
#define BAD 1000.f

// What bands [from, to) are high as a column, and how much their gaps may give.
static float tall(const Stack *s, int32_t from, int32_t to, float *gives) {
  *gives = (float)(s->gaps[to] - s->gaps[from + 1]) * GIVE;
  return (float)(s->tops[to] - s->tops[from]) - s->bands[from].gap + (from ? s->bands[from].again : 0);
}

// What a column [from, to) costs that is so many lines short, and where its last line stands.
static float costs(const Stack *s, int32_t from, int32_t to, float *foot) {
  float gives, high = tall(s, from, to, &gives), left = s->across - high;
  *foot = high;
  if (to == s->count) return to - from < 3 && from > 0 && s->bands[from].table < 0 ? 25 : 0;   // a chapter's last page isn't for two lines
  if (set_ends(s->bands[to].cost)) return 0;
  float lines = left <= gives ? 0 : left / s->line;
  if (left > 0 && left <= gives) *foot = s->across;
  return lines * lines * 10 + s->bands[to].cost;
}

// The last band a column that begins at `from` has room for; at least one.
static int32_t furthest(const Stack *s, int32_t from, int32_t *hint) {
  int32_t to = *hint > from + 1 ? *hint : from + 1, end = from + s->breaks[from];
  float gives;
  if (end > s->count) end = s->count;
  if (to > end) to = end;
  while (to < end && tall(s, from, to + 1, &gives) <= s->across + .01f) to++;
  *hint = to;
  // The hint was for one that began before: this one has more room but for a table's head or a gap.
  while (to > from + 1 && tall(s, from, to, &gives) > s->across + .01f) to--;
  return to;
}

typedef struct { int32_t to[BACK]; float cost[BACK], foot[BACK]; int32_t count; } Ends;

// The places worth ending a column at.
static void ends(const Stack *s, int32_t from, int32_t most, Ends *out) {
  int32_t good = 0;
  out->count = 0;
  for (int32_t to = most; to > from && out->count < BACK && good < TRIES; to--) {
    int32_t k = out->count++;
    out->to[k] = to;
    out->cost[k] = costs(s, from, to, &out->foot[k]);
    good += out->cost[k] < BAD;
    if (to == s->count || set_ends(s->bands[to].cost)) break;
  }
}

static void offer(Way *way, double cost, int32_t from, int32_t middle) {
  if (cost < way->cost) *way = (Way){cost, from, middle};
}

// Every page's beginning is tried that a page before can end at, in order; the cheapest way to each is kept.
static int32_t *columns(const Stack *s, int32_t each, int32_t *count) {
  Way *ways = AZA_ARRAY(Way, s->count + 1);
  for (int32_t k = 1; k <= s->count; k++) ways[k].cost = INFINITY;
  int32_t hint = 0, second = 0;
  for (int32_t from = 0; from < s->count; from++) {
    if (isinf(ways[from].cost)) continue;
    Ends first, then;
    ends(s, from, furthest(s, from, &hint), &first);
    for (int32_t a = 0; a < first.count; a++) {
      int32_t middle = first.to[a];
      double cost = ways[from].cost + (double)first.cost[a];
      if (each == 1 || middle == s->count) {
        offer(&ways[middle], cost, from, middle);
        continue;
      }
      int32_t near = second;
      ends(s, middle, furthest(s, middle, &near), &then);
      if (a == first.count - 1) second = near;
      for (int32_t z = 0; z < then.count; z++) {
        // Side by side they should end level, but where a chapter or a part of it does.
        bool open = then.to[z] == s->count || set_ends(s->bands[then.to[z]].cost) || set_ends(s->bands[middle].cost);
        float apart = open ? 0 : fabsf(first.foot[a] - then.foot[z]) / s->line;
        offer(&ways[then.to[z]], cost + (double)(then.cost[z] + apart * apart * 40), from, middle);
      }
    }
  }
  // Back from the end; two for each page, the second as the page's end where there is none.
  int32_t pages = 0;
  for (int32_t k = s->count; k > 0; k = ways[k].from) pages++;
  int32_t *starts = AZA_ARRAY(int32_t, pages * each + 1);
  *count = pages * each;
  starts[pages * each] = s->count;
  for (int32_t k = s->count, page = pages - 1; k > 0; k = ways[k].from, page--) {
    starts[page * each] = ways[k].from;
    if (each == 2) starts[page * each + 1] = ways[k].middle;
  }
  free(ways);
  return starts;
}

// Each section by itself, on every core: so its pages are the same whether the rest of the chapter is there or not.
typedef struct { Stack stack; int32_t each, count; int32_t *starts; } Section;
static void one_section(void *context, size_t k) {
  Section *s = &((Section *)context)[k];
  s->starts = columns(&s->stack, s->each, &s->count);
}

static int32_t *all_columns(const Stack *s, int32_t each, int32_t *count) {
  AZA_LIST(Section) all = {0};
  for (int32_t from = 0, to; from < s->count; from = to) {
    for (to = from + 1; to < s->count && s->bands[to].cost != SET_SECTION;) to++;
    Section own = {.stack = *s, .each = each};
    own.stack.bands += from;
    own.stack.tops += from;
    own.stack.gaps += from;
    own.stack.breaks += from;
    own.stack.count = to - from;
    AZA_PUSH(&all, own);
  }
  if (all.count == 1) one_section(all.items, 0);
  else dispatch_apply_f(all.count, DISPATCH_APPLY_AUTO, all.items, one_section);
  *count = 0;
  for (size_t k = 0; k < all.count; k++) *count += all.items[k].count;
  int32_t *starts = AZA_ARRAY(int32_t, *count + 1), at = 0, base = 0;
  for (size_t k = 0; k < all.count; k++) {
    for (int32_t i = 0; i < all.items[k].count; i++) starts[at++] = base + all.items[k].starts[i];
    base += all.items[k].stack.count;
    free(all.items[k].starts);
  }
  starts[at] = s->count;
  free(all.items);
  return starts;
}

// ---- grounds and borders

typedef struct { SetPlate plate; int32_t column, order; } Laid;
typedef AZA_LIST(Laid) Plates;

static int below_it(const void *a, const void *b) {
  const Laid *x = a, *y = b;
  if (x->column != y->column) return x->column < y->column ? -1 : 1;
  return (x->order > y->order) - (x->order < y->order);
}

typedef struct { const int32_t *starts; int32_t count; } Columns;   // the first line of each, and the end

static int32_t column_of(const Columns *c, int32_t line) {
  int32_t k;
  READ_PARTITION(k, c->count, i, c->starts[i] <= line);
  return k ? k - 1 : 0;
}

// What the frames take that begin at a paragraph or end with it and stand straight in what frame `k` stands in, not in a table or a float there: `k` itself, and those in it.
static float together(const ReadSetting *s, int32_t k, int32_t paragraph, bool above) {
  const ReadChapter *c = s->chapter;
  const ReadFrame *f = &c->boxes[k];
  float all = 0;
  for (int32_t i = c->paragraphs[paragraph].box; i >= k; i--) {
    const ReadFrame *in = &c->boxes[i];
    if (in->cell != f->cell || in->beside != f->beside || in->paragraphs.to <= paragraph) continue;
    if (above ? in->paragraphs.from != paragraph : in->paragraphs.to != paragraph + 1) break;
    all += above ? in->over + in->thick[0] : in->under + in->thick[2];
  }
  return s->scroll ? all : read_least(all, s->across / 4);
}

// The colour the first words in there are written in, or 0.
uint32_t set_written(const ReadChapter *c, ReadSpan paragraphs) {
  for (int32_t p = paragraphs.from; p < paragraphs.to; p++) {
    ReadSpan own = c->paragraphs[p].span;
    if (read_span_length(own) > 1) return c->styles[c->styled[read_chapter_styled(c, own.from)].style].color;
  }
  return 0;
}

// A frame's piece in every column it goes through, open where it goes on.
static void frames(const ReadSetting *s, const Columns *cs, const SetBand *bands, const SetCell *cells, int32_t cell_count, Plates *out) {
  const ReadChapter *c = s->chapter;
  for (int32_t k = 0; k < c->box_count; k++) {
    const ReadFrame *f = &c->boxes[k];
    ReadSpan p = {f->paragraphs.from > s->paragraphs.from ? f->paragraphs.from : s->paragraphs.from, f->paragraphs.to < s->paragraphs.to ? f->paragraphs.to : s->paragraphs.to};
    if (read_span_length(f->paragraphs) <= 0 || p.to <= p.from || (!f->ground && !f->edges)) continue;
    int32_t from = s->firsts[p.from], to = s->firsts[p.to], own = p.from;
    if (to <= from) continue;
    // A paragraph that stands in what it stands in says where that is.
    while (own < p.to && (c->paragraphs[own].cell != f->cell || c->paragraphs[own].beside != f->beside)) own++;
    for (int32_t i = own + 1; own < p.to && i < p.to && c->paragraphs[own].pre && i < own + 8; i++) if (!c->paragraphs[i].pre && c->paragraphs[i].cell == f->cell && c->paragraphs[i].beside == f->beside) own = i;
    bool found = own < p.to;
    float scale = s->scales && found ? s->scales[own] : 1, at = s->lefts && found ? s->lefts[own] : 0, wide = s->widths && found && s->widths[own] > 0 ? s->widths[own] : s->along / scale;
    int32_t cell;
    READ_PARTITION(cell, cell_count, i, c->cells[cells[i].cell].paragraphs.from < p.from);
    for (int32_t column = column_of(cs, from), last = column_of(cs, to - 1); column <= last; column++) {
      int32_t a = from > cs->starts[column] ? from : cs->starts[column], z = to < cs->starts[column + 1] ? to : cs->starts[column + 1];
      if (z <= a) continue;
      float top = INFINITY, foot = -INFINITY;
      // In a row of a table or beside a float, lines aren't in the order they stand.
      if (s->bands || c->table_count || c->float_count) {
        for (int32_t i = a; i < z; i++) {
          top = read_least(top, s->lines[i].y);
          foot = read_most(foot, s->lines[i].y + s->lines[i].height);
        }
      } else {
        top = s->lines[a].y;
        foot = s->lines[z - 1].y + s->lines[z - 1].height;
      }
      int32_t head = s->lines[a].paragraph, end = s->lines[z - 1].paragraph;
      if (s->firsts[head] == a) top -= together(s, k, head, true) * scale;
      if (s->firsts[end + 1] == z) foot += together(s, k, end, false) * scale;
      // It goes round all of a table in it.
      for (int32_t i = cell; i < cell_count && c->cells[cells[i].cell].paragraphs.from < p.to; i++) {
        const SetBand *band = &bands[cells[i].band];
        if (cells[i].cell == f->cell || band->line < cs->starts[column] || band->line >= cs->starts[column + 1]) continue;
        top = read_least(top, band->gap + cells[i].y);
        foot = read_most(foot, band->gap + cells[i].y + cells[i].h);
      }
      uint8_t edges = f->edges & (uint8_t)~((a > from ? 1 : 0) | (z < to ? 4 : 0));
      SetPlate plate = {.x = at + f->left * scale, .y = top, .w = read_most(0, (wide - f->left - f->right) * scale), .h = foot - top, .ground = f->ground, .edges = edges, .written = f->ground ? set_written(c, f->paragraphs) : 0};
      memcpy(plate.edge, f->edge, sizeof plate.edge);
      for (int32_t i = 0; i < 4; i++) plate.thick[i] = f->thick[i] * read_least(1, scale);
      // What floats lies on what is beside it.
      AZA_PUSH(out, ((Laid){plate, column, (int32_t)out->count + (f->beside >= 0 ? 1 << 24 : 0)}));
    }
  }
}

static void cells_of(const ReadSetting *s, const Columns *cs, const SetBand *bands, const SetCell *cells, int32_t count, Plates *out) {
  const ReadChapter *c = s->chapter;
  for (int32_t k = 0; k < count; k++) {
    const ReadCell *cell = &c->cells[cells[k].cell];
    if (!cell->ground && !cell->edges) continue;
    const SetBand *band = &bands[cells[k].band];
    if (band->line >= s->line_count) continue;                  // on the page that was left out
    int32_t column = column_of(cs, band->line);
    // A line between two cells is one line: the later or lower one leaves it to the other, but at the head of a page.
    uint8_t edges = cell->edges;
    bool first = band->line == cs->starts[column];
    if (edges == 15) edges &= (uint8_t)~((cell->column > 0 ? (cells[k].back ? 2 : 8) : 0) | (cell->row > 0 && !(first && cells[k].y == 0 && band->again == 0) ? 1 : 0));
    SetPlate plate = {.x = cells[k].x - .5f, .y = band->gap + cells[k].y - .5f, .w = cells[k].w + 1, .h = cells[k].h + 1, .ground = cell->ground, .edges = edges, .thick = {1, 1, 1, 1}, .written = cell->ground ? set_written(c, cell->paragraphs) : 0};
    int32_t order = (int32_t)out->count + (c->tables[cell->table].beside >= 0 ? 1 << 24 : 0);
    AZA_PUSH(out, ((Laid){plate, column, order}));
    if (!cell->head) continue;
    // And wherever the head stands again.
    for (int32_t h = 0; h < s->head_count; h++) {
      const SetHead *head = &s->heads[h];
      if (band->line < head->lines.from || band->line >= head->lines.to || head->column == column) continue;
      plate.y = band->gap + cells[k].y + head->down;
      AZA_PUSH(out, ((Laid){plate, head->column, order}));
    }
  }
}

// ---- a line more

// A column that had to end a line or two early, because of what comes after it, is filled by setting a paragraph of its own a line longer: nothing after it moves.
typedef struct { int32_t paragraph, column, from, count; } Longer;   // from: its lines among those made

enum { LONGER = 8, SHORTEST = 4 };                              // paragraphs of a column that are tried, and how many lines one must have
#define WORTH 4096.                                             // what each of its lines may cost: a loose one now and then, or a hyphen

typedef struct { const ReadSetting *s; const Stack *stack; const int32_t *starts; int32_t from, to, each; SetBreaker b; AZA_LIST(Longer) found; } Filler;

static void fill(Filler *f) {
  const ReadSetting *s = f->s;
  float beside = 0;                                             // what the column at the left lacked
  size_t before = 0;
  for (int32_t column = f->from; column < f->to; column++) {
    int32_t from = f->starts[column], to = f->starts[column + 1];
    bool second = f->each == 2 && column % 2;
    float gives, left = to <= from || to >= f->stack->count || set_ends(f->stack->bands[to].cost) ? 0 : s->across - tall(f->stack, from, to, &gives);
    // Two that are as short as one another are level already: both of them, or neither.
    bool level = second && beside > 0 && fabsf(beside - left) < 1, other = f->found.count > before;
    if (!second) before = f->found.count;
    beside = left;
    if (left <= 0 || left <= gives || (level && !other)) continue;
    // Bands are lines here.
    int32_t p = s->lines[from].paragraph, end = s->lines[to - 1].paragraph, best = -1, tried = 0;
    double least = WORTH;
    size_t kept = f->b.lines.count, own = kept;
    for (; p <= end && tried < LONGER; p++) {
      int32_t first = s->firsts[p], n = s->firsts[p + 1] - first;
      if (n < SHORTEST || first < from || first + n > to || s->lines[first].height > left + .5f) continue;
      tried++;
      double cost;
      size_t line = f->b.lines.count;
      if (!set_longer(&f->b, p, s->along, n + 1, &cost)) continue;
      if (cost < least) {
        least = cost;
        best = p;
        // The best one so far is kept at the front.
        memmove(&f->b.lines.items[kept], &f->b.lines.items[line], (f->b.lines.count - line) * sizeof(ReadLine));
        memmove(&f->b.fits.items[kept], &f->b.fits.items[line], (f->b.fits.count - line) * sizeof(SetFit));
        own = kept + (f->b.lines.count - line);
      }
      f->b.lines.count = f->b.fits.count = own;
    }
    if (best >= 0) AZA_PUSH(&f->found, ((Longer){best, column, (int32_t)kept, (int32_t)(own - kept)}));
    else if (level) f->found.count = before;
  }
}

static void fill_one(void *context, size_t k) { fill(&((Filler *)context)[k]); }

// The lines, their bands and all that counts them, with the longer paragraphs in the place of the old.
static void lengthen(ReadSetting *s, Stack *stack, SetBand **bands, ReadLine **lines, SetFit **fits, int32_t *starts, int32_t column_count, int32_t each) {
  enum { FILLERS = 16, WAKING = 64 };                           // columns a thread is worth waking for
  Filler fillers[FILLERS];
  int32_t parts = column_count / WAKING, more = 0;
  parts = parts < 1 ? 1 : parts > FILLERS ? FILLERS : parts;
  for (int32_t k = 0; k < parts; k++) {
    fillers[k] = (Filler){.s = s, .stack = stack, .starts = starts, .each = each, .from = (int32_t)((int64_t)column_count * k / parts) & ~1, .to = k + 1 == parts ? column_count : (int32_t)((int64_t)column_count * (k + 1) / parts) & ~1,
                          .b = {.type = s->type, .chapter = s->chapter, .pieces = s->pieces, .base = s->paragraphs.from, .vertical = s->geometry.vertical, .high = s->high, .marked = s->marked, .annotated = s->chapter->ruby_count * 4 >= s->chapter->paragraph_count && s->chapter->ruby_count}};
  }
  if (parts == 1) fill(&fillers[0]);
  else dispatch_apply_f((size_t)parts, DISPATCH_APPLY_AUTO, fillers, fill_one);
  for (int32_t k = 0; k < parts; k++) more += (int32_t)fillers[k].found.count;
  if (more) {
    int32_t n = s->line_count + more, at = 0, to = 0, *firsts = (int32_t *)s->firsts, added = 0, paragraph = 0, column = 0;
    ReadLine *new_lines = aza_alloc_many((size_t)n + 1, sizeof *new_lines);
    SetFit *new_fits = aza_alloc_many((size_t)n + 1, sizeof *new_fits);
    SetBand *new_bands = aza_alloc_many((size_t)n + 1, sizeof *new_bands);
#define COPY(until)                                                                                      \
  do {                                                                                                   \
    int32_t run_ = (until) - at;                                                                         \
    memcpy(new_lines + to, *lines + at, (size_t)run_ * sizeof *new_lines);                               \
    memcpy(new_fits + to, *fits + at, (size_t)run_ * sizeof *new_fits);                                  \
    for (int32_t i_ = 0; i_ < run_; i_++) {                                                              \
      new_bands[to + i_] = (*bands)[at + i_];                                                            \
      new_bands[to + i_].line = to + i_;                                                                 \
    }                                                                                                    \
    at += run_;                                                                                          \
    to += run_;                                                                                          \
  } while (0)
    for (int32_t k = 0; k < parts; k++) {
      for (size_t q = 0; q < fillers[k].found.count; q++) {
        const Longer *l = &fillers[k].found.items[q];
        int32_t first = firsts[l->paragraph], old = firsts[l->paragraph + 1] - first;
        COPY(first);
        float gap = (*bands)[first].gap;
        for (int32_t i = 0; i < l->count; i++, to++) {
          new_lines[to] = fillers[k].b.lines.items[l->from + i];
          new_fits[to] = fillers[k].b.fits.items[l->from + i];
          new_lines[to].y = 0;
          new_bands[to] = (SetBand){.line = to, .gap = i ? 0 : gap, .high = new_lines[to].height, .table = -1};
        }
        at += old;
        for (; paragraph <= l->paragraph; paragraph++) firsts[paragraph] += added;
        for (; column <= l->column; column++) starts[column] += added;
        added++;
      }
    }
    COPY(s->line_count);
#undef COPY
    for (; paragraph <= s->chapter->paragraph_count; paragraph++) firsts[paragraph] += added;
    for (; column <= column_count; column++) starts[column] += added;
    free(*lines);
    free(*fits);
    free(*bands);
    s->lines = *lines = new_lines;
    s->fits = *fits = new_fits;
    stack->bands = *bands = new_bands;
    s->line_count = stack->count = n;
  }
  for (int32_t k = 0; k < parts; k++) {
    free(fillers[k].found.items);
    set_breaker_free(&fillers[k].b);
  }
}

// How far down everything stands, one after the other: in parts of a point so small that nobody sees them, and that a sum of them is exact, wherever it begins.
static double whole_parts(float x) { return rint((double)x * 1024) / 1024; }
static void add_up(Stack *stack) {
  double *tops = aza_alloc_many((size_t)stack->count + 1, sizeof *tops), *gaps = aza_alloc_many((size_t)stack->count + 1, sizeof *gaps);
  for (int32_t k = 0; k < stack->count; k++) {
    tops[k + 1] = tops[k] + whole_parts(stack->bands[k].gap) + whole_parts(stack->bands[k].high);
    gaps[k + 1] = gaps[k] + whole_parts(stack->bands[k].gap);
  }
  free((void *)stack->tops);
  free((void *)stack->gaps);
  stack->tops = tops;
  stack->gaps = gaps;
}

// ---- putting them in their places

void set_pages(ReadSetting *s, SetBand **all_bands, int32_t *band_count, ReadLine **all_lines, SetFit **fits, const SetCell *cells, int32_t cell_count) {
  const ReadChapter *c = s->chapter;
  SetBand *bands = *all_bands;
  ReadLine *lines = *all_lines;
  int32_t count = *band_count;
  int32_t each = s->scroll || s->geometry.columns < 1 ? 1 : s->geometry.columns > 2 ? 2 : s->geometry.columns, column_count = 1;
  int32_t *starts = NULL;
  int32_t *breaks = NULL;
  Stack stack = {.bands = bands, .count = count, .across = s->across, .line = 1};
  if (!s->scroll && count) {
    add_up(&stack);
    breaks = AZA_ARRAY(int32_t, count + 1);
    breaks[count] = 0;
    for (int32_t k = count - 1; k >= 0; k--) breaks[k] = k + 1 == count || set_ends(bands[k + 1].cost) ? 1 : breaks[k + 1] + 1;
    stack.breaks = breaks;
    // An ordinary line: that of the middle one of some of the chapter's paragraphs.
    float some[32];
    int32_t n = 0;
    for (int32_t k = 0; k < c->paragraph_count && n < 32; k += 1 + c->paragraph_count / 32) {
      float high = c->paragraphs[k].size * c->paragraphs[k].leading;
      int32_t i = n++;
      for (; i > 0 && some[i - 1] > high; i--) some[i] = some[i - 1];
      some[i] = high;
    }
    stack.line = read_most(1, some[n / 2]);
    starts = all_columns(&stack, each, &column_count);
    // With frames round them, or side by side, lines have more to them than their height.
    if (!c->table_count && !c->float_count && !c->box_count) {
      lengthen(s, &stack, all_bands, all_lines, fits, starts, column_count, each);
      if (stack.count != count) add_up(&stack);
      bands = *all_bands;
      lines = *all_lines;
      count = *band_count = stack.count;
    }
  }

  // Each band's top; from here on that is its `gap`.
  AZA_LIST(SetHead) heads = {0};
  double y = 0;
  for (int32_t column = 0; column < column_count; column++) {
    int32_t from = starts ? starts[column] : 0, to = starts ? starts[column + 1] : count;
    float more = 0;
    if (starts && from < to && to < count && !set_ends(bands[to].cost)) {
      float gives, left = s->across - tall(&stack, from, to, &gives);
      if (left > 0 && left <= gives) more = left / (gives / GIVE);
    }
    if (starts) y = 0;
    if (starts && from > 0 && from < to && bands[from].again > 0) {
      int32_t head = from;
      while (head > 0 && bands[head - 1].table == bands[from].table) head--;
      int32_t body = head;
      while (body < from && bands[body].again == 0) body++;
      SetHead again = {{bands[head].line, bands[body].line}, -bands[head].gap, column};
      AZA_PUSH(&heads, again);
      y = (double)bands[from].again;
    }
    for (int32_t k = from; k < to; k++) {
      if (k > from) y += (double)bands[k].gap * (1 + (double)more);
      float top = bands[k].gap = (float)y;
      int32_t end = k + 1 < count ? bands[k + 1].line : s->line_count;
      for (int32_t i = bands[k].line; i < end; i++) lines[i].y += top;
      y += (double)bands[k].high;
    }
  }
  int32_t end = s->paragraphs.from < s->paragraphs.to ? c->paragraphs[s->paragraphs.to - 1].span.to : 0;
  s->height = s->scroll ? (float)y : s->across;
  s->head_count = (int32_t)heads.count;
  if (heads.count) {
    SetHead *kept = AZA_PUTS(&s->arena, SetHead, heads.count);
    memcpy(kept, heads.items, heads.count * sizeof *kept);
    s->heads = kept;
  }
  free(heads.items);

  // The pages, and what of the text is on each: the spaces between belong to the page before them.
  int32_t page_count = s->scroll || !count ? 1 : column_count / each, *begins = AZA_ARRAY(int32_t, column_count + 1);
  for (int32_t k = 0; k <= column_count; k++) begins[k] = starts ? (starts[k] < count ? bands[starts[k]].line : s->line_count) : k ? s->line_count : 0;
  int32_t first = s->paragraphs.from < s->paragraphs.to ? c->paragraphs[s->paragraphs.from].span.from : 0;
  ReadPage *pages = AZA_PUTS(&s->arena, ReadPage, page_count);
  for (int32_t k = 0; k < page_count; k++) {
    ReadPage *page = &pages[k];
    for (int32_t i = 0; i < each && k * each + i < column_count; i++) {
      page->columns[i] = (ReadSpan){begins[k * each + i], begins[k * each + i + 1]};
      if (i == 0 || page->columns[i].to > page->columns[i].from) page->column_count = i + 1;
    }
    int32_t next = page->columns[page->column_count - 1].to;
    page->span = (ReadSpan){k ? pages[k - 1].span.to : first, k == page_count - 1 || next >= s->line_count ? end : lines[next].start};
  }
  s->pages = pages;
  s->page_count = page_count;

  Plates plates = {0};
  Columns cs = {begins, column_count};
  if (c->box_count || cell_count) {
    if (c->box_count) frames(s, &cs, bands, cells, cell_count, &plates);
    cells_of(s, &cs, bands, cells, cell_count, &plates);
  }
  if (plates.count) {
    qsort(plates.items, plates.count, sizeof *plates.items, below_it);
    SetPlate *kept = AZA_PUTS(&s->arena, SetPlate, plates.count);
    int32_t *of = AZA_PUTS(&s->arena, int32_t, column_count + 1), k = 0;
    for (int32_t column = 0; column <= column_count; column++) {
      while (k < (int32_t)plates.count && plates.items[k].column < column) k++;
      of[column] = k;
    }
    for (size_t i = 0; i < plates.count; i++) kept[i] = plates.items[i].plate;
    s->plates = kept;
    s->column_plates = of;
  }
  free(plates.items);
  free(begins);
  free(starts);
  free(breaks);
  free((void *)stack.tops);
  free((void *)stack.gaps);
}
