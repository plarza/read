// The pictures on the fronts of books, and the bindings of those that have none.
#define Rect MacRect
#include <CoreText/CoreText.h>
#include <ImageIO/ImageIO.h>
#undef Rect
#include "covers.h"
#include "base/unicode.h"
#include <dirent.h>
#include <dispatch/dispatch.h>
#include <fcntl.h>
#include <os/lock.h>
#include <stdatomic.h>
#include <sys/stat.h>
#include <unistd.h>

// ---- what is known of every cover, whether it is in memory or not: its shape and its colour. A small file, read whole before the first frame.

typedef struct { uint64_t key; float shape; uint32_t color; } Known;   // color: 0xffrrggbb, or 0: not known yet
static_assert(sizeof(Known) == 16);
static Known *known;
static uint32_t known_n, known_room;
static os_unfair_lock known_lock = OS_UNFAIR_LOCK_INIT;
static int known_file = -1;
static char folder[900];
static CoverHost to;

static Known *place_of(uint64_t key) {
  uint32_t i = (uint32_t)(key * 0x9E3779B97F4A7C15 >> 32) & (known_room - 1);
  while (known[i].key && known[i].key != key) i = (i + 1) & (known_room - 1);
  return known + i;
}
static void learn(Known k) {
  if (known_n * 2 >= known_room) {
    Known *old = known;
    uint32_t n = known_room;
    known_room = n ? n * 2 : 1024;
    known = aza_alloc_many(known_room, sizeof *known);
    for (uint32_t i = 0; i < n; i++)
      if (old[i].key) *place_of(old[i].key) = old[i];
    free(old);
  }
  Known *at = place_of(k.key);
  known_n += !at->key;
  *at = k;
}
static bool know(uint64_t key, Known *out) {
  os_unfair_lock_lock(&known_lock);
  const Known *k = known_room ? place_of(key) : NULL;
  bool there = k && k->key;
  if (there) *out = *k;
  os_unfair_lock_unlock(&known_lock);
  return there;
}
static void remember(Known k) {
  os_unfair_lock_lock(&known_lock);
  learn(k);
  if (known_file >= 0 && k.color && write(known_file, &k, sizeof k) != sizeof k) close(known_file), known_file = -1;   // the disk is full: it is asked again next time
  os_unfair_lock_unlock(&known_lock);
}
static uint32_t packed(Color c) { return 0xff000000u | (uint32_t)lroundf(c.r * 255) << 16 | (uint32_t)lroundf(c.g * 255) << 8 | (uint32_t)lroundf(c.b * 255); }

// ---- the layers. Three sizes of each, by how many pixels it is seen at; the next smaller one stands in for a large one that is on its way.

enum { MOST = 256, SIZES = 3, JOBS = 128, WORKERS = 4 };
typedef enum { GREAT, LARGE, SMALL } Grade;
typedef enum { EMPTY, ASKED, HERE, NONE } State;
typedef struct {
  _Atomic uint64_t key;
  _Atomic uint32_t state;
  uint32_t seen;
  bool quick;                                                 // it was kept, and is only read
  double asked, born;                                         // born: when it was first seen here; below 0: not yet
} Slot;
static Slot slots[SIZES][MOST];
static uint32_t frame_no = 1;
static double frame_at = -1;
static _Atomic uint32_t turn = 1;                             // what is known of a book holds for one of these
static Slot *wanted[128];                                     // what this frame shows, and isn't here yet
static int wanted_n;
static bool looked_at;
static bool bare = true;                                      // nothing of them was ever shown, or their memory was taken

typedef enum { COVER, BINDING, FACE } Kind;
typedef struct { Kind kind; uint64_t key; int layer; Grade size; float shape; char *file, *id, *title, *author; } Job;
static Job jobs[JOBS];
static int job_n, workers;
static os_unfair_lock job_lock = OS_UNFAIR_LOCK_INIT;

static int first_layer(Grade s) { return s == GREAT ? AZ_FULL : s == SMALL ? AZ_SMALL : 0; }
static int side_of(Grade s) { return s == GREAT ? AZ_GREAT : s == LARGE ? AZ_COVER : AZ_THUMB; }
static int room_for(Grade s) {
  int n = s == GREAT ? az_covers.great : s == LARGE ? az_covers.large : az_covers.small;
  return n < MOST ? n : MOST;
}
static Slot *slot_at(int layer) { return layer >= AZ_FULL ? &slots[GREAT][layer - AZ_FULL] : layer >= AZ_SMALL ? &slots[SMALL][layer - AZ_SMALL] : &slots[LARGE][layer]; }
static void file_of(uint64_t key, Grade s, char out[1024]) { snprintf(out, 1024, "%s/%016llx-%d", folder, (unsigned long long)key, side_of(s)); }

void covers_here(int layer, uint64_t key, const Color *edge) {
  Slot *s = slot_at(layer);
  Known k = {};
  if (edge && !know(key, &k)) k = (Known){.key = key, .shape = 1};   // a binding, or a face: what matters is that it was made
  if (edge && !k.color) k.color = packed(*edge), remember(k);
  if (!edge) remember((Known){.key = key, .shape = -1}), atomic_fetch_add(&turn, 1);   // it is no picture: the book is bound here
  if (atomic_load(&s->key) == key) atomic_store(&s->state, edge ? HERE : NONE);
  az_wake();
}

