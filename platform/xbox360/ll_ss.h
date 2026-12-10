// LAIKA Launch - ScreenScraper (screenscraper.fr, LAIKA 64's developer
// account): a game found by its name among the Xbox 360's (system 33), its
// names and box covers by region, its fan art and screenshots. What it says
// is kept in game:\cache\ss\<title ID>.txt (the media by game number and
// name: the developer credentials are never written to disk).
#ifndef LL_SS_H
#define LL_SS_H

#include <xtl.h>

#define SS_MAX_NAMES 16
#define SS_MAX_BOXES 24
#define SS_MAX_ART 12
#define SS_MAX_LANGS 7
#define SS_DESC_LEN 1400

struct SsMedia { char region[8]; char media[32]; };   // media: "box-2D(us)", "fanart", "ss(wor)"
struct SsInfo
{
    int found;              // 0: not on ScreenScraper (or no answer)
    int gameId;
    int names, boxes, fanarts, shots;
    struct { char region[8]; char text[96]; } name[SS_MAX_NAMES];
    SsMedia box[SS_MAX_BOXES];
    SsMedia fanart[SS_MAX_ART];
    SsMedia shot[SS_MAX_ART];
    // the game's information (the details' page): its description and genre in each language there is
    int descs, genres;
    struct { char lang[4]; char text[SS_DESC_LEN]; } desc[SS_MAX_LANGS];
    struct { char lang[4]; char text[48]; } genre[SS_MAX_LANGS];
    int score;              // ScreenScraper's note out of 20 (0: none)
    char developer[64], publisher[64], players[16], year[8];
};

// The description in `lang` ("es"), else in English, else the first there is; "" none.
const char *SsDescription(const SsInfo *info, const char *lang);
// The genre's name in `lang` (else English), and its English name in *english (the genre's icon goes by it).
const char *SsGenre(const SsInfo *info, const char *lang, const char **english);

// The game's ScreenScraper record (the cache, else asked: blocks, a worker thread's). 1 when found.
int SsLookup(DWORD titleId, const char *name, SsInfo *out);
// The cache alone (never the network): 1 when the game was found before.
int SsCached(DWORD titleId, SsInfo *out);
// One of the game's names is `name` (the same game: an edition's words aside, not another of its series).
int SsMatches(const SsInfo *info, const char *name);
// Its cached answer dropped (asked again next time).
void SsForget(DWORD titleId);
// What a media of the record is downloaded with: https://<host><path> (credentials in the path), `maxWidth` 0: as it is.
int SsMediaPath(int gameId, const char *media, int maxWidth, char *host, int hostSize, char *path, int pathSize);

// Regions, best first, for a choice of Settings::coverRegion (REGION_*), and for a language of the names.
enum { REGION_AUTO = 0, REGION_EU, REGION_SP, REGION_US, REGION_LATAM, REGION_JP, REGION_WORLD, REGION_COUNT };
const char *const *SsRegionOrder(int region);
const char *SsRegionName(int region);
// The region the console's language and country point to (REGION_AUTO's choice).
int SsConsoleRegion(void);

// The best of `info`'s boxes for the region order (NULL none); the best name for it.
const SsMedia *SsBestBox(const SsInfo *info, int region, int anyRegion);
const char *SsBestName(const SsInfo *info, int region);

#endif
