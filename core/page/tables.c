// Tables: each column as wide as what is in it asks, as long as all of them fit. One that doesn't is made smaller, down to half, and then its words are broken; one
// with so many columns that even so nothing could be read is told cell by cell. A phone always shows all of it.
#include "set_inside.h"

#define LEAST_SCALE .5f
#define BROKEN 1.25f                                            // so many times too wide it may still be then: some words are broken
#define LEAST_CELL 2.5f                                         // of the type's size: narrower than that a cell can't be read

#define PAD_ABOVE .25f
#define SET_ROW 1000.f                                          // what a table's row alone at a page's foot or head costs

typedef struct { float least, most; } Ask;

static bool empty(const ReadChapter *c, const ReadCell *cell) {
  for (int32_t p = cell->paragraphs.from; p < cell->paragraphs.to; p++) if (read_span_length(c->paragraphs[p].span) > 1) return false;
  return true;
}

// Each cell after the one before it, as blocks.
static float gap_of(const ReadChapter *c, const ReadTable *t, const ReadCell *cell) {
  // A new row stands off from the last.
  const ReadParagraph *first = &c->paragraphs[cell->paragraphs.from];
  return cell->column == 0 && cell->paragraphs.from == t->paragraphs.from ? first->before : first->size * (cell->column == 0 ? .75f : PAD_ABOVE);
}

