// LAIKA Launch - the game library (see ll_games.h).
#include "ll_games.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../core/common/h64_log.h"

#define DB_FILE "game:\\data\\games.db"
#define INI_FILE "game:\\launch.ini"

static void copy_str(char *dst, const char *src, size_t size)
{
    strncpy(dst, src, size - 1);
    dst[size - 1] = 0;
}

static DWORD be32(const unsigned char *p) { return ((DWORD)p[0] << 24) | ((DWORD)p[1] << 16) | ((DWORD)p[2] << 8) | p[3]; }

static int contains_nocase(const char *hay, const char *needle)
{
    size_t n = strlen(needle);
    for (; *hay; hay++)
        if (!_strnicmp(hay, needle, n)) return 1;
    return 0;
}

DWORD GamesNow(void)
{
    SYSTEMTIME st;
    FILETIME ft;
    ULARGE_INTEGER u;
    GetSystemTime(&st);
    SystemTimeToFileTime(&st, &ft);
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    // FILETIME counts 100 ns from 1601; 2000-01-01 is 12591158400 s later.
    return (DWORD)(u.QuadPart / 10000000ULL - 12591158400ULL);
}

// ---- Scan paths ----
void GamesLoadPaths(std::vector<ScanPath> *out)
{
    FILE *f = fopen(INI_FILE, "r");
    char line[300];
    out->clear();
    if (f)
    {
        while (fgets(line, sizeof(line), f))
        {
            ScanPath p;
            char *bar, *end = line + strlen(line);
            while (end > line && (end[-1] == '\n' || end[-1] == '\r' || end[-1] == ' ')) *--end = 0;
            if (_strnicmp(line, "path=", 5)) continue;
            memset(&p, 0, sizeof(p));
            p.depth = 2;
            bar = strchr(line + 5, '|');
            if (bar)
            {
                char *sec;
                *bar++ = 0;
                sec = strchr(bar, '|');
                if (sec)
                {
                    int k;
                    *sec++ = 0;
                    for (k = 1; k <= CAT_COUNT; k++)
                        if (!_stricmp(sec, GamesSectionKey(k))) p.section = k;
                }
                if (!_stricmp(bar, "content")) p.content = 1;
                else p.depth = atoi(bar);
            }
            copy_str(p.path, line + 5, sizeof(p.path));
            if (p.path[0]) out->push_back(p);
        }
        fclose(f);
    }
    if (out->empty())
    {
        static const struct { const char *path; int depth, content; } defaults[] = {
            { "Hdd1:\\", 2, 0 },  { "Usb0:\\", 2, 0 },  { "Usb1:\\", 2, 0 },
            { "Hdd1:\\Content\\0000000000000000", 0, 1 }, { "Usb0:\\Content\\0000000000000000", 0, 1 },
        };
        int i;
        for (i = 0; i < (int)(sizeof(defaults) / sizeof(defaults[0])); i++)
        {
            ScanPath p;
            memset(&p, 0, sizeof(p));
            copy_str(p.path, defaults[i].path, sizeof(p.path));
            p.depth = defaults[i].depth;
            p.content = defaults[i].content;
            out->push_back(p);
        }
        GamesSavePaths(*out);   // written out so that it can be edited (FTP) like Aurora's paths
    }
}

const char *GamesSectionKey(int section)
{
    static const char *const keys[CAT_COUNT] = { "360", "arcade", "apps", "emu", "xbox" };   // CAT_* order
    return section >= 1 && section <= CAT_COUNT ? keys[section - 1] : "";
}

const char *GamesSectionName(int section)
{
    switch (section - 1)
    {
    case CAT_360: return "Xbox 360";
    case CAT_ARCADE: return "Arcade";
    case CAT_XBOX: return "Xbox Cl\xC3\xA1sico";
    case CAT_HOMEBREW: return "V\xC3\xAD" "deo y apps";
    case CAT_EMU: return "Emuladores";
    }
    return "Autom\xC3\xA1tica";
}

DWORD GamesSectionColour(int section)
{
    switch (section - 1)
    {
    case CAT_360: return 0x6EC85A;
    case CAT_ARCADE: return 0xF0AA3C;
    case CAT_XBOX: return 0x5AAAF0;
    case CAT_HOMEBREW: return 0xE65A8C;
    case CAT_EMU: return 0xAA78FA;
    }
    return 0x969CAC;
}

