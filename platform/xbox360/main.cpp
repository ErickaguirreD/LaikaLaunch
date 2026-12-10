// LAIKA Launch - a dashboard for the Xbox 360 (RGH/JTAG): the games of the
// console's drives as a cover flow, their covers and names scraped from
// XboxUnity, details, favourites and play counts, launched with
// XLaunchNewImage; LAIKA 64's online players over it, a file manager, an FTP
// server, and LAIKA 64's look: its animated backgrounds, music, sounds and
// panels, set in Ajustes.
//
// Screens: the library (cover flow, tabs by kind), a game's details, the
// START menu, the scan / scraping page (here); LAIKA Online, Archivos and
// Ajustes (ll_screens.cpp). The drawing is LAIKA 64's (xb_ui.cpp), the
// HTTPS downloads (xb_net.cpp) and the sound (xb_audio.cpp) too.
#include <xtl.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <share.h>
#include <math.h>
#include <algorithm>
#include <vector>

#include "../../core/common/h64_log.h"
#include "../../core/common/h64_png.h"
#include "../../core/common/h64_version.h"
#include "ll_common.h"
#include "ll_disc.h"
#include "ll_files.h"
#include "ll_ftp.h"
#include "ll_fx.h"
#include "ll_gameopts.h"
#include "ll_icons.h"
#include "ll_weather.h"
#include "ll_avatars.h"
#include "xb_launch_name.h"
#include "ll_update.h"
#include "ll_games.h"
#include "ll_media.h"
#include "ll_online.h"
#include "ll_scrape.h"
#include "ll_smc.h"
#include "ll_texload.h"
#include "ll_ss.h"
#include "ll_tu.h"
#include "xb_audio.h"

// ---- Log: game:\launch.log ----
static FILE *s_log;
static CRITICAL_SECTION s_logLock;

static void file_sink(int, const char *line)
{
    if (!s_log) return;
    EnterCriticalSection(&s_logLock);
    fputs(line, s_log);
    fputc('\n', s_log);
    fflush(s_log);
    LeaveCriticalSection(&s_logLock);
}

// ---- Drives, as dashboards name them ----
extern "C" LONG __stdcall ObCreateSymbolicLink(void *link, void *device);
extern "C" VOID __stdcall HalReturnToFirmware(DWORD routine);   // 1: HalRebootRoutine (the console restarted)
struct KString { USHORT Length, MaximumLength; char *Buffer; };

static void MountDrives(void)
{
    static const char *const map[][2] = {
        { "Hdd1:", "\\Device\\Harddisk0\\Partition1" }, { "Usb0:", "\\Device\\Mass0" }, { "Usb1:", "\\Device\\Mass1" },
        { "Usb2:", "\\Device\\Mass2" }, { "Dvd:", "\\Device\\Cdrom0" },
    };
    int i;
    for (i = 0; i < (int)(sizeof(map) / sizeof(map[0])); i++)
    {
        char link[32], dev[64];
        KString l, d;
        LONG st;
        _snprintf(link, sizeof(link) - 1, "\\??\\%s", map[i][0]);
        link[sizeof(link) - 1] = 0;
        strncpy(dev, map[i][1], sizeof(dev) - 1);
        dev[sizeof(dev) - 1] = 0;
        l.Buffer = link; l.Length = (USHORT)strlen(link); l.MaximumLength = l.Length + 1;
        d.Buffer = dev; d.Length = (USHORT)strlen(dev); d.MaximumLength = d.Length + 1;
        st = ObCreateSymbolicLink(&l, &d);
        H64_INFO("[main] %s -> %s: %s", map[i][0], map[i][1], st >= 0 ? "mounted" : "not there");
    }
}

Settings g_settings;

// ---- The library ----
static std::vector<Game> s_games;
static std::vector<int> s_view;          // s_games indices shown by the current tab
static int s_tab = 0, s_sel = 0;
static float s_pos = 0;                  // the cover flow's position (follows s_sel)
static char s_selPath[256];              // kept across the list's changes
static std::vector<ScanPath> s_paths;

enum { TAB_ALL = 0, TAB_360, TAB_ARCADE, TAB_XBOX, TAB_HOMEBREW, TAB_EMU, TAB_FAV, TAB_RECENT, TAB_COUNT };
static const char *const s_tabNames[TAB_COUNT] = { "Todos", "Xbox 360", "Arcade", "Xbox Cl\xC3\xA1sico", "V\xC3\xAD" "deo y apps", "Emuladores", "Favoritos", "Recientes" };
static const char *const s_catNames[CAT_COUNT] = { "Xbox 360", "Arcade", "Homebrew", "Emulador", "Xbox Cl\xC3\xA1sico" };

static int in_tab(const Game &g, int tab)
{
    if (g.hidden && !g_settings.showHidden) return 0;
    switch (tab)
    {
    case TAB_ALL: return 1;
    case TAB_360: return g.cat == CAT_360;
    case TAB_ARCADE: return g.cat == CAT_ARCADE;
    case TAB_XBOX: return g.cat == CAT_XBOX;
    case TAB_HOMEBREW: return g.cat == CAT_HOMEBREW;
    case TAB_EMU: return g.cat == CAT_EMU;
    case TAB_FAV: return g.fav;
    case TAB_RECENT: return g.lastPlayed != 0;
    }
    return 0;
}

static int tab_count(int tab)
{
    int i, n = 0;
    for (i = 0; i < (int)s_games.size(); i++) n += in_tab(s_games[i], tab);
    return n;
}

struct ByName
{
    bool operator()(int a, int b) const { return _stricmp(s_games[a].name, s_games[b].name) < 0; }
};
struct ByRecent
{
    bool operator()(int a, int b) const { return s_games[a].lastPlayed > s_games[b].lastPlayed; }
};

static void build_view(void)
{
    int i;
    s_view.clear();
    for (i = 0; i < (int)s_games.size(); i++)
        if (in_tab(s_games[i], s_tab)) s_view.push_back(i);
    if (s_tab == TAB_RECENT) std::sort(s_view.begin(), s_view.end(), ByRecent());
    else std::sort(s_view.begin(), s_view.end(), ByName());
    s_sel = 0;
    for (i = 0; i < (int)s_view.size(); i++)
        if (!_stricmp(s_games[s_view[i]].path, s_selPath)) { s_sel = i; break; }
    if (s_pos > (float)s_view.size()) s_pos = (float)s_sel;
}

static Game *selected(void) { return s_view.empty() ? NULL : &s_games[s_view[s_sel]]; }

static void remember_selection(void)
{
    Game *g = selected();
    if (g) { strncpy(s_selPath, g->path, sizeof(s_selPath) - 1); s_selPath[sizeof(s_selPath) - 1] = 0; }
}

static void scrape_new(int all)
{
    std::vector<Game> todo;
    int i;
    for (i = 0; i < (int)s_games.size(); i++)
        if (s_games[i].scraped == SCRAPE_NONE || (all && s_games[i].scraped == SCRAPE_MISSING)) todo.push_back(s_games[i]);
    if (!todo.empty()) LibRequestScrape(todo);
}

// ---- Covers as textures: those the views draw, at most COVER_SLOTS (the longest unused go) ----
#define COVER_SLOTS 256           // every cover of a library this big stays loaded (DXT1: ~46 KB each)
struct CoverTex
{
    DWORD titleId;
    IDirect3DTexture9 *tex;
    int w, h, none;
    int pending;                 // asked of the loader (ll_texload.cpp), not back yet
    DWORD used;
    float at;                    // UiTime() it arrived (a short fade in)
};
static CoverTex s_cov[COVER_SLOTS];
static DWORD s_frame;
static DWORD s_want[64];         // covers drawn and not loaded this frame (cover_find's misses)
static int s_wants;

static CoverTex *cover_find(DWORD titleId)
{
    int i;
    if (!titleId) return NULL;
    for (i = 0; i < COVER_SLOTS; i++)
        if (s_cov[i].titleId == titleId) { s_cov[i].used = s_frame; return &s_cov[i]; }
    for (i = 0; i < s_wants; i++)
        if (s_want[i] == titleId) return NULL;
    if (s_wants < 64) s_want[s_wants++] = titleId;
    return NULL;
}

static void cover_forget(IDirect3DDevice9 *dev, DWORD titleId)
{
    int i;
    for (i = 0; i < COVER_SLOTS; i++)
        if (s_cov[i].titleId == titleId)
        {
            if (s_cov[i].tex) UiImageRelease(dev, s_cov[i].tex);
            memset(&s_cov[i], 0, sizeof(s_cov[i]));
        }
}

static void cover_ask(IDirect3DDevice9 *dev, DWORD tid);

// The covers last frame wanted asked of the loader thread (read and made DXT1 there: the drawing thread never
// waits for the disk), each given a slot at once - the longest unused one. Then the rest of the library read ahead,
// a few a frame from the selection outwards (as LAIKA 64 reads the pages on either side): moving shows covers ready.
static void covers_update(IDirect3DDevice9 *dev)
{
    int k, asked = 0;
    s_frame++;
    for (k = 0; k < s_wants; k++) cover_ask(dev, s_want[k]);
    s_wants = 0;
    for (k = 0; k < (int)s_view.size() * 2 && asked < 6; k++)
    {
        const int i = s_sel + (k & 1 ? -(k / 2 + 1) : k / 2);
        DWORD tid;
        int j;
        if (i < 0 || i >= (int)s_view.size()) continue;
        tid = s_games[s_view[i]].titleId;
        if (!tid) continue;
        for (j = 0; j < COVER_SLOTS && s_cov[j].titleId != tid; j++) {}
        if (j < COVER_SLOTS) continue;
        cover_ask(dev, tid);
        asked++;
    }
}

// A cover given a slot (the longest unused one) and asked of the loader, unless it has one already.
static void cover_ask(IDirect3DDevice9 *dev, DWORD tid)
{
    int slot = 0, j;
    for (j = 0; j < COVER_SLOTS && s_cov[j].titleId != tid; j++) {}
    if (j < COVER_SLOTS) return;
    for (j = 1; j < COVER_SLOTS; j++)
        if (s_cov[j].used < s_cov[slot].used) slot = j;
    if (s_cov[slot].tex) UiImageRelease(dev, s_cov[slot].tex);
    memset(&s_cov[slot], 0, sizeof(s_cov[slot]));
    s_cov[slot].titleId = tid;
    s_cov[slot].used = s_frame;
    s_cov[slot].pending = 1;
    TexRequest(tid, TEX_COVER, 0, 0);
}

static void cover_arrived(IDirect3DDevice9 *dev, const TexResult *r)
{
    int j;
    for (j = 0; j < COVER_SLOTS; j++)
        if (s_cov[j].titleId == r->titleId && s_cov[j].pending)
        {
            s_cov[j].tex = TexCreate(dev, r);
            s_cov[j].w = r->w;
            s_cov[j].h = r->h;
            s_cov[j].at = UiTime();
            s_cov[j].pending = 0;
            s_cov[j].none = !s_cov[j].tex;
            return;
        }
}

// ---- Shared pieces (ll_common.h) ----
static char s_toast[128];
static DWORD s_toastAt;
void Toast(const char *text)
{
    strncpy(s_toast, text, sizeof(s_toast) - 1);
    s_toast[sizeof(s_toast) - 1] = 0;
    s_toastAt = GetTickCount();
}

D3DCOLOR AccentColor(int alpha) { return (D3DCOLOR)SettingsEdge(&g_settings, alpha); }

void DrawSelectRow(float x, float y, float w, float h)
{
    UiRoundRect(x, y, w, h, UiPanelRadius(10), COL_PANEL2, COL_PANEL2);
    UiRoundRect(x, y + h * 0.2f, 4, h * 0.6f, 2, AccentColor(255), AccentColor(255));
}

void DrawAvatar(float cx, float cy, float r, const char *name)
{
    static const D3DCOLOR cols[] = {
        D3DCOLOR_ARGB(255, 240, 180, 60), D3DCOLOR_ARGB(255, 80, 160, 240), D3DCOLOR_ARGB(255, 200, 90, 90), D3DCOLOR_ARGB(255, 90, 200, 120),
        D3DCOLOR_ARGB(255, 160, 110, 220), D3DCOLOR_ARGB(255, 230, 120, 60), D3DCOLOR_ARGB(255, 60, 180, 190), D3DCOLOR_ARGB(255, 120, 120, 200),
    };
    unsigned h = 0;
    const char *p;
    char first[4];
    for (p = name; *p; p++) h = h * 31 + (unsigned char)*p;
    first[0] = name[0] ? name[0] : '?';
    first[1] = 0;
    UiCircle(cx, cy, r + 2, D3DCOLOR_ARGB(255, 11, 14, 22));
    UiCircle(cx, cy, r, cols[h % 8]);
    UiText(UI_BOLD, r * 0.95f, cx, cy, D3DCOLOR_ARGB(255, 255, 255, 255), first, UI_CENTER);
}

// The prompts three quarters the size, discreet (LAIKA 64's main menu: UiScreenFooterSmall), and a note on the right.
void DrawFooter(const char *hints, const char *right)
{
    UiRect(48, 640, UI_WIDTH - 96, 1, COL_LINE);
    UiSetScale(48, 666, 0.75f);
    UiFooter(48, 666, hints);
    UiSetScale(0, 0, 1.0f);
    if (right && right[0])
    {
        float w = UiTextWidth(UI_REGULAR, 12, right);
        UiCircle(UI_WIDTH - 48 - w - 12, 666, 4, COL_GREEN);
        UiText(UI_REGULAR, 12, UI_WIDTH - 48, 666, COL_DIM, right, UI_RIGHT);
    }
}

void DrawTitle(const char *title, const char *sub)
{
    float w = UiText(UI_BOLD, 26, 48, 104, COL_TEXT, title, UI_LEFT);
    if (sub) UiText(UI_REGULAR, 14, 64 + w, 106, COL_DIM, sub, UI_LEFT);
}

static void launch(IDirect3DDevice9 *dev, Game *g);
static IDirect3DDevice9 *s_dev;
IDirect3DDevice9 *LLDevice(void) { return s_dev; }

int LaunchLaika64(void)
{
    // the copy of LAIKA 64 played last (a console may have several: a release, test builds)
    int i, best = -1;
    for (i = 0; i < (int)s_games.size(); i++)
        if (s_games[i].titleId == 0x4C4B3634 || (s_games[i].cat == CAT_EMU && strstr(s_games[i].name, "LAIKA")))
            if (best < 0 || s_games[i].lastPlayed > s_games[best].lastPlayed) best = i;
    if (best < 0) return 0;
    launch(s_dev, &s_games[best]);
    return 1;
}

// ---- The selected game's information (ScreenScraper's, from its cache: read once per selection) ----
static SsInfo s_info;            // (large: off the stack)
static DWORD s_infoTid = 0xFFFFFFFF;
static int s_infoOk;

static const SsInfo *game_info(const Game *g)
{
    if (!g) return NULL;
    if (g->titleId != s_infoTid)
    {
        s_infoTid = g->titleId;
        s_infoOk = SsCached(g->titleId, &s_info);
    }
    return s_infoOk ? &s_info : NULL;
}

// Year, developer, publisher ("2007  ·  Bungie  ·  Microsoft"); the kind of game without them.
static void info_meta(const Game *g, const SsInfo *in, char *out, int size)
{
    out[0] = 0;
    if (in)
    {
        const char *parts[3];
        int k;
        parts[0] = in->year[0] ? in->year : NULL;
        parts[1] = in->developer[0] ? in->developer : NULL;
        parts[2] = in->publisher[0] && _stricmp(in->publisher, in->developer) ? in->publisher : NULL;
        for (k = 0; k < 3; k++)
        {
            if (!parts[k]) continue;
            if (out[0]) strncat(out, "  " UI_CH_MIDDOT "  ", size - strlen(out) - 1);
            strncat(out, parts[k], size - strlen(out) - 1);
        }
    }
    if (!out[0])
    {
        _snprintf(out, size - 1, "%s", s_catNames[g->cat]);
        out[size - 1] = 0;
    }
}

// The genre and players chips from (x, cy), as LAIKA 64's card; returns the width drawn.
static float info_chips(const SsInfo *in, float x, float cy, float maxW)
{
    float cx = x;
    if (!in) return 0;
    if (in->genres)
    {
        const char *en = NULL, *shown = SsGenre(in, SettingsDescLang(&g_settings), &en);
        cx += LLChipGenre(cx, cy, shown, en, 1.0f) + 8;
    }
    if (in->players[0] && cx < x + maxW - 120)
    {
        char players[48];
        if (!strcmp(in->players, "1")) strcpy(players, "1 jugador");
        else _snprintf(players, sizeof(players) - 1, "%s jugadores", in->players);
        players[sizeof(players) - 1] = 0;
        cx += LLChipPlayers(cx, cy, players, 1.0f) + 8;
    }
    return cx - x;
}

// ---- Each game's background (Opciones > Fondo del juego, Ajustes > Fondo de cada juego) ----
// The selected game's picture behind the library and its details, faded in once the selection rests, darkened,
// blurred, panning slowly, going through its fan art and screenshots; the animated background where it has none.
struct GameBg
{
    DWORD titleId;
    int mode;                    // BG_PICTURE or BG_BLURRED as loaded (BG_EFFECT: no texture)
    int index;                   // which of its pictures (0: the first fan art, as scraped)
    IDirect3DTexture9 *tex;
    int w, h;
    float at;                    // UiTime() it came in
};
static GameBg s_bg, s_bgOld;     // the one shown, the one fading out
static DWORD s_bgWantSince;
static DWORD s_bgWantId = 0xFFFFFFFF;
static int s_bgDirty;
static int s_bgPending;          // a picture being downloaded for the cycle: its index + 1 (0: none)
static float s_bgCycleAt;        // UiTime() the cycle last moved on
#define BG_MEDIA_ID 0x01000000   // media job ids of the cycle's downloads (ll_gameopts.cpp hands them over)

static int bg_mode_of(const Game &g)
{
    char file[128];
    int mode = g.bgMode;
    if (mode == BG_DEFAULT) mode = g_settings.gameBg == GAMEBG_FANART ? BG_PICTURE : g_settings.gameBg == GAMEBG_BLURRED ? BG_BLURRED : BG_EFFECT;
    if (mode == BG_PICTURE)
    {
        BackgroundFile(g.titleId, file, sizeof(file));
        if (GetFileAttributesA(file) == 0xFFFFFFFF)
            mode = g.bgMode == BG_PICTURE || g_settings.bgFallback ? BG_BLURRED : BG_EFFECT;
    }
    return mode;
}

static void bg_file(DWORD titleId, int index, char *out, int size)
{
    if (!index) BackgroundFile(titleId, out, size);
    else
    {
        _snprintf(out, size - 1, "game:\\cache\\backgrounds\\%08X_%d.raw", titleId, index);
        out[size - 1] = 0;
    }
}

static void bg_release(GameBg *b)
{
    if (b->tex) UiImageRelease(s_dev, b->tex);
    memset(b, 0, sizeof(*b));
}

static struct { DWORD titleId; int kind, index; } s_bgWait;   // the background asked of the loader (titleId 0: none)

// A new background in place of the one shown (that one fading out): `tex` (NULL: none, the animated background).
static void bg_show(DWORD titleId, int mode, int index, IDirect3DTexture9 *tex, int w, int h)
{
    bg_release(&s_bgOld);
    s_bgOld = s_bg;
    memset(&s_bg, 0, sizeof(s_bg));
    s_bg.titleId = titleId;
    s_bg.mode = mode;
    s_bg.index = index;
    s_bg.at = UiTime();
    s_bgCycleAt = s_bg.at;
    s_bg.tex = tex;
    s_bg.w = w;
    s_bg.h = h;
}

// Asked of the loader thread (bg_arrived shows it): the drawing thread never waits for the disk.
static void bg_load_picture(DWORD titleId, int index)
{
    s_bgWait.titleId = titleId;
    s_bgWait.kind = TEX_BACKGROUND;
    s_bgWait.index = index;
    TexRequest(titleId, TEX_BACKGROUND, index, g_settings.bgBlur);
}

static void bg_arrived(IDirect3DDevice9 *dev, const TexResult *r)
{
    if (!s_bgWait.titleId || r->titleId != s_bgWait.titleId || r->kind != s_bgWait.kind || r->index != s_bgWait.index) return;
    s_bgWait.titleId = 0;
    if (r->titleId != s_bgWantId) return;   // the selection moved on meanwhile
    bg_show(r->titleId, r->kind == TEX_BLURRED ? BG_BLURRED : BG_PICTURE, r->index, TexCreate(dev, r), r->w, r->h);
}

// The cinema view's soft picture of the selected game's cover (TEX_CINEMA), for games without a picture of their own.
static struct { DWORD titleId, asked; IDirect3DTexture9 *tex; float at; } s_cine;
static void cine_arrived(IDirect3DDevice9 *dev, const TexResult *r)
{
    if (r->titleId != s_cine.asked) return;
    s_cine.asked = 0;
    if (s_cine.tex) UiImageRelease(dev, s_cine.tex);
    s_cine.tex = r->rgba ? UiImageCreate(dev, r->rgba, r->w, r->h) : NULL;
    s_cine.titleId = r->titleId;
    s_cine.at = UiTime();
}

// The loader's pictures made into textures: at most three a frame (LAIKA 64's rule: a page of them made at once was
// a visible hitch); the rest come next frames.
static void textures_take(IDirect3DDevice9 *dev)
{
    TexResult r;
    int made = 0;
    while (made < 4 && TexTake(&r))
    {
        if (r.kind == TEX_COVER) cover_arrived(dev, &r);
        else if (r.kind == TEX_CINEMA) cine_arrived(dev, &r);
        else bg_arrived(dev, &r);
        TexResultFree(&r);
        made++;
    }
}

// The cycle's download finished (from GameOptsUpdate, which takes the media results).
void BgMediaResult(MediaResult *r)
{
    int index = r->id & 0xFFFF;
    if (s_bgPending == index + 1)
    {
        if (r->ok && s_bg.mode == BG_PICTURE) bg_load_picture(s_bg.titleId, index);
        s_bgPending = 0;
        s_bgCycleAt = UiTime();
    }
    free(r->rgba);
}

// The next of the game's pictures (fan art then screenshots, as ScreenScraper lists them), every bgCycle seconds.
static void bg_cycle(void)
{
    static SsInfo info;   // (large: off the stack)
    int n, next;
    char file[128];
    if (!g_settings.bgCycle || s_bg.mode != BG_PICTURE || !s_bg.titleId || s_bgPending) return;
    if (UiTime() - s_bgCycleAt < g_settings.bgCycle) return;
    s_bgCycleAt = UiTime();
    if (!SsCached(s_bg.titleId, &info)) return;
    n = info.fanarts + info.shots;
    if (n < 2) return;
    next = (s_bg.index + 1) % n;
    bg_file(s_bg.titleId, next, file, sizeof(file));
    if (GetFileAttributesA(file) != 0xFFFFFFFF) { bg_load_picture(s_bg.titleId, next); return; }   // (asked: shown when read)
    {
        MediaJob j;
        const SsMedia *m = next < info.fanarts ? &info.fanart[next] : &info.shot[next - info.fanarts];
        memset(&j, 0, sizeof(j));
        j.id = BG_MEDIA_ID | next;
        if (!SsMediaPath(info.gameId, m->media, 1280, j.host, sizeof(j.host), j.path, sizeof(j.path))) return;
        j.fit = FIT_FILL;
        j.w = BG_SAVE_W;
        j.h = BG_SAVE_H;
        strcpy(j.saveTo, file);
        MediaRequest(&j);
        s_bgPending = next + 1;
    }
}

// The selected game's background loaded once the selection has rested 0.25 s (outside UiBegin/UiEnd).
static void bg_update(const Game *g, int wanted)
{
    DWORD tid = wanted && g ? g->titleId : 0;
    int mode;
    if (s_bgOld.tex && UiTime() - s_bg.at > 0.5f) bg_release(&s_bgOld);   // faded out (the longest fade is 0.45 s)
    if (tid != s_bgWantId) { s_bgWantId = tid; s_bgWantSince = GetTickCount(); }
    if (!s_bgDirty && (tid == s_bg.titleId || tid == s_bgWait.titleId || GetTickCount() - s_bgWantSince < 250))
    {
        if (tid && tid == s_bg.titleId) bg_cycle();
        return;
    }
    if (s_bgDirty) s_bgWait.titleId = 0;   // asked again (a new picture, the blur changed)
    s_bgDirty = 0;
    s_bgPending = 0;
    mode = g && tid ? bg_mode_of(*g) : BG_EFFECT;
    if (tid == s_bg.titleId && mode == s_bg.mode && s_bg.tex && mode != BG_PICTURE) return;
    if (s_bgWait.titleId == tid && tid) return;   // asked already
    if (!tid || mode == BG_EFFECT) { s_bgWait.titleId = 0; bg_show(tid, BG_EFFECT, 0, NULL, 0, 0); return; }
    if (mode == BG_PICTURE) { bg_load_picture(tid, 0); return; }
    s_bgWait.titleId = tid;
    s_bgWait.kind = TEX_BLURRED;
    s_bgWait.index = 0;
    TexRequest(tid, TEX_BLURRED, 0, 0);
}

static void bg_draw_one(const GameBg *b, float alpha)
{
    D3DCOLOR col;
    if (!b->tex || alpha <= 0) return;
    col = D3DCOLOR_ARGB((int)(255 * alpha), 255, 255, 255);
    if (b->mode == BG_BLURRED) UiImage(b->tex, -40, -40, UI_WIDTH + 80, UI_HEIGHT + 80, 0, D3DCOLOR_ARGB((int)(255 * alpha), 200, 200, 200));
    else if (g_settings.kenBurns)
    {
        // a slow pan and zoom (Ken Burns), never showing an edge
        const float t = UiTime() - b->at, k = 1.12f;
        const float dx = sinf(t * 0.06f) * UI_WIDTH * 0.045f, dy = cosf(t * 0.045f) * UI_HEIGHT * 0.04f;
        UiImageFill(b->tex, (UI_WIDTH - UI_WIDTH * k) * 0.5f + dx, (UI_HEIGHT - UI_HEIGHT * k) * 0.5f + dy, UI_WIDTH * k, UI_HEIGHT * k, 0,
                    (float)b->w, (float)b->h, col);
    }
    else UiImageFill(b->tex, 0, 0, UI_WIDTH, UI_HEIGHT, 0, (float)b->w, (float)b->h, col);
}

static Game *find_game(const char *path)
{
    int i;
    for (i = 0; i < (int)s_games.size(); i++)
        if (!_stricmp(s_games[i].path, path)) return &s_games[i];
    return NULL;
}

void GameEdited(Game *g, int what)
{
    if (what & (EDIT_NAME | EDIT_HIDE)) { remember_selection(); build_view(); }
    if (what & EDIT_COVER) cover_forget(s_dev, g->titleId);
    if (what & (EDIT_BACKGROUND | EDIT_COVER)) s_bgDirty = 1;
    if (what & EDIT_RESCRAPE)
    {
        s_infoTid = 0xFFFFFFFF;
        std::vector<Game> one;
        g->scraped = SCRAPE_NONE;
        one.push_back(*g);
        LibRequestScrape(one);
    }
    GamesSave(s_games);
}

// What scraping follows, from Ajustes > Biblioteca.
static void push_prefs(void)
{
    ScrapePrefs p;
    p.coverRegion = g_settings.coverRegion;
    p.nameRegion = SettingsNameRegion(&g_settings);
    p.nameSource = g_settings.nameSource;
    p.regionFallback = g_settings.regionFallback;
    p.extras = g_settings.extras;
    p.gameBg = g_settings.gameBg;
    LibSetPrefs(&p);
}

// ---- The frame ----
static void draw_background(int gameBg)
{
    // the new one fades in over the old one (or the old one fades out into the animated background when the new
    // game has no picture)
    static const float fades[3] = { 0.45f, 0.15f, 0.001f };
    float t = (UiTime() - s_bg.at) / fades[g_settings.bgTransition], inA, outA, shown;
    if (t > 1) t = 1;
    if (t < 0) t = 0;
    inA = s_bg.tex ? t : 0.0f;
    outA = s_bgOld.tex ? 1.0f - t : 0.0f;
    if (t >= 1) outA = 0.0f;   // faded out (released in bg_update)
    // picture to picture: the old one whole under the new one fading in (nothing shows through: no effect under it)
    if (gameBg && s_bg.tex && s_bgOld.tex) outA = 1.0f;
    if (!(gameBg && ((s_bg.tex && inA >= 1) || (s_bg.tex && s_bgOld.tex))))
    {
        // the base only where the effect leaves it showing (most space effects paint an opaque sky of their own)
        if (!FxOpaque()) UiRoundRect(0, 0, UI_WIDTH, UI_HEIGHT, 0, D3DCOLOR_ARGB(255, 11, 14, 22), D3DCOLOR_ARGB(255, 18, 22, 34));
        FxDraw();
    }
    if (gameBg)
    {
        bg_draw_one(&s_bgOld, outA);
        bg_draw_one(&s_bg, inA);
        shown = inA + outA > 1 ? 1.0f : inA + outA;
        if (shown > 0 && g_settings.bgDim) UiRect(0, 0, UI_WIDTH, UI_HEIGHT, D3DCOLOR_ARGB((int)(255 * shown * g_settings.bgDim / 100), 6, 8, 14));
        if (shown > 0 && g_settings.fxOver)
        {
            // the animated background over the picture, faint
            FxSetOpacity((int)((g_settings.fxOver == 1 ? 35 : 75) * shown));
            FxDraw();
            FxSetOpacity(100);
        }
    }
}