static CFURLRef url_of(const char *file) { return CFURLCreateFromFileSystemRepresentation(NULL, (const uint8_t *)file, (CFIndex)strlen(file), false); }
static float shape_in(const char *file) {                     // read from its head, without decoding it
  float shape = 0;
  CFURLRef url = url_of(file);
  CGImageSourceRef s = url ? CGImageSourceCreateWithURL(url, NULL) : NULL;
  CFDictionaryRef is = s ? CGImageSourceCopyPropertiesAtIndex(s, 0, NULL) : NULL;
  if (is) {
    double w = 0, h = 0;
    int way = 1;
    CFNumberRef n;
    if ((n = CFDictionaryGetValue(is, kCGImagePropertyPixelWidth))) CFNumberGetValue(n, kCFNumberDoubleType, &w);
    if ((n = CFDictionaryGetValue(is, kCGImagePropertyPixelHeight))) CFNumberGetValue(n, kCFNumberDoubleType, &h);
    if ((n = CFDictionaryGetValue(is, kCGImagePropertyOrientation))) CFNumberGetValue(n, kCFNumberIntType, &way);
    if (w > 0 && h > 0) shape = (float)(way > 4 ? h / w : w / h);
    CFRelease(is);
  }
  if (s) CFRelease(s);
  if (url) CFRelease(url);
  return shape;
}
static CGContextRef canvas(int n) {
  CGColorSpaceRef rgb = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
  CGContextRef c = CGBitmapContextCreate(NULL, n, n, 8, 0, rgb, (CGBitmapInfo)kCGImageAlphaNoneSkipLast);
  CGColorSpaceRelease(rgb);
  return c;
}
static CGImageRef made(const Job *j) {
  int n = side_of(j->size);
  CGContextRef c = canvas(n);
  if (!c) return NULL;
  bool there = true;
  if (j->kind == BINDING) {
    CGContextScaleCTM(c, n / (j->shape * 1024.), n / 1024.);
    cloth_paint(c, j->shape * 1024, 1024, j->id, j->title, j->author);
  } else {
    CFURLRef url = url_of(j->file);
    CGImageSourceRef s = url ? CGImageSourceCreateWithURL(url, NULL) : NULL;
    int most = (int)ceilf((float)n * fmaxf(j->shape, 1 / fmaxf(j->shape, .01f)));   // its shorter side fills the square
    if (j->kind == COVER) most = (int)fminf((float)most, (float)n * 1.5f);
    CFNumberRef many = CFNumberCreate(NULL, kCFNumberIntType, &most);
    CFTypeRef keys[] = {kCGImageSourceCreateThumbnailFromImageAlways, kCGImageSourceCreateThumbnailWithTransform, kCGImageSourceShouldCacheImmediately, kCGImageSourceThumbnailMaxPixelSize}, is[] = {kCFBooleanTrue, kCFBooleanTrue, kCFBooleanTrue, many};
    CFDictionaryRef how = CFDictionaryCreate(NULL, (const void **)keys, (const void **)is, 4, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CGImageRef image = s ? CGImageSourceCreateThumbnailAtIndex(s, 0, how) : NULL;
    there = image != NULL;
    if (image) {
      double w = (double)CGImageGetWidth(image), h = (double)CGImageGetHeight(image), k = j->kind == FACE ? n / fmin(w, h) : 0;
      CGContextSetRGBFillColor(c, 1, 1, 1, 1);                // one that is clear in places is printed on white
      CGContextFillRect(c, CGRectMake(0, 0, n, n));
      CGContextSetInterpolationQuality(c, kCGInterpolationHigh);
      CGContextDrawImage(c, j->kind == FACE ? CGRectMake((n - w * k) / 2, (n - h * k) / 2, w * k, h * k) : CGRectMake(0, 0, n, n), image);
      CGImageRelease(image);
    }
    CFRelease(how), CFRelease(many);
    if (s) CFRelease(s);
    if (url) CFRelease(url);
  }
  CGImageRef out = there ? CGBitmapContextCreateImage(c) : NULL;
  CGContextRelease(c);
  return out;
}
static void job_end(Job *j) { free(j->file), free(j->id), free(j->title), free(j->author); }
// The last one asked for is made first: in a fling those before it are out of sight by now.
static void work(void *nothing) {
  (void)nothing;
  for (;;) {
    os_unfair_lock_lock(&job_lock);
    if (!job_n) {
      workers--;
      os_unfair_lock_unlock(&job_lock);
      return;
    }
    Job j = jobs[--job_n];
    os_unfair_lock_unlock(&job_lock);
    if (j.kind == COVER && j.shape <= 0 && (j.shape = shape_in(j.file)) > 0) remember((Known){j.key, j.shape, 0});   // nobody has looked at it yet
    CGImageRef image = made(&j);
    char file[1024];
    file_of(j.key, j.size, file);
    if (image) to.give(j.layer, j.key, file, image), CGImageRelease(image);
    else covers_here(j.layer, j.key, NULL);
    job_end(&j);
  }
}
static void enqueue(Job j) {
  os_unfair_lock_lock(&job_lock);
  if (job_n == JOBS) {                                        // the one that waits longest is let go of; seen again it is asked for again
    Slot *s = slot_at(jobs[0].layer);
    atomic_store(&s->key, 0), atomic_store(&s->state, EMPTY);
    job_end(jobs);
    memmove(jobs, jobs + 1, sizeof *jobs * --job_n);
  }
  jobs[job_n++] = j;
  bool more = workers < WORKERS;
  workers += more;
  os_unfair_lock_unlock(&job_lock);
  if (more) dispatch_async_f(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), NULL, work);
}

// What a picture is of.
typedef struct { uint64_t key; Kind kind; const ReadBook *book; const char *file; float shape; Color color; bool colored; } Of;   // file: only of a face; a cover's is looked up when it is made

