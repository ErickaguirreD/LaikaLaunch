// LAIKA Launch - a game's title updates, the library's updates, a game's
// content (saves, downloadable content...) and the console's information.
#include <xtl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <algorithm>
#include <string>
#include <vector>

#include "../../core/common/h64_log.h"
#include "../../core/common/h64_version.h"
#include "ll_common.h"
#include "ll_lang.h"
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
#include "ll_backup.h"
#include "ll_parental.h"
#include "ll_dlplug.h"
#include "ll_account.h"
#include "xb_net.h"
#include "xb_audio.h"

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
    if (s_tuShown.mediaId) _snprintf(text, sizeof(text) - 1, L("Title ID %08X  " UI_CH_MIDDOT "  Media ID %08X"), s_tuGame.titleId, s_tuShown.mediaId);
    else _snprintf(text, sizeof(text) - 1, L("Title ID %08X"), s_tuGame.titleId);
    text[sizeof(text) - 1] = 0;
    UiText(UI_REGULAR, 13, 76, 478, COL_DIM, text, UI_LEFT);
    UiTextFit(UI_REGULAR, 13, 300, s_tuGame.path, fit, sizeof(fit));
    UiText(UI_REGULAR, 13, 76, 498, COL_DIM, fit, UI_LEFT);
    UiText(UI_BOLD, 12, 76, 530, COL_DIM, "ESTADO", UI_LEFT);
    if (active) _snprintf(text, sizeof(text) - 1, L("TU %d activo"), active);
    else _snprintf(text, sizeof(text) - 1, "Sin TU activo");
    text[sizeof(text) - 1] = 0;
    UiText(UI_BOLD, 18, 76, 554, active ? COL_OK : COL_TEXT, text, UI_LEFT);
    if (newest > active)
    {
        _snprintf(text, sizeof(text) - 1, L("Hay una versi\xC3\xB3n m\xC3\xA1s nueva: TU %d"), newest);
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
            if (r.version) _snprintf(text, sizeof(text) - 1, L("TU %d"), r.version);
            else _snprintf(text, sizeof(text) - 1, "TU");
            text[sizeof(text) - 1] = 0;
            UiText(sel ? UI_BOLD : UI_REGULAR, 17, cols[0] + 4, y + 26, COL_TEXT, text, UI_LEFT);
            _snprintf(text, sizeof(text) - 1, L("v%lu"), r.baseVersion);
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
        _snprintf(text, sizeof(text) - 1, L("AL PULSAR A SOBRE TU %d"), r.version);
        text[sizeof(text) - 1] = 0;
        UiText(UI_BOLD, 12, 448, 464, COL_DIM, text, UI_LEFT);
        if (r.state == TU_ACTIVE) _snprintf(text, sizeof(text) - 1, "Ya est\xC3\xA1 activo  " UI_CH_MIDDOT "  X lo desactiva");
        else if (active)
            _snprintf(text, sizeof(text) - 1, L("%s  " UI_CH_RCHEVRON "  activar  " UI_CH_RCHEVRON "  desactivar el TU %d"),
                      r.state == TU_REMOTE ? L("Descargar") : L("Ya descargado"), active);
        else _snprintf(text, sizeof(text) - 1, L("%s  " UI_CH_RCHEVRON "  activar"), r.state == TU_REMOTE ? L("Descargar") : L("Ya descargado"));
        text[sizeof(text) - 1] = 0;
        UiText(UI_BOLD, 16, 448, 492, COL_TEXT, text, UI_LEFT);
        if (r.file[0])
        {
            _snprintf(text, sizeof(text) - 1, L("Archivo: %s"), r.file);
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
            _snprintf(text, sizeof(text) - 1, L("%d TU en cola"), n);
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
    if (s_chkDone < s_chkTotal) _snprintf(text, sizeof(text) - 1, L("TODA LA BIBLIOTECA  " UI_CH_MIDDOT "  %d DE %d JUEGOS REVISADOS"), s_chkDone, s_chkTotal);
    else _snprintf(text, sizeof(text) - 1, L("TODA LA BIBLIOTECA  " UI_CH_MIDDOT "  %d JUEGOS REVISADOS"), s_chkTotal);
    text[sizeof(text) - 1] = 0;
    UiText(UI_BOLD, 12, 76, 150, COL_DIM, text, UI_LEFT);
    if (newer)
    {
        _snprintf(text, sizeof(text) - 1, L("%d con TU nuevo"), newer);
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
        if (c.active) _snprintf(text, sizeof(text) - 1, L("TU %d"), c.active);
        else strcpy(text, "-");
        UiText(UI_REGULAR, 15, 482, y + 27, c.active ? COL_TEXT : COL_DIM, text, UI_LEFT);
        if (c.state == TUC_NONE) { chip(972, y + 27, "Sin TU", COL_DIM, 0); continue; }
        _snprintf(text, sizeof(text) - 1, L("TU %d"), c.newest);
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
        _snprintf(text, sizeof(text) - 1, "%s  " UI_CH_MIDDOT "  %d %%", st.what[0] ? st.what : L("En cola" UI_CH_ELLIPSIS), (int)(f * 100));
        text[sizeof(text) - 1] = 0;
        UiText(UI_REGULAR, 13, 76, 590, COL_TEXT, text, UI_LEFT);
        bar(700, 585, 500, f, AccentColor(255), 8);
    }
    else
    {
        char sz[32];
        kb_size(markedKb, sz, sizeof(sz));
        _snprintf(text, sizeof(text) - 1, L("%d marcados  " UI_CH_MIDDOT "  %s  " UI_CH_MIDDOT "  se instalan en cola y cada uno queda activo al terminar"), marked, sz);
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
    _snprintf(out, size - 1, L("Perfil %s"), profile + (strlen(profile) > 6 ? strlen(profile) - 6 : 0));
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
    _snprintf(text, sizeof(text) - 1, L("Contenido  " UI_CH_MIDDOT "  %s"), s_cGame.name);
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
            _snprintf(text, sizeof(text) - 1, L("%s libres de %s"), a, t);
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
                _snprintf(text, sizeof(text) - 1, L("%s libres"), a);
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
        _snprintf(text, sizeof(text) - 1, L("\xC2\xBF" "Borrar %s?"), it ? it->name : "");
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
static int s_tile;          // the main page: the tile chosen (SECS: the updates card under them)
static int s_detail;        // inside a section: the chosen option's own panel open (A), over the options
static int s_wallPage, s_wallSel;   // Fondos > Fondos de pantalla: its page (as LAIKA 64's), its row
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

// The backup's panel (Ajustes > Consola > Copia de seguridad; drawn below).
enum { BKS_PARTS = 0, BKS_DRIVE = 4, BKS_SAVE, BKS_RESTORE, BKS_COUNT };
static int s_bkFocus;       // 1: the pad moves inside the panel
static int s_bkSel;         // BKS_* (0..3 a part)
static int s_bkParts = BK_SETTINGS | BK_LIBRARY | BK_ACTIVITY;
static int s_bkDrive;
static int s_bkConfirm;     // the restore asked: its confirmation shown
static int s_bkAsked;       // measured since the page was opened
static int s_upConfirm;     // the update's "install it?" shown
static int s_confirmSel;    // its (or the restore's) button chosen: 0 the action, 1 Cancelar
static void (*s_bkFlush)(void);
void SystemSetBackupFlush(void (*flush)(void)) { s_bkFlush = flush; }
static int backup_input(WORD b);
static void bk_date(const char *name, char *out, int size, int shortForm);

// The parental control's panel (Ajustes > Consola > Control parental; drawn below).
enum { PR_ON = 0, PR_PIN, PR_PLAY, PR_SETTINGS, PR_HIDDEN, PR_EXIT, PR_COUNT };
static int s_prFocus, s_prSel, s_prWant;   // s_prWant: its PIN asked to come in
static int s_dpFocus;                       // DashLaunch's plugins' page has the pad
static int parental_input(WORD b);

void SystemScreenOpen(void)
{
    s_bkFocus = s_bkConfirm = s_bkAsked = 0;
    s_upConfirm = 0;
    s_prFocus = s_prWant = 0;
    s_dpFocus = 0;
    BackupStateClear();
    unsigned char in[16], out[16];
    DWORD region = XGetGameRegion();
    int i;
    memset(&s_sys, 0, sizeof(s_sys));
    // the SMC's version (command 0x12): the high digit of its second byte tells the motherboard (a Jasper answered
    // 12 41 02 03, a Corona 12 62 02 05; the third byte, read before, is 2 on both)
    memset(in, 0, sizeof(in));
    memset(out, 0, sizeof(out));
    in[0] = 0x12;
    HalSendSMCMessage(in, out);
    {
        static const char *const boards[] = { "?", "Fat (Xenon)", "Fat (Zephyr)", "Fat (Falcon / Opus)", "Fat (Jasper)", "Slim (Trinity)",
                                              "Slim (Corona)", "Slim (Winchester)" };
        int major = out[1] >> 4;
        _snprintf(s_sys.board, sizeof(s_sys.board) - 1, "%s", major >= 1 && major <= 7 ? boards[major] : L("Desconocido"));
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
    s_tile = 0;
    s_detail = 0;
    s_wallPage = 0;
}

static void format_uptime(char *out, int size)
{
    DWORD s = GetTickCount() / 1000;
    if (s >= 3600) _snprintf(out, size - 1, L("%lu h %lu min"), s / 3600, s / 60 % 60);
    else _snprintf(out, size - 1, L("%lu min"), s / 60);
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
            _snprintf(ip + n, size - 1 - n, "%s", how & XNET_GET_XNADDR_STATIC ? L("  (fija)") : how & XNET_GET_XNADDR_DHCP ? L("  (autom\xC3\xA1tica)") : "");
        }
    }
    if (!(link & XNET_ETHERNET_LINK_ACTIVE)) _snprintf(type, size - 1, "Sin conexi\xC3\xB3n");
    else if (link & XNET_ETHERNET_LINK_WIRELESS) _snprintf(type, size - 1, "Wi-Fi");
    else _snprintf(type, size - 1, L("Cable%s"), link & XNET_ETHERNET_LINK_100MBPS ? L(" (100 Mbps)") : link & XNET_ETHERNET_LINK_10MBPS ? L(" (10 Mbps)") : "");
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
        _snprintf(path, sizeof(path) - 1, L("%slaika_launch_sistema.txt"), where[i]);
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
        _snprintf(text, sizeof(text) - 1, L("Informe guardado en %s"), path);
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

static float s_px = 664, s_pw = 544;   // the right pane / a panel's content: from x, this wide
#define PX s_px            // the right pane's content: from x, this wide
#define PW s_pw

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
enum { IT_ROW = 0, IT_FAN, IT_ACT, IT_INFO, IT_COMM, IT_UPDATE, IT_BACKUP, IT_PARENTAL, IT_WALL, IT_DLPLUG, IT_PLUGSTATE };   // IT_DLPLUG: DashLaunch's plugins' page   // IT_PLUGSTATE: LAUNCH's plugin's state   // IT_WALL: the wallpapers' page   // IT_PARENTAL: parental control   // IT_BACKUP: the backup to USB   // IT_UPDATE: LAIKA Launch's own updater   // IT_COMM: a community panel (COMM_*)
enum { COMM_SOCIAL = 0, COMM_SUPPORT, COMM_DONATE, COMM_AVATARS };
struct SetItem { int type, id; };
// ---- Ajustes as LAIKA 64's settings (its xb_menu.cpp kodi_draw): the sections as tiles; inside one its parts on a side
// bar and their options under each part's name on the right ----
#define SECS 8
#define PARTS_MAX 6
#define PART_ITEMS 12
struct SetPart { const char *name; unsigned char icon; SetItem items[PART_ITEMS]; };
struct SetSec { const char *name; unsigned char icon; const char *desc; SetPart parts[PARTS_MAX]; };
static const SetSec s_secs[SECS] = {
    { "Apariencia", UI_ICON_INTERFACE, "El estilo de inicio, el idioma, el tama\xC3\xB1o, los colores y lo que muestra la cabecera.",
      { { "Inicio", UI_ICON_LAYOUT, { { IT_ROW, ROW_HOMESTYLE }, { IT_ROW, ROW_LANG }, { IT_ROW, ROW_UIZOOM }, { IT_ROW, ROW_UIRES }, { IT_ROW, ROW_FONT },
                                     { IT_ROW, ROW_MENUSTYLE }, { -1, 0 } } },
        { "Colores", UI_ICON_PALETTE, { { IT_ROW, ROW_BCOLOR }, { IT_ROW, ROW_PCOLOR }, { IT_ROW, ROW_POPACITY }, { IT_ROW, ROW_PROUND }, { IT_ROW, ROW_BWIDTH },
                                        { IT_ROW, ROW_BOPACITY }, { -1, 0 } } },
        { "Cabecera", UI_ICON_CLOCK, { { IT_ROW, ROW_BAND }, { IT_ROW, ROW_WEATHER }, { -1, 0 } } },
        { "Salvapantallas", UI_ICON_EYE, { { IT_ROW, ROW_SAVER }, { -1, 0 } } } } },
    { "Fondos", UI_ICON_TEXTURE, "El fondo animado con sus colores y su velocidad, tus fondos de pantalla y el fondo de cada juego.",
      { { "Fondo animado", UI_ICON_TEXTURE, { { IT_ROW, ROW_FX }, { IT_ROW, ROW_FXC1 }, { IT_ROW, ROW_FXC2 }, { IT_ROW, ROW_FXC3 }, { IT_ROW, ROW_FXSPEED }, { -1, 0 } } },
        { "Fondos de pantalla", UI_ICON_FRAME, { { IT_WALL, 0 }, { -1, 0 } } },
        { "Fondo de cada juego", UI_ICON_FRAME, { { IT_ROW, ROW_GAMEBG }, { IT_ROW, ROW_BGDIM }, { IT_ROW, ROW_BGBLUR }, { IT_ROW, ROW_KENBURNS },
                                                  { IT_ROW, ROW_BGCYCLE }, { IT_ROW, ROW_BGTRANS }, { IT_ROW, ROW_BGFALLBACK }, { IT_ROW, ROW_FXOVER },
                                                  { IT_ROW, ROW_EXTRAS }, { -1, 0 } } } } },
    { "Sonido", UI_ICON_SOUND, "La m\xC3\xBAsica de fondo (en orden o aleatoria, su pista y volumen) y los sonidos del men\xC3\xBA.",
      { { "M\xC3\xBAsica", UI_ICON_MUSIC, { { IT_ROW, ROW_MUSIC }, { IT_ROW, ROW_MUSICORDER }, { IT_ROW, ROW_TRACK }, { IT_ROW, ROW_MUSICVOL }, { IT_ROW, ROW_SKIP },
                                            { -1, 0 } } },
        { "Sonidos del men\xC3\xBA", UI_ICON_SOUND, { { IT_ROW, ROW_SFX }, { IT_ROW, ROW_SFXSTYLE }, { IT_ROW, ROW_SFXVOL }, { -1, 0 } } } } },
    { "Biblioteca", UI_ICON_LIST, "Los nombres y portadas de tus juegos, sus descripciones, el disco y las carpetas donde se buscan.",
      { { "Nombres y portadas", UI_ICON_GLOBE, { { IT_ROW, ROW_NAMELANG }, { IT_ROW, ROW_NAMESRC }, { IT_ROW, ROW_REGION }, { IT_ROW, ROW_FALLBACK }, { -1, 0 } } },
        { "Juegos", UI_ICON_LIST, { { IT_ROW, ROW_TRANSDESC }, { IT_ROW, ROW_DISC }, { IT_ACT, 7 }, { IT_ACT, 9 }, { -1, 0 } } } } },
    { "Online", UI_ICON_GLOBE, "Tu cuenta de LAIKA 64, sus perfiles en la consola y los avisos de LAIKA Online.",
      { { "Cuenta", UI_ICON_PERSON, { { IT_ACT, 13 }, { IT_ACT, 14 }, { IT_ACT, 4 }, { -1, 0 } } },
        { "Avisos", UI_ICON_CHAT, { { IT_ROW, ROW_NROOMS }, { IT_ROW, ROW_NGAMES }, { IT_ROW, ROW_NPLAYERS }, { -1, 0 } } },
        { "Avisos en juegos", UI_ICON_PLAY, { { IT_ROW, ROW_GNOTICE }, { IT_ROW, ROW_GINVITE }, { IT_ROW, ROW_GMSG }, { IT_ROW, ROW_GFRIEND }, { -1, 0 } } } } },
    { "Consola", UI_ICON_SYSTEM, "Temperaturas y ventiladores, el FTP, las actualizaciones, la copia de seguridad y el control parental.",
      { { "Temperaturas", UI_ICON_CHART, { { IT_ROW, ROW_TEMPS }, { IT_ROW, ROW_TEMPWARN }, { IT_ROW, ROW_TEMPUNIT }, { -1, 0 } } },
        { "Ventiladores", UI_ICON_SPEAKERS, { { IT_FAN, 0 }, { IT_FAN, 1 }, { IT_FAN, 2 }, { IT_FAN, 4 }, { IT_FAN, 5 }, { IT_FAN, 6 }, { -1, 0 } } },
        { "FTP", UI_ICON_GLOBE, { { IT_ROW, ROW_FTP }, { IT_ROW, ROW_FTPUSER }, { IT_ROW, ROW_FTPPASS }, { IT_ROW, ROW_FTPPORT }, { -1, 0 } } },
        { "Mantenimiento", UI_ICON_LOAD, { { IT_UPDATE, 0 }, { IT_BACKUP, 0 }, { IT_PARENTAL, 0 }, { IT_INFO, SEC_STORAGE }, { IT_INFO, SEC_NET },
                                           { IT_INFO, SEC_CONSOLE }, { IT_INFO, SEC_TIME }, { IT_INFO, SEC_REPORT }, { -1, 0 } } },
        { "Plugin de LAUNCH", UI_ICON_PLAY, { { IT_PLUGSTATE, 0 }, { IT_ROW, ROW_PGTEMPS }, { IT_ROW, ROW_PGONLINE }, { IT_ROW, ROW_PANYDASH }, { -1, 0 } } } } },
    { "Comunidad", UI_ICON_HEART, "La comunidad de LAIKA 64: Discord y Telegram, apoyar el proyecto y los avatares animados.",
      { { "LAIKA 64", UI_ICON_HEART, { { IT_COMM, COMM_SOCIAL }, { IT_COMM, COMM_SUPPORT }, { IT_COMM, COMM_DONATE }, { IT_COMM, COMM_AVATARS }, { -1, 0 } } } } },
    { "Herramientas", UI_ICON_SLIDERS, "El clima, buscar un juego, los archivos de la consola, los Title Updates, tu actividad y los plugins de DashLaunch.",
      { { "Herramientas", UI_ICON_SLIDERS, { { IT_ACT, 10 }, { IT_ACT, 5 }, { IT_ACT, 3 }, { IT_ACT, 8 }, { IT_ACT, 6 }, { IT_DLPLUG, 0 }, { -1, 0 } } } } },
};
// each section's colour (LAIKA 64's kodi_colour for the same symbols; the selection's for the others)
static D3DCOLOR sec_colour(int sec)
{
    switch (s_secs[sec].icon)
    {
    case UI_ICON_GLOBE: return D3DCOLOR_ARGB(255, 80, 210, 120);
    case UI_ICON_SOUND: return D3DCOLOR_ARGB(255, 240, 90, 140);
    case UI_ICON_SYSTEM: return D3DCOLOR_ARGB(255, 150, 175, 225);
    case UI_ICON_INTERFACE: return D3DCOLOR_ARGB(255, 190, 120, 255);
    case UI_ICON_HEART: return D3DCOLOR_ARGB(255, 255, 110, 140);
    case UI_ICON_TEXTURE: return D3DCOLOR_ARGB(255, 230, 140, 255);
    }
    return AccentColor(255);
}
#define ITEMS_MAX 32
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
    case 13: return "Mi cuenta";
    case 14: return "Perfiles de LAIKA 64";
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
    static const unsigned char icons[15] = { 0, 0, 0, UI_ICON_SAVE, UI_ICON_FRIENDS, UI_ICON_CROSSHAIR, UI_ICON_CHART, UI_ICON_RESET, UI_ICON_LOAD, UI_ICON_EYE, UI_ICON_SUN,
                                             0, 0, UI_ICON_PERSON, UI_ICON_FRIENDS };
    return code >= 0 && code <= 14 ? icons[code] : UI_ICON_INFO;
}

static SetItem s_items[ITEMS_MAX];   // inside a section: its options, part after part
static int s_itemPart[ITEMS_MAX], s_itemCount;
static float s_openAt = -10, s_lastDraw = -10, s_pageAt = -10;

static void items_build(void)
{
    int p, i;
    s_itemCount = 0;
    for (p = 0; p < PARTS_MAX && s_secs[s_group].parts[p].name; p++)
        for (i = 0; i < PART_ITEMS && s_secs[s_group].parts[p].items[i].type >= 0 && s_itemCount < ITEMS_MAX; i++)
        {
            s_itemPart[s_itemCount] = p;
            s_items[s_itemCount++] = s_secs[s_group].parts[p].items[i];
        }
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
    case IT_BACKUP: return "Copia de seguridad";
    case IT_PARENTAL: return "Control parental";
    case IT_WALL: return "Fondos de pantalla";
    case IT_DLPLUG: return "Plugins de DashLaunch";
    case IT_PLUGSTATE: return "Estado del plugin";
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
    case IT_BACKUP: return UI_ICON_SAVE;
    case IT_PARENTAL: return UI_ICON_PERSON;
    case IT_WALL: return UI_ICON_FRAME;
    case IT_DLPLUG: return UI_ICON_SLIDERS;
    case IT_PLUGSTATE: return UI_ICON_INFO;
    case IT_COMM: return it->id == COMM_SUPPORT ? UI_ICON_HEART : it->id == COMM_DONATE ? UI_ICON_TROPHY : it->id == COMM_SOCIAL ? UI_ICON_CHAT : UI_ICON_PERSON;
    }
    return UI_ICON_SLIDERS;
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
            if (v[i] > 0) _snprintf(text, sizeof(text) - 1, "%d %s", temp_shown(v[i]), g_settings.tempUnit ? L("F") : L("C"));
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
            _snprintf(text, sizeof(text) - 1, L("%s libres"), a);
            text[sizeof(text) - 1] = 0;
            UiText(UI_BOLD, 15, PX + PW - 20, y + 26, COL_TEXT, text, UI_RIGHT);
            bar(PX + 74, y + 46, PW - 94, used, used > 0.9f ? COL_RED : AccentColor(255), 10);
            FormatSize(tot - fr, a, sizeof(a));
            FormatSize(tot, b2, sizeof(b2));
            _snprintf(text, sizeof(text) - 1, L("%s usados de %s"), a, b2);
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
            if (ds.present && ds.discs > 1) _snprintf(text, sizeof(text) - 1, L("%s (disco %d de %d)"), g ? g->name : L("Disco de juego"), ds.disc, ds.discs);
            else _snprintf(text, sizeof(text) - 1, "%s", ds.present ? (g ? g->name : L("Disco de juego")) : L("Sin disco"));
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
        if (ok) _snprintf(text, sizeof(text) - 1, L("%d en l\xC3\xAD" "nea  " UI_CH_MIDDOT "  %d salas"), on->online, on->roomCount);
        else strcpy(text, "-");
        text[sizeof(text) - 1] = 0;
        kv_card(374, "LAIKA Online", text, COL_TEXT);
        if (FtpAddress()[0]) _snprintf(text, sizeof(text) - 1, L("ftp://%s:%d  (%s)"), FtpAddress(), FtpPort(), g_settings.ftpUser);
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
        _snprintf(text, sizeof(text) - 1, "%s  " UI_CH_MIDDOT "  %s", s_sys.dashLoaded ? L("Cargado") : L("No cargado"), s_sys.iniFound ? s_sys.iniPath : L("sin launch.ini"));
        text[sizeof(text) - 1] = 0;
        UiText(UI_REGULAR, 13, PX + 42, 194, COL_DIM, text, UI_LEFT);
        _snprintf(text, sizeof(text) - 1, L("Dash por defecto: %s"), s_sys.dashDefault[0] ? s_sys.dashDefault : "-");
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
            _snprintf(text, sizeof(text) - 1, L("%s  " UI_CH_MIDDOT "  plugin %d"), s_sys.pluginLoaded[i] ? L("Cargado") : L("No cargado"), i + 1);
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
        _snprintf(text, sizeof(text) - 1, L("%s %d de %s de %d"), L(days[st.wDayOfWeek % 7]), st.wDay, L(months[(st.wMonth + 11) % 12]), st.wYear);
        text[sizeof(text) - 1] = 0;
        UiText(UI_REGULAR, 18, PX, 248, COL_DIM, text, UI_LEFT);
        if (off) _snprintf(text, sizeof(text) - 1, L("Estaba mal %d d\xC3\xAD" "as: corregido con la hora del servidor"), off < 0 ? -off : off);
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
    else if (it->type == IT_PARENTAL)
    {
        _snprintf(out, size - 1, "%s", ParentalGet()->on ? L("Activado") : L("Desactivado"));
        out[size - 1] = 0;
    }
    else if (it->type == IT_PLUGSTATE) PluginStateText(out, size);
    else if (it->type == IT_DLPLUG)
    {
        int k, n = 0;
        for (k = 0; k < 5; k++) n += s_sys.plugin[k][0] != 0;
        _snprintf(out, size - 1, n == 1 ? L("1 plugin") : L("%d plugins"), n);
        out[size - 1] = 0;
    }
    else if (it->type == IT_BACKUP)
    {
        BackupInfo bi;
        char d[24];
        BackupGetInfo(&bi);
        out[0] = 0;
        if (BackupState(NULL, NULL, NULL, 0) == BK_WORKING) _snprintf(out, size - 1, "Copiando" UI_CH_ELLIPSIS);
        else if (bi.latest[0]) { bk_date(bi.latest, d, sizeof(d), 1); _snprintf(out, size - 1, "%s  " UI_CH_MIDDOT "  %s", d, BackupDrive(s_bkDrive)); }
        out[size - 1] = 0;
    }
    else if (it->type == IT_UPDATE)
    {
        char latest[32];
        const int st = UpdateCheckState(latest, sizeof(latest)), inst = UpdateInstallState(NULL, 0);
        if (inst == 2) _snprintf(out, size - 1, "Instalada: reinicia");
        else if (inst == 1) _snprintf(out, size - 1, "Actualizando" UI_CH_ELLIPSIS);
        else if (st == UPDATE_NEWER) _snprintf(out, size - 1, L("v%s disponible"), latest);
        else if (st == UPDATE_UPTODATE) _snprintf(out, size - 1, L("v%s  " UI_CH_MIDDOT "  al d\xC3\xAD" "a"), H64_VERSION_STRING);
        else if (st == UPDATE_CHECKING) _snprintf(out, size - 1, "Buscando" UI_CH_ELLIPSIS);
        else _snprintf(out, size - 1, L("v%s"), H64_VERSION_STRING);
        out[size - 1] = 0;
    }
}

// The six squares, the chosen one's list in short on the right.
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
            _snprintf(t, sizeof(t) - 1, L("%d USD"), usd[k]);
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
            _snprintf(t, sizeof(t) - 1, L("Memo obligatorio: %s"), DONATE_XRP_MEMO);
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

// ---- The backup's panel: what goes in (X / A marks), the drive (left / right), Guardar copia / Restaurar ----

// "2026-12-07_2140" -> "7 dic 2026, 21:40" (short: "7 dic")
static void bk_date(const char *name, char *out, int size, int shortForm)
{
    static const char *const months[12] = { "ene", "feb", "mar", "abr", "may", "jun", "jul", "ago", "sep", "oct", "nov", "dic" };
    int y = 0, m = 0, d = 0, hm = 0;
    if (sscanf(name, "%d-%d-%d_%d", &y, &m, &d, &hm) != 4 || m < 1 || m > 12) { strncpy(out, name, size - 1); out[size - 1] = 0; return; }
    if (shortForm) _snprintf(out, size - 1, "%d %s", d, L(months[m - 1]));
    else _snprintf(out, size - 1, "%d %s %d, %d:%02d", d, L(months[m - 1]), y, hm / 100, hm % 100);
    out[size - 1] = 0;
}

static void bk_size(ULONGLONG n, char *out, int size)
{
    if (n >= (1ull << 30)) _snprintf(out, size - 1, L("%.1f GB"), n / 1073741824.0);
    else if (n >= (1ull << 20)) _snprintf(out, size - 1, L("%.1f MB"), n / 1048576.0);
    else _snprintf(out, size - 1, L("%u KB"), (unsigned)((n + 1023) >> 10));
    out[size - 1] = 0;
}

static void bk_check(float x, float y, int on, int sel)
{
    const D3DCOLOR acc = AccentColor(255);
    if (on) UiRoundRect(x, y - 11, 22, 22, 5, acc, acc);
    else UiRoundRect(x, y - 11, 22, 22, 5, sel ? D3DCOLOR_ARGB(255, 90, 98, 120) : COL_BAR, sel ? D3DCOLOR_ARGB(255, 90, 98, 120) : COL_BAR);
    if (on) { UiLine(x + 5, y, x + 9.5f, y + 5, 3, 0xFFFFFFFF); UiLine(x + 9.5f, y + 5, x + 17, y - 5, 3, 0xFFFFFFFF); }
}

static void bk_button(float x, float y, float w, const char *text, int sel, int primary)
{
    const D3DCOLOR acc = AccentColor(255);
    const int light = primary && ((acc >> 16 & 0xFF) * 299 + (acc >> 8 & 0xFF) * 587 + (acc & 0xFF) * 114) / 1000 > 170;
    if (sel) UiRoundRect(x - 4, y - 4, w + 8, 56, 14, 0xFFFFFFFF, 0xFFFFFFFF);
    UiRoundRect(x, y, w, 48, 12, primary ? acc : COL_PANEL2, primary ? acc : COL_PANEL2);
    UiText(UI_BOLD, 17, x + w * 0.5f, y + 24, light ? D3DCOLOR_ARGB(255, 20, 22, 30) : primary ? 0xFFFFFFFF : COL_TEXT, text, UI_CENTER);
}

static void pr_toggle(float x, float y, int on)
{
    UiRoundRect(x, y - 12, 46, 24, 12, on ? AccentColor(255) : D3DCOLOR_ARGB(255, 70, 76, 96), on ? AccentColor(255) : D3DCOLOR_ARGB(255, 70, 76, 96));
    UiCircle(on ? x + 34 : x + 12, y, 9, COL_TEXT);
}

static void parental_draw(void)
{
    static const char *const names[PR_COUNT] = { "Control parental", "PIN", "Pedir el PIN para jugar", "Pedir el PIN para abrir Ajustes",
                                                 "Pedir el PIN para ver los ocultos", "Pedir el PIN para reiniciar" };
    static const char *const plays[PLAY_PIN_COUNT] = { "Ning\xC3\xBAn juego", "Juegos bloqueados", "Todos los juegos" };
    const ParentalCfg *c = ParentalGet();
    char t[96];
    int k;
    ParentalLockIcon(PX + 28, 170, 30, AccentColor(255));
    UiText(UI_BOLD, 24, PX + 72, 156, COL_TEXT, "Control parental", UI_LEFT);
    _snprintf(t, sizeof(t) - 1, ParentalLockedCount() == 1 ? L("%d juego bloqueado  " UI_CH_MIDDOT "  Detalles (Y) " UI_CH_RCHEVRON " M\xC3\xA1s") :
              L("%d juegos bloqueados  " UI_CH_MIDDOT "  Detalles (Y) " UI_CH_RCHEVRON " M\xC3\xA1s"), ParentalLockedCount());
    t[sizeof(t) - 1] = 0;
    UiText(UI_REGULAR, 14, PX + 72, 182, COL_DIM, t, UI_LEFT);
    for (k = 0; k < PR_COUNT; k++)
    {
        const float y = 236 + k * 54;
        const int sel = s_prFocus && s_prSel == k, dim = k > PR_PIN && !c->on;
        if (sel) UiRoundRect(PX - 10, y - 24, PW + 20, 48, 10, COL_PANEL2, COL_PANEL2);
        UiText(sel ? UI_BOLD : UI_REGULAR, 17, PX, y, dim ? COL_DIM : COL_TEXT, names[k], UI_LEFT);
        switch (k)
        {
        case PR_ON: pr_toggle(PX + PW - 46, y, c->on); break;
        case PR_PIN: UiText(UI_BOLD, 15, PX + PW, y, c->pin[0] ? COL_TEXT : COL_DIM, c->pin[0] ? UI_CH_BULLET UI_CH_BULLET UI_CH_BULLET UI_CH_BULLET "  cambiar" : "sin PIN", UI_RIGHT); break;
        case PR_PLAY:
            _snprintf(t, sizeof(t) - 1, UI_CH_LCHEVRON "  %s  " UI_CH_RCHEVRON, L(plays[c->play]));
            t[sizeof(t) - 1] = 0;
            UiText(UI_BOLD, 15, PX + PW, y, dim ? COL_DIM : AccentColor(255), t, UI_RIGHT);
            break;
        case PR_SETTINGS: pr_toggle(PX + PW - 46, y, c->settings); break;
        case PR_HIDDEN: pr_toggle(PX + PW - 46, y, c->hidden); break;
        case PR_EXIT: pr_toggle(PX + PW - 46, y, c->exit); break;
        }
    }
    UiText(UI_REGULAR, 13, PX, 576, COL_DIM, "\xC2\xBFOlvidaste el PIN? Borra data\\parental.txt por FTP.", UI_LEFT);
    if (!s_prFocus) UiText(UI_BOLD, 14, PX, 600, COL_DIM, "A para elegir", UI_LEFT);
}

static int parental_input(WORD b)
{
    ParentalCfg *c = ParentalGet();
    const int dir = b & XINPUT_GAMEPAD_DPAD_RIGHT ? 1 : b & XINPUT_GAMEPAD_DPAD_LEFT ? -1 : (b & XINPUT_GAMEPAD_A) ? 1 : 0;
    if (b & XINPUT_GAMEPAD_B) { s_prFocus = 0; return 0; }
    if (b & XINPUT_GAMEPAD_DPAD_DOWN) { if (s_prSel + 1 < PR_COUNT) s_prSel++; }
    if (b & XINPUT_GAMEPAD_DPAD_UP) { if (s_prSel > 0) s_prSel--; }
    if (!dir) return 0;
    switch (s_prSel)
    {
    case PR_ON:
        // on: a PIN first (made now when there is none); off: the PIN
        if (c->on) PinOpen(PA_OFF, NULL, 0);
        else if (!c->pin[0]) PinNewOpen(1);
        else { c->on = 1; ParentalSave(); Toast("Control parental activado"); }
        break;
    case PR_PIN: if (b & XINPUT_GAMEPAD_A) PinNewOpen(0); break;
    case PR_PLAY: c->play = (c->play + dir + PLAY_PIN_COUNT) % PLAY_PIN_COUNT; ParentalSave(); break;
    case PR_SETTINGS: c->settings = !c->settings; ParentalSave(); break;
    case PR_HIDDEN: c->hidden = !c->hidden; ParentalSave(); break;
    case PR_EXIT: c->exit = !c->exit; ParentalSave(); break;
    }
    return 0;
}

static void backup_draw(void)
{
    static const char *const names[BK_PARTS] = { "Ajustes y clima", "Biblioteca", "Actividad", "Portadas y fondos" };
    static const char *const subs[BK_PARTS] = { "colores, vista, ciudades, FTP", "nombres, favoritos, partidas, ocultos, carpetas", "tiempo jugado por juego", "para no volver a bajarlas" };
    BackupInfo bi;
    ULONGLONG done = 0, total = 0;
    char t[160], sz[32], why[96];
    const int st = BackupState(&done, &total, why, sizeof(why));
    int k;
    float y;
    if (!s_bkAsked) { s_bkAsked = 1; BackupMeasure(s_bkDrive); }
    if (st == BK_SAVED && s_bkAsked == 1) { s_bkAsked = 2; BackupMeasure(s_bkDrive); }   // (the new copy the latest now)
    if (st != BK_SAVED && s_bkAsked == 2) s_bkAsked = 1;
    BackupGetInfo(&bi);
    if (s_bkDrive >= bi.drives && bi.drives) s_bkDrive = 0;
    sys_icon(UI_ICON_SAVE, PX + 30, 166, 2.0f, 1);
    UiText(UI_BOLD, 24, PX + 72, 156, COL_TEXT, "Copia de seguridad", UI_LEFT);
    if (bi.latest[0]) { bk_date(bi.latest, sz, sizeof(sz), 0); _snprintf(t, sizeof(t) - 1, L("\xC3\x9Altima: %s  " UI_CH_MIDDOT "  %s"), sz, BackupDrive(s_bkDrive)); }
    else _snprintf(t, sizeof(t) - 1, bi.drives ? L("Sin copias en %s") : "Conecta una memoria USB", BackupDrive(s_bkDrive));
    t[sizeof(t) - 1] = 0;
    UiText(UI_REGULAR, 14, PX + 72, 182, COL_DIM, t, UI_LEFT);
    if (st == BK_WORKING)
    {
        const float f = total ? (float)((double)done / total) : 0.0f;
        UiText(UI_BOLD, 22, PX, 270, AccentColor(255), "Copiando" UI_CH_ELLIPSIS, UI_LEFT);
        UiRoundRect(PX, 300, PW, 10, 5, COL_BAR, COL_BAR);
        UiRoundRect(PX, 300, PW * (f > 1 ? 1 : f), 10, 5, AccentColor(255), AccentColor(255));
        bk_size(done, sz, sizeof(sz));
        UiText(UI_REGULAR, 13, PX, 330, COL_DIM, sz, UI_LEFT);
        UiText(UI_REGULAR, 13, PX, 580, COL_DIM, "No apagues la consola ni quites la memoria", UI_LEFT);
        return;
    }
    if (st == BK_RESTORED)
    {
        UiText(UI_BOLD, 22, PX, 270, COL_OK, "Copia lista para restaurar", UI_LEFT);
        UiTextWrap(UI_REGULAR, 15, PW, 4, "Se pondr\xC3\xA1 en su sitio al reiniciar LAIKA Launch.", t, sizeof(t));
        UiText(UI_REGULAR, 15, PX, 310, D3DCOLOR_ARGB(255, 205, 210, 222), t, UI_LEFT);
        UiText(UI_BOLD, 15, PX, 580, AccentColor(255), "A para reiniciar LAIKA Launch", UI_LEFT);
        return;
    }
    y = 236;
    for (k = 0; k < BK_PARTS; k++)
    {
        const int sel = s_bkFocus && s_bkSel == k;
        if (sel) UiRoundRect(PX - 10, y - 26, PW + 20, 52, 10, COL_PANEL2, COL_PANEL2);
        bk_check(PX, y, (s_bkParts >> k) & 1, sel);
        UiText(UI_BOLD, 17, PX + 36, y - 9, COL_TEXT, names[k], UI_LEFT);
        UiText(UI_REGULAR, 13, PX + 36, y + 13, COL_DIM, subs[k], UI_LEFT);
        if (bi.measured) { bk_size(bi.partBytes[k], sz, sizeof(sz)); UiText(UI_REGULAR, 14, PX + PW, y, COL_DIM, sz, UI_RIGHT); }
        y += 58;
    }
    UiText(UI_REGULAR, 14, PX, 486, COL_DIM, "Guardar en", UI_LEFT);
    {
        const int sel = s_bkFocus && s_bkSel == BKS_DRIVE;
        if (bi.drives)
        {
            bk_size(bi.freeBytes, sz, sizeof(sz));
            _snprintf(t, sizeof(t) - 1, L(UI_CH_LCHEVRON "  %s (%s libres)  " UI_CH_RCHEVRON), BackupDrive(s_bkDrive), bi.measured ? sz : UI_CH_ELLIPSIS);
        }
        else _snprintf(t, sizeof(t) - 1, "ninguna unidad");
        t[sizeof(t) - 1] = 0;
        if (sel) UiRoundRect(PX + 96, 468, 262, 36, 18, 0xFFFFFFFF, 0xFFFFFFFF);
        UiRoundRect(PX + 100, 470, 254, 32, 16, COL_PANEL2, COL_PANEL2);
        UiText(UI_BOLD, 14, PX + 227, 486, COL_TEXT, t, UI_CENTER);
    }
    if (st == BK_SAVED) UiText(UI_BOLD, 14, PX + 372, 486, COL_OK, "Copia guardada", UI_LEFT);
    else if (st == BK_FAILED) { _snprintf(t, sizeof(t) - 1, L("Error: %s"), why); t[sizeof(t) - 1] = 0; UiText(UI_BOLD, 13, PX + 372, 486, COL_RED, t, UI_LEFT); }
    bk_button(PX, 530, 260, "Guardar copia", s_bkFocus && s_bkSel == BKS_SAVE, 1);
    bk_button(PX + 284, 530, PW - 284, "Restaurar", s_bkFocus && s_bkSel == BKS_RESTORE, 0);
    if (!s_bkFocus) UiText(UI_BOLD, 14, PX, 600, COL_DIM, "A para elegir", UI_LEFT);
}

// The restore's confirmation over the whole page.
static void backup_confirm_draw(void)
{
    BackupInfo bi;
    char t[96], d[48];
    static const char *const names[3] = { "Ajustes y clima", "Biblioteca", "Actividad" };
    int k, n = 0;
    BackupGetInfo(&bi);
    UiRect(0, 0, UI_WIDTH, UI_HEIGHT, D3DCOLOR_ARGB(170, 0, 0, 0));
    UiRoundRect(340, 180, 600, 360, 20, AccentColor(255), AccentColor(255));
    UiRoundRect(342, 182, 596, 356, 19, D3DCOLOR_ARGB(255, 30, 34, 48), D3DCOLOR_ARGB(255, 30, 34, 48));
    bk_date(bi.latest, d, sizeof(d), 0);
    _snprintf(t, sizeof(t) - 1, L("Restaurar la copia del %s"), d);
    t[sizeof(t) - 1] = 0;
    UiText(UI_BOLD, 22, 640, 226, COL_TEXT, t, UI_CENTER);
    UiText(UI_REGULAR, 15, 640, 262, COL_DIM, "Se reemplaza lo de esta consola por lo de la copia.", UI_CENTER);
    UiText(UI_REGULAR, 15, 640, 286, COL_DIM, "LAIKA Launch se reiniciar\xC3\xA1.", UI_CENTER);
    for (k = 0; k < BK_PARTS; k++)
        if (bi.latestParts & (1 << k))
        {
            bk_check(420, 334 + n * 32, 1, 0);
            UiText(UI_REGULAR, 16, 454, 334 + n * 32, COL_TEXT, k < 3 ? names[k] : "Portadas y fondos", UI_LEFT);
            n++;
        }
    bk_button(400, 470, 230, "Restaurar", s_confirmSel == 0, 1);
    bk_button(650, 470, 230, "Cancelar", s_confirmSel == 1, 0);
}

// The update asked before it starts: what it does, A installs, B leaves it.
static void update_confirm_draw(void)
{
    char latest[32], t[96];
    UpdateCheckState(latest, sizeof(latest));
    UiRect(0, 0, UI_WIDTH, UI_HEIGHT, D3DCOLOR_ARGB(170, 0, 0, 0));
    UiRoundRect(340, 220, 600, 280, 20, AccentColor(255), AccentColor(255));
    UiRoundRect(342, 222, 596, 276, 19, D3DCOLOR_ARGB(255, 30, 34, 48), D3DCOLOR_ARGB(255, 30, 34, 48));
    _snprintf(t, sizeof(t) - 1, L("\xC2\xBFInstalar LAIKA Launch %s?"), latest);
    t[sizeof(t) - 1] = 0;
    UiText(UI_BOLD, 22, 640, 266, COL_TEXT, t, UI_CENTER);
    UiText(UI_REGULAR, 15, 640, 304, COL_DIM, "Se baja de GitHub y se comprueba antes de instalarse.", UI_CENTER);
    UiText(UI_REGULAR, 15, 640, 328, COL_DIM, "Al terminar te pedir\xC3\xA1 reiniciar LAIKA Launch.", UI_CENTER);
    UiText(UI_REGULAR, 15, 640, 352, COL_DIM, "La versi\xC3\xB3n actual queda guardada por si quieres volver a ella.", UI_CENTER);
    bk_button(400, 430, 230, "Instalar", s_confirmSel == 0, 1);
    bk_button(650, 430, 230, "Cancelar", s_confirmSel == 1, 0);
}

// 12: the restore staged, LAUNCH to start again (without saving over it).
static int backup_input(WORD b)
{
    BackupInfo bi;
    const int st = BackupState(NULL, NULL, NULL, 0);
    BackupGetInfo(&bi);
    if (s_bkConfirm)
    {
        if (b & (XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_DPAD_RIGHT)) s_confirmSel ^= 1;
        if (b & XINPUT_GAMEPAD_A) { s_bkConfirm = 0; if (!s_confirmSel) BackupRestoreStart(s_bkDrive); }
        if (b & XINPUT_GAMEPAD_B) s_bkConfirm = 0;
        return 0;
    }
    if (st == BK_RESTORED) { if (b & XINPUT_GAMEPAD_A) return 12; if (b & XINPUT_GAMEPAD_B) s_bkFocus = 0; return 0; }
    if (st == BK_WORKING) { if (b & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_X)) Toast("Espera a que termine"); if (b & XINPUT_GAMEPAD_B) s_bkFocus = 0; return 0; }
    if (b & XINPUT_GAMEPAD_B) { s_bkFocus = 0; return 0; }
    if (b & XINPUT_GAMEPAD_DPAD_DOWN) { if (s_bkSel == BKS_SAVE) s_bkSel = BKS_SAVE; else if (s_bkSel < BKS_SAVE) s_bkSel++; }
    if (b & XINPUT_GAMEPAD_DPAD_UP) { if (s_bkSel == BKS_RESTORE) s_bkSel = BKS_DRIVE; else if (s_bkSel > 0) s_bkSel--; }
    if (s_bkSel == BKS_SAVE && (b & XINPUT_GAMEPAD_DPAD_RIGHT)) s_bkSel = BKS_RESTORE;
    else if (s_bkSel == BKS_RESTORE && (b & XINPUT_GAMEPAD_DPAD_LEFT)) s_bkSel = BKS_SAVE;
    else if (s_bkSel == BKS_DRIVE && (b & (XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_DPAD_RIGHT)) && bi.drives > 1)
    {
        s_bkDrive = (s_bkDrive + (b & XINPUT_GAMEPAD_DPAD_RIGHT ? 1 : bi.drives - 1)) % bi.drives;
        BackupStateClear();
        BackupMeasure(s_bkDrive);
    }
    if (s_bkSel < BKS_DRIVE && (b & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_X))) s_bkParts ^= 1 << s_bkSel;
    if (!(b & XINPUT_GAMEPAD_A)) return 0;
    if (s_bkSel == BKS_SAVE)
    {
        if (!bi.drives) Toast("Conecta una memoria USB");
        else if (!s_bkParts) Toast("Marca algo para guardar");
        else BackupSaveStart(s_bkDrive, s_bkParts, s_bkFlush);
    }
    else if (s_bkSel == BKS_RESTORE)
    {
        if (!bi.latest[0]) Toast("No hay copias en esta unidad");
        else { s_bkConfirm = 1; s_confirmSel = 0; }
    }
    return 0;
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
    _snprintf(t, sizeof(t) - 1, L("Versi\xC3\xB3n instalada: %s"), H64_VERSION_STRING);
    t[sizeof(t) - 1] = 0;
    UiText(UI_REGULAR, 14, PX + 82, 202, COL_DIM, t, UI_LEFT);
    if (inst == 1)
    {
        unsigned got = 0, total = 0;
        const int phase = UpdateInstallProgress(&got, &total);
        const float f = total ? (float)got / total : 0.0f;
        _snprintf(t, sizeof(t) - 1, "%s", phase == UPDATE_PHASE_DOWNLOAD ? L("Bajando la versi\xC3\xB3n nueva" UI_CH_ELLIPSIS) : phase == UPDATE_PHASE_INSTALL ? L("Instalando" UI_CH_ELLIPSIS) : L("Preparando" UI_CH_ELLIPSIS));
        t[sizeof(t) - 1] = 0;
        UiText(UI_BOLD, 22, PX, 270, AccentColor(255), t, UI_LEFT);
        UiRoundRect(PX, 300, PW, 10, 5, COL_BAR, COL_BAR);
        UiRoundRect(PX, 300, (PW) * f, 10, 5, AccentColor(255), AccentColor(255));
        if (total) { _snprintf(t, sizeof(t) - 1, L("%u / %u KB"), got >> 10, total >> 10); t[sizeof(t) - 1] = 0; UiText(UI_REGULAR, 13, PX, 330, COL_DIM, t, UI_LEFT); }
        UiText(UI_REGULAR, 13, PX, 580, COL_DIM, "No apagues la consola", UI_LEFT);
        return;
    }
    if (inst == 2) { line = "Versi\xC3\xB3n nueva instalada"; action = "A para reiniciar LAIKA Launch"; col = COL_OK; }
    else if (inst == -1) { _snprintf(t, sizeof(t) - 1, L("No se pudo actualizar (%s)"), why); t[sizeof(t) - 1] = 0; line = t; action = "A para intentarlo de nuevo"; col = COL_RED; }
    else if (st == UPDATE_NEWER) { _snprintf(t, sizeof(t) - 1, L("Versi\xC3\xB3n %s disponible"), latest); t[sizeof(t) - 1] = 0; line = t; action = "A para actualizar"; col = AccentColor(255); }
    else if (st == UPDATE_UPTODATE) { line = "Tienes la \xC3\xBAltima versi\xC3\xB3n"; action = "A para buscar de nuevo"; col = COL_OK; }
    else if (st == UPDATE_CHECKING) { line = "Buscando en GitHub" UI_CH_ELLIPSIS; col = COL_DIM; }
    else if (st == UPDATE_FAILED) { line = "No se pudo consultar GitHub"; action = "A para intentarlo de nuevo"; col = COL_RED; }
    else { line = "Todav\xC3\xAD" "a no se ha buscado"; action = "A para buscar"; }
    UiText(UI_BOLD, 22, PX, 270, col, line, UI_LEFT);
    {
        char wrap[300];
        UiTextWrap(UI_REGULAR, 14, PW, 4, "Las versiones nuevas se bajan de GitHub y se comprueban antes de instalarse. La versi\xC3\xB3n anterior queda guardada por si quieres volver a ella.", wrap, sizeof(wrap));
        UiText(UI_REGULAR, 14, PX, 320, D3DCOLOR_ARGB(255, 205, 210, 222), wrap, UI_LEFT);
    }
    if (action[0]) UiText(UI_BOLD, 15, PX, 580, AccentColor(255), action, UI_LEFT);
}

