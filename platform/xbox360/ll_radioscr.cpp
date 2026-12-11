// LAIKA Launch - Radio's screen: the kinds of station at the left (the favourites, the ones heard last, the most
// heard, the country's, the genres), their stations at the right, what plays in a bar under them. The music is
// silent while it is open and while a station plays (xb_audio_music_hold).
#include <xtl.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "ll_common.h"
#include "ll_lang.h"
#include "ll_icons.h"
#include "ll_radio.h"
#include "ll_account.h"
#include "ll_settings.h"
#include "xb_audio.h"

enum { RC_FAV = 0, RC_RECENT, RC_TOP, RC_COUNTRY, RC_GENRE };
#define RC_GENRES 8
static const char *const s_genreNames[RC_GENRES] = { "Pop", "Rock", "Latina", "Electr\xC3\xB3nica", "Noticias", "Jazz", "Cl\xC3\xA1sica", "Lo-fi" };
static const char *const s_genreTags[RC_GENRES] = { "pop", "rock", "latin", "electronic", "news", "jazz", "classical", "lofi" };
#define RC_COUNT (RC_GENRE + RC_GENRES)
#define RC_SEARCH RC_COUNT   // the stations found by name (Y), shown in the list, no row of its own

static int s_cat, s_shownCat = -1, s_focus, s_sel, s_top;   // s_focus: 0 the kinds, 1 the stations
static RadioStation s_list[RADIO_MAX];
static int s_listN, s_listState;
static char s_country[4], s_searchText[96];
static int s_kb;
static WCHAR s_kbW[64];
static XOVERLAPPED s_kbOv;

static const char *country_name(const char *cc)
{
    static const char *const names[][2] = {
        { "MX", "M\xC3\xA9xico" }, { "US", "Estados Unidos" }, { "ES", "Espa\xC3\xB1" "a" }, { "AR", "Argentina" }, { "CO", "Colombia" },
        { "CL", "Chile" }, { "PE", "Per\xC3\xBA" }, { "VE", "Venezuela" }, { "EC", "Ecuador" }, { "GT", "Guatemala" }, { "CU", "Cuba" },
        { "DO", "Rep. Dominicana" }, { "UY", "Uruguay" }, { "PY", "Paraguay" }, { "BO", "Bolivia" }, { "CR", "Costa Rica" },
        { "PA", "Panam\xC3\xA1" }, { "HN", "Honduras" }, { "SV", "El Salvador" }, { "NI", "Nicaragua" }, { "PR", "Puerto Rico" },
        { "BR", "Brasil" }, { "PT", "Portugal" }, { "FR", "Francia" }, { "DE", "Alemania" }, { "IT", "Italia" }, { "GB", "Reino Unido" },
        { "CA", "Canad\xC3\xA1" }, { "RU", "Rusia" }, { "JP", "Jap\xC3\xB3n" } };
    int i;
    for (i = 0; i < (int)(sizeof(names) / sizeof(names[0])); i++)
        if (!_stricmp(names[i][0], cc)) return names[i][1];
    return "Mi pa\xC3\xADs";
}

static const char *cat_name(int c)
{
    switch (c)
    {
    case RC_FAV: return "Favoritas";
    case RC_RECENT: return "Recientes";
    case RC_TOP: return "Populares";
    case RC_COUNTRY: return s_country[0] ? country_name(s_country) : "Mi pa\xC3\xADs";
    case RC_SEARCH: return "B\xC3\xBAsqueda";
    }
    return s_genreNames[c - RC_GENRE];
}

