#include "epub.h"

#include <stdlib.h>

#include "base/unicode.h"
#include "css_inside.h"

typedef enum { PLAIN, IDPF, ADOBE } Scramble;
typedef struct { AzaStr path, type; int32_t part; Scramble scramble; } File;   // whatever is known of a path. part -1: it is none

typedef struct {
  ReadEpub is;
  AzaArena arena;
  uint64_t seed;
  AZA_LIST(File) files;
  ReadTable by_path;
  int32_t *lines;                                               // for each part, the contents line it falls under
} Book;

static void end_book(void *snap) {
  Book *b = snap;
  free(b->files.items);
  read_table_free(&b->by_path);
  aza_snap_drop(b->is.zip);
  aza_snap_drop(b->is.names);
  aza_arena_free(&b->arena);
}

static const File *known(const Book *b, AzaStr path) {
  uint32_t at = 0;
  for (int32_t k; (k = read_table_next(&b->by_path, read_hash(b->seed, path), &at)) >= 0;) if (aza_same(b->files.items[k].path, path)) return &b->files.items[k];
  return NULL;
}

static File *file(Book *b, AzaStr path) {
  const File *there = known(b, path);
  if (there) return (File *)there;
  read_table_put(&b->by_path, read_hash(b->seed, path), (int32_t)b->files.count);
  AZA_PUSH(&b->files, ((File){aza_put_str(&b->arena, path), AZA_STR(""), -1, PLAIN}));
  return &b->files.items[b->files.count - 1];
}

// ---- paths ----------------------------------------------------------------------------------------

AzaStr read_folder(AzaStr path) {
  size_t end = path.length;
  while (end && path.at[end - 1] != '/') end--;
  return end ? aza_upto(path, end - 1) : AZA_STR("");
}

void read_resolve(AzaArena *arena, AzaStr href, AzaStr folder, AzaStr *path, AzaStr *fragment) {
  AzaBuf plain = {0};
  const char *hash = href.length ? memchr(href.at, '#', href.length) : NULL;
  *fragment = AZA_NONE;
  if (hash) {
    AzaStr after = aza_from(href, (size_t)(hash - href.at) + 1);
    if (after.length) *fragment = aza_put_str(arena, read_unescape(&plain, after) ? aza_all(&plain) : after);
    href = aza_upto(href, (size_t)(hash - href.at));
  }
  const char *query = href.length ? memchr(href.at, '?', href.length) : NULL;
  if (query) href = aza_upto(href, (size_t)(query - href.at));
  // Nothing before the #: in the same file.
  if (!href.length) { *path = aza_put_str(arena, AZA_STR("")); aza_free(&plain); return; }
  if (read_unescape(&plain, href)) href = aza_all(&plain);
  AzaBuf out = {0};
  aza_room(&out, folder.length + href.length + 1);
  AzaStr rests[] = {href.at[0] == '/' ? AZA_NONE : folder, href};
  for (int32_t turn = 0; turn < 2; turn++) {
    for (AzaStr rest = rests[turn], piece; rest.length;) {
      const char *slash = memchr(rest.at, '/', rest.length);
      piece = slash ? aza_upto(rest, (size_t)(slash - rest.at)) : rest;
      rest = aza_from(rest, piece.length + 1);
      if (!piece.length || (turn && aza_same(piece, AZA_STR(".")))) continue;
      if (turn && aza_same(piece, AZA_STR(".."))) {
        out.length = read_folder(aza_all(&out)).length;
        continue;
      }
      if (out.length) aza_add_byte(&out, '/');
      aza_add(&out, piece);
    }
  }
  *path = aza_put_str(arena, aza_all(&out));
  aza_free(&out);
  aza_free(&plain);
}

// What its name ends in, after the last dot.
static bool ends_in(AzaStr path, const char *const *list) {
  size_t dot = path.length;
  while (dot && path.at[dot - 1] != '.' && path.at[dot - 1] != '/') dot--;
  if (!dot || path.at[dot - 1] != '.') return false;
  for (; *list; list++) if (css_is(aza_from(path, dot), *list)) return true;
  return false;
}
static bool is_picture(AzaStr path) { return ends_in(path, (const char *const[]){"jpg", "jpeg", "png", "gif", "webp", "avif", "svg", NULL}); }

static bool holds_word(AzaStr list, const char *word) {
  size_t length = strlen(word);
  for (size_t at = 0; at + length <= list.length; at++) {
    if (memcmp(list.at + at, word, length) == 0 && (at == 0 || css_blank(list.at[at - 1])) && (at + length == list.length || css_blank(list.at[at + length]))) return true;
  }
  return false;
}

static bool holds_small(AzaStr s, const char *text) {            // whatever its case
  size_t length = strlen(text);
  for (; s.length >= length; s = aza_from(s, 1)) if (css_is(aza_upto(s, length), text)) return true;
  return false;
}

// ---- scrambled fonts ------------------------------------------------------------------------------