static void unrolled(SetShare *s, const ReadTable *t, float x, float width) {
  const ReadChapter *c = s->b.chapter;
  for (int32_t k = t->cells.from; k < t->cells.to; k++) {
    const ReadCell *cell = &c->cells[k];
    if (!empty(c, cell)) set_blocks(s, cell->paragraphs, x + t->left, read_most(20, width - t->left - t->right), gap_of(c, t, cell), (SetIn){k, t->beside});
    else for (int32_t p = cell->paragraphs.from; p < cell->paragraphs.to; p++) s->firsts[p] = (int32_t)s->b.lines.count;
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

// Sets what is in a cell in a column so wide. How high it is.
static float set_cell(SetShare *s, const ReadTable *t, int32_t k, float width) {
  return set_piece(s, s->b.chapter->cells[k].paragraphs, read_most(1, width), (SetIn){k, t->beside});
}

// How much there would be to look through with columns so wide: the rows' heights, and half of each cell's, as far as its first cells tell.
static float lines_of(SetShare *s, const ReadTable *t, const float *wide, int32_t columns, float pad) {
  enum { ENOUGH = 256 };
  const ReadChapter *c = s->b.chapter;
  float all = 0, row = 0;
  for (int32_t k = 0; k < read_span_length(t->cells) && k < ENOUGH; k++) {
    const ReadCell *cell = &c->cells[t->cells.from + k];
    if (k && cell->row != cell[-1].row) {
      all += row;
      row = 0;
    }
    if (cell->rows > 1 || cell->column < 0 || cell->column + cell->columns > columns || empty(c, cell)) continue;
    SetPiece piece = set_since(s, cell->paragraphs);
    float high = set_cell(s, t, t->cells.from + k, sum(wide + cell->column, cell->columns) - pad * 2);
    set_undo(s, &piece);
    row = read_most(row, high);
    all += high / 2;
  }
  return all + row;
}

static float size_of(const ReadChapter *c, const ReadTable *t) { return c->paragraphs[t->paragraphs.from].size; }

// How narrow and how wide its columns could be, with the room at their cells' sides. `heads`: if the words at the heads of columns are broken as they must be.
static void ask_columns(SetShare *s, const ReadTable *t, float room, float pad, float *least, float *most, float *heads) {
  const ReadChapter *c = s->b.chapter;
  int32_t columns = t->columns, count = read_span_length(t->cells);
  float all = t->wide > 0 ? read_least(1, t->wide) * room : room;
  // Those of one column first; then what one across several still lacks is shared out between them.
  for (int32_t several = 0; several < 2; several++) {
    for (int32_t k = 0; k < count; k++) {
      const ReadCell *cell = &c->cells[t->cells.from + k];
      if ((cell->columns > 1) != several || cell->column < 0 || cell->column + cell->columns > columns) continue;
      Ask ask = {0};
      for (int32_t p = cell->paragraphs.from; p < cell->paragraphs.to && !empty(c, cell);) {
        const ReadParagraph *own = &c->paragraphs[p];
        float l, m;
        if (own->cell != t->cells.from + k) {
          int32_t in = set_table_at(c, own->cell, t->cells.from + k);
          set_table_widths(s, in, room, &l, &m);
          p = c->tables[in].paragraphs.to;
        } else {
          set_widths(&s->b, p++, room, &l, &m);
        }
        ask.least = read_most(ask.least, l);
        ask.most = read_most(ask.most, m);
      }
      ask.most = read_most(ask.most + pad * 2, cell->wide > 0 ? read_least(1, cell->wide) * all : 0);
      float head = cell->head ? read_least(ask.least + pad * 2, size_of(c, t) * LEAST_CELL) : ask.least + pad * 2;
      ask.least += pad * 2;
      float *l = least + cell->column, *m = most + cell->column, *h = heads + cell->column;
      if (several) {
        float more = ask.least - sum(l, cell->columns);
        if (more > 0) share_out(l, cell->columns, more);
        more = ask.most - sum(m, cell->columns);
        if (more > 0) share_out(m, cell->columns, more);
        more = head - sum(h, cell->columns);
        if (more > 0) share_out(h, cell->columns, more);
      } else {
        *l = read_most(*l, ask.least);
        *m = read_most(*m, ask.most);
        *h = read_most(*h, head);
      }
    }
  }
  for (int32_t i = 0; i < columns; i++) most[i] = read_most(most[i], least[i]);
}

void set_table_widths(SetShare *s, int32_t number, float width, float *least, float *most) {
  const ReadChapter *c = s->b.chapter;
  const ReadTable *t = &c->tables[number];
  AzaArena arena = {0};
  float *l = AZA_PUTS(&arena, float, t->columns), *m = AZA_PUTS(&arena, float, t->columns), *h = AZA_PUTS(&arena, float, t->columns), size = size_of(c, t);
  ask_columns(s, t, read_most(20, width - t->left - t->right), size * SET_PAD, l, m, h);
  *least = read_least(sum(l, t->columns), size * 8) + t->left + t->right;   // narrower than its words it can still be made smaller
  *most = sum(m, t->columns) + t->left + t->right + .5f;
  aza_arena_free(&arena);
}

// A table with all its cells set, from its own corner: what its rows are.
typedef struct {
  AzaArena arena;
  float *top;                                                   // of each row, and the end
  int32_t *lines, *cells;                                       // each cell's first line and its place among all that were set, and the end
  bool *goes_on;                                                // a cell goes down from the row above
  float tallest;                                                // of rows that stay together
} Grid;

// False: with so many columns nothing in it could be read, and nothing is set.
static bool set_grid(SetShare *s, const ReadTable *t, float width, Grid *g) {
  SetBreaker *b = &s->b;
  const ReadChapter *c = b->chapter;
  int32_t columns = t->columns, rows = t->rows, count = read_span_length(t->cells);
  *g = (Grid){0};
  if (read_span_length(t->paragraphs) <= 0) return false;
  float size = size_of(c, t), room = read_most(20, width - t->left - t->right), pad = size * SET_PAD, up = size * PAD_ABOVE;
  bool told = count > 0 && columns > 0 && rows > 0;
  for (int32_t k = t->cells.from + 1; k < t->cells.to; k++) told &= c->cells[k].row >= c->cells[k - 1].row;
  if (!told) return false;
  AzaArena arena = {0};
  float *least = AZA_PUTS(&arena, float, columns), *most = AZA_PUTS(&arena, float, columns), *heads = AZA_PUTS(&arena, float, columns), *wide = AZA_PUTS(&arena, float, columns), *at = AZA_PUTS(&arena, float, columns + 1);
  float all = t->wide > 0 ? read_least(1, t->wide) * room : room;
  ask_columns(s, t, room, pad, least, most, heads);
  float narrow = sum(least, columns), full = sum(most, columns), scale = 1;
  if (sum(heads, columns) * LEAST_SCALE > room * BROKEN) {
    aza_arena_free(&arena);
    return false;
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
    const bool quick = s->quick;
    s->quick = true;                                            // a table within it is tried in one way only
    for (int32_t k = 0; k < (quick ? 1 : 6); k++) {
      float times = sizes[k / 2], within = read_most(all, narrow) / times;
      if (k & 1) for (int32_t i = 0; i < columns; i++) other[i] = least[i] + read_least(1, (within - narrow) / read_most(.01f, full - narrow)) * (most[i] - least[i]);
      else in_turns(least, most, columns, within, other);
      float high = quick ? 1 : lines_of(s, t, other, columns, pad) * times;
      // Another way must be worth it.
      if (high >= best * (k ? .9375f : 1)) continue;
      best = high;
      scale = times;
      for (int32_t i = 0; i < columns; i++) wide[i] = other[i] * times;
    }
    s->quick = quick;
  } else {
    scale = read_most(LEAST_SCALE, room / narrow);
    // Where words must be broken, those at the head of a column first, and then the widest columns'.
    float over = narrow - room / scale, floor = LEAST_CELL * size;
    for (int32_t turn = 0; turn < 2 && over > .01f; turn++) {
      // All that are wider than so much are made so wide.
      float low = 0, high = 0, given = 0;
      for (int32_t i = 0; i < columns; i++) high = read_most(high, least[i]);
#define GIVES(i, most) read_most(0, least[i] - read_most(most, read_least(least[i], turn ? floor : heads[i])))
      for (int32_t k = 0; k < 24; k++) {
        float middle = (low + high) / 2, all_give = 0;
        for (int32_t i = 0; i < columns; i++) all_give += GIVES(i, middle);
        if (all_give > over) low = middle; else high = middle;
      }
      for (int32_t i = 0; i < columns; i++) {
        float less = GIVES(i, low);
        given += less;
        least[i] -= less;
      }
#undef GIVES
      over -= given;
    }
    for (int32_t i = 0; i < columns; i++) wide[i] = least[i] * scale;
  }
  for (int32_t i = 0; i < columns; i++) at[i + 1] = at[i] + wide[i];

  // Each cell's lines, and how tall that makes its row.
  float *high = AZA_PUTS(&arena, float, rows), *text = AZA_PUTS(&arena, float, count);
  g->top = AZA_PUTS(&g->arena, float, rows + 1);
  g->lines = AZA_PUTS(&g->arena, int32_t, count + 1);
  g->cells = AZA_PUTS(&g->arena, int32_t, count + 1);
  g->goes_on = AZA_PUTS(&g->arena, bool, rows + 1);
  bool back = c->paragraphs[t->paragraphs.from].right_to_left;
  float left = back ? width - t->right - at[columns] : t->left;
  for (int32_t k = 0; k < count; k++) {
    const ReadCell *cell = &c->cells[t->cells.from + k];
    int32_t column = cell->column < 0 ? 0 : cell->column >= columns ? columns - 1 : cell->column, to = column + cell->columns > columns ? columns : column + cell->columns;
    if (to <= column) to = column + 1;
    float x = left + (back ? at[columns] - at[to] : at[column]), w = at[to] - at[column];
    g->lines[k] = (int32_t)b->lines.count;
    g->cells[k] = (int32_t)s->cells.count;
    AZA_PUSH(&s->cells, ((SetCell){.cell = t->cells.from + k, .x = x, .w = w, .back = back}));
    if (empty(c, cell)) {
      for (int32_t p = cell->paragraphs.from; p < cell->paragraphs.to; p++) s->firsts[p] = g->lines[k], s->scales[p] = 1;
    } else {
      SetPiece piece = set_since(s, cell->paragraphs);
      text[k] = (set_cell(s, t, t->cells.from + k, w / scale - pad * 2) + up * 2) * scale;
      set_shrink(s, &piece, scale);
      set_move(s, &piece, x + pad * scale, up * scale);
    }
    int32_t row = cell->row < 0 ? 0 : cell->row >= rows ? rows - 1 : cell->row;
    if (cell->rows <= 1) high[row] = read_most(high[row], text[k]);
  }
  g->lines[count] = (int32_t)b->lines.count;
  g->cells[count] = (int32_t)s->cells.count;
  for (int32_t k = 0; k < count; k++) {
    const ReadCell *cell = &c->cells[t->cells.from + k];
    int32_t to = cell->row + cell->rows;
    if (cell->rows <= 1 || cell->row < 0 || to > rows) continue;
    float more = text[k] - sum(high + cell->row, cell->rows);
    if (more > 0) high[to - 1] += more;
  }
  for (int32_t i = 0; i < rows; i++) {
    if (high[i] == 0) high[i] = size * .5f * scale;
    g->top[i + 1] = g->top[i] + high[i];
  }
  // Rows that a cell goes down through stay together.
  int32_t *reach = AZA_PUTS(&arena, int32_t, rows);
  for (int32_t k = 0; k < count; k++) {
    const ReadCell *cell = &c->cells[t->cells.from + k];
    if (cell->row >= 0 && cell->row < rows && cell->rows > reach[cell->row]) reach[cell->row] = cell->rows;
  }
  for (int32_t i = 0, until = 0, begun = 0; i < rows; i++) {
    g->goes_on[i] = i > 0 && i < until;
    if (!g->goes_on[i]) begun = i;
    if (i + reach[i] > until) until = i + reach[i];
    g->tallest = read_most(g->tallest, g->top[i + 1] - g->top[begun]);
  }
  // Each cell in its row, and what is in it at its head, middle or foot.
  for (int32_t k = 0; k < count; k++) {
    const ReadCell *cell = &c->cells[t->cells.from + k];
    SetCell *its = &s->cells.items[g->cells[k]];
    int32_t row = cell->row < 0 ? 0 : cell->row >= rows ? rows - 1 : cell->row, to = row + cell->rows > rows ? rows : row + (cell->rows > 0 ? cell->rows : 1);
    its->y = g->top[row];
    its->h = g->top[to] - g->top[row];
    float down = its->y + (cell->middle == 1 ? (its->h - text[k]) / 2 : cell->middle == 2 ? its->h - text[k] : 0);
    for (int32_t i = g->lines[k]; i < g->lines[k + 1]; i++) b->lines.items[i].y += down;
    for (int32_t i = g->cells[k] + 1; i < g->cells[k + 1]; i++) s->cells.items[i].y += down;
  }
  aza_arena_free(&arena);
  return true;
}

float set_table_piece(SetShare *s, int32_t number, float width) {
  const ReadChapter *c = s->b.chapter;
  const ReadTable *t = &c->tables[number];
  Grid g;
  if (set_grid(s, t, width, &g)) {
    float high = g.top[t->rows];
    aza_arena_free(&g.arena);
    return high;
  }
  aza_arena_free(&g.arena);
  float y = 0;
  for (int32_t k = t->cells.from; k < t->cells.to; k++) {
    const ReadCell *cell = &c->cells[k];
    if (empty(c, cell)) {
      for (int32_t p = cell->paragraphs.from; p < cell->paragraphs.to; p++) s->firsts[p] = (int32_t)s->b.lines.count;
      continue;
    }
    if (k > t->cells.from) y += gap_of(c, t, cell);
    SetPiece piece = set_since(s, cell->paragraphs);
    float high = set_cell(s, t, k, width - t->left - t->right);
    set_move(s, &piece, t->left, y);
    y += high;
  }
  return y;
}

void set_table(SetShare *s, int32_t number, float x, float width, float gap) {
  const ReadChapter *c = s->b.chapter;
  const ReadTable *t = &c->tables[number];
  int32_t rows = t->rows;
  SetPiece piece = set_since(s, t->paragraphs);
  Grid g;
  bool grid = set_grid(s, t, width, &g);
  int32_t head = grid && t->head_rows > 0 && t->head_rows < rows && !g.goes_on[t->head_rows] ? t->head_rows : 0;
  float again = head ? g.top[head] : 0;
  // One that would take a quarter of every page is told once.
  if (again > s->across / 4) again = 0;
  if (!grid || (!s->scroll && g.tallest + again > s->across)) {
    // Or a row that no page can hold.
    aza_arena_free(&g.arena);
    set_undo(s, &piece);
    return unrolled(s, t, x, width);
  }
  set_move(s, &piece, x, 0);
  // A band is a row, or those that a cell goes down through.
  int32_t count = read_span_length(t->cells), k = 0, last = rows - 1, made = 0;
  while (last > 0 && g.goes_on[last]) last--;
  for (int32_t i = 0; i < rows; i++) {
    if (g.goes_on[i]) {
      s->bands.items[s->bands.count - 1].high += g.top[i + 1] - g.top[i];
    } else {
      while (k < count && c->cells[t->cells.from + k].row < i) k++;
      // A row isn't left alone at a page's foot or head, nor the table's head without one.
      float cost = i == 0 ? set_begins(s, t->paragraphs.from) : i <= head ? SET_APART : (made == 1 && !head) || i == last ? SET_ROW : 0;
      made++;
      AZA_PUSH(&s->bands, ((SetBand){.line = g.lines[k], .gap = i ? 0 : gap, .high = g.top[i + 1] - g.top[i], .again = i >= head ? again : 0, .table = number, .cost = cost}));
    }
    // What is in the row is measured from its band.
    int32_t begun = i;
    while (g.goes_on[begun]) begun--;
    for (int32_t j = k; j < count && c->cells[t->cells.from + j].row == i; j++) {
      for (int32_t q = g.lines[j]; q < g.lines[j + 1]; q++) s->b.lines.items[q].y -= g.top[begun];
      for (int32_t q = g.cells[j]; q < g.cells[j + 1]; q++) {
        s->cells.items[q].y -= g.top[begun];
        s->cells.items[q].band = (int32_t)s->bands.count - 1;
      }
      k = j + 1;
    }
  }
  aza_arena_free(&g.arena);
}