static OnlineState s_band;   // LAIKA Online's answer as last read (the header's pill, the menus)
static void draw_header(int withLogo, int withOnline)
{
    SYSTEMTIME st;
    char clock[16], date[32], tag[32];
    static const char *const days[] = { "dom", "lun", "mar", "mi\xC3\xA9", "jue", "vie", "s\xC3\xA1" "b" };
    static const char *const months[] = { "ene", "feb", "mar", "abr", "may", "jun", "jul", "ago", "sep", "oct", "nov", "dic" };
    static DWORD diskAt;
    static char diskText[48];
    float x, chipRight;
    if (withLogo)
    {
        // the chrome LAIKA LAUNCH (the boot screen's), made on first use and kept
        static IDirect3DTexture9 *logo;
        static int tried, lw, lh;
        if (!tried)
        {
            u8 *px = h64_png_decode(s_launchNamePng, sizeof(s_launchNamePng), &lw, &lh, LAUNCH_NAME_W * LAUNCH_NAME_H);
            tried = 1;
            if (px && LLDevice()) logo = UiImageCreate(LLDevice(), px, lw, lh);
            free(px);
        }
        if (logo && lh) UiImage(logo, 48, 44 - 10, 20.0f * lw / lh, 20, 0, D3DCOLOR_ARGB(255, 255, 255, 255));
    }

    GetLocalTime(&st);
    _snprintf(clock, sizeof(clock) - 1, "%d:%02d", st.wHour, st.wMinute);
    clock[sizeof(clock) - 1] = 0;
    _snprintf(date, sizeof(date) - 1, "%s %d %s", days[st.wDayOfWeek % 7], st.wDay, months[(st.wMonth + 11) % 12]);
    date[sizeof(date) - 1] = 0;
    UiText(UI_BOLD, 24, UI_WIDTH - 48, 34, COL_TEXT, clock, UI_RIGHT);
    UiText(UI_REGULAR, 14, UI_WIDTH - 48, 58, COL_DIM, date, UI_RIGHT);

    if (!diskAt || GetTickCount() - diskAt > 10000)
    {
        ULARGE_INTEGER av, tot, fr;
        diskText[0] = 0;
        if (GetDiskFreeSpaceExA("Hdd1:\\", &av, &tot, &fr))
            _snprintf(diskText, sizeof(diskText) - 1, "Hdd1  %d GB libres", (int)(av.QuadPart / (1024ULL * 1024 * 1024)));
        diskText[sizeof(diskText) - 1] = 0;
        diskAt = GetTickCount();
    }
    if (XUserGetSigninState(0) == eXUserSigninState_NotSignedIn || XUserGetName(0, tag, sizeof(tag)) != ERROR_SUCCESS) strcpy(tag, "Sin perfil");
    x = UI_WIDTH - 340;
    chipRight = x - 36;
    if (g_settings.temps)
    {
        float cpu = 0, gpu = 0, mem = 0;
        if (UiTemperatures(1, &cpu, &gpu, &mem))
        {
            static const int icons[3] = { UI_PERF_ICON_CPU, UI_PERF_ICON_GPU, UI_PERF_ICON_RAM };
            const float vals[3] = { cpu, gpu, mem };
            const int count = g_settings.temps == TEMPS_ALL ? 3 : 2;
            const float itemW = 104, chipW = count * itemW + 12, cx0 = x - 36 - chipW;
            int k;
            UiPanel(cx0, 22, chipW, 40, 20);
            chipRight = cx0 - 10;
            for (k = 0; k < count; k++)
            {
                char deg[16];
                const float v = vals[k], ix = cx0 + 14 + k * itemW;
                // the temperature's colour: green, yellow close to the warning, red from it
                const D3DCOLOR col = v >= g_settings.tempWarn ? D3DCOLOR_ARGB(255, 240, 90, 80) : v >= g_settings.tempWarn - 8 ?
                                     D3DCOLOR_ARGB(255, 245, 190, 70) : D3DCOLOR_ARGB(255, 110, 205, 120);
                UiPerfIcon(icons[k], ix, 42, 18, col);
                UiPerfIcon(v >= g_settings.tempWarn ? UI_PERF_ICON_TEMP_HOT : v >= g_settings.tempWarn - 8 ? UI_PERF_ICON_TEMP_WARN : UI_PERF_ICON_TEMP_OK,
                           ix + 22, 42, 16, col);
                {
                    // the degree sign drawn: a small ring (the font has none), then C or F
                    float tw;
                    _snprintf(deg, sizeof(deg) - 1, "%d", (int)((g_settings.tempUnit ? v * 9 / 5 + 32 : v) + 0.5f));
                    deg[sizeof(deg) - 1] = 0;
                    tw = UiText(UI_BOLD, 16, ix + 42, 42, COL_TEXT, deg, UI_LEFT);
                    UiRoundRing(ix + 43 + tw, 34, 5, 5, 2.5f, 1.3f, COL_TEXT);
                    UiText(UI_BOLD, 12, ix + 50 + tw, 43, COL_DIM, g_settings.tempUnit ? "F" : "C", UI_LEFT);
                }
            }
        }
    }
    if (withOnline && g_settings.onlineBand && s_band.ok)
    {
        // "● 5 en línea": small, left of the weather and the temperatures
        char t[32];
        float tw, pw;
        _snprintf(t, sizeof(t) - 1, "%d en l\xC3\xAD" "nea", s_band.online);
        t[sizeof(t) - 1] = 0;
        tw = UiTextWidth(UI_BOLD, 12, t);
        pw = tw + 34;
        UiRoundRect(chipRight - pw, 30, pw, 24, 12, D3DCOLOR_ARGB(170, 27, 31, 44), D3DCOLOR_ARGB(170, 27, 31, 44));
        UiCircle(chipRight - pw + 14, 42, 4, COL_GREEN);
        UiText(UI_BOLD, 12, chipRight - pw + 24, 42, COL_TEXT, t, UI_LEFT);
        chipRight -= pw + 10;
    }
    if (g_settings.weatherChip) WeatherChipDraw(chipRight, 42);
    {
        char laikaTag[32];
        int laikaAvatar;
        if (LLMyLaika(laikaTag, sizeof(laikaTag), &laikaAvatar))
        {
            strcpy(tag, laikaTag);
            LLAvatar(x, 41, 19, laikaAvatar, tag);
        }
        else DrawAvatar(x, 41, 19, tag);
    }
    UiCircle(x + 13, 55, 5, COL_GREEN);
    UiText(UI_BOLD, 16, x + 30, 32, COL_TEXT, tag, UI_LEFT);
    UiText(UI_REGULAR, 13, x + 30, 52, COL_DIM, diskText, UI_LEFT);
}

static void hidden_mark(const Game &g, float x, float y, float w, float h);

// A cover (or, without one, a card with the game's name) at (x, y, w, h), `shade` 0 (lit) to 1 (dark).
static int s_coverPlain;   // the next draw_cover without its shadow (the carousel's far covers)
static void draw_cover(const Game &g, float x, float y, float w, float h, float shade, int reflect)
{
    CoverTex *c = cover_find(g.titleId);
    int v = (int)(255 * (1.0f - shade));
    if (v < 0) v = 0;
    if (c && c->tex)
    {
        // a cover that just arrived fades in (0.2 s) over its card instead of popping in
        const float in = (UiTime() - c->at) / 0.2f;
        if (in < 1.0f)
        {
            UiRoundRect(x, y, w, h, 5, D3DCOLOR_ARGB(255, 48 * v / 255, 56 * v / 255, 84 * v / 255), D3DCOLOR_ARGB(255, 22 * v / 255, 26 * v / 255, 40 * v / 255));
            UiImage(c->tex, x, y, w, h, 5, D3DCOLOR_ARGB((int)(255 * (in < 0 ? 0 : in)), v, v, v));
            hidden_mark(g, x, y, w, h);
            return;
        }
        if (!s_coverPlain) UiShadow(x, y, w, h, 6, 18, D3DCOLOR_ARGB(140, 0, 0, 0));
        UiImage(c->tex, x, y, w, h, 5, D3DCOLOR_ARGB(255, v, v, v));
        if (reflect) UiImageMirror(c->tex, x, y + h + 4, w, h, 5, 0.28f, D3DCOLOR_ARGB((int)(70 * (1.0f - shade)), v, v, v), D3DCOLOR_ARGB(0, v, v, v));
    }
    else
    {
        char wrapped[160];
        float band = h * 0.085f;
        D3DCOLOR top = D3DCOLOR_ARGB(255, 48 * v / 255, 56 * v / 255, 84 * v / 255);
        D3DCOLOR bot = D3DCOLOR_ARGB(255, 22 * v / 255, 26 * v / 255, 40 * v / 255);
        D3DCOLOR bandCol = g.cat == CAT_360 || g.cat == CAT_ARCADE ? COL_X360 : AccentColor(255);
        UiShadow(x, y, w, h, 6, 18, D3DCOLOR_ARGB(140, 0, 0, 0));
        UiRoundRect(x, y, w, h, 5, top, bot);
        UiRoundRect(x, y, w, band, 5, bandCol, bandCol);
        UiText(UI_BOLD, band * 0.55f, x + w * 0.5f, y + band * 0.5f, D3DCOLOR_ARGB(255, v, v, v), s_catNames[g.cat], UI_CENTER);
        UiTextWrap(UI_BOLD, w / 9, w * 0.85f, 4, g.name, wrapped, sizeof(wrapped));
        UiText(UI_BOLD, w / 9, x + w * 0.5f, y + h * 0.45f, D3DCOLOR_ARGB(255, v, v, v), wrapped, UI_CENTER);
    }
    hidden_mark(g, x, y, w, h);
}

static void hidden_mark(const Game &g, float x, float y, float w, float h)
{
    if (GamesIsDisc(&g) && w >= 60)
    {
        // the game in the tray
        float s = w / 180.0f;
        UiRoundRect(x + w - 54 * s, y + 8 * s, 46 * s, 20 * s, 10 * s, D3DCOLOR_ARGB(235, 20, 22, 32), D3DCOLOR_ARGB(235, 20, 22, 32));
        UiText(UI_BOLD, 11 * s, x + w - 31 * s, y + 18 * s, COL_TEXT, "DVD", UI_CENTER);
    }
    if (!g.hidden) return;
    UiRoundRect(x, y, w, h, 5, D3DCOLOR_ARGB(150, 0, 0, 0), D3DCOLOR_ARGB(150, 0, 0, 0));
    UiRoundRect(x + w * 0.5f - 34, y + h * 0.5f - 12, 68, 24, 12, D3DCOLOR_ARGB(230, 40, 44, 60), D3DCOLOR_ARGB(230, 40, 44, 60));
    UiText(UI_BOLD, 12, x + w * 0.5f, y + h * 0.5f, COL_TEXT, "Oculto", UI_CENTER);
}

void DrawGameCover(const Game *g, float x, float y, float w, float h) { draw_cover(*g, x, y, w, h, 0, 0); }

const Game *FindGameByTitle(DWORD titleId)
{
    int i;
    for (i = 0; i < (int)s_games.size(); i++)
        if (s_games[i].titleId == titleId && !GamesIsDisc(&s_games[i])) return &s_games[i];
    for (i = 0; i < (int)s_games.size(); i++)
        if (s_games[i].titleId == titleId) return &s_games[i];
    return NULL;
}

static void format_ago(DWORD when, char *out, int size)
{
    DWORD now = GamesNow(), d;
    if (!when) { _snprintf(out, size - 1, "Nunca"); out[size - 1] = 0; return; }
    d = now > when ? now - when : 0;
    if (d < 3600) _snprintf(out, size - 1, "Hace %d min", (int)(d / 60));
    else if (d < 86400) _snprintf(out, size - 1, "Hace %d h", (int)(d / 3600));
    else _snprintf(out, size - 1, "Hace %d d" "\xC3\xAD" "as", (int)(d / 86400));
    out[size - 1] = 0;
}

static void status_line(char *out, int size)
{
    LibStatus st;
    LibGetStatus(&st);
    if (st.phase == LIB_SCANNING) _snprintf(out, size - 1, "Escaneando" UI_CH_ELLIPSIS " %ld carpetas", st.folders);
    else if (st.phase == LIB_SCRAPING) _snprintf(out, size - 1, "Scrapeando %d / %d", st.done, st.total);
    else out[0] = 0;   // (nothing when all is quiet: no FTP, no game count)
    out[size - 1] = 0;
}

// The cover flow: off = distance from the middle in covers (fractional while it moves).
static void flow_place(float off, float *dx, float *scale)
{
    float a = fabsf(off);
    if (a < 1) { *scale = 1.0f - 0.28f * a; *dx = 170 * a; }
    else { *scale = 0.72f - 0.06f * (a - 1); *dx = 170 + 125 * (a - 1); }
    if (*scale < 0.4f) *scale = 0.4f;
    if (off < 0) *dx = -*dx;
}

// ---- The views (BACK changes them): cover flow, grid, list, spotlight, shelf, rows ----
static const char *const s_viewNames[VIEW_COUNT] = { "Carrusel", "Cuadr\xC3\xAD" "cula", "Lista", "Protagonista", "Estanter\xC3\xAD" "a", "Filas",
                                                     "Mosaico", "Cine", "Rueda", "Lista compacta" };
#define GRID_COLS 8
#define SHELF_COLS 9

// The rows view's rows: what was played last, the favourites, the tab's games (s_view positions).
static std::vector<int> s_rows[3];
static int s_rowSel, s_rowPos[3];
static const char *const s_rowNames[3] = { "Seguir jugando", "Favoritos", "Biblioteca" };

struct ViewByRecent
{
    bool operator()(int a, int b) const { return s_games[s_view[a]].lastPlayed > s_games[s_view[b]].lastPlayed; }
};

static void rows_build(void)
{
    int i, r;
    for (r = 0; r < 3; r++) s_rows[r].clear();
    for (i = 0; i < (int)s_view.size(); i++)
    {
        const Game &g = s_games[s_view[i]];
        if (g.lastPlayed) s_rows[0].push_back(i);
        if (g.fav) s_rows[1].push_back(i);
        s_rows[2].push_back(i);
    }
    std::sort(s_rows[0].begin(), s_rows[0].end(), ViewByRecent());
    if (s_rows[0].size() > 10) s_rows[0].resize(10);
    for (r = 0; r < 3; r++)
        if (s_rowPos[r] >= (int)s_rows[r].size()) s_rowPos[r] = s_rows[r].empty() ? 0 : (int)s_rows[r].size() - 1;
    if (s_rows[s_rowSel].empty())
        for (r = 0; r < 3; r++)
            if (!s_rows[r].empty()) { s_rowSel = r; break; }
}

// The rows view's selection as s_sel (what details, launching and the background follow).
static void rows_sync(void)
{
    if (!s_rows[s_rowSel].empty()) s_sel = s_rows[s_rowSel][s_rowPos[s_rowSel]];
}

// LT / RT: -1 / +1 when pressed (UiInputPoll reads the buttons only: the triggers are analogue), again every 0.12 s
// while held after 0.35 s; 0 otherwise.
// LT / RT: the selection moves one game at a time, its speed by how far the trigger is pressed - lightly a game
// or two a second, fully some thirty (the press's square: fine control at the start). The rows view: along its row.
static float s_trigSpeed;   // the speed now (0..1; the bar shown while pressed)
static void trigger_scroll(void)
{
    static DWORD last;
    static float acc;
    static DWORD soundAt;
    XINPUT_STATE st;
    const DWORD now = GetTickCount();
    float dt = last ? (now - last) / 1000.0f : 0.0f, k;
    int dir = 0, t = 0, n = (int)s_view.size();
    last = now;
    if (dt > 0.1f) dt = 0.1f;
    s_trigSpeed = 0;
    if (XInputGetState(0, &st) != ERROR_SUCCESS || !n) { acc = 0; return; }
    if (st.Gamepad.bRightTrigger > st.Gamepad.bLeftTrigger) { t = st.Gamepad.bRightTrigger; dir = 1; }
    else { t = st.Gamepad.bLeftTrigger; dir = -1; }
    if (t < 24) { acc = 0; return; }
    k = (t - 24) / 231.0f;
    s_trigSpeed = k;
    acc += dir * (1.5f + 28.0f * k * k) * dt;
    while (acc >= 1 || acc <= -1)
    {
        const int step = acc > 0 ? 1 : -1;
        acc -= step;
        if (g_settings.view == VIEW_ROWS)
        {
            rows_build();
            if (s_rows[s_rowSel].empty()) break;
            s_rowPos[s_rowSel] += step;
            if (s_rowPos[s_rowSel] < 0) s_rowPos[s_rowSel] = 0;
            if (s_rowPos[s_rowSel] >= (int)s_rows[s_rowSel].size()) s_rowPos[s_rowSel] = (int)s_rows[s_rowSel].size() - 1;
            rows_sync();
        }
        else
        {
            const int to = s_sel + step;
            if (to < 0 || to >= n) { acc = 0; break; }
            s_sel = to;
        }
        if (now - soundAt > 70) { soundAt = now; xb_audio_ui_sound(XB_SFX_MOVE); }
    }
}

// The trigger's speed while it is pressed: a thin bar above the prompts.
static void trigger_bar(void)
{
    const float w = 320, x = (UI_WIDTH - w) * 0.5f;
    if (s_trigSpeed <= 0) return;
    UiRoundRect(x, 622, w, 5, 2.5f, D3DCOLOR_ARGB(40, 255, 255, 255), D3DCOLOR_ARGB(40, 255, 255, 255));
    UiRoundRect(x, 622, 8 + (w - 8) * s_trigSpeed, 5, 2.5f, AccentColor(230), AccentColor(230));
}

static void view_input(WORD b)
{
    int n = (int)s_view.size(), v = g_settings.view;
    if (!n) return;
    if (v == VIEW_ROWS)
    {
        int r;
        rows_build();
        if (b & XINPUT_GAMEPAD_DPAD_DOWN)
            for (r = s_rowSel + 1; r < 3; r++)
                if (!s_rows[r].empty()) { s_rowSel = r; break; }
        if (b & XINPUT_GAMEPAD_DPAD_UP)
            for (r = s_rowSel - 1; r >= 0; r--)
                if (!s_rows[r].empty()) { s_rowSel = r; break; }
        if ((b & XINPUT_GAMEPAD_DPAD_RIGHT) && s_rowPos[s_rowSel] + 1 < (int)s_rows[s_rowSel].size()) s_rowPos[s_rowSel]++;
        if ((b & XINPUT_GAMEPAD_DPAD_LEFT) && s_rowPos[s_rowSel] > 0) s_rowPos[s_rowSel]--;
        rows_sync();
        return;
    }
    if (v == VIEW_GRID || v == VIEW_SHELF)
    {
        int cols = v == VIEW_GRID ? GRID_COLS : SHELF_COLS;
        if (b & XINPUT_GAMEPAD_DPAD_RIGHT) { if (s_sel + 1 < n) s_sel++; }
        if (b & XINPUT_GAMEPAD_DPAD_LEFT) { if (s_sel > 0) s_sel--; }
        if (b & XINPUT_GAMEPAD_DPAD_DOWN) s_sel = s_sel + cols < n ? s_sel + cols : n - 1;
        if (b & XINPUT_GAMEPAD_DPAD_UP) { if (s_sel >= cols) s_sel -= cols; }
        return;
    }
    if (v == VIEW_MOSAIC)
    {
        if (b & XINPUT_GAMEPAD_DPAD_RIGHT) { if (s_sel + 1 < n) s_sel++; }
        if (b & XINPUT_GAMEPAD_DPAD_LEFT) { if (s_sel > 0) s_sel--; }
        if (b & XINPUT_GAMEPAD_DPAD_DOWN) s_sel = s_sel + 4 < n ? s_sel + 4 : n - 1;
        if (b & XINPUT_GAMEPAD_DPAD_UP) s_sel = s_sel >= 4 ? s_sel - 4 : 0;
        return;
    }
    if (v == VIEW_COMPACT)
    {
        if (b & XINPUT_GAMEPAD_DPAD_DOWN) { if (s_sel + 1 < n) s_sel++; }
        if (b & XINPUT_GAMEPAD_DPAD_UP) { if (s_sel > 0) s_sel--; }
        if (b & XINPUT_GAMEPAD_DPAD_RIGHT) s_sel = s_sel + 10 < n ? s_sel + 10 : n - 1;
        if (b & XINPUT_GAMEPAD_DPAD_LEFT) s_sel = s_sel >= 10 ? s_sel - 10 : 0;
        return;
    }
    if (v == VIEW_LIST)
    {
        if (b & XINPUT_GAMEPAD_DPAD_DOWN) { if (s_sel + 1 < n) s_sel++; }
        if (b & XINPUT_GAMEPAD_DPAD_UP) { if (s_sel > 0) s_sel--; }
        if (b & XINPUT_GAMEPAD_DPAD_RIGHT) s_sel = s_sel + 10 < n ? s_sel + 10 : n - 1;
        if (b & XINPUT_GAMEPAD_DPAD_LEFT) s_sel = s_sel >= 10 ? s_sel - 10 : 0;
        return;
    }
    if (b & XINPUT_GAMEPAD_DPAD_RIGHT) { if (s_sel + 1 < n) s_sel++; }
    if (b & XINPUT_GAMEPAD_DPAD_LEFT) { if (s_sel > 0) s_sel--; }
}

// A cover fitted into (x, y, w, h) at its own shape, standing on the box's bottom; returns its rectangle.
static void cover_fit(const Game &g, float x, float y, float w, float h, float *ox, float *oy, float *ow, float *oh)
{
    CoverTex *c = cover_find(g.titleId);
    float cw = w, ch = c && c->tex ? w * c->h / c->w : w * 1.41f;
    if (ch > h) { cw = cw * h / ch; ch = h; }
    *ox = x + (w - cw) * 0.5f;
    *oy = y + h - ch;
    *ow = cw;
    *oh = ch;
}

static void selected_line(const Game &g, float x, float cy, int align)
{
    char line[200], fit[160], ago[32];
    float w;
    UiTextFit(UI_BOLD, 20, 700, g.name, fit, sizeof(fit));
    format_ago(g.lastPlayed, ago, sizeof(ago));
    _snprintf(line, sizeof(line) - 1, "%s  " UI_CH_MIDDOT "  %d partidas  " UI_CH_MIDDOT "  %s%s", s_catNames[g.cat], g.plays, ago,
              g.fav ? "  " UI_CH_MIDDOT "  Favorito" : "");
    line[sizeof(line) - 1] = 0;
    if (align == UI_CENTER)
    {
        UiTextShadowed(UI_BOLD, 20, x, cy, COL_TEXT, fit, UI_CENTER);
        UiText(UI_REGULAR, 14, x, cy + 26, COL_DIM, line, UI_CENTER);
        return;
    }
    w = UiTextShadowed(UI_BOLD, 20, x, cy, COL_TEXT, fit, UI_LEFT);
    UiText(UI_REGULAR, 14, x + w + 16, cy, COL_DIM, line, UI_LEFT);
}

static void view_carousel(float cy)
{
    int n = (int)s_view.size(), order[16], count = 0, k;
    for (k = 6; k >= 1; k--)
    {
        if (s_sel - k >= 0) order[count++] = s_sel - k;
        if (s_sel + k < n) order[count++] = s_sel + k;
    }
    order[count++] = s_sel;
    for (k = 0; k < count; k++)
    {
        const Game &g = s_games[s_view[order[k]]];
        CoverTex *c = cover_find(g.titleId);
        float off = order[k] - s_pos, dx, sc, w, h, x, y, a = fabsf(off);
        if (a > 5.5f) continue;
        flow_place(off, &dx, &sc);
        w = 200 * sc;
        h = c && c->tex ? w * c->h / c->w : w * 1.41f;
        if (h > 300 * sc) h = 300 * sc;
        x = UI_WIDTH * 0.5f + dx - w * 0.5f;
        y = cy - h * 0.5f;
        s_coverPlain = a > 2.5f;
        draw_cover(g, x, y, w, h, a < 0.01f ? 0.0f : 0.25f + 0.12f * a, a < 3.5f);
        s_coverPlain = 0;
        if (order[k] == s_sel && a < 0.5f) UiRoundRing(x - 4, y - 4, w + 8, h + 8, 8, 3, AccentColor(255));
    }
    {
        const Game &g = s_games[s_view[s_sel]];
        char line[160], fit[160], ago[32];
        UiTextFit(UI_BOLD, 30, 900, g.name, fit, sizeof(fit));
        UiTextShadowed(UI_BOLD, 30, UI_WIDTH * 0.5f, cy + 196, COL_TEXT, fit, UI_CENTER);
        (void)ago;
        _snprintf(line, sizeof(line) - 1, "%d / %d", s_sel + 1, n);
        line[sizeof(line) - 1] = 0;
        UiText(UI_REGULAR, 14, UI_WIDTH * 0.5f, cy + 232, D3DCOLOR_ARGB(255, 110, 118, 140), line, UI_CENTER);
    }
}

// The shelf: a wooden bookcase, nine boxes a shelf standing front on (three shelves), the chosen one taken out a little.
#define SHELF_ROWS 3
static void view_shelf(float top)
{
    const int n = (int)s_view.size(), cols = SHELF_COLS, rows = (n + cols - 1) / cols;
    const float cw = 84, ch = 118, stepX = 112, rowH = 140, x0 = (UI_WIDTH - (cols - 1) * stepX - cw) * 0.5f;
    const float bx = x0 - 34, bw = (cols - 1) * stepX + cw + 68, by = top + 2, bh = SHELF_ROWS * rowH + 10;
    int firstRow = s_sel / cols - 1, r, c, k;
    if (firstRow > rows - SHELF_ROWS) firstRow = rows - SHELF_ROWS;
    if (firstRow < 0) firstRow = 0;
    // the bookcase: its back of dark wood with a faint grain, its sides, a shelf under each row
    UiShadow(bx, by + 10, bw, bh, 6, 30, D3DCOLOR_ARGB(160, 0, 0, 0));
    UiRoundRect(bx, by, bw, bh, 4, D3DCOLOR_ARGB(255, 66, 46, 32), D3DCOLOR_ARGB(255, 42, 29, 21));
    for (k = 0; k < 46; k++)
    {
        const float gx = bx + 10 + (float)((k * 7919) % 1000) / 1000.0f * (bw - 20);
        UiRect(gx, by + 6, 1.5f, bh - 12, D3DCOLOR_ARGB(18 + (k * 37) % 20, 20, 12, 8));
    }
    UiRect(bx, by, 12, bh, D3DCOLOR_ARGB(255, 52, 36, 25));
    UiRect(bx + bw - 12, by, 12, bh, D3DCOLOR_ARGB(255, 52, 36, 25));
    for (r = 0; r < SHELF_ROWS; r++)
    {
        const float py = by + 8 + r * rowH + ch + 6;
        UiRoundRect(bx, py, bw, 14, 2, D3DCOLOR_ARGB(255, 140, 98, 60), D3DCOLOR_ARGB(255, 104, 70, 44));
        UiRect(bx, py + 14, bw, 5, D3DCOLOR_ARGB(255, 34, 24, 17));
    }
    // the boxes: on their shelf, a thin shadow on their right; the chosen one last, taken out a little and bigger
    for (k = 0; k < 2; k++)
        for (r = 0; r < SHELF_ROWS; r++)
            for (c = 0; c < cols; c++)
            {
                const int i = (firstRow + r) * cols + c, sel = i == s_sel;
                const float py = by + 8 + r * rowH + ch + 6;
                float x, y, w, h;
                if (i >= n || sel != k) continue;
                if (sel)
                {
                    cover_fit(s_games[s_view[i]], x0 + c * stepX - cw * 0.12f, py - ch * 1.24f - 8, cw * 1.24f, ch * 1.24f, &x, &y, &w, &h);
                    UiShadow(x + 4, y + 10, w, h, 6, 22, D3DCOLOR_ARGB(190, 0, 0, 0));
                    draw_cover(s_games[s_view[i]], x, y, w, h, 0, 0);
                    UiRoundRing(x - 5, y - 5, w + 10, h + 10, 8, 3, AccentColor(255));
                }
                else
                {
                    cover_fit(s_games[s_view[i]], x0 + c * stepX, py - ch, cw, ch, &x, &y, &w, &h);
                    UiRect(x + w, y + 3, 6, h - 3, D3DCOLOR_ARGB(150, 16, 10, 6));
                    draw_cover(s_games[s_view[i]], x, y, w, h, 0.12f, 0);
                }
            }
    if (n) selected_line(s_games[s_view[s_sel]], bx + 12, by + bh + 22, UI_LEFT);
}

