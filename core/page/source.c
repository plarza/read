// An open EPUB as the reader needs it: any chapter as text for a look. What it reads is kept for the next chapter: sheets, the last few chapters' markup, and the
// type of the last two looks with every word it knows. Any thread.
#include "set_inside.h"

#include <os/lock.h>
#include <stdlib.h>

enum { MARKUPS = 8, TYPES = 2 };

typedef struct { char *path; ReadSheet *sheet; } Named;         // NULL sheet: there is no such file
typedef struct { int32_t part; const ReadMarkup *markup; uint64_t used; } Marked;
typedef struct { ReadLook look; ReadType *type; } Typed;
struct ReadSource {
  const ReadEpub *book;                                         // held
  uint64_t key;
  os_unfair_lock lock;
  AZA_LIST(Named) sheets;                                       // by the files they were read from, one after another: a book's chapters mostly name the same
  Marked markups[MARKUPS];
  uint64_t clock;
  Typed types[TYPES];                                           // the newest first
  ReadSheet *faces;
  bool looked;                                                  // for faces
};

static void end_source(void *snap) {
  ReadSource *s = snap;
  for (size_t k = 0; k < s->sheets.count; k++) {
    free(s->sheets.items[k].path);
    aza_snap_drop(s->sheets.items[k].sheet);
  }
  free(s->sheets.items);
  for (int32_t k = 0; k < MARKUPS; k++) aza_snap_drop(s->markups[k].markup);
  for (int32_t k = 0; k < TYPES; k++) aza_snap_drop(s->types[k].type);
  aza_snap_drop(s->faces);
  aza_snap_drop(s->book);
}

const ReadSource *read_source(const ReadEpub *book, uint64_t key) {
  ReadSource *s = aza_snap_new(sizeof *s, end_source);
  s->book = aza_snap_hold(book);
  s->key = key;
  return s;
}

const ReadEpub *read_source_book(const ReadSource *s) { return s->book; }

static ReadSource *own(const ReadSource *s) { return (ReadSource *)s; }

// ---- type

// Every font the book's sheets bring, found once. Only "Original" needs them.
static ReadSheet *faces(ReadSource *s) {
  os_unfair_lock_lock(&s->lock);
  bool looked = s->looked;
  ReadSheet *known = (ReadSheet *)aza_snap_hold(s->faces);
  os_unfair_lock_unlock(&s->lock);
  if (looked) return known;
  ReadSheet *all = NULL;
  const ReadZipEntry *files;
  int32_t count = read_zip_entries(s->book->zip, &files);
  for (int32_t k = 0; k < count; k++) {
    if (!aza_ends(files[k].path, AZA_STR(".css")) && !aza_same(read_epub_type(s->book, files[k].path), AZA_STR("text/css"))) continue;
    AzaBuf bytes = {0}, css = {0};
    if (read_epub_file(s->book, files[k].path, SIZE_MAX, &bytes) && aza_find(aza_all(&bytes), AZA_STR("@font-face")) >= 0) {
      if (!all) all = read_sheet_new(s->book->names);
      read_utf8(&css, aza_all(&bytes));
      read_sheet_add(all, aza_all(&css), read_folder(files[k].path));
    }
    aza_free(&bytes);
    aza_free(&css);
  }
  os_unfair_lock_lock(&s->lock);
  if (!s->looked) {
    s->faces = (ReadSheet *)aza_snap_hold(all);
    s->looked = true;
  }
  known = (ReadSheet *)aza_snap_hold(s->faces);
  os_unfair_lock_unlock(&s->lock);
  aza_snap_drop(all);
  return known;
}