int GamesSectionAt(int index)
{
    static const int order[CAT_COUNT + 1] = { 0, CAT_360 + 1, CAT_ARCADE + 1, CAT_XBOX + 1, CAT_HOMEBREW + 1, CAT_EMU + 1 };
    return index >= 0 && index <= CAT_COUNT ? order[index] : 0;
}

int GamesPathSection(const std::vector<ScanPath> &paths, const char *file)
{
    size_t best = 0;
    int i, sec = 0;
    for (i = 0; i < (int)paths.size(); i++)
    {
        const size_t len = strlen(paths[i].path);
        if (len > best && !_strnicmp(file, paths[i].path, len)) { best = len; sec = paths[i].section; }
    }
    return sec;
}

void GamesSavePaths(const std::vector<ScanPath> &paths)
{
    FILE *f = fopen(INI_FILE, "w");
    int i;
    if (!f) return;
    fputs("; LAIKA Launch - carpetas donde se buscan juegos (tambien se editan en START > Escanear y scrapear).\n"
          "; path=<carpeta>|<niveles de subcarpetas>   o   path=<carpeta con juegos GOD / Arcade>|content\n"
          "; y si todo lo de esa carpeta va a una seccion: |360, |arcade, |xbox, |apps o |emu al final\n", f);
    for (i = 0; i < (int)paths.size(); i++)
    {
        const char *sec = GamesSectionKey(paths[i].section);
        if (paths[i].content) fprintf(f, "path=%s|content%s%s\n", paths[i].path, sec[0] ? "|" : "", sec);
        else fprintf(f, "path=%s|%d%s%s\n", paths[i].path, paths[i].depth, sec[0] ? "|" : "", sec);
    }
    fclose(f);
}

// ---- Reading the files ----
// The title ID of a XEX2 file (its execution info header), 0 when unreadable.
static DWORD xex_title_id(const char *file)
{
    unsigned char head[24], pair[8], info[24];
    DWORD count, i, id = 0;
    FILE *f = fopen(file, "rb");
    if (!f) return 0;
    if (fread(head, 1, 24, f) == 24 && !memcmp(head, "XEX2", 4))
    {
        count = be32(head + 20);
        if (count > 64) count = 64;
        for (i = 0; i < count; i++)
        {
            if (fseek(f, 24 + i * 8, SEEK_SET) || fread(pair, 1, 8, f) != 8) break;
            if (be32(pair) == 0x00040006)
            {
                if (!fseek(f, (long)be32(pair + 4), SEEK_SET) && fread(info, 1, 24, f) == 24) id = be32(info + 12);
                break;
            }
        }
    }
    fclose(f);
    return id;
}

int GamesIsDisc(const Game *g) { return !_strnicmp(g->path, "Dvd:", 4); }

int GamesMediaInfo(const char *path, int kind, PackageInfo *out)
{
    unsigned char head[24], pair[8], info[24];
    DWORD count, i;
    int ok = 0;
    FILE *f;
    memset(out, 0, sizeof(*out));
    if (kind == KIND_STFS) return GamesPackageInfo(path, out);
    f = fopen(path, "rb");
    if (!f) return 0;
    if (fread(head, 1, 24, f) == 24 && !memcmp(head, "XEX2", 4))
    {
        count = be32(head + 20);
        if (count > 64) count = 64;
        for (i = 0; i < count; i++)
        {
            if (fseek(f, 24 + i * 8, SEEK_SET) || fread(pair, 1, 8, f) != 8) break;
            if (be32(pair) == 0x00040006)
            {
                // the execution info: media ID, version, base version, title ID, platform, type, disc, discs
                if (!fseek(f, (long)be32(pair + 4), SEEK_SET) && fread(info, 1, 24, f) == 24)
                {
                    out->mediaId = be32(info);
                    out->version = be32(info + 4);
                    out->baseVersion = be32(info + 8);
                    out->titleId = be32(info + 12);
                    out->disc = info[18];
                    out->discs = info[19];
                    ok = 1;
                }
                break;
            }
        }
    }
    fclose(f);
    return ok;
}