// Inside a square: its list on the left (the advanced ones under their header when shown), the chosen one on the right.
// ---- LAIKA 64's look: the selection's pulse, glow and bar, its switches, bars and arrows ----
static float sel_pulse(void) { return 0.25f + 0.75f * (0.5f + 0.5f * sinf(UiTime() * 4.0f)); }
static D3DCOLOR sel_hi(float a) { return (AccentColor(255) & 0x00FFFFFF) | ((D3DCOLOR)(int)(a < 0 ? 0 : a > 255 ? 255 : a) << 24); }
static D3DCOLOR sel_lo(float a)
{
    const D3DCOLOR c = AccentColor(255);
    return D3DCOLOR_ARGB((int)(a < 0 ? 0 : a > 255 ? 255 : a), ((c >> 16) & 255) * 3 / 4, ((c >> 8) & 255) * 5 / 6, (c & 255) * 15 / 16);
}
static D3DCOLOR shade(D3DCOLOR c, float k, int a)
{
    int r = (int)(((c >> 16) & 255) * k), g = (int)(((c >> 8) & 255) * k), b = (int)((c & 255) * k);
    return D3DCOLOR_ARGB(a < 0 ? 0 : a > 255 ? 255 : a, r > 255 ? 255 : r, g > 255 ? 255 : g, b > 255 ? 255 : b);
}
static D3DCOLOR light(D3DCOLOR c, float t, int a)
{
    int r = (c >> 16) & 255, g = (c >> 8) & 255, b = c & 255;
    return D3DCOLOR_ARGB(a, r + (int)((255 - r) * t), g + (int)((255 - g) * t), b + (int)((255 - b) * t));
}
static void sel_glow(float x, float y, float w, float h, float r, float a)
{
    UiShadow(x - 2, y - 2, w + 4, h + 4, r + 2, 34, sel_lo(150 * a));
    UiShadow(x, y, w, h, r, 14, sel_lo(150 * a));
}
static void sel_bar(float x, float y, float w, float h)
{
    const float a = sel_pulse();
    sel_glow(x, y, w, h, 12, a);
    UiRoundRect(x, y, w, h, 12, sel_lo(60), sel_lo(38));
    UiRoundRing(x, y, w, h, 12, 2.0f, sel_hi(255 * a));
}
// a small solid triangle: dir 1 right, 3 left
static void tri(float cx, float cy, float s, int dir, D3DCOLOR c)
{
    if (dir == 1) UiStrip(cx - s * 0.4f, cy - s * 0.5f, cy + s * 0.5f, cx + s * 0.5f, cy, cy, c, c);
    else UiStrip(cx - s * 0.5f, cy, cy, cx + s * 0.4f, cy - s * 0.5f, cy + s * 0.5f, c, c);
}
static void draw_switch(float right, float cy, int on, int sel)
{
    const float w = 46, h = 24, x = right - w, y = cy - h * 0.5f, r = h * 0.5f;
    if (on) UiRoundRect(x, y, w, h, r, sel_hi(255), sel_lo(255));
    else UiRoundRect(x, y, w, h, r, D3DCOLOR_ARGB(40, 255, 255, 255), D3DCOLOR_ARGB(25, 255, 255, 255));
    UiRoundRing(x, y, w, h, r, 1.5f, on ? sel_hi(255) : D3DCOLOR_ARGB(sel ? 230 : 150, 255, 255, 255));
    UiCircle(on ? x + w - r : x + r, cy, r - 4, D3DCOLOR_ARGB(255, 255, 255, 255));
}
static void draw_bar(float right, float cy, float level, const char *text, int sel)
{
    const float bw = 150;
    float tw, bx;
    if (level < 0) level = 0;
    if (level > 1) level = 1;
    tw = UiText(sel ? UI_BOLD : UI_REGULAR, 21, right, cy, sel ? COL_TEXT : COL_DIM, text, UI_RIGHT);
    bx = right - tw - 14 - bw;
    UiRoundRect(bx, cy - 4, bw, 8, 4, D3DCOLOR_ARGB(50, 255, 255, 255), D3DCOLOR_ARGB(35, 255, 255, 255));
    UiRoundRect(bx, cy - 4, bw * level, 8, 4, sel_hi(255), sel_lo(255));
    UiCircle(bx + bw * level, cy, sel ? 8.0f : 6.0f, D3DCOLOR_ARGB(255, 255, 255, 255));
}
// "< value >": the value between two small triangles (a colour: its swatch before the value)
static void draw_arrows(float right, float cy, const char *text, int swatch, int sel)
{
    char fit[96];
    float vw;
    const D3DCOLOR tc = sel ? COL_TEXT : COL_DIM, ac = sel ? COL_TEXT : D3DCOLOR_ARGB(255, 112, 116, 132);
    tri(right - 6, cy, 9, 1, ac);
    if (swatch > 0)
    {
        int r, g, b;
        FxPaletteRgb(swatch, &r, &g, &b);
        UiCircle(right - 34, cy, 10, D3DCOLOR_ARGB(255, r, g, b));
        UiRoundRing(right - 45, cy - 11, 22, 22, 11, 1.5f, D3DCOLOR_ARGB(200, 255, 255, 255));
        vw = 22;
    }
    else
    {
        UiTextFit(sel ? UI_BOLD : UI_REGULAR, 21, 330, text, fit, sizeof(fit));
        vw = UiText(sel ? UI_BOLD : UI_REGULAR, 21, right - 22, cy, tc, fit, UI_RIGHT);
    }
    tri(right - 36 - vw, cy, 9, 3, ac);
}
static void clock_draw(void)
{
    SYSTEMTIME t;
    char buf[16];
    GetLocalTime(&t);
    _snprintf(buf, sizeof(buf) - 1, "%d:%02d", t.wHour, t.wMinute);
    buf[sizeof(buf) - 1] = 0;
    UiText(UI_REGULAR, 34, UI_WIDTH - 34, 38, UiAlpha(COL_TEXT, 0.85f), buf, UI_RIGHT);
}
static float ease_out(float t) { t = t < 0 ? 0 : t > 1 ? 1 : t; return 1 - (1 - t) * (1 - t) * (1 - t); }

