// LAIKA Launch - a game's options (X in its details): rename it, pick its
// cover (XboxUnity's, ScreenScraper's by region, a picture of your own), its
// background, its name in another region's words, or look it all up again.
#ifndef LL_GAMEOPTS_H
#define LL_GAMEOPTS_H

#include "ll_games.h"

// What changed in a game (GameEdited's `what`, main.cpp).
enum { EDIT_NAME = 1, EDIT_COVER = 2, EDIT_BACKGROUND = 4, EDIT_RESCRAPE = 8, EDIT_HIDE = 16, EDIT_SECTION = 32 };   // EDIT_SECTION: catHand
void GameEdited(Game *g, int what);
// Every game of the library (the delete's check: no other game in the folder it takes away).
int GamesCount(void);
const Game *GameAt(int i);
// A media result not the options' own (main.cpp's background cycle: ids from 0x01000000); frees its pixels.
struct MediaResult;
void BgMediaResult(MediaResult *r);

void GameOptsOpen(Game *g);
// The details' buttons: GOGROUP_LOOK (cover, background, name) or GOGROUP_MORE (updates, content, hide, look up again, facts).
enum { GOGROUP_LOOK = 0, GOGROUP_MORE };
void GameOptsOpenGroup(Game *g, int group);
// A page the options asked main.cpp to open (once): its title updates, its content.
enum { GOWANT_NONE = 0, GOWANT_TU, GOWANT_CONTENT, GOWANT_INFO, GOWANT_DELETED };   // GOWANT_INFO: the technical facts' card; GOWANT_DELETED: its files gone (main.cpp takes it out of the library)
int GameOptsWants(void);
// 1 while open (it takes the input and draws over the details).
int GameOptsActive(void);
void GameOptsInput(WORD b);
// Textures made from finished downloads (outside UiBegin/UiEnd).
void GameOptsUpdate(void);
void GameOptsDraw(void);

#endif