// UTF-16 (big-endian) to UTF-8, up to the first NUL.
static void utf16be_to_utf8(const unsigned char *src, int chars, char *out, int size)
{
    int i, o = 0;
    for (i = 0; i < chars; i++)
    {
        unsigned c = ((unsigned)src[i * 2] << 8) | src[i * 2 + 1];
        if (!c) break;
        if (c < 0x80) { if (o + 1 >= size) break; out[o++] = (char)c; }
        else if (c < 0x800) { if (o + 2 >= size) break; out[o++] = (char)(0xC0 | (c >> 6)); out[o++] = (char)(0x80 | (c & 63)); }
        else { if (o + 3 >= size) break; out[o++] = (char)(0xE0 | (c >> 12)); out[o++] = (char)(0x80 | ((c >> 6) & 63)); out[o++] = (char)(0x80 | (c & 63)); }
    }
    out[o] = 0;
}

void GamesCleanName(char *name)
{
    static const struct { const char *from, *to; } map[] = {
        { "\xE2\x84\xA2", "" }, { "\xC2\xAE", "" }, { "\xC2\xA9", "" },                                   // TM, (R), (C)
        { "\xC2\xA0", " " }, { "\xE2\x80\x80", " " }, { "\xE2\x80\x82", " " }, { "\xE2\x80\x83", " " },   // odd spaces
        { "\xE2\x80\x89", " " }, { "\xE2\x80\xAF", " " }, { "\xE3\x80\x80", " " },
        { "\xE2\x80\x98", "'" }, { "\xE2\x80\x99", "'" }, { "\xE2\x80\x9C", "\"" }, { "\xE2\x80\x9D", "\"" },   // quotes
        { "\xE2\x80\x93", "-" }, { "\xE2\x80\x94", "-" }, { "\xE2\x80\xA6", "..." },                       // dashes, ellipsis
    };
    char out[256];
    const char *p = name;
    int o = 0, i;
    while (*p && o < (int)sizeof(out) - 4)
    {
        for (i = 0; i < (int)(sizeof(map) / sizeof(map[0])); i++)
        {
            size_t n = strlen(map[i].from);
            if (!strncmp(p, map[i].from, n))
            {
                const char *t = map[i].to;
                while (*t && o < (int)sizeof(out) - 4) out[o++] = *t++;
                p += n;
                break;
            }
        }
        if (i < (int)(sizeof(map) / sizeof(map[0]))) continue;
        out[o++] = *p++;
    }
    out[o] = 0;
    // spaces squeezed, none at the ends
    {
        char *s = out, *w = name;
        int space = 0;
        while (*s == ' ') s++;
        for (; *s; s++)
        {
            if (*s == ' ') { space = 1; continue; }
            if (space && w != name) *w++ = ' ';
            space = 0;
            *w++ = *s;
        }
        *w = 0;
    }
}

static int s_nameSlot;
void GamesSetNameSlot(int slot) { s_nameSlot = slot; }

// An STFS package (CON / LIVE / PIRS): its title ID and display name. 1 when it is one.
static int stfs_info(const char *file, DWORD *titleId, char *name, int nameSize)
{
    unsigned char *h = (unsigned char *)malloc(0xD00);
    int ok = 0;
    FILE *f;
    if (!h) return 0;
    f = fopen(file, "rb");
    if (f)
    {
        if (fread(h, 1, 0xD00, f) == 0xD00 && (!memcmp(h, "CON ", 4) || !memcmp(h, "LIVE", 4) || !memcmp(h, "PIRS", 4)))
        {
            *titleId = be32(h + 0x360);
            // 18 display names of 0x80 bytes from 0x411, one per language; the one asked when it has one
            if (s_nameSlot > 0 && s_nameSlot < 9) utf16be_to_utf8(h + 0x411 + s_nameSlot * 0x80, 0x40, name, nameSize);
            else name[0] = 0;
            if (!name[0]) utf16be_to_utf8(h + 0x411, 0x40, name, nameSize);
            ok = 1;
        }
        fclose(f);
    }
    free(h);
    return ok;
}

