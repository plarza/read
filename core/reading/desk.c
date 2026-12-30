// Books made ready before they are opened, so that the page is there in the frame it is asked for: the ones read last as soon as Read starts, any
// other as the finger goes down on it, and the ones closed as they were left.
#include "reader_inside.h"


// ---- a book, open and laid out

bool read_opened(ReadOpened *o, ReadFormat format, const char *path, const char *id, const char *language, AzaError *error) {
  *o = (ReadOpened){.kind = format == READ_PDF_FILE ? &read_pdf_kind : &read_epub_kind};
  if (o->kind->open(o, path, id, language, error)) return true;
  read_opened_end(o);
  return false;
}

static void forget_leaves(ReadOpened *o) {
  for (int k = 0; k < READ_NEAR; k++) aza_snap_drop(o->near[k].leaf);
  memset(o->near, 0, sizeof o->near);
}

void read_opened_end(ReadOpened *o) {
  if (!o->kind) return;
  forget_leaves(o);
  o->kind->close(o);
  *o = (ReadOpened){0};
}

bool read_opened_lay(ReadOpened *o, const ReadTypography *t, float w, float h) {
  bool other = o->kind->lay(o, t, w, h);
  if (other) forget_leaves(o);
  o->w = w;
  o->h = h;
  return other;
}

const ReadLeaf *read_opened_leaf(ReadOpened *o, const void *set, int32_t part, int32_t page) {
  for (int k = 0; k < READ_NEAR; k++) {
    ReadNear *n = &o->near[k];
    if (n->leaf && n->set == set && n->part == part && n->page == page) return n->leaf;
  }
  const ReadLeaf *leaf = o->kind->leaf(o, set, part, page);
  if (!leaf) return NULL;
  ReadNear *n = &o->near[o->nears++ % READ_NEAR];
  aza_snap_drop(n->leaf);
  *n = (ReadNear){set, part, page, leaf};
  return leaf;
}

int32_t read_opened_begins(const ReadOpened *o, const ReadBook *b, double *through) {
  *through = 0;
  if (!b->placed) return o->first;
  int32_t part = b->anchor ? o->kind->part_of(aza_str(b->anchor)) : -1;
  if (part >= 0 && part < o->parts) return *through = -1, part;
  return o->kind->part_at(o, b->progress, through);
}

// ---- the desk

enum { MOST = 8, THREADS = 4 };

typedef struct {
  char *id;
  ReadOpened open;
  bool begun, made, gone;                                       // gone: nobody waits for it any more
  // What it is made from.
  char path[1024];
  char *anchor, *language;
  ReadBook book;
  ReadTypography type;
  float w, h;
} Ready;

static struct {
  pthread_mutex_t lock;
  pthread_cond_t made;
  Ready *all[MOST];                                             // the latest used last
  int32_t count;
  AzaPool *pool;
} desk = {.lock = PTHREAD_MUTEX_INITIALIZER, .made = PTHREAD_COND_INITIALIZER};

static void end(Ready *one) {
  if (!one) return;
  read_opened_end(&one->open);
  free(one->id);
  free(one->anchor);
  free(one->language);
  free(one);
}

static int32_t where(const char *id) {
  for (int32_t k = 0; k < desk.count; k++) if (strcmp(desk.all[k]->id, id) == 0) return k;
  return -1;
}

static Ready *out(int32_t k) {
  Ready *one = desk.all[k];
  memmove(desk.all + k, desk.all + k + 1, sizeof *desk.all * (size_t)(--desk.count - k));
  return one;
}

// Off the desk with the one used longest ago. It is for the caller to end, once the lock is let go of; NULL while it is still being made, as then who makes it does.
static Ready *off(int32_t k) {
  Ready *one = out(k);
  if (one->made) return one;
  one->gone = true;
  return NULL;
}

