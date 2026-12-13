// LAIKA Launch - scans and scraping on a worker thread (see ll_scrape.h).
#include "ll_scrape.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <deque>

#include "../../core/common/h64_log.h"
#include "../../core/common/h64_png.h"
#include "ll_media.h"
#include "ll_settings.h"
#include "ll_ss.h"
#include "xb_net.h"
#include "xb_ui.h"

#define COVER_W 256
#define UNITY "xboxunity.net"
#define UNITY_ASSETS "assets.xboxunity.net"

static CRITICAL_SECTION s_lock;
static HANDLE s_wake;
static LibStatus s_status;

// Requests and answers, under s_lock.
static int s_wantScan;
static std::vector<ScanPath> s_scanPaths;
static std::vector<Game> s_scanKnown, s_scanDone;
static int s_scanReady;
static std::deque<Game> s_todo;
static std::deque<Game> s_verify;   // cached ScreenScraper matches to check (LibRequestVerify)
static std::deque<ScrapeResult> s_results;

static void copy_str(char *dst, const char *src, size_t size)
{
    strncpy(dst, src, size - 1);
    dst[size - 1] = 0;
}

// ---- Covers on disk (ll_media.cpp's raw files) ----
unsigned char *CoverLoad(DWORD titleId, int *w, int *h)
{
    char path[128];
    CoverFile(titleId, path, sizeof(path));
    return RawLoad(path, w, h);
}

void CoverDelete(DWORD titleId)
{
    char path[128];
    CoverFile(titleId, path, sizeof(path));
    DeleteFileA(path);
}

// ---- A little JSON: the string after "key": in `json` (from `from`), escapes decoded ----
static const char *json_string(const char *json, const char *key, char *out, int size)
{
    char pat[48];
    const char *p;
    int o = 0;
    _snprintf(pat, sizeof(pat) - 1, "\"%s\":\"", key);
    pat[sizeof(pat) - 1] = 0;
    out[0] = 0;
    p = strstr(json, pat);
    if (!p) return NULL;
    p += strlen(pat);
    while (*p && *p != '"' && o < size - 4)
    {
        if (*p == '\\' && p[1])
        {
            p++;
            if (*p == 'u' && p[1] && p[2] && p[3] && p[4])
            {
                char hex[5];
                unsigned c;
                memcpy(hex, p + 1, 4);
                hex[4] = 0;
                c = (unsigned)strtoul(hex, NULL, 16);
                p += 5;
                if (c < 0x80) out[o++] = (char)c;
                else if (c < 0x800) { out[o++] = (char)(0xC0 | (c >> 6)); out[o++] = (char)(0x80 | (c & 63)); }
                else { out[o++] = (char)(0xE0 | (c >> 12)); out[o++] = (char)(0x80 | ((c >> 6) & 63)); out[o++] = (char)(0x80 | (c & 63)); }
                continue;
            }
            out[o++] = *p == 'n' ? ' ' : *p == 't' ? ' ' : *p;
            p++;
            continue;
        }
        out[o++] = *p++;
    }
    out[o] = 0;
    return p;
}

// ---- What scraping follows (Ajustes > Biblioteca), set from the main thread ----
static ScrapePrefs s_prefs;

void LibSetPrefs(const ScrapePrefs *p)
{
    EnterCriticalSection(&s_lock);
    s_prefs = *p;
    LeaveCriticalSection(&s_lock);
}

// ---- XboxUnity's covers ----
int UnityCoverList(DWORD titleId, UnityCover *out, int max)
{
    char path[160], id[16], official[8], date[32];
    u8 *body = NULL;
    u32 len = 0;
    int n = 0, status;
    _snprintf(path, sizeof(path) - 1, "/Resources/Lib/CoverInfo.php?titleid=%08X", titleId);
    path[sizeof(path) - 1] = 0;
    status = NetGet(UNITY, path, 1, &body, &len, 512 * 1024, NULL, 0);
    if (status == 200 && body)
    {
        const char *p = (const char *)body;
        while (n < max && (p = json_string(p, "CoverID", id, sizeof(id))) != NULL)
        {
            json_string(p, "Official", official, sizeof(official));
            json_string(p, "UploadedDate", date, sizeof(date));
            out[n].id = strtoul(id, NULL, 10);
            out[n].official = official[0] == '1';
            out[n].year = atoi(date);
            if (out[n].id) n++;
        }
    }
    free(body);
    return n;
}

