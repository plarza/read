// Lines made ready to draw: every glyph's place, and where each character starts. A line of plain words is put together from its words' glyphs; anything else is
// shaped once, as it stands. Made when somebody looks, thirty-two together, in one piece of memory.
#include "set_inside.h"

#include <stdlib.h>

#include <CoreText/CoreText.h>

typedef struct {
  const ReadSetting *s;
  const ReadChapter *c;
  const ReadLine *line;
  const ReadParagraph *p;
  const SetFit *fit;
  AzaArena *arena, scratch;                                     // what is kept, and what isn't
  AZA_LIST(SetInk) inks;
  AZA_LIST(SetStretch) stretches;
  AZA_LIST(SetRule) rules;
  AZA_LIST(SetPicture) pictures;
  AZA_LIST(ReadGlyph) glyphs;                                   // of the ink that is being put together
  float *carets;
  float natural, scale;                                         // how long it is before the scale and the stretch
} Maker;

// ---- ink

static void add_ink(Maker *m, int32_t font, int32_t style, float up, bool turned, const ReadGlyph *glyphs, int32_t count) {
  if (count <= 0) return;
  ReadGlyph *kept = AZA_PUTS(m->arena, ReadGlyph, count);
  memcpy(kept, glyphs, (size_t)count * sizeof *kept);
  AZA_PUSH(&m->inks, ((SetInk){read_font_ref(m->s->type, m->scale == 1 ? font : read_font_sized(m->s->type, font, m->scale)), kept, count, style, up, turned}));
}

typedef struct { int32_t font, style; } Pen;

static void flush(Maker *m, Pen *pen) {
  if (m->glyphs.count) add_ink(m, pen->font, pen->style, m->c->styles[pen->style].shift, false, m->glyphs.items, (int32_t)m->glyphs.count);
  m->glyphs.count = 0;
}

static void use(Maker *m, Pen *pen, int32_t font, int32_t style) {
  if (pen->font == font && pen->style == style) return;
  flush(m, pen);
  *pen = (Pen){font, style};
}

// A mark by itself, such as the hyphen a line ends in: its glyph and how wide it is. False: the font hasn't got it.
static bool one_glyph(const void *font, uint16_t unit, ReadGlyph *out, float *wide) {
  CGGlyph g = 0;
  if (!CTFontGetGlyphsForCharacters(font, &unit, &g, 1) || !g) return false;
  *out = (ReadGlyph){.glyph = g};
  *wide = (float)CTFontGetAdvancesForGlyphs(font, kCTFontOrientationHorizontal, &g, NULL, 1);
  return true;
}

// Under and through a stretch of text, and behind it.
static void rules(Maker *m, int32_t style, int32_t font, float from, float to) {
  const ReadTextStyle *t = &m->c->styles[style];
  if ((!t->underline && !t->strike && !t->ground) || to <= from) return;
  ReadMetrics own = read_metrics(m->s->type, font);
  float ascent = own.ascent, descent = own.descent;
  if (m->s->geometry.vertical) ascent = descent = (ascent + descent) / 2;
  if (t->ground) AZA_PUSH(&m->rules, ((SetRule){{from, -ascent - t->shift, to - from, ascent + descent}, style, true}));
  // Where lines run down, it is to the right of them, where a reader of Japanese looks for it.
  if (t->underline) AZA_PUSH(&m->rules, ((SetRule){{from, (m->s->geometry.vertical ? -ascent - 1 : descent * .6f - .5f) - t->shift, to - from, 1}, style, false}));
  if (t->strike) AZA_PUSH(&m->rules, ((SetRule){{from, (m->s->geometry.vertical ? 0 : -ascent * .32f) - 1 - t->shift, to - from, 1}, style, false}));
}

// ---- a line of plain words