static void sha1(AzaStr data, uint8_t out[static 20]) {
  uint32_t h[5] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476, 0xc3d2e1f0};
  // The data, a one bit, and its length in bits in the last eight bytes of a block.
  for (size_t from = 0, blocks = (data.length + 8) / 64 + 1; blocks--; from += 64) {
    uint8_t block[64] = {0};
    size_t left = from < data.length ? data.length - from : 0;
    if (left) memcpy(block, data.at + from, left < 64 ? left : 64);
    if (from <= data.length && left < 64) block[left] = 0x80;
    if (!blocks) aza_put_be64(block + 56, (uint64_t)data.length * 8);
    uint32_t w[80], a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
#define TURN(n, by) ((n) << (by) | (n) >> (32 - (by)))
    for (int32_t k = 0; k < 80; k++) {
      w[k] = k < 16 ? aza_be32(block + k * 4) : TURN(w[k - 3] ^ w[k - 8] ^ w[k - 14] ^ w[k - 16], 1);
      uint32_t f = k < 20 ? ((b & c) | (~b & d)) + 0x5a827999 : k < 40 ? (b ^ c ^ d) + 0x6ed9eba1 : k < 60 ? ((b & c) | (b & d) | (c & d)) + 0x8f1bbcdc : (b ^ c ^ d) + 0xca62c1d6;
      uint32_t next = TURN(a, 5) + f + e + w[k];
      e = d, d = c, c = TURN(b, 30), b = a, a = next;
    }
#undef TURN
    h[0] += a, h[1] += b, h[2] += c, h[3] += d, h[4] += e;
  }
  for (int32_t k = 0; k < 5; k++) aza_put_be32(out + k * 4, h[k]);
}

// The two ways publishers scramble the fonts they embed. Both XOR the start of the file with a key made from the book's identifier: it keeps a font from being lifted out of the
// book, and isn't DRM.
static void unscramble(Scramble how, AzaStr identifier, uint8_t *data, size_t length) {
  uint8_t key[20];
  size_t size, most;
  AzaBuf own = {0};
  if (how == IDPF) {
    while (identifier.length) {
      uint32_t c = aza_take_char(&identifier);
      if (!aza_is_space(c)) aza_add_char(&own, c);
    }
    sha1(aza_all(&own), key);
    size = 20, most = 1040;
  } else {
    ptrdiff_t urn = aza_find(identifier, AZA_STR("urn:uuid:"));
    for (size_t k = 0; k < identifier.length; k++) {
      if (urn >= 0 && k == (size_t)urn) k += 9;
      char c = k < identifier.length ? css_small(identifier.at[k]) : 0;
      if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')) aza_add_byte(&own, (uint8_t)c);
    }
    size = 16, most = aza_from_hex(aza_all(&own), key, 16) ? 1024 : 0;
  }
  for (size_t k = 0; k < most && k < length; k++) data[k] ^= key[k % size];
  aza_free(&own);
}

// ---- files ----------------------------------------------------------------------------------------

bool read_epub_file(const ReadEpub *book, AzaStr path, size_t most, AzaBuf *out) {
  const File *f = known((const Book *)book, path);
  size_t had = out->length;
  bool whole = read_zip_file(book->zip, path, most, out, NULL);
  if (f && f->scramble != PLAIN) unscramble(f->scramble, book->identifier, (uint8_t *)out->at + had, out->length - had);
  return whole;
}

AzaStr read_epub_type(const ReadEpub *book, AzaStr path) {
  const File *f = known((const Book *)book, path);
  return f ? f->type : AZA_STR("");
}

int32_t read_epub_part(const ReadEpub *book, AzaStr path) {
  const Book *b = (const Book *)book;
  const File *f = known(b, path);
  if (f && f->part >= 0) return f->part;
  // Written otherwise than in the package, but the same file in the archive.
  const ReadZipEntry *entry = read_zip_find(book->zip, path);
  f = entry ? known(b, entry->path) : NULL;
  return f ? f->part : -1;
}

int32_t read_epub_entry(const ReadEpub *book, int32_t part) { return part >= 0 && part < book->part_count ? ((const Book *)book)->lines[part] : -1; }

const ReadMarkup *read_epub_markup(const ReadEpub *book, int32_t part) {
  if (part < 0 || part >= book->part_count) return NULL;
  const ReadPart *p = &book->parts[part];
  AzaBuf bytes = {0};
  bool html = aza_same(p->type, AZA_STR("text/html")) || ends_in(p->path, (const char *const[]){"html", "htm", NULL});
  // Where some of it is damaged, what comes before that still reads.
  read_zip_file(book->zip, p->path, SIZE_MAX, &bytes, NULL);
  const ReadMarkup *m = bytes.length ? read_markup(aza_all(&bytes), book->names, html) : NULL;
  aza_free(&bytes);
  return m;
}

enum { DEEPEST_IMPORT = 8, MOST_SHEETS = 64 };
typedef struct { AzaStr read[MOST_SHEETS]; int32_t count; } Imports;