// What each section holds now (under its tile and its page's name).
static void tile_sub(int sec, char *out, int size)
{
    char a[64], b[64];
    int sw;
    out[0] = 0;
    switch (sec)
    {
    case 0:
        SettingsRowValue(ROW_HOMESTYLE, a, sizeof(a), &sw);
        SettingsRowValue(ROW_LANG, b, sizeof(b), &sw);
        _snprintf(out, size - 1, L("Inicio %s  " UI_CH_MIDDOT "  %s"), a, b);
        break;
    case 1:
        if (g_settings.wallOn && UiWallpaperCount()) _snprintf(out, size - 1, "%s", L("Fondos de pantalla"));
        else { SettingsRowValue(ROW_FX, a, sizeof(a), &sw); _snprintf(out, size - 1, "%s", a); }
        break;
    case 2:
        if (g_settings.musicMode == XB_MUSIC_OFF) _snprintf(out, size - 1, "%s", L("M\xC3\xBAsica apagada"));
        else { SettingsRowValue(ROW_MUSICORDER, a, sizeof(a), &sw); _snprintf(out, size - 1, L("M\xC3\xBAsica: %s"), a); }
        break;
    case 3: SettingsRowValue(ROW_NAMELANG, a, sizeof(a), &sw); _snprintf(out, size - 1, L("Nombres: %s"), a); break;
    case 4:
    {
        AccountInfo acc;
        AccountGet(&acc);
        _snprintf(out, size - 1, "%s", acc.linked ? acc.name : L("Sin cuenta vinculada"));
        break;
    }
    case 5:
    {
        float cpu = 0, gpu = 0, mem = 0;
        if (UiTemperatures(1, &cpu, &gpu, &mem) && cpu > 0)
            _snprintf(out, size - 1, "CPU %d %s  " UI_CH_MIDDOT "  GPU %d %s", temp_shown(cpu), g_settings.tempUnit ? "F" : "C", temp_shown(gpu), g_settings.tempUnit ? "F" : "C");
        else _snprintf(out, size - 1, "%s", L("FTP, ventiladores y m\xC3\xA1s"));
        break;
    }
    case 6: _snprintf(out, size - 1, "%s", L("Discord  " UI_CH_MIDDOT "  Patreon")); break;
    default: _snprintf(out, size - 1, "%s", L("Clima  " UI_CH_MIDDOT "  Buscar  " UI_CH_MIDDOT "  Archivos")); break;
    }
    out[size - 1] = 0;
}