static void frame(void) {
  if (frame_at == az_time()) return;
  frame_at = az_time();
  frame_no++;
}
static Slot *slot_for(const Of *of, Grade size, bool want, int *layer) {
  Slot *all = slots[size], *oldest = NULL;
  int n = room_for(size);
  for (int i = 0; i < n; i++) {
    State state = (State)atomic_load(&all[i].state);
    if (atomic_load(&all[i].key) == of->key) {
      all[i].seen = frame_no;
      *layer = i + first_layer(size);
      return all + i;
    }
    bool open = state != ASKED && all[i].seen + 1 < frame_no;  // one on its way keeps its place, and so does what was on the last frame
    if (open && (!oldest || all[i].seen < oldest->seen)) oldest = all + i;
  }
  if (!oldest || !want || !to.kept) return NULL;
  *layer = (int)(oldest - all) + first_layer(size);
  atomic_store(&oldest->key, of->key);
  atomic_store(&oldest->state, ASKED);
  oldest->seen = frame_no, oldest->asked = az_time(), oldest->born = -1;
  char file[1024];
  file_of(of->key, size, file);
  if ((oldest->quick = to.kept(*layer, of->key, file))) return oldest;
  const char *from = of->file;
  if (of->kind == COVER) from = of->book->cover && read_library_file(library, of->book->cover, file) ? file : "";
  Job j = {.kind = of->kind, .key = of->key, .layer = *layer, .size = size, .shape = of->shape, .file = from ? strdup(from) : NULL};
  if (of->book) j.id = strdup(of->book->id), j.title = strdup(of->book->title ? of->book->title : ""), j.author = strdup(of->book->author ? of->book->author : "");
  enqueue(j);
  return oldest;
}
static Grade size_for(float high) {                            // so many points high; a twelfth over is still sharp
  float pixels = high * on.scale;
  return pixels > AZ_COVER * 1.125f ? GREAT : pixels > AZ_THUMB * 1.125f ? LARGE : SMALL;
}
static AzCover cover_of(const Of *of, float high, bool want) {
  frame();
  AzCover c = {-1, 1, of->color};
  Grade size = size_for(high);
  Slot *coming = NULL;
  looked_at |= want;
  for (int s = (int)size; s < SIZES; s++) {
    int layer = -1;
    Slot *slot = slot_for(of, (Grade)s, want && (s == (int)size || s == SMALL), &layer);
    if (slot && atomic_load(&slot->state) == ASKED && (slot->quick || bare)) coming = slot;
    if (!slot || atomic_load(&slot->state) != HERE) continue;
    if (slot->born < 0) slot->born = az_time() - slot->asked < 1 / 32.0 ? 0 : az_time();   // what comes as soon as it is wanted is simply there
    float in = clampf((float)(az_time() - slot->born) / .128f, 0, 1);
    if (s != SMALL && in < 1) {                               // a sharper one takes over once it is whole: it is the same picture
      int under = -1;
      Slot *w = slot_for(of, SMALL, false, &under);
      if (w && atomic_load(&w->state) == HERE) in = 1;
    }
    if (in < 1) on.moving = true;
    return (AzCover){layer, in, of->color};
  }
  if (want && coming && wanted_n < 128) wanted[wanted_n++] = coming;
  return c;
}
// The kept ones come within a millisecond or two, and the frame waits for them: nothing pops in. The first frame waits for all, also for what is made now, the first time ever.
void books_wait(void) {
  double from = (double)aza_ticks_ms(), most = bare ? 256 : 8;
  for (int i = 0; i < wanted_n && to.wait;) {
    if (atomic_load(&wanted[i]->state) != ASKED) i++;
    else if ((double)aza_ticks_ms() - from >= most) break;
    else if (bare) usleep(512);
    else to.wait(1 / 512.0);
  }
  bare &= !looked_at;
  wanted_n = 0;
}

// ---- books

// The covers bound here: bump when they look different, and they are made anew.
enum { EDITION = 1 };
static uint64_t key_of(const char *a, const char *b, const char *c, uint64_t salt) {
  uint64_t h = salt;
  for (int i = 0; i < 3; i++) h = (h ^ aza_hash(aza_str(((const char *[]){a, b, c})[i] ? ((const char *[]){a, b, c})[i] : ""))) * 0x9E3779B97F4A7C15, h ^= h >> 29;
  return h ? h : 1;
}
typedef enum { STAMPED, LABELLED, MODERN, BANDED, BINDINGS } Binding;
typedef struct { uint32_t cloth, ink, paper; bool foil; } Dye;
static const Dye dyes[] = {
    {0x6b2328, 0xd9b571, 0xefe4cd, true},  {0x24453a, 0xd3b06a, 0xece4d0, true},  {0x22314f, 0xcfd3d8, 0xeae5d6, true},  {0xbd8a34, 0x2b1d10, 0xf3e9d2, false},
    {0x4c6478, 0xf1e8d5, 0xefe8d8, false}, {0x47293f, 0xdcae93, 0xeee3d3, true},  {0xa4522f, 0xf6ead6, 0xf4e9d5, false}, {0x7c8b70, 0x20271c, 0xece7d5, false},
    {0x2d2d30, 0xd6b878, 0xe9e2d2, true},  {0xd5c8ae, 0x6a2a23, 0xf3ecdc, false}, {0x20545a, 0xf0e4c9, 0xeae4d2, false}, {0x7f3049, 0xf3e2cf, 0xf0e4d4, false},
    {0xb59868, 0x2a2216, 0xf1e8d3, false}, {0xc08d82, 0x3a1c20, 0xf3e8dd, false}, {0x2e4189, 0xf2ead9, 0xece8dc, false}, {0x3b4a2f, 0xd9c48c, 0xebe5d0, true},
};
static uint32_t chance(const char *id) {                      // the same for the same book, wherever it is
  uint64_t h = aza_hash(aza_str(id));
  h = (h ^ h >> 32) * 0xD6E8FEB86659FD93;
  return (uint32_t)(h >> 40);
}
static const Dye *dye_of(const char *id) { return dyes + (chance(id) & 15); }
static Binding binding_of(const char *id) { return (Binding)(chance(id) >> 4 & 3); }
static float binding_shape(const char *id) { return (const float[]){.65f, .67f, .63f, .66f}[binding_of(id)]; }

