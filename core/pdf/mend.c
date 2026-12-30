// A file whose table of where its objects are is lost, or that was cut off: they are looked for, and a table is put at its end.
#include "pdf_inside.h"
#include <zlib.h>

typedef struct { uint32_t number, generation, in; uint64_t at, place; } Found;   // in: which stream of objects it is in, and `place` which of those; or 0
typedef struct { AZA_LIST(Found) items; } Finds;
enum { MOST_OBJECTS = 1 << 23, MOST_INFLATED = 1 << 26 };

static bool digit(char c) { return c >= '0' && c <= '9'; }
static bool white(char c) { return c == ' ' || c == '\n' || c == '\r' || c == '\t' || c == '\f' || c == 0; }

static bool number_before(const char *s, size_t *at, uint32_t *out) {
  size_t end = *at;
  while (end > 0 && white(s[end - 1])) end--;
  size_t from = end;
  while (from > 0 && digit(s[from - 1]) && end - from < 9) from--;
  if (from == end || end == *at) return false;
  uint64_t n; aza_uint(aza_bytes(s + from, end - from), &n);
  *out = (uint32_t)n; *at = from;
  return true;
}

// A number that comes after a key in a dictionary, as a file writes it; not one that is somewhere else.
static bool number_after(AzaStr dictionary, const char *key, uint32_t *out) {
  ptrdiff_t at = aza_find(dictionary, aza_str(key));
  if (at < 0) return false;
  AzaStr rest = aza_trim(aza_from(dictionary, (size_t)at + strlen(key)));
  size_t n = 0; uint64_t value;
  while (n < rest.length && n < 9 && digit(rest.at[n])) n++;
  if (!aza_uint(aza_upto(rest, n), &value)) return false;
  *out = (uint32_t)value;
  return true;
}

static void look_inside(Finds *finds, AzaStr dictionary, AzaStr rest, uint32_t number, size_t from) {
  uint32_t count, first;
  if (!number_after(dictionary, "/N", &count) || !number_after(dictionary, "/First", &first) || count > MOST_OBJECTS || aza_find(dictionary, AZA_STR("/DecodeParms")) >= 0) return;
  AzaBuf plain = {0};
  if (aza_find(dictionary, AZA_STR("/FlateDecode")) >= 0) {
    z_stream z = {.next_in = (Bytef *)rest.at, .avail_in = (uInt)(rest.length < UINT32_MAX ? rest.length : UINT32_MAX)};
    if (inflateInit(&z) != Z_OK) return;
    int how = Z_OK;
    while (how == Z_OK && plain.length < first && plain.length < MOST_INFLATED) {   // only the numbers at its front are needed
      size_t had = plain.length;
      z.next_out = aza_add_space(&plain, 1 << 14); z.avail_out = 1 << 14;
      how = inflate(&z, Z_NO_FLUSH);
      plain.length = had + (1 << 14) - z.avail_out;
      if (plain.length == had) break;
    }
    inflateEnd(&z);
  } else if (aza_find(dictionary, AZA_STR("/Filter")) < 0) aza_add(&plain, aza_upto(rest, first));
  AzaStr head = aza_upto(aza_all(&plain), first);
  for (uint32_t k = 0; k < count && head.length; k++) {
    uint64_t pair[2]; int32_t got = 0;
    for (; got < 2; got++) {
      size_t skip = 0, n = 0;
      while (skip < head.length && white(head.at[skip])) skip++;
      head = aza_from(head, skip);
      while (n < head.length && digit(head.at[n])) n++;
      if (!aza_uint(aza_upto(head, n), &pair[got])) break;
      head = aza_from(head, n);
    }
    if (got < 2 || pair[0] >= MOST_OBJECTS || finds->items.count >= MOST_OBJECTS) break;
    AZA_PUSH(&finds->items, ((Found){.number = (uint32_t)pair[0], .in = number, .at = from, .place = k}));
  }
  aza_free(&plain);
}

static int by_object(const void *a, const void *b) {            // the last one written is the one that counts, so it comes first
  const Found *x = a, *y = b;
  if (x->number != y->number) return x->number < y->number ? -1 : 1;
  return (x->at < y->at) - (x->at > y->at);
}

