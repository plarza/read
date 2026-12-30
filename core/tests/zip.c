// The archive and its inflate, held against zlib: whole streams, some of them, cut short and damaged. FUZZ=<times> for more than the usual.
#include "../book/zip.h"
#include "zip_made.h"

static uint64_t times(uint64_t usual) { return getenv("FUZZ") ? strtoull(getenv("FUZZ"), NULL, 10) : usual; }

// The same by zlib: what comes out before damage or `most`.
static bool by_zlib(AzaStr packed, size_t most, AzaBuf *out) {
  aza_room(out, most + 1);
  uint8_t nothing;
  z_stream z = {.next_in = packed.length ? (Bytef *)packed.at : &nothing, .avail_in = (uInt)packed.length, .next_out = (Bytef *)out->at, .avail_out = (uInt)most};
  inflateInit2(&z, -15);
  int end = inflate(&z, Z_SYNC_FLUSH);
  out->length = z.total_out;
  inflateEnd(&z);
  return end == Z_STREAM_END || z.total_out == most;
}

static AzaBuf some_data(void) {
  AzaBuf out = {0};
  size_t length = zip_random(4) ? zip_random(6000) : zip_random(200000);
  uint64_t kind = zip_random(6), few = 1 + zip_random(40);
  static const char *const WORDS[] = {"the ", "harbour ", "lantern ", "<p>", "</p>\n", "and ", "of ", "a ", "keeper", ", ", ". ", "wind", " <i>", "</i>", "stone ", "é", "—"};
  while (out.length < length) {
    if (kind == 0) aza_add_byte(&out, (uint8_t)zip_random(256));
    else if (kind == 1) aza_add_byte(&out, (uint8_t)zip_random(few));
    else if (kind == 2) for (uint64_t k = zip_random(600) + 1, c = zip_random(256); k--;) aza_add_byte(&out, (uint8_t)c);
    else if (kind == 3 && out.length > 40) {
      size_t back = 1 + zip_random(zip_random(2) ? 40 : out.length), many = 1 + zip_random(300);
      for (size_t k = 0; k < many; k++) aza_add_byte(&out, (uint8_t)out.at[out.length - (back < out.length ? back : out.length)]);
      aza_add_byte(&out, (uint8_t)zip_random(256));
    } else aza_add_text(&out, WORDS[zip_random(sizeof WORDS / sizeof *WORDS)]);
  }
  return out;
}

static void same_as_zlib(AzaStr packed, size_t most, const char *what) {
  AzaBuf ours = {0}, theirs = {0};
  // What was in it stays before it.
  aza_add_text(&ours, "before");
  bool good = read_inflate(packed, most, &ours), right = by_zlib(packed, most, &theirs);
  bool same = good == right && aza_starts(aza_all(&ours), AZA_STR("before")) && aza_same(aza_from(aza_all(&ours), 6), aza_all(&theirs));
  if (!same) fprintf(stderr, "%s: ours %d %zu, zlib %d %zu of %zu\n", what, good, ours.length - 6, right, theirs.length, most);
  CHECK(same);
  aza_free(&ours), aza_free(&theirs);
}

static void unpacks_as_zlib_does(void) {
  static const int STRATEGIES[] = {Z_DEFAULT_STRATEGY, Z_FILTERED, Z_HUFFMAN_ONLY, Z_RLE, Z_FIXED};
  for (uint64_t n = times(128); n--;) {
    AzaBuf data = some_data(), packed = zip_pack(aza_all(&data), (int)zip_random(10), STRATEGIES[zip_random(5)]), out = {0};
    AzaStr all = aza_all(&packed);
    CHECK(read_inflate(all, data.length, &out) && aza_same(aza_all(&out), aza_all(&data)));
    aza_clear(&out);
    CHECK(read_inflate(all, SIZE_MAX, &out) && aza_same(aza_all(&out), aza_all(&data)));
    size_t room = data.length + 512;
    same_as_zlib(all, zip_random(room), "some");
    // In memory of just that size, so that nothing beyond is read unseen.
    size_t cut = zip_random(all.length + 1);
    char *exact = aza_text(aza_upto(all, cut));
    exact = aza_grow(exact, cut);
    same_as_zlib(aza_bytes(exact, cut), room, "cut");
    free(exact);
    for (int k = 0; k < 4; k++) {
      size_t at = zip_random(4) ? zip_random(all.length) : zip_random(all.length < 80 ? all.length : 80);
      packed.at[at] ^= (char)(1 << zip_random(8));
      same_as_zlib(all, room * 4, "damaged");
    }
    aza_free(&data), aza_free(&packed), aza_free(&out);
  }
}

static void unpacks_noise(void) {
  for (uint64_t n = times(4096); n--;) {
    uint8_t noise[256];
    size_t length = zip_random(sizeof noise);
    for (size_t k = 0; k < length; k++) noise[k] = (uint8_t)zip_random(256);
    // Mostly a block with tables of its own: what a stream seldom gets wrong by chance.
    if (length && zip_random(2)) noise[0] = (uint8_t)((noise[0] & 0xf8) | 4 | (noise[0] & 1));
    same_as_zlib(aza_bytes(noise, length), 1 << 16, "noise");
  }
}

