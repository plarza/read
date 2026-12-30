// What opens over a page without leaving it: a note, where its link is; a picture, as large as the screen; a sound or a film, where it stands.
#include "reader_inside.h"

static struct { const ReadLeaf *of, *leaf; int32_t link; Rect from; Spring in; bool on; AzScroll scroll; } note;   // both held
static struct { const ReadLeaf *leaf; ReadBox box; char words[256]; AzCard card; Closer closer; bool on, moved, nearer; double since; } picture;
static struct { const ReadLeaf *leaf; ReadBox box; char path[1024]; Rect at; } sound;

// ---- links and what they lead to

enum { MOST = 64 };
static struct { Stands on; int32_t link; Rect r; } links[MOST];
static int link_count;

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
    note = (typeof(note)){.of = l, .leaf = found, .link = link, .from = from, .in = {.to = 1}, .on = true};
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
  picture.closer.how = CLOSER_RESTS;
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
  picture.closer = (Closer){.z = 1};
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
static void plays(const Stands *s, ReadBox box, const ReadPicture *p) {
  bool same = sound.leaf == s->leaf && sound.box.x == box.x && sound.box.y == box.y;
  sound_end();
  if (same) return;
  AzaError why = {};
  if (!read_picture_media_file(p, sound.path, &why)) {
    az_felt(AZ_NO);
    return say(*why.message ? kept(why.message) : "It can’t be played");
  }
  sound.leaf = aza_snap_hold(s->leaf);
  sound.box = box;
  sound.at = as_seen(off_leaf(s, box));
  host.wish(UI_PLAY, sound.path, sound.at);
}

