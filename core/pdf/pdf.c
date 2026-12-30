// The file: opened once for each thread that draws from it, as Core Graphics mixes up two that draw from one, and once more for its words. All of them read the same open
// file, so it may be moved or removed meanwhile.
#include "pdf_inside.h"
#include <ImageIO/ImageIO.h>
#include <arm_neon.h>
#include <fcntl.h>
#include <stdatomic.h>
#include <math.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

typedef struct { _Atomic int32_t holds; int file; AzaBuf bytes; } Source;   // bytes: the whole of it, once it was mended
typedef struct { uint16_t *units; int32_t length; } Words;
typedef struct { AzaBuf bytes; bool any; } Notes;
typedef struct { CGPDFDocumentRef file, notes; int32_t notes_page; } Drawer;
typedef struct { const void *page; int32_t number; } Numbered;
typedef struct { AzaStr name; CGPDFObjectRef to; } Place;
enum { MOST_PAGES = 1 << 20, IDLE_DRAWERS = 8, RECENT = 8, MOST_LINES = 1 << 16, MOST_PLACES = 1 << 18, MOST_MENDED = 1 << 30 };

struct ReadPdf {
  Source *source;
  uint64_t number;                                              // of all that were opened
  int32_t pages;
  AzaStr title, author;
  AzaArena arena;                                               // under `front_lock` once it is open
  os_unfair_lock front_lock;                                    // sizes, links and the outline: never held for long
  CGPDFDocumentRef front;
  Numbered *numbers; size_t number_room;                        // each page's number, by its dictionary
  Place *places; int32_t place_count; bool placed;              // by name
  ReadOutline *outline; int32_t outline_count; bool outlined;
  os_unfair_lock words_lock;                                    // a page's text is read under it
  CGPDFDocumentRef file;
  PdfFonts *fonts;
  Words *words;                                                 // by page: kept, once read
  struct { const PdfText *text; int32_t page; } recent[RECENT]; int32_t next;
  os_unfair_lock drawers_lock;
  Drawer drawers[IDLE_DRAWERS]; int32_t idle;
  _Atomic(const Notes *) *notes;                                // by page
};

// ---- the file ---------------------------------------------------------------------------------------------------------------------------

static void source_drop(void *info) {
  Source *s = info;
  if (--s->holds) return;
  close(s->file); aza_free(&s->bytes); free(s);
}
static size_t source_read(void *info, void *out, off_t at, size_t count) {
  Source *s = info;
  if (at < 0) return 0;
  if (s->bytes.length) {
    AzaStr part = aza_upto(aza_from(aza_all(&s->bytes), (size_t)at), count);
    memcpy(out, part.at, part.length);
    return part.length;
  }
  size_t got = 0;
  while (got < count) {
    ssize_t n = pread(s->file, (char *)out + got, count - got, at + (off_t)got);
    if (n <= 0) break;
    got += (size_t)n;
  }
  return got;
}

static CGPDFDocumentRef open_source(Source *s) {
  struct stat about;
  if (fstat(s->file, &about)) return NULL;
  static const CGDataProviderDirectCallbacks calls = {.version = 0, .getBytesAtPosition = source_read, .releaseInfo = source_drop};
  s->holds++;
  CGDataProviderRef from = CGDataProviderCreateDirect(s, s->bytes.length ? (off_t)s->bytes.length : about.st_size, &calls);
  if (!from) { source_drop(s); return NULL; }
  CGPDFDocumentRef d = CGPDFDocumentCreateWithProvider(from);
  CGDataProviderRelease(from);
  if (d && CGPDFDocumentIsEncrypted(d) && !CGPDFDocumentIsUnlocked(d)) CGPDFDocumentUnlockWithPassword(d, "");
  return d;
}

static AzaStr text_string(AzaArena *arena, CGPDFStringRef s) {
  CFStringRef text = CGPDFStringCopyTextString(s);
  if (!text) return AZA_STR("");
  CFIndex length = CFStringGetLength(text), room = CFStringGetMaximumSizeForEncoding(length, kCFStringEncodingUTF8), used = 0;
  char *out = aza_put(arena, (size_t)room + 1);
  CFStringGetBytes(text, CFRangeMake(0, length), kCFStringEncodingUTF8, '?', false, (UInt8 *)out, room, &used);
  CFRelease(text);
  return aza_bytes(out, (size_t)used);
}