// ---- Fondos > Fondos de pantalla: LAIKA 64's wallpaper page (its rows on the left, the preview and the layouts on
// the right); the pictures in game:\wallpapers and its folders ----
enum { WR_PIC = 0, WR_FIT, WR_SECS, WR_TRANS, WR_ORDER, WR_DIM, WR_RESET, WR_COUNT };
static const char *const s_fitNames[UI_FIT_COUNT] = { "Llenar", "Ajustar", "Estirar", "Centrar", "Mosaico" };
static const char *const s_transNames[UI_TRANS_COUNT] = { "Fundido", "Deslizar", "Zoom", "Barrido", "Persianas", "Al azar" };
static const int s_wallSecsList[] = { 0, 10, 30, 60, 300, 600 };

static void wall_input(WORD b)
{
    Settings *s = &g_settings;
    const int dir = (b & XINPUT_GAMEPAD_DPAD_RIGHT) ? 1 : (b & XINPUT_GAMEPAD_DPAD_LEFT) ? -1 : 0, a = (b & XINPUT_GAMEPAD_A) != 0;
    int k, cur = 0;
    if (b & XINPUT_GAMEPAD_B) { s_wallPage = 0; return; }
    if ((b & XINPUT_GAMEPAD_DPAD_DOWN) && s_wallSel + 1 < WR_COUNT) s_wallSel++;
    if ((b & XINPUT_GAMEPAD_DPAD_UP) && s_wallSel > 0) s_wallSel--;
    if (!dir && !a) return;
    switch (s_wallSel)
    {
    case WR_PIC:
    {
        // no, then each picture
        const int n = UiWallpaperCount(), states = n + 1;
        int at = s->wallOn ? UiWallpaperFind(s->wallFile) + 1 : 0;
        if (s->wallOn && at <= 0) at = 1;
        at = (at + (dir ? dir : 1) + states) % states;
        s->wallOn = at > 0;
        if (at) { strncpy(s->wallFile, UiWallpaperName(at - 1), sizeof(s->wallFile) - 1); s->wallFile[sizeof(s->wallFile) - 1] = 0; }
        if (!n) Toast("Copia tus im\xC3\xA1genes en la carpeta wallpapers de LAIKA Launch");
        break;
    }
    case WR_FIT: s->wallFit = (s->wallFit + (dir ? dir : 1) + UI_FIT_COUNT) % UI_FIT_COUNT; break;
    case WR_SECS:
    {
        const int n = sizeof(s_wallSecsList) / sizeof(s_wallSecsList[0]);
        for (k = 0; k < n; k++)
            if (s_wallSecsList[k] <= s->wallSecs) cur = k;
        s->wallSecs = s_wallSecsList[(cur + (dir ? dir : 1) + n) % n];
        break;
    }
    case WR_TRANS: s->wallTrans = (s->wallTrans + (dir ? dir : 1) + UI_TRANS_COUNT) % UI_TRANS_COUNT; break;
    case WR_ORDER: s->wallShuffle = !s->wallShuffle; break;
    case WR_DIM:
        if (!dir) return;
        s->wallDim += dir * 10;
        if (s->wallDim < 0) s->wallDim = 0;
        if (s->wallDim > 80) s->wallDim = 80;
        break;
    case WR_RESET:
        if (!a) return;
        s->wallFit = UI_FIT_FILL;
        s->wallSecs = 30;
        s->wallTrans = UI_TRANS_FADE;
        s->wallShuffle = 0;
        s->wallDim = 40;
        break;
    }
    SettingsApply(s);
}