static bool holds(const ReadZip *z, const char *path, const char *text) {
  AzaBuf out = {0};
  bool good = z && read_zip_file(z, aza_str(path), SIZE_MAX, &out, NULL) && aza_same(aza_all(&out), aza_str(text));
  aza_free(&out);
  return good;
}

static const ReadZip *opened(AzaStr bytes) {
  const char *path = zip_file(bytes);
  const ReadZip *z = read_zip_open(path, NULL);
  unlink(path);
  return z;
}

static const char LONG[] = "The keeper of the harbour lamp had not slept for three nights, and the keeper of the harbour lamp had not slept for three nights.";

static void finds_its_files(void) {
  ZipMade made = {0};
  zip_add(&made, "a.txt", aza_str("one"), (ZipHow){0});
  zip_add(&made, "a.txt", aza_str("second of a name"), (ZipHow){0});
  zip_add(&made, "folder/", AZA_NONE, (ZipHow){0});
  zip_add(&made, "Folder/Kapitel É.xhtml", aza_str(LONG), (ZipHow){.packed = true});
  zip_add(&made, "b c.txt", aza_str("two"), (ZipHow){.stream = true});
  zip_add(&made, "100%.txt", aza_str("three"), (ZipHow){.wide = true});
  zip_add(&made, "stream.txt", aza_str(LONG), (ZipHow){.packed = true, .stream = true, .wide = true});
  zip_add(&made, "locked.txt", aza_str("x"), (ZipHow){.locked = true});
  zip_add(&made, "odd.txt", aza_str("x"), (ZipHow){.method = 14});
  zip_add(&made, "empty.txt", AZA_STR(""), (ZipHow){.packed = true});
  zip_add(&made, "back\\slash.txt", aza_str("four"), (ZipHow){0});
  AzaBuf files = {0};
  aza_add(&files, aza_all(&made.out));
  for (int turn = 0; turn < 4; turn++) {
    // With an end as usual, one in ZIP64, a comment, and something before it all.
    aza_clear(&made.out);
    if (turn == 3) aza_add_text(&made.out, "MZ this runs elsewhere");
    aza_add(&made.out, aza_all(&files));
    size_t shift = made.out.length - files.length;
    zip_end(&made, turn == 1, turn == 2 ? "PK\5\6 a comment that says so" : "");
    if (shift) aza_put_le32(made.out.at + made.out.length - 6, aza_le32(made.out.at + made.out.length - 6) - (uint32_t)shift);
    const ReadZip *z = opened(aza_all(&made.out));
    CHECK(z && !read_zip_salvaged(z));
    if (!z) return;
    const ReadZipEntry *entries;
    CHECK_INT(read_zip_entries(z, &entries), 9);
    CHECK(holds(z, "a.txt", "one"));
    CHECK(holds(z, "Folder/Kapitel É.xhtml", LONG));
    CHECK(holds(z, "folder/kapitel é.XHTML", LONG));
    CHECK(holds(z, "Folder/Kapitel E\xcc\x81.xhtml", LONG));
    CHECK(holds(z, "Folder/Kapitel%20%C3%89.xhtml", LONG));
    CHECK(holds(z, "folder/kapitel%20%c3%a9.xhtml", LONG));
    CHECK(holds(z, "b%20c.txt", "two"));
    CHECK(holds(z, "100%.txt", "three"));
    CHECK(holds(z, "stream.txt", LONG));
    CHECK(holds(z, "empty.txt", ""));
    CHECK(holds(z, "back/slash.txt", "four"));
    AzaBuf out = {0};
    AzaError why = {0};
    CHECK(!read_zip_file(z, AZA_STR("none.txt"), 1, &out, &why));
    CHECK_STR(aza_str(why.message), "The book has no none.txt.");
    why = (AzaError){0};
    CHECK(!read_zip_file(z, AZA_STR("locked.txt"), 1, &out, &why));
    CHECK_STR(aza_str(why.message), "locked.txt is encrypted.");
    why = (AzaError){0};
    CHECK(!read_zip_file(z, AZA_STR("odd.txt"), 1, &out, &why));
    CHECK_STR(aza_str(why.message), "odd.txt is damaged.");
    CHECK(read_zip_file(z, AZA_STR("stream.txt"), 10, &out, NULL));
    CHECK_STR(aza_all(&out), "The keeper");
    aza_free(&out);
    aza_snap_drop(z);
  }
  aza_free(&files), zip_free(&made);
}