static void pdf_end(void *snap) {
  ReadPdf *p = snap;
  for (int32_t k = 0; k < p->idle; k++) { CGPDFDocumentRelease(p->drawers[k].file); CGPDFDocumentRelease(p->drawers[k].notes); }
  for (int32_t k = 0; k < RECENT; k++) if (p->recent[k].text) aza_snap_drop(p->recent[k].text);
  for (int32_t k = 0; k < p->pages; k++) {
    if (p->words) free(p->words[k].units);
    if (p->notes && p->notes[k]) { Notes *n = (Notes *)p->notes[k]; aza_free(&n->bytes); free(n); }
  }
  free(p->words); free(p->notes); free(p->numbers); free(p->places);
  pdf_fonts_free(p->fonts);
  CGPDFDocumentRelease(p->file); CGPDFDocumentRelease(p->front);
  aza_arena_free(&p->arena);
  if (p->source) source_drop(p->source);
}

static bool has_pages(CGPDFDocumentRef d) { return d && CGPDFDocumentGetNumberOfPages(d) > 0 && CGPDFDocumentGetPage(d, 1); }

const ReadPdf *read_pdf(const char *path, AzaError *error) {
  int file = open(path, O_RDONLY | O_CLOEXEC);
  if (file < 0) { aza_fail(error, AZA_MISSING, "This PDF can't be opened."); return NULL; }
  ReadPdf *p = aza_snap_new(sizeof *p, pdf_end);
  p->source = AZA_NEW(Source);
  p->source->holds = 1; p->source->file = file;
  p->front = open_source(p->source);
  if (p->front && !CGPDFDocumentIsUnlocked(p->front)) { aza_fail(error, AZA_REFUSED, "This PDF needs a password."); aza_snap_drop(p); return NULL; }
  if (!has_pages(p->front)) {
    CGPDFDocumentRelease(p->front); p->front = NULL;
    Source *mended = AZA_NEW(Source);
    mended->holds = 1; mended->file = dup(file);
    struct stat about;
    if (mended->file >= 0 && !fstat(file, &about) && about.st_size > 0 && about.st_size < MOST_MENDED) {
      size_t length = source_read(p->source, aza_add_space(&mended->bytes, (size_t)about.st_size), 0, (size_t)about.st_size);
      mended->bytes.length = length;
      if (pdf_mend(&mended->bytes)) p->front = open_source(mended);
    }
    source_drop(p->source);
    p->source = mended;
    if (!has_pages(p->front)) { aza_fail(error, AZA_MALFORMED, "This PDF can't be opened."); aza_snap_drop(p); return NULL; }
  }
  size_t pages = CGPDFDocumentGetNumberOfPages(p->front);
  p->pages = (int32_t)(pages < MOST_PAGES ? pages : MOST_PAGES);
  p->words = AZA_ARRAY(Words, (size_t)p->pages);
  p->notes = aza_alloc_many((size_t)p->pages, sizeof *p->notes);
  static _Atomic uint64_t opened;
  p->number = ++opened;
  p->title = p->author = AZA_STR("");
  CGPDFDictionaryRef info = CGPDFDocumentGetInfo(p->front); CGPDFStringRef s;
  if (info && CGPDFDictionaryGetString(info, "Title", &s)) p->title = text_string(&p->arena, s);
  if (info && CGPDFDictionaryGetString(info, "Author", &s)) p->author = text_string(&p->arena, s);
  return p;
}

uint64_t pdf_number(const ReadPdf *p) { return p->number; }
int32_t read_pdf_pages(const ReadPdf *p) { return p->pages; }
AzaStr read_pdf_title(const ReadPdf *p) { return p->title; }
AzaStr read_pdf_author(const ReadPdf *p) { return p->author; }

// ---- pages ------------------------------------------------------------------------------------------------------------------------------