static void wall_row(float x, float w, float y, const char *label, const char *value, int sel)
{
    if (sel) sel_bar(x + 28, y, w - 56, 44);
    UiText(UI_BOLD, 20, x + 44, y + 22, sel ? COL_TEXT : COL_DIM, label, UI_LEFT);
    if (value && value[0]) draw_arrows(x + w - 44, y + 22, value, 0, sel);
}

static void wall_draw(void)
{
    const Settings *s = &g_settings;
    const float x = 24, y = 20, w = 1232, h = 680, foot = 78, lw = 600;
    const float px = x + lw + 10, pw = w - lw - 54, ph = pw * UI_HEIGHT / UI_WIDTH, py = y + 96;
    float ry = y + 96;
    char buf[160];
    int i;
    for (i = 1; i <= 12; i++)
    {
        const float f = 1.0f - i / 13.0f;
        UiRoundRing(x - i, y - i, w + i * 2, h + i * 2, 22 + i, 1.5f, sel_hi(70 * 0.6f * f * f));
    }
    UiPanel(x, y, w, h, 22);
    UiText(UI_BOLD, 30, x + 40, y + 48, COL_TEXT, "Fondos de pantalla", UI_LEFT);
    if (s->wallOn && UiWallpaperCount()) UiTextFit(UI_REGULAR, 20, 300, s->wallFile, buf, sizeof(buf));
    else _snprintf(buf, sizeof(buf) - 1, "%s", L("No"));
    buf[sizeof(buf) - 1] = 0;
    wall_row(x, lw, ry, L("Fondo de pantalla"), buf, s_wallSel == WR_PIC);
    ry += 50;
    wall_row(x, lw, ry, L("Ajuste"), L(s_fitNames[s->wallFit]), s_wallSel == WR_FIT);
    ry += 50;
    if (s->wallSecs <= 0) _snprintf(buf, sizeof(buf) - 1, "%s", L("Nunca"));
    else if (s->wallSecs < 60) _snprintf(buf, sizeof(buf) - 1, "%d s", s->wallSecs);
    else _snprintf(buf, sizeof(buf) - 1, "%d min", s->wallSecs / 60);
    buf[sizeof(buf) - 1] = 0;
    wall_row(x, lw, ry, L("Cambiar cada"), buf, s_wallSel == WR_SECS);
    ry += 50;
    wall_row(x, lw, ry, L("Transici\xC3\xB3n"), L(s_transNames[s->wallTrans]), s_wallSel == WR_TRANS);
    ry += 50;
    wall_row(x, lw, ry, L("Orden"), s->wallShuffle ? L("Aleatorio") : L("Por nombre"), s_wallSel == WR_ORDER);
    ry += 50;
    if (s_wallSel == WR_DIM) sel_bar(x + 28, ry, lw - 56, 44);
    UiText(UI_BOLD, 20, x + 44, ry + 22, s_wallSel == WR_DIM ? COL_TEXT : COL_DIM, "Oscurecer", UI_LEFT);
    _snprintf(buf, sizeof(buf) - 1, "%d %%", s->wallDim);
    buf[sizeof(buf) - 1] = 0;
    draw_bar(x + lw - 44, ry + 22, s->wallDim / 80.0f, buf, s_wallSel == WR_DIM);
    ry += 76;
    {
        const float bw = UiTextWidth(UI_BOLD, 20, L("Restablecer")) + 60, bx = x + (lw - bw) * 0.5f;
        if (s_wallSel == WR_RESET) sel_bar(bx, ry, bw, 40);
        else UiRoundRing(bx, ry, bw, 40, 12, 1.0f, D3DCOLOR_ARGB(26, 255, 255, 255));
        UiText(UI_BOLD, 20, x + lw * 0.5f, ry + 20, s_wallSel == WR_RESET ? COL_TEXT : COL_DIM, "Restablecer", UI_CENTER);
    }
    // the preview and the layouts
    UiRect(x + lw - 8, y + 90, 1, h - foot - 110, D3DCOLOR_ARGB(26, 255, 255, 255));
    UiText(UI_BOLD, 20, px, py - 22, COL_DIM, "Vista previa", UI_LEFT);
    UiRoundRect(px, py, pw, ph, 8, D3DCOLOR_ARGB(255, 16, 17, 23), D3DCOLOR_ARGB(255, 10, 11, 15));
    if (!s->wallOn || !UiWallpaperPreview(px, py, pw, ph))
    {
        char wrap[400];
        const char *say = UiWallpaperCount() ? L("Elige una imagen en Fondo de pantalla para verla aqu\xC3\xAD y detr\xC3\xA1s de los men\xC3\xBAs.")
                                             : L("Copia tus im\xC3\xA1genes (JPG, PNG o BMP) en la carpeta wallpapers de LAIKA Launch, por FTP o con Archivos.");
        const int lines = UiTextWrap(UI_REGULAR, 19, pw - 60, 3, say, wrap, sizeof(wrap));
        UiText(UI_REGULAR, 19, px + pw * 0.5f, py + ph * 0.5f - (lines - 1) * 12, COL_DIM, wrap, UI_CENTER);
    }
    UiRoundRing(px, py, pw, ph, 8, 1.0f, D3DCOLOR_ARGB(26, 255, 255, 255));
    {
        const float tw = (pw - 4 * 14) / 5, th = tw * UI_HEIGHT / UI_WIDTH, ty = py + ph + 26;
        for (i = 0; i < UI_FIT_COUNT; i++)
        {
            const float tx = px + i * (tw + 14);
            UiRoundRect(tx, ty, tw, th, 6, D3DCOLOR_ARGB(255, 20, 22, 30), D3DCOLOR_ARGB(255, 14, 15, 21));
            if (!UiWallpaperThumb(tx, ty, tw, th, i)) UiRect(tx + tw * 0.2f, ty + th * 0.2f, tw * 0.6f, th * 0.6f, D3DCOLOR_ARGB(150, 120, 130, 160));
            if (i == s->wallFit)
            {
                if (s_wallSel == WR_FIT) { sel_glow(tx - 3, ty - 3, tw + 6, th + 6, 8, sel_pulse()); UiRoundRing(tx - 3, ty - 3, tw + 6, th + 6, 8, 2.5f, sel_hi(255)); }
                else UiRoundRing(tx - 3, ty - 3, tw + 6, th + 6, 8, 2.0f, COL_TEXT);
            }
            else UiRoundRing(tx, ty, tw, th, 6, 1.0f, D3DCOLOR_ARGB(26, 255, 255, 255));
            UiText(i == s->wallFit ? UI_BOLD : UI_REGULAR, 16, tx + tw * 0.5f, ty + th + 18, i == s->wallFit ? COL_TEXT : COL_DIM, s_fitNames[i], UI_CENTER);
        }
    }
    DrawFooter("A:Elegir|DPAD:Cambiar|B:Volver", NULL);
}