// Looked up once for each book of a snapshot: where a file lies is a question to the disk.
enum { LOOKED = 1024 };
static struct { const ReadBook *book; uint32_t turn; Of of; } looked[LOOKED];
void covers_fresh(void) { atomic_fetch_add(&turn, 1); }
static Of look_up(const ReadBook *b) {
  char path[1024];
  Of of = {.book = b, .kind = COVER, .color = role(CARD)};
  if (b->cover && *b->cover && read_library_file(library, b->cover, path)) {
    of.key = key_of(b->cover, NULL, NULL, 1);
    Known k;
    bool there = know(of.key, &k);
    if (!there) {
      k = (Known){of.key, shape_in(path), 0};
      if ((there = k.shape > 0)) remember(k);                 // else it is no picture at all
    }
    of.shape = k.shape;
    if (there && k.shape > 0) return of;
  }
  of.key = key_of(b->id, b->title, b->author, EDITION), of.kind = BINDING;
  of.shape = binding_shape(b->id), of.color = RGB(dye_of(b->id)->cloth), of.colored = true;
  return of;
}
static const Of *of_book(const ReadBook *b) {
  typeof(*looked) *at = looked + ((uintptr_t)b / sizeof *b & (LOOKED - 1));
  if (at->book != b || at->turn != turn) at->book = b, at->turn = turn, at->of = look_up(b);
  Known k;
  if (!at->of.colored && know(at->of.key, &k) && k.color) at->of.color = RGB(k.color), at->of.colored = true;
  if (!at->of.colored) at->of.color = role(CARD);             // the theme may have changed
  return &at->of;
}
// One that was never seen is made while there is nothing else to do, and kept. False: there was no need.
bool book_prepare(const ReadBook *b) {
  Known k;
  char path[1024];
  uint64_t key = b->cover && *b->cover ? key_of(b->cover, NULL, NULL, 1) : 0;
  if (to.kept && key && !know(key, &k) && read_library_file(library, b->cover, path)) {   // its shape is in its file, and no frame waits for that
    int at;
    return slot_for(&(Of){.key = key, .kind = COVER, .book = b, .color = role(CARD)}, SMALL, true, &at) != NULL;
  }
  const Of *of = of_book(b);
  char file[1024];
  if (!to.kept || (know(of->key, &k) && k.color)) return false;
  file_of(of->key, SMALL, file);
  if (aza_exists(file)) return false;
  int layer;
  return slot_for(of, SMALL, true, &layer) != NULL;
}
float book_shape(const ReadBook *b) {
  return clampf(of_book(b)->shape, .5f, 1.625f);
}
Color book_color(const ReadBook *b) {
  return of_book(b)->color;
}
// As thick as it is long: 2048 letters to a page. One whose words nobody has read yet goes by its file: of an EPUB a novel is about a megabyte, of a PDF ten.
static float thick_of(const ReadBook *b) {
  if (b->units > 0) return az_book_thick(clampf((float)b->units / (2048 * 1024.f), .03125f, 1));
  float mb = (float)b->size / (b->format == READ_PDF_FILE ? 1e7f : 1e6f);
  return az_book_thick(clampf(.30f + .16f * log2f(fmaxf(mb, .125f)), .0625f, 1));
}
AzBook book_of(const ReadBook *b, float high, bool want) {
  const Of *of = of_book(b);
  bool bound = of->kind == BINDING;
  Binding how = binding_of(b->id);
  Color cloth = bound ? of->color : (Color){};
  return (AzBook){.front = cover_of(of, high, want), .shape = clampf(of->shape, .5f, 1.625f), .cloth = cloth, .thick = thick_of(b), .soft = bound ? how >= MODERN : b->format == READ_PDF_FILE,
                  .read = b->started && !b->finished ? (float)clampf((float)b->progress, .02f, .98f) : 0, .page = -1, .paper = RGB(0xf1eadb)};
}
void book_flat(Rect r, const ReadBook *b, float alpha) {
  const Of *of = of_book(b);
  AzCover c = cover_of(of, r.h, true);
  float shape = clampf(of->shape, .5f, 1.625f), w = fminf(r.h * shape, r.w), h = w / shape;
  Rect at = {r.x + (r.w - w) / 2, r.y + (r.h - h) / 2, w, h};
  if (c.layer < 0 || c.in < 1) az_fill(at, 0, fade(of->color, alpha));
  if (c.layer >= 0) az_image(at, 0, c.layer, alpha * c.in);
  az_stroke(at, 0, .5f, fade(role(INK), .12f * alpha));
}
void books_soon(const ReadBook *b, float high) {
  const Of *of = of_book(b);
  int layer;
  frame();
  Grade s = size_for(high);
  if (!slot_for(of, s, false, &layer)) slot_for(of, SMALL, true, &layer);   // the smaller one first: it is there sooner, and stands in
}
static AzCover face_of(const char *file, float high) {
  Of of = {.key = key_of(file, "face", NULL, 1), .kind = FACE, .file = file, .shape = 1, .color = role(CARD)};
  return file && *file ? cover_of(&of, high, true) : (AzCover){-1, 0, of.color};
}
int face_layer(const char *file) { return face_of(file, 64).layer; }
bool face_picture(Rect r, const char *file, float alpha) {
  AzCover c = face_of(file, r.h);
  if (c.layer < 0) return false;
  az_image(r, r.h / 2, c.layer, alpha * c.in);
  return true;
}