CGAffineTransform pdf_turn(CGPDFPageRef page, CGRect *crop, float *w, float *h) {
  CGRect box = page ? CGPDFPageGetBoxRect(page, kCGPDFCropBox) : CGRectNull, media = page ? CGPDFPageGetBoxRect(page, kCGPDFMediaBox) : CGRectNull;
  if (!CGRectIsNull(media) && !CGRectIsEmpty(CGRectIntersection(box, media))) box = CGRectIntersection(box, media);
  if (CGRectIsNull(box) || CGRectIsInfinite(box) || !(box.size.width > 1) || !(box.size.height > 1) || !(box.size.width < 1 << 20) ||
      !(box.size.height < 1 << 20)) box = CGRectMake(0, 0, 612, 792);
  int turn = page ? ((CGPDFPageGetRotationAngle(page) % 360) + 360) % 360 : 0;
  double x = box.origin.x, y = box.origin.y, wide = box.size.width, high = box.size.height;
  if (crop) *crop = box;
  *w = (float)(turn % 180 ? high : wide); *h = (float)(turn % 180 ? wide : high);
  switch (turn) {
    case 90: return (CGAffineTransform){0, 1, 1, 0, -y, -x};
    case 180: return (CGAffineTransform){-1, 0, 0, 1, x + wide, -y};
    case 270: return (CGAffineTransform){0, -1, -1, 0, y + high, x + wide};
    default: return (CGAffineTransform){1, 0, 0, -1, -x, y + high};
  }
}

void read_pdf_size(const ReadPdf *p, int32_t page, float *w, float *h) {
  ReadPdf *own = (ReadPdf *)p;
  os_unfair_lock_lock(&own->front_lock);
  pdf_turn(page >= 0 && page < p->pages ? CGPDFDocumentGetPage(p->front, (size_t)page + 1) : NULL, NULL, w, h);
  os_unfair_lock_unlock(&own->front_lock);
}

// ---- where things lead ------------------------------------------------------------------------------------------------------------------

static size_t number_slot(const ReadPdf *p, const void *page) {
  size_t at = ((uintptr_t)page >> 4) * 0x9e3779b97f4a7c15u >> 20 & (p->number_room - 1);
  while (p->numbers[at].page && p->numbers[at].page != page) at = (at + 1) & (p->number_room - 1);
  return at;
}
// The tree of pages walked once: asking for each page by its number walks it every time.
static void number_pages(ReadPdf *p) {
  typedef struct { CGPDFArrayRef kids; size_t next; } Branch;
  if (p->numbers) return;
  p->number_room = 64;
  while (p->number_room < (size_t)p->pages * 2) p->number_room *= 2;
  p->numbers = AZA_ARRAY(Numbered, p->number_room);
  AZA_LIST(Branch) at = {0};
  CGPDFDictionaryRef catalog = CGPDFDocumentGetCatalog(p->front), node; CGPDFArrayRef kids;
  if (catalog && CGPDFDictionaryGetDictionary(catalog, "Pages", &node) && CGPDFDictionaryGetArray(node, "Kids", &kids)) AZA_PUSH(&at, ((Branch){kids, 0}));
  int32_t number = 0; int64_t steps = 0;
  while (at.count && number < p->pages && steps++ < MOST_PAGES * 2) {
    Branch *b = &at.items[at.count - 1];
    if (b->next >= CGPDFArrayGetCount(b->kids)) { at.count--; continue; }
    if (!CGPDFArrayGetDictionary(b->kids, b->next++, &node)) continue;
    if (CGPDFDictionaryGetArray(node, "Kids", &kids)) { if (at.count < 64) AZA_PUSH(&at, ((Branch){kids, 0})); continue; }
    size_t slot = number_slot(p, node);
    if (!p->numbers[slot].page) p->numbers[slot] = (Numbered){node, number};
    number++;
  }
  free(at.items);
}

static int by_name(const void *a, const void *b) { return aza_compare(((const Place *)a)->name, ((const Place *)b)->name); }

// Every place with a name: in the tree of names, or the older list.
static void name_places(ReadPdf *p) {
  if (p->placed) return;
  p->placed = true;
  __block AZA_LIST(Place) all = {0};
  AZA_LIST(CGPDFDictionaryRef) left = {0};
  CGPDFDictionaryRef catalog = CGPDFDocumentGetCatalog(p->front), names, node;
  if (catalog && CGPDFDictionaryGetDictionary(catalog, "Names", &names) && CGPDFDictionaryGetDictionary(names, "Dests", &node)) AZA_PUSH(&left, node);
  for (int32_t steps = 0; left.count && steps < MOST_PLACES && all.count < MOST_PLACES; steps++) {
    CGPDFArrayRef a; CGPDFStringRef name; CGPDFObjectRef to;
    node = left.items[--left.count];
    if (CGPDFDictionaryGetArray(node, "Names", &a)) for (size_t k = 0, n = CGPDFArrayGetCount(a); k + 1 < n && all.count < MOST_PLACES; k += 2)
      if (CGPDFArrayGetString(a, k, &name) && CGPDFArrayGetObject(a, k + 1, &to)) AZA_PUSH(&all, ((Place){aza_bytes(CGPDFStringGetBytePtr(name), CGPDFStringGetLength(name)), to}));
    if (CGPDFDictionaryGetArray(node, "Kids", &a)) for (size_t k = 0, n = CGPDFArrayGetCount(a); k < n && left.count < MOST_PLACES; k++) {
      CGPDFDictionaryRef kid;
      if (CGPDFArrayGetDictionary(a, k, &kid)) AZA_PUSH(&left, kid);
    }
  }
  free(left.items);
  if (catalog && CGPDFDictionaryGetDictionary(catalog, "Dests", &names)) CGPDFDictionaryApplyBlock(names, ^bool(const char *key, CGPDFObjectRef to, void *info) {
    (void)info;
    AZA_PUSH(&all, ((Place){aza_put_str(&p->arena, aza_str(key)), to}));
    return all.count < MOST_PLACES;
  }, NULL);
  qsort(all.items, all.count, sizeof *all.items, by_name);
  p->places = all.items; p->place_count = (int32_t)all.count;
}