static void add_sheet(const ReadEpub *book, AzaStr path, ReadSheet *sheet, AzaArena *arena, Imports *seen, int32_t deep) {
  for (int32_t k = 0; k < seen->count; k++) if (aza_same(seen->read[k], path)) return;
  if (seen->count == MOST_SHEETS) return;
  seen->read[seen->count++] = path;
  AzaBuf bytes = {0}, css = {0};
  if (read_epub_file(book, path, SIZE_MAX, &bytes)) {
    read_utf8(&css, aza_all(&bytes));
    const AzaStr *imports;
    int32_t count = deep < DEEPEST_IMPORT ? css_imports(arena, aza_all(&css), read_folder(path), &imports) : 0;
    for (int32_t k = 0; k < count; k++) add_sheet(book, imports[k], sheet, arena, seen, deep + 1);
    read_sheet_add(sheet, aza_all(&css), read_folder(path));
  }
  aza_free(&bytes);
  aza_free(&css);
}

void read_epub_sheet(const ReadEpub *book, AzaStr path, ReadSheet *sheet) {
  AzaArena arena = {0};
  Imports seen = {.count = 0};
  add_sheet(book, path, sheet, &arena, &seen, 0);
  aza_arena_free(&arena);
}

// ---- the package ----------------------------------------------------------------------------------

static const ReadMarkup *description(const Book *b, AzaStr path) {
  AzaBuf bytes = {0};
  const ReadMarkup *m = read_zip_file(b->is.zip, path, SIZE_MAX, &bytes, NULL) ? read_markup_description(aza_all(&bytes), b->is.names) : NULL;
  aza_free(&bytes);
  return m;
}

// The children of `n` called `tag`: the first, and the one after `last`.
static int32_t child_after(const ReadMarkup *m, int32_t last, int32_t name) {
  for (int32_t k = m->nodes[last].next; k >= 0; k = m->nodes[k].next) if (m->nodes[k].name == name) return k;
  return -1;
}
#define EACH_CHILD(m, k, n, tag) (int32_t k = (n) < 0 ? -1 : read_child(m, n, tag), name_ = read_name((m)->names, aza_str(tag)); k >= 0; k = child_after(m, k, name_))

static AzaStr content(Book *b, const ReadMarkup *m, int32_t n) {   // none: there is nothing in it
  if (n < 0) return AZA_NONE;
  AzaBuf text = {0};
  read_content(m, n, &text);
  AzaStr kept = text.length ? aza_put_str(&b->arena, aza_all(&text)) : AZA_NONE;
  aza_free(&text);
  return kept;
}

static bool is(const ReadMarkup *m, int32_t n, const char *attribute, const char *value) { return aza_same(read_attribute(m, n, attribute), aza_str(value)); }

// Which files are scrambled, and how. False: chapters are, which is DRM.
static bool read_encryption(Book *b) {
  if (!read_zip_find(b->is.zip, AZA_STR("META-INF/encryption.xml"))) return true;
  const ReadMarkup *m = description(b, AZA_STR("META-INF/encryption.xml"));
  bool open = true;
  if (m) {
    int32_t data = read_name(m->names, AZA_STR("encrypteddata")), method = read_name(m->names, AZA_STR("encryptionmethod")), reference = read_name(m->names,
        AZA_STR("cipherreference"));
    AzaStr how = AZA_NONE, uri = AZA_NONE;
    bool within = false;
    // In the document's order, so that each reads its own first of both; what it says counts where the next begins.
    for (int32_t n = 0; n <= m->count && open; n++) {
      int32_t name = n < m->count ? m->nodes[n].name : data;
      if (within && !how.at && name == method) how = read_attribute(m, n, "Algorithm");
      if (within && !uri.at && name == reference) uri = read_attribute(m, n, "URI");
      if (name != data) continue;
      if (within) {
        AzaStr path, fragment;
        read_resolve(&b->arena, uri, AZA_STR(""), &path, &fragment);
        if (aza_find(how, AZA_STR("idpf.org/2008/embedding")) >= 0) file(b, path)->scramble = IDPF;
        else if (aza_find(how, AZA_STR("ns.adobe.com/pdf/enc#RC")) >= 0) file(b, path)->scramble = ADOBE;
        // Scrambled fonts are fine: the book reads in another. Scrambled chapters are DRM.
        else open = !ends_in(path, (const char *const[]){"html", "htm", "xhtml", "xml", "opf", "ncx", NULL});
      }
      within = true;
      how = uri = AZA_NONE;
    }
  }
  aza_snap_drop(m);
  return open;
}

typedef struct { AzaStr path, type, properties; } Item;

typedef struct {
  Book *b;
  const ReadMarkup *m;
  AzaStr base;
  AZA_LIST(int32_t) metadata;                                   // what stands in it, in order
  ReadTable refined;                                            // the metas that refine an ID, by its number
  AZA_LIST(Item) items;
  ReadTable by_id;                                              // the items, by the number of their ID
  AZA_LIST(ReadEntry) lines;
} Package;