// ---- opening and closing

enum { KEPT_MOST = 512 };                                     // megabytes of pictures as the GPU has them; the longest unseen go first
typedef struct { char name[40]; int64_t seen, size; } Old;
static int by_seen(const void *a, const void *b) {
  const Old *p = a, *q = b;
  return (p->seen > q->seen) - (p->seen < q->seen);
}
static void tidy(void *nothing) {
  (void)nothing;
  DIR *d = opendir(folder);
  if (!d) return;
  AZA_LIST(Old) all = {};
  int64_t bytes = 0;
  char path[1024];
  for (struct dirent *e; (e = readdir(d));) {
    struct stat is;
    snprintf(path, sizeof path, "%s/%s", folder, e->d_name);
    if (e->d_name[0] == '.' || !strcmp(e->d_name, "known") || strlen(e->d_name) >= sizeof(Old){}.name || stat(path, &is) || !S_ISREG(is.st_mode)) continue;
    Old o = {.seen = is.st_atimespec.tv_sec, .size = is.st_size};
    snprintf(o.name, sizeof o.name, "%s", e->d_name);
    AZA_PUSH(&all, o);
    bytes += o.size;
  }
  closedir(d);
  if (bytes > (int64_t)KEPT_MOST << 20) {
    qsort(all.items, all.count, sizeof(Old), by_seen);
    for (size_t i = 0; i < all.count && bytes > (int64_t)KEPT_MOST * 3 / 4 << 20; i++) {
      snprintf(path, sizeof path, "%s/%s", folder, all.items[i].name);
      if (!unlink(path)) bytes -= all.items[i].size;
    }
  }
  free(all.items);
}
void covers_open(const char *where, CoverHost h) {
  to = h;
  snprintf(folder, sizeof folder, "%s", where);
  aza_make_folders(folder, NULL);
  char path[1024];
  snprintf(path, sizeof path, "%s/known", folder);
  AzaBuf all = {};
  aza_read_file(&all, path, NULL);
  os_unfair_lock_lock(&known_lock);
  for (size_t i = 0; i + sizeof(Known) <= all.length; i += sizeof(Known)) {
    Known k;
    memcpy(&k, all.at + i, sizeof k);
    if (k.key && k.shape > 0 && k.shape < 64) learn(k);       // a line that was cut short, or isn't ours
  }
  if (known_file >= 0) close(known_file);
  known_file = open(path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
  if (known_file >= 0 && all.length % sizeof(Known) && ftruncate(known_file, (off_t)(all.length - all.length % sizeof(Known)))) close(known_file), known_file = -1;
  os_unfair_lock_unlock(&known_lock);
  aza_free(&all);
  dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW, 16 * (int64_t)NSEC_PER_SEC), dispatch_get_global_queue(QOS_CLASS_BACKGROUND, 0), NULL, tidy);
}
void covers_forget(void) {
  bare = true, looked_at = false;
  for (int s = 0; s < SIZES; s++)
    for (int i = 0; i < MOST; i++)
      if (atomic_load(&slots[s][i].state) != ASKED) atomic_store(&slots[s][i].key, 0), atomic_store(&slots[s][i].state, EMPTY);
}
void covers_close(void) {
  covers_forget();
  covers_fresh();
  frame_at = -1;
}

// ---- bindings