int UnityCoverPath(DWORD titleId, unsigned long coverId, char *host, int hostSize, char *path, int pathSize)
{
    // Cover.php answers with a broken redirect ("http:/assets.xboxunity.net/web/Covers/<id>/<cover>/Cover.png"): its
    // path read, not followed (the file may be .jpg or .png, the title ID's folder in either case), then asked of
    // that host over HTTPS
    char location[256], ask[96];
    const char *at;
    u32 len = 0;
    _snprintf(ask, sizeof(ask) - 1, "/Resources/Lib/Cover.php?size=large&cid=%lu", coverId);
    ask[sizeof(ask) - 1] = 0;
    location[0] = 0;
    NetGet(UNITY, ask, 0, NULL, &len, 0, location, sizeof(location));
    at = strstr(location, UNITY_ASSETS);
    if (at && at[strlen(UNITY_ASSETS)] == '/') _snprintf(path, pathSize - 1, "%s", at + strlen(UNITY_ASSETS));
    else _snprintf(path, pathSize - 1, "/web/Covers/%08X/%lu/Cover.jpg", titleId, coverId);
    path[pathSize - 1] = 0;
    strncpy(host, UNITY_ASSETS, hostSize - 1);
    host[hostSize - 1] = 0;
    return 1;
}

// A picture downloaded and saved fitted (ll_media's MediaFit): 1 when saved.
static int fetch_save(const char *host, const char *path, int fit, int w, int h, const char *saveTo, int *status)
{
    u8 *body = NULL;
    u32 len = 0;
    int ok = 0;
    *status = NetGet(host, path, 1, &body, &len, 8 * 1024 * 1024, NULL, 0);
    if (*status == 200 && body)
    {
        int ow, oh;
        unsigned char *px = MediaFit(body, (long)len, fit, w, h, &ow, &oh);
        if (px) { ok = RawSave(saveTo, px, ow, oh); free(px); }
    }
    free(body);
    return ok;
}

// The same over plain HTTP (NetGetPlain: download.xbox.com's pictures).
static int fetch_save_plain(const char *host, const char *path, int fit, int w, int h, const char *saveTo, int *status)
{
    u8 *body = NULL;
    u32 len = 0;
    int ok = 0;
    *status = NetGetPlain(host, path, &body, &len, 8 * 1024 * 1024);
    if (*status == 200 && body)
    {
        int ow, oh;
        unsigned char *px = MediaFit(body, (long)len, fit, w, h, &ow, &oh);
        if (px) { ok = RawSave(saveTo, px, ow, oh); free(px); }
    }
    free(body);
    return ok;
}

// The oldest cover marked official, else the oldest. Anyone uploads covers and marks them official (GTA San
// Andreas' newest "official" one is a Chucky fan cover): the first ones uploaded are the shops' own.
static unsigned long unity_best(DWORD titleId)
{
    static UnityCover list[64];
    unsigned long oldest = 0xFFFFFFFF, oldestOfficial = 0xFFFFFFFF;
    int n = UnityCoverList(titleId, list, 64), i;
    for (i = 0; i < n; i++)
    {
        if (list[i].id < oldest) oldest = list[i].id;
        if (list[i].official && list[i].id < oldestOfficial) oldestOfficial = list[i].id;
    }
    return oldestOfficial != 0xFFFFFFFF ? oldestOfficial : oldest != 0xFFFFFFFF ? oldest : 0;
}

// XboxUnity's English name of the title ("" when it does not know it); `type` its kind (360, XBLA...) when wanted.
static void unity_name(DWORD titleId, char *name, int size, char *type, int typeSize)
{
    char path[128], id[16];
    u8 *body = NULL;
    u32 len = 0;
    name[0] = 0;
    if (type) type[0] = 0;
    _snprintf(path, sizeof(path) - 1, "/Resources/Lib/TitleList.php?search=%08X&page=0&count=1", titleId);
    path[sizeof(path) - 1] = 0;
    if (NetGet(UNITY, path, 1, &body, &len, 256 * 1024, NULL, 0) == 200 && body)
    {
        json_string((const char *)body, "TitleID", id, sizeof(id));
        if (strtoul(id, NULL, 16) == titleId)
        {
            json_string((const char *)body, "Name", name, size);
            if (type) json_string((const char *)body, "TitleType", type, typeSize);
        }
    }
    free(body);
}

