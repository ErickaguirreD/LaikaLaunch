// LAIKA Launch - "Ver y escuchar" (ll_hub.cpp): what there is to watch and hear in one place - a rail at the left
// (Para ti, TV en vivo, Radio, Podcasts, Películas, Series, Música; the content's language and the country at its
// foot), "Para ti" with what was watched and heard last, the favourites and suggestions in the content's language.
#ifndef LL_HUB_H
#define LL_HUB_H

#include <xtl.h>

enum { HUB_STAY = 0, HUB_BACK, HUB_TV, HUB_RADIO, HUB_FILES };   // (HUB_FILES: the file manager to open)   // what HubScreenInput asks of the main loop

void HubScreenOpen(void);
int HubScreenInput(WORD b);   // HUB_*: HUB_TV / HUB_RADIO - their screens already opened (B there comes back here)
void HubScreenDraw(void);
int HubScreenFull(void);
// A video of the console's drives full screen at once (the file manager): B leaves (HubScreenInput says HUB_BACK).
void HubWatchFile(const char *path);
// A file's name a video the player reads (.mp4 .m4v .mov .ts .m2ts .mts).
int HubIsVideo(const char *name);   // a film full screen: no header, no background

#endif