int GamesPackageInfo(const char *file, PackageInfo *out)
{
    unsigned char *h = (unsigned char *)malloc(0xD00);
    int ok = 0;
    FILE *f;
    memset(out, 0, sizeof(*out));
    if (!h) return 0;
    f = fopen(file, "rb");
    if (f)
    {
        if (fread(h, 1, 0xD00, f) == 0xD00 && (!memcmp(h, "CON ", 4) || !memcmp(h, "LIVE", 4) || !memcmp(h, "PIRS", 4)))
        {
            out->contentType = be32(h + 0x344);
            out->mediaId = be32(h + 0x354);
            out->version = be32(h + 0x358);
            out->baseVersion = be32(h + 0x35C);
            out->titleId = be32(h + 0x360);
            out->disc = h[0x366];
            out->discs = h[0x367];
            if (s_nameSlot > 0 && s_nameSlot < 9) utf16be_to_utf8(h + 0x411 + s_nameSlot * 0x80, 0x40, out->name, sizeof(out->name));
            if (!out->name[0]) utf16be_to_utf8(h + 0x411, 0x40, out->name, sizeof(out->name));
            ok = 1;
        }
        fclose(f);
    }
    free(h);
    return ok;
}

// ---- The scan ----
struct ScanState
{
    const std::vector<Game> *known;
    std::vector<Game> *out;
    volatile long *progress;
    const std::vector<ScanPath> *paths;   // the sections: the most precise path holding a game gives its own
};

static void add_game(ScanState *s, Game *g)
{
    int i;
    // this program, and the console's own titles (FFFE07D1: the dashboard's caches and progress)
    if (g->titleId == LL_TITLE_ID || (g->titleId & 0xFFFF0000) == 0xFFFE0000) return;
    GamesCleanName(g->name);
    for (i = 0; i < (int)s->out->size(); i++)
        if (!_stricmp((*s->out)[i].path, g->path)) return;   // two paths reaching the same folder
    for (i = 0; i < (int)s->known->size(); i++)
    {
        const Game &k = (*s->known)[i];
        if (!_stricmp(k.path, g->path))
        {
            g->fav = k.fav;
            g->plays = k.plays;
            g->lastPlayed = k.lastPlayed;
            g->scraped = k.scraped;
            g->renamed = k.renamed;
            g->coverLocked = k.coverLocked;
            g->bgMode = k.bgMode;
            g->hidden = k.hidden;
            g->catHand = k.catHand;
            // the name and tab it had win over the folder's / package's (the scraper's, or one given by hand), also when it
            // is to be scraped again
            if (k.name[0])
            {
                copy_str(g->name, k.name, sizeof(g->name));
                g->cat = k.catAuto;
            }
            break;
        }
    }
    // what was found kept as it is; its path's section over it (the most precise path's: Usb0:\Emulators over Usb0:\,
    // which found it first), the one picked by hand over both
    g->catAuto = g->cat;
    {
        const int sec = GamesPathSection(*s->paths, g->path);
        if (sec) g->cat = sec - 1;
    }
    if (g->catHand) g->cat = g->catHand - 1;
    s->out->push_back(*g);
}

static int skip_folder(const char *name)
{
    static const char *const skip[] = { "Content", "Cache", "$SystemUpdate", "mindex", "Compatibility", "Partition", "System Volume Information" };
    int i;
    if (name[0] == '.' || name[0] == '$') return 1;
    for (i = 0; i < (int)(sizeof(skip) / sizeof(skip[0])); i++)
        if (!_stricmp(name, skip[i])) return 1;
    return 0;
}

// The packages of one title's folder (<title ID>\00007000\<package>: Games on Demand, \000D0000\: Arcade).
static const struct { const char *type; int cat; } s_types[] = { { "00007000", CAT_360 }, { "000D0000", CAT_ARCADE } };

