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
#include "ll_lang.h"
#include "ll_disc.h"
#include "ll_files.h"
#include "ll_ftp.h"
#include "ll_parental.h"
#include "ll_dlplug.h"
#include "ll_play360.h"
#include "ll_fx.h"
#include "ll_gameopts.h"
#include "ll_icons.h"
#include "ll_weather.h"
#include "ll_radio.h"
#include "ll_tv.h"
#include "ll_hub.h"
#include "ll_chat.h"
#include "ll_tvplay.h"
#include "ll_avatars.h"
#include "xb_launch_name.h"
#include "xb_laika_head.h"
#include "xb_classic_x.h"
#include "ll_update.h"
#include "ll_backup.h"
#include "ll_account.h"
#include "ll_games.h"
#include "ll_media.h"
#include "ll_online.h"
#include "ll_social.h"
#include "ll_scrape.h"
#include "ll_smc.h"
#include "ll_texload.h"
#include "ll_ss.h"
#include "ll_tu.h"
#include "xb_audio.h"

// ---- Log: game:\launch.log ----
static FILE *s_log;
static CRITICAL_SECTION s_logLock;

static void file_sink(int level, const char *line)
{
    if (!s_log || level == H64_LOG_DEBUG) return;   // (the debug level: diagnostics, not written)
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

// A path of ours ("Usb0:\\Content\\...") as the device's: what XLaunchNewImage is given - our drive names go
// with LAUNCH, and a GOD game is mounted after it has gone (it came back to the dashboard instead).
static void device_path(const char *path, char *out, int size)
{
    static const char *const map[][2] = {
        { "Hdd1:", "\\Device\\Harddisk0\\Partition1" }, { "Usb0:", "\\Device\\Mass0" },
        { "Usb1:", "\\Device\\Mass1" }, { "Usb2:", "\\Device\\Mass2" }, { "Dvd:", "\\Device\\Cdrom0" },
    };
    int i;
    for (i = 0; i < (int)(sizeof(map) / sizeof(map[0])); i++)
    {
        const size_t n = strlen(map[i][0]);
        if (!_strnicmp(path, map[i][0], n))
        {
            _snprintf(out, size - 1, "%s%s", map[i][1], path + n);
            out[size - 1] = 0;
            return;
        }
    }
    strncpy(out, path, size - 1);
    out[size - 1] = 0;
}

extern "C" LONG __stdcall XexGetModuleHandle(PSZ name, PHANDLE handle);
extern "C" LONG __stdcall XexGetProcedureAddress(HANDLE module, DWORD ordinal, PVOID *address);

// A package (Games on Demand, Arcade, an installed title): an STFS file, "CON ", "LIVE" or "PIRS" at its start.
int IsPackage(const char *path)
{
    char magic[4];
    FILE *f = fopen(path, "rb");
    int ok = f && fread(magic, 1, 4, f) == 4 && (!memcmp(magic, "CON ", 4) || !memcmp(magic, "LIVE", 4) || !memcmp(magic, "PIRS", 4));
    if (f) fclose(f);
    return ok;
}

// Starts a title: an .xex with XLaunchNewImage; a package through xam's XamContentLaunchImageFromFileInternal
// (ordinal 599), which mounts it and starts the default.xex in it - XLaunchNewImage on a package went back to the
// Xbox dashboard. A package is given the device's path (\Device\Mass0\...: our drive names go with LAUNCH); an
// .xex its path as it is (as always). Returns only when the title did not start.
static void plugin_leaving(void);
void LaunchImage(const char *path)
{
    plugin_leaving();   // (a game started: the plugin's guard taken away - it loaded fine)
    if (IsPackage(path))
    {
        char dev[300];
        device_path(path, dev, sizeof(dev));
        typedef DWORD (__stdcall *FromFile)(const char *package, const char *image, DWORD unknown);
        HANDLE xam = NULL;
        PVOID at = NULL;
        if (XexGetModuleHandle("xam.xex", &xam) >= 0 && xam && XexGetProcedureAddress(xam, 599, &at) >= 0 && at)
        {
            H64_INFO("[launch] package %s", dev);
            const DWORD r = ((FromFile)at)(dev, "default.xex", 0);
            H64_ERROR("[launch] XamContentLaunchImageFromFileInternal returned %08X", r);
        }
        else H64_ERROR("[launch] xam has no XamContentLaunchImageFromFileInternal");
        return;
    }
    XLaunchNewImage(path, 0);
    H64_ERROR("[launch] XLaunchNewImage(%s) returned", path);
}

// Internet for every title started after LAUNCH (YouTube, Xuper360, Orbita...): homebrew without
// LAUNCH's plugin (platform/xbox360/plugin, "Plan del plugin de LAIKA Launch"): a system DLL that stays loaded beside
// every game. Loaded here once a boot when laika_plugin.xex sits in LAUNCH's folder (no launch.ini line: a plugin that
// failed never stops the console from starting). Phase 1: only on the consoles it is put on to be tried.
// A guard: a mark left before loading it, gone a minute later (plugin_settled). Still there at the next start = the
// console fell over with it: the plugin is set aside (laika_plugin.xex.off) and LAUNCH goes on without it.
#define PLUGIN_FILE "game:\\laika_plugin.xex"
#define PLUGIN_MARK "game:\\data\\plugin_try.txt"
extern "C" LONG __stdcall XexLoadImage(const char *name, DWORD flags, DWORD version, PHANDLE handle);
static DWORD s_pluginAt;   // when it was loaded (0: not this start)
static void plugin_load(void)
{
    HANDLE h = NULL;
    LONG st;
    FILE *f;
    int tries = 0;
    if (GetFileAttributesA("game:\\laika_plugin_new.xex") != (DWORD)-1 &&
        !(XexGetModuleHandle("laika_plugin.xex", &h) >= 0 && h))
    {
        // a new plugin, put in place while laika_plugin.xex is not the one loaded (in use until the console is off)
        DeleteFileA(PLUGIN_FILE);
        MoveFileA("game:\\laika_plugin_new.xex", PLUGIN_FILE);
        DeleteFileA(PLUGIN_MARK);
        H64_INFO("[plugin] new version put in place");
    }
    PluginIniRefresh();   // (with any dashboard: launch.ini's copy made new for the next power-on)
    if (PluginLoadedAny()) { H64_INFO("[plugin] already loaded"); return; }
    if (GetFileAttributesA(PLUGIN_FILE) == (DWORD)-1) return;
    if ((f = fopen(PLUGIN_MARK, "r")) != NULL)
    {
        // the mark of a load that did not settle: once can be the console turned off in that minute; twice in a row,
        // it is set aside
        tries = fgetc(f) == '2' ? 2 : 1;
        fclose(f);
    }
    if (tries >= 2)
    {
        DeleteFileA(PLUGIN_FILE ".off");
        MoveFileA(PLUGIN_FILE, PLUGIN_FILE ".off");
        DeleteFileA(PLUGIN_MARK);
        H64_ERROR("[plugin] two loads did not settle: set aside (laika_plugin.xex.off)");
        return;
    }
    CreateDirectoryA("game:\\data", NULL);
    if ((f = fopen(PLUGIN_MARK, "w")) != NULL) { fputs(tries ? "2\n" : "1\n", f); fclose(f); }
    {
        // A title may not load a system DLL itself (XexLoadImage: C0000022): DashLaunch does it for us - its
        // StartSysModule (launch.xex ordinal 2), given the plugin's path as the kernel names it (LAUNCH's own folder,
        // from the loader's record of default.xex).
        struct KWStr { USHORT length, maxLength; PWSTR buffer; };
        struct Ldr { LIST_ENTRY a, b, c; PVOID ntHeaders, imageBase; DWORD sizeOfImage; KWStr fullName; };
        typedef DWORD(__stdcall * StartSysModuleFn)(const char *path);
        HANDLE dl = NULL, me = NULL;
        PVOID at = NULL;
        char path[300] = "";
        st = -1;
        if (XexGetModuleHandle("default.xex", &me) >= 0 && me)
        {
            const Ldr *e = (const Ldr *)me;
            int n = e->fullName.buffer ? e->fullName.length / 2 : 0, i, cut = -1;
            if (n > 4 && n < 260)
            {
                for (i = 0; i < n; i++) { path[i] = (char)e->fullName.buffer[i]; if (path[i] == '\\') cut = i; }
                path[cut >= 0 ? cut : 0] = 0;
                strcat(path, "\\laika_plugin.xex");
            }
        }
        if (path[0] && XexGetModuleHandle("launch.xex", &dl) >= 0 && dl && XexGetProcedureAddress(dl, 2, &at) >= 0 && at)
        {
            st = (LONG)((StartSysModuleFn)at)(path);
            H64_INFO("[plugin] DashLaunch StartSysModule(%s): %08lX", path, (DWORD)st);
        }
        else H64_INFO("[plugin] no DashLaunch (path '%s')", path);
    }
    if (st < 0)
    {
        st = XexLoadImage(PLUGIN_FILE, 8, 0, &h);   // 8: a DLL
        H64_INFO("[plugin] load: %08lX", (DWORD)st);
    }
    if (st < 0) DeleteFileA(PLUGIN_MARK);
    else s_pluginAt = GetTickCount();
}

// LAUNCH leaving for a game before that minute: the guard's mark taken away too (the console did not fall over).
static void plugin_leaving(void)
{
    if (!s_pluginAt) return;
    s_pluginAt = 0;
    DeleteFileA(PLUGIN_MARK);
}

// A minute after loading it with the console still up: the guard's mark taken away.
static void plugin_settled(void)
{
    if (!s_pluginAt || GetTickCount() - s_pluginAt < 60000) return;
    s_pluginAt = 0;
    DeleteFileA(PLUGIN_MARK);
    H64_INFO("[plugin] settled");
}

// XEX_PRIVILEGE_INSECURE_SOCKETS gets no connection outside Xbox Live. Aurora's Nova plugin answers "yes" to that
// privilege for every title, so the apps only worked after opening Aurora. We do the same in the kernel's
// XexCheckExecutablePrivilege (ordinal 404): its first instruction branches to a stub in the zero padding after the
// kernel's .text - privilege 6 returns 1, anything else runs the original mflr and goes back. It lasts until the
// console is turned off; a second start of LAUNCH finds it in place.
static void NetForAllTitles(void)
{
    const DWORD KBASE = 0x80040000, MFLR_R12 = 0x7D8802A6;
    HANDLE krnl = NULL;
    PVOID at = NULL;
    if (XexGetModuleHandle("xboxkrnl.exe", &krnl) < 0 || !krnl || XexGetProcedureAddress(krnl, 404, &at) < 0 || !at)
    {
        H64_ERROR("[net] no XexCheckExecutablePrivilege");
        return;
    }
    const DWORD fn = (DWORD)at;
    const BYTE *pe = (const BYTE *)KBASE;
    if (pe[0] != 'M' || pe[1] != 'Z') return;
    const DWORD peo = pe[0x3C] | pe[0x3D] << 8 | pe[0x3E] << 16 | pe[0x3F] << 24;
    const BYTE *nt = pe + peo;
    const int sections = nt[6] | nt[7] << 8, optSize = nt[20] | nt[21] << 8;
    DWORD textEnd = 0;
    int i;
    for (i = 0; i < sections; i++)
    {
        const BYTE *s = nt + 24 + optSize + 40 * i;
        const DWORD vsize = s[8] | s[9] << 8 | s[10] << 16 | s[11] << 24, rva = s[12] | s[13] << 8 | s[14] << 16 | s[15] << 24;
        if (!memcmp(s, ".text", 6) && fn >= KBASE + rva && fn < KBASE + rva + vsize) textEnd = KBASE + rva + vsize;
    }
    if (!textEnd) return;
    // The last 64 bytes of the 64 KB page that holds the end of .text: mapped and executable, nothing in them.
    DWORD *cave = (DWORD *)(((textEnd + 0xFFFF) & ~0xFFFF) - 0x40);
    DWORD *entry = (DWORD *)fn;
    const DWORD branch = 0x48000000 | (((DWORD)cave - fn) & 0x03FFFFFC);
    const DWORD stub[10] = {
        0x2B030006,                                                      // cmplwi cr6, r3, 6
        0x409A000C,                                                      // bne cr6, +12
        0x38600001,                                                      // li r3, 1
        0x4E800020,                                                      // blr
        MFLR_R12,                                                        // mflr r12 (the original first instruction)
        0x48000000 | ((fn + 4 - (DWORD)&cave[5]) & 0x03FFFFFC),          // b fn+4
        // cave[6]: icache flush of the line at r3, called once below for the patched entry.
        0x7C001FAC,                                                      // icbi 0, r3
        0x7C0004AC,                                                      // sync
        0x4C00012C,                                                      // isync
        0x4E800020,                                                      // blr
    };
    if (*entry == branch && !memcmp(cave, stub, 6 * 4))
    {
        H64_INFO("[net] insecure sockets for every title: already on");
        return;
    }
    for (i = 0; i < 16; i++)
        if (cave[i])
        {
            H64_ERROR("[net] kernel padding at %08X is in use: not patched", (DWORD)cave);
            return;
        }
    if (*entry != MFLR_R12 || (DWORD)cave - fn >= 0x02000000)
    {
        H64_ERROR("[net] XexCheckExecutablePrivilege at %08X starts with %08X: not patched", fn, *entry);
        return;
    }
    __try
    {
        typedef void (*Flush)(const void *line);
        memcpy(cave, stub, sizeof(stub));
        __dcbst(0, cave);
        __dcbst(32, cave);
        __sync();
        *entry = branch;
        __dcbst(0, entry);
        __sync();
        ((Flush)&cave[6])(entry);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        H64_ERROR("[net] kernel code is not writable: not patched");
        return;
    }
    H64_INFO("[net] insecure sockets for every title: on (%08X -> %08X)", fn, (DWORD)cave);
}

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
    g_settings.view = g_settings.tabView[s_tab];   // each tab its own view
}

static Game *selected(void) { return s_view.empty() ? NULL : &s_games[s_view[s_sel]]; }

static void remember_selection(void)
{
    Game *g = selected();
    if (g) { strncpy(s_selPath, g->path, sizeof(s_selPath) - 1); s_selPath[sizeof(s_selPath) - 1] = 0; }
}

static int s_manualLib;   // a scan or a scrape asked by hand (Escanear, a game scraped again): the music waits for it
static DWORD s_manualAt;
static void manual_lib(void) { s_manualLib = 1; s_manualAt = GetTickCount(); }

// ---- Sections (a path's, a game's by hand): CAT_* + 1, 0 automatic ----
// The next / previous section in the order they are offered (GamesSectionAt).
static int sec_step(int section, int dir)
{
    int i;
    for (i = 0; i <= CAT_COUNT && GamesSectionAt(i) != section; i++) {}
    if (i > CAT_COUNT) i = 0;
    return GamesSectionAt((i + dir + CAT_COUNT + 1) % (CAT_COUNT + 1));
}
// A section's chip (its dot and name), its right edge at `right`; its width.
static float sec_chip(float right, float cy, int section)
{
    const char *name = L(GamesSectionName(section));
    const DWORD rgb = GamesSectionColour(section);
    const float w = UiTextWidth(UI_BOLD, 13, name) + 30, x = right - w;
    UiRoundRect(x, cy - 12, w, 24, 12, 0x37000000 | rgb, 0x37000000 | rgb);
    UiRoundRing(x, cy - 12, w, 24, 12, 1, 0xFF000000 | rgb);
    UiCircle(x + 12, cy, 3.5f, 0xFF000000 | rgb);
    UiText(UI_BOLD, 13, x + 21, cy, COL_TEXT, name, UI_LEFT);
    return w;
}
// A small < or > (left and right change it).
static void sec_chevron(float cx, float cy, int right)
{
    const float d = right ? 1.0f : -1.0f;
    UiLine(cx - 3 * d, cy - 6, cx + 3 * d, cy, 2.5f, COL_TEXT);
    UiLine(cx + 3 * d, cy, cx - 3 * d, cy + 6, 2.5f, COL_TEXT);
}
// Every game's section again (a path's section changed, or a game's by hand): by hand, else its path's, else found.
static void games_resection(void)
{
    int i;
    for (i = 0; i < (int)s_games.size(); i++)
    {
        Game &g = s_games[i];
        const int sec = GamesPathSection(s_paths, g.path);
        if (GamesIsDisc(&g)) continue;
        g.cat = g.catHand ? g.catHand - 1 : sec ? sec - 1 : g.catAuto;
    }
    remember_selection();
    GamesSave(s_games);
    build_view();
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
    TexCoverChanged(titleId);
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
    // a free slot first: asked within one frame (the boot's preload: every slot used then) the longest unused was always
    // slot 0, each cover taking the last one's place - they came back to no slot, and were asked again on screen
    for (j = 0; j < COVER_SLOTS && s_cov[j].titleId; j++) {}
    if (j < COVER_SLOTS) slot = j;
    else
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

// ---- Glides: a highlight easing to where it goes, instead of jumping (snapped when it was not shown just before) ----
struct GlideR { int id; float x, y, w, h; DWORD at; };
static GlideR s_glides[16];
void GlideRect(int id, float *x, float *y, float *w, float *h)
{
    const DWORD now = GetTickCount();
    int k, oldest = 0;
    GlideR *g;
    for (k = 0; k < 16 && s_glides[k].id != id; k++)
        if (s_glides[k].at < s_glides[oldest].at) oldest = k;
    if (k == 16) { k = oldest; s_glides[k].id = id; s_glides[k].at = 0; }
    g = &s_glides[k];
    if (!g->at || now - g->at > 150) { g->x = *x; g->y = *y; g->w = *w; g->h = *h; }
    else
    {
        g->x += (*x - g->x) * 0.3f; g->y += (*y - g->y) * 0.3f; g->w += (*w - g->w) * 0.3f; g->h += (*h - g->h) * 0.3f;
        if (fabsf(*x - g->x) < 0.3f && fabsf(*y - g->y) < 0.3f) { g->x = *x; g->y = *y; g->w = *w; g->h = *h; }
    }
    g->at = now;
    *x = g->x; *y = g->y; *w = g->w; *h = g->h;
}

static float ease01(float t) { t = t < 0 ? 0.0f : t > 1 ? 1.0f : t; return t * t * (3 - 2 * t); }

// The library's comings-in: a tab or a view changed (view_enter) - each place on screen fades up into its spot a
// little after the one before (slot_in); the chosen game changed (s_selAt) - its words slide in.
static float s_viewAt = -10.0f, s_selAt = -10.0f;
static int s_selSeen = -1, s_selPrev = -1;
static void view_enter(void) { s_viewAt = UiTime(); }
static float slot_in(int slot, float *dy)
{
    const float e = ease01((UiTime() - s_viewAt - slot * 0.03f) / 0.28f);
    if (dy) *dy = (1.0f - e) * 18;
    return e;
}
// How much place i is the chosen one while the selection glides (s_pos): 1 it, 0 from one place away.
static float sel_near(int i)
{
    const float d = fabsf(i - s_pos);
    return d < 1 ? 1.0f - d : 0.0f;
}
// What is drawn next moved by (dx, dy) and faded by `fade` on top of the shift already set (the view's coming-in). A
// stack: the home's style rising in (home_draw) holds one while its rows push their own.
static float s_shBase[8][3];
static int s_shDepth;
static void shift_push(float dx, float dy, float fade)
{
    float *b = s_shBase[s_shDepth < 8 ? s_shDepth : 7];
    UiGetShift(&b[0], &b[1], &b[2]);
    if (s_shDepth < 8) s_shDepth++;
    UiSetShift(b[0] + dx, b[1] + dy, b[2] * fade);
}
static void shift_pop(void)
{
    if (s_shDepth > 0) s_shDepth--;
    UiSetShift(s_shBase[s_shDepth][0], s_shBase[s_shDepth][1], s_shBase[s_shDepth][2]);
}

void DrawSelectRow(float x, float y, float w, float h)
{
    GlideRect(0x5E1000 ^ ((int)x << 11) ^ (int)w, &x, &y, &w, &h);   // (each list's bar glides to its row)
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
    char kept[512];
    if (g_settings.viewLock && strstr(hints, "BACK:"))
    {
        // the views locked (START > Interfaz): BACK changes nothing - its prompt left out (taken from the translated
        // prompts, so every language's stays whole)
        const char *t = L(hints), *p = t;
        int o = 0;
        while (*p && o < (int)sizeof(kept) - 1)
        {
            const char *e = strchr(p, '|');
            const int n = e ? (int)(e - p) : (int)strlen(p);
            if (strncmp(p, "BACK:", 5) && o + n + 1 < (int)sizeof(kept))
            {
                if (o) kept[o++] = '|';
                memcpy(kept + o, p, n);
                o += n;
            }
            p += n + (e ? 1 : 0);
        }
        kept[o] = 0;
        hints = kept;
    }
    UiRect(48, 648, UI_WIDTH - 96, 1, COL_LINE);
    UiSetScale(48, 674, 0.75f);
    UiFooter(48, 674, hints);
    UiSetScale(0, 0, 1.0f);
    if (right && right[0])
    {
        float w = UiTextWidth(UI_REGULAR, 12, right);
        UiCircle(UI_WIDTH - 48 - w - 12, 674, 4, COL_GREEN);
        UiText(UI_REGULAR, 12, UI_WIDTH - 48, 674, COL_DIM, right, UI_RIGHT);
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
        _snprintf(out, size - 1, "%s", L(s_catNames[g->cat]));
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
        else _snprintf(players, sizeof(players) - 1, L("%s jugadores"), in->players);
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

enum { BG_GRADIENT = BG_COUNT };   // shown only (not a game's choice): the cover's colours, for a game with no fan art

static int bg_mode_of(const Game &g)
{
    char file[128];
    int mode = g.bgMode;
    if (mode == BG_DEFAULT) mode = g_settings.gameBg == GAMEBG_FANART ? BG_PICTURE : g_settings.gameBg == GAMEBG_BLURRED ? BG_BLURRED : BG_EFFECT;
    if (mode == BG_PICTURE)
    {
        BackgroundFile(g.titleId, file, sizeof(file));
        if (GetFileAttributesA(file) == 0xFFFFFFFF)
            mode = g.bgMode == BG_PICTURE || g_settings.bgFallback ? BG_GRADIENT : BG_EFFECT;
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
    bg_show(r->titleId, r->kind == TEX_BLURRED ? BG_BLURRED : r->kind == TEX_GRADIENT ? BG_GRADIENT : BG_PICTURE, r->index,
            r->kind == TEX_GRADIENT ? UiImageCreate(dev, r->rgba, r->w, r->h) : TexCreate(dev, r), r->w, r->h);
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

// Mosaico's big card: the game's fan art as it is (TEX_FANART), whatever the background shows - with the animated
// background (Fondo de cada juego: No) it showed the cover stretched, pixelated.
static struct { DWORD titleId, asked, none; IDirect3DTexture9 *tex; int w, h; } s_art;
static void art_want(DWORD titleId)
{
    char file[128];
    if (!titleId || titleId == s_art.titleId || titleId == s_art.asked || titleId == s_art.none) return;
    BackgroundFile(titleId, file, sizeof(file));
    if (GetFileAttributesA(file) == 0xFFFFFFFF)
    {
        // none: the cover's colours (Si no tiene fanart: Degradado) or the cover itself; not looked for again each frame
        if (g_settings.bgFallback) { s_art.asked = titleId; TexRequest(titleId, TEX_GRADIENT, 1, 0); }
        else s_art.none = titleId;
        return;
    }
    s_art.asked = titleId;
    TexRequest(titleId, TEX_FANART, 0, 0);
}
static void art_arrived(IDirect3DDevice9 *dev, const TexResult *r)
{
    if (r->titleId != s_art.asked) return;
    s_art.asked = 0;
    if (s_art.tex) UiImageRelease(dev, s_art.tex);
    s_art.tex = r->rgba ? UiImageCreate(dev, r->rgba, r->w, r->h) : NULL;
    s_art.titleId = r->titleId;
    s_art.w = r->w;
    s_art.h = r->h;
}

// Canales' "Seguir jugando" cards (proto_seguir A): each game's fan art, small (TEX_THUMB), kept for the last ten asked;
// the least used one let go when another is wanted.
#define THUMB_MAX 10
enum { TH_EMPTY = 0, TH_ASKED, TH_HAVE, TH_NONE };
static struct { DWORD titleId; int state, w, h; IDirect3DTexture9 *tex; float at; DWORD used; } s_thumb[THUMB_MAX];
static int thumb_find(DWORD titleId)
{
    int k, pick = -1;
    char file[128];
    for (k = 0; k < THUMB_MAX; k++)
        if (s_thumb[k].state != TH_EMPTY && s_thumb[k].titleId == titleId) { s_thumb[k].used = GetTickCount(); return k; }
    for (k = 0; k < THUMB_MAX; k++)
        if (s_thumb[k].state == TH_EMPTY) { pick = k; break; }
    if (pick < 0)
        for (k = 0; k < THUMB_MAX; k++)
            if (s_thumb[k].state != TH_ASKED && (pick < 0 || s_thumb[k].used < s_thumb[pick].used)) pick = k;
    if (pick < 0) return -1;
    if (s_thumb[pick].tex && LLDevice()) UiImageRelease(LLDevice(), s_thumb[pick].tex);
    memset(&s_thumb[pick], 0, sizeof(s_thumb[pick]));
    s_thumb[pick].titleId = titleId;
    s_thumb[pick].used = GetTickCount();
    BackgroundFile(titleId, file, sizeof(file));
    if (GetFileAttributesA(file) == 0xFFFFFFFF) s_thumb[pick].state = TH_NONE;
    else { s_thumb[pick].state = TH_ASKED; TexRequest(titleId, TEX_THUMB, 0, 0); }
    return pick;
}
static void thumb_arrived(IDirect3DDevice9 *dev, const TexResult *r)
{
    int k;
    for (k = 0; k < THUMB_MAX; k++)
        if (s_thumb[k].state == TH_ASKED && s_thumb[k].titleId == r->titleId)
        {
            s_thumb[k].tex = TexCreate(dev, r);
            s_thumb[k].state = s_thumb[k].tex ? TH_HAVE : TH_NONE;
            s_thumb[k].w = r->w;
            s_thumb[k].h = r->h;
            s_thumb[k].at = UiTime();
            return;
        }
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
        else if (r.kind == TEX_THUMB) thumb_arrived(dev, &r);
        else if (r.kind == TEX_FANART || (r.kind == TEX_GRADIENT && r.index == 1)) art_arrived(dev, &r);   // (index 1: Mosaico's card)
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
    s_bgWait.kind = mode == BG_GRADIENT ? TEX_GRADIENT : TEX_BLURRED;
    s_bgWait.index = 0;
    TexRequest(tid, s_bgWait.kind, 0, 0);
}

static void bg_draw_one(const GameBg *b, float alpha)
{
    D3DCOLOR col;
    if (!b->tex || alpha <= 0) return;
    col = D3DCOLOR_ARGB((int)(255 * alpha), 255, 255, 255);
    if (b->mode == BG_BLURRED) UiImage(b->tex, -40, -40, UI_WIDTH + 80, UI_HEIGHT + 80, 0, D3DCOLOR_ARGB((int)(255 * alpha), 200, 200, 200));
    else if (b->mode == BG_GRADIENT) UiImage(b->tex, -60, -60, UI_WIDTH + 120, UI_HEIGHT + 120, 0, col);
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

int GamesCount(void) { return (int)s_games.size(); }
const Game *GameAt(int i) { return &s_games[i]; }

void GameEdited(Game *g, int what)
{
    if (what & EDIT_SECTION)
    {
        const int sec = GamesPathSection(s_paths, g->path);
        g->cat = g->catHand ? g->catHand - 1 : sec ? sec - 1 : g->catAuto;
    }
    if (what & (EDIT_NAME | EDIT_HIDE | EDIT_SECTION)) { remember_selection(); build_view(); }
    if (what & EDIT_COVER) cover_forget(s_dev, g->titleId);
    if (what & (EDIT_BACKGROUND | EDIT_COVER)) s_bgDirty = 1;
    if (what & EDIT_RESCRAPE)
    {
        s_infoTid = 0xFFFFFFFF;
        std::vector<Game> one;
        g->scraped = SCRAPE_NONE;
        one.push_back(*g);
        manual_lib();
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
    static DWORD hidden;   // a picture loaded where it was not shown (the homes but Canales: Mosaico's big card): never
                           // flashed when a screen with pictures opens
    float t, inA, outA, shown;
    int cur, old;
    if (!gameBg) hidden = s_bg.tex ? s_bg.titleId : 0;
    else if (hidden && s_bgWantId == hidden && s_bg.titleId == hidden) { s_bg.at = UiTime(); hidden = 0; }   // it is the one wanted: fades in
    else if (hidden && s_bg.titleId != hidden && s_bgOld.titleId != hidden) hidden = 0;
    cur = s_bg.tex && !(hidden && s_bg.titleId == hidden);
    old = s_bgOld.tex && !(hidden && s_bgOld.titleId == hidden);
    t = (UiTime() - s_bg.at) / fades[g_settings.bgTransition];
    if (t > 1) t = 1;
    if (t < 0) t = 0;
    inA = cur ? t : 0.0f;
    outA = old ? 1.0f - t : 0.0f;
    if (t >= 1) outA = 0.0f;   // faded out (released in bg_update)
    // picture to picture: the old one whole under the new one fading in (nothing shows through: no effect under it)
    if (gameBg && cur && old) outA = 1.0f;
    if (!(gameBg && ((cur && inA >= 1) || (cur && old))))
    {
        // the wallpapers when they are on (as LAIKA 64's), else the animated background; its base only where the effect
        // leaves it showing (most space effects paint an opaque sky of their own)
        if (!g_settings.wallOn || !UiWallpaperDraw(0))
        {
            if (!FxOpaque()) UiRoundRect(0, 0, UI_WIDTH, UI_HEIGHT, 0, D3DCOLOR_ARGB(255, 11, 14, 22), D3DCOLOR_ARGB(255, 18, 22, 34));
            FxDraw();
        }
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
// A temperature in the header's line ("CPU 52°", its colour by the warning) ending at rx; its left end back.
// A temperature in the header: LAIKA 64's picture of the part (UI_PERF_ICON_CPU / GPU / RAM) and its degrees, in white.
static float header_temp(float rx, int icon, float v, float cy)
{
    char num[16];
    const D3DCOLOR col = D3DCOLOR_ARGB(255, 225, 230, 240);
    _snprintf(num, sizeof(num) - 1, "%d", (int)((g_settings.tempUnit ? v * 9 / 5 + 32 : v) + 0.5f));
    num[sizeof(num) - 1] = 0;
    UiRoundRing(rx - 5, cy - 6, 5, 5, 2.5f, 1.2f, col);   // (the degree sign drawn: the font has none)
    rx -= 8;
    rx -= UiText(UI_BOLD, 12, rx, cy, col, num, UI_RIGHT) + 4;
    UiPerfIcon(icon, rx - 14, cy, 14, col);
    return rx - 14;
}

// The connection, as LAIKA 64 draws it: a network plug (cable), the Wi-Fi sign, the plug crossed in red (none).
static void net_icon(float cx, float cy, float s)
{
    const DWORD link = XNetGetEthernetLinkStatus();
    const D3DCOLOR c = D3DCOLOR_ARGB(255, 225, 230, 240);
    if (!(link & XNET_ETHERNET_LINK_ACTIVE))
    {
        const D3DCOLOR red = D3DCOLOR_ARGB(255, 255, 110, 110);
        const float x = cx - s * 0.36f, y = cy - s * 0.5f;
        UiRoundRect(x, y + s * 0.2f, s * 0.72f, s * 0.55f, s * 0.1f, red, red);
        UiRect(x + s * 0.18f, y, s * 0.36f, s * 0.2f, red);
        UiRect(x + s * 0.3f, y + s * 0.75f, s * 0.12f, s * 0.25f, red);
        UiLine(cx - s * 0.6f, cy + s * 0.55f, cx + s * 0.6f, cy - s * 0.55f, 2.0f, red);
    }
    else if (link & XNET_ETHERNET_LINK_WIRELESS)
    {
        const float by = cy + s * 0.45f;
        int k, j;
        for (k = 1; k <= 3; k++)
        {
            const float rr = s * 0.75f * k / 3.0f;
            for (j = 0; j < 6; j++)
            {
                const float a0 = 3.14159f * (1.25f + 0.5f * j / 6.0f), a1 = 3.14159f * (1.25f + 0.5f * (j + 1) / 6.0f);
                UiLine(cx + rr * cosf(a0), by + rr * sinf(a0), cx + rr * cosf(a1), by + rr * sinf(a1), 2.0f, c);
            }
        }
        UiCircle(cx, by - 1, 2.0f, c);
    }
    else
    {
        const float x = cx - s * 0.36f, y = cy - s * 0.5f;
        UiRoundRect(x, y + s * 0.2f, s * 0.72f, s * 0.55f, s * 0.1f, c, c);
        UiRect(x + s * 0.18f, y, s * 0.36f, s * 0.2f, c);
        UiRect(x + s * 0.3f, y + s * 0.75f, s * 0.12f, s * 0.25f, c);
    }
}

// The top of every screen (design E): on the left where you are (or the LAIKA LAUNCH name); the time in the middle
// with the date and the weather under it; on the right the player big - avatar, name, who is online, and under them
// the console's temperatures.
static int s_headerMinimal;   // 1: no time and no line under it (the Clock home shows them big)
static int s_bootFlying;      // 1: Laika's head is still flying here from the boot screen (boot_fly_draw)
#define HEADER_HEAD_H 34.0f   // Laika's head at the start of the top: its height, centred on y 39
static float header_head_w(void) { return HEADER_HEAD_H * LAIKA_HEAD_SMALL_W / LAIKA_HEAD_SMALL_H; }
// The brand's pictures: the boot screen's, kept after it (Ajustes opens at once), else made on first use.
static IDirect3DTexture9 *s_brandHead, *s_brandName;
static int s_brandHW, s_brandHH, s_brandNW, s_brandNH;

void DrawBrand(float x, float y, float w, float h)
{
    // Laika (the boot's head) and the chrome LAIKA LAUNCH
    static int tried;
    IDirect3DTexture9 *head, *name;
    int hw, hh, nw, nh;
    float ih, iw, th, tw, k, x0;
    if (!s_brandHead && !s_brandName && !tried)
    {
        u8 *px;
        tried = 1;
        px = h64_png_decode(s_laikaHeadPng, sizeof(s_laikaHeadPng), &s_brandHW, &s_brandHH, LAIKA_HEAD_W * LAIKA_HEAD_H);
        if (px && LLDevice()) s_brandHead = UiImageCreate(LLDevice(), px, s_brandHW, s_brandHH);
        free(px);
        px = h64_png_decode(s_launchNamePng, sizeof(s_launchNamePng), &s_brandNW, &s_brandNH, LAUNCH_NAME_W * LAUNCH_NAME_H);
        if (px && LLDevice()) s_brandName = UiImageCreate(LLDevice(), px, s_brandNW, s_brandNH);
        free(px);
    }
    head = s_brandHead; name = s_brandName; hw = s_brandHW; hh = s_brandHH; nw = s_brandNW; nh = s_brandNH;
    if (!head || !name || !hh || !nh) return;
    ih = h * 0.92f; iw = ih * hw / hh; th = h * 0.36f; tw = th * nw / nh;
    k = iw + 10 + tw > w ? w / (iw + 10 + tw) : 1.0f;
    ih *= k; iw *= k; th *= k; tw *= k;
    x0 = x + (w - (iw + 10 * k + tw)) * 0.5f;
    UiImage(head, x0, y + (h - ih) * 0.5f, iw, ih, 0, D3DCOLOR_ARGB(255, 255, 255, 255));
    UiImage(name, x0 + iw + 10 * k, y + (h - th) * 0.5f, tw, th, 0, D3DCOLOR_ARGB(255, 255, 255, 255));
}

static void draw_header(const char *title, int withLogo, int withOnline)
{
    SYSTEMTIME st;
    char clock[16], date[32], tag[32], fit[48];
    static const char *const days[] = { "dom", "lun", "mar", "mi\xC3\xA9", "jue", "vie", "s\xC3\xA1" "b" };
    static const char *const months[] = { "ene", "feb", "mar", "abr", "may", "jun", "jul", "ago", "sep", "oct", "nov", "dic" };
    const float capW = 236, capX = UI_WIDTH - 48 - capW;
    float x, rx, lx = 48;
    int avatar = -1, laika;
    {
        // Laika's head, small, where the boot screen's landed; the title after it
        static IDirect3DTexture9 *head;
        static int tried, hw, hh;
        if (!tried)
        {
            u8 *px = h64_png_decode(s_laikaHeadSmallPng, sizeof(s_laikaHeadSmallPng), &hw, &hh, LAIKA_HEAD_SMALL_W * LAIKA_HEAD_SMALL_H);
            tried = 1;
            if (px && LLDevice()) head = UiImageCreate(LLDevice(), px, hw, hh);
            free(px);
        }
        if (head && !s_bootFlying) UiImage(head, 48, 39 - HEADER_HEAD_H * 0.5f, header_head_w(), HEADER_HEAD_H, 0, D3DCOLOR_ARGB(255, 255, 255, 255));
        lx = 48 + header_head_w() + 10;
    }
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
        if (logo && lh) UiImage(logo, lx, 38 - 10, 20.0f * lw / lh, 20, 0, D3DCOLOR_ARGB(255, 255, 255, 255));
    }
    else if (title && title[0]) UiTextShadowed(UI_BOLD, 22, lx, 40, COL_TEXT, title, UI_LEFT);
    (void)withOnline; (void)capW; (void)capX; (void)x;

    // the player on the right: the avatar big at the edge, the name, who is online (or what the profile is), the
    // temperatures under them
    laika = LLMyLaika(tag, sizeof(tag), &avatar);
    if (!laika && (XUserGetSigninState(0) == eXUserSigninState_NotSignedIn || XUserGetName(0, tag, sizeof(tag)) != ERROR_SUCCESS))
        strcpy(tag, "Sin perfil");
    if (laika) LLAvatar(UI_WIDTH - 48 - 26, 46, 26, avatar, tag);
    else DrawAvatar(UI_WIDTH - 48 - 26, 46, 26, tag);
    UiCircle(UI_WIDTH - 48 - 8, 64, 6, COL_BG);
    UiCircle(UI_WIDTH - 48 - 8, 64, 4.5f, COL_GREEN);
    UiTextFit(UI_BOLD, 17, 300, tag, fit, sizeof(fit));
    net_icon(UI_WIDTH - 48 - 62 - UiTextShadowed(UI_BOLD, 17, UI_WIDTH - 48 - 62, 32, COL_TEXT, fit, UI_RIGHT) - 16, 32, 16);   // (cable or Wi-Fi)
    rx = UI_WIDTH - 48 - 62;
    if (g_settings.onlineBand && (OnlineGet(&s_band), s_band.ok))
    {
        char t[32];
        float tw;
        _snprintf(t, sizeof(t) - 1, L("%d en l\xC3\xAD" "nea"), s_band.online);
        t[sizeof(t) - 1] = 0;
        tw = UiTextShadowed(UI_REGULAR, 12, rx, 54, D3DCOLOR_ARGB(255, 150, 225, 160), t, UI_RIGHT);
        UiCircle(rx - tw - 8, 54, 3.5f, COL_GREEN);
    }
    else UiText(UI_REGULAR, 12, rx, 54, COL_DIM, laika ? "LAIKA Online" : "Perfil de Xbox", UI_RIGHT);
    if (g_settings.temps)
    {
        float cpu = 0, gpu = 0, mem = 0;
        if (UiTemperatures(1, &cpu, &gpu, &mem))
        {
            if (g_settings.temps == TEMPS_ALL) rx = header_temp(rx, UI_PERF_ICON_RAM, mem, 74) - 12;
            rx = header_temp(rx, UI_PERF_ICON_GPU, gpu, 74) - 12;
            header_temp(rx, UI_PERF_ICON_CPU, cpu, 74);
        }
    }
    if (s_headerMinimal) return;   // (the Clock home shows the time and the rest big)

    // the time in the middle; under it the date and the weather, centred
    GetLocalTime(&st);
    _snprintf(clock, sizeof(clock) - 1, "%d:%02d", st.wHour, st.wMinute);
    clock[sizeof(clock) - 1] = 0;
    _snprintf(date, sizeof(date) - 1, "%s %d %s", L(days[st.wDayOfWeek % 7]), st.wDay, L(months[(st.wMonth + 11) % 12]));
    date[sizeof(date) - 1] = 0;
    UiTextShadowed(UI_BOLD, 26, UI_WIDTH * 0.5f, 34, COL_TEXT, clock, UI_CENTER);
    {
        static WeatherCity wc[WEATHER_MAX_CITIES];
        const int weather = g_settings.weatherChip && WeatherGet(wc) && wc[0].ok;
        char city[48] = "";
        float w = UiTextWidth(UI_REGULAR, 12, date), lx;
        if (weather)
        {
            UiTextFit(UI_REGULAR, 12, 120, wc[0].name, city, sizeof(city));
            w += 18 + 16 + UiTextWidth(UI_BOLD, 12, "00") + 12 + UiTextWidth(UI_REGULAR, 12, city) + UiTextWidth(UI_REGULAR, 12, UI_CH_MIDDOT) + 12;
        }
        lx = UI_WIDTH * 0.5f - w * 0.5f;
        lx += UiTextShadowed(UI_REGULAR, 12, lx, 60, D3DCOLOR_ARGB(255, 205, 210, 222), date, UI_LEFT) + 6;
        if (weather)
        {
            lx += UiText(UI_REGULAR, 12, lx, 60, COL_DIM, UI_CH_MIDDOT, UI_LEFT) + 8;
            WeatherIcon(wc[0].code, wc[0].isDay, lx + 6, 60, 6, 1.0f);
            lx += 18;
            lx += WeatherTempDraw(UI_BOLD, 12, lx, 60, COL_TEXT, wc[0].temp, UI_LEFT) + 5;
            UiTextShadowed(UI_REGULAR, 12, lx, 60, D3DCOLOR_ARGB(255, 205, 210, 222), city, UI_LEFT);
        }
    }
}

static void hidden_mark(const Game &g, float x, float y, float w, float h);

// A cover (or, without one, a card with the game's name) at (x, y, w, h), `shade` 0 (lit) to 1 (dark).
static int s_coverPlain;   // the next draw_cover without its shadow (the carousel's far covers)
// A title's cover by its ID, from the library's cache (asked when missing): 1 when drawn (Social's Xbox 360 ranking).
int CoverDrawById(DWORD titleId, float x, float y, float w, float h, float r)
{
    CoverTex *c = cover_find(titleId);
    if (!c || !c->tex) return 0;
    UiImage(c->tex, x, y, w, h, r, D3DCOLOR_ARGB(255, 255, 255, 255));
    return 1;
}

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
    if (w >= 40 && ParentalGet()->on && ParentalLocked(g.path))
    {
        // locked (parental control): a padlock in the top left corner
        const float s = w / 180.0f < 0.5f ? 0.5f : w / 180.0f;
        UiRoundRect(x + 8 * s, y + 8 * s, 34 * s, 34 * s, 17 * s, D3DCOLOR_ARGB(235, 20, 22, 32), D3DCOLOR_ARGB(235, 20, 22, 32));
        ParentalLockIcon(x + 25 * s, y + 27 * s, 16 * s, COL_TEXT);
    }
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
    if (d < 3600) _snprintf(out, size - 1, L("Hace %d min"), (int)(d / 60));
    else if (d < 86400) _snprintf(out, size - 1, L("Hace %d h"), (int)(d / 3600));
    else _snprintf(out, size - 1, L("Hace %d d" "\xC3\xAD" "as"), (int)(d / 86400));
    out[size - 1] = 0;
}

static void status_line(char *out, int size)
{
    LibStatus st;
    LibGetStatus(&st);
    if (st.phase == LIB_SCANNING) _snprintf(out, size - 1, L("Escaneando" UI_CH_ELLIPSIS " %ld carpetas"), st.folders);
    else if (st.phase == LIB_SCRAPING) _snprintf(out, size - 1, L("Scrapeando %d / %d"), st.done, st.total);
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
static const char *const s_viewNames[VIEW_COUNT] = { "Carrusel", "Cuadr\xC3\xAD" "cula", "Lista", "Protagonista", "Estanter\xC3\xAD" "a", "Galer\xC3\xAD" "a",
                                                     "Mosaico", "Cine", "Rueda", "Tabla", "Cajas 3D", "Mosaico peque\xC3\xB1o", "Mosaico mixto", "Columnas" };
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
        {
            const int to = s_sel + step;
            if (to < 0 || to >= n) { acc = 0; break; }
            s_sel = to;
        }
        if (now - soundAt > 70) { soundAt = now; xb_audio_ui_sound(XB_SFX_MOVE); }
    }
}

static void view_input(WORD b)
{
    int n = (int)s_view.size(), v = g_settings.view;
    if (!n) return;
    if (v == VIEW_ROWS || v == VIEW_TILES || v == VIEW_MOSAIC)
    {
        // six across
        if (b & XINPUT_GAMEPAD_DPAD_RIGHT) { if (s_sel + 1 < n) s_sel++; }
        if (b & XINPUT_GAMEPAD_DPAD_LEFT) { if (s_sel > 0) s_sel--; }
        if (b & XINPUT_GAMEPAD_DPAD_DOWN) s_sel = s_sel + 6 < n ? s_sel + 6 : n - 1;
        if (b & XINPUT_GAMEPAD_DPAD_UP) { if (s_sel >= 6) s_sel -= 6; }
        return;
    }
    if (v == VIEW_COLUMNS)
    {
        // nine down a column
        if (b & XINPUT_GAMEPAD_DPAD_DOWN) { if (s_sel + 1 < n) s_sel++; }
        if (b & XINPUT_GAMEPAD_DPAD_UP) { if (s_sel > 0) s_sel--; }
        if (b & XINPUT_GAMEPAD_DPAD_RIGHT) s_sel = s_sel + 9 < n ? s_sel + 9 : n - 1;
        if (b & XINPUT_GAMEPAD_DPAD_LEFT) s_sel = s_sel >= 9 ? s_sel - 9 : 0;
        return;
    }
    if (v == VIEW_GRID)
    {
        int cols = GRID_COLS;
        if (b & XINPUT_GAMEPAD_DPAD_RIGHT) { if (s_sel + 1 < n) s_sel++; }
        if (b & XINPUT_GAMEPAD_DPAD_LEFT) { if (s_sel > 0) s_sel--; }
        if (b & XINPUT_GAMEPAD_DPAD_DOWN) s_sel = s_sel + cols < n ? s_sel + cols : n - 1;
        if (b & XINPUT_GAMEPAD_DPAD_UP) { if (s_sel >= cols) s_sel -= cols; }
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

static void selected_line_body(const Game &g, float x, float cy, int align)
{
    char line[200], fit[160], ago[32];
    float w;
    UiTextFit(UI_BOLD, 20, 700, g.name, fit, sizeof(fit));
    format_ago(g.lastPlayed, ago, sizeof(ago));
    _snprintf(line, sizeof(line) - 1, L("%s  " UI_CH_MIDDOT "  %d partidas  " UI_CH_MIDDOT "  %s%s"), L(s_catNames[g.cat]), g.plays, ago,
              g.fav ? L("  " UI_CH_MIDDOT "  Favorito") : "");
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

// The chosen game's name and words, sliding in from the left when it changes.
static void selected_line(const Game &g, float x, float cy, int align)
{
    const float q = ease01((UiTime() - s_selAt) / 0.25f);
    shift_push(-20 * (1.0f - q), 0, q);
    selected_line_body(g, x, cy, align);
    shift_pop();
}

// A big cover of the chosen game at (x0, y0) fitted in bw x bh: the one before fading out, the new one fading in
// and rising a little.
static void cover_swap(float x0, float y0, float bw, float bh)
{
    const int n = (int)s_view.size();
    const float q = ease01((UiTime() - s_selAt) / 0.22f);
    float x, y, w, h;
    if (q < 1 && s_selPrev >= 0 && s_selPrev < n && s_selPrev != s_sel)
    {
        const Game &o = s_games[s_view[s_selPrev]];
        cover_fit(o, x0, y0, bw, bh, &x, &y, &w, &h);
        shift_push(0, 0, 1.0f - q);
        draw_cover(o, x, y0, w, h, 0, 0);
        shift_pop();
    }
    {
        const Game &g = s_games[s_view[s_sel]];
        cover_fit(g, x0, y0, bw, bh, &x, &y, &w, &h);
        shift_push(0, (1.0f - q) * 12, q);
        draw_cover(g, x, y0, w, h, 0, 0);
        shift_pop();
    }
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

// ---- "Cajas 3D": the carousel with each game as a green Xbox 360 case (135 x 190 x 14 mm) - the chosen one big and
// facing, the others turned toward it at the sides (their spines showing on the left), a fading reflection under
// them. Each face drawn in thin strips (each strip's corners projected: the perspective holds) ----
static IDirect3DTexture9 *s_bxWhite, *s_bxFrame, *s_bxGloss, *s_bxSpineTop, *s_bxTop;
static float s_bxF = 1000, s_bxCx = UI_WIDTH * 0.5f, s_bxCy = 280;
#define BX_EYE 560.0f   // how far above the cases' middle the eye is (on screen): shows their top edges, keeps the fronts square

// The case's pictures, made once: plain white (any colour by the vertex), the front's green rim (bevel, rounded
// corners), the jacket's sheen, the spine's top band with the round logo.
static void bx_textures(void)
{
    static int tried;
    IDirect3DDevice9 *dev = LLDevice();
    int x, y;
    if (tried || !dev) return;
    tried = 1;
    {
        unsigned char px[8 * 8 * 4];
        memset(px, 255, sizeof(px));
        s_bxWhite = UiImageCreate(dev, px, 8, 8);
    }
    {
        const int w = 135, h = 190, r = 6;
        unsigned char *px = (unsigned char *)malloc(w * h * 4);
        for (y = 0; y < h; y++)
            for (x = 0; x < w; x++)
            {
                unsigned char *p = px + (y * w + x) * 4;
                const float t = (float)y / (h - 1);
                int cr = (int)(150 + (44 - 150) * t), cg = (int)(222 + (120 - 222) * t), cb = (int)(92 + (22 - 92) * t), a = 255;
                const int ex = x < r ? r - x : x >= w - r ? x - (w - 1 - r) : 0, ey = y < r ? r - y : y >= h - r ? y - (h - 1 - r) : 0;
                const int edge = x < 1 || y < 1 || x >= w - 1 || y >= h - 1, bevel = !edge && (x < 2 || y < 2 || x >= w - 2 || y >= h - 2);
                if (ex && ey && ex * ex + ey * ey > r * r) a = 0;   // the rounded corners
                if (edge) { cr = 30; cg = 90; cb = 14; }
                else if (bevel) { cr = (cr + 255) / 2; cg = (cg + 255) / 2; cb = (cb + 230) / 2; }
                p[0] = (unsigned char)cr; p[1] = (unsigned char)cg; p[2] = (unsigned char)cb; p[3] = (unsigned char)a;
            }
        s_bxFrame = UiImageCreate(dev, px, w, h);
        free(px);
    }
    {
        const int w = 64, h = 64;
        unsigned char *px = (unsigned char *)malloc(w * h * 4);
        for (y = 0; y < h; y++)
            for (x = 0; x < w; x++)
            {
                // a soft diagonal band from the top left, fading
                unsigned char *p = px + (y * w + x) * 4;
                const float d = (x + y * 0.55f) / (w * 1.1f);
                float a = d < 0.55f ? 1.0f - d / 0.55f : 0.0f;
                a = a * a * 0.11f * (1.0f - (float)y / h);
                p[0] = p[1] = p[2] = 255;
                p[3] = (unsigned char)(a * 255);
            }
        s_bxGloss = UiImageCreate(dev, px, w, h);
        free(px);
    }
    {
        // the top edge: rounded at both ends as the front's corners, darker toward the back, a light line along the
        // front's rim and a dark one at the back
        const int w = 135, h = 14, r = 6;
        unsigned char *px = (unsigned char *)malloc(w * h * 4);
        for (y = 0; y < h; y++)
            for (x = 0; x < w; x++)
            {
                unsigned char *p = px + (y * w + x) * 4;
                const float t = (float)y / (h - 1);   // 0 the back, 1 the front
                int cr = (int)(58 + (126 - 58) * t), cg = (int)(128 + (206 - 128) * t), cb = (int)(26 + (74 - 26) * t), a = 255;
                const int ex = x < r ? r - x : x >= w - r ? x - (w - 1 - r) : 0;
                if (y == h - 1) { cr = 196; cg = 246; cb = 150; }
                else if (y == 0) { cr = 30; cg = 86; cb = 14; }
                if (ex && ex * ex + (y - h * 0.5f) * (y - h * 0.5f) * 0.4f > r * r) a = 0;
                if (ex) { const float k = 1.0f - 0.35f * ex / r; cr = (int)(cr * k); cg = (int)(cg * k); cb = (int)(cb * k); }
                p[0] = (unsigned char)cr; p[1] = (unsigned char)cg; p[2] = (unsigned char)cb; p[3] = (unsigned char)a;
            }
        s_bxTop = UiImageCreate(dev, px, w, h);
        free(px);
    }
    {
        const int w = 16, h = 24;
        unsigned char *px = (unsigned char *)malloc(w * h * 4);
        for (y = 0; y < h; y++)
            for (x = 0; x < w; x++)
            {
                // white, a green round logo with a white X
                unsigned char *p = px + (y * w + x) * 4;
                const float dx = x - 7.5f, dy = y - 8.0f, d = sqrtf(dx * dx + dy * dy);
                int cr = 246, cg = 248, cb = 246;
                if (d < 5.5f)
                {
                    cr = 110; cg = 190; cb = 40;
                    if (fabsf(fabsf(dx) - fabsf(dy)) < 1.0f && d < 4.0f) cr = cg = cb = 255;
                }
                p[0] = (unsigned char)cr; p[1] = (unsigned char)cg; p[2] = (unsigned char)cb; p[3] = 255;
            }
        s_bxSpineTop = UiImageCreate(dev, px, w, h);
        free(px);
    }
}

struct BxPose { float px, py, pz, c, s; };   // py: the case lowered under the eye (its top edge shows)

static void bx_point(const BxPose &b, float x, float y, float z, float *sx, float *sy)
{
    const float wx = b.px + x * b.c + z * b.s, wz = b.pz - x * b.s + z * b.c, k = s_bxF / (s_bxF + wz);
    *sx = s_bxCx + wx * k;
    *sy = s_bxCy + (y + b.py) * k;
}

// The quads go out in batches, one per picture: a face with the same picture as the last one joins its batch
// (bx_batch); anything else drawn (text) first closes it (bx_batch_end).
static IDirect3DTexture9 *s_bxBatch;
static void bx_batch(IDirect3DTexture9 *tex)
{
    if (tex == s_bxBatch) return;
    if (s_bxBatch) UiQuadsEnd();
    UiQuadsBegin(tex);
    s_bxBatch = tex;
}
static void bx_batch_end(void)
{
    if (s_bxBatch) UiQuadsEnd();
    s_bxBatch = NULL;
}

// A face (corners tl, tr, br, bl as x, y, z) seen from the front: 1. The picture's part u0..u1, v0..v1 laid over it
// in `strips` columns (one when it faces the eye: no perspective across it); `mirror` draws its reflection instead -
// each point mirrored in the floor (the case's own y `floorY`) then projected, only its foot, fading out in two bands.
static int bx_face(const BxPose &b, const float *c3, IDirect3DTexture9 *tex, float u0, float v0, float u1, float v1, D3DCOLOR col, int strips,
                   float floorY, int mirror)
{
    float sx[4], sy[4], area = 0;
    int k, i;
    for (k = 0; k < 4; k++) bx_point(b, c3[k * 3], c3[k * 3 + 1], c3[k * 3 + 2], &sx[k], &sy[k]);
    for (k = 0; k < 4; k++) area += sx[k] * sy[(k + 1) & 3] - sx[(k + 1) & 3] * sy[k];
    if (area <= 0 || !tex) return 0;
    bx_batch(tex);
    for (i = 0; i < strips; i++)
    {
        const float a0 = (float)i / strips, a1 = (float)(i + 1) / strips;
        float p[4][3], q[8];
        int j;
        for (j = 0; j < 3; j++)
        {
            p[0][j] = c3[j] + (c3[3 + j] - c3[j]) * a0;               // top, at a0
            p[1][j] = c3[j] + (c3[3 + j] - c3[j]) * a1;
            p[2][j] = c3[9 + j] + (c3[6 + j] - c3[9 + j]) * a0;       // bottom
            p[3][j] = c3[9 + j] + (c3[6 + j] - c3[9 + j]) * a1;
        }
        if (!mirror)
        {
            for (j = 0; j < 4; j++) bx_point(b, p[j][0], p[j][1], p[j][2], &q[j * 2], &q[j * 2 + 1]);
            UiQuadsAdd(q, u0 + (u1 - u0) * a0, v0, u0 + (u1 - u0) * a1, v1, col);
        }
        else
        {
            static const float vf[3] = { 1.0f, 0.9f, 0.79f };
            static const int al[2] = { 60, 22 };
            int band;
            for (band = 0; band < 2; band++)
            {
                float r[4][3];
                for (j = 0; j < 3; j++)
                {
                    r[0][j] = p[0][j] + (p[2][j] - p[0][j]) * vf[band + 1];
                    r[1][j] = p[1][j] + (p[3][j] - p[1][j]) * vf[band + 1];
                    r[2][j] = p[0][j] + (p[2][j] - p[0][j]) * vf[band];
                    r[3][j] = p[1][j] + (p[3][j] - p[1][j]) * vf[band];
                }
                for (j = 0; j < 4; j++) bx_point(b, r[j][0], 2 * floorY - r[j][1], r[j][2], &q[j * 2], &q[j * 2 + 1]);
                UiQuadsAdd(q, u0 + (u1 - u0) * a0, v0 + (v1 - v0) * vf[band + 1], u0 + (u1 - u0) * a1, v0 + (v1 - v0) * vf[band],
                           (col & 0x00FFFFFF) | ((DWORD)(al[band] * (col >> 24) / 255) << 24));
            }
        }
    }
    return 1;
}

// Text on a face: laid flat from (0, 0), x along it and y across, then each point put on the case. Spine: down from
// `along0` under the top, the letters' tops toward the front. Top: across it from the left, the letters' tops toward
// the back.
struct BxText { BxPose b; float hw, hh, hd, along0; int top; };
static void bx_warp(float *x, float *y, void *ctx)
{
    const BxText *t = (const BxText *)ctx;
    if (t->top) bx_point(t->b, -t->hw + *x, -t->hh - 0.4f, t->hd - *y, x, y);
    else bx_point(t->b, -t->hw - 0.9f, -t->hh + t->along0 + *x, -t->hd + *y, x, y);
}

static D3DCOLOR bx_shade(float k, int alpha)
{
    const int v = (int)(255 * (k > 1 ? 1 : k));
    return D3DCOLOR_ARGB(alpha, v, v, v);
}

// One case: its pose, its height on screen (at z 0); `light` 1 the chosen one, darker further away. `mir`: its
// reflection only (all of them go first, under every case).
static void bx_case(const Game &g, float px, float py, float pz, float yaw, float h, float light, int mir)
{
    CoverTex *cv = cover_find(g.titleId);
    const float w = h * 135.0f / 190.0f, d = h * 14.0f / 190.0f, hw = w * 0.5f, hh = h * 0.5f, hd = d * 0.5f, m = w * 0.024f;
    BxPose b;
    const float floorY = hh;   // the floor, in the case's own space: under its foot
    const int strips = fabsf(yaw) < 2 ? 1 : 4;   // (facing: no perspective across it)
    int spineSeen = 0, topSeen = 0;
    b.px = px;
    b.py = py;
    b.pz = pz;
    b.c = cosf(yaw * 3.14159265f / 180.0f);
    b.s = sinf(yaw * 3.14159265f / 180.0f);
    {
        const float front[12] = { -hw, -hh, -hd, hw, -hh, -hd, hw, hh, -hd, -hw, hh, -hd };
        const float cover[12] = { -hw + m, -hh + m, -hd - 0.5f, hw - m, -hh + m, -hd - 0.5f, hw - m, hh - m, -hd - 0.5f, -hw + m, hh - m, -hd - 0.5f };
        const float spine[12] = { -hw, -hh, hd, -hw, -hh, -hd, -hw, hh, -hd, -hw, hh, hd };
        const float print[12] = { -hw - 0.3f, -hh + m, hd - m * 0.6f, -hw - 0.3f, -hh + m, -hd + m * 0.6f, -hw - 0.3f, hh - m, -hd + m * 0.6f, -hw - 0.3f, hh - m, hd - m * 0.6f };
        const float printTop[12] = { -hw - 0.6f, -hh + m, hd - m * 0.6f, -hw - 0.6f, -hh + m, -hd + m * 0.6f, -hw - 0.6f, -hh + m + h * 0.15f, -hd + m * 0.6f,
                                     -hw - 0.6f, -hh + m + h * 0.15f, hd - m * 0.6f };
        const float edge[12] = { hw, -hh, -hd, hw, -hh, hd, hw, hh, hd, hw, hh, -hd };
        const float top[12] = { -hw, -hh, hd, hw, -hh, hd, hw, -hh, -hd, -hw, -hh, -hd };
        const D3DCOLOR lit = bx_shade(light, 255);
        // the plain-coloured ones together (the spine, its print, the opening edge: never over each other)
        if (bx_face(b, spine, s_bxWhite, 0, 0, 1, 1, D3DCOLOR_ARGB(255, (int)(60 * light), (int)(150 * light), (int)(30 * light)), 1, floorY, mir))
        {
            if (!mir) bx_face(b, print, s_bxWhite, 0, 0, 1, 1, D3DCOLOR_ARGB(255, (int)(26 * light), (int)(28 * light), (int)(32 * light)), 1, floorY, 0);
            spineSeen = !mir;
        }
        if (!mir) bx_face(b, edge, s_bxWhite, 0, 0, 1, 1, D3DCOLOR_ARGB(255, (int)(70 * light), (int)(150 * light), (int)(34 * light)), 1, floorY, 0);
        if (spineSeen) bx_face(b, printTop, s_bxSpineTop, 0, 0, 1, 1, bx_shade(light * 0.92f, 255), 1, floorY, 0);
        if (!mir && bx_face(b, top, s_bxTop, 0, 0, 1, 1, lit, strips, floorY, 0)) topSeen = 1;
        if (bx_face(b, front, s_bxFrame, 0, 0, 1, 1, lit, strips, floorY, mir))
        {
            if (cv && cv->tex) bx_face(b, cover, cv->tex, 0, 0, 1, 1, lit, strips, floorY, mir);
            else bx_face(b, cover, s_bxWhite, 0, 0, 1, 1, D3DCOLOR_ARGB(255, (int)(40 * light), (int)(46 * light), (int)(60 * light)), 1, floorY, mir);
            if (!mir) bx_face(b, cover, s_bxGloss, 0, 0, 1, 1, D3DCOLOR_ARGB(255, 255, 255, 255), 1, floorY, 0);
        }
    }
    if (mir) return;
    if (spineSeen || topSeen)
    {
        BxText t;
        t.b = b;
        t.hw = hw;
        t.hh = hh;
        t.hd = hd;
        bx_batch_end();
        UiSetWarp(bx_warp, &t);
        if (spineSeen)
        {
            // the game's name down the spine, under the logo's band, white
            char fit[96];
            const float size = d * 0.5f;
            t.top = 0;
            t.along0 = m + h * 0.15f + d * 0.35f;
            UiTextFit(UI_BOLD, size, h - t.along0 - m * 2, g.name, fit, sizeof(fit));
            UiText(UI_BOLD, size, 0, d * 0.5f, D3DCOLOR_ARGB(255, (int)(235 * light), (int)(238 * light), (int)(245 * light)), fit, UI_LEFT);
        }
        if (topSeen)
        {
            // "XBOX 360" embossed in the top edge: lighter, a dark line under it
            const float size = d * 0.55f, tw = UiTextWidth(UI_BOLD, size, "XBOX 360");
            t.top = 1;
            t.along0 = 0;
            UiText(UI_BOLD, size, hw - tw * 0.5f + 0.6f, d * 0.5f + 0.6f, D3DCOLOR_ARGB(120, 20, 70, 10), "XBOX 360", UI_LEFT);
            UiText(UI_BOLD, size, hw - tw * 0.5f, d * 0.5f, D3DCOLOR_ARGB(170, (int)(215 * light), 255, (int)(190 * light)), "XBOX 360", UI_LEFT);
        }
        UiSetWarp(NULL, NULL);
    }
    if (!(cv && cv->tex) && fabsf(yaw) < 20)
    {
        // no cover yet: the name on the front
        char wrapped[160];
        bx_batch_end();
        float sx, sy;
        bx_point(b, 0, 0, -hd, &sx, &sy);
        UiTextWrap(UI_BOLD, h / 14, w * 0.8f, 4, g.name, wrapped, sizeof(wrapped));
        UiText(UI_BOLD, h / 14, sx, sy, COL_TEXT, wrapped, UI_CENTER);
    }
}

// Where a case stands `off` places from the chosen one (fractional while gliding): facing in the middle, turned 58
// degrees toward it at the sides.
static void bx_place(float off, float *px, float *pz, float *yaw)
{
    const float a = fabsf(off), t = a < 1 ? a : 1.0f, e = t * t * (3 - 2 * t), sg = off < 0 ? -1.0f : 1.0f;
    *px = sg * (e * 262 + (a > 1 ? (a - 1) * 98 : 0));
    *pz = -70 + e * 220;
    *yaw = sg * 58 * e;
}

static void view_box3d(float cy)
{
    const int n = (int)s_view.size();
    int order[16], count = 0, k;
    bx_textures();
    s_bxCy = cy + 36 - BX_EYE;   // the eye BX_EYE above the cases' middle line: their top edges show
    for (k = 6; k >= 1; k--)
    {
        if (s_sel - k >= 0) order[count++] = s_sel - k;
        if (s_sel + k < n) order[count++] = s_sel + k;
    }
    order[count++] = s_sel;
    {
        int pass;
        for (pass = 0; pass < 2; pass++)   // every reflection, then every case (far ones first)
            for (k = 0; k < count; k++)
            {
                const float off = order[k] - s_pos, a = fabsf(off);
                float px, pz, yaw;
                if (a > 5.5f) continue;
                bx_place(off, &px, &pz, &yaw);
                if (fabsf(px) * s_bxF / (s_bxF + pz) > UI_WIDTH * 0.5f + 140) continue;   // off the screen
                bx_case(s_games[s_view[order[k]]], px, BX_EYE * (s_bxF + pz) / s_bxF, pz, yaw, 262, a < 1 ? 1.0f - 0.25f * a : 0.75f - 0.06f * (a - 1),
                        pass == 0);
            }
        bx_batch_end();
    }
    {
        const Game &g = s_games[s_view[s_sel]];
        char line[160], fit[160];
        UiTextFit(UI_BOLD, 30, 900, g.name, fit, sizeof(fit));
        UiTextShadowed(UI_BOLD, 30, UI_WIDTH * 0.5f, cy + 254, COL_TEXT, fit, UI_CENTER);
        _snprintf(line, sizeof(line) - 1, "%d / %d", s_sel + 1, n);
        line[sizeof(line) - 1] = 0;
        UiText(UI_REGULAR, 14, UI_WIDTH * 0.5f, cy + 286, D3DCOLOR_ARGB(255, 110, 118, 140), line, UI_CENTER);
    }
}

// The grid: eight across, 128 x 180.
static void view_grid(float top)
{
    const int n = (int)s_view.size(), cols = GRID_COLS;
    const float cw = 128.0f, chh = 180.0f, stepX = 148.0f, stepY = 214.0f;
    const float x0 = (UI_WIDTH - (cols - 1) * stepX - cw) * 0.5f;
    int selRow = s_sel / cols, first = selRow > 0 ? (selRow - 1) * cols : 0, i, pass;
    float rx = 0, ry = 0, rw = 0, rh = 0;
    for (pass = 0; pass < 2; pass++)   // (the one coming forward last, over its neighbours)
        for (i = first; i < n && i < first + cols * 2; i++)
        {
            const Game &g = s_games[s_view[i]];
            const float l = sel_near(i), k = 1.0f + 0.07f * l;
            float cx = x0 + (i % cols) * stepX, cy = top + 18 + ((i - first) / cols) * stepY, x, y, w, h, dy, a;
            if ((l > 0) != (pass == 1)) continue;
            a = slot_in(i - first, &dy);
            cover_fit(g, cx, cy, cw, chh, &x, &y, &w, &h);
            if (i == s_sel) { rw = w * 1.07f; rh = h * 1.07f; rx = x - (rw - w) * 0.5f; ry = y - (rh - h) * 0.5f; }
            x -= w * (k - 1) * 0.5f; y -= h * (k - 1) * 0.5f; w *= k; h *= k;
            shift_push(0, dy, a);
            if (l > 0.01f) UiShadow(x + 4, y + 10, w, h, 6, 22, D3DCOLOR_ARGB((int)(170 * l), 0, 0, 0));
            draw_cover(g, x, y, w, h, 0.12f * (1.0f - l), 0);
            shift_pop();
        }
    if (rw > 0 && slot_in(0, NULL) > 0.6f)
    {
        GlideRect(0x61D, &rx, &ry, &rw, &rh);
        UiRoundRing(rx - 5, ry - 5, rw + 10, rh + 10, 8, 3, AccentColor(255));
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
    if (s_sel >= first && s_sel < first + rows) DrawSelectRow(56, top + 18 + (s_sel - first) * 45.0f, 496, 40);
    for (i = first; i < n && i < first + rows; i++)
    {
        // each row in from the left after a tab change; the chosen name a little forward
        const Game &g = s_games[s_view[i]];
        const float nudge = 8 * sel_near(i);
        float y = top + 18 + (i - first) * 45.0f, x, cy, w, h, dy, a = slot_in(i - first, &dy);
        shift_push(-dy, 0, a);
        cover_fit(g, 72 + nudge, y + 3, 26, 34, &x, &cy, &w, &h);
        draw_cover(g, x, cy, w, h, 0, 0);
        UiTextFit(i == s_sel ? UI_BOLD : UI_REGULAR, 15, 330, g.name, text, sizeof(text));
        UiText(i == s_sel ? UI_BOLD : UI_REGULAR, 15, 112 + nudge, y + 20, g.hidden ? COL_DIM : COL_TEXT, text, UI_LEFT);
        UiText(UI_REGULAR, 12, 540, y + 20, COL_DIM, s_catNames[g.cat], UI_RIGHT);
        shift_pop();
    }
    if (n)
    {
        const Game &g = s_games[s_view[s_sel]];
        const char *rowsTxt[5][2];
        char tid[16], plays[16], ago[32];
        float x, y, w, h;
        int k;
        cover_swap(600, top + 16, 230, 323);
        (void)x; (void)y; (void)w; (void)h;
        shift_push(-20 * (1.0f - ease01((UiTime() - s_selAt) / 0.25f)), 0, ease01((UiTime() - s_selAt) / 0.25f));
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
        shift_pop();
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
    // the game's own picture is the background (bg_update); the words carry their own shadow
    y = top + 70;
    UiTextWrap(UI_BOLD, 44, 860, 2, g.name, text, sizeof(text));
    UiTextShadowed(UI_BOLD, 44, 48, y, COL_TEXT, text, UI_LEFT);
    y += strchr(text, '\n') ? 120 : 60;
    format_ago(g.lastPlayed, ago, sizeof(ago));
    _snprintf(text, sizeof(text) - 1, L("%s  " UI_CH_MIDDOT "  %d partidas  " UI_CH_MIDDOT "  %s%s"), L(s_catNames[g.cat]), g.plays, ago, g.fav ? L("  " UI_CH_MIDDOT "  Favorito") : "");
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
        // the strip: the chosen game much larger than the others (growing as the selection glides), all standing on
        // one line, centred
        float sx = 0, total = 0;
        for (i = first; i < n && i < first + 9 && total < UI_WIDTH - 96; i++) total += 100.0f + 56.0f * sel_near(i) + 18;
        sx = (UI_WIDTH - (total - 18)) * 0.5f;
        if (sx < 48) sx = 48;
        for (i = first; i < n && i < first + 9 && sx < UI_WIDTH - 60; i++)
        {
            const Game &o = s_games[s_view[i]];
            const float l = sel_near(i), bw = 100.0f + 56.0f * l, bh = 140.0f + 80.0f * l;
            float x, cy, w, h;
            cover_fit(o, sx, 604 - bh, bw, bh, &x, &cy, &w, &h);
            if (l > 0.01f) UiShadow(x + 4, cy + 10, w, h, 6, 22, D3DCOLOR_ARGB((int)(170 * l), 0, 0, 0));
            draw_cover(o, x, cy, w, h, 0.25f * (1.0f - l), 0);
            if (i == s_sel && l > 0.5f) UiRoundRing(x - 5, cy - 5, w + 10, h + 10, 9, 3, UiAlpha(AccentColor(255), (l - 0.5f) * 2));
            sx += bw + 18;
        }
    }
}

// A game's genre (the interface's language), year and score from the search's index (below); 0 not there yet.
struct GameFacts { char genre[48], year[8]; int score; };
static int game_facts(DWORD titleId, GameFacts *out);

// A game's cover filling (x, y, w, h), cut to fit (a tile).
static void cover_tile(const Game &g, float x, float y, float w, float h, float r)
{
    CoverTex *c = cover_find(g.titleId);
    if (c && c->tex && c->w && c->h) UiImageFill(c->tex, x, y, w, h, r, (float)c->w, (float)c->h, D3DCOLOR_ARGB(255, 255, 255, 255));
    else draw_cover(g, x, y, w, h, 0, 0);
}

// The rows of six going down glide (a float row; the first one shown).
static float s_galRow;
static float gallery_scroll(int visible)
{
    const int row = s_sel / 6;
    float target = (float)(row > visible - 2 ? row - (visible - 2) : 0);
    s_galRow += (target - s_galRow) * 0.22f;
    if (fabsf(target - s_galRow) < 0.01f) s_galRow = target;
    return s_galRow;
}

// "Galería": six covers across, with their names, going down; the chosen one forward.
static void view_gallery(float top)
{
    const int n = (int)s_view.size();
    const float stepX = 200, stepY = 262, cw = 160, ch = 224, first = gallery_scroll(2);
    float rx = 0, ry = 0, rw = 0, rh = 0;
    char fit[96];
    int i, pass;
    for (pass = 0; pass < 2; pass++)
        for (i = (int)first * 6; i < n && i < ((int)first + 3) * 6; i++)
        {
            const Game &g = s_games[s_view[i]];
            const float rowOff = i / 6 - first, l = sel_near(i), k = 1.0f + 0.1f * l;
            float x = 48 + (i % 6) * stepX + 20, y = top - 4 + rowOff * stepY, w = cw, h = ch, dy, a, fade;
            if ((l > 0) != (pass == 1) || rowOff < -1 || rowOff > 1.9f) continue;
            fade = rowOff < 0 ? 1.0f + rowOff : rowOff > 1.2f ? (1.9f - rowOff) / 0.7f : 1.0f;
            a = slot_in(i - (int)first * 6, &dy) * fade;
            if (i == s_sel) { rw = cw * 1.1f; rh = ch * 1.1f; rx = x - (rw - cw) * 0.5f; ry = y - (rh - ch) * 0.5f; }
            x -= w * (k - 1) * 0.5f; y -= h * (k - 1) * 0.5f; w *= k; h *= k;
            shift_push(0, dy, a);
            if (l > 0.01f) UiShadow(x + 4, y + 10, w, h, 6, 22, D3DCOLOR_ARGB((int)(170 * l), 0, 0, 0));
            draw_cover(g, x, y, w, h, 0.12f * (1.0f - l), 0);
            UiTextFit(i == s_sel ? UI_BOLD : UI_REGULAR, 13, 190, g.name, fit, sizeof(fit));
            UiTextShadowed(i == s_sel ? UI_BOLD : UI_REGULAR, 13, 48 + (i % 6) * stepX + 100, top - 4 + rowOff * stepY + ch + 18, i == s_sel ? COL_TEXT : COL_DIM, fit, UI_CENTER);
            shift_pop();
        }
    if (rw > 0 && slot_in(0, NULL) > 0.6f)
    {
        GlideRect(0x6A1, &rx, &ry, &rw, &rh);
        UiRoundRing(rx - 5, ry - 5, rw + 10, rh + 10, 8, 3, COL_TEXT);
    }
}

// "Mosaico pequeño": six tiles across (the covers cut to fit, the name over their foot), going down.
static void view_tiles(float top)
{
    const int n = (int)s_view.size();
    const float stepX = 200, stepY = 176, tw = 188, th = 164, first = gallery_scroll(3);
    float rx = 0, ry = 0, rw = 0, rh = 0;
    char fit[96];
    int i, pass;
    for (pass = 0; pass < 2; pass++)
        for (i = (int)first * 6; i < n && i < ((int)first + 4) * 6; i++)
        {
            const Game &g = s_games[s_view[i]];
            const float rowOff = i / 6 - first, l = sel_near(i), k = 1.0f + 0.06f * l;
            float x = 48 + (i % 6) * stepX, y = top - 8 + rowOff * stepY, w = tw, h = th, dy, a, fade;
            if ((l > 0) != (pass == 1) || rowOff < -1 || rowOff > 2.8f) continue;
            fade = rowOff < 0 ? 1.0f + rowOff : rowOff > 2.2f ? (2.8f - rowOff) / 0.6f : 1.0f;
            a = slot_in(i - (int)first * 6, &dy) * fade;
            if (i == s_sel) { rw = tw * 1.06f; rh = th * 1.06f; rx = x - (rw - tw) * 0.5f; ry = y - (rh - th) * 0.5f; }
            x -= w * (k - 1) * 0.5f; y -= h * (k - 1) * 0.5f; w *= k; h *= k;
            shift_push(0, dy, a);
            if (l > 0.01f) UiShadow(x + 4, y + 10, w, h, 6, 22, D3DCOLOR_ARGB((int)(170 * l), 0, 0, 0));
            cover_tile(g, x, y, w, h, UiPanelRadius(6));
            UiRoundRect(x, y + h * 0.55f, w, h * 0.45f, 0, D3DCOLOR_ARGB(0, 0, 0, 0), D3DCOLOR_ARGB(215, 0, 0, 0));
            if (l < 0.99f) UiRoundRect(x, y, w, h, UiPanelRadius(6), D3DCOLOR_ARGB((int)(60 * (1.0f - l)), 0, 0, 0), D3DCOLOR_ARGB((int)(60 * (1.0f - l)), 0, 0, 0));
            UiTextFit(i == s_sel ? UI_BOLD : UI_REGULAR, 12, w - 20, g.name, fit, sizeof(fit));
            UiText(i == s_sel ? UI_BOLD : UI_REGULAR, 12, x + 10, y + h - 15, COL_TEXT, fit, UI_LEFT);
            shift_pop();
        }
    if (rw > 0 && slot_in(0, NULL) > 0.6f)
    {
        GlideRect(0x6A2, &rx, &ry, &rw, &rh);
        UiRoundRing(rx - 5, ry - 5, rw + 10, rh + 10, 8, 3, COL_TEXT);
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

// The chosen game's picture filling (x, y, w, h) when it has one (the background's), else its cover's colours; darker
// to the foot for the words over it.
static void game_picture(const Game &g, float x, float y, float w, float h, float r)
{
    if (s_bg.tex && s_bg.titleId == g.titleId && s_bg.mode == BG_PICTURE)
    {
        const float in = (UiTime() - s_bg.at) / 0.3f;
        UiRoundRect(x, y, w, h, r, D3DCOLOR_ARGB(255, 34, 40, 60), D3DCOLOR_ARGB(255, 18, 22, 34));
        UiImageFill(s_bg.tex, x, y, w, h, r, (float)s_bg.w, (float)s_bg.h, D3DCOLOR_ARGB((int)(255 * (in > 1 ? 1 : in)), 255, 255, 255));
    }
    else tile_back(g, x, y, w, h, 90);
    UiRoundRect(x, y + h * 0.45f, w, h * 0.55f, 0, D3DCOLOR_ARGB(0, 0, 0, 0), D3DCOLOR_ARGB(225, 0, 0, 0));
}

// "Mosaico": the chosen game's picture big at the top (its cover, name, facts, score), two rows of six tiles under
// it, the chosen one framed.
static void view_mosaic(float top)
{
    const int n = (int)s_view.size(), page = s_sel / 12;
    const Game &g = s_games[s_view[s_sel]];
    const SsInfo *in = game_info(&g);
    const float hx = 48, hy = top - 11, hw = 1184, hh = 290, q = ease01((UiTime() - s_selAt) / 0.25f);
    char text[160];
    float x, y, w, h;
    int k;
    game_picture(g, hx, hy, hw, hh, UiPanelRadius(12));
    shift_push(-24 * (1.0f - q), 0, q);
    cover_fit(g, hx + 22, hy + 70, 140, 196, &x, &y, &w, &h);
    UiShadow(x + 4, y + 10, w, h, 6, 22, D3DCOLOR_ARGB(170, 0, 0, 0));
    draw_cover(g, x, y, w, h, 0, 0);
    UiTextFit(UI_BOLD, 34, 900, g.name, text, sizeof(text));
    UiTextShadowed(UI_BOLD, 34, hx + 188, hy + 200, COL_TEXT, text, UI_LEFT);
    info_meta(&g, in, text, sizeof(text));
    UiTextFit(UI_REGULAR, 14, 900, text, text, sizeof(text));
    UiTextShadowed(UI_REGULAR, 14, hx + 188, hy + 234, D3DCOLOR_ARGB(255, 220, 224, 232), text, UI_LEFT);
    if (in && in->score > 0) LLStars(hx + 188, hy + 262, 16, in->score * 5, 1.0f);
    shift_pop();
    for (k = 0; k < 12; k++)
    {
        const int i = page * 12 + k;
        const float tx = 48 + (k % 6) * 200.0f, ty = top + 297 + (k / 6) * 112.0f;
        float dy, a;
        if (i >= n) break;
        a = slot_in(k, &dy);
        shift_push(0, dy, a);
        cover_tile(s_games[s_view[i]], tx, ty, 188, 102, UiPanelRadius(6));
        if (i != s_sel) UiRoundRect(tx, ty, 188, 102, UiPanelRadius(6), D3DCOLOR_ARGB(70, 0, 0, 0), D3DCOLOR_ARGB(70, 0, 0, 0));
        shift_pop();
        if (i == s_sel)
        {
            float gx = tx, gy = ty, gw = 188, gh = 102;
            GlideRect(0x6A3, &gx, &gy, &gw, &gh);
            UiRoundRing(gx - 5, gy - 5, gw + 10, gh + 10, 8, 3, COL_TEXT);
        }
    }
}

// "Mosaico mixto" (as the Xbox One's home): the chosen game in a big square tile with its picture, the next six in
// tiles of mixed sizes beside it.
static void view_metro(float top)
{
    static const float tiles[6][4] = { { 480, 0, 200, 204 }, { 690, 0, 200, 204 }, { 900, 0, 332, 204 }, { 480, 216, 300, 204 },
                                       { 790, 216, 200, 204 }, { 1000, 216, 232, 204 } };
    const int n = (int)s_view.size();
    const Game &g = s_games[s_view[s_sel]];
    const SsInfo *in = game_info(&g);
    const float by = top - 1, q = ease01((UiTime() - s_selAt) / 0.25f);
    char text[160];
    int k;
    game_picture(g, 48, by, 420, 420, UiPanelRadius(8));
    UiRoundRing(43, by - 5, 430, 430, 8, 3, COL_TEXT);
    shift_push(-20 * (1.0f - q), 0, q);
    UiTextFit(UI_BOLD, 28, 380, g.name, text, sizeof(text));
    UiTextShadowed(UI_BOLD, 28, 66, by + 358, COL_TEXT, text, UI_LEFT);
    info_meta(&g, in, text, sizeof(text));
    UiTextFit(UI_REGULAR, 13, 380, text, text, sizeof(text));
    UiTextShadowed(UI_REGULAR, 13, 66, by + 390, D3DCOLOR_ARGB(255, 220, 224, 232), text, UI_LEFT);
    shift_pop();
    for (k = 0; k < 6 && s_sel + 1 + k < n; k++)
    {
        // the next ones come in from the right when the chosen one changes, one after the other
        const Game &o = s_games[s_view[s_sel + 1 + k]];
        const float tx = tiles[k][0], ty = by + tiles[k][1], tw = tiles[k][2], th = tiles[k][3];
        const float qk = ease01((UiTime() - s_selAt - k * 0.03f) / 0.25f);
        shift_push(30 * (1.0f - qk), 0, qk);
        cover_tile(o, tx, ty, tw, th, UiPanelRadius(6));
        UiRoundRect(tx, ty + th - 64, tw, 64, 0, D3DCOLOR_ARGB(0, 0, 0, 0), D3DCOLOR_ARGB(210, 0, 0, 0));
        UiTextFit(UI_BOLD, 13, tw - 24, o.name, text, sizeof(text));
        UiText(UI_BOLD, 13, tx + 12, ty + th - 18, COL_TEXT, text, UI_LEFT);
        shift_pop();
    }
    _snprintf(text, sizeof(text) - 1, UI_CH_LCHEVRON "  %d / %d  " UI_CH_RCHEVRON, s_sel + 1, n);
    text[sizeof(text) - 1] = 0;
    UiText(UI_REGULAR, 13, 48, by + 452, COL_DIM, text, UI_LEFT);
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

// "Tabla": a row a game - its small cover, name, genre, year, score, last played - under the columns' names; the
// chosen row taller, its cover bigger.
static void view_compact(float top)
{
    static const char *const heads[5] = { "NOMBRE", "G\xC3\x89NERO", "A\xC3\x91O", "NOTA", "\xC3\x9ALTIMA VEZ" };
    static const float cols[5] = { 110, 560, 720, 820, 980 };
    const int n = (int)s_view.size(), rows = 10;
    int first = s_sel > 4 ? s_sel - 4 : 0, k;
    float y = top + 15;
    char text[160], ago[32];
    if (first > n - rows) first = n - rows > 0 ? n - rows : 0;
    for (k = 0; k < 5; k++) UiText(UI_BOLD, 11, cols[k], top - 7, COL_DIM, heads[k], UI_LEFT);
    UiRect(48, top + 5, UI_WIDTH - 96, 1, D3DCOLOR_ARGB(70, 255, 255, 255));
    for (k = first; k < n && k < first + rows; k++)
    {
        const Game &g = s_games[s_view[k]];
        GameFacts facts;
        const GameFacts *si = game_facts(g.titleId, &facts) ? &facts : NULL;
        const int sel = k == s_sel;
        const float rh = sel ? 64.0f : 44.0f, nudge = 8 * sel_near(k);
        float x, cy, w, h, dy, a = slot_in(k - first, &dy);
        if (sel) DrawSelectRow(48, y, UI_WIDTH - 96, rh);
        shift_push(-dy, 0, a);
        cover_fit(g, 64, y + 3, sel ? 42.0f : 30.0f, rh - 6, &x, &cy, &w, &h);
        draw_cover(g, x, cy, w, h, 0, 0);
        UiTextFit(sel ? UI_BOLD : UI_REGULAR, sel ? 16.0f : 14.0f, 430, g.name, text, sizeof(text));
        UiText(sel ? UI_BOLD : UI_REGULAR, sel ? 16.0f : 14.0f, cols[0] + nudge, y + rh * 0.5f, g.hidden ? COL_DIM : COL_TEXT, text, UI_LEFT);
        if (si)
        {
            UiTextFit(UI_REGULAR, 13, 150, si->genre, text, sizeof(text));
            UiText(UI_REGULAR, 13, cols[1], y + rh * 0.5f, COL_DIM, text, UI_LEFT);
            UiText(UI_REGULAR, 13, cols[2], y + rh * 0.5f, COL_DIM, si->year, UI_LEFT);
            if (si->score > 0) LLStars(cols[3], y + rh * 0.5f, 13, si->score * 5, 1.0f);
        }
        format_ago(g.lastPlayed, ago, sizeof(ago));
        UiText(UI_REGULAR, 13, cols[4], y + rh * 0.5f, COL_DIM, ago, UI_LEFT);
        shift_pop();
        y += rh + 4;
    }
}

// "Columnas": three columns of nine (a small cover, the name, genre and year); the chosen game's card on the right.
static void view_columns(float top)
{
    const int n = (int)s_view.size(), page = s_sel / 27;
    const Game &g = s_games[s_view[s_sel]];
    const SsInfo *in = game_info(&g);
    const float q = ease01((UiTime() - s_selAt) / 0.25f);
    char text[160], ago[32];
    int k;
    for (k = page * 27; k < n && k < page * 27 + 27; k++)
    {
        const Game &o = s_games[s_view[k]];
        GameFacts facts;
        const GameFacts *si = game_facts(o.titleId, &facts) ? &facts : NULL;
        const int slot = k - page * 27, sel = k == s_sel;
        const float x = 48 + (slot / 9) * 292.0f + 6 * sel_near(k), y = top - 11 + (slot % 9) * 56.0f;
        float cx, cy, w, h, dy, a = slot_in(slot, &dy);
        if (sel) DrawSelectRow(48 + (slot / 9) * 292.0f - 6, y - 4, 286, 52);
        shift_push(-dy, 0, a);
        cover_fit(o, x, y, 32, 44, &cx, &cy, &w, &h);
        draw_cover(o, cx, cy, w, h, 0, 0);
        UiTextFit(sel ? UI_BOLD : UI_REGULAR, 14, 220, o.name, text, sizeof(text));
        UiText(sel ? UI_BOLD : UI_REGULAR, 14, x + 44, y + 15, o.hidden ? COL_DIM : COL_TEXT, text, UI_LEFT);
        if (si && (si->genre[0] || si->year[0]))
        {
            _snprintf(text, sizeof(text) - 1, si->genre[0] && si->year[0] ? "%s  " UI_CH_MIDDOT "  %s" : "%s%s", si->genre, si->year);
            text[sizeof(text) - 1] = 0;
            UiTextFit(UI_REGULAR, 11, 220, text, text, sizeof(text));
            UiText(UI_REGULAR, 11, x + 44, y + 34, COL_DIM, text, UI_LEFT);
        }
        shift_pop();
    }
    // the card
    {
        const float cx0 = 930, cy0 = top - 15, cw0 = 302, chh0 = 524;
        float x, y, w, h;
        UiRoundRect(cx0, cy0, cw0, chh0, UiPanelRadius(14), D3DCOLOR_ARGB(225, 20, 24, 36), D3DCOLOR_ARGB(225, 16, 19, 28));
        game_picture(g, cx0, cy0, cw0, 170, UiPanelRadius(14));
        shift_push(0, 10 * (1.0f - q), q);
        cover_fit(g, cx0 + 20, cy0 + 104, 110, 154, &x, &y, &w, &h);
        UiShadow(x + 4, y + 8, w, h, 6, 18, D3DCOLOR_ARGB(170, 0, 0, 0));
        draw_cover(g, x, y, w, h, 0, 0);
        UiTextFit(UI_BOLD, 20, cw0 - 40, g.name, text, sizeof(text));
        UiText(UI_BOLD, 20, cx0 + 20, cy0 + 288, COL_TEXT, text, UI_LEFT);
        info_meta(&g, in, text, sizeof(text));
        UiTextFit(UI_REGULAR, 13, cw0 - 40, text, text, sizeof(text));
        UiText(UI_REGULAR, 13, cx0 + 20, cy0 + 314, COL_DIM, text, UI_LEFT);
        if (in && in->score > 0) LLStars(cx0 + 20, cy0 + 340, 14, in->score * 5, 1.0f);
        {
            const char *rowsTxt[4][2];
            char plays[16];
            _snprintf(plays, sizeof(plays) - 1, "%d", g.plays);
            plays[sizeof(plays) - 1] = 0;
            format_ago(g.lastPlayed, ago, sizeof(ago));
            rowsTxt[0][0] = "Partidas"; rowsTxt[0][1] = plays;
            rowsTxt[1][0] = "\xC3\x9A" "ltima vez"; rowsTxt[1][1] = ago;
            rowsTxt[2][0] = "Jugadores"; rowsTxt[2][1] = in && in->players[0] ? in->players : "-";
            rowsTxt[3][0] = "Favorito"; rowsTxt[3][1] = g.fav ? "S\xC3\xAD" : "No";
            for (k = 0; k < 4; k++)
            {
                UiText(UI_REGULAR, 13, cx0 + 20, cy0 + 380 + k * 30, COL_DIM, rowsTxt[k][0], UI_LEFT);
                UiText(UI_BOLD, 13, cx0 + cw0 - 20, cy0 + 380 + k * 30, COL_TEXT, rowsTxt[k][1], UI_RIGHT);
            }
        }
        shift_pop();
    }
}

static void draw_library(void)
{
    int n = (int)s_view.size();
    const float top = 111;
    char status[96];
    OnlineGet(&s_band);   // (the header's "en línea" pill)
    if (s_sel != s_selSeen) { s_selPrev = s_selSeen; s_selSeen = s_sel; s_selAt = UiTime(); }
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
    {
        const int v = g_settings.view, own = v == VIEW_GRID || v == VIEW_LIST || v == VIEW_ROWS || v == VIEW_COMPACT ||
                                             v == VIEW_TILES || v == VIEW_COLUMNS;
        if (!own)
        {
            float dy;
            const float a = slot_in(0, &dy);
            UiSetShift(0, dy, a);
        }
        switch (g_settings.view)
        {
        case VIEW_GRID: view_grid(top); break;
        case VIEW_LIST: view_list(top); break;
        case VIEW_SPOTLIGHT: view_spotlight(top); break;
        case VIEW_ROWS: view_gallery(top); break;
        case VIEW_TILES: view_tiles(top); break;
        case VIEW_METRO: view_metro(top); break;
        case VIEW_COLUMNS: view_columns(top); break;
        case VIEW_MOSAIC: view_mosaic(top); break;
        case VIEW_CINEMA: view_cinema(top); break;
        case VIEW_WHEEL: view_wheel(top); break;
        case VIEW_COMPACT: view_compact(top); break;
        case VIEW_BOX3D: view_box3d(300.0f); break;
        default: view_carousel(300.0f); break;
        }
        UiSetShift(0, 0, 1);
    }
    status_line(status, sizeof(status));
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
    _snprintf(cover, sizeof(cover) - 1, "%s", g->coverLocked ? L("Elegida a mano") : c && c->tex ? L("Encontrada") : g->scraped == SCRAPE_MISSING ? L("No encontrada") :
                                              g->scraped == SCRAPE_NONE ? L("Pendiente") : L("Encontrada"));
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
        if (g->plays) _snprintf(text, sizeof(text) - 1, L("Jugado %d %s  " UI_CH_MIDDOT "  %s"), g->plays, g->plays == 1 ? L("vez") : L("veces"), ago);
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
    if (s_tempPos % 60 == 0) H64_DEBUG("[temp] CPU %.0f C  GPU %.0f C  RAM %.0f C  fans %s", cpu, gpu, mem, g_settings.fanMode ? "manual" : "auto");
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
    if (!g_settings.fanMode || g_settings.fanRestore) FanRelease();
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
    case FAN_MODE: _snprintf(value, size - 1, "%s", s->fanMode ? L("Manual") : L("Autom\xC3\xA1tico (la consola)")); break;
    case FAN_PROFILE:
        if (s->fanProfile < 4) _snprintf(value, size - 1, "%s (%d %%)", s_fanProfileNames[s->fanProfile], s_fanProfiles[s->fanProfile][0]);
        else _snprintf(value, size - 1, "%s", s_fanProfileNames[4]);
        break;
    case FAN_CPU: _snprintf(value, size - 1, "%d %%", s->fanCpu); if (s->fanMode) *bar = s->fanCpu / 100.0f; break;
    case FAN_GPU: _snprintf(value, size - 1, "%d %%", s->fanGpu); if (s->fanMode) *bar = s->fanGpu / 100.0f; break;
    case FAN_SAFETY:
        if (s->fanSafety) _snprintf(value, size - 1, L("Al llegar a %d %s: 100 %%"), temp_shown((float)s->tempWarn), s->tempUnit ? L("F") : L("C"));
        else _snprintf(value, size - 1, "Apagada");
        break;
    case FAN_RESTORE: _snprintf(value, size - 1, "%s", s->fanRestore ? L("Volver a autom\xC3\xA1tico") : L("Mantener")); break;
    default: _snprintf(value, size - 1, "%s", s->fanAtStart ? L("S\xC3\xAD") : L("No")); break;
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
    else if (g_settings.fanMode) _snprintf(text, sizeof(text) - 1, L("Ventilador CPU %d %%  " UI_CH_MIDDOT "  GPU %d %%  (manual)"), g_settings.fanCpu, g_settings.fanGpu);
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
        _snprintf(t, sizeof(t) - 1, "%d %s", temp_shown((float)g_settings.tempWarn), g_settings.tempUnit ? L("F") : L("C"));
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
struct SearchInfo { DWORD titleId; char dev[64], pub[64], genre[48], genreEn[48], year[8]; int score; };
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
            strncpy(si.year, info.year, sizeof(si.year) - 1);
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

static int game_facts(DWORD titleId, GameFacts *out)
{
    int k;
    if (!s_searchIndexReady) return 0;
    for (k = 0; k < (int)s_searchIndex.size(); k++)
        if (s_searchIndex[k].titleId == titleId)
        {
            memcpy(out->genre, s_searchIndex[k].genre, sizeof(out->genre));
            memcpy(out->year, s_searchIndex[k].year, sizeof(out->year));
            out->score = s_searchIndex[k].score;
            return 1;
        }
    return 0;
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
    _snprintf(text, sizeof(text) - 1, n == 1 ? L("%d resultado") : L("%d resultados"), n);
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

// At start: the game launched last time, its session closed. The console tells how long it has been on: still on since
// the launch (the game left back to LAUNCH), the time from then to now, at most SESSION_MAX; turned off or restarted
// since (when the game ended is not known), at most SESSION_OFF_MAX. Less than a minute is not a session. Sessions kept
// longer than SESSION_MAX (counted before these limits) are cut to it.
#define SESSION_MAX (4 * 3600)
#define SESSION_OFF_MAX 3600
static void activity_startup(void)
{
    FILE *f = fopen(PENDING_FILE, "r");
    DWORD start = 0, tid = 0, now = GamesNow();
    if (f)
    {
        if (fscanf(f, "%lu %lx", &start, &tid) == 2 && now > start && now - start >= 60)
        {
            const DWORD upSecs = GetTickCount() / 1000, elapsed = now - start;
            const int restarted = elapsed > upSecs + 60;   // the console started after the game did
            DWORD secs = elapsed;
            if (restarted)
            {
                // it played at most until the console was turned off (before it started again)
                const DWORD before = now - upSecs > start ? now - upSecs - start : 0;
                secs = before < SESSION_OFF_MAX ? before : SESSION_OFF_MAX;
            }
            else if (secs > SESSION_MAX) secs = SESSION_MAX;
            H64_INFO("[activity] %08lX: %lu s counted (%lu s since its launch, the console %s)", tid, secs, elapsed, restarted ? "restarted" : "kept on");
            if (secs >= 60)
            {
                FILE *a = fopen(ACTIVITY_FILE, "a");
                if (a) { fprintf(a, "%lu\t%08lX\t%lu\n", start, tid, secs); fclose(a); }
            }
        }
        fclose(f);
        DeleteFileA(PENDING_FILE);
    }
    activity_load();
    {
        // the sessions kept before the limits: cut to them (once: then none is longer)
        int i, cut = 0;
        for (i = 0; i < (int)s_sessions.size(); i++)
            if (s_sessions[i].seconds > SESSION_MAX) { s_sessions[i].seconds = SESSION_MAX; cut++; }
        if (cut && (f = fopen(ACTIVITY_FILE, "w")) != NULL)
        {
            for (i = 0; i < (int)s_sessions.size(); i++) fprintf(f, "%lu\t%08lX\t%lu\n", s_sessions[i].start, s_sessions[i].titleId, s_sessions[i].seconds);
            fclose(f);
            H64_INFO("[activity] %d sessions cut to %d h", cut, SESSION_MAX / 3600);
        }
    }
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
    if (secs >= 3600) _snprintf(out, size - 1, L("%lu h %lu min"), secs / 3600, secs % 3600 / 60);
    else _snprintf(out, size - 1, L("%lu min"), secs / 60);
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
        _snprintf(vals[3], 31, streak == 1 ? L("%d d\xC3\xAD" "a") : L("%d d\xC3\xAD" "as"), streak);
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
        if (on->ok) _snprintf(text, sizeof(text) - 1, L("%s %d de %s  " UI_CH_MIDDOT "  %d en LAIKA Online"), L(days[st.wDayOfWeek % 7]), st.wDay, L(months[(st.wMonth + 11) % 12]), on->online);
        else _snprintf(text, sizeof(text) - 1, L("%s %d de %s"), L(days[st.wDayOfWeek % 7]), st.wDay, L(months[(st.wMonth + 11) % 12]));
        text[sizeof(text) - 1] = 0;
    }
    UiText(UI_REGULAR, 16, UI_WIDTH * 0.5f, 642, D3DCOLOR_ARGB(255, 140, 150, 170), text, UI_CENTER);
    UiText(UI_REGULAR, 12, UI_WIDTH - 40, 40, D3DCOLOR_ARGB(255, 90, 96, 112), "Cualquier bot\xC3\xB3n para volver", UI_RIGHT);
}

// ---- LAIKA Online notices: a room opened, a game started, a player connected (Ajustes > LAIKA Online) ----
struct Notice { char who[24], title[64], sub[96]; DWORD at; int join, avatar; };   // avatar -1: none (a game)
static std::vector<Notice> s_notices;
static void notice_sound(void);   // (below)
static DWORD s_noticeAt;          // when the one shown came up
static OnlineState s_seen;        // the last answer looked at (large: not on the stack)
static int s_seenOk;

static void notices_update(void)
{
    static OnlineState now;
    static DWORD lastAt;
    int i, k;
    {
        // Social's: a message, a friendship asked (whatever the LAIKA Online notices are set to: they are for this player)
        Notice n;
        memset(&n, 0, sizeof(n));
        while (SocialNews(n.who, sizeof(n.who), n.title, sizeof(n.title), n.sub, sizeof(n.sub), &n.avatar))
        {
            if (s_notices.size() < 8) s_notices.push_back(n);
            if (!s_noticeAt) { s_noticeAt = GetTickCount(); notice_sound(); }
            memset(&n, 0, sizeof(n));
        }
    }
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
                    _snprintf(n.title, sizeof(n.title) - 1, L("%s abri\xC3\xB3 una sala"), now.room[i].host);
                    _snprintf(n.sub, sizeof(n.sub) - 1, "%s  " UI_CH_MIDDOT "  %d/%d  " UI_CH_MIDDOT "  %s", now.room[i].game, now.room[i].players, now.room[i].size,
                              now.room[i].locked ? L("Con clave") : L("Abierta"));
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
                    _snprintf(n.title, sizeof(n.title) - 1, L("%s se conect\xC3\xB3"), now.user[i].name);
                    _snprintf(n.sub, sizeof(n.sub) - 1, "%s", now.user[i].status[0] ? now.user[i].status : L("En el lobby de LAIKA 64"));
                    s_notices.push_back(n);
                }
            }
        if (!s_notices.empty() && !s_noticeAt) { s_noticeAt = GetTickCount(); notice_sound(); }
    }
    s_seen = now;
    s_seenOk = 1;
}

// The notice shown (4 s each, the next after it); its join (the right stick's button) when it has one.
static void notice_sound(void)
{
    if (TvState() != TV_PLAYING && !RadioPlaying()) xb_audio_ui_sound(XB_SFX_NOTIFY);   // (quiet over a video or the radio)
}

static const Notice *notice_current(void)
{
    if (s_notices.empty()) return NULL;
    if (GetTickCount() - s_noticeAt > 4000)
    {
        s_notices.erase(s_notices.begin());
        s_noticeAt = s_notices.empty() ? 0 : GetTickCount();
        if (s_noticeAt) notice_sound();
        return s_notices.empty() ? NULL : &s_notices[0];
    }
    return &s_notices[0];
}

static void draw_notice(void)
{
    // a pill under the clock, as wide as what it says: the face (a green dot: connected), the title, the status dimmer,
    // RS when one can join
    const Notice *n = notice_current();
    const float age = n ? (GetTickCount() - s_noticeAt) / 1000.0f : 0, in = age < 0.25f ? age / 0.25f : age > 3.6f ? (4.0f - age) / 0.4f : 1.0f;
    const float h = 40, y = 70 - (1.0f - in) * 10;
    char title[96], sub[96];
    float tw, sw, w, x;
    if (!n || in <= 0) return;
    UiTextFit(UI_BOLD, 13, 340, n->title, title, sizeof(title));
    UiTextFit(UI_REGULAR, 11, 220, n->sub, sub, sizeof(sub));
    tw = UiTextWidth(UI_BOLD, 13, title);
    sw = sub[0] ? UiTextWidth(UI_REGULAR, 11, sub) + 16 : 0;
    w = 14 + 28 + 10 + tw + sw + (n->join ? 46 : 0) + 16;
    x = UI_WIDTH - 48 - w;
    UiShadow(x, y, w, h, 20, 14, D3DCOLOR_ARGB((int)(120 * in), 0, 0, 0));
    UiRoundRect(x, y, w, h, 20, D3DCOLOR_ARGB((int)(235 * in), 22, 24, 34), D3DCOLOR_ARGB((int)(235 * in), 22, 24, 34));
    LLAvatar(x + 28, y + 20, 14, n->avatar, n->who);
    UiCircle(x + 39, y + 31, 4, D3DCOLOR_ARGB((int)(255 * in), 80, 210, 120));
    UiText(UI_BOLD, 13, x + 52, y + 20, UiAlpha(COL_TEXT, in), title, UI_LEFT);
    if (sub[0]) UiText(UI_REGULAR, 11, x + 52 + tw + 16, y + 20, UiAlpha(COL_DIM, in), sub, UI_LEFT);
    if (n->join)
    {
        const float jx = x + w - 16 - 34;
        UiRoundRect(jx, y + 9, 34, 22, 11, D3DCOLOR_ARGB((int)(230 * in), 40, 60, 110), D3DCOLOR_ARGB((int)(230 * in), 40, 60, 110));
        UiText(UI_BOLD, 10, jx + 17, y + 20, UiAlpha(COL_TEXT, in), "RS", UI_CENTER);
    }
}

// The system's notes (Toast) as LAIKA Online's notices: the same pill at the top right, an "i" in the accent in the
// avatar's place; under the notice when one shows.
static void draw_toast(float age, float life)
{
    const float in = age < 0.25f ? age / 0.25f : age > life - 0.4f ? (life - age) / 0.4f : 1.0f;
    const float h = 40, y = (notice_current() ? 70 + h + 8 : 70) - (1.0f - in) * 10;
    char text[128];
    float tw, w, x;
    if (in <= 0) return;
    UiTextFit(UI_BOLD, 13, 560, s_toast, text, sizeof(text));
    tw = UiTextWidth(UI_BOLD, 13, text);
    w = 14 + 28 + 10 + tw + 16;
    x = UI_WIDTH - 48 - w;
    UiShadow(x, y, w, h, 20, 14, D3DCOLOR_ARGB((int)(120 * in), 0, 0, 0));
    UiRoundRect(x, y, w, h, 20, D3DCOLOR_ARGB((int)(235 * in), 22, 24, 34), D3DCOLOR_ARGB((int)(235 * in), 22, 24, 34));
    UiCircle(x + 28, y + 20, 13, UiAlpha(AccentColor(255), in));
    UiSetScale(x + 28, y + 20, 0.8f);
    LLIcon(UI_ICON_INFO, x + 28, y + 20, UiAlpha(COL_TEXT, in));
    UiSetScale(0, 0, 1.0f);
    UiText(UI_BOLD, 13, x + 52, y + 20, UiAlpha(COL_TEXT, in), text, UI_LEFT);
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
                      g_settings.tempUnit ? L("F") : L("C"), WeatherText(wc[0].code));
        else _snprintf(out, size - 1, "A\xC3\xB1" "ade tu ciudad");
        break;
    }
    case MENU_SEARCH: _snprintf(out, size - 1, "Nombre, g\xC3\xA9nero, Title ID"); break;
    case MENU_FILES: _snprintf(out, size - 1, "%s", FtpAddress()[0] ? L("Explorador y FTP") : L("Explorador")); break;
    case MENU_ONLINE:
        if (on->ok) _snprintf(out, size - 1, L("%d en l\xC3\xAD" "nea  " UI_CH_MIDDOT "  %d salas"), on->online, on->roomCount);
        else _snprintf(out, size - 1, "Jugadores y salas");
        break;
    case MENU_ACTIVITY: _snprintf(out, size - 1, "Tiempo jugado"); break;
    case MENU_SCAN:
        LibGetStatus(&st);
        _snprintf(out, size - 1, "%s", st.phase == LIB_SCRAPING ? L("Scrapeando ahora") : st.phase == LIB_SCANNING ? L("Escaneando ahora") : L("Rutas y portadas"));
        break;
    case MENU_UPDATES:
    {
        int n = menu_new_tus();
        if (n > 0) _snprintf(out, size - 1, L("%d TU nuevos"), n);
        else _snprintf(out, size - 1, "Title Updates (XboxUnity)");
        break;
    }
    case MENU_HIDDEN: _snprintf(out, size - 1, L("%d ocultos  " UI_CH_MIDDOT "  %s"), hidden_count(), g_settings.showHidden ? L("se muestran") : L("no se muestran")); break;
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
    manual_lib();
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
        if (b & XINPUT_GAMEPAD_DPAD_DOWN) s_scanPopSel = (s_scanPopSel + 1) % 5;
        if (b & XINPUT_GAMEPAD_DPAD_UP) s_scanPopSel = (s_scanPopSel + 4) % 5;
        if (b & XINPUT_GAMEPAD_B) { s_scanPop = 0; return 0; }
        if (s_scanPopSel == 0 && (b & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_DPAD_RIGHT)))
        {
            sp.content = !sp.content;
            GamesSavePaths(s_paths);
        }
        else if (s_scanPopSel == 1 && (b & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_DPAD_RIGHT)))
        {
            // its section: the games already found there move at once (no scan)
            sp.section = sec_step(sp.section, (b & XINPUT_GAMEPAD_DPAD_LEFT) ? -1 : 1);
            GamesSavePaths(s_paths);
            games_resection();
        }
        else if (s_scanPopSel == 2 && !sp.content && (b & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_DPAD_RIGHT)))
        {
            sp.depth += b & XINPUT_GAMEPAD_DPAD_LEFT ? -1 : 1;
            if (sp.depth < 0) sp.depth = 5;
            if (sp.depth > 5) sp.depth = 0;
            GamesSavePaths(s_paths);
        }
        else if (s_scanPopSel == 3 && (b & XINPUT_GAMEPAD_A))
        {
            paths_changed();
            s_scanPop = 0;
            Toast("Escaneando" UI_CH_ELLIPSIS);
        }
        else if (s_scanPopSel == 4 && (b & XINPUT_GAMEPAD_A))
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
        manual_lib();
        LibRequestScan(s_paths, s_games);
        Toast("Escaneando todo" UI_CH_ELLIPSIS);
    }
    if (b & XINPUT_GAMEPAD_RIGHT_SHOULDER)
    {
        int i;
        for (i = 0; i < (int)s_games.size(); i++) s_games[i].scraped = SCRAPE_NONE;
        manual_lib();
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
            _snprintf(text, sizeof(text) - 1, L("%d GOD / Arcade detectados"), s_pickCounts[i]);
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
        UiTextFit(i == s_scanSel ? UI_BOLD : UI_REGULAR, 15, 320, s_paths[i].path, text, sizeof(text));
        UiText(i == s_scanSel ? UI_BOLD : UI_REGULAR, 15, 70, y + 22, COL_TEXT, text, UI_LEFT);
        if (s_paths[i].content) strcpy(text, "GOD / Arcade");
        else _snprintf(text, sizeof(text) - 1, L("Carpetas  " UI_CH_MIDDOT "  %d niveles"), s_paths[i].depth);
        text[sizeof(text) - 1] = 0;
        UiText(UI_REGULAR, 13, 404, y + 22, COL_DIM, text, UI_LEFT);
        sec_chip(700, y + 22, s_paths[i].section);
        _snprintf(text, sizeof(text) - 1, "%d", path_games(s_paths[i]));
        text[sizeof(text) - 1] = 0;
        UiText(UI_BOLD, 15, 732, y + 22, COL_TEXT, text, UI_RIGHT);
    }
    UiText(UI_REGULAR, 13, 48, 600, COL_DIM, "Los juegos GOD se detectan en cualquier carpeta que tenga 00007000 o 000D0000, no solo en Content.", UI_LEFT);

    if (s_scanPop && s_scanSel < (int)s_paths.size())
    {
        static const char *const rows[5] = { "Tipo", "Secci\xC3\xB3n", "Niveles de subcarpetas", "Escanear ahora", "Quitar esta ruta" };
        const ScanPath &sp = s_paths[s_scanSel];
        UiPanel(790, 150, 442, 270, 16);
        UiRoundRing(790, 150, 442, 270, UiPanelRadius(16), 1, AccentColor(140));
        UiTextFit(UI_BOLD, 16, 400, sp.path, text, sizeof(text));
        UiText(UI_BOLD, 16, 812, 176, COL_TEXT, text, UI_LEFT);
        for (i = 0; i < 5; i++)
        {
            float ry = 196 + i * 44.0f;
            if (i == s_scanPopSel) DrawSelectRow(802, ry, 418, 40);
            UiText(i == s_scanPopSel ? UI_BOLD : UI_REGULAR, 15, 826, ry + 20, i == 4 ? D3DCOLOR_ARGB(255, 240, 120, 110) : COL_TEXT, rows[i], UI_LEFT);
            if (i == 0) UiText(UI_BOLD, 14, 1204, ry + 20, COL_TEXT, sp.content ? "GOD / Arcade" : "Carpetas", UI_RIGHT);
            if (i == 1)
            {
                const float w = sec_chip(1190, ry + 20, sp.section);
                if (i == s_scanPopSel) { sec_chevron(1204, ry + 20, 1); sec_chevron(1190 - w - 12, ry + 20, 0); }
            }
            if (i == 2)
            {
                if (sp.content) strcpy(text, "-");
                else _snprintf(text, sizeof(text) - 1, "%d", sp.depth);
                text[sizeof(text) - 1] = 0;
                UiText(UI_BOLD, 14, 1204, ry + 20, sp.content ? COL_DIM : COL_TEXT, text, UI_RIGHT);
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
    if (st.phase == LIB_SCANNING) _snprintf(text, sizeof(text) - 1, L("Escaneando" UI_CH_ELLIPSIS " %ld carpetas"), st.folders);
    else if (st.phase == LIB_SCRAPING) _snprintf(text, sizeof(text) - 1, L("Scrapeando" UI_CH_ELLIPSIS " %d / %d"), st.done, st.total);
    else if (st.total) _snprintf(text, sizeof(text) - 1, L("Listo: %d portadas, %d sin portada"), st.found, st.missing);
    else _snprintf(text, sizeof(text) - 1, L("%d juegos en la biblioteca"), (int)s_games.size());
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
    _snprintf(text, sizeof(text) - 1, L("Encontradas %d  " UI_CH_MIDDOT "  sin portada %d"), st.found, st.missing);
    text[sizeof(text) - 1] = 0;
    UiText(UI_REGULAR, 13, 808, y + 140, COL_DIM, text, UI_LEFT);
    DrawFooter(s_scanPop ? "A:Cambiar|B:Cerrar" : "A:Editar|X:A\xC3\xB1" "adir ruta|Y:Escanear todo|RB:Portadas de nuevo|B:Volver", NULL);
}

// The screens.
enum { SCR_LIBRARY = 0, SCR_DETAILS, SCR_MENU, SCR_SCAN, SCR_FILES, SCR_ONLINE, SCR_SEARCH, SCR_ACTIVITY, SCR_TU, SCR_TUALL, SCR_CONTENT, SCR_WEATHER, SCR_HOME,
       SCR_SYSTEM, SCR_RADIO, SCR_TV, SCR_HUB, SCR_CHAT };
static Settings s_settingsBefore;   // the settings as Ajustes opened (settings_done compares)

// ---- RS: the music, as LAIKA 64 - up and down its volume (kept when let go), left and right the next track or the
// one before (its name shown a moment) ----
static float s_musicVolAt = -10.0f, s_musicNowAt = -100.0f;
static int s_volMedia;   // the card shows TV's and Radio's volume (changed there), not the music's
#define VOLBAR_SHOW 3.0f    // seconds shown after the last change
#define VOLBAR_SLIDE 0.3f   // sliding in and out

// TV and Radio: their volume's card (LB/RB there, the stick)
void MediaVolumeShown(void)
{
    const float shown = UiTime() - s_musicVolAt;
    s_volMedia = 1;
    s_musicVolAt = shown >= 0 && shown < VOLBAR_SHOW + VOLBAR_SLIDE ? UiTime() - VOLBAR_SLIDE : UiTime();
    s_musicNowAt = -100.0f;
}

// `media`: TV or Radio open - the stick's up and down are their volume, its sides change no track.
static void music_stick(int media)
{
    static DWORD stepAt;
    static int changed, side;
    XINPUT_STATE ps;
    int ry = 0, rx = 0, now;
    if (XInputGetState(0, &ps) == ERROR_SUCCESS) { ry = ps.Gamepad.sThumbRY; rx = ps.Gamepad.sThumbRX; }
    now = (rx > 20000 || rx < -20000) && abs(rx) > abs(ry) ? (rx > 0 ? 1 : -1) : 0;
    if (now && now != side && !media && !xb_audio_music_skip(now))
    {
        s_musicNowAt = UiTime();
        s_musicVolAt = -100.0f;   // (the volume's card gives way)
        xb_audio_ui_sound(now > 0 ? XB_SFX_VALUE_UP : XB_SFX_VALUE_DOWN);
    }
    side = now;
    if ((ry > 20000 || ry < -20000) && abs(ry) > abs(rx))
    {
        const DWORD t = GetTickCount();
        if (t - stepAt >= 70)
        {
            float shown = UiTime() - s_musicVolAt;
            int *vol = media ? &g_settings.mediaVolume : &g_settings.musicVolume;
            *vol += ry > 0 ? 2 : -2;
            if (*vol < 0) *vol = 0;
            if (*vol > 100) *vol = 100;
            if (media) xb_audio_set_preview_volume(*vol);
            else xb_audio_set_music_volume(*vol);
            s_volMedia = media;
            // the card comes in, or - already in - stays put
            s_musicVolAt = shown >= 0 && shown < VOLBAR_SHOW + VOLBAR_SLIDE ? UiTime() - VOLBAR_SLIDE : UiTime();
            s_musicNowAt = -100.0f;
            stepAt = t;
            changed = 1;
        }
    }
    else if (changed)
    {
        changed = 0;
        SettingsSave(&g_settings);
    }
}

// The volume's card, or the track's name, sliding down from the top.
static void music_bars(void)
{
    const float tv = UiTime() - s_musicVolAt, tn = UiTime() - s_musicNowAt, h = 46;
    float a, y, w;
    if (tv >= 0 && tv <= VOLBAR_SHOW + VOLBAR_SLIDE)
    {
        char num[16];
        w = 300;
        a = tv < VOLBAR_SLIDE ? tv / VOLBAR_SLIDE : tv > VOLBAR_SHOW ? 1.0f - (tv - VOLBAR_SHOW) / VOLBAR_SLIDE : 1.0f;
        a = a * a * (3.0f - 2.0f * a);
        y = -h + (24 + h) * a;
        UiShadow((UI_WIDTH - w) * 0.5f, y + 6, w, h, 14, 24, D3DCOLOR_ARGB((int)(120 * a), 0, 0, 0));
        UiRoundRect((UI_WIDTH - w) * 0.5f, y, w, h, 14, D3DCOLOR_ARGB((int)(230 * a), 33, 35, 46), D3DCOLOR_ARGB((int)(230 * a), 27, 29, 38));
        LLIcon(s_volMedia ? UI_ICON_SOUND : UI_ICON_MUSIC, (UI_WIDTH - w) * 0.5f + 28, y + h * 0.5f, UiAlpha(COL_TEXT, a));
        {
            const float bx = (UI_WIDTH - w) * 0.5f + 54, bw = w - 54 - 70, by = y + h * 0.5f - 4;
            UiRoundRect(bx, by, bw, 8, 4, D3DCOLOR_ARGB((int)(50 * a), 255, 255, 255), D3DCOLOR_ARGB((int)(35 * a), 255, 255, 255));
            UiRoundRect(bx, by, bw * (s_volMedia ? g_settings.mediaVolume : g_settings.musicVolume) / 100.0f, 8, 4, AccentColor((int)(255 * a)), AccentColor((int)(255 * a)));
        }
        sprintf(num, "%d%%", s_volMedia ? g_settings.mediaVolume : g_settings.musicVolume);
        UiText(UI_BOLD, 19, (UI_WIDTH + w) * 0.5f - 18, y + h * 0.5f, UiAlpha(COL_TEXT, a), num, UI_RIGHT);
    }
    else if (tn >= 0 && tn <= 3.0f + 0.25f)
    {
        char fit[96];
        UiTextFit(UI_BOLD, 18, 560, xb_audio_music_now(), fit, sizeof(fit));
        w = 90 + UiTextWidth(UI_REGULAR, 15, "Sonando") + UiTextWidth(UI_BOLD, 18, fit);
        a = tn < 0.25f ? tn / 0.25f : tn > 3.0f ? 1.0f - (tn - 3.0f) / 0.25f : 1.0f;
        a = a * a * (3.0f - 2.0f * a);
        y = -h + (24 + h) * a;
        UiShadow((UI_WIDTH - w) * 0.5f, y + 6, w, h, 14, 24, D3DCOLOR_ARGB((int)(120 * a), 0, 0, 0));
        UiRoundRect((UI_WIDTH - w) * 0.5f, y, w, h, 14, D3DCOLOR_ARGB((int)(230 * a), 33, 35, 46), D3DCOLOR_ARGB((int)(230 * a), 27, 29, 38));
        LLIcon(UI_ICON_MUSIC, (UI_WIDTH - w) * 0.5f + 28, y + h * 0.5f, AccentColor((int)(255 * a)));
        UiText(UI_REGULAR, 15, (UI_WIDTH - w) * 0.5f + 54, y + h * 0.5f, UiAlpha(COL_DIM, a), "Sonando", UI_LEFT);
        UiText(UI_BOLD, 18, (UI_WIDTH - w) * 0.5f + 64 + UiTextWidth(UI_REGULAR, 15, "Sonando"), y + h * 0.5f, UiAlpha(COL_TEXT, a), fit, UI_LEFT);
    }
}

// ---- START's small menu (over the library, the details): Ajustes (the squares), LAIKA Launch again, the console again ----
// ---- START: configuraciones rápidas (the approved design B): the time and the console at a glance; four switches as
// tiles; three bars; four choices; the actions in two rows (Ajustes and Archivos among them) ----
enum { QUICK_SETTINGS = 0, QUICK_RELAUNCH, QUICK_REBOOT, QUICK_POWEROFF, QUICK_DASH, QUICK_COUNT };
enum { QK_MUSIC = 0, QK_DND, QK_UI, QK_FILES, QK_SETTINGS, QK_POWERMENU, QK_COUNT };   // (the FTP: a line at the foot)
#define QK_ACTIONS QK_FILES   // the rows after the line: they open something
// "Apagar o reiniciar…": its short list
enum { QP_OFF = 0, QP_REBOOT, QP_RELAUNCH, QP_COUNT };
static int s_quickOpen, s_quickSel, s_quickPower, s_quickPowerSel;
static float s_quickAt;
static const char *const s_quickNames[QK_COUNT] = { "M\xC3\xBAsica", "No molestar", "Interfaz", "Archivos", "Ajustes", "Apagar o reiniciar" UI_CH_ELLIPSIS };
static const unsigned char s_quickIcons[QK_COUNT] = { UI_ICON_MUSIC, UI_ICON_CHAT, UI_ICON_LAYOUT, UI_ICON_SAVE, UI_ICON_GEAR, UI_ICON_POWER };

// "Interfaz" (the approved design B1: in the panel's place, B back): the background, the games' background, and the
// home's sections to show (one always stays). The settings are Ajustes' own (SettingsRow*).
enum { QU_FX = 0, QU_WALL, QU_SPEED, QU_GAMEBG, QU_NOART, QU_DIM, QU_START, QU_LOCK, QU_HINTS, QU_HIDE0, QU_COUNT = QU_HIDE0 + 8 };   // (8: DOCK_COUNT)
static int s_quickUi, s_quickUiSel;
static float s_quickUiScroll;
static const char *const s_quickUiNames[QU_HIDE0] = { "Fondo animado", "Fondo de pantalla", "Velocidad del fondo", "Fondo de cada juego",
                                                      "Si no tiene fanart", "Oscurecer el fondo", "Abrir al arrancar", "Bloquear vistas",
                                                      "Botones en el inicio" };
static const unsigned char s_quickUiIcons[QU_HIDE0] = { UI_ICON_GRAPHICS, UI_ICON_SCREEN, UI_ICON_SLIDERS, UI_ICON_TEXTURE, UI_ICON_PALETTE,
                                                        UI_ICON_EYE, UI_ICON_PLAY, UI_ICON_LAYOUT, UI_ICON_CONTROLS };
// "Abrir al arrancar": the home, or a library tab (Settings.startTab: TAB_* - TAB_360 .. TAB_EMU are 1 .. 5)
static const char *const s_startNames[6] = { "Inicio", "Xbox 360", "Arcade", "Xbox Cl\xC3\xA1sico", "V\xC3\xAD" "deo y apps", "Emuladores" };
static int tab_shown(int tab);
// (the home's sections, defined further down)
static const char *dock_name(int d);
static int dock_shown(int d);
static void dock_icon(int i, float cx, float cy, float k, int sel, int white);
static const char *const s_quickPowerNames[QP_COUNT] = { "Apagar consola", "Reiniciar consola", "Reiniciar LAIKA Launch" };
static const unsigned char s_quickPowerIcons[QP_COUNT] = { UI_ICON_POWER, UI_ICON_RESET, UI_ICON_RESET };

static void quick_open(void)
{
    s_quickOpen = 1;
    s_quickPower = 0;
    s_quickUi = 0;
    s_quickSel = QK_MUSIC;
    s_quickAt = UiTime();
}

// Leaving LAUNCH tidily (the library and the settings saved, the fans given back, the pictures freed) before it
// is started again or the console restarts.
// Before a backup: the library and settings as they are now on disk.
static void backup_flush(void)
{
    GamesSave(s_games);
    SettingsSave(&g_settings);
}

static void leave_tidy(IDirect3DDevice9 *dev)
{
    GamesSave(s_games);
    SettingsSave(&g_settings);
    fans_on_exit();
    xb_audio_music_stop();
    UiImageFlush(dev);
}

static void quick_leave(IDirect3DDevice9 *dev, int what);

// The hidden games shown or not (START > Juegos ocultos).
static void hidden_toggle(void)
{
    g_settings.showHidden = !g_settings.showHidden;
    SettingsSave(&g_settings);
    remember_selection();
    build_view();
    Toast(g_settings.showHidden ? "Juegos ocultos visibles" : "Juegos ocultos sin mostrar");
}

// Showing them asks the PIN first (parental control).
static void hidden_ask(void)
{
    if (!g_settings.showHidden && ParentalNeeds(PA_HIDDEN, NULL)) PinOpen(PA_HIDDEN, NULL, 0);
    else hidden_toggle();
}

static int quick_dnd(void) { return !g_settings.noticeRooms && !g_settings.noticeGames && !g_settings.noticePlayers; }

// <- / -> on a row (also A on a choice: the next one).
static void quick_change(int dir)
{
    Settings *s = &g_settings;
    switch (s_quickSel)
    {
    case QK_MUSIC: if (xb_audio_music_skip(dir) != 0) Toast("No hay m\xC3\xBAsica sonando"); return;
    case QK_DND:
    {
        const int on = quick_dnd();
        s->noticeRooms = s->noticeGames = s->noticePlayers = on;
        return;
    }
    }
}

// Interfaz, "Fondo de pantalla": none (the animated background), then each picture of the wallpapers folder.
static void quick_wall(int dir)
{
    Settings *s = &g_settings;
    const int n = UiWallpaperCount();
    int at;
    if (!n) { Toast("No hay im\xC3\xA1genes en la carpeta wallpapers"); return; }
    at = s->wallOn ? UiWallpaperFind(s->wallFile) : -1;
    if (s->wallOn && at < 0) at = 0;
    at += dir;
    if (at < -1) at = n - 1;
    if (at >= n) at = -1;
    if (at < 0) s->wallOn = 0;
    else
    {
        s->wallOn = 1;
        strncpy(s->wallFile, UiWallpaperName(at), sizeof(s->wallFile) - 1);
        s->wallFile[sizeof(s->wallFile) - 1] = 0;
    }
    SettingsApply(s);
}

// Interfaz: a row changed (left / right; A on a switch).
static void quick_ui_change(int dir)
{
    const int r = s_quickUiSel;
    switch (r)
    {
    case QU_FX: SettingsRowChange(ROW_FX, dir); return;
    case QU_WALL: quick_wall(dir); return;
    case QU_SPEED: SettingsRowChange(ROW_FXSPEED, dir); return;
    case QU_GAMEBG: SettingsRowChange(ROW_GAMEBG, dir); s_bgDirty = 1; return;
    case QU_NOART:
        SettingsRowChange(ROW_BGFALLBACK, dir);
        s_bgDirty = 1;
        s_art.none = s_art.titleId = 0;   // Mosaico's card asked again
        return;
    case QU_DIM: SettingsRowChange(ROW_BGDIM, dir); return;
    case QU_START:
    {
        // the next one of the home and the shown sections' lists
        int k, t = g_settings.startTab;
        for (k = 0; k < 6; k++)
        {
            t = (t + (dir > 0 ? 1 : 5)) % 6;
            if (!t || tab_shown(t)) break;
        }
        g_settings.startTab = t;
        SettingsApply(&g_settings);
        return;
    }
    case QU_LOCK: g_settings.viewLock = !g_settings.viewLock; SettingsApply(&g_settings); return;
    case QU_HINTS: g_settings.homeHints = !g_settings.homeHints; SettingsApply(&g_settings); return;
    }
    if (r >= QU_HIDE0 && r < QU_COUNT)
    {
        // a section shown or hidden; the last one shown stays
        const int d = r - QU_HIDE0;
        int k, shown = 0;
        for (k = 0; k < 8; k++) shown += dock_shown(k);
        if (dock_shown(d) && shown <= 1) { Toast("Una secci\xC3\xB3n tiene que quedar visible"); return; }
        g_settings.homeHide ^= 1 << d;
        SettingsApply(&g_settings);
    }
}

// Interfaz's buttons (s_quickUi): B back to the panel, START closes it all.
static void quick_ui_input(WORD b)
{
    if (b & XINPUT_GAMEPAD_B) { s_quickUi = 0; SettingsSave(&g_settings); return; }
    if (b & XINPUT_GAMEPAD_START) { s_quickUi = s_quickOpen = 0; SettingsSave(&g_settings); return; }
    if (b & XINPUT_GAMEPAD_DPAD_DOWN) s_quickUiSel = (s_quickUiSel + 1) % QU_COUNT;
    if (b & XINPUT_GAMEPAD_DPAD_UP) s_quickUiSel = (s_quickUiSel + QU_COUNT - 1) % QU_COUNT;
    if (b & (XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_DPAD_RIGHT)) quick_ui_change((b & XINPUT_GAMEPAD_DPAD_RIGHT) ? 1 : -1);
    else if (b & XINPUT_GAMEPAD_A) quick_ui_change(1);
}

// 1: Ajustes chosen, 2: Archivos (they leave the screen); the others are done here.
static int quick_input(IDirect3DDevice9 *dev, WORD b)
{
    if (s_quickUi) { quick_ui_input(b); return 0; }
    if (s_quickPower)
    {
        // the power list: B back to the panel
        if (b & XINPUT_GAMEPAD_B) { s_quickPower = 0; return 0; }
        if (b & XINPUT_GAMEPAD_START) { s_quickPower = s_quickOpen = 0; SettingsSave(&g_settings); return 0; }
        if (b & XINPUT_GAMEPAD_DPAD_DOWN) s_quickPowerSel = (s_quickPowerSel + 1) % QP_COUNT;
        if (b & XINPUT_GAMEPAD_DPAD_UP) s_quickPowerSel = (s_quickPowerSel + QP_COUNT - 1) % QP_COUNT;
        if (b & XINPUT_GAMEPAD_A)
        {
            {
                const int what = s_quickPowerSel == QP_OFF ? QUICK_POWEROFF : s_quickPowerSel == QP_REBOOT ? QUICK_REBOOT : QUICK_RELAUNCH;
                s_quickPower = s_quickOpen = 0;
                SettingsSave(&g_settings);
                if (ParentalNeeds(PA_EXIT, NULL)) PinOpen(PA_EXIT, NULL, what);
                else quick_leave(dev, what);
            }
        }
        return 0;
    }
    if (b & (XINPUT_GAMEPAD_B | XINPUT_GAMEPAD_START)) { s_quickOpen = 0; SettingsSave(&g_settings); return 0; }
    if (b & XINPUT_GAMEPAD_DPAD_DOWN) s_quickSel = (s_quickSel + 1) % QK_COUNT;
    if (b & XINPUT_GAMEPAD_DPAD_UP) s_quickSel = (s_quickSel + QK_COUNT - 1) % QK_COUNT;
    if (s_quickSel == QK_MUSIC)
    {
        // the music's card: A on or off, left / right another track, LB / RB the volume, X the order
        if (b & (XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_RIGHT_SHOULDER)) SettingsRowChange(ROW_MUSICVOL, (b & XINPUT_GAMEPAD_RIGHT_SHOULDER) ? 1 : -1);
        if (b & XINPUT_GAMEPAD_X) SettingsRowChange(ROW_MUSICORDER, 1);
        if (b & XINPUT_GAMEPAD_A) SettingsRowChange(ROW_MUSIC, 1);
    }
    if (s_quickSel == QK_UI && (b & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_DPAD_RIGHT))) { s_quickUi = 1; s_quickUiSel = 0; s_quickUiScroll = 0; return 0; }
    if (s_quickSel < QK_ACTIONS && s_quickSel != QK_UI && (b & (XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_DPAD_RIGHT))) quick_change((b & XINPUT_GAMEPAD_DPAD_RIGHT) ? 1 : -1);
    if (!(b & XINPUT_GAMEPAD_A) || s_quickSel == QK_MUSIC) return 0;
    switch (s_quickSel)
    {
    case QK_SETTINGS: s_quickOpen = 0; SettingsSave(&g_settings); return 1;
    case QK_FILES: s_quickOpen = 0; SettingsSave(&g_settings); return 2;
    case QK_POWERMENU: s_quickPower = 1; s_quickPowerSel = 0; return 0;
    }
    quick_change(1);
    return 0;
}

// Restarting LAUNCH or the console (QUICK_*).
static void quick_leave(IDirect3DDevice9 *dev, int what)
{
    switch (what)
    {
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
    case QUICK_POWEROFF:
        H64_INFO("[main] console off");
        leave_tidy(dev);
        HalReturnToFirmware(5);   // HalPowerDownRoutine
        break;
    case QUICK_DASH:
        H64_INFO("[main] to the Xbox dashboard");
        leave_tidy(dev);
        XLaunchNewImage(XLAUNCH_KEYWORD_DASH, 0);
        Toast("No se pudo abrir el dashboard");
        SettingsApply(&g_settings);
        break;
    }
}

// ---- Drawing the quick settings: LAIKA 64's panel, its selection's look ----
static float qk_pulse(void) { return 0.25f + 0.75f * (0.5f + 0.5f * sinf(UiTime() * 4.0f)); }
static D3DCOLOR qk_hi(float a) { return (AccentColor(255) & 0x00FFFFFF) | ((D3DCOLOR)(int)(a < 0 ? 0 : a > 255 ? 255 : a) << 24); }
static D3DCOLOR qk_lo(float a)
{
    const D3DCOLOR c = AccentColor(255);
    return D3DCOLOR_ARGB((int)(a < 0 ? 0 : a > 255 ? 255 : a), ((c >> 16) & 255) * 3 / 4, ((c >> 8) & 255) * 5 / 6, (c & 255) * 15 / 16);
}
static void qk_glow(float x, float y, float w, float h, float r, float a)
{
    UiShadow(x - 2, y - 2, w + 4, h + 4, r + 2, 34, qk_lo(150 * a));
    UiShadow(x, y, w, h, r, 14, qk_lo(150 * a));
}
// the chosen one: a lit ring round it (and its glow)
static void qk_ring(float x, float y, float w, float h, float r)
{
    const float a = qk_pulse();
    qk_glow(x - 3, y - 3, w + 6, h + 6, r + 2, a);
    UiRoundRing(x - 3, y - 3, w + 6, h + 6, r + 2, 2.5f, D3DCOLOR_ARGB(255, 255, 255, 255));
}
static void qk_tri(float cx, float cy, float s, int right, D3DCOLOR c)
{
    if (right) UiStrip(cx - s * 0.4f, cy - s * 0.5f, cy + s * 0.5f, cx + s * 0.5f, cy, cy, c, c);
    else UiStrip(cx - s * 0.5f, cy, cy, cx + s * 0.4f, cy - s * 0.5f, cy + s * 0.5f, c, c);
}

// The design M2: the time and the temperatures; the music in one card (the track, its order, on or off, the volume);
// a short list under it, then Ajustes, Archivos and the power list.
static void quick_switch(float right, float cy, int on, int sel)
{
    const float w = 46, h = 24, x = right - w, r = h * 0.5f;
    if (on) UiRoundRect(x, cy - r, w, h, r, qk_hi(255), qk_lo(255));
    else UiRoundRect(x, cy - r, w, h, r, D3DCOLOR_ARGB(40, 255, 255, 255), D3DCOLOR_ARGB(25, 255, 255, 255));
    UiRoundRing(x, cy - r, w, h, r, 1.5f, on ? qk_hi(255) : D3DCOLOR_ARGB(sel ? 230 : 150, 255, 255, 255));
    UiCircle(on ? x + w - r : x + r, cy, r - 4, D3DCOLOR_ARGB(255, 255, 255, 255));
}

// Interfaz (s_quickUi) in the panel's place: its title and B, then its rows under three headings, scrolled to the
// chosen one when they do not all fit.
static void quick_ui_draw(float x, float y, float w)
{
    const float rowH = 46, headH = 30, top = y + 66, X = x + 10, Wd = w - 20, maxH = 560;
    const D3DCOLOR dim = D3DCOLOR_ARGB(255, 112, 116, 132);
    static const char *const heads[3] = { "FONDO", "FONDO DE LOS JUEGOS", "INICIO Y SECCIONES" };
    float rowY[QU_COUNT], contentH = 0, h, view, want, yy;
    char v[96], fit[96];
    int i, sw;
    for (i = 0; i < QU_COUNT; i++)
    {
        if (i == 0 || i == QU_GAMEBG || i == QU_START) contentH += headH;
        rowY[i] = contentH;
        contentH += rowH;
    }
    h = 66 + contentH + 12;
    if (h > maxH) h = maxH;
    view = h - 66 - 12;
    // the chosen row kept in view (its heading too at the top)
    want = s_quickUiScroll;
    if (rowY[s_quickUiSel] - headH < want) want = rowY[s_quickUiSel] - headH;
    if (rowY[s_quickUiSel] + rowH > want + view) want = rowY[s_quickUiSel] + rowH - view;
    if (want < 0) want = 0;
    if (want > contentH - view) want = contentH - view > 0 ? contentH - view : 0;
    s_quickUiScroll += (want - s_quickUiScroll) * 0.3f;
    UiPanel(x, y, w, h, 20);
    qk_tri(x + 30, y + 32, 12, 0, COL_TEXT);
    UiText(UI_BOLD, 24, x + 46, y + 32, COL_TEXT, "Interfaz", UI_LEFT);
    UiText(UI_REGULAR, 13, x + w - 24, y + 32, COL_DIM, "B: volver", UI_RIGHT);
    UiRect(x + 18, y + 58, w - 36, 1, D3DCOLOR_ARGB(26, 255, 255, 255));
    UiClip(x, top, w, view);
    for (i = 0; i < QU_COUNT; i++)
    {
        const int sel = i == s_quickUiSel;
        const float ry = top + rowY[i] - s_quickUiScroll, cy = ry + rowH * 0.5f, r = X + Wd - 14;
        const char *name = i < QU_HIDE0 ? s_quickUiNames[i] : dock_name(i - QU_HIDE0), *sub = NULL;
        float level;
        if (i == 0 || i == QU_GAMEBG || i == QU_START)
        {
            const int k = i == 0 ? 0 : i == QU_GAMEBG ? 1 : 2;
            if (k) UiRect(X + 10, ry - headH + 4, Wd - 20, 1, D3DCOLOR_ARGB(26, 255, 255, 255));
            UiText(UI_BOLD, 11, X + 14, ry - headH * 0.5f + 2, dim, heads[k], UI_LEFT);
        }
        if (ry + rowH < top - 4 || ry > top + view + 4) continue;
        if (sel) { qk_glow(X, ry + 3, Wd, rowH - 6, 12, qk_pulse()); UiRoundRect(X, ry + 3, Wd, rowH - 6, 12, qk_lo(60), qk_lo(38)); UiRoundRing(X, ry + 3, Wd, rowH - 6, 12, 2.0f, qk_hi(255 * qk_pulse())); }
        if (i < QU_HIDE0) LLIcon(s_quickUiIcons[i], X + 22, cy, LLIconColour(s_quickUiIcons[i], sel ? COL_TEXT : COL_DIM));
        else dock_icon(i - QU_HIDE0, X + 22, cy, 0.62f, sel, 0);
        if (i == QU_WALL) sub = "Una imagen tuya en lugar del animado";
        if (i == QU_GAMEBG) sub = "Detr\xC3\xA1s del juego elegido";
        if (i == QU_NOART) sub = "Degradado de su portada o nada";
        if (i == QU_START) sub = "El inicio o la lista de una secci\xC3\xB3n";
        if (i == QU_LOCK) sub = "BACK ya no cambia el inicio ni las portadas";
        if (i == QU_HINTS) sub = "La barra de botones de abajo en todas las vistas del inicio";
        if (sub)
        {
            UiText(sel ? UI_BOLD : UI_REGULAR, 17, X + 46, cy - 8, sel ? COL_TEXT : COL_DIM, name, UI_LEFT);
            UiText(UI_REGULAR, 12, X + 46, cy + 11, dim, sub, UI_LEFT);
        }
        else UiText(sel ? UI_BOLD : UI_REGULAR, 17, X + 46, cy, sel ? COL_TEXT : COL_DIM, name, UI_LEFT);
        if (i >= QU_HIDE0) { quick_switch(r, cy, dock_shown(i - QU_HIDE0), sel); continue; }
        if (i == QU_LOCK) { quick_switch(r, cy, g_settings.viewLock, sel); continue; }
        if (i == QU_HINTS) { quick_switch(r, cy, g_settings.homeHints, sel); continue; }
        if ((i == QU_SPEED || i == QU_DIM) && SettingsRowBar(i == QU_SPEED ? ROW_FXSPEED : ROW_BGDIM, &level))
        {
            const float bx = r - 118, bw = 64;
            SettingsRowValue(i == QU_SPEED ? ROW_FXSPEED : ROW_BGDIM, v, sizeof(v), &sw);
            UiRect(bx, cy - 2, bw, 4, D3DCOLOR_ARGB(50, 255, 255, 255));
            UiRect(bx, cy - 2, bw * (level > 1 ? 1.0f : level), 4, sel ? COL_TEXT : qk_hi(255));
            UiText(UI_REGULAR, 13, bx + bw + 10, cy, sel ? COL_TEXT : COL_DIM, v, UI_LEFT);
            continue;
        }
        {
            // the value, small, between its arrows
            float vw;
            if (i == QU_WALL)
            {
                if (g_settings.wallOn && UiWallpaperCount()) _snprintf(v, sizeof(v) - 1, "%s", g_settings.wallFile);
                else _snprintf(v, sizeof(v) - 1, "%s", L("Ninguno"));
                v[sizeof(v) - 1] = 0;
            }
            else if (i == QU_START)
            {
                const int t = g_settings.startTab >= 0 && g_settings.startTab < 6 && (!g_settings.startTab || tab_shown(g_settings.startTab)) ? g_settings.startTab : 0;
                _snprintf(v, sizeof(v) - 1, "%s", L(s_startNames[t]));
                v[sizeof(v) - 1] = 0;
            }
            else SettingsRowValue(i == QU_FX ? ROW_FX : i == QU_GAMEBG ? ROW_GAMEBG : ROW_BGFALLBACK, v, sizeof(v), &sw);
            UiTextFit(UI_REGULAR, 14, 150, v, fit, sizeof(fit));
            qk_tri(r - 4, cy, 8, 1, sel ? COL_TEXT : dim);
            vw = UiText(UI_REGULAR, 14, r - 18, cy, sel ? COL_TEXT : COL_DIM, fit, UI_RIGHT);
            qk_tri(r - 30 - vw, cy, 8, 0, sel ? COL_TEXT : dim);
        }
    }
    UiClip(0, 0, 0, 0);
    if (s_quickUiSel >= QU_HIDE0) DrawFooter("A:Mostrar u ocultar|B:Volver", NULL);
    else if (s_quickUiSel == QU_LOCK || s_quickUiSel == QU_HINTS) DrawFooter("A:Activar o desactivar|B:Volver", NULL);
    else DrawFooter("DPAD:Cambiar|B:Volver", NULL);
}

static void quick_draw(void)
{
    const float in = (UiTime() - s_quickAt) / 0.18f > 1 ? 1.0f : (UiTime() - s_quickAt) / 0.18f;
    const float rowH = 46, cardH = 44, ftpH = 40, w = 380, x = UI_WIDTH - 30 - w + (1 - in) * 40, y = 60;
    const float h = 64 + cardH + 8 + (QK_ACTIONS - 1) * rowH + 12 + (QK_COUNT - QK_ACTIONS) * rowH + ftpH + 8, X = x + 10, Wd = w - 20;
    const D3DCOLOR dim = D3DCOLOR_ARGB(255, 112, 116, 132), white = D3DCOLOR_ARGB(255, 225, 230, 240);
    char t[128], fit[128], v[128];
    int i, sw;
    float yy;
    static float dimK = 1;   // the screen's veil: gone in Interfaz, so its changes show behind (glides in and out)
    if (!s_quickOpen) { dimK = 1; return; }
    dimK += ((s_quickUi ? 0.0f : 1.0f) - dimK) * 0.18f;
    UiRect(0, 0, UI_WIDTH, UI_HEIGHT, D3DCOLOR_ARGB((int)(150 * in * dimK), 4, 5, 10));
    shift_push(0, 0, in);
    if (s_quickUi) { quick_ui_draw(x, y, w); shift_pop(); return; }
    UiPanel(x, y, w, h, 20);
    {
        // the time; the CPU, GPU and RAM with LAIKA 64's pictures of them, in white
        SYSTEMTIME st;
        float cpu = 0, gpu = 0, mem = 0;
        GetLocalTime(&st);
        _snprintf(t, sizeof(t) - 1, "%d:%02d", st.wHour, st.wMinute);
        t[sizeof(t) - 1] = 0;
        UiText(UI_BOLD, 26, x + 24, y + 32, COL_TEXT, t, UI_LEFT);
        if (UiTemperatures(1, &cpu, &gpu, &mem) && cpu > 0)
        {
            static const int icons[3] = { UI_PERF_ICON_RAM, UI_PERF_ICON_GPU, UI_PERF_ICON_CPU };
            const float vals[3] = { mem, gpu, cpu };
            float rx = x + w - 24;
            int k;
            for (k = 0; k < 3; k++)
            {
                _snprintf(t, sizeof(t) - 1, "%d", (int)((g_settings.tempUnit ? vals[k] * 9 / 5 + 32 : vals[k]) + 0.5f));
                t[sizeof(t) - 1] = 0;
                UiRoundRing(rx - 5, y + 25, 5, 5, 2.5f, 1.3f, white);   // (the degree sign drawn)
                rx -= 8 + UiText(UI_BOLD, 15, rx - 8, y + 32, white, t, UI_RIGHT) + 6;
                UiPerfIcon(icons[k], rx - 18, y + 32, 18, white);
                rx -= 18 + 14;
            }
        }
        UiRect(x + 18, y + 58, w - 36, 1, D3DCOLOR_ARGB(26, 255, 255, 255));
    }
    // the music, discreet: one slim line - its note, the track small and its order, the volume a hair under them
    {
        const float cx = x + 10, cy0 = y + 64, cw = w - 20, bx = cx + 46, bw = cw - 46 - 90;
        const int sel = s_quickSel == QK_MUSIC && !s_quickPower, on = g_settings.musicMode != XB_MUSIC_OFF;
        float nw;
        if (sel) { qk_glow(cx, cy0 + 2, cw, cardH - 4, 12, qk_pulse()); UiRoundRect(cx, cy0 + 2, cw, cardH - 4, 12, qk_lo(60), qk_lo(38)); UiRoundRing(cx, cy0 + 2, cw, cardH - 4, 12, 2.0f, qk_hi(255 * qk_pulse())); }
        UiSetScale(cx + 22, cy0 + 22, 0.8f);
        LLIcon(UI_ICON_MUSIC, cx + 22, cy0 + 22, LLIconColour(UI_ICON_MUSIC, sel ? COL_TEXT : COL_DIM));
        UiSetScale(0, 0, 1);
        UiTextFit(UI_REGULAR, 14, 160, on && xb_audio_music_now()[0] ? xb_audio_music_now() : on ? L("M\xC3\xBAsica") : L("M\xC3\xBAsica apagada"), fit, sizeof(fit));
        nw = UiText(UI_REGULAR, 14, cx + 46, cy0 + 16, sel ? COL_TEXT : COL_DIM, fit, UI_LEFT);
        if (on)
        {
            SettingsRowValue(ROW_MUSICORDER, v, sizeof(v), &sw);
            UiText(UI_REGULAR, 12, cx + 54 + nw, cy0 + 17, sel ? D3DCOLOR_ARGB(220, 255, 255, 255) : dim, v, UI_LEFT);
        }
        UiRect(bx, cy0 + 31, bw, 2, D3DCOLOR_ARGB(45, 255, 255, 255));
        UiRect(bx, cy0 + 31, bw * g_settings.musicVolume / 100.0f, 2, sel ? D3DCOLOR_ARGB(230, 255, 255, 255) : qk_hi(200));
        quick_switch(cx + cw - 14, cy0 + 22, on, sel);
    }
    // the short list, then the actions after a line
    yy = y + 64 + cardH + 8;
    for (i = QK_DND; i < QK_COUNT; i++)
    {
        const int sel = i == s_quickSel && !s_quickPower;
        const float cy = (i == QK_ACTIONS ? yy + 12 : yy) + rowH * 0.5f, r = X + Wd - 14;
        const char *sub = NULL;
        char uiSub[128];
        if (i == QK_ACTIONS) { UiRect(X + 10, yy + 5, Wd - 20, 1, D3DCOLOR_ARGB(26, 255, 255, 255)); yy += 12; }
        if (sel) { qk_glow(X, yy + 3, Wd, rowH - 6, 12, qk_pulse()); UiRoundRect(X, yy + 3, Wd, rowH - 6, 12, qk_lo(60), qk_lo(38)); UiRoundRing(X, yy + 3, Wd, rowH - 6, 12, 2.0f, qk_hi(255 * qk_pulse())); }
        LLIcon(s_quickIcons[i], X + 22, cy, i == QK_POWERMENU ? D3DCOLOR_ARGB(255, 240, 110, 110) : LLIconColour(s_quickIcons[i], sel ? COL_TEXT : COL_DIM));
        if (i == QK_DND) sub = L("Sin avisos ni consultas de LAIKA Online");
        if (i == QK_UI)
        {
            // what the background is now
            char b1[64];
            if (g_settings.wallOn && UiWallpaperCount()) _snprintf(b1, sizeof(b1) - 1, "%s", g_settings.wallFile);
            else SettingsRowValue(ROW_FX, b1, sizeof(b1), &sw);
            b1[sizeof(b1) - 1] = 0;
            _snprintf(uiSub, sizeof(uiSub) - 1, L("Fondo: %s"), b1);
            uiSub[sizeof(uiSub) - 1] = 0;
            UiTextFit(UI_REGULAR, 12, Wd - 90, uiSub, fit, sizeof(fit));
            strcpy(uiSub, fit);
            sub = uiSub;
        }
        if (sub)
        {
            UiText(sel ? UI_BOLD : UI_REGULAR, 17, X + 46, cy - 8, sel ? COL_TEXT : COL_DIM, s_quickNames[i], UI_LEFT);
            UiText(UI_REGULAR, 12, X + 46, cy + 11, sel ? D3DCOLOR_ARGB(220, 255, 255, 255) : dim, sub, UI_LEFT);
        }
        else UiText(sel ? UI_BOLD : UI_REGULAR, 17, X + 46, cy, sel ? COL_TEXT : COL_DIM, s_quickNames[i], UI_LEFT);
        if (i == QK_DND) quick_switch(r, cy, quick_dnd(), sel);
        else qk_tri(r - 4, cy, 9, 1, sel ? COL_TEXT : dim);
        yy += rowH;
    }
    {
        // the FTP: only a line at the foot (on in Ajustes > Consola > FTP)
        const float fy = yy + 4 + ftpH * 0.5f;
        UiRect(X + 8, yy + 4, Wd - 16, 1, D3DCOLOR_ARGB(26, 255, 255, 255));
        if (g_settings.ftpOn && FtpAddress()[0])
        {
            UiCircle(X + 18, fy, 4, COL_GREEN);
            UiText(UI_BOLD, 12, X + 30, fy, D3DCOLOR_ARGB(255, 170, 230, 190), L("FTP activo"), UI_LEFT);
            UiTextFit(UI_REGULAR, 12, Wd - 140, FtpAddress(), fit, sizeof(fit));
            UiText(UI_REGULAR, 12, X + Wd - 12, fy, COL_DIM, fit, UI_RIGHT);
        }
        else
        {
            UiCircle(X + 18, fy, 4, dim);
            UiText(UI_REGULAR, 12, X + 30, fy, dim, L("FTP apagado"), UI_LEFT);
        }
    }
    if (s_quickPower)
    {
        // the power list over the panel
        const float pw = 360, ph = 70 + QP_COUNT * 44.0f, px = x + (w - pw) * 0.5f, py = y + 120;
        UiRect(x, y, w, h, D3DCOLOR_ARGB(120, 0, 0, 0));
        UiPanel(px, py, pw, ph, 20);
        UiText(UI_BOLD, 20, px + 26, py + 34, COL_TEXT, "Energ\xC3\xAD" "a", UI_LEFT);
        for (i = 0; i < QP_COUNT; i++)
        {
            const float ry = py + 58 + i * 44.0f;
            const int sel = i == s_quickPowerSel;
            if (sel) { qk_glow(px + 12, ry, pw - 24, 38, 12, qk_pulse()); UiRoundRect(px + 12, ry, pw - 24, 38, 12, qk_lo(60), qk_lo(38)); UiRoundRing(px + 12, ry, pw - 24, 38, 12, 2.0f, qk_hi(255 * qk_pulse())); }
            LLIcon(s_quickPowerIcons[i], px + 38, ry + 19, i == QP_OFF ? D3DCOLOR_ARGB(255, 240, 110, 110) : LLIconColour(s_quickPowerIcons[i], sel ? COL_TEXT : COL_DIM));
            UiText(sel ? UI_BOLD : UI_REGULAR, 17, px + 62, ry + 19, sel ? COL_TEXT : COL_DIM, s_quickPowerNames[i], UI_LEFT);
        }
    }
    shift_pop();
    if (s_quickPower) DrawFooter("A:Elegir|B:Volver", NULL);
    else if (s_quickSel == QK_MUSIC) DrawFooter("A:Encender o apagar|DPAD:Otra pista|LB/RB:Volumen|X:Orden|B:Cerrar", NULL);   // (the row has no hints of its own)
    else DrawFooter(s_quickSel < QK_ACTIONS && s_quickSel != QK_UI ? "DPAD:Cambiar|A:Elegir|B:Cerrar" : "A:Abrir|B:Cerrar", NULL);
}

// ---- The home (approved design D): the last game's art behind, a greeting, the weather, "Seguir jugando", a dock ----
enum { DOCK_360 = 0, DOCK_ARCADE, DOCK_XBOX, DOCK_APPS, DOCK_EMU, DOCK_WEATHER, DOCK_MEDIA, DOCK_CHAT, DOCK_COUNT };
static const char *const s_dockNames[DOCK_COUNT] = { "Xbox 360", "Arcade", "Xbox Cl\xC3\xA1sico", "V\xC3\xAD" "deo y apps", "Emuladores", "Clima", "LAIKA Media", "LAIKA Online" };   // (DOCK_CHAT: the general chat merged into LAIKA Online, 2026-12)
static const unsigned char s_dockIcons[DOCK_COUNT] = { 0, UI_ICON_CONTROLS, UI_ICON_PLAY, UI_ICON_SCREEN, UI_ICON_SYSTEM, 0, UI_ICON_PLAY, UI_ICON_CHAT };
static const int s_dockTabs[DOCK_COUNT] = { TAB_360, TAB_ARCADE, TAB_XBOX, TAB_HOMEBREW, TAB_EMU, -1, -1, -1 };
static int s_homeSel;
static const char *dock_name(int d) { return d >= 0 && d < DOCK_COUNT ? s_dockNames[d] : ""; }

// The sections the home shows (START > Interfaz hides some, g_settings.homeHide; one always stays): their DOCK_*
// in order, and the count.
static int dock_shown(int d) { return !(g_settings.homeHide & (1 << d)); }
static int dock_list(int *out)
{
    int n = 0, d;
    for (d = 0; d < DOCK_COUNT; d++)
        if (dock_shown(d)) out[n++] = d;
    if (!n) out[n++] = DOCK_360;
    return n;
}
// The chosen section on one shown (a section just hidden: the first one shown).
static void home_sel_fix(void)
{
    int dv[DOCK_COUNT], dn = dock_list(dv), k;
    for (k = 0; k < dn; k++)
        if (dv[k] == s_homeSel) return;
    s_homeSel = dv[0];
}
static int s_settingsBack = SCR_HOME, s_toolBack = SCR_HOME, s_detBack = SCR_LIBRARY;   // where Ajustes, and the tools opened from it, go back to
static int s_filesBack = SCR_HOME;
static int s_chatBack = SCR_HOME;   // the chat's own way back while its profile is being linked
static int s_hubBack = SCR_HOME, s_filesFromHub;   // the file manager opened from Ver y escuchar: its way back kept   // the file manager's own way back, while a video of it plays

// The game played last (the home's picture and "Seguir jugando"); NULL when none was played from LAUNCH.
static Game *home_game(void)
{
    int i, best = -1;
    for (i = 0; i < (int)s_games.size(); i++)
        if (s_games[i].lastPlayed && !s_games[i].hidden && (best < 0 || s_games[i].lastPlayed > s_games[best].lastPlayed)) best = i;
    return best < 0 ? NULL : &s_games[best];
}

// The library opened on a dock section's tab.
// A library tab LB / RB go to: a section's only while it is shown on the home (START > Interfaz).
static int tab_shown(int tab)
{
    int d;
    for (d = 0; d < DOCK_COUNT; d++)
        if (s_dockTabs[d] == tab) return dock_shown(d);
    return 1;
}

static void home_open_tab(int tab)
{
    remember_selection();
    s_tab = tab;
    build_view();
    s_pos = (float)s_sel;
    view_enter();
}

// A game's details from the home (B back to it).
static int home_details(Game *g)
{
    remember_selection();
    strncpy(s_selPath, g->path, sizeof(s_selPath) - 1);
    s_selPath[sizeof(s_selPath) - 1] = 0;
    s_tab = TAB_ALL;
    build_view();
    s_pos = (float)s_sel;
    details_open();
    s_detBack = SCR_HOME;
    return SCR_DETAILS;
}

// A section chosen: its tab of the library, or Clima or Radio (their screens, B back to the home).
static int home_open_dock(int i)
{
    if (s_dockTabs[i] >= 0) { home_open_tab(s_dockTabs[i]); return SCR_LIBRARY; }
    if (i == DOCK_MEDIA)
    {
        HubScreenOpen();
        s_toolBack = SCR_HOME;
        return SCR_HUB;
    }
    if (i == DOCK_CHAT)
    {
        // LAIKA Online's page (its tabs: the messages, the friends, the players, the general chat, the rankings)
        OnlineRefresh();
        s_toolBack = SCR_HOME;
        return SCR_ONLINE;
    }
    WeatherScreenOpen();
    s_toolBack = SCR_HOME;
    return SCR_WEATHER;
}

static const char *const s_homeStyleNames[HOME_COUNT] = { "Saludo", "Reloj", "Lista", "Canales", "Mosaico", "Xbox 360" };
static const D3DCOLOR s_dockCols[DOCK_COUNT] = {
    D3DCOLOR_ARGB(255, 34, 152, 72), D3DCOLOR_ARGB(255, 212, 52, 52), D3DCOLOR_ARGB(255, 26, 30, 28), D3DCOLOR_ARGB(255, 58, 104, 214),
    D3DCOLOR_ARGB(255, 124, 74, 196), D3DCOLOR_ARGB(255, 18, 140, 170), D3DCOLOR_ARGB(255, 206, 62, 110),
    D3DCOLOR_ARGB(255, 52, 70, 140) };

// ---- The sections' symbols, moving (the chosen one: it shows itself, then its own small loop; the others still) ----
static int s_dockSeen = -1;     // the section the entrance was played for
static int s_tileDock = -1;     // Mosaico: the section of the tile chosen (-1 a game's), set as it is drawn
static int s_pivDock = -1;      // Xbox 360: the same, for its tiles
static int dock_chosen(void);   // (below: the section chosen in the home's style)
static float s_dockAt;          // when it was chosen
static float dock_ease(float x) { x = x < 0 ? 0 : x > 1 ? 1 : x; return x * x * (3 - 2 * x); }
// Seconds since the home's chosen section was chosen (the clock restarts when it changes).
static float dock_since(void)
{
    const int chosen = dock_chosen();
    if (s_dockSeen != chosen) { s_dockSeen = chosen; s_dockAt = UiTime(); }
    return UiTime() - s_dockAt;
}
static float dock_back(float x)
{
    x = (x < 0 ? 0 : x > 1 ? 1 : x) - 1;
    return 1 + 2.70158f * x * x * x + 1.70158f * x * x;
}

// Xbox Clasico's sphere and X (xb_classic_x.h): its frames uploaded the first time.
static IDirect3DTexture9 *s_classicX;
static void classic_x_draw(float cx, float cy, float size, int frame)
{
    static int tried;
    const float fw = (float)CLASSIC_X_FRAME / CLASSIC_X_W, fh = (float)CLASSIC_X_FRAME / CLASSIC_X_H;
    if (!s_classicX && !tried && LLDevice())
    {
        int w = 0, h = 0;
        u8 *px = h64_png_decode(s_classicXPng, sizeof(s_classicXPng), &w, &h, CLASSIC_X_W * CLASSIC_X_H);
        tried = 1;
        if (px) { s_classicX = UiImageCreate(LLDevice(), px, w, h); free(px); }
    }
    if (!s_classicX) return;
    UiImagePart(s_classicX, cx - size * 0.5f, cy - size * 0.5f, size, size, (frame % CLASSIC_X_COLS) * fw, (frame / CLASSIC_X_COLS) * fh,
                (frame % CLASSIC_X_COLS + 1) * fw, (frame / CLASSIC_X_COLS + 1) * fh, D3DCOLOR_ARGB(255, 255, 255, 255));
}

// A space invader of 7 x 6 dots (two steps), Arcade's.
static const char *const s_invader[2][6] = { { "0100010", "0011100", "0111110", "1101011", "1111111", "0101010" },
                                             { "0100010", "1011101", "1111111", "1101011", "0111110", "1000001" } };

// A dock section's symbol, `k` times its size, white when chosen (or `white`). The section chosen in the home moves:
// it comes in (`in` 0..1, ~0.7 s) and then plays its loop (`t` seconds since); only it has its colours (the others in
// white or grey).
static void dock_icon(int i, float cx, float cy, float k, int sel, int white)
{
    const int chosen = dock_chosen(), anim = i == chosen;
    const D3DCOLOR c = sel || white ? COL_TEXT : D3DCOLOR_ARGB(255, 175, 182, 198);
    float t = 0, in = 1;
    if (anim)
    {
        t = dock_since();
        in = t / 0.7f > 1 ? 1 : t / 0.7f;
        k *= 0.86f + 0.14f * dock_back(in);   // a small pop
    }
    if (i == DOCK_WEATHER)
    {
        // the weather now, showing itself and moving (a sun when it is not known yet)
        static WeatherCity wc[WEATHER_MAX_CITIES];
        const int ok = WeatherGet(wc) && wc[0].ok;
        WeatherIconMono(!anim);
        WeatherIconAnim(ok ? wc[0].code : 0, ok ? wc[0].isDay : 1, cx, cy, 10 * k, 1.0f, anim ? UiTime() : -1.0f, anim ? dock_ease(in) : 1.0f);
        WeatherIconMono(0);
        return;
    }
    if (i == DOCK_360)
    {
        // the ring of light: drawn round a quarter at a time, then its quarters lit in turn
        const D3DCOLOR lit = D3DCOLOR_ARGB(255, 180, 255, 150), base = c;
        int q, n;
        for (q = 0; q < 4; q++)
        {
            const float span = 74.0f * dock_ease(in * 4 - q);
            float xy[2 * 12];
            if (span <= 0.5f) continue;
            for (n = 0; n < 12; n++)
            {
                const float an = (q * 90 + 8 + span * n / 11.0f) * 0.0174533f;
                xy[2 * n] = cx + cosf(an) * 11 * k;
                xy[2 * n + 1] = cy + sinf(an) * 11 * k;
            }
            UiPolyline(xy, 12, 2.6f * k, 1.0f, anim && in >= 1 && (int)(t * 4) % 4 == q ? lit : base);
        }
        UiCircle(cx, cy, 3 * k * dock_back(in), base);
        return;
    }
    if (i == DOCK_XBOX)
    {
        // the classic X on its sphere: it grows out, then a light crosses it every few seconds
        const int frame = !anim ? CLASSIC_X_GREY : in >= 1 ? (int)(fmodf(t, 2.4f) / 2.4f * CLASSIC_X_FRAMES) : CLASSIC_X_FRAMES - 1;
        classic_x_draw(cx, cy, 30 * k * (anim ? dock_back(in) : 1.0f), frame);
        return;
    }
    if (i == DOCK_ARCADE)
    {
        // a space invader stepping side to side, a shot going up from the cannon under it
        const float px = 2.4f * k, sx = cx - 3.5f * px + (anim ? sinf(t * 3.0f) * 2 * k : 0), sy = cy - 10 * k - (1 - dock_back(in)) * 8 * k;
        const D3DCOLOR g = anim ? D3DCOLOR_ARGB(255, 150, 255, 160) : c;
        const int step = anim ? (int)(t * 4) & 1 : 0;
        int x, y;
        for (y = 0; y < 6; y++)
            for (x = 0; x < 7; x++)
                if (s_invader[step][y][x] == '1') UiRect(sx + x * px, sy + y * px, px + 0.3f, px + 0.3f, g);
        if (anim && in >= 1)
        {
            const float shot = fmodf(t * 1.6f, 1.0f);
            UiRect(cx - 0.7f * k, cy + 6 * k - shot * 8 * k, 1.4f * k, 3 * k, c);
        }
        UiRect(cx - 5 * k, cy + 10 * k, 10 * k, 2.5f * k, g);
        UiRect(cx - 1.2f * k, cy + 8 * k, 2.4f * k, 2.5f * k, g);
        return;
    }
    if (i == DOCK_APPS)
    {
        // a screen: it switches on (a line opening), then a wave runs across it
        float xy[2 * 16];
        int n;
        UiRoundRing(cx - 12 * k, cy - 9 * k, 24 * k, 16 * k, 3 * k, 2.2f * k, c);
        UiLine(cx - 5 * k, cy + 11 * k, cx + 5 * k, cy + 11 * k, 2.2f * k, c);
        UiLine(cx, cy + 7 * k, cx, cy + 11 * k, 2.2f * k, c);
        if (anim && in < 1)
        {
            const float hw = 8 * k * dock_ease(in * 1.6f);
            if (hw > 0.5f) UiLine(cx - hw, cy - 1 * k, cx + hw, cy - 1 * k, 1.6f * k, c);
            return;
        }
        for (n = 0; n < 16; n++)
        {
            xy[2 * n] = cx - 8 * k + n * k * 16 / 15.0f;
            xy[2 * n + 1] = cy - 1 * k + 2.6f * k * sinf(n * 0.55f + (anim ? t * 6 : 0));
        }
        UiPolyline(xy, 16, 1.6f * k, 1.0f, c);
        return;
    }
    if (i == DOCK_EMU)
    {
        // an arcade joystick: its base and two buttons, the red ball on its stick waggling
        const float tilt = anim ? sinf(t * 7) * 0.32f * dock_ease(in) : 0.0f, bx = cx - 4.5f * k, by = cy + 6 * k, drop = (1 - dock_back(in)) * -6 * k;
        const float tx = bx + sinf(tilt) * 12 * k, ty = by - cosf(tilt) * 12 * k + drop;
        const int blink = anim ? (int)(t * 4) & 1 : 0;
        const D3DCOLOR red = D3DCOLOR_ARGB(255, 230, 70, 80), gold = D3DCOLOR_ARGB(255, 255, 210, 60);
        UiRoundRect(cx - 12 * k, cy + 4 * k, 24 * k, 7 * k, 3 * k, c, c);
        // (not chosen: the buttons and the ball cut out of the base's white, no colour)
        UiCircle(cx + 5 * k, cy + 7.5f * k, 1.8f * k, !anim ? D3DCOLOR_ARGB(255, 60, 64, 76) : blink ? gold : red);
        UiCircle(cx + 9.5f * k, cy + 7.5f * k, 1.8f * k, !anim ? D3DCOLOR_ARGB(255, 60, 64, 76) : !blink ? gold : red);
        UiLine(bx, by, tx, ty, 2.2f * k, c);
        UiCircle(tx, ty, 4.2f * k, anim ? D3DCOLOR_ARGB(255, 235, 50, 60) : c);
        if (anim) UiCircle(tx - 1.3f * k, ty - 1.4f * k, 1.2f * k, D3DCOLOR_ARGB(255, 255, 170, 175));
        return;
    }
    if (i == DOCK_MEDIA)
    {
        // play, an equaliser beside it rising and dancing
        int b;
        UiStrip(cx - 10 * k, cy - 7 * k, cy + 7 * k, cx + 1 * k, cy, cy, c, c);
        for (b = 0; b < 3; b++)
        {
            const float h = (anim ? 3.5f + 5.5f * fabsf(sinf(t * 5 + b * 1.3f)) : 4.0f + 2.0f * b) * k * dock_ease(in * 1.5f - b * 0.2f);
            if (h > 0.5f) UiRect(cx + (3.5f + b * 3.4f) * k, cy + 7 * k - h, 2.2f * k, h, c);
        }
        return;
    }
    if (i == DOCK_CHAT)
    {
        // a bubble popping, then its dots typing
        const float p = dock_back(in);
        int d;
        UiRoundRing(cx - 11 * k * p, cy - 8 * k * p, 22 * k * p, 14 * k * p, 5 * k * p, 2.2f * k, c);
        UiStrip(cx - 6 * k * p, cy + 5 * k * p, cy + 6 * k * p, cx - 2 * k * p, cy + 5 * k * p, cy + 11 * k * p, c, c);
        for (d = 0; d < 3; d++)
        {
            const float s = sinf(t * 7 - d * 0.9f), up = anim && in >= 1 && s > 0 ? 2 * k * s : 0.0f;
            if (!anim || in > 0.5f + d * 0.15f) UiCircle(cx + (d - 1) * 5.5f * k, cy - 1 * k - up, 1.7f * k, c);
        }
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
        _snprintf(out, size - 1, n == 1 ? "1 juego" : L("%d juegos"), n);
        if (i == DOCK_APPS) _snprintf(out, size - 1, n == 1 ? "1 app" : L("%d apps"), n);
    }
    else if (i == DOCK_WEATHER)
    {
        static WeatherCity wc[WEATHER_MAX_CITIES];
        if (WeatherGet(wc) && wc[0].ok) _snprintf(out, size - 1, "%s", wc[0].name);
    }
    else if (i == DOCK_MEDIA)
    {
        // the station playing, else what it is
        RadioNow now;
        RadioNowGet(&now);
        if (now.state == RP_PLAYING || now.state == RP_CONNECTING) _snprintf(out, size - 1, "%s", now.st.name);
        else _snprintf(out, size - 1, "%s", L("TV, radio y m\xC3\xA1s"));
    }
    else if (i == DOCK_CHAT)
    {
        // LAIKA Online: who is on (messages waiting first)
        static OnlineState on;
        const int n = SocialPending();
        OnlineGet(&on);
        if (n == 1) _snprintf(out, size - 1, "%s", L("1 aviso nuevo"));
        else if (n) _snprintf(out, size - 1, L("%d avisos nuevos"), n);
        else if (on.ok) _snprintf(out, size - 1, L("%d en l\xC3\xAD" "nea"), on.online);
        else _snprintf(out, size - 1, "%s", L("El de LAIKA 64"));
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
        if (n == max && s_games[idx[max - 1]].lastPlayed >= s_games[k].lastPlayed) continue;   // full: only a newer one comes in
        for (j = n < max ? n : max - 1; j > 0 && s_games[idx[j - 1]].lastPlayed < s_games[k].lastPlayed; j--) idx[j] = idx[j - 1];
        idx[j] = k;
        if (n < max) n++;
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
// ---- The home's pieces ----
// A dark veil from the left (a few strips: the vertical gradients are the only kind): its alpha a0 at x0, 0 at x0 + w.
#define HOME_BLEED 60.0f   // the homes' full-screen veils reach this far past the screen's edges
static void home_veil(float x0, float w, float y, float h, int a0)
{
    // one gradient (24 strips, each a pixel wider than its place, doubled their overlaps into dark lines), past the
    // screen's top and bottom (HOME_BLEED: a new style rises in from lower down - its edge showed at the top)
    UiRectH(x0 - HOME_BLEED, y - HOME_BLEED, w * 0.85f + HOME_BLEED, h + HOME_BLEED * 2, D3DCOLOR_ARGB(a0, 4, 6, 12), D3DCOLOR_ARGB(0, 4, 6, 12));
}

// A button with its pad button's disc ("A Jugar"); its right end back.
static float home_button(float x, float y, const char *key, D3DCOLOR keyCol, const char *label, int primary)
{
    const float w = 56 + UiTextWidth(UI_BOLD, 15, label);
    if (primary) UiRoundRect(x, y, w, 40, 6, COL_TEXT, COL_TEXT);
    else { UiRoundRect(x, y, w, 40, 6, D3DCOLOR_ARGB(40, 255, 255, 255), D3DCOLOR_ARGB(30, 255, 255, 255)); UiRoundRing(x, y, w, 40, 6, 2, D3DCOLOR_ARGB(150, 255, 255, 255)); }
    UiCircle(x + 21, y + 20, 11, keyCol);
    UiText(UI_BOLD, 12, x + 21, y + 20, COL_TEXT, key, UI_CENTER);
    UiText(UI_BOLD, 15, x + 40, y + 20, primary ? D3DCOLOR_ARGB(255, 16, 18, 24) : COL_TEXT, label, UI_LEFT);
    return x + w + 12;
}

// ---- The weather previewed on the homes while Clima is the section chosen (before A): the main city's, as the
// header's chip has it (no requests of its own) ----
static int home_wx(WeatherCity *c)
{
    static WeatherCity wc[WEATHER_MAX_CITIES];
    if (!WeatherGet(wc) || !wc[0].ok) return 0;
    *c = wc[0];
    return 1;
}

// "Hoy", then the days of the week
static const char *wx_day(int k)
{
    static const char *const days[] = { "dom", "lun", "mar", "mi\xC3\xA9", "jue", "vie", "s\xC3\xA1" "b" };
    SYSTEMTIME st;
    if (!k) return L("Hoy");
    GetLocalTime(&st);
    return L(days[(st.wDayOfWeek + k) % 7]);
}

static int wx_shown(float c) { return (int)((g_settings.tempUnit ? c * 9 / 5 + 32 : c) + (c < 0 ? -0.5f : 0.5f)); }

// The weather now: its picture, the temperature big, then the city, what it is like and the day's figures; from x (or
// centred on x), cy its middle, `size` the temperature's height.
static float wx_enter(int k);   // (below)
static void wx_now(const WeatherCity *c, float x, float cy, float size, int centred)
{
    char num[16], cond[96], facts[160];
    const float ir = size * 0.32f;   // (0.42: the picture stood taller than the temperature)
    float numW, textW, x0, tx;
    _snprintf(num, sizeof(num) - 1, "%d", wx_shown(c->temp));
    num[sizeof(num) - 1] = 0;
    _snprintf(cond, sizeof(cond) - 1, "%s", WeatherText(c->code));
    cond[sizeof(cond) - 1] = 0;
    _snprintf(facts, sizeof(facts) - 1, L("M\xC3\xA1x %d  " UI_CH_MIDDOT "  M\xC3\xADn %d  " UI_CH_MIDDOT "  Humedad %d %%  " UI_CH_MIDDOT "  Viento %d km/h"),
              wx_shown(c->dayMax[0]), wx_shown(c->dayMin[0]), c->humidity, (int)(c->wind + 0.5f));
    facts[sizeof(facts) - 1] = 0;
    numW = UiTextWidth(UI_REGULAR, size, num) + size * 0.3f;
    textW = UiTextWidth(UI_BOLD, size * 0.3f, c->name);
    if (UiTextWidth(UI_REGULAR, size * 0.22f, cond) > textW) textW = UiTextWidth(UI_REGULAR, size * 0.22f, cond);
    if (UiTextWidth(UI_REGULAR, size * 0.18f, facts) > textW) textW = UiTextWidth(UI_REGULAR, size * 0.18f, facts);
    x0 = centred ? x - (ir * 2 + 14 + numW + 18 + textW) * 0.5f : x;
    WeatherIconAnim(c->code, c->isDay, x0 + ir, cy, ir, 1.0f, UiTime(), wx_enter(0));
    WeatherTempDraw(UI_REGULAR, size, x0 + ir * 2 + 14, cy, COL_TEXT, c->temp, UI_LEFT);
    tx = x0 + ir * 2 + 14 + numW + 18;
    UiTextShadowed(UI_BOLD, size * 0.3f, tx, cy - size * 0.24f, COL_TEXT, c->name, UI_LEFT);
    UiTextShadowed(UI_REGULAR, size * 0.22f, tx, cy + size * 0.04f, D3DCOLOR_ARGB(255, 215, 220, 232), cond, UI_LEFT);
    UiText(UI_REGULAR, size * 0.18f, tx, cy + size * 0.3f, COL_DIM, facts, UI_LEFT);
}

// The next `n` days from x, y: the day, its picture, its highest and lowest (on cards when `cards`).
// Clima just chosen in Saludo, Reloj or Lista: how far its picture or its day `k` has come in (0..1: one after
// another); 1 elsewhere (Canales and Mosaico show the weather without it).
static float wx_enter(int k)
{
    float e;
    if (g_settings.homeStyle == HOME_CHANNELS || g_settings.homeStyle == HOME_TILES || g_settings.homeStyle == HOME_X360 || dock_chosen() != DOCK_WEATHER) return 1.0f;
    e = dock_since() * 3.0f - 0.3f - k * 0.25f;
    return e < 0 ? 0 : e > 1 ? 1 : e;
}

static void wx_days(const WeatherCity *c, float x, float y, int n, float cw, float ch, int cards)
{
    int k;
    for (k = 0; k < n && k < WEATHER_DAYS; k++)
    {
        const float in = wx_enter(k + 1), cx = x + k * (cw + 10), yy = y + (1 - in) * 16;
        if (in <= 0) continue;
        if (cards) UiRoundRect(cx, yy, cw, ch, UiPanelRadius(12), D3DCOLOR_ARGB((int)((k ? 26 : 40) * in), 255, 255, 255), D3DCOLOR_ARGB((int)((k ? 18 : 30) * in), 255, 255, 255));
        UiText(k ? UI_REGULAR : UI_BOLD, 13, cx + cw * 0.5f, yy + 18, UiAlpha(k ? COL_DIM : COL_TEXT, in), wx_day(k), UI_CENTER);
        WeatherIconAnim(c->dayCode[k], 1, cx + cw * 0.5f, yy + ch * 0.5f, 13, in, UiTime() + k * 0.37f, in);
        WeatherTempDraw(UI_BOLD, 15, cx + cw * 0.5f - 3, yy + ch - 17, UiAlpha(COL_TEXT, in), c->dayMax[k], UI_RIGHT);
        WeatherTempDraw(UI_REGULAR, 14, cx + cw * 0.5f + 5, yy + ch - 17, UiAlpha(COL_DIM, in), c->dayMin[k], UI_LEFT);
    }
}

static void home_draw_clock(void)
{
    static const char *const days[] = { "domingo", "lunes", "martes", "mi\xC3\xA9rcoles", "jueves", "viernes", "s\xC3\xA1" "bado" };
    static const char *const months[] = { "enero", "febrero", "marzo", "abril", "mayo", "junio", "julio", "agosto", "septiembre", "octubre",
                                          "noviembre", "diciembre" };
    static WeatherCity wc[WEATHER_MAX_CITIES];
    SYSTEMTIME st;
    char text[160];
    int i;
    Game *last = home_game();
    GetLocalTime(&st);
    UiRect(-HOME_BLEED, -HOME_BLEED, UI_WIDTH + HOME_BLEED * 2, UI_HEIGHT + HOME_BLEED * 2, D3DCOLOR_ARGB(50, 4, 6, 12));
    s_headerMinimal = 1;
    draw_header("Inicio", 0, 1);
    s_headerMinimal = 0;
    // the time huge, the date and the weather under it
    _snprintf(text, sizeof(text) - 1, "%d:%02d", st.wHour, st.wMinute);
    text[sizeof(text) - 1] = 0;
    UiTextShadowed(UI_REGULAR, 100, UI_WIDTH * 0.5f, 196, COL_TEXT, text, UI_CENTER);
    _snprintf(text, sizeof(text) - 1, L("%s %d de %s"), L(days[st.wDayOfWeek % 7]), st.wDay, L(months[(st.wMonth + 11) % 12]));
    text[sizeof(text) - 1] = 0;
    UiTextShadowed(UI_REGULAR, 20, UI_WIDTH * 0.5f, 262, D3DCOLOR_ARGB(255, 215, 220, 232), text, UI_CENTER);
    if (WeatherGet(wc) && wc[0].ok && s_homeSel != DOCK_WEATHER)   // (Clima chosen: its days below say it)
    {
        float w;
        _snprintf(text, sizeof(text) - 1, "  %s  " UI_CH_MIDDOT "  %s", wc[0].name, WeatherText(wc[0].code));
        text[sizeof(text) - 1] = 0;
        w = 40 + UiTextWidth(UI_REGULAR, 16, "00") + 10 + UiTextWidth(UI_REGULAR, 16, text);
        WeatherIcon(wc[0].code, wc[0].isDay, UI_WIDTH * 0.5f - w * 0.5f + 14, 298, 12, 1.0f);
        w = UI_WIDTH * 0.5f - w * 0.5f + 36 + WeatherTempDraw(UI_REGULAR, 16, UI_WIDTH * 0.5f - w * 0.5f + 36, 298, D3DCOLOR_ARGB(255, 210, 214, 225), wc[0].temp, UI_LEFT);
        UiTextShadowed(UI_REGULAR, 16, w, 298, D3DCOLOR_ARGB(255, 210, 214, 225), text, UI_LEFT);
    }
    if (s_homeSel == DOCK_WEATHER)
    {
        WeatherCity c;
        if (home_wx(&c)) wx_days(&c, (UI_WIDTH - (5 * 96 + 40)) * 0.5f, 290, 5, 96, 80, 0);
    }
    // the sections: glass circles in a gentle arc, the chosen one lit in its colour
    int dv[DOCK_COUNT], dn = dock_list(dv), j;
    for (j = 0; j < dn && (i = dv[j], 1); j++)
    {
        const float off = j - (dn - 1) * 0.5f, cx = UI_WIDTH * 0.5f + off * 150, cy = 440 + off * off * 4;
        const int sel = i == s_homeSel;
        UiRoundRect(cx - 46, cy - 46, 92, 92, 46, UiAlpha(s_dockCols[i], sel ? 1.0f : 0.45f), UiAlpha(s_dockCols[i], sel ? 0.85f : 0.35f));
        if (!sel) UiRoundRing(cx - 46, cy - 46, 92, 92, 46, 1, D3DCOLOR_ARGB(60, 255, 255, 255));
        else
        {
            float gx = cx - 52, gy = cy - 52, gw = 104, gh = 104;
            GlideRect(0x80, &gx, &gy, &gw, &gh);
            UiRoundRing(gx, gy, gw, gh, 52, 3, COL_TEXT);
        }
        dock_icon(i, cx, cy, 1.7f, 0, 1);
        UiTextShadowed(sel ? UI_BOLD : UI_REGULAR, 14, cx, cy + 66, sel ? COL_TEXT : COL_DIM, s_dockNames[i], UI_CENTER);
    }
    // "Seguir jugando": a slim capsule at the foot, X plays it
    if (last)
    {
        char fit[96], ago[32];
        const float cx = UI_WIDTH * 0.5f;
        UiRoundRect(cx - 240, 574, 480, 58, 29, D3DCOLOR_ARGB(205, 20, 24, 36), D3DCOLOR_ARGB(205, 16, 19, 28));
        UiRoundRing(cx - 240, 574, 480, 58, 29, 1, D3DCOLOR_ARGB(40, 255, 255, 255));
        DrawGameCover(last, cx - 222, 580, 32, 46);
        UiText(UI_REGULAR, 11, cx - 178, 592, COL_DIM, "Seguir jugando", UI_LEFT);
        format_ago(last->lastPlayed, ago, sizeof(ago));
        _snprintf(text, sizeof(text) - 1, "%s  " UI_CH_MIDDOT "  %s", last->name, ago);
        text[sizeof(text) - 1] = 0;
        UiTextFit(UI_BOLD, 15, 250, text, fit, sizeof(fit));
        UiText(UI_BOLD, 15, cx - 178, 614, COL_TEXT, fit, UI_LEFT);
        home_button(cx + 114, 583, "X", D3DCOLOR_ARGB(255, 70, 120, 230), "Jugar", 1);
    }
}

// Style "Lista": the sections big down the left (their symbol, a bar of their colour, how many games); on the right
// the chosen section's last games as a fan of covers, the newest in front.
static void home_draw_list(void)
{
    int i;
    char text[160], sub[48];
    draw_header("Inicio", 0, 1);
    home_veil(0, 700, 0, UI_HEIGHT, 110);
    int dv[DOCK_COUNT], dn = dock_list(dv), j;
    for (j = 0; j < dn && (i = dv[j], 1); j++)
    {
        const int sel = i == s_homeSel;
        const float y = 150 + j * 66.0f;
        if (sel)
        {
            float gx = 40, gy = y - 32, gw = 520, gh = 66;
            GlideRect(0x82, &gx, &gy, &gw, &gh);
            UiRoundRect(gx, gy, gw, gh, 12, D3DCOLOR_ARGB(28, 255, 255, 255), D3DCOLOR_ARGB(22, 255, 255, 255));
            UiRect(gx, gy + 10, 6, gh - 20, s_dockCols[i]);
        }
        dock_icon(i, 90, y, sel ? 1.5f : 1.3f, sel, 0);
        dock_sub(i, sub, sizeof(sub));
        UiTextShadowed(sel ? UI_BOLD : UI_REGULAR, sel ? 30.0f : 24.0f, 128, sub[0] ? y - 8 : y, sel ? COL_TEXT : D3DCOLOR_ARGB(255, 175, 182, 198), s_dockNames[i], UI_LEFT);
        if (sub[0]) UiText(UI_REGULAR, 12, 128, y + 20, COL_DIM, sub, UI_LEFT);
    }
    if (s_dockTabs[s_homeSel] >= 0)
    {
        // the fan: up to five covers turned round their foot, the newest in front
        static const float fan[5][3] = { { -170, -12, 0.78f }, { 170, 12, 0.78f }, { -90, -6, 0.88f }, { 90, 6, 0.88f }, { 0, 0, 1.0f } };
        static const int pick[5] = { 3, 4, 1, 2, 0 };
        int idx[5], n = dock_recent(s_homeSel, idx, 5), k;
        static int fanSel = -1;
        static float fanAt;
        float q;
        if (fanSel != s_homeSel) { fanSel = s_homeSel; fanAt = UiTime(); }   // (another section: the fan opens again)
        q = ease01((UiTime() - fanAt) / 0.3f);
        for (k = 0; k < 5; k++)
        {
            CoverTex *c;
            float cx, cy, w, h, t, co, si, hw, hh, qv[8];
            if (pick[k] >= n) continue;
            {
                const Game &g = s_games[idx[pick[k]]];
                c = cover_find(g.titleId);
                w = 230 * fan[k][2]; h = 322 * fan[k][2];
                cx = 930 + fan[k][0] * q; cy = 360 + (1 - fan[k][2]) * 60;
                t = fan[k][1] * q * 3.14159265f / 180.0f; co = cosf(t); si = sinf(t); hw = w * 0.5f; hh = h * 0.5f;
                if (!(c && c->tex)) { draw_cover(g, cx - hw, cy - hh, w, h, 0, 0); continue; }
                qv[0] = cx + (-hw * co - -hh * si); qv[1] = cy + (-hw * si + -hh * co);
                qv[2] = cx + (hw * co - -hh * si);  qv[3] = cy + (hw * si + -hh * co);
                qv[4] = cx + (-hw * co - hh * si);  qv[5] = cy + (-hw * si + hh * co);
                qv[6] = cx + (hw * co - hh * si);   qv[7] = cy + (hw * si + hh * co);
                UiShadow(cx - hw + 6, cy - hh + 14, w, h, 8, 26, D3DCOLOR_ARGB(150, 0, 0, 0));
                UiImageQuad(c->tex, qv, 0, 0, 1, 1, D3DCOLOR_ARGB(255, k == 4 ? 255 : 200, k == 4 ? 255 : 200, k == 4 ? 255 : 200));
            }
        }
        if (n)
        {
            char ago[32];
            const Game &g = s_games[idx[0]];
            UiTextFit(UI_BOLD, 22, 560, g.name, text, sizeof(text));
            UiTextShadowed(UI_BOLD, 22, 930, 560, COL_TEXT, text, UI_CENTER);
            format_ago(g.lastPlayed, ago, sizeof(ago));
            if (g.lastPlayed) _snprintf(text, sizeof(text) - 1, L("Lo \xC3\xBAltimo de %s  " UI_CH_MIDDOT "  Jugado: %s"), L(s_dockNames[s_homeSel]), ago);
            else _snprintf(text, sizeof(text) - 1, "%s", L(s_dockNames[s_homeSel]));
            text[sizeof(text) - 1] = 0;
            UiText(UI_REGULAR, 13, 930, 588, COL_DIM, text, UI_CENTER);
        }
        else UiText(UI_REGULAR, 16, 930, 360, COL_DIM, "Todav\xC3\xAD" "a no hay nada aqu\xC3\xAD", UI_CENTER);
    }
    else
    {
        // Clima: the weather now big, the city and what it is like, the facts; the week under it
        WeatherCity c;
        if (home_wx(&c))
        {
            char facts[160];
            WeatherIconAnim(c.code, c.isDay, 930, 254, 30, 1.0f, UiTime(), wx_enter(0));
            WeatherTempDraw(UI_REGULAR, 84, 930, 352, COL_TEXT, c.temp, UI_CENTER);
            _snprintf(text, sizeof(text) - 1, "%s  " UI_CH_MIDDOT "  %s", c.name, WeatherText(c.code));
            text[sizeof(text) - 1] = 0;
            UiTextShadowed(UI_BOLD, 18, 930, 414, COL_TEXT, text, UI_CENTER);
            _snprintf(facts, sizeof(facts) - 1, L("M\xC3\xA1x %d  " UI_CH_MIDDOT "  M\xC3\xADn %d  " UI_CH_MIDDOT "  Humedad %d %%  " UI_CH_MIDDOT "  Viento %d km/h"),
                      wx_shown(c.dayMax[0]), wx_shown(c.dayMin[0]), c.humidity, (int)(c.wind + 0.5f));
            facts[sizeof(facts) - 1] = 0;
            UiText(UI_REGULAR, 13, 930, 440, COL_DIM, facts, UI_CENTER);
            wx_days(&c, 930 - (7 * 74 + 60) * 0.5f, 470, 7, 74, 92, 1);
        }
        else
        {
            dock_icon(s_homeSel, 930, 330, 5.0f, 0, 1);
            UiText(UI_REGULAR, 16, 930, 450, COL_DIM, "El tiempo de tus ciudades", UI_CENTER);
        }
    }
}

// The games of a tab, played last first (up to `max`, s_games indices); the count.
static int tab_recent(int tab, int *idx, int max)
{
    int n = 0, k, j;
    for (k = 0; k < (int)s_games.size(); k++)
    {
        if (!in_tab(s_games[k], tab)) continue;
        if (n == max && s_games[idx[max - 1]].lastPlayed >= s_games[k].lastPlayed) continue;   // full: only a newer one comes in
        for (j = n < max ? n : max - 1; j > 0 && s_games[idx[j - 1]].lastPlayed < s_games[k].lastPlayed; j--) idx[j] = idx[j - 1];
        idx[j] = k;
        if (n < max) n++;
    }
    return n;
}

// The top of the tile styles: the player (LAIKA 64's, else the Xbox profile's) and who is online on the left, the
// time and the weather on the right.
static void home_top(void)
{
    char name[32], t[48];
    int avatar = -1;
    if (!LLMyLaika(name, sizeof(name), &avatar))
    {
        avatar = -1;
        if (XUserGetSigninState(0) == eXUserSigninState_NotSignedIn || XUserGetName(0, name, sizeof(name)) != ERROR_SUCCESS) strcpy(name, "Sin perfil");
    }
    LLAvatar(68, 46, 20, avatar, name);
    UiTextShadowed(UI_BOLD, 16, 98, 38, COL_TEXT, name, UI_LEFT);
    if (s_band.ok) _snprintf(t, sizeof(t) - 1, L("%d en l\xC3\xAD" "nea"), s_band.online);
    else _snprintf(t, sizeof(t) - 1, "LAIKA Online");
    t[sizeof(t) - 1] = 0;
    UiCircle(102, 59, 4, s_band.ok ? COL_GREEN : COL_DIM);
    UiTextShadowed(UI_REGULAR, 12, 112, 59, s_band.ok ? D3DCOLOR_ARGB(255, 150, 225, 160) : COL_DIM, t, UI_LEFT);
    home_corner(UI_WIDTH - 48, 44);
}

// A game as a tile: its cover filling it (cut to fit), its name over a dark foot when `named`.
static void game_tile(const Game &g, float x, float y, float w, float h, int named)
{
    CoverTex *c = cover_find(g.titleId);
    if (c && c->tex && c->w && c->h)
    {
        // cut to the tile's shape from under the box's top band ("XBOX 360": cut through the middle, a sliver of it
        // showed at the top of every tile; 0.115 still left a green line on some boxes)
        const float band = 0.13f, cw = (float)c->w, chh = (float)c->h * (1.0f - band), ta = w / h;
        float u0 = 0, u1 = 1, v0 = band, v1 = 1;
        if (cw / chh < ta) { const float rh = cw / ta / c->h; v0 = band + ((1.0f - band) - rh) * 0.5f; v1 = v0 + rh; }
        else { const float rw = chh * ta / cw; u0 = (1.0f - rw) * 0.5f; u1 = u0 + rw; }
        UiImagePart(c->tex, x, y, w, h, u0, v0, u1, v1, D3DCOLOR_ARGB(255, 255, 255, 255));
    }
    else draw_cover(g, x, y, w, h, 0, 0);
    if (named)
    {
        char fit[96];
        UiRoundRect(x, y + h * 0.5f, w, h * 0.5f, 0, D3DCOLOR_ARGB(0, 0, 0, 0), D3DCOLOR_ARGB(210, 0, 0, 0));
        UiTextFit(UI_BOLD, 15, w - 24, g.name, fit, sizeof(fit));
        UiText(UI_BOLD, 15, x + 12, y + h - 18, COL_TEXT, fit, UI_LEFT);
    }
}

// The chosen tile: a white frame around it.
static void tile_ring(float x, float y, float w, float h)
{
    UiRoundRing(x - 7, y - 7, w + 14, h + 14, 3, 4, D3DCOLOR_ARGB(255, 255, 255, 255));
}

// LAIKA Online's tile: messages not read and friendships asked, a pink count at its top right corner (x, cy).
static void thin_arc(float cx, float cy, float r, float a0, float a1, float thick, D3DCOLOR c)
{
    const int n = 12;
    int k;
    for (k = 0; k < n; k++)
    {
        const float t0 = (a0 + (a1 - a0) * k / n) * 3.14159265f / 180, t1 = (a0 + (a1 - a0) * (k + 1) / n) * 3.14159265f / 180;
        UiLine(cx + r * cosf(t0), cy + r * sinf(t0), cx + r * cosf(t1), cy + r * sinf(t1), thick, c);
    }
}

static void social_dot(float x, float cy)
{
    const int n = SocialPending();
    char t[8];
    float w;
    if (!n) return;
    _snprintf(t, sizeof(t) - 1, n > 99 ? "99+" : "%d", n);
    t[sizeof(t) - 1] = 0;
    w = UiTextWidth(UI_BOLD, 12, t) + 14;
    if (w < 22) w = 22;
    UiRoundRect(x - w, cy - 11, w, 22, 11, D3DCOLOR_ARGB(255, 255, 92, 130), D3DCOLOR_ARGB(255, 255, 92, 130));
    UiText(UI_BOLD, 12, x - w * 0.5f, cy, COL_TEXT, t, UI_CENTER);
}

// ---- Style "Canales": a row per section (its tile, then its games played last first), the chosen game's picture
// behind; up / down the section, left / right the game ----
#define CHAN_MAX 40
#define CHAN_ROWS (DOCK_COUNT + 1)   // "Seguir jugando", then the sections
static int s_chanPos[CHAN_ROWS];   // each row's chosen place (0 a section's tile, then its games; "Seguir jugando" from 1)
static int s_chanRowSel = 0;   // (it opens on "Seguir jugando"; with nothing played, the first section)

// The section chosen in the home's style (its symbol moves): Canales' row, Mosaico's tile, the others' s_homeSel.
static int dock_chosen(void)
{
    if (g_settings.homeStyle == HOME_CHANNELS) return s_chanRowSel >= 1 ? s_chanRowSel - 1 : -1;
    if (g_settings.homeStyle == HOME_TILES) return s_tileDock;
    if (g_settings.homeStyle == HOME_X360) return s_pivDock;
    return s_homeSel;
}
static float s_chanScroll;
// The glides: the rows (toward s_homeSel), each row's covers, the white frame along the row; when the chosen one
// last changed (the text above fades in).
static float s_chanRowPos = 0, s_chanRowScroll[CHAN_ROWS], s_chanRing;
static float s_chanInfoAt;
static int s_chanLastRow = -1, s_chanLastPos = -1;

static int chan_games(int row, int *idx);

// One row at `d` rows from the chosen one (fractional while gliding): 0 big under the words, 1 small peeking under
// it, -1 gone up; faded out beyond. Row 0 "Seguir jugando" (wide cards), the others a section (its tile, its covers).
static void chan_row(int row, float d, int chosen)
{
    int idx[CHAN_MAX], n = chan_games(row, idx), k;
    const int wide = row == 0;
    const float t = d < 0 ? 0.0f : d > 1 ? 1.0f : d, h = 150 - 98 * t, cw = wide ? h * 1.893f : h * 0.711f, step = cw + (wide ? 16 : 12);
    const float y = 386 + d * 202, a = d < 0 ? 1.0f + d : d > 1 ? 2.0f - d : 1.0f, x0 = wide ? 48.0f : 196.0f;
    const float target = s_chanPos[row] > (wide ? 3 : 7) ? (float)(s_chanPos[row] - (wide ? 3 : 7)) : 0.0f;
    char text[96];
    if (a <= 0.01f) return;
    s_chanRowScroll[row] += (target - s_chanRowScroll[row]) * 0.22f;
    if (fabsf(target - s_chanRowScroll[row]) < 0.01f) s_chanRowScroll[row] = target;
    shift_push(0, 0, a);
    UiTextShadowed(UI_BOLD, 17, 48, y - 18, chosen ? COL_TEXT : D3DCOLOR_ARGB(255, 210, 214, 224), wide ? "Seguir jugando" : s_dockNames[row - 1], UI_LEFT);
    for (k = 0; k < n; k++)
    {
        const Game &g = s_games[idx[k]];
        const float x = x0 + (k - s_chanRowScroll[row]) * step;
        if (x < x0 - 6 || x > UI_WIDTH) continue;
        if (wide)
        {
            // (proto_seguir A) the game's fan art filling the card, fading in; without one, its picture whole and
            // centred over itself made big and dark (a logo or an app's picture no longer cut); the name and how long
            // ago over a dark foot
            const int th = thumb_find(g.titleId);
            CoverTex *cv = cover_find(g.titleId);
            UiRoundRect(x, y, cw, h, 0, D3DCOLOR_ARGB(255, 30, 34, 44), D3DCOLOR_ARGB(255, 16, 18, 26));
            if (th >= 0 && s_thumb[th].state == TH_HAVE)
            {
                float in = (UiTime() - s_thumb[th].at) / 0.4f;
                if (in > 1) in = 1;
                UiImageFill(s_thumb[th].tex, x, y, cw, h, 0, (float)s_thumb[th].w, (float)s_thumb[th].h, D3DCOLOR_ARGB((int)(255 * in), 255, 255, 255));
            }
            else if (th >= 0 && s_thumb[th].state == TH_NONE && cv && cv->tex && cv->w && cv->h)
            {
                const float ih = h - 16, iw = ih * cv->w / cv->h > cw - 16 ? cw - 16 : ih * cv->w / cv->h, ih2 = iw * cv->h / cv->w;
                UiImageFill(cv->tex, x, y, cw, h, 0, (float)cv->w, (float)cv->h, D3DCOLOR_ARGB(255, 90, 90, 96));
                UiRect(x, y, cw, h, D3DCOLOR_ARGB(110, 0, 0, 0));
                UiImage(cv->tex, x + (cw - iw) * 0.5f, y + 8 + (ih - ih2) * 0.5f, iw, ih2, 4, D3DCOLOR_ARGB(255, 255, 255, 255));
            }
            UiRoundRect(x, y + h * 0.45f, cw, h * 0.55f, 0, D3DCOLOR_ARGB(0, 0, 0, 0), D3DCOLOR_ARGB(225, 0, 0, 0));
            if (t < 0.5f)
            {
                char ago[32];
                UiTextFit(UI_BOLD, 14, cw - 24, g.name, text, sizeof(text));
                UiText(UI_BOLD, 14, x + 12, y + h - 34, COL_TEXT, text, UI_LEFT);
                format_ago(g.lastPlayed, ago, sizeof(ago));
                UiText(UI_REGULAR, 11, x + 12, y + h - 16, D3DCOLOR_ARGB(255, 200, 206, 220), ago, UI_LEFT);
            }
            else
            {
                UiTextFit(UI_BOLD, 12, cw - 16, g.name, text, sizeof(text));
                UiText(UI_BOLD, 12, x + 8, y + h - 12, COL_TEXT, text, UI_LEFT);
            }
        }
        else game_tile(g, x, y, cw, h, 0);
    }
    if (!wide && row - 1 == DOCK_WEATHER && t < 0.5f)
    {
        // Clima's row: the next days as its cards
        WeatherCity c;
        if (home_wx(&c)) wx_days(&c, x0, y, 7, cw, h, 1);
    }
    if (!wide)
    {
        UiRect(48, y, 136, h, UiAlpha(s_dockCols[row - 1], 1.0f - 0.15f * t));
        dock_icon(row - 1, 116, y + h * 0.42f, 2.2f - 0.9f * t, 0, 1);
        if (t < 0.5f) UiText(UI_BOLD, 13, 60, y + h - 18, COL_TEXT, s_dockTabs[row - 1] >= 0 ? "Ver todos" : "Abrir", UI_LEFT);
    }
    if (chosen)
    {
        // the white frame glides along the row to the chosen place
        const float ring = s_chanRing;
        if (!wide && ring < 0.5f) tile_ring(48, y, 136, h);
        else tile_ring(x0 + (ring - 1 - s_chanRowScroll[row]) * step, y, cw, h);
    }
    shift_pop();
}

static int chan_games(int row, int *idx)
{
    if (row == 0)
    {
        // the games played, last first
        int k, n = tab_recent(TAB_ALL, idx, CHAN_MAX);
        for (k = 0; k < n && s_games[idx[k]].lastPlayed; k++) {}
        return k;
    }
    return s_dockTabs[row - 1] >= 0 ? tab_recent(s_dockTabs[row - 1], idx, CHAN_MAX) : 0;
}

// The game chosen in "Canales" (a section's tile chosen: its last played), NULL none.
static Game *chan_game(int any)
{
    int idx[CHAN_MAX], n = chan_games(s_chanRowSel, idx), pos = s_chanPos[s_chanRowSel];
    if (pos > n) pos = n;
    if (pos > 0) return &s_games[idx[pos - 1]];
    return any && n ? &s_games[idx[0]] : NULL;
}

// Style "Canales": the chosen game's picture over the whole screen, its name and words big on the left with its
// buttons; under them "Seguir jugando" (wide cards) and a row per section, gliding up and down.
// A row of Canales shown: "Seguir jugando", and the sections not hidden.
static int chan_row_shown(int row) { return row == 0 || dock_shown(row - 1); }
// Its place among the rows shown (the glide and the rows' heights go by it).
static int chan_vis(int row)
{
    int k, v = 0;
    for (k = 0; k < row; k++)
        if (chan_row_shown(k)) v++;
    return v;
}
// The chosen row on one shown, from minRow.
static void chan_row_fix(int minRow)
{
    int k;
    if (s_chanRowSel < minRow) s_chanRowSel = minRow;
    if (chan_row_shown(s_chanRowSel)) return;
    for (k = minRow; k < CHAN_ROWS; k++)
        if (chan_row_shown(k)) { s_chanRowSel = k; return; }
}

static void home_draw_channels(void)
{
    int idx[CHAN_MAX], n, k, pos;
    chan_row_fix(chan_games(0, idx) ? 0 : 1);   // (a section just hidden)
    const int row = s_chanRowSel;
    char text[200], fit[160], ago[32];
    Game *g;
    float target;
    WeatherCity wxc;
    home_veil(0, 820, 0, UI_HEIGHT, 225);
    UiRoundRect(-HOME_BLEED, -HOME_BLEED, UI_WIDTH + HOME_BLEED * 2, 110 + HOME_BLEED, 0, D3DCOLOR_ARGB(190, 4, 6, 12), D3DCOLOR_ARGB(0, 4, 6, 12));
    UiRoundRect(-HOME_BLEED, 360, UI_WIDTH + HOME_BLEED * 2, UI_HEIGHT - 360 + HOME_BLEED, 0, D3DCOLOR_ARGB(0, 4, 6, 12), D3DCOLOR_ARGB(250, 4, 6, 12));
    draw_header("Inicio", 0, 1);
    n = chan_games(row, idx);
    if (s_chanPos[row] > n) s_chanPos[row] = n;
    if (row == 0 && s_chanPos[0] < 1 && n) s_chanPos[0] = 1;
    pos = s_chanPos[row];
    g = pos > 0 ? &s_games[idx[pos - 1]] : NULL;
    if (row != s_chanLastRow || pos != s_chanLastPos)
    {
        if (row != s_chanLastRow) s_chanRing = (float)pos;
        s_chanLastRow = row;
        s_chanLastPos = pos;
        s_chanInfoAt = UiTime();
    }
    {
        const float in = (UiTime() - s_chanInfoAt) / 0.25f;
        target = in > 1 ? 1.0f : in;
        shift_push(-30 * (1.0f - target) * (1.0f - target), 0, target);   // (over the style's own rising in, home_draw)
    }
    // the words: its platform, its name big, its facts, a line of its description, its buttons
    if (g)
    {
        const SsInfo *in = game_info(g);
        const char *desc = in ? SsDescription(in, SettingsDescLang(&g_settings)) : "";
        UiTextShadowed(UI_BOLD, 13, 48, 150, D3DCOLOR_ARGB(255, 150, 210, 120), L(s_catNames[g->cat]), UI_LEFT);
        UiTextFit(UI_BOLD, 52, 760, g->name, fit, sizeof(fit));
        UiTextShadowed(UI_BOLD, 52, 48, 192, COL_TEXT, fit, UI_LEFT);
        info_meta(g, in, text, sizeof(text));
        format_ago(g->lastPlayed, ago, sizeof(ago));
        if (g->lastPlayed) { strncat(text, "  " UI_CH_MIDDOT "  ", sizeof(text) - strlen(text) - 1); strncat(text, ago, sizeof(text) - strlen(text) - 1); }
        UiTextFit(UI_REGULAR, 15, 760, text, fit, sizeof(fit));
        UiTextShadowed(UI_REGULAR, 15, 48, 238, D3DCOLOR_ARGB(255, 220, 224, 232), fit, UI_LEFT);
        if (desc && desc[0])
        {
            UiTextFit(UI_REGULAR, 14, 740, desc, fit, sizeof(fit));
            UiTextShadowed(UI_REGULAR, 14, 48, 266, COL_DIM, fit, UI_LEFT);
        }
        home_button(home_button(48, 292, "A", COL_GREEN, "Jugar", 1), 292, "Y", D3DCOLOR_ARGB(255, 230, 190, 60), "Detalles", 0);
    }
    else if (row - 1 == DOCK_WEATHER && home_wx(&wxc))
    {
        UiTextShadowed(UI_BOLD, 13, 48, 150, D3DCOLOR_ARGB(255, 120, 200, 230), "CLIMA", UI_LEFT);
        wx_now(&wxc, 40, 214, 86, 0);
        home_button(48, 292, "A", COL_GREEN, "Ver el pron\xC3\xB3stico", 1);
    }
    else
    {
        dock_sub(row - 1, text, sizeof(text));
        UiTextShadowed(UI_BOLD, 52, 48, 192, COL_TEXT, s_dockNames[row - 1], UI_LEFT);
        UiTextShadowed(UI_REGULAR, 15, 48, 238, D3DCOLOR_ARGB(255, 220, 224, 232), text, UI_LEFT);
        home_button(48, 292, "A", COL_GREEN, s_dockTabs[row - 1] >= 0 ? "Ver todos" : "Abrir", 1);
    }
    shift_pop();
    // the rows glide: the chosen one under the words, the next one peeking, the one before going up
    s_chanRowPos += (chan_vis(row) - s_chanRowPos) * 0.2f;
    if (fabsf(chan_vis(row) - s_chanRowPos) < 0.002f) s_chanRowPos = (float)chan_vis(row);
    s_chanRing += (pos - s_chanRing) * 0.3f;
    if (fabsf(pos - s_chanRing) < 0.01f) s_chanRing = (float)pos;
    for (k = CHAN_ROWS - 1; k >= 0; k--)
    {
        const float d = chan_vis(k) - s_chanRowPos;
        int tmp[CHAN_MAX];
        if (!chan_row_shown(k) || (k == 0 && !chan_games(0, tmp))) continue;
        if (d > -1.0f && d < 2.0f) chan_row(k, d, k == row);
    }
    UiRoundRect(-HOME_BLEED, 600, UI_WIDTH + HOME_BLEED * 2, 50, 0, D3DCOLOR_ARGB(0, 4, 6, 12), D3DCOLOR_ARGB(235, 4, 6, 12));
}

static int home_input_channels(IDirect3DDevice9 *dev, WORD b)
{
    int idx[CHAN_MAX], n, minRow = 0, k;
    if (!chan_games(0, idx)) minRow = 1;   // (nothing played yet: no "Seguir jugando")
    chan_row_fix(minRow);
    if (b & XINPUT_GAMEPAD_DPAD_DOWN)
        for (k = s_chanRowSel + 1; k < CHAN_ROWS; k++)
            if (chan_row_shown(k)) { s_chanRowSel = k; break; }
    if (b & XINPUT_GAMEPAD_DPAD_UP)
        for (k = s_chanRowSel - 1; k >= minRow; k--)
            if (chan_row_shown(k)) { s_chanRowSel = k; break; }
    n = chan_games(s_chanRowSel, idx);
    if ((b & XINPUT_GAMEPAD_DPAD_RIGHT) && s_chanPos[s_chanRowSel] < n) s_chanPos[s_chanRowSel]++;
    if ((b & XINPUT_GAMEPAD_DPAD_LEFT) && s_chanPos[s_chanRowSel] > (s_chanRowSel == 0 ? 1 : 0)) s_chanPos[s_chanRowSel]--;
    if (s_chanPos[s_chanRowSel] > 0 && s_chanPos[s_chanRowSel] <= n)
    {
        Game *g = &s_games[idx[s_chanPos[s_chanRowSel] - 1]];
        if (b & XINPUT_GAMEPAD_A) { launch(dev, g); return SCR_HOME; }
        if (b & XINPUT_GAMEPAD_Y) return home_details(g);
        return SCR_HOME;
    }
    if (!(b & XINPUT_GAMEPAD_A) || s_chanRowSel == 0) return SCR_HOME;
    return home_open_dock(s_chanRowSel - 1);
}

// ---- Style "Mosaico": the game played last big and tall on the left (its picture, facts and buttons); on the right
// LAIKA Online above and the sections as coloured tiles, three by two; the D-pad goes from tile to tile ----
enum { HT_GAME = 0, HT_DOCK, HT_ONLINE };
struct HomeTile { float x, y, w, h; int kind, arg; };
static int s_tileSel;

// The tiles where they are now; the count: the last game big, LAIKA Online, the sections (3 x 2).
static int tiles_layout(HomeTile *t)
{
    const float rx = 796, rw = UI_WIDTH - 48 - rx, gap = 12, cw = (rw - gap * 2) / 3, ch = (338 - gap * 2) / 3;
    Game *last = home_game();   // (the one the background shows)
    int idx[1], c = 0, k;
    if (last || tab_recent(TAB_ALL, idx, 1))
    {
        HomeTile h = { 48, 110, rx - 16 - 48, 500, HT_GAME, last ? (int)(last - &s_games[0]) : idx[0] };
        t[c++] = h;
    }
    const int online = dock_shown(DOCK_CHAT);   // (LAIKA Online hidden in START > Interfaz: no tile, the sections up)
    const float sy = online ? 272.0f : 110.0f, sh = online ? 338.0f : 500.0f;
    if (online)
    {
        HomeTile h = { rx, 110, rw, 148, HT_ONLINE, 0 };
        t[c++] = h;
    }
    {
        // the sections shown, three a row; the last row's shared out among the ones it has (all eight: LAIKA Media and
        // the chat half of the third row each, as before)
        int dv[DOCK_COUNT], dn = dock_list(dv), j, m2 = 0;
        for (j = 0; j < dn; j++) if (dv[j] != DOCK_CHAT) dv[m2++] = dv[j];   // (LAIKA Online: its own tile above)
        if (m2) dn = m2;
        const int rows = (dn + 2) / 3;
        const float rh = (sh - gap * (rows - 1)) / rows;
        (void)cw; (void)ch;
        for (k = 0; k < dn; k++)
        {
            const int row = k / 3, m = dn - row * 3 < 3 ? dn - row * 3 : 3;
            const float tw = (rw - gap * (m - 1)) / m;
            HomeTile h = { rx + (k % 3) * (tw + gap), sy + row * (rh + gap), tw, rh, HT_DOCK, dv[k] };
            t[c++] = h;
        }
    }
    return c;
}

static void *s_heroTex;                // the big tile's picture last drawn, and when it changed (it fades in)
static float s_heroAt;
static DWORD s_heroGame;               // the big tile's game, and since when (its picture awaited: no cover meanwhile)
static float s_heroWait;

// The big tile's picture (Xbox 360's and Mosaico's homes): fading in over the one before (the background's one fading
// out, or the fan art), else over a plain dark card while it loads - its cover only when no picture came after a while
// (no cover flashing between two pictures, nor while a tab's picture loads).
static void hero_picture(const Game &g, float x, float y, float w, float h, float r)
{
    IDirect3DTexture9 *pic = NULL, *under = NULL;
    float pw = 0, ph = 0, uw = 0, uh = 0, fade;
    art_want(g.titleId);
    if (g.titleId != s_heroGame) { s_heroGame = g.titleId; s_heroWait = UiTime(); }
    if (s_bg.tex && s_bg.titleId == g.titleId && s_bg.mode == BG_PICTURE)
    {
        pic = s_bg.tex; pw = (float)s_bg.w; ph = (float)s_bg.h;
        if (s_bgOld.tex && s_bgOld.titleId == g.titleId && s_bgOld.mode == BG_PICTURE) { under = s_bgOld.tex; uw = (float)s_bgOld.w; uh = (float)s_bgOld.h; }
        else if (s_art.tex && s_art.titleId == g.titleId) { under = s_art.tex; uw = (float)s_art.w; uh = (float)s_art.h; }
    }
    else if (s_art.tex && s_art.titleId == g.titleId) { pic = s_art.tex; pw = (float)s_art.w; ph = (float)s_art.h; }
    if (pic != s_heroTex) { s_heroTex = pic; s_heroAt = UiTime(); }
    fade = (UiTime() - s_heroAt) / (under ? 0.45f : 0.6f);
    if (fade > 1) fade = 1;
    UiRoundRect(x, y, w, h, r, D3DCOLOR_ARGB(255, 30, 34, 44), D3DCOLOR_ARGB(255, 16, 18, 26));
    if (under && fade < 1) UiImageFill(under, x, y, w, h, r, uw, uh, D3DCOLOR_ARGB(255, 255, 255, 255));
    else if (!pic)
    {
        const float ca = (UiTime() - s_heroWait - 1.2f) / 0.4f;
        if (ca > 0)
        {
            shift_push(0, 0, ca > 1 ? 1.0f : ca);
            cover_tile(g, x, y, w, h, r);
            shift_pop();
        }
    }
    if (pic) UiImageFill(pic, x, y, w, h, r, pw, ph, D3DCOLOR_ARGB((int)(255 * fade * fade * (3 - 2 * fade)), 255, 255, 255));
}

static void home_draw_tiles(void)
{
    HomeTile t[16];
    const int n = tiles_layout(t);
    int k;
    char text[96], ago[32];
    WeatherCity wxc;
    int wxHave, wxOn;
    UiRect(-HOME_BLEED, -HOME_BLEED, UI_WIDTH + HOME_BLEED * 2, UI_HEIGHT + HOME_BLEED * 2, D3DCOLOR_ARGB(50, 8, 10, 16));
    draw_header("Inicio", 0, 1);
    if (s_tileSel >= n) s_tileSel = n - 1;
    wxHave = home_wx(&wxc);
    wxOn = wxHave && t[s_tileSel].kind == HT_DOCK && t[s_tileSel].arg == DOCK_WEATHER;
    s_tileDock = t[s_tileSel].kind == HT_DOCK ? t[s_tileSel].arg : -1;
    for (k = 0; k < n; k++)
    {
        const HomeTile &h = t[k];
        float dy;
        const float a = slot_in(k, &dy);
        shift_push(0, dy, a);
        if (h.kind == HT_GAME && wxOn)
        {
            // Clima chosen: the big card is the weather now and the next days
            UiRoundRect(h.x, h.y, h.w, h.h, UiPanelRadius(6), D3DCOLOR_ARGB(235, 25, 70, 120), D3DCOLOR_ARGB(235, 14, 36, 66));
            UiText(UI_BOLD, 12, h.x + 22, h.y + 28, D3DCOLOR_ARGB(255, 200, 226, 240), "CLIMA", UI_LEFT);
            wx_now(&wxc, h.x + 18, h.y + 130, 96, 0);
            wx_days(&wxc, h.x + 22, h.y + h.h - 160, 5, (h.w - 44 - 40) / 5, 130, 1);
        }
        else if (h.kind == HT_GAME)
        {
            const Game &g = s_games[h.arg];
            // the last game: its picture (fading in, as Xbox 360's), "Seguir jugando", its name, its facts, its buttons
            hero_picture(g, h.x, h.y, h.w, h.h, UiPanelRadius(6));
            UiRoundRect(h.x, h.y, h.w, 70, 0, D3DCOLOR_ARGB(150, 0, 0, 0), D3DCOLOR_ARGB(0, 0, 0, 0));
            UiRoundRect(h.x, h.y + h.h * 0.45f, h.w, h.h * 0.55f, 0, D3DCOLOR_ARGB(0, 0, 0, 0), D3DCOLOR_ARGB(235, 0, 0, 0));
            UiTextShadowed(UI_BOLD, 12, h.x + 22, h.y + 28, D3DCOLOR_ARGB(255, 220, 224, 232), g.lastPlayed ? L("SEGUIR JUGANDO") : L(s_catNames[g.cat]), UI_LEFT);
            UiTextFit(UI_BOLD, 46, h.w - 44, g.name, text, sizeof(text));
            UiTextShadowed(UI_BOLD, 46, h.x + 22, h.y + h.h - 128, COL_TEXT, text, UI_LEFT);
            {
                char meta[200];
                info_meta(&g, game_info(&g), meta, sizeof(meta));
                format_ago(g.lastPlayed, ago, sizeof(ago));
                if (g.lastPlayed) { strncat(meta, "  " UI_CH_MIDDOT "  ", sizeof(meta) - strlen(meta) - 1); strncat(meta, ago, sizeof(meta) - strlen(meta) - 1); }
                UiTextFit(UI_REGULAR, 14, h.w - 44, meta, text, sizeof(text));
                UiTextShadowed(UI_REGULAR, 14, h.x + 22, h.y + h.h - 88, D3DCOLOR_ARGB(255, 220, 224, 232), text, UI_LEFT);
            }
            home_button(home_button(h.x + 22, h.y + h.h - 64, "A", COL_GREEN, "Jugar", 1), h.y + h.h - 64, "Y", D3DCOLOR_ARGB(255, 230, 190, 60), "Detalles", 0);
        }
        else if (h.kind == HT_DOCK)
        {
            UiRoundRect(h.x, h.y, h.w, h.h, UiPanelRadius(6), s_dockCols[h.arg], s_dockCols[h.arg]);
            if (h.arg == DOCK_WEATHER && wxHave)
            {
                // Clima's tile alive: the weather's picture and the temperature
                WeatherIconAnim(wxc.code, wxc.isDay, h.x + h.w * 0.5f - 24, h.y + 38, 15, 1.0f, UiTime(), 1.0f);
                WeatherTempDraw(UI_BOLD, 28, h.x + h.w * 0.5f + 2, h.y + 40, COL_TEXT, wxc.temp, UI_LEFT);
            }
            else if (h.w > h.h * 1.6f) dock_icon(h.arg, h.x + h.w - 44, h.y + h.h * 0.5f - 8, 1.7f, 0, 1);   // (Ver y escuchar, wide)
            else dock_icon(h.arg, h.x + h.w * 0.5f, h.y + 40, 1.6f, 0, 1);
            UiText(UI_BOLD, 14, h.x + 12, h.y + h.h - 30, COL_TEXT, s_dockNames[h.arg], UI_LEFT);
            dock_sub(h.arg, text, sizeof(text));
            if (text[0]) UiText(UI_REGULAR, 11, h.x + 12, h.y + h.h - 12, D3DCOLOR_ARGB(240, 255, 255, 255), text, UI_LEFT);
        }
        else
        {
            // LAIKA Online: who is connected and what they play
            int u;
            UiRoundRect(h.x, h.y, h.w, h.h, UiPanelRadius(8), D3DCOLOR_ARGB(232, 22, 26, 38), D3DCOLOR_ARGB(232, 18, 21, 32));
            UiText(UI_BOLD, 18, h.x + 20, h.y + 28, COL_TEXT, "LAIKA Online", UI_LEFT);
            social_dot(h.x + h.w - 16, h.y + 28);
            if (s_band.ok) _snprintf(text, sizeof(text) - 1, L("%d en l\xC3\xAD" "nea  " UI_CH_MIDDOT "  %d salas"), s_band.online, s_band.roomCount);
            else _snprintf(text, sizeof(text) - 1, "%s", L("Conectando" UI_CH_ELLIPSIS));
            text[sizeof(text) - 1] = 0;
            UiCircle(h.x + 24, h.y + 52, 4, s_band.ok ? COL_GREEN : COL_DIM);
            UiText(UI_REGULAR, 12, h.x + 34, h.y + 52, COL_DIM, text, UI_LEFT);
            for (u = 0; s_band.ok && u < s_band.users && u < 2 && 92 + u * 50 + 20 < h.h; u++)
            {
                const OnlineUser &ou = s_band.user[u];
                const float uy = h.y + 92 + u * 50.0f;
                LLAvatar(h.x + 36, uy, 16, ou.avatar, ou.name);
                UiTextFit(UI_BOLD, 13, h.w - 80, ou.name, text, sizeof(text));
                UiText(UI_BOLD, 13, h.x + 62, uy - 8, COL_TEXT, text, UI_LEFT);
                UiTextFit(UI_REGULAR, 11, h.w - 80, ou.status[0] ? ou.status : ou.inRoom ? L("En una sala") : L("En el lobby"), text, sizeof(text));
                UiText(UI_REGULAR, 11, h.x + 62, uy + 10, COL_DIM, text, UI_LEFT);
            }
            if (s_band.ok && !s_band.users) UiText(UI_REGULAR, 12, h.x + 20, h.y + 96, COL_DIM, "Nadie conectado ahora", UI_LEFT);
        }
        shift_pop();
        if (k == s_tileSel)
        {
            float gx = h.x, gy = h.y, gw = h.w, gh = h.h;
            GlideRect(0x83, &gx, &gy, &gw, &gh);
            tile_ring(gx, gy, gw, gh);
        }
    }
}

// The D-pad from tile to tile: the nearest one that way (straight ahead counts more than sideways).
static int tiles_move(const HomeTile *t, int n, int cur, int dx, int dy)
{
    const float cx = t[cur].x + t[cur].w * 0.5f, cy = t[cur].y + t[cur].h * 0.5f;
    float best = 1e9f;
    int k, to = cur;
    for (k = 0; k < n; k++)
    {
        float ahead, side;
        if (k == cur) continue;
        if (dx > 0) ahead = t[k].x - (t[cur].x + t[cur].w);
        else if (dx < 0) ahead = t[cur].x - (t[k].x + t[k].w);
        else if (dy > 0) ahead = t[k].y - (t[cur].y + t[cur].h);
        else ahead = t[cur].y - (t[k].y + t[k].h);
        if (ahead < -2) continue;
        side = dx ? fabsf(t[k].y + t[k].h * 0.5f - cy) : fabsf(t[k].x + t[k].w * 0.5f - cx);
        if (ahead + side * 1.5f < best) { best = ahead + side * 1.5f; to = k; }
    }
    return to;
}

static int home_input_tiles(IDirect3DDevice9 *dev, WORD b)
{
    HomeTile t[16];
    const int n = tiles_layout(t);
    if (s_tileSel >= n) s_tileSel = n - 1;
    if (b & XINPUT_GAMEPAD_DPAD_RIGHT) s_tileSel = tiles_move(t, n, s_tileSel, 1, 0);
    if (b & XINPUT_GAMEPAD_DPAD_LEFT) s_tileSel = tiles_move(t, n, s_tileSel, -1, 0);
    if (b & XINPUT_GAMEPAD_DPAD_DOWN) s_tileSel = tiles_move(t, n, s_tileSel, 0, 1);
    if (b & XINPUT_GAMEPAD_DPAD_UP) s_tileSel = tiles_move(t, n, s_tileSel, 0, -1);
    if (t[s_tileSel].kind == HT_GAME)
    {
        Game *g = &s_games[t[s_tileSel].arg];
        if (b & XINPUT_GAMEPAD_A) { launch(dev, g); return SCR_HOME; }
        if (b & XINPUT_GAMEPAD_Y) return home_details(g);
        return SCR_HOME;
    }
    if (!(b & XINPUT_GAMEPAD_A)) return SCR_HOME;
    if (t[s_tileSel].kind == HT_ONLINE) { OnlineRefresh(); SocialWantTab(SOC_ONLINE); s_toolBack = SCR_HOME; return SCR_ONLINE; }   // (Social on its online players tab)
    return home_open_dock(t[s_tileSel].arg);
}

// ---- Style "Xbox 360" (proto_vista_360 C): tabs across the top - Inicio, then each section shown - and under the
// chosen one its tiles: a big one, squares two high, its games; the tiles go on to the right (the row glides) ----
// (the Xbox 360 style's own tiles: a section's whole list, the search; LAIKA Online's general chat, a tab of its page
// (arg SOC_*), the account; Clima's other cities (arg: the city); LAIKA Media's parts (arg MT_*))
enum { HT_ALL = HT_ONLINE + 1, HT_SEARCH, HT_CHATT, HT_SOC, HT_ACCOUNT, HT_WX, HT_MEDIA, HT_FAVS };   // HT_FAVS: Inicio's favourites, one at a time
enum { MT_PLUTO = 0, MT_TV, MT_RADIO, MT_FILES, MT_HUB, MT_COUNT };
#define PIV_MAX (DOCK_COUNT + 1)
#define PIV_TILES 24
static int s_pivSel, s_pivTile;
static float s_pivScroll, s_pivTabScroll;
static int s_pivSlideDir;              // the tiles come in from the right (1) or the left (-1) after LB / RB
static float s_pivSlideAt = -10.0f;    // ... since then (UiTime)
static int s_favShow;                  // Inicio's favourites tile: the one shown, since when (it slides on to the next)
static float s_favAt;
#define X360_GREEN D3DCOLOR_ARGB(255, 16, 124, 16)   // the original dashboard's tiles (proto_x360_limpio B)

// The tabs: -1 Inicio, then the sections shown (DOCK_*); the count.
static int piv_list(int *out)
{
    int dv[DOCK_COUNT], dn = dock_list(dv), k;
    out[0] = -1;
    for (k = 0; k < dn; k++) out[k + 1] = dv[k];
    return dn + 1;
}

// The chosen tab's tiles, in the row's own coordinates (x past the screen's right edge: further along); the count.
static int piv_layout(HomeTile *t)
{
    // the grid (proto_dash360_acomodo): from the margin at 48 to the one at 1232, gaps of 12; the big tile the left half,
    // the squares in the right half two high (Inicio: under LAIKA Online across), going on to the right past 1232
    const float top = 168, bot = 604, gap = 12, bigW = 584, R0 = 48 + bigW + gap, cw = (UI_WIDTH - 48 - R0 - gap * 2) / 3;
    const float onH = 128;
    int pv[PIV_MAX], pn = piv_list(pv), c = 0, idx[PIV_TILES], n, k, cell = 0;
    int dock;
    float cy0 = top, ch = (bot - top - gap) / 2;
    if (s_pivSel >= pn) s_pivSel = pn - 1;
    dock = pv[s_pivSel];
    // a tile in the squares' grid: two high, going right
#define PIV_CELL(kind_, arg_) do { HomeTile h_ = { R0 + (cell / 2) * (cw + gap), cy0 + (cell % 2) * (ch + gap), cw, ch, kind_, arg_ }; t[c++] = h_; cell++; } while (0)
    if (dock < 0)
    {
        // Inicio (proto_paneles_pequenos P1): the game played last 16:9 in the middle; Favoritos and Buscar small on
        // its left, LAIKA Online and the weather small on its right - one block, centred, the wallpaper around it
        // (LAIKA Online or Clima hidden in START > Interfaz: the other one the column's whole height; both, no column)
        const int on = dock_shown(DOCK_CHAT), wx = dock_shown(DOCK_WEATHER);
        const float hw = 640, hh = 360, g = 12, sq = (hh - g) / 2, bw = sq + hw + g + (on || wx ? sq + g : 0), x0 = (UI_WIDTH - bw) / 2, y0 = 214;
        Game *last = home_game();
        int rec[1], nr = tab_recent(TAB_ALL, rec, 1);
        {
            HomeTile h = { x0, y0, sq, sq, HT_FAVS, 0 };
            t[c++] = h;
        }
        {
            HomeTile h = { x0, y0 + sq + g, sq, sq, HT_SEARCH, 1 };
            t[c++] = h;
        }
        if (last || nr)
        {
            HomeTile h = { x0 + sq + g, y0, hw, hh, HT_GAME, last ? (int)(last - &s_games[0]) : rec[0] };
            t[c++] = h;
        }
        if (on)
        {
            HomeTile h = { x0 + sq + g * 2 + hw, y0, sq, wx ? sq : hh, HT_ONLINE, 3 };   // (3: Inicio's card)
            t[c++] = h;
        }
        if (wx)
        {
            HomeTile h = { x0 + sq + g * 2 + hw, on ? y0 + sq + g : y0, sq, on ? sq : hh, HT_WX, 0x100 };   // (0x100: Inicio's sky, the main city)
            t[c++] = h;
        }
        (void)bigW; (void)R0; (void)cw; (void)onH; (void)cy0; (void)ch; (void)cell; (void)top; (void)bot; (void)pn; (void)pv; (void)k; (void)idx; (void)n;
        return c;
    }
    if (s_dockTabs[dock] >= 0)
    {
        // a section with games: its game played last big, its whole list, the search, then its other games
        n = dock_recent(dock, idx, PIV_TILES - 3);
        {
            HomeTile h = { 48, top, bigW, bot - top, n ? HT_GAME : HT_DOCK, n ? idx[0] : dock };
            t[c++] = h;
        }
        {
            // (proto_x360tab A) the whole list and the search as two slim buttons over the games; the games 3 across
            const float bw = (cw * 3 + gap) / 2, bh = 44;
            HomeTile all = { R0, top, bw, bh, HT_ALL, s_dockTabs[dock] }, se = { R0 + bw + gap, top, bw, bh, HT_SEARCH, 0 };
            t[c++] = all;
            t[c++] = se;
            cy0 = top + bh + gap;
            ch = (bot - cy0 - gap) / 2;
        }
        for (k = 1; k < n && c < PIV_TILES; k++) PIV_CELL(HT_GAME, idx[k]);
        return c;
    }
    if (dock == DOCK_CHAT)
    {
        // LAIKA Online (proto_online_chat A): who is on big; the general chat wide and Solicitudes; Bandeja, Amigos,
        // Ranking; Buscar and the account under them
        const float x2 = R0 + cw + gap, x3 = x2 + cw + gap, rh = (bot - top - gap * 2) / 3, y1 = top + rh + gap, y2 = y1 + rh + gap;
        HomeTile big = { 48, top, bigW, bot - top, HT_ONLINE, 1 }, chat = { R0, top, cw * 2 + gap, rh, HT_CHATT, 0 }, req = { x3, top, cw, rh, HT_SOC, SOC_REQ };
        HomeTile in = { R0, y1, cw, rh, HT_SOC, SOC_INBOX }, fr = { x2, y1, cw, rh, HT_SOC, SOC_FRIENDS }, rk = { x3, y1, cw, rh, HT_SOC, SOC_RANK };
        HomeTile se = { R0, y2, cw, rh, HT_SOC, SOC_SEARCH }, ac = { x2, y2, cw, rh, HT_ACCOUNT, 0 };
        t[c++] = big; t[c++] = chat; t[c++] = req; t[c++] = in; t[c++] = fr; t[c++] = rk; t[c++] = se; t[c++] = ac;
        return c;
    }
    {
        // Clima, LAIKA Media: their own tile, big
        HomeTile h = { 48, top, bigW, bot - top, HT_DOCK, dock };
        t[c++] = h;
    }
    if (dock == DOCK_WEATHER)
    {
        // the other cities, a tile each (the big one is the main city's)
        static WeatherCity wc[WEATHER_MAX_CITIES];
        const int nc = WeatherGet(wc);
        for (k = 1; k < nc; k++) PIV_CELL(HT_WX, k);
    }
    if (dock == DOCK_MEDIA)
        for (k = 0; k < MT_COUNT; k++) PIV_CELL(HT_MEDIA, k);
#undef PIV_CELL
    return c;
}

// A tab's name as the Xbox 360 style shows it: lower case ("inicio", "xbox 360", "vídeo y apps").
static const char *piv_name(int dock)
{
    static char out[PIV_MAX][48];
    const char *src = dock < 0 ? L("Inicio") : L(s_dockNames[dock]);
    char *o = out[(dock + 1) % PIV_MAX];
    int i;
    for (i = 0; src[i] && i < 47; i++)
    {
        const unsigned char ch = (unsigned char)src[i];
        o[i] = ch >= 'A' && ch <= 'Z' ? (char)(ch + 32) : (char)ch;
        // (UTF-8's capital letters with accents: Á É Í Ó Ú Ñ -> lower case)
        if (ch == 0xC3 && src[i + 1] >= (char)0x80 && (unsigned char)src[i + 1] <= 0x9E) { o[i++] = (char)0xC3; o[i] = (char)((unsigned char)src[i] + 32); }
    }
    o[i] = 0;
    return o;
}

static void home_draw_x360(void)
{
    HomeTile t[PIV_TILES];
    int pv[PIV_MAX], pn = piv_list(pv), n, k;
    char text[96], ago[32];
    WeatherCity wxc;
    const int wxHave = home_wx(&wxc);
    float want, x;
    UiRect(-HOME_BLEED, -HOME_BLEED, UI_WIDTH + HOME_BLEED * 2, UI_HEIGHT + HOME_BLEED * 2, D3DCOLOR_ARGB(70, 8, 10, 16));
    s_headerMinimal = 1;   // (LAUNCH's header - Laika, the Wi-Fi, the player, who is online, the temperatures - no clock)
    draw_header(NULL, 0, 1);
    s_headerMinimal = 0;
    n = piv_layout(t);
    if (s_pivTile >= n) s_pivTile = n - 1;
    if (s_pivTile < 0) s_pivTile = 0;
    s_pivDock = t[s_pivTile].kind == HT_DOCK ? t[s_pivTile].arg : pv[s_pivSel];
    {
        // the tabs: four at a time, centred under the header (proto_paneles_pequenos P1), the chosen one white; the
        // group glides when the four change; chevrons when there are more on a side
        float tx[PIV_MAX], tw[PIV_MAX], gw = 0, want0;
        const int first = s_pivSel < 3 ? 0 : s_pivSel + 1 >= pn ? (pn - 4 > 0 ? pn - 4 : 0) : s_pivSel - 2;
        const int last = first + 4 < pn ? first + 4 : pn;
        x = 0;
        for (k = 0; k < pn; k++)
        {
            tx[k] = x;
            tw[k] = UiTextWidth(UI_REGULAR, 28, piv_name(pv[k]));
            x += tw[k] + 36;
        }
        gw = tx[last - 1] + tw[last - 1] - tx[first];
        want0 = UI_WIDTH * 0.5f - gw * 0.5f - tx[first];
        if (s_pivTabScroll == 0) s_pivTabScroll = want0;   // (the first time in place, not gliding in)
        s_pivTabScroll += (want0 - s_pivTabScroll) * 0.25f;
        for (k = 0; k < pn; k++)
        {
            const int sel = k == s_pivSel, shown = k >= first && k < last;
            const float px = s_pivTabScroll + tx[k];
            if (!shown || px < 40 || px + tw[k] > UI_WIDTH - 40) continue;
            UiTextShadowed(UI_REGULAR, 28, px, 128, sel ? COL_TEXT : D3DCOLOR_ARGB(255, 172, 178, 196), piv_name(pv[k]), UI_LEFT);
        }
        if (last < pn) UiTextShadowed(UI_BOLD, 24, s_pivTabScroll + tx[last - 1] + tw[last - 1] + 26, 128, COL_DIM, UI_CH_RCHEVRON, UI_CENTER);
        if (first > 0) UiTextShadowed(UI_BOLD, 24, s_pivTabScroll + tx[first] - 26, 128, COL_DIM, UI_CH_LCHEVRON, UI_CENTER);
    }
    {
        // the tiles' row slid so the chosen tile shows whole
        const HomeTile &s = t[s_pivTile];
        want = s_pivScroll;
        if (s.x + s.w - want > UI_WIDTH - 48) want = s.x + s.w - (UI_WIDTH - 48);
        if (s.x - want < 48) want = s.x - 48;
        if (want < 0) want = 0;
        s_pivScroll += (want - s_pivScroll) * 0.25f;
    }
    float slideX = 0, slideA = 1;
    {
        const float st = (UiTime() - s_pivSlideAt) / 0.5f;
        if (st < 1)
        {
            const float e = 1 - (1 - st) * (1 - st) * (1 - st);
            slideX = s_pivSlideDir * 280 * (1 - e);
            slideA = 0.2f + 0.8f * e;
        }
    }
    for (k = 0; k < n; k++)
    {
        const HomeTile &h0 = t[k];
        HomeTile h = h0;
        float dy, a = slot_in(k, &dy) * slideA, inside;
        h.x -= s_pivScroll;
        h.x += slideX;
        {
            // only whole tiles: one cut by the margins (48, 1232) fades with what is cut, gone past a quarter of it
            const float l = h.x > 48 ? h.x : 48, r = h.x + h.w < UI_WIDTH - 48 ? h.x + h.w : UI_WIDTH - 48;
            inside = r > l ? (r - l) / h.w : 0.0f;
            inside = (inside - 0.75f) / 0.25f;
            if (inside <= 0.01f) continue;
            if (inside < 1) a *= inside;
        }
        shift_push(0, dy, a);
        if (h.kind == HT_GAME)
        {
            const Game &g = s_games[h.arg];
            const int big = h.w > 400;
            if (big)
            {
                // the big one: its picture (hero_picture), "Seguir jugando" and its name, facts and buttons
                hero_picture(g, h.x, h.y, h.w, h.h, 0);
                UiRoundRect(h.x, h.y + h.h * 0.45f, h.w, h.h * 0.55f, 0, D3DCOLOR_ARGB(0, 0, 0, 0), D3DCOLOR_ARGB(225, 0, 0, 0));
                UiTextShadowed(UI_BOLD, 12, h.x + 20, h.y + h.h - 84, D3DCOLOR_ARGB(255, 220, 224, 232), g.lastPlayed ? L("SEGUIR JUGANDO") : L(s_catNames[g.cat]), UI_LEFT);
                UiTextFit(UI_BOLD, 30, h.w - 40, g.name, text, sizeof(text));
                UiTextShadowed(UI_BOLD, 30, h.x + 20, h.y + h.h - 54, COL_TEXT, text, UI_LEFT);
                format_ago(g.lastPlayed, ago, sizeof(ago));
                if (g.lastPlayed) UiTextShadowed(UI_REGULAR, 14, h.x + 20, h.y + h.h - 26, D3DCOLOR_ARGB(255, 220, 224, 232), ago, UI_LEFT);
            }
            else game_tile(g, h.x, h.y, h.w, h.h, h.h >= 140);
        }
        else if (h.kind == HT_DOCK)
        {
            const int big = h.w > 400;
            UiRoundRect(h.x, h.y, h.w, h.h, 0, X360_GREEN, X360_GREEN);
            if (!big && h.h < 110)
            {
                // a short one (Inicio's row): its icon over its name, as the original's
                dock_icon(h.arg, h.x + h.w * 0.5f, h.y + 34, 1.3f, 0, 1);
                UiText(UI_REGULAR, 17, h.x + 12, h.y + h.h - 16, COL_TEXT, s_dockNames[h.arg], UI_LEFT);
            }
            else if (big && h.arg == DOCK_WEATHER && wxHave)
            {
                UiText(UI_BOLD, 12, h.x + 22, h.y + 28, D3DCOLOR_ARGB(255, 220, 236, 244), "CLIMA", UI_LEFT);
                wx_now(&wxc, h.x + 18, h.y + 130, 96, 0);
                wx_days(&wxc, h.x + 22, h.y + h.h - 160, 5, (h.w - 44 - 40) / 5, 130, 1);
            }
            else
            {
                if (!big && h.arg == DOCK_WEATHER && wxHave)
                {
                    WeatherIconAnim(wxc.code, wxc.isDay, h.x + h.w * 0.5f - 24, h.y + 50, 15, 1.0f, UiTime(), 1.0f);
                    WeatherTempDraw(UI_BOLD, 28, h.x + h.w * 0.5f + 2, h.y + 52, COL_TEXT, wxc.temp, UI_LEFT);
                }
                else dock_icon(h.arg, h.x + h.w * 0.5f, h.y + h.h * 0.42f, big ? 3.2f : 1.6f, 0, 1);
                UiText(UI_BOLD, big ? 28 : 16, h.x + (big ? 22 : 14), h.y + h.h - (big ? 56 : 32), COL_TEXT, s_dockNames[h.arg], UI_LEFT);
                dock_sub(h.arg, text, sizeof(text));
                if (text[0]) UiText(UI_REGULAR, big ? 16 : 12, h.x + (big ? 22 : 14), h.y + h.h - (big ? 26 : 13), D3DCOLOR_ARGB(240, 255, 255, 255), text, UI_LEFT);
            }
        }
        else if (h.kind == HT_FAVS)
        {
            // the favourites, one at a time: each 4.5 s the next comes in from the left, the shown one going out to the
            // right (0.7 s), inside the tile; the star, "Favoritos" and how many under them
            int fv[64], nf = 0, i;
            for (i = 0; i < (int)s_games.size() && nf < 64; i++)
                if (s_games[i].fav && !s_games[i].hidden) fv[nf++] = i;
            UiRoundRect(h.x, h.y, h.w, h.h, 0, D3DCOLOR_ARGB(255, 30, 34, 48), D3DCOLOR_ARGB(255, 24, 27, 38));
            if (nf)
            {
                float st;
                if (s_favAt <= 0) s_favAt = UiTime();
                if (UiTime() - s_favAt > 4.5f + 0.7f) { s_favShow = (s_favShow + 1) % nf; s_favAt = UiTime() - 0.0f; }
                s_favShow %= nf;
                st = (UiTime() - s_favAt) / 0.7f;
                UiClip(h.x, h.y, h.w, h.h);
                if (st < 1 && nf > 1)
                {
                    const float e = st * st * (3 - 2 * st), prev = (float)((s_favShow + nf - 1) % nf);
                    cover_tile(s_games[fv[(int)prev]], h.x - h.w * e, h.y, h.w, h.h, 0);
                    cover_tile(s_games[fv[s_favShow]], h.x + h.w * (1 - e), h.y, h.w, h.h, 0);
                }
                else cover_tile(s_games[fv[s_favShow]], h.x, h.y, h.w, h.h, 0);
                UiClip(0, 0, 0, 0);
                UiRoundRect(h.x, h.y + h.h - 34, h.w, 34, 0, D3DCOLOR_ARGB(0, 0, 0, 0), D3DCOLOR_ARGB(220, 0, 0, 0));
            }
            else
            {
                UiTextShadowed(UI_REGULAR, 12, h.x + h.w * 0.5f, h.y + h.h * 0.36f, COL_DIM, "Marca juegos con X", UI_CENTER);
                UiTextShadowed(UI_REGULAR, 12, h.x + h.w * 0.5f, h.y + h.h * 0.36f + 16, COL_DIM, "en la biblioteca", UI_CENTER);
            }
            {
                // a thin star (proto_minimal 1): its ten points joined
                float px = 0, py = 0;
                int k;
                for (k = 0; k <= 10; k++)
                {
                    const float r = k % 2 ? 2.8f : 6.5f, ang = -1.5707963f + (k % 10) * 0.6283185f;
                    const float qx = h.x + 18 + r * cosf(ang), qy = h.y + h.h - 16 + r * sinf(ang);
                    if (k) UiLine(px, py, qx, qy, 1.4f, COL_TEXT);
                    px = qx;
                    py = qy;
                }
            }
            UiTextShadowed(UI_REGULAR, 13, h.x + 30, h.y + h.h - 16, COL_TEXT, "Favoritos", UI_LEFT);
            if (nf)
            {
                _snprintf(text, sizeof(text) - 1, "%d", nf);
                text[sizeof(text) - 1] = 0;
                UiTextShadowed(UI_REGULAR, 12, h.x + h.w - 10, h.y + h.h - 16, COL_DIM, text, UI_RIGHT);
            }
        }
        else if (h.kind == HT_SEARCH && h.arg == 1)
        {
            // Inicio's search: green, the magnifier big
            const float mr = h.h * 0.1f, mx = h.x + h.w * 0.5f - mr * 0.3f, my = h.y + h.h * 0.4f - mr * 0.3f;
            UiRoundRect(h.x, h.y, h.w, h.h, 0, X360_GREEN, X360_GREEN);
            UiRoundRing(mx - mr, my - mr, mr * 2, mr * 2, mr, 3, COL_TEXT);   // (a magnifier: its lens and handle)
            UiLine(mx + mr * 0.7f, my + mr * 0.7f, mx + mr * 1.5f, my + mr * 1.5f, 4, COL_TEXT);
            UiText(UI_REGULAR, 13, h.x + 10, h.y + h.h - 16, COL_TEXT, "Buscar juego", UI_LEFT);
        }
        else if ((h.kind == HT_ALL || h.kind == HT_SEARCH) && h.h < 60)
        {
            // a section's slim buttons (proto_x360tab A): dark, a thin icon, the words; the list's count at the right
            const float cy = h.y + h.h * 0.5f;
            int k2;
            UiRoundRect(h.x, h.y, h.w, h.h, 8, D3DCOLOR_ARGB(235, 30, 33, 44), D3DCOLOR_ARGB(235, 30, 33, 44));
            if (h.kind == HT_ALL)
            {
                for (k2 = 0; k2 < 4; k2++) UiRoundRing(h.x + 14 + (k2 % 2) * 8, cy - 7 + (k2 / 2) * 8, 6, 6, 1.5f, 1.4f, COL_TEXT);   // (a grid)
                _snprintf(text, sizeof(text) - 1, "%d", tab_count(h.arg));
                text[sizeof(text) - 1] = 0;
                UiText(UI_REGULAR, 14, h.x + h.w - 14, cy, COL_DIM, text, UI_RIGHT);
            }
            else
            {
                UiRoundRing(h.x + 14, cy - 8, 12, 12, 6, 1.6f, COL_TEXT);   // (a magnifier)
                UiLine(h.x + 24, cy + 2, h.x + 29, cy + 7, 2, COL_TEXT);
            }
            UiText(UI_REGULAR, 15, h.x + 40, cy, COL_TEXT, h.kind == HT_ALL ? "Todos los juegos" : "Buscar", UI_LEFT);
        }
        else if (h.kind == HT_ALL || h.kind == HT_SEARCH)
        {
            const D3DCOLOR col = h.kind == HT_ALL ? X360_GREEN : D3DCOLOR_ARGB(255, 58, 104, 214);
            UiRoundRect(h.x, h.y, h.w, h.h, 0, col, col);
            if (h.kind == HT_ALL)
            {
                _snprintf(text, sizeof(text) - 1, "%d", tab_count(h.arg));
                text[sizeof(text) - 1] = 0;
                UiText(UI_REGULAR, 32, h.x + h.w - 14, h.y + 32, COL_TEXT, text, UI_RIGHT);
            }
            else LLIcon(UI_ICON_CROSSHAIR, h.x + 30, h.y + 32, COL_TEXT);
            UiText(UI_BOLD, 16, h.x + 14, h.y + h.h - 22, COL_TEXT, h.kind == HT_ALL ? "Todos los juegos" : "Buscar", UI_LEFT);
        }
        else if (h.kind == HT_CHATT)
        {
            // the general chat: its newest message
            char fit[160];
            UiRoundRect(h.x, h.y, h.w, h.h, 0, s_dockCols[DOCK_CHAT], s_dockCols[DOCK_CHAT]);
            dock_icon(DOCK_CHAT, h.x + h.w - 40, h.y + 34, 1.4f, 0, 1);
            UiText(UI_BOLD, 18, h.x + 16, h.y + 26, COL_TEXT, "Chat general", UI_LEFT);
            ChatLast(text, sizeof(text));
            UiTextFit(UI_REGULAR, 15, h.w - 32, text[0] ? text : L("El de LAIKA 64"), fit, sizeof(fit));
            UiText(UI_REGULAR, 15, h.x + 16, h.y + 72, D3DCOLOR_ARGB(255, 225, 232, 250), fit, UI_LEFT);
            UiText(UI_REGULAR, 12, h.x + 16, h.y + h.h - 18, D3DCOLOR_ARGB(220, 255, 255, 255), "El mismo chat de LAIKA 64", UI_LEFT);
        }
        else if (h.kind == HT_SOC || h.kind == HT_ACCOUNT)
        {
            // a tab of LAIKA Online's page, or the account
            static const D3DCOLOR cols[SOC_COUNT] = { D3DCOLOR_ARGB(255, 50, 120, 210), D3DCOLOR_ARGB(255, 200, 60, 110), D3DCOLOR_ARGB(255, 40, 150, 110), 0, 0,
                                                      D3DCOLOR_ARGB(255, 200, 140, 40), D3DCOLOR_ARGB(255, 36, 40, 56) };
            static const unsigned char icons[SOC_COUNT] = { UI_ICON_CHAT, UI_ICON_PERSON, UI_ICON_FRIENDS, 0, 0, UI_ICON_TROPHY, UI_ICON_CROSSHAIR };
            static const char *const names[SOC_COUNT] = { "Bandeja", "Solicitudes", "Amigos", "", "", "Ranking", "Buscar jugador" };
            const D3DCOLOR col = h.kind == HT_ACCOUNT ? D3DCOLOR_ARGB(255, 36, 40, 56) : cols[h.arg];
            AccountInfo acc;
            int unread, req, frOn, fr;
            AccountGet(&acc);
            SocialCounts(&unread, &req, &frOn, &fr);
            UiRoundRect(h.x, h.y, h.w, h.h, 0, col, col);
            UiSetScale(h.x + 30, h.y + 32, 1.2f);
            LLIcon(h.kind == HT_ACCOUNT ? UI_ICON_PERSON : icons[h.arg], h.x + 30, h.y + 32, COL_TEXT);
            UiSetScale(0, 0, 1);
            text[0] = 0;
            if (h.kind == HT_ACCOUNT) _snprintf(text, sizeof(text) - 1, "%s", acc.linked ? acc.name : L("Sin vincular"));
            else if (!acc.linked) _snprintf(text, sizeof(text) - 1, "%s", L("Vincula tu cuenta"));
            else if (h.arg == SOC_INBOX) { if (unread) _snprintf(text, sizeof(text) - 1, L("%d sin leer"), unread); else _snprintf(text, sizeof(text) - 1, "%s", L("Tus mensajes")); }
            else if (h.arg == SOC_REQ) { if (req) _snprintf(text, sizeof(text) - 1, "%d", req); else _snprintf(text, sizeof(text) - 1, "%s", L("Ninguna")); }
            else if (h.arg == SOC_FRIENDS && frOn >= 0) _snprintf(text, sizeof(text) - 1, L("%d en l\xC3\xAD" "nea"), frOn);
            else if (h.arg == SOC_RANK) _snprintf(text, sizeof(text) - 1, "%s", L("Semana, total y m\xC3\xA1s jugados"));
            else if (h.arg == SOC_SEARCH) _snprintf(text, sizeof(text) - 1, "%s", L("Perfil, mensaje, agregar"));
            text[sizeof(text) - 1] = 0;
            UiText(UI_BOLD, 17, h.x + 14, h.y + h.h - (text[0] ? 38 : 22), COL_TEXT, h.kind == HT_ACCOUNT ? "Mi cuenta" : names[h.arg], UI_LEFT);
            if (text[0]) UiText(UI_REGULAR, 12, h.x + 14, h.y + h.h - 16, D3DCOLOR_ARGB(235, 255, 255, 255), text, UI_LEFT);
            if (h.kind == HT_SOC && ((h.arg == SOC_INBOX && unread) || (h.arg == SOC_REQ && req)))
                UiCircle(h.x + h.w - 18, h.y + 18, 7, D3DCOLOR_ARGB(255, 255, 92, 130));
        }
        else if (h.kind == HT_WX)
        {
            // another city: its weather now
            static WeatherCity wc[WEATHER_MAX_CITIES];
            const int n = WeatherGet(wc);
            if (h.arg == 0x100)
            {
                // Inicio's (proto_online_clima 3): the sky of now behind, the weather's icon moving, the temperature big
                const WeatherCity *wcc = n ? &wc[0] : NULL;
                const int day = wcc && wcc->ok ? wcc->isDay : 0;
                char fit[64];
                // (one background day and night: the weather's own icon says what it is; the stars only at night)
                UiRoundRect(h.x, h.y, h.w, h.h, 0, D3DCOLOR_ARGB(255, 20, 28, 48), D3DCOLOR_ARGB(255, 34, 52, 92));
                if (!day)
                {
                    static const float sx[6] = { 0.16f, 0.62f, 0.38f, 0.86f, 0.24f, 0.70f }, sy[6] = { 0.16f, 0.26f, 0.44f, 0.14f, 0.60f, 0.52f };
                    int k2;
                    for (k2 = 0; k2 < 6; k2++)
                        UiCircle(h.x + h.w * sx[k2], h.y + h.h * sy[k2], 1.5f, D3DCOLOR_ARGB((int)(150 + 90 * sinf(UiTime() * 1.3f + k2)), 225, 232, 255));
                }
                if (wcc && wcc->ok)
                {
                    WeatherIconAnim(wcc->code, wcc->isDay, h.x + h.w - 44, h.y + 46, 20, 1.0f, UiTime(), 1.0f);
                    WeatherTempDraw(UI_REGULAR, 48, h.x + 14, h.y + h.h - 64, COL_TEXT, wcc->temp, UI_LEFT);
                    _snprintf(fit, sizeof(fit) - 1, "%s  " UI_CH_MIDDOT "  %s", wcc->name, day ? L("d\xC3\xAD" "a") : L("noche"));
                }
                else _snprintf(fit, sizeof(fit) - 1, "%s", L("Clima"));
                fit[sizeof(fit) - 1] = 0;
                UiText(UI_REGULAR, 13, h.x + 14, h.y + h.h - 18, D3DCOLOR_ARGB(255, 215, 224, 240), fit, UI_LEFT);
            }
            else
            {
            UiRoundRect(h.x, h.y, h.w, h.h, 0, D3DCOLOR_ARGB(255, 18, 110, 140), D3DCOLOR_ARGB(255, 14, 80, 110));
            if (h.arg < n)
            {
                const WeatherCity *wcc = &wc[h.arg];
                char fit[64];
                if (h.h > 200)
                {
                    // Inicio's (big): the icon moving and the temperature large, "Clima" and the city under them
                    if (wcc->ok)
                    {
                        WeatherIconAnim(wcc->code, wcc->isDay, h.x + h.w * 0.5f - 52, h.y + h.h * 0.42f, 30, 1.0f, UiTime(), 1.0f);
                        WeatherTempDraw(UI_REGULAR, 56, h.x + h.w * 0.5f, h.y + h.h * 0.42f, COL_TEXT, wcc->temp, UI_LEFT);
                    }
                    _snprintf(fit, sizeof(fit) - 1, "%s  " UI_CH_MIDDOT "  %s", L("Clima"), wcc->name);
                    fit[sizeof(fit) - 1] = 0;
                    UiText(UI_REGULAR, 18, h.x + 14, h.y + h.h - 22, COL_TEXT, fit, UI_LEFT);
                }
                else
                {
                    if (wcc->ok)
                    {
                        WeatherIcon(wcc->code, wcc->isDay, h.x + 36, h.y + 44, 16, 1.0f);
                        WeatherTempDraw(UI_BOLD, 30, h.x + h.w - 14, h.y + 44, COL_TEXT, wcc->temp, UI_RIGHT);
                    }
                    UiTextFit(UI_BOLD, 16, h.w - 28, wcc->name, fit, sizeof(fit));
                    UiText(UI_BOLD, 16, h.x + 14, h.y + h.h - 22, COL_TEXT, fit, UI_LEFT);
                }
            }
        }
        }
        else if (h.kind == HT_MEDIA)
        {
            // a part of LAIKA Media
            static const D3DCOLOR cols[MT_COUNT] = { D3DCOLOR_ARGB(255, 40, 40, 52), D3DCOLOR_ARGB(255, 58, 104, 214), D3DCOLOR_ARGB(255, 206, 62, 110),
                                                     D3DCOLOR_ARGB(255, 60, 70, 90), D3DCOLOR_ARGB(255, 124, 74, 196) };
            static const unsigned char icons[MT_COUNT] = { UI_ICON_SCREEN, UI_ICON_PLAY, UI_ICON_MUSIC, UI_ICON_SAVE, UI_ICON_HEART };
            static const char *const names[MT_COUNT] = { "Pluto TV", "TV en vivo", "Radio", "Mis archivos", "Para ti" };
            static const char *const subs[MT_COUNT] = { "Canales gratis", "Canales del mundo", "Emisoras en vivo", "Tus v\xC3\xAD" "deos y m\xC3\xBAsica",
                                                        "Pel\xC3\xAD" "culas, series y m\xC3\xA1s" };
            UiRoundRect(h.x, h.y, h.w, h.h, 0, cols[h.arg], cols[h.arg]);
            UiSetScale(h.x + h.w * 0.5f, h.y + 54, 1.6f);
            LLIcon(icons[h.arg], h.x + h.w * 0.5f, h.y + 54, COL_TEXT);
            UiSetScale(0, 0, 1);
            UiText(UI_BOLD, 16, h.x + 14, h.y + h.h - 34, COL_TEXT, names[h.arg], UI_LEFT);
            UiText(UI_REGULAR, 12, h.x + 14, h.y + h.h - 14, D3DCOLOR_ARGB(235, 255, 255, 255), subs[h.arg], UI_LEFT);
        }
        else if (h.arg == 3)
        {
            // Inicio's (proto_minimal 1): two people in thin lines, how many are on big, "LAIKA Online" at the foot; a
            // small pink dot when something waits (messages, requests)
            const float ix = h.x + 40, iy = h.y + 50;
            UiRoundRect(h.x, h.y, h.w, h.h, 0, D3DCOLOR_ARGB(255, 30, 36, 52), D3DCOLOR_ARGB(255, 20, 24, 36));
            UiRoundRing(ix - 18, iy - 18, 18, 18, 9, 2, COL_TEXT);   // (the front one: its head and shoulders)
            thin_arc(ix - 9, iy + 22, 17, 200, 340, 2, COL_TEXT);
            UiRoundRing(ix + 6, iy - 13, 14, 14, 7, 2, COL_TEXT);    // (the one behind)
            thin_arc(ix + 14, iy + 15, 13, 225, 330, 2, COL_TEXT);
            if (SocialPending()) UiCircle(h.x + h.w - 16, h.y + 18, 4, D3DCOLOR_ARGB(255, 255, 92, 130));
            if (s_band.ok)
            {
                _snprintf(text, sizeof(text) - 1, "%d", s_band.online);
                text[sizeof(text) - 1] = 0;
                {
                    const float nw = UiText(UI_REGULAR, 40, h.x + 14, h.y + h.h - 58, COL_TEXT, text, UI_LEFT);
                    UiText(UI_REGULAR, 13, h.x + 22 + nw, h.y + h.h - 52, D3DCOLOR_ARGB(255, 150, 225, 160), "en l\xC3\xAD" "nea", UI_LEFT);
                }
            }
            else UiText(UI_REGULAR, 13, h.x + 14, h.y + h.h - 56, COL_DIM, "Conectando" UI_CH_ELLIPSIS, UI_LEFT);
            UiText(UI_REGULAR, 13, h.x + 14, h.y + h.h - 18, COL_DIM, "LAIKA Online", UI_LEFT);
        }
        else if (h.arg == 2)
        {
            // LAIKA Online across (Inicio): how many, then three of them side by side
            int u;
            const float uw = (h.w - 36) / 3;
            UiRoundRect(h.x, h.y, h.w, h.h, 0, D3DCOLOR_ARGB(235, 22, 26, 38), D3DCOLOR_ARGB(235, 18, 21, 32));
            UiText(UI_BOLD, 19, h.x + 18, h.y + 26, COL_TEXT, "LAIKA Online", UI_LEFT);
            social_dot(h.x + h.w - 14, h.y + 26);
            if (s_band.ok) _snprintf(text, sizeof(text) - 1, L("%d en l\xC3\xAD" "nea  " UI_CH_MIDDOT "  %d salas"), s_band.online, s_band.roomCount);
            else _snprintf(text, sizeof(text) - 1, "%s", L("Conectando" UI_CH_ELLIPSIS));
            text[sizeof(text) - 1] = 0;
            UiCircle(h.x + 22, h.y + 54, 4, s_band.ok ? COL_GREEN : COL_DIM);
            UiText(UI_REGULAR, 13, h.x + 32, h.y + 54, COL_DIM, text, UI_LEFT);
            for (u = 0; s_band.ok && u < s_band.users && u < 3; u++)
            {
                const OnlineUser &ou = s_band.user[u];
                const float ux = h.x + 18 + u * uw, uy = h.y + h.h - 32;
                LLAvatar(ux + 16, uy, 16, ou.avatar, ou.name);
                UiCircle(ux + 28, uy + 11, 4, COL_GREEN);
                UiTextFit(UI_BOLD, 13, uw - 48, ou.name, text, sizeof(text));
                UiText(UI_BOLD, 13, ux + 40, uy - 8, COL_TEXT, text, UI_LEFT);
                UiTextFit(UI_REGULAR, 11, uw - 48, ou.status[0] ? ou.status : ou.inRoom ? L("En una sala") : L("En el lobby"), text, sizeof(text));
                UiText(UI_REGULAR, 11, ux + 40, uy + 10, ou.status[0] ? COL_PLAYING : COL_DIM, text, UI_LEFT);
            }
            if (s_band.ok && !s_band.users) UiText(UI_REGULAR, 13, h.x + 18, h.y + h.h - 30, COL_DIM, "Nadie conectado ahora", UI_LEFT);
        }
        else if (h.arg == 1)
        {
            // LAIKA Online big: who is on and what they play
            int u;
            UiRoundRect(h.x, h.y, h.w, h.h, 0, D3DCOLOR_ARGB(240, 22, 26, 38), D3DCOLOR_ARGB(240, 18, 21, 32));
            UiText(UI_BOLD, 26, h.x + 22, h.y + 32, COL_TEXT, "LAIKA Online", UI_LEFT);
            social_dot(h.x + h.w - 18, h.y + 32);
            if (s_band.ok) _snprintf(text, sizeof(text) - 1, L("%d en l\xC3\xAD" "nea  " UI_CH_MIDDOT "  %d salas  " UI_CH_MIDDOT "  %d partidas"), s_band.online, s_band.roomCount, s_band.gameCount);
            else _snprintf(text, sizeof(text) - 1, "%s", L("Conectando" UI_CH_ELLIPSIS));
            text[sizeof(text) - 1] = 0;
            UiCircle(h.x + 26, h.y + 62, 4, s_band.ok ? COL_GREEN : COL_DIM);
            UiText(UI_REGULAR, 14, h.x + 38, h.y + 62, COL_DIM, text, UI_LEFT);
            for (u = 0; s_band.ok && u < s_band.users && u < 5; u++)
            {
                const OnlineUser &ou = s_band.user[u];
                const float uy = h.y + 112 + u * 58.0f;
                LLAvatar(h.x + 44, uy, 18, ou.avatar, ou.name);
                UiCircle(h.x + 57, uy + 13, 5, COL_GREEN);
                UiTextFit(UI_BOLD, 15, h.w - 100, ou.name, text, sizeof(text));
                UiText(UI_BOLD, 15, h.x + 74, uy - 9, COL_TEXT, text, UI_LEFT);
                UiTextFit(UI_REGULAR, 13, h.w - 100, ou.status[0] ? ou.status : ou.inRoom ? L("En una sala") : L("En el lobby"), text, sizeof(text));
                UiText(UI_REGULAR, 13, h.x + 74, uy + 11, ou.status[0] ? COL_PLAYING : COL_DIM, text, UI_LEFT);
            }
            if (s_band.ok && !s_band.users) UiText(UI_REGULAR, 15, h.x + 22, h.y + 120, COL_DIM, "Nadie conectado ahora", UI_LEFT);
            UiRoundRect(h.x + 22, h.y + h.h - 50, h.w - 44, 32, 16, D3DCOLOR_ARGB(255, 40, 60, 110), D3DCOLOR_ARGB(255, 40, 60, 110));
            UiText(UI_BOLD, 14, h.x + h.w * 0.5f, h.y + h.h - 34, COL_TEXT, "A  Ver todo en LAIKA Online", UI_CENTER);
        }
        else
        {
            // LAIKA Online: how many are on, who
            UiRoundRect(h.x, h.y, h.w, h.h, 0, D3DCOLOR_ARGB(240, 22, 26, 38), D3DCOLOR_ARGB(240, 18, 21, 32));
            UiText(UI_BOLD, 16, h.x + 14, h.y + 24, COL_TEXT, "LAIKA Online", UI_LEFT);
            social_dot(h.x + h.w - 12, h.y + 24);
            if (s_band.ok) _snprintf(text, sizeof(text) - 1, L("%d en l\xC3\xAD" "nea"), s_band.online);
            else _snprintf(text, sizeof(text) - 1, "%s", L("Conectando" UI_CH_ELLIPSIS));
            text[sizeof(text) - 1] = 0;
            UiCircle(h.x + 18, h.y + 48, 4, s_band.ok ? COL_GREEN : COL_DIM);
            UiText(UI_REGULAR, 12, h.x + 28, h.y + 48, COL_DIM, text, UI_LEFT);
            if (s_band.ok && s_band.users)
            {
                const OnlineUser &ou = s_band.user[0];
                LLAvatar(h.x + 30, h.y + 98, 16, ou.avatar, ou.name);
                UiTextFit(UI_BOLD, 13, h.w - 64, ou.name, text, sizeof(text));
                UiText(UI_BOLD, 13, h.x + 54, h.y + 90, COL_TEXT, text, UI_LEFT);
                UiTextFit(UI_REGULAR, 11, h.w - 64, ou.status[0] ? ou.status : ou.inRoom ? L("En una sala") : L("En el lobby"), text, sizeof(text));
                UiText(UI_REGULAR, 11, h.x + 54, h.y + 108, COL_DIM, text, UI_LEFT);
            }
        }
        shift_pop();
        if (k == s_pivTile)
        {
            float gx = h.x, gy = h.y, gw = h.w, gh = h.h;
            GlideRect(0x85, &gx, &gy, &gw, &gh);
            tile_ring(gx, gy, gw, gh);
        }
    }
}

static int home_input_x360(IDirect3DDevice9 *dev, WORD b)
{
    HomeTile t[PIV_TILES];
    int pv[PIV_MAX], pn = piv_list(pv), n;
    if (b & (XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_RIGHT_SHOULDER))
    {
        s_pivSel = (s_pivSel + ((b & XINPUT_GAMEPAD_RIGHT_SHOULDER) ? 1 : pn - 1)) % pn;
        s_pivTile = 0;
        s_pivScroll = 0;
        s_pivSlideDir = (b & XINPUT_GAMEPAD_RIGHT_SHOULDER) ? 1 : -1;
        s_pivSlideAt = UiTime();
        view_enter();
        xb_audio_ui_sound(XB_SFX_TAB);
        return SCR_HOME;
    }
    n = piv_layout(t);
    if (s_pivTile >= n) s_pivTile = n - 1;
    {
        // (the row's tiles where they are on screen: tiles_move compares places)
        int k;
        for (k = 0; k < n; k++) t[k].x -= s_pivScroll;
    }
    if (b & XINPUT_GAMEPAD_DPAD_RIGHT) s_pivTile = tiles_move(t, n, s_pivTile, 1, 0);
    if (b & XINPUT_GAMEPAD_DPAD_LEFT) s_pivTile = tiles_move(t, n, s_pivTile, -1, 0);
    if (b & XINPUT_GAMEPAD_DPAD_DOWN) s_pivTile = tiles_move(t, n, s_pivTile, 0, 1);
    if (b & XINPUT_GAMEPAD_DPAD_UP) s_pivTile = tiles_move(t, n, s_pivTile, 0, -1);
    switch (t[s_pivTile].kind)
    {
    case HT_GAME:
    {
        Game *g = &s_games[t[s_pivTile].arg];
        if (b & XINPUT_GAMEPAD_A) { launch(dev, g); return SCR_HOME; }
        if (b & XINPUT_GAMEPAD_Y) return home_details(g);
        return SCR_HOME;
    }
    case HT_ONLINE:
    case HT_CHATT:
    case HT_SOC:
    case HT_ACCOUNT:
        // LAIKA Online's page: on the tab the tile is (the small one on Inicio: where it was left)
        if (!(b & XINPUT_GAMEPAD_A)) return SCR_HOME;
        if (t[s_pivTile].kind == HT_CHATT) SocialWantTab(SOC_CHAT);
        else if (t[s_pivTile].kind == HT_SOC) SocialWantTab(t[s_pivTile].arg);
        else if (t[s_pivTile].kind == HT_ONLINE && (t[s_pivTile].arg == 1 || t[s_pivTile].arg == 3)) SocialWantTab(SOC_ONLINE);
        else if (t[s_pivTile].kind == HT_ACCOUNT) OnlineOpenAccount(0);
        OnlineRefresh();
        s_toolBack = SCR_HOME;
        return SCR_ONLINE;
    case HT_WX: if (b & XINPUT_GAMEPAD_A) { WeatherScreenOpen(); s_toolBack = SCR_HOME; return SCR_WEATHER; } return SCR_HOME;
    case HT_MEDIA:
        if (!(b & XINPUT_GAMEPAD_A)) return SCR_HOME;
        s_toolBack = SCR_HOME;
        if (t[s_pivTile].arg == MT_FILES) { FilesScreenOpen(); return SCR_FILES; }
        HubScreenOpen();   // (TV's and the radio's B go back to LAIKA Media, then B home)
        if (t[s_pivTile].arg == MT_PLUTO || t[s_pivTile].arg == MT_TV) { TvScreenOpenMode(t[s_pivTile].arg == MT_PLUTO); return SCR_TV; }
        if (t[s_pivTile].arg == MT_RADIO) { RadioScreenOpen(); return SCR_RADIO; }
        return SCR_HUB;
    case HT_ALL: if (b & XINPUT_GAMEPAD_A) { home_open_tab(t[s_pivTile].arg); return SCR_LIBRARY; } return SCR_HOME;
    case HT_FAVS: if (b & XINPUT_GAMEPAD_A) { home_open_tab(TAB_FAV); return SCR_LIBRARY; } return SCR_HOME;
    case HT_SEARCH: if (b & XINPUT_GAMEPAD_A) { search_open(); s_toolBack = SCR_HOME; return SCR_SEARCH; } return SCR_HOME;
    }
    if (!(b & XINPUT_GAMEPAD_A)) return SCR_HOME;
    return home_open_dock(t[s_pivTile].arg);
}

// The game the home's background shows: the chosen one in "Canales", else the one played last.
static Game *home_bg_game(void)
{
    if (g_settings.homeStyle == HOME_CHANNELS) return chan_game(1);
    return home_game();
}

// Style "Saludo": the greeting big over the last game's picture, a sentence of the day (the weather, the hours
// played this week), the last game as a card (X plays it), the sections in a floating dock at the foot.
static void home_draw_greet(void)
{
    WeatherCity wxc;
    static DWORD weekAt, weekSecs;
    SYSTEMTIME st;
    char name[32], text[200];
    int avatar = -1, i;
    Game *last = home_game();
    GetLocalTime(&st);
    home_veil(0, 900, 0, UI_HEIGHT, 110);
    UiRoundRect(-HOME_BLEED, 420, UI_WIDTH + HOME_BLEED * 2, UI_HEIGHT - 420 + HOME_BLEED, 0, D3DCOLOR_ARGB(0, 4, 6, 12), D3DCOLOR_ARGB(130, 4, 6, 12));
    draw_header("Inicio", 0, 1);
    if (!LLMyLaika(name, sizeof(name), &avatar))
    {
        if (XUserGetSigninState(0) == eXUserSigninState_NotSignedIn || XUserGetName(0, name, sizeof(name)) != ERROR_SUCCESS) name[0] = 0;
    }
    _snprintf(text, sizeof(text) - 1, "%s%s", st.wHour >= 5 && st.wHour < 12 ? L("Buenos d\xC3\xAD" "as") : st.wHour >= 12 && st.wHour < 20 ? L("Buenas tardes") : L("Buenas noches"),
              name[0] ? "," : "");
    text[sizeof(text) - 1] = 0;
    UiTextShadowed(UI_REGULAR, 28, 48, 128, D3DCOLOR_ARGB(255, 190, 196, 210), text, UI_LEFT);
    if (name[0]) UiTextShadowed(UI_BOLD, 38, 48, 166, COL_TEXT, name, UI_LEFT);
    // the sentence of the day
    if (!weekAt || GetTickCount() - weekAt > 60000)
    {
        const DWORD now = GamesNow();
        weekAt = GetTickCount();
        weekSecs = 0;
        activity_load();
        for (i = 0; i < (int)s_sessions.size(); i++)
            if (now - s_sessions[i].start < 7 * 86400) weekSecs += s_sessions[i].seconds;
    }
    // (the weather: the header shows it)
    if (weekSecs >= 3600) _snprintf(text, sizeof(text) - 1, L("Llevas %lu h jugadas esta semana"), weekSecs / 3600);
    else _snprintf(text, sizeof(text) - 1, L("Llevas %lu min jugados esta semana"), weekSecs / 60);
    text[sizeof(text) - 1] = 0;
    UiTextShadowed(UI_REGULAR, 14, 48, 202, COL_DIM, text, UI_LEFT);
    // Clima chosen: the weather now and the next five days, centred, in place of "Seguir jugando"
    if (s_homeSel == DOCK_WEATHER && home_wx(&wxc))
    {
        const float cw = 652, cx = (UI_WIDTH - cw) * 0.5f, cy = 224;
        UiRoundRect(cx, cy, cw, 210, UiPanelRadius(16), D3DCOLOR_ARGB(170, 20, 24, 36), D3DCOLOR_ARGB(170, 16, 19, 28));
        wx_now(&wxc, UI_WIDTH * 0.5f, cy + 48, 60, 1);
        wx_days(&wxc, (UI_WIDTH - (5 * 116 + 40)) * 0.5f, cy + 100, 5, 116, 96, 1);
    }
    // "Seguir jugando", discreet: a small see-through card, the cover small, X's hint on its right
    else if (last)
    {
        char fit[96];
        const float jw = UiTextWidth(UI_REGULAR, 13, L("Jugar")), lw = UiTextWidth(UI_BOLD, 10, L("SEGUIR JUGANDO"));
        float nw, hx;
        UiTextFit(UI_BOLD, 18, 420, last->name, fit, sizeof(fit));
        nw = UiTextWidth(UI_BOLD, 18, fit);
        hx = 112 + (nw > lw ? nw : lw) + 22;   // X's disc, then "Jugar"
        UiRoundRect(48, 232, hx + 20 + jw + 16 - 48, 72, UiPanelRadius(10), D3DCOLOR_ARGB(120, 20, 24, 36), D3DCOLOR_ARGB(120, 16, 19, 28));
        DrawGameCover(last, 58, 240, 40, 56);
        UiText(UI_BOLD, 10, 112, 254, COL_DIM, "SEGUIR JUGANDO", UI_LEFT);
        UiText(UI_BOLD, 18, 112, 278, COL_TEXT, fit, UI_LEFT);
        UiCircle(hx + 10, 268, 10, D3DCOLOR_ARGB(255, 70, 120, 230));
        UiText(UI_BOLD, 11, hx + 10, 268, COL_TEXT, "X", UI_CENTER);
        UiText(UI_REGULAR, 13, hx + 26, 268, COL_DIM, "Jugar", UI_LEFT);
    }
    // the dock, floating
    {
        int dv[DOCK_COUNT], dn = dock_list(dv), j;
        const float step = 120, w = dn * step, x0 = (UI_WIDTH - w) * 0.5f;
        UiRoundRect(x0 - 14, 470, w + 28, 106, UiPanelRadius(30), D3DCOLOR_ARGB(215, 20, 24, 36), D3DCOLOR_ARGB(215, 16, 19, 28));
        UiRoundRing(x0 - 14, 470, w + 28, 106, UiPanelRadius(30), 1, D3DCOLOR_ARGB(50, 255, 255, 255));
        for (j = 0; j < dn && (i = dv[j], 1); j++)
        {
            const float cx = x0 + step * (j + 0.5f), cy = 512;
            const int sel = i == s_homeSel;
            if (sel)
            {
                float gx = cx - 52, gy = 478, gw = 104, gh = 90;
                GlideRect(0x81, &gx, &gy, &gw, &gh);
                UiRoundRect(gx, gy, gw, gh, UiPanelRadius(20), D3DCOLOR_ARGB(46, 255, 255, 255), D3DCOLOR_ARGB(36, 255, 255, 255));
                UiRoundRing(gx, gy, gw, gh, UiPanelRadius(20), 2, D3DCOLOR_ARGB(220, 255, 255, 255));
            }
            dock_icon(i, cx, cy, 1.6f, sel, 0);
            UiText(sel ? UI_BOLD : UI_REGULAR, 13, cx, 550, COL_TEXT, s_dockNames[i], UI_CENTER);
        }
    }
}

static float s_homeStyleAt = -10;   // UiTime() of the last BACK (the new style rising in, as LAIKA 64's home)

static void home_draw(void)
{
    char right[48];
    const float q = (UiTime() - s_homeStyleAt) / 0.35f;
    home_sel_fix();
    if (q < 1)
    {
        // the new style comes in: risen from a little lower, out of nothing (LAIKA 64's cards on its BACK)
        const float e = q <= 0 ? 0.0f : 1.0f - (1.0f - q) * (1.0f - q);
        shift_push(0, 26 * (1.0f - e), e);
    }
    switch (g_settings.homeStyle)
    {
    case HOME_CLOCK: home_draw_clock(); break;
    case HOME_LIST: home_draw_list(); break;
    case HOME_CHANNELS: home_draw_channels(); break;
    case HOME_TILES: home_draw_tiles(); break;
    case HOME_X360: home_draw_x360(); break;
    default: home_draw_greet(); break;
    }
    if (q < 1) shift_pop();
    if (!g_settings.homeHints) return;   // (the buttons hidden: START > Interfaz)
    _snprintf(right, sizeof(right) - 1, L("Inicio: %s"), L(s_homeStyleNames[g_settings.homeStyle]));
    right[sizeof(right) - 1] = 0;
    if (g_settings.homeStyle == HOME_CHANNELS)
    {
        DrawFooter(chan_game(0) ? "A:Jugar|Y:Detalles|BACK:Estilo|START:Ajustes" : "A:Abrir|BACK:Estilo|START:Ajustes", right);
        return;
    }
    if (g_settings.homeStyle == HOME_TILES)
    {
        HomeTile t[16];
        const int n = tiles_layout(t);
        DrawFooter(n && s_tileSel < n && t[s_tileSel].kind == HT_GAME ? "A:Jugar|Y:Detalles|BACK:Estilo|START:Ajustes" :
                   "A:Abrir|BACK:Estilo|START:Ajustes", right);
        return;
    }
    if (g_settings.homeStyle == HOME_X360)
    {
        HomeTile t[PIV_TILES];
        const int n = piv_layout(t);
        DrawFooter(n && s_pivTile < n && t[s_pivTile].kind == HT_GAME ? "A:Jugar|Y:Detalles|LB/RB:Pesta\xC3\xB1" "as|BACK:Estilo|START:Ajustes" :
                   "A:Abrir|LB/RB:Pesta\xC3\xB1" "as|BACK:Estilo|START:Ajustes", right);
        return;
    }
    if ((g_settings.homeStyle == HOME_CLOCK || g_settings.homeStyle == HOME_GREET) && home_game())
        DrawFooter("A:Abrir|X:Seguir jugando|BACK:Estilo|START:Ajustes", right);
    else DrawFooter("A:Abrir|DPAD:Elegir|BACK:Estilo|START:Ajustes", right);
}

// The home's buttons: the screen to go to (SCR_HOME: stay).
static int home_input(IDirect3DDevice9 *dev, WORD b)
{
    if (b & XINPUT_GAMEPAD_BACK)
    {
        char text[48];
        if (g_settings.viewLock) { Toast("Las vistas est\xC3\xA1n bloqueadas (START > Interfaz)"); return SCR_HOME; }
        g_settings.homeStyle = (g_settings.homeStyle + 1) % HOME_COUNT;
        SettingsSave(&g_settings);
        s_homeStyleAt = UiTime();
        xb_audio_ui_sound(XB_SFX_TAB);
        _snprintf(text, sizeof(text) - 1, L("Inicio: %s"), L(s_homeStyleNames[g_settings.homeStyle]));
        text[sizeof(text) - 1] = 0;
        Toast(text);
        return SCR_HOME;
    }
    if (g_settings.homeStyle == HOME_CHANNELS) return home_input_channels(dev, b);
    if (g_settings.homeStyle == HOME_TILES) return home_input_tiles(dev, b);
    if (g_settings.homeStyle == HOME_X360) return home_input_x360(dev, b);
    if ((b & XINPUT_GAMEPAD_X) && (g_settings.homeStyle == HOME_CLOCK || g_settings.homeStyle == HOME_GREET))
    {
        Game *last = home_game();
        if (last) launch(dev, last);
        return SCR_HOME;
    }
    {
        int dv[DOCK_COUNT], dn = dock_list(dv), j;
        home_sel_fix();
        for (j = 0; j < dn && dv[j] != s_homeSel; j++) {}
        if ((b & (XINPUT_GAMEPAD_DPAD_RIGHT | XINPUT_GAMEPAD_DPAD_DOWN)) && j + 1 < dn) s_homeSel = dv[j + 1];
        if ((b & (XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_DPAD_UP)) && j > 0) s_homeSel = dv[j - 1];
    }
    if (!(b & XINPUT_GAMEPAD_A)) return SCR_HOME;
    return home_open_dock(s_homeSel);
}

// ---- Launching ----
static Game *s_pinGame;   // the game whose PIN is asked
static int s_pinPass;     // the PIN was right: the next launch goes through
static void launch(IDirect3DDevice9 *dev, Game *g)
{
    if (!s_pinPass && ParentalNeeds(PA_PLAY, g->path)) { s_pinGame = g; PinOpen(PA_PLAY, g, 0); return; }
    s_pinPass = 0;
    if (!GamesIsDisc(g))
    {
        // a missing or empty file (a copy that failed: a 0-byte default.xex) says so instead of the console's silence
        WIN32_FILE_ATTRIBUTE_DATA fa;
        if (!GetFileAttributesExA(g->path, GetFileExInfoStandard, &fa)) { H64_ERROR("[launch] %s: not found", g->path); Toast("No se encuentra el archivo del juego"); return; }
        if (!fa.nFileSizeLow && !fa.nFileSizeHigh) { H64_ERROR("[launch] %s: 0 bytes", g->path); Toast("El archivo est\xC3\xA1 vac\xC3\xAD" "o (0 bytes): vuelve a copiarlo"); return; }
    }
    g->plays++;
    g->lastPlayed = GamesNow();
    GamesSave(s_games);
    H64_INFO("[launch] %s (%08X): %s", g->name, g->titleId, g->path);
    activity_launch(g->titleId);
    fans_on_exit();
    xb_audio_ui_sound(XB_SFX_LAUNCH);
    // as the file manager's (games start from there): the music not stopped first (the next title ends it), the path
    // as it is - stopping the music's thread and voice here, games came back to the dashboard
    UiImageFlush(dev);
    LaunchImage(g->path);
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
            {
                // the scraper's section for it, unless its path or a hand chose one
                const int sec = GamesPathSection(s_paths, g.path);
                g.catAuto = r.cat;
                g.cat = g.catHand ? g.catHand - 1 : sec ? sec - 1 : g.catAuto;
            }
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
    if (d.discs > 1) _snprintf(text, sizeof(text) - 1, L("Xbox 360  " UI_CH_MIDDOT "  Disco %d de %d  " UI_CH_MIDDOT "  Title ID %08X"), d.disc, d.discs, g->titleId);
    else _snprintf(text, sizeof(text) - 1, L("Xbox 360  " UI_CH_MIDDOT "  Title ID %08X"), g->titleId);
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

// The updater's plugin (laika_plugin.xex.avail): asked about once, over every screen (proto_plugin_ranking 1). A on
// "Activar" puts it in place and loads it now; "Ahora no" leaves it for Ajustes > Consola > Plugin de LAUNCH.
#define PLUGIN_ASKED "game:\\data\\plugin_offer.txt"
static int s_plugOffer, s_plugOfferSel;

void PluginActivate(void)
{
    HANDLE dl = NULL;
    if (GetFileAttributesA(PLUGIN_FILE ".avail") == (DWORD)-1) return;
    DeleteFileA(PLUGIN_FILE);
    if (!MoveFileA(PLUGIN_FILE ".avail", PLUGIN_FILE)) { Toast("No se pudo activar el plugin"); return; }
    DeleteFileA(PLUGIN_MARK);
    plugin_load();
    if (PluginLoadedAny()) Toast("Plugin activado: pulsa el bot\xC3\xB3n Xbox para verlo en la gu\xC3\xAD" "a");
    else if (!(XexGetModuleHandle("launch.xex", &dl) >= 0 && dl)) Toast("Plugin activado: necesita DashLaunch para cargarse");
    else Toast("Plugin activado: se carga al reiniciar la consola");
}

static void plug_offer_check(void)
{
    s_plugOffer = GetFileAttributesA(PLUGIN_FILE ".avail") != (DWORD)-1 && GetFileAttributesA(PLUGIN_ASKED) == (DWORD)-1 &&
                  GetFileAttributesA(PLUGIN_FILE) == (DWORD)-1;
    s_plugOfferSel = 0;
}

static void plug_offer_input(WORD b)
{
    FILE *f;
    if (b & (XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_DPAD_RIGHT)) s_plugOfferSel ^= 1;
    if (!(b & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_B))) return;
    CreateDirectoryA("game:\\data", NULL);
    if ((f = fopen(PLUGIN_ASKED, "w")) != NULL) { fputs((b & XINPUT_GAMEPAD_A) && !s_plugOfferSel ? "1\n" : "0\n", f); fclose(f); }
    s_plugOffer = 0;
    if ((b & XINPUT_GAMEPAD_A) && !s_plugOfferSel) PluginActivate();
    else Toast("Puedes activarlo en Ajustes > Consola > Plugin de LAUNCH");
}

static void plug_offer_draw(void)
{
    static const char *const head[3] = { "Temperaturas en la gu\xC3\xAD" "a", "LAIKA Online en la gu\xC3\xAD" "a", "Tus horas en juegos de Xbox 360" };
    static const char *const sub[3] = { "CPU, GPU, RAM y chasis en \xC2\xBA" "C y \xC2\xBA" "F", "Qui\xC3\xA9n est\xC3\xA1 en l\xC3\xAD" "nea, sin salir del juego",
                                        "Para el ranking global (Social > Ranking)" };
    static const char *const rows[5] = { "Inicio de Xbox", "Iniciar sesi\xC3\xB3n", "Crear perfil", "Abrir la bandeja", "LAIKA Online" };
    char text[96];
    int k;
    const float px = 250, py = 110, pw = 780, ph = 500, gx = px + 30, gy = py + 110;
    if (!s_plugOffer) return;
    UiRect(-HOME_BLEED, -HOME_BLEED, UI_WIDTH + HOME_BLEED * 2, UI_HEIGHT + HOME_BLEED * 2, D3DCOLOR_ARGB(190, 6, 7, 12));
    UiRoundRect(px, py, pw, ph, 22, D3DCOLOR_ARGB(255, 30, 33, 44), D3DCOLOR_ARGB(255, 22, 24, 33));   // (opaque: nothing behind shows)
    UiRoundRing(px, py, pw, ph, 22, 1, D3DCOLOR_ARGB(70, 255, 255, 255));
    // a plug: its body and two prongs, in a round badge
    UiCircle(px + 52, py + 58, 26, D3DCOLOR_ARGB(255, 36, 42, 66));
    UiRoundRect(px + 42, py + 54, 20, 16, 4, D3DCOLOR_ARGB(255, 120, 200, 60), D3DCOLOR_ARGB(255, 120, 200, 60));
    UiRect(px + 46, py + 44, 3, 10, D3DCOLOR_ARGB(255, 120, 200, 60));
    UiRect(px + 55, py + 44, 3, 10, D3DCOLOR_ARGB(255, 120, 200, 60));
    UiRect(px + 51, py + 70, 3, 8, D3DCOLOR_ARGB(255, 120, 200, 60));
    UiText(UI_BOLD, 26, px + 92, py + 48, COL_TEXT, "Nuevo: el plugin de LAUNCH", UI_LEFT);
    _snprintf(text, sizeof(text) - 1, L("LAIKA Launch %s lo trae listo para usar"), H64_VERSION_STRING);
    text[sizeof(text) - 1] = 0;
    UiText(UI_REGULAR, 14, px + 92, py + 76, COL_DIM, text, UI_LEFT);
    // the Guide as it looks with it: a little picture of it
    UiRoundRect(gx, gy, 330, 172, 6, D3DCOLOR_ARGB(255, 222, 226, 230), D3DCOLOR_ARGB(255, 200, 204, 210));
    UiRect(gx, gy, 330, 18, D3DCOLOR_ARGB(255, 30, 32, 38));
    UiText(UI_BOLD, 11, gx + 10, gy + 9, COL_TEXT, "Gu\xC3\xAD" "a Xbox", UI_LEFT);
    for (k = 0; k < 5; k++)
    {
        const float y = gy + 24 + k * 20;
        if (!k) UiRect(gx + 40, y, 250, 19, D3DCOLOR_ARGB(255, 16, 124, 16));
        else UiRect(gx + 40, y + 19, 250, 1, D3DCOLOR_ARGB(255, 180, 184, 190));
        UiText(UI_REGULAR, 11, gx + 48, y + 10, !k ? COL_TEXT : D3DCOLOR_ARGB(255, 40, 42, 48), rows[k], UI_LEFT);
    }
    UiCircle(gx + 270, gy + 24 + 4 * 20 + 10, 3, COL_GREEN);
    UiText(UI_BOLD, 10, gx + 280, gy + 24 + 4 * 20 + 10, D3DCOLOR_ARGB(255, 40, 42, 48), "1", UI_LEFT);
    for (k = 0; k < 4; k++)
    {
        static const char *const t[4] = { "CPU 54\xC2\xBA", "GPU 50\xC2\xBA", "RAM 47\xC2\xBA", "Chasis 33\xC2\xBA" };
        const float x = gx + 44 + (k % 2) * 124, y = gy + 136 + (k / 2) * 16;
        UiText(UI_REGULAR, 9, x, y, D3DCOLOR_ARGB(255, 60, 64, 72), t[k], UI_LEFT);
        UiRect(x, y + 6, 110, 1, D3DCOLOR_ARGB(255, 16, 140, 16));
    }
    // what it brings
    for (k = 0; k < 3; k++)
    {
        const float y = gy + 18 + k * 56;
        UiCircle(px + 392, y, 5, COL_GREEN);
        UiText(UI_BOLD, 16, px + 406, y, COL_TEXT, head[k], UI_LEFT);
        UiText(UI_REGULAR, 12, px + 406, y + 21, COL_DIM, sub[k], UI_LEFT);
    }
    UiRoundRect(px + 30, py + 300, pw - 60, 62, 10, COL_PANEL2, COL_PANEL2);
    UiText(UI_REGULAR, 13, px + 48, py + 320, COL_DIM, "Se carga al encender la consola (necesita DashLaunch). Los avisos dentro de los juegos siguen", UI_LEFT);
    UiText(UI_REGULAR, 13, px + 48, py + 342, COL_DIM, "apagados. Puedes cambiarlo en Ajustes > Consola > Plugin de LAUNCH.", UI_LEFT);
    for (k = 0; k < 2; k++)
    {
        const float bx = px + 30 + k * 370, by = py + 396;
        const int sel = k == s_plugOfferSel;
        const D3DCOLOR fill = sel ? D3DCOLOR_ARGB(255, 82, 120, 240) : D3DCOLOR_ARGB(255, 40, 44, 64);
        if (sel) UiRoundRect(bx - 3, by - 3, 356, 56, 13, COL_TEXT, COL_TEXT);
        UiRoundRect(bx, by, 350, 50, 11, fill, fill);
        UiText(sel ? UI_BOLD : UI_REGULAR, 18, bx + 175, by + 25, COL_TEXT, k ? "Ahora no" : "Activar el plugin", UI_CENTER);
    }
    DrawFooter("A:Elegir|B:Ahora no", NULL);
}

// While the boot screen plays: what the home shows first made ready (as LAIKA 64's intro reads its list's pictures) -
// the covers of the games played last and of each section's newest, the home game's background - so the home opens
// with them there instead of filling in over its first seconds. Once a frame, before drawing.
static void boot_preload(IDirect3DDevice9 *dev)
{
    static int asked;
    if (!asked)
    {
        int idx[CHAN_MAX], row, n, k;
        asked = 1;
        for (row = 0; row <= DOCK_COUNT; row++)
        {
            n = chan_games(row, idx);
            for (k = 0; k < n && k < 16; k++)
                if (s_games[idx[k]].titleId) cover_ask(dev, s_games[idx[k]].titleId);
        }
        // then the rest of the library, after those (Canales' rows and the library open with their covers there:
        // COVER_SLOTS holds a library this big)
        for (k = 0; k < (int)s_games.size() && k < COVER_SLOTS - 32; k++)
            if (s_games[k].titleId) cover_ask(dev, s_games[k].titleId);
    }
    bg_update(home_bg_game(), 1);
    if ((g_settings.homeStyle == HOME_TILES || g_settings.homeStyle == HOME_X360) && home_game()) art_want(home_game()->titleId);   // Mosaico's card
    textures_take(dev);
}

// ---- The boot screen (the approved design, B): the jump to hyperspace; as it slows, eleven stars fly out of the
// field to their places in the constellation round Laika and thin lines join them; Laika lands in the middle with a
// little bounce, "LAIKA LAUNCH" under her; then the constellation and the name fade and her head flies, small, to the
// top left of the home (boot_fly_draw), where it stays. 2.45 s; A, B or START skip it. ----
#define BOOT_STARS 360
#define BOOT_FOCAL 520.0f
#define BOOT_LOGO 500.0f   // the constellation's square (its points are in 600ths of it)
#define BOOT_HEAD 350.0f   // Laika's height in it
#define BOOT_CONST 11
struct BootStar { float x, y, z, ph; D3DCOLOR col; };
static BootStar s_bootStar[BOOT_STARS];
static unsigned s_bootSeed = 0x2468ACE1u;
// the constellation's stars round her, from its centre (the logo's)
static const float s_bootConst[BOOT_CONST][2] = {
    { -10.8f, -243.9f }, { 79.1f, -239.8f }, { 184.5f, -143.1f }, { 257.5f, 13.0f }, { 216.9f, 120.4f }, { 75.0f, 249.5f },
    { -55.8f, 259.6f }, { -175.4f, 190.0f }, { -264.7f, 16.9f }, { -210.4f, -102.2f }, { -151.9f, -200.0f } };
static float s_bootFrom[BOOT_CONST][2];   // where each one flies in from
static IDirect3DTexture9 *s_bootHead;      // Laika, big: kept for her flight to the header
static int s_bootHeadW, s_bootHeadH;
static float s_bootFlyAt, s_bootFlyX, s_bootFlyY, s_bootFlyH;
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
// 0 to 1 past it a little and back (a landing)
static float boot_back(float x)
{
    x = x < 0 ? 0 : x > 1 ? 1 : x;
    x -= 1;
    return 1 + 2.7f * x * x * x + 1.7f * x * x;
}
// The flight's speed `u` seconds after the jump: quick up, a moment flat out, slowing to the stars' drift.
static float boot_speed(float u)
{
    float s;
    if (u < 0) return 0;
    if (u < 0.3f) { s = boot_ease(u / 0.3f); return 6.0f * s * s; }
    if (u < 0.45f) return 6.0f;
    if (u < 0.85f) { s = boot_ease((u - 0.45f) / 0.4f); return 6.0f * (1 - s) + 0.05f; }
    return 0.05f;
}
// The constellation round (cx, cy): its stars `m` of the way from where they flew in from, the lines between them
// drawn `lines` of their length.
static void boot_constellation(float cx, float cy, float m, float lines, float a)
{
    float p[BOOT_CONST][2];
    const float upto = lines * (BOOT_CONST - 1);
    int i;
    for (i = 0; i < BOOT_CONST; i++)
    {
        p[i][0] = s_bootFrom[i][0] + (cx + s_bootConst[i][0] * BOOT_LOGO / 600 - s_bootFrom[i][0]) * m;
        p[i][1] = s_bootFrom[i][1] + (cy + s_bootConst[i][1] * BOOT_LOGO / 600 - s_bootFrom[i][1]) * m;
    }
    for (i = 0; i < BOOT_CONST - 1; i++)
    {
        float f = upto - i, xy[4];
        if (f <= 0) break;
        if (f > 1) f = 1;
        xy[0] = p[i][0];
        xy[1] = p[i][1];
        xy[2] = p[i][0] + (p[i + 1][0] - p[i][0]) * f;
        xy[3] = p[i][1] + (p[i + 1][1] - p[i][1]) * f;
        UiPolyline(xy, 2, 1.4f, 1.0f, D3DCOLOR_ARGB((int)(170 * a), 140, 170, 255));
    }
    for (i = 0; i < BOOT_CONST; i++)
    {
        const float r = i % 3 == 0 ? 3.2f : 2.0f;
        UiShadow(p[i][0] - r * 2, p[i][1] - r * 2, r * 4, r * 4, r * 2, r * 5, D3DCOLOR_ARGB((int)(150 * a), 160, 190, 255));
        UiCircle(p[i][0], p[i][1], r, D3DCOLOR_ARGB((int)(255 * a), 255, 255, 255));
    }
}

static void boot_screen(IDirect3DDevice9 *dev)
{
    const float total = 2.45f, jump = 0.2f, start = UiTime(), cx = UI_WIDTH * 0.5f, cy = UI_HEIGHT * 0.5f - 40;
    float last = start, u = 0;
    int i, nw = 0, nh = 0, jumped = 0;
    IDirect3DTexture9 *name = NULL;
    UiInput in;
    u8 *px = h64_png_decode(s_launchNamePng, sizeof(s_launchNamePng), &nw, &nh, LAUNCH_NAME_W * LAUNCH_NAME_H);
    if (px) { name = UiImageCreate(dev, px, nw, nh); free(px); }
    px = h64_png_decode(s_laikaHeadPng, sizeof(s_laikaHeadPng), &s_bootHeadW, &s_bootHeadH, LAIKA_HEAD_W * LAIKA_HEAD_H);
    if (px) { s_bootHead = UiImageCreate(dev, px, s_bootHeadW, s_bootHeadH); free(px); }
    UiInputInit(&in);
    for (i = 0; i < BOOT_STARS; i++) boot_star_new(&s_bootStar[i], cx, UI_HEIGHT * 0.5f, 0.4f, 4.0f);
    for (i = 0; i < BOOT_CONST; i++)
    {
        s_bootFrom[i][0] = boot_rand(60, UI_WIDTH - 60);
        s_bootFrom[i][1] = boot_rand(60, UI_HEIGHT - 60);
    }
    for (;;)
    {
        const float now = UiTime(), t = now - start, dt = now - last > 0.1f ? 0.1f : now - last;
        const WORD down = UiInputPoll(&in);
        float fade, v, out, sa, k, n;
        u = t - jump;
        last = now;
        if (t >= total || (t > 0.3f && (down & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_B | XINPUT_GAMEPAD_START)))) break;
        if (!jumped && u >= 0) { jumped = 1; xb_audio_ui_sound(XB_SFX_LAUNCH); }
        fade = t < 0.2f ? t / 0.2f : 1.0f;
        v = boot_speed(u);
        out = 1 - boot_ease((u - 1.95f) / 0.25f);   // the constellation and the name, before her flight
        boot_preload(dev);
        dev->Clear(0, NULL, D3DCLEAR_TARGET, D3DCOLOR_ARGB(255, 2, 2, 8), 1.0f, 0);
        UiBegin(dev);
        UiShadow(cx - 450, cy - 240, 900, 520, 260, 200, D3DCOLOR_ARGB((int)((26 + 30 * v / 6) * fade), 60, 30, 120));   // a faint nebula
        boot_stars(cx, UI_HEIGHT * 0.5f, v, dt, now, fade);
        sa = boot_ease((u - 0.25f) / 0.2f) * out * fade;
        if (sa > 0) boot_constellation(cx, cy, boot_ease((u - 0.35f) / 0.6f), boot_ease((u - 0.9f) / 0.35f), sa);
        k = boot_back((u - 0.75f) / 0.4f);
        if (k > 0.02f && s_bootHead && s_bootHeadH)
        {
            const float h = BOOT_HEAD * k, w = h * s_bootHeadW / s_bootHeadH;
            UiShadow(cx - h * 0.45f, cy - h * 0.45f, h * 0.9f, h * 0.9f, h * 0.45f, h * 0.3f, D3DCOLOR_ARGB((int)(80 * out), 90, 70, 220));
            UiImage(s_bootHead, cx - w * 0.5f, cy - h * 0.5f, w, h, 0, D3DCOLOR_ARGB(255, 255, 255, 255));
        }
        n = boot_ease((u - 1.15f) / 0.35f) * out;
        if (n > 0 && name && nh)
        {
            const float h = 44, w = h * nw / nh;
            UiImage(name, cx - w * 0.5f, cy + BOOT_LOGO * 0.5f - 4, w, h, 0, D3DCOLOR_ARGB((int)(255 * n), 255, 255, 255));
        }
        UiEnd();
        UiPresent(dev);
    }
    s_brandName = name;   // (kept: Ajustes' brand)
    s_brandNW = nw;
    s_brandNH = nh;
    // her flight to the top of the home, over its first frames (from where she is: small if it was skipped early)
    s_bootFlyX = cx;
    s_bootFlyY = cy;
    s_bootFlyH = BOOT_HEAD * (u > 0.75f ? boot_back((u - 0.75f) / 0.4f) : 0.3f);
    s_bootFlyAt = UiTime();
    s_bootFlying = s_bootHead != NULL;
}

// The end of the boot over the home's first frames: the dark and its stars fading away, Laika's head flying to its
// place at the top left; then the header draws it there.
static void boot_fly_draw(void)
{
    static float last;
    static int first = 1;
    float now = UiTime();
    if (first && s_bootFlying)
    {
        // its time from the home's first frame (whatever the start did between them, the flight is seen whole)
        first = 0;
        s_bootFlyAt = now;
    }
    const float q = (now - s_bootFlyAt) / 0.6f, e = boot_ease(q), a = 1 - boot_ease(q * 1.15f);
    const float th = HEADER_HEAD_H, tx = 48 + header_head_w() * 0.5f, ty = 39;
    float h, w;
    if (!s_bootFlying) return;
    if (q >= 1)
    {
        s_bootFlying = 0;
        if (!s_brandHead) { s_brandHead = s_bootHead; s_brandHW = s_bootHeadW; s_brandHH = s_bootHeadH; }   // (kept: Ajustes' brand)
        else UiImageRelease(LLDevice(), s_bootHead);
        s_bootHead = NULL;
        return;
    }
    if (a > 0)
    {
        UiRect(-200, -200, UI_WIDTH + 400, UI_HEIGHT + 400, D3DCOLOR_ARGB((int)(255 * a), 2, 2, 8));
        boot_stars(UI_WIDTH * 0.5f, UI_HEIGHT * 0.5f, 0.05f, last > 0 && now - last < 0.1f ? now - last : 0.016f, now, a);
    }
    last = now;
    h = s_bootFlyH + (th - s_bootFlyH) * e;
    w = h * s_bootHeadW / s_bootHeadH;
    UiImage(s_bootHead, s_bootFlyX + (tx - s_bootFlyX) * e - w * 0.5f, s_bootFlyY + (ty - s_bootFlyY) * e - h * 0.5f, w, h, 0,
            D3DCOLOR_ARGB(255, 255, 255, 255));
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
    NetForAllTitles();
    plugin_load();
    plug_offer_check();   // (a plugin the updater brought: asked about once)
    BackupApplyPending();   // a restore staged before the restart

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
    // The system's own screen saver off: after minutes without a press it came on, and the sound changed with it
    // until the next press (user report 12-24). LAUNCH has its own screen saver.
    XEnableScreenSaver(FALSE);
    SettingsLoad(&g_settings);
    UiSetTranslate(L);   // everything drawn in the chosen language (ll_lang.cpp)
    SettingsApply(&g_settings);
    ParentalLoad();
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
    FanLogModel();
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
    ChatStart();   // (the home's section shows its last message)
    SocialStart();   // (the messages and requests: the LAIKA Online tile's dot, the notices)
    AccountStart();
    Play360Collect(s_games);   // (the Xbox 360 games played since: their minutes for the ranking)
    Play360Send();
    Play360Names(s_games);     // (their names for the plugin: what the player is playing, shown online)
    WeatherStart();
    UpdateCheckStart(H64_VERSION_STRING);   // GitHub's latest release, in the background
    SystemSetBackupFlush(backup_flush);
    TuStart();
    DiscStart();
    LibRequestScan(s_paths, s_games);   // new games found at every start, like Aurora
    boot_screen(dev);
    TvGpuInit(dev);   // (LL_FFMPEG: the device shared with the video decoder from here on)
    if (g_settings.startTab > 0 && g_settings.startTab <= TAB_EMU && tab_shown(g_settings.startTab))
    {
        // START > Interfaz > Abrir al arrancar: a section's list (B goes to the home)
        home_open_tab(g_settings.startTab);
        screen = SCR_LIBRARY;
    }
    UiInputInit(&in);   // (the start: boot_fly_draw takes the boot's dark away)

    for (;;)
    {
        WORD b = UiInputPoll(&in);
        Game *g;
        OnlineSetWanted(screen == SCR_HOME || screen == SCR_ONLINE || screen == SCR_CHAT);
        // nobody at the console: Social asks the server nothing (its database's daily reads are every player's)
        SocialSetIdle(s_saver || GetTickCount() - s_lastInput > 20 * 60000);
        SocialSetQuiet(quick_dnd());
        plugin_settled();
        {
            // LAIKA Online's page opened or left: Social's reads follow it (faster while it shows)
            static int onlineWas;
            if ((screen == SCR_ONLINE) != onlineWas)
            {
                onlineWas = screen == SCR_ONLINE;
                if (onlineWas) SocialScreenOpen();
                else SocialScreenClose();
            }
        }
        static DWORD drawnAt;
        const int lean = UiDeviceLean();   // a video playing: the device the decoder's but to draw (see below)
        if (!lean)
        {
            UiDeviceLock();   // (held for the whole frame, as before; a no-op unless a video just ended)
            apply_worker(dev);
        }
        disc_update();
        {
            char v[32];
            if (UpdatePluginFetched()) plug_offer_check();   // (a LAUNCH from 1.4: its plugin just brought)
            if (UpdateCheckTake(v, sizeof(v)))
            {
                char text[96];
                _snprintf(text, sizeof(text) - 1, L("LAIKA Launch %s disponible: Ajustes > Consola"), v);
                text[sizeof(text) - 1] = 0;
                Toast(text);
            }
        }
        g = selected();
        temps_tick();
        notices_update();
        {
            // a scan or a scrape asked by hand: the music waits (it goes on where it was when it ends); the ones LAUNCH does by
            // itself (at every start) leave it playing
            static DWORD scrapeAt;
            static int scrapePaused;
            if (GetTickCount() - scrapeAt >= 500)
            {
                xb_audio_music_hold(screen == SCR_RADIO || screen == SCR_TV || screen == SCR_HUB || RadioPlaying());
                LibStatus ls;
                scrapeAt = GetTickCount();
                LibGetStatus(&ls);
                JobStatus js;
                int wait;
                JobGet(&js);
                if (ls.phase == LIB_IDLE && s_manualLib && !scrapePaused && GetTickCount() - s_manualAt > 5000) s_manualLib = 0;
                // ...and copying, moving or deleting files (Archivos): no music while they go on
                wait = (ls.phase != LIB_IDLE && s_manualLib) || js.busy;
                if (wait && !scrapePaused) { scrapePaused = 1; xb_audio_music_pause(1); H64_INFO("[main] music paused: library %d, files %d", ls.phase, js.busy); }
                else if (!wait && scrapePaused)
                {
                    scrapePaused = 0;
                    s_manualLib = 0;
                    xb_audio_music_pause(0);
                }
            }
        }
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
            // (R3 no longer opens the search in the library: L3 + R3 is the screenshot; Buscar is in Ajustes > Herramientas)
            b &= ~XINPUT_GAMEPAD_RIGHT_THUMB;
        }

        if (s_plugOffer && !s_saver) { plug_offer_input(b); b = 0; }
        if (PinActive())
        {
            // the PIN asked: every button a digit; what it was asked for done once it is right
            if (PinInput(b) == 1)
                switch (PinWhat())
                {
                case PA_PLAY: s_pinPass = 1; if (s_pinGame) launch(dev, s_pinGame); break;
                case PA_SETTINGS: s_settingsBack = PinArg(); SystemScreenOpen(); s_settingsBefore = g_settings; screen = SCR_SYSTEM; UiFade(0.25f); break;
                case PA_HIDDEN: hidden_toggle(); break;
                case PA_EXIT: quick_leave(dev, PinArg()); break;
                }
            b = 0;
        }
        else if (!s_saver) music_stick(screen == SCR_RADIO || screen == SCR_TV || screen == SCR_HUB);
        if (disc_input(dev, b, &screen)) b = 0;
        if (s_quickOpen)
        {
            const int q = quick_input(dev, b);
            if (q == 2) { FilesScreenOpen(); s_toolBack = screen; screen = SCR_FILES; UiFade(0.25f); }
            else if (q)
            {
                if (ParentalNeeds(PA_SETTINGS, NULL)) PinOpen(PA_SETTINGS, NULL, screen);
                else { s_settingsBack = screen; SystemScreenOpen(); s_settingsBefore = g_settings; screen = SCR_SYSTEM; UiFade(0.25f); }
            }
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
            if ((b & XINPUT_GAMEPAD_BACK) && g_settings.viewLock) Toast("Las vistas est\xC3\xA1n bloqueadas (START > Interfaz)");
            else if (b & XINPUT_GAMEPAD_BACK)
            {
                char text[64];
                g_settings.view = (g_settings.view + 1) % VIEW_COUNT;
                if (g_settings.view == VIEW_SHELF) g_settings.view = (g_settings.view + 1) % VIEW_COUNT;   // (the shelf: gone)
                g_settings.tabView[s_tab] = g_settings.view;   // this tab only
                SettingsSave(&g_settings);
                view_enter();
                s_pos = (float)s_sel;
                _snprintf(text, sizeof(text) - 1, L("Vista: %s"), L(s_viewNames[g_settings.view]));
                text[sizeof(text) - 1] = 0;
                Toast(text);
            }
            if (b & (XINPUT_GAMEPAD_RIGHT_SHOULDER | XINPUT_GAMEPAD_LEFT_SHOULDER))
            {
                remember_selection();
                char text[64];
                do s_tab = (s_tab + (b & XINPUT_GAMEPAD_RIGHT_SHOULDER ? 1 : TAB_COUNT - 1)) % TAB_COUNT;
                while (!tab_shown(s_tab));
                build_view();
                s_pos = (float)s_sel;
                view_enter();
                if (s_tab == TAB_RECENT) _snprintf(text, sizeof(text) - 1, "%s", L(s_tabNames[s_tab]));
                else _snprintf(text, sizeof(text) - 1, "%s  " UI_CH_MIDDOT "  %d", L(s_tabNames[s_tab]), tab_count(s_tab));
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
                else if (want == GOWANT_DELETED && g)
                {
                    // its files gone: out of the library (saved), back where the details came from
                    const int at = (int)(g - &s_games[0]);
                    char t[160];
                    _snprintf(t, sizeof(t) - 1, L("%s eliminado"), g->name);
                    t[sizeof(t) - 1] = 0;
                    remember_selection();
                    if (at >= 0 && at < (int)s_games.size()) s_games.erase(s_games.begin() + at);
                    GamesSave(s_games);
                    build_view();
                    if (s_searchIndexReady) search_index_build();
                    Toast(t);
                    screen = s_detBack;
                    s_detBack = SCR_LIBRARY;
                    UiFade(0.25f);
                }
            }
            else if (!g || details_input(dev, g, b)) { screen = s_detBack; s_detBack = SCR_LIBRARY; }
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
                case MENU_SYSTEM:
                    if (ParentalNeeds(PA_SETTINGS, NULL)) PinOpen(PA_SETTINGS, NULL, s_settingsBack);
                    else { SystemScreenOpen(); s_settingsBefore = g_settings; screen = SCR_SYSTEM; }
                    break;
                case MENU_HIDDEN: hidden_ask(); break;
                }
                if (screen != SCR_MENU) UiFade(0.25f);
                if (screen == SCR_SCAN) { s_scanPop = 0; s_picking = 0; }
            }
            break;
        case SCR_SCAN:
            if (scan_input(b)) screen = s_toolBack;
            break;
        case SCR_FILES:
        {
            const int r = FilesScreenInput(b);
            if (r == 1)
            {
                screen = s_toolBack;
                if (screen == SCR_HUB && s_filesFromHub) { s_toolBack = s_hubBack; s_filesFromHub = 0; }   // (back to Ver y escuchar)
            }
            else if (r == 2)
            {
                // a video: Ver y escuchar's player, B back to the files (their own way back kept)
                s_filesBack = s_toolBack;
                s_toolBack = SCR_FILES;
                HubWatchFile(FilesVideo());
                screen = SCR_HUB;
            }
            break;
        }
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
        case SCR_RADIO:
            if (RadioScreenInput(b)) { HubScreenOpen(); screen = SCR_HUB; }
            break;
        case SCR_TV:
            if (TvScreenInput(b)) { HubScreenOpen(); screen = SCR_HUB; }
            break;
        case SCR_CHAT:
        {
            const int r = ChatScreenInput(b);
            if (r == CHAT_BACK) screen = s_toolBack;
            else if (r == CHAT_LINK)
            {
                // the profile to link: LAIKA Online > Cuenta, B back to the chat (its own way back kept)
                s_chatBack = s_toolBack;
                s_toolBack = SCR_CHAT;
                OnlineOpenAccount(0);
                OnlineRefresh();
                screen = SCR_ONLINE;
            }
            break;
        }
        case SCR_HUB:
        {
            const int r = HubScreenInput(b);
            if (r == HUB_BACK)
            {
                screen = s_toolBack;
                if (screen == SCR_FILES) s_toolBack = s_filesBack;
            }
            else if (r == HUB_TV) screen = SCR_TV;
            else if (r == HUB_RADIO) screen = SCR_RADIO;
            else if (r == HUB_FILES)
            {
                // "Mis archivos": the file manager, B back here (Ver y escuchar's own way back kept)
                s_hubBack = s_toolBack;
                s_toolBack = SCR_HUB;
                s_filesFromHub = 1;
                FilesScreenOpen();
                screen = SCR_FILES;
            }
            break;
        }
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
            else if (r == 9) hidden_ask();
            else if (r == 10) { WeatherScreenOpen(); screen = SCR_WEATHER; }
            else if (r == 12)
            {
                // a backup restored (staged): LAUNCH started again without saving over it
                H64_INFO("[main] LAIKA Launch started again to restore a backup");
                fans_on_exit();
                xb_audio_music_stop();
                UiImageFlush(dev);
                XLaunchNewImage("game:\\default.xex", 0);
            }
            else if (r == 11)
            {
                // the update installed: LAUNCH started again (its new default.xex)
                settings_done(&s_settingsBefore);
                H64_INFO("[main] LAIKA Launch started again after its update");
                leave_tidy(dev);
                XLaunchNewImage("game:\\default.xex", 0);
                SettingsApply(&g_settings);
            }
            if (r >= 3 && r != 9 && r != 11 && r != 12) UiFade(0.25f);
            break;
        }
        case SCR_ONLINE:
            if (!OnlineScreenInput(b) && (b & XINPUT_GAMEPAD_B))
            {
                screen = s_toolBack;
                if (screen == SCR_CHAT) { ChatScreenOpen(); s_toolBack = s_chatBack; }   // (back from linking the profile)
            }
            break;
        }

        // the cover flow glides to the selection
        s_pos += (s_sel - s_pos) * 0.22f;
        if (fabsf(s_sel - s_pos) < 0.002f) s_pos = (float)s_sel;
        if (lean)
        {
            // a video: drawn at most every 30 ms (the device let go meanwhile: the decoder's GPU work goes there), then
            // the device taken for the covers, the textures and the frame
            if (GetTickCount() - drawnAt < 30) { Sleep(3); continue; }
            UiDeviceLock();
        }
        drawnAt = GetTickCount();
        covers_update(dev);
        textures_take(dev);
        GameOptsUpdate();
        if (screen == SCR_HOME) bg_update(home_bg_game(), 1);
        else bg_update(selected(), screen == SCR_LIBRARY || screen == SCR_DETAILS);

        dev->Clear(0, NULL, D3DCLEAR_TARGET, COL_BG, 1.0f, 0);
        UiBegin(dev);
        UiZoomPush(0);
        {
            // the cinema view: the usual background (the fan art, with its settings) over the whole screen, unless the
            // soft cover of a game without one covers it all
            const int cinema = screen == SCR_LIBRARY && g_settings.view == VIEW_CINEMA && !s_view.empty();
            if (!cinema || !cinema_soft_whole()) draw_background(screen == SCR_LIBRARY || screen == SCR_DETAILS || (screen == SCR_HOME && g_settings.homeStyle == HOME_CHANNELS));
            if (cinema) cinema_back();
            UiZoomPush(1);
        }
        if (screen == SCR_WEATHER) WeatherSkyDraw();   // (Clima's sky over the backdrop, under the header)
        if (screen != SCR_HOME && screen != SCR_SYSTEM && !(screen == SCR_TV && TvScreenFull()) && !(screen == SCR_HUB && HubScreenFull()))   // (Ajustes: its own logo and clock, as LAIKA 64's; a channel full screen)
        {
            char where[64];
            _snprintf(where, sizeof(where) - 1, L("Biblioteca  " UI_CH_MIDDOT "  %s"), L(s_tabNames[s_tab]));
            where[sizeof(where) - 1] = 0;
            draw_header(screen == SCR_LIBRARY ? where : NULL, screen == SCR_SYSTEM, screen == SCR_LIBRARY);
        }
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
        case SCR_RADIO: RadioScreenDraw(); break;
        case SCR_TV: TvScreenDraw(); break;
        case SCR_HUB: HubScreenDraw(); break;
        case SCR_CHAT: ChatScreenDraw(); break;
        case SCR_SYSTEM: SystemScreenDraw(); break;
        }
        draw_notice();   // (every screen: Ajustes, Radio, TV, a video full screen too)
        draw_disc_pop();
        quick_draw();
        music_bars();
        PinDraw();
        plug_offer_draw();
        if (s_saver) { UiZoomPush(0); draw_saver(); UiZoomPush(1); }
        if (s_toast[0])
        {
            DWORD age = GetTickCount() - s_toastAt;
            if (age < 2500) draw_toast(age / 1000.0f, 2.5f);
            else s_toast[0] = 0;
        }
        boot_fly_draw();
        UiEnd();
        UiPresent(dev);
    }
}