// Which page a destination is on, or -1: an array, a dictionary around one, or the name of either.
static int32_t page_of(ReadPdf *p, CGPDFObjectRef to) {
  for (int32_t deep = 0; to && deep < 4; deep++) {
    CGPDFArrayRef a; CGPDFDictionaryRef d; CGPDFStringRef s; const char *text; CGPDFInteger number; AzaStr name = AZA_NONE;
    if (CGPDFObjectGetValue(to, kCGPDFObjectTypeArray, &a)) {
      if (CGPDFArrayGetInteger(a, 0, &number)) return number >= 0 && number < p->pages ? (int32_t)number : -1;
      if (!CGPDFArrayGetDictionary(a, 0, &d)) return -1;
      number_pages(p);
      size_t slot = number_slot(p, d);
      return p->numbers[slot].page ? p->numbers[slot].number : -1;
    }
    if (CGPDFObjectGetValue(to, kCGPDFObjectTypeDictionary, &d)) { if (!CGPDFDictionaryGetObject(d, "D", &to)) return -1; continue; }
    if (CGPDFObjectGetValue(to, kCGPDFObjectTypeString, &s)) name = aza_bytes(CGPDFStringGetBytePtr(s), CGPDFStringGetLength(s));
    else if (CGPDFObjectGetValue(to, kCGPDFObjectTypeName, &text)) name = aza_str(text);
    if (!name.at) return -1;
    name_places(p);
    Place *found = bsearch(&(Place){.name = name}, p->places, (size_t)p->place_count, sizeof *p->places, by_name);
    if (!found) return -1;
    to = found->to;
  }
  return -1;
}
static int32_t leads_to(ReadPdf *p, CGPDFDictionaryRef from) {   // an outline's line, or a link
  CGPDFObjectRef to; CGPDFDictionaryRef action; const char *kind;
  if (CGPDFDictionaryGetObject(from, "Dest", &to)) return page_of(p, to);
  if (!CGPDFDictionaryGetDictionary(from, "A", &action) || !CGPDFDictionaryGetName(action, "S", &kind) || strcmp(kind, "GoTo") ||
      !CGPDFDictionaryGetObject(action, "D", &to)) return -1;
  return page_of(p, to);
}

int32_t read_pdf_outline(const ReadPdf *read_only, const ReadOutline **out) {
  typedef struct { CGPDFDictionaryRef line; int32_t level; } Next;
  ReadPdf *p = (ReadPdf *)read_only;
  os_unfair_lock_lock(&p->front_lock);
  if (!p->outlined) {
    p->outlined = true;
    AZA_LIST(Next) next = {0}; AZA_LIST(ReadOutline) lines = {0};
    size_t room = MOST_LINES * 2;
    const void **seen = NULL;                                   // a line that leads back to one before ends there
    CGPDFDictionaryRef catalog = CGPDFDocumentGetCatalog(p->front), root, line;
    if (catalog && CGPDFDictionaryGetDictionary(catalog, "Outlines", &root) && CGPDFDictionaryGetDictionary(root, "First", &line)) {
      AZA_PUSH(&next, ((Next){line, 0}));
      seen = aza_alloc_many(room, sizeof *seen);
    }
    for (int32_t count = 0; next.count && count < MOST_LINES; count++) {
      Next n = next.items[--next.count];
      size_t at = ((uintptr_t)n.line >> 4) * 0x9e3779b97f4a7c15u >> 20 & (room - 1);
      while (seen[at] && seen[at] != n.line) at = (at + 1) & (room - 1);
      if (seen[at]) continue;
      seen[at] = n.line;
      CGPDFStringRef title; int32_t page = leads_to(p, n.line);
      if (page >= 0 && CGPDFDictionaryGetString(n.line, "Title", &title)) AZA_PUSH(&lines, ((ReadOutline){text_string(&p->arena, title), n.level, page}));
      if (CGPDFDictionaryGetDictionary(n.line, "Next", &line)) AZA_PUSH(&next, ((Next){line, n.level}));
      if (CGPDFDictionaryGetDictionary(n.line, "First", &line)) AZA_PUSH(&next, ((Next){line, n.level + 1}));
    }
    p->outline = AZA_PUTS(&p->arena, ReadOutline, lines.count + 1); p->outline_count = (int32_t)lines.count;
    if (lines.count) memcpy(p->outline, lines.items, lines.count * sizeof *lines.items);
    free(seen); free(next.items); free(lines.items);
  }
  os_unfair_lock_unlock(&p->front_lock);
  *out = p->outline;
  return p->outline_count;
}