static uint64_t id_key(int32_t id) { return read_mix((uint64_t)id, 0); }

// An ID's refinements, the way EPUB 3 says which title is the main one and what each creator did.
static AzaStr refinement(Package *p, int32_t n, const char *property) {
  int32_t id = p->m->nodes[n].id;
  uint32_t at = 0;
  if (id >= 0) for (int32_t k; (k = read_table_next(&p->refined, id_key(id), &at)) >= 0;) if (is(p->m, k, "property", property)) return content(p->b, p->m, k);
  return AZA_NONE;
}

static const Item *item_of(const Package *p, AzaStr id) {
  int32_t number = id.at ? read_name_known(p->m->names, id) : -1, found = -1;
  uint32_t at = 0;
  if (number >= 0) for (int32_t k; (k = read_table_next(&p->by_id, id_key(number), &at)) >= 0;) found = k;   // the last with that ID
  return found < 0 ? NULL : &p->items.items[found];
}

static AzaStr resolved(Book *b, AzaStr href, AzaStr base) {
  AzaStr path, fragment;
  read_resolve(&b->arena, href, base, &path, &fragment);
  return path;
}

static void add_line(Package *p, AzaStr title, AzaStr href, AzaStr base, int32_t level) {
  if (!title.length) return;
  ReadEntry line = {.title = title, .level = level};
  read_resolve(&p->b->arena, href, base, &line.path, &line.fragment);
  // Lines that point outside the reading order go nowhere.
  line.part = read_epub_part(&p->b->is, line.path);
  if (line.part >= 0) AZA_PUSH(&p->lines, line);
}

enum { DEEPEST_LINE = 16 };

static void add_navigation(Package *p, const ReadMarkup *m, int32_t list, AzaStr base, int32_t level) {
  for EACH_CHILD(m, item, list, "li") {
    int32_t link = read_child(m, item, "a");
    if (link < 0) link = read_child(m, item, "span");
    AzaStr href = link < 0 ? AZA_NONE : read_attribute(m, link, "href");
    if (href.at) add_line(p, content(p->b, m, link), href, base, level);
    int32_t nested = level < DEEPEST_LINE ? read_child(m, item, "ol") : -1;
    if (nested >= 0) add_navigation(p, m, nested, base, level + 1);
  }
}

static void add_ncx(Package *p, const ReadMarkup *m, int32_t in, AzaStr base, int32_t level) {
  for EACH_CHILD(m, point, in, "navpoint") {
    int32_t target = read_child(m, point, "content");
    AzaStr source = target < 0 ? AZA_NONE : read_attribute(m, target, "src");
    if (source.at) add_line(p, content(p->b, m, read_child(m, point, "navlabel")), source, base, level);
    if (level < DEEPEST_LINE) add_ncx(p, m, point, base, level + 1);
  }
}

// ---- pages looked into ----------------------------------------------------------------------------

enum { LITTLE = 1 << 12, ENOUGH = 1 << 16 };                    // of a page, where its heading or its picture is looked for

// Where `tag` opens next at or after `from`, or the end. Any case.
static size_t opens(AzaStr page, size_t from, const char *tag) {
  size_t length = strlen(tag);
  while (from < page.length) {
    const char *at = memchr(page.at + from, '<', page.length - from);
    if (!at) break;
    from = (size_t)(at - page.at);
    // With a prefix or without.
    AzaStr name = aza_from(page, from + 1);
    for (size_t k = 0; k < name.length && k < 16 && (name.at[k] == ':' || (css_small(name.at[k]) >= 'a' && css_small(name.at[k]) <= 'z')); k++)
        if (name.at[k] == ':') { name = aza_from(name, k + 1); break; }
    if (name.length > length && css_is(aza_upto(name, length), tag)) return from;
    from++;
  }
  return page.length;
}

// Up to where the first of these to open closes. The page's length: it doesn't. SIZE_MAX: none opens.
static size_t past_first(AzaStr page, const char *const *tags) {
  size_t first = page.length;
  const char *tag = NULL;
  for (; *tags; tags++) {
    size_t at = opens(page, 0, *tags);
    if (at < first) first = at, tag = *tags;
  }
  if (!tag) return SIZE_MAX;
  size_t length = strlen(tag);
  for (AzaStr rest = aza_from(page, first); (rest = aza_from(rest, 1)).length;) {
    const char *at = memmem(rest.at, rest.length, "</", 2);
    if (!at) break;
    rest = (AzaStr){at, (size_t)(page.at + page.length - at)};
    if (rest.length <= length + 2 || !css_is((AzaStr){at + 2, length}, tag)) continue;
    const char *close = memchr(at, '>', rest.length);
    // One in another: this end is the inner one's.
    if (opens(aza_upto(page, (size_t)(at - page.at)), first + 1, tag) < (size_t)(at - page.at)) return page.length;
    return close ? (size_t)(close - page.at) + 1 : page.length;
  }
  return page.length;
}

