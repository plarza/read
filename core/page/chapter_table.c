// A chapter's tables: rows, columns and cells counted as they come. Whether it was a table at all, or only held a page together, is known at its end.
#include "chapter_making.h"

// A cell is known by when it began, until all are there: then make_place says which of the chapter's it is, or what is around it if its table wasn't one.
static bool mine(const Maker *b, int32_t cell) { return cell >= 0 && b->placed.items[cell].table == b->t.number; }

// It isn't one after all: its cells are blocks one after the other.
static void forget_table(Maker *b) {
  Table *t = &b->t;
  if (!t->on) return;
  for (size_t k = (size_t)t->paragraphs; k < b->paragraphs.count && t->outer < 0 && t->beside < 0; k++) {
    ReadParagraph *p = &b->paragraphs.items[k];
    if (mine(b, p->cell) && p->beside < 0 && p->align == READ_START && !p->heading && !p->pre && b->look->justify) p->align = READ_JUSTIFIED;
  }
  for (size_t k = (size_t)t->first; k < b->placed.count; k++) if (b->placed.items[k].table == t->number) b->placed.items[k].is = t->outer < 0 ? -1 : -2 - t->outer;
  t->on = false;
  b->cell = t->outer;
}

bool make_begin_table(Maker *b, int32_t n, const Context *c, const CssDeclared *d) {
  if (b->around.count == TABLES_DEEP) return false;
  AzaStr role = make_attribute(b, n, A_ROLE), border = make_attribute(b, n, A_BORDER);
  Table new = {.on = true, .number = b->tables_begun++, .first = (int32_t)b->placed.count, .paragraphs = (int32_t)b->paragraphs.count, .frames = (int32_t)b->boxes.count, .tables = (int32_t)b->tables.count,
               .floats = (int32_t)b->floats.count, .outer = make_cell(b), .beside = b->beside, .row = -1, .left = c->left, .right = c->right, .back = c->right_to_left == 1};
  if (b->t.on && b->t.any && b->cell < 0) b->t.broken = true;   // one between its cells
  AZA_PUSH(&b->around, b->t);
  b->t = new;
  b->cell = -1;
  Table *t = &b->t;
  t->plain = make_says(role, "presentation") || make_says(role, "none");
  t->collapsed = word(d, CSS_COLLAPSE) == CSS_JOINED;
  for (int32_t k = 0; k < 4; k++) if (make_points_or(b, d->is[CSS_BORDER_TOP + side(b, k)], c->text.size, 0, 0) > 0) t->edges |= (uint8_t)(1 << k);
  t->ruled = border.length && !aza_same(aza_trim(border), AZA_STR("0"));
  t->told = t->edges || t->ruled;
  float size;
  make_how_wide(b, d->is[CSS_WIDTH], make_attribute(b, n, A_WIDTH), c->text.size, &t->wide, &size);
  return true;
}

void make_begin_group(Maker *b, bool heads) {
  b->t.group = (int32_t)b->t.its.count;
  b->t.heads = heads;
  if (heads) b->t.told = true;
  memset(b->t.busy, 0, sizeof b->t.busy);
}

// No cell reaches down past the rows it is in a group with.
void make_end_group(Maker *b) {
  for (size_t k = (size_t)b->t.group; k < b->t.its.count; k++) {
    ReadCell *cell = &b->t.its.items[k];
    if (cell->rows > b->t.rows - cell->row) cell->rows = b->t.rows - cell->row;
  }
  if (b->t.heads && b->t.group == 0) b->t.head_rows = b->t.rows;
  make_begin_group(b, false);
}

void make_begin_row(Maker *b) {
  b->t.row++;
  b->t.rows++;
  b->t.column = 0;
  b->t.all_heads = true;
}

void make_end_row(Maker *b) {
  Table *t = &b->t;
  for (int32_t k = 0; k < COLUMNS_MOST; k++) t->busy[k] -= t->busy[k] > 0;
  if (t->column && t->all_heads && !t->heads && t->head_rows == t->row) t->head_rows++;
  t->column = 0;
}