int32_t pdf_links(const ReadPdf *read_only, int32_t page, AzaArena *arena, const ReadLink **links, const ReadBox **boxes) {
  enum { MOST_LINKS = 1 << 12 };
  ReadPdf *p = (ReadPdf *)read_only;
  int32_t count = 0;
  os_unfair_lock_lock(&p->front_lock);
  CGPDFPageRef from = CGPDFDocumentGetPage(p->front, (size_t)page + 1); CGPDFArrayRef notes;
  if (from && CGPDFDictionaryGetArray(CGPDFPageGetDictionary(from), "Annots", &notes)) {
    size_t all = CGPDFArrayGetCount(notes);
    if (all > MOST_LINKS) all = MOST_LINKS;
    ReadLink *to = AZA_PUTS(arena, ReadLink, all); ReadBox *at = AZA_PUTS(arena, ReadBox, all);
    float w, h; CGAffineTransform turn = pdf_turn(from, NULL, &w, &h);
    for (size_t k = 0; k < all; k++) {
      CGPDFDictionaryRef note, action; const char *kind; CGPDFArrayRef rect; CGPDFReal r[4]; bool whole; CGPDFInteger flags = 0;
      if (!CGPDFArrayGetDictionary(notes, k, &note) || !CGPDFDictionaryGetName(note, "Subtype", &kind) || strcmp(kind, "Link") ||
          !(whole = CGPDFDictionaryGetArray(note, "Rect", &rect))) continue;
      if (CGPDFDictionaryGetInteger(note, "F", &flags) && (flags & 2)) continue;
      for (size_t i = 0; i < 4; i++) whole = whole && CGPDFArrayGetNumber(rect, i, &r[i]) && isfinite(r[i]);
      if (!whole) continue;
      ReadLink link = {0};
      int32_t number = leads_to(p, note);
      if (number < 0 && CGPDFDictionaryGetDictionary(note, "A", &action) && CGPDFDictionaryGetName(action, "S", &kind)) {
        CGPDFStringRef s; const char *name;
        if (!strcmp(kind, "URI") && CGPDFDictionaryGetString(action, "URI", &s)) {
          AzaStr url = aza_trim(aza_bytes(CGPDFStringGetBytePtr(s), CGPDFStringGetLength(s)));
          char start[8] = {0};
          for (size_t i = 0; i < 7 && i < url.length; i++) start[i] = (char)(url.at[i] >= 'A' && url.at[i] <= 'Z' ? url.at[i] | 32 : url.at[i]);
          if (!strncmp(start, "www.", 4)) link.outside = aza_put_format(arena, "http://%.*s", AZA_ARG(url));
          else if (!strncmp(start, "http:", 5) || !strncmp(start, "https:", 6) || !strcmp(start, "mailto:")) link.outside = aza_put_str(arena, url);
          if (!aza_is_utf8(link.outside)) link.outside = AZA_NONE;
        } else if (!strcmp(kind, "Named") && CGPDFDictionaryGetName(action, "N", &name)) {
          number = !strcmp(name, "NextPage") ? page + 1 : !strcmp(name, "PrevPage") ? page - 1 : !strcmp(name, "FirstPage") ? 0 : !strcmp(name, "LastPage") ? p->pages - 1 : -1;
          if (number >= p->pages) number = -1;
        }
      }
      if (number >= 0) link.path = aza_put_format(arena, "page:%d", number); else if (!link.outside.at) continue;
      CGRect box = CGRectApplyAffineTransform(CGRectMake(r[0], r[1], r[2] - r[0], r[3] - r[1]), turn);
      to[count] = link; at[count++] = (ReadBox){(float)box.origin.x, (float)box.origin.y, (float)box.size.width, (float)box.size.height};
    }
    *links = to; *boxes = at;
  }
  os_unfair_lock_unlock(&p->front_lock);
  return count;
}

