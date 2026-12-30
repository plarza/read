// A chapter's tables: rows, columns and cells counted as they come. Whether it was a table at all, or only held a page together, is known at its end.
#include "chapter_making.h"

// ---- tables

// It isn't one after all: its cells are blocks one after the other.
static void forget_table(Maker *b) {
  Table *t = &b->t;
  if (!t->on) return;
  t->on = false;
  b->cells.count = (size_t)t->cells;
  b->cell = b->p.cell = -1;
  for (size_t k = (size_t)t->paragraphs; k < b->paragraphs.count; k++) {
    ReadParagraph *p = &b->paragraphs.items[k];
    p->cell = -1;
    if (p->align == READ_START && !p->heading && !p->pre && b->look->justify) p->align = READ_JUSTIFIED;
  }
}

void make_begin_table(Maker *b, int32_t n, const Context *c, const CssDeclared *d) {
  forget_table(b);   // one in another: the outer is there for the layout
  if (b->beside >= 0) return;
  AzaStr role = make_attribute(b, n, A_ROLE), border = make_attribute(b, n, A_BORDER);
  b->t = (Table){.on = true, .cells = (int32_t)b->cells.count, .paragraphs = (int32_t)b->paragraphs.count, .frames = (int32_t)b->boxes.count, .row = -1,
                 .group = (int32_t)b->cells.count, .left = c->left, .right = c->right};
  Table *t = &b->t;
  t->plain = make_says(role, "presentation") || make_says(role, "none");
  t->collapsed = word(d, CSS_COLLAPSE) == CSS_JOINED;
  for (int32_t k = 0; k < 4; k++) t->edges |= make_points_or(b, d->is[CSS_BORDER_TOP + side(b, k)], c->text.size, 0, 0) > 0;
  t->edges |= border.length && !aza_same(aza_trim(border), AZA_STR("0"));
  t->told = t->edges;
  float size;
  make_how_wide(b, d->is[CSS_WIDTH], make_attribute(b, n, A_WIDTH), c->text.size, &t->wide, &size);
}

void make_begin_group(Maker *b, bool heads) {
  b->t.group = (int32_t)b->cells.count;
  b->t.heads = heads;
  if (heads) b->t.told = true;
  memset(b->t.busy, 0, sizeof b->t.busy);
}

// No cell reaches down past the rows it is in a group with.
void make_end_group(Maker *b) {
  for (size_t k = (size_t)b->t.group; k < b->cells.count; k++) {
    ReadCell *cell = &b->cells.items[k];
    if (cell->rows > b->t.rows - cell->row) cell->rows = b->t.rows - cell->row;
  }
  if (b->t.heads && b->t.group == b->t.cells) b->t.head_rows = b->t.rows;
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
  ReadCell cell = {.table = (int32_t)b->tables.count, .row = t->row, .column = t->column, .rows = rows, .columns = columns, .middle = 1, .head = tag == TAG_TH || t->heads,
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
  bool rtl = c->right_to_left == 1;
  cell.align = c->align == CSS_CENTER ? READ_CENTER : c->align == CSS_END || c->align == (rtl ? CSS_LEFT : CSS_RIGHT) ? READ_END : READ_START;
  AzaStr middle = make_attribute(b, n, A_VALIGN);
  CssWord high = word(d, CSS_VERTICAL);
  if (high == CSS_TOP || high == CSS_BASELINE || make_same_word(middle, "top") || make_same_word(middle, "baseline")) cell.middle = 0;
  if (high == CSS_BOTTOM || (high == CSS_NONE && make_same_word(middle, "bottom"))) cell.middle = 2;
  if (high == CSS_MIDDLE) cell.middle = 1;
  for (int32_t k = 0; k < 4; k++) if (make_points_or(b, d->is[CSS_BORDER_TOP + side(b, k)], c->text.size, 0, 0) > 0) cell.edges |= (uint8_t)(1 << k);
  t->told |= cell.edges != 0;
  c->left = t->left;
  c->right = t->right;
  c->first = 0;
  b->cell = (int32_t)b->cells.count;
  AZA_PUSH(&b->cells, cell);
}

void make_end_cell(Maker *b, int32_t paragraph) {
  make_finish(b);
  if (b->cell < 0) return;
  b->cells.items[b->cell].paragraphs.to = (int32_t)b->paragraphs.count;
  if ((int32_t)b->paragraphs.count - paragraph > 4) b->t.long_cells = true;
  b->cell = -1;
}

void make_end_table(Maker *b) {
  Table *t = &b->t;
  if (!t->on) return;
  make_end_group(b);
  int32_t to = (int32_t)b->paragraphs.count;
  bool grounds = false;
  for (size_t k = (size_t)t->cells; k < b->cells.count && !grounds; k++) grounds = b->cells.items[k].ground || b->cells.items[k].edges;
  bool real = t->any && !t->broken && !t->plain && to > t->paragraphs && (t->columns > 1 || t->edges || grounds) && (t->told || grounds || !(t->long_cells || t->headed));
  if (!real) { forget_table(b); return; }
  for (int32_t k = t->paragraphs; k < to; k++) {
    ReadParagraph *p = &b->paragraphs.items[k];
    p->left = read_most(0, p->left - t->left);
    p->right = read_most(0, p->right - t->right);
  }
  for (size_t k = (size_t)t->frames; k < b->boxes.count; k++) {
    ReadFrame *f = &b->boxes.items[k];
    if (f->paragraphs.from < t->paragraphs) continue;
    f->left = read_most(0, f->left - t->left);
    f->right = read_most(0, f->right - t->right);
  }
  AZA_PUSH(&b->tables, ((ReadTable){.cells = {t->cells, (int32_t)b->cells.count}, .rows = t->rows, .columns = t->columns, .head_rows = t->head_rows < t->rows ? t->head_rows : 0,
                                    .left = t->left, .right = t->right, .wide = t->wide, .edges = t->edges, .collapsed = t->collapsed, .paragraphs = {t->paragraphs, to}}));
  t->on = false;
}