// The heading a page begins with, or the title it has itself. None: neither. Its beginning is enough, as broken as any page cut short; and a little of that first, as mostly the
// heading is there.
static AzaStr heading_of(Book *b, AzaStr path, ReadNames *names) {
  AzaBuf page = {0};
  AzaStr found = AZA_NONE;
  bool done = false;
  for (size_t size = LITTLE; size <= ENOUGH && !done; size *= ENOUGH / LITTLE) {
    aza_clear(&page);
    if (!read_zip_file(b->is.zip, path, size, &page, NULL)) break;
    AzaStr text = aza_all(&page);
    bool all = text.length < size || size == ENOUGH, wide = memchr(text.at, 0, text.length);   // wide: not a byte a letter
    size_t end = wide ? text.length : past_first(text, (const char *const[]){"h1", "h2", "h3", NULL});
    if (end >= text.length && !all) continue;
    bool titled = end == SIZE_MAX;
    if (titled) end = past_first(text, (const char *const[]){"title", NULL});
    if (end == SIZE_MAX) break;
    while (!done) {
      const ReadMarkup *m = read_markup_description(aza_upto(text, end), names);
      int32_t first = -1, title = m ? read_first(m, 0, "title") : -1;
      for (int32_t k = 0; m && k < 3; k++) {
        int32_t n = read_first(m, 0, (const char *const[]){"h1", "h2", "h3"}[k]);
        if (n >= 0 && (first < 0 || n < first)) first = n;
      }
      found = content(b, m, first);
      if (!found.length) found = content(b, m, title);
      aza_snap_drop(m);
      // What looked like a heading may have stood in a comment: then all of the page.
      done = first >= 0 || titled || end == text.length;
      if (!done && !all) break;
      end = text.length;
    }
  }
  aza_free(&page);
  return found;
}

// One line for each part that opens with a heading, or has a title of its own.
static void add_headings(Package *p) {
  Book *b = p->b;
  AZA_LIST(ReadEntry) made = {0};
  ReadNames *names = read_names_new();
  ReadTable titles = {0};
  AZA_LIST(int32_t) counts = {0};
  int32_t most = 0;
  AzaStr *known_titles = AZA_ARRAY(AzaStr, (size_t)b->is.part_count);   // of a file that is there twice, once
  for (int32_t k = 0; k < b->is.part_count; k++) {
    if (!b->is.parts[k].linear) continue;
    int32_t first = known(b, b->is.parts[k].path)->part;
    if (!known_titles[first].at) {
      AzaStr found = heading_of(b, b->is.parts[k].path, names);
      known_titles[first] = found.at ? found : AZA_STR("");
    }
    AzaStr title = known_titles[first];
    if (!title.length || aza_count_chars(title) > 120) continue;
    AZA_PUSH(&made, ((ReadEntry){.title = title, .path = b->is.parts[k].path, .part = first}));
    uint32_t at = 0;
    uint64_t hash = read_hash(b->seed, title);
    int32_t same = -1;
    while ((same = read_table_next(&titles, hash, &at)) >= 0 && !aza_same(made.items[counts.items[same * 2]].title, title)) {}
    if (same < 0) {
      same = (int32_t)counts.count / 2;
      read_table_put(&titles, hash, same);
      AZA_PUSH(&counts, (int32_t)made.count - 1);
      AZA_PUSH(&counts, 0);
    }
    if (++counts.items[same * 2 + 1] > most) most = counts.items[same * 2 + 1];
  }
  // A title every chapter shares is the book's, not the chapter's.
  if (made.count > 2 && (size_t)most > made.count / 2) made.count = 0;
  if (made.count > p->lines.count) {
    p->lines.count = 0;
    for (size_t k = 0; k < made.count; k++) AZA_PUSH(&p->lines, made.items[k]);
  }
  free(made.items), free(counts.items), free(known_titles);
  read_table_free(&titles);
  aza_snap_drop(names);
}

// ---- the cover ------------------------------------------------------------------------------------

static AzaStr first_picture(Book *b, AzaStr path) {
  AzaBuf page = {0};
  AzaStr found = AZA_NONE;
  // A cover page is short, and the picture is at its top: a whole book in one file isn't read through for it.
  if (read_zip_file(b->is.zip, path, ENOUGH, &page, NULL) &&
      (memchr(aza_all(&page).at, 0, page.length) || opens(aza_all(&page), 0, "img") < page.length || opens(aza_all(&page), 0, "image") < page.length)) {
    ReadNames *names = read_names_new();
    const ReadMarkup *m = read_markup_description(aza_all(&page), names);
    int32_t n = m ? read_first(m, 0, "img") : -1, other = m ? read_first(m, 0, "image") : -1;
    if (n < 0 || (other >= 0 && other < n)) n = other;
    if (n >= 0) {
      AzaStr source = read_attribute(m, n, "src");
      if (!source.at) source = read_attribute(m, n, "href");
      AzaStr picture = source.at ? resolved(b, source, read_folder(path)) : AZA_NONE;
      if (picture.length && is_picture(picture) && read_zip_find(b->is.zip, picture)) found = picture;
    }
    aza_snap_drop(m);
    aza_snap_drop(names);
  }
  aza_free(&page);
  return found;
}

