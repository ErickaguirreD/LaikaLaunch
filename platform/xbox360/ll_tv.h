// LAIKA Launch - TV's screen (ll_tvscr.cpp): the lists of channels (iptv-org's, the console's .m3u files in
// game:\iptv, addresses added), their groups and channels, one playing small or full screen (ll_tvplay.cpp).
#ifndef LL_TV_H
#define LL_TV_H

#include <xtl.h>

void TvScreenOpen(void);
// LAIKA Media's sections: 1 Pluto TV (its lists only), 0 TV (every other list: experimental).
void TvScreenOpenMode(int pluto);
int TvScreenInput(WORD b);   // 1 when B leaves it (the channel stops)
void TvScreenDraw(void);
int TvScreenFull(void);      // the channel full screen: no header, no background
// Ver y escuchar: the favourites (fav 1) or recent channels one at a time (0 past the last); one played full screen.
int TvSaved(int fav, int i, char *name, int nameSize, char *url, int urlSize, char *group, int groupSize);
void TvScreenPlayNow(const char *name, const char *url, const char *group);
// Ver y escuchar's search: the channels whose name has `q` (the first list loaded when none is; *loading 1 meanwhile),
// the favourites and recent ones first.
struct TvHit { char name[80], url[400], group[40]; };
int TvSearch(const char *q, TvHit *out, int max, int *loading);

#endif
