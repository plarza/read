// Tables: each column as wide as what is in it asks, as long as all of them fit. One that doesn't is made smaller, down to half, and then its words are broken; one
// with so many columns that even so nothing could be read is told cell by cell. A phone always shows all of it.
#include "set_inside.h"

#define LEAST_SCALE .5f
#define BROKEN 1.25f                                            // so many times too wide it may still be then: some words are broken
#define LEAST_CELL 2.5f                                         // of the type's size: narrower than that a cell can't be read

#define PAD_ABOVE .25f

typedef struct { float least, most; } Ask;

static bool empty(const ReadChapter *c, const ReadCell *cell) {
  for (int32_t p = cell->paragraphs.from; p < cell->paragraphs.to; p++) if (read_span_length(c->paragraphs[p].span) > 1) return false;
  return true;
}

// Each cell after the one before it, as blocks.
static void unrolled(SetShare *s, const ReadTable *t) {
  const ReadChapter *c = s->b.chapter;
  for (int32_t k = t->cells.from; k < t->cells.to; k++) {
    const ReadCell *cell = &c->cells[k];
    for (int32_t p = cell->paragraphs.from; p < cell->paragraphs.to; p++) {
      size_t line = s->b.lines.count;
      s->firsts[p] = (int32_t)line;
      if (empty(c, cell)) continue;
      set_paragraph(&s->b, p, s->along - t->left - t->right, NULL);
      // A new row stands off from the last.
      float gap = p > cell->paragraphs.from || (cell->column == 0 && p == t->paragraphs.from) ? c->paragraphs[p].before : c->paragraphs[p].size * (cell->column == 0 ? .75f : PAD_ABOVE);
      set_stack(s, p, t->left, gap, line);
    }
  }
}

void set_scale(SetBreaker *b, size_t line, float scale) {
  for (size_t k = line; k < b->lines.count; k++) {
    ReadLine *l = &b->lines.items[k];
    l->x *= scale;
    l->y *= scale;
    l->width *= scale;
    l->height *= scale;
    l->top *= scale;
    l->ascent *= scale;
    l->descent *= scale;
  }
}

static void share_out(float *of, int32_t n, float more) {
  for (int32_t i = 0; i < n; i++) of[i] += more / (float)n;
}

static float sum(const float *of, int32_t n) {
  float all = 0;
  for (int32_t i = 0; i < n; i++) all += of[i];
  return all;
}

// What is over goes round in equal shares, and a column that has all it asks for takes no more: a number isn't broken from its name for a long text's sake.
static void in_turns(const float *least, const float *most, int32_t columns, float room, float *wide) {
  float over = room;
  for (int32_t i = 0; i < columns; i++) over -= wide[i] = least[i];
  for (int32_t asking = columns, given = 1; over > .01f && asking && given;) {
    float share = over / (float)asking;
    given = asking = 0;
    for (int32_t i = 0; i < columns; i++) {
      float more = read_least(share, most[i] - wide[i]);
      if (more <= 0) continue;
      wide[i] += more;
      over -= more;
      given = 1;
      asking += wide[i] < most[i];
    }
  }
}

// How much there would be to look through with columns so wide: the rows' heights, and half of each cell's, as far as its first cells tell.
static float lines_of(SetShare *s, const ReadTable *t, const float *wide, int32_t columns, float pad) {
  enum { ENOUGH = 256 };
  const ReadChapter *c = s->b.chapter;
  size_t line = s->b.lines.count;
  float all = 0, row = 0;
  for (int32_t k = 0; k < read_span_length(t->cells) && k < ENOUGH; k++) {
    const ReadCell *cell = &c->cells[t->cells.from + k];
    if (k && cell->row != cell[-1].row) {
      all += row;
      row = 0;
    }
    if (cell->rows > 1 || cell->column < 0 || cell->column + cell->columns > columns || empty(c, cell)) continue;
    float high = 0;
    for (int32_t p = cell->paragraphs.from; p < cell->paragraphs.to; p++) {
      set_paragraph(&s->b, p, sum(wide + cell->column, cell->columns) - pad * 2, NULL);
      for (size_t i = line; i < s->b.lines.count; i++) high += s->b.lines.items[i].height;
      s->b.lines.count = s->b.fits.count = line;
    }
    row = read_most(row, high);
    all += high / 2;
  }
  return all + row;
}

