// LAIKA Launch - a game's title updates, the library's updates, a game's
// content (saves, downloadable content...) and the console's information.
#include <xtl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <string>
#include <vector>

#include "../../core/common/h64_log.h"
#include "../../core/common/h64_version.h"
#include "ll_common.h"
#include "ll_disc.h"
#include "ll_files.h"
#include "ll_ftp.h"
#include "ll_fx.h"
#include "ll_icons.h"
#include "ll_online.h"
#include "ll_tu.h"
#include "ll_avatars.h"
#include "ll_community_data.h"
#include "ll_update.h"
#include "xb_net.h"

#define COL_YELLOW D3DCOLOR_ARGB(255, 251, 192, 45)
#define COL_RED    D3DCOLOR_ARGB(255, 230, 90, 80)
#define COL_OK     D3DCOLOR_ARGB(255, 100, 200, 110)
#define COL_BAR    D3DCOLOR_ARGB(255, 45, 50, 66)

static const char *const s_drives[] = { "Hdd1:", "Usb0:", "Usb1:", "Usb2:" };
#define DRIVES 4

// A pill with its text: filled, or only its edge. Returns its width.
static float chip(float x, float cy, const char *text, D3DCOLOR col, int solid)
{
    float w = UiTextWidth(UI_BOLD, 12, text) + 20;
    if (solid)
    {
        UiRoundRect(x, cy - 11, w, 22, 11, col, col);
        UiText(UI_BOLD, 12, x + w / 2, cy, D3DCOLOR_ARGB(255, 15, 17, 26), text, UI_CENTER);
    }
    else
    {
        UiRoundRing(x, cy - 11, w, 22, 11, 2, col);
        UiText(UI_BOLD, 12, x + w / 2, cy, col, text, UI_CENTER);
    }
    return w;
}

static void bar(float x, float y, float w, float frac, D3DCOLOR col, float h)
{
    if (frac < 0) frac = 0;
    if (frac > 1) frac = 1;
    UiRoundRect(x, y, w, h, h / 2, COL_BAR, COL_BAR);
    if (frac > 0) UiRoundRect(x, y, w * frac > h ? w * frac : h, h, h / 2, col, col);
}

static void kb_size(DWORD kb, char *out, int size) { FormatSize((ULONGLONG)kb * 1024, out, size); }

static void dim_overlay(void) { UiRect(0, 0, UI_WIDTH, UI_HEIGHT, D3DCOLOR_ARGB(150, 4, 5, 10)); }

// "X:\a\b\c": every folder of it made.
static void make_dirs(const char *path)
{
    char p[300];
    size_t i;
    strncpy(p, path, sizeof(p) - 1);
    p[sizeof(p) - 1] = 0;
    for (i = 0; p[i]; i++)
        if (p[i] == '\\' && i > 0 && p[i - 1] != ':')
        {
            p[i] = 0;
            CreateDirectoryA(p, NULL);
            p[i] = '\\';
        }
    CreateDirectoryA(p, NULL);
}

// ======================================================================
// ---- A game's title updates ----
static Game s_tuGame;
static TuList s_tuShown;     // the last list that came in (kept on screen while it is read again)
static int s_tuSel;
static unsigned s_tuDone;

void TuScreenOpen(const Game *g)
{
    TuStatus st;
    s_tuGame = *g;
    s_tuSel = 0;
    memset(&s_tuShown, 0, sizeof(s_tuShown));
    s_tuShown.titleId = g->titleId;
    TuOpen(g);
    TuGetStatus(&st);
    s_tuDone = st.done;
}

static void tu_refresh(void)
{
    static TuList l;
    TuStatus st;
    TuGetList(&l);
    if (l.titleId == s_tuGame.titleId && (l.state != TU_LIST_LOADING || s_tuShown.state == TU_LIST_LOADING)) s_tuShown = l;
    TuGetStatus(&st);
    if (st.done != s_tuDone)
    {
        s_tuDone = st.done;
        if (st.last[0]) Toast(st.last);
        TuOpen(&s_tuGame);
    }
    if (s_tuSel >= s_tuShown.rows) s_tuSel = s_tuShown.rows ? s_tuShown.rows - 1 : 0;
}

int TuScreenInput(WORD b)
{
    tu_refresh();
    if (b & XINPUT_GAMEPAD_B) return 1;
    if (b & XINPUT_GAMEPAD_DPAD_DOWN) { if (s_tuSel + 1 < s_tuShown.rows) s_tuSel++; }
    if (b & XINPUT_GAMEPAD_DPAD_UP) { if (s_tuSel > 0) s_tuSel--; }
    if (!s_tuShown.rows) return 0;
    if (b & XINPUT_GAMEPAD_A)
    {
        const TuRow *r = &s_tuShown.row[s_tuSel];
        if (r->state == TU_ACTIVE) Toast("Ese TU ya est\xC3\xA1 activo");
        else
        {
            TuInstall(s_tuGame.titleId, r);
            Toast(r->state == TU_REMOTE ? "Descargando" UI_CH_ELLIPSIS : "Activando" UI_CH_ELLIPSIS);
        }
    }
    if (b & XINPUT_GAMEPAD_X) { TuDisableAll(s_tuGame.titleId); Toast("Desactivando" UI_CH_ELLIPSIS); }
    if (b & XINPUT_GAMEPAD_Y)
    {
        const TuRow *r = &s_tuShown.row[s_tuSel];
        if (r->state == TU_REMOTE) Toast("Ese TU no est\xC3\xA1 descargado");
        else TuDeleteStored(s_tuGame.titleId, r);
    }
    return 0;
}

void TuScreenDraw(void)
{
    char text[200], fit[200];
    int i, active = 0, newest = 0, first;
    float y;
    TuStatus st;
    tu_refresh();
    TuGetStatus(&st);
    UiText(UI_BOLD, 26, 48, 104, COL_TEXT, "Title Updates", UI_LEFT);
    for (i = 0; i < s_tuShown.rows; i++)
    {
        const TuRow &r = s_tuShown.row[i];
        if (r.state == TU_ACTIVE && r.version > active) active = r.version;
        if (r.mine && r.tuid && r.version > newest) newest = r.version;
    }

    // the game
    UiPanel(48, 128, 352, 484, 14);
    DrawGameCover(&s_tuGame, 124, 148, 200, 280);
    UiTextFit(UI_BOLD, 22, 300, s_tuGame.name, fit, sizeof(fit));
    UiText(UI_BOLD, 22, 76, 452, COL_TEXT, fit, UI_LEFT);
    if (s_tuShown.mediaId) _snprintf(text, sizeof(text) - 1, "Title ID %08X  " UI_CH_MIDDOT "  Media ID %08X", s_tuGame.titleId, s_tuShown.mediaId);
    else _snprintf(text, sizeof(text) - 1, "Title ID %08X", s_tuGame.titleId);
    text[sizeof(text) - 1] = 0;
    UiText(UI_REGULAR, 13, 76, 478, COL_DIM, text, UI_LEFT);
    UiTextFit(UI_REGULAR, 13, 300, s_tuGame.path, fit, sizeof(fit));
    UiText(UI_REGULAR, 13, 76, 498, COL_DIM, fit, UI_LEFT);
    UiText(UI_BOLD, 12, 76, 530, COL_DIM, "ESTADO", UI_LEFT);
    if (active) _snprintf(text, sizeof(text) - 1, "TU %d activo", active);
    else _snprintf(text, sizeof(text) - 1, "Sin TU activo");
    text[sizeof(text) - 1] = 0;
    UiText(UI_BOLD, 18, 76, 554, active ? COL_OK : COL_TEXT, text, UI_LEFT);
    if (newest > active)
    {
        _snprintf(text, sizeof(text) - 1, "Hay una versi\xC3\xB3n m\xC3\xA1s nueva: TU %d", newest);
        text[sizeof(text) - 1] = 0;
        UiText(UI_REGULAR, 14, 76, 580, COL_YELLOW, text, UI_LEFT);
    }
    else if (active && newest) UiText(UI_REGULAR, 14, 76, 580, COL_DIM, "Es la \xC3\xBAltima versi\xC3\xB3n", UI_LEFT);

    // the versions
    UiPanel(420, 128, 812, 484, 14);
    UiText(UI_BOLD, 12, 448, 150, COL_DIM, "VERSIONES  " UI_CH_MIDDOT "  XBOXUNITY", UI_LEFT);
    UiText(UI_REGULAR, 12, 1204, 150, COL_DIM, "Se guardan en game:\\data\\tu (nada se pierde)", UI_RIGHT);
    {
        static const char *const heads[] = { "Versi\xC3\xB3n", "Base", "Tama\xC3\xB1o", "Fecha", "Estado" };
        static const float cols[] = { 460, 572, 700, 820, 950 };
        for (i = 0; i < 5; i++) UiText(UI_BOLD, 12, cols[i], 182, COL_DIM, heads[i], UI_LEFT);
        first = s_tuSel > 3 ? s_tuSel - 3 : 0;
        for (i = first, y = 198; i < s_tuShown.rows && i < first + 4; i++, y += 58)
        {
            const TuRow &r = s_tuShown.row[i];
            int sel = i == s_tuSel;
            if (sel) DrawSelectRow(436, y, 780, 52);
            if (r.version) _snprintf(text, sizeof(text) - 1, "TU %d", r.version);
            else _snprintf(text, sizeof(text) - 1, "TU");
            text[sizeof(text) - 1] = 0;
            UiText(sel ? UI_BOLD : UI_REGULAR, 17, cols[0] + 4, y + 26, COL_TEXT, text, UI_LEFT);
            _snprintf(text, sizeof(text) - 1, "v%lu", r.baseVersion);
            text[sizeof(text) - 1] = 0;
            UiText(UI_REGULAR, 15, cols[1], y + 26, COL_TEXT, text, UI_LEFT);
            kb_size(r.sizeKb, text, sizeof(text));
            UiText(UI_REGULAR, 15, cols[2], y + 26, COL_TEXT, text, UI_LEFT);
            UiText(UI_REGULAR, 15, cols[3], y + 26, r.date[0] ? COL_TEXT : COL_DIM, r.date[0] ? r.date : "-", UI_LEFT);
            {
                float x = cols[4];
                if (r.state == TU_ACTIVE) x += chip(x, y + 26, "Activo", COL_OK, 1) + 8;
                else if (r.state == TU_STORED) x += chip(x, y + 26, "Descargado", COL_DIM, 0) + 8;
                else x += chip(x, y + 26, "En XboxUnity", AccentColor(255), 0) + 8;
                if (!r.mine) chip(x, y + 26, "Otro disco", COL_DIM, 0);
                else if (!r.tuid) chip(x, y + 26, "Propio", COL_DIM, 0);
            }
        }
    }
    if (s_tuShown.state == TU_LIST_LOADING && !s_tuShown.rows)
        UiText(UI_REGULAR, 15, 826, 300, COL_DIM, "Preguntando a XboxUnity" UI_CH_ELLIPSIS, UI_CENTER);
    else if (!s_tuShown.rows)
        UiText(UI_REGULAR, 15, 826, 300, COL_DIM, s_tuShown.state == TU_LIST_FAILED ? "XboxUnity no responde (\xC2\xBFhay internet?)" :
                                                                                    "XboxUnity no tiene TU para este juego", UI_CENTER);
    UiRect(448, 444, 756, 1, COL_LINE);
    if (st.busy || st.queued)
    {
        float f = st.total ? (float)st.got / st.total : 0.0f;
        char a[32], t[32];
        UiText(UI_BOLD, 12, 448, 464, COL_DIM, "TRABAJANDO", UI_LEFT);
        UiText(UI_BOLD, 16, 448, 492, COL_TEXT, st.what[0] ? st.what : "En cola" UI_CH_ELLIPSIS, UI_LEFT);
        bar(448, 518, 520, f, AccentColor(255), 10);
        FormatSize((ULONGLONG)st.got, a, sizeof(a));
        FormatSize((ULONGLONG)st.total, t, sizeof(t));
        if (st.total) _snprintf(text, sizeof(text) - 1, "%d %%  " UI_CH_MIDDOT "  %s / %s", (int)(f * 100), a, t);
        else _snprintf(text, sizeof(text) - 1, "%s", a);
        text[sizeof(text) - 1] = 0;
        UiText(UI_REGULAR, 13, 982, 523, COL_DIM, text, UI_LEFT);
    }
    else if (s_tuShown.rows)
    {
        const TuRow &r = s_tuShown.row[s_tuSel];
        _snprintf(text, sizeof(text) - 1, "AL PULSAR A SOBRE TU %d", r.version);
        text[sizeof(text) - 1] = 0;
        UiText(UI_BOLD, 12, 448, 464, COL_DIM, text, UI_LEFT);
        if (r.state == TU_ACTIVE) _snprintf(text, sizeof(text) - 1, "Ya est\xC3\xA1 activo  " UI_CH_MIDDOT "  X lo desactiva");
        else if (active)
            _snprintf(text, sizeof(text) - 1, "%s  " UI_CH_RCHEVRON "  activar  " UI_CH_RCHEVRON "  desactivar el TU %d",
                      r.state == TU_REMOTE ? "Descargar" : "Ya descargado", active);
        else _snprintf(text, sizeof(text) - 1, "%s  " UI_CH_RCHEVRON "  activar", r.state == TU_REMOTE ? "Descargar" : "Ya descargado");
        text[sizeof(text) - 1] = 0;
        UiText(UI_BOLD, 16, 448, 492, COL_TEXT, text, UI_LEFT);
        if (r.file[0])
        {
            _snprintf(text, sizeof(text) - 1, "Archivo: %s", r.file);
            text[sizeof(text) - 1] = 0;
            UiText(UI_REGULAR, 13, 448, 522, COL_DIM, text, UI_LEFT);
        }
    }
    UiText(UI_REGULAR, 13, 448, 580, COL_DIM, "Solo puede haber un TU activo. El juego lo carga la pr\xC3\xB3xima vez que lo lances.", UI_LEFT);
    DrawFooter("A:Descargar / activar|X:Desactivar todos|Y:Borrar descargado|B:Volver", NULL);
}

// ======================================================================
// ---- The library's updates ----
static std::vector<TuCheck> s_chk;
static std::vector<int> s_chkOrder;
static int s_chkSel, s_chkDone, s_chkTotal;
static DWORD s_chkSelTid;

void TuAllScreenOpen(const std::vector<Game> &games)
{
    TuCheckAll(games);
    s_chkSel = 0;
    s_chkSelTid = 0;
}

static int chk_group(const TuCheck &c)
{
    if (c.state == TUC_READY) return c.newest > c.active && c.best.state != TU_ACTIVE ? 0 : 1;
    return c.state == TUC_WAITING ? 2 : c.state == TUC_NONE ? 3 : 4;
}

struct ChkLess
{
    bool operator()(int a, int b) const
    {
        int ga = chk_group(s_chk[a]), gb = chk_group(s_chk[b]);
        return ga != gb ? ga < gb : a < b;
    }
};