static AzaStr picture_at(Book *b, AzaStr path) {
  if (!path.length || !read_zip_find(b->is.zip, path)) return AZA_NONE;
  // A cover page: the picture is the first one on it.
  return aza_starts(read_epub_type(&b->is, path), AZA_STR("image/")) || is_picture(path) ? path : first_picture(b, path);
}

static AzaStr find_cover(Package *p) {
  Book *b = p->b;
  AzaStr found = AZA_NONE;
  for (size_t k = 0; k < p->items.count; k++) if (holds_word(p->items.items[k].properties, "cover-image")) { found = picture_at(b, p->items.items[k].path); break; }
  // By ID, or (wrongly, but often) by the file's own path.
  for (size_t k = 0; k < p->metadata.count && !found.length; k++) {
    int32_t n = p->metadata.items[k];
    if (p->m->nodes[n].name != TAG_META || !is(p->m, n, "name", "cover")) continue;
    AzaStr named = read_attribute(p->m, n, "content");
    const Item *item = item_of(p, named);
    if (item) found = picture_at(b, item->path);
    if (!found.length && named.length) found = picture_at(b, resolved(b, named, p->base));
    break;
  }
  if (found.length) return found;
  for EACH_CHILD(p->m, n, read_first(p->m, 0, "guide"), "reference") {
    if (!holds_small(read_attribute(p->m, n, "type"), "cover")) continue;
    AzaStr href = read_attribute(p->m, n, "href");
    if (href.at) found = picture_at(b, resolved(b, href, p->base));
    break;
  }
  for (size_t k = 0; k < p->items.count && !found.length; k++) {
    const Item *item = &p->items.items[k];
    if (aza_starts(item->type, AZA_STR("image/")) && holds_small(item->path, "cover") && read_zip_find(b->is.zip, item->path)) found = item->path;
  }
  return found.length || !b->is.part_count ? found : first_picture(b, b->is.parts[0].path);
}

// ---- opening --------------------------------------------------------------------------------------

// Also where the package forgot to say what its prefix means, which leaves it in the name.
static bool is_named(const ReadMarkup *m, int32_t n, const char *name) {
  AzaStr own = read_name_text(m->names, m->nodes[n].name);
  const char *colon = memchr(own.at, ':', own.length);
  return aza_same(colon ? aza_from(own, (size_t)(colon - own.at) + 1) : own, aza_str(name));
}

static void read_metadata(Package *p) {
  Book *b = p->b;
  const ReadMarkup *m = p->m;
  int32_t metadata = read_first(m, 0, "metadata");
  for (int32_t n = metadata < 0 ? -1 : m->nodes[metadata].first; n >= 0; n = m->nodes[n].next) {
    // The oldest books have one more element round them.
    if (is_named(m, n, "dc-metadata") || is_named(m, n, "x-metadata")) {
      for (int32_t k = m->nodes[n].first; k >= 0; k = m->nodes[k].next) if (read_is_element(m, k)) AZA_PUSH(&p->metadata, k);
    } else if (read_is_element(m, n)) {
      AZA_PUSH(&p->metadata, n);
    }
  }
  int32_t title = -1, main_title = -1, spoken = -1, own = -1, first_own = -1, creators = 0, authors = 0;
  // The package says which of its identifiers is the book's own.
  AzaStr unique = read_attribute(m, 0, "unique-identifier");
  int32_t unique_id = unique.at ? read_name_known(m->names, unique) : -1;
  for (size_t k = 0; k < p->metadata.count; k++) {
    int32_t n = p->metadata.items[k];
    if (m->nodes[n].name != TAG_META) continue;
    AzaStr refines = read_attribute(m, n, "refines"), property = read_attribute(m, n, "property"), name = read_attribute(m, n, "name");
    if (refines.length > 1 && refines.at[0] == '#') {
      int32_t id = read_name_known(m->names, aza_from(refines, 1));
      if (id >= 0) read_table_put(&p->refined, id_key(id), n);
    } else if (!refines.length && aza_same(property, AZA_STR("rendition:layout"))) {
      b->is.fixed |= aza_same(content(b, m, n), AZA_STR("pre-paginated"));
    } else if (aza_same(name, AZA_STR("fixed-layout"))) {
      b->is.fixed |= is(m, n, "content", "true");
    }
  }
  for (size_t k = 0; k < p->metadata.count; k++) {
    int32_t n = p->metadata.items[k];
    if (is_named(m, n, "title")) {
      if (title < 0) title = n;
      if (main_title < 0 && aza_same(refinement(p, n, "title-type"), AZA_STR("main"))) main_title = n;
    } else if (is_named(m, n, "identifier")) {
      if (first_own < 0) first_own = n;
      if (own < 0 && unique_id >= 0 && m->nodes[n].id == unique_id) own = n;
    } else if (is_named(m, n, "language")) {
      if (spoken < 0) spoken = n;
    } else {
      creators += is_named(m, n, "creator");
    }
  }
  AzaStr name = content(b, m, main_title >= 0 ? main_title : title);
  b->is.title = name.at ? name : AZA_STR("");
  b->is.language = content(b, m, spoken);
  b->is.identifier = content(b, m, own >= 0 ? own : first_own);
  // Whoever is named as the author; if nobody is, all who made it.
  AzaStr *names = AZA_PUTS(&b->arena, AzaStr, (size_t)creators);
  for (int32_t turn = 0; turn < 2 && !authors; turn++) {
    for (size_t k = 0; k < p->metadata.count; k++) {
      int32_t n = p->metadata.items[k];
      if (!is_named(m, n, "creator")) continue;
      AzaStr role = read_attribute(m, n, "role");
      if (!role.at) role = refinement(p, n, "role");
      if (!turn && role.at && !aza_same(role, AZA_STR("aut"))) continue;
      authors++;
      AzaStr author = content(b, m, n);
      if (author.at) names[b->is.author_count++] = author;
    }
  }
  b->is.authors = names;
}