ReadType *set_type(const ReadSource *source, const ReadLook *look) {
  ReadSource *s = own(source);
  ReadType *found = NULL, *gone = NULL;
  os_unfair_lock_lock(&s->lock);
  for (int32_t k = 0; k < TYPES && !found; k++) if (s->types[k].type && memcmp(&s->types[k].look, look, sizeof *look) == 0) found = (ReadType *)aza_snap_hold(s->types[k].type);
  os_unfair_lock_unlock(&s->lock);
  if (found) return found;
  ReadSheet *own_faces = look->face == FACE_ORIGINAL ? faces(s) : NULL;
  ReadType *made = read_type(s->book, own_faces, look);
  aza_snap_drop(own_faces);
  os_unfair_lock_lock(&s->lock);
  for (int32_t k = 0; k < TYPES && !found; k++) if (s->types[k].type && memcmp(&s->types[k].look, look, sizeof *look) == 0) found = (ReadType *)aza_snap_hold(s->types[k].type);
  if (!found) {
    gone = s->types[TYPES - 1].type;
    memmove(&s->types[1], &s->types[0], (TYPES - 1) * sizeof *s->types);
    s->types[0] = (Typed){*look, made};
    found = (ReadType *)aza_snap_hold(made);
    made = NULL;
  }
  os_unfair_lock_unlock(&s->lock);
  aza_snap_drop(gone);
  aza_snap_drop(made);
  return found;
}

// ---- chapters

// Its markup, held; read once while it is one of the last few.
static const ReadMarkup *markup(ReadSource *s, int32_t part) {
  const ReadMarkup *found = NULL, *gone = NULL;
  os_unfair_lock_lock(&s->lock);
  for (int32_t k = 0; k < MARKUPS && !found; k++) {
    if (!s->markups[k].markup || s->markups[k].part != part) continue;
    found = aza_snap_hold(s->markups[k].markup);
    s->markups[k].used = ++s->clock;
  }
  os_unfair_lock_unlock(&s->lock);
  if (found) return found;
  if (!(found = read_epub_markup(s->book, part))) return NULL;
  os_unfair_lock_lock(&s->lock);
  int32_t oldest = 0;
  for (int32_t k = 0; k < MARKUPS; k++) {
    if (s->markups[k].markup && s->markups[k].part == part) oldest = -1;
    if (oldest < 0) break;
    if (s->markups[k].used < s->markups[oldest].used) oldest = k;
  }
  if (oldest >= 0) {
    gone = s->markups[oldest].markup;
    s->markups[oldest] = (Marked){part, aza_snap_hold(found), ++s->clock};
  }
  os_unfair_lock_unlock(&s->lock);
  aza_snap_drop(gone);
  return found;
}

// The sheets a chapter links to, read one after another as one, and what it says itself after them. Held.
static ReadSheet *sheet(ReadSource *s, const ReadMarkup *m, AzaStr folder) {
  AzaBuf names = {0};
  AzaArena arena = {0};
  AZA_LIST(AzaStr) linked = {0};
  int32_t head = read_first(m, 0, "head");
  for (int32_t n = head < 0 ? -1 : read_first(m, head, "link"); n >= 0; n = read_after(m, head, n, "link")) {
    char kind[64] = {0}, media[64] = {0};
    AzaStr rel = read_attribute(m, n, "rel"), href = read_attribute(m, n, "href"), on = read_attribute(m, n, "media"), path, fragment;
    for (size_t i = 0; i < rel.length && i < sizeof kind - 1; i++) kind[i] = (char)(rel.at[i] >= 'A' && rel.at[i] <= 'Z' ? rel.at[i] | 0x20 : rel.at[i]);
    for (size_t i = 0; i < on.length && i < sizeof media - 1; i++) media[i] = (char)(on.at[i] >= 'A' && on.at[i] <= 'Z' ? on.at[i] | 0x20 : on.at[i]);
    if (!strstr(kind, "stylesheet") || strstr(kind, "alternate") || !href.length || strcmp(media, "print") == 0) continue;
    read_resolve(&arena, href, folder, &path, &fragment);
    aza_add(&names, path);
    aza_add_byte(&names, '\n');
    AZA_PUSH(&linked, path);
  }
  ReadSheet *all = NULL;
  os_unfair_lock_lock(&s->lock);
  for (size_t k = 0; k < s->sheets.count && !all; k++) if (aza_same(aza_str(s->sheets.items[k].path), aza_all(&names))) all = (ReadSheet *)aza_snap_hold(s->sheets.items[k].sheet);
  os_unfair_lock_unlock(&s->lock);
  if (!all) {
    all = read_sheet_new(s->book->names);
    for (size_t k = 0; k < linked.count; k++) {
      AzaBuf bytes = {0}, css = {0};
      if (read_epub_file(s->book, linked.items[k], SIZE_MAX, &bytes)) {
        read_utf8(&css, aza_all(&bytes));
        read_sheet_add(all, aza_all(&css), read_folder(linked.items[k]));
      }
      aza_free(&bytes);
      aza_free(&css);
    }
    os_unfair_lock_lock(&s->lock);
    bool there = false;
    for (size_t k = 0; k < s->sheets.count; k++) there |= aza_same(aza_str(s->sheets.items[k].path), aza_all(&names));
    if (!there) AZA_PUSH(&s->sheets, ((Named){aza_text(aza_all(&names)), (ReadSheet *)aza_snap_hold(all)}));
    os_unfair_lock_unlock(&s->lock);
  }
  // `<style>` in the body too, which books sometimes have.
  bool copied = false;
  for (int32_t n = read_first(m, 0, "style"); n >= 0; n = read_after(m, 0, n, "style")) {
    if (!copied) {
      ReadSheet *mine = read_sheet_copy(all);
      aza_snap_drop(all);
      all = mine;
      copied = true;
    }
    AzaBuf css = {0};
    for (int32_t k = n + 1, end = read_inside_end(m, n); k < end; k++) if (!read_is_element(m, k)) read_add_utf16(&css, m->units + m->nodes[k].start, (size_t)m->nodes[k].count);
    read_sheet_add(all, aza_all(&css), folder);
    aza_free(&css);
  }
  free(linked.items);
  aza_arena_free(&arena);
  aza_free(&names);
  return all;
}