static void chk_refresh(void)
{
    int i;
    TuCheckGet(&s_chk, &s_chkDone, &s_chkTotal);
    s_chkOrder.resize(s_chk.size());
    for (i = 0; i < (int)s_chk.size(); i++) s_chkOrder[i] = i;
    std::stable_sort(s_chkOrder.begin(), s_chkOrder.end(), ChkLess());
    // the selection follows its game as the list sorts itself
    if (s_chkSelTid)
        for (i = 0; i < (int)s_chkOrder.size(); i++)
            if (s_chk[s_chkOrder[i]].titleId == s_chkSelTid) { s_chkSel = i; break; }
    if (s_chkSel >= (int)s_chkOrder.size()) s_chkSel = s_chkOrder.empty() ? 0 : (int)s_chkOrder.size() - 1;
    s_chkSelTid = s_chkOrder.empty() ? 0 : s_chk[s_chkOrder[s_chkSel]].titleId;
}

DWORD TuAllSelected(void) { return s_chkSelTid; }

int TuAllScreenInput(WORD b)
{
    int i, n = 0;
    chk_refresh();
    if (b & XINPUT_GAMEPAD_B) return 1;
    if (b & XINPUT_GAMEPAD_DPAD_DOWN) { if (s_chkSel + 1 < (int)s_chkOrder.size()) s_chkSel++; }
    if (b & XINPUT_GAMEPAD_DPAD_UP) { if (s_chkSel > 0) s_chkSel--; }
    if (b & (XINPUT_GAMEPAD_DPAD_DOWN | XINPUT_GAMEPAD_DPAD_UP))
        s_chkSelTid = s_chkOrder.empty() ? 0 : s_chk[s_chkOrder[s_chkSel]].titleId;
    if (s_chkOrder.empty()) return 0;
    if (b & XINPUT_GAMEPAD_A)
    {
        const TuCheck &c = s_chk[s_chkOrder[s_chkSel]];
        if (chk_group(c) == 0) TuCheckMark(s_chkOrder[s_chkSel], !c.mark);
    }
    if (b & XINPUT_GAMEPAD_X)
    {
        for (i = 0; i < (int)s_chk.size(); i++)
            if (s_chk[i].mark && chk_group(s_chk[i]) == 0)
            {
                TuInstall(s_chk[i].titleId, &s_chk[i].best);
                TuCheckMark(i, 0);
                n++;
            }
        if (n)
        {
            char text[64];
            _snprintf(text, sizeof(text) - 1, "%d TU en cola", n);
            text[sizeof(text) - 1] = 0;
            Toast(text);
        }
        else Toast("No hay nada marcado");
    }
    if (b & XINPUT_GAMEPAD_Y) return 2;
    return 0;
}

void TuAllScreenDraw(void)
{
    char text[200], fit[200];
    int i, first, newer = 0, marked = 0;
    DWORD markedKb = 0;
    float y;
    TuStatus st;
    chk_refresh();
    TuGetStatus(&st);
    for (i = 0; i < (int)s_chk.size(); i++)
    {
        if (chk_group(s_chk[i]) == 0) newer++;
        if (s_chk[i].mark && chk_group(s_chk[i]) == 0) { marked++; markedKb += s_chk[i].best.sizeKb; }
    }
    UiText(UI_BOLD, 26, 48, 104, COL_TEXT, "Buscar actualizaciones", UI_LEFT);
    UiPanel(48, 128, 1184, 484, 14);
    if (s_chkDone < s_chkTotal) _snprintf(text, sizeof(text) - 1, "TODA LA BIBLIOTECA  " UI_CH_MIDDOT "  %d DE %d JUEGOS REVISADOS", s_chkDone, s_chkTotal);
    else _snprintf(text, sizeof(text) - 1, "TODA LA BIBLIOTECA  " UI_CH_MIDDOT "  %d JUEGOS REVISADOS", s_chkTotal);
    text[sizeof(text) - 1] = 0;
    UiText(UI_BOLD, 12, 76, 150, COL_DIM, text, UI_LEFT);
    if (newer)
    {
        _snprintf(text, sizeof(text) - 1, "%d con TU nuevo", newer);
        text[sizeof(text) - 1] = 0;
        chip(1204 - UiTextWidth(UI_BOLD, 12, text) - 20, 150, text, COL_YELLOW, 1);
    }
    {
        static const char *const heads[] = { "Juego", "Activo", "Disponible", "Tama\xC3\xB1o" };
        static const float cols[] = { 88, 482, 652, 812 };
        for (i = 0; i < 4; i++) UiText(UI_BOLD, 12, cols[i], 184, COL_DIM, heads[i], UI_LEFT);
    }
    first = s_chkSel > 5 ? s_chkSel - 5 : 0;
    for (i = first, y = 202; i < (int)s_chkOrder.size() && i < first + 6; i++, y += 60)
    {
        const TuCheck &c = s_chk[s_chkOrder[i]];
        const Game *g = FindGameByTitle(c.titleId);
        int sel = i == s_chkSel, grp = chk_group(c);
        if (sel) DrawSelectRow(62, y, 1156, 54);
        if (g) DrawGameCover(g, 92, y + 5, 32, 44);
        UiTextFit(sel ? UI_BOLD : UI_REGULAR, 16, 330, c.name, fit, sizeof(fit));
        UiText(sel ? UI_BOLD : UI_REGULAR, 16, 136, y + 27, COL_TEXT, fit, UI_LEFT);
        if (c.state == TUC_WAITING) { UiText(UI_REGULAR, 14, 482, y + 27, COL_DIM, "Buscando" UI_CH_ELLIPSIS, UI_LEFT); continue; }
        if (c.state == TUC_FAILED) { UiText(UI_REGULAR, 14, 482, y + 27, COL_DIM, "XboxUnity no respondi\xC3\xB3", UI_LEFT); continue; }
        if (c.active) _snprintf(text, sizeof(text) - 1, "TU %d", c.active);
        else strcpy(text, "-");
        UiText(UI_REGULAR, 15, 482, y + 27, c.active ? COL_TEXT : COL_DIM, text, UI_LEFT);
        if (c.state == TUC_NONE) { chip(972, y + 27, "Sin TU", COL_DIM, 0); continue; }
        _snprintf(text, sizeof(text) - 1, "TU %d", c.newest);
        text[sizeof(text) - 1] = 0;
        UiText(UI_BOLD, 15, 652, y + 27, grp == 0 ? COL_YELLOW : COL_DIM, text, UI_LEFT);
        kb_size(c.best.sizeKb, text, sizeof(text));
        UiText(UI_REGULAR, 15, 812, y + 27, grp == 0 ? COL_TEXT : COL_DIM, grp == 0 ? text : "-", UI_LEFT);
        if (grp == 1) chip(972, y + 27, "Al d\xC3\xAD" "a", COL_OK, 0);
        else
        {
            D3DCOLOR cc = c.mark ? AccentColor(255) : COL_DIM;
            if (c.mark)
            {
                UiRoundRect(972, y + 16, 22, 22, 5, cc, cc);
                UiLine(977, y + 27, 982, y + 32, 3, D3DCOLOR_ARGB(255, 15, 17, 26));
                UiLine(981, y + 32, 989, y + 21, 3, D3DCOLOR_ARGB(255, 15, 17, 26));
            }
            else UiRoundRing(972, y + 16, 22, 22, 5, 2, cc);
            UiText(UI_REGULAR, 14, 1006, y + 27, c.mark ? COL_TEXT : COL_DIM, c.mark ? "Instalar" : "Omitir", UI_LEFT);
        }
    }
    if (s_chkOrder.empty()) UiText(UI_REGULAR, 15, 640, 360, COL_DIM, "No hay juegos de Xbox 360 en la biblioteca", UI_CENTER);
    UiRect(76, 568, 1128, 1, COL_LINE);
    if (st.busy || st.queued > 0)
    {
        float f = st.total ? (float)st.got / st.total : 0.0f;
        _snprintf(text, sizeof(text) - 1, "%s  " UI_CH_MIDDOT "  %d %%", st.what[0] ? st.what : "En cola" UI_CH_ELLIPSIS, (int)(f * 100));
        text[sizeof(text) - 1] = 0;
        UiText(UI_REGULAR, 13, 76, 590, COL_TEXT, text, UI_LEFT);
        bar(700, 585, 500, f, AccentColor(255), 8);
    }
    else
    {
        char sz[32];
        kb_size(markedKb, sz, sizeof(sz));
        _snprintf(text, sizeof(text) - 1, "%d marcados  " UI_CH_MIDDOT "  %s  " UI_CH_MIDDOT "  se instalan en cola y cada uno queda activo al terminar", marked, sz);
        text[sizeof(text) - 1] = 0;
        UiText(UI_REGULAR, 13, 76, 590, COL_DIM, text, UI_LEFT);
    }
    DrawFooter("A:Marcar|X:Instalar marcados|Y:Ver versiones|B:Volver", NULL);
}

// ======================================================================
// ---- A game's content ----
enum { CC_SAVES = 0, CC_DLC, CC_TU, CC_MEDIA, CC_THEMES, CC_COUNT };
static const char *const s_ccNames[CC_COUNT] = { "Partidas guardadas", "Contenido descargable", "Title Updates", "Demos y v\xC3\xAD" "deos", "Temas e im\xC3\xA1genes" };

struct CItem
{
    char name[96];
    char dir[260], file[64];    // its folder and file name
    char drive[8];
    char owner[40];
    char profile[20], type[12]; // its Content\<profile>\<title ID>\<type> folders ("" for the cache's)
    ULONGLONG size;
    int cat, data;              // data: a "<file>.data" folder goes with it
};

static Game s_cGame;
static std::vector<CItem> s_cItems, s_cFound;
static volatile LONG s_cState;  // 0 reading, 1 read (s_cFound ready to take), 2 taken
static int s_cCat, s_cSel, s_cJobWas;
enum { CPOP_NONE = 0, CPOP_OPTS, CPOP_DRIVE, CPOP_DELETE };
static int s_cPop, s_cPopSel, s_cOp;

static int cat_of(const char *type)
{
    DWORD t = strtoul(type, NULL, 16);
    switch (t)
    {
    case 0x00000001: return CC_SAVES;
    case 0x00000002: return CC_DLC;
    case 0x000B0000: return CC_TU;
    case 0x00080000: case 0x00090000: case 0x00050000: return CC_MEDIA;   // demos, videos, trailers
    case 0x00030000: case 0x00020000: return CC_THEMES;                    // themes, gamer pictures
    }
    return -1;   // the game itself (GOD, Arcade, installs) and the rest: not shown
}