// The grid: eight across, 128 x 180.
static void view_grid(float top)
{
    const int n = (int)s_view.size(), cols = GRID_COLS;
    const float cw = 128.0f, chh = 180.0f, stepX = 148.0f, stepY = 214.0f;
    const float x0 = (UI_WIDTH - (cols - 1) * stepX - cw) * 0.5f;
    int selRow = s_sel / cols, first = selRow > 0 ? (selRow - 1) * cols : 0, i;
    for (i = first; i < n && i < first + cols * 2; i++)
    {
        const Game &g = s_games[s_view[i]];
        float cx = x0 + (i % cols) * stepX, cy = top + 18 + ((i - first) / cols) * stepY, x, y, w, h;
        cover_fit(g, cx, cy, cw, chh, &x, &y, &w, &h);
        draw_cover(g, x, y, w, h, i == s_sel ? 0.0f : 0.12f, 0);
        if (i == s_sel) UiRoundRing(x - 5, y - 5, w + 10, h + 10, 8, 3, AccentColor(255));
    }
    if (n) selected_line(s_games[s_view[s_sel]], 48, 612, UI_LEFT);
}

static void view_list(float top)
{
    const int n = (int)s_view.size(), rows = 10;
    int first = s_sel > rows - 3 ? s_sel - (rows - 3) : 0, i;
    char text[200];
    if (first > n - rows) first = n - rows > 0 ? n - rows : 0;
    UiPanel(48, top + 10, 512, rows * 45 + 16, 14);
    for (i = first; i < n && i < first + rows; i++)
    {
        const Game &g = s_games[s_view[i]];
        float y = top + 18 + (i - first) * 45.0f, x, cy, w, h;
        if (i == s_sel) DrawSelectRow(56, y, 496, 40);
        cover_fit(g, 72, y + 3, 26, 34, &x, &cy, &w, &h);
        draw_cover(g, x, cy, w, h, 0, 0);
        UiTextFit(i == s_sel ? UI_BOLD : UI_REGULAR, 15, 330, g.name, text, sizeof(text));
        UiText(i == s_sel ? UI_BOLD : UI_REGULAR, 15, 112, y + 20, g.hidden ? COL_DIM : COL_TEXT, text, UI_LEFT);
        UiText(UI_REGULAR, 12, 540, y + 20, COL_DIM, s_catNames[g.cat], UI_RIGHT);
    }
    if (n)
    {
        const Game &g = s_games[s_view[s_sel]];
        const char *rowsTxt[5][2];
        char tid[16], plays[16], ago[32];
        float x, y, w, h;
        int k;
        cover_fit(g, 600, top + 16, 230, 323, &x, &y, &w, &h);
        draw_cover(g, x, top + 16, w, h, 0, 0);
        UiTextWrap(UI_BOLD, 26, 380, 3, g.name, text, sizeof(text));
        UiTextShadowed(UI_BOLD, 26, 856, top + 36, COL_TEXT, text, UI_LEFT);
        _snprintf(tid, sizeof(tid) - 1, "%08X", g.titleId);
        tid[sizeof(tid) - 1] = 0;
        _snprintf(plays, sizeof(plays) - 1, "%d", g.plays);
        plays[sizeof(plays) - 1] = 0;
        format_ago(g.lastPlayed, ago, sizeof(ago));
        rowsTxt[0][0] = "Tipo"; rowsTxt[0][1] = g.kind == KIND_STFS ? (g.cat == CAT_ARCADE ? "Arcade" : "Games on Demand") : "Carpeta (XEX)";
        rowsTxt[1][0] = "Title ID"; rowsTxt[1][1] = tid;
        rowsTxt[2][0] = "Partidas"; rowsTxt[2][1] = plays;
        rowsTxt[3][0] = "\xC3\x9A" "ltima vez"; rowsTxt[3][1] = ago;
        rowsTxt[4][0] = "Favorito"; rowsTxt[4][1] = g.fav ? "S\xC3\xAD" : "No";
        for (k = 0; k < 5; k++)
        {
            UiText(UI_REGULAR, 14, 856, top + 150 + k * 32, COL_DIM, rowsTxt[k][0], UI_LEFT);
            UiText(UI_BOLD, 14, 1232, top + 150 + k * 32, COL_TEXT, rowsTxt[k][1], UI_RIGHT);
        }
        {
            const SsInfo *in = game_info(&g);
            if (in && in->score > 0) LLStars(856, top + 330, 16, in->score * 5, 1.0f);
            if (in) info_chips(in, 856, top + 366, 370);
        }
        _snprintf(text, sizeof(text) - 1, "%d / %d", s_sel + 1, n);
        text[sizeof(text) - 1] = 0;
        UiText(UI_REGULAR, 13, 856, top + 404, COL_DIM, text, UI_LEFT);
    }
}

static void view_spotlight(float top)
{
    const int n = (int)s_view.size();
    const Game &g = s_games[s_view[s_sel]];
    char text[200], ago[32];
    int first = s_sel > 4 ? s_sel - 4 : 0, i;
    float y;
    // the game's own picture is the background (bg_update); the words carry their own shadow; its cover big on the right
    {
        float cx, cy, cw, ch;
        // its foot above the strip's chosen cover (that one is 178 high, standing on y 628): 280 high at most
        const float bh = 628 - 178 - 12 - (top + 10) < 280 ? 628 - 178 - 12 - (top + 10) : 280;
        cover_fit(g, UI_WIDTH - 48 - bh * 0.71f, top + 10, bh * 0.71f, bh, &cx, &cy, &cw, &ch);
        draw_cover(g, cx, cy, cw, ch, 0, 0);
    }
    y = top + 70;
    UiTextWrap(UI_BOLD, 44, 860, 2, g.name, text, sizeof(text));
    UiTextShadowed(UI_BOLD, 44, 48, y, COL_TEXT, text, UI_LEFT);
    y += strchr(text, '\n') ? 120 : 60;
    format_ago(g.lastPlayed, ago, sizeof(ago));
    _snprintf(text, sizeof(text) - 1, "%s  " UI_CH_MIDDOT "  %d partidas  " UI_CH_MIDDOT "  %s%s", s_catNames[g.cat], g.plays, ago, g.fav ? "  " UI_CH_MIDDOT "  Favorito" : "");
    text[sizeof(text) - 1] = 0;
    UiText(UI_REGULAR, 16, 48, y, D3DCOLOR_ARGB(255, 210, 214, 225), text, UI_LEFT);
    y += 30;
    {
        const SsInfo *in = game_info(&g);
        if (in && in->score > 0) { LLStars(48, y, 16, in->score * 5, 1.0f); y += 30; }
        if (in && (in->genres || in->players[0])) { info_chips(in, 48, y, 700); y += 34; }
    }
    y += 6;
    UiRoundRect(48, y, 152, 44, UiPanelRadius(10), D3DCOLOR_ARGB(220, 40, 60, 110), D3DCOLOR_ARGB(220, 40, 60, 110));
    UiRoundRing(48, y, 152, 44, UiPanelRadius(10), 2, AccentColor(255));
    UiCircle(70, y + 22, 10, COL_GREEN);
    UiText(UI_BOLD, 12, 70, y + 22, D3DCOLOR_ARGB(255, 255, 255, 255), "A", UI_CENTER);
    UiText(UI_BOLD, 16, 90, y + 22, COL_TEXT, "Jugar", UI_LEFT);
    UiPanel(212, y, 148, 44, 10);
    UiCircle(234, y + 22, 10, D3DCOLOR_ARGB(255, 251, 192, 45));
    UiText(UI_BOLD, 12, 234, y + 22, D3DCOLOR_ARGB(255, 255, 255, 255), "Y", UI_CENTER);
    UiText(UI_BOLD, 16, 254, y + 22, COL_TEXT, "Detalles", UI_LEFT);
    {
        // the strip: the chosen game larger than the others, all standing on one line
        float sx = 48;
        for (i = first; i < n && i < first + 9 && sx < UI_WIDTH - 60; i++)
        {
            const Game &o = s_games[s_view[i]];
            const int sel = i == s_sel;
            const float bw = sel ? 126.0f : 100.0f, bh = sel ? 178.0f : 140.0f;
            float x, cy, w, h;
            cover_fit(o, sx, 628 - bh, bw, bh, &x, &cy, &w, &h);
            draw_cover(o, x, cy, w, h, sel ? 0.0f : 0.25f, 0);
            if (sel) UiRoundRing(x - 5, cy - 5, w + 10, h + 10, 9, 3, AccentColor(255));
            sx += bw + 18;
        }
    }
}

static void view_rows(float top)
{
    int r, k;
    float y = top + 6;
    rows_build();
    rows_sync();
    for (r = 0; r < 3; r++)
    {
        const std::vector<int> &row = s_rows[r];
        int pos = s_rowPos[r], first;
        if (row.empty()) continue;
        UiTextShadowed(UI_BOLD, 17, 48, y + 10, r == s_rowSel ? COL_TEXT : COL_DIM, s_rowNames[r], UI_LEFT);
        if (r == 0)
        {
            // cards: the cover and the name on a panel
            first = pos > 2 ? pos - 2 : 0;
            for (k = first; k < (int)row.size() && k < first + 4; k++)
            {
                const Game &g = s_games[s_view[row[k]]];
                float x = 48 + (k - first) * 300.0f, cx, cy, w, h;
                char name[96];
                UiPanel(x, y + 26, 284, 112, 10);
                cover_fit(g, x + 10, y + 32, 70, 100, &cx, &cy, &w, &h);
                draw_cover(g, cx, cy, w, h, 0, 0);
                UiTextWrap(UI_BOLD, 14, 180, 2, g.name, name, sizeof(name));
                UiText(UI_BOLD, 14, x + 92, y + 66, COL_TEXT, name, UI_LEFT);
                if (r == s_rowSel && k == pos) UiRoundRing(x - 4, y + 22, 292, 120, UiPanelRadius(12), 3, AccentColor(255));
            }
            y += 154;
        }
        else
        {
            first = pos > 5 ? pos - 5 : 0;
            for (k = first; k < (int)row.size() && k < first + 12; k++)
            {
                const Game &g = s_games[s_view[row[k]]];
                float x, cy, w, h;
                cover_fit(g, 48 + (k - first) * 102.0f, y + 26, 84, 118, &x, &cy, &w, &h);
                draw_cover(g, x, cy, w, h, r == s_rowSel && k == pos ? 0.0f : 0.15f, 0);
                if (r == s_rowSel && k == pos) UiRoundRing(x - 4, cy - 4, w + 8, h + 8, 7, 3, AccentColor(255));
            }
            y += 156;
        }
    }
}

// ---- More views: mosaic, cinema, wheel, compact list ----
static int game_genre_score(DWORD titleId, const char **genreEn, int *score);   // the search's index (below)

// A cover's picture filling a tile, darkened (the mosaic's tiles without a picture of their own).
static void tile_back(const Game &g, float x, float y, float w, float h, int dim)
{
    CoverTex *c = cover_find(g.titleId);
    if (c && c->tex) UiImageFill(c->tex, x, y, w, h, UiPanelRadius(10), (float)c->w, (float)c->h, D3DCOLOR_ARGB(255, 255, 255, 255));
    else UiRoundRect(x, y, w, h, UiPanelRadius(10), D3DCOLOR_ARGB(255, 40, 46, 70), D3DCOLOR_ARGB(255, 22, 26, 40));
    UiRoundRect(x, y, w, h, UiPanelRadius(10), D3DCOLOR_ARGB(dim, 6, 8, 14), D3DCOLOR_ARGB(dim + 40 > 255 ? 255 : dim + 40, 6, 8, 14));
}

// The selected game big (its own picture behind it), the next eight in tiles around it.
static void view_mosaic(float top)
{
    const int n = (int)s_view.size();
    static const float tiles[8][4] = {
        { 660, 0, 280, 160 }, { 952, 0, 280, 160 }, { 660, 172, 280, 158 }, { 952, 172, 280, 158 },
        { 48, 342, 290, 150 }, { 350, 342, 290, 150 }, { 660, 342, 280, 150 }, { 952, 342, 280, 150 } };
    const Game &g = s_games[s_view[s_sel]];
    const SsInfo *in = game_info(&g);
    char text[160];
    float x, y, w, h, bx = 48, by = top + 8, bw = 600, bh = 330;
    int k;
    {
        // a game with a picture of its own: a plain tile until it is read, then the picture fading in; the others
        // their cover filling the tile
        static DWORD modeTid = 0xFFFFFFFF;
        static int mode;
        if (modeTid != g.titleId) { modeTid = g.titleId; mode = bg_mode_of(g); }   // (a file check: once per game)
        if (s_bg.tex && s_bg.titleId == g.titleId && s_bg.mode == BG_PICTURE)
        {
            float in = (UiTime() - s_bg.at) / 0.3f;
            if (in > 1) in = 1;
            if (in < 1) UiRoundRect(bx, by, bw, bh, UiPanelRadius(12), D3DCOLOR_ARGB(255, 34, 40, 60), D3DCOLOR_ARGB(255, 18, 22, 34));
            UiImageFill(s_bg.tex, bx, by, bw, bh, UiPanelRadius(12), (float)s_bg.w, (float)s_bg.h, D3DCOLOR_ARGB((int)(255 * in), 255, 255, 255));
            UiRoundRect(bx, by, bw, bh, UiPanelRadius(12), D3DCOLOR_ARGB(40, 6, 8, 14), D3DCOLOR_ARGB(200, 6, 8, 14));
        }
        else if (mode == BG_PICTURE) UiRoundRect(bx, by, bw, bh, UiPanelRadius(12), D3DCOLOR_ARGB(255, 34, 40, 60), D3DCOLOR_ARGB(255, 18, 22, 34));
        else tile_back(g, bx, by, bw, bh, 120);
    }
    cover_fit(g, bx + 14, by + bh - 214, 150, 200, &x, &y, &w, &h);
    draw_cover(g, x, y, w, h, 0, 0);
    info_meta(&g, in, text, sizeof(text));
    UiTextFit(UI_REGULAR, 14, 400, text, text, sizeof(text));
    UiTextShadowed(UI_REGULAR, 14, x + w + 18, by + bh - 92, D3DCOLOR_ARGB(255, 220, 224, 232), text, UI_LEFT);
    if (in && in->score > 0) LLStars(x + w + 18, by + bh - 64, 16, in->score * 5, 1.0f);
    UiTextFit(UI_BOLD, 22, 400, g.name, text, sizeof(text));
    UiTextShadowed(UI_BOLD, 22, x + w + 18, by + bh - 32, COL_TEXT, text, UI_LEFT);
    UiRoundRing(bx - 4, by - 4, bw + 8, bh + 8, UiPanelRadius(14), 3, AccentColor(255));
    for (k = 0; k < 8 && s_sel + 1 + k < n; k++)
    {
        const Game &o = s_games[s_view[s_sel + 1 + k]];
        const float tx = tiles[k][0], ty = top + 8 + tiles[k][1], tw = tiles[k][2], th = tiles[k][3];
        float cx, cy, cw, ch;
        tile_back(o, tx, ty, tw, th, 160);
        cover_fit(o, tx + 12, ty + th * 0.36f - 12, th * 0.64f * 0.71f, th * 0.64f, &cx, &cy, &cw, &ch);
        draw_cover(o, cx, cy, cw, ch, 0, 0);
        UiTextWrap(UI_BOLD, 14, tw - cw - 40, 2, o.name, text, sizeof(text));
        UiTextShadowed(UI_BOLD, 14, cx + cw + 14, ty + th - 30, COL_TEXT, text, UI_LEFT);
    }
}

#define CINEMA_PH 330.0f
static float library_top(void) { return 111.0f; }
static DWORD s_cineModeTid = 0xFFFFFFFF;
static int s_cineMode;
static int cinema_mode(const Game &g)
{
    if (s_cineModeTid != g.titleId) { s_cineModeTid = g.titleId; s_cineMode = bg_mode_of(g); }   // (a file check: once per game)
    return s_cineMode;
}

// The soft cover covers the whole screen now (the usual background need not be drawn under it).
static int cinema_soft_whole(void)
{
    const Game &g = s_games[s_view[s_sel]];
    return cinema_mode(g) != BG_PICTURE && s_cine.tex && s_cine.titleId == g.titleId && UiTime() - s_cine.at >= 0.3f;
}

// Over the usual background (draw_background: the game's fan art over the whole screen with Ajustes > Fondo de cada
// juego's darkening, blur, slow pan, animated background over it, transitions): for a game without a picture of its
// own, its cover very blurred, given the same treatment; then the header's and the strip's dark parts.
static void cinema_back(void)
{
    const Game &g = s_games[s_view[s_sel]];
    const float sy = library_top() + 4 + CINEMA_PH;
    static DWORD restTid, restAt;
    if (restTid != g.titleId) { restTid = g.titleId; restAt = GetTickCount(); }
    if (cinema_mode(g) != BG_PICTURE)
    {
        if (s_cine.titleId != g.titleId && s_cine.asked != g.titleId && GetTickCount() - restAt > 150)
        {
            s_cine.asked = g.titleId;
            TexRequest(g.titleId, TEX_CINEMA, 0, 0);
        }
        if (s_cine.tex && s_cine.titleId == g.titleId)
        {
            float in = (UiTime() - s_cine.at) / 0.3f;
            if (in > 1) in = 1;
            if (g_settings.kenBurns)
            {
                // the slow pan and zoom of the pictures (bg_draw_one's), never showing an edge
                const float t = UiTime() - s_cine.at, k = 1.12f;
                const float dx = sinf(t * 0.06f) * UI_WIDTH * 0.045f, dy = cosf(t * 0.045f) * UI_HEIGHT * 0.04f;
                UiImage(s_cine.tex, (UI_WIDTH - UI_WIDTH * k) * 0.5f + dx, (UI_HEIGHT - UI_HEIGHT * k) * 0.5f + dy, UI_WIDTH * k, UI_HEIGHT * k, 0,
                        D3DCOLOR_ARGB((int)(255 * in), 255, 255, 255));
            }
            else UiImage(s_cine.tex, -30, -20, UI_WIDTH + 60, UI_HEIGHT + 40, 0, D3DCOLOR_ARGB((int)(255 * in), 255, 255, 255));
            if (g_settings.bgDim) UiRect(0, 0, UI_WIDTH, UI_HEIGHT, D3DCOLOR_ARGB((int)(255 * in * g_settings.bgDim / 100), 6, 8, 14));
            if (g_settings.fxOver)
            {
                FxSetOpacity((int)((g_settings.fxOver == 1 ? 35 : 75) * in));
                FxDraw();
                FxSetOpacity(100);
            }
        }
    }
    // the header and the band readable over it; dark from the name down (the strip, the prompts)
    UiRoundRect(0, 0, UI_WIDTH, 150, 0, D3DCOLOR_ARGB(150, 0, 0, 0), D3DCOLOR_ARGB(0, 0, 0, 0));
    UiRoundRect(0, sy - 170, UI_WIDTH, 170, 0, D3DCOLOR_ARGB(0, 0, 0, 0), D3DCOLOR_ARGB(170, 0, 0, 0));
    UiRect(0, sy, UI_WIDTH, UI_HEIGHT - sy, D3DCOLOR_ARGB(170, 0, 0, 0));
}

// Its cover over the picture, the name and facts, a strip of covers below (the picture: cinema_back, before the header).
static void view_cinema(float top)
{
    const int n = (int)s_view.size();
    const Game &g = s_games[s_view[s_sel]];
    const SsInfo *in = game_info(&g);
    const float py = top + 4, ph = CINEMA_PH, sy = py + ph;
    char text[160];
    float x, y, w, h;
    int first = s_sel > 5 ? s_sel - 5 : 0, k;
    cover_fit(g, 60, sy - 232, 156, 220, &x, &y, &w, &h);
    draw_cover(g, x, y, w, h, 0, 0);
    UiTextFit(UI_BOLD, 32, 900, g.name, text, sizeof(text));
    UiTextShadowed(UI_BOLD, 32, 240, sy - 92, COL_TEXT, text, UI_LEFT);
    info_meta(&g, in, text, sizeof(text));
    UiTextFit(UI_REGULAR, 15, 900, text, text, sizeof(text));
    UiText(UI_REGULAR, 15, 240, sy - 56, D3DCOLOR_ARGB(255, 220, 224, 232), text, UI_LEFT);
    if (in && in->score > 0) LLStars(240, sy - 28, 15, in->score * 5, 1.0f);
    // the strip: over the picture's dark foot (cinema_back), ending above the prompts' line
    for (k = first; k < n && k < first + 12; k++)
    {
        const Game &o = s_games[s_view[k]];
        float ox, oy, ow, oh;
        cover_fit(o, 60 + (k - first) * 98.0f, sy + 10, 64, 90, &ox, &oy, &ow, &oh);
        draw_cover(o, ox, oy, ow, oh, k == s_sel ? 0.0f : 0.25f, 0);
        if (k == s_sel) UiRoundRing(ox - 3, oy - 3, ow + 6, oh + 6, 6, 3, AccentColor(255));
    }
}

// The covers on an arc turning round the selection (s_pos glides it), tilted as they go.
static void view_wheel(float top)
{
    const int n = (int)s_view.size();
    const float cx = UI_WIDTH * 0.5f, cy = top + 900, R = 720;
    int order[16], count = 0, k;
    (void)top;
    for (k = 5; k >= 1; k--)
    {
        if (s_sel - k >= 0) order[count++] = s_sel - k;
        if (s_sel + k < n) order[count++] = s_sel + k;
    }
    order[count++] = s_sel;
    for (k = 0; k < count; k++)
    {
        const Game &g = s_games[s_view[order[k]]];
        CoverTex *c = cover_find(g.titleId);
        const float off = order[k] - s_pos, ang = (90.0f - off * 10.0f) * 3.14159265f / 180.0f, sc = 1.0f - fabsf(off) * 0.07f;
        const float px = cx + R * cosf(ang), py = cy - R * sinf(ang), w = 150 * sc, h = c && c->tex ? w * c->h / c->w : w * 1.41f;
        if (fabsf(off) > 5.5f) continue;
        if (c && c->tex)
        {
            // the cover's corners turned by the arc's angle round its middle
            const float t = off * 10.0f * 3.14159265f / 180.0f, co = cosf(t), si = sinf(t), hw = w * 0.5f, hh = h * 0.5f;
            const int v = off == 0 ? 255 : (int)(255 * (0.75f - 0.06f * fabsf(off)));
            float q[8];
            q[0] = px + (-hw * co - -hh * si); q[1] = py + (-hw * si + -hh * co);
            q[2] = px + (hw * co - -hh * si);  q[3] = py + (hw * si + -hh * co);
            q[4] = px + (-hw * co - hh * si);  q[5] = py + (-hw * si + hh * co);
            q[6] = px + (hw * co - hh * si);   q[7] = py + (hw * si + hh * co);
            UiImageQuad(c->tex, q, 0, 0, 1, 1, D3DCOLOR_ARGB(255, v, v, v));
        }
        else draw_cover(g, px - w * 0.5f, py - h * 0.5f, w, h, fabsf(off) < 0.01f ? 0.0f : 0.3f, 0);
        if (order[k] == s_sel && fabsf(off) < 0.3f) UiRoundRing(px - w * 0.5f - 5, py - h * 0.5f - 5, w + 10, h + 10, 8, 3, AccentColor(255));
    }
    selected_line(s_games[s_view[s_sel]], UI_WIDTH * 0.5f, 570, UI_CENTER);
}

// Two columns of names, ten each, with the genre's symbol and the score; the cover big on the right.
static void view_compact(float top)
{
    const int n = (int)s_view.size(), page = s_sel / 20;
    char text[160];
    int k;
    for (k = page * 20; k < n && k < page * 20 + 20; k++)
    {
        const Game &g = s_games[s_view[k]];
        const int col = (k - page * 20) / 10, row = (k - page * 20) % 10;
        const float x = 48 + col * 420.0f, y = top + 14 + row * 46.0f;
        const char *en = NULL;
        int score = 0;
        if (k == s_sel) DrawSelectRow(x, y, 404, 40);
        if (game_genre_score(g.titleId, &en, &score) && en && en[0]) LLGenreIcon(en, x + 16, y + 20, COL_DIM, AccentColor(255));
        else UiCircle(x + 22, y + 20, 4, COL_LINE);
        UiTextFit(k == s_sel ? UI_BOLD : UI_REGULAR, 15, 300, g.name, text, sizeof(text));
        UiText(k == s_sel ? UI_BOLD : UI_REGULAR, 15, x + 40, y + 20, g.hidden ? COL_DIM : COL_TEXT, text, UI_LEFT);
        if (score > 0)
        {
            _snprintf(text, sizeof(text) - 1, "%.1f", score / 4.0f);
            text[sizeof(text) - 1] = 0;
            UiText(UI_BOLD, 12, x + 392, y + 20, D3DCOLOR_ARGB(255, 255, 205, 70), text, UI_RIGHT);
        }
    }
    {
        const Game &g = s_games[s_view[s_sel]];
        float x, y, w, h;
        cover_fit(g, 900, top + 14, 300, 421, &x, &y, &w, &h);
        draw_cover(g, x, top + 14, w, h, 0, 0);
        _snprintf(text, sizeof(text) - 1, "%d / %d", s_sel + 1, n);
        text[sizeof(text) - 1] = 0;
        UiText(UI_REGULAR, 13, 900, top + 456, COL_DIM, text, UI_LEFT);
    }
}

static void draw_library(void)
{
    int n = (int)s_view.size();
    const float top = 111;
    char status[96];
    OnlineGet(&s_band);   // (the header's "en línea" pill)
    if (!n)
    {
        LibStatus st;
        LibGetStatus(&st);
        UiText(UI_BOLD, 26, UI_WIDTH * 0.5f, 340, COL_TEXT,
               st.phase == LIB_SCANNING ? "Buscando juegos" UI_CH_ELLIPSIS : s_tab == TAB_ALL ? "No se encontraron juegos" : "Nada en esta pesta\xC3\xB1" "a",
               UI_CENTER);
        UiText(UI_REGULAR, 16, UI_WIDTH * 0.5f, 376, COL_DIM,
               s_tab == TAB_ALL ? "Agrega carpetas en START > Escanear y scrapear" : "LB / RB para cambiar de pesta\xC3\xB1" "a", UI_CENTER);
    }
    else
        switch (g_settings.view)
        {
        case VIEW_GRID: view_grid(top); break;
        case VIEW_LIST: view_list(top); break;
        case VIEW_SPOTLIGHT: view_spotlight(top); break;
        case VIEW_SHELF: view_shelf(top); break;
        case VIEW_ROWS: view_rows(top); break;
        case VIEW_MOSAIC: view_mosaic(top); break;
        case VIEW_CINEMA: view_cinema(top); break;
        case VIEW_WHEEL: view_wheel(top); break;
        case VIEW_COMPACT: view_compact(top); break;
        default: view_carousel(300.0f); break;
        }
    status_line(status, sizeof(status));
    trigger_bar();
    DrawFooter("A:Jugar|Y:Detalles|X:Favorito|BACK:Vista|START:Ajustes", status[0] ? status : NULL);
}

// The details: the cover, the name and facts, four big buttons (Jugar, Favorito, Personalizar, Más; left / right, A),
// the description and how much it was played. The technical facts: Más > Información técnica (a card).
enum { DET_PLAY = 0, DET_FAV, DET_LOOK, DET_MORE, DET_COUNT };
static int s_detSel, s_detInfo;

static void details_open(void) { s_detSel = DET_PLAY; s_detInfo = 0; }