// ---- Scraping one game ----
static void scrape_one(const Game &g, ScrapeResult *r)
{
    static SsInfo ss;   // (large: off the stack; the worker thread's alone)
    ScrapePrefs pr;
    char path[700], host[64], value[128], unityName[96], file[128], where[48];
    u8 *body = NULL;
    u32 len = 0;
    int status = 0, haveCover = 0, haveSs = 0;
    EnterCriticalSection(&s_lock);
    pr = s_prefs;
    LeaveCriticalSection(&s_lock);
    copy_str(r->path, g.path, sizeof(r->path));
    copy_str(r->name, g.name, sizeof(r->name));
    r->cat = g.catAuto;   // the section it has by itself (one picked by hand stays, main.cpp)
    r->scraped = SCRAPE_MISSING;
    r->newBackground = 0;
    if (!g.titleId)
    {
        H64_INFO("[scrape] %s: no title ID", g.path);
        return;
    }

    // XboxUnity: the title's English name and kind (360, XBLA, homebrew...)
    unityName[0] = 0;
    _snprintf(path, sizeof(path) - 1, "/Resources/Lib/TitleList.php?search=%08X&page=0&count=1", g.titleId);
    path[sizeof(path) - 1] = 0;
    status = NetGet(UNITY, path, 1, &body, &len, 256 * 1024, NULL, 0);
    if (status == 200 && body)
    {
        char id[16];
        json_string((const char *)body, "TitleID", id, sizeof(id));
        if (strtoul(id, NULL, 16) == g.titleId)
        {
            json_string((const char *)body, "Name", unityName, sizeof(unityName));
            json_string((const char *)body, "TitleType", value, sizeof(value));
            if (g.catAuto != CAT_EMU && g.catAuto != CAT_XBOX)
            {
                if (!_stricmp(value, "XBLA")) r->cat = CAT_ARCADE;
                else if (!_stricmp(value, "360")) r->cat = CAT_360;
                else if (value[0]) r->cat = CAT_HOMEBREW;
            }
        }
        else if (g.kind == KIND_XEX && g.catAuto == CAT_360) r->cat = CAT_HOMEBREW;   // unknown to XboxUnity: not a retail game
    }
    free(body);
    body = NULL;

    // ScreenScraper, for the retail games: names and covers by region, fan art
    if (r->cat == CAT_360 || r->cat == CAT_ARCADE)
        haveSs = SsLookup(g.titleId, unityName[0] ? unityName : g.name, &ss);

    // The name, unless named by hand: a package's own (in the language asked, ll_games.cpp) or ScreenScraper's of the
    // region for "del juego"; XboxUnity's; ScreenScraper's
    if (!g.renamed && g.cat != CAT_EMU)
    {
        const char *ssName = haveSs ? SsBestName(&ss, pr.nameRegion) : NULL;
        if (pr.nameSource == NAMESRC_UNITY) { if (unityName[0]) copy_str(r->name, unityName, sizeof(r->name)); }
        else if (pr.nameSource == NAMESRC_SS) { if (ssName) copy_str(r->name, ssName, sizeof(r->name)); else if (unityName[0]) copy_str(r->name, unityName, sizeof(r->name)); }
        else
        {
            if (ssName) copy_str(r->name, ssName, sizeof(r->name));
            else if (unityName[0]) copy_str(r->name, unityName, sizeof(r->name));
        }
    }

    // The cover, unless picked by hand: ScreenScraper's of the region (another of its regions when allowed), else
    // XboxUnity's
    CoverFile(g.titleId, file, sizeof(file));
    if (g.coverLocked && GetFileAttributesA(file) != 0xFFFFFFFF)
    {
        haveCover = 1;
        strcpy(where, "picked");
    }
    if (!haveCover && haveSs)
    {
        const SsMedia *box = SsBestBox(&ss, pr.coverRegion, pr.regionFallback == 0);
        if (box && SsMediaPath(ss.gameId, box->media, 600, host, sizeof(host), path, sizeof(path)))
        {
            haveCover = fetch_save(host, path, FIT_COVER, COVER_W, COVER_W * 2, file, &status);
            _snprintf(where, sizeof(where) - 1, "ScreenScraper %s", box->region);
            where[sizeof(where) - 1] = 0;
        }
        memset(path, 0, sizeof(path));
    }
    if (!haveCover)
    {
        unsigned long best = unity_best(g.titleId);
        if (best && UnityCoverPath(g.titleId, best, host, sizeof(host), path, sizeof(path)))
        {
            haveCover = fetch_save(host, path, FIT_COVER, COVER_W, COVER_W * 2, file, &status);
            _snprintf(where, sizeof(where) - 1, "XboxUnity %lu", best);
            where[sizeof(where) - 1] = 0;
        }
        else strcpy(where, "none listed");
    }
    if (haveCover) r->scraped = SCRAPE_DONE;

    // The background when the game's own is to be the picture and it has none yet: ScreenScraper's fan art, else a
    // screenshot of it, else the one the game had on the Xbox Live marketplace (Xbox.com: the dashboard's
    // background of its page - most Arcade games and some on disc; also for games ScreenScraper does not know)
    if (pr.extras && (r->cat == CAT_360 || r->cat == CAT_ARCADE) && (g.bgMode == BG_PICTURE || (g.bgMode == BG_DEFAULT && pr.gameBg == GAMEBG_FANART)))
    {
        char bg[128];
        BackgroundFile(g.titleId, bg, sizeof(bg));
        if (GetFileAttributesA(bg) == 0xFFFFFFFF)
        {
            const SsMedia *art = haveSs ? (ss.fanarts ? &ss.fanart[0] : ss.shots ? &ss.shot[0] : NULL) : NULL;
            int st;
            if (art && SsMediaPath(ss.gameId, art->media, 1280, host, sizeof(host), path, sizeof(path)))
                r->newBackground = fetch_save(host, path, FIT_FILL, BG_SAVE_W, BG_SAVE_H, bg, &st);
            memset(path, 0, sizeof(path));
            if (!r->newBackground)
            {
                _snprintf(path, sizeof(path) - 1, "/content/images/66acd000-77fe-1000-9115-d802%08X/1033/background.jpg", g.titleId);
                path[sizeof(path) - 1] = 0;
                // plain HTTP: its HTTPS certificate is another domain's (a public picture, nothing sent)
                r->newBackground = fetch_save_plain("download.xbox.com", path, FIT_FILL, BG_SAVE_W, BG_SAVE_H, bg, &st);
                H64_INFO("[scrape] %08X: Xbox.com background %s (HTTP %d)", g.titleId, r->newBackground ? "saved" : "none", st);
            }
        }
    }
    H64_INFO("[scrape] %08X %s: %s (%s, HTTP %d)%s", g.titleId, r->name, haveCover ? "cover" : "no cover", where, status,
             r->newBackground ? ", background" : "");
}

