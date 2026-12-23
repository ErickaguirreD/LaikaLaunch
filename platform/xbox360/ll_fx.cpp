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

// ---- LAUNCH's own: grey gradients in the Xbox 360 dashboard's manner (proto_fondos_grises.png) ----
// Numbered from FX_OWN on (not after BGFX_COUNT: ll_fx_body.inc is generated from LAIKA 64, and its effects added
// there would move these, saved in settings.ini as numbers). Offered first, right after "No". Their own greys: the
// chosen colours do not apply.
#define FX_OWN 200
enum { OWN_GRAPHITE = 0, OWN_SILVER, OWN_RIBBONS, OWN_HALO, OWN_STEEL, OWN_PEARL, OWN_BOKEH, OWN_COUNT };
static const char *const s_ownLabels[OWN_COUNT] = { "Grafito", "Plata", "Cintas", "Halo", "Acero", "Perla", "Luces grises" };

static int is_own(int fx) { return fx >= FX_OWN && fx < FX_OWN + OWN_COUNT; }

// The whole screen from `top` to `bottom` (opaque: what is under it never shows, FxOpaque).
static void own_sky(int r0, int g0, int b0, int r1, int g1, int b1)
{
    sp_vgrad(0, SP_H, fx_col(255, r0, g0, b0), fx_col(255, r1, g1, b1));
}

// Darker towards the edges: the top and the foot, the sides.
static void own_vignette(int a)
{
    UiRoundRect(0, 0, SP_W, 160, 0, fx_col(a, 0, 0, 0), fx_col(0, 0, 0, 0));
    UiRoundRect(0, SP_H - 200, SP_W, 200, 0, fx_col(0, 0, 0, 0), fx_col(a, 0, 0, 0));
    UiRectH(0, 0, 220, SP_H, fx_col(a, 0, 0, 0), fx_col(0, 0, 0, 0));
    UiRectH(SP_W - 220, 0, 220, SP_H, fx_col(0, 0, 0, 0), fx_col(a, 0, 0, 0));
}

// A sine across the screen as one soft ribbon (its edges fade over `soft` pixels).
static void own_wave(float y, float amp, float len, float phase, float tilt, float thick, float soft, D3DCOLOR c)
{
    float pts[2 * 44];
    int n = 0;
    float x;
    for (x = -40; x <= SP_W + 40 && n < 44; x += 32, n++)
    {
        pts[2 * n] = x;
        pts[2 * n + 1] = y + amp * sinf(x * 6.2831853f / len + phase) + amp * 0.35f * sinf(x * 6.2831853f / (len * 0.47f) - phase * 1.3f) + tilt * (x - SP_W * 0.5f);
    }
    UiPolyline(pts, n, thick, soft, c);
}

// 1 Grafito: dark grey, a wide band of light crossing slowly on a slant.
static void own_graphite(float t)
{
    const float span = SP_W + 1100, bx = fmodf(t * 55.0f, span) - 500;
    float line[4];
    own_sky(58, 60, 66, 14, 15, 18);
    sp_glow(SP_W * 0.5f, -60, 760, fx_col(46, 120, 124, 134));
    line[0] = bx; line[1] = -80; line[2] = bx - 520; line[3] = SP_H + 80;
    UiPolyline(line, 2, 300, 150, fx_col(20, 200, 204, 214));
    UiPolyline(line, 2, 90, 45, fx_col(16, 230, 232, 240));
    own_vignette(110);
}

// 2 Plata: light, soft white lights drifting, a faint grey ribbon low.
static void own_silver(float t)
{
    int k;
    own_sky(236, 238, 242, 178, 182, 190);
    for (k = 0; k < 4; k++)
    {
        const float x = SP_W * (0.15f + 0.24f * k) + 120 * sinf(t * 0.11f + k * 1.9f), y = SP_H * (0.3f + 0.18f * (k & 1)) + 70 * sinf(t * 0.09f + k * 2.7f);
        sp_glow(x, y, 300 + 60 * sinf(t * 0.13f + k), fx_col(70, 255, 255, 255));
    }
    own_wave(SP_H * 0.64f, 34, 1500, t * 0.25f, -0.08f, 70, 40, fx_col(26, 110, 114, 124));
    own_wave(SP_H * 0.66f, 30, 1300, t * 0.25f + 0.8f, -0.08f, 6, 4, fx_col(60, 255, 255, 255));
}

