// An account that isn't one, for pictures and checks: what the library would say of it is written where the interface reads it.
#include "library/library_inside.h"

static bool is(const char *a, const char *b) { return !strcmp(a, b); }
void pretend(ReadLibrary *l, const char *what) {
  os_unfair_lock_lock(&l->lock);
  Memory *m = &l->memory;
  ReadShelves *now = &m->now;
  const char *who[] = {now->name, now->handle, now->picture, now->identity}, *approve = NULL;
  if (is(what, "out")) now->account = READ_NO_ACCOUNT, memset(who, 0, sizeof who), *now->problem = *l->problem = 0;
  else if (is(what, "away")) now->account = READ_TURNED_AWAY, strlcpy(l->problem, "This device was signed out in the aza app. Sign in again to keep syncing.", sizeof l->problem);
  else if (is(what, "asking")) {
    now->account = READ_ASKING, *now->problem = *l->problem = 0;
    approve = l->phone ? "aza:approve#req=invented" : "https://aza.network/approve#k=mZ3v5Qf1T0o8b2NwXyJr7cLhUeKsGdPa&r=https%3A%2F%2Fread.example%2Faza%2Frequest%2F9557a8a8b00ed7ed41c26f0b8a3e5d17";
  } else if (is(what, "failed")) now->account = READ_NO_ACCOUNT, strlcpy(l->problem, "The code expired.", sizeof l->problem);
  else if (is(what, "whose") || is(what, "in")) {
    now->account = is(what, "in") ? READ_SIGNED_IN : READ_CONFIRMING, *now->problem = *l->problem = 0;
    if (!who[0]) who[0] = "Mira Osei", who[1] = "mira.example", who[3] = "9557a8a8b00ed7ed41c26f0b8a3e5d17";
  } else if (is(what, "nameless")) now->account = READ_CONFIRMING, who[0] = "aza account", who[1] = NULL, who[2] = NULL, who[3] = "9557a8a8b00ed7ed41c26f0b8a3e5d17";
  else {
    // What the sync says of itself: the library makes its words of it as it always does.
    AzaSyncStatus *s = &l->sync_status;
    static const struct { const char *name; AzaSyncState state; int waiting; } states[] = {
        {"syncing", AZA_SYNC_BUSY, 0}, {"sending", AZA_SYNC_BUSY, 3}, {"synced", AZA_SYNC_IDLE, 0}, {"offline", AZA_SYNC_OFFLINE, 2}, {"full", AZA_SYNC_FULL, 12}, {"newer", AZA_SYNC_NEEDS_UPDATE, 0}};
    for (size_t i = 0; i < sizeof states / sizeof *states; i++)
      if (is(what, states[i].name)) l->following = true, s->state = states[i].state, s->files_waiting = states[i].waiting, s->last_ms = (uint64_t)aza_now_ms() - 400000;
    library_settle(l);
  }
  if (l->problem[0]) strlcpy(now->problem, l->problem, sizeof now->problem);
  const char **where[] = {&now->name, &now->handle, &now->picture, &now->identity}, **shown[] = {&now->approve};
  kept_say(m, &m->who, where, who, 4);
  kept_say(m, &m->approve, shown, &approve, 1);
  m->dirty = true;
  kept_publish(m);
  os_unfair_lock_unlock(&l->lock);
  library_raise(l);
}
