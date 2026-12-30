// How a book is set on this device: kept as the JSON that Read has always kept it as, and the paper's colours.
#include "reader.h"

#include "base/json.h"

static const char KEY[] = "typography";
const char *const read_paper_names[READ_PAPERS] = {"Auto", "White", "Sepia", "Grey", "Black"};
static const char *const PAPERS[READ_PAPERS] = {"auto", "white", "sepia", "grey", "black"};

static ReadTypography at_first(bool phone) {
  ReadTypography t;
  memset(&t, 0, sizeof t);
  t.face = FACE_ORIGINAL;
  t.size = phone ? 18 : 19;
  t.leading = 1.5f;
  t.margin = phone ? 26 : 64;
  t.width = READ_MEASURE;
  t.justify = t.hyphens = t.spread = true;
  t.paper = READ_AUTO;
  return t;
}

// Each answers false for something else than it should be. One that isn't there, or null, stays as it is.
static bool number(const AzaJson *all, const char *key, float *out) {
  const AzaJson *it = aza_json_get(all, key);
  if (aza_json_is_null(it)) return true;
  if (!aza_json_is(it, AZA_NUMBER)) return false;
  *out = (float)aza_json_number(it, *out);
  return __builtin_isfinite(*out);
}

static bool on(const AzaJson *all, const char *key, bool *out) {
  const AzaJson *it = aza_json_get(all, key);
  if (aza_json_is_null(it)) return true;
  *out = aza_json_true(it);
  return aza_json_is(it, AZA_TRUE) || aza_json_is(it, AZA_FALSE);
}

static const char *paper_key(int32_t k) { return PAPERS[k]; }
static const char *mode_key(int32_t k) { return k ? "scroll" : "pages"; }
static const char *face_key(int32_t k) { return read_face_key((ReadFace)k); }

static bool one_of(const AzaJson *all, const char *key, const char *(*name)(int32_t), int32_t count, int32_t *out) {
  const AzaJson *it = aza_json_get(all, key);
  if (aza_json_is_null(it)) return true;
  if (!aza_json_is(it, AZA_STRING)) return false;
  for (int32_t k = 0; k < count; k++) {
    if (aza_same(aza_json_str(it), aza_str(name(k)))) return *out = k, true;
  }
  return false;
}

// All of it or nothing, as it was always read: one value that means nothing here, and all are as they are at first.
static bool take(AzaStr text, ReadTypography *t) {
  AzaArena arena = {0};
  const AzaJson *all = aza_json_read(&arena, text, NULL);
  int32_t mode = 0, face = t->face, paper = t->paper;
  bool good = aza_json_is(all, AZA_OBJECT) && one_of(all, "mode", mode_key, 2, &mode) && one_of(all, "face", face_key, FACE_COUNT, &face) &&
              one_of(all, "paper", paper_key, READ_PAPERS, &paper) && number(all, "size", &t->size) && number(all, "leading", &t->leading) &&
              number(all, "margin", &t->margin) && number(all, "width", &t->width) && on(all, "justify", &t->justify) && on(all, "hyphens", &t->hyphens) &&
              on(all, "spread", &t->spread);
  t->scroll = mode != 0;
  t->face = (ReadFace)face;
  t->paper = (ReadPaperKind)paper;
  if (t->width < 0) t->width = 0;
  aza_arena_free(&arena);
  return good;
}

ReadTypography read_typography(bool phone) {
  ReadTypography t = at_first(phone);
  AzaBuf text = {0};
  if (read_pref(KEY, &text) && !take(aza_all(&text), &t)) t = at_first(phone);
  aza_free(&text);
  return t;
}

static void put(AzaJsonOut *out, const char *key, float n) {   // 19, not 19.0
  AzaBuf text = {0};
  aza_json_put_float(&(AzaJsonOut){.buf = &text}, n);
  AzaStr all = aza_all(&text);
  if (aza_ends(all, AZA_STR(".0"))) all.length -= 2;
  aza_json_key(out, key);
  aza_json_put_raw(out, all);
  aza_free(&text);
}

void read_typography_keep(const ReadTypography *t) {
  AzaBuf text = {0};
  AzaJsonOut out = {.buf = &text};
  aza_json_open(&out);
  aza_json_key(&out, "face");
  aza_json_put_text(&out, read_face_key(t->face));
  aza_json_key(&out, "hyphens");
  aza_json_put_bool(&out, t->hyphens);
  aza_json_key(&out, "justify");
  aza_json_put_bool(&out, t->justify);
  put(&out, "leading", t->leading);
  put(&out, "margin", t->margin);
  aza_json_key(&out, "mode");
  aza_json_put_text(&out, mode_key(t->scroll));
  aza_json_key(&out, "paper");
  aza_json_put_text(&out, PAPERS[t->paper]);
  put(&out, "size", t->size);
  aza_json_key(&out, "spread");
  aza_json_put_bool(&out, t->spread);
  put(&out, "width", t->width);
  aza_json_close(&out);
  read_pref_set(KEY, text.at);
  aza_free(&text);
}

ReadPaper read_paper(ReadPaperKind kind, bool dark) {
  static const ReadPaper ALL[READ_PAPERS] = {
      [READ_WHITE] = {0xFFFFFF, 0x1D1D1F, 0x0A66C2, false},
      [READ_SEPIA] = {0xF6EEDC, 0x4A3B2A, 0x8A5A1F, false},
      [READ_GREY] = {0x3A3A3C, 0xE3E3E6, 0x7DB7FF, true},
      [READ_BLACK] = {0x000000, 0xC9C9CE, 0x6CB0FF, true},
  };
  return ALL[kind != READ_AUTO ? kind : dark ? READ_BLACK : READ_WHITE];
}
