// What opens over a page without leaving it: a note, where its link is; a picture, as large as the screen; a sound or a film, where it stands.
#include "reader_inside.h"

static struct { const ReadLeaf *of, *leaf; int32_t link; Rect from; Spring in; bool on; AzScroll scroll; } note;   // both held
static struct { const ReadLeaf *leaf; ReadBox box; char words[256]; AzCard card; AzCloser closer; bool on, moved, nearer; double since; } picture;
static struct {                                                // a sound, or a film
  const ReadLeaf *leaf;
  const ReadPicture *what;
  ReadBox box;
  char path[1024];
  Rect at;                                                    // where a film stands
  double told, when, length, grip;                            // how far a sound was when the system last said, and when that was; where it was as a hand took it
  bool going, fresh, held;                                    // fresh: `when` is the next frame
} sound;

// ---- links and what they lead to

enum { MOST = 64 };
typedef struct { Stands on; int32_t link; const ReadPicture *what; ReadBox box; } Thing;   // what: not a link, but this
static Thing things[MOST];
static int thing_count;

static Rect link_place(const Stands *s, int32_t link) {        // its first line
  ReadBox one[1];
  return s->leaf->way->boxes(s->leaf, link_words(s->leaf, link), one, 1) ? off_leaf(s, one[0]) : (Rect){on.w / 2, on.h / 2, 0, 0};
}
static void note_drop(void) {
  if (note.leaf) aza_snap_drop(note.leaf), aza_snap_drop(note.of);
  az_scroll_forget(&note, sizeof note);
  note = (typeof(note)){};
}
void note_close(void) { note.on = false, note.in.to = 0; }
bool note_open(void) { return note.on; }
static Rect note_place(void);
static float note_wide(void) { return minf(on.w - on.left - on.right - 32, 448); }

static void follows(const Stands *s, int32_t link) {
  const ReadLeaf *l = s->leaf;
  const ReadLeaf *found = l->links[link].outside.length ? NULL : read_note_of(here.r, l, link, note_wide() - 40);
  az_felt(AZ_TICK);
  if (found) {
    Rect from = link_place(s, link);
    aza_snap_hold(l);
    note_drop();
    note = (typeof(note)){.of = l, .leaf = found, .link = link, .from = from, .in = {.5f, 1, 0}, .on = true};
    if (found->vertical) note.scroll.at = maxf(found->w + 40 - note_place().w, 0);
    return;
  }
  aza_snap_hold(l);
  note_close();
  reader_controls(false);
  read_go_link(here.r, l, link);
  aza_snap_drop(l);
}
static int32_t link_near(const ReadLeaf *l, Vec2 p) {          // a fingertip is wider than a raised number
  static const float WAYS[][2] = {{0, 0}, {0, -8}, {0, 8}, {-8, 0}, {8, 0}, {-7, -7}, {7, -7}, {-7, 7}, {7, 7}};
  for (int i = 0; i < (on.wide ? 1 : 9); i++) {
    int32_t k = l->way->link(l, p.x + WAYS[i][0], p.y + WAYS[i][1]);
    if (k >= 0 && k < l->link_count) return k;
  }
  return -1;
}

// ---- a picture

void picture_close(void) {
  if (!picture.on) return;
  picture.on = false;
  picture.closer.how = AZ_CLOSER_RESTS;
  az_card_back(&picture.card);
}
bool picture_open(void) { return picture.on; }
static void picture_drop(void) {
  if (picture.leaf) aza_snap_drop(picture.leaf);
  picture = (typeof(picture)){};
}
static void look(const ReadLeaf *l, ReadBox box, const ReadPicture *p) {
  aza_snap_hold(l);
  picture_drop();
  picture.leaf = l, picture.box = box, picture.on = true;
  picture.closer = (AzCloser){.z = 1};
  size_t n = p->words.length < sizeof picture.words - 1 ? p->words.length : sizeof picture.words - 1;
  char all[sizeof picture.words] = "";
  if (n) memcpy(all, p->words.at, n);
  az_copy_text(picture.words, sizeof picture.words, all);
  az_card_open(&picture.card);
  reader_controls(false);
}
static bool can_look(const ReadPicture *p) { return p->kind == READ_IMAGE || p->kind == READ_DRAWING; }

