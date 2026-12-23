// LAIKA Launch - LAIKA 64's online avatars (see ll_avatars.h). The pictures are made into textures as first drawn
// (on LLDevice(): UiDevice() is NULL outside UiBegin/UiEnd) and kept.
#include "ll_avatars.h"
#include "ll_account.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../core/common/h64_png.h"
#include "ll_common.h"
#include "xb_ui.h"

#pragma warning(push, 1)
#include "xb_avatars.h"
#include "xb_avatars2.h"
#include "xb_avatars3.h"
#include "xb_avatar_laika.h"
#include "ll_country_flags.h"
#include "xb_avatar_custom.h"
#pragma warning(pop)

#define AVATAR_LAIKA 63
#define AVATAR_LAIKA_RING D3DCOLOR_ARGB(255, 232, 186, 74)
#define AVATAR_CUSTOM_PINK D3DCOLOR_ARGB(255, 255, 80, 190)

static IDirect3DTexture9 *s_tex1[AVATAR_COUNT], *s_tex2[AVATAR2_COUNT], *s_tex3[AVATAR3_COUNT], *s_texCustom[AVATAR_CUSTOM_COUNT], *s_texLaika;
static unsigned char s_tried1[AVATAR_COUNT], s_tried2[AVATAR2_COUNT], s_tried3[AVATAR3_COUNT], s_triedCustom[AVATAR_CUSTOM_COUNT], s_triedLaika;

static IDirect3DTexture9 *png_tex(const unsigned char *png, unsigned size, unsigned maxPixels)
{
    int w = 0, h = 0;
    IDirect3DTexture9 *t = NULL;
    u8 *px = h64_png_decode(png, size, &w, &h, maxPixels);
    if (px && LLDevice()) t = UiImageCreate(LLDevice(), px, w, h);
    free(px);
    return t;
}

// Frame `f` of `frames` side by side in `tex`, over the square round (cx, cy).
static void strip_frame(IDirect3DTexture9 *tex, float cx, float cy, float r, int f, int frames)
{
    const float u0 = (float)f / frames, u1 = (float)(f + 1) / frames;
    float xy[6], uv[6];
    UiQuadsBegin(tex);
    xy[0] = cx - r; xy[1] = cy - r; xy[2] = cx + r; xy[3] = cy - r; xy[4] = cx - r; xy[5] = cy + r;
    uv[0] = u0; uv[1] = 0; uv[2] = u1; uv[3] = 0; uv[4] = u0; uv[5] = 1;
    UiTrisAdd(xy, uv, D3DCOLOR_ARGB(255, 255, 255, 255));
    xy[0] = cx + r; xy[1] = cy - r; xy[2] = cx + r; xy[3] = cy + r; xy[4] = cx - r; xy[5] = cy + r;
    uv[0] = u1; uv[1] = 0; uv[2] = u1; uv[3] = 1; uv[4] = u0; uv[5] = 1;
    UiTrisAdd(xy, uv, D3DCOLOR_ARGB(255, 255, 255, 255));
    UiQuadsEnd();
}

int LLAvatarPremium(int avatar) { return avatar >= LL_AVATAR_CUSTOM && avatar < LL_AVATAR_CUSTOM + AVATAR_CUSTOM_COUNT; }

// A premium one: its frames over a dark disc, a pink glow breathing round it (about once a second and a half).
static void custom_avatar(float cx, float cy, float r, int a)
{
    const float breath = 0.5f + 0.5f * sinf(UiTime() * 4.2f), lit = 0.35f + 0.65f * breath;
    int k;
    for (k = 6; k >= 1; k--)
        UiCircle(cx, cy, r * (1.0f + 0.075f * k), UiAlpha(AVATAR_CUSTOM_PINK, lit * 0.13f * (7 - k) / 6.0f));
    if (!s_triedCustom[a])
    {
        s_triedCustom[a] = 1;
        s_texCustom[a] = png_tex(s_avatarCustomPng[a], s_avatarCustomPngSize[a], AVATAR_CUSTOM_SIZE * AVATAR_CUSTOM_SIZE * AVATAR_CUSTOM_FRAMES);
    }
    UiCircle(cx, cy, r * 0.98f, D3DCOLOR_ARGB(255, 8, 8, 16));
    if (s_texCustom[a]) strip_frame(s_texCustom[a], cx, cy, r, (int)(UiTime() / s_avatarCustomFrameS[a]) % AVATAR_CUSTOM_FRAMES, AVATAR_CUSTOM_FRAMES);
    {
        const float ring = r * 0.07f > 1.5f ? r * 0.07f : 1.5f;
        UiRoundRing(cx - r - ring, cy - r - ring, (r + ring) * 2, (r + ring) * 2, r + ring, ring, UiAlpha(AVATAR_CUSTOM_PINK, 0.55f + 0.45f * breath));
    }
}