static void details_info_draw(const Game *g)
{
    char tid[16], cover[48], pathFit[200], ago[32];
    CoverTex *c = cover_find(g->titleId);
    const char *rows[6][2];
    const float w = 640, h = 330, x = (UI_WIDTH - w) * 0.5f, y = (UI_HEIGHT - h) * 0.5f;
    int i;
    _snprintf(tid, sizeof(tid) - 1, "%08X", g->titleId);
    tid[sizeof(tid) - 1] = 0;
    format_ago(g->lastPlayed, ago, sizeof(ago));
    _snprintf(cover, sizeof(cover) - 1, "%s", g->coverLocked ? "Elegida a mano" : c && c->tex ? "Encontrada" : g->scraped == SCRAPE_MISSING ? "No encontrada" :
                                              g->scraped == SCRAPE_NONE ? "Pendiente" : "Encontrada");
    cover[sizeof(cover) - 1] = 0;
    UiTextFit(UI_BOLD, 14, 420, g->path, pathFit, sizeof(pathFit));
    rows[0][0] = "Title ID"; rows[0][1] = tid;
    rows[1][0] = "Carpeta"; rows[1][1] = pathFit;
    rows[2][0] = "Tipo"; rows[2][1] = GamesIsDisc(g) ? "Disco (en la bandeja)" : g->kind == KIND_STFS ? (g->cat == CAT_ARCADE ? "Arcade (STFS)" : "Games on Demand") : "Carpeta (XEX)";
    rows[3][0] = "Categor\xC3\xAD" "a"; rows[3][1] = s_catNames[g->cat];
    rows[4][0] = "\xC3\x9A" "ltima vez"; rows[4][1] = ago;
    rows[5][0] = "Portada"; rows[5][1] = cover;
    UiRect(0, 0, UI_WIDTH, UI_HEIGHT, D3DCOLOR_ARGB(150, 4, 5, 10));
    UiShadow(x, y + 12, w, h, 18, 40, D3DCOLOR_ARGB(170, 0, 0, 0));
    UiRoundRect(x, y, w, h, UiPanelRadius(18), D3DCOLOR_ARGB(250, 26, 30, 44), D3DCOLOR_ARGB(250, 20, 23, 34));
    UiRoundRing(x, y, w, h, UiPanelRadius(18), 1.5f, AccentColor(160));
    UiText(UI_BOLD, 22, x + 30, y + 36, COL_TEXT, "Informaci\xC3\xB3n t\xC3\xA9" "cnica", UI_LEFT);
    for (i = 0; i < 6; i++)
    {
        const float ry = y + 84 + i * 40.0f;
        UiText(UI_REGULAR, 15, x + 30, ry, COL_DIM, rows[i][0], UI_LEFT);
        UiText(UI_BOLD, 15, x + w - 30, ry, COL_TEXT, rows[i][1], UI_RIGHT);
    }
    DrawFooter("B:Cerrar", NULL);
}

// The details' input when no options are open: 1 when B leaves them.
static int details_input(IDirect3DDevice9 *dev, Game *g, WORD b)
{
    if (s_detInfo) { if (b & (XINPUT_GAMEPAD_B | XINPUT_GAMEPAD_A)) s_detInfo = 0; return 0; }
    if (b & XINPUT_GAMEPAD_B) return 1;
    if (b & XINPUT_GAMEPAD_DPAD_RIGHT) { if (s_detSel + 1 < DET_COUNT) s_detSel++; }
    if (b & XINPUT_GAMEPAD_DPAD_LEFT) { if (s_detSel > 0) s_detSel--; }
    // (the old shortcuts still work: Y favourite, X the options)
    if (b & XINPUT_GAMEPAD_Y) { s_detSel = DET_FAV; b |= XINPUT_GAMEPAD_A; }
    if (b & XINPUT_GAMEPAD_X) { GameOptsOpenGroup(g, GOGROUP_MORE); return 0; }
    if (!(b & XINPUT_GAMEPAD_A)) return 0;
    switch (s_detSel)
    {
    case DET_PLAY: launch(dev, g); break;
    case DET_FAV:
        g->fav = !g->fav;
        xb_audio_ui_sound_instead(g->fav ? XB_SFX_FAV_ON : XB_SFX_FAV_OFF);
        Toast(g->fav ? "A\xC3\xB1" "adido a favoritos" : "Quitado de favoritos");
        GamesSave(s_games);
        break;
    case DET_LOOK: GameOptsOpenGroup(g, GOGROUP_LOOK); break;
    case DET_MORE: GameOptsOpenGroup(g, GOGROUP_MORE); break;
    }
    return 0;
}

static void details_button(int i, float x, float y, float w, float h, const char *label, const Game *g)
{
    const int sel = i == s_detSel && !GameOptsActive() && !s_detInfo;
    const float cx = x + w * 0.5f, cy = y + 42;
    if (i == DET_PLAY)
    {
        const D3DCOLOR gr = sel ? D3DCOLOR_ARGB(250, 52, 172, 88) : D3DCOLOR_ARGB(230, 40, 130, 70);
        UiRoundRect(x, y, w, h, UiPanelRadius(16), gr, gr);
    }
    else UiRoundRect(x, y, w, h, UiPanelRadius(16), D3DCOLOR_ARGB(sel ? 245 : 215, 34, 38, 54), D3DCOLOR_ARGB(sel ? 245 : 215, 28, 32, 46));
    if (sel) UiRoundRing(x, y, w, h, UiPanelRadius(16), 3, D3DCOLOR_ARGB(255, 255, 255, 255));
    else if (i != DET_PLAY) UiRoundRing(x, y, w, h, UiPanelRadius(16), 1, D3DCOLOR_ARGB(70, 255, 255, 255));
    switch (i)
    {
    case DET_PLAY:
        UiSetScale(cx, cy, 1.9f);
        LLIcon(UI_ICON_PLAY, cx, cy, D3DCOLOR_ARGB(255, 255, 255, 255));
        UiSetScale(0, 0, 1);
        break;
    case DET_FAV:
        UiSetScale(cx, cy, 1.6f);
        LLIconCol(UI_ICON_HEART, cx, cy, sel || g->fav);
        UiSetScale(0, 0, 1);
        break;
    case DET_LOOK:
        UiSetScale(cx, cy, 1.6f);
        LLIconCol(UI_ICON_PALETTE, cx, cy, sel);
        UiSetScale(0, 0, 1);
        break;
    default:
        UiCircle(cx - 13, cy, 4, COL_TEXT);
        UiCircle(cx, cy, 4, COL_TEXT);
        UiCircle(cx + 13, cy, 4, COL_TEXT);
        break;
    }
    UiText(UI_BOLD, 15, cx, y + h - 24, COL_TEXT, label, UI_CENTER);
}

static void draw_details(void)
{
    Game *g = selected();
    const SsInfo *in;
    char text[300], fit[200], ago[32];
    float ty, x, y, w, h;
    int i;
    if (!g) return;
    in = game_info(g);
    cover_fit(*g, 60, 110, 250, 354, &x, &y, &w, &h);
    draw_cover(*g, x, y, w, h, 0, 0);

    // the name; year, developer, publisher; the stars, the genre, the players
    UiTextFit(UI_BOLD, 38, 820, g->name, fit, sizeof(fit));
    UiTextShadowed(UI_BOLD, 38, 350, 140, COL_TEXT, fit, UI_LEFT);
    info_meta(g, in, text, sizeof(text));
    UiTextFit(UI_REGULAR, 16, 820, text, fit, sizeof(fit));
    UiText(UI_REGULAR, 16, 350, 180, D3DCOLOR_ARGB(255, 210, 214, 225), fit, UI_LEFT);
    ty = 212;
    {
        float sx = 350;
        if (in && in->score > 0)
        {
            float sw = LLStars(sx, ty, 16, in->score * 5, 1.0f);
            _snprintf(text, sizeof(text) - 1, "%.1f", in->score / 4.0f);
            text[sizeof(text) - 1] = 0;
            sx += sw + 8 + UiText(UI_BOLD, 14, sx + sw + 8, ty, COL_DIM, text, UI_LEFT) + 16;
        }
        if (in && (in->genres || in->players[0])) info_chips(in, sx, ty, 600);
    }

    // the four buttons
    {
        static const char *const labels[DET_COUNT] = { "Jugar", "Favorito", "Personalizar", "M\xC3\xA1s" };
        for (i = 0; i < DET_COUNT; i++)
            details_button(i, 350 + i * 142.0f, 250, 128, 110, i == DET_FAV && g->fav ? "En favoritos" : labels[i], g);
    }

    // the description (the names' language when translating), how much it was played
    {
        static char wrapped[2400];
        const char *desc = in ? SsDescription(in, SettingsDescLang(&g_settings)) : "";
        if (desc[0])
        {
            UiTextWrap(UI_REGULAR, 15, 820, 5, desc, wrapped, sizeof(wrapped));
            UiTextShadowed(UI_REGULAR, 15, 350, 400, D3DCOLOR_ARGB(255, 214, 218, 228), wrapped, UI_LEFT);
        }
        else UiText(UI_REGULAR, 14, 350, 400, COL_DIM, in ? "Sin descripci\xC3\xB3n en ScreenScraper" : "Sin informaci\xC3\xB3n todav\xC3\xAD" "a", UI_LEFT);
        format_ago(g->lastPlayed, ago, sizeof(ago));
        if (g->plays) _snprintf(text, sizeof(text) - 1, "Jugado %d %s  " UI_CH_MIDDOT "  %s", g->plays, g->plays == 1 ? "vez" : "veces", ago);
        else _snprintf(text, sizeof(text) - 1, "Todav\xC3\xAD" "a no lo has jugado desde LAUNCH");
        text[sizeof(text) - 1] = 0;
        UiText(UI_REGULAR, 13, 350, 540, COL_DIM, text, UI_LEFT);
    }
    if (s_detInfo) details_info_draw(g);
    else if (!GameOptsActive()) DrawFooter("A:Elegir|DPAD:Moverse|B:Volver", NULL);
}

// ---- Fans (Ventiladores y temperatura) ----
static const int s_fanProfiles[4][2] = { { 50, 50 }, { 65, 70 }, { 80, 85 }, { 100, 100 } };
static const char *const s_fanProfileNames[5] = { "Silencioso", "Normal", "Juego", "M\xC3\xA1ximo", "Personalizado" };
static float s_tempHist[300][2];  // the last five minutes, one a second: CPU, GPU
static int s_tempCount, s_tempPos;
static float s_tempNow[3];
static DWORD s_tempAt;
static int s_fanHot;              // the safety's full speed on
static int s_fanSel;

static void fan_apply(void)
{
    if (s_fanHot) { FanSet(100, 100); return; }
    if (g_settings.fanMode) FanSet(g_settings.fanCpu, g_settings.fanGpu);
    else FanAuto();
}

// Once a second: the temperatures' history, and the safety (manual speeds: full speed from the warning, back 5 below it).
static void temps_tick(void)
{
    float cpu = 0, gpu = 0, mem = 0;
    if (GetTickCount() - s_tempAt < 1000) return;
    s_tempAt = GetTickCount();
    if (!UiTemperatures(1, &cpu, &gpu, &mem)) return;
    s_tempNow[0] = cpu; s_tempNow[1] = gpu; s_tempNow[2] = mem;
    s_tempHist[s_tempPos][0] = cpu;
    s_tempHist[s_tempPos][1] = gpu;
    s_tempPos = (s_tempPos + 1) % 300;
    if (s_tempCount < 300) s_tempCount++;
    if (!g_settings.fanMode || !g_settings.fanSafety) { s_fanHot = 0; return; }
    if (!s_fanHot && (cpu >= g_settings.tempWarn || gpu >= g_settings.tempWarn))
    {
        s_fanHot = 1;
        fan_apply();
        Toast("Temperatura alta: ventiladores al 100 %");
    }
    else if (s_fanHot && cpu < g_settings.tempWarn - 5 && gpu < g_settings.tempWarn - 5)
    {
        s_fanHot = 0;
        fan_apply();
    }
}

// The fans as the console leaves LAUNCH (a game, a dashboard): back to the SMC's own control when asked.
static void fans_on_exit(void)
{
    if (g_settings.fanMode && g_settings.fanRestore) FanAuto();
}

enum { FAN_MODE = 0, FAN_PROFILE, FAN_CPU, FAN_GPU, FAN_SAFETY, FAN_RESTORE, FAN_ATSTART, FAN_ROWS };

static const char *const s_fanRowNames[FAN_ROWS] = { "Control", "Perfil", "Velocidad del ventilador", "Ventilador GPU", "Seguridad", "Al salir de LAUNCH",
                                                     "Aplicar al iniciar" };
static const unsigned char s_fanRowIcons[FAN_ROWS] = { UI_ICON_SLIDERS, UI_ICON_LIST, UI_ICON_CHART, UI_ICON_CHART, UI_ICON_POWER, UI_ICON_RESET,
                                                       UI_ICON_PLAY };

static const char *const s_fanRowHelp[FAN_ROWS] = {
    "Control de la consola (autom\xC3\xA1tico) o manual con las velocidades de abajo.",
    "Velocidades preparadas: silencio, normal, juego o m\xC3\xA1ximo. Propio usa las tuyas.",
    "La velocidad de los ventiladores de la consola en modo manual (los dos a la vez).",
    "La velocidad del ventilador de la gr\xC3\xA1" "fica (GPU) en modo manual.",
    "Pone los ventiladores al 100 % si se llega al aviso de temperatura (solo en manual).",
    "Devolver el control a la consola al salir de LAUNCH o al arrancar un juego.",
    "Poner las velocidades manuales cada vez que se abre LAUNCH.",
};
static int temp_shown(float c) { return (int)((g_settings.tempUnit ? c * 9 / 5 + 32 : c) + 0.5f); }

int FanRowCount(void) { return FAN_ROWS; }
const char *FanRowName(int row) { return row >= 0 && row < FAN_ROWS ? s_fanRowNames[row] : ""; }
unsigned char FanRowIcon(int row) { return row >= 0 && row < FAN_ROWS ? s_fanRowIcons[row] : 0; }
const char *FanRowHelp(int row) { return row >= 0 && row < FAN_ROWS ? s_fanRowHelp[row] : ""; }

void FanRowChange(int row, int dir)
{
    Settings *s = &g_settings;
    switch (row)
    {
    case FAN_MODE: s->fanMode = !s->fanMode; break;
    case FAN_PROFILE:
        s->fanProfile = (s->fanProfile + (dir > 0 ? 1 : 3)) % 4;
        s->fanCpu = s_fanProfiles[s->fanProfile][0];
        s->fanGpu = s_fanProfiles[s->fanProfile][1];
        s->fanMode = 1;
        break;
    case FAN_CPU: s->fanCpu += dir * 5; s->fanGpu = s->fanCpu; s->fanProfile = 4; s->fanMode = 1; break;   // one speed: both fans
    case FAN_GPU: s->fanGpu += dir * 5; s->fanProfile = 4; s->fanMode = 1; break;
    case FAN_SAFETY: s->fanSafety = !s->fanSafety; break;
    case FAN_RESTORE: s->fanRestore = !s->fanRestore; break;
    case FAN_ATSTART: s->fanAtStart = !s->fanAtStart; break;
    }
    if (s->fanCpu < FAN_MIN) s->fanCpu = FAN_MIN;
    if (s->fanCpu > 100) s->fanCpu = 100;
    if (s->fanGpu < FAN_MIN) s->fanGpu = FAN_MIN;
    if (s->fanGpu > 100) s->fanGpu = 100;
    if (row == FAN_CPU) s->fanGpu = s->fanCpu;
    if (row <= FAN_GPU) fan_apply();
}

void FanRowValue(int row, char *value, int size, float *bar)
{
    const Settings *s = &g_settings;
    *bar = -1;
    switch (row)
    {
    case FAN_MODE: _snprintf(value, size - 1, "%s", s->fanMode ? "Manual" : "Autom\xC3\xA1tico (la consola)"); break;
    case FAN_PROFILE:
        if (s->fanProfile < 4) _snprintf(value, size - 1, "%s (%d %%)", s_fanProfileNames[s->fanProfile], s_fanProfiles[s->fanProfile][0]);
        else _snprintf(value, size - 1, "%s", s_fanProfileNames[4]);
        break;
    case FAN_CPU: _snprintf(value, size - 1, "%d %%", s->fanCpu); if (s->fanMode) *bar = s->fanCpu / 100.0f; break;
    case FAN_GPU: _snprintf(value, size - 1, "%d %%", s->fanGpu); if (s->fanMode) *bar = s->fanGpu / 100.0f; break;
    case FAN_SAFETY:
        if (s->fanSafety) _snprintf(value, size - 1, "Al llegar a %d %s: 100 %%", temp_shown((float)s->tempWarn), s->tempUnit ? "F" : "C");
        else _snprintf(value, size - 1, "Apagada");
        break;
    case FAN_RESTORE: _snprintf(value, size - 1, "%s", s->fanRestore ? "Volver a autom\xC3\xA1tico" : "Mantener"); break;
    default: _snprintf(value, size - 1, "%s", s->fanAtStart ? "S\xC3\xAD" : "No"); break;
    }
    value[size - 1] = 0;
}

void FanTemps(float *now3)
{
    now3[0] = s_tempNow[0];
    now3[1] = s_tempNow[1];
    now3[2] = s_tempNow[2];
}

const char *FanStatusLine(int *hot)
{
    static char text[96];
    *hot = s_fanHot;
    if (s_fanHot) strcpy(text, "Ventiladores al 100 % (temperatura alta)");
    else if (g_settings.fanMode) _snprintf(text, sizeof(text) - 1, "Ventilador CPU %d %%  " UI_CH_MIDDOT "  GPU %d %%  (manual)", g_settings.fanCpu, g_settings.fanGpu);
    else strcpy(text, "Control autom\xC3\xA1tico de la consola");
    text[sizeof(text) - 1] = 0;
    return text;
}

// The last five minutes: CPU green, GPU yellow, the warning's red line.
void FanGraphDraw(float gx, float gy, float gw, float gh)
{
    static float pts[600];
    int k, n = s_tempCount;
    UiRoundRect(gx, gy, gw, gh, UiPanelRadius(12), COL_PANEL2, COL_PANEL2);
    {
        const float wy = gy + gh - 10 - (g_settings.tempWarn - 30) * (gh - 20) / 60.0f;
        char t[16];
        UiRect(gx + 10, wy, gw - 20, 1, D3DCOLOR_ARGB(200, 240, 90, 80));
        _snprintf(t, sizeof(t) - 1, "%d %s", temp_shown((float)g_settings.tempWarn), g_settings.tempUnit ? "F" : "C");
        t[sizeof(t) - 1] = 0;
        UiText(UI_BOLD, 11, gx + gw - 12, wy - 8, D3DCOLOR_ARGB(255, 240, 90, 80), t, UI_RIGHT);
    }
    for (k = 0; k < 2 && n > 1; k++)
    {
        int j;
        for (j = 0; j < n; j++)
        {
            const float v = s_tempHist[(s_tempPos - n + j + 300) % 300][k];
            const float c = v < 30 ? 30.0f : v > 90 ? 90.0f : v;
            pts[j * 2] = gx + 10 + (gw - 20) * j / 299.0f;
            pts[j * 2 + 1] = gy + gh - 10 - (c - 30) * (gh - 20) / 60.0f;
        }
        UiPolyline(pts, n, 2.5f, 1.0f, k ? D3DCOLOR_ARGB(255, 245, 190, 70) : D3DCOLOR_ARGB(255, 110, 205, 120));
    }
}

// ---- Search (START > Buscar, or the right stick's button) ----
struct SearchInfo { DWORD titleId; char dev[64], pub[64], genre[48], genreEn[48]; int score; };
static std::vector<SearchInfo> s_searchIndex;   // ScreenScraper's developer and genre of each game (built on a thread)
static volatile LONG s_searchIndexReady;
static char s_search[64];
static int s_searchField, s_searchSel;
static std::vector<int> s_searchHits;           // s_games indices
static XOVERLAPPED s_searchOv;
static WCHAR s_searchW[64];
static int s_searchKb;
static char s_searchRecent[5][64];
static const char *const s_searchFields[4] = { "Nombre", "Desarrolladora", "G\xC3\xA9nero", "Title ID" };

static DWORD WINAPI search_index_thread(LPVOID p)
{
    std::vector<DWORD> *ids = (std::vector<DWORD> *)p;
    static SsInfo info;
    int i;
    for (i = 0; i < (int)ids->size(); i++)
    {
        SearchInfo si;
        memset(&si, 0, sizeof(si));
        si.titleId = (*ids)[i];
        if (SsCached(si.titleId, &info))
        {
            const char *en = NULL, *g = SsGenre(&info, SettingsDescLang(&g_settings), &en);
            strncpy(si.dev, info.developer, sizeof(si.dev) - 1);
            strncpy(si.pub, info.publisher, sizeof(si.pub) - 1);
            strncpy(si.genre, g, sizeof(si.genre) - 1);
            if (en) strncpy(si.genreEn, en, sizeof(si.genreEn) - 1);
            si.score = info.score;
        }
        s_searchIndex.push_back(si);
    }
    delete ids;
    InterlockedExchange(&s_searchIndexReady, 1);
    return 0;
}

static void search_index_build(void)
{
    std::vector<DWORD> *ids = new std::vector<DWORD>;
    HANDLE t;
    int i;
    s_searchIndex.clear();
    InterlockedExchange(&s_searchIndexReady, 0);
    for (i = 0; i < (int)s_games.size(); i++) ids->push_back(s_games[i].titleId);
    t = CreateThread(NULL, 64 * 1024, search_index_thread, ids, CREATE_SUSPENDED, NULL);
    if (!t) { delete ids; InterlockedExchange(&s_searchIndexReady, 1); return; }
    XSetThreadProcessor(t, 1);
    ResumeThread(t);
    CloseHandle(t);
}

static int game_genre_score(DWORD titleId, const char **genreEn, int *score)
{
    int k;
    if (!s_searchIndexReady) return 0;
    for (k = 0; k < (int)s_searchIndex.size(); k++)
        if (s_searchIndex[k].titleId == titleId)
        {
            *genreEn = s_searchIndex[k].genreEn;
            *score = s_searchIndex[k].score;
            return 1;
        }
    return 0;
}

static int contains_ci(const char *hay, const char *needle)
{
    size_t n = strlen(needle);
    if (!n) return 1;
    for (; *hay; hay++)
        if (!_strnicmp(hay, needle, n)) return 1;
    return 0;
}

static void search_run(void)
{
    int i;
    s_searchHits.clear();
    s_searchSel = 0;
    if (!s_search[0]) return;
    for (i = 0; i < (int)s_games.size(); i++)
    {
        const Game &g = s_games[i];
        int hit = 0;
        if (g.hidden && !g_settings.showHidden) continue;
        if (s_searchField == 0) hit = contains_ci(g.name, s_search);
        else if (s_searchField == 3)
        {
            char tid[16];
            _snprintf(tid, sizeof(tid) - 1, "%08X", g.titleId);
            tid[sizeof(tid) - 1] = 0;
            hit = contains_ci(tid, s_search);
        }
        else if (s_searchIndexReady)
        {
            int k;
            for (k = 0; k < (int)s_searchIndex.size(); k++)
                if (s_searchIndex[k].titleId == g.titleId)
                {
                    const SearchInfo &si = s_searchIndex[k];
                    hit = s_searchField == 1 ? contains_ci(si.dev, s_search) || contains_ci(si.pub, s_search)
                                             : contains_ci(si.genre, s_search) || contains_ci(si.genreEn, s_search);
                    break;
                }
        }
        if (hit) s_searchHits.push_back(i);
    }
}

static void search_recent_load(void)
{
    FILE *f = fopen("game:\\data\\search.txt", "r");
    int i = 0;
    memset(s_searchRecent, 0, sizeof(s_searchRecent));
    if (!f) return;
    while (i < 5 && fgets(s_searchRecent[i], sizeof(s_searchRecent[i]), f))
    {
        char *e = s_searchRecent[i] + strlen(s_searchRecent[i]);
        while (e > s_searchRecent[i] && (e[-1] == '\n' || e[-1] == '\r')) *--e = 0;
        if (s_searchRecent[i][0]) i++;
    }
    fclose(f);
}

static void search_recent_add(const char *text)
{
    FILE *f;
    int i, j;
    if (!text[0]) return;
    for (i = 0; i < 5 && _stricmp(s_searchRecent[i], text); i++) {}
    if (i == 5) i = 4;
    for (j = i; j > 0; j--) strcpy(s_searchRecent[j], s_searchRecent[j - 1]);
    strncpy(s_searchRecent[0], text, sizeof(s_searchRecent[0]) - 1);
    f = fopen("game:\\data\\search.txt", "w");
    if (!f) return;
    for (i = 0; i < 5; i++)
        if (s_searchRecent[i][0]) fprintf(f, "%s\n", s_searchRecent[i]);
    fclose(f);
}

static void search_keyboard(void)
{
    WCHAR def[64];
    MultiByteToWideChar(CP_UTF8, 0, s_search, -1, def, 64);
    memset(&s_searchOv, 0, sizeof(s_searchOv));
    s_searchW[0] = 0;
    if (XShowKeyboardUI(0, VKBD_DEFAULT, def, L"Buscar", L"Nombre, desarrolladora, g\x00E9nero o Title ID", s_searchW, 64, &s_searchOv) == ERROR_IO_PENDING)
        s_searchKb = 1;
}

static void search_open(void)
{
    if (!s_searchIndexReady && s_searchIndex.empty()) search_index_build();
    search_recent_load();
    search_run();
    search_keyboard();
}

// 1: B left it; 2: X asked for a game's details (s_sel on it).
static int search_input(WORD b)
{
    const int n = (int)s_searchHits.size(), cols = 6;
    if (s_searchKb)
    {
        if (!XHasOverlappedIoCompleted(&s_searchOv)) return 0;
        s_searchKb = 0;
        if (XGetOverlappedExtendedError(&s_searchOv) == ERROR_SUCCESS)
        {
            WideCharToMultiByte(CP_UTF8, 0, s_searchW, -1, s_search, sizeof(s_search), NULL, NULL);
            search_recent_add(s_search);
            search_run();
        }
        return 0;
    }
    if (b & (XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_RIGHT_SHOULDER))
    {
        s_searchField = (s_searchField + (b & XINPUT_GAMEPAD_RIGHT_SHOULDER ? 1 : 3)) % 4;
        search_run();
    }
    if (b & XINPUT_GAMEPAD_DPAD_RIGHT) { if (s_searchSel + 1 < n) s_searchSel++; }
    if (b & XINPUT_GAMEPAD_DPAD_LEFT) { if (s_searchSel > 0) s_searchSel--; }
    if (b & XINPUT_GAMEPAD_DPAD_DOWN) { if (s_searchSel + cols < n) s_searchSel += cols; }
    if (b & XINPUT_GAMEPAD_DPAD_UP) { if (s_searchSel >= cols) s_searchSel -= cols; }
    if (b & XINPUT_GAMEPAD_Y) search_keyboard();
    if (n && (b & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_X)))
    {
        int i;
        // the game in the library's view (all of them, hidden ones shown as now), for details and launching
        strncpy(s_selPath, s_games[s_searchHits[s_searchSel]].path, sizeof(s_selPath) - 1);
        s_tab = TAB_ALL;
        build_view();
        for (i = 0; i < (int)s_view.size(); i++)
            if (s_view[i] == s_searchHits[s_searchSel]) s_sel = i;
        s_pos = (float)s_sel;
        if (b & XINPUT_GAMEPAD_A) { launch(s_dev, &s_games[s_searchHits[s_searchSel]]); return 0; }
        return 2;
    }
    return (b & XINPUT_GAMEPAD_B) ? 1 : 0;
}

