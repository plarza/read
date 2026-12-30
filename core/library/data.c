#include "data.h"

#include "base/json.h"

#define VALUE(field) {field, AZA_FIELD_VALUE, AZA_NO_FILE}

AzaSync *read_data_open(const char *folder, AzaFetch covers) {
  // In the order the Rust declares them: the file numbers its fields so.
  const AzaField books[] = {VALUE("format"), VALUE("size"), VALUE("title"), VALUE("author"), VALUE("language"), VALUE("finished"),
                            {"added", AZA_FIELD_MIN, AZA_NO_FILE}, {"cover", AZA_FIELD_VALUE, covers}, {"file", AZA_FIELD_VALUE, AZA_FETCH_ON_DEMAND}};
  // Each device's own, so none replaces another's: `read_place_shown` says which stands.
  const AzaField places[] = {VALUE("place")};
  const AzaField marks[] = {VALUE("book"), VALUE("kind"), VALUE("anchor"), VALUE("text"), VALUE("tint"), VALUE("progress"), VALUE("made")};   // kind: highlight or bookmark
  const AzaField shelves[] = {VALUE("name"), {"made", AZA_FIELD_MIN, AZA_NO_FILE}};
  const AzaField shelved[] = {VALUE("shelf"), VALUE("book")};
#define COLLECTION(name) {#name, name, sizeof name / sizeof *name}
  const AzaCollection collections[] = {COLLECTION(books), COLLECTION(places), COLLECTION(marks), COLLECTION(shelves), COLLECTION(shelved)};
  // Letter for letter: what was applied can't change.
  static const char *const local[] = {"CREATE TABLE own (key TEXT PRIMARY KEY, value TEXT) STRICT", "CREATE INDEX marks_book ON marks(book)"};
  AzaBuf store = {0}, files = {0};
  if (folder) {
    aza_make_folders(folder, NULL);   // what goes wrong is said by whoever opens the store
    aza_add_format(&store, "%s/store.sqlite", folder);
    aza_add_format(&files, "%s/files", folder);
  }
  AzaSync *sync = aza_sync_open(&(AzaSyncOptions){.path = store.at, .collections = collections, .collection_count = 5, .local = local, .local_count = 2, .files = files.at});
  aza_free(&store);
  aza_free(&files);
  return sync;
}

static bool find_device(AzaDb *db, void *context) {
  AzaArena arena = {0};
  AzaStr held = aza_one_str(db, &arena, "SELECT value FROM own WHERE key = 'device'", "");
  bool found = held.length == 16;
  if (found) memcpy(context, held.at, 17);
  aza_arena_free(&arena);
  return aza_db_good(db);
}

static bool make_device(AzaDb *db, void *context) {
  aza_sql(db, "INSERT INTO own VALUES ('device', lower(hex(randomblob(8)))) ON CONFLICT (key) DO UPDATE SET value = excluded.value WHERE length(ifnull(value, '')) != 16", "");
  return find_device(db, context);
}

bool read_data_device(AzaSync *sync, char device[17], AzaError *error) {
  device[0] = 0;
  AzaStore *store = aza_sync_store(sync);
  return aza_read(store, NULL, find_device, device, error) && (device[0] || aza_write(store, make_device, device, error));
}

// ---- places

bool read_place(AzaArena *arena, AzaStr json, ReadPlace *out) {
  const AzaJson *all = aza_json_read(arena, json, NULL);
  const AzaJson *at = aza_json_get(all, "at"), *knew = aza_json_get(all, "knew"), *progress = aza_json_get(all, "progress"), *chapter = aza_json_get(all, "chapter");
  *out = (ReadPlace){.anchor = aza_json_str(aza_json_get(all, "anchor")), .chapter = aza_json_str(chapter), .progress = aza_json_number(progress, 0)};
  return aza_json_is(all, AZA_OBJECT) && out->anchor.at && aza_json_is(progress, AZA_NUMBER) && (out->chapter.at || aza_json_is_null(chapter)) &&
         aza_json_is(at, AZA_NUMBER) && aza_int(at->text, &out->at) && aza_json_is(knew, AZA_NUMBER) && aza_int(knew->text, &out->knew);
}

void read_place_json(const ReadPlace *place, AzaBuf *out) {
  AzaJsonOut json = {.buf = out};
  aza_json_open(&json);
  aza_json_key(&json, "anchor");
  aza_json_put_str(&json, place->anchor.at ? place->anchor : AZA_STR(""));
  aza_json_key(&json, "at");
  aza_json_put_int(&json, place->at);
  if (place->chapter.at) {
    aza_json_key(&json, "chapter");
    aza_json_put_str(&json, place->chapter);
  }
  aza_json_key(&json, "knew");
  aza_json_put_int(&json, place->knew);
  aza_json_key(&json, "progress");
  aza_json_put_double(&json, place->progress);
  aza_json_close(&json);
}

static int64_t in_order(double x) {   // so that -0 comes before 0: every device has to say the same
  int64_t bits;
  memcpy(&bits, &x, sizeof bits);
  return bits < 0 ? (int64_t)((uint64_t)bits ^ INT64_MAX) : bits;
}

static bool further(const ReadPlace *a, const ReadPlace *b) {
  int64_t x = in_order(a->progress), y = in_order(b->progress);
  if (x != y) return x > y;
  return a->at != b->at ? a->at > b->at : aza_compare(a->anchor, b->anchor) >= 0;
}

// One that went on from another replaces it, further on or back. Of two that knew nothing of each other, the one further on stands: a tablet that was in a
// drawer, opened at an old page and turned once, moves nobody back.
int32_t read_place_shown(const ReadPlace *all, int32_t count) {
  int32_t best = -1;
  for (int32_t k = 0; k < count; k++) {
    bool replaced = false;
    for (int32_t i = 0; i < count && !replaced; i++) replaced = all[i].knew >= all[k].at && all[k].knew < all[i].at;
    if (!replaced && (best < 0 || further(&all[k], &all[best]))) best = k;
  }
  return best;
}

// Always later than every place it knew of, whatever its clock says.
ReadPlace read_place_next(AzaStr anchor, double progress, AzaStr chapter, int64_t now, const ReadPlace *all, int32_t count) {
  int64_t knew = 0;
  for (int32_t i = 0; i < count; i++) if (!i || all[i].at > knew) knew = all[i].at;
  int64_t after = knew == INT64_MAX ? knew : knew + 1;
  return (ReadPlace){.anchor = anchor, .chapter = chapter, .at = now > after ? now : after, .knew = knew, .progress = progress};
}