// 3 Cintas: dark grey, ribbons of light undulating across, one bright and thin among wide faint ones.
static void own_ribbons(float t)
{
    static const float ys[5] = { 0.52f, 0.58f, 0.5f, 0.64f, 0.56f }, amps[5] = { 50, 70, 40, 84, 60 }, lens[5] = { 1500, 1800, 1200, 2100, 1650 };
    static const float speeds[5] = { 0.22f, -0.16f, 0.3f, 0.12f, -0.26f }, thicks[5] = { 46, 90, 14, 140, 26 };
    static const int alphas[5] = { 34, 20, 70, 12, 46 };
    int k;
    own_sky(44, 46, 52, 12, 13, 16);
    sp_glow(SP_W * 0.62f, SP_H * 0.58f, 600, fx_col(26, 150, 154, 170));
    for (k = 0; k < 5; k++)
        own_wave(SP_H * ys[k], amps[k], lens[k], t * speeds[k] + k * 1.3f, -0.12f, thicks[k], thicks[k] * 0.5f, fx_col(alphas[k], 225, 228, 240));
    own_wave(SP_H * ys[2], amps[2], lens[2], t * speeds[2] + 2 * 1.3f, -0.12f, 3, 2, fx_col(150, 245, 246, 255));
    own_vignette(100);
}

// 4 Halo: nearly black, a light high up breathing, rays turning slowly round it.
static void own_halo(float t)
{
    const float cx = SP_W * 0.5f, cy = SP_H * 0.16f, breath = 1.0f + 0.07f * sinf(t * 0.6f);
    int k;
    own_sky(26, 27, 31, 8, 9, 11);
    sp_glow(cx, cy, 900 * breath, fx_col(34, 120, 122, 130));
    for (k = 0; k < 14; k++)
    {
        const float a = t * 0.05f + k * 6.2831853f / 14, len = 620 + 120 * sinf(t * 0.3f + k);
        float ray[4];
        ray[0] = cx; ray[1] = cy; ray[2] = cx + cosf(a) * len; ray[3] = cy + sinf(a) * len;
        UiPolyline(ray, 2, 44, 30, fx_col(9, 210, 212, 220));
    }
    sp_glow(cx, cy, 420 * breath, fx_col(80, 190, 192, 200));
    sp_glow(cx, cy, 150 * breath, fx_col(90, 235, 236, 242));
    own_vignette(90);
}

// 5 Acero: blue-grey, thin streaks of light gliding across, each at its own height and speed.
static void own_steel(float t)
{
    int k;
    own_sky(70, 78, 92, 16, 19, 26);
    sp_glow(SP_W * 0.82f, -40, 640, fx_col(40, 110, 124, 150));
    for (k = 0; k < 11; k++)
    {
        const float speed = 70 + 160 * fx_rand(k * 7 + 1), len = 260 + 520 * fx_rand(k * 7 + 2), h = 2 + 6 * fx_rand(k * 7 + 3);
        const float y = SP_H * (0.08f + 0.86f * fx_rand(k * 7 + 4)), span = SP_W + len * 2;
        const float x = fmodf(t * speed + span * fx_rand(k * 7 + 5), span) - len;
        const int a = 40 + (int)(90 * fx_rand(k * 7 + 6));
        UiRectH(x, y - h * 0.5f, len * 0.5f, h, fx_col(0, 170, 185, 210), fx_col(a, 170, 185, 210));
        UiRectH(x + len * 0.5f, y - h * 0.5f, len * 0.5f, h, fx_col(a, 170, 185, 210), fx_col(0, 170, 185, 210));
    }
    own_vignette(110);
}