// Whether a break after `at` units goes through a glyph several characters share, as in ffi: none begins there.
static bool through(ReadType *t, const ReadWord *w, int32_t length, int32_t at) {
  if (at <= 0 || at >= length) return false;
  const ReadGlyphRun *runs;
  const ReadGlyph *glyphs;
  int32_t count = read_word_runs(t, w, &runs, &glyphs);
  float x = read_word_carets(t, w)[at];
  for (int32_t r = 0; r < count; r++) for (int32_t i = runs[r].start; i < runs[r].start + runs[r].count; i++) if (fabsf(glyphs[i].x - x) < .25f) return false;
  return true;
}

static bool words(Maker *m) {
  const ReadPieces *all = m->s->pieces;
  const ReadLine *line = m->line;
  bool back = m->p->right_to_left;
  if (!all || line->end <= line->start) return false;
  ReadSpan span = all->paragraphs[line->paragraph - m->s->paragraphs.from];
  if (span.to <= span.from) return false;
  ReadType *t = m->s->type;
  int32_t k, start = line->start, n = line->end - line->start;
  bool bullet = m->p->marker && start == m->p->span.from;
  if (bullet) start = all->pieces[span.from].start;
  if (start >= line->end) return false;
  READ_PARTITION(k, read_span_length(span), i, all->pieces[span.from + i].start <= start);
  int32_t first = span.from + (k ? k - 1 : 0), last = first;
  for (int32_t q = first; q < span.to && all->pieces[q].start < line->end; last = q++) {
    const ReadPiece *piece = &all->pieces[q];
    const ReadWord *w = read_word(t, piece->word);
    if (piece->length && w->way != (back ? 1 : 0)) return false;
    int32_t a = start > piece->start ? start - piece->start : 0, z = line->end - piece->start < piece->length ? line->end - piece->start : piece->length;
    if (piece->length == 0 || (a == 0 && z == piece->length)) continue;
    if (back || through(t, w, piece->length, a) || through(t, w, piece->length, z)) return false;
  }
  float each = m->fit->each, x = 0;
  // Counted from the side reading starts on; from the right it is turned round at the end.
  float *carets = m->carets;
  if (bullet) {
    ReadSpan mark = {line->start, line->start};
    while (mark.to < start && m->c->units[mark.to] != 0x09) mark.to++;
    const ReadShaped *s = read_shape(t, m->c, mark, back, false, 0, 0, NULL, &m->scratch);
    float left = back ? m->natural - s->width : 0;
    for (int32_t r = 0; r < s->run_count; r++) {
      const ReadShapedRun *run = &s->runs[r];
      for (int32_t i = 0; i < run->count; i++) run->glyphs[i].x += left;
      add_ink(m, run->font, run->style, 0, false, run->glyphs, run->count);
    }
    int32_t units = read_span_length(mark);
    for (int32_t i = 0; i < start - line->start; i++) carets[i] = i < units ? s->width * (float)i / (float)units : s->width;
    x = set_tab_of(m->p, s->width);
  }
  Pen pen = {-1, 0};
  int32_t styled = read_chapter_styled(m->c, start), under = -1, under_font = -1;
  float from = 0, trailing = 0;
  for (int32_t q = first; q <= last; q++) {
    const ReadPiece *piece = &all->pieces[q];
    const ReadWord *w = read_word(t, piece->word);
    while (styled + 1 < m->c->styled_count && m->c->styled[styled + 1].at <= piece->start) styled++;
    int32_t style = m->c->styled[styled].style, a = start > piece->start ? start - piece->start : 0, z = line->end - piece->start < piece->length ? line->end - piece->start : piece->length;
    const ReadTextStyle *look = &m->c->styles[style];
    if (style != under) {
      if (under >= 0) rules(m, under, under_font, from, x - trailing);
      under = look->underline || look->strike || look->ground ? style : -1;
      under_font = piece->font;
      from = x;
    }
    float begins = 0, ends = 0;
    if (piece->length) {
      const float *own = read_word_carets(t, w);
      begins = a < piece->length ? own[a] : w->width;
      ends = z < piece->length ? own[z] : w->width;
      for (int32_t i = a; i < z; i++) carets[piece->start + i - line->start] = x + own[i] - begins;
      const ReadGlyphRun *runs;
      const ReadGlyph *glyphs;
      int32_t count = read_word_runs(t, w, &runs, &glyphs);
      float left = back ? m->natural - x - w->width : x - begins;
      for (int32_t r = 0; r < count; r++) {
        use(m, &pen, runs[r].font, style);
        for (int32_t i = runs[r].start; i < runs[r].start + runs[r].count; i++) {
          ReadGlyph g = glyphs[i];
          if ((a > 0 && g.x < begins - .01f) || (z < piece->length && g.x >= ends - .01f)) continue;   // a mark may reach out past a whole word's edge
          g.x += left;
          AZA_PUSH(&m->glyphs, g);
        }
      }
    }
    x += ends - begins;
    trailing = 0;
    if (piece->spaces) {
      float space = read_metrics(t, piece->font).space;
      for (int32_t i = 0; i < piece->spaces; i++) {
        int32_t at = piece->start + piece->length + i;
        if (at >= line->end) break;
        // Some letters stand nearer to a space of their own font, or further from it.
        float wide = space + each + (i == 0 ? w->after : 0) + (i == piece->spaces - 1 && q < last && piece[1].font == piece->font ? read_word(t, all->pieces[q + 1].word)->before : 0);
        carets[at - line->start] = x;
        x += wide;
        trailing += wide;
      }
    }
  }
  carets[n] = x;
  if (under >= 0) rules(m, under, under_font, from, x);
  if (line->hyphen) {
    const ReadPiece *piece = &all->pieces[last];
    ReadGlyph g;
    float wide;
    use(m, &pen, piece->font, m->c->styled[styled].style);
    if (one_glyph(read_font_ref(t, piece->font), 0x2010, &g, &wide) || one_glyph(read_font_ref(t, piece->font), 0x2D, &g, &wide)) {
      g.x = back ? m->natural - x - wide : x;
      AZA_PUSH(&m->glyphs, g);
    }
  }
  flush(m, &pen);
  if (back) {
    for (int32_t i = 0; i <= n; i++) carets[i] = m->natural - carets[i];
    for (size_t i = 0; i < m->rules.count; i++) m->rules.items[i].box.x = m->natural - m->rules.items[i].box.x - m->rules.items[i].box.w;
  }
  AZA_PUSH(&m->stretches, ((SetStretch){{line->start, line->end}, back ? m->natural - x : 0, back ? m->natural : x, back}));
  return true;
}