void media_draw(const ReadPicture *p, Rect r, Color c) {        // where one waits to be touched; while it plays the system's own stands here
  float m = r.y + r.h / 2, big = minf(r.h, p->kind == READ_SOUND ? 44 : 64) / 2;
  if (p->kind == READ_VIDEO) {
    float x = r.x + r.w / 2;
    az_fill((Rect){x - big, m - big, big * 2, big * 2}, big, fade(BLACK, .56f * c.a));
    return az_icon(AZ_PLAY, x, m, big * .8f, fade(WHITE, c.a));
  }
  Rect bar = {r.x, m - big, minf(r.w, 360), big * 2};
  char words[128];
  size_t n = p->words.length < sizeof words - 1 ? p->words.length : sizeof words - 1;
  if (n) memcpy(words, p->words.at, n);
  words[n] = 0;
  az_fill(bar, big, fade(c, .08f));
  az_fill((Rect){bar.x + 5, m - big + 5, big * 2 - 10, big * 2 - 10}, big - 5, fade(c, .92f));
  az_icon(AZ_PLAY, bar.x + big, m, big * .62f, fade(paper_color(1), c.a));
  az_text(bar.x + big * 2 + 6, m + 5, n ? words : "Listen", within((TextStyle){.size = 15, .weight = 560, .color = fade(c, .92f)}, bar.w - big * 2 - 24));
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
  if (n >= 0 && n < link_count) follows(&links[n].on, links[n].link);
}
static const ReadLeaf *known[2];                                // whose names are known, held: said again in each frame, worked out once
void notes_forget(void) {
  sound_end();
  note_drop();
  picture_drop();
  for (int i = 0; i < 2; i++)
    if (known[i]) aza_snap_drop(known[i]), known[i] = NULL;
  link_count = 0;
}
void notes_say(void) {
  static struct { int32_t link; ReadBox box; char name[64]; } its[2][MOST / 2];
  static int its_n[2];
  link_count = 0;
  if (here.now.scroll) return;                                 // a chapter may have thousands: there they are found under the finger
  Stands all[2];
  int n = stands(all, 2);
  for (int i = 0; i < n; i++) {
    const ReadLeaf *l = all[i].leaf;
    if (!words_known(l)) continue;
    if (known[i] != l) {
      if (known[i]) aza_snap_drop(known[i]);
      known[i] = aza_snap_hold(l);
      its_n[i] = 0;
      int32_t k = 0;
      if (!here.pdf) READ_PARTITION(k, l->link_count, j, l->links[j].span.to <= l->span.from);
      for (; k < l->link_count && its_n[i] < MOST / 2; k++) {
        ReadSpan words = link_words(l, k);
        if (words.from >= l->span.to) break;
        if (words.from >= words.to) continue;
        ReadBox lines[8];
        AzaBuf name = {};
        l->way->copied(l, words, &name);
        for (int32_t j = 0, m = l->way->boxes(l, words, lines, 8); j < m && its_n[i] < MOST / 2; j++) {
          auto to = &its[i][its_n[i]++];
          to->link = k, to->box = lines[j];
          az_copy_text(to->name, sizeof to->name, j ? "" : name.at ? name.at : "Link");
        }
        aza_free(&name);
      }
    }
    for (int k = 0; k < its_n[i]; k++) {
      links[link_count] = (typeof(*links)){all[i], its[i][k].link, off_leaf(all + i, its[i][k].box)};
      Rect r = links[link_count].r;
      az_hot((Rect){r.x - 2, r.y - 2, r.w + 4, r.h + 4}, H_LINK, link_count++, its[i][k].name);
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
  Rect to = {mixf(f.x, r.x, in), mixf(f.y, r.y, in), maxf(mixf(f.w, r.w, in), 1), maxf(mixf(f.h, r.h, in), 1)};   // it unfolds from the number that was touched
  bool still = fabsf(in - 1) < .001f;
  float round = minf(24, minf(to.w, to.h) / 2);
  if (!still) az_shadow((Rect){to.x, to.y + 5, to.w, to.h}, round, 16, fade(BLACK, .16f));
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
  if (still) az_card_keep(card);
  else {
    float k = mixf(.5f, 1, in), x = mixf(f.x + f.w / 2 - r.w * .25f, r.x, in), y = mixf(f.y + f.h / 2, r.y, in);
    az_card_end(card, to, round, k, (Vec2){x - r.x * k, y - r.y * k});
    az_stroke(to, round, .5f, ink(.16f));
  }
  if (!note.on) az_unmark(before);
}

// ---- the picture that is looked at

static Rect fitted(void) {
  float edge = on.wide ? 40 : 0, w = on.w - edge * 2, h = on.h - (on.wide ? 80 : on.top + on.foot + 32), k = minf(w / maxf(picture.box.w, 1), h / maxf(picture.box.h, 1));
  return (Rect){(on.w - picture.box.w * k) / 2, (on.h - picture.box.h * k) / 2, picture.box.w * k, picture.box.h * k};
}
static Bounds its_bounds(void) { return (Bounds){fitted(), {0, 0, on.w, on.h}}; }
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
  float dark = clampf(in, 0, 1) * (1 - .8f * off);
  if (picture.on) az_cover(false);
  az_fill((Rect){0, 0, on.w, on.h}, 0, fade(BLACK, dark));
  float k = r.w / maxf(picture.box.w, 1), x0 = maxf(-r.x, 0) / k, y0 = maxf(-r.y, 0) / k, x1 = minf(picture.box.w, (on.w - r.x) / k), y1 = minf(picture.box.h, (on.h - r.y) / k);
  if (x1 > x0 && y1 > y0) {
    ReadPaper white = read_paper(READ_WHITE, false);           // as it was printed
    az_fill(r, 0, fade(WHITE, clampf(in * 2, 0, 1)));
    sheet_draw(picture.leaf, &white, NULL, 0, (Sheet){r.x - picture.box.x * k, r.y - picture.box.y * k, k, {picture.box.x + x0, picture.box.y + y0, x1 - x0, y1 - y0}, 1});   // it cuts itself: a clip round what is drawn at another size is of that size
  }
  if (*picture.words && picture.closer.z < 1.03f) {
    TextStyle t = {.size = 14, .weight = 450, .color = fade(WHITE, .72f * ease(dark, .6f, 1)), .flags = TEXT_CENTER};
    float w = minf(on.w - 64, 520), y = minf(to.y + to.h + 30, on.h - on.foot - 28);
    if (t.color.a > .01f) az_paragraph_short(on.w / 2, y, w, picture.words, t, 19, 2);
  }
  if (picture.on) az_hot((Rect){0, 0, on.w, on.h}, H_PICTURE, 0, *picture.words ? picture.words : "Picture");
}
void picture_hand(const AzHand *h) {
  if (h->phase == AZ_TOUCH) picture.moved = false, picture.since = h->t, picture.nearer = picture.closer.z > 1.03f;
  if (!picture.moved && hypotf(h->x - h->x0, h->y - h->y0) > 4) picture.moved = true;
  if (picture.nearer) closer_hand(&picture.closer, its_bounds(), h);
  else if (az_card_hand(&picture.card, h, on.w, on.h)) picture.on = false;
  if (h->phase == AZ_UP && !picture.moved && h->t - picture.since < .35) picture_close();
}
void picture_nudge(float dx, float dy) {
  if (picture.closer.z > 1.03f) closer_by(&picture.closer, its_bounds(), dx, dy);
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
  closer_pinch(&picture.closer, its_bounds(), phase, scale, x, y);
  return true;
}

// ---- all three

void notes_draw(void) {
  note_draw();
  picture_draw();
}
bool notes_step(float dt) {
  bool moving = false;
  if (note.leaf) {
    moving |= az_moves(&note.in, dt, note.on ? AZ_FEEL_MENU : AZ_FEEL_QUICK);
    if (!note.on && note.in.at < .02f) note_drop();
  }
  if (picture.leaf) {
    moving |= az_card_step(&picture.card, dt);
    moving |= closer_step(&picture.closer, its_bounds(), dt);
    if (!picture.on && picture.card.in.at < .004f) picture_drop();
  }
  if (sound.leaf) {                                            // it goes where its page goes, and ends with it
    Stands all[8];
    int i = 0, n = stands(all, 8);
    while (i < n && all[i].leaf != sound.leaf) i++;
    Rect r = i < n ? as_seen(off_leaf(all + i, sound.box)) : (Rect){};
    if (i == n) sound_end();
    else if (fabsf(r.x - sound.at.x) + fabsf(r.y - sound.at.y) + fabsf(r.w - sound.at.w) > .25f) host.wish(UI_PLAY, sound.path, sound.at = r);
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
