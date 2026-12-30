// What a book's reading comes to, as the lines the engine before this one wrote of the same books: tests/vectors/book.txt.
#pragma once
#include <stdio.h>
#include <stdlib.h>

#include "../book/cfi.h"
#include "../book/css.h"
#include "../book/epub.h"

static const uint64_t FNV = 0xcbf29ce484222325;
static uint64_t fnv(uint64_t h, AzaStr s) {
  for (size_t k = 0; k < s.length; k++) h = (h ^ (uint8_t)s.at[k]) * 0x100000001b3;
  return h;
}

// What the engine before this one called it, where it knew less: nothing for what it had no word for.
static const char *old_word(int32_t property, CssWord word) {
  switch (word) {
    case CSS_NONE: case CSS_OVER: return "none";
    case CSS_BLOCK: case CSS_FLEX: case CSS_TABLE: case CSS_TABLE_ROW: case CSS_TABLE_CELL: case CSS_TABLE_PART: case CSS_TABLE_CAPTION: return "block";
    case CSS_INLINE: case CSS_INLINE_BLOCK: case CSS_RUBY: case CSS_RUBY_TEXT: return "inline";
    case CSS_LIST_ITEM: return "listItem";
    case CSS_HIDDEN: return "hidden";
    case CSS_SHOWN: return "shown";
    case CSS_NORMAL: case CSS_LOWERCASE: case CSS_CAPITALIZE: case CSS_NOWRAP: return "normal";
    case CSS_BOLD: return "bold";
    case CSS_ITALIC: return "italic";
    case CSS_SMALL_CAPS: case CSS_ALL_SMALL_CAPS: return "smallCaps";
    case CSS_UPPERCASE: return "uppercase";
    case CSS_UNDERLINE: return "underline";
    case CSS_STRIKE: return "strike";
    case CSS_BOTH: return "both";
    case CSS_SMALLER: return "smaller";
    case CSS_LARGER: return "larger";
    case CSS_RAISED: return "raised";
    case CSS_LOWERED: return "lowered";
    case CSS_BASELINE: return "baseline";
    case CSS_LEFT: case CSS_START: return "start";
    case CSS_RIGHT: case CSS_END: return "right";
    case CSS_CENTER: return "center";
    case CSS_JUSTIFY: return "justify";
    case CSS_PRE: case CSS_PRE_LINE: return "pre";
    case CSS_ROMAN: case CSS_UPPER_ROMAN: return "roman";
    case CSS_ALPHA: case CSS_UPPER_ALPHA: return "alpha";
    case CSS_DECIMAL: return "decimal";
    case CSS_BULLET: case CSS_CIRCLE: case CSS_SQUARE: return "bullet";
    case CSS_RTL: return "rtl";
    case CSS_LTR: return "ltr";
    case CSS_XX_SMALL: return "xxSmall";
    case CSS_X_SMALL: return "xSmall";
    case CSS_SMALL: return "small";
    case CSS_MEDIUM: return "medium";
    case CSS_LARGE: return "large";
    case CSS_X_LARGE: return "xLarge";
    case CSS_XX_LARGE: return "xxLarge";
    case CSS_XXX_LARGE: return "xxxLarge";
    default: (void)property; return NULL;
  }
}

static void add_declared(AzaBuf *out, const ReadSheet *sheet, int32_t n, const CssDeclared *d) {
  aza_add_format(out, "%d", n);
  for (int32_t p = CSS_DISPLAY; p <= CSS_PADDING_LEFT; p++) {
    CssValue v = d->is[p];
    if (v.kind == CSS_WORD) {
      const char *word = old_word(p, v.word);
      if (word) aza_add_format(out, " %d=%s", p, word);
    } else if (v.kind == CSS_LENGTH && p != CSS_VERTICAL) {
      uint32_t bits;
      memcpy(&bits, &v.number, 4);
      aza_add_format(out, " %d=L%08x:%d", p, v.number == 0 ? 0 : bits, v.number == 0 ? 0 : (int)v.unit);
    } else if (v.kind == CSS_FAMILIES) {
      const AzaStr *names;
      int32_t count = css_families(sheet, v.list, &names);
      aza_add_format(out, " %d=", p);
      for (int32_t k = 0; k < count; k++) aza_add_format(out, "%s%.*s", k ? "," : "", AZA_ARG(names[k]));
    }
  }
  aza_add_byte(out, '\n');
}