static void read_items(Package *p) {
  Book *b = p->b;
  for EACH_CHILD(p->m, n, read_first(p->m, 0, "manifest"), "item") {
    AzaStr href = read_attribute(p->m, n, "href");
    if (p->m->nodes[n].id < 0 || !href.at) continue;
    Item item = {resolved(b, href, p->base), aza_put_str(&b->arena, read_attribute(p->m, n, "media-type")), read_attribute(p->m, n, "properties")};
    if (!item.type.at) item.type = AZA_STR("");
    file(b, item.path)->type = item.type;
    read_table_put(&p->by_id, id_key(p->m->nodes[n].id), (int32_t)p->items.count);
    AZA_PUSH(&p->items, item);
  }
}

static void read_spine(Package *p, int32_t spine) {
  Book *b = p->b;
  AZA_LIST(ReadPart) parts = {0};
  for EACH_CHILD(p->m, n, spine, "itemref") {
    const Item *item = item_of(p, read_attribute(p->m, n, "idref"));
    const ReadZipEntry *entry = item ? read_zip_find(b->is.zip, item->path) : NULL;
    if (!entry) continue;
    int32_t part = (int32_t)parts.count;
    File *f = file(b, item->path);
    if (f->part < 0) f->part = part;
    f = file(b, entry->path);
    if (f->part < 0) f->part = part;
    AZA_PUSH(&parts, ((ReadPart){item->path, item->type, !is(p->m, n, "linear", "no"), entry->size}));
  }
  b->is.part_count = (int32_t)parts.count;
  ReadPart *all = AZA_PUTS(&b->arena, ReadPart, parts.count);
  double *starts = AZA_PUTS(&b->arena, double, parts.count + 1), sum = 0, total = 0;
  if (parts.count) memcpy(all, parts.items, parts.count * sizeof *all);
  free(parts.items);
  for (int32_t k = 0; k < b->is.part_count; k++) total += all[k].size ? (double)all[k].size : 1;
  for (int32_t k = 0; k < b->is.part_count; k++) starts[k] = sum / total, sum += all[k].size ? (double)all[k].size : 1;
  starts[b->is.part_count] = 1;
  b->is.parts = all;
  b->is.starts = starts;
  b->is.last = b->is.part_count - 1;
  // Books often open with a cover that's all picture, outside the main flow.
  for (int32_t k = b->is.part_count; k-- > 0;) if (all[k].linear) b->is.first = k;
  for (int32_t k = 0; k < b->is.part_count; k++) if (all[k].linear) b->is.last = k;
}

