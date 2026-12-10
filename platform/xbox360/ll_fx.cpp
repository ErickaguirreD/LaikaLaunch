// LAIKA Launch - LAIKA 64's animated backgrounds (see ll_fx.h).
#include <xtl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../core/common/h64_types.h"
#include "ll_fx.h"
#include "xb_ui.h"

#pragma warning(disable : 4244 4305)
#include "ll_fx_body.inc"

int FxCount(void) { return BGFX_COUNT; }
const char *FxName(int fx) { return fx >= 0 && fx < BGFX_COUNT ? s_fxLabels[fx] : ""; }
int FxStep(int fx, int dir) { return fx_step(fx, dir); }

void FxSet(int fx, const int colors[3], int speed)
{
    int i;
    s_bgEffect = fx >= 0 && fx < BGFX_COUNT ? fx : BGFX_OFF;
    for (i = 0; i < 3; i++) s_fxColor[i] = colors && colors[i] >= 0 && colors[i] <= FX_PALETTE_COUNT ? colors[i] : 0;
    s_fxSpeed = speed >= 10 && speed <= 300 ? speed : 100;
}

int FxPaletteCount(void) { return FX_PALETTE_COUNT; }
void FxPaletteRgb(int i, int *r, int *g, int *b)
{
    if (i < 0 || i > FX_PALETTE_COUNT) i = 0;
    *r = s_fxPalette[i][0];
    *g = s_fxPalette[i][1];
    *b = s_fxPalette[i][2];
}

static int s_fxOpaqueLast;
void FxDraw(void)
{
    const int whole = s_fxOpacity >= 100;
    s_fxPaintedOpaque = 0;
    browser_effect();
    if (whole) s_fxOpaqueLast = s_fxPaintedOpaque && s_bgEffect > BGFX_OFF;
}
int FxOpaque(void) { return s_fxOpaqueLast; }
void FxSetOpacity(int percent) { s_fxOpacity = percent < 5 ? 5 : percent > 200 ? 200 : percent; }