// The sheets a chapter links to, and its own after them. `imports`: with what they import.
static ReadSheet *sheet_of(const ReadEpub *book, const ReadMarkup *m, AzaStr folder, bool imports) {
  AzaArena arena = {0};
  ReadSheet *sheet = read_sheet_new(book->names);
  int32_t head = read_first(m, 0, "head");
  for (int32_t n = head < 0 ? -1 : read_child(m, head, "link"); n >= 0; n = read_after(m, head, n, "link")) {
    AzaStr path, fragment, href = read_attribute(m, n, "href");
    if (aza_find(read_attribute(m, n, "rel"), AZA_STR("tylesheet")) < 0 || !href.at) continue;
    read_resolve(&arena, href, folder, &path, &fragment);
    AzaBuf css = {0}, text = {0};
    if (imports) read_epub_sheet(book, path, sheet);
    else if (read_epub_file(book, path, SIZE_MAX, &css)) read_utf8(&text, aza_all(&css)), read_sheet_add(sheet, aza_all(&text), read_folder(path));
    aza_free(&css), aza_free(&text);
  }
  for (int32_t n = read_first(m, 0, "style"); n >= 0; n = read_after(m, 0, n, "style")) {
    AzaBuf css = {0};
    for (int32_t k = m->nodes[n].first; k >= 0; k = m->nodes[k].next) read_add_utf16(&css, m->units + m->nodes[k].start, read_is_element(m, k) ? 0 : (size_t)m->nodes[k].count);
    read_sheet_add(sheet, aza_all(&css), folder);
    aza_free(&css);
  }
  aza_arena_free(&arena);
  return sheet;
}

static void add_place(AzaBuf *out, ReadPosition p) {
  if (p.how == READ_IN_TEXT) aza_add_format(out, " t%d,%d", p.node, p.at);
  else aza_add_format(out, " %c%d", p.how == READ_BEFORE ? 'b' : 'e', p.node);
}

static AzaBuf replaced(AzaStr s, AzaStr what, AzaStr with) {
  AzaBuf out = {0};
  for (ptrdiff_t at; (at = aza_find(s, what)) >= 0; s = aza_from(s, (size_t)at + what.length)) aza_add(&out, aza_upto(s, (size_t)at)), aza_add(&out, with);
  aza_add(&out, s);
  return out;
}

// Into, before and at the end of nodes all over, ranges between them, and back.
static uint64_t places(const ReadMarkup *m, int32_t part, FILE *say) {
  uint64_t h = FNV;
  AzaArena arena = {0};
  ReadPosition last = {0};
  bool any = false;
  for (int32_t n = 0; n < m->count; n += 1 + m->count / 512) {
    for (int32_t turn = 0; turn < (read_is_element(m, n) ? 2 : 1); turn++) {
      ReadPosition at = read_is_element(m, n) ? (ReadPosition){turn ? READ_AT_END : READ_BEFORE, n, 0} : (ReadPosition){READ_IN_TEXT, n, m->nodes[n].count / 2};
      AzaBuf point = {0}, range = {0}, cut = {0}, line = {0};
      read_cfi_point(&point, part, at, m);
      if (any) read_cfi_range(&range, part, last, at, m);
      aza_add(&line, aza_all(&point)), aza_add_byte(&line, ' '), aza_add(&line, aza_all(&range)), aza_add_format(&line, " %d", read_cfi_part(aza_all(&point)));
      aza_add(&cut, aza_upto(aza_all(&point), point.length - 3)), aza_add_byte(&cut, ')');
      AzaBuf far = replaced(aza_all(&point), AZA_STR("/1:"), AZA_STR("/9:")), other = replaced(aza_all(&point), AZA_STR("/4/"), AZA_STR("/6/"));
      const AzaBuf *all[] = {&point, &range, &cut, &far, &other};
      for (int32_t k = 0; k < 5; k++) {
        ReadCfi c;
        if (!read_cfi(&arena, aza_all(all[k]), &c)) { aza_add_text(&line, " nil"); continue; }
        aza_add_format(&line, " %d", c.part);
        add_place(&line, read_cfi_resolve(c.start, c.start_count, m));
        add_place(&line, read_cfi_resolve(c.end, c.end_count, m));
      }
      aza_add_byte(&line, '\n');
      h = fnv(h, aza_all(&line));
      if (say) fwrite(line.at, 1, line.length, say);
      last = at, any = true;
      aza_free(&point), aza_free(&range), aza_free(&cut), aza_free(&line), aza_free(&far), aza_free(&other);
    }
  }
  aza_arena_free(&arena);
  return h;
}

static uint64_t styles(const ReadEpub *book, const ReadMarkup *m, AzaStr path, FILE *say) {
  uint64_t h = FNV;
  AzaBuf line = {0};
  ReadSheet *sheet = sheet_of(book, m, read_folder(path), false);
  CssMemory *memory = css_memory_new(sheet, m);
  for (int32_t n = 0; n < m->count; n++) {
    if (!read_is_element(m, n)) continue;
    aza_clear(&line);
    add_declared(&line, sheet, n, css_declared(memory, n));
    h = fnv(h, aza_all(&line));
    if (say) fwrite(line.at, 1, line.length, say);
  }
  const CssFace *faces;
  for (int32_t k = 0, count = css_faces(sheet, &faces); k < count; k++) {
    aza_clear(&line);
    aza_add_format(&line, "%.*s|%s|%s|%.*s\n", AZA_ARG(faces[k].family), faces[k].bold ? "true" : "false", faces[k].italic ? "true" : "false", AZA_ARG(faces[k].path));
    h = fnv(h, aza_all(&line));
  }
  css_memory_free(memory);
  aza_snap_drop(sheet);
  aza_free(&line);
  return h;
}