static void scan_title_folder(ScanState *s, const char *titleDir, const char *titleName)
{
    char pattern[300], dir[300], file[300];
    WIN32_FIND_DATA fd;
    HANDLE h;
    int t;
    InterlockedIncrement(s->progress);
    for (t = 0; t < 2; t++)
    {
        _snprintf(dir, sizeof(dir) - 1, "%s\\%s", titleDir, s_types[t].type);
        dir[sizeof(dir) - 1] = 0;
        _snprintf(pattern, sizeof(pattern) - 1, "%s\\*", dir);
        pattern[sizeof(pattern) - 1] = 0;
        h = FindFirstFile(pattern, &fd);
        if (h == INVALID_HANDLE_VALUE) continue;
        do
        {
            Game g;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;   // (a package's .data folder)
            _snprintf(file, sizeof(file) - 1, "%s\\%s", dir, fd.cFileName);
            file[sizeof(file) - 1] = 0;
            memset(&g, 0, sizeof(g));
            if (!stfs_info(file, &g.titleId, g.name, sizeof(g.name))) continue;
            if (!g.name[0]) copy_str(g.name, titleName, sizeof(g.name));
            copy_str(g.path, file, sizeof(g.path));
            g.kind = KIND_STFS;
            g.cat = s_types[t].cat;
            add_game(s, &g);
            break;   // one package per game and type (an Arcade game's first)
        } while (FindNextFile(h, &fd));
        FindClose(h);
    }
}

// A folder holding a 00007000 or 000D0000 folder: a title's Games on Demand / Arcade packages, wherever it is and
// whatever its name (Usb0:\GamesGOD\Bayonetta\53450813\00007000, Usb0:\JUEGOS NUEVOS\415407D7 CATHERINE\00007000;
// the title ID is read from the package).
static int is_title_folder(const char *dir, const char *name)
{
    char sub[300];
    int t;
    (void)name;
    for (t = 0; t < 2; t++)
    {
        DWORD a;
        _snprintf(sub, sizeof(sub) - 1, "%s\\%s", dir, s_types[t].type);
        sub[sizeof(sub) - 1] = 0;
        a = GetFileAttributesA(sub);
        if (a != 0xFFFFFFFF && (a & FILE_ATTRIBUTE_DIRECTORY)) return 1;
    }
    return 0;
}

// An original Xbox game's title ID and name: its XBE's certificate (little endian: the image header's base address
// at 0x104, the certificate's at 0x118; in it the title ID at 8 and the name, 40 UTF-16 letters, at 12). 0 when unread.
static DWORD le32(const unsigned char *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((DWORD)p[3] << 24); }
static DWORD xbe_info(const char *file, char *name, int size)
{
    unsigned char head[0x120], cert[0x5C];
    DWORD base, at, tid = 0;
    FILE *f = fopen(file, "rb");
    if (name && size) name[0] = 0;
    if (!f) return 0;
    if (fread(head, 1, sizeof(head), f) == sizeof(head) && !memcmp(head, "XBEH", 4))
    {
        base = le32(head + 0x104);
        at = le32(head + 0x118) - base;
        if (at < 0x10000 && fseek(f, (long)at, SEEK_SET) == 0 && fread(cert, 1, sizeof(cert), f) == sizeof(cert))
        {
            int i, o = 0;
            tid = le32(cert + 8);
            for (i = 0; i < 40 && name && o < size - 4; i++)
            {
                unsigned c = cert[12 + i * 2] | (cert[13 + i * 2] << 8);
                if (!c) break;
                if (c < 0x80) name[o++] = (char)c;
                else if (c < 0x800) { name[o++] = (char)(0xC0 | (c >> 6)); name[o++] = (char)(0x80 | (c & 63)); }
                else { name[o++] = (char)(0xE0 | (c >> 12)); name[o++] = (char)(0x80 | ((c >> 6) & 63)); name[o++] = (char)(0x80 | (c & 63)); }
            }
            if (name) name[o] = 0;
        }
    }
    fclose(f);
    return tid;
}

