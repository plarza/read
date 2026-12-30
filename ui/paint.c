// Colours and type, and a page of a book onto the screen: its letters from their outlines, its pictures and a PDF's pages as plates made on other threads.
#include "app.h"
#include "base/task.h"

// ---- colours

static float linear(float v) { return v <= .04045f ? v / 12.92f : powf((v + .055f) / 1.055f, 2.4f); }
static float light_of(Color c) { return .2126f * linear(c.r) + .7152f * linear(c.g) + .0722f * linear(c.b); }
static float contrast(Color a, Color b) {
  float x = light_of(a), y = light_of(b);
  return (maxf(x, y) + .05f) / (minf(x, y) + .05f);
}
// The accent as it was picked, darker or lighter only as far as it must be to be read on the ground.
static Color readable(uint32_t rgb, Color ground, bool dark) {
  static struct { uint32_t rgb, ground; Color is; } was;
  uint32_t on_ = (uint32_t)(ground.r * 255) << 16 | (uint32_t)(ground.g * 255) << 8 | (uint32_t)(ground.b * 255) | 1u << 24;
  if (was.rgb == rgb && was.ground == on_) return was.is;
  Color c = RGB(rgb);
  for (int i = 0; i < 64 && contrast(c, ground) < 4.5f; i++) {
    float to = dark ? 1 : 0, by = 1 / 32.f;
    c = (Color){mixf(c.r, to, by), mixf(c.g, to, by), mixf(c.b, to, by), 1};
  }
  was = (typeof(was)){rgb, on_, c};
  return c;
}
Color role(Role r) {
  static const uint32_t light[] = {0x1d1d1f, 0x606066, 0xb4b4ba, 0xffffff, 0xefeff2, 0x000000, 0, 0xc4231a, 0},
                        black[] = {0xf5f5f7, 0xa1a1a8, 0x5a5a61, 0x000000, 0x1d1d21, 0xffffff, 0, 0xff5f57, 0},
                        dim[] = {0xf5f5f7, 0xa1a1a8, 0x636369, 0x18181a, 0x26262a, 0xffffff, 0, 0xff5f57, 0};
  const uint32_t *all = !on.dark ? light : on.black ? black : dim;
  bool plain = on.accent == 0xffffff;
  if (r == LINE) return fade(RGB(all[LINE]), on.dark ? 0x1f / 255.f : 0x1a / 255.f);
  if (r == ACCENT) return plain ? RGB(all[INK]) : readable(on.accent, RGB(all[GROUND]), on.dark);
  if (r == ON_ACCENT) return plain ? RGB(all[GROUND]) : contrast(WHITE, role(ACCENT)) >= 3 ? WHITE : BLACK;
  return RGB(all[r]);
}
const Color tints[READ_TINTS] = {{1, 0xd6 / 255.f, 0x0a / 255.f, 1}, {0x34 / 255.f, 0xc7 / 255.f, 0x59 / 255.f, 1}, {0x0a / 255.f, 0x84 / 255.f, 1, 1}, {1, 0x37 / 255.f, 0x5f / 255.f, 1}, {0xbf / 255.f, 0x5a / 255.f, 0xf2 / 255.f, 1}};
const char *const tint_names[READ_TINTS] = {"Yellow", "Green", "Blue", "Pink", "Purple"};

// ---- type

TextStyle type(float size, float weight, Role r) { return (TextStyle){.size = size, .weight = weight, .color = role(r)}; }
TextStyle within(TextStyle t, float max) {
  t.max = maxf(max, 1);
  return t;
}
TextStyle in_middle(TextStyle t) {
  t.flags |= TEXT_CENTER;
  return t;
}
TextStyle at_right(TextStyle t) {
  t.flags |= TEXT_RIGHT;
  return t;
}
TextStyle numbers(TextStyle t) {
  t.flags |= TEXT_DIGITS;
  return t;
}

// What is said in a frame is good until the next one is drawn: there is room for two, in turn.
static AzaArena rooms[2];
static int room_now;
const char *kept(const char *s) {
  size_t n = strlen(s);
  return memcpy(aza_put(&rooms[room_now], n + 1), s, n + 1);
}
const char *kept_format(const char *format, ...) {
  va_list args, again;
  va_start(args, format);
  va_copy(again, args);
  int n = vsnprintf(NULL, 0, format, args);
  char *to = aza_put(&rooms[room_now], (size_t)(n > 0 ? n : 0) + 1);
  vsnprintf(to, (size_t)(n > 0 ? n : 0) + 1, format, again);
  va_end(again), va_end(args);
  return to;
}