static void make(void *context) {
  Ready *one = context;
  pthread_mutex_lock(&desk.lock);
  bool gone = one->gone;
  one->begun = true;
  pthread_mutex_unlock(&desk.lock);
  if (!gone && read_opened(&one->open, one->book.format, one->path, one->id, one->language, NULL)) {
    ReadOpened *o = &one->open;
    read_opened_lay(o, &one->type, one->w, one->h);
    o->kind->contents(o, 0, NULL, NULL, NULL);                  // a PDF reads its outline when it is first asked for
    double through;
    int32_t part = read_opened_begins(o, &one->book, &through);
    const void *set = o->scroll ? o->kind->set(o, part) : o->kind->some(o, part, 0);
    if (set) {
      ReadSpan at = {0};
      if (through < 0) o->kind->find(set, aza_str(one->anchor), AZA_NONE, &at);
      const void *there = o->kind->whole(set) ? NULL : o->kind->some(o, part, at.from);
      if (there) aza_snap_drop(set), set = there;
      read_opened_leaf(o, set, part, o->scroll ? 0 : o->kind->page_of(set, at.from));
      aza_snap_drop(set);
    }
  }
  pthread_mutex_lock(&desk.lock);
  one->made = true;
  gone = one->gone;
  pthread_cond_broadcast(&desk.made);
  pthread_mutex_unlock(&desk.lock);
  if (gone) end(one);
}

static AzaPool *pool(void) {                                    // with the lock held
  if (!desk.pool) desk.pool = aza_pool_new("desk", THREADS);
  return desk.pool;
}

void read_desk_work(AzaWork work, void *context) {
  pthread_mutex_lock(&desk.lock);
  AzaPool *p = pool();
  pthread_mutex_unlock(&desk.lock);
  aza_run(p, work, context);
}

void read_ready(ReadLibrary *l, const ReadBook *b, const ReadTypography *t, float w, float h) {
  pthread_mutex_lock(&desk.lock);
  bool here = where(b->id) >= 0;
  pthread_mutex_unlock(&desk.lock);
  Ready *one = AZA_NEW(Ready);
  if (here || !read_library_file(l, b->id, one->path)) {
    free(one);
    return;
  }
  one->id = aza_text(aza_str(b->id));
  one->anchor = aza_text(aza_str(b->anchor));
  one->language = aza_text(aza_str(b->language));
  one->book = (ReadBook){.format = b->format, .placed = b->placed, .anchor = one->anchor, .progress = b->progress};
  one->type = *t;
  one->w = w;
  one->h = h;
  Ready *old = NULL;
  pthread_mutex_lock(&desk.lock);
  AzaPool *p = pool();
  here = where(b->id) >= 0;
  if (!here) {
    if (desk.count == MOST) old = off(0);
    desk.all[desk.count++] = one;
  }
  pthread_mutex_unlock(&desk.lock);
  end(old);
  if (here) end(one);
  else if (!aza_run(p, make, one)) make(one);
}

bool read_desk_take(const char *id, ReadOpened *to) {
  pthread_mutex_lock(&desk.lock);
  int32_t k = where(id);
  if (k < 0) return pthread_mutex_unlock(&desk.lock), false;
  Ready *one = out(k);
  if (!one->made && !one->begun) {                              // still behind others: quicker without it
    one->gone = true;
    pthread_mutex_unlock(&desk.lock);
    return false;
  }
  while (!one->made) pthread_cond_wait(&desk.made, &desk.lock);
  pthread_mutex_unlock(&desk.lock);
  *to = one->open;
  one->open = (ReadOpened){0};
  end(one);
  return to->kind != NULL;
}

bool read_desk_has(const char *id) {
  pthread_mutex_lock(&desk.lock);
  bool has = where(id) >= 0;
  pthread_mutex_unlock(&desk.lock);
  return has;
}

void read_desk_keep(const char *id, ReadOpened *o) {
  Ready *one = AZA_NEW(Ready), *old = NULL;
  one->id = aza_text(aza_str(id));
  one->open = *o;
  one->begun = one->made = true;
  *o = (ReadOpened){0};
  pthread_mutex_lock(&desk.lock);
  int32_t k = where(id);
  if (k >= 0 || desk.count == MOST) old = off(k >= 0 ? k : 0);
  desk.all[desk.count++] = one;
  pthread_mutex_unlock(&desk.lock);
  end(old);
}

void read_ready_forget(void) {
  Ready *all[MOST];
  int32_t count = 0;
  pthread_mutex_lock(&desk.lock);
  while (desk.count) {
    Ready *one = off(desk.count - 1);
    if (one) all[count++] = one;
  }
  pthread_mutex_unlock(&desk.lock);
  while (count) end(all[--count]);
}