static void scan_folder(ScanState *s, const char *dir, const char *folderName, int depth)
{
    char pattern[300], file[300];
    WIN32_FIND_DATA fd;
    HANDLE h;
    InterlockedIncrement(s->progress);
    _snprintf(file, sizeof(file) - 1, "%s%sdefault.xex", dir, dir[strlen(dir) - 1] == '\\' ? "" : "\\");
    file[sizeof(file) - 1] = 0;
    if (folderName && GetFileAttributesA(file) != 0xFFFFFFFF)
    {
        Game g;
        memset(&g, 0, sizeof(g));
        copy_str(g.path, file, sizeof(g.path));
        copy_str(g.name, folderName, sizeof(g.name));
        g.kind = KIND_XEX;
        g.titleId = xex_title_id(file);
        g.cat = contains_nocase(dir, "emul") || contains_nocase(dir, "laika") || contains_nocase(dir, "retroarch") ? CAT_EMU : CAT_360;
        add_game(s, &g);
        return;   // a game's own folders are not games
    }
    _snprintf(file, sizeof(file) - 1, "%s%sdefault.xbe", dir, dir[strlen(dir) - 1] == '\\' ? "" : "\\");
    file[sizeof(file) - 1] = 0;
    if (folderName && GetFileAttributesA(file) != 0xFFFFFFFF)
    {
        // an original Xbox game: started as it is (the console's backward compatibility)
        Game g;
        char xname[96];
        memset(&g, 0, sizeof(g));
        copy_str(g.path, file, sizeof(g.path));
        g.titleId = xbe_info(file, xname, sizeof(xname));
        copy_str(g.name, xname[0] ? xname : folderName, sizeof(g.name));
        g.kind = KIND_XBE;
        g.cat = CAT_XBOX;
        add_game(s, &g);
        return;
    }
    if (folderName && is_title_folder(dir, folderName))
    {
        scan_title_folder(s, dir, folderName);
        return;
    }
    if (depth < 0) return;
    // At the last level the folders are still looked at for title ID folders (a GOD folder one level deeper than
    // the paths reach: Usb0:\games god\<title ID>\00007000 with Usb0:\ searched 2 levels deep).
    _snprintf(pattern, sizeof(pattern) - 1, "%s%s*", dir, dir[strlen(dir) - 1] == '\\' ? "" : "\\");
    pattern[sizeof(pattern) - 1] = 0;
    h = FindFirstFile(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do
    {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || skip_folder(fd.cFileName)) continue;
        _snprintf(file, sizeof(file) - 1, "%s%s%s", dir, dir[strlen(dir) - 1] == '\\' ? "" : "\\", fd.cFileName);
        file[sizeof(file) - 1] = 0;
        if (depth > 0) scan_folder(s, file, fd.cFileName, depth - 1);
        else if (is_title_folder(file, fd.cFileName)) scan_title_folder(s, file, fd.cFileName);
    } while (FindNextFile(h, &fd));
    FindClose(h);
}

// <Content>\<title ID>\<content type>\<package>: 00007000 Games on Demand, 000D0000 Arcade.
static void scan_content_titles(ScanState *s, const char *root)
{
    char pattern[300], dir[300];
    WIN32_FIND_DATA fd;
    HANDLE h;
    _snprintf(pattern, sizeof(pattern) - 1, "%s\\*", root);
    pattern[sizeof(pattern) - 1] = 0;
    h = FindFirstFile(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do
    {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || strlen(fd.cFileName) != 8) continue;
        _snprintf(dir, sizeof(dir) - 1, "%s\\%s", root, fd.cFileName);
        dir[sizeof(dir) - 1] = 0;
        scan_title_folder(s, dir, fd.cFileName);
    } while (FindNextFile(h, &fd));
    FindClose(h);
}

// The folders of a Content folder (16 characters: 0000000000000000 shared, E0000... a profile's), each holding title
// folders: an Arcade game bought by a profile sits in that profile's (Content\E0000...\<title ID>\000D0000).
static void scan_content_profiles(ScanState *s, const char *content, const char *skip)
{
    char pattern[300], dir[300];
    WIN32_FIND_DATA fd;
    HANDLE h;
    _snprintf(pattern, sizeof(pattern) - 1, "%s\\*", content);
    pattern[sizeof(pattern) - 1] = 0;
    h = FindFirstFile(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do
    {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || strlen(fd.cFileName) != 16 || (skip && !_stricmp(fd.cFileName, skip))) continue;
        _snprintf(dir, sizeof(dir) - 1, "%s\\%s", content, fd.cFileName);
        dir[sizeof(dir) - 1] = 0;
        scan_content_titles(s, dir);
    } while (FindNextFile(h, &fd));
    FindClose(h);
}

// A content path: a profile's folder (its titles, and those of the other profiles beside it), or the Content folder
// itself (every profile's).
static void scan_content(ScanState *s, const char *root)
{
    const char *last = strrchr(root, '\\');
    const char *name = last ? last + 1 : root;
    if (strlen(name) == 16)
    {
        char parent[300];
        scan_content_titles(s, root);
        copy_str(parent, root, sizeof(parent));
        parent[last - root] = 0;
        scan_content_profiles(s, parent, name);
    }
    else
    {
        scan_content_titles(s, root);   // (title folders right there)
        scan_content_profiles(s, root, NULL);
    }
}