static ULONGLONG tree_size(const char *path)
{
    char pattern[300], sub[300];
    WIN32_FIND_DATA fd;
    HANDLE h;
    ULONGLONG n = 0;
    _snprintf(pattern, sizeof(pattern) - 1, "%s\\*", path);
    pattern[sizeof(pattern) - 1] = 0;
    h = FindFirstFile(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do
    {
        if (!strcmp(fd.cFileName, ".") || !strcmp(fd.cFileName, "..")) continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
        {
            _snprintf(sub, sizeof(sub) - 1, "%s\\%s", path, fd.cFileName);
            sub[sizeof(sub) - 1] = 0;
            n += tree_size(sub);
        }
        else n += ((ULONGLONG)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
    } while (FindNextFile(h, &fd));
    FindClose(h);
    return n;
}

// The profiles signed in: a profile folder's name (its XUID) to a gamertag.
static void owner_name(const char *profile, char *out, int size)
{
    DWORD i;
    ULONGLONG want = _strtoui64(profile, NULL, 16);
    if (!want) { _snprintf(out, size - 1, "Todos los perfiles"); out[size - 1] = 0; return; }
    for (i = 0; i < XUSER_MAX_COUNT; i++)
    {
        XUID x;
        char name[XUSER_NAME_SIZE];
        if (XUserGetXUID(i, &x) == ERROR_SUCCESS && x == want && XUserGetName(i, name, sizeof(name)) == ERROR_SUCCESS)
        {
            _snprintf(out, size - 1, "%s", name);
            out[size - 1] = 0;
            return;
        }
    }
    _snprintf(out, size - 1, "Perfil %s", profile + (strlen(profile) > 6 ? strlen(profile) - 6 : 0));
    out[size - 1] = 0;
}

static void add_files(std::vector<CItem> *out, const char *dir, const char *drive, const char *profile, const char *type, int cat, DWORD titleId)
{
    char pattern[300], path[300];
    WIN32_FIND_DATA fd;
    HANDLE h;
    _snprintf(pattern, sizeof(pattern) - 1, "%s\\*", dir);
    pattern[sizeof(pattern) - 1] = 0;
    h = FindFirstFile(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do
    {
        CItem it;
        PackageInfo pi;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        if (!type[0] && strncmp(fd.cFileName, "TU_", 3)) continue;   // the cache: its title updates only
        memset(&it, 0, sizeof(it));
        _snprintf(path, sizeof(path) - 1, "%s\\%s", dir, fd.cFileName);
        path[sizeof(path) - 1] = 0;
        if (GamesPackageInfo(path, &pi))
        {
            if (!type[0] && (pi.titleId != titleId || pi.contentType != 0x000B0000)) continue;
            strncpy(it.name, pi.name[0] ? pi.name : fd.cFileName, sizeof(it.name) - 1);
            GamesCleanName(it.name);
        }
        else if (!type[0]) continue;
        else strncpy(it.name, fd.cFileName, sizeof(it.name) - 1);
        strncpy(it.dir, dir, sizeof(it.dir) - 1);
        strncpy(it.file, fd.cFileName, sizeof(it.file) - 1);
        strncpy(it.drive, drive, sizeof(it.drive) - 1);
        strncpy(it.profile, profile, sizeof(it.profile) - 1);
        strncpy(it.type, type, sizeof(it.type) - 1);
        if (profile[0]) owner_name(profile, it.owner, sizeof(it.owner));
        else strcpy(it.owner, "Cach\xC3\xA9");
        it.size = ((ULONGLONG)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
        strcat(path, ".data");
        if (GetFileAttributesA(path) != 0xFFFFFFFF) { it.data = 1; it.size += tree_size(path); }
        it.cat = cat;
        out->push_back(it);
    } while (FindNextFile(h, &fd));
    FindClose(h);
}

static DWORD WINAPI content_thread(LPVOID p)
{
    DWORD titleId = (DWORD)(UINT_PTR)p;
    std::vector<CItem> found;
    int d;
    for (d = 0; d < DRIVES; d++)
    {
        char pattern[300], dir[300];
        WIN32_FIND_DATA fd;
        HANDLE h;
        _snprintf(pattern, sizeof(pattern) - 1, "%s\\Content\\*", s_drives[d]);
        pattern[sizeof(pattern) - 1] = 0;
        h = FindFirstFile(pattern, &fd);
        if (h == INVALID_HANDLE_VALUE) continue;
        do
        {
            // Content\<profile>\<title ID>\<type>\<files>
            char tpat[300];
            WIN32_FIND_DATA td;
            HANDLE th;
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || strlen(fd.cFileName) != 16) continue;
            _snprintf(tpat, sizeof(tpat) - 1, "%s\\Content\\%s\\%08X\\*", s_drives[d], fd.cFileName, titleId);
            tpat[sizeof(tpat) - 1] = 0;
            th = FindFirstFile(tpat, &td);
            if (th == INVALID_HANDLE_VALUE) continue;
            do
            {
                int cat;
                if (!(td.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || (cat = cat_of(td.cFileName)) < 0) continue;
                _snprintf(dir, sizeof(dir) - 1, "%s\\Content\\%s\\%08X\\%s", s_drives[d], fd.cFileName, titleId, td.cFileName);
                dir[sizeof(dir) - 1] = 0;
                add_files(&found, dir, s_drives[d], fd.cFileName, td.cFileName, cat, titleId);
            } while (FindNextFile(th, &td));
            FindClose(th);
        } while (FindNextFile(h, &fd));
        FindClose(h);
    }
    add_files(&found, "Hdd1:\\Cache", "Hdd1:", "", "", CC_TU, titleId);
    s_cFound.swap(found);
    H64_INFO("[content] %08X: %d items", titleId, (int)s_cFound.size());
    InterlockedExchange(&s_cState, 1);
    return 0;
}

static void content_scan(void)
{
    HANDLE t;
    static volatile LONG running;   // one reading at a time (s_cFound is the thread's until it says it is done)
    if (s_cState == 0 && running) return;
    running = 1;
    InterlockedExchange(&s_cState, 0);
    t = CreateThread(NULL, 64 * 1024, content_thread, (LPVOID)(UINT_PTR)s_cGame.titleId, CREATE_SUSPENDED, NULL);
    if (!t) { InterlockedExchange(&s_cState, 2); return; }
    XSetThreadProcessor(t, 4);
    ResumeThread(t);
    CloseHandle(t);
}

void ContentScreenOpen(const Game *g)
{
    s_cGame = *g;
    s_cItems.clear();
    s_cCat = s_cSel = 0;
    s_cPop = CPOP_NONE;
    content_scan();
}

static int cat_count(int cat, ULONGLONG *size)
{
    int i, n = 0;
    if (size) *size = 0;
    for (i = 0; i < (int)s_cItems.size(); i++)
        if (s_cItems[i].cat == cat) { n++; if (size) *size += s_cItems[i].size; }
    return n;
}

// The selected category's i-th item.
static CItem *cat_item(int i)
{
    int k, n = 0;
    for (k = 0; k < (int)s_cItems.size(); k++)
        if (s_cItems[k].cat == s_cCat && n++ == i) return &s_cItems[k];
    return NULL;
}

static int drive_present(const char *drive)
{
    ULARGE_INTEGER av, tot, fr;
    char root[8];
    _snprintf(root, sizeof(root) - 1, "%s\\", drive);
    root[sizeof(root) - 1] = 0;
    return GetDiskFreeSpaceExA(root, &av, &tot, &fr) ? 1 : 0;
}

// The drives an item can go to (present, not its own).
static int other_drives(const CItem *it, const char **out)
{
    int d, n = 0;
    for (d = 0; d < DRIVES; d++)
        if (_stricmp(s_drives[d], it->drive) && drive_present(s_drives[d])) out[n++] = s_drives[d];
    return n;
}

static void content_job(int op, const CItem *it, const char *toDrive)
{
    Pane p;
    FileEntry e;
    char to[300];
    p.sel = 0;
    p.scroll = 0;
    p.freeBytes = 0;
    strncpy(p.dir, it->dir, sizeof(p.dir) - 1);
    p.dir[sizeof(p.dir) - 1] = 0;
    e.name = it->file;
    e.dir = 0;
    e.size = it->size;
    e.marked = 1;
    p.items.push_back(e);
    if (it->data)
    {
        e.name = std::string(it->file) + ".data";
        e.dir = 1;
        p.items.push_back(e);
    }
    to[0] = 0;
    if (op != JOB_DELETE)
    {
        _snprintf(to, sizeof(to) - 1, "%s\\Content\\%s\\%08X\\%s", toDrive, it->profile, s_cGame.titleId, it->type);
        to[sizeof(to) - 1] = 0;
        make_dirs(to);
    }
    if (!JobStart(op, &p, op == JOB_DELETE ? NULL : to)) Toast("Espera a que termine la copia en curso");
    else H64_INFO("[content] %s %s\\%s%s%s", op == JOB_DELETE ? "delete" : op == JOB_MOVE ? "move" : "copy", it->dir, it->file,
                  to[0] ? " -> " : "", to);
}

int ContentScreenInput(WORD b)
{
    JobStatus js;
    int n;
    CItem *it;
    if (s_cState == 1)
    {
        s_cItems.swap(s_cFound);
        InterlockedExchange(&s_cState, 2);
    }
    JobGet(&js);
    if (s_cJobWas && !js.busy)
    {
        Toast(js.failed ? "Terminado, con errores" : "Terminado");
        content_scan();
    }
    s_cJobWas = js.busy;
    n = cat_count(s_cCat, NULL);
    if (s_cSel >= n) s_cSel = n ? n - 1 : 0;
    it = cat_item(s_cSel);
    if (s_cPop == CPOP_OPTS)
    {
        if (b & XINPUT_GAMEPAD_DPAD_DOWN) s_cPopSel = (s_cPopSel + 1) % 3;
        if (b & XINPUT_GAMEPAD_DPAD_UP) s_cPopSel = (s_cPopSel + 2) % 3;
        if (b & XINPUT_GAMEPAD_B) s_cPop = CPOP_NONE;
        else if ((b & XINPUT_GAMEPAD_A) && it)
        {
            if (s_cPopSel == 2) { s_cPop = CPOP_DELETE; }
            else if (!it->profile[0]) { Toast("Los TU de la cach\xC3\xA9 se quedan en Hdd1"); s_cPop = CPOP_NONE; }
            else { s_cOp = s_cPopSel == 0 ? JOB_COPY : JOB_MOVE; s_cPop = CPOP_DRIVE; s_cPopSel = 0; }
        }
        return 0;
    }
    if (s_cPop == CPOP_DRIVE)
    {
        const char *dr[DRIVES];
        int k = it ? other_drives(it, dr) : 0;
        if (b & XINPUT_GAMEPAD_B) { s_cPop = CPOP_NONE; return 0; }
        if (!k) { Toast("No hay otra unidad conectada"); s_cPop = CPOP_NONE; return 0; }
        if (s_cPopSel >= k) s_cPopSel = k - 1;
        if (b & XINPUT_GAMEPAD_DPAD_DOWN) s_cPopSel = (s_cPopSel + 1) % k;
        if (b & XINPUT_GAMEPAD_DPAD_UP) s_cPopSel = (s_cPopSel + k - 1) % k;
        if (b & XINPUT_GAMEPAD_A) { content_job(s_cOp, it, dr[s_cPopSel]); s_cPop = CPOP_NONE; }
        return 0;
    }
    if (s_cPop == CPOP_DELETE)
    {
        if ((b & XINPUT_GAMEPAD_A) && it) { content_job(JOB_DELETE, it, NULL); s_cPop = CPOP_NONE; }
        else if (b & XINPUT_GAMEPAD_B) s_cPop = CPOP_NONE;
        return 0;
    }
    if (b & XINPUT_GAMEPAD_B) return 1;
    if (b & (XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_DPAD_LEFT)) { s_cCat = (s_cCat + CC_COUNT - 1) % CC_COUNT; s_cSel = 0; }
    if (b & (XINPUT_GAMEPAD_RIGHT_SHOULDER | XINPUT_GAMEPAD_DPAD_RIGHT)) { s_cCat = (s_cCat + 1) % CC_COUNT; s_cSel = 0; }
    if (b & XINPUT_GAMEPAD_DPAD_DOWN) { if (s_cSel + 1 < n) s_cSel++; }
    if (b & XINPUT_GAMEPAD_DPAD_UP) { if (s_cSel > 0) s_cSel--; }
    if (!it || js.busy) { if ((b & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_X | XINPUT_GAMEPAD_Y)) && js.busy) Toast("Espera a que termine"); return 0; }
    if (b & XINPUT_GAMEPAD_A) { s_cPop = CPOP_OPTS; s_cPopSel = 0; }
    if (b & XINPUT_GAMEPAD_X)
    {
        if (!it->profile[0]) Toast("Los TU de la cach\xC3\xA9 se quedan en Hdd1");
        else { s_cOp = JOB_MOVE; s_cPop = CPOP_DRIVE; s_cPopSel = 0; }
    }
    if (b & XINPUT_GAMEPAD_Y) s_cPop = CPOP_DELETE;
    return 0;
}

void ContentScreenDraw(void)
{
    char text[200], fit[200], sz[32];
    int i, n, first;
    float y;
    ULONGLONG total = 0, catSize;
    JobStatus js;
    JobGet(&js);
    _snprintf(text, sizeof(text) - 1, "Contenido  " UI_CH_MIDDOT "  %s", s_cGame.name);
    text[sizeof(text) - 1] = 0;
    UiTextFit(UI_BOLD, 26, 1100, text, fit, sizeof(fit));
    UiText(UI_BOLD, 26, 48, 104, COL_TEXT, fit, UI_LEFT);

    // the kinds
    UiPanel(48, 128, 352, 484, 14);
    UiText(UI_BOLD, 12, 76, 150, COL_DIM, "TIPO", UI_LEFT);
    for (i = 0, y = 168; i < CC_COUNT; i++, y += 62)
    {
        int k = cat_count(i, &catSize);
        D3DCOLOR c = k ? COL_TEXT : COL_DIM;
        total += catSize;
        if (i == s_cCat) DrawSelectRow(60, y, 328, 56);
        UiText(i == s_cCat ? UI_BOLD : UI_REGULAR, 16, 84, y + 19, c, s_ccNames[i], UI_LEFT);
        if (k) FormatSize(catSize, sz, sizeof(sz));
        else strcpy(sz, "-");
        UiText(UI_REGULAR, 12, 84, y + 40, COL_DIM, sz, UI_LEFT);
        _snprintf(text, sizeof(text) - 1, "%d", k);
        text[sizeof(text) - 1] = 0;
        UiText(UI_BOLD, 16, 368, y + 28, c, text, UI_RIGHT);
    }
    UiRect(76, 488, 296, 1, COL_LINE);
    UiText(UI_BOLD, 12, 76, 508, COL_DIM, "TOTAL DEL JUEGO", UI_LEFT);
    FormatSize(total, sz, sizeof(sz));
    UiText(UI_BOLD, 22, 76, 536, COL_TEXT, s_cState == 2 || s_cState == 1 ? sz : UI_CH_ELLIPSIS, UI_LEFT);
    UiTextFit(UI_REGULAR, 13, 296, s_cGame.path, fit, sizeof(fit));
    UiText(UI_REGULAR, 13, 76, 566, COL_DIM, fit, UI_LEFT);

    // the items
    UiPanel(420, 128, 812, 484, 14);
    UiUpper(UI_BOLD, s_ccNames[s_cCat], text, sizeof(text));
    UiText(UI_BOLD, 12, 448, 150, COL_DIM, text, UI_LEFT);
    {
        static const char *const heads[] = { "Nombre", "Unidad", "Tama\xC3\xB1o", "Perfil" };
        static const float cols[] = { 460, 780, 880, 990 };
        for (i = 0; i < 4; i++) UiText(UI_BOLD, 12, cols[i], 182, COL_DIM, heads[i], UI_LEFT);
        n = cat_count(s_cCat, NULL);
        first = s_cSel > 3 ? s_cSel - 3 : 0;
        for (i = first, y = 198; i < n && i < first + 4; i++, y += 58)
        {
            const CItem *it = cat_item(i);
            int sel = i == s_cSel;
            if (!it) break;
            if (sel) DrawSelectRow(436, y, 780, 52);
            UiTextFit(sel ? UI_BOLD : UI_REGULAR, 16, 300, it->name, fit, sizeof(fit));
            UiText(sel ? UI_BOLD : UI_REGULAR, 16, cols[0] + 4, y + 26, COL_TEXT, fit, UI_LEFT);
            UiText(UI_REGULAR, 15, cols[1], y + 26, COL_TEXT, it->drive, UI_LEFT);
            FormatSize(it->size, sz, sizeof(sz));
            UiText(UI_REGULAR, 15, cols[2], y + 26, COL_TEXT, sz, UI_LEFT);
            UiTextFit(UI_REGULAR, 14, 200, it->owner, fit, sizeof(fit));
            UiText(UI_REGULAR, 14, cols[3], y + 26, COL_DIM, fit, UI_LEFT);
        }
        if (!n) UiText(UI_REGULAR, 15, 826, 300, COL_DIM, s_cState == 0 ? "Buscando en las unidades" UI_CH_ELLIPSIS : "Nada de este tipo", UI_CENTER);
    }
    UiRect(448, 444, 756, 1, COL_LINE);
    if (js.busy)
    {
        float f = js.total ? (float)((double)js.done / js.total) : 0.0f;
        UiText(UI_BOLD, 12, 448, 464, COL_DIM, js.op == JOB_DELETE ? "BORRANDO" : js.op == JOB_MOVE ? "MOVIENDO" : "COPIANDO", UI_LEFT);
        UiTextFit(UI_REGULAR, 13, 740, js.current, fit, sizeof(fit));
        UiText(UI_REGULAR, 13, 448, 490, COL_TEXT, fit, UI_LEFT);
        bar(448, 512, 740, f, AccentColor(255), 10);
    }
    else
    {
        UiText(UI_BOLD, 12, 448, 464, COL_DIM, "ESPACIO LIBRE", UI_LEFT);
        for (i = 0, y = 484; i < DRIVES && y < 560; i++)
        {
            ULARGE_INTEGER av, tot, fr;
            char root[8], a[32], t[32];
            float used;
            _snprintf(root, sizeof(root) - 1, "%s\\", s_drives[i]);
            root[sizeof(root) - 1] = 0;
            if (!GetDiskFreeSpaceExA(root, &av, &tot, &fr) || !tot.QuadPart) continue;
            used = 1.0f - (float)((double)av.QuadPart / tot.QuadPart);
            UiText(UI_BOLD, 15, 448, y + 5, COL_TEXT, s_drives[i], UI_LEFT);
            bar(510, y, 420, used, used > 0.9f ? COL_RED : AccentColor(255), 10);
            FormatSize(av.QuadPart, a, sizeof(a));
            FormatSize(tot.QuadPart, t, sizeof(t));
            _snprintf(text, sizeof(text) - 1, "%s libres de %s", a, t);
            text[sizeof(text) - 1] = 0;
            UiText(UI_REGULAR, 13, 946, y + 5, COL_DIM, text, UI_LEFT);
            y += 30;
        }
    }
    UiText(UI_REGULAR, 13, 448, 588, COL_DIM, "Mover entre unidades copia y luego borra el original. Nada se borra sin confirmar.", UI_LEFT);
    DrawFooter(s_cPop ? "A:Elegir|B:Cancelar" : "A:Opciones|X:Mover a otra unidad|Y:Borrar|LB/RB:Tipo|B:Volver", NULL);

    if (s_cPop == CPOP_OPTS)
    {
        static const char *const opts[] = { "Copiar a otra unidad", "Mover a otra unidad", "Borrar" };
        dim_overlay();
        UiPanel(440, 230, 400, 3 * 52 + 40, 16);
        for (i = 0; i < 3; i++)
        {
            if (i == s_cPopSel) DrawSelectRow(456, 250 + i * 52, 368, 46);
            UiText(i == s_cPopSel ? UI_BOLD : UI_REGULAR, 17, 480, 273 + i * 52, COL_TEXT, opts[i], UI_LEFT);
        }
    }
    else if (s_cPop == CPOP_DRIVE)
    {
        const char *dr[DRIVES];
        const CItem *it = cat_item(s_cSel);
        int k = it ? other_drives(it, dr) : 0;
        dim_overlay();
        UiPanel(440, 200, 400, (k ? k : 1) * 52 + 76, 16);
        UiText(UI_BOLD, 12, 464, 226, COL_DIM, s_cOp == JOB_MOVE ? "MOVER A" : "COPIAR A", UI_LEFT);
        for (i = 0; i < k; i++)
        {
            ULARGE_INTEGER av, tot, fr;
            char root[8], a[32];
            if (i == s_cPopSel) DrawSelectRow(456, 246 + i * 52, 368, 46);
            UiText(i == s_cPopSel ? UI_BOLD : UI_REGULAR, 17, 480, 269 + i * 52, COL_TEXT, dr[i], UI_LEFT);
            _snprintf(root, sizeof(root) - 1, "%s\\", dr[i]);
            root[sizeof(root) - 1] = 0;
            if (GetDiskFreeSpaceExA(root, &av, &tot, &fr))
            {
                FormatSize(av.QuadPart, a, sizeof(a));
                _snprintf(text, sizeof(text) - 1, "%s libres", a);
                text[sizeof(text) - 1] = 0;
                UiText(UI_REGULAR, 13, 808, 269 + i * 52, COL_DIM, text, UI_RIGHT);
            }
        }
        if (!k) UiText(UI_REGULAR, 15, 640, 270, COL_DIM, "No hay otra unidad conectada", UI_CENTER);
    }
    else if (s_cPop == CPOP_DELETE)
    {
        const CItem *it = cat_item(s_cSel);
        dim_overlay();
        UiPanel(390, 260, 500, 170, 16);
        _snprintf(text, sizeof(text) - 1, "\xC2\xBF" "Borrar %s?", it ? it->name : "");
        text[sizeof(text) - 1] = 0;
        UiTextFit(UI_BOLD, 20, 440, text, fit, sizeof(fit));
        UiText(UI_BOLD, 20, 640, 310, COL_TEXT, fit, UI_CENTER);
        UiText(UI_REGULAR, 14, 640, 344, COL_DIM, it && it->cat == CC_SAVES ? "La partida guardada se pierde para siempre" : "Se borra de la unidad", UI_CENTER);
        UiFooter(540, 396, "A:Borrar|B:Cancelar");
    }
}

// ======================================================================
// ---- The console ----
struct KrnlVersion { WORD major, minor, build; BYTE approval, qfe; };
extern "C" KrnlVersion *XboxKrnlVersion;
extern "C" LONG __stdcall XexGetModuleHandle(PSZ name, PHANDLE handle);
extern "C" VOID __stdcall HalSendSMCMessage(LPVOID input, LPVOID output);

struct SysInfo
{
    char board[48], smc[16], kernel[32], region[32];
    char iniPath[32], dashDefault[160], plugin[5][120];
    int pluginLoaded[5], dashLoaded, liveBlock, iniFound;
};
static SysInfo s_sys;
// The sections: the settings' groups first (SETGROUP_* order), then the console's.
enum { SEC_LIBRARY = 0, SEC_FX, SEC_GAMEBG, SEC_MUSIC, SEC_INTERFACE, SEC_NOTICES, SEC_FANS, SEC_STORAGE, SEC_NET, SEC_CONSOLE, SEC_PLUGINS,
       SEC_TIME, SEC_REPORT, SEC_T_WEATHER, SEC_T_SEARCH, SEC_T_FILES, SEC_T_SCAN, SEC_T_UPDATES, SEC_T_HIDDEN, SEC_T_ACTIVITY, SEC_COUNT };
static int s_secSel, s_rowSel;
static int s_group, s_adv;   // Ajustes: the square chosen; the advanced options shown in it
static int s_coin;           // Comunidad > Donar: the way shown (s_donateWays)
static int s_focus;          // 0 the squares, 1 inside one (its list)
static float s_paneScroll;
static char s_reportPath[64];

static const char *file_part(const char *path)
{
    const char *a = strrchr(path, '\\'), *b = strrchr(path, '/');
    if (b > a) a = b;
    return a ? a + 1 : path;
}

static void trim(char *s)
{
    char *e = s + strlen(s), *b = s;
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n')) *--e = 0;
    while (*b == ' ' || *b == '\t') b++;
    if (b != s) memmove(s, b, strlen(b) + 1);
}

// DashLaunch's settings: launch.ini on a USB drive first, else the hard disk's (where DashLaunch looks).
static void read_dashlaunch(void)
{
    static const char *const where[] = { "Usb0:\\launch.ini", "Usb1:\\launch.ini", "Usb2:\\launch.ini", "Hdd1:\\launch.ini" };
    int i;
    FILE *f = NULL;
    char line[300];
    for (i = 0; i < 4 && !f; i++)
        if ((f = fopen(where[i], "r")) != NULL) { strncpy(s_sys.iniPath, where[i], sizeof(s_sys.iniPath) - 1); s_sys.iniFound = 1; }
    if (!f) return;
    while (fgets(line, sizeof(line), f))
    {
        char *eq = strchr(line, '='), *key = line;
        if (line[0] == ';' || line[0] == '#' || !eq) continue;
        *eq = 0;
        trim(key);
        trim(eq + 1);
        if (!_stricmp(key, "Default")) strncpy(s_sys.dashDefault, eq + 1, sizeof(s_sys.dashDefault) - 1);
        else if (!_stricmp(key, "liveblock")) s_sys.liveBlock = !_stricmp(eq + 1, "true") ? 1 : 2;
        else if (!_strnicmp(key, "plugin", 6) && key[6] >= '1' && key[6] <= '5' && !key[7])
            strncpy(s_sys.plugin[key[6] - '1'], eq + 1, sizeof(s_sys.plugin[0]) - 1);
    }
    fclose(f);
}

static int module_loaded(const char *name)
{
    HANDLE h = NULL;
    char n[64];
    strncpy(n, name, sizeof(n) - 1);
    n[sizeof(n) - 1] = 0;
    return XexGetModuleHandle(n, &h) == 0 && h;
}

void SystemScreenOpen(void)
{
    unsigned char in[16], out[16];
    DWORD region = XGetGameRegion();
    int i;
    memset(&s_sys, 0, sizeof(s_sys));
    // the SMC's version (command 0x12): its major number tells the motherboard
    memset(in, 0, sizeof(in));
    memset(out, 0, sizeof(out));
    in[0] = 0x12;
    HalSendSMCMessage(in, out);
    {
        static const char *const boards[] = { "?", "Fat (Xenon)", "Fat (Zephyr)", "Fat (Falcon / Opus)", "Fat (Jasper)", "Slim (Trinity)",
                                              "Slim (Corona)", "Slim (Winchester)" };
        int major = out[2] & 0x0F;
        _snprintf(s_sys.board, sizeof(s_sys.board) - 1, "%s", major >= 1 && major <= 7 ? boards[major] : "Desconocido");
        _snprintf(s_sys.smc, sizeof(s_sys.smc) - 1, "%d.%d", out[2], out[3]);
        H64_INFO("[system] SMC version reply %02X %02X %02X %02X %02X %02X", out[0], out[1], out[2], out[3], out[4], out[5]);
    }
    if (XboxKrnlVersion)
        _snprintf(s_sys.kernel, sizeof(s_sys.kernel) - 1, "%d.%d.%d.%d", XboxKrnlVersion->major, XboxKrnlVersion->minor, XboxKrnlVersion->build,
                  XboxKrnlVersion->qfe);
    switch (region >> 8)
    {
    case XC_CONSOLE_REGION_NA: strcpy(s_sys.region, "NTSC-U (Am\xC3\xA9rica)"); break;
    case XC_CONSOLE_REGION_ASIA: strcpy(s_sys.region, (region & 0xFF) == 0x01 ? "NTSC-J (Jap\xC3\xB3n)" : "NTSC-J (Asia)"); break;
    case XC_CONSOLE_REGION_EUROPE: strcpy(s_sys.region, (region & 0xFF) == 0x01 ? "PAL (Australia)" : "PAL (Europa)"); break;
    case XC_CONSOLE_REGION_DEVKIT: strcpy(s_sys.region, "Devkit"); break;
    default: _snprintf(s_sys.region, sizeof(s_sys.region) - 1, "%04lX", region);
    }
    read_dashlaunch();
    s_sys.dashLoaded = module_loaded("launch.xex");
    for (i = 0; i < 5; i++)
        if (s_sys.plugin[i][0]) s_sys.pluginLoaded[i] = module_loaded(file_part(s_sys.plugin[i]));
    s_group = 0;
    s_secSel = 0;
    s_rowSel = 0;
    s_focus = 0;
    s_adv = 0;
}

static void format_uptime(char *out, int size)
{
    DWORD s = GetTickCount() / 1000;
    if (s >= 3600) _snprintf(out, size - 1, "%lu h %lu min", s / 3600, s / 60 % 60);
    else _snprintf(out, size - 1, "%lu min", s / 60);
    out[size - 1] = 0;
}

static void net_lines(char *ip, char *mac, char *type, int size)
{
    XNADDR x;
    DWORD link = XNetGetEthernetLinkStatus();
    strcpy(ip, "-");
    strcpy(mac, "-");
    if (XNetGetTitleXnAddr(&x) != XNET_GET_XNADDR_PENDING && x.ina.s_addr)
    {
        const unsigned char *a = (const unsigned char *)&x.ina.s_addr;
        _snprintf(ip, size - 1, "%d.%d.%d.%d", a[0], a[1], a[2], a[3]);
        _snprintf(mac, size - 1, "%02X:%02X:%02X:%02X:%02X:%02X", x.abEnet[0], x.abEnet[1], x.abEnet[2], x.abEnet[3], x.abEnet[4], x.abEnet[5]);
    }
    {
        // fixed or automatic: the console's own network settings (System Settings > Network), never changed here
        const DWORD how = XNetGetTitleXnAddr(&x);
        if (how != XNET_GET_XNADDR_PENDING && x.ina.s_addr)
        {
            const size_t n = strlen(ip);
            _snprintf(ip + n, size - 1 - n, "%s", how & XNET_GET_XNADDR_STATIC ? "  (fija)" : how & XNET_GET_XNADDR_DHCP ? "  (autom\xC3\xA1tica)" : "");
        }
    }
    if (!(link & XNET_ETHERNET_LINK_ACTIVE)) _snprintf(type, size - 1, "Sin conexi\xC3\xB3n");
    else if (link & XNET_ETHERNET_LINK_WIRELESS) _snprintf(type, size - 1, "Wi-Fi");
    else _snprintf(type, size - 1, "Cable%s", link & XNET_ETHERNET_LINK_100MBPS ? " (100 Mbps)" : link & XNET_ETHERNET_LINK_10MBPS ? " (10 Mbps)" : "");
    ip[size - 1] = mac[size - 1] = type[size - 1] = 0;
}

// The report X writes: the same as the screen, as text.
static void write_report(void)
{
    static const char *const where[] = { "Usb0:\\", "Usb1:\\", "Usb2:\\", "Hdd1:\\" };
    char path[64], ip[32], mac[32], type[32], up[32];
    float c = 0, g = 0, m = 0;
    FILE *f = NULL;
    int i;
    for (i = 0; i < 4 && !f; i++)
    {
        _snprintf(path, sizeof(path) - 1, "%slaika_launch_sistema.txt", where[i]);
        path[sizeof(path) - 1] = 0;
        f = fopen(path, "w");
    }
    if (!f) { Toast("No se pudo escribir el informe"); return; }
    net_lines(ip, mac, type, sizeof(ip));
    format_uptime(up, sizeof(up));
    UiTemperatures(1, &c, &g, &m);
    fprintf(f, "LAIKA Launch %s - informe del sistema\r\n\r\n", H64_VERSION_STRING);
    fprintf(f, "Modelo: %s (SMC %s)\r\nKernel: %s\r\nRegion: %s\r\nTiempo encendida: %s\r\n\r\n", s_sys.board, s_sys.smc, s_sys.kernel, s_sys.region, up);
    fprintf(f, "IP: %s\r\nMAC: %s\r\nConexion: %s\r\nFTP: %s\r\n\r\n", ip, mac, type, FtpAddress()[0] ? FtpAddress() : "sin red");
    fprintf(f, "CPU: %.0f C  GPU: %.0f C  RAM: %.0f C\r\nVentiladores: %s\r\n\r\n", c, g, m, g_settings.fanMode ? "manual" : "automatico");
    for (i = 0; i < DRIVES; i++)
    {
        ULARGE_INTEGER av, tot, fr;
        char root[8], a[32], t[32];
        _snprintf(root, sizeof(root) - 1, "%s\\", s_drives[i]);
        root[sizeof(root) - 1] = 0;
        if (!GetDiskFreeSpaceExA(root, &av, &tot, &fr)) continue;
        FormatSize(av.QuadPart, a, sizeof(a));
        FormatSize(tot.QuadPart, t, sizeof(t));
        fprintf(f, "%s %s libres de %s\r\n", s_drives[i], a, t);
    }
    fprintf(f, "\r\nDashLaunch: %s (%s)\r\nDefault: %s\r\n", s_sys.dashLoaded ? "cargado" : "no cargado", s_sys.iniFound ? s_sys.iniPath : "sin launch.ini",
            s_sys.dashDefault);
    for (i = 0; i < 5; i++)
        if (s_sys.plugin[i][0]) fprintf(f, "plugin%d: %s (%s)\r\n", i + 1, s_sys.plugin[i], s_sys.pluginLoaded[i] ? "cargado" : "no cargado");
    fclose(f);
    {
        char text[96];
        strncpy(s_reportPath, path, sizeof(s_reportPath) - 1);
        _snprintf(text, sizeof(text) - 1, "Informe guardado en %s", path);
        text[sizeof(text) - 1] = 0;
        Toast(text);
    }
}

// Ajustes (the approved design D): coloured squares on the left, one a section; the chosen one on the right - its rows
// (A goes in: changed with left and right), its details, or what its tool does (A opens it).
static const char *const s_secNames[SEC_COUNT] = {
    "Biblioteca", "Fondo animado", "Fondo de cada juego", "M\xC3\xBAsica y sonidos", "Interfaz", "Avisos de LAIKA Online",
    "Ventiladores", "Almacenamiento", "Red", "Consola", "DashLaunch y plugins", "Fecha y hora", "Informe",
    "Clima", "Buscar", "Archivos", "Escanear", "Actualizaciones", "Juegos ocultos", "Tu actividad" };
static const unsigned char s_secIcons[SEC_COUNT] = {
    UI_ICON_LIST, UI_ICON_TEXTURE, UI_ICON_FRAME, UI_ICON_MUSIC, UI_ICON_INTERFACE, UI_ICON_FRIENDS,
    UI_ICON_SUN, UI_ICON_SAVE, UI_ICON_GLOBE, UI_ICON_SYSTEM, UI_ICON_SLIDERS, UI_ICON_CLOCK, UI_ICON_INFO,
    UI_ICON_SUN, UI_ICON_CROSSHAIR, UI_ICON_SAVE, UI_ICON_RESET, UI_ICON_LOAD, UI_ICON_EYE, UI_ICON_CHART };
// What a tool does (its panel).
static const char *const s_toolDesc[SEC_COUNT - SEC_T_WEATHER] = {
    "El clima de tus ciudades ahora y los pr\xC3\xB3ximos 7 d\xC3\xAD" "as. A\xC3\xB1" "ade hasta 6.",
    "Busca un juego por su nombre, g\xC3\xA9nero, desarrolladora o Title ID.",
    "Explora los discos de la consola, copia y mueve archivos, y mira la direcci\xC3\xB3n del FTP.",
    "Las carpetas donde se buscan juegos, y volver a buscar portadas y datos.",
    "Title Updates de tus juegos desde XboxUnity: ver, bajar y activar.",
    "Muestra u oculta en la biblioteca los juegos que has escondido.",
    "Cu\xC3\xA1nto has jugado a cada juego y tus \xC3\xBAltimas partidas." };

#define PX 664.0f            // the right pane's content: from x, this wide
#define PW 544.0f

// How many rows a section changes (0: it only shows), and the first settings row of a settings group.
static int section_rows(int sec, int *first)
{
    *first = 0;
    if (sec < SEC_FANS) return SettingsGroupRows(sec, first);
    if (sec == SEC_FANS) return FanRowCount();
    return 0;
}

// What a section's A does when it has no rows (SystemScreenInput's answers): 3 the files' page, 4 LAIKA Online's,
// 5 the search, 6 the activity, 7 the scan page, 8 the title updates, 9 the hidden games shown or not, 10 the weather;
// 0 nothing.
static int section_action(int sec)
{
    switch (sec)
    {
    case SEC_STORAGE: case SEC_T_FILES: return 3;
    case SEC_T_SEARCH: return 5;
    case SEC_T_ACTIVITY: return 6;
    case SEC_T_SCAN: return 7;
    case SEC_T_UPDATES: return 8;
    case SEC_T_HIDDEN: return 9;
    case SEC_T_WEATHER: return 10;
    case SEC_REPORT: write_report(); break;
    }
    return 0;
}

// ---- The six groups and what each lists: settings rows, fan rows, tools (A opens them), facts (shown on the right) ----
enum { IT_ROW = 0, IT_FAN, IT_ACT, IT_INFO, IT_COMM, IT_UPDATE };   // IT_UPDATE: LAIKA Launch's own updater   // IT_COMM: a community panel (COMM_*)
enum { COMM_SOCIAL = 0, COMM_SUPPORT, COMM_DONATE, COMM_AVATARS };
struct SetItem { int type, id; };
#define GROUPS 8
#define ITEMS_MAX 32
static const char *const s_groupNames[GROUPS] = { "Apariencia", "Sonido", "Biblioteca", "Online", "Clima", "Comunidad", "Consola", "Herramientas" };
// the squares that open a page of their own (SystemScreenInput's answers: 4 LAIKA Online, 10 the weather); 0 a list
static const int s_groupOpens[GROUPS] = { 0, 0, 0, 4, 10, 0, 0, 0 };
static const unsigned char s_groupIcons[GROUPS] = { UI_ICON_LAYOUT, UI_ICON_MUSIC, UI_ICON_LIST, UI_ICON_FRIENDS, UI_ICON_SUN, UI_ICON_HEART, UI_ICON_SYSTEM, UI_ICON_CROSSHAIR };
static const D3DCOLOR s_groupCols[GROUPS] = { D3DCOLOR_ARGB(255, 52, 120, 210), D3DCOLOR_ARGB(255, 230, 168, 32), D3DCOLOR_ARGB(255, 34, 152, 72),
                                              D3DCOLOR_ARGB(255, 58, 104, 214), D3DCOLOR_ARGB(255, 240, 140, 40), D3DCOLOR_ARGB(255, 212, 52, 52),
                                              D3DCOLOR_ARGB(255, 124, 74, 196), D3DCOLOR_ARGB(255, 72, 78, 98) };
// each group: what most people change, then (after "Opciones avanzadas") the rest
static const SetItem s_common[GROUPS][14] = {
    { { IT_ROW, ROW_HOMESTYLE }, { IT_ROW, ROW_FX }, { IT_ROW, ROW_GAMEBG }, { IT_ROW, ROW_UIZOOM }, { IT_ROW, ROW_BCOLOR }, { IT_ROW, ROW_BAND },
      { IT_ROW, ROW_WEATHER }, { IT_ROW, ROW_TEMPS }, { IT_ROW, ROW_SAVER }, { -1, 0 } },
    { { IT_ROW, ROW_MUSIC }, { IT_ROW, ROW_TRACK }, { IT_ROW, ROW_MUSICVOL }, { IT_ROW, ROW_SKIP }, { IT_ROW, ROW_SFX }, { IT_ROW, ROW_SFXVOL }, { -1, 0 } },
    { { IT_ROW, ROW_NAMELANG }, { IT_ROW, ROW_REGION }, { IT_ROW, ROW_DISC }, { IT_ROW, ROW_TRANSDESC }, { IT_ACT, 7 }, { IT_ACT, 9 }, { -1, 0 } },
    { { -1, 0 } },
    { { -1, 0 } },
    { { IT_COMM, COMM_SUPPORT }, { IT_COMM, COMM_DONATE }, { IT_COMM, COMM_SOCIAL }, { IT_COMM, COMM_AVATARS }, { IT_ROW, ROW_NROOMS },
      { IT_ROW, ROW_NGAMES }, { IT_ROW, ROW_NPLAYERS }, { -1, 0 } },
    { { IT_UPDATE, 0 }, { IT_FAN, 0 }, { IT_FAN, 1 }, { IT_INFO, SEC_STORAGE }, { IT_INFO, SEC_NET }, { IT_ROW, ROW_FTP }, { IT_ROW, ROW_FTPUSER }, { IT_ROW, ROW_FTPPASS },
      { IT_ROW, ROW_FTPPORT }, { IT_INFO, SEC_CONSOLE }, { IT_INFO, SEC_TIME }, { -1, 0 } },
    { { IT_ACT, 5 }, { IT_ACT, 3 }, { IT_ACT, 8 }, { IT_ACT, 6 }, { IT_ACT, 7 }, { IT_ACT, 9 }, { -1, 0 } } };
static const SetItem s_advanced[GROUPS][24] = {
    { { IT_ROW, ROW_UIRES }, { IT_ROW, ROW_FONT }, { IT_ROW, ROW_BWIDTH }, { IT_ROW, ROW_BOPACITY }, { IT_ROW, ROW_POPACITY }, { IT_ROW, ROW_PCOLOR },
      { IT_ROW, ROW_PROUND }, { IT_ROW, ROW_FXC1 }, { IT_ROW, ROW_FXC2 }, { IT_ROW, ROW_FXC3 }, { IT_ROW, ROW_FXSPEED }, { IT_ROW, ROW_BGDIM },
      { IT_ROW, ROW_BGBLUR }, { IT_ROW, ROW_KENBURNS }, { IT_ROW, ROW_BGCYCLE }, { IT_ROW, ROW_FXOVER }, { IT_ROW, ROW_BGTRANS }, { IT_ROW, ROW_BGFALLBACK },
      { IT_ROW, ROW_TEMPWARN }, { IT_ROW, ROW_TEMPUNIT }, { -1, 0 } },
    { { IT_ROW, ROW_SFXSTYLE }, { -1, 0 } },
    { { IT_ROW, ROW_NAMESRC }, { IT_ROW, ROW_FALLBACK }, { IT_ROW, ROW_EXTRAS }, { -1, 0 } },
    { { -1, 0 } },
    { { -1, 0 } },
    { { -1, 0 } },
    { { IT_FAN, 2 }, { IT_FAN, 4 }, { IT_FAN, 5 }, { IT_FAN, 6 }, { IT_INFO, SEC_PLUGINS }, { IT_INFO, SEC_REPORT }, { -1, 0 } },
    { { -1, 0 } } };
// the tools (IT_ACT: SystemScreenInput's answers) and the facts (IT_INFO: a section's details)
static const char *act_name(int code)
{
    switch (code)
    {
    case 3: return "Archivos";
    case 4: return "LAIKA Online";
    case 5: return "Buscar un juego";
    case 6: return "Tu actividad";
    case 7: return "Carpetas de juegos";
    case 8: return "Actualizaciones (TU)";
    case 9: return g_settings.showHidden ? "Juegos ocultos: se muestran" : "Juegos ocultos: no se muestran";
    default: return "Mis ciudades";
    }
}
static const char *act_desc(int code)
{
    switch (code)
    {
    case 3: return "Explora los discos de la consola, copia y mueve archivos, y mira la direcci\xC3\xB3n del FTP.";
    case 4: return "Qui\xC3\xA9n est\xC3\xA1 conectado en LAIKA 64, sus salas y partidas.";
    case 5: return "Busca un juego por su nombre, g\xC3\xA9nero, desarrolladora o Title ID.";
    case 6: return "Cu\xC3\xA1nto has jugado a cada juego y tus \xC3\xBAltimas partidas.";
    case 7: return "Las carpetas donde se buscan juegos, y volver a buscar portadas y datos.";
    case 8: return "Title Updates de tus juegos desde XboxUnity: ver, bajar y activar.";
    case 9: return "Muestra u oculta en la biblioteca los juegos que has escondido (A lo cambia).";
    default: return "El clima de tus ciudades ahora y los pr\xC3\xB3ximos 7 d\xC3\xAD" "as. A\xC3\xB1" "ade hasta 6.";
    }
}
static unsigned char act_icon(int code)
{
    static const unsigned char icons[11] = { 0, 0, 0, UI_ICON_SAVE, UI_ICON_FRIENDS, UI_ICON_CROSSHAIR, UI_ICON_CHART, UI_ICON_RESET, UI_ICON_LOAD, UI_ICON_EYE, UI_ICON_SUN };
    return code >= 0 && code <= 10 ? icons[code] : UI_ICON_INFO;
}

static SetItem s_items[ITEMS_MAX];   // inside a square: its list as shown (the "Opciones avanzadas" row: type -2)
static int s_itemCount;

static void items_build(void)
{
    int i;
    s_itemCount = 0;
    for (i = 0; s_common[s_group][i].type >= 0; i++) s_items[s_itemCount++] = s_common[s_group][i];
    if (s_advanced[s_group][0].type < 0) return;
    s_items[s_itemCount].type = -2;
    s_items[s_itemCount++].id = 0;
    if (s_adv)
        for (i = 0; s_advanced[s_group][i].type >= 0 && s_itemCount < ITEMS_MAX; i++) s_items[s_itemCount++] = s_advanced[s_group][i];
}

static const char *item_name(const SetItem *it)
{
    switch (it->type)
    {
    case IT_ROW: return SettingsRowName(it->id);
    case IT_FAN: return FanRowName(it->id);
    case IT_ACT: return act_name(it->id);
    case IT_INFO: return s_secNames[it->id];
    case IT_UPDATE: return "Actualizar LAIKA Launch";
    case IT_COMM:
        return it->id == COMM_SUPPORT ? "Apoya LAIKA" : it->id == COMM_DONATE ? "Donar" : it->id == COMM_SOCIAL ? "Discord y Telegram" : "Avatares animados";
    }
    return s_adv ? "Ocultar opciones avanzadas" : "Opciones avanzadas";
}

static unsigned char item_icon(const SetItem *it)
{
    switch (it->type)
    {
    case IT_ROW: return SettingsRowIcon(it->id);
    case IT_FAN: return FanRowIcon(it->id);
    case IT_ACT: return act_icon(it->id);
    case IT_INFO: return s_secIcons[it->id];
    case IT_UPDATE: return UI_ICON_LOAD;
    case IT_COMM: return it->id == COMM_SUPPORT ? UI_ICON_HEART : it->id == COMM_DONATE ? UI_ICON_TROPHY : it->id == COMM_SOCIAL ? UI_ICON_CHAT : UI_ICON_PERSON;
    }
    return UI_ICON_SLIDERS;
}

// ---- Input ----
int SystemScreenInput(WORD b)
{
    if (SettingsKeyboardBusy()) return 0;
    if (!s_focus)
    {
        // the squares: three by two
        if (b & XINPUT_GAMEPAD_X) write_report();
        if (b & XINPUT_GAMEPAD_B) return 1;
        if (b & XINPUT_GAMEPAD_DPAD_RIGHT) { if (s_group % 4 < 3) s_group++; }
        if (b & XINPUT_GAMEPAD_DPAD_LEFT) { if (s_group % 4 > 0) s_group--; }
        if (b & XINPUT_GAMEPAD_DPAD_DOWN) { if (s_group < 4) s_group += 4; }
        if (b & XINPUT_GAMEPAD_DPAD_UP) { if (s_group >= 4) s_group -= 4; }
        if (b & XINPUT_GAMEPAD_A)
        {
            if (s_groupOpens[s_group]) return s_groupOpens[s_group];
            s_focus = 1; s_rowSel = 0; s_adv = 0; s_paneScroll = 0; items_build(); UiFade(0.15f);
        }
        return 0;
    }
    items_build();
    if (b & XINPUT_GAMEPAD_B) { s_focus = 0; return 0; }
    if (b & (XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_RIGHT_SHOULDER))
    {
        // the next / last square with a list (the page ones skipped)
        const int step = b & XINPUT_GAMEPAD_RIGHT_SHOULDER ? 1 : GROUPS - 1;
        do s_group = (s_group + step) % GROUPS; while (s_groupOpens[s_group]);
        s_rowSel = 0;
        s_adv = 0;
        return 0;
    }
    if (b & XINPUT_GAMEPAD_DPAD_DOWN) { if (s_rowSel + 1 < s_itemCount) s_rowSel++; }
    if (b & XINPUT_GAMEPAD_DPAD_UP) { if (s_rowSel > 0) s_rowSel--; }
    if (s_rowSel < s_itemCount)
    {
        const SetItem *it = &s_items[s_rowSel];
        const int dir = b & XINPUT_GAMEPAD_DPAD_RIGHT ? 1 : b & XINPUT_GAMEPAD_DPAD_LEFT ? -1 : (b & XINPUT_GAMEPAD_A) ? 1 : 0;
        if (it->type == IT_COMM && it->id == COMM_DONATE && (b & (XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_DPAD_RIGHT))) s_coin = (s_coin + dir + 6) % 6;
        else if (it->type == IT_ROW && it->id == ROW_FTPPORT && (b & XINPUT_GAMEPAD_A)) SettingsRowChange(it->id, 2);
        else if (it->type == IT_ROW && dir) SettingsRowChange(it->id, dir);
        else if (it->type == IT_FAN && dir) FanRowChange(it->id, dir);
        else if (b & XINPUT_GAMEPAD_A)
        {
            if (it->type == -2) { s_adv = !s_adv; items_build(); }
            else if (it->type == IT_ACT) return it->id;
            else if (it->type == IT_INFO) return section_action(it->id);
            else if (it->type == IT_UPDATE)
            {
                char latest[32];
                const int st = UpdateCheckState(latest, sizeof(latest)), inst = UpdateInstallState(NULL, 0);
                if (inst == 2) return 11;
                if (inst != 1)
                {
                    if (st == UPDATE_NEWER) UpdateInstallStart(latest);
                    else if (st != UPDATE_CHECKING) UpdateCheckStart(H64_VERSION_STRING);
                }
            }
        }
    }
    if (b & XINPUT_GAMEPAD_X) write_report();
    return 0;
}

static void kv(float x, float y, float w, const char *k, const char *v, D3DCOLOR vc)
{
    char fit[200];
    UiText(UI_REGULAR, 15, x, y, COL_DIM, k, UI_LEFT);
    UiTextFit(UI_BOLD, 15, w - UiTextWidth(UI_REGULAR, 15, k) - 16, v, fit, sizeof(fit));
    UiText(UI_BOLD, 15, x + w, y, vc, fit, UI_RIGHT);
}

// A row of the details: a card with its key and value.
static void kv_card(float y, const char *k, const char *v, D3DCOLOR vc)
{
    UiRoundRect(PX, y, PW, 48, UiPanelRadius(12), COL_PANEL2, COL_PANEL2);
    kv(PX + 22, y + 24, PW - 44, k, v, vc);
}

static void sys_icon(int icon, float cx, float cy, float scale, int lit)
{
    UiSetScale(cx, cy, scale);
    LLIconCol(icon, cx, cy, lit);
    UiSetScale(0, 0, 1);
}

static D3DCOLOR temp_col(float v) { return v >= g_settings.tempWarn ? COL_RED : v >= g_settings.tempWarn - 10 ? COL_YELLOW : COL_OK; }
static int temp_shown(float c) { return (int)((g_settings.tempUnit ? c * 9 / 5 + 32 : c) + 0.5f); }

static int drive_space(int i, ULONGLONG *freeB, ULONGLONG *total)
{
    ULARGE_INTEGER av, tot, fr;
    char root[8];
    _snprintf(root, sizeof(root) - 1, "%s\\", s_drives[i]);
    root[sizeof(root) - 1] = 0;
    if (!GetDiskFreeSpaceExA(root, &av, &tot, &fr) || !tot.QuadPart) return 0;
    *freeB = av.QuadPart;
    *total = tot.QuadPart;
    return 1;
}

static int plugin_count(void)
{
    int i, n = 0;
    for (i = 0; i < 5; i++) n += s_sys.plugin[i][0] != 0;
    return n;
}

// The changeable rows of a section from `top`, `rowH` apart; scrolled to keep the chosen one in view.
static void draw_rows(int sec, float top, float rowH, float bottom)
{
    int first, n = section_rows(sec, &first), i, visible = (int)((bottom - top) / rowH);
    float target, y;
    if (visible < 1) visible = 1;
    target = (float)(s_rowSel > visible - 2 ? s_rowSel - (visible - 2) : 0);
    if (target > n - visible) target = (float)(n - visible > 0 ? n - visible : 0);
    s_paneScroll += (target - s_paneScroll) * 0.3f;
    UiClip(PX - 24, top - 4, PW + 48, bottom - top + 8);
    for (i = 0; i < n; i++)
    {
        char value[160], fit[160];
        int swatch = -1, sel = s_focus && i == s_rowSel;
        float barF = -1;
        y = top + (i - s_paneScroll) * rowH;
        if (y < top - rowH || y > bottom) continue;
        if (sec == SEC_FANS) FanRowValue(i, value, sizeof(value), &barF);
        else SettingsRowValue(first + i, value, sizeof(value), &swatch);
        if (sel) DrawSelectRow(PX - 14, y, PW + 28, rowH - 4);
        LLIconCol(sec == SEC_FANS ? FanRowIcon(i) : SettingsRowIcon(first + i), PX + 20, y + (rowH - 4) / 2, sel);
        UiText(sel ? UI_BOLD : UI_REGULAR, 16, PX + 44, y + (rowH - 4) / 2, COL_TEXT, sec == SEC_FANS ? FanRowName(i) : SettingsRowName(first + i), UI_LEFT);
        if (swatch > 0)
        {
            int r, g, bl;
            FxPaletteRgb(swatch, &r, &g, &bl);
            UiRoundRect(PX + PW - 56, y + (rowH - 4) / 2 - 11, 36, 22, 6, D3DCOLOR_ARGB(255, r, g, bl), D3DCOLOR_ARGB(255, r, g, bl));
        }
        else
        {
            UiTextFit(UI_BOLD, 15, 250, value, fit, sizeof(fit));
            UiText(UI_BOLD, 15, PX + PW - 20, y + (rowH - 4) / 2, sel ? COL_TEXT : COL_DIM, fit, UI_RIGHT);
        }
        if (barF >= 0)
        {
            UiRoundRect(PX + 44, y + rowH - 10, 240, 4, 2, COL_BAR, COL_BAR);
            UiRoundRect(PX + 44, y + rowH - 10, 240 * barF, 4, 2, AccentColor(255), AccentColor(255));
        }
        if (sel)
        {
            UiText(UI_BOLD, 20, PX + PW - 284, y + (rowH - 4) / 2, AccentColor(255), UI_CH_LCHEVRON, UI_CENTER);
            UiText(UI_BOLD, 20, PX + PW - 4, y + (rowH - 4) / 2, AccentColor(255), UI_CH_RCHEVRON, UI_CENTER);
        }
    }
    UiClip(0, 0, 0, 0);
    if (n > visible)
    {
        // where the list is: a thin bar on the right
        float h = (bottom - top) * visible / n, at = top + (bottom - top - h) * (s_paneScroll / (n - visible));
        UiRoundRect(PX + PW + 14, at, 3, h, 1.5f, AccentColor(160), AccentColor(160));
    }
}

// The chosen row's explanation in a box (x PX - 14, from y, h high): its icon, its name (when there is room) and what it does.
static void draw_help(float y, float h, unsigned char icon, const char *title, const char *text)
{
    char wrap[400];
    const float tx = PX + 44, tw = PW - 64;
    int lines;
    UiRoundRect(PX - 14, y, PW + 28, h, UiPanelRadius(12), COL_PANEL2, COL_PANEL2);
    sys_icon(icon, PX + 20, y + h / 2, 1.3f, 0);
    if (title && h >= 64)
    {
        UiText(UI_BOLD, 14, tx, y + 18, COL_TEXT, title, UI_LEFT);
        lines = UiTextWrap(UI_REGULAR, 12, tw, 2, text, wrap, sizeof(wrap));
        UiText(UI_REGULAR, 12, tx, y + 40, COL_DIM, wrap, UI_LEFT);
    }
    else
    {
        lines = UiTextWrap(UI_REGULAR, 12, tw, 2, text, wrap, sizeof(wrap));
        UiText(UI_REGULAR, 12, tx, y + h / 2 - (lines - 1) * 8.1f, COL_DIM, wrap, UI_LEFT);
    }
}

static void draw_section_details(int sec)
{
    char text[200], a[64], b2[64], c[64];
    float y;
    int i;
    if (sec < SEC_FANS)
    {
        int first, n = section_rows(sec, &first), row;
        const char *note = SettingsGroupNote(sec);
        draw_rows(sec, 146, 46, 524);
        // the chosen row's explanation; before entering, the section's note (or its first row's)
        row = first + (s_focus ? s_rowSel : 0);
        if (!s_focus && note) draw_help(528, 72, UI_ICON_INFO, s_secNames[sec], note);
        else if (n) draw_help(528, 72, SettingsRowIcon(row), SettingsRowName(row), SettingsRowHelp(row));
        if (!s_focus) UiText(UI_REGULAR, 12, PX + PW, 104, COL_DIM, "A para cambiar", UI_RIGHT);
        return;
    }
    switch (sec)
    {
    case SEC_FANS:
    {
        static const char *const names[3] = { "CPU", "GPU", "RAM" };
        float v[3];
        int hot;
        const char *status;
        FanTemps(v);
        for (i = 0; i < 3; i++)
        {
            const float cw = (PW - 32) / 3, x = PX + i * (cw + 16);
            UiRoundRect(x, 148, cw, 68, UiPanelRadius(14), COL_PANEL2, COL_PANEL2);
            UiText(UI_BOLD, 12, x + 18, 166, COL_DIM, names[i], UI_LEFT);
            if (v[i] > 0) _snprintf(text, sizeof(text) - 1, "%d %s", temp_shown(v[i]), g_settings.tempUnit ? "F" : "C");
            else strcpy(text, "-");
            text[sizeof(text) - 1] = 0;
            UiText(UI_BOLD, 26, x + 18, 196, temp_col(v[i]), text, UI_LEFT);
        }
        FanGraphDraw(PX, 226, PW, 70);
        status = FanStatusLine(&hot);
        UiText(UI_REGULAR, 12, PX + 12, 240, hot ? COL_RED : COL_DIM, status, UI_LEFT);
        draw_rows(sec, 304, 36, 558);
        if (s_focus) draw_help(562, 42, FanRowIcon(s_rowSel), NULL, FanRowHelp(s_rowSel));
        break;
    }
    case SEC_CONSOLE:
        format_uptime(a, sizeof(a));
        kv_card(150, "Modelo", s_sys.board, COL_TEXT);
        kv_card(206, "Kernel", s_sys.kernel[0] ? s_sys.kernel : "-", COL_TEXT);
        kv_card(262, "Versi\xC3\xB3n del SMC", s_sys.smc, COL_TEXT);
        kv_card(318, "Regi\xC3\xB3n", s_sys.region, COL_TEXT);
        kv_card(374, "Tiempo encendida", a, COL_TEXT);
        kv_card(430, "LAIKA Launch", "v" H64_VERSION_STRING, COL_TEXT);
        break;
    case SEC_STORAGE:
    {
        DiscState ds;
        static const char *const kinds[] = { "Disco duro interno", "USB", "USB", "USB" };
        for (i = 0, y = 150; i < DRIVES && y < 480; i++)
        {
            ULONGLONG fr, tot;
            float used;
            if (!drive_space(i, &fr, &tot)) continue;
            used = 1.0f - (float)((double)fr / tot);
            UiRoundRect(PX, y, PW, 92, UiPanelRadius(14), COL_PANEL2, COL_PANEL2);
            sys_icon(UI_ICON_SAVE, PX + 38, y + 46, 1.4f, 0);
            _snprintf(text, sizeof(text) - 1, "%s", s_drives[i]);
            text[strlen(text) - 1] = 0;
            UiText(UI_BOLD, 18, PX + 74, y + 26, COL_TEXT, text, UI_LEFT);
            UiText(UI_REGULAR, 13, PX + 132, y + 26, COL_DIM, kinds[i], UI_LEFT);
            FormatSize(fr, a, sizeof(a));
            _snprintf(text, sizeof(text) - 1, "%s libres", a);
            text[sizeof(text) - 1] = 0;
            UiText(UI_BOLD, 15, PX + PW - 20, y + 26, COL_TEXT, text, UI_RIGHT);
            bar(PX + 74, y + 46, PW - 94, used, used > 0.9f ? COL_RED : AccentColor(255), 10);
            FormatSize(tot - fr, a, sizeof(a));
            FormatSize(tot, b2, sizeof(b2));
            _snprintf(text, sizeof(text) - 1, "%s usados de %s", a, b2);
            text[sizeof(text) - 1] = 0;
            UiText(UI_REGULAR, 12, PX + 74, y + 74, COL_DIM, text, UI_LEFT);
            y += 104;
        }
        DiscGet(&ds);
        if (y < 540)
        {
            const Game *g = ds.present ? FindGameByTitle(ds.titleId) : NULL;
            UiRoundRect(PX, y, PW, 60, UiPanelRadius(14), COL_PANEL2, COL_PANEL2);
            UiRoundRing(PX + 28, y + 20, 20, 20, 10, 2, AccentColor(255));
            UiCircle(PX + 38, y + 30, 3, AccentColor(255));
            UiText(UI_BOLD, 18, PX + 74, y + 30, COL_TEXT, "Dvd", UI_LEFT);
            if (ds.present && ds.discs > 1) _snprintf(text, sizeof(text) - 1, "%s (disco %d de %d)", g ? g->name : "Disco de juego", ds.disc, ds.discs);
            else _snprintf(text, sizeof(text) - 1, "%s", ds.present ? (g ? g->name : "Disco de juego") : "Sin disco");
            text[sizeof(text) - 1] = 0;
            UiTextFit(UI_REGULAR, 13, 400, text, a, sizeof(a));
            UiText(UI_REGULAR, 13, PX + 132, y + 30, COL_DIM, a, UI_LEFT);
        }
        UiText(UI_REGULAR, 13, PX, 596, COL_DIM, "A abre Archivos", UI_LEFT);
        break;
    }
    case SEC_NET:
    {
        OnlineState *on = (OnlineState *)malloc(sizeof(OnlineState));
        int ok;
        net_lines(a, b2, c, sizeof(a));
        kv_card(150, "Direcci\xC3\xB3n IP", a, COL_TEXT);
        kv_card(206, "MAC", b2, COL_TEXT);
        kv_card(262, "Conexi\xC3\xB3n", c, COL_TEXT);
        if (on) OnlineGet(on);
        ok = on && on->ok && GetTickCount() - on->at < 120000;
        kv_card(318, "Servidor LAIKA", ok ? "Responde" : "Sin respuesta", ok ? COL_OK : COL_DIM);
        if (ok) _snprintf(text, sizeof(text) - 1, "%d en l\xC3\xAD" "nea  " UI_CH_MIDDOT "  %d salas", on->online, on->roomCount);
        else strcpy(text, "-");
        text[sizeof(text) - 1] = 0;
        kv_card(374, "LAIKA Online", text, COL_TEXT);
        if (FtpAddress()[0]) _snprintf(text, sizeof(text) - 1, "ftp://%s:%d  (%s)", FtpAddress(), FtpPort(), g_settings.ftpUser);
        else strcpy(text, g_settings.ftpOn ? "Sin red" : "Apagado");
        text[sizeof(text) - 1] = 0;
        kv_card(430, "FTP de LAUNCH", text, FtpAddress()[0] ? COL_OK : COL_DIM);
        free(on);
        break;
    }
    case SEC_PLUGINS:
    {
        char fit[200];
        UiRoundRect(PX, 150, PW, 60, UiPanelRadius(12), COL_PANEL2, COL_PANEL2);
        UiCircle(PX + 24, 180, 6, s_sys.dashLoaded ? COL_OK : COL_DIM);
        UiText(UI_BOLD, 16, PX + 42, 170, COL_TEXT, "DashLaunch", UI_LEFT);
        _snprintf(text, sizeof(text) - 1, "%s  " UI_CH_MIDDOT "  %s", s_sys.dashLoaded ? "Cargado" : "No cargado", s_sys.iniFound ? s_sys.iniPath : "sin launch.ini");
        text[sizeof(text) - 1] = 0;
        UiText(UI_REGULAR, 13, PX + 42, 194, COL_DIM, text, UI_LEFT);
        _snprintf(text, sizeof(text) - 1, "Dash por defecto: %s", s_sys.dashDefault[0] ? s_sys.dashDefault : "-");
        text[sizeof(text) - 1] = 0;
        UiTextFit(UI_REGULAR, 13, 190, text, fit, sizeof(fit));
        UiText(UI_REGULAR, 13, PX + PW - 20, 180, COL_DIM, fit, UI_RIGHT);
        for (i = 0, y = 222; i < 5; i++)
        {
            if (!s_sys.plugin[i][0]) continue;
            UiRoundRect(PX, y, PW, 48, UiPanelRadius(12), COL_PANEL2, COL_PANEL2);
            UiCircle(PX + 24, y + 24, 6, s_sys.pluginLoaded[i] ? COL_OK : COL_DIM);
            UiTextFit(UI_BOLD, 15, 300, file_part(s_sys.plugin[i]), fit, sizeof(fit));
            UiText(UI_BOLD, 15, PX + 42, y + 24, COL_TEXT, fit, UI_LEFT);
            _snprintf(text, sizeof(text) - 1, "%s  " UI_CH_MIDDOT "  plugin %d", s_sys.pluginLoaded[i] ? "Cargado" : "No cargado", i + 1);
            text[sizeof(text) - 1] = 0;
            UiText(UI_REGULAR, 13, PX + PW - 20, y + 24, COL_DIM, text, UI_RIGHT);
            y += 56;
        }
        if (!plugin_count()) UiText(UI_REGULAR, 14, PX, y + 20, COL_DIM, "launch.ini no tiene plugins", UI_LEFT);
        else if (s_sys.liveBlock && y < 540)
            kv_card(y, "Bloqueo de Live", s_sys.liveBlock == 1 ? "Activado" : "Desactivado", s_sys.liveBlock == 1 ? COL_OK : COL_DIM);
        break;
    }
    case SEC_TIME:
    {
        SYSTEMTIME st;
        int off = NetClockOffsetDays();
        static const char *const days[] = { "domingo", "lunes", "martes", "mi\xC3\xA9rcoles", "jueves", "viernes", "s\xC3\xA1" "bado" };
        static const char *const months[] = { "enero", "febrero", "marzo", "abril", "mayo", "junio", "julio", "agosto", "septiembre", "octubre", "noviembre", "diciembre" };
        GetLocalTime(&st);
        _snprintf(text, sizeof(text) - 1, "%02d:%02d", st.wHour, st.wMinute);
        text[sizeof(text) - 1] = 0;
        UiText(UI_BOLD, 56, PX, 196, COL_TEXT, text, UI_LEFT);
        _snprintf(text, sizeof(text) - 1, "%s %d de %s de %d", days[st.wDayOfWeek % 7], st.wDay, months[(st.wMonth + 11) % 12], st.wYear);
        text[sizeof(text) - 1] = 0;
        UiText(UI_REGULAR, 18, PX, 248, COL_DIM, text, UI_LEFT);
        if (off) _snprintf(text, sizeof(text) - 1, "Estaba mal %d d\xC3\xAD" "as: corregido con la hora del servidor", off < 0 ? -off : off);
        else strcpy(text, "Correcto");
        text[sizeof(text) - 1] = 0;
        kv_card(284, "Reloj", text, off ? COL_YELLOW : COL_OK);
        {
            char wrap[300];
            UiTextWrap(UI_REGULAR, 13, PW, 4, "Un reloj mal puesto impide las conexiones seguras (portadas, TU, LAIKA Online). LAUNCH lo corrige solo para sus conexiones; c\xC3\xA1mbialo en el dashboard de Xbox.", wrap, sizeof(wrap));
            UiText(UI_REGULAR, 13, PX, 360, COL_DIM, wrap, UI_LEFT);
        }
        break;
    }
    case SEC_T_WEATHER: case SEC_T_SEARCH: case SEC_T_FILES: case SEC_T_SCAN: case SEC_T_UPDATES: case SEC_T_HIDDEN: case SEC_T_ACTIVITY:
    {
        char wrap[300];
        sys_icon(s_secIcons[sec], PX + 40, 196, 2.2f, 1);
        UiText(UI_BOLD, 28, PX + 90, 196, COL_TEXT, s_secNames[sec], UI_LEFT);
        UiTextWrap(UI_REGULAR, 16, PW - 20, 4, s_toolDesc[sec - SEC_T_WEATHER], wrap, sizeof(wrap));
        UiText(UI_REGULAR, 16, PX, 262, D3DCOLOR_ARGB(255, 210, 214, 225), wrap, UI_LEFT);
        UiText(UI_BOLD, 15, PX, 380, AccentColor(255), sec == SEC_T_HIDDEN ? "A para mostrar u ocultar" : "A para abrir", UI_LEFT);
        break;
    }
    case SEC_REPORT:
        UiText(UI_REGULAR, 15, PX, 166, COL_TEXT, "Un archivo de texto con todo lo de estas secciones:", UI_LEFT);
        UiText(UI_REGULAR, 14, PX, 194, COL_DIM, "modelo, kernel, red, temperaturas, unidades, DashLaunch y plugins.", UI_LEFT);
        UiText(UI_REGULAR, 14, PX, 222, COL_DIM, "Sirve para pedir ayuda en Discord o Telegram.", UI_LEFT);
        kv_card(258, "Se guarda en", "Usb0:\\laika_launch_sistema.txt (o el primero que haya)", COL_TEXT);
        if (s_reportPath[0]) kv_card(314, "\xC3\x9Altimo guardado", s_reportPath, COL_OK);
        UiText(UI_REGULAR, 13, PX, 596, COL_DIM, "A guarda el informe ahora", UI_LEFT);
        break;
    }
}

// ---- Drawing ----
// A list item's current value ("" for tools and facts).
static void item_value(const SetItem *it, char *out, int size, int *swatch)
{
    float bar;
    out[0] = 0;
    *swatch = -1;
    if (it->type == IT_ROW) SettingsRowValue(it->id, out, size, swatch);
    else if (it->type == IT_FAN) FanRowValue(it->id, out, size, &bar);
    else if (it->type == IT_UPDATE)
    {
        char latest[32];
        const int st = UpdateCheckState(latest, sizeof(latest)), inst = UpdateInstallState(NULL, 0);
        if (inst == 2) _snprintf(out, size - 1, "Instalada: reinicia");
        else if (inst == 1) _snprintf(out, size - 1, "Actualizando" UI_CH_ELLIPSIS);
        else if (st == UPDATE_NEWER) _snprintf(out, size - 1, "v%s disponible", latest);
        else if (st == UPDATE_UPTODATE) _snprintf(out, size - 1, "v%s  " UI_CH_MIDDOT "  al d\xC3\xAD" "a", H64_VERSION_STRING);
        else if (st == UPDATE_CHECKING) _snprintf(out, size - 1, "Buscando" UI_CH_ELLIPSIS);
        else _snprintf(out, size - 1, "v%s", H64_VERSION_STRING);
        out[size - 1] = 0;
    }
}

// The six squares, the chosen one's list in short on the right.
static void draw_squares(void)
{
    const float sz = 196, gap = 22, x0 = (UI_WIDTH - (4 * sz + 3 * gap)) * 0.5f, y0 = 176;
    int i;
    UiText(UI_BOLD, 13, UI_WIDTH * 0.5f, 140, COL_DIM, "AJUSTES", UI_CENTER);
    for (i = 0; i < GROUPS; i++)
    {
        const float x = x0 + (i % 4) * (sz + gap), y = y0 + (i / 4) * (sz + gap);
        const int sel = i == s_group;
        UiRect(x, y, sz, sz, s_groupCols[i]);
        UiSetScale(x + sz * 0.5f, y + sz * 0.5f - 18, 3.0f);
        LLIcon(s_groupIcons[i], x + sz * 0.5f, y + sz * 0.5f - 18, D3DCOLOR_ARGB(255, 255, 255, 255));
        UiSetScale(0, 0, 1);
        UiText(UI_BOLD, 19, x + sz * 0.5f, y + sz - 34, D3DCOLOR_ARGB(255, 255, 255, 255), s_groupNames[i], UI_CENTER);
        if (sel) UiRoundRing(x - 6, y - 6, sz + 12, sz + 12, 2, 5, D3DCOLOR_ARGB(255, 255, 255, 255));
    }
    DrawFooter("A:Entrar|DPAD:Elegir|X:Informe a USB|B:Volver", NULL);
}

// ---- Comunidad's panels (LAIKA 64's Donate and community, the same links and QR codes) ----
// A QR code: its rows of 0/1 on white (a quiet zone of two), `size` pixels square, top left at (x, y).
static void comm_qr(const char *const *rows, int n, float x, float y, float size)
{
    const int w = (int)strlen(rows[0]);
    const float mod = size / (w + 4);
    int r, c;
    UiRoundRect(x, y, size, size, 10, 0xFFFFFFFF, 0xFFFFFFFF);
    for (r = 0; r < n; r++)
        for (c = 0; rows[r][c]; c++)
            if (rows[r][c] == '1') UiRect(x + (c + 2) * mod, y + (r + 2) * mod, mod + 0.3f, mod + 0.3f, D3DCOLOR_ARGB(255, 0, 0, 0));
}

static void comm_draw(int id)
{
    char t[128], fit[160], wrap[400];
    int k;
    if (id == COMM_SOCIAL)
    {
        // Discord and Telegram: each a card, its QR code, its link
        for (k = 0; k < 2; k++)
        {
            const D3DCOLOR col = k ? D3DCOLOR_ARGB(255, 42, 171, 238) : D3DCOLOR_ARGB(255, 88, 101, 242);
            const float y = 144 + k * 234.0f, h = 220, qs = 180;
            UiRoundRect(PX, y, PW, h, 16, UiAlpha(col, 0.14f), UiAlpha(col, 0.14f));
            UiRoundRing(PX, y, PW, h, 16, 1.0f, UiAlpha(col, 0.6f));
            UiCircle(PX + 40, y + 40, 22, col);
            if (k) LLIcon(UI_ICON_PLANE, PX + 40, y + 40, 0xFFFFFFFF);
            else { UiCircle(PX + 33, y + 41, 4, 0xFFFFFFFF); UiCircle(PX + 47, y + 41, 4, 0xFFFFFFFF); }
            UiText(UI_BOLD, 22, PX + 74, y + 32, COL_TEXT, k ? "Telegram" : "Discord", UI_LEFT);
            UiText(UI_REGULAR, 13, PX + 74, y + 56, COL_DIM, k ? "El grupo de la comunidad" : "Chat de voz, torneos y avisos", UI_LEFT);
            UiText(UI_BOLD, 13, PX + 20, y + h - 70, COL_TEXT, "Escanea con tu celular", UI_LEFT);
            UiText(UI_BOLD, 15, PX + 20, y + h - 46, k ? col : D3DCOLOR_ARGB(255, 150, 160, 255), k ? TELEGRAM_URL : DISCORD_URL, UI_LEFT);
            UiText(UI_REGULAR, 12, PX + 20, y + h - 22, COL_DIM, "o escribe el enlace en tu navegador", UI_LEFT);
            comm_qr(k ? s_telegramQr : s_discordQr, 29, PX + PW - qs - 20, y + (h - qs) * 0.5f, qs);
        }
        return;
    }
    if (id == COMM_SUPPORT)
    {
        // why, Patreon's three tiers, the premium avatar (one of the team's, animated)
        static const char *const names[3] = { "Apoyo", "Mecenas", "Fundador" };
        static const int usd[3] = { 5, 10, 20 };
        static const char *const perks[3] = { "Tu nombre en los cr\xC3\xA9" "ditos  " UI_CH_MIDDOT "  Rol en Discord",
                                              "Acceso anticipado  " UI_CH_MIDDOT "  Votas qu\xC3\xA9 sigue  " UI_CH_MIDDOT "  Canal privado",
                                              "Laika te saluda por tu nombre  " UI_CH_MIDDOT "  Pides un juego primero" };
        static const D3DCOLOR cols[3] = { D3DCOLOR_ARGB(255, 90, 160, 255), D3DCOLOR_ARGB(255, 170, 130, 255), D3DCOLOR_ARGB(255, 255, 196, 70) };
        const D3DCOLOR prem = D3DCOLOR_ARGB(255, 255, 80, 190);
        const float glow = 0.5f + 0.5f * sinf(UiTime() * 3.0f);
        UiCircle(PX + 24, 168, 22, UiAlpha(D3DCOLOR_ARGB(255, 255, 100, 140), 0.25f));
        LLIconCol(UI_ICON_HEART, PX + 24, 168, 1);
        UiText(UI_BOLD, 22, PX + 58, 160, COL_TEXT, "Apoya LAIKA 64", UI_LEFT);
        UiTextWrap(UI_REGULAR, 13, PW - 60, 2, "Es gratis y de c\xC3\xB3" "digo abierto. Tu apoyo paga los servidores del online y las funciones nuevas.", wrap, sizeof(wrap));
        UiText(UI_REGULAR, 13, PX + 58, 186, COL_DIM, wrap, UI_LEFT);
        for (k = 0; k < 3; k++)
        {
            const float y = 222 + k * 72.0f;
            UiRoundRect(PX, y, PW, 62, 14, UiAlpha(cols[k], 0.1f), UiAlpha(cols[k], 0.1f));
            UiRoundRing(PX, y, PW, 62, 14, 1.0f, UiAlpha(cols[k], 0.45f));
            UiText(UI_BOLD, 17, PX + 18, y + 20, COL_TEXT, names[k], UI_LEFT);
            _snprintf(t, sizeof(t) - 1, "%d USD", usd[k]);
            t[sizeof(t) - 1] = 0;
            UiText(UI_BOLD, 17, PX + PW - 18, y + 20, cols[k], t, UI_RIGHT);
            UiText(UI_REGULAR, 11, PX + PW - 18, y + 40, COL_DIM, "al mes " UI_CH_MIDDOT " Patreon", UI_RIGHT);
            UiTextFit(UI_REGULAR, 12, PW - 150, perks[k], fit, sizeof(fit));
            UiText(UI_REGULAR, 12, PX + 18, y + 42, COL_TEXT, fit, UI_LEFT);
        }
        {
            const float y = 446, h = 150;
            float w;
            UiRoundRect(PX, y, PW, h, 16, UiAlpha(prem, 0.16f), UiAlpha(prem, 0.16f));
            UiRoundRing(PX, y, PW, h, 16, 3.0f, UiAlpha(prem, 0.6f + 0.4f * glow));
            w = UiTextWidth(UI_BOLD, 10, "EL M\xC3\x81S ELEGIDO") + 16;
            UiRoundRect(PX + (PW - w) * 0.5f, y - 9, w, 18, 9, prem, prem);
            UiText(UI_BOLD, 10, PX + PW * 0.5f, y, 0xFFFFFFFF, "EL M\xC3\x81S ELEGIDO", UI_CENTER);
            LLAvatar(PX + 70, y + 76, 44, LL_AVATAR_CUSTOM + ((int)(UiTime() / 4) & 1), "");
            UiText(UI_BOLD, 20, PX + 140, y + 40, COL_TEXT, "Avatar premium", UI_LEFT);
            w = UiText(UI_BOLD, 18, PX + 140, y + 70, prem, "10 USD", UI_LEFT);
            UiText(UI_REGULAR, 12, PX + 148 + w, y + 71, COL_DIM, "pago \xC3\xBAnico", UI_LEFT);
            UiText(UI_REGULAR, 13, PX + 140, y + 98, COL_TEXT, "T\xC3\xBA lo escoges y se activa en LAIKA 64", UI_LEFT);
            UiText(UI_REGULAR, 12, PX + 140, y + 122, COL_DIM, "P\xC3\xAD" "delo en Discord o Telegram (Discord y Telegram, aqu\xC3\xAD)", UI_LEFT);
        }
        return;
    }
    if (id == COMM_DONATE)
    {
        // the ways, one at a time (left / right): its QR code big, its name, its link or address
        static const char *const chips[6] = { "Patreon", "PayPal", "BTC", "ETH", "SOL", "XRP" };
        static const char *const subs[2] = { "Apoyo mensual: cada mes, con recompensas", "Donaci\xC3\xB3n \xC3\xBAnica: una vez, lo que quieras" };
        const DonateWay *d = &s_donateWays[s_coin];
        const D3DCOLOR col = s_coin == 0 ? D3DCOLOR_ARGB(255, 255, 66, 77) : s_coin == 1 ? D3DCOLOR_ARGB(255, 0, 156, 222) : D3DCOLOR_ARGB(255, 247, 147, 26);
        const float qs = 250;
        float x = PX;
        for (k = 0; k < 6; k++)
        {
            const float w = UiTextWidth(UI_BOLD, 13, chips[k]) + 22;
            if (k == s_coin) UiRoundRect(x, 146, w, 28, 14, col, col);
            else UiRoundRing(x, 146, w, 28, 14, 1.0f, D3DCOLOR_ARGB(70, 255, 255, 255));
            UiText(UI_BOLD, 13, x + w * 0.5f, 160, k == s_coin ? 0xFFFFFFFF : COL_DIM, chips[k], UI_CENTER);
            x += w + 8;
        }
        UiText(UI_BOLD, 24, PX, 214, COL_TEXT, d->name, UI_LEFT);
        UiText(UI_REGULAR, 14, PX, 242, COL_DIM, s_coin < 2 ? subs[s_coin] : "Cripto: env\xC3\xAD" "a a esta direcci\xC3\xB3n", UI_LEFT);
        comm_qr(d->qr, d->n, PX, 270, qs);
        UiText(UI_BOLD, 14, PX + qs + 24, 290, COL_TEXT, "Escanea con tu celular", UI_LEFT);
        UiTextWrap(UI_BOLD, 13, PW - qs - 30, 4, d->address, wrap, sizeof(wrap));
        UiText(UI_BOLD, 13, PX + qs + 24, 324, col, wrap, UI_LEFT);
        if (s_coin == 5)
        {
            _snprintf(t, sizeof(t) - 1, "Memo obligatorio: %s", DONATE_XRP_MEMO);
            t[sizeof(t) - 1] = 0;
            UiText(UI_BOLD, 13, PX + qs + 24, 410, D3DCOLOR_ARGB(255, 247, 147, 26), t, UI_LEFT);
        }
        UiText(UI_REGULAR, 13, PX, 560, COL_DIM, UI_CH_LCHEVRON " " UI_CH_RCHEVRON "  otra forma de donar", UI_LEFT);
        return;
    }
    // the animated avatars LAIKA Online has (a few of each set), the premium ones among them
    UiText(UI_BOLD, 20, PX, 160, COL_TEXT, "Avatares de LAIKA Online", UI_LEFT);
    UiTextWrap(UI_REGULAR, 13, PW, 2, "M\xC3\xA1s de 290 animados. El tuyo se elige en LAIKA 64 > Online > Perfil, y se ve aqu\xC3\xAD arriba y en la franja.", wrap, sizeof(wrap));
    UiText(UI_REGULAR, 13, PX, 186, COL_DIM, wrap, UI_LEFT);
    for (k = 0; k < 24; k++)
    {
        const float cx = PX + 40 + (k % 6) * 92.0f, cy = 262 + (k / 6) * 86.0f;
        const int avatar = k == 7 ? LL_AVATAR_CUSTOM : k == 16 ? LL_AVATAR_CUSTOM + 1 : 256 + k * 12;
        LLAvatar(cx, cy, 32, avatar, "");
    }
    UiText(UI_REGULAR, 12, PX, 596, COL_DIM, "Los de brillo rosa son premium: se piden en Discord o Telegram.", UI_LEFT);
}

// ---- The updater's panel: this version, GitHub's latest, the download and what A does ----
static void update_draw(void)
{
    char latest[32], why[96], t[160];
    const int st = UpdateCheckState(latest, sizeof(latest)), inst = UpdateInstallState(why, sizeof(why));
    const char *line = "", *action = "";
    D3DCOLOR col = COL_DIM;
    sys_icon(UI_ICON_LOAD, PX + 34, 186, 2.2f, 1);
    UiText(UI_BOLD, 24, PX + 82, 176, COL_TEXT, "LAIKA Launch", UI_LEFT);
    _snprintf(t, sizeof(t) - 1, "Versi\xC3\xB3n instalada: %s", H64_VERSION_STRING);
    t[sizeof(t) - 1] = 0;
    UiText(UI_REGULAR, 14, PX + 82, 202, COL_DIM, t, UI_LEFT);
    if (inst == 1)
    {
        unsigned got = 0, total = 0;
        const int phase = UpdateInstallProgress(&got, &total);
        const float f = total ? (float)got / total : 0.0f;
        _snprintf(t, sizeof(t) - 1, "%s", phase == UPDATE_PHASE_DOWNLOAD ? "Bajando la versi\xC3\xB3n nueva" UI_CH_ELLIPSIS : phase == UPDATE_PHASE_INSTALL ? "Instalando" UI_CH_ELLIPSIS : "Preparando" UI_CH_ELLIPSIS);
        t[sizeof(t) - 1] = 0;
        UiText(UI_BOLD, 22, PX, 270, AccentColor(255), t, UI_LEFT);
        UiRoundRect(PX, 300, PW, 10, 5, COL_BAR, COL_BAR);
        UiRoundRect(PX, 300, (PW) * f, 10, 5, AccentColor(255), AccentColor(255));
        if (total) { _snprintf(t, sizeof(t) - 1, "%u / %u KB", got >> 10, total >> 10); t[sizeof(t) - 1] = 0; UiText(UI_REGULAR, 13, PX, 330, COL_DIM, t, UI_LEFT); }
        UiText(UI_REGULAR, 13, PX, 580, COL_DIM, "No apagues la consola", UI_LEFT);
        return;
    }
    if (inst == 2) { line = "Versi\xC3\xB3n nueva instalada"; action = "A para reiniciar LAIKA Launch"; col = COL_OK; }
    else if (inst == -1) { _snprintf(t, sizeof(t) - 1, "No se pudo actualizar (%s)", why); t[sizeof(t) - 1] = 0; line = t; action = "A para intentarlo de nuevo"; col = COL_RED; }
    else if (st == UPDATE_NEWER) { _snprintf(t, sizeof(t) - 1, "Versi\xC3\xB3n %s disponible", latest); t[sizeof(t) - 1] = 0; line = t; action = "A para actualizar"; col = AccentColor(255); }
    else if (st == UPDATE_UPTODATE) { line = "Tienes la \xC3\xBAltima versi\xC3\xB3n"; action = "A para buscar de nuevo"; col = COL_OK; }
    else if (st == UPDATE_CHECKING) { line = "Buscando en GitHub" UI_CH_ELLIPSIS; col = COL_DIM; }
    else if (st == UPDATE_FAILED) { line = "No se pudo consultar GitHub"; action = "A para intentarlo de nuevo"; col = COL_RED; }
    else { line = "Todav\xC3\xAD" "a no se ha buscado"; action = "A para buscar"; }
    UiText(UI_BOLD, 22, PX, 270, col, line, UI_LEFT);
    {
        char wrap[300];
        UiTextWrap(UI_REGULAR, 14, PW, 4, "Las versiones nuevas se bajan de github.com/ErickaguirreD/LaikaLaunch y se comprueban antes de instalarse. La versi\xC3\xB3n anterior queda guardada como default.xex.bak.", wrap, sizeof(wrap));
        UiText(UI_REGULAR, 14, PX, 320, D3DCOLOR_ARGB(255, 205, 210, 222), wrap, UI_LEFT);
    }
    if (action[0]) UiText(UI_BOLD, 15, PX, 580, AccentColor(255), action, UI_LEFT);
}

// Inside a square: its list on the left (the advanced ones under their header when shown), the chosen one on the right.
static void draw_inside(void)
{
    const float lx = 48, lw = 576, top = 140, rowH = 44, bottom = 604;
    const int visible = (int)((bottom - top) / rowH);
    float target, y;
    int i;
    char value[160], fit[160], wrap[600];
    items_build();
    if (s_rowSel >= s_itemCount) s_rowSel = s_itemCount ? s_itemCount - 1 : 0;
    target = (float)(s_rowSel > visible - 2 ? s_rowSel - (visible - 2) : 0);
    if (target > s_itemCount - visible) target = (float)(s_itemCount - visible > 0 ? s_itemCount - visible : 0);
    s_paneScroll += (target - s_paneScroll) * 0.3f;
    UiPanel(lx, 124, lw, 488, 14);
    UiClip(lx, 128, lw, 480);
    for (i = 0; i < s_itemCount; i++)
    {
        const SetItem *it = &s_items[i];
        const int sel = i == s_rowSel;
        int swatch;
        y = top + (i - s_paneScroll) * rowH;
        if (y < top - rowH || y > bottom) continue;
        if (sel) DrawSelectRow(lx + 12, y, lw - 24, rowH - 4);
        if (it->type == -2)
        {
            UiText(UI_BOLD, 16, lx + 56, y + (rowH - 4) / 2, AccentColor(255), item_name(it), UI_LEFT);
            UiText(UI_BOLD, 18, lx + lw - 30, y + (rowH - 4) / 2, AccentColor(255), s_adv ? "-" : UI_CH_RCHEVRON, UI_RIGHT);
            continue;
        }
        LLIconCol(item_icon(it), lx + 36, y + (rowH - 4) / 2, sel);
        UiTextFit(sel ? UI_BOLD : UI_REGULAR, 16, 300, item_name(it), fit, sizeof(fit));
        UiText(sel ? UI_BOLD : UI_REGULAR, 16, lx + 60, y + (rowH - 4) / 2, COL_TEXT, fit, UI_LEFT);
        item_value(it, value, sizeof(value), &swatch);
        if (swatch > 0)
        {
            int r, g, bl;
            FxPaletteRgb(swatch, &r, &g, &bl);
            UiRoundRect(lx + lw - 70, y + (rowH - 4) / 2 - 10, 34, 20, 6, D3DCOLOR_ARGB(255, r, g, bl), D3DCOLOR_ARGB(255, r, g, bl));
        }
        else if (value[0])
        {
            UiTextFit(UI_BOLD, 15, 200, value, fit, sizeof(fit));
            UiText(UI_BOLD, 15, lx + lw - 36, y + (rowH - 4) / 2, sel ? COL_TEXT : COL_DIM, fit, UI_RIGHT);
        }
        else if (it->type == IT_ACT || it->type == IT_INFO) UiText(UI_BOLD, 18, lx + lw - 30, y + (rowH - 4) / 2, COL_DIM, UI_CH_RCHEVRON, UI_RIGHT);
        if (sel && (it->type == IT_ROW || it->type == IT_FAN))
        {
            UiText(UI_BOLD, 18, lx + lw - 248, y + (rowH - 4) / 2, AccentColor(255), UI_CH_LCHEVRON, UI_CENTER);
            UiText(UI_BOLD, 18, lx + lw - 24, y + (rowH - 4) / 2, AccentColor(255), UI_CH_RCHEVRON, UI_CENTER);
        }
    }
    UiClip(0, 0, 0, 0);
    // the right: the chosen one explained (a setting: its value big and what it does; a tool: what it opens; a fact: itself)
    UiPanel(644, 124, 588, 488, 14);
    if (s_rowSel < s_itemCount)
    {
        const SetItem *it = &s_items[s_rowSel];
        int swatch;
        if (it->type == IT_INFO) { draw_section_details(it->id); }
        else if (it->type == IT_COMM) comm_draw(it->id);
        else if (it->type == IT_UPDATE) update_draw();
        else if (it->type == IT_FAN)
        {
            // the temperatures and their graph over what the row does
            static const char *const names[3] = { "CPU", "GPU", "RAM" };
            float v[3];
            int hot;
            FanTemps(v);
            for (i = 0; i < 3; i++)
            {
                const float cw = (PW - 32) / 3, x = PX + i * (cw + 16);
                UiRoundRect(x, 150, cw, 68, UiPanelRadius(14), COL_PANEL2, COL_PANEL2);
                UiText(UI_BOLD, 12, x + 16, 168, COL_DIM, names[i], UI_LEFT);
                if (v[i] > 0) _snprintf(value, sizeof(value) - 1, "%d %s", temp_shown(v[i]), g_settings.tempUnit ? "F" : "C");
                else strcpy(value, "-");
                value[sizeof(value) - 1] = 0;
                UiText(UI_BOLD, 24, x + 16, 198, temp_col(v[i]), value, UI_LEFT);
            }
            FanGraphDraw(PX, 232, PW, 90);
            UiText(UI_REGULAR, 12, PX + 12, 246, COL_DIM, FanStatusLine(&hot), UI_LEFT);
            UiText(UI_BOLD, 20, PX, 360, COL_TEXT, FanRowName(it->id), UI_LEFT);
            UiTextWrap(UI_REGULAR, 15, PW, 4, FanRowHelp(it->id), wrap, sizeof(wrap));
            UiText(UI_REGULAR, 15, PX, 396, D3DCOLOR_ARGB(255, 205, 210, 222), wrap, UI_LEFT);
        }
        else
        {
            const char *help = it->type == IT_ROW ? SettingsRowHelp(it->id) : it->type == IT_ACT ? act_desc(it->id) :
                               "Para quien quiere afinar: resoluci\xC3\xB3n, bordes, opacidad, letra, colores y velocidad del fondo, ventiladores a mano, plugins.";
            sys_icon(item_icon(it), PX + 34, 186, 2.2f, 1);
            UiTextFit(UI_BOLD, 24, PW - 90, item_name(it), fit, sizeof(fit));
            UiText(UI_BOLD, 24, PX + 82, 186, COL_TEXT, fit, UI_LEFT);
            item_value(it, value, sizeof(value), &swatch);
            if (swatch > 0)
            {
                int r, g, bl;
                FxPaletteRgb(swatch, &r, &g, &bl);
                UiRoundRect(PX, 240, 120, 44, 10, D3DCOLOR_ARGB(255, r, g, bl), D3DCOLOR_ARGB(255, r, g, bl));
            }
            else if (value[0])
            {
                UiTextFit(UI_BOLD, 30, PW, value, fit, sizeof(fit));
                UiText(UI_BOLD, 30, PX, 262, AccentColor(255), fit, UI_LEFT);
            }
            UiTextWrap(UI_REGULAR, 16, PW, 6, help, wrap, sizeof(wrap));
            UiText(UI_REGULAR, 16, PX, value[0] || swatch > 0 ? 320 : 250, D3DCOLOR_ARGB(255, 205, 210, 222), wrap, UI_LEFT);
            UiText(UI_BOLD, 14, PX, 580, COL_DIM, it->type == IT_ROW ? UI_CH_LCHEVRON " " UI_CH_RCHEVRON "  para cambiar" : "A para abrir", UI_LEFT);
        }
    }
    DrawFooter("DPAD:Elegir y cambiar|A:Abrir|LB/RB:Otro grupo|B:Volver a los cuadrados", NULL);
}

void SystemScreenDraw(void)
{
    if (s_focus)
    {
        char title[96];
        _snprintf(title, sizeof(title) - 1, "Ajustes  " UI_CH_RCHEVRON "  %s", s_groupNames[s_group]);
        title[sizeof(title) - 1] = 0;
        UiText(UI_BOLD, 26, 48, 104, COL_TEXT, title, UI_LEFT);
        draw_inside();
    }
    else draw_squares();
}
