// `readsync`: Read's sync for KOReader on a Kindle, one command a run (main.c). It stands on the same core as the apps: their parser, their library, their account.
#pragma once
#include "sync/log.h"

typedef struct {
  const char *state;                     // what's kept: the sealed sign-in, `library`, `kindle.json`, and what goes to and from the plugin
  const char *keys;                      // the key that opens the sign-in, off the USB drive
  const char *books;                     // the folder KOReader shows
} Dirs;

// Whole or not at all, power cut or not, and for nobody else to read.
bool keep_file(const char *folder, const char *name, AzaStr bytes, AzaError *error);

// ---- the sign-in (account.c)
bool account_begin(const Dirs *dirs, const char *label, AzaBuf *qr, AzaError *error);      // what to show, for the aza app to scan
bool account_wait(const Dirs *dirs, AzaBuf *identity, AzaError *error);                    // until the aza app approved it
bool account_open(const Dirs *dirs, AzaBuf *identity, AzaLog *log, AzaError *error);       // the journal is whoever's that asked
bool account_is_in(const Dirs *dirs);
// The sign-in is over. What was synced stays, unsent changes with it: the same person signing in again goes on from there.
void account_forget(const Dirs *dirs);
void account_forget_library(const Dirs *dirs);                                            // but not the books, which stay on the Kindle

// ---- one round of syncing (sync.c)
typedef struct {
  int32_t downloaded, removed;
  int32_t waiting;                       // books the account hasn't got yet
  bool signed_out;                       // it failed because the person signed this Kindle out in the aza app
  bool anothers;                         // or because the library here is of the account that was signed in before
} Outcome;
// What the Kindle did goes out, what others did comes in, and the books follow. Takes over the log. Without a network the plugin still gets what's known here.
bool sync_round(const Dirs *dirs, const char *identity, AzaLog log, Outcome *out, AzaError *error);