// ---- pictures and PDF pages, made elsewhere

enum { TILE = 512, UNSEEN = 4, HANDS = 4 };                    // pixels of a tile; frames that what was asked for may be out of sight; threads
// What a plate that was asked for is made of. The leaf or the picture is held until it is drawn.
typedef struct Job { struct Job *next; uint64_t key; int w, h; const ReadPicture *picture; const ReadLeaf *leaf; ReadBox part; uint32_t ink, seen; } Job;
static struct { Job *first; int hands; } jobs;                // with az_lock held; the last asked for is made first
static AzaPool *pool;
static Job want;                                              // what the plate that is being asked for is of
static uint32_t frame_no;

static uint64_t mixed(uint64_t k) {
  k = (k ^ k >> 32) * 0xD6E8FEB86659FD93;
  k = (k ^ k >> 32) * 0xD6E8FEB86659FD93;
  return k ^ k >> 32;
}
static void job_end(Job *j) {
  if (j->picture) aza_snap_drop(j->picture);
  if (j->leaf) aza_snap_drop(j->leaf);
  free(j);
}
static void work(void *context) {
  (void)context;
  while (true) {
    az_lock();
    Job *j = jobs.first;
    if (j) jobs.first = j->next;
    else jobs.hands--;
    az_unlock();
    if (!j) return;
    size_t stride;
    uint8_t *room = az_plate_room(j->w, j->h, &stride);
    bool good = room && (j->picture ? read_picture_draw(j->picture, room, j->w, j->h, stride, j->ink) : read_pdf_draw(j->leaf, j->part, room, j->w, j->h, stride, NULL));
    if (!good) az_plate_room_free(room, j->w, j->h);
    az_plate_filled(j->key, j->w, j->h, good ? room : NULL);
    job_end(j);
  }
}
static void wanted(uint64_t key, int w, int h) {
  Job *j = aza_alloc(sizeof *j);
  *j = want;
  j->key = key, j->w = w, j->h = h, j->next = jobs.first, j->seen = frame_no;
  if (j->picture) aza_snap_hold(j->picture);
  if (j->leaf) aza_snap_hold(j->leaf);
  jobs.first = j;
  if (!pool) pool = aza_pool_new("read plates", HANDS);
  if (jobs.hands < HANDS && aza_run(pool, work, NULL)) jobs.hands++;
}
// One that is still waiting is still wanted.
static bool plate(uint64_t key, int w, int h, AzPlate p) {
  for (Job *j = jobs.first; j; j = j->next)
    if (j->key == key) j->seen = frame_no;
  az_plate_wanted = wanted;
  return az_plate(key, w, h, p);
}

// ---- a page

// Laid out at its own size, from the page's corner, whatever size it is seen at: at another it is a card. `at`: where the corner stands, or nothing in a card.
typedef struct { Vec2 at; Vec2 stands; float px, k, alpha, scale; const ReadPaper *paper; Rect seen; } Painting;   // stands: that on the screen; px: a pixel, in points; k: how much what is drawn keeps to whole pixels

// At rest a line's foot and a rule stand on a pixel's edge. On the way there from another size they come to it by and by.
static float whole(const Painting *p, float v) { return p->k > 0 ? mixf(v, roundf(v / p->px) * p->px, p->k) : v; }
static Color painted(const Painting *p, uint32_t rgb, float alpha) { return fade(RGB(rgb & 0xffffff), alpha * p->alpha); }

static void glyphs(void *context, const void *font, const ReadGlyph *g, int32_t count, float x, float y, float stretch, bool turned, uint32_t color) {
  static_assert(sizeof(ReadGlyph) == sizeof(AzGlyph) && offsetof(ReadGlyph, x) == offsetof(AzGlyph, x) && offsetof(ReadGlyph, y) == offsetof(AzGlyph, y));
  const Painting *p = context;
  az_glyphs(font, (const AzGlyph *)g, count, p->at.x + (turned ? whole(p, x) : x), p->at.y + (turned ? y : whole(p, y)), stretch, turned, painted(p, color, 1));
}
static void box(void *context, ReadBox r, float radius, uint32_t color, float alpha) {
  const Painting *p = context;
  float x0 = r.x, y0 = r.y, x1 = r.x + r.w, y1 = r.y + r.h;
  if (radius <= 0) {                                          // a rule or a table's line is never less than a pixel, and never between two
    x0 = whole(p, x0), y0 = whole(p, y0);
    x1 = x0 + maxf(whole(p, r.w), p->px), y1 = y0 + maxf(whole(p, r.h), p->px);
  }
  az_marker((Rect){p->at.x + x0, p->at.y + y0, x1 - x0, y1 - y0}, radius, painted(p, color, alpha));
}