// The chosen kind's stations: the favourites and recent ones at once, the others asked of radio-browser.
static void load_cat(void)
{
    s_shownCat = s_cat;
    s_sel = s_top = 0;
    s_listN = 0;
    s_listState = RQS_DONE;
    if (s_cat == RC_FAV) s_listN = RadioFavs(s_list, RADIO_MAX);
    else if (s_cat == RC_RECENT) s_listN = RadioRecents(s_list, RADIO_MAX);
    else if (s_cat == RC_TOP) RadioQuery(RQ_TOP, NULL);
    else if (s_cat == RC_COUNTRY) { if (s_country[0]) RadioQuery(RQ_COUNTRY, s_country); else s_listState = RQS_BUSY; }
    else if (s_cat == RC_SEARCH) RadioQuery(RQ_NAME, s_searchText);
    else RadioQuery(RQ_TAG, s_genreTags[s_cat - RC_GENRE]);
    if (s_cat >= RC_TOP) s_listState = RQS_BUSY;
}

void RadioScreenOpen(void)
{
    RadioStart();
    AccountCountryAsk();
    xb_audio_music_hold(1);   // the music silent here (back on leaving, unless a station plays)
    s_focus = 0;
    s_kb = 0;
    if (s_shownCat < 0)
    {
        // the favourites first; none yet: the most heard
        RadioStation tmp[1];
        s_cat = RadioFavs(tmp, 1) ? RC_FAV : RC_TOP;
    }
    load_cat();
}

static void leave(void)
{
    if (!RadioPlaying()) xb_audio_music_hold(0);
}

static void volume(int d)
{
    g_settings.mediaVolume += d;
    if (g_settings.mediaVolume < 0) g_settings.mediaVolume = 0;
    if (g_settings.mediaVolume > 100) g_settings.mediaVolume = 100;
    xb_audio_set_preview_volume(g_settings.mediaVolume);
    SettingsSave(&g_settings);
    MediaVolumeShown();
}

int RadioScreenInput(WORD b)
{
    if (!s_country[0])
    {
        AccountCountry(s_country, sizeof(s_country));
        if (s_country[0] && s_shownCat == RC_COUNTRY) load_cat();
    }
    if (s_listState == RQS_BUSY && s_cat != RC_COUNTRY) s_listN = RadioResults(s_list, RADIO_MAX, &s_listState);
    else if (s_listState == RQS_BUSY && s_country[0]) s_listN = RadioResults(s_list, RADIO_MAX, &s_listState);
    if (s_kb)
    {
        if (!XHasOverlappedIoCompleted(&s_kbOv)) return 0;
        s_kb = 0;
        if (XGetOverlappedExtendedError(&s_kbOv) == ERROR_SUCCESS && s_kbW[0])
        {
            WideCharToMultiByte(CP_UTF8, 0, s_kbW, -1, s_searchText, sizeof(s_searchText), NULL, NULL);
            s_cat = RC_SEARCH;
            s_focus = 1;
            load_cat();
        }
        return 0;
    }
    if (b & XINPUT_GAMEPAD_B) { leave(); return 1; }
    if (b & XINPUT_GAMEPAD_LEFT_SHOULDER) volume(-5);
    if (b & XINPUT_GAMEPAD_RIGHT_SHOULDER) volume(5);
    if (b & XINPUT_GAMEPAD_Y)
    {
        memset(&s_kbOv, 0, sizeof(s_kbOv));
        s_kbW[0] = 0;
        if (XShowKeyboardUI(0, VKBD_DEFAULT, L"", L"Buscar una emisora", L"El nombre de la emisora", s_kbW, 64, &s_kbOv) == ERROR_IO_PENDING) s_kb = 1;
        return 0;
    }
    if (s_focus == 0)
    {
        if ((b & XINPUT_GAMEPAD_DPAD_DOWN) && s_cat + 1 < RC_COUNT) { s_cat++; load_cat(); }
        if ((b & XINPUT_GAMEPAD_DPAD_UP) && s_cat > 0 && s_cat < RC_COUNT) { s_cat--; load_cat(); }
        if ((b & (XINPUT_GAMEPAD_DPAD_RIGHT | XINPUT_GAMEPAD_A)) && s_listN) s_focus = 1;
        return 0;
    }
    if (b & XINPUT_GAMEPAD_DPAD_LEFT)
    {
        s_focus = 0;
        if (s_cat == RC_SEARCH) { s_cat = RC_TOP; load_cat(); }
        return 0;
    }
    if (!s_listN) { s_focus = 0; return 0; }
    if ((b & XINPUT_GAMEPAD_DPAD_DOWN) && s_sel + 1 < s_listN) s_sel++;
    if ((b & XINPUT_GAMEPAD_DPAD_UP) && s_sel > 0) s_sel--;
    if (b & XINPUT_GAMEPAD_A)
    {
        RadioNow now;
        RadioNowGet(&now);
        if ((now.state == RP_PLAYING || now.state == RP_CONNECTING) && !strcmp(now.st.uuid, s_list[s_sel].uuid)) RadioStop();
        else RadioPlay(&s_list[s_sel]);
    }
    if (b & XINPUT_GAMEPAD_X)
    {
        RadioToggleFav(&s_list[s_sel]);
        Toast(RadioIsFav(s_list[s_sel].uuid) ? "A\xC3\xB1" "adida a favoritas" : "Quitada de favoritas");
        if (s_cat == RC_FAV)
        {
            s_listN = RadioFavs(s_list, RADIO_MAX);
            if (s_sel >= s_listN) s_sel = s_listN ? s_listN - 1 : 0;
        }
    }
    return 0;
}