void make_begin_cell(Maker *b, int32_t n, int32_t tag, Context *c, const CssDeclared *d) {
  make_finish(b);
  Table *t = &b->t;
  if (!t->on) return;
  if (!t->any) t->paragraphs = (int32_t)b->paragraphs.count;
  else if ((int32_t)b->paragraphs.count > t->paragraphs) b->gap = 0;
  t->any = true;
  while (t->column < COLUMNS_MOST && t->busy[t->column]) t->column++;
  int32_t columns = 1, rows = 1;
  make_whole_number(make_attribute(b, n, A_COLSPAN), 1, 1000, &columns);
  if (make_whole_number(make_attribute(b, n, A_ROWSPAN), 0, 65534, &rows) && !rows) rows = 65534;
  if (t->column + columns > COLUMNS_MOST) { forget_table(b); return; }
  ReadCell cell = {.row = t->row, .column = t->column, .rows = rows, .columns = columns, .middle = 1, .head = tag == TAG_TH || t->heads,
                   .paragraphs = {(int32_t)b->paragraphs.count, 0}, .ground = c->ground};
  for (int32_t k = t->column; k < t->column + columns; k++) t->busy[k] = (uint32_t)rows;
  float size;
  make_how_wide(b, d->is[CSS_WIDTH], make_attribute(b, n, A_WIDTH), c->text.size, &cell.wide, &size);
  if (cell.wide <= 0 && columns == 1) cell.wide = t->columns_wide[t->column];
  t->column += columns;
  if (t->column > t->columns) t->columns = t->column;
  t->all_heads &= tag == TAG_TH;
  t->told |= tag == TAG_TH;
  if (tag == TAG_TH && c->align == CSS_NONE) c->align = CSS_CENTER;
  bool rtl = c->right_to_left == 1, said = false;
  cell.align = c->align == CSS_CENTER ? READ_CENTER : c->align == CSS_END || c->align == (rtl ? CSS_LEFT : CSS_RIGHT) ? READ_END : READ_START;
  AzaStr middle = make_attribute(b, n, A_VALIGN);
  CssWord high = word(d, CSS_VERTICAL);
  if (high == CSS_TOP || high == CSS_BASELINE || make_same_word(middle, "top") || make_same_word(middle, "baseline")) cell.middle = 0;
  if (high == CSS_BOTTOM || (high == CSS_NONE && make_same_word(middle, "bottom"))) cell.middle = 2;
  if (high == CSS_MIDDLE) cell.middle = 1;
  for (int32_t k = 0; k < 4; k++) {
    CssValue edge = d->is[CSS_BORDER_TOP + side(b, k)];
    said |= edge.kind != CSS_UNSET;
    if (make_points_or(b, edge, c->text.size, 0, 0) > 0) cell.edges |= (uint8_t)(1 << k);
  }
  if (t->ruled && !said) cell.edges = 15;
  t->told |= cell.edges != 0;
  c->left = t->left;
  c->right = t->right;
  c->first = 0;
  b->cell = (int32_t)b->placed.count;
  AZA_PUSH(&b->placed, ((Placed){t->number, (int32_t)t->its.count, -1}));
  AZA_PUSH(&t->its, cell);
}

void make_end_cell(Maker *b, int32_t paragraph) {
  make_finish(b);
  if (!b->t.on || b->cell < 0) return;
  b->t.its.items[b->placed.items[b->cell].at].paragraphs.to = (int32_t)b->paragraphs.count;
  if ((int32_t)b->paragraphs.count - paragraph > 4) b->t.long_cells = true;
  b->cell = -1;
}

// What stands in a cell is measured from its edges, but for what is in a float there: that is measured from the float's.
static bool measured(const Maker *b, int32_t cell, int32_t beside) { return mine(b, cell) && beside == b->t.beside; }
static void from_edges(const Table *t, float *left, float *right) {
  *left = read_most(0, *left - t->left);
  *right = read_most(0, *right - t->right);
}