static void draw_search(void)
{
    const int n = (int)s_searchHits.size(), cols = 6;
    char text[160];
    int i, first;
    UiPanel(48, 86, UI_WIDTH - 96, 50, 25);
    UiRoundRing(48, 86, UI_WIDTH - 96, 50, UiPanelRadius(25), 2, AccentColor(255));
    UiText(UI_BOLD, 20, 80, 111, s_search[0] ? COL_TEXT : COL_DIM, s_search[0] ? s_search : "Escribe con Y" UI_CH_ELLIPSIS, UI_LEFT);
    _snprintf(text, sizeof(text) - 1, "%d resultado%s", n, n == 1 ? "" : "s");
    text[sizeof(text) - 1] = 0;
    UiText(UI_REGULAR, 14, UI_WIDTH - 76, 111, COL_DIM, text, UI_RIGHT);
    first = s_searchSel / cols > 0 ? (s_searchSel / cols - 1) * cols : 0;
    for (i = first; i < n && i < first + cols * 2; i++)
    {
        const Game &g = s_games[s_searchHits[i]];
        float x, y, w, h;
        cover_fit(g, 48 + (i % cols) * 200.0f, 158 + ((i - first) / cols) * 214.0f, 150, 176, &x, &y, &w, &h);
        draw_cover(g, x, y, w, h, i == s_searchSel ? 0.0f : 0.15f, 0);
        if (i == s_searchSel) UiRoundRing(x - 5, y - 5, w + 10, h + 10, 8, 3, AccentColor(255));
        UiTextFit(i == s_searchSel ? UI_BOLD : UI_REGULAR, 13, 180, g.name, text, sizeof(text));
        UiText(i == s_searchSel ? UI_BOLD : UI_REGULAR, 13, 48 + (i % cols) * 200.0f + 75, 158 + ((i - first) / cols) * 214.0f + 190, COL_TEXT, text, UI_CENTER);
    }
    if (!n && s_search[0])
        UiText(UI_REGULAR, 18, UI_WIDTH * 0.5f, 300, COL_DIM, (s_searchField == 1 || s_searchField == 2) && !s_searchIndexReady ?
               "Preparando el \xC3\xAD" "ndice" UI_CH_ELLIPSIS : "Nada encontrado", UI_CENTER);
    UiText(UI_BOLD, 12, 48, 588, COL_DIM, "BUSCA EN", UI_LEFT);
    for (i = 0; i < 4; i++)
    {
        float x = 130 + i * 160.0f, w = 146;
        if (i == s_searchField) { UiRoundRect(x, 574, w, 28, 14, COL_PANEL2, COL_PANEL2); UiRoundRing(x, 574, w, 28, 14, 1.5f, AccentColor(255)); }
        else UiPanel(x, 574, w, 28, 14);
        UiText(i == s_searchField ? UI_BOLD : UI_REGULAR, 13, x + w * 0.5f, 588, COL_TEXT, s_searchFields[i], UI_CENTER);
    }
    if (s_searchRecent[0][0])
    {
        text[0] = 0;
        for (i = 0; i < 5 && s_searchRecent[i][0]; i++)
        {
            if (i) strncat(text, "  " UI_CH_MIDDOT "  ", sizeof(text) - strlen(text) - 1);
            strncat(text, s_searchRecent[i], sizeof(text) - strlen(text) - 1);
        }
        UiText(UI_REGULAR, 13, 790, 588, COL_DIM, text, UI_LEFT);
    }
    DrawFooter("A:Jugar|Y:Teclado|X:Detalles|LB/RB:Busca en|B:Cerrar", NULL);
}

// ---- Activity (Tu actividad): the time played, measured from a game's launch to LAUNCH's next start ----
#define ACTIVITY_FILE "game:\\data\\activity.txt"
#define PENDING_FILE "game:\\data\\launch.pending"
struct Session { DWORD start, seconds, titleId; };
static std::vector<Session> s_sessions;

static void activity_load(void)
{
    FILE *f = fopen(ACTIVITY_FILE, "r");
    char line[96];
    s_sessions.clear();
    if (!f) return;
    while (fgets(line, sizeof(line), f))
    {
        Session ss;
        if (sscanf(line, "%lu\t%lx\t%lu", &ss.start, &ss.titleId, &ss.seconds) == 3) s_sessions.push_back(ss);
    }
    fclose(f);
}

// At start: the game launched last time, its session closed (its time: from then to now, at most 8 hours - the
// console may have been off; less than a minute is not a session).
static void activity_startup(void)
{
    FILE *f = fopen(PENDING_FILE, "r");
    DWORD start = 0, tid = 0, now = GamesNow();
    if (f)
    {
        if (fscanf(f, "%lu %lx", &start, &tid) == 2 && now > start && now - start >= 60)
        {
            FILE *a = fopen(ACTIVITY_FILE, "a");
            DWORD secs = now - start > 8 * 3600 ? 8 * 3600 : now - start;
            if (a) { fprintf(a, "%lu\t%08lX\t%lu\n", start, tid, secs); fclose(a); }
        }
        fclose(f);
        DeleteFileA(PENDING_FILE);
    }
    activity_load();
}

static void activity_launch(DWORD titleId)
{
    FILE *f;
    CreateDirectoryA("game:\\data", NULL);
    f = fopen(PENDING_FILE, "w");
    if (f) { fprintf(f, "%lu %08lX\n", GamesNow(), titleId); fclose(f); }
}

static void format_hours(DWORD secs, char *out, int size)
{
    if (secs >= 3600) _snprintf(out, size - 1, "%lu h %lu min", secs / 3600, secs % 3600 / 60);
    else _snprintf(out, size - 1, "%lu min", secs / 60);
    out[size - 1] = 0;
}

static void draw_activity(void)
{
    const DWORD now = GamesNow(), today = now / 86400;
    DWORD total = 0, week = 0, day[14];
    std::vector<std::pair<DWORD, DWORD> > per;   // seconds, title ID
    int i, games = 0, streak = 0;
    char text[64];
    memset(day, 0, sizeof(day));
    for (i = 0; i < (int)s_sessions.size(); i++)
    {
        const Session &ss = s_sessions[i];
        const DWORD d = ss.start / 86400;
        int k;
        total += ss.seconds;
        if (now - ss.start < 7 * 86400) week += ss.seconds;
        if (today - d < 14) day[13 - (today - d)] += ss.seconds;
        for (k = 0; k < (int)per.size() && per[k].second != ss.titleId; k++) {}
        if (k == (int)per.size()) per.push_back(std::make_pair((DWORD)0, ss.titleId));
        per[k].first += ss.seconds;
    }
    games = (int)per.size();
    std::sort(per.begin(), per.end());
    std::reverse(per.begin(), per.end());
    for (i = 13; i >= 0 && day[i]; i--) streak++;
    if (!streak && day[12]) for (i = 12; i >= 0 && day[i]; i--) streak++;   // today not played yet: yesterday's streak

    DrawTitle("Tu actividad", "Tiempo aproximado: desde que lanzas un juego hasta que vuelves a LAUNCH");
    {
        const char *labels[4] = { "Tiempo jugado", "Esta semana", "Juegos jugados", "Racha" };
        char vals[4][32];
        format_hours(total, vals[0], 32);
        format_hours(week, vals[1], 32);
        _snprintf(vals[2], 31, "%d", games);
        _snprintf(vals[3], 31, "%d d\xC3\xAD" "a%s", streak, streak == 1 ? "" : "s");
        for (i = 0; i < 4; i++)
        {
            UiPanel(48 + i * 300.0f, 128, 284, 86, 14);
            UiText(UI_REGULAR, 13, 68 + i * 300.0f, 152, COL_DIM, labels[i], UI_LEFT);
            UiText(UI_BOLD, 26, 68 + i * 300.0f, 188, COL_TEXT, vals[i], UI_LEFT);
        }
    }
    UiPanel(48, 230, 652, 382, 14);
    UiText(UI_BOLD, 12, 68, 254, COL_DIM, "LO M\xC3\x81S JUGADO", UI_LEFT);
    if (per.empty()) UiText(UI_REGULAR, 15, 68, 300, COL_DIM, "Todav\xC3\xAD" "a nada: lanza un juego desde LAUNCH", UI_LEFT);
    for (i = 0; i < (int)per.size() && i < 6; i++)
    {
        const float y = 274 + i * 54.0f;
        const Game *g = NULL;
        int k;
        for (k = 0; k < (int)s_games.size(); k++)
            if (s_games[k].titleId == per[i].second) { g = &s_games[k]; break; }
        if (g)
        {
            float x, cy, w, h;
            cover_fit(*g, 68, y, 34, 46, &x, &cy, &w, &h);
            draw_cover(*g, x, cy, w, h, 0, 0);
        }
        UiTextFit(UI_BOLD, 15, 420, g ? g->name : "Juego quitado", text, sizeof(text));
        UiText(UI_BOLD, 15, 116, y + 14, COL_TEXT, text, UI_LEFT);
        UiRoundRect(116, y + 30, 460, 8, 4, D3DCOLOR_ARGB(255, 45, 50, 66), D3DCOLOR_ARGB(255, 45, 50, 66));
        UiRoundRect(116, y + 30, 460.0f * per[i].first / per[0].first, 8, 4, AccentColor(255), AccentColor(255));
        format_hours(per[i].first, text, sizeof(text));
        UiText(UI_BOLD, 14, 680, y + 22, COL_TEXT, text, UI_RIGHT);
    }
    UiPanel(720, 230, 512, 382, 14);
    UiText(UI_BOLD, 12, 740, 254, COL_DIM, "HORAS POR D\xC3\x8D" "A (\xC3\x9A" "LTIMOS 14)", UI_LEFT);
    {
        DWORD most = 3600;
        for (i = 0; i < 14; i++) if (day[i] > most) most = day[i];
        for (i = 0; i < 14; i++)
        {
            const float h = 270.0f * day[i] / most, x = 748 + i * 34.0f;
            if (day[i]) UiRoundRect(x, 570 - h, 22, h, 5, i == 13 ? AccentColor(255) : D3DCOLOR_ARGB(255, 80, 100, 160), i == 13 ? AccentColor(200) : D3DCOLOR_ARGB(255, 60, 76, 130));
            else UiRect(x, 568, 22, 2, COL_LINE);
        }
        UiText(UI_REGULAR, 11, 748 + 13 * 34 + 11, 592, COL_DIM, "hoy", UI_CENTER);
    }
    DrawFooter("B:Volver", NULL);
}

// ---- Screen saver: after Ajustes > Salvapantallas minutes untouched, the covers drifting over the stars ----
static DWORD s_lastInput;
static int s_saver;
static float s_saverAt;

static void draw_saver(void)
{
    static float stars[200][3];
    static int made;
    const float t = UiTime() - s_saverAt;
    const int n = (int)s_view.size();
    char clock[16], text[96];
    SYSTEMTIME st;
    int i;
    static const char *const days[] = { "domingo", "lunes", "martes", "mi\xC3\xA9rcoles", "jueves", "viernes", "s\xC3\xA1" "bado" };
    static const char *const months[] = { "enero", "febrero", "marzo", "abril", "mayo", "junio", "julio", "agosto", "septiembre", "octubre", "noviembre", "diciembre" };
    if (!made)
    {
        srand(11);
        for (i = 0; i < 200; i++) { stars[i][0] = (float)(rand() % UI_WIDTH); stars[i][1] = (float)(rand() % UI_HEIGHT); stars[i][2] = 0.2f + (rand() % 100) / 120.0f; }
        made = 1;
    }
    UiRect(0, 0, UI_WIDTH, UI_HEIGHT, D3DCOLOR_ARGB(255, 4, 6, 10));
    for (i = 0; i < 200; i++)
    {
        const float x = fmodf(stars[i][0] - t * 8 * stars[i][2] + UI_WIDTH * 4, (float)UI_WIDTH);
        UiCircle(x, stars[i][1], 1.0f, D3DCOLOR_ARGB((int)(200 * stars[i][2]), 200, 210, 255));
    }
    // eight covers drifting slowly, each its own path
    for (i = 0; i < 8 && n; i++)
    {
        const Game &g = s_games[s_view[(i * 7 + (int)(t / 20)) % n]];
        const float x = 80 + i * 150 + sinf(t * 0.11f + i * 1.7f) * 40, y = 150 + fmodf(i * 97.0f, 260) + cosf(t * 0.09f + i) * 30;
        float cx, cy, w, h;
        cover_fit(g, x, y, 120, 168, &cx, &cy, &w, &h);
        draw_cover(g, cx, cy, w, h, 0.35f, 0);
    }
    GetLocalTime(&st);
    _snprintf(clock, sizeof(clock) - 1, "%d:%02d", st.wHour, st.wMinute);
    clock[sizeof(clock) - 1] = 0;
    UiTextShadowed(UI_BOLD, 64, UI_WIDTH * 0.5f, 590, D3DCOLOR_ARGB(255, 230, 235, 245), clock, UI_CENTER);
    {
        OnlineState *on = &s_band;
        if (on->ok) _snprintf(text, sizeof(text) - 1, "%s %d de %s  " UI_CH_MIDDOT "  %d en LAIKA Online", days[st.wDayOfWeek % 7], st.wDay, months[(st.wMonth + 11) % 12], on->online);
        else _snprintf(text, sizeof(text) - 1, "%s %d de %s", days[st.wDayOfWeek % 7], st.wDay, months[(st.wMonth + 11) % 12]);
        text[sizeof(text) - 1] = 0;
    }
    UiText(UI_REGULAR, 16, UI_WIDTH * 0.5f, 642, D3DCOLOR_ARGB(255, 140, 150, 170), text, UI_CENTER);
    UiText(UI_REGULAR, 12, UI_WIDTH - 40, 40, D3DCOLOR_ARGB(255, 90, 96, 112), "Cualquier bot\xC3\xB3n para volver", UI_RIGHT);
}

// ---- LAIKA Online notices: a room opened, a game started, a player connected (Ajustes > LAIKA Online) ----
struct Notice { char who[24], title[64], sub[96]; DWORD at; int join, avatar; };   // avatar -1: none (a game)
static std::vector<Notice> s_notices;
static DWORD s_noticeAt;          // when the one shown came up
static OnlineState s_seen;        // the last answer looked at (large: not on the stack)
static int s_seenOk;

static void notices_update(void)
{
    static OnlineState now;
    static DWORD lastAt;
    int i, k;
    OnlineGet(&now);
    if (!now.ok || now.at == lastAt) return;
    lastAt = now.at;
    if (s_seenOk)
    {
        if (g_settings.noticeRooms)
            for (i = 0; i < now.rooms; i++)
            {
                for (k = 0; k < s_seen.rooms && strcmp(s_seen.room[k].host, now.room[i].host); k++) {}
                if (k == s_seen.rooms && s_notices.size() < 8)
                {
                    Notice n;
                    memset(&n, 0, sizeof(n));
                    strncpy(n.who, now.room[i].host, sizeof(n.who) - 1);
                    n.avatar = now.room[i].avatar;
                    _snprintf(n.title, sizeof(n.title) - 1, "%s abri\xC3\xB3 una sala", now.room[i].host);
                    _snprintf(n.sub, sizeof(n.sub) - 1, "%s  " UI_CH_MIDDOT "  %d/%d  " UI_CH_MIDDOT "  %s", now.room[i].game, now.room[i].players, now.room[i].size,
                              now.room[i].locked ? "Con clave" : "Abierta");
                    n.join = 1;
                    s_notices.push_back(n);
                }
            }
        if (g_settings.noticeGames)
            for (i = 0; i < now.games; i++)
            {
                for (k = 0; k < s_seen.games && (strcmp(s_seen.game[k].game, now.game[i].game) || strcmp(s_seen.game[k].players, now.game[i].players)); k++) {}
                if (k == s_seen.games && s_notices.size() < 8)
                {
                    Notice n;
                    memset(&n, 0, sizeof(n));
                    strncpy(n.who, now.game[i].game, sizeof(n.who) - 1);
                    n.avatar = -1;
                    _snprintf(n.title, sizeof(n.title) - 1, "Empez\xC3\xB3 una partida");
                    _snprintf(n.sub, sizeof(n.sub) - 1, "%s  " UI_CH_MIDDOT "  %s", now.game[i].game, now.game[i].players);
                    s_notices.push_back(n);
                }
            }
        if (g_settings.noticePlayers)
            for (i = 0; i < now.users; i++)
            {
                for (k = 0; k < s_seen.users && strcmp(s_seen.user[k].name, now.user[i].name); k++) {}
                if (k == s_seen.users && s_notices.size() < 8)
                {
                    Notice n;
                    memset(&n, 0, sizeof(n));
                    strncpy(n.who, now.user[i].name, sizeof(n.who) - 1);
                    n.avatar = now.user[i].avatar;
                    _snprintf(n.title, sizeof(n.title) - 1, "%s se conect\xC3\xB3", now.user[i].name);
                    _snprintf(n.sub, sizeof(n.sub) - 1, "%s", now.user[i].status[0] ? now.user[i].status : "En el lobby de LAIKA 64");
                    s_notices.push_back(n);
                }
            }
        if (!s_notices.empty() && !s_noticeAt) { s_noticeAt = GetTickCount(); xb_audio_ui_sound(XB_SFX_NOTIFY); }
    }
    s_seen = now;
    s_seenOk = 1;
}

// The notice shown (6 s each, the next after it); its join (the right stick's button) when it has one.
static const Notice *notice_current(void)
{
    if (s_notices.empty()) return NULL;
    if (GetTickCount() - s_noticeAt > 6000)
    {
        s_notices.erase(s_notices.begin());
        s_noticeAt = s_notices.empty() ? 0 : GetTickCount();
        if (s_noticeAt) xb_audio_ui_sound(XB_SFX_NOTIFY);
        return s_notices.empty() ? NULL : &s_notices[0];
    }
    return &s_notices[0];
}

static void draw_notice(void)
{
    const Notice *n = notice_current();
    const float age = n ? (GetTickCount() - s_noticeAt) / 1000.0f : 0, in = age < 0.25f ? age / 0.25f : age > 5.6f ? (6.0f - age) / 0.4f : 1.0f;
    const float x = UI_WIDTH - 470 + (1.0f - in) * 60, y = 90;
    char fit[96];
    if (!n || in <= 0) return;
    UiShadow(x, y, 422, 96, 16, 24, D3DCOLOR_ARGB((int)(150 * in), 0, 0, 0));
    UiRoundRect(x, y, 422, 96, 16, D3DCOLOR_ARGB((int)(245 * in), 24, 28, 42), D3DCOLOR_ARGB((int)(245 * in), 24, 28, 42));
    UiRoundRing(x, y, 422, 96, 16, 2, AccentColor((int)(255 * in)));
    LLAvatar(x + 48, y + 48, 28, n->avatar, n->who);
    UiTextFit(UI_BOLD, 16, 300, n->title, fit, sizeof(fit));
    UiText(UI_BOLD, 16, x + 92, y + 26, UiAlpha(COL_TEXT, in), fit, UI_LEFT);
    UiTextFit(UI_REGULAR, 13, 300, n->sub, fit, sizeof(fit));
    UiText(UI_REGULAR, 13, x + 92, y + 50, UiAlpha(COL_DIM, in), fit, UI_LEFT);
    if (n->join)
    {
        UiRoundRect(x + 92, y + 62, 200, 24, 12, D3DCOLOR_ARGB((int)(230 * in), 40, 60, 110), D3DCOLOR_ARGB((int)(230 * in), 40, 60, 110));
        UiFooter(x + 98, y + 74, "RS:Unirme (abre LAIKA 64)");
    }
    UiText(UI_REGULAR, 11, x + 404, y + 24, UiAlpha(COL_DIM, in), "ahora", UI_RIGHT);
}

// ---- START menu: squares as the Xbox 360's, icons in LAIKA 64's colours (Ajustes > Interfaz > Estilo del menú START) ----
enum { MENU_ONLINE = 0, MENU_WEATHER, MENU_SEARCH, MENU_FILES, MENU_ACTIVITY, MENU_SCAN, MENU_UPDATES, MENU_HIDDEN, MENU_SYSTEM, MENU_COUNT };
static const char *const s_menuNames[MENU_COUNT] = {
    "LAIKA Online", "Clima", "Buscar", "Archivos", "Tu actividad", "Escanear", "Actualizaciones", "Juegos ocultos", "Sistema",
};
static const unsigned char s_menuIcons[MENU_COUNT] = {
    UI_ICON_FRIENDS, UI_ICON_SUN, UI_ICON_CROSSHAIR, UI_ICON_SAVE, UI_ICON_CHART, UI_ICON_RESET, UI_ICON_LOAD, UI_ICON_EYE, UI_ICON_GEAR,
};
// What each one is for (the row style's box).
static const char *const s_menuDesc[MENU_COUNT] = {
    "Ver qui\xC3\xA9n est\xC3\xA1 conectado en LAIKA 64, sus salas y partidas, y entrar a jugar.",
    "El clima de tus ciudades ahora y los pr\xC3\xB3ximos 7 d\xC3\xAD" "as. A\xC3\xB1" "ade hasta 6.",
    "Buscar un juego por nombre, g\xC3\xA9nero, desarrollador o Title ID.",
    "Explorar los discos de la consola, copiar y mover archivos, y ver la direcci\xC3\xB3n del FTP.",
    "Cu\xC3\xA1nto has jugado a cada juego y tus \xC3\xBAltimas partidas.",
    "Las carpetas donde se buscan juegos, y volver a buscar portadas y datos.",
    "Title Updates de tus juegos desde XboxUnity: ver, bajar y activar.",
    "Mostrar u ocultar los juegos que has escondido de la biblioteca.",
    "Ajustes de LAUNCH, ventiladores, almacenamiento, red y datos de la consola.",
};

static int hidden_count(void)
{
    int i, n = 0;
    for (i = 0; i < (int)s_games.size(); i++) n += s_games[i].hidden;
    return n;
}
static int s_menuSel;

// Title updates newer than the active ones, from the last library check (0 until one finished).
static int menu_new_tus(void)
{
    static std::vector<TuCheck> c;
    static DWORD at;
    static int n;
    int done, total, i;
    if (GetTickCount() - at < 2000) return n;
    at = GetTickCount();
    TuCheckGet(&c, &done, &total);
    n = 0;
    if (total && done == total)
        for (i = 0; i < (int)c.size(); i++)
            n += c[i].state == TUC_READY && c[i].newest > c[i].active && c[i].best.state != TU_ACTIVE;
    return n;
}

// The few words under a tile.
static void menu_sub(int i, char *out, int size)
{
    OnlineState *on = &s_band;
    LibStatus st;
    out[0] = 0;
    switch (i)
    {
    case MENU_WEATHER:
    {
        static WeatherCity wc[WEATHER_MAX_CITIES];
        if (WeatherGet(wc) && wc[0].ok)
            _snprintf(out, size - 1, "%s  %d %s  " UI_CH_MIDDOT "  %s", wc[0].name, (int)floorf((g_settings.tempUnit ? wc[0].temp * 9 / 5 + 32 : wc[0].temp) + 0.5f),
                      g_settings.tempUnit ? "F" : "C", WeatherText(wc[0].code));
        else _snprintf(out, size - 1, "A\xC3\xB1" "ade tu ciudad");
        break;
    }
    case MENU_SEARCH: _snprintf(out, size - 1, "Nombre, g\xC3\xA9nero, Title ID"); break;
    case MENU_FILES: _snprintf(out, size - 1, "%s", FtpAddress()[0] ? "Explorador y FTP" : "Explorador"); break;
    case MENU_ONLINE:
        if (on->ok) _snprintf(out, size - 1, "%d en l\xC3\xAD" "nea  " UI_CH_MIDDOT "  %d salas", on->online, on->roomCount);
        else _snprintf(out, size - 1, "Jugadores y salas");
        break;
    case MENU_ACTIVITY: _snprintf(out, size - 1, "Tiempo jugado"); break;
    case MENU_SCAN:
        LibGetStatus(&st);
        _snprintf(out, size - 1, "%s", st.phase == LIB_SCRAPING ? "Scrapeando ahora" : st.phase == LIB_SCANNING ? "Escaneando ahora" : "Rutas y portadas");
        break;
    case MENU_UPDATES:
    {
        int n = menu_new_tus();
        if (n > 0) _snprintf(out, size - 1, "%d TU nuevos", n);
        else _snprintf(out, size - 1, "Title Updates (XboxUnity)");
        break;
    }
    case MENU_HIDDEN: _snprintf(out, size - 1, "%d ocultos  " UI_CH_MIDDOT "  %s", hidden_count(), g_settings.showHidden ? "se muestran" : "no se muestran"); break;
    case MENU_SYSTEM: _snprintf(out, size - 1, "Ajustes, ventiladores, consola"); break;
    }
    out[size - 1] = 0;
}

// A square's box in the style chosen: the large style's five by two;
// the row style's eight squares side by side.
static void menu_tile(int i, float *x, float *y, float *w, float *h)
{
    if (g_settings.menuStyle == MENUSTYLE_ROW)
    {
        *x = 84 + i * 126.0f;
        *y = 216;
        *w = *h = 108;
        return;
    }
    *x = 122 + (i % 5) * 214.0f;
    *y = 130 + (i / 5) * 246.0f;
    *w = *h = 180;
}

// The D-pad to the nearest square that way (both styles: by where the squares are).
static void menu_nav(WORD b)
{
    float x0, y0, w0, h0, best = 1e9f;
    int i, pick = -1;
    const int dx = b & XINPUT_GAMEPAD_DPAD_RIGHT ? 1 : b & XINPUT_GAMEPAD_DPAD_LEFT ? -1 : 0;
    const int dy = b & XINPUT_GAMEPAD_DPAD_DOWN ? 1 : b & XINPUT_GAMEPAD_DPAD_UP ? -1 : 0;
    if (!dx && !dy) return;
    menu_tile(s_menuSel, &x0, &y0, &w0, &h0);
    for (i = 0; i < MENU_COUNT; i++)
    {
        float x, y, w, h, ax, ay, d;
        if (i == s_menuSel) continue;
        menu_tile(i, &x, &y, &w, &h);
        // along: past the chosen one's edge that way; across: the gap between their spans (0 when they overlap)
        if (dx)
        {
            ax = dx > 0 ? x - (x0 + w0) : x0 - (x + w);
            ay = y + h < y0 ? y0 - (y + h) : y > y0 + h0 ? y - (y0 + h0) : 0;
        }
        else
        {
            ax = dy > 0 ? y - (y0 + h0) : y0 - (y + h);
            ay = x + w < x0 ? x0 - (x + w) : x > x0 + w0 ? x - (x0 + w0) : 0;
            if (ay > 0) continue;   // up / down only to a square above / below it
        }
        if (ax < -1) continue;
        d = ax + ay * 3 + (dx ? fabsf(y - y0) * 0.01f : fabsf(x - x0) * 0.01f);
        if (d < best) { best = d; pick = i; }
    }
    if (pick >= 0) s_menuSel = pick;
}

// A coloured square: its icon (k times its size) in white, the chosen one ringed in white and a little larger.
static void menu_square(int i, float x, float y, float w, float h, float iconK, float iconX, float iconY)
{
    const int sel = i == s_menuSel;
    const float r = UiPanelRadius(10);
    const D3DCOLOR c = LLIconColour(s_menuIcons[i], D3DCOLOR_ARGB(255, 255, 255, 255));
    const int cr = (c >> 16) & 0xFF, cg = (c >> 8) & 0xFF, cb = c & 0xFF;
    if (sel)
    {
        const float g = 8;
        x -= g; y -= g; w += 2 * g; h += 2 * g;
        UiShadow(x, y + 6, w, h, r, 22, D3DCOLOR_ARGB(150, 0, 0, 0));
    }
    // the panel's dark body with a wash of the icon's colour, stronger when chosen
    UiPanel(x, y, w, h, 10);
    UiRoundRect(x, y, w, h, r, D3DCOLOR_ARGB(sel ? 96 : 52, cr, cg, cb), D3DCOLOR_ARGB(sel ? 56 : 24, cr, cg, cb));
    if (sel) UiRoundRing(x, y, w, h, r, 3, D3DCOLOR_ARGB(255, cr, cg, cb));
    UiSetScale(iconX, iconY, iconK);
    LLIconCol(s_menuIcons[i], iconX, iconY, sel);
    UiSetScale(0, 0, 1);
    if (i == MENU_ONLINE && s_band.ok) UiCircle(x + w - 20, y + 20, 6, COL_GREEN);
    if (i == MENU_UPDATES && menu_new_tus() > 0)
    {
        char n[8];
        _snprintf(n, sizeof(n) - 1, "%d", menu_new_tus());
        n[sizeof(n) - 1] = 0;
        UiCircle(x + w - 22, y + 22, 13, D3DCOLOR_ARGB(255, 251, 192, 45));
        UiText(UI_BOLD, 12, x + w - 22, y + 22, D3DCOLOR_ARGB(255, 15, 17, 26), n, UI_CENTER);
    }
}

// The large style: each square with its name and a few words under it.
static void draw_menu_tiles(void)
{
    int i;
    char sub[96], fit[96];
    UiText(UI_BOLD, 24, 122, 104, COL_TEXT, "Ajustes", UI_LEFT);
    for (i = 0; i < MENU_COUNT; i++)
    {
        float x, y, w, h;
        menu_tile(i, &x, &y, &w, &h);
        menu_square(i, x, y, w, h, 2.4f, x + w / 2, y + h / 2);
        UiText(i == s_menuSel ? UI_BOLD : UI_REGULAR, 16, x + 2, y + h + 18 + (i == s_menuSel ? 6 : 0), COL_TEXT, s_menuNames[i], UI_LEFT);
        menu_sub(i, sub, sizeof(sub));
        UiTextFit(UI_REGULAR, 12, w, sub, fit, sizeof(fit));
        UiText(UI_REGULAR, 12, x + 2, y + h + 40 + (i == s_menuSel ? 6 : 0), COL_DIM, fit, UI_LEFT);
    }
}