// ---- Input ----
static int is_panel(const SetItem *it)
{
    return it->type == IT_INFO || it->type == IT_COMM || it->type == IT_UPDATE || it->type == IT_BACKUP || it->type == IT_PARENTAL ||
           it->type == IT_DLPLUG;
}

static int update_action(void)
{
    char latest[32];
    const int st = UpdateCheckState(latest, sizeof(latest)), inst = UpdateInstallState(NULL, 0);
    if (inst == 2) return 11;
    if (inst != 1)
    {
        if (st == UPDATE_NEWER) { s_upConfirm = 1; s_confirmSel = 0; }
        else if (st != UPDATE_CHECKING) UpdateCheckStart(H64_VERSION_STRING);
    }
    return 0;
}

int SystemScreenInput(WORD b)
{
    if (SettingsKeyboardBusy()) return 0;
    if (s_wallPage) { wall_input(b); return 0; }
    if (!s_focus)
    {
        // the tiles: four by two, the updates card under them
        if (b & XINPUT_GAMEPAD_X) write_report();
        if (b & XINPUT_GAMEPAD_B) return 1;
        if (s_tile < SECS)
        {
            if ((b & XINPUT_GAMEPAD_DPAD_RIGHT) && s_tile % 4 < 3) s_tile++;
            if ((b & XINPUT_GAMEPAD_DPAD_LEFT) && s_tile % 4 > 0) s_tile--;
            if (b & XINPUT_GAMEPAD_DPAD_DOWN) s_tile = s_tile < 4 ? s_tile + 4 : SECS;
            if ((b & XINPUT_GAMEPAD_DPAD_UP) && s_tile >= 4) s_tile -= 4;
        }
        else if (b & XINPUT_GAMEPAD_DPAD_UP) s_tile = s_group >= 4 ? s_group : 4;
        if (b & XINPUT_GAMEPAD_A)
        {
            if (s_tile >= SECS)
            {
                // the updates card opens the updater's panel (Consola > Mantenimiento), where it asks and shows its progress
                int sec, k;
                for (sec = 0; sec < SECS; sec++)
                {
                    s_group = sec;
                    items_build();
                    for (k = 0; k < s_itemCount && s_items[k].type != IT_UPDATE; k++) {}
                    if (k < s_itemCount) break;
                }
                if (sec == SECS) return 0;
                s_focus = 1;
                s_rowSel = k;
                s_detail = 1;
                s_pageAt = UiTime();
                return update_action();
            }
            s_group = s_tile;
            s_focus = 1;
            s_rowSel = 0;
            s_detail = 0;
            s_pageAt = UiTime();
            items_build();
        }
        return 0;
    }
    items_build();
    if (s_prWant && !PinActive()) { s_prWant = 0; if (ParentalPanelTake()) { s_prFocus = 1; s_prSel = 0; s_detail = 1; } }
    if (s_prFocus)
    {
        if (s_rowSel < s_itemCount && s_items[s_rowSel].type == IT_PARENTAL)
        {
            const int r = parental_input(b);
            if (!s_prFocus) s_detail = 0;
            return r;
        }
        s_prFocus = 0;
    }
    if (s_dpFocus)
    {
        if (s_rowSel < s_itemCount && s_items[s_rowSel].type == IT_DLPLUG && DlPlugInput(b)) return 0;
        s_dpFocus = 0;
        s_detail = 0;
        {
            // (launch.ini may have changed: its facts read again)
            int k;
            memset(s_sys.plugin, 0, sizeof(s_sys.plugin));
            memset(s_sys.pluginLoaded, 0, sizeof(s_sys.pluginLoaded));
            read_dashlaunch();
            for (k = 0; k < 5; k++)
                if (s_sys.plugin[k][0]) s_sys.pluginLoaded[k] = module_loaded(file_part(s_sys.plugin[k]));
        }
        return 0;
    }
    if (s_bkFocus || s_bkConfirm)
    {
        if (s_rowSel < s_itemCount && s_items[s_rowSel].type == IT_BACKUP)
        {
            const int r = backup_input(b);
            if (!s_bkFocus && !s_bkConfirm) s_detail = 0;
            return r;
        }
        s_bkFocus = s_bkConfirm = 0;
    }
    if (s_detail && s_rowSel < s_itemCount)
    {
        // a panel open: B closes it; A what it does (a fact's page, an update), the donation's ways with left and right
        const SetItem *it = &s_items[s_rowSel];
        if (s_upConfirm)
        {
            char latest[32];
            if (b & (XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_DPAD_RIGHT)) s_confirmSel ^= 1;
            if (b & XINPUT_GAMEPAD_A) { s_upConfirm = 0; if (!s_confirmSel && UpdateCheckState(latest, sizeof(latest)) == UPDATE_NEWER) UpdateInstallStart(latest); }
            if (b & XINPUT_GAMEPAD_B) s_upConfirm = 0;
            return 0;
        }
        if (b & XINPUT_GAMEPAD_B) { s_detail = 0; return 0; }
        if (it->type == IT_COMM && it->id == COMM_DONATE && (b & (XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_DPAD_RIGHT)))
            s_coin = (s_coin + ((b & XINPUT_GAMEPAD_DPAD_RIGHT) ? 1 : 5)) % 6;
        if (b & XINPUT_GAMEPAD_A)
        {
            if (it->type == IT_INFO) return section_action(it->id);
            if (it->type == IT_UPDATE) return update_action();
        }
        return 0;
    }
    if (b & XINPUT_GAMEPAD_B) { s_focus = 0; s_tile = s_group; s_openAt = UiTime(); return 0; }
    if (b & (XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_RIGHT_SHOULDER))
    {
        s_group = (s_group + ((b & XINPUT_GAMEPAD_RIGHT_SHOULDER) ? 1 : SECS - 1)) % SECS;
        s_rowSel = 0;
        s_pageAt = UiTime();
        items_build();
        return 0;
    }
    if ((b & XINPUT_GAMEPAD_DPAD_DOWN) && s_rowSel + 1 < s_itemCount) s_rowSel++;
    if ((b & XINPUT_GAMEPAD_DPAD_UP) && s_rowSel > 0) s_rowSel--;
    if (s_rowSel < s_itemCount)
    {
        const SetItem *it = &s_items[s_rowSel];
        const int dir = b & XINPUT_GAMEPAD_DPAD_RIGHT ? 1 : b & XINPUT_GAMEPAD_DPAD_LEFT ? -1 : (b & XINPUT_GAMEPAD_A) ? 1 : 0;
        if (it->type == IT_ROW && it->id == ROW_FTPPORT && (b & XINPUT_GAMEPAD_A)) SettingsRowChange(it->id, 2);
        else if (it->type == IT_ROW && dir) SettingsRowChange(it->id, dir);
        else if (it->type == IT_FAN && dir) FanRowChange(it->id, dir);
        else if (b & XINPUT_GAMEPAD_A)
        {
            if (it->type == IT_ACT)
            {
                if (it->id == 13 || it->id == 14) { OnlineOpenAccount(it->id == 14); return 4; }
                return it->id;
            }
            if (it->type == IT_WALL) { s_wallPage = 1; s_wallSel = 0; UiWallpaperRescan(); return 0; }
            if (it->type == IT_PLUGSTATE) { PluginRetry(); return 0; }
            if (it->type == IT_DLPLUG) { DlPlugOpen(); s_dpFocus = 1; s_detail = 1; return 0; }
            if (is_panel(it)) s_detail = 1;
            if (it->type == IT_PARENTAL)
            {
                // on and Ajustes not behind the PIN: the PIN to come in
                const ParentalCfg *c = ParentalGet();
                if (c->on && !c->settings) { s_prWant = 1; s_detail = 0; PinOpen(PA_PANEL, NULL, 0); }
                else { s_prFocus = 1; s_prSel = 0; }
            }
            else if (it->type == IT_BACKUP)
            {
                if (BackupState(NULL, NULL, NULL, 0) == BK_RESTORED) return 12;
                s_bkFocus = 1;
                s_bkSel = BKS_SAVE;
                BackupMeasure(s_bkDrive);
            }
        }
    }
    if (b & XINPUT_GAMEPAD_X) write_report();
    return 0;
}