static void ink(CGContextRef c, uint32_t rgb, double a) {
  CGContextSetRGBFillColor(c, (rgb >> 16 & 255) / 255., (rgb >> 8 & 255) / 255., (rgb & 255) / 255., a);
  CGContextSetRGBStrokeColor(c, (rgb >> 16 & 255) / 255., (rgb >> 8 & 255) / 255., (rgb & 255) / 255., a);
}
typedef struct { const char *font; double size, least, track, step; int lines; double middle; } Hand;   // middle: 0 from the left, .5 in the middle; step: from line to line, of its size
static bool joins(const char *s) {                            // its letters hold on to each other, as Arabic's do: there is no room to be put between them
  for (AzaStr rest = aza_str(s); rest.length;) {
    uint32_t c = aza_take_char(&rest);
    if (c >= 0x590 && c < 0x1200) return true;
  }
  return false;
}
static CTTypesetterRef setter(const char *s, const Hand *h, double size, CFIndex *units) {
  CFStringRef text = CFStringCreateWithCString(NULL, s, kCFStringEncodingUTF8), name = CFStringCreateWithCString(NULL, h->font, kCFStringEncodingUTF8);
  CTFontRef f = CTFontCreateWithName(name, size, NULL);
  double track = joins(s) ? 0 : h->track * size;
  CFNumberRef kern = CFNumberCreate(NULL, kCFNumberDoubleType, &track);
  const void *keys[] = {kCTFontAttributeName, kCTKernAttributeName, kCTForegroundColorFromContextAttributeName}, *is[] = {f, kern, kCFBooleanTrue};
  CFDictionaryRef how = CFDictionaryCreate(NULL, keys, is, 3, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
  CFAttributedStringRef a = CFAttributedStringCreate(NULL, text ? text : CFSTR(""), how);
  CTTypesetterRef t = CTTypesetterCreateWithAttributedString(a);
  *units = text ? CFStringGetLength(text) : 0;
  CFRelease(a), CFRelease(how), CFRelease(kern), CFRelease(f), CFRelease(name);
  if (text) CFRelease(text);
  return t;
}
static void line_at(CTTypesetterRef t, CFRange r, double track, CGContextRef c, double x, double y, double middle) {
  CTLineRef l = CTTypesetterCreateLine(t, r);
  double w = CTLineGetTypographicBounds(l, NULL, NULL, NULL) - CTLineGetTrailingWhitespaceWidth(l) - track;
  CGContextSetTextPosition(c, x - w * middle, y);
  CTLineDraw(l, c);
  CFRelease(l);
}
// So wide is its longest word. What is written without spaces may be broken anywhere the typesetter does.
static double longest(CTTypesetterRef t, const char *s) {
  double most = 0;
  AzaStr rest = aza_str(s);
  for (CFIndex at = 0, from = 0; from >= 0;) {
    uint32_t c = rest.length ? aza_take_char(&rest) : 0;
    bool ends = !c || c == ' ' || c == '-' || c == 0x2014 || c == 0x2013 || c >= 0x2e80;
    if (ends && at > from) {
      CTLineRef l = CTTypesetterCreateLine(t, CFRangeMake(from, at - from + (c == '-')));
      most = fmax(most, CTLineGetTypographicBounds(l, NULL, NULL, NULL));
      CFRelease(l);
    }
    at += c > 0xffff ? 2 : 1;
    if (ends) from = c ? at : -1;
  }
  return most;
}
// Broken at so many places at most; how many lines that makes, or 0: it doesn't go in.
static int breaks(CTTypesetterRef t, CFIndex units, double w, int most, CFRange *at) {
  int n = 0;
  for (CFIndex i = 0, k; i < units; i += k) {
    k = CTTypesetterSuggestLineBreak(t, i, w);
    if (k <= 0 || n == most) return 0;
    at[n++] = CFRangeMake(i, k);
  }
  return n;
}
// Sets `s` as large as it goes into w * h, its lines about as long as each other; its top at y. Gives back how high it stands.
static double set(CGContextRef c, const char *s, double x, double y, double w, double h, const Hand *hand, bool draw) {
  if (!*s) return 0;
  enum { LINES = 8 };
  CFRange at[LINES];
  for (double size = hand->size;; size *= .95) {
    CFIndex units;
    CTTypesetterRef t = setter(s, hand, size, &units);
    double track = joins(s) ? 0 : hand->track * size, step = size * hand->step, word = longest(t, s);
    bool small = size * .95 < hand->least, last = small && (word + 1 <= w || size < 14);
    int n = breaks(t, units, w, small ? LINES : hand->lines, at);
    if ((!n || n * step > h || word + 1 > w) && !last) {
      CFRelease(t);
      continue;
    }
    if (!n) n = 1, at[0] = CFRangeMake(0, CTTypesetterSuggestLineBreak(t, 0, w));
    while (n > 1 && n * step > h + step * .5) n--;
    if (n > 1) {                                              // the narrowest that makes no more lines of it
      double lo = fmax(w * .3, fmin(word + 2, w)), hi = w;
      CFRange tried[LINES];
      for (int i = 0; i < 12; i++) {
        double mid = (lo + hi) / 2;
        int k = breaks(t, units, mid, n, tried);
        if (k == n) hi = mid, memcpy(at, tried, sizeof at);
        else lo = mid;
      }
    }
    if (draw)
      for (int i = 0; i < n; i++) line_at(t, at[i], track, c, x + w * hand->middle, y - size * .74 - i * step, hand->middle);
    CFRelease(t);
    return size * .74 + (n - 1) * step;
  }
}
static void capitals(char *out, size_t room, const char *s) {
  CFStringRef text = CFStringCreateWithCString(NULL, s, kCFStringEncodingUTF8);
  *out = 0;
  if (!text) return;
  CFMutableStringRef up = CFStringCreateMutableCopy(NULL, 0, text);
  CFStringUppercase(up, NULL);
  if (!CFStringGetCString(up, out, (CFIndex)room, kCFStringEncodingUTF8)) az_copy_text(out, room, s);
  CFRelease(up), CFRelease(text);
}
// "Frankenstein; or, The Modern Prometheus": the first is what it is called, the rest stands smaller under it.
static void parted(const char *title, char head[256], char tail[256]) {
  static const char *const marks[] = {": ", "; ", " — ", " – ", " ("};
  az_copy_text(head, 256, title);
  *tail = 0;
  const char *first = NULL;
  size_t skip = 0;
  for (int i = 0; i < 5; i++) {
    const char *at = strstr(title, marks[i]);
    if (at && at - title >= 3 && (!first || at < first)) first = at, skip = strlen(marks[i]);
  }
  if (!first || (size_t)(first - title) > 255) return;
  head[first - title] = 0;
  az_copy_text(tail, 256, first + skip);
  size_t n = strlen(tail);
  if (n && tail[n - 1] == ')' && first[1] == '(') tail[n - 1] = 0;
}
static double thread(uint32_t i) {                            // how light a thread is
  i = (i ^ 61) ^ (i >> 16);
  i *= 9, i ^= i >> 4, i *= 0x27d4eb2d, i ^= i >> 15;
  return (i & 1023) / 1023. - .5;
}
static void weave(CGContextRef c, double w, double h, double strong) {
  const double step = 2.75;
  for (int way = 0; way < 2; way++) {
    int n = (int)((way ? h : w) / step) + 1;
    for (int i = 0; i < n; i++) {
      double v = thread((uint32_t)(i * 2 + way)) * strong;
      CGContextSetRGBFillColor(c, v > 0, v > 0, v > 0, fabs(v));
      CGContextFillRect(c, way ? CGRectMake(0, i * step, w, step) : CGRectMake(i * step, 0, step, h));
    }
  }
}
static double light_of(uint32_t rgb) { return .30 * (rgb >> 16 & 255) + .59 * (rgb >> 8 & 255) + .11 * (rgb & 255); }
static uint32_t read_on(const Dye *d) {                       // which of its two inks is read best on its cloth
  double c = light_of(d->cloth);
  return fabs(light_of(d->paper) - c) > fabs(light_of(d->ink) - c) ? d->paper : d->ink;
}
static void rule(CGContextRef c, double x, double y, double w, double thick) { CGContextFillRect(c, CGRectMake(x, y - thick / 2, w, thick)); }
static void frame_of(CGContextRef c, double w, double h, double in, double thick) { CGContextStrokeRectWithWidth(c, CGRectMake(in, in, w - 2 * in, h - 2 * in), thick); }
static void lozenge(CGContextRef c, double x, double y, double r) {
  CGContextMoveToPoint(c, x - r, y), CGContextAddLineToPoint(c, x, y + r), CGContextAddLineToPoint(c, x + r, y), CGContextAddLineToPoint(c, x, y - r);
  CGContextClosePath(c), CGContextFillPath(c);
}
// What is stamped goes into the cloth: a dark edge above it, and on foil a light that runs across.
static void stamp_begin(CGContextRef c, bool foil) {
  CGContextSaveGState(c);
  CGColorRef dark = CGColorCreateSRGB(0, 0, 0, foil ? .55 : .20);
  CGContextSetShadowWithColor(c, CGSizeMake(0, 1), foil ? 1.5 : 1, dark);
  CGColorRelease(dark);
  CGContextBeginTransparencyLayer(c, NULL);
}
static void stamp_end(CGContextRef c, double w, double h, bool foil) {
  if (foil) {
    CGContextSetBlendMode(c, kCGBlendModeSourceAtop);
    CGColorSpaceRef rgb = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    const CGFloat colors[] = {1, 1, 1, .38, 1, 1, 1, 0, 0, 0, 0, .16, 1, 1, 1, .20, 0, 0, 0, .10}, at[] = {0, .30, .55, .78, 1};
    CGGradientRef g = CGGradientCreateWithColorComponents(rgb, colors, at, 5);
    CGContextDrawLinearGradient(c, g, CGPointMake(0, h), CGPointMake(w, 0), 0);
    CGGradientRelease(g), CGColorSpaceRelease(rgb);
  }
  CGContextEndTransparencyLayer(c);
  CGContextRestoreGState(c);
}

static void stamped(CGContextRef c, double w, double h, const Dye *d, uint32_t luck, const char *title, const char *author) {
  static const char *const faces[] = {"Baskerville-SemiBold", "HoeflerText-Black", "Didot-Bold", "Cochin-Bold"};
  char head[256], tail[256], by[256];
  parted(title, head, tail);
  capitals(by, sizeof by, author);
  double in = w * .115, wide = w - 2 * in, top = h * .80;
  weave(c, w, h, .035);
  stamp_begin(c, d->foil);
  ink(c, d->ink, 1);
  frame_of(c, w, h, w * .052, 5);
  frame_of(c, w, h, w * .070, 1.6);
  for (int i = 0; i < 4; i++) lozenge(c, i & 1 ? w - w * .1 : w * .1, i & 2 ? h - w * .1 : w * .1, 7);
  Hand name = {faces[luck & 3], 104, 34, .004, 1.10, 5, .5};
  double high = set(c, head, in, top, wide, h * .40, &name, true), y = top - high - 44;
  if (*tail) y -= set(c, tail, in + wide * .06, y, wide * .88, h * .10, &(Hand){"Baskerville-Italic", 40, 24, 0, 1.18, 3, .5}, true) + 40;
  rule(c, w / 2 - 74, y, 52, 2), rule(c, w / 2 + 22, y, 52, 2), lozenge(c, w / 2, y, 9);
  set(c, by, in, h * .170, wide, h * .08, &(Hand){"Baskerville-SemiBold", 34, 18, .14, 1.35, 2, .5}, true);
  stamp_end(c, w, h, d->foil);
}
static void labelled(CGContextRef c, double w, double h, const Dye *d, uint32_t luck, const char *title, const char *author) {
  static const char *const faces[] = {"HoeflerText-Regular", "Baskerville", "Cochin", "Palatino-Roman"};
  char head[256], tail[256];
  parted(title, head, tail);
  weave(c, w, h, .05);
  Hand name = {faces[luck & 3], 72, 28, .002, 1.12, 5, .5}, sub = {"HoeflerText-Italic", 30, 20, 0, 1.2, 2, .5}, by = {"HoeflerText-Italic", 34, 20, .01, 1.25, 2, .5};
  double x = w * .16, wide = w - 2 * x, in = 46, room_ = wide - 2 * in;
  double a = set(c, head, 0, 0, room_, h * .24, &name, false), b = *tail ? set(c, tail, 0, 0, room_, h * .08, &sub, false) + 26 : 0, e = *author ? set(c, author, 0, 0, room_, h * .08, &by, false) + 66 : 0;
  double tall = fmax(a + b + e + 2 * 64, h * .23), foot = h * .855 - tall;
  CGRect label = CGRectMake(x, foot, wide, tall);
  CGContextSaveGState(c);
  CGColorRef dark = CGColorCreateSRGB(0, 0, 0, .5);
  CGContextSetShadowWithColor(c, CGSizeMake(0, -2), 5, dark);
  CGColorRelease(dark);
  ink(c, d->paper, 1);
  CGContextFillRect(c, label);
  CGContextRestoreGState(c);
  ink(c, 0x2a2420, .75);
  CGContextStrokeRectWithWidth(c, CGRectInset(label, 14, 14), 3);
  CGContextStrokeRectWithWidth(c, CGRectInset(label, 21, 21), 1);
  ink(c, 0x241d19, .94);
  double y = foot + tall - (tall - a - b - e) / 2;
  set(c, head, x + in, y, room_, h * .24, &name, true), y -= a;
  if (*tail) y -= 26, set(c, tail, x + in, y, room_, h * .08, &sub, true), y -= b - 26;
  if (*author) rule(c, w / 2 - 26, y - 34, 52, 1.6), set(c, author, x + in, y - 66, room_, h * .08, &by, true);
}
static void modern(CGContextRef c, double w, double h, const Dye *d, uint32_t luck, const char *title, const char *author) {
  static const char *const faces[] = {"AvenirNext-Bold", "Futura-Bold", "HelveticaNeue-Bold", "GillSans-Bold"};
  char head[256], tail[256];
  parted(title, head, tail);
  double in = w * .085, wide = w - 2 * in;
  // One large shape, cut by the edge.
  CGContextSaveGState(c);
  ink(c, d->ink, .92);
  switch (luck >> 2 & 3) {
  case 0: CGContextFillEllipseInRect(c, CGRectMake(w * .20, -h * .20, w * 1.06, w * 1.06)); break;
  case 1:
    for (int i = 0; i < 7; i++) CGContextFillRect(c, CGRectMake(0, h * (.135 + i * .058), w, h * (.040 - i * .0052)));
    break;
  case 2:
    CGContextMoveToPoint(c, 0, h * .12), CGContextAddLineToPoint(c, w, h * .52), CGContextAddLineToPoint(c, w, h * .12), CGContextClosePath(c), CGContextFillPath(c);
    break;
  case 3:
    for (int i = 0; i < 5; i++) {
      double r = w * (.70 - i * .14);
      CGContextSetLineWidth(c, w * .048);
      CGContextStrokeEllipseInRect(c, CGRectMake(w - r, h * .125 - r, 2 * r, 2 * r));
    }
    CGContextSaveGState(c);
    ink(c, d->cloth, 1);
    CGContextFillRect(c, CGRectMake(0, 0, w, h * .125));
    CGContextRestoreGState(c);
    break;
  }
  CGContextRestoreGState(c);
  bool round = (luck >> 2 & 3) == 0;
  ink(c, d->ink, 1);
  double high = set(c, head, in, h - w * .10, wide, h * .36, &(Hand){faces[luck & 3], 112, 36, -.012, 1.02, 5, 0}, true);
  if (*tail) set(c, tail, in, h - w * .10 - high - 30, wide * .9, h * .09, &(Hand){"AvenirNext-Medium", 34, 22, 0, 1.2, 3, 0}, true);
  if (round) ink(c, d->cloth, 1);
  set(c, author, round ? w * .46 : in, h * .085, round ? w * .47 : wide, h * .06, &(Hand){"AvenirNext-DemiBold", 34, 20, .002, 1.2, 2, 0}, true);
}
static void banded(CGContextRef c, double w, double h, const Dye *d, uint32_t luck, const char *title, const char *author) {
  static const char *const faces[] = {"GillSans", "Optima-Bold", "BodoniSvtyTwoITCTT-Bold", "Futura-Medium"};
  char head[256], tail[256], by[256];
  parted(title, head, tail);
  capitals(by, sizeof by, author);
  double foot = h * .345, tall = h * .33, in = w * .09, wide = w - 2 * in;
  ink(c, d->paper, 1);
  CGContextFillRect(c, CGRectMake(0, foot, w, tall));
  ink(c, d->cloth, 1);
  rule(c, 0, foot + tall - 13, w, 3), rule(c, 0, foot + 13, w, 3);
  Hand name = {faces[luck & 3], 82, 30, .004, 1.08, 4, .5}, sub = {"GillSans-LightItalic", 32, 22, 0, 1.2, 2, .5};
  double a = set(c, head, 0, 0, wide, tall * .60, &name, false), b = *tail ? set(c, tail, 0, 0, wide, tall * .22, &sub, false) + 28 : 0, y = foot + tall / 2 + (a + b) / 2;
  ink(c, 0x201b18, .95);
  set(c, head, in, y, wide, tall * .60, &name, true);
  if (*tail) set(c, tail, in, y - a - 28, wide, tall * .22, &sub, true);
  ink(c, read_on(d), 1);
  set(c, by, in, foot - h * .10, wide, h * .10, &(Hand){"GillSans", 36, 20, .10, 1.3, 2, .5}, true);
  CGContextSetLineWidth(c, 3);
  CGContextStrokeEllipseInRect(c, CGRectMake(w / 2 - 30, h * .845 - 30, 60, 60));
  lozenge(c, w / 2, h * .845, 14);
}
void cloth_paint(CGContextRef c, double w, double h, const char *id, const char *title, const char *author) {
  const Dye *d = dye_of(id);
  uint32_t luck = chance(id) >> 8;
  ink(c, d->cloth, 1);
  CGContextFillRect(c, CGRectMake(0, 0, w, h));
  CGContextSetTextMatrix(c, CGAffineTransformIdentity);
  switch (binding_of(id)) {
  case STAMPED: stamped(c, w, h, d, luck, title, author); break;
  case LABELLED: labelled(c, w, h, d, luck, title, author); break;
  case MODERN: modern(c, w, h, d, luck, title, author); break;
  default: banded(c, w, h, d, luck, title, author); break;
  }
}