void make_end_table(Maker *b) {
  Table *t = &b->t;
  int32_t to = (int32_t)b->paragraphs.count;
  if (t->on) make_end_group(b);
  bool grounds = false;
  for (size_t k = 0; k < t->its.count && !grounds; k++) grounds = t->its.items[k].ground || t->its.items[k].edges;
  bool real = t->on && t->any && !t->broken && !t->plain && to > t->paragraphs && (t->columns > 1 || t->edges || grounds) && (t->told || grounds || !(t->long_cells || t->headed));
  if (real) {
    for (int32_t k = t->paragraphs; k < to; k++) if (measured(b, b->paragraphs.items[k].cell, b->paragraphs.items[k].beside)) from_edges(t, &b->paragraphs.items[k].left, &b->paragraphs.items[k].right);
    for (size_t k = (size_t)t->frames; k < b->boxes.count; k++) if (measured(b, b->boxes.items[k].cell, b->boxes.items[k].beside)) from_edges(t, &b->boxes.items[k].left, &b->boxes.items[k].right);
    for (size_t k = (size_t)t->tables; k < b->tables.count; k++) if (measured(b, b->tables.items[k].cell, b->tables.items[k].beside)) from_edges(t, &b->tables.items[k].left, &b->tables.items[k].right);
    for (size_t k = (size_t)t->floats; k < b->floats.count; k++) if (mine(b, b->floats.items[k].cell)) from_edges(t, &b->floats.items[k].inset[0], &b->floats.items[k].inset[1]);
    int32_t from = (int32_t)b->cells.count;
    for (size_t k = 0; k < t->its.count; k++) {
      ReadCell cell = t->its.items[k];
      cell.table = (int32_t)b->tables.count;
      // The lines round the table are those of the cells that stand at its edge.
      bool first = cell.column == 0, last = cell.column + cell.columns == t->columns;
      cell.edges |= t->edges & (uint8_t)((cell.row == 0) | (cell.row + cell.rows == t->rows) << 2 | (t->back ? first : last) << 1 | (t->back ? last : first) << 3);
      AZA_PUSH(&b->cells, cell);
    }
    for (size_t k = (size_t)t->first; k < b->placed.count; k++) if (b->placed.items[k].table == t->number) b->placed.items[k].is = from + b->placed.items[k].at;
    AZA_PUSH(&b->tables, ((ReadTable){.cells = {from, (int32_t)b->cells.count}, .rows = t->rows, .columns = t->columns, .head_rows = t->head_rows < t->rows ? t->head_rows : 0,
                                      .left = t->left, .right = t->right, .wide = t->wide, .edges = t->told && (t->edges || t->ruled), .collapsed = t->collapsed, .paragraphs = {t->paragraphs, to},
                                      .cell = t->outer, .beside = t->beside}));
  } else {
    forget_table(b);
  }
  free(t->its.items);
  int32_t outer = t->outer;
  b->t = b->around.items[--b->around.count];
  b->cell = outer;
  if (real) b->t.long_cells = true;                             // one that holds a table is mostly there for the layout
}

static int32_t place_of(const Maker *b, int32_t cell) {
  while (cell >= 0) {
    int32_t is = b->placed.items[cell].is;
    if (is >= -1) return is;
    cell = -2 - is;
  }
  return -1;
}

void make_place(Maker *b) {
  if (!b->placed.count) return;
  for (size_t k = 0; k < b->paragraphs.count; k++) b->paragraphs.items[k].cell = place_of(b, b->paragraphs.items[k].cell);
  for (size_t k = 0; k < b->boxes.count; k++) b->boxes.items[k].cell = place_of(b, b->boxes.items[k].cell);
  for (size_t k = 0; k < b->floats.count; k++) b->floats.items[k].cell = place_of(b, b->floats.items[k].cell);
  for (size_t k = 0; k < b->tables.count; k++) b->tables.items[k].cell = place_of(b, b->tables.items[k].cell);
}
