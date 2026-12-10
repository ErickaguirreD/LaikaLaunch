// LAIKA Launch - the library's worker thread: scans (ll_games.cpp) and
// scraping. Covers, names and the Arcade / homebrew tab come from XboxUnity
// (xboxunity.net, public, no key: what Aurora uses); each front cover is kept
// as raw RGBA in game:\cache\covers\<title ID>.raw, so it is downloaded once.
#ifndef LL_SCRAPE_H
#define LL_SCRAPE_H

#include <vector>
#include "ll_games.h"

enum { LIB_IDLE = 0, LIB_SCANNING, LIB_SCRAPING };

struct LibStatus
{
    int phase;
    long folders;          // folders looked at by the scan
    int done, total;       // games scraped / to scrape
    int found, missing;    // covers found / not found this round
    int online;            // -1 not tried, 0 no network, 1 online
    char current[96];      // the game being scraped
};

// What scraping learnt about one game (matched by path).
struct ScrapeResult
{
    char path[256];
    char name[96];
    int cat;
    int scraped;
    int newBackground;     // a background picture was downloaded for it
};

// What scraping follows (Ajustes > Biblioteca).
struct ScrapePrefs
{
    int coverRegion, nameRegion;     // REGION_*
    int nameSource;                  // NAMESRC_*
    int regionFallback, extras, gameBg;
};
void LibSetPrefs(const ScrapePrefs *p);

// XboxUnity's covers of a title (blocking: a worker thread's): id, marked official, year uploaded.
struct UnityCover { unsigned long id; int official, year; };
int UnityCoverList(DWORD titleId, UnityCover *out, int max);
// Where a cover's picture is (https://host/path; blocking).
int UnityCoverPath(DWORD titleId, unsigned long coverId, char *host, int hostSize, char *path, int pathSize);

void LibStart(void);
void LibRequestScan(const std::vector<ScanPath> &paths, const std::vector<Game> &known);
// Scrapes the games given (all of them: the caller picks those to do).
void LibRequestScrape(const std::vector<Game> &games);
// The games' cached ScreenScraper matches checked (XboxUnity's name); only those found wrong scraped again.
void LibRequestVerify(const std::vector<Game> &games);
// The finished scan's list (1 once per scan).
int LibTakeScan(std::vector<Game> *out);
int LibTakeResult(ScrapeResult *r);
void LibGetStatus(LibStatus *s);

// A cover saved by the scraper, as RGBA (malloc'd), NULL when there is none.
unsigned char *CoverLoad(DWORD titleId, int *w, int *h);
void CoverDelete(DWORD titleId);

#endif
