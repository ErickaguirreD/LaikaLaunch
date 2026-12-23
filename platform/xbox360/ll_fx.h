// LAIKA Launch - LAIKA 64's animated backgrounds (copied from its xb_menu.cpp by
// tools/extract_fx.py into ll_fx_body.inc): waves, nebulae, galaxies, places...
#ifndef LL_FX_H
#define LL_FX_H

// An effect's number valid: LAIKA's (0 "No" on) or LAUNCH's own grey gradients (from 200 on, ll_fx.cpp).
int FxValid(int fx);
const char *FxName(int fx);
// The effect `dir` places from `fx`: "No", LAUNCH's own, then LAIKA's order (by kind, round at the ends).
int FxStep(int fx, int dir);
// What FxDraw draws: the effect, up to three colours (indices of FxPaletteRgb, 0 none: its own), speed in %.
void FxSet(int fx, const int colors[3], int speed);
int FxPaletteCount(void);
void FxPaletteRgb(int i, int *r, int *g, int *b);
// Draws the background effect over the whole screen (between UiBegin and UiEnd).
void FxDraw(void);
// The effect drawn last at full opacity covered the screen with an opaque sky of its own (what is under it never shows).
int FxOpaque(void);
// How strongly FxDraw draws, in % (100: as it is).
void FxSetOpacity(int percent);

#endif