void GamesScan(const std::vector<ScanPath> &paths, const std::vector<Game> &known, std::vector<Game> *out,
               volatile long *progress)
{
    ScanState s;
    int i;
    s.known = &known;
    s.paths = &paths;
    s.out = out;
    s.progress = progress;
    out->clear();
    for (i = 0; i < (int)paths.size(); i++)
    {
        size_t before = out->size();
        if (paths[i].content) scan_content(&s, paths[i].path);
        else scan_folder(&s, paths[i].path, NULL, paths[i].depth);
        H64_INFO("[scan] %s: %d games", paths[i].path, (int)(out->size() - before));
    }
}

// ---- The list kept between starts ----
// One game per line: kind, cat, titleId, fav, plays, lastPlayed, scraped, name, path, renamed, coverLocked, bgMode, hidden,
// catHand, catAuto (tab-separated; 0.2's lines end at path, 1.3's at hidden).
int GamesLoad(std::vector<Game> *out)
{
    FILE *f = fopen(DB_FILE, "r");
    char line[512];
    out->clear();
    if (!f) return 0;
    while (fgets(line, sizeof(line), f))
    {
        Game g;
        char *field[15], *p = line;
        int n = 0;
        char *end = line + strlen(line);
        while (end > line && (end[-1] == '\n' || end[-1] == '\r')) *--end = 0;
        while (n < 15)
        {
            field[n++] = p;
            p = strchr(p, '\t');
            if (!p) break;
            *p++ = 0;
        }
        if (n != 9 && n != 12 && n != 13 && n != 15) continue;
        memset(&g, 0, sizeof(g));
        g.kind = atoi(field[0]);
        g.cat = atoi(field[1]);
        g.titleId = strtoul(field[2], NULL, 16);
        g.fav = atoi(field[3]);
        g.plays = atoi(field[4]);
        g.lastPlayed = strtoul(field[5], NULL, 10);
        g.scraped = atoi(field[6]);
        copy_str(g.name, field[7], sizeof(g.name));
        copy_str(g.path, field[8], sizeof(g.path));
        GamesCleanName(g.name);
        if (n >= 13) g.hidden = atoi(field[12]);
        if (n >= 12)
        {
            g.renamed = atoi(field[9]);
            g.coverLocked = atoi(field[10]);
            g.bgMode = atoi(field[11]);
            if (g.bgMode < 0 || g.bgMode >= BG_COUNT) g.bgMode = BG_DEFAULT;
        }
        if (g.cat < 0 || g.cat >= CAT_COUNT) g.cat = CAT_360;
        g.catAuto = g.cat;
        if (n == 15)
        {
            g.catHand = atoi(field[13]);
            g.catAuto = atoi(field[14]);
            if (g.catHand < 0 || g.catHand > CAT_COUNT) g.catHand = 0;
            if (g.catAuto < 0 || g.catAuto >= CAT_COUNT) g.catAuto = g.cat;
        }
        if (GamesIsDisc(&g)) continue;   // the disc is added while it is in the tray (ll_disc.h)
        out->push_back(g);
    }
    fclose(f);
    return (int)out->size();
}

void GamesSave(const std::vector<Game> &games)
{
    FILE *f;
    int i;
    CreateDirectoryA("game:\\data", NULL);
    f = fopen(DB_FILE ".new", "w");
    if (!f) return;
    for (i = 0; i < (int)games.size(); i++)
    {
        const Game &g = games[i];
        if (GamesIsDisc(&g)) continue;
        fprintf(f, "%d\t%d\t%08X\t%d\t%d\t%lu\t%d\t%s\t%s\t%d\t%d\t%d\t%d\t%d\t%d\n", g.kind, g.cat, g.titleId, g.fav, g.plays,
                g.lastPlayed, g.scraped, g.name, g.path, g.renamed, g.coverLocked, g.bgMode, g.hidden, g.catHand, g.catAuto);
    }
    fclose(f);
    DeleteFileA(DB_FILE);
    MoveFileA(DB_FILE ".new", DB_FILE);
}