// The row style: the eight squares, their names under them, the chosen one's explanation in a box.
static void draw_menu_row(void)
{
    int i;
    char sub[96];
    const int sel = s_menuSel;
    for (i = 0; i < MENU_COUNT; i++)
    {
        float x, y, w, h;
        menu_tile(i, &x, &y, &w, &h);
        menu_square(i, x, y, w, h, 2.0f, x + w / 2, y + h / 2);
        UiText(i == sel ? UI_BOLD : UI_REGULAR, 14, x + w / 2, y + h + 34, i == sel ? COL_TEXT : COL_DIM, s_menuNames[i], UI_CENTER);
    }
    UiPanel(190, 420, 900, 180, 16);
    UiText(UI_BOLD, 24, 220, 452, COL_TEXT, s_menuNames[sel], UI_LEFT);
    UiText(UI_REGULAR, 15, 220, 484, COL_TEXT, s_menuDesc[sel], UI_LEFT);
    menu_sub(sel, sub, sizeof(sub));
    UiText(UI_BOLD, 14, 220, 520, LLIconColour(s_menuIcons[sel], D3DCOLOR_ARGB(255, 255, 255, 255)), sub, UI_LEFT);
    UiText(UI_REGULAR, 12, 220, 556, COL_DIM, "Izquierda / derecha para elegir  " UI_CH_MIDDOT "  A abre", UI_LEFT);
}

static void draw_menu(void)
{
    if (g_settings.menuStyle == MENUSTYLE_ROW) draw_menu_row();
    else draw_menu_tiles();
    DrawFooter("A:Abrir|B:Cerrar", FtpAddress()[0] ? FtpAddress() : NULL);
}

// ---- Scan / scraping page: the scan paths (edited here), the sources, the progress ----
static int s_scanSel;            // a path, or s_paths.size(): "Añadir ruta"
static int s_scanPop, s_scanPopSel;   // the selected path's options open
static int s_picking;            // choosing a folder to add
static Pane s_pickPane;
static std::vector<int> s_pickCounts;   // per entry: GOD / Arcade games found in it (one level down)

// Title folders (holding 00007000 / 000D0000) in `dir` and its folders: what a path there would find.
static int god_count(const char *dir)
{
    char pattern[300], sub[300], probe[320];
    WIN32_FIND_DATA fd;
    HANDLE h;
    int n = 0;
    _snprintf(pattern, sizeof(pattern) - 1, "%s%s*", dir, dir[strlen(dir) - 1] == '\\' ? "" : "\\");
    pattern[sizeof(pattern) - 1] = 0;
    h = FindFirstFile(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do
    {
        DWORD a1, a2;
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == '.') continue;
        _snprintf(sub, sizeof(sub) - 1, "%s%s%s", dir, dir[strlen(dir) - 1] == '\\' ? "" : "\\", fd.cFileName);
        sub[sizeof(sub) - 1] = 0;
        _snprintf(probe, sizeof(probe) - 1, "%s\\00007000", sub);
        probe[sizeof(probe) - 1] = 0;
        a1 = GetFileAttributesA(probe);
        _snprintf(probe, sizeof(probe) - 1, "%s\\000D0000", sub);
        probe[sizeof(probe) - 1] = 0;
        a2 = GetFileAttributesA(probe);
        if ((a1 != 0xFFFFFFFF && (a1 & FILE_ATTRIBUTE_DIRECTORY)) || (a2 != 0xFFFFFFFF && (a2 & FILE_ATTRIBUTE_DIRECTORY))) n++;
    } while (FindNextFile(h, &fd) && n < 999);
    FindClose(h);
    return n;
}

static void pick_open(const char *dir)
{
    int i;
    PaneOpen(&s_pickPane, dir);
    // folders only
    for (i = (int)s_pickPane.items.size() - 1; i >= 0; i--)
        if (!s_pickPane.items[i].dir) s_pickPane.items.erase(s_pickPane.items.begin() + i);
    s_pickPane.sel = 0;
    s_pickCounts.assign(s_pickPane.items.size(), -1);
    // counted for the folders shown (at most 60: a big folder lists quickly, counting the rest when scrolled to)
    for (i = 0; i < (int)s_pickPane.items.size() && i < 60; i++)
    {
        char path[300];
        if (!s_pickPane.items[i].dir || s_pickPane.items[i].name == "..") continue;
        PanePath(&s_pickPane, i, path, sizeof(path));
        s_pickCounts[i] = god_count(path);
    }
}

static int path_games(const ScanPath &p)
{
    int j, n = 0;
    size_t len = strlen(p.path);
    for (j = 0; j < (int)s_games.size(); j++)
        if (!_strnicmp(s_games[j].path, p.path, len)) n++;
    return n;
}

static void paths_changed(void)
{
    GamesSavePaths(s_paths);
    LibRequestScan(s_paths, s_games);
}

// 1 when B leaves the page.
static int scan_input(WORD b)
{
    int rows = (int)s_paths.size() + 1;
    if (s_picking)
    {
        Pane *p = &s_pickPane;
        if (b & XINPUT_GAMEPAD_DPAD_DOWN) { if (p->sel + 1 < (int)p->items.size()) p->sel++; }
        if (b & XINPUT_GAMEPAD_DPAD_UP) { if (p->sel > 0) p->sel--; }
        if (b & XINPUT_GAMEPAD_A)
        {
            if (!p->items.empty() && p->items[p->sel].dir)
            {
                char path[300];
                if (p->items[p->sel].name == "..")
                {
                    PaneUp(p);
                    pick_open(p->dir);
                }
                else
                {
                    PanePath(p, p->sel, path, sizeof(path));
                    pick_open(path);
                }
            }
        }
        else if (b & XINPUT_GAMEPAD_Y)
        {
            // this folder (or, in the drives' list, the drive selected)
            ScanPath np;
            char path[300];
            memset(&np, 0, sizeof(np));
            if (p->dir[0]) strncpy(path, p->dir, sizeof(path) - 1), path[sizeof(path) - 1] = 0;
            else PanePath(p, p->sel, path, sizeof(path));
            if (strlen(path) > 3 && path[strlen(path) - 1] == '\\') path[strlen(path) - 1] = 0;
            strncpy(np.path, path, sizeof(np.path) - 1);
            np.depth = 2;
            s_paths.push_back(np);
            paths_changed();
            s_scanSel = (int)s_paths.size() - 1;
            s_picking = 0;
            Toast("Ruta a\xC3\xB1" "adida: escaneando" UI_CH_ELLIPSIS);
        }
        else if (b & XINPUT_GAMEPAD_B)
        {
            if (!p->dir[0]) s_picking = 0;
            else { PaneUp(p); pick_open(p->dir); }
        }
        return 0;
    }
    if (s_scanPop)
    {
        ScanPath &sp = s_paths[s_scanSel];
        if (b & XINPUT_GAMEPAD_DPAD_DOWN) s_scanPopSel = (s_scanPopSel + 1) % 4;
        if (b & XINPUT_GAMEPAD_DPAD_UP) s_scanPopSel = (s_scanPopSel + 3) % 4;
        if (b & XINPUT_GAMEPAD_B) { s_scanPop = 0; return 0; }
        if (s_scanPopSel == 0 && (b & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_DPAD_RIGHT)))
        {
            sp.content = !sp.content;
            GamesSavePaths(s_paths);
        }
        else if (s_scanPopSel == 1 && !sp.content && (b & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_DPAD_RIGHT)))
        {
            sp.depth += b & XINPUT_GAMEPAD_DPAD_LEFT ? -1 : 1;
            if (sp.depth < 0) sp.depth = 5;
            if (sp.depth > 5) sp.depth = 0;
            GamesSavePaths(s_paths);
        }
        else if (s_scanPopSel == 2 && (b & XINPUT_GAMEPAD_A))
        {
            paths_changed();
            s_scanPop = 0;
            Toast("Escaneando" UI_CH_ELLIPSIS);
        }
        else if (s_scanPopSel == 3 && (b & XINPUT_GAMEPAD_A))
        {
            s_paths.erase(s_paths.begin() + s_scanSel);
            paths_changed();
            s_scanPop = 0;
            if (s_scanSel >= (int)s_paths.size()) s_scanSel = (int)s_paths.size();
            Toast("Ruta quitada");
        }
        return 0;
    }
    if (b & XINPUT_GAMEPAD_DPAD_DOWN) s_scanSel = (s_scanSel + 1) % rows;
    if (b & XINPUT_GAMEPAD_DPAD_UP) s_scanSel = (s_scanSel + rows - 1) % rows;
    if ((b & XINPUT_GAMEPAD_X) || ((b & XINPUT_GAMEPAD_A) && s_scanSel == (int)s_paths.size()))
    {
        s_picking = 1;
        pick_open("");
    }
    else if (b & XINPUT_GAMEPAD_A) { s_scanPop = 1; s_scanPopSel = 0; }
    if (b & XINPUT_GAMEPAD_Y)
    {
        LibRequestScan(s_paths, s_games);
        Toast("Escaneando todo" UI_CH_ELLIPSIS);
    }
    if (b & XINPUT_GAMEPAD_RIGHT_SHOULDER)
    {
        int i;
        for (i = 0; i < (int)s_games.size(); i++) s_games[i].scraped = SCRAPE_NONE;
        scrape_new(0);
        Toast("Buscando todas las portadas de nuevo" UI_CH_ELLIPSIS);
    }
    return (b & XINPUT_GAMEPAD_B) != 0;
}

static void draw_pick(void)
{
    Pane *p = &s_pickPane;
    int i, shown = 0, first = p->sel > 8 ? p->sel - 8 : 0;
    char text[200];
    DrawTitle("A\xC3\xB1" "adir ruta", "A abre una carpeta, Y la usa");
    UiPanel(48, 128, UI_WIDTH - 96, 484, 14);
    UiTextFit(UI_BOLD, 15, 900, p->dir[0] ? p->dir : "Unidades", text, sizeof(text));
    UiText(UI_BOLD, 15, 66, 150, COL_TEXT, text, UI_LEFT);
    for (i = first; i < (int)p->items.size() && shown < 10; i++)
    {
        const FileEntry &e = p->items[i];
        float y = 172 + shown * 43.0f;
        if (!e.dir) continue;
        if (i == p->sel) DrawSelectRow(58, y, UI_WIDTH - 116, 38);
        UiRoundRect(66, y + 13, 16, 12, 3, AccentColor(255), AccentColor(255));
        UiTextFit(i == p->sel ? UI_BOLD : UI_REGULAR, 15, 800, e.name.c_str(), text, sizeof(text));
        UiText(i == p->sel ? UI_BOLD : UI_REGULAR, 15, 96, y + 19, COL_TEXT, text, UI_LEFT);
        if (i < (int)s_pickCounts.size() && s_pickCounts[i] > 0)
        {
            _snprintf(text, sizeof(text) - 1, "%d GOD / Arcade detectados", s_pickCounts[i]);
            text[sizeof(text) - 1] = 0;
            UiText(UI_REGULAR, 12, UI_WIDTH - 66, y + 19, COL_PLAYING, text, UI_RIGHT);
        }
        shown++;
    }
    DrawFooter("A:Abrir carpeta|Y:Usar esta carpeta|B:Atr\xC3\xA1s", NULL);
}

static void draw_scan(void)
{
    LibStatus st;
    int i, first;
    float y;
    char text[200];
    if (s_picking) { draw_pick(); return; }
    LibGetStatus(&st);
    DrawTitle("Escanear y scrapear", NULL);
    UiText(UI_BOLD, 13, 48, 146, COL_DIM, "RUTAS DE ESCANEO", UI_LEFT);
    first = s_scanSel > 6 ? s_scanSel - 6 : 0;
    y = 162;
    for (i = first; i <= (int)s_paths.size() && i < first + 8; i++, y += 52)
    {
        if (i == (int)s_paths.size())
        {
            if (i == s_scanSel) DrawSelectRow(48, y, 700, 44);
            else UiRoundRing(48, y, 700, 44, UiPanelRadius(10), 1, COL_LINE);
            UiText(UI_BOLD, 15, 398, y + 22, AccentColor(255), "+  A\xC3\xB1" "adir ruta", UI_CENTER);
            break;
        }
        if (i == s_scanSel) DrawSelectRow(48, y, 700, 44);
        else UiPanel(48, y, 700, 44, 10);
        UiTextFit(i == s_scanSel ? UI_BOLD : UI_REGULAR, 15, 430, s_paths[i].path, text, sizeof(text));
        UiText(i == s_scanSel ? UI_BOLD : UI_REGULAR, 15, 70, y + 22, COL_TEXT, text, UI_LEFT);
        if (s_paths[i].content) strcpy(text, "GOD / Arcade");
        else _snprintf(text, sizeof(text) - 1, "Carpetas  " UI_CH_MIDDOT "  %d niveles", s_paths[i].depth);
        text[sizeof(text) - 1] = 0;
        UiText(UI_REGULAR, 13, 520, y + 22, COL_DIM, text, UI_LEFT);
        _snprintf(text, sizeof(text) - 1, "%d", path_games(s_paths[i]));
        text[sizeof(text) - 1] = 0;
        UiText(UI_BOLD, 15, 732, y + 22, COL_TEXT, text, UI_RIGHT);
    }
    UiText(UI_REGULAR, 13, 48, 600, COL_DIM, "Los juegos GOD se detectan en cualquier carpeta que tenga 00007000 o 000D0000, no solo en Content.", UI_LEFT);

    if (s_scanPop && s_scanSel < (int)s_paths.size())
    {
        static const char *const rows[4] = { "Tipo", "Niveles de subcarpetas", "Escanear ahora", "Quitar esta ruta" };
        const ScanPath &sp = s_paths[s_scanSel];
        UiPanel(790, 150, 442, 260, 16);
        UiRoundRing(790, 150, 442, 260, UiPanelRadius(16), 1, AccentColor(140));
        UiTextFit(UI_BOLD, 16, 400, sp.path, text, sizeof(text));
        UiText(UI_BOLD, 16, 812, 176, COL_TEXT, text, UI_LEFT);
        for (i = 0; i < 4; i++)
        {
            float ry = 200 + i * 50.0f;
            if (i == s_scanPopSel) DrawSelectRow(802, ry, 418, 44);
            UiText(i == s_scanPopSel ? UI_BOLD : UI_REGULAR, 15, 826, ry + 22, i == 3 ? D3DCOLOR_ARGB(255, 240, 120, 110) : COL_TEXT, rows[i], UI_LEFT);
            if (i == 0) UiText(UI_BOLD, 14, 1204, ry + 22, COL_TEXT, sp.content ? "GOD / Arcade" : "Carpetas", UI_RIGHT);
            if (i == 1)
            {
                if (sp.content) strcpy(text, "-");
                else _snprintf(text, sizeof(text) - 1, "%d", sp.depth);
                text[sizeof(text) - 1] = 0;
                UiText(UI_BOLD, 14, 1204, ry + 22, sp.content ? COL_DIM : COL_TEXT, text, UI_RIGHT);
            }
        }
    }
    else
    {
        UiText(UI_BOLD, 13, 790, 146, COL_DIM, "FUENTES", UI_LEFT);
        UiPanel(790, 162, 442, 56, 10);
        UiText(UI_BOLD, 15, 806, 180, COL_TEXT, "XboxUnity", UI_LEFT);
        UiText(UI_REGULAR, 12, 806, 202, COL_DIM, "Portadas por Title ID, nombres, tipo de juego", UI_LEFT);
        UiRoundRect(1170, 180, 44, 20, 10, COL_GREEN, COL_GREEN);
        UiCircle(1204, 190, 8, D3DCOLOR_ARGB(255, 255, 255, 255));
        UiPanel(790, 226, 442, 56, 10);
        UiText(UI_BOLD, 15, 806, 244, COL_TEXT, "ScreenScraper", UI_LEFT);
        UiText(UI_REGULAR, 12, 806, 266, COL_DIM, "Portadas por regi\xC3\xB3n, nombres, fanart y capturas", UI_LEFT);
        UiRoundRect(1170, 244, 44, 20, 10, COL_GREEN, COL_GREEN);
        UiCircle(1204, 254, 8, D3DCOLOR_ARGB(255, 255, 255, 255));
    }

    y = 426;
    UiPanel(790, y, 442, 170, 12);
    if (st.phase == LIB_SCANNING) _snprintf(text, sizeof(text) - 1, "Escaneando" UI_CH_ELLIPSIS " %ld carpetas", st.folders);
    else if (st.phase == LIB_SCRAPING) _snprintf(text, sizeof(text) - 1, "Scrapeando" UI_CH_ELLIPSIS " %d / %d", st.done, st.total);
    else if (st.total) _snprintf(text, sizeof(text) - 1, "Listo: %d portadas, %d sin portada", st.found, st.missing);
    else _snprintf(text, sizeof(text) - 1, "%d juegos en la biblioteca", (int)s_games.size());
    text[sizeof(text) - 1] = 0;
    UiText(UI_BOLD, 16, 808, y + 24, COL_TEXT, text, UI_LEFT);
    if (st.online == 0) UiText(UI_REGULAR, 13, 808, y + 48, D3DCOLOR_ARGB(255, 240, 120, 100), "Sin conexi\xC3\xB3" "n a internet", UI_LEFT);
    UiRoundRect(808, y + 66, 406, 10, 5, D3DCOLOR_ARGB(255, 45, 50, 66), D3DCOLOR_ARGB(255, 45, 50, 66));
    if (st.total) UiRoundRect(808, y + 66, 406 * (float)st.done / st.total, 10, 5, AccentColor(255), AccentColor(255));
    if (st.phase == LIB_SCRAPING)
    {
        UiTextFit(UI_BOLD, 14, 400, st.current, text, sizeof(text));
        UiText(UI_BOLD, 14, 808, y + 102, COL_TEXT, text, UI_LEFT);
    }
    _snprintf(text, sizeof(text) - 1, "Encontradas %d  " UI_CH_MIDDOT "  sin portada %d", st.found, st.missing);
    text[sizeof(text) - 1] = 0;
    UiText(UI_REGULAR, 13, 808, y + 140, COL_DIM, text, UI_LEFT);
    DrawFooter(s_scanPop ? "A:Cambiar|B:Cerrar" : "A:Editar|X:A\xC3\xB1" "adir ruta|Y:Escanear todo|RB:Portadas de nuevo|B:Volver", NULL);
}

// The screens.
enum { SCR_LIBRARY = 0, SCR_DETAILS, SCR_MENU, SCR_SCAN, SCR_FILES, SCR_ONLINE, SCR_SEARCH, SCR_ACTIVITY, SCR_TU, SCR_TUALL, SCR_CONTENT, SCR_WEATHER, SCR_HOME,
       SCR_SYSTEM };
static Settings s_settingsBefore;   // the settings as Ajustes opened (settings_done compares)

// ---- START's small menu (over the library, the details): Ajustes (the squares), LAIKA Launch again, the console again ----
enum { QUICK_SETTINGS = 0, QUICK_RELAUNCH, QUICK_REBOOT, QUICK_COUNT };
static int s_quickOpen, s_quickSel;
static float s_quickAt;
static const char *const s_quickNames[QUICK_COUNT] = { "Ajustes", "Reiniciar LAIKA Launch", "Reiniciar consola" };
static const char *const s_quickSubs[QUICK_COUNT] = { "Biblioteca, LAIKA Online, clima, sistema" UI_CH_ELLIPSIS, "Vuelve a abrir este dashboard",
                                                      "Apaga y enciende la Xbox 360" };
static const unsigned char s_quickIcons[QUICK_COUNT] = { UI_ICON_GEAR, UI_ICON_RESET, UI_ICON_POWER };

static void quick_open(void)
{
    s_quickOpen = 1;
    s_quickSel = 0;
    s_quickAt = UiTime();
}

// Leaving LAUNCH tidily (the library and the settings saved, the fans given back, the pictures freed) before it
// is started again or the console restarts.
static void leave_tidy(IDirect3DDevice9 *dev)
{
    GamesSave(s_games);
    SettingsSave(&g_settings);
    fans_on_exit();
    xb_audio_music_stop();
    UiImageFlush(dev);
}

// 1: A took a choice that leaves the library (Ajustes: the squares' page); the others never come back.
static int quick_input(IDirect3DDevice9 *dev, WORD b)
{
    if (b & (XINPUT_GAMEPAD_B | XINPUT_GAMEPAD_START)) { s_quickOpen = 0; return 0; }
    if (b & XINPUT_GAMEPAD_DPAD_DOWN) s_quickSel = (s_quickSel + 1) % QUICK_COUNT;
    if (b & XINPUT_GAMEPAD_DPAD_UP) s_quickSel = (s_quickSel + QUICK_COUNT - 1) % QUICK_COUNT;
    if (!(b & XINPUT_GAMEPAD_A)) return 0;
    s_quickOpen = 0;
    switch (s_quickSel)
    {
    case QUICK_SETTINGS: return 1;
    case QUICK_RELAUNCH:
        H64_INFO("[main] LAIKA Launch started again");
        leave_tidy(dev);
        XLaunchNewImage("game:\\default.xex", 0);
        H64_ERROR("[main] XLaunchNewImage(game:\\default.xex) returned");
        Toast("No se pudo reiniciar LAIKA Launch");
        SettingsApply(&g_settings);
        break;
    case QUICK_REBOOT:
        H64_INFO("[main] console restart");
        leave_tidy(dev);
        HalReturnToFirmware(1);
        break;
    }
    return 0;
}

// A small card in the middle, the screen dimmed under it; it rises in.
static void quick_draw(void)
{
    const float in = (UiTime() - s_quickAt) / 0.15f > 1 ? 1.0f : (UiTime() - s_quickAt) / 0.15f;
    const float w = 440, h = 72 + QUICK_COUNT * 64.0f, x = (UI_WIDTH - w) * 0.5f, y = (UI_HEIGHT - h) * 0.5f + (1 - in) * 20;
    int i;
    if (!s_quickOpen) return;
    UiRect(0, 0, UI_WIDTH, UI_HEIGHT, D3DCOLOR_ARGB((int)(150 * in), 4, 5, 10));
    UiSetShift(0, 0, in);
    UiShadow(x, y + 12, w, h, 18, 40, D3DCOLOR_ARGB(170, 0, 0, 0));
    UiRoundRect(x, y, w, h, UiPanelRadius(18), D3DCOLOR_ARGB(250, 26, 30, 44), D3DCOLOR_ARGB(250, 20, 23, 34));
    UiRoundRing(x, y, w, h, UiPanelRadius(18), 1.5f, AccentColor(140));
    UiText(UI_BOLD, 13, x + 26, y + 30, COL_DIM, "LAIKA LAUNCH", UI_LEFT);
    for (i = 0; i < QUICK_COUNT; i++)
    {
        const float ry = y + 52 + i * 64.0f;
        const int sel = i == s_quickSel;
        if (sel) DrawSelectRow(x + 12, ry, w - 24, 56);
        UiSetScale(x + 46, ry + 28, 1.3f);
        LLIconCol(s_quickIcons[i], x + 46, ry + 28, sel);
        UiSetScale(0, 0, 1);
        UiText(sel ? UI_BOLD : UI_REGULAR, 17, x + 76, ry + 20, COL_TEXT, s_quickNames[i], UI_LEFT);
        UiText(UI_REGULAR, 12, x + 76, ry + 40, COL_DIM, s_quickSubs[i], UI_LEFT);
    }
    UiSetShift(0, 0, 1);
}

// ---- The home (approved design D): the last game's art behind, a greeting, the weather, "Seguir jugando", a dock ----
enum { DOCK_360 = 0, DOCK_ARCADE, DOCK_XBOX, DOCK_APPS, DOCK_EMU, DOCK_SETTINGS, DOCK_COUNT };
static const char *const s_dockNames[DOCK_COUNT] = { "Xbox 360", "Arcade", "Xbox Cl\xC3\xA1sico", "V\xC3\xAD" "deo y apps", "Emuladores", "Ajustes" };
static const unsigned char s_dockIcons[DOCK_COUNT] = { 0, UI_ICON_CONTROLS, UI_ICON_PLAY, UI_ICON_SCREEN, UI_ICON_SYSTEM, UI_ICON_GEAR };
static const int s_dockTabs[DOCK_COUNT] = { TAB_360, TAB_ARCADE, TAB_XBOX, TAB_HOMEBREW, TAB_EMU, -1 };
static int s_homeSel;
static int s_settingsBack = SCR_HOME, s_toolBack = SCR_HOME;   // where Ajustes, and the tools opened from it, go back to

// The game played last (the home's picture and "Seguir jugando"); NULL when none was played from LAUNCH.
static Game *home_game(void)
{
    int i, best = -1;
    for (i = 0; i < (int)s_games.size(); i++)
        if (s_games[i].lastPlayed && !s_games[i].hidden && (best < 0 || s_games[i].lastPlayed > s_games[best].lastPlayed)) best = i;
    return best < 0 ? NULL : &s_games[best];
}

// The library opened on a dock section's tab.
static void home_open_tab(int tab)
{
    remember_selection();
    s_tab = tab;
    build_view();
    s_pos = (float)s_sel;
}

static const char *const s_homeStyleNames[HOME_COUNT] = { "Saludo", "Reloj", "Lista", "Canales" };
static const D3DCOLOR s_dockCols[DOCK_COUNT] = {
    D3DCOLOR_ARGB(255, 34, 152, 72), D3DCOLOR_ARGB(255, 212, 52, 52), D3DCOLOR_ARGB(255, 72, 78, 98), D3DCOLOR_ARGB(255, 58, 104, 214),
    D3DCOLOR_ARGB(255, 124, 74, 196), D3DCOLOR_ARGB(255, 52, 120, 210) };

// A dock section's symbol, `k` times its size, white when chosen (or `white`).
static void dock_icon(int i, float cx, float cy, float k, int sel, int white)
{
    if (i == DOCK_360)
    {
        const D3DCOLOR c = sel || white ? COL_TEXT : D3DCOLOR_ARGB(255, 150, 210, 120);
        UiRoundRing(cx - 11 * k, cy - 11 * k, 22 * k, 22 * k, 11 * k, 2.3f * k, c);
        UiCircle(cx, cy, 3 * k, c);
        return;
    }
    UiSetScale(cx, cy, k);
    if (white) LLIcon(s_dockIcons[i], cx, cy, COL_TEXT);
    else LLIconCol(s_dockIcons[i], cx, cy, sel);
    UiSetScale(0, 0, 1);
}

// A few words under a section: its games, the players online.
static void dock_sub(int i, char *out, int size)
{
    out[0] = 0;
    if (s_dockTabs[i] >= 0)
    {
        const int n = tab_count(s_dockTabs[i]);
        _snprintf(out, size - 1, n == 1 ? "1 juego" : "%d juegos", n);
        if (i == DOCK_APPS) _snprintf(out, size - 1, n == 1 ? "1 app" : "%d apps", n);
    }
    out[size - 1] = 0;
}

// The section's games played last first (up to `max`, s_games indices); the count.
static int dock_recent(int i, int *idx, int max)
{
    int n = 0, k, j;
    if (s_dockTabs[i] < 0) return 0;
    for (k = 0; k < (int)s_games.size(); k++)
    {
        if (!in_tab(s_games[k], s_dockTabs[i])) continue;
        for (j = n < max ? n : max - 1; j > 0 && s_games[idx[j - 1]].lastPlayed < s_games[k].lastPlayed; j--) idx[j] = idx[j - 1];
        if (j < max) { idx[j] = k; if (n < max) n++; }
    }
    return n;
}

// The weather of the main city and the time, small, its right end at x (the styles without the greeting).
static void home_corner(float x, float cy)
{
    static WeatherCity wc[WEATHER_MAX_CITIES];
    SYSTEMTIME st;
    char t[16];
    float w;
    GetLocalTime(&st);
    _snprintf(t, sizeof(t) - 1, "%d:%02d", st.wHour, st.wMinute);
    t[sizeof(t) - 1] = 0;
    w = UiTextShadowed(UI_BOLD, 24, x, cy, COL_TEXT, t, UI_RIGHT);
    if (WeatherGet(wc) && wc[0].ok)
    {
        char n[64];
        float nw;
        UiTextFit(UI_REGULAR, 15, 160, wc[0].name, n, sizeof(n));
        nw = UiTextWidth(UI_REGULAR, 15, n);
        UiTextShadowed(UI_REGULAR, 15, x - w - 24, cy, D3DCOLOR_ARGB(255, 220, 224, 232), n, UI_RIGHT);
        nw += 8 + WeatherTempDraw(UI_REGULAR, 15, x - w - 32 - nw, cy, D3DCOLOR_ARGB(255, 220, 224, 232), wc[0].temp, UI_RIGHT);
        WeatherIcon(wc[0].code, wc[0].isDay, x - w - 44 - nw, cy, 12, 1.0f);
    }
}