// ---- Drawing ----
static void draw_tiles(void)
{
    const int cols = 4;
    const float gap = 8, th = 160, y0 = 130, tw = 232;
    float ly, t;
    char sub[96], fit[96];
    int i;
    if (UiTime() - s_lastDraw > 0.25f) s_openAt = UiTime();   // shown again after a while: it opens
    s_lastDraw = UiTime();
    t = UiTime() - s_openAt;
    {
        const float e = ease_out(t / 0.38f);
        DrawBrand((UI_WIDTH - 320) * 0.5f, 30 - (1 - e) * 24, 320, 80);
    }
    clock_draw();
    for (i = 0; i < SECS; i++)
    {
        const float x = (UI_WIDTH - (cols * tw + (cols - 1) * gap)) * 0.5f + (i % cols) * (tw + gap), e = ease_out((t - 0.08f - 0.055f * i) / 0.38f);
        float y = y0 + (i / cols) * (th + gap);
        if (e <= 0) continue;
        y += (1 - e) * 40;
        UiSetScale(x + tw * 0.5f, y + th * 0.5f, 0.82f + 0.18f * e);
        UiPanel(x, y, tw, th, 12);
        UiSetScale(0, 0, 1);
    }
    if (s_tile < SECS)
    {
        // the chosen tile: the selection's colour, its section's own moving background inside, darker under its name
        const float e = ease_out((t - 0.08f - 0.055f * s_tile) / 0.38f), r = UiPanelRadius(12), p = sel_pulse();
        float x = (UI_WIDTH - (cols * tw + (cols - 1) * gap)) * 0.5f + (s_tile % cols) * (tw + gap) - 6, y = y0 + (s_tile / cols) * (th + gap) - 6;
        float w = tw + 12, h = th + 12;
        GlideRect(0x96, &x, &y, &w, &h);
        y += (1 - e) * 40;
        if (e > 0)
        {
            sel_glow(x - 4, y - 4, w + 8, h + 8, 16, p * e);
            UiRoundRect(x, y, w, h, r, sel_hi((200 + 40 * p) * e), sel_lo((200 + 40 * p) * e));
            if (e >= 1) LLTileFx(s_secs[s_tile].icon, x, y, w, h, sel_hi(255), UiTime());
            UiRoundRect(x, y + h - 56, w, 56, r, D3DCOLOR_ARGB(0, 8, 10, 20), D3DCOLOR_ARGB((int)(150 * e), 8, 10, 20));
            UiRoundRing(x, y, w, h, r, 2.0f, light(sel_hi(255), 0.45f, (int)(255 * e)));
        }
    }
    for (i = 0; i < SECS; i++)
    {
        const int sel = i == s_tile;
        const float e = ease_out((t - 0.08f - 0.055f * i) / 0.38f);
        float x = (UI_WIDTH - (cols * tw + (cols - 1) * gap)) * 0.5f + (i % cols) * (tw + gap), y = y0 + (i / cols) * (th + gap), w = tw, h = th, cx, iy, beat;
        const D3DCOLOR tc = sec_colour(i), col = UiAlpha(sel ? COL_TEXT : UiAlpha(COL_TEXT, 0.8f), e);
        if (e <= 0) continue;
        if (sel) { x -= 6; y -= 6; w += 12; h += 12; }
        y += (1 - e) * 40;
        cx = x + w * 0.5f;
        iy = y + h * 0.38f;
        beat = sel ? 1.0f + 0.1f * sinf(UiTime() * 4.5f) : 1.0f;
        UiCircle(cx, iy, 34 * beat * (0.82f + 0.18f * e), sel ? D3DCOLOR_ARGB((int)(150 * e), 10, 12, 24) : D3DCOLOR_ARGB((int)(22 * e), 255, 255, 255));
        if (!sel) UiRoundRect(x + 18, y + h - 3, w - 36, 2, 1, shade(tc, 1, (int)(110 * e)), shade(tc, 1, (int)(110 * e)));
        UiSetScale(cx, iy, 2.6f * beat * (0.82f + 0.18f * e));
        LLIcon(s_secs[i].icon, cx, iy, sel ? light(LLIconColour(s_secs[i].icon, tc), 0.45f, (int)(255 * e)) : LLIconColour(s_secs[i].icon, col));
        UiSetScale(0, 0, 1);
        UiText(sel ? UI_BOLD : UI_REGULAR, 20, cx, y + h - 40, col, s_secs[i].name, UI_CENTER);
        tile_sub(i, sub, sizeof(sub));
        UiTextFit(UI_REGULAR, 14, w - 24, sub, fit, sizeof(fit));
        if (i == 4 && fit[0])
        {
            AccountInfo acc;
            AccountGet(&acc);
            if (acc.linked) UiCircle(cx - UiTextWidth(UI_REGULAR, 14, fit) * 0.5f - 9, y + h - 17, 4, UiAlpha(D3DCOLOR_ARGB(255, 80, 210, 120), e));
        }
        UiText(UI_REGULAR, 14, cx, y + h - 17, UiAlpha(sel ? D3DCOLOR_ARGB(255, 235, 235, 245) : D3DCOLOR_ARGB(255, 112, 116, 132), e), fit, UI_CENTER);
    }
    // under the tiles: LAIKA Launch's updates (as LAIKA 64's card), then what the chosen tile holds
    ly = y0 + 2 * th + gap + 40;
    {
        char latest[32], text[96];
        const int st = UpdateCheckState(latest, sizeof(latest)), inst = UpdateInstallState(NULL, 0), fresh = st == UPDATE_NEWER, sel = s_tile >= SECS;
        const D3DCOLOR uc = fresh ? D3DCOLOR_ARGB(255, 240, 190, 70) : D3DCOLOR_ARGB(255, 80, 210, 120);
        const float cw = 620, cx0 = (UI_WIDTH - cw) * 0.5f;
        if (sel) UiShadow(cx0 - 4, ly - 4, cw + 8, 70, 20, 18, shade(uc, 1, 110));
        UiRoundRect(cx0, ly, cw, 62, 16, shade(uc, 1, sel ? 60 : 26), shade(uc, 1, sel ? 40 : 18));
        UiRoundRing(cx0, ly, cw, 62, 16, sel ? 2.0f : 1.0f, shade(uc, 1, sel ? 255 : 110));
        UiCircle(cx0 + 34, ly + 31, 18, shade(uc, 1, 60));
        if (fresh) { tri(cx0 + 34, ly + 31, 12, 1, uc); }
        else { UiLine(cx0 + 26, ly + 31, cx0 + 32, ly + 38, 3, uc); UiLine(cx0 + 32, ly + 38, cx0 + 43, ly + 24, 3, uc); }
        if (inst == 1) _snprintf(text, sizeof(text) - 1, "%s", L("Actualizando LAIKA Launch" UI_CH_ELLIPSIS));
        else if (inst == 2) _snprintf(text, sizeof(text) - 1, "%s", L("Versi\xC3\xB3n nueva instalada"));
        else if (fresh) _snprintf(text, sizeof(text) - 1, L("LAIKA Launch %s disponible"), latest);
        else if (st == UPDATE_CHECKING) _snprintf(text, sizeof(text) - 1, "%s", L("Buscando actualizaciones" UI_CH_ELLIPSIS));
        else _snprintf(text, sizeof(text) - 1, "%s", L("LAIKA Launch est\xC3\xA1 al d\xC3\xAD" "a"));
        text[sizeof(text) - 1] = 0;
        UiText(UI_BOLD, 18, cx0 + 66, ly + 21, COL_TEXT, text, UI_LEFT);
        UiText(UI_REGULAR, 14, cx0 + 66, ly + 43, COL_DIM, "LAIKA Launch v" H64_VERSION_STRING, UI_LEFT);
        UiRoundRect(cx0 + cw - 196, ly + 17, 180, 28, 14, D3DCOLOR_ARGB(sel ? 50 : 18, 255, 255, 255), D3DCOLOR_ARGB(sel ? 50 : 18, 255, 255, 255));
        UiText(UI_BOLD, 14, cx0 + cw - 106, ly + 31, sel ? COL_TEXT : COL_DIM, inst == 2 ? "Reiniciar" : inst == 1 ? "Ver progreso" : fresh ? "Instalar" : "Buscar de nuevo", UI_CENTER);
    }
    if (s_tile < SECS)
    {
        char wrap[300];
        UiTextWrap(UI_REGULAR, 19, UI_WIDTH - 320, 2, L(s_secs[s_tile].desc), wrap, sizeof(wrap));
        UiText(UI_REGULAR, 19, UI_WIDTH * 0.5f, ly + 92, sel_hi(255), wrap, UI_CENTER);
    }
    DrawFooter("A:Elegir|X:Informe a USB|B:Volver", NULL);
}