void LLAvatar(float cx, float cy, float r, int avatar, const char *name)
{
    if (avatar < 0) { DrawAvatar(cx, cy, r, name); return; }
    if (LLAvatarPremium(avatar)) { custom_avatar(cx, cy, r, avatar - LL_AVATAR_CUSTOM); return; }
    if (avatar >= AVATAR3_BASE && avatar < AVATAR3_BASE + AVATAR3_COUNT)
    {
        // an animated one: its strip of frames, 12 a second
        const int a = avatar - AVATAR3_BASE;
        if (!s_tried3[a]) { s_tried3[a] = 1; s_tex3[a] = png_tex(s_avatar3Png[a], s_avatar3PngSize[a], AVATAR3_SIZE * AVATAR3_SIZE * AVATAR3_FRAMES); }
        if (s_tex3[a]) { strip_frame(s_tex3[a], cx, cy, r, (int)(UiTime() * 12.0f) % AVATAR3_FRAMES, AVATAR3_FRAMES); return; }
    }
    if (avatar >= AVATAR2_BASE && avatar < AVATAR2_BASE + AVATAR2_COUNT)
    {
        // a colour one: its round picture, disc and all
        const int a = avatar - AVATAR2_BASE;
        if (!s_tried2[a]) { s_tried2[a] = 1; s_tex2[a] = png_tex(s_avatar2Png[a], s_avatar2PngSize[a], AVATAR2_SIZE * AVATAR2_SIZE); }
        if (s_tex2[a]) { UiImage(s_tex2[a], cx - r, cy - r, r * 2, r * 2, 0, D3DCOLOR_ARGB(255, 255, 255, 255)); return; }
    }
    if (avatar == AVATAR_LAIKA)
    {
        // the team's: the animated round logo (120 ms a frame), else the emblem in a gold ring
        IDirect3DTexture9 *em;
        float ring;
        if (!s_triedLaika)
        {
            s_triedLaika = 1;
            s_texLaika = png_tex(s_avatarLaikaPng, sizeof(s_avatarLaikaPng), AVATAR_LAIKA_ANIM_SIZE * AVATAR_LAIKA_ANIM_SIZE * AVATAR_LAIKA_ANIM_FRAMES);
        }
        if (s_texLaika)
        {
            UiCircle(cx, cy, r * 0.98f, D3DCOLOR_ARGB(255, 8, 8, 16));
            strip_frame(s_texLaika, cx, cy, r, (int)(UiTime() * 8.33f) % AVATAR_LAIKA_ANIM_FRAMES, AVATAR_LAIKA_ANIM_FRAMES);
            return;
        }
        em = UiLaikaEmblem();
        ring = r * 0.09f > 1.5f ? r * 0.09f : 1.5f;
        UiCircle(cx, cy, r, D3DCOLOR_ARGB(255, 14, 16, 24));
        if (em) UiImage(em, cx - r * 0.86f, cy - r * 0.86f, r * 1.72f, r * 1.72f, 0, D3DCOLOR_ARGB(255, 255, 255, 255));
        UiRoundRing(cx - r, cy - r, r * 2, r * 2, r, ring, AVATAR_LAIKA_RING);
        return;
    }
    {
        // a classic one: its white picture over a disc of its colour
        const int k = (unsigned)avatar % AVATAR_COUNT;
        const unsigned rgb = s_avatarDisc[k];
        UiCircle(cx, cy, r, D3DCOLOR_ARGB(255, (rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255));
        if (!s_tried1[k] && LLDevice())
        {
            static unsigned char rgba[AVATAR_SIZE * AVATAR_SIZE * 4];
            int i;
            s_tried1[k] = 1;
            for (i = 0; i < AVATAR_SIZE * AVATAR_SIZE; i++)
            {
                rgba[i * 4] = rgba[i * 4 + 1] = rgba[i * 4 + 2] = 255;
                rgba[i * 4 + 3] = s_avatarAlpha[k][i];
            }
            s_tex1[k] = UiImageCreate(LLDevice(), rgba, AVATAR_SIZE, AVATAR_SIZE);
        }
        if (s_tex1[k]) UiImage(s_tex1[k], cx - r, cy - r, r * 2, r * 2, 0, D3DCOLOR_ARGB(255, 255, 255, 255));
        else
        {
            char letter[2];
            letter[0] = (char)toupper((unsigned char)(name && name[0] ? name[0] : '?'));
            letter[1] = 0;
            UiText(UI_BOLD, r * 1.1f, cx, cy, D3DCOLOR_ARGB(255, 255, 255, 255), letter, UI_CENTER);
        }
    }
}

float LLPremiumTag(float x, float cy, float size)
{
    static const char *const text = "Avatar premium";
    const D3DCOLOR gold = D3DCOLOR_ARGB(255, 255, 205, 70);
    const float h = size + 9, pw = UiTextWidth(UI_BOLD, size, text) + size * 2;
    UiRoundRect(x, cy - h * 0.5f, pw, h, h * 0.5f, UiAlpha(gold, 0.92f), UiAlpha(gold, 0.92f));
    UiText(UI_BOLD, size, x + pw * 0.5f, cy, D3DCOLOR_ARGB(255, 30, 24, 10), text, UI_CENTER);
    return pw;
}

// ---- The avatars to choose from, in tabs as LAIKA 64's picker (xb_menu.cpp online_pick_avatar): the animated sets
// first, then the classic icons and the colour sets ----
static const char *const s_tabNames[LL_AVATAR_TABS] = { "Animales", "Coches", "Espacio", "Gaming", "Caras", "ClÃ¡sicos", "Pixel", "Robots",
                                                        "Personajes" };
const char *LLAvatarTabName(int tab) { return tab >= 0 && tab < LL_AVATAR_TABS ? s_tabNames[tab] : ""; }
int LLAvatarTabCount(int tab)
{
    if (tab < AVATAR3_SETS) return s_avatar3SetStart[tab + 1] - s_avatar3SetStart[tab];
    if (tab == AVATAR3_SETS) return AVATAR_COUNT;
    return tab < LL_AVATAR_TABS ? AVATAR2_PER_SET : 0;
}
int LLAvatarTabAt(int tab, int k)
{
    if (tab < AVATAR3_SETS) return AVATAR3_BASE + s_avatar3SetStart[tab] + k;
    if (tab == AVATAR3_SETS) return k;
    return AVATAR2_BASE + (tab - AVATAR3_SETS - 1) * AVATAR2_PER_SET + k;
}
int LLAvatarTabOf(int avatar, int *k)
{
    int t;
    for (t = 0; t < LL_AVATAR_TABS; t++)
    {
        const int n = LLAvatarTabCount(t), first = LLAvatarTabAt(t, 0);
        if (avatar >= first && avatar < first + n) { *k = avatar - first; return t; }
    }
    *k = 0;
    return 0;
}

// ---- The console's own LAIKA 64 profile: <drive>:\config\online.txt (LAIKA 64's OnlineInit) ----
int LLMyLaika(char *tag, int tagSize, int *avatar)
{
    static char s_tag[32];
    static int s_avatar, s_ok;
    static DWORD s_at;
    AccountInfo acc;
    AccountGet(&acc);
    if (acc.linked)
    {
        strncpy(tag, acc.name, tagSize - 1);
        tag[tagSize - 1] = 0;
        *avatar = acc.avatar;
        return 1;
    }
    // this console's LAIKA 64 profile (read again every half minute)
    if (!s_at || GetTickCount() - s_at > 30000 || !s_ok)
    {
        s_at = GetTickCount();
        s_ok = AccountLocal(s_tag, sizeof(s_tag), &s_avatar);
    }
    if (!s_ok) return 0;
    strncpy(tag, s_tag, tagSize - 1);
    tag[tagSize - 1] = 0;
    *avatar = s_avatar;
    return 1;
}

// A country's flag (every country's, ll_country_flags.h - tools/gen_flags.js) at (x, cy - h/2), h tall: its width, 0 for a country without one.
float LLFlag(const char *code, float x, float cy, float h)
{
    static IDirect3DTexture9 *tex[FLAG_COUNTRIES];
    static unsigned char tried[FLAG_COUNTRIES];
    const float w = h * FLAG_W / FLAG_H;
    int k;
    if (!code || !code[0]) return 0;
    for (k = 0; k < FLAG_COUNTRIES; k++)
        if (!_stricmp(code, s_flagCodes[k])) break;
    if (k == FLAG_COUNTRIES) return 0;
    if (!tex[k] && !tried[k] && LLDevice()) { tried[k] = 1; tex[k] = UiImageCreate(LLDevice(), s_flagRgba[k], FLAG_W, FLAG_H); }
    if (!tex[k]) return 0;
    UiImage(tex[k], x, cy - h * 0.5f, w, h, 2, D3DCOLOR_ARGB(255, 255, 255, 255));
    return w;
}