static void reads_what_is_left(void) {
  ZipMade made = {0};
  zip_add(&made, "one.txt", aza_str(LONG), (ZipHow){.packed = true});
  zip_add(&made, "two.txt", aza_str(LONG), (ZipHow){.packed = true, .stream = true});
  size_t two = made.out.length;
  zip_add(&made, "three.txt", aza_str(LONG), (ZipHow){.stream = true});
  size_t three = made.out.length;
  // No directory at all; cut in the last file, whose length nobody knows then; and a directory that breaks off.
  const ReadZip *z = opened(aza_all(&made.out));
  CHECK(z && read_zip_salvaged(z));
  CHECK(holds(z, "one.txt", LONG) && holds(z, "two.txt", LONG) && holds(z, "three.txt", LONG));
  aza_snap_drop(z);
  z = opened(aza_upto(aza_all(&made.out), three - 32));
  AzaBuf out = {0};
  CHECK(z && holds(z, "two.txt", LONG));
  CHECK(z && read_zip_file(z, AZA_STR("three.txt"), SIZE_MAX, &out, NULL) && out.length > 64);
  aza_snap_drop(z);
  z = opened(aza_upto(aza_all(&made.out), two - 20));
  CHECK(holds(z, "one.txt", LONG));
  aza_snap_drop(z);
  size_t at = made.out.length;
  zip_end(&made, false, "");
  made.out.at[at + 46 + 7] = 'X';
  z = opened(aza_all(&made.out));
  CHECK(z && read_zip_salvaged(z) && holds(z, "one.txt", LONG) && holds(z, "two.txt", LONG));
  aza_snap_drop(z);
  aza_free(&out), zip_free(&made);
}

static void sizes_that_lie(void) {
  static char much[1 << 20];
  ZipMade made = {0};
  zip_add(&made, "large.txt", aza_str(LONG), (ZipHow){.packed = true, .lie = 0x7ffffff0});
  zip_add(&made, "longer.txt", aza_str(LONG), (ZipHow){.packed = true, .lie = 4000});
  zip_add(&made, "shorter.txt", aza_str(LONG), (ZipHow){.packed = true, .lie = 10});
  zip_add(&made, "dense.bin", aza_bytes(much, sizeof much), (ZipHow){.packed = true});
  zip_end(&made, false, "");
  const ReadZip *z = opened(aza_all(&made.out));
  CHECK(holds(z, "large.txt", LONG));
  CHECK_INT(read_zip_find(z, AZA_STR("large.txt"))->size, strlen(LONG));
  CHECK(holds(z, "longer.txt", LONG));
  CHECK(holds(z, "shorter.txt", "The keeper"));
  AzaBuf out = {0};
  CHECK(read_zip_file(z, AZA_STR("dense.bin"), SIZE_MAX, &out, NULL) && out.length == sizeof much);
  aza_free(&out);
  aza_snap_drop(z);
  zip_free(&made);
}

static void is_no_archive(void) {
  AzaError why = {0};
  CHECK(!read_zip_open("/tmp/there/is/none", &why) && why.problem == AZA_MISSING);
  const char *path = zip_file(AZA_STR(""));
  why = (AzaError){0};
  CHECK(!read_zip_open(path, &why));
  CHECK_STR(aza_str(why.message), "This isn't a ZIP archive.");
  unlink(path);
  CHECK(!opened(AZA_STR("This is a letter, not a book. This is a letter, not a book. PK\5\6                         ")));
  why = (AzaError){0};
  CHECK(!read_zip_open("/tmp", &why));
}

// Any byte of an archive changed, anywhere: it may lose files, and never more than that.
static void survives_damage(void) {
  ZipMade made = {0};
  zip_add(&made, "one.txt", aza_str(LONG), (ZipHow){.packed = true});
  zip_add(&made, "two.txt", aza_str(LONG), (ZipHow){.packed = true, .stream = true, .wide = true});
  zip_add(&made, "three.txt", aza_str("three"), (ZipHow){0});
  zip_end(&made, true, "c");
  AzaBuf bytes = {0}, out = {0};
  for (uint64_t n = times(512); n--;) {
    aza_clear(&bytes);
    aza_add(&bytes, aza_upto(aza_all(&made.out), zip_random(4) ? made.out.length : zip_random(made.out.length)));
    for (uint64_t k = zip_random(6); k-- && bytes.length;) bytes.at[zip_random(bytes.length)] = (char)(zip_random(3) ? zip_random(256) : zip_random(2) * 255);
    const ReadZip *z = opened(aza_all(&bytes));
    const ReadZipEntry *entries;
    for (int32_t k = 0, count = z ? read_zip_entries(z, &entries) : 0; k < count; k++) aza_clear(&out), read_zip_file(z, entries[k].path, 1 << 20, &out, NULL);
    aza_snap_drop(z);
    aza_checks++;
  }
  aza_free(&bytes), aza_free(&out), zip_free(&made);
}

int main(void) {
  RUN(unpacks_as_zlib_does);
  RUN(unpacks_noise);
  RUN(finds_its_files);
  RUN(reads_what_is_left);
  RUN(sizes_that_lie);
  RUN(is_no_archive);
  RUN(survives_damage);
  return DONE();
}
