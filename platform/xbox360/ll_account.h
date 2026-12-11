// LAIKA Launch - the LAIKA 64 account it is linked to (LAIKA Online > Cuenta). LAIKA Launch gets a token of its own
// for the player (the server's `devices`), kept in game:\data\account.txt: by a six-digit code confirmed in LAIKA 64
// (Online > Profile > LAIKA Launch), or at once from this console's LAIKA 64 profile (its token read only then, to ask
// for LAIKA Launch's own; never kept nor logged).
#ifndef LL_ACCOUNT_H
#define LL_ACCOUNT_H

#include <xtl.h>

struct AccountInfo
{
    int linked;
    char name[24], country[4];
    int avatar;
    int minutes, games, rank;   // the player's numbers (-1 until read)
};

// At start: account.txt read, a code still waiting (LAIKA Launch closed meanwhile) watched again.
void AccountStart(void);
void AccountGet(AccountInfo *out);
// The token for the server's requests ("" not linked).
void AccountToken(char *out, int size);

// This console's LAIKA 64 profiles (each copy of LAIKA 64 has its own online.txt: only its gamertag and avatar here),
// newest first; AccountLocal the newest, 0 when none.
#define ACCOUNT_PROFILES_MAX 6
int AccountLocal(char *tag, int tagSize, int *avatar);
int AccountLocalCount(void);
int AccountLocalAt(int i, char *tag, int tagSize, int *avatar, char *where, int whereSize);

// Linking (one at a time, on a thread): ACC_* states.
enum { ACC_IDLE = 0, ACC_ASKING, ACC_WAITING, ACC_LINKED, ACC_FAILED, ACC_EXPIRED };
void AccountLinkCode(void);    // a new code, then waits for LAIKA 64 to confirm it
void AccountLinkLocal(int profile);   // with one of this console's LAIKA 64 profiles (AccountLocalAt)
void AccountLinkCancel(void);
int AccountBusy(void);         // a request or a wait going on
int AccountLinkState(char *code, int codeSize, int *secondsLeft, char *why, int whySize);
void AccountUnlink(void);
// The player's numbers asked again (AccountGet's minutes, games, rank).
void AccountStatsRefresh(void);

// ---- The copies of LAIKA 64 on this console (Mi cuenta > Perfiles de LAIKA 64): each one, with its profile or not ----
#define ACCOUNT_COPIES_MAX 8
struct AccountCopy { char where[48], tag[24]; int avatar, hasProfile; };
void AccountCopiesScan(void);     // looked for again, on a thread (the country the server sees asked too, once)
int AccountCopiesScanning(void);
int AccountCopies(AccountCopy *out, int max);
void AccountCountry(char *out, int size);   // "" until known
void AccountCountryAsk(void);               // asked of the server once, on a thread (the radio's country)
void AccountLinkCopy(int i);      // LAIKA Launch linked with copy i's profile (as AccountLinkLocal)
// Copying one copy's profile to others (mask: bit i, copy i; the one replaced kept as online.txt.bak), or a new
// profile registered from here (written into the copies of the mask, LAIKA Launch linked to it when `link`).
enum { OP_IDLE = 0, OP_WORKING, OP_DONE, OP_FAILED };
void AccountCopyProfile(int from, unsigned mask);
void AccountCreate(const char *tag, int avatar, unsigned mask, int link);
int AccountOpState(char *why, int whySize, int *written);   // OP_*; the server's word or "write"/"read" when it failed
void AccountOpClear(void);

#endif