// ---- any other

// How far above and below the line a character reaches.
static void tall_at(Maker *m, const ReadShaped *made, int32_t at, float *ascent, float *descent) {
  *ascent = *descent = 0;
  for (int32_t r = 0; r < made->run_count; r++) if (read_span_has(made->runs[r].span, at)) set_tall(m->s->type, m->c, &made->runs[r], m->s->geometry.vertical, ascent, descent);
}

// The marks beside some of its characters, small, over the middle of each.
static void beside(Maker *m, const ReadShaped *made, const float *wide, const float *left, int32_t n) {
  ReadType *t = m->s->type;
  const uint16_t *units = m->c->units + m->line->start;
  for (int32_t i = 0; i < n; i++) {
    int32_t style = m->c->styled[read_chapter_styled(m->c, m->line->start + i)].style;
    const ReadTextStyle *own = &m->c->styles[style];
    uint16_t u = units[i];
    if (!own->emphasis || u <= 0x20 || (u >= 0x3000 && u <= 0x3002) || (u >= 0x300C && u <= 0x300F) || (u >= 0xDC00 && u <= 0xDFFF)) continue;
    int32_t base = read_font(t, m->c, style), font = read_font_sized(t, base, SET_READING);
    uint16_t mark = own->emphasis == 2 ? 0xFE45 : 0x2022;
    const ReadShaped *s = read_shape_text(t, &mark, 1, font, m->s->geometry.vertical, &m->scratch);
    float ascent, descent;
    tall_at(m, made, m->line->start + i, &ascent, &descent);
    float up = ascent + own->size * (m->s->geometry.vertical ? .25f : .06f);
    for (int32_t r = 0; r < s->run_count; r++) {
      const ReadShapedRun *run = &s->runs[r];
      float x = left[i] + (wide[i] - s->width) / 2;
      for (int32_t g = 0; g < run->count; g++) {
        if (m->s->geometry.vertical && !run->turned) run->glyphs[g].y -= x; else run->glyphs[g].x += x;
      }
      add_ink(m, run->font, style, up, run->turned, run->glyphs, run->count);
    }
  }
}

