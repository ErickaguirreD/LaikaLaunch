// LAIKA Launch - LAIKA 64's online avatars, as it draws them (xb_menu.cpp online_avatar): the classic ones
// (xb_avatars.h), the colour ones (xb_avatars2.h, from 64), the animated ones (xb_avatars3.h, from 256), the team's
// animated logo (63) and the premium ones (xb_avatar_custom.h, from 1000: one player each, a pink glow round them).
#ifndef LL_AVATARS_H
#define LL_AVATARS_H

#include <xtl.h>

#define LL_AVATAR_CUSTOM 1000

// A player's avatar `r` pixels round about (cx, cy); avatar < 0: a disc with the name's first letter.
void LLAvatar(float cx, float cy, float r, int avatar, const char *name);
// A premium avatar (one of its own, paid once).
int LLAvatarPremium(int avatar);
// "Avatar premium": a gold tag from x, centred on cy, its text `size` high; returns its width.
float LLPremiumTag(float x, float cy, float size);
// A country's flag (every country's), h tall, its left edge at x: its width, 0 without one.
float LLFlag(const char *code, float x, float cy, float h);
// The avatars one can choose, in LAIKA 64's picker's tabs (the animated ones first): a tab's name, how many, the k-th's
// number; the tab (and its place in it) an avatar is in.
#define LL_AVATAR_TABS 9
const char *LLAvatarTabName(int tab);
int LLAvatarTabCount(int tab);
int LLAvatarTabAt(int tab, int k);
int LLAvatarTabOf(int avatar, int *k);
// The console's own LAIKA 64 profile (its config\online.txt: gamertag and avatar only, read now and then): 0 when
// LAIKA 64 has none here.
int LLMyLaika(char *tag, int tagSize, int *avatar);

#endif