static void read_contents(Package *p, int32_t spine) {
  Book *b = p->b;
  // EPUB 3's navigation document, else EPUB 2's NCX.
  for (size_t k = 0; k < p->items.count; k++) {
    if (!holds_word(p->items.items[k].properties, "nav")) continue;
    AzaStr path = p->items.items[k].path;
    const ReadMarkup *m = description(b, path);
    if (m) {
      int32_t nav = -1;
      for (int32_t n = read_first(m, 0, "nav"); n >= 0; n = read_after(m, 0, n, "nav")) {
        if (nav < 0) nav = n;
        if (aza_find(read_attribute(m, n, "type"), AZA_STR("toc")) >= 0) { nav = n; break; }
      }
      int32_t list = nav < 0 ? -1 : read_child(m, nav, "ol");
      if (list >= 0) add_navigation(p, m, list, read_folder(path), 0);
    }
    aza_snap_drop(m);
    break;
  }
  if (!p->lines.count) {
    const Item *ncx = spine < 0 ? NULL : item_of(p, read_attribute(p->m, spine, "toc"));
    for (size_t k = 0; k < p->items.count && !ncx; k++) if (aza_same(p->items.items[k].type, AZA_STR("application/x-dtbncx+xml"))) ncx = &p->items.items[k];
    const ReadMarkup *m = ncx ? description(b, ncx->path) : NULL;
    int32_t map = m ? read_first(m, 0, "navmap") : -1;
    if (map >= 0) add_ncx(p, m, map, read_folder(ncx->path), 0);
    aza_snap_drop(m);
  }
  // A book with no contents page (or one line for the whole book) gets one from its chapters' own headings.
  if (p->lines.count < 2 && b->is.part_count > 1) add_headings(p);
  ReadEntry *lines = AZA_PUTS(&b->arena, ReadEntry, p->lines.count);
  if (p->lines.count) memcpy(lines, p->lines.items, p->lines.count * sizeof *lines);
  b->is.contents = lines;
  b->is.content_count = (int32_t)p->lines.count;
  // A part falls under the last line that points at it or at one before it.
  b->lines = AZA_PUTS(&b->arena, int32_t, (size_t)b->is.part_count);
  for (int32_t k = 0; k < b->is.part_count; k++) b->lines[k] = -1;
  for (int32_t k = 0; k < b->is.content_count; k++) b->lines[lines[k].part] = k;
  for (int32_t k = 1; k < b->is.part_count; k++) if (b->lines[k] < b->lines[k - 1]) b->lines[k] = b->lines[k - 1];
}

// Where the package is: as the container says, else the first there is.
static AzaStr find_package(Book *b) {
  AzaStr path = AZA_NONE;
  const ReadMarkup *m = description(b, AZA_STR("META-INF/container.xml"));
  int32_t root = m ? read_first(m, 0, "rootfile") : -1;
  if (root >= 0) path = aza_put_str(&b->arena, read_attribute(m, root, "full-path"));
  aza_snap_drop(m);
  if (path.length && read_zip_find(b->is.zip, path)) return path;
  const ReadZipEntry *entries;
  for (int32_t k = 0, count = read_zip_entries(b->is.zip, &entries); k < count; k++) if (ends_in(entries[k].path, (const char *const[]){"opf", NULL}))
      return aza_put_str(&b->arena, entries[k].path);
  return AZA_NONE;
}

// Apple's own way to say that pages are fixed.
static bool fixed_for_apple(Book *b) {
  AzaStr path = AZA_STR("META-INF/com.apple.ibooks.display-options.xml");
  const ReadMarkup *m = read_zip_find(b->is.zip, path) ? description(b, path) : NULL;
  bool fixed = false;
  for (int32_t n = m ? read_first(m, 0, "option") : -1; n >= 0 && !fixed; n = read_after(m, 0, n, "option")) fixed = is(m, n, "name", "fixed-layout") && aza_same(content(b, m,
      n), AZA_STR("true"));
  aza_snap_drop(m);
  return fixed;
}

const ReadEpub *read_epub(const char *path, AzaError *error) {
  AzaError why = {0};
  const ReadZip *zip = read_zip_open(path, &why);
  if (!zip) {
    if (why.problem == AZA_MALFORMED) aza_fail(error, AZA_MALFORMED, "This file isn't an EPUB Read can open.");
    else aza_failed_with(error, why);
    return NULL;
  }
  Book *b = aza_snap_new(sizeof *b, end_book);
  aza_random(&b->seed, sizeof b->seed);
  b->is.zip = zip;
  b->is.names = read_names_new();
  b->is.incomplete = read_zip_salvaged(zip);
  if (!read_encryption(b)) {
    aza_snap_drop(b);
    aza_fail(error, AZA_REFUSED, "This book is copy-protected (DRM), so Read can't open it.");
    return NULL;
  }
  AzaStr package = find_package(b);
  Package p = {.b = b, .base = read_folder(package), .m = package.length ? description(b, package) : NULL};
  if (p.m) {
    int32_t spine = read_first(p.m, 0, "spine");
    read_metadata(&p);
    read_items(&p);
    read_spine(&p, spine);
    if (b->is.part_count) {
      b->is.right_to_left = spine >= 0 && is(p.m, spine, "page-progression-direction", "rtl");
      b->is.fixed = b->is.fixed || fixed_for_apple(b);
      read_contents(&p, spine);
      AzaStr cover = find_cover(&p);
      b->is.cover = cover.length ? cover : AZA_NONE;
    }
  }
  free(p.metadata.items), free(p.items.items), free(p.lines.items);
  read_table_free(&p.refined), read_table_free(&p.by_id);
  aza_snap_drop(p.m);
  if (b->is.part_count) return &b->is;
  aza_snap_drop(b);
  aza_fail(error, AZA_MALFORMED, "This file isn't an EPUB Read can open.");
  return NULL;
}