// ---- words ------------------------------------------------------------------------------------------------------------------------------

static const PdfText *text_locked(ReadPdf *p, int32_t page) {
  for (int32_t k = 0; k < RECENT; k++) if (p->recent[k].text && p->recent[k].page == page) return p->recent[k].text;
  if (!p->file) { p->file = open_source(p->source); p->fonts = pdf_fonts_new(); }
  PdfLetters letters = {0};
  CGPDFPageRef from = p->file ? CGPDFDocumentGetPage(p->file, (size_t)page + 1) : NULL;
  CGAffineTransform turn = pdf_turn(from, NULL, &letters.w, &letters.h);
  if (from) pdf_letters(&letters, from, turn, p->fonts);
  const PdfText *t = pdf_set_lines(&letters);
  pdf_letters_free(&letters);
  if (p->recent[p->next].text) aza_snap_drop(p->recent[p->next].text);
  p->recent[p->next].text = t; p->recent[p->next].page = page;
  p->next = (p->next + 1) % RECENT;
  return t;
}
const PdfText *pdf_text(const ReadPdf *read_only, int32_t page) {
  ReadPdf *p = (ReadPdf *)read_only;
  os_unfair_lock_lock(&p->words_lock);
  const PdfText *t = aza_snap_hold(text_locked(p, page));
  os_unfair_lock_unlock(&p->words_lock);
  return t;
}
const uint16_t *read_pdf_text(const ReadPdf *read_only, int32_t page, int32_t *length) {
  ReadPdf *p = (ReadPdf *)read_only;
  *length = 0;
  if (page < 0 || page >= p->pages) return NULL;
  os_unfair_lock_lock(&p->words_lock);
  Words *w = &p->words[page];
  if (!w->units) {
    const PdfText *t = text_locked(p, page);
    w->units = AZA_ARRAY(uint16_t, (size_t)t->length + 1); w->length = t->length;
    memcpy(w->units, t->units, (size_t)t->length * 2);
  }
  os_unfair_lock_unlock(&p->words_lock);
  *length = w->length;
  return w->units;
}

// ---- drawing ----------------------------------------------------------------------------------------------------------------------------

static Drawer take_drawer(ReadPdf *p) {
  Drawer d = {.notes_page = -1};
  os_unfair_lock_lock(&p->drawers_lock);
  if (p->idle) d = p->drawers[--p->idle];
  os_unfair_lock_unlock(&p->drawers_lock);
  if (!d.file) d.file = open_source(p->source);
  return d;
}
static void give_back(ReadPdf *p, Drawer d) {
  os_unfair_lock_lock(&p->drawers_lock);
  if (d.file && p->idle < IDLE_DRAWERS) { p->drawers[p->idle++] = d; d = (Drawer){0}; }
  os_unfair_lock_unlock(&p->drawers_lock);
  CGPDFDocumentRelease(d.file); CGPDFDocumentRelease(d.notes);
}

// What is laid over the page, as this thread's own to draw.
static CGPDFDocumentRef notes_for(ReadPdf *p, Drawer *d, CGPDFPageRef page, int32_t number) {
  if (d->notes_page == number) return d->notes;
  const Notes *n = p->notes[number];
  if (!n) {
    Notes *made = AZA_NEW(Notes); const Notes *none = NULL;
    made->any = pdf_notes(page, &made->bytes);
    if (atomic_compare_exchange_strong(&p->notes[number], &none, made)) n = made; else { aza_free(&made->bytes); free(made); n = none; }
  }
  CGPDFDocumentRelease(d->notes);
  d->notes = NULL; d->notes_page = number;
  if (!n->any) return NULL;
  CGDataProviderRef from = CGDataProviderCreateWithData(NULL, n->bytes.at, n->bytes.length, NULL);
  d->notes = CGPDFDocumentCreateWithProvider(from);
  CGDataProviderRelease(from);
  return d->notes;
}