static const char *item_help(const SetItem *it)
{
    switch (it->type)
    {
    case IT_ROW: return SettingsRowHelp(it->id);
    case IT_FAN: return FanRowHelp(it->id);
    case IT_ACT:
        if (it->id == 13) return "Tu cuenta de LAIKA 64 en LAUNCH: vincularla, tus n\xC3\xBAmeros de LAIKA Online o desvincularla.";
        if (it->id == 14) return "Las copias de LAIKA 64 de la consola y sus perfiles: usar uno aqu\xC3\xAD, copiarlo o crear uno nuevo.";
        return act_desc(it->id);
    case IT_WALL: return "Tus im\xC3\xA1genes de la carpeta wallpapers detr\xC3\xA1s de los men\xC3\xBAs, como en LAIKA 64 (A para elegir).";
    case IT_UPDATE: return "Busca la \xC3\xBAltima versi\xC3\xB3n de LAIKA Launch y la instala (A para abrir).";
    case IT_BACKUP: return "Guarda en un USB tus ajustes, tu biblioteca y tus datos, o los restaura (A para abrir).";
    case IT_PARENTAL: return "Un PIN para jugar a ciertos juegos o para entrar en Ajustes (A para abrir).";
    case IT_DLPLUG: return "Los plugins que DashLaunch carga al encender (launch.ini): a\xC3\xB1" "adir, quitar, desactivar u ordenar (A para abrir).";
    case IT_PLUGSTATE: return "Si el plugin de LAUNCH est\xC3\xA1 cargado. Si se apart\xC3\xB3 tras un fallo, A lo vuelve a poner.";
    case IT_COMM: return "La comunidad de LAIKA 64 y c\xC3\xB3mo apoyarla (A para abrir).";
    case IT_INFO:
        switch (it->id)
        {
        case SEC_STORAGE: return "El espacio de cada unidad de la consola (A para abrir).";
        case SEC_NET: return "La conexi\xC3\xB3n de la consola: su IP, el tipo y la MAC (A para abrir).";
        case SEC_CONSOLE: return "La placa, el kernel, la regi\xC3\xB3n y DashLaunch (A para abrir).";
        case SEC_TIME: return "La fecha, la hora y cu\xC3\xA1nto lleva encendida la consola (A para abrir).";
        case SEC_PLUGINS: return "DashLaunch y los plugins que tiene cargados (A para abrir).";
        case SEC_REPORT: return "Guarda en un USB un informe con todo esto, para pedir ayuda (A para abrir).";
        }
    }
    return "";
}

static void draw_page(void)
{
    const float sw = 320, rx = sw + 20, rw = UI_WIDTH - rx - 20, ry0 = 76, rowH = 44, descY = 560;
    const D3DCOLOR sc = sec_colour(s_group);
    const SetSec *sec = &s_secs[s_group];
    const float pt = UiTime() - s_pageAt, eSide = ease_out(pt / 0.3f), eRows = ease_out((pt - 0.05f) / 0.34f);
    char sub[96], fit[160], value[160];
    int part, i, nparts;
    items_build();
    if (s_rowSel >= s_itemCount) s_rowSel = s_itemCount ? s_itemCount - 1 : 0;
    part = s_itemCount ? s_itemPart[s_rowSel] : 0;
    for (nparts = 0; nparts < PARTS_MAX && sec->parts[nparts].name; nparts++) {}
    // the side bar: the logo, the section's card, its parts
    UiSetShift(-60 * (1 - eSide), 0, eSide);
    UiPanel(-30, -30, sw + 30, UI_HEIGHT + 60, 0);
    DrawBrand(30, 18, sw - 60, 64);
    UiShadow(22, 96, sw - 44, 88, 18, 20, shade(sc, 1, 50));
    UiRoundRect(22, 96, sw - 44, 88, 18, shade(sc, 0.5f, 130), shade(sc, 0.3f, 110));
    UiRoundRing(22, 96, sw - 44, 88, 18, 1.0f, light(sc, 0.4f, 90));
    UiCircle(64, 140, 26, shade(sc, 1, 70));
    UiSetScale(64, 140, 1.4f);
    LLIcon(sec->icon, 64, 140, LLIconColour(sec->icon, light(sc, 0.55f, 255)));
    UiSetScale(0, 0, 1);
    UiText(UI_BOLD, 24, 104, 128, COL_TEXT, sec->name, UI_LEFT);
    tile_sub(s_group, sub, sizeof(sub));
    UiTextFit(UI_REGULAR, 14, sw - 150, sub, fit, sizeof(fit));
    UiText(UI_REGULAR, 14, 104, 154, COL_DIM, fit, UI_LEFT);
    for (i = 0; i < nparts; i++)
    {
        const float y = 204 + i * 64, cy = y + 28;
        const int here = i == part;
        int n = 0, k;
        char t[32];
        {
            const float ei = ease_out((pt - 0.06f - 0.045f * i) / 0.28f);
            UiSetShift(-40 * (1 - ei), 0, ei);
        }
        for (k = 0; k < s_itemCount; k++) n += s_itemPart[k] == i;
        if (here) UiRoundRect(14, y, sw - 28, 56, 14, sel_lo(170), sel_lo(120));
        if (here) UiCircle(44, cy, 16, D3DCOLOR_ARGB(140, 10, 12, 24));
        LLIcon(sec->parts[i].icon, 44, cy, here ? light(LLIconColour(sec->parts[i].icon, sc), 0.35f, 255) : LLIconColour(sec->parts[i].icon, COL_DIM));
        UiText(here ? UI_BOLD : UI_REGULAR, 20, 72, cy - 9, here ? COL_TEXT : COL_DIM, sec->parts[i].name, UI_LEFT);
        _snprintf(t, sizeof(t) - 1, n == 1 ? L("1 opci\xC3\xB3n") : L("%d opciones"), n);
        t[sizeof(t) - 1] = 0;
        UiText(UI_REGULAR, 13, 72, cy + 13, here ? UiAlpha(COL_TEXT, 0.8f) : D3DCOLOR_ARGB(255, 112, 116, 132), t, UI_LEFT);
    }
    UiSetShift(0, 0, 1);
    clock_draw();
    UiSetShift(0, 36 * (1 - eRows), eRows);
    UiPanel(rx, ry0 - 16, rw, descY - ry0 + 104, 16);
    if (s_detail && s_rowSel < s_itemCount)
    {
        // the chosen option's own panel, over the options
        const SetItem *it = &s_items[s_rowSel];
        s_px = rx + 44;
        s_pw = rw - 88;
        if (it->type == IT_INFO) draw_section_details(it->id);
        else if (it->type == IT_COMM) comm_draw(it->id);
        else if (it->type == IT_UPDATE) update_draw();
        else if (it->type == IT_BACKUP) backup_draw();
        else if (it->type == IT_PARENTAL) parental_draw();
        else if (it->type == IT_DLPLUG) DlPlugDraw(PX, PW, s_dpFocus);
        s_px = 664;
        s_pw = 544;
        UiSetShift(0, 0, 1);
        if (s_bkConfirm) { backup_confirm_draw(); DrawFooter("A:Elegir|B:Cancelar", NULL); return; }
        if (s_upConfirm) { update_confirm_draw(); DrawFooter("A:Elegir|B:Cancelar", NULL); return; }
        if (s_bkFocus) { DrawFooter("A:Elegir|X:Marcar|DPAD:Mover / unidad|B:Volver", NULL); return; }
        if (s_prFocus) { DrawFooter("A:Cambiar|DPAD:Elegir y cambiar|B:Volver", NULL); return; }
        if (s_dpFocus) { DrawFooter(DlPlugFooter(), NULL); return; }
        DrawFooter(it->type == IT_INFO || it->type == IT_UPDATE ? "A:Abrir|B:Volver" : "B:Volver", NULL);
        return;
    }
    {
        // every part under its name, scrolled to keep the chosen option (and its part's name) in view
        int line[ITEMS_MAX * 2], lines = 0, selLine = 0, first = 0, k;
        float y = ry0, hgt = 0;
        const float avail = descY - ry0 - 6;
        for (i = 0; i < s_itemCount; i++)
        {
            if (nparts > 1 && (i == 0 || s_itemPart[i] != s_itemPart[i - 1])) line[lines++] = -1 - s_itemPart[i];
            if (i == s_rowSel) selLine = lines;
            line[lines++] = i;
        }
        for (k = selLine; k >= 0; k--)
        {
            hgt += line[k] < 0 ? 34.0f : rowH;
            if (hgt > avail) { first = k + 1; break; }
        }
        if (first > 0 && first <= selLine && line[first - 1] < 0) first--;
        for (k = first; k < lines && y < ry0 + avail; k++)
        {
            {
                const float ek = ease_out((pt - 0.1f - 0.03f * (k - first)) / 0.3f);
                UiSetShift(30 * (1 - ek), 36 * (1 - eRows), eRows * ek);
            }
            if (line[k] < 0)
            {
                UiText(UI_BOLD, 16, rx + rw * 0.5f, y + 18, D3DCOLOR_ARGB(255, 112, 116, 132), sec->parts[-1 - line[k]].name, UI_CENTER);
                UiRect(rx + 20, y + 33, rw - 40, 1, D3DCOLOR_ARGB(20, 255, 255, 255));
                y += 34;
                continue;
            }
            {
                const SetItem *it = &s_items[line[k]];
                const int sel = line[k] == s_rowSel;
                const float cy = y + rowH * 0.5f, beat = sel ? 1.0f + 0.1f * sinf(UiTime() * 4.5f) : 1.0f;
                const unsigned char icon = item_icon(it);
                int swatch = -1, sw2;
                float level, barF = -1;
                if (sel) sel_bar(rx + 12, y + 2, rw - 24, rowH - 4);
                UiCircle(rx + 42, cy, 15 * beat, sel ? D3DCOLOR_ARGB(150, 10, 12, 24) : D3DCOLOR_ARGB(20, 255, 255, 255));
                UiSetScale(rx + 42, cy, beat);
                LLIcon(icon, rx + 42, cy, sel ? light(LLIconColour(icon, sc), 0.35f, 255) : LLIconColour(icon, COL_DIM));
                UiSetScale(0, 0, 1);
                UiTextFit(sel ? UI_BOLD : UI_REGULAR, 21, rw - 470, item_name(it), fit, sizeof(fit));
                UiText(sel ? UI_BOLD : UI_REGULAR, 21, rx + 70, cy, sel ? COL_TEXT : COL_DIM, fit, UI_LEFT);
                value[0] = 0;
                if (it->type == IT_ROW)
                {
                    SettingsRowValue(it->id, value, sizeof(value), &swatch);
                    if ((sw2 = SettingsRowSwitch(it->id)) >= 0) draw_switch(rx + rw - 30, cy, sw2, sel);
                    else if (SettingsRowBar(it->id, &level)) draw_bar(rx + rw - 30, cy, level, value, sel);
                    else draw_arrows(rx + rw - 30, cy, value, swatch, sel);
                }
                else if (it->type == IT_FAN)
                {
                    FanRowValue(it->id, value, sizeof(value), &barF);
                    if (barF >= 0) draw_bar(rx + rw - 30, cy, barF, value, sel);
                    else draw_arrows(rx + rw - 30, cy, value, 0, sel);
                }
                else tri(rx + rw - 36, cy, 10, 1, sel ? COL_TEXT : D3DCOLOR_ARGB(255, 112, 116, 132));
                y += rowH;
            }
        }
    }
    UiSetShift(0, 36 * (1 - eRows), eRows);
    if (s_rowSel < s_itemCount)
    {
        // what the chosen option does, in a box with an "i"
        char wrap[600];
        const char *d = item_help(&s_items[s_rowSel]);
        if (d && d[0])
        {
            UiRoundRect(rx + 16, descY + 2, rw - 32, 80, 14, D3DCOLOR_ARGB(14, 255, 255, 255), D3DCOLOR_ARGB(10, 255, 255, 255));
            UiRoundRing(rx + 16, descY + 2, rw - 32, 80, 14, 1.0f, D3DCOLOR_ARGB(26, 255, 255, 255));
            UiRoundRing(rx + 30, descY + 14, 22, 22, 11, 2.0f, light(sc, 0.45f, 255));
            UiText(UI_BOLD, 14, rx + 41, descY + 25, light(sc, 0.45f, 255), "i", UI_CENTER);
            UiTextWrap(UI_REGULAR, 18, rw - 100, 3, L(d), wrap, sizeof(wrap));
            UiText(UI_REGULAR, 18, rx + 64, descY + 25, COL_TEXT, wrap, UI_LEFT);
        }
    }
    UiSetShift(0, 0, 1);
    {
        const SetItem *it = s_rowSel < s_itemCount ? &s_items[s_rowSel] : NULL;
        DrawFooter(it && (it->type == IT_ROW || it->type == IT_FAN) ? "DPAD:Cambiar|LB/RB:Otra secci\xC3\xB3n|B:Volver" : "A:Abrir|LB/RB:Otra secci\xC3\xB3n|B:Volver", NULL);
    }
}

void SystemScreenDraw(void)
{
    if (s_wallPage) wall_draw();
    else if (s_focus) draw_page();
    else draw_tiles();
}