static void readings(Maker *m, const ReadShaped *made, const float *wide, const float *left) {
  const ReadChapter *c = m->c;
  ReadType *t = m->s->type;
  bool vertical = m->s->geometry.vertical;
  int32_t k;
  READ_PARTITION(k, c->ruby_count, i, c->rubies[i].base.from < m->line->start);
  for (; k < c->ruby_count && c->rubies[k].base.from < m->line->end; k++) {
    const ReadRuby *ruby = &c->rubies[k];
    int32_t style = c->styled[read_chapter_styled(c, ruby->base.from)].style, base = read_font(t, c, style), to = ruby->base.to < m->line->end ? ruby->base.to : m->line->end;
    float from = INFINITY, end = -INFINITY;
    for (int32_t i = ruby->base.from; i < to; i++) {
      from = read_least(from, left[i - m->line->start]);
      end = read_most(end, left[i - m->line->start] + wide[i - m->line->start]);
    }
    int32_t n = read_span_length(ruby->text), font = read_font_sized(t, base, SET_READING);
    if (n <= 0 || end < from) continue;
    const ReadShaped *s = read_shape_text(t, c->readings + ruby->text.from, n, font, vertical, &m->scratch);
    float ascent, descent, size = c->styles[style].size * SET_READING;
    tall_at(m, made, ruby->base.from, &ascent, &descent);
    // A short one is spread over what it stands on: once between its characters, half of that before and after them.
    float more = read_most(0, end - from - s->width) / (float)n, x = from + (more > 0 ? more / 2 : (end - from - s->width) / 2), up;
    if (vertical) up = (ascent + size / 2) * (ruby->under ? -1 : 1);
    else up = ruby->under ? -descent - size * SET_SQUARE : ascent + size * (1 - SET_SQUARE);
    for (int32_t r = 0; r < s->run_count; r++) {
      const ReadShapedRun *run = &s->runs[r];
      for (int32_t g = 0; g < run->count; g++) {
        float by = x + more * (float)run->units[g];
        if (vertical && !run->turned) run->glyphs[g].y -= by; else run->glyphs[g].x += by;
      }
      add_ink(m, run->font, style, up, run->turned, run->glyphs, run->count);
    }
  }
}

// After a line break of the book's own a line begins as a paragraph does.
static bool forced_before(const uint16_t *first) { return first[-1] == 0x2028 || first[-1] == 0x0A; }

