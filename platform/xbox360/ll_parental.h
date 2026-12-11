// LAIKA Launch - parental control (Ajustes > Consola > Control parental): a four-digit PIN asked to play (no game,
// the locked ones, every one), to open Ajustes, to show the hidden games, to leave (restart LAUNCH or the console).
// All of it in game:\data\parental.txt - deleting it (by FTP, a forgotten PIN) turns it off.
#ifndef LL_PARENTAL_H
#define LL_PARENTAL_H

#include <xtl.h>
#include "ll_games.h"

enum { PLAY_PIN_NONE = 0, PLAY_PIN_LOCKED, PLAY_PIN_ALL, PLAY_PIN_COUNT };
struct ParentalCfg
{
    int on;
    char pin[8];             // four digits ("" none yet)
    int play;                // PLAY_PIN_*
    int settings, hidden, exit;
};

void ParentalLoad(void);
void ParentalSave(void);
ParentalCfg *ParentalGet(void);
int ParentalLocked(const char *path);
void ParentalSetLocked(const char *path, int on);
int ParentalLockedCount(void);

// What is asked: PA_PLAY .. PA_EXIT for main.cpp to do once the PIN is right; the others done here.
enum { PA_PLAY = 0, PA_SETTINGS, PA_HIDDEN, PA_EXIT, PA_NEWPIN, PA_OFF, PA_PANEL, PA_UNLOCK };
// 1: that needs the PIN now (`path`: the game, for PA_PLAY).
int ParentalNeeds(int what, const char *path);

// The PIN asked, over everything: `g` the game it is about (its cover; NULL none), `arg` main.cpp's own number.
// PA_NEWPIN asks the current PIN first (when there is one), then the new one twice; `turnOn` turns parental
// control on after.
void PinOpen(int what, const Game *g, int arg);
void PinNewOpen(int turnOn);
int PinActive(void);
// The buttons while it is open: 1 the PIN was right (PinWhat / PinArg say what for), -1 cancelled, 0 still open.
int PinInput(WORD b);
int PinWhat(void);
int PinArg(void);
void PinDraw(void);
// PA_PANEL let through since (taken once).
int ParentalPanelTake(void);
// A small padlock.
void ParentalLockIcon(float cx, float cy, float s, D3DCOLOR col);

#endif
