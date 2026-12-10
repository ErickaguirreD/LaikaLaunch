// LAIKA Launch - the DVD drive: a thread of its own looks for a game disc
// (Dvd:\default.xex) every second and a half, so the library can show it and
// ask what to do when one is put in (Ajustes > Biblioteca > Al meter un disco);
// the tray opened through the SMC (System Management Controller).
#ifndef LL_DISC_H
#define LL_DISC_H

#include <xtl.h>

struct DiscState
{
    int checked;            // the drive looked at at least once (a disc already in at start is no insertion)
    int present;            // an Xbox 360 game disc is in
    DWORD titleId, mediaId;
    int disc, discs;        // its number in the set, and how many (0: not said)
    int insertions;         // grows each time a disc is found where there was none
};

void DiscStart(void);
void DiscGet(DiscState *out);
// Opens the tray (SMC command 0x8B, 0x60: as the console's eject button).
void DiscEject(void);

#endif
