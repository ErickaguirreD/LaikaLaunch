// LAIKA Launch - LAIKA 64's row icons (copied from its xb_menu.cpp by tools/extract_icons.py into
// ll_icons_body.inc): a small line symbol about 22 pixels across, and each one's colour.
#ifndef LL_ICONS_H
#define LL_ICONS_H

#include <xtl.h>
#include "ll_icons_enum.h"

void LLIcon(int icon, float cx, float cy, D3DCOLOR c);
// LAIKA 64's settings tile chosen: its section's own moving background inside (x, y, w, h), in `sel`, at time t.
void LLTileFx(int icon, float x, float y, float w, float h, D3DCOLOR sel, float t);
// The icon's own colour (the alpha of `base`).
D3DCOLOR LLIconColour(int icon, D3DCOLOR base);
// The icon in its own colour, as LAIKA 64's menus draw them: lighter when `lit` (the chosen row).
void LLIconCol(int icon, float cx, float cy, int lit);

// LAIKA 64's game information pieces: the critics' score (1-100) as five stars from (x, cy), each `size` across
// (returns the width; nothing without a score); a chip with the genre's symbol (by its English name) and its words;
// a chip with the players' figure. Each returns its width.
float LLStars(float x, float cy, float size, int score, float alpha);
float LLChipGenre(float x, float cy, const char *shown, const char *english, float alpha);
float LLChipPlayers(float x, float cy, const char *text, float alpha);
// The genre's symbol alone (about 12 pixels, its left edge at x), by its English name.
void LLGenreIcon(const char *english, float x, float cy, D3DCOLOR colour, D3DCOLOR accent);

#endif