bool pdf_mend(AzaBuf *file) {
  AzaStr all = aza_all(file);
  Finds finds = {0};
  uint32_t root = 0, root_generation = 0, info = 0;
  for (size_t at = 0; at + 3 < all.length && finds.items.count < MOST_OBJECTS;) {
    ptrdiff_t next = aza_find(aza_from(all, at), AZA_STR("obj"));
    if (next < 0) break;
    size_t here = at + (size_t)next, from = here;
    at = here + 3;
    uint32_t number, generation;
    if ((here > 2 && all.at[here - 1] == 'd') || !number_before(all.at, &from, &generation) || !number_before(all.at, &from, &number) || !number || number >= MOST_OBJECTS ||
        generation > 65535) continue;
    AZA_PUSH(&finds.items, ((Found){.number = number, .generation = generation, .at = from}));
    AzaStr body = aza_upto(aza_from(all, at), 1 << 12);
    ptrdiff_t end = aza_find(body, AZA_STR("endobj")), stream = aza_find(body, AZA_STR("stream"));
    if (end >= 0 && (stream < 0 || end < stream)) body = aza_upto(body, (size_t)end);
    else if (stream >= 0) body = aza_upto(body, (size_t)stream);
    if (aza_find(body, AZA_STR("/Catalog")) >= 0 && aza_find(body, AZA_STR("/Pages")) >= 0) { root = number; root_generation = generation; }
    else if (aza_find(body, AZA_STR("/Producer")) >= 0 || aza_find(body, AZA_STR("/Author")) >= 0) info = number;
    if (stream >= 0 && aza_find(body, AZA_STR("/ObjStm")) >= 0) {
      size_t data = at + (size_t)stream + 6;
      if (data < all.length && all.at[data] == '\r') data++;
      if (data < all.length && all.at[data] == '\n') data++;
      look_inside(&finds, body, aza_from(all, data), number, from);
    }
  }
  // What the old end said of the file still holds, if it is there: a catalog inside a stream of objects is only named there.
  for (size_t at = 0; !root && at < all.length;) {
    ptrdiff_t next = aza_find(aza_from(all, at), AZA_STR("/Root"));
    if (next < 0) break;
    at += (size_t)next;
    number_after(aza_upto(aza_from(all, at), 32), "/Root", &root);
    at += 5;
  }
  bool encrypted = aza_find(all, AZA_STR("/Encrypt")) >= 0;      // its keys were in the part that is lost
  if (!root || !finds.items.count || encrypted) { free(finds.items.items); return false; }
  qsort(finds.items.items, finds.items.count, sizeof *finds.items.items, by_object);
  uint32_t most = finds.items.items[finds.items.count - 1].number;
  size_t kept = 0;
  for (size_t k = 0; k < finds.items.count; k++) if (!k || finds.items.items[k].number != finds.items.items[k - 1].number) finds.items.items[kept++] = finds.items.items[k];
  aza_add_text(file, "\n");
  size_t table = file->length;
  aza_add_format(file, "%u 0 obj\n<< /Type /XRef /Size %u /W [1 8 4] /Root %u %u R ", most + 1, most + 2, root, root_generation);
  if (info) aza_add_format(file, "/Info %u 0 R ", info);
  aza_add_text(file, "/Index [");
  for (size_t k = 0; k < kept;) {
    size_t end = k + 1;
    while (end < kept && finds.items.items[end].number == finds.items.items[end - 1].number + 1) end++;
    aza_add_format(file, "%u %zu ", finds.items.items[k].number, end - k);
    k = end;
  }
  aza_add_format(file, "] /Length %zu >>\nstream\n", kept * 13);
  uint8_t *rows = aza_add_space(file, kept * 13);
  for (size_t k = 0; k < kept; k++, rows += 13) {
    const Found *f = &finds.items.items[k];
    rows[0] = f->in ? 2 : 1;
    aza_put_be64(rows + 1, f->in ? f->in : f->at);
    aza_put_be32(rows + 9, f->in ? (uint32_t)f->place : f->generation);
  }
  aza_add_format(file, "\nendstream\nendobj\nstartxref\n%zu\n%%%%EOF\n", table);
  free(finds.items.items);
  return true;
}