// How close a page is looked at, as far as its plates know: they are made anew once it has rested, and those that were there stand until the new ones do.
typedef struct { uint64_t key; float now, shown; double since; uint32_t seen; } Closer;
static Closer closer[64];
static Closer *closer_of(uint64_t key, float scale) {
  Closer *c = closer;
  for (int i = 0; i < 64; i++) {
    if (closer[i].key == key) {
      c = closer + i;
      break;
    }
    if (closer[i].seen < c->seen) c = closer + i;
  }
  float to = scale > 1.03f ? scale : 1;
  if (c->key != key) *c = (Closer){.key = key, .now = to, .shown = 1, .since = az_time()};
  if (c->now != to) c->now = to, c->since = az_time();
  c->seen = frame_no;
  if (to == 1) c->shown = 1;
  return c;
}
static bool rested(const Closer *c) {
  float left = (float)(c->since + 1 / 8.0 - az_time());
  if (left > 0) az_wake_in(left);
  return left <= 0;
}

static void picture(void *context, const ReadPicture *what, ReadBox r, float dim) {
  const Painting *p = context;
  if (what->kind == READ_RULE || r.w < p->px || r.h < p->px) return;   // a rule is a box
  if (what->kind == READ_SOUND) return media_draw(what, (Rect){p->at.x + r.x, p->at.y + r.y, r.w, r.h}, painted(p, p->paper->ink, 1));
  uint64_t key = what->key;
  uint32_t ink = 0;
  if (what->kind != READ_IMAGE) ink = p->paper->ink & 0xffffff, key = mixed(key ^ mixed(ink + 1));   // it may be drawn in the text's own colour
  key |= 1;
  Closer *c = closer_of(key, p->scale);
  AzPlate how = {.r = {p->at.x + whole(p, r.x), p->at.y + whole(p, r.y), roundf(r.w / p->px) * p->px, roundf(r.h / p->px) * p->px}, .part = {0, 0, 1, 1}, .alpha = p->alpha, .dim = dim};
  want = (Job){.picture = what, .ink = ink};
  if (c->now != c->shown && rested(c)) c->shown = c->now;     // the one that is there stands until the larger one is
  float most = 4096 / (maxf(r.w, r.h) / p->px), times = clampf(c->shown, 1, maxf(most, 1));
  plate(key, (int)lroundf(r.w / p->px * times), (int)lroundf(r.h / p->px * times), how);
  if (what->kind == READ_VIDEO) media_draw(what, (Rect){p->at.x + r.x, p->at.y + r.y, r.w, r.h}, painted(p, p->paper->ink, 1));
}