static void shape(Maker *m) {
  const ReadChapter *c = m->c;
  const ReadLine *line = m->line;
  const ReadSetting *s = m->s;
  ReadType *t = s->type;
  ReadSpan span = {line->start, line->end};
  int32_t n = read_span_length(span), picture, pictures;
  bool vertical = s->geometry.vertical;
  if (n <= 0) return;
  SetBreaker b = {.type = t, .chapter = c, .vertical = vertical, .high = s->high};
  int32_t text = span.from;
  float tab = 0, *across;
  if (m->p->marker && span.from == m->p->span.from) tab = set_tab(&b, m->p, &text);
  float scale = m->scale;
  const float *room = set_rooms(&b, m->p, s->widths ? s->widths[line->paragraph] : s->along, span, &m->scratch, &picture, &pictures, &across);
  const ReadShaped *made = read_shape(t, c, span, m->p->right_to_left, vertical, tab, 0, room, &m->scratch);
  const float *wide = set_unit_widths(t, c, made, span, vertical, &m->scratch, NULL);
  // What each character is given: around it for a reading that is wider, after it by the line.
  float *before = AZA_PUTS(&m->scratch, float, n), *after = AZA_PUTS(&m->scratch, float, n), *left = AZA_PUTS(&m->scratch, float, n), *moved = AZA_PUTS(&m->scratch, float, n), *full = AZA_PUTS(&m->scratch, float, n);
  float length = 0, gaps = 0, each = m->fit->each;
  for (int32_t r = 0; r < made->run_count; r++) {
    const ReadShapedRun *run = &made->runs[r];
    for (int32_t i = run->span.from - span.from; i < run->span.to - span.from; i++) {
      bool end = i + 1 == run->span.to - span.from;
      float plain = read_most(0, run->right_to_left ? made->carets[i] - (end ? run->from : made->carets[i + 1]) : (end ? run->to : made->carets[i + 1]) - made->carets[i]);
      before[i] = after[i] = read_most(0, wide[i] - plain) / 2;
      full[i] = wide[i];
      length += wide[i];
    }
  }
  const uint16_t *units = c->units + span.from;
  float hyphen = line->hyphen ? read_metrics(t, made->run_count ? made->runs[made->run_count - 1].font : read_font(t, c, m->p->style)).hyphen : 0;
  // The empty half of a bracket that begins a line stands before its edge.
  float lead = line->start > m->p->span.from && !forced_before(units) ? set_blank_before(units[0]) * wide[0] : 0;
  length -= lead;
  if (each != 0) {
    for (int32_t i = text - span.from; i + 1 < n; i++) gaps += set_gap(units[i], units[i + 1]);
    // It may have come out a hair's breadth longer or shorter than its characters were in the whole paragraph.
    if (gaps > 0) each = (line->width / scale / m->fit->stretch - length - hyphen) / gaps;
    for (int32_t i = text - span.from; i + 1 < n; i++) {
      float more = each * set_gap(units[i], units[i + 1]);
      after[i] += more;
      full[i] += more;
    }
  }
  // From left to right as it is seen, everything moves by what stands before it.
  float by = line->hyphen && m->p->right_to_left ? hyphen : -lead;
  for (int32_t r = 0; r < made->run_count; r++) {
    const ReadShapedRun *run = &made->runs[r];
    int32_t from = run->span.from - span.from, to = run->span.to - span.from;
    float begins = by + run->from;
    for (int32_t k = 0; k < to - from; k++) {
      int32_t i = run->right_to_left ? to - 1 - k : from + k;
      float x = run->right_to_left ? (i + 1 < to ? made->carets[i + 1] : run->from) : made->carets[i];
      left[i] = x + by;
      moved[i] = by + (run->right_to_left ? after[i] : before[i]);
      by += before[i] + after[i];
      m->carets[i] = run->right_to_left ? left[i] + full[i] : left[i];
    }
    for (int32_t g = 0; g < run->count; g++) {
      int32_t i = run->units[g];
      if (i < 0 || i >= n) continue;
      if (vertical && !run->turned) run->glyphs[g].y -= moved[i]; else run->glyphs[g].x += moved[i];
    }
    int32_t style = run->style;
    float ends = by + run->to;
    if (units[from] != 0xFFFC) add_ink(m, run->font, style, c->styles[style].shift, run->turned, run->glyphs, run->count);
    rules(m, style, run->font, begins, ends);
    AZA_PUSH(&m->stretches, ((SetStretch){run->span, begins, ends, run->right_to_left}));
  }
  m->carets[n] = made->run_count == 0 ? 0 : m->p->right_to_left ? left[n - 1] : left[n - 1] + full[n - 1];
  if (c->ruby_count) readings(m, made, full, left);
  if (s->marked) beside(m, made, full, left, n);
  for (int32_t k = 0; k < pictures; k++) {
    int32_t i = c->picture_at[picture + k] - span.from;
    ReadBox box = {left[i], vertical ? -across[k] / 2 : -across[k], room[k], across[k]};
    AZA_PUSH(&m->pictures, ((SetPicture){picture + k, box}));
  }
  if (line->hyphen && made->run_count) {
    const ReadShapedRun *run = &made->runs[m->p->right_to_left ? 0 : made->run_count - 1];
    int32_t style = c->styled[read_chapter_styled(c, line->end - 1)].style;
    ReadGlyph g;
    float broad;
    if (one_glyph(read_font_ref(t, run->font), 0x2010, &g, &broad) || one_glyph(read_font_ref(t, run->font), 0x2D, &g, &broad)) {
      g.x = m->p->right_to_left ? 0 : by + run->to;
      if (!vertical || run->turned) add_ink(m, run->font, style, 0, run->turned, &g, 1);
    }
  }
}