// Style "Reloj": the time big in the middle, the date and the weather under it, the sections in a row, the last game.
static void home_draw_clock(void)
{
    static const char *const days[] = { "domingo", "lunes", "martes", "mi\xC3\xA9rcoles", "jueves", "viernes", "s\xC3\xA1" "bado" };
    static const char *const months[] = { "enero", "febrero", "marzo", "abril", "mayo", "junio", "julio", "agosto", "septiembre", "octubre",
                                          "noviembre", "diciembre" };
    static WeatherCity wc[WEATHER_MAX_CITIES];
    SYSTEMTIME st;
    char text[160], sub[48];
    int i;
    Game *last = home_game();
    GetLocalTime(&st);
    UiRect(0, 0, UI_WIDTH, UI_HEIGHT, D3DCOLOR_ARGB(110, 4, 6, 12));
    _snprintf(text, sizeof(text) - 1, "%d:%02d", st.wHour, st.wMinute);
    text[sizeof(text) - 1] = 0;
    UiTextShadowed(UI_REGULAR, 104, UI_WIDTH * 0.5f, 170, COL_TEXT, text, UI_CENTER);
    _snprintf(text, sizeof(text) - 1, "%s %d de %s", days[st.wDayOfWeek % 7], st.wDay, months[(st.wMonth + 11) % 12]);
    text[sizeof(text) - 1] = 0;
    UiTextShadowed(UI_REGULAR, 20, UI_WIDTH * 0.5f, 250, D3DCOLOR_ARGB(255, 205, 210, 222), text, UI_CENTER);
    if (WeatherGet(wc) && wc[0].ok)
    {
        float w;
        _snprintf(text, sizeof(text) - 1, "  %s  " UI_CH_MIDDOT "  %s", wc[0].name, WeatherText(wc[0].code));
        text[sizeof(text) - 1] = 0;
        w = 40 + UiTextWidth(UI_REGULAR, 17, "00") + 10 + UiTextWidth(UI_REGULAR, 17, text);
        WeatherIcon(wc[0].code, wc[0].isDay, UI_WIDTH * 0.5f - w * 0.5f + 16, 292, 15, 1.0f);
        w = UI_WIDTH * 0.5f - w * 0.5f + 40 + WeatherTempDraw(UI_REGULAR, 17, UI_WIDTH * 0.5f - w * 0.5f + 40, 292, D3DCOLOR_ARGB(255, 210, 214, 225), wc[0].temp, UI_LEFT);
        UiTextShadowed(UI_REGULAR, 17, w, 292, D3DCOLOR_ARGB(255, 210, 214, 225), text, UI_LEFT);
    }
    for (i = 0; i < DOCK_COUNT; i++)
    {
        const float cx = UI_WIDTH * 0.5f + (i - (DOCK_COUNT - 1) * 0.5f) * 142, cy = 430;
        const int sel = i == s_homeSel;
        if (sel)
        {
            UiRoundRect(cx - 64, cy - 70, 128, 150, UiPanelRadius(24), D3DCOLOR_ARGB(40, 255, 255, 255), D3DCOLOR_ARGB(30, 255, 255, 255));
            UiRoundRing(cx - 64, cy - 70, 128, 150, UiPanelRadius(24), 2, D3DCOLOR_ARGB(210, 255, 255, 255));
        }
        dock_icon(i, cx, cy - 18, 2.0f, sel, 0);
        UiText(sel ? UI_BOLD : UI_REGULAR, 15, cx, cy + 30, COL_TEXT, s_dockNames[i], UI_CENTER);
        dock_sub(i, sub, sizeof(sub));
        if (sub[0]) UiText(UI_REGULAR, 12, cx, cy + 52, COL_DIM, sub, UI_CENTER);
    }
    if (last)
    {
        char fit[96];
        DrawGameCover(last, UI_WIDTH * 0.5f - 160, 560, 34, 48);
        UiText(UI_REGULAR, 12, UI_WIDTH * 0.5f - 114, 574, COL_DIM, "Seguir jugando  (RB)", UI_LEFT);
        UiTextFit(UI_BOLD, 15, 280, last->name, fit, sizeof(fit));
        UiText(UI_BOLD, 15, UI_WIDTH * 0.5f - 114, 594, COL_TEXT, fit, UI_LEFT);
    }
}

// Style "Lista": the sections as big words on the left, the chosen one's look on the right (its games, the players).
static void home_draw_list(void)
{
    int i;
    char text[160], fit[96];
    UiRoundRect(0, 0, 640, UI_HEIGHT, 0, D3DCOLOR_ARGB(170, 4, 6, 12), D3DCOLOR_ARGB(170, 4, 6, 12));
    home_corner(UI_WIDTH - 48, 44);
    for (i = 0; i < DOCK_COUNT; i++)
    {
        const int sel = i == s_homeSel;
        const float y = 140 + i * 60;
        if (sel) UiRect(56, y - 22, 6, 44, AccentColor(255));
        UiTextShadowed(sel ? UI_BOLD : UI_REGULAR, sel ? 40 : 30, 84, y, sel ? COL_TEXT : D3DCOLOR_ARGB(255, 150, 158, 178), s_dockNames[i], UI_LEFT);
    }
    UiPanel(660, 110, 572, 500, 20);
    if (s_dockTabs[s_homeSel] >= 0)
    {
        int idx[4], n = dock_recent(s_homeSel, idx, 4), k;
        dock_sub(s_homeSel, text, sizeof(text));
        UiText(UI_BOLD, 22, 690, 148, COL_TEXT, text, UI_LEFT);
        if (n && s_games[idx[0]].lastPlayed)
        {
            char ago[32];
            format_ago(s_games[idx[0]].lastPlayed, ago, sizeof(ago));
            _snprintf(text, sizeof(text) - 1, "\xC3\x9Altimo: %s  " UI_CH_MIDDOT "  %s", s_games[idx[0]].name, ago);
            text[sizeof(text) - 1] = 0;
            UiTextFit(UI_REGULAR, 14, 510, text, fit, sizeof(fit));
            UiText(UI_REGULAR, 14, 690, 176, COL_DIM, fit, UI_LEFT);
        }
        for (k = 0; k < n; k++) DrawGameCover(&s_games[idx[k]], 690 + k * 130.0f, 210, 116, 164);
        if (!n) UiText(UI_REGULAR, 16, 690, 260, COL_DIM, "Todav\xC3\xAD" "a no hay nada aqu\xC3\xAD", UI_LEFT);
    }
    else
    {
        dock_icon(s_homeSel, 730, 170, 2.4f, 0, 0);
        UiText(UI_BOLD, 26, 780, 170, COL_TEXT, s_dockNames[s_homeSel], UI_LEFT);
        UiText(UI_REGULAR, 15, 690, 230, D3DCOLOR_ARGB(255, 205, 210, 222), 0 ? "" : "Biblioteca, interfaz, m\xC3\xBAsica, clima, ventiladores y m\xC3\xA1s.", UI_LEFT);
    }
    // who is in LAIKA Online now
    UiText(UI_BOLD, 13, 690, 420, COL_DIM, "AHORA EN LAIKA ONLINE", UI_LEFT);
    for (i = 0; i < 3 && s_band.ok && i < s_band.users; i++)
    {
        const OnlineUser &u = s_band.user[i];
        LLAvatar(704, 458 + i * 42.0f, 14, u.avatar, u.name);
        _snprintf(text, sizeof(text) - 1, "%s  " UI_CH_MIDDOT "  %s", u.name, u.status[0] ? u.status : u.inRoom ? "En una sala" : "En el lobby");
        text[sizeof(text) - 1] = 0;
        UiTextFit(UI_REGULAR, 14, 480, text, fit, sizeof(fit));
        UiText(UI_REGULAR, 14, 728, 458 + i * 42.0f, COL_TEXT, fit, UI_LEFT);
    }
    if (!s_band.ok || !s_band.users) UiText(UI_REGULAR, 14, 690, 458, COL_DIM, s_band.ok ? "Nadie conectado ahora" : "Conectando" UI_CH_ELLIPSIS, UI_LEFT);
}

// Style "Canales": the chosen section a big card (its colour, its games played last), its neighbours smaller beside it.
static void home_draw_channels(void)
{
    int k;
    char text[96];
    home_corner(UI_WIDTH - 48, 44);
    for (k = -1; k <= 1; k += 2)
    {
        const int i = s_homeSel + k;
        float x;
        if (i < 0 || i >= DOCK_COUNT) continue;
        x = k < 0 ? 100.0f : UI_WIDTH - 100.0f - 240;
        UiRoundRect(x, 220, 240, 280, UiPanelRadius(18), UiAlpha(s_dockCols[i], 0.6f), UiAlpha(s_dockCols[i], 0.5f));
        dock_icon(i, x + 120, 320, 2.4f, 0, 1);
        UiText(UI_BOLD, 18, x + 120, 410, COL_TEXT, s_dockNames[i], UI_CENTER);
        dock_sub(i, text, sizeof(text));
        if (text[0]) UiText(UI_REGULAR, 13, x + 120, 436, D3DCOLOR_ARGB(235, 255, 255, 255), text, UI_CENTER);
    }
    {
        const float x = 370, y = 180, w = 540, h = 350;
        int idx[3], n = dock_recent(s_homeSel, idx, 3), j;
        UiShadow(x, y + 14, w, h, 22, 40, D3DCOLOR_ARGB(170, 0, 0, 0));
        UiRoundRect(x, y, w, h, UiPanelRadius(22), s_dockCols[s_homeSel], UiAlpha(s_dockCols[s_homeSel], 0.85f));
        UiRoundRing(x, y, w, h, UiPanelRadius(22), 3, D3DCOLOR_ARGB(230, 255, 255, 255));
        dock_icon(s_homeSel, x + 52, y + 52, 2.2f, 0, 1);
        UiText(UI_BOLD, 30, x + 30, y + h - 62, COL_TEXT, s_dockNames[s_homeSel], UI_LEFT);
        dock_sub(s_homeSel, text, sizeof(text));
        UiText(UI_REGULAR, 15, x + 30, y + h - 28, D3DCOLOR_ARGB(235, 255, 255, 255), text, UI_LEFT);
        for (j = 0; j < n; j++) DrawGameCover(&s_games[idx[n - 1 - j]], x + w - 30 - (j + 1) * 112.0f, y + 40, 100, 140);
    }
    for (k = 0; k < DOCK_COUNT; k++)
        UiCircle(UI_WIDTH * 0.5f - (DOCK_COUNT - 1) * 10 + k * 20.0f, 566, 4, k == s_homeSel ? COL_TEXT : D3DCOLOR_ARGB(255, 90, 96, 116));
}

static void home_draw_greet(void)
{
    static const char *const days[] = { "domingo", "lunes", "martes", "mi\xC3\xA9rcoles", "jueves", "viernes", "s\xC3\xA1" "bado" };
    static const char *const months[] = { "enero", "febrero", "marzo", "abril", "mayo", "junio", "julio", "agosto", "septiembre", "octubre",
                                          "noviembre", "diciembre" };
    static WeatherCity wc[WEATHER_MAX_CITIES];
    SYSTEMTIME st;
    char name[32], text[200];
    int avatar = -1, i, cities;
    float x;
    Game *last = home_game();
    GetLocalTime(&st);
    // the foot dark for the dock
    UiRoundRect(0, 300, UI_WIDTH, UI_HEIGHT - 300, 0, D3DCOLOR_ARGB(0, 4, 6, 12), D3DCOLOR_ARGB(230, 4, 6, 12));
    // the greeting: the LAIKA 64 gamertag (else the Xbox profile's)
    if (!LLMyLaika(name, sizeof(name), &avatar))
    {
        avatar = -1;
        if (XUserGetSigninState(0) == eXUserSigninState_NotSignedIn || XUserGetName(0, name, sizeof(name)) != ERROR_SUCCESS) name[0] = 0;
    }
    _snprintf(text, sizeof(text) - 1, "%s%s%s", st.wHour >= 5 && st.wHour < 12 ? "Buenos d\xC3\xAD" "as" : st.wHour >= 12 && st.wHour < 20 ? "Buenas tardes" : "Buenas noches",
              name[0] ? ", " : "", name);
    text[sizeof(text) - 1] = 0;
    if (avatar >= 0 || name[0]) LLAvatar(70, 132, 22, avatar, name);
    UiTextShadowed(UI_REGULAR, 38, name[0] || avatar >= 0 ? 106 : 48, 132, COL_TEXT, text, UI_LEFT);
    // the weather, the time, the date
    x = 48;
    cities = WeatherGet(wc);
    if (cities && wc[0].ok)
    {
        WeatherIcon(wc[0].code, wc[0].isDay, x + 16, 186, 15, 1.0f);
        x += 38;
        x += WeatherTempDraw(UI_REGULAR, 17, x, 186, D3DCOLOR_ARGB(255, 220, 224, 232), wc[0].temp, UI_LEFT);
        _snprintf(text, sizeof(text) - 1, " en %s  " UI_CH_MIDDOT "  ", wc[0].name);
        text[sizeof(text) - 1] = 0;
        x += UiTextShadowed(UI_REGULAR, 17, x, 186, D3DCOLOR_ARGB(255, 220, 224, 232), text, UI_LEFT);
    }
    _snprintf(text, sizeof(text) - 1, "%d:%02d  " UI_CH_MIDDOT "  %s %d de %s", st.wHour, st.wMinute, days[st.wDayOfWeek % 7], st.wDay, months[(st.wMonth + 11) % 12]);
    text[sizeof(text) - 1] = 0;
    UiTextShadowed(UI_REGULAR, 17, x, 186, D3DCOLOR_ARGB(255, 220, 224, 232), text, UI_LEFT);
    // "Seguir jugando"
    if (last)
    {
        char fit[96];
        UiRoundRect(48, 224, 420, 84, UiPanelRadius(16), D3DCOLOR_ARGB(70, 255, 255, 255), D3DCOLOR_ARGB(50, 255, 255, 255));
        UiRoundRing(48, 224, 420, 84, UiPanelRadius(16), 1, D3DCOLOR_ARGB(70, 255, 255, 255));
        DrawGameCover(last, 62, 234, 46, 64);
        UiText(UI_REGULAR, 12, 124, 250, COL_DIM, "Seguir jugando", UI_LEFT);
        UiTextFit(UI_BOLD, 18, 290, last->name, fit, sizeof(fit));
        UiText(UI_BOLD, 18, 124, 278, COL_TEXT, fit, UI_LEFT);
        UiFooter(436, 266, "RB:");
    }
    // the dock
    {
        const float step = 124, w = DOCK_COUNT * step + 24, x0 = (UI_WIDTH - w) * 0.5f;
        UiRoundRect(x0, 506, w, 112, UiPanelRadius(30), D3DCOLOR_ARGB(200, 20, 24, 36), D3DCOLOR_ARGB(200, 16, 19, 28));
        UiRoundRing(x0, 506, w, 112, UiPanelRadius(30), 1, D3DCOLOR_ARGB(50, 255, 255, 255));
        for (i = 0; i < DOCK_COUNT; i++)
        {
            const float cx = x0 + 12 + step * (i + 0.5f), cy = 550;
            const int sel = i == s_homeSel;
            if (sel)
            {
                UiRoundRect(cx - 52, 516, 104, 92, UiPanelRadius(20), D3DCOLOR_ARGB(46, 255, 255, 255), D3DCOLOR_ARGB(36, 255, 255, 255));
                UiRoundRing(cx - 52, 516, 104, 92, UiPanelRadius(20), 2, D3DCOLOR_ARGB(220, 255, 255, 255));
            }
            if (i == DOCK_360)
            {
                // a disc
                UiRoundRing(cx - 17, cy - 17, 34, 34, 17, 3.5f, sel ? COL_TEXT : D3DCOLOR_ARGB(255, 150, 210, 120));
                UiCircle(cx, cy, 4.5f, sel ? COL_TEXT : D3DCOLOR_ARGB(255, 150, 210, 120));
            }
            else
            {
                UiSetScale(cx, cy, 1.6f);
                LLIconCol(s_dockIcons[i], cx, cy, sel);
                UiSetScale(0, 0, 1);
            }
            UiText(sel ? UI_BOLD : UI_REGULAR, 13, cx, 590, COL_TEXT, s_dockNames[i], UI_CENTER);
        }
    }
}

static void home_draw(void)
{
    char right[48];
    switch (g_settings.homeStyle)
    {
    case HOME_CLOCK: home_draw_clock(); break;
    case HOME_LIST: home_draw_list(); break;
    case HOME_CHANNELS: home_draw_channels(); break;
    default: home_draw_greet(); break;
    }
    _snprintf(right, sizeof(right) - 1, "Inicio: %s", s_homeStyleNames[g_settings.homeStyle]);
    right[sizeof(right) - 1] = 0;
    DrawFooter(home_game() ? "A:Abrir|DPAD:Elegir|RB:Seguir jugando|BACK:Estilo|START:Ajustes" : "A:Abrir|DPAD:Elegir|BACK:Estilo|START:Ajustes", right);
}

// The home's buttons: the screen to go to (SCR_HOME: stay).
static int home_input(IDirect3DDevice9 *dev, WORD b)
{
    if (b & (XINPUT_GAMEPAD_DPAD_RIGHT | XINPUT_GAMEPAD_DPAD_DOWN)) { if (s_homeSel + 1 < DOCK_COUNT) s_homeSel++; }
    if (b & (XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_DPAD_UP)) { if (s_homeSel > 0) s_homeSel--; }
    if (b & XINPUT_GAMEPAD_BACK)
    {
        char text[48];
        g_settings.homeStyle = (g_settings.homeStyle + 1) % HOME_COUNT;
        SettingsSave(&g_settings);
        _snprintf(text, sizeof(text) - 1, "Inicio: %s", s_homeStyleNames[g_settings.homeStyle]);
        text[sizeof(text) - 1] = 0;
        Toast(text);
    }
    if (b & XINPUT_GAMEPAD_RIGHT_SHOULDER)
    {
        Game *last = home_game();
        if (last) launch(dev, last);
    }
    if (!(b & XINPUT_GAMEPAD_A)) return SCR_HOME;
    if (s_dockTabs[s_homeSel] >= 0) { home_open_tab(s_dockTabs[s_homeSel]); return SCR_LIBRARY; }
    SystemScreenOpen();
    s_settingsBefore = g_settings;
    s_settingsBack = SCR_HOME;
    return SCR_SYSTEM;
}

// ---- Launching ----
static void launch(IDirect3DDevice9 *dev, Game *g)
{
    g->plays++;
    g->lastPlayed = GamesNow();
    GamesSave(s_games);
    H64_INFO("[launch] %s (%08X): %s", g->name, g->titleId, g->path);
    activity_launch(g->titleId);
    fans_on_exit();
    xb_audio_ui_sound(XB_SFX_LAUNCH);
    xb_audio_music_stop();
    UiImageFlush(dev);
    XLaunchNewImage(g->path, 0);
    H64_ERROR("[launch] XLaunchNewImage returned");
    Toast("No se pudo iniciar el juego");
    SettingsApply(&g_settings);
}

// ---- The library's changes from the worker ----
static void apply_worker(IDirect3DDevice9 *dev)
{
    std::vector<Game> found;
    ScrapeResult r;
    int changed = 0, i;
    if (!GameOptsActive() && LibTakeScan(&found))
    {
        remember_selection();
        s_games = found;
        GamesSave(s_games);
        build_view();
        scrape_new(0);
        if (s_searchIndexReady) search_index_build();
        H64_INFO("[main] scan: %d games", (int)s_games.size());
    }
    while (LibTakeResult(&r))
    {
        for (i = 0; i < (int)s_games.size(); i++)
        {
            Game &g = s_games[i];
            if (_stricmp(g.path, r.path)) continue;
            if (!g.renamed)
            {
                strncpy(g.name, r.name, sizeof(g.name) - 1);
                g.name[sizeof(g.name) - 1] = 0;
                GamesCleanName(g.name);
            }
            g.cat = r.cat;
            if (r.newBackground && g.titleId == s_bg.titleId) s_bgDirty = 1;
            if (g.titleId == s_infoTid) s_infoTid = 0xFFFFFFFF;   // read again (the information may be new)
            g.scraped = r.scraped;
            if (r.scraped == SCRAPE_DONE) { cover_forget(dev, g.titleId); if (g.titleId == s_bg.titleId) s_bgDirty = 1; }
            changed = 1;
        }
    }
    if (changed)
    {
        static DWORD savedAt;
        remember_selection();
        build_view();
        if (GetTickCount() - savedAt > 3000) { GamesSave(s_games); savedAt = GetTickCount(); }
    }
}

// Ajustes left: saved, and the covers and names looked up again when what they follow changed.
static void settings_done(const Settings *before)
{
    SettingsSave(&g_settings);
    push_prefs();
    s_bgDirty = 1;
    if (before->coverRegion != g_settings.coverRegion || before->nameLang != g_settings.nameLang ||
        before->nameSource != g_settings.nameSource || before->regionFallback != g_settings.regionFallback ||
        (!before->extras && g_settings.extras) || before->gameBg != g_settings.gameBg)
    {
        // the covers and names looked up again as now asked (those picked or named by hand stay)
        int i;
        for (i = 0; i < (int)s_games.size(); i++) s_games[i].scraped = SCRAPE_NONE;
        if (before->nameLang != g_settings.nameLang) { GamesLoadPaths(&s_paths); LibRequestScan(s_paths, s_games); }
        else scrape_new(0);
        Toast("Buscando portadas y nombres con los ajustes nuevos" UI_CH_ELLIPSIS);
    }
}

// ---- The DVD drive: the disc in the tray shown in the library while it is in; a disc put in asks what to do ----
static int s_discSeen = -1;      // insertions counted when the drive was first looked at (a disc in at start asks nothing)
static int s_discPending;        // a disc put in, its question not shown yet (another page was open)
static int s_discPop, s_discPopSel;
static int s_tuBack;             // the page a game's title updates go back to (its details, or the library's updates)

static Game *disc_game(void)
{
    int i;
    for (i = 0; i < (int)s_games.size(); i++)
        if (GamesIsDisc(&s_games[i])) return &s_games[i];
    return NULL;
}

static void disc_update(void)
{
    DiscState d;
    Game *g = disc_game();
    if (GameOptsActive()) return;   // the options hold a pointer into s_games: the list stays as it is meanwhile
    DiscGet(&d);
    if (d.present && (!g || g->titleId != d.titleId))
    {
        Game n;
        const Game *same = FindGameByTitle(d.titleId);
        std::vector<Game> todo;
        remember_selection();
        if (g) s_games.erase(s_games.begin() + (g - &s_games[0]));
        memset(&n, 0, sizeof(n));
        strcpy(n.path, DISC_PATH);
        n.titleId = d.titleId;
        n.kind = KIND_XEX;
        n.cat = CAT_360;
        n.scraped = SCRAPE_NONE;
        if (same && !GamesIsDisc(same)) strncpy(n.name, same->name, sizeof(n.name) - 1);
        else strcpy(n.name, "Disco de Xbox 360");
        s_games.push_back(n);
        todo.push_back(n);
        LibRequestScrape(todo);   // its name and cover
        build_view();
    }
    else if (!d.present && g)
    {
        remember_selection();
        s_games.erase(s_games.begin() + (g - &s_games[0]));
        build_view();
        s_discPop = s_discPending = 0;
    }
    if (d.checked && s_discSeen < 0) s_discSeen = d.insertions;
    if (s_discSeen >= 0 && d.insertions != s_discSeen)
    {
        s_discSeen = d.insertions;
        if (d.present && g_settings.discAction != DISC_NOTHING) s_discPending = 1;
    }
}

// The disc put in: its question (Ajustes > Biblioteca > Al meter un disco: Preguntar), or played at once. 1 when it took `b`.
static int disc_input(IDirect3DDevice9 *dev, WORD b, int *screen)
{
    Game *g = disc_game();
    if (s_discPending && (*screen == SCR_HOME || *screen == SCR_LIBRARY || *screen == SCR_MENU || *screen == SCR_DETAILS) && !GameOptsActive())
    {
        s_discPending = 0;
        if (g && g_settings.discAction == DISC_PLAY) { launch(dev, g); return 1; }
        if (g) { s_discPop = 1; s_discPopSel = 0; }
    }
    if (!s_discPop) return 0;
    if (!g) { s_discPop = 0; return 0; }
    if (b & XINPUT_GAMEPAD_DPAD_DOWN) s_discPopSel = (s_discPopSel + 1) % 3;
    if (b & XINPUT_GAMEPAD_DPAD_UP) s_discPopSel = (s_discPopSel + 2) % 3;
    if (b & XINPUT_GAMEPAD_B) s_discPop = 0;
    else if (b & XINPUT_GAMEPAD_Y) { s_discPop = 0; DiscEject(); }
    else if (b & XINPUT_GAMEPAD_A)
    {
        s_discPop = 0;
        if (s_discPopSel == 0) launch(dev, g);
        else if (s_discPopSel == 1)
        {
            strcpy(s_selPath, DISC_PATH);
            s_tab = TAB_ALL;
            build_view();
            s_pos = (float)s_sel;
            details_open();
            *screen = SCR_DETAILS;
        }
        else DiscEject();
    }
    return 1;
}

static void draw_disc_pop(void)
{
    static const char *const opts[3] = { "Jugar", "Ver detalles", "Expulsar disco" };
    DiscState d;
    Game *g = disc_game();
    char text[160], fit[160];
    int i;
    if (!s_discPop || !g) return;
    DiscGet(&d);
    UiRect(0, 0, UI_WIDTH, UI_HEIGHT, D3DCOLOR_ARGB(170, 8, 9, 14));
    UiPanel(290, 150, 700, 410, 20);
    draw_cover(*g, 326, 186, 190, 266, 0, 0);
    UiRoundRect(326, 462, 190, 26, 8, D3DCOLOR_ARGB(255, 25, 28, 42), D3DCOLOR_ARGB(255, 25, 28, 42));
    UiRoundRing(337, 467, 16, 16, 8, 2, COL_TEXT);
    UiCircle(345, 475, 3, COL_TEXT);
    UiText(UI_BOLD, 12, 362, 475, COL_TEXT, "Disco en la bandeja", UI_LEFT);
    UiText(UI_BOLD, 12, 548, 198, COL_DIM, "DISCO DETECTADO", UI_LEFT);
    UiTextFit(UI_BOLD, 28, 410, g->name, fit, sizeof(fit));
    UiText(UI_BOLD, 28, 548, 232, COL_TEXT, fit, UI_LEFT);
    if (d.discs > 1) _snprintf(text, sizeof(text) - 1, "Xbox 360  " UI_CH_MIDDOT "  Disco %d de %d  " UI_CH_MIDDOT "  Title ID %08X", d.disc, d.discs, g->titleId);
    else _snprintf(text, sizeof(text) - 1, "Xbox 360  " UI_CH_MIDDOT "  Title ID %08X", g->titleId);
    text[sizeof(text) - 1] = 0;
    UiText(UI_REGULAR, 14, 548, 262, COL_DIM, text, UI_LEFT);
    for (i = 0; i < 3; i++)
    {
        float y = 300 + i * 54.0f;
        if (i == s_discPopSel) DrawSelectRow(536, y, 424, 48);
        UiText(i == s_discPopSel ? UI_BOLD : UI_REGULAR, 17, 556, y + 24, COL_TEXT, opts[i], UI_LEFT);
    }
    UiRect(548, 504, 406, 1, COL_LINE);
    UiText(UI_REGULAR, 12, 548, 528, COL_DIM, "Ajustes > Biblioteca > Al meter un disco:  Preguntar / Jugar directo / Nada", UI_LEFT);
    DrawFooter("A:Elegir|Y:Expulsar|B:Cerrar", NULL);
}