// A station's picture: a rounded square in a colour of its name's, its initials.
static void station_logo(const RadioStation *s, float x, float y, float size)
{
    static const D3DCOLOR cols[8] = { D3DCOLOR_ARGB(255, 220, 70, 60), D3DCOLOR_ARGB(255, 120, 90, 220), D3DCOLOR_ARGB(255, 70, 160, 150),
                                      D3DCOLOR_ARGB(255, 60, 130, 230), D3DCOLOR_ARGB(255, 210, 80, 190), D3DCOLOR_ARGB(255, 190, 150, 60),
                                      D3DCOLOR_ARGB(255, 240, 120, 60), D3DCOLOR_ARGB(255, 70, 170, 80) };
    unsigned h = 2166136261u;
    const char *p;
    char ini[4];
    int n = 0, word = 1;
    D3DCOLOR c;
    for (p = s->name; *p; p++) h = (h ^ (unsigned char)*p) * 16777619u;
    c = cols[h % 8];
    for (p = s->name; *p && n < 2; p++)
    {
        const unsigned char ch = (unsigned char)*p;
        if (ch == ' ' || ch == '-' || ch == '.') { word = 1; continue; }
        if (word && ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9')))
            ini[n++] = (char)(ch >= 'a' && ch <= 'z' ? ch - 32 : ch);
        word = 0;
    }
    if (!n) ini[n++] = '#';
    ini[n] = 0;
    UiRoundRect(x, y, size, size, size * 0.22f, c, D3DCOLOR_ARGB(255, ((c >> 16) & 255) * 6 / 10, ((c >> 8) & 255) * 6 / 10, (c & 255) * 6 / 10));
    UiText(UI_BOLD, size * 0.36f, x + size * 0.5f, y + size * 0.5f, COL_TEXT, ini, UI_CENTER);
}

static void star(float cx, float cy, float r, D3DCOLOR c)
{
    float xy[22];
    int k;
    for (k = 0; k <= 10; k++)
    {
        const float a = -1.5708f + k * 0.62832f, rr = k % 2 ? r * 0.45f : r;
        xy[k * 2] = cx + rr * cosf(a);
        xy[k * 2 + 1] = cy + rr * sinf(a);
    }
    UiCircle(cx, cy, r * 0.45f, c);
    for (k = 0; k < 10; k += 2)
    {
        const float tip[4] = { cx, cy, xy[k * 2], xy[k * 2 + 1] };
        UiPolyline(tip, 2, r * 0.55f, 1.0f, c);
    }
}

// Bars going up and down while it plays (still when not).
static void eq(float x, float y, float h, int n, int live)
{
    int k;
    for (k = 0; k < n; k++)
    {
        const float v = live ? 0.3f + 0.7f * fabsf(sinf(UiTime() * 5.1f + k * 1.7f)) : 0.25f;
        UiRoundRect(x + k * 6, y + h * (1 - v), 4, h * v, 1.5f, COL_ACCENT, COL_ACCENT);
    }
}

void RadioScreenDraw(void)
{
    const float lx = 48, ly = 128, lw = 250, ph = 400, sx = lx + lw + 16, sw = UI_WIDTH - 48 - sx, rh = 48;
    RadioNow now;
    char text[200], fit[200];
    int i;
    float yy;
    RadioNowGet(&now);
    UiText(UI_BOLD, 26, 48, 104, COL_TEXT, "Radio", UI_LEFT);
    UiText(UI_REGULAR, 12, UI_WIDTH - 48, 104, COL_DIM, "radio-browser.info", UI_RIGHT);
    // the kinds
    UiPanel(lx, ly, lw, ph, 18);
    yy = ly + 10;
    for (i = 0; i < RC_COUNT; i++)
    {
        const int sel = i == s_cat;
        const D3DCOLOR col = sel ? COL_TEXT : COL_DIM;
        if (i == RC_GENRE)
        {
            UiRect(lx + 16, yy + 4, lw - 32, 1, COL_LINE);
            UiText(UI_BOLD, 11, lx + 20, yy + 18, COL_DIM, "G\xC3\x89NEROS", UI_LEFT);
            yy += 28;
        }
        if (sel)
        {
            if (s_focus == 0) DrawSelectRow(lx + 8, yy, lw - 16, 29);
            else UiRoundRect(lx + 8, yy, lw - 16, 29, 8, D3DCOLOR_ARGB(30, 255, 255, 255), D3DCOLOR_ARGB(30, 255, 255, 255));
        }
        if (i == RC_FAV) star(lx + 28, yy + 14.5f, 7.5f, D3DCOLOR_ARGB(255, 250, 200, 60));
        else if (i == RC_RECENT) { UiSetScale(lx + 28, yy + 14.5f, 0.75f); LLIcon(UI_ICON_CLOCK, lx + 28, yy + 14.5f, col); UiSetScale(0, 0, 1); }
        else if (i == RC_TOP) { UiSetScale(lx + 28, yy + 14.5f, 0.75f); LLIcon(UI_ICON_CHART, lx + 28, yy + 14.5f, col); UiSetScale(0, 0, 1); }
        else if (i == RC_COUNTRY) { UiSetScale(lx + 28, yy + 14.5f, 0.75f); LLIcon(UI_ICON_GLOBE, lx + 28, yy + 14.5f, col); UiSetScale(0, 0, 1); }
        else UiCircle(lx + 28, yy + 14.5f, 4, COL_ACCENT);
        UiText(sel ? UI_BOLD : UI_REGULAR, 15, lx + 48, yy + 14.5f, col, cat_name(i), UI_LEFT);
        yy += 29;
    }
    // the stations
    UiPanel(sx, ly, sw, ph, 18);
    UiText(UI_BOLD, 18, sx + 22, ly + 26, COL_TEXT, s_cat == RC_SEARCH ? s_searchText : cat_name(s_cat), UI_LEFT);
    if (s_listState == RQS_DONE)
    {
        _snprintf(text, sizeof(text) - 1, s_listN == 1 ? "1 emisora  " UI_CH_MIDDOT "  Y: Buscar" : L("%d emisoras  " UI_CH_MIDDOT "  Y: Buscar"), s_listN);
        text[sizeof(text) - 1] = 0;
        UiText(UI_REGULAR, 13, sx + sw - 22, ly + 26, COL_DIM, text, UI_RIGHT);
    }
    if (s_listState == RQS_BUSY)
        UiText(UI_REGULAR, 16, sx + sw * 0.5f, ly + ph * 0.5f, COL_DIM, s_cat == RC_COUNTRY && !s_country[0] ? "Buscando tu pa\xC3\xADs" UI_CH_ELLIPSIS : "Buscando emisoras" UI_CH_ELLIPSIS, UI_CENTER);
    else if (s_listState == RQS_FAILED)
    {
        UiText(UI_BOLD, 17, sx + sw * 0.5f, ly + ph * 0.5f - 12, COL_TEXT, "No se pudo pedir la lista de emisoras", UI_CENTER);
        UiText(UI_REGULAR, 14, sx + sw * 0.5f, ly + ph * 0.5f + 14, COL_DIM, "Revisa la conexi\xC3\xB3n a internet", UI_CENTER);
    }
    else if (!s_listN)
    {
        const char *t1 = s_cat == RC_FAV ? "Todav\xC3\xAD" "a no tienes favoritas" : s_cat == RC_RECENT ? "Todav\xC3\xAD" "a no has escuchado ninguna" : "No hay emisoras aqu\xC3\xAD";
        const char *t2 = s_cat == RC_FAV ? "Pulsa X en una emisora para guardarla aqu\xC3\xAD" : "Prueba con Populares o un g\xC3\xA9nero";
        UiText(UI_BOLD, 17, sx + sw * 0.5f, ly + ph * 0.5f - 12, COL_TEXT, t1, UI_CENTER);
        UiText(UI_REGULAR, 14, sx + sw * 0.5f, ly + ph * 0.5f + 14, COL_DIM, t2, UI_CENTER);
    }
    else
    {
        const int rows = (int)((ph - 56) / rh);
        if (s_sel < s_top) s_top = s_sel;
        if (s_sel >= s_top + rows) s_top = s_sel - rows + 1;
        for (i = s_top; i < s_listN && i < s_top + rows; i++)
        {
            const RadioStation *s = &s_list[i];
            const int sel = s_focus == 1 && i == s_sel, on = (now.state == RP_PLAYING || now.state == RP_CONNECTING) && !strcmp(now.st.uuid, s->uuid);
            const float ry = ly + 46 + (i - s_top) * rh;
            if (sel) DrawSelectRow(sx + 8, ry, sw - 16, rh - 2);
            station_logo(s, sx + 18, ry + 6, 35);
            UiTextFit(sel ? UI_BOLD : UI_REGULAR, 16, sw - 200, s->name, fit, sizeof(fit));
            UiText(sel ? UI_BOLD : UI_REGULAR, 16, sx + 66, ry + 15, sel || on ? COL_TEXT : COL_DIM, fit, UI_LEFT);
            if (s->bitrate) _snprintf(text, sizeof(text) - 1, "%s  " UI_CH_MIDDOT "  %s  " UI_CH_MIDDOT "  %d kbps", s->tags[0] ? s->tags : "Radio", s->cc[0] ? s->cc : "--", s->bitrate);
            else _snprintf(text, sizeof(text) - 1, "%s  " UI_CH_MIDDOT "  %s", s->tags[0] ? s->tags : "Radio", s->cc[0] ? s->cc : "--");
            text[sizeof(text) - 1] = 0;
            UiTextFit(UI_REGULAR, 12, sw - 200, text, fit, sizeof(fit));
            UiText(UI_REGULAR, 12, sx + 66, ry + 33, COL_DIM, fit, UI_LEFT);
            if (on) eq(sx + sw - 92, ry + 12, 22, 4, now.state == RP_PLAYING);
            if (RadioIsFav(s->uuid)) star(sx + sw - 36, ry + 23, 8, D3DCOLOR_ARGB(255, 250, 200, 60));
        }
    }
    // what plays
    {
        const float bx = 48, by = ly + ph + 12, bw = UI_WIDTH - 96, bh = 84;
        UiPanel(bx, by, bw, bh, 18);
        if (now.state == RP_OFF)
            UiText(UI_REGULAR, 16, bx + 24, by + bh * 0.5f, COL_DIM, "Elige una emisora y pulsa A para escucharla", UI_LEFT);
        else
        {
            const float tx = bx + bh + 4;
            float w;
            station_logo(&now.st, bx + 14, by + 12, bh - 24);
            UiTextFit(UI_BOLD, 19, bw - bh - 360, now.st.name, fit, sizeof(fit));
            w = UiText(UI_BOLD, 19, tx, by + 28, COL_TEXT, fit, UI_LEFT);
            if (now.state == RP_PLAYING)
            {
                const float cx = tx + w + 14;
                UiRoundRect(cx, by + 19, 66, 18, 9, D3DCOLOR_ARGB(255, 235, 70, 80), D3DCOLOR_ARGB(255, 235, 70, 80));
                UiCircle(cx + 12, by + 28, 3.5f, COL_TEXT);
                UiText(UI_BOLD, 11, cx + 21, by + 28, COL_TEXT, "EN VIVO", UI_LEFT);
            }
            if (now.state == RP_CONNECTING) strcpy(text, L("Conectando" UI_CH_ELLIPSIS));
            else if (now.state == RP_FAILED) strcpy(text, L("No se pudo reproducir esta emisora"));
            else if (now.song[0]) _snprintf(text, sizeof(text) - 1, L("Sonando:  %s"), now.song);
            else strcpy(text, L("En vivo"));
            text[sizeof(text) - 1] = 0;
            UiTextFit(UI_REGULAR, 14, bw - bh - 360, text, fit, sizeof(fit));
            UiText(UI_REGULAR, 14, tx, by + 56, now.state == RP_FAILED ? D3DCOLOR_ARGB(255, 240, 120, 110) : COL_DIM, fit, UI_LEFT);
            eq(bx + bw - 250, by + 26, 30, 6, now.state == RP_PLAYING);
        }
        UiSetScale(bx + bw - 190, by + bh * 0.5f, 0.85f);
        LLIcon(UI_ICON_SOUND, bx + bw - 190, by + bh * 0.5f, COL_DIM);
        UiSetScale(0, 0, 1);
        UiRect(bx + bw - 168, by + bh * 0.5f - 1.5f, 120, 3, D3DCOLOR_ARGB(50, 255, 255, 255));
        UiRect(bx + bw - 168, by + bh * 0.5f - 1.5f, 120 * g_settings.mediaVolume / 100.0f, 3, D3DCOLOR_ARGB(230, 255, 255, 255));
        _snprintf(text, sizeof(text) - 1, "%d", g_settings.mediaVolume);
        text[sizeof(text) - 1] = 0;
        UiText(UI_REGULAR, 13, bx + bw - 22, by + bh * 0.5f, COL_DIM, text, UI_RIGHT);
    }
    if (s_focus == 0) DrawFooter("A:Abrir|Y:Buscar|LB/RB:Volumen|B:Volver", NULL);
    else
    {
        const int on = (now.state == RP_PLAYING || now.state == RP_CONNECTING) && s_listN && !strcmp(now.st.uuid, s_list[s_sel].uuid);
        if (on) DrawFooter(s_listN && RadioIsFav(s_list[s_sel].uuid) ? "A:Detener|X:Quitar de favoritas|Y:Buscar|LB/RB:Volumen|B:Volver" : "A:Detener|X:Favorita|Y:Buscar|LB/RB:Volumen|B:Volver", NULL);
        else DrawFooter(s_listN && RadioIsFav(s_list[s_sel].uuid) ? "A:Escuchar|X:Quitar de favoritas|Y:Buscar|LB/RB:Volumen|B:Volver" : "A:Escuchar|X:Favorita|Y:Buscar|LB/RB:Volumen|B:Volver", NULL);
    }
}