// ---- thirty-two of them

#define KEEP(list, type) (m->list.count ? memcpy(AZA_PUTS(m->arena, type, m->list.count), m->list.items, m->list.count * sizeof(type)) : NULL)

// A table made to fit: everything in it so much smaller.
static void shrink(Maker *m, float scale, int32_t n) {
  for (size_t k = 0; k < m->inks.count; k++) {
    SetInk *ink = &m->inks.items[k];
    ReadGlyph *g = (ReadGlyph *)ink->glyphs;
    for (int32_t i = 0; i < ink->count; i++) {
      g[i].x *= scale;
      g[i].y *= scale;
    }
    ink->up *= scale;
  }
  for (int32_t i = 0; i <= n; i++) m->carets[i] *= scale;
  for (size_t k = 0; k < m->stretches.count; k++) {
    m->stretches.items[k].from *= scale;
    m->stretches.items[k].to *= scale;
  }
  for (size_t k = 0; k < m->rules.count; k++) m->rules.items[k].box = (ReadBox){m->rules.items[k].box.x * scale, m->rules.items[k].box.y * scale, m->rules.items[k].box.w * scale, read_most(.5f, m->rules.items[k].box.h * scale)};
  for (size_t k = 0; k < m->pictures.count; k++) m->pictures.items[k].box = (ReadBox){m->pictures.items[k].box.x * scale, m->pictures.items[k].box.y * scale, m->pictures.items[k].box.w * scale, m->pictures.items[k].box.h * scale};
}

const SetMade *set_make(const ReadSetting *s, int32_t group) {
  AzaArena *arena;
  SetMade *made = aza_snap_with_arena(sizeof *made, &arena);
  Maker maker = {.s = s, .c = s->chapter, .arena = arena}, *m = &maker;
  int32_t from = group * SET_TOGETHER, to = from + SET_TOGETHER < s->line_count ? from + SET_TOGETHER : s->line_count;
  for (int32_t k = from; k < to; k++) {
    const ReadLine *line = &s->lines[k];
    int32_t n = line->end - line->start;
    float scale = s->scales ? s->scales[line->paragraph] : 1;
    m->line = line;
    m->p = &s->chapter->paragraphs[line->paragraph];
    m->fit = &s->fits[k];
    m->scale = scale;
    m->natural = line->width / m->fit->stretch / scale;
    m->carets = AZA_PUTS(arena, float, n + 1);
    m->inks.count = m->stretches.count = m->rules.count = m->pictures.count = m->glyphs.count = 0;
    if (!words(m)) {
      m->inks.count = m->stretches.count = m->rules.count = 0;
      shape(m);
    }
    if (scale != 1) shrink(m, scale, n);
    made->lines[k - from] = (SetLine){.inks = KEEP(inks, SetInk), .ink_count = (int32_t)m->inks.count, .stretches = KEEP(stretches, SetStretch), .stretch_count = (int32_t)m->stretches.count,
                                      .rules = KEEP(rules, SetRule), .rule_count = (int32_t)m->rules.count, .pictures = KEEP(pictures, SetPicture), .picture_count = (int32_t)m->pictures.count, .carets = m->carets};
    if (m->scratch.last) aza_arena_free(&m->scratch);
  }
  free(m->inks.items);
  free(m->stretches.items);
  free(m->rules.items);
  free(m->pictures.items);
  free(m->glyphs.items);
  return made;
}