void set_table(SetShare *s, int32_t number) {
  SetBreaker *b = &s->b;
  const ReadChapter *c = b->chapter;
  const ReadTable *t = &c->tables[number];
  int32_t columns = t->columns, rows = t->rows, count = read_span_length(t->cells);
  if (read_span_length(t->paragraphs) <= 0) return;
  float size = c->paragraphs[t->paragraphs.from].size, room = read_most(20, s->along - t->left - t->right), pad = size * SET_PAD, up = size * PAD_ABOVE;
  bool told = count > 0 && columns > 0 && rows > 0;
  for (int32_t k = t->cells.from + 1; k < t->cells.to; k++) told &= c->cells[k].row >= c->cells[k - 1].row;
  if (!told) return unrolled(s, t);
  AzaArena arena = {0};
  float *least = AZA_PUTS(&arena, float, columns), *most = AZA_PUTS(&arena, float, columns), *wide = AZA_PUTS(&arena, float, columns), *at = AZA_PUTS(&arena, float, columns + 1);
  float all = t->wide > 0 ? read_least(1, t->wide) * room : room;
  Ask *asks = AZA_PUTS(&arena, Ask, count);
  // Those of one column first; then what one across several still lacks is shared out between them.
  for (int32_t several = 0; several < 2; several++) {
    for (int32_t k = 0; k < count; k++) {
      const ReadCell *cell = &c->cells[t->cells.from + k];
      if ((cell->columns > 1) != several || cell->column < 0 || cell->column + cell->columns > columns) continue;
      if (!empty(c, cell)) {
        for (int32_t p = cell->paragraphs.from; p < cell->paragraphs.to; p++) {
          float l, m;
          set_widths(b, p, room, &l, &m);
          asks[k].least = read_most(asks[k].least, l);
          asks[k].most = read_most(asks[k].most, m);
        }
      }
      asks[k].least += pad * 2;
      asks[k].most = read_most(asks[k].most + pad * 2, cell->wide > 0 ? read_least(1, cell->wide) * all : 0);
      float *l = least + cell->column, *m = most + cell->column;
      if (several) {
        float more = asks[k].least - sum(l, cell->columns);
        if (more > 0) share_out(l, cell->columns, more);
        more = asks[k].most - sum(m, cell->columns);
        if (more > 0) share_out(m, cell->columns, more);
      } else {
        *l = read_most(*l, asks[k].least);
        *m = read_most(*m, asks[k].most);
      }
    }
  }
  for (int32_t i = 0; i < columns; i++) most[i] = read_most(most[i], least[i]);
  float narrow = sum(least, columns), full = sum(most, columns), scale = 1;
  if (narrow * LEAST_SCALE > room * BROKEN) {
    aza_arena_free(&arena);
    return unrolled(s, t);
  }
  if (full <= all) {
    // All of it on one line each; and as wide as the book says, if it does.
    float times = t->wide > 0 && full > 0 ? all / full : 1;
    for (int32_t i = 0; i < columns; i++) wide[i] = most[i] * times;
  } else if (narrow <= room) {
    all = read_most(all, narrow);
    // In turns, or in shares as large as what each lacks; as it is, or in slightly smaller type: whatever tells it in the fewest lines.
    static const float sizes[] = {1, .9375f, .875f};
    float *other = AZA_PUTS(&arena, float, columns), best = INFINITY;
    for (int32_t k = 0; k < 6; k++) {
      float times = sizes[k / 2], within = read_most(all, narrow) / times;
      if (k & 1) for (int32_t i = 0; i < columns; i++) other[i] = least[i] + read_least(1, (within - narrow) / read_most(.01f, full - narrow)) * (most[i] - least[i]);
      else in_turns(least, most, columns, within, other);
      float high = lines_of(s, t, other, columns, pad) * times;
      // Another way must be worth it.
      if (high >= best * (k ? .9375f : 1)) continue;
      best = high;
      scale = times;
      for (int32_t i = 0; i < columns; i++) wide[i] = other[i] * times;
    }
  } else {
    scale = read_most(LEAST_SCALE, room / narrow);
    // Where words must be broken, the wide columns give first.
    float over = narrow - room / scale, floor = LEAST_CELL * size, spare = 0;
    for (int32_t i = 0; i < columns; i++) spare += read_most(0, least[i] - floor);
    for (int32_t i = 0; i < columns; i++) wide[i] = (least[i] - (over > 0 && spare > 0 ? over * read_most(0, least[i] - floor) / spare : 0)) * scale;
  }
  for (int32_t i = 0; i < columns; i++) at[i + 1] = at[i] + wide[i];

  // Each cell's lines, and how tall that makes its row.
  size_t line = b->lines.count, cells = s->cells.count;
  float *high = AZA_PUTS(&arena, float, rows), *text = AZA_PUTS(&arena, float, count), *top = AZA_PUTS(&arena, float, rows + 1);
  int32_t *begins = AZA_PUTS(&arena, int32_t, count + 1);
  bool from_right = c->paragraphs[t->paragraphs.from].right_to_left;
  float left = from_right ? s->along - t->right - at[columns] : t->left;
  for (int32_t k = 0; k < count; k++) {
    const ReadCell *cell = &c->cells[t->cells.from + k];
    int32_t column = cell->column < 0 ? 0 : cell->column >= columns ? columns - 1 : cell->column, to = column + cell->columns > columns ? columns : column + cell->columns;
    if (to <= column) to = column + 1;
    float x = left + (from_right ? at[columns] - at[to] : at[column]), w = at[to] - at[column], y = up * scale;
    begins[k] = (int32_t)b->lines.count;
    bool none = empty(c, cell);
    for (int32_t p = cell->paragraphs.from; p < cell->paragraphs.to; p++) {
      size_t own = b->lines.count;
      s->firsts[p] = (int32_t)own;
      if (s->scales) s->scales[p] = scale;
      if (none) continue;
      if (p > cell->paragraphs.from) y += c->paragraphs[p].before * scale;
      y += set_before(s, p) * scale;
      set_paragraph(b, p, w / scale - pad * 2, NULL);
      set_scale(b, own, scale);
      float tall = 0;
      for (size_t i = own; i < b->lines.count; i++) {
        b->lines.items[i].x += x + pad * scale;
        b->lines.items[i].y += y;
        tall += b->lines.items[i].height;
      }
      y += read_most(tall, c->paragraphs[p].high * scale) + set_after(s, p) * scale;
    }
    text[k] = none ? 0 : y + up * scale;
    int32_t row = cell->row < 0 ? 0 : cell->row >= rows ? rows - 1 : cell->row;
    if (cell->rows <= 1) high[row] = read_most(high[row], text[k]);
    AZA_PUSH(&s->cells, ((SetCell){.cell = t->cells.from + k, .x = x, .w = w}));
  }
  begins[count] = (int32_t)b->lines.count;
  for (int32_t k = 0; k < count; k++) {
    const ReadCell *cell = &c->cells[t->cells.from + k];
    int32_t to = cell->row + cell->rows;
    if (cell->rows <= 1 || cell->row < 0 || to > rows) continue;
    float more = text[k] - sum(high + cell->row, cell->rows);
    if (more > 0) high[to - 1] += more;
  }
  for (int32_t i = 0; i < rows; i++) {
    if (high[i] == 0) high[i] = size * .5f * scale;
    top[i + 1] = top[i] + high[i];
  }

  // Rows that a cell goes down through stay together: they are a band.
  bool *goes_on = AZA_PUTS(&arena, bool, rows + 1);
  int32_t *band = AZA_PUTS(&arena, int32_t, rows), bands = 0, *reach = AZA_PUTS(&arena, int32_t, rows);
  for (int32_t k = 0; k < count; k++) {
    const ReadCell *cell = &c->cells[t->cells.from + k];
    if (cell->row >= 0 && cell->row < rows && cell->rows > reach[cell->row]) reach[cell->row] = cell->rows;
  }
  float tallest = 0;
  for (int32_t i = 0, until = 0, begun = 0; i < rows; i++) {
    goes_on[i] = i > 0 && i < until;
    if (!goes_on[i]) begun = i;
    band[i] = goes_on[i] ? bands - 1 : bands++;
    if (i + reach[i] > until) until = i + reach[i];
    tallest = read_most(tallest, top[i + 1] - top[begun]);
  }
  int32_t head = t->head_rows > 0 && t->head_rows < rows && !goes_on[t->head_rows] ? band[t->head_rows - 1] + 1 : 0;
  float again = head ? top[t->head_rows] : 0;
  // One that would take a quarter of every page is told once.
  if (again > s->across / 4) again = 0;
  if (!s->scroll && tallest + again > s->across) {
    // A row no page can hold.
    b->lines.count = line;
    b->fits.count = line;
    s->cells.count = cells;
    if (s->scales) for (int32_t p = t->paragraphs.from; p < t->paragraphs.to; p++) s->scales[p] = 1;
    aza_arena_free(&arena);
    return unrolled(s, t);
  }
  int32_t before = (int32_t)s->bands.count, cell_at = 0;
  for (int32_t i = 0; i < rows; i++) {
    if (goes_on[i]) {
      s->bands.items[s->bands.count - 1].high += high[i];
      continue;
    }
    while (cell_at < count && c->cells[t->cells.from + cell_at].row < i) cell_at++;
    int32_t k = band[i];
    SetBand row = {.line = begins[cell_at], .gap = i ? 0 : c->paragraphs[t->paragraphs.from].before, .high = high[i], .again = k >= head ? again : 0, .table = number,
                   .cost = i == 0 ? set_begins(s, t->paragraphs.from) : k <= head ? 100000 : k == 1 || k == bands - 1 ? 20 : 0};
    AZA_PUSH(&s->bands, row);
  }
  for (int32_t k = 0; k < count; k++) {
    const ReadCell *cell = &c->cells[t->cells.from + k];
    SetCell *its = &s->cells.items[cells + (size_t)k];
    int32_t row = cell->row < 0 ? 0 : cell->row >= rows ? rows - 1 : cell->row, to = row + cell->rows > rows ? rows : row + (cell->rows > 0 ? cell->rows : 1), first = row;
    while (goes_on[first]) first--;
    its->band = before + band[row];
    its->y = top[row] - top[first];
    its->h = top[to] - top[row];
    float down = its->y + (cell->middle == 1 ? (its->h - text[k]) / 2 : cell->middle == 2 ? its->h - text[k] : 0);
    for (int32_t i = begins[k]; i < begins[k + 1]; i++) b->lines.items[i].y += down;
  }
  aza_arena_free(&arena);
}
