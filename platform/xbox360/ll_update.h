// LAIKA Launch - is a newer release on GitHub (ErickaguirreD/LaikaLaunch)? Checked in the background at start, and asked
// again from Ajustes > Consola; the updater puts the release's default.xex in place of the running one.

#ifndef LL_UPDATE_H
#define LL_UPDATE_H

#include <stddef.h>

// Starts the check (again when the last one failed or found nothing newer): a thread asks GitHub for the latest
// release and compares it with `current` (H64_VERSION_STRING).
void UpdateCheckStart(const char *current);

// 1 (once) when the check found a newer release: its version ("2.0.2") goes
// to `version`.
int UpdateCheckTake(char *version, size_t size);

// The same asked now, waiting for the answer (Settings > Online play > Check for updates): 1 when
// `version` is newer than `current`, 0 when it is not, -1 when GitHub could not be asked.
int UpdateCheckNow(const char *current, char *version, size_t size);
// The updater: downloads the release's default.xex (and its .sha1) in a thread,
// checks it (an XEX2 file of a sane size whose SHA-1 matches), then puts it in
// place of game:\default.xex, the running one kept as default.xex.bak.
// UpdateInstallState: 0 not started, 1 working, 2 installed (restart now),
// -1 failed (`why`: a short reason for the log and the screen).
void UpdateInstallStart(const char *version);
int UpdateInstallState(char *why, size_t size);
// While it works: what it does (UPDATE_PHASE_*) and, downloading, the bytes of
// default.xex so far and in all (`total` 0 until the server says).
enum { UPDATE_PHASE_PREPARE = 0, UPDATE_PHASE_DOWNLOAD, UPDATE_PHASE_INSTALL };
int UpdateInstallProgress(unsigned *got, unsigned *total);

// The check's state: UPDATE_IDLE (not asked), _CHECKING, _NEWER, _UPTODATE, _FAILED; the latest release's version
// ("1.1") when it is known.
enum { UPDATE_IDLE = 0, UPDATE_CHECKING, UPDATE_NEWER, UPDATE_UPTODATE, UPDATE_FAILED };
int UpdateCheckState(char *latest, size_t size);
// 1 once: the start's check brought this version's plugin (none was here): LAUNCH asks about it (main.cpp).
int UpdatePluginFetched(void);

#endif