// ---- The thread ----
static DWORD WINAPI lib_thread(LPVOID)
{
    for (;;)
    {
        int scan = 0;
        Game job;
        int haveJob = 0;
        WaitForSingleObject(s_wake, 1000);
        EnterCriticalSection(&s_lock);
        if (s_wantScan)
        {
            scan = 1;
            s_wantScan = 0;
            s_status.phase = LIB_SCANNING;
            s_status.folders = 0;
        }
        LeaveCriticalSection(&s_lock);
        if (scan)
        {
            std::vector<ScanPath> paths;
            std::vector<Game> known, found;
            EnterCriticalSection(&s_lock);
            paths = s_scanPaths;
            known = s_scanKnown;
            LeaveCriticalSection(&s_lock);
            GamesScan(paths, known, &found, &s_status.folders);
            EnterCriticalSection(&s_lock);
            s_scanDone = found;
            s_scanReady = 1;
            s_status.phase = LIB_IDLE;
            LeaveCriticalSection(&s_lock);
            continue;
        }
        for (;;)
        {
            EnterCriticalSection(&s_lock);
            haveJob = !s_todo.empty();
            if (haveJob)
            {
                job = s_todo.front();
                s_todo.pop_front();
                s_status.phase = LIB_SCRAPING;
                copy_str(s_status.current, job.name, sizeof(s_status.current));
            }
            else if (s_status.phase == LIB_SCRAPING) s_status.phase = LIB_IDLE;
            LeaveCriticalSection(&s_lock);
            if (!haveJob)
            {
                // nothing to scrape: one cached match checked against XboxUnity's name; a wrong one dropped and the
                // game scraped (only it: its name, cover, background)
                Game v;
                int have;
                EnterCriticalSection(&s_lock);
                have = !s_verify.empty();
                if (have) { v = s_verify.front(); s_verify.pop_front(); }
                LeaveCriticalSection(&s_lock);
                if (!have) break;
                if (s_status.online < 0) s_status.online = NetStart(0) ? 1 : 0;
                if (s_status.online == 1)
                {
                    static SsInfo info;   // (large: off the stack)
                    char un[96];
                    unity_name(v.titleId, un, sizeof(un), NULL, 0);
                    if (un[0] && SsCached(v.titleId, &info) && !SsMatches(&info, un))
                    {
                        H64_INFO("[scrape] %08X: ScreenScraper's \"%s\" is not \"%s\": asked again", v.titleId, info.names ? info.name[0].text : "?", un);
                        SsForget(v.titleId);
                        EnterCriticalSection(&s_lock);
                        s_todo.push_back(v);
                        s_status.total++;
                        LeaveCriticalSection(&s_lock);
                    }
                }
                continue;
            }
            if (s_status.online < 0) s_status.online = NetStart(0) ? 1 : 0;
            {
                ScrapeResult r;
                if (s_status.online == 1) scrape_one(job, &r);
                else
                {
                    copy_str(r.path, job.path, sizeof(r.path));
                    copy_str(r.name, job.name, sizeof(r.name));
                    r.cat = job.catAuto;
                    r.scraped = SCRAPE_NONE;   // tried again once there is a network
                    r.newBackground = 0;
                }
                EnterCriticalSection(&s_lock);
                s_results.push_back(r);
                s_status.done++;
                if (r.scraped == SCRAPE_DONE) s_status.found++;
                else if (r.scraped == SCRAPE_MISSING) s_status.missing++;
                LeaveCriticalSection(&s_lock);
            }
            if (s_wantScan) break;
        }
    }
    return 0;
}