const ReadChapter *read_source_chapter(const ReadSource *source, int32_t part, const ReadLook *look) {
  ReadSource *s = own(source);
  if (part < 0 || part >= s->book->part_count) return NULL;
  const ReadMarkup *m = markup(s, part);
  if (!m) return NULL;
  ReadSheet *its = sheet(s, m, read_folder(s->book->parts[part].path));
  const ReadChapter *c = read_chapter(s->book, part, m, its, look);
  aza_snap_drop(its);
  aza_snap_drop(m);
  return c;
}

// ---- notes

const ReadLeaf *read_source_note(const ReadSource *s, const ReadChapter *c, int32_t link, const ReadLook *look, float wide) {
  int32_t k;
  READ_PARTITION(k, c->note_count, i, c->notes[i].link < link);
  if (link < 0 || link >= c->link_count || k == c->note_count || c->notes[k].link != link) return NULL;
  const ReadNote *note = &c->notes[k];
  const ReadLink *to = &c->links[link];
  const ReadChapter *in = NULL;
  ReadSpan paragraphs = note->paragraphs;
  if (note->part >= 0) {
    in = aza_snap_hold(c);
  } else {
    in = read_source_chapter(s, to->path.length ? read_epub_part(s->book, to->path) : c->part, look);
    if (!in) return NULL;
    if (!read_chapter_note(in, to->fragment, note->marked ? AZA_NONE : s->book->parts[c->part].path, &paragraphs)) {
      aza_snap_drop(in);
      return NULL;
    }
  }
  if (paragraphs.from < 0 || paragraphs.to > in->paragraph_count || paragraphs.to <= paragraphs.from) {
    aza_snap_drop(in);
    return NULL;
  }
  // From edge to edge: whoever shows it puts room round it. One whose lines run down is as high as it may be wide.
  ReadType *type = set_type(s, look);
  wide = floorf(read_most(look->size * 4, wide));
  ReadGeometry g = {.width = wide, .height = wide, .column = wide, .columns = 1};
  const ReadSetting *set = set_part(type, in, &g, true, &(SetOnly){.paragraphs = paragraphs, .note = true});
  const ReadLeaf *leaf = read_setting_leaf(set, 0);
  // One that takes a single short line is no wider than that.
  if (set->line_count == 1 && !leaf->vertical && !set->lines[0].hyphen) ((ReadLeaf *)leaf)->w = read_least(wide, ceilf(set->lines[0].x + set->lines[0].width));
  aza_snap_drop(set);
  aza_snap_drop(type);
  aza_snap_drop(in);
  return leaf;
}