// 6 Perla: light, soft diagonal stripes moving on, a brighter light at the top left.
static void own_pearl(float t)
{
    const float gap = 340, off = fmodf(t * 24.0f, gap);
    int k;
    own_sky(214, 216, 222, 150, 154, 164);
    for (k = -2; k < 8; k++)
    {
        const float x = k * gap + off;
        float line[4];
        line[0] = x; line[1] = -80; line[2] = x - 560; line[3] = SP_H + 80;
        UiPolyline(line, 2, 120, 60, fx_col(30, 255, 255, 255));
        UiPolyline(line, 2, 10, 6, fx_col(40, 255, 255, 255));
    }
    sp_glow(SP_W * 0.25f, SP_H * 0.15f, 520, fx_col(60, 255, 255, 255));
}

// 7 Luces grises: mid grey, out-of-focus discs of light rising slowly.
static void own_bokeh(float t)
{
    int k;
    own_sky(96, 98, 104, 40, 41, 45);
    for (k = 0; k < 30; k++)
    {
        const float r = 14 + 58 * fx_rand(k * 5 + 1), speed = 10 + 26 * fx_rand(k * 5 + 2), span = SP_H + r * 2;
        const float y = SP_H + r - fmodf(t * speed + span * fx_rand(k * 5 + 3), span);
        const float x = SP_W * fx_rand(k * 5 + 4) + 30 * sinf(t * 0.2f + k);
        const int a = 12 + (int)(36 * fx_rand(k * 5 + 5));
        UiCircle(x, y, r, fx_col(a, 255, 255, 255));
        UiRoundRing(x - r, y - r, r * 2, r * 2, r, 1.5f, fx_col(a + 10, 255, 255, 255));
    }
    own_vignette(70);
}

static float s_ownClock = 50.0f, s_ownLast = -1.0f;   // their own time (as browser_effect's: run at the chosen speed)
static void own_draw(int which)
{
    const float now = UiTime();
    float dt = s_ownLast < 0 ? 0 : now - s_ownLast;
    if (dt < 0 || dt > 0.1f) dt = 0.016f;
    s_ownLast = now;
    s_ownClock += dt * s_fxSpeed / 100.0f;
    switch (which)
    {
    case OWN_GRAPHITE: own_graphite(s_ownClock); break;
    case OWN_SILVER: own_silver(s_ownClock); break;
    case OWN_RIBBONS: own_ribbons(s_ownClock); break;
    case OWN_HALO: own_halo(s_ownClock); break;
    case OWN_STEEL: own_steel(s_ownClock); break;
    case OWN_PEARL: own_pearl(s_ownClock); break;
    case OWN_BOKEH: own_bokeh(s_ownClock); break;
    }
}

static int s_fx = BGFX_WAVES;   // the effect chosen: LAIKA's (BGFX_*) or LAUNCH's own (FX_OWN + OWN_*)

int FxValid(int fx) { return (fx >= 0 && fx < BGFX_COUNT) || is_own(fx); }
const char *FxName(int fx) { return is_own(fx) ? s_ownLabels[fx - FX_OWN] : fx >= 0 && fx < BGFX_COUNT ? s_fxLabels[fx] : ""; }

// "No", LAUNCH's own, then LAIKA's in its order (round at the ends).
int FxStep(int fx, int dir)
{
    const int n = BGFX_COUNT + OWN_COUNT;
    int i, at = 0;
    for (i = 0; i < n; i++)
    {
        const int f = i == 0 ? s_fxOrder[0] : i <= OWN_COUNT ? FX_OWN + i - 1 : s_fxOrder[i - OWN_COUNT];
        if (f == fx) { at = i; break; }
    }
    at = ((at + dir) % n + n) % n;
    return at == 0 ? s_fxOrder[0] : at <= OWN_COUNT ? FX_OWN + at - 1 : s_fxOrder[at - OWN_COUNT];
}

void FxSet(int fx, const int colors[3], int speed)
{
    int i;
    s_fx = FxValid(fx) ? fx : BGFX_OFF;
    s_bgEffect = is_own(s_fx) ? BGFX_OFF : s_fx;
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
    if (is_own(s_fx)) own_draw(s_fx - FX_OWN);
    else browser_effect();
    if (whole) s_fxOpaqueLast = s_fxPaintedOpaque && s_fx > BGFX_OFF;
}
int FxOpaque(void) { return s_fxOpaqueLast; }
void FxSetOpacity(int percent) { s_fxOpacity = percent < 5 ? 5 : percent > 200 ? 200 : percent; }
