// LAIKA Launch - LAIKA 64's row icons (see ll_icons.h).
#include "ll_icons.h"

#include <math.h>
#include "xb_ui.h"

#pragma warning(disable : 4244 4305)
// (the region chip's flags are LAIKA 64's own: not used here)
static int flag_draw(float, float, float, float, const char *, float) { return 0; }
#include "ll_icons_body.inc"

void LLIcon(int icon, float cx, float cy, D3DCOLOR c) { menu_icon(icon, cx, cy, c); }
D3DCOLOR LLIconColour(int icon, D3DCOLOR base) { return icon_colour(icon, base); }

void LLIconCol(int icon, float cx, float cy, int lit)
{
    D3DCOLOR c = icon_colour(icon, UI_COL_TEXT);
    if (lit)
    {
        // a third of the way to white
        int r = (c >> 16) & 0xFF, g = (c >> 8) & 0xFF, b = c & 0xFF;
        c = D3DCOLOR_ARGB(255, r + (255 - r) * 35 / 100, g + (255 - g) * 35 / 100, b + (255 - b) * 35 / 100);
    }
    menu_icon(icon, cx, cy, c);
}

float LLStars(float x, float cy, float size, int score, float alpha) { return score_stars(x, cy, size, score, alpha); }

float LLChipGenre(float x, float cy, const char *shown, const char *english, float a)
{
    // chip_icon's look, the symbol by the English name while the words are the language's
    float w = chip_width(shown, CHIP_GENRE, NULL), h = 28;
    D3DCOLOR g = UiAlpha(UI_COL_TEXT2, a);
    UiRoundRect(x, cy - h * 0.5f, w, h, h * 0.5f, UiAlpha(D3DCOLOR_ARGB(255, 50, 53, 68), a), UiAlpha(D3DCOLOR_ARGB(255, 42, 45, 58), a));
    UiRoundRing(x, cy - h * 0.5f, w, h, h * 0.5f, 1.0f, UiAlpha(D3DCOLOR_ARGB(34, 255, 255, 255), a));
    genre_icon(english && english[0] ? english : shown, x + 12, cy, g, UiAlpha(UI_COL_ACCENT_HI, a));
    UiText(UI_BOLD, 15, x + w - 13, cy, UiAlpha(UI_COL_TEXT2, a), shown, UI_RIGHT);
    return w;
}

float LLChipPlayers(float x, float cy, const char *text, float a) { return chip_icon(x, cy, text, CHIP_PLAYERS, NULL, a); }

void LLGenreIcon(const char *english, float x, float cy, D3DCOLOR colour, D3DCOLOR accent) { genre_icon(english, x, cy, colour, accent); }