// Where two tiles meet is a pixel's edge on the screen: nothing shows between them, and at rest a tile's pixels are the screen's.
static float edge(const Painting *p, float v, int down) {
  float from = (down ? p->stands.y : p->stands.x) - (down ? p->at.y : p->at.x) * p->scale;
  return (roundf((from + v * p->scale) / p->px) * p->px - from) / p->scale;
}
// The part of a page that a tile is, `i`, `j`, of a page made `times` as large; draws it, or only asks for it.
static bool tile(const Painting *p, const ReadLeaf *l, uint64_t key, Rect r, float times, int i, int j, float dim, bool show) {
  int w = (int)lroundf(r.w / p->px * times), h = (int)lroundf(r.h / p->px * times), x = i * TILE, y = j * TILE, wide = w - x < TILE ? w - x : TILE, high = h - y < TILE ? h - y : TILE;
  float fw = (float)w, fh = (float)h, u0 = (float)x / fw, v0 = (float)y / fh, u1 = (float)(x + wide) / fw, v1 = (float)(y + high) / fh;
  want = (Job){.leaf = l, .part = {u0, v0, u1 - u0, v1 - v0}};
  uint64_t its = mixed(key ^ mixed((uint64_t)w << 32 | (uint64_t)h) ^ mixed((uint64_t)j << 32 | (uint64_t)(i + 1))) | 1;
  float x0 = edge(p, r.x + r.w * u0, 0), y0 = edge(p, r.y + r.h * v0, 1);
  Rect at = {x0, y0, edge(p, r.x + r.w * u1, 0) - x0, edge(p, r.y + r.h * v1, 1) - y0};
  if (plate(its, wide, high, (AzPlate){.r = at, .part = {0, 0, 1, 1}, .alpha = show ? p->alpha : 0, .dim = dim})) return true;
  if (!show) return false;
  int bw = (int)lroundf(r.w / p->px), bh = (int)lroundf(r.h / p->px);   // until it is here, that part of the whole page: ink lies over paper once, never twice
  want = (Job){.leaf = l, .part = {0, 0, 1, 1}};
  plate(key, bw, bh, (AzPlate){.r = at, .part = {u0, v0, u1, v1}, .alpha = p->alpha, .dim = dim});
  return false;
}
// Whether all of the page that is seen is here so close; `show`: draws it too, and asks for what is just beside it.
static bool tiles(const Painting *p, const ReadLeaf *l, uint64_t key, Rect r, float times, float dim, bool show) {
  float one = TILE * p->px / times;                           // a tile, in points
  int across = (int)ceilf(roundf(r.w / p->px * times) / TILE), down = (int)ceilf(roundf(r.h / p->px * times) / TILE);
  float x = p->seen.x + p->at.x - r.x, y = p->seen.y + p->at.y - r.y;
  int i0 = (int)floorf(x / one), i1 = (int)ceilf((x + p->seen.w) / one), j0 = (int)floorf(y / one), j1 = (int)ceilf((y + p->seen.h) / one);
  bool all = true;
  for (int j = j0 - show; j < j1 + show; j++)
    for (int i = i0 - show; i < i1 + show; i++) {
      if (i < 0 || j < 0 || i >= across || j >= down) continue;
      bool in = i >= i0 && i < i1 && j >= j0 && j < j1;
      all &= tile(p, l, key, r, times, i, j, dim, show && in) || !in;
    }
  return all;
}
static void page(void *context, const ReadLeaf *l, ReadBox b, float dim) {
  const Painting *p = context;
  if (b.w < p->px || b.h < p->px) return;
  uint64_t key = mixed(read_pdf_key(l)) | 1;
  Closer *c = closer_of(key, p->scale);
  Rect r = {p->at.x + whole(p, b.x), p->at.y + whole(p, b.y), roundf(b.w / p->px) * p->px, roundf(b.h / p->px) * p->px};
  if (c->now != c->shown && c->now > 1 && rested(c) && tiles(p, l, key, r, c->now, dim, false)) c->shown = c->now;
  if (c->shown > 1) return (void)tiles(p, l, key, r, c->shown, dim, true);
  want = (Job){.leaf = l, .part = {0, 0, 1, 1}};
  plate(key, (int)lroundf(r.w / p->px), (int)lroundf(r.h / p->px), (AzPlate){.r = r, .part = {0, 0, 1, 1}, .alpha = p->alpha, .dim = dim});
}

void sheet_draw(const ReadLeaf *l, const ReadPaper *paper, const ReadMark *marks, int32_t count, Sheet at) {
  if (!l || at.alpha <= 0 || at.scale <= 0 || at.seen.w <= 0 || at.seen.h <= 0) return;
  Painting p = {.px = 1 / on.scale, .k = clampf(1 - fabsf(at.scale - 1) * 64, 0, 1), .alpha = minf(at.alpha, 1), .scale = at.scale, .paper = paper, .seen = at.seen};
  Vec2 corner = p.stands = (Vec2){whole(&p, at.x), whole(&p, at.y)};           // the page goes as one: a line never moves against the next
  Rect seen = {corner.x + at.seen.x * at.scale, corner.y + at.seen.y * at.scale, at.seen.w * at.scale, at.seen.h * at.scale};
  ReadPainter to = {.context = &p, .glyphs = glyphs, .box = box, .picture = picture, .page = page};
  int card = -1;
  if (at.scale == 1) p.at = corner, az_clip(seen);
  else card = az_card_begin();
  l->way->draw(l, &to, paper, (ReadBox){at.seen.x, at.seen.y, at.seen.w, at.seen.h}, marks, count);
  if (card < 0) az_unclip();
  else az_card_end(card, seen, 0, at.scale, corner);
}

void sheets_frame(void) {
  frame_no++;
  room_now ^= 1;
  aza_arena_free(&rooms[room_now]);
  // What was asked for and isn't seen any more needn't be made: it is asked for again when it is.
  for (Job **j = &jobs.first; *j;) {
    Job *one = *j;
    if (one->seen + UNSEEN >= frame_no) {
      j = &one->next;
      continue;
    }
    *j = one->next;
    az_plate_forget(one->key);
    job_end(one);
  }
}