static int by_path(const void *a, const void *b) { return aza_compare(((const ReadZipEntry *)a)->path, ((const ReadZipEntry *)b)->path); }
#define SAID(b) ((b) ? "true" : "false")

// `say`: each element's styles (2) or each place (1) too, as they go into the hashes.
static void add_book(AzaBuf *out, const char *path, AzaStr name, int say) {
  aza_add_format(out, "B %.*s\n", AZA_ARG(name));
  AzaBuf data = {0};
  const ReadZip *zip = read_zip_open(path, NULL);
  if (zip) {
    const ReadZipEntry *entries;
    int32_t count = read_zip_entries(zip, &entries);
    ReadZipEntry *sorted = AZA_ARRAY(ReadZipEntry, (size_t)count);
    memcpy(sorted, entries, (size_t)count * sizeof *sorted);
    qsort(sorted, (size_t)count, sizeof *sorted, by_path);
    aza_add_format(out, "Z %d %s\n", count, SAID(read_zip_salvaged(zip)));
    for (int32_t k = 0; k < count; k++) {
      aza_clear(&data);
      if (read_zip_file(zip, sorted[k].path, SIZE_MAX, &data, NULL)) aza_add_format(out, "E %.*s %zu %llx\n", AZA_ARG(sorted[k].path), data.length, fnv(FNV, aza_all(&data)));
      else aza_add_format(out, "E %.*s bad\n", AZA_ARG(sorted[k].path));
    }
    free(sorted);
  } else {
    aza_add_text(out, "Z none\n");
  }
  aza_snap_drop(zip);
  AzaError error = {0};
  const ReadEpub *e = read_epub(path, &error);
  if (!e) { aza_add_text(out, error.problem == AZA_REFUSED ? "X protected\n" : "X\n"); aza_free(&data); return; }
  aza_add_format(out, "T %.*s|%.*s|%.*s|%.*s|%s|%d|%d|%s\n", AZA_ARG(e->title), AZA_ARG(e->language), AZA_ARG(e->identifier), AZA_ARG(e->cover), SAID(e->right_to_left), e->first,
      e->last, SAID(e->incomplete));
  for (int32_t k = 0; k < e->author_count; k++) aza_add_format(out, "A %.*s\n", AZA_ARG(e->authors[k]));
  for (int32_t k = 0; k < e->part_count; k++) {
    const ReadPart *p = &e->parts[k];
    uint64_t start;
    memcpy(&start, &e->starts[k], 8);
    aza_add_format(out, "P %.*s|%.*s|%s|%llu|%llx|%d\n", AZA_ARG(p->path), AZA_ARG(p->type), SAID(p->linear), p->size, start, read_epub_entry(e, k));
  }
  for (int32_t k = 0; k < e->content_count; k++) {
    const ReadEntry *c = &e->contents[k];
    aza_add_format(out, "C %d|%d|%.*s|%.*s|%.*s\n", c->level, c->part, AZA_ARG(c->title), AZA_ARG(c->path), AZA_ARG(c->fragment));
  }
  const ReadZipEntry *entries;
  int32_t count = read_zip_entries(e->zip, &entries);
  ReadZipEntry *sorted = AZA_ARRAY(ReadZipEntry, (size_t)count);
  memcpy(sorted, entries, (size_t)count * sizeof *sorted);
  qsort(sorted, (size_t)count, sizeof *sorted, by_path);
  for (int32_t k = 0; k < count; k++) {
    aza_clear(&data);
    AzaStr type = read_epub_type(e, sorted[k].path);
    if (type.length && aza_ends(sorted[k].path, AZA_STR("tf")) && read_epub_file(e, sorted[k].path, SIZE_MAX, &data)) aza_add_format(out, "F %.*s|%.*s|%llx\n",
        AZA_ARG(sorted[k].path), AZA_ARG(type), fnv(FNV, aza_all(&data)));
  }
  free(sorted);
  for (int32_t k = 0; k < e->part_count; k++) {
    const ReadMarkup *m = read_epub_markup(e, k);
    if (!m) { aza_add_format(out, "S %d none\n", k); continue; }
    aza_add_format(out, "S %d %d %llx\n", k, m->count, styles(e, m, e->parts[k].path, say == 2 ? stdout : NULL));
    aza_add_format(out, "I %d %llx\n", k, places(m, k, say == 1 ? stdout : NULL));
    aza_snap_drop(m);
  }
  aza_free(&data);
  aza_snap_drop(e);
}