// ---- a sound or a film

void sound_end(void) {
  if (!sound.leaf) return;
  aza_snap_drop(sound.leaf);
  sound = (typeof(sound)){};
  host.wish(UI_PLAY, "", (Rect){});
}
static bool heard(void) { return sound.leaf && sound.what->kind == READ_SOUND; }
static double sound_now(void) {
  double at = sound.told + (sound.going && !sound.fresh && !sound.held ? on.now - sound.when : 0);
  return fmin(fmax(at, 0), sound.length > 0 ? sound.length : at);
}
void ui_playing(double at, double length, bool going) {
  if (!heard() || sound.held) return;
  bool ends = !going && length > 0 && at >= length - 1 / 16.0;
  sound.told = ends ? 0 : at, sound.length = length, sound.going = going, sound.fresh = true;
  az_wake();
}
static void sound_rests(bool yes) {
  sound.told = sound_now(), sound.going = !yes, sound.fresh = true;
  az_felt(AZ_TICK);
  host.wish(UI_PAUSE, yes ? "1" : "", (Rect){});
}
static void sound_goes(double to) {
  char at[32];
  sound.told = fmin(fmax(to, 0), sound.length), sound.fresh = true;
  snprintf(at, sizeof at, "%.3f", sound.told);
  host.wish(UI_SEEK, at, (Rect){});
}
void sound_hand(const AzHand *h) {
  if (!heard()) return;
  if (h->phase == AZ_TOUCH) sound.grip = sound_now(), sound.held = false;
  if (h->phase == AZ_MOVE && sound.length > 0 && (sound.held || fabsf(h->x - h->x0) > 4)) {
    if (!sound.held) az_felt(AZ_GRAB);
    sound.held = true;
    sound.told = fmin(fmax(sound.grip + (h->x - h->x0) / maxf(sound.box.w, 1) * sound.length, 0), sound.length);
  }
  if (h->phase < AZ_UP) return;
  bool held = sound.held;
  sound.held = false;
  if (held) sound_goes(sound.told);
  else if (h->phase == AZ_UP) sound_rests(sound.going);
}
void sound_nudge(int by) {
  if (heard() && sound.length > 0) sound_goes(sound_now() + 8 * by);
}
static void minutes(char out[16], double seconds) {
  int s = (int)seconds;
  if (s >= 3600) snprintf(out, 16, "%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60);
  else snprintf(out, 16, "%d:%02d", s / 60, s % 60);
}
AzValue sound_value(void) {
  AzValue v = {.kind = AZ_SLIDER};
  char at[16], of[16];
  minutes(at, sound_now()), minutes(of, sound.length);
  snprintf(v.text, sizeof v.text, "%s, %s of %s", sound.going ? "Playing" : "Paused", at, of);
  return v;
}
static void plays(const Stands *s, ReadBox box, const ReadPicture *p) {
  bool same = sound.leaf == s->leaf && sound.what == p;
  if (same && heard()) return sound_rests(sound.going);
  sound_end();
  if (same) return;
  AzaError why = {};
  if (!read_picture_media_file(p, sound.path, &why)) {
    az_felt(AZ_NO);
    return say(*why.message ? kept(why.message) : "It can’t be played");
  }
  az_felt(AZ_TICK);
  sound.leaf = aza_snap_hold(s->leaf);
  sound.what = p, sound.box = box;
  sound.going = sound.fresh = true;
  if (!heard()) sound.at = as_seen(off_leaf(s, box));
  host.wish(UI_PLAY, sound.path, sound.at);
}

static const char *name_of(const ReadPicture *p, const char *none) { return p->words.length ? kept_format("%.*s", (int)(p->words.length < 128 ? p->words.length : 128), p->words.at) : none; }
void media_draw(const ReadPicture *p, Rect r, Color c) {        // one waits to be touched; a film that plays has the system's own standing here
  float m = r.y + r.h / 2, big = minf(r.h, p->kind == READ_SOUND ? 44 : 64) / 2;
  if (p->kind == READ_VIDEO) {
    float x = r.x + r.w / 2;
    az_fill((Rect){x - big, m - big, big * 2, big * 2}, big, fade(BLACK, .56f * c.a));
    return az_icon(AZ_PLAY, x, m, big * .8f, fade(WHITE, c.a));
  }
  Rect bar = {r.x, m - big, r.w, big * 2};
  bool mine = heard() && sound.what == p;
  az_fill(bar, big, fade(c, .08f));
  float left = bar.x + big * 2 + 6, room = bar.w - big * 2 - 24;
  if (mine && sound.length > 0) {                              // it fills as it goes on
    double at = sound_now();
    float done = clampf((float)(at / sound.length), 0, 1) * bar.w;
    az_clip((Rect){bar.x, bar.y, done, bar.h});
    az_fill(bar, big, fade(c, .10f));
    az_unclip();
    char now[16], of[16];
    minutes(now, at), minutes(of, sound.length);
    room -= az_text(bar.x + bar.w - 18, m + 4.5f, room > 160 ? kept_format("%s / %s", now, of) : now, numbers(at_right((TextStyle){.size = 13, .weight = 470, .color = fade(c, .6f)}))) + 12;
    if (sound.going) az_wake_in(clampf((float)sound.length / (bar.w * on.scale), 1 / 64.f, .25f));
  }
  az_fill((Rect){bar.x + 5, m - big + 5, big * 2 - 10, big * 2 - 10}, big - 5, fade(c, .92f));
  az_icon(mine && sound.going ? AZ_PAUSE : AZ_PLAY, bar.x + big, m, big * .62f, fade(paper_color(1), c.a));
  if (room > 24) az_text(left, m + 5, name_of(p, "Listen"), within((TextStyle){.size = 15, .weight = 560, .color = fade(c, .92f)}, room));
}

bool notes_tap(const Stands *s, float x, float y) {
  Vec2 p = on_leaf(s, x, y);
  int32_t link = link_near(s->leaf, p);
  if (link >= 0) return follows(s, link), true;
  const ReadPicture *what = NULL;
  ReadBox box = {};
  if (s->leaf->way->picture(s->leaf, p.x, p.y, &what, &box) < 0 || !what) return false;
  if (what->kind == READ_SOUND || what->kind == READ_VIDEO) return plays(s, box, what), true;
  bool whole = box.w * box.h * s->scale * s->scale > .5f * here.page.w * here.page.h;   // it is the page: a touch there is the page's
  if (!can_look(what) || whole) return false;
  look(s->leaf, box, what);
  return true;
}
void notes_link(int n) {
  if (n >= 0 && n < thing_count && !things[n].what) follows(&things[n].on, things[n].link);
}
void notes_thing(int n) {
  if (n < 0 || n >= thing_count || !things[n].what) return;
  const Thing *t = things + n;
  if (can_look(t->what)) look(t->on.leaf, t->box, t->what);
  else plays(&t->on, t->box, t->what);
}

// What of a leaf is said to be there: worked out once for each stretch of it that is on the screen, though it is said in each frame.
typedef struct { const ReadLeaf *leaf; int32_t from, to, first, last; int count; struct { int32_t link; const ReadPicture *what; ReadBox box; char name[128]; } all[MOST / 2]; } Known;   // links from … to, and the places of the first and the last picture. The leaf is held
static Known known[4];
static void known_drop(Known *k) {
  if (k->leaf) aza_snap_drop(k->leaf);
  k->leaf = NULL, k->count = 0;
}
void notes_forget(void) {
  sound_end();
  note_drop();
  picture_drop();
  for (int i = 0; i < 4; i++) known_drop(known + i);
  thing_count = 0;
}
static void learns(Known *k, const ReadLeaf *l, int32_t from, int32_t to, int32_t first, int32_t last) {
  known_drop(k);
  k->leaf = aza_snap_hold(l);
  k->from = from, k->to = to, k->first = first, k->last = last;
  for (int32_t i = from; i < to && k->count < MOST / 2; i++) {
    ReadSpan words = link_words(l, i);
    if (words.from >= words.to) continue;
    ReadBox lines[8];
    AzaBuf name = {};
    l->way->copied(l, words, &name);
    for (int32_t j = 0, m = l->way->boxes(l, words, lines, 8); j < m && k->count < MOST / 2; j++) {
      auto one = &k->all[k->count++];
      one->link = i, one->what = NULL, one->box = lines[j];
      az_copy_text(one->name, sizeof one->name, j ? "" : name.at ? name.at : "Link");
    }
    aza_free(&name);
  }
  for (int32_t at = first; at >= 0 && at <= last && k->count < MOST / 2; at++) {
    const ReadPicture *what = NULL;
    ReadBox box;
    if (l->units[at] != 0xFFFC || !l->way->boxes(l, (ReadSpan){at, at + 1}, &box, 1) || l->way->picture(l, box.x + box.w / 2, box.y + box.h / 2, &what, &box) < 0 || !what || what->kind == READ_RULE) continue;
    auto one = &k->all[k->count++];
    one->link = -1, one->what = what, one->box = box;
    az_copy_text(one->name, sizeof one->name, what->kind == READ_SOUND ? name_of(what, "Listen") : what->kind == READ_VIDEO ? "Play the film" : what->words.length ? kept_format("Picture, %s", name_of(what, "")) : "Picture");
  }
}
void notes_say(void) {
  thing_count = 0;
  Stands all[4];
  int n = stands(all, 4);
  for (int i = 0; i < n; i++) {
    const ReadLeaf *l = all[i].leaf;
    if (!words_known(l)) continue;
    ReadSpan seen = marking_seen(all + i, l->length);
    int32_t from = 0, to, first = -1, last = -1;
    if (!here.pdf) READ_PARTITION(from, l->link_count, j, l->links[j].span.to <= seen.from);
    for (to = from; to < l->link_count && (here.pdf || l->links[to].span.from < seen.to) && to - from < MOST;) to++;
    for (int32_t at = seen.from; !here.pdf && at < seen.to; at++)
      if (l->units[at] == 0xFFFC) first = first < 0 ? at : first, last = at;
    Known *k = known + i;
    if (k->leaf != l || k->from != from || k->to != to || k->first != first || k->last != last) learns(k, l, from, to, first, last);
    for (int j = 0; j < k->count && thing_count < MOST; j++) {
      Rect r = off_leaf(all + i, k->all[j].box);
      if (r.y + r.h < 0 || r.y > on.h || r.x + r.w < 0 || r.x > on.w) continue;
      const ReadPicture *what = k->all[j].what;
      bool plays_ = what && heard() && sound.what == what;
      things[thing_count] = (Thing){all[i], k->all[j].link, what, k->all[j].box};
      az_hot((Rect){r.x - 2, r.y - 2, r.w + 4, r.h + 4}, plays_ ? H_SOUND : what ? H_THING : H_LINK, thing_count++, k->all[j].name);
    }
  }
}

// ---- a note, on glass

static Rect note_place(void) {
  bool down = note.leaf->vertical;                             // its lines run down: it is as wide as it comes
  float most = on.w - on.left - on.right - 32, w = down ? clampf(note.leaf->w + 40, 200, most) : note_wide(), high = note.leaf->h + 24 + 45;
  return beside_words(note.from, w, down ? high : minf(high, on.h * .5f));
}
static Stands note_stands(Rect r) {                             // one that runs down begins at its right
  const ReadLeaf *l = note.leaf;
  if (l->vertical) return (Stands){l, r.x + r.w - 20 - l->w + maxf(l->w + 40 - r.w, 0) - note.scroll.at, r.y + 12, 1};
  return (Stands){l, r.x + 20, r.y + 12 - note.scroll.at, 1};
}
static void note_draw(void) {
  if (!note.leaf || note.in.at < .01f) return;
  Rect r = note_place(), f = note.from;
  float in = note.in.at, text = r.h - 45;
  if (note.on) az_cover(true);
  AzMark before = az_mark();
  int card = az_card_begin();
  az_hot(r, H_NOTE, 0, "");
  pane(r, 24, .94f);
  az_clip((Rect){r.x, r.y + 1, r.w, text - 1});
  Stands s = note_stands(r);
  bool down = note.leaf->vertical;
  sheet_draw(note.leaf, &here.paper, NULL, 0, (Sheet){s.x, s.y, 1, down ? (Rect){-16, 0, note.leaf->w + 32, note.leaf->h} : (Rect){-16, maxf(note.scroll.at - 12, 0), note.leaf->w + 32, text}, 1});
  az_unclip();
  az_fill((Rect){r.x + 20, r.y + text, r.w - 40, .5f}, 0, ink(.16f));
  Rect go = {r.x, r.y + text, r.w, 45};
  float lit = maxf(az_over(go) ? .05f : 0, .10f * az_press(H_NOTE_GO, 0));
  if (lit > .002f) az_clip(go), az_fill(r, 24, ink(lit)), az_unclip();
  az_text(r.x + 20, r.y + text + 28, "Go to the note", (TextStyle){.size = 14.5f, .weight = 560, .color = ink(.9f)});
  az_icon(AZ_RIGHT, r.x + r.w - 24, r.y + text + 23, 12, ink(.5f));
  az_hot(go, H_NOTE_GO, 0, "Go to the note");
  note.scroll.across = down;
  az_scroll_area(&note.scroll, (Rect){r.x, r.y, r.w, text}, down ? note.leaf->w + 40 - r.w : note.leaf->h + 24 - text);
  grown(card, r, clampf(f.x + f.w / 2, r.x + 24, r.x + r.w - 24), r.y > f.y ? r.y : r.y + r.h, in);   // out of the number that was touched
  if (!note.on) az_unmark(before);
}

// ---- the picture that is looked at

static Rect fitted(void) {
  float edge = on.wide ? 40 : 0, w = on.w - edge * 2, h = on.h - (on.wide ? 80 : on.top + on.foot + 32), k = minf(w / maxf(picture.box.w, 1), h / maxf(picture.box.h, 1));
  return (Rect){(on.w - picture.box.w * k) / 2, (on.h - picture.box.h * k) / 2, picture.box.w * k, picture.box.h * k};
}
static AzCloserIn its_bounds(void) { return (AzCloserIn){fitted(), {0, 0, on.w, on.h}}; }
static void picture_draw(void) {
  if (!picture.leaf) return;
  Stands all[8], s = {picture.leaf, here.page.x, here.page.y, 1};
  for (int i = 0, n = stands(all, 8); i < n; i++)
    if (all[i].leaf == picture.leaf) s = all[i];
  Rect from = off_leaf(&s, picture.box), to = fitted();
  const AzCard *c = &picture.card;
  float in = c->in.at, off = az_card_away(c, on.h), small = 1 - .4f * off;
  Rect r = {mixf(from.x, to.x, in), mixf(from.y, to.y, in), mixf(from.w, to.w, in), mixf(from.h, to.h, in)};
  r = (Rect){c->fx + (r.x - c->fx) * small + c->x.at, c->fy + (r.y - c->fy) * small + c->y.at, r.w * small, r.h * small};
  float z = mixf(1, picture.closer.z, clampf(in, 0, 1));
  r = (Rect){picture.closer.x * clampf(in, 0, 1) + r.x * z, picture.closer.y * clampf(in, 0, 1) + r.y * z, r.w * z, r.h * z};
  float ground = clampf(in, 0, 1) * (1 - .8f * off);
  bool dark = here.paper.dark;                                 // it lies on what the page is made of; on a dark one, as it was printed
  if (picture.on) az_cover(false);
  if (in < .999f) az_fill(from, 0, paper_color(1));            // it isn't in two places
  az_fill((Rect){0, 0, on.w, on.h}, 0, dark ? fade(BLACK, ground) : paper_color(ground));
  float k = r.w / maxf(picture.box.w, 1), x0 = maxf(-r.x, 0) / k, y0 = maxf(-r.y, 0) / k, x1 = minf(picture.box.w, (on.w - r.x) / k), y1 = minf(picture.box.h, (on.h - r.y) / k);
  if (x1 > x0 && y1 > y0) {
    ReadPaper paper = dark ? read_paper(READ_WHITE, false) : here.paper;
    if (dark) az_fill((Rect){r.x + .5f, r.y + .5f, r.w - 1, r.h - 1}, 0, fade(WHITE, clampf(in * 2, 0, 1)));
    sheet_draw(picture.leaf, &paper, NULL, 0, (Sheet){r.x - picture.box.x * k, r.y - picture.box.y * k, k, {picture.box.x + x0, picture.box.y + y0, x1 - x0, y1 - y0}, 1});   // it cuts itself: a clip round what is drawn at another size is of that size
  }
  if (*picture.words && picture.closer.z < 1.03f) {
    TextStyle t = {.size = 14, .weight = 450, .color = fade(dark ? WHITE : ink(1), .72f * ease(ground, .6f, 1)), .flags = TEXT_CENTER};
    float w = minf(on.w - 64, 520), y = minf(to.y + to.h + 30, on.h - on.foot - 28);
    if (t.color.a > .01f) az_paragraph_short(on.w / 2, y, w, picture.words, t, 19, 2);
  }
  if (picture.on) az_hot((Rect){0, 0, on.w, on.h}, H_PICTURE, 0, *picture.words ? picture.words : "Picture");
}
void picture_hand(const AzHand *h) {
  if (h->phase == AZ_TOUCH) picture.moved = false, picture.since = h->t, picture.nearer = !az_closer_flat(&picture.closer);
  if (!picture.moved && hypotf(h->x - h->x0, h->y - h->y0) > 4) picture.moved = true;
  if (picture.nearer) az_closer_hand(&picture.closer, its_bounds(), h);
  else if (az_card_hand(&picture.card, h, on.w, on.h)) picture.on = false;
  if (h->phase == AZ_UP && !picture.moved && h->t - picture.since < .35) picture_close();
}
void picture_nudge(float dx, float dy) {
  if (!az_closer_flat(&picture.closer)) az_closer_by(&picture.closer, its_bounds(), dx, dy);
}
bool picture_pinch(AzPhase phase, float scale, float x, float y) {
  if (!picture.on && phase == AZ_TOUCH && !here.pdf) {         // two fingers on one take it off the page
    Stands s;
    const ReadPicture *what = NULL;
    ReadBox box = {};
    if (!stands_at(x, y, &s)) return false;
    Vec2 p = on_leaf(&s, x, y);
    if (s.leaf->way->picture(s.leaf, p.x, p.y, &what, &box) < 0 || !what || !can_look(what)) return false;
    look(s.leaf, box, what);
  }
  if (!picture.on) return false;
  az_closer_pinch(&picture.closer, its_bounds(), phase, scale, x, y);
  return true;
}

// ---- all three

void notes_draw(void) {
  note_draw();
  picture_draw();
}
static bool stands_on(const ReadLeaf *l, Stands *out) {        // also while it moves
  if (!here.now.scroll) return pages_where(l, out);
  Stands all[8];
  for (int i = 0, n = stands(all, 8); i < n; i++)
    if (all[i].leaf == l) return *out = all[i], true;
  return false;
}
bool notes_step(float dt) {
  bool moving = false;
  if (note.leaf) {
    moving |= az_moves(&note.in, dt, note.on ? AZ_FEEL_MENU : AZ_FEEL_QUICK);
    if (!note.on && note.in.at < .02f) note_drop();
  }
  if (picture.leaf) {
    moving |= az_card_step(&picture.card, dt);
    moving |= az_closer_step(&picture.closer, its_bounds(), dt);
    if (!picture.on && picture.card.in.at < .004f) picture_drop();
  }
  if (sound.leaf) {                                            // it goes where its page goes, and ends with it. The system draws a film over everything: nothing may come over it
    Stands s = {};
    bool there = stands_on(sound.leaf, &s), film = !heard();
    if (!there || (film && (panel_now() || note.on || picture.on || reader_in() < 1))) return sound_end(), moving;
    if (sound.fresh) sound.fresh = false, sound.when = on.now;
    Rect r = as_seen(off_leaf(&s, sound.box));
    if (film && fabsf(r.x - sound.at.x) + fabsf(r.y - sound.at.y) + fabsf(r.w - sound.at.w) > .25f) host.wish(UI_PLAY, sound.path, sound.at = r);
  }
  return moving;
}
void notes_act(AzHot h, float x, float y) {
  if (h.what == H_PICTURE) return picture_close();
  if (!note.leaf || !here.r) return;
  if (h.what == H_NOTE) {                                      // a note may have links of its own
    Stands s = note_stands(note_place());
    int32_t link = link_near(s.leaf, on_leaf(&s, x, y));
    if (link >= 0) follows(&s, link);
    return;
  }
  if (h.what == H_NOTE_GO) {
    const ReadLeaf *of = aza_snap_hold(note.of);
    int32_t link = note.link;
    note_close();
    read_go_link(here.r, of, link);
    aza_snap_drop(of);
  }
}
