// LAIKA Launch - the backup (Ajustes > Consola > Copia de seguridad): settings, library, activity and the image cache
// copied to <drive>\LAIKA Launch backup\<yyyy-mm-dd_hhmm>\, and back. A restore is staged in game:\data\restore\ and
// put in place by BackupApplyPending at the next start (nothing of the running LAUNCH is overwritten).
#ifndef LL_BACKUP_H
#define LL_BACKUP_H

#include <xtl.h>

enum { BK_SETTINGS = 1, BK_LIBRARY = 2, BK_ACTIVITY = 4, BK_IMAGES = 8, BK_PARTS = 4 };
enum { BK_IDLE = 0, BK_WORKING, BK_SAVED, BK_RESTORED, BK_FAILED };

struct BackupInfo
{
    int drives;                    // how many of Usb0, Usb1, Usb2, Hdd1 are there (BackupDrive gives each)
    ULONGLONG partBytes[BK_PARTS]; // the size of each part here (0 until measured)
    int measured;
    char latest[32];               // the newest copy on the drive asked (BackupMeasure's), "" when none: "2026-12-07_2140"
    int latestParts;               // what it holds (BK_*)
    ULONGLONG freeBytes;           // free on that drive
};

// The drives a copy can go to, those mounted now (0..BackupInfo.drives-1): "Usb0:", ..., "Hdd1:".
const char *BackupDrive(int i);
// Measures the parts and finds the newest copy on `drive` (in the background; BackupGetInfo reads it).
void BackupMeasure(int drive);
void BackupGetInfo(BackupInfo *out);
// A copy of `parts` to `drive` / the newest copy on `drive` staged for the next start (both in the background).
// `flush` (main thread, before it starts) saves what LAUNCH holds in memory.
void BackupSaveStart(int drive, int parts, void (*flush)(void));
void BackupRestoreStart(int drive);
// BK_*; while working the bytes copied so far and in all; `why` when it failed.
int BackupState(ULONGLONG *done, ULONGLONG *total, char *why, int whySize);
void BackupStateClear(void);
// At start, before the settings are read: a staged restore put in place.
void BackupApplyPending(void);

#endif
