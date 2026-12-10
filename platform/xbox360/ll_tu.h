// LAIKA Launch - title updates, as Aurora handles them: XboxUnity's list for a
// title (xboxunity.net/Resources/Lib/TitleUpdateInfo.php, public, no key), the
// update downloaded (TitleUpdate.php?tuid=) into game:\data\tu\<title ID>\
// <media ID>_<KB>\<its own file name>, and the one picked made active by
// copying it where the console loads it from: a "TU_..." file (the old cache
// kind) into Hdd1:\Cache, any other ("tu0000000x_00000000") into
// Hdd1:\Content\0000000000000000\<title ID>\000B0000. Only one is active: the
// others are kept in game:\data\tu (nothing is lost) and taken out of there.
// Every file is checked before it is used: an STFS package (LIVE / CON / PIRS)
// of content type 0x000B0000 for that title ID.
// Everything blocking (network, files) runs on one worker thread, in order.
#ifndef LL_TU_H
#define LL_TU_H

#include <xtl.h>
#include <vector>
#include "ll_games.h"

enum { TU_REMOTE = 0, TU_STORED, TU_ACTIVE };

struct TuRow
{
    DWORD tuid;             // XboxUnity's TitleUpdateID (0: a file found here that XboxUnity does not list)
    DWORD mediaId, baseVersion, sizeKb;
    int version;            // the update's number (TU 3)
    char date[12];          // uploaded ("2011-06-08"; "" when not known)
    char file[64];          // its file name, once downloaded or found
    int state;              // TU_*
    int mine;               // made for the game's own media ID (its disc / package)
};

#define TU_MAX_ROWS 40
enum { TU_LIST_LOADING = 0, TU_LIST_READY, TU_LIST_FAILED };
struct TuList
{
    DWORD titleId, mediaId; // mediaId 0: not read
    int state;              // TU_LIST_*
    int rows;
    TuRow row[TU_MAX_ROWS]; // the game's own media first, newest first
};

struct TuStatus
{
    int busy, queued;       // a job running, those waiting after it
    char what[96];          // what it is doing ("Descargando TU 4")
    long got, total;        // bytes of the download / copy so far
    unsigned done;          // grows with each job finished (the screens read their list again)
    char last[96];          // how the last install / change ended
};

void TuStart(void);
// The list of a game (TuGetList's state is TU_LIST_LOADING until it is in).
void TuOpen(const Game *g);
void TuGetList(TuList *out);
// Downloads the update when it is not here yet, then makes it the active one.
void TuInstall(DWORD titleId, const TuRow *r);
// No update active for the title (they stay in game:\data\tu).
void TuDisableAll(DWORD titleId);
// The downloaded copy deleted (an active one stays active).
void TuDeleteStored(DWORD titleId, const TuRow *r);
void TuGetStatus(TuStatus *out);

// ---- The whole library (START > Buscar actualizaciones) ----
enum { TUC_WAITING = 0, TUC_READY, TUC_NONE, TUC_FAILED };
struct TuCheck
{
    DWORD titleId;
    char name[96];
    int state;              // TUC_*
    int active, newest;     // update numbers (0: none)
    TuRow best;             // the newest for its media ID
    int mark;               // to install (newer than the active one)
};
void TuCheckAll(const std::vector<Game> &games);
// A copy of the check so far; *done of *total games looked up.
void TuCheckGet(std::vector<TuCheck> *out, int *done, int *total);
void TuCheckMark(int index, int mark);

#endif