// Whether there is much to draw: by the bytes of what is drawn, and of the forms it may draw.
static bool is_heavy(CGPDFPageRef page) {
  enum { MUCH = 1 << 15 };
  CGPDFDictionaryRef d = CGPDFPageGetDictionary(page), resources, objects; CGPDFStreamRef s; CGPDFArrayRef all; CGPDFInteger length;
  __block CGPDFInteger bytes = 0;
  if (CGPDFDictionaryGetStream(d, "Contents", &s) && CGPDFDictionaryGetInteger(CGPDFStreamGetDictionary(s), "Length", &length)) bytes = length;
  else if (CGPDFDictionaryGetArray(d, "Contents", &all)) for (size_t k = 0, n = CGPDFArrayGetCount(all); k < n && bytes < MUCH; k++)
    if (CGPDFArrayGetStream(all, k, &s) && CGPDFDictionaryGetInteger(CGPDFStreamGetDictionary(s), "Length", &length)) bytes += length;
  if (bytes >= MUCH) return true;
  __block int32_t looked = 0;
  if (CGPDFDictionaryGetDictionary(d, "Resources", &resources) && CGPDFDictionaryGetDictionary(resources, "XObject", &objects)) CGPDFDictionaryApplyBlock(objects,
      ^bool(const char *key, CGPDFObjectRef o, void *info) {
    (void)key; (void)info;
    CGPDFStreamRef form; const char *kind; CGPDFInteger more;
    if (CGPDFObjectGetValue(o, kCGPDFObjectTypeStream, &form) && CGPDFDictionaryGetName(CGPDFStreamGetDictionary(form), "Subtype", &kind) && !strcmp(kind, "Form") &&
        CGPDFDictionaryGetInteger(CGPDFStreamGetDictionary(form), "Length", &more)) bytes += more;
    return ++looked < 64 && bytes < MUCH;
  }, NULL);
  return bytes >= MUCH;
}

// Opaque, on white.
static bool paint(const ReadPdf *read_only, int32_t number, ReadBox part, uint8_t *pixels, int32_t w, int32_t h, size_t stride, AzaCancel *cancel) {
  ReadPdf *p = (ReadPdf *)read_only;
  if (w < 1 || h < 1 || w > 1 << 15 || h > 1 << 15 || stride < (size_t)w * 4 || !(part.w > 0) || !(part.h > 0) || number < 0 || number >= p->pages ||
      aza_cancelled(cancel)) return false;
  static CGColorSpaceRef srgb;
  static dispatch_once_t once;
  dispatch_once(&once, ^{ srgb = CGColorSpaceCreateWithName(kCGColorSpaceSRGB); });
  CGContextRef c = CGBitmapContextCreate(pixels, (size_t)w, (size_t)h, 8, stride, srgb, (CGBitmapInfo)kCGImageAlphaNoneSkipFirst | kCGBitmapByteOrder32Little);
  if (!c) return false;
  memset(pixels, 0xff, stride * (size_t)(h - 1) + (size_t)w * 4);
  Drawer d = take_drawer(p);
  CGPDFPageRef page = d.file ? CGPDFDocumentGetPage(d.file, (size_t)number + 1) : NULL;
  bool whole = true;
  if (page) {
    CGPDFDocumentRef over = notes_for(p, &d, page, number);
    CGRect crop; float wide, high;
    CGAffineTransform turn = pdf_turn(page, &crop, &wide, &high);
    double x = w / ((double)part.w * wide), y = h / ((double)part.h * high);
    CGContextSetShouldSmoothFonts(c, false);
    CGContextConcatCTM(c, CGAffineTransformConcat(turn, (CGAffineTransform){x, 0, 0, -y, -(double)part.x * wide * x, h + (double)part.y * high * y}));
    CGAffineTransform back = CGAffineTransformInvert(CGContextGetCTM(c));
    // Core Graphics can't be stopped in a page. One with much on it is drawn a band at a time, and looked up from after each; if the first took no time, the rest at once.
    enum { BANDS = 8, LONG_NS = 1 << 23 };
    int32_t band = is_heavy(page) ? h / BANDS > 64 ? h / BANDS : 64 : h;
    for (int32_t top = 0; top < h && whole;) {
      int32_t next = top + band < h ? top + band : h;
      uint64_t since = clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID);
      CGContextSaveGState(c);
      CGContextClipToRect(c, CGRectApplyAffineTransform(CGRectMake(0, h - next, w, next - top), back));
      CGContextClipToRect(c, crop);
      CGContextSaveGState(c); CGContextDrawPDFPage(c, page); CGContextRestoreGState(c);
      if (over) {
        // Drawn on its own first: a page's own blending never sees what is under the page.
        CGContextSaveGState(c); CGContextSetBlendMode(c, kCGBlendModeMultiply); CGContextBeginTransparencyLayer(c, NULL);
        CGContextDrawPDFPage(c, CGPDFDocumentGetPage(over, 1));
        CGContextEndTransparencyLayer(c); CGContextRestoreGState(c);
        CGContextDrawPDFPage(c, CGPDFDocumentGetPage(over, 2));
      }
      CGContextRestoreGState(c);
      if (!top && (clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID) - since) * (BANDS - 1) < LONG_NS) band = h;
      top = next;
      whole = !aza_cancelled(cancel);
    }
  }
  give_back(p, d);
  CGContextRelease(c);
  return whole;
}

