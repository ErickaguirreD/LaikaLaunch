// LAIKA Launch - the game library: where games are looked for (scan paths),
// what a scan finds (XEX folders, Games on Demand and Arcade packages), and
// the list kept between starts (game:\data\games.db) with each game's
// favourite mark, play count and scraping state.
#ifndef LL_GAMES_H
#define LL_GAMES_H

#include <xtl.h>
#include <vector>

// What a game is, for the library's tabs.
enum { CAT_360 = 0, CAT_ARCADE, CAT_HOMEBREW, CAT_EMU, CAT_XBOX, CAT_COUNT };   // CAT_XBOX: original Xbox (default.xbe)
// How it is started: a default.xex in a folder, an STFS package (GOD / Arcade), or an original Xbox game's default.xbe.
enum { KIND_XEX = 0, KIND_STFS, KIND_XBE };
// Scraping state: not tried yet, done (cover saved), tried and nothing found.
enum { SCRAPE_NONE = 0, SCRAPE_DONE, SCRAPE_MISSING };

struct Game
{
    char name[96];        // UTF-8
    char path[256];       // what XLaunchNewImage gets
    DWORD titleId;
    int kind, cat;
    int fav, plays;
    DWORD lastPlayed;     // seconds since 2000 (0 never)
    int scraped;
    int renamed;          // named by hand (Opciones > Renombrar / Nombre según región): scraping keeps it
    int coverLocked;      // its cover picked by hand: scraping keeps it
    int bgMode;           // BG_* (BG_DEFAULT: as Ajustes > Biblioteca says)
    int hidden;           // hidden from the library (Opciones > Ocultar juego)
    int catHand;          // the section picked by hand (Más > Mover a otra sección): CAT_* + 1, 0 none
    int catAuto;          // the section the scan or the scraper found (before its path's section and the hand's)
};

// A game's background (Opciones > Fondo del juego).
// The size a game's background picture is kept at (a third of 1080p's width: sharp enough stretched over the screen).
#define BG_SAVE_W 960
#define BG_SAVE_H 540
enum { BG_DEFAULT = 0, BG_EFFECT, BG_PICTURE, BG_BLURRED, BG_COUNT };

// A folder searched for games: `depth` levels of folders below it; `content`
// set for a Content\0000000000000000 folder (packages by title ID).
struct ScanPath
{
    char path[200];
    int depth;
    int content;
    int section;          // every game found here goes to this section: CAT_* + 1, 0 automatic
};

// The scan paths of game:\launch.ini ("path=Hdd1:\Games|2", "path=Hdd1:\Content\0000000000000000|content"),
// or the usual ones when it has none.
void GamesLoadPaths(std::vector<ScanPath> *out);
// The section a path gives the games below it (CAT_* + 1, 0 automatic): the longest path that holds `file`.
int GamesPathSection(const std::vector<ScanPath> &paths, const char *file);
// Its name for the ini ("emu"), on screen ("Emuladores", "Automática" for 0) and its colour (0xRRGGBB).
const char *GamesSectionKey(int section);
const char *GamesSectionName(int section);
DWORD GamesSectionColour(int section);
// The sections in the order they are offered: 0 (automatic), Xbox 360, Arcade, Xbox Clásico, Vídeo y apps, Emuladores.
int GamesSectionAt(int index);
// The paths written to game:\launch.ini (Escanear y scrapear's own editing).
void GamesSavePaths(const std::vector<ScanPath> &paths);

// Every game below the paths (blocks: run it from a worker thread). Games of
// `known` found again keep their marks, counts and scraping state.
// `progress` (any thread) counts the folders looked at.
void GamesScan(const std::vector<ScanPath> &paths, const std::vector<Game> &known, std::vector<Game> *out,
               volatile long *progress);

// The language of the names read from Games on Demand / Arcade packages: their header's slot
// (0 English, 1 Japanese, 2 German, 3 French, 4 Spanish, 5 Italian, 8 Portuguese); English when that one is empty.
void GamesSetNameSlot(int slot);

int GamesLoad(std::vector<Game> *out);
void GamesSave(const std::vector<Game> &games);

// A name made drawable: the symbols the interface's font lacks (shown as "?") taken out or replaced -
// TM and (R) and (C) dropped ("Dead Space(TM) 2", "Far Cry(R) 4"), odd spaces as spaces ("Crysis<no-break space>3"),
// curly quotes and dashes as plain ones; spaces squeezed. In place (UTF-8).
void GamesCleanName(char *name);

// A package's header (CON / LIVE / PIRS: a game on demand, a title update, a save, downloadable content).
struct PackageInfo
{
    DWORD titleId, mediaId, version, baseVersion;
    DWORD contentType;    // 0x00000001 a save, 0x00000002 downloadable content, 0x000B0000 a title update...
    int disc, discs;
    char name[96];        // its display name (UTF-8), in the names' language when it has one
};
int GamesPackageInfo(const char *file, PackageInfo *out);
// A game's media ID, versions and disc number: its XEX's execution info, or its package's header. 1 when read.
int GamesMediaInfo(const char *path, int kind, PackageInfo *out);
// The game in the DVD drive (its path "Dvd:\default.xex"): never saved in games.db.
#define DISC_PATH "Dvd:\\default.xex"
int GamesIsDisc(const Game *g);

// Seconds since 2000-01-01 by the console's clock (play times).
DWORD GamesNow(void);

// This program's own title ID: never listed as a game.
#define LL_TITLE_ID 0x4C4C4E43

#endif