// ---- The boot screen (the approved design): LAIKA 64's intro, short - still stars, the jump to hyperspace, "LAIKA
// LAUNCH" in the logo's chrome letters flying in from the stars' vanishing point, a flash as it lands, the stars
// slowing back to points, then black. 2.2 s; A, B or START skip it. ----
#define BOOT_STARS 360
#define BOOT_FOCAL 520.0f
struct BootStar { float x, y, z, ph; D3DCOLOR col; };
static BootStar s_bootStar[BOOT_STARS];
static unsigned s_bootSeed = 0x2468ACE1u;
static float boot_rand(float lo, float hi)
{
    s_bootSeed = s_bootSeed * 1664525u + 1013904223u;
    return lo + (hi - lo) * ((s_bootSeed >> 8) & 0xFFFF) / 65535.0f;
}
static void boot_star_new(BootStar *s, float cx, float cy, float zlo, float zhi)
{
    static const D3DCOLOR cols[4] = { D3DCOLOR_ARGB(255, 255, 255, 255), D3DCOLOR_ARGB(255, 200, 210, 255),
                                      D3DCOLOR_ARGB(255, 190, 170, 255), D3DCOLOR_ARGB(255, 255, 230, 210) };
    s->z = boot_rand(zlo, zhi);
    s->x = (boot_rand(-60, UI_WIDTH + 60) - cx) * s->z / BOOT_FOCAL;
    s->y = (boot_rand(-60, UI_HEIGHT + 60) - cy) * s->z / BOOT_FOCAL;
    s->ph = boot_rand(0, 6.28f);
    s->col = cols[(int)boot_rand(0, 3.99f)];
}
static void boot_stars(float cx, float cy, float v, float dt, float now, float a)
{
    int i;
    for (i = 0; i < BOOT_STARS; i++)
    {
        BootStar *s = &s_bootStar[i];
        float close, sx, sy, tail, al;
        s->z -= v * dt;
        if (s->z < 0.12f) { boot_star_new(s, cx, cy, 3.0f, 4.0f); continue; }   // passed by: a new one far away
        sx = cx + s->x / s->z * BOOT_FOCAL;
        sy = cy + s->y / s->z * BOOT_FOCAL;
        if (sx < -50 || sx > UI_WIDTH + 50 || sy < -50 || sy > UI_HEIGHT + 50) continue;
        close = (4.0f - s->z) / 3.6f;
        close = close < 0 ? 0 : close > 1 ? 1 : close;
        al = (0.25f + 0.75f * close) * (v < 0.5f ? 0.75f + 0.25f * sinf(now * 4 + s->ph) : 1.0f) * a;
        tail = v * 0.055f > 1.2f ? 1.2f : v * 0.055f;   // the streak grows with the speed
        if (tail > 0.004f)
        {
            float xy[4];
            xy[0] = cx + s->x / (s->z + tail) * BOOT_FOCAL;
            xy[1] = cy + s->y / (s->z + tail) * BOOT_FOCAL;
            xy[2] = sx;
            xy[3] = sy;
            UiPolyline(xy, 2, close < 0.5f ? 1.2f : 2.0f, 1.0f, (s->col & 0x00FFFFFF) | ((DWORD)(255 * al) << 24));
        }
        else UiCircle(sx, sy, 0.6f + 1.6f * close, (s->col & 0x00FFFFFF) | ((DWORD)(255 * al) << 24));
    }
}
static float boot_ease(float x) { x = x < 0 ? 0 : x > 1 ? 1 : x; return x * x * (3 - 2 * x); }
// The flight's speed `u` seconds after the jump (LAIKA 64's, twice as quick).
static float boot_speed(float u)
{
    float s;
    u *= 2;
    if (u < 0) return 0;
    if (u < 0.8f) { s = boot_ease(u / 0.8f); return 6.0f * s * s; }
    if (u < 1.6f) return 6.0f;
    if (u < 2.5f) { s = boot_ease((u - 1.6f) / 0.9f); return 6.0f * (1 - s) + 0.05f; }
    return 0.05f;
}

static void boot_screen(IDirect3DDevice9 *dev)
{
    const float total = 2.2f, jump = 0.25f, start = UiTime(), cx = UI_WIDTH * 0.5f, cy = UI_HEIGHT * 0.5f - 20;
    float last = start;
    int i, nw = 0, nh = 0, jumped = 0;
    IDirect3DTexture9 *name = NULL;
    UiInput in;
    u8 *px = h64_png_decode(s_launchNamePng, sizeof(s_launchNamePng), &nw, &nh, LAUNCH_NAME_W * LAUNCH_NAME_H);
    if (px) { name = UiImageCreate(dev, px, nw, nh); free(px); }
    UiInputInit(&in);
    for (i = 0; i < BOOT_STARS; i++) boot_star_new(&s_bootStar[i], cx, cy, 0.4f, 4.0f);
    for (;;)
    {
        const float now = UiTime(), t = now - start, dt = now - last > 0.1f ? 0.1f : now - last, u = t - jump;
        const WORD down = UiInputPoll(&in);
        float fade, v, k;
        last = now;
        if (t >= total || (t > 0.3f && (down & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_B | XINPUT_GAMEPAD_START)))) break;
        if (!jumped && u >= 0) { jumped = 1; xb_audio_ui_sound(XB_SFX_LAUNCH); }
        fade = (t < 0.2f ? t / 0.2f : 1.0f) * (total - t < 0.3f ? (total - t) / 0.3f : 1.0f);
        v = boot_speed(u);
        dev->Clear(0, NULL, D3DCLEAR_TARGET, D3DCOLOR_ARGB(255, 2, 2, 8), 1.0f, 0);
        UiBegin(dev);
        UiShadow(cx - 450, cy - 260, 900, 520, 260, 200, D3DCOLOR_ARGB((int)((26 + 30 * v / 6) * fade), 60, 30, 120));   // a faint nebula
        boot_stars(cx, cy, v, dt, now, fade);
        // the letters: from a speck at the vanishing point to their size, a little overshoot as they land
        k = boot_ease((u - 0.3f) / 0.55f);
        if (k > 0 && name && nh)
        {
            const float b = u - 0.85f, sc = 0.05f + 0.95f * k + (b > 0 && b < 0.25f ? 0.03f * sinf(b / 0.25f * 3.1416f) : 0.0f);
            const float h = 72 * sc, w = h * nw / nh, al = (k * 2 > 1 ? 1.0f : k * 2) * fade;
            UiShadow(cx - w * 0.5f, cy - h * 0.5f, w, h, h * 0.5f, 60, D3DCOLOR_ARGB((int)(110 * k * fade), 110, 80, 230));
            UiImage(name, cx - w * 0.5f, cy - h * 0.5f, w, h, 0, D3DCOLOR_ARGB((int)(255 * al), 255, 255, 255));
        }
        if (u > 0.8f && u < 1.1f)
        {
            // the flash as they land
            const float fa = 1 - fabsf(u - 0.87f) / 0.23f;
            UiShadow(cx - 480, cy - 120, 960, 240, 120, 120, D3DCOLOR_ARGB((int)(170 * (fa > 0 ? fa : 0) * fade), 235, 230, 255));
        }
        UiEnd();
        UiPresent(dev);
    }
    if (name) UiImageRelease(dev, name);
}

int __cdecl main()
{
    IDirect3D9 *d3d;
    IDirect3DDevice9 *dev = NULL;
    D3DPRESENT_PARAMETERS pp;
    UiInput in;
    int screen = SCR_HOME;

    InitializeCriticalSection(&s_logLock);
    DeleteFileA("game:\\launch_prev.log");
    MoveFileA("game:\\launch.log", "game:\\launch_prev.log");
    s_log = _fsopen("game:\\launch.log", "w", _SH_DENYNO);
    h64_log_set_sink(file_sink);
    H64_INFO("[main] LAIKA Launch %s", H64_VERSION_STRING);
    MountDrives();

    SettingsLoad(&g_settings);
    d3d = Direct3DCreate9(D3D_SDK_VERSION);
    ZeroMemory(&pp, sizeof(pp));
    {
        int bw, bh;
        SettingsResolution(&g_settings, &bw, &bh);
        pp.BackBufferWidth = bw;
        pp.BackBufferHeight = bh;
    }
    pp.BackBufferFormat = D3DFMT_X8R8G8B8;
    pp.BackBufferCount = 1;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp.EnableAutoDepthStencil = FALSE;
    pp.PresentationInterval = D3DPRESENT_INTERVAL_ONE;
    if (d3d && FAILED(d3d->CreateDevice(0, D3DDEVTYPE_HAL, NULL, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, &dev)) && pp.BackBufferWidth != 1280)
    {
        // that size refused: the usual 720p
        H64_ERROR("[main] CreateDevice %ux%u failed, 1280x720", pp.BackBufferWidth, pp.BackBufferHeight);
        pp.BackBufferWidth = 1280;
        pp.BackBufferHeight = 720;
        dev = NULL;
        d3d->CreateDevice(0, D3DDEVTYPE_HAL, NULL, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, &dev);
    }
    if (!dev)
    {
        H64_ERROR("[main] CreateDevice failed");
        return 1;
    }
    s_dev = dev;
    UiSetBackBuffer(pp.BackBufferWidth, pp.BackBufferHeight);
    H64_INFO("[main] back buffer %ux%u", pp.BackBufferWidth, pp.BackBufferHeight);

    CreateDirectoryA(MUSIC_DIR, NULL);
    xb_audio_init();
    SettingsLoad(&g_settings);
    SettingsApply(&g_settings);
    GamesLoadPaths(&s_paths);
    GamesLoad(&s_games);
    // 0.3: covers by region (ScreenScraper, its answer checked by name: "Crysis" answered Crysis 3 first), the oldest
    // official XboxUnity cover, fan art backgrounds:
    // every game scraped again once (those not found, and those given a newer "official" fan cover)
    if (GetFileAttributesA("game:\\data\\scrape6") == 0xFFFFFFFF)
    {
        FILE *mark;
        int i;
        for (i = 0; i < (int)s_games.size(); i++)
            s_games[i].scraped = SCRAPE_NONE;
        mark = fopen("game:\\data\\scrape6", "w");
        if (mark) fclose(mark);
    }
    // 0.6: a background from Xbox.com for the games ScreenScraper gave none: those without one scraped again once
    // (bgfill2: the first pass asked over HTTPS, refused by its certificate)
    if (GetFileAttributesA("game:\\data\\bgfill2") == 0xFFFFFFFF)
    {
        FILE *mark;
        int i, n = 0;
        for (i = 0; i < (int)s_games.size(); i++)
        {
            char bg[128];
            BackgroundFile(s_games[i].titleId, bg, sizeof(bg));
            if (s_games[i].titleId && s_games[i].scraped != SCRAPE_NONE && GetFileAttributesA(bg) == 0xFFFFFFFF) { s_games[i].scraped = SCRAPE_NONE; n++; }
        }
        H64_INFO("[main] %d games without a background asked again", n);
        mark = fopen("game:\\data\\bgfill2", "w");
        if (mark) fclose(mark);
    }
    // 0.6: ScreenScraper's "not found" answers forgotten and the backgrounds fetched on their own dropped (some came
    // from a wrong game before the name check: Crysis had Crysis 3's fan art); every game scraped again once.
    // Backgrounds picked by hand (bgMode BG_PICTURE) stay.
    if (GetFileAttributesA("game:\\data\\ssretry1") == 0xFFFFFFFF)
    {
        FILE *mark;
        int i, k, gone = 0;
        for (i = 0; i < (int)s_games.size(); i++)
        {
            char file[128];
            SsInfo *info = (SsInfo *)malloc(sizeof(SsInfo));
            const DWORD tid = s_games[i].titleId;
            if (!tid) { free(info); continue; }
            if (info && !SsCached(tid, info))
            {
                _snprintf(file, sizeof(file) - 1, "game:\\cache\\ss\\%08X.txt", tid);
                file[sizeof(file) - 1] = 0;
                gone += DeleteFileA(file) ? 1 : 0;
            }
            free(info);
            if (s_games[i].bgMode == BG_DEFAULT)
            {
                BackgroundFile(tid, file, sizeof(file));
                DeleteFileA(file);
                for (k = 1; k < 16; k++)
                {
                    _snprintf(file, sizeof(file) - 1, "game:\\cache\\backgrounds\\%08X_%d.raw", tid, k);
                    file[sizeof(file) - 1] = 0;
                    DeleteFileA(file);
                }
            }
            s_games[i].scraped = SCRAPE_NONE;
        }
        H64_INFO("[main] %d not-found answers forgotten, every game scraped again", gone);
        mark = fopen("game:\\data\\ssretry1", "w");
        if (mark) fclose(mark);
    }
    // 0.6: backgrounds kept at 960 x 540 (were 640 x 360): the automatic ones fetched again once (picked ones stay)
    if (GetFileAttributesA("game:\\data\\bgres1") == 0xFFFFFFFF)
    {
        FILE *mark;
        int i, k, n = 0;
        for (i = 0; i < (int)s_games.size(); i++)
        {
            char file[128];
            if (!s_games[i].titleId || s_games[i].bgMode != BG_DEFAULT) continue;
            BackgroundFile(s_games[i].titleId, file, sizeof(file));
            if (!DeleteFileA(file)) continue;
            for (k = 1; k < 16; k++)
            {
                _snprintf(file, sizeof(file) - 1, "game:\\cache\\backgrounds\\%08X_%d.raw", s_games[i].titleId, k);
                file[sizeof(file) - 1] = 0;
                DeleteFileA(file);
            }
            s_games[i].scraped = SCRAPE_NONE;
            n++;
        }
        H64_INFO("[main] %d backgrounds fetched again at %dx%d", n, BG_SAVE_W, BG_SAVE_H);
        mark = fopen("game:\\data\\bgres1", "w");
        if (mark) fclose(mark);
    }
    // 0.6: the names the rescrapes above turned back into folder / package names put right (not those named by hand):
    // ScreenScraper's of the names' region from its cache, the games it lacks asked again after LibStart (names1)
    std::vector<Game> nameFix, matchCheck, noAnswer;
    if (GetFileAttributesA("game:\\data\\names1") == 0xFFFFFFFF)
    {
        FILE *mark;
        int i, cached = 0;
        SsInfo *info = (SsInfo *)malloc(sizeof(SsInfo));
        for (i = 0; info && i < (int)s_games.size(); i++)
        {
            Game &g = s_games[i];
            const char *nm;
            if (g.renamed || !g.titleId || (g.cat != CAT_360 && g.cat != CAT_ARCADE)) continue;
            if (SsCached(g.titleId, info) && (nm = SsBestName(info, SettingsNameRegion(&g_settings))) != NULL && nm[0])
            {
                strncpy(g.name, nm, sizeof(g.name) - 1);
                g.name[sizeof(g.name) - 1] = 0;
                GamesCleanName(g.name);
                cached++;
            }
            else nameFix.push_back(g);
        }
        free(info);
        GamesSave(s_games);
        H64_INFO("[main] names put back: %d from ScreenScraper's cache, %d asked again", cached, (int)nameFix.size());
        mark = fopen("game:\\data\\names1", "w");
        if (mark) fclose(mark);
    }
    // 0.6: the name check was too loose ("BioShock" took BioShock Infinite's page): every cached match checked once
    if (GetFileAttributesA("game:\\data\\ssmatch1") == 0xFFFFFFFF)
    {
        FILE *mark;
        int i;
        SsInfo *info = (SsInfo *)malloc(sizeof(SsInfo));
        for (i = 0; info && i < (int)s_games.size(); i++)
            if (!s_games[i].renamed && s_games[i].titleId && SsCached(s_games[i].titleId, info)) matchCheck.push_back(s_games[i]);
        free(info);
        H64_INFO("[main] %d ScreenScraper matches to check", (int)matchCheck.size());
        mark = fopen("game:\\data\\ssmatch1", "w");
        if (mark) fclose(mark);
    }
    if (GetFileAttributesA("game:\\data\\ssmatch2") == 0xFFFFFFFF)
    {
        FILE *mark;
        int i;
        for (i = 0; i < (int)s_games.size(); i++)
        {
            char file[64];
            const Game &g = s_games[i];
            if (g.renamed || !g.titleId || (g.cat != CAT_360 && g.cat != CAT_ARCADE)) continue;
            _snprintf(file, sizeof(file) - 1, "game:\\cache\\ss\\%08X.txt", g.titleId);
            file[sizeof(file) - 1] = 0;
            if (GetFileAttributesA(file) == 0xFFFFFFFF) noAnswer.push_back(g);
        }
        H64_INFO("[main] %d games with no ScreenScraper answer asked again", (int)noAnswer.size());
        mark = fopen("game:\\data\\ssmatch2", "w");
        if (mark) fclose(mark);
    }
    H64_INFO("[main] %d games kept, %d scan paths", (int)s_games.size(), (int)s_paths.size());
    build_view();
    s_pos = (float)s_sel;
    activity_startup();
    search_index_build();   // the compact list's genre symbols and scores, the search's developer and genre
    if (g_settings.fanMode && g_settings.fanAtStart) fan_apply();
    s_lastInput = GetTickCount();
    LibStart();
    if (!nameFix.empty()) LibRequestScrape(nameFix);
    if (!matchCheck.empty()) LibRequestVerify(matchCheck);
    if (!noAnswer.empty()) LibRequestScrape(noAnswer);
    push_prefs();
    MediaStart();
    TexStart();
    FtpStart();
    OnlineStart();
    WeatherStart();
    UpdateCheckStart(H64_VERSION_STRING);   // GitHub's latest release, in the background
    TuStart();
    DiscStart();
    LibRequestScan(s_paths, s_games);   // new games found at every start, like Aurora
    boot_screen(dev);
    UiInputInit(&in);
    UiFade(0.6f);

    for (;;)
    {
        WORD b = UiInputPoll(&in);
        Game *g;
        apply_worker(dev);
        disc_update();
        {
            char v[32];
            if (UpdateCheckTake(v, sizeof(v)))
            {
                char text[96];
                _snprintf(text, sizeof(text) - 1, "LAIKA Launch %s disponible: Ajustes > Consola", v);
                text[sizeof(text) - 1] = 0;
                Toast(text);
            }
        }
        g = selected();
        temps_tick();
        notices_update();
        // the screen saver: after its minutes untouched, any button back (that press does nothing else)
        if (b) s_lastInput = GetTickCount();
        if (s_saver)
        {
            if (b) { s_saver = 0; b = 0; }
        }
        else if (g_settings.saverMinutes && (screen == SCR_HOME || screen == SCR_LIBRARY || screen == SCR_MENU || (screen == SCR_DETAILS && !GameOptsActive())) &&
                 GetTickCount() - s_lastInput > (DWORD)g_settings.saverMinutes * 60000)
        {
            s_saver = 1;
            s_saverAt = UiTime();
            xb_audio_ui_sound(XB_SFX_SAVER);
        }
        if ((b & XINPUT_GAMEPAD_RIGHT_THUMB) && (screen == SCR_HOME || screen == SCR_LIBRARY || screen == SCR_MENU || screen == SCR_DETAILS))
        {
            const Notice *n = notice_current();
            if (n && n->join) { if (!LaunchLaika64()) Toast("LAIKA 64 no est\xC3\xA1 en la biblioteca"); }
            else if (screen == SCR_LIBRARY) { search_open(); screen = SCR_SEARCH; }
            b &= ~XINPUT_GAMEPAD_RIGHT_THUMB;
        }

        if (disc_input(dev, b, &screen)) b = 0;
        if (s_quickOpen)
        {
            if (quick_input(dev, b)) { s_settingsBack = screen; SystemScreenOpen(); s_settingsBefore = g_settings; screen = SCR_SYSTEM; UiFade(0.25f); }
            b = 0;
        }
        g = selected();

        switch (screen)
        {
        case SCR_HOME:
        {
            const int to = home_input(dev, b);
            if (b & XINPUT_GAMEPAD_START) quick_open();
            else if (to != SCR_HOME) { screen = to; UiFade(0.25f); }
            break;
        }
        case SCR_LIBRARY:
            if (b & XINPUT_GAMEPAD_B) { screen = SCR_HOME; UiFade(0.2f); break; }
            view_input(b);
            trigger_scroll();
            g = selected();
            if (b & XINPUT_GAMEPAD_BACK)
            {
                char text[64];
                g_settings.view = (g_settings.view + 1) % VIEW_COUNT;
                SettingsSave(&g_settings);
                s_pos = (float)s_sel;
                _snprintf(text, sizeof(text) - 1, "Vista: %s", s_viewNames[g_settings.view]);
                text[sizeof(text) - 1] = 0;
                Toast(text);
            }
            if (b & (XINPUT_GAMEPAD_RIGHT_SHOULDER | XINPUT_GAMEPAD_LEFT_SHOULDER))
            {
                remember_selection();
                char text[64];
                s_tab = (s_tab + (b & XINPUT_GAMEPAD_RIGHT_SHOULDER ? 1 : TAB_COUNT - 1)) % TAB_COUNT;
                build_view();
                s_pos = (float)s_sel;
                if (s_tab == TAB_RECENT) _snprintf(text, sizeof(text) - 1, "%s", s_tabNames[s_tab]);
                else _snprintf(text, sizeof(text) - 1, "%s  " UI_CH_MIDDOT "  %d", s_tabNames[s_tab], tab_count(s_tab));
                text[sizeof(text) - 1] = 0;
                Toast(text);
            }
            if ((b & XINPUT_GAMEPAD_A) && g) launch(dev, g);
            if ((b & XINPUT_GAMEPAD_Y) && g) { details_open(); screen = SCR_DETAILS; }
            if ((b & XINPUT_GAMEPAD_X) && g)
            {
                g->fav = !g->fav;
                xb_audio_ui_sound_instead(g->fav ? XB_SFX_FAV_ON : XB_SFX_FAV_OFF);
                Toast(g->fav ? "A\xC3\xB1" "adido a favoritos" : "Quitado de favoritos");
                GamesSave(s_games);
                if (s_tab == TAB_FAV) { remember_selection(); build_view(); }
            }
            if (b & XINPUT_GAMEPAD_START) quick_open();
            break;
        case SCR_DETAILS:
            if (g && GameOptsActive())
            {
                int want;
                GameOptsInput(b);
                want = GameOptsWants();
                if (want == GOWANT_TU) { TuScreenOpen(g); s_tuBack = SCR_DETAILS; screen = SCR_TU; UiFade(0.25f); }
                else if (want == GOWANT_CONTENT) { ContentScreenOpen(g); screen = SCR_CONTENT; UiFade(0.25f); }
                else if (want == GOWANT_INFO) s_detInfo = 1;
            }
            else if (!g || details_input(dev, g, b)) screen = SCR_LIBRARY;
            break;
        case SCR_MENU:
            menu_nav(b);
            if (b & (XINPUT_GAMEPAD_B | XINPUT_GAMEPAD_START | XINPUT_GAMEPAD_BACK)) screen = SCR_LIBRARY;
            else if (b & XINPUT_GAMEPAD_A)
            {
                switch (s_menuSel)
                {
                case MENU_FILES: FilesScreenOpen(); screen = SCR_FILES; break;
                case MENU_ONLINE: OnlineRefresh(); screen = SCR_ONLINE; break;
                case MENU_WEATHER: WeatherScreenOpen(); screen = SCR_WEATHER; break;
                case MENU_SCAN: screen = SCR_SCAN; break;
                case MENU_SEARCH: search_open(); screen = SCR_SEARCH; break;
                case MENU_ACTIVITY: activity_load(); screen = SCR_ACTIVITY; break;
                case MENU_UPDATES: TuAllScreenOpen(s_games); screen = SCR_TUALL; break;
                case MENU_SYSTEM: SystemScreenOpen(); s_settingsBefore = g_settings; screen = SCR_SYSTEM; break;
                case MENU_HIDDEN:
                    g_settings.showHidden = !g_settings.showHidden;
                    SettingsSave(&g_settings);
                    remember_selection();
                    build_view();
                    Toast(g_settings.showHidden ? "Juegos ocultos visibles" : "Juegos ocultos sin mostrar");
                    break;
                }
                if (screen != SCR_MENU) UiFade(0.25f);
                if (screen == SCR_SCAN) { s_scanPop = 0; s_picking = 0; }
            }
            break;
        case SCR_SCAN:
            if (scan_input(b)) screen = s_toolBack;
            break;
        case SCR_FILES:
            if (FilesScreenInput(b)) screen = s_toolBack;
            break;
        case SCR_SEARCH:
        {
            int r = search_input(b);
            if (r == 1) screen = s_toolBack;
            else if (r == 2) { details_open(); screen = SCR_DETAILS; }
            break;
        }
        case SCR_ACTIVITY:
            if (b & XINPUT_GAMEPAD_B) screen = s_toolBack;
            break;
        case SCR_TU:
            if (TuScreenInput(b)) screen = s_tuBack;
            break;
        case SCR_TUALL:
        {
            int r = TuAllScreenInput(b);
            if (r == 1) screen = s_toolBack;
            else if (r == 2)
            {
                const Game *tg = FindGameByTitle(TuAllSelected());
                if (tg) { TuScreenOpen(tg); s_tuBack = SCR_TUALL; screen = SCR_TU; }
            }
            break;
        }
        case SCR_CONTENT:
            if (ContentScreenInput(b)) screen = SCR_DETAILS;
            break;
        case SCR_WEATHER:
            if (WeatherScreenInput(b)) screen = s_toolBack;
            break;
        case SCR_SYSTEM:
        {
            int r = SystemScreenInput(b);
            if (r >= 3) s_toolBack = SCR_SYSTEM;
            if (r == 1) { settings_done(&s_settingsBefore); screen = s_settingsBack; }
            else if (r == 3) { FilesScreenOpen(); screen = SCR_FILES; }
            else if (r == 4) { OnlineRefresh(); screen = SCR_ONLINE; }
            else if (r == 5) { search_open(); screen = SCR_SEARCH; }
            else if (r == 6) { activity_load(); screen = SCR_ACTIVITY; }
            else if (r == 7) { s_scanPop = 0; s_picking = 0; screen = SCR_SCAN; }
            else if (r == 8) { TuAllScreenOpen(s_games); screen = SCR_TUALL; }
            else if (r == 9)
            {
                g_settings.showHidden = !g_settings.showHidden;
                SettingsSave(&g_settings);
                remember_selection();
                build_view();
                Toast(g_settings.showHidden ? "Juegos ocultos visibles" : "Juegos ocultos sin mostrar");
            }
            else if (r == 10) { WeatherScreenOpen(); screen = SCR_WEATHER; }
            else if (r == 11)
            {
                // the update installed: LAUNCH started again (its new default.xex)
                settings_done(&s_settingsBefore);
                H64_INFO("[main] LAIKA Launch started again after its update");
                leave_tidy(dev);
                XLaunchNewImage("game:\\default.xex", 0);
                SettingsApply(&g_settings);
            }
            if (r >= 3 && r != 9 && r != 11) UiFade(0.25f);
            break;
        }
        case SCR_ONLINE:
            OnlineScreenInput(b);
            if (b & XINPUT_GAMEPAD_B) screen = s_toolBack;
            break;
        }

        // the cover flow glides to the selection
        s_pos += (s_sel - s_pos) * 0.22f;
        if (fabsf(s_sel - s_pos) < 0.002f) s_pos = (float)s_sel;
        covers_update(dev);
        textures_take(dev);
        GameOptsUpdate();
        if (screen == SCR_HOME) bg_update(home_game(), 1);
        else bg_update(selected(), screen == SCR_LIBRARY || screen == SCR_DETAILS);

        dev->Clear(0, NULL, D3DCLEAR_TARGET, COL_BG, 1.0f, 0);
        UiBegin(dev);
        UiZoomPush(0);
        {
            // the cinema view: the usual background (the fan art, with its settings) over the whole screen, unless the
            // soft cover of a game without one covers it all
            const int cinema = screen == SCR_LIBRARY && g_settings.view == VIEW_CINEMA && !s_view.empty();
            if (!cinema || !cinema_soft_whole()) draw_background(screen == SCR_LIBRARY || screen == SCR_DETAILS || screen == SCR_HOME);
            if (cinema) cinema_back();
            UiZoomPush(1);
        }
        if (screen != SCR_HOME) draw_header(screen == SCR_SYSTEM, screen == SCR_LIBRARY);
        switch (screen)
        {
        case SCR_HOME: OnlineGet(&s_band); home_draw(); break;
        case SCR_LIBRARY: draw_library(); break;
        case SCR_DETAILS: draw_details(); GameOptsDraw(); break;
        case SCR_MENU: OnlineGet(&s_band); draw_menu(); break;
        case SCR_SCAN: draw_scan(); break;
        case SCR_FILES: FilesScreenDraw(); break;
        case SCR_ONLINE: OnlineScreenDraw(); break;
        case SCR_SEARCH: draw_search(); break;
        case SCR_ACTIVITY: draw_activity(); break;
        case SCR_TU: TuScreenDraw(); break;
        case SCR_TUALL: TuAllScreenDraw(); break;
        case SCR_CONTENT: ContentScreenDraw(); break;
        case SCR_WEATHER: WeatherScreenDraw(); break;
        case SCR_SYSTEM: SystemScreenDraw(); break;
        }
        if (screen == SCR_HOME || screen == SCR_LIBRARY || screen == SCR_MENU || screen == SCR_DETAILS) draw_notice();
        draw_disc_pop();
        quick_draw();
        if (s_saver) { UiZoomPush(0); draw_saver(); UiZoomPush(1); }
        if (s_toast[0])
        {
            DWORD age = GetTickCount() - s_toastAt;
            if (age < 2500) UiToast(s_toast, (float)age, 2500.0f);
            else s_toast[0] = 0;
        }
        UiEnd();
        UiPresent(dev);
    }
}