// The paper taken out from under the ink: as clear as the lightest of its three colours, so that over white nothing is changed.
static void lift(uint8_t *pixels, int32_t w, int32_t h, size_t stride) {
  for (int32_t y = 0; y < h; y++) {
    uint8_t *at = pixels + (size_t)y * stride; int32_t x = 0;
    for (; x + 16 <= w; x += 16, at += 64) {
      uint8x16x4_t c = vld4q_u8(at);
      uint8x16_t least = vminq_u8(vminq_u8(c.val[0], c.val[1]), c.val[2]);
      for (int32_t k = 0; k < 3; k++) c.val[k] = vsubq_u8(c.val[k], least);
      c.val[3] = vmvnq_u8(least);
      vst4q_u8(at, c);
    }
    for (; x < w; x++, at += 4) {
      uint8_t least = at[0] < at[1] ? at[0] : at[1];
      if (at[2] < least) least = at[2];
      at[0] -= least; at[1] -= least; at[2] -= least; at[3] = (uint8_t)~least;
    }
  }
}

bool pdf_draw(const ReadPdf *p, int32_t page, ReadBox part, uint8_t *pixels, int32_t w, int32_t h, size_t stride, AzaCancel *cancel) {
  if (!paint(p, page, part, pixels, w, h, stride, cancel)) return false;
  lift(pixels, w, h, stride);
  return true;
}

bool read_pdf_cover(const ReadPdf *p, AzaBuf *jpeg) {
  enum { SIDE = 1200 };                                         // as every cover that is kept
  float w, h;
  read_pdf_size(p, 0, &w, &h);
  float scale = (float)SIDE / read_most(w, h);
  int32_t wide = (int32_t)read_most(1, w * scale), high = (int32_t)read_most(1, h * scale);
  uint8_t *pixels = aza_alloc_many((size_t)wide * (size_t)high, 4);
  bool done = paint(p, 0, (ReadBox){0, 0, 1, 1}, pixels, wide, high, (size_t)wide * 4, NULL);
  if (done) {
    CGColorSpaceRef srgb = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef c = CGBitmapContextCreate(pixels, (size_t)wide, (size_t)high, 8, (size_t)wide * 4, srgb, (CGBitmapInfo)kCGImageAlphaNoneSkipFirst | kCGBitmapByteOrder32Little);
    CGImageRef image = CGBitmapContextCreateImage(c);
    CFMutableDataRef out = CFDataCreateMutable(NULL, 0);
    CGImageDestinationRef to = CGImageDestinationCreateWithData(out, CFSTR("public.jpeg"), 1, NULL);
    float quality = .85f;
    CFNumberRef number = CFNumberCreate(NULL, kCFNumberFloatType, &quality);
    CFDictionaryRef how = CFDictionaryCreate(NULL, (const void *[]){kCGImageDestinationLossyCompressionQuality}, (const void *[]){number}, 1, &kCFTypeDictionaryKeyCallBacks,
        &kCFTypeDictionaryValueCallBacks);
    CGImageDestinationAddImage(to, image, how);
    done = CGImageDestinationFinalize(to);
    if (done) aza_add(jpeg, aza_bytes(CFDataGetBytePtr(out), (size_t)CFDataGetLength(out)));
    CFRelease(how); CFRelease(number); CFRelease(to); CFRelease(out); CGImageRelease(image); CGContextRelease(c); CGColorSpaceRelease(srgb);
  }
  free(pixels);
  return done;
}