void LibStart(void)
{
    HANDLE t;
    InitializeCriticalSection(&s_lock);
    s_wake = CreateEvent(NULL, FALSE, FALSE, NULL);
    memset(&s_status, 0, sizeof(s_status));
    s_status.online = -1;
    t = CreateThread(NULL, 256 * 1024, lib_thread, NULL, CREATE_SUSPENDED, NULL);
    if (t)
    {
        XSetThreadProcessor(t, 4);
        ResumeThread(t);
        CloseHandle(t);
    }
}

void LibRequestScan(const std::vector<ScanPath> &paths, const std::vector<Game> &known)
{
    EnterCriticalSection(&s_lock);
    s_scanPaths = paths;
    s_scanKnown = known;
    s_wantScan = 1;
    s_status.phase = LIB_SCANNING;
    s_status.folders = 0;
    LeaveCriticalSection(&s_lock);
    SetEvent(s_wake);
}

void LibRequestVerify(const std::vector<Game> &games)
{
    int i;
    EnterCriticalSection(&s_lock);
    for (i = 0; i < (int)games.size(); i++) s_verify.push_back(games[i]);
    if (s_status.online == 0) s_status.online = -1;
    LeaveCriticalSection(&s_lock);
    SetEvent(s_wake);
}

void LibRequestScrape(const std::vector<Game> &games)
{
    int i;
    EnterCriticalSection(&s_lock);
    if (s_todo.empty()) s_status.done = s_status.total = s_status.found = s_status.missing = 0;
    for (i = 0; i < (int)games.size(); i++) s_todo.push_back(games[i]);
    s_status.total += (int)games.size();
    if (s_status.online == 0) s_status.online = -1;   // try the network again
    LeaveCriticalSection(&s_lock);
    SetEvent(s_wake);
}

int LibTakeScan(std::vector<Game> *out)
{
    int got;
    EnterCriticalSection(&s_lock);
    got = s_scanReady;
    if (got)
    {
        *out = s_scanDone;
        s_scanDone.clear();
        s_scanReady = 0;
    }
    LeaveCriticalSection(&s_lock);
    return got;
}

int LibTakeResult(ScrapeResult *r)
{
    int got;
    EnterCriticalSection(&s_lock);
    got = !s_results.empty();
    if (got)
    {
        *r = s_results.front();
        s_results.pop_front();
    }
    LeaveCriticalSection(&s_lock);
    return got;
}

void LibGetStatus(LibStatus *s)
{
    EnterCriticalSection(&s_lock);
    *s = s_status;
    LeaveCriticalSection(&s_lock);
}
