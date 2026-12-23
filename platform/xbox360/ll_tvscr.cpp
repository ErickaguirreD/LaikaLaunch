// LAIKA Launch - TV's screen (T1): the groups at the left, the channels of the list chosen in the middle, the one
// chosen playing small at the right with its name; the lists under them (iptv-org's public lists of free channels -
// the console's country and some kinds -, the user's own .m3u files in game:\iptv and the addresses added). A shows
// the channel full screen (the D-pad changes it). The music is silent while it is open (xb_audio_music_hold).
#include <xtl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../core/common/h64_log.h"
#include "ll_common.h"
#include "ll_lang.h"
#include "ll_icons.h"
#include "ll_account.h"
#include "ll_settings.h"
#include "ll_tvplay.h"
#include "ll_radio.h"
#include "../../third_party/zlib/zlib.h"
#include "ll_tv.h"
#include "xb_audio.h"
#include "xb_net.h"

#define TV_FILE "game:\\data\\tv.txt"
#define TV_LISTS_FILE "game:\\data\\tv_lists.txt"
#define TV_DIR "game:\\iptv"
#define TV_CH_MAX 4000
#define TV_GROUPS 40
#define TV_LISTS 32
#define TV_FAV_MAX 100
#define TV_RECENT_MAX 20
#define TV_PREVIEW_MS 1200   // resting this long on a channel plays it in the small window
#define TV_CHECK_FILE "game:\\data\\tv_check.txt"
#define TV_CHECK_SLOTS 16384  // the channels checked, by their address's hash (open addressing)
#define TV_CHECK_DAYS 3       // a channel's answer kept this long

struct TvChannel { char name[80], url[400], group[40]; };
struct TvList { char name[64], src[400]; int kind, pluto; char region[4]; };   // pluto 2: Pluto's line-up of `region` ("" all)   // kind: 0 iptv-org, 1 a file of the console's, 2 an address added; pluto: only Pluto TV's channels kept
enum { TL_IPTVORG = 0, TL_FILE, TL_URL };

static const char *const s_orgCats[][2] = {
    { "news", "Noticias del mundo" }, { "music", "M\xC3\xBAsica" }, { "kids", "Infantil" }, { "movies", "Pel\xC3\xAD" "culas" },
    { "sports", "Deportes" }, { "documentary", "Documentales" } };

static CRITICAL_SECTION s_lock;
static int s_started;
static TvList s_lists[TV_LISTS];
static int s_listN, s_listSel, s_listShown = -1;
static int s_plutoMode = -1;   // 1: opened as Pluto TV (its lists only), 0: as TV (the others); -1 not chosen yet (TV)
static TvChannel *s_ch;                      // the list loaded (its channels)
static int s_chN;
static volatile LONG s_loadState;            // 0 nothing, 1 loading, 2 loaded, 3 failed
static volatile LONG s_loadGen;
static TvChannel s_fav[TV_FAV_MAX], s_recent[TV_RECENT_MAX];
static int s_favN, s_recentN;
static char s_groups[TV_GROUPS][40];
static int s_groupN;
enum { G_FAV = 0, G_RECENT, G_ALL, G_FIRST };   // then s_groups
static int s_group = G_ALL, s_focus, s_sel, s_top, s_full;   // s_focus: 0 groups, 1 channels, 2 the lists
static int s_view[TV_CH_MAX];                // the channels the group shows (s_ch indices; for G_FAV / G_RECENT, theirs)
static int s_viewN;
static DWORD s_restAt;                       // when the chosen channel last changed
static char s_playing[400];                  // the address playing (small or full)
static TvChannel s_playCh;
static DWORD s_fullInfoAt;
static int s_kb;
static WCHAR s_kbW[256];
static XOVERLAPPED s_kbOv;
static char s_country[4];

static void lock(void) { EnterCriticalSection(&s_lock); }
static void unlock(void) { LeaveCriticalSection(&s_lock); }

// ---- Which channels answer: each address's hash, its state (1 answers, 2 does not, 3 being asked) and the day ----
static unsigned s_ckHash[TV_CHECK_SLOTS];
static unsigned char s_ckState[TV_CHECK_SLOTS];
static unsigned short s_ckDay[TV_CHECK_SLOTS];
static volatile LONG s_ckSeq, s_ckDirty, s_ckDone, s_ckTotal;
static volatile LONG s_open;   // TV's screen is open: the channels are asked only then
static int s_ckLoaded;

static unsigned url_hash(const char *u)
{
    unsigned h = 2166136261u;
    for (; *u; u++) h = (h ^ (unsigned char)*u) * 16777619u;
    return h ? h : 1;
}

static unsigned short today(void)
{
    SYSTEMTIME st;
    FILETIME ft;
    ULARGE_INTEGER t;
    GetSystemTime(&st);
    SystemTimeToFileTime(&st, &ft);
    t.LowPart = ft.dwLowDateTime;
    t.HighPart = ft.dwHighDateTime;
    return (unsigned short)(t.QuadPart / 864000000000ULL - 145000);   // days, from about 1997
}

static int ck_slot(unsigned h, int add)
{
    int i = (int)(h & (TV_CHECK_SLOTS - 1)), k;
    for (k = 0; k < TV_CHECK_SLOTS; k++, i = (i + 1) & (TV_CHECK_SLOTS - 1))
    {
        if (s_ckHash[i] == h) return i;
        if (!s_ckHash[i]) { if (!add) return -1; s_ckHash[i] = h; s_ckState[i] = 0; return i; }
    }
    return -1;
}

// 2 when the channel was found not to answer (in the last days), else 0.
static int ck_dead(const char *url)
{
    const int i = ck_slot(url_hash(url), 0);
    return i >= 0 && s_ckState[i] == 2 && (unsigned short)(today() - s_ckDay[i]) <= TV_CHECK_DAYS;
}

static void ck_mark(const char *url, int ok)
{
    int i;
    lock();
    i = ck_slot(url_hash(url), 1);
    if (i >= 0) { s_ckState[i] = ok ? 1 : 2; s_ckDay[i] = today(); }
    unlock();
    InterlockedIncrement(&s_ckDirty);
    if (!ok) InterlockedIncrement(&s_ckSeq);
}

static void ck_load(void)
{
    char line[64];
    FILE *f;
    s_ckLoaded = 1;
    if (!(f = fopen(TV_CHECK_FILE, "r"))) return;
    while (fgets(line, sizeof(line), f))
    {
        unsigned h = 0, st = 0, day = 0;
        int i;
        if (sscanf(line, "%x %u %u", &h, &st, &day) != 3 || !h || (st != 1 && st != 2)) continue;
        if ((i = ck_slot(h, 1)) >= 0) { s_ckState[i] = (unsigned char)st; s_ckDay[i] = (unsigned short)day; }
    }
    fclose(f);
}

static void ck_save(void)
{
    FILE *f;
    int i;
    if (!InterlockedExchange(&s_ckDirty, 0)) return;
    CreateDirectoryA("game:\\data", NULL);
    if (!(f = fopen(TV_CHECK_FILE, "w"))) return;
    lock();
    for (i = 0; i < TV_CHECK_SLOTS; i++)
        if (s_ckHash[i] && (s_ckState[i] == 1 || s_ckState[i] == 2)) fprintf(f, "%08x %u %u\n", s_ckHash[i], s_ckState[i], s_ckDay[i]);
    unlock();
    fclose(f);
}

static void copy(char *dst, const char *src, int size)
{
    strncpy(dst, src, size - 1);
    dst[size - 1] = 0;
}

// ---- The favourites and the ones seen last: "F|R <tab> name <tab> url <tab> group" a line ----
static void save(void)
{
    FILE *f;
    int i;
    CreateDirectoryA("game:\\data", NULL);
    if (!(f = fopen(TV_FILE, "w"))) return;
    for (i = 0; i < s_favN; i++) fprintf(f, "F\t%s\t%s\t%s\n", s_fav[i].name, s_fav[i].url, s_fav[i].group);
    for (i = 0; i < s_recentN; i++) fprintf(f, "R\t%s\t%s\t%s\n", s_recent[i].name, s_recent[i].url, s_recent[i].group);
    fclose(f);
}

static int split(char *line, char **parts, int max)
{
    int n = 0;
    char *p = line;
    line[strcspn(line, "\r\n")] = 0;
    while (n < max)
    {
        char *t = strchr(p, '\t');
        parts[n++] = p;
        if (!t) break;
        *t = 0;
        p = t + 1;
    }
    return n;
}

static void load_saved(void)
{
    char line[1024], *part[4];
    FILE *f = fopen(TV_FILE, "r");
    if (!f) return;
    while (fgets(line, sizeof(line), f))
    {
        TvChannel c;
        if (split(line, part, 4) < 3) continue;
        memset(&c, 0, sizeof(c));
        copy(c.name, part[1], sizeof(c.name));
        copy(c.url, part[2], sizeof(c.url));
        copy(c.group, part[3] ? part[3] : "", sizeof(c.group));
        if (part[0][0] == 'F' && s_favN < TV_FAV_MAX) s_fav[s_favN++] = c;
        else if (part[0][0] == 'R' && s_recentN < TV_RECENT_MAX) s_recent[s_recentN++] = c;
    }
    fclose(f);
}

static int is_fav(const char *url)
{
    int i;
    for (i = 0; i < s_favN; i++) if (!strcmp(s_fav[i].url, url)) return 1;
    return 0;
}

static void toggle_fav(const TvChannel *c)
{
    int i;
    for (i = 0; i < s_favN; i++) if (!strcmp(s_fav[i].url, c->url)) break;
    if (i < s_favN) { memmove(&s_fav[i], &s_fav[i + 1], (s_favN - i - 1) * sizeof(TvChannel)); s_favN--; }
    else if (s_favN < TV_FAV_MAX) s_fav[s_favN++] = *c;
    save();
}

static void add_recent(const TvChannel *c)
{
    int i;
    for (i = 0; i < s_recentN; i++) if (!strcmp(s_recent[i].url, c->url)) break;
    if (i == s_recentN && s_recentN == TV_RECENT_MAX) i = s_recentN - 1;
    if (i == s_recentN) s_recentN++;
    memmove(&s_recent[1], &s_recent[0], i * sizeof(TvChannel));
    s_recent[0] = *c;
    save();
}

// ---- The lists: iptv-org's (the country's first), the console's files, the addresses added ----
static const char *pluto_region(void);   // (below)
static DWORD s_fitAt;   // when Y last changed the picture's size full screen

static void lists_build(void)
{
    WIN32_FIND_DATAA fd;
    HANDLE h;
    char line[512], *part[2];
    FILE *f;
    int i;
    s_listN = 0;
    memset(s_lists, 0, sizeof(s_lists));
    {
        // first, the channels in the content's language (from everywhere)
        static const char *const names[LANG_COUNT] = { "En espa\xC3\xB1ol", "En ingl\xC3\xA9s", "En portugu\xC3\xA9s", "En franc\xC3\xA9s", "En alem\xC3\xA1n",
                                                       "En italiano", "En ruso", "En \xC3\xA1rabe", "En chino", "En chino" };
        TvList *l = &s_lists[s_listN++];
        const int cl = ContentLang();
        copy(l->name, L(names[cl >= 0 && cl < LANG_COUNT ? cl : 0]), sizeof(l->name));
        _snprintf(l->src, sizeof(l->src) - 1, "https://iptv-org.github.io/iptv/languages/%s.m3u", ContentLangIso3());
        l->kind = TL_IPTVORG;
    }
    AccountCountry(s_country, sizeof(s_country));
    if (s_country[0])
    {
        char cc[4];
        TvList *l = &s_lists[s_listN++];
        for (i = 0; s_country[i] && i < 3; i++) cc[i] = (char)(s_country[i] >= 'A' && s_country[i] <= 'Z' ? s_country[i] + 32 : s_country[i]);
        cc[i] = 0;
        _snprintf(l->name, sizeof(l->name) - 1, "%s", L("Mi pa\xC3\xADs"));
        l->name[sizeof(l->name) - 1] = 0;
        _snprintf(l->src, sizeof(l->src) - 1, "https://iptv-org.github.io/iptv/countries/%s.m3u", cc);
        l->kind = TL_IPTVORG;
    }
    {
        // Latin America's channels, and Free-TV's (a list of free and lawful channels only, checked by hand)
        TvList *l = &s_lists[s_listN++];
        copy(l->name, L("Latinoam\xC3\xA9rica"), sizeof(l->name));
        copy(l->src, "https://iptv-org.github.io/iptv/regions/latam.m3u", sizeof(l->src));
        l->kind = TL_IPTVORG;
        l = &s_lists[s_listN++];
        copy(l->name, "Free-TV", sizeof(l->name));
        copy(l->src, "https://raw.githubusercontent.com/Free-TV/IPTV/master/playlist.m3u8", sizeof(l->src));
        l->kind = TL_IPTVORG;
    }
    {
        // Pluto TV, from Matt Huisman's list of Pluto's channels: the country's line-up (pluto_region); for Spanish
        // Spain's too (or Mexico's in Spain); every country's at once
        const char *rc = pluto_region(), *also = !strcmp(ContentLangIso3(), "spa") ? (strcmp(rc, "es") ? "es" : "mx") : NULL;
        const char *regions[3];
        int k;
        regions[0] = rc;
        regions[1] = also;
        regions[2] = "";
        for (k = 0; k < 3 && s_listN < TV_LISTS; k++)
        {
            TvList *l;
            if (!regions[k]) continue;
            l = &s_lists[s_listN++];
            if (regions[k][0]) _snprintf(l->name, sizeof(l->name) - 1, "Pluto TV  " UI_CH_MIDDOT "  %c%c", regions[k][0] - 32, regions[k][1] - 32);
            else _snprintf(l->name, sizeof(l->name) - 1, "Pluto TV  " UI_CH_MIDDOT "  %s", L("Todo el mundo"));
            l->name[sizeof(l->name) - 1] = 0;
            copy(l->src, "https://raw.githubusercontent.com/matthuisman/i.mjh.nz/master/PlutoTV/.channels.json.gz", sizeof(l->src));
            copy(l->region, regions[k], sizeof(l->region));
            l->kind = TL_IPTVORG;
            l->pluto = 2;
        }
    }
    for (i = 0; i < (int)(sizeof(s_orgCats) / sizeof(s_orgCats[0])) && s_listN < TV_LISTS; i++)
    {
        TvList *l = &s_lists[s_listN++];
        copy(l->name, L(s_orgCats[i][1]), sizeof(l->name));
        _snprintf(l->src, sizeof(l->src) - 1, "https://iptv-org.github.io/iptv/categories/%s.m3u", s_orgCats[i][0]);
        l->kind = TL_IPTVORG;
    }
    if ((h = FindFirstFileA(TV_DIR "\\*", &fd)) != INVALID_HANDLE_VALUE)
    {
        do
        {
            const char *dot = strrchr(fd.cFileName, '.');
            TvList *l;
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || !dot || (_stricmp(dot, ".m3u") && _stricmp(dot, ".m3u8")) || s_listN >= TV_LISTS) continue;
            l = &s_lists[s_listN++];
            copy(l->name, fd.cFileName, sizeof(l->name));
            if (strrchr(l->name, '.')) *strrchr(l->name, '.') = 0;
            _snprintf(l->src, sizeof(l->src) - 1, TV_DIR "\\%s", fd.cFileName);
            l->src[sizeof(l->src) - 1] = 0;
            l->kind = TL_FILE;
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    if ((f = fopen(TV_LISTS_FILE, "r")) != NULL)
    {
        while (fgets(line, sizeof(line), f) && s_listN < TV_LISTS)
        {
            TvList *l;
            if (split(line, part, 2) < 2 || !part[1][0]) continue;
            l = &s_lists[s_listN++];
            copy(l->name, part[0], sizeof(l->name));
            copy(l->src, part[1], sizeof(l->src));
            l->kind = TL_URL;
        }
        fclose(f);
    }
    {
        // LAIKA Media's two sections: Pluto TV keeps only its lists (they worked without a fault), TV all the others
        const int pluto = s_plutoMode == 1;
        int k, n = 0;
        for (k = 0; k < s_listN; k++)
            if ((s_lists[k].pluto != 0) == pluto) s_lists[n++] = s_lists[k];
        s_listN = n;
    }
}

static void urls_save(void)
{
    FILE *f;
    int i;
    CreateDirectoryA("game:\\data", NULL);
    if (!(f = fopen(TV_LISTS_FILE, "w"))) return;
    for (i = 0; i < s_listN; i++)
        if (s_lists[i].kind == TL_URL) fprintf(f, "%s\t%s\n", s_lists[i].name, s_lists[i].src);
    fclose(f);
}

// An attribute's value in an #EXTINF line (tvg-name="...").
static void attr(const char *line, const char *key, char *out, int size)
{
    const char *p = strstr(line, key);
    int n = 0;
    out[0] = 0;
    if (!p) return;
    p += strlen(key);
    while (*p && *p != '"' && n < size - 1) out[n++] = *p++;
    out[n] = 0;
}

// An M3U's channels: #EXTINF (its group-title, the name after the last comma outside quotes) then the address.

// ---- Pluto TV's whole line-up ----
// The countries Pluto TV has a line-up for; the user's (AccountCountry), else the content language's.
static const char *pluto_region(void)
{
    static const char *const regions[] = { "us", "gb", "es", "ca", "de", "br", "mx", "cl", "fr", "it", "no", "se", "dk", "ar" };
    static char rc[4];
    const char *iso3 = ContentLangIso3();
    char cc[4];
    int i;
    AccountCountry(cc, sizeof(cc));
    rc[0] = (char)(cc[0] >= 'A' && cc[0] <= 'Z' ? cc[0] + 32 : cc[0]);
    rc[1] = (char)(cc[1] >= 'A' && cc[1] <= 'Z' ? cc[1] + 32 : cc[1]);
    rc[2] = 0;
    for (i = 0; i < (int)(sizeof(regions) / sizeof(regions[0])); i++) if (cc[0] && !strcmp(rc, regions[i])) return rc;
    return !strcmp(iso3, "spa") ? "mx" : !strcmp(iso3, "por") ? "br" : !strcmp(iso3, "fra") ? "fr" : !strcmp(iso3, "deu") ? "de"
         : !strcmp(iso3, "ita") ? "it" : "us";
}

static voidpf pl_zalloc(voidpf, uInt items, uInt size) { return malloc((size_t)items * size); }
static void pl_zfree(voidpf, voidpf p) { free(p); }

// A gzip file inflated (NUL after it); NULL when broken.
static char *gunzip(const u8 *in, u32 inLen, u32 *outLen)
{
    z_stream z;
    u32 cap = inLen * 6 + 65536;
    char *out = (char *)malloc(cap + 1);
    int r = Z_OK;
    *outLen = 0;
    if (!out) return NULL;
    memset(&z, 0, sizeof(z));
    z.zalloc = pl_zalloc;
    z.zfree = pl_zfree;
    if (inflateInit2(&z, 16 + MAX_WBITS) != Z_OK) { free(out); return NULL; }
    z.next_in = (Bytef *)in;
    z.avail_in = inLen;
    while (r == Z_OK)
    {
        if (z.total_out >= cap)
        {
            char *more;
            if (cap >= 32 * 1024 * 1024 || !(more = (char *)realloc(out, cap * 2 + 1))) break;
            out = more;
            cap *= 2;
        }
        z.next_out = (Bytef *)out + z.total_out;
        z.avail_out = cap - (u32)z.total_out;
        r = inflate(&z, Z_NO_FLUSH);
    }
    *outLen = (u32)z.total_out;
    inflateEnd(&z);
    if (r != Z_STREAM_END) { free(out); return NULL; }
    out[*outLen] = 0;
    return out;
}

// A string value "key":"..." inside [p, e) (escapes taken as they come): "" when none.
static void pl_str(const char *p, const char *e, const char *key, char *out, int size)
{
    char pat[24];
    const char *v;
    int o = 0;
    out[0] = 0;
    _snprintf(pat, sizeof(pat) - 1, "\"%s\":\"", key);
    pat[sizeof(pat) - 1] = 0;
    for (v = p; v < e && strncmp(v, pat, strlen(pat)); v++) {}
    if (v >= e) return;
    for (v += strlen(pat); v < e && *v != '"' && o < size - 1; v++)
    {
        if (*v == '\\' && v + 1 < e) v++;
        out[o++] = *v;
    }
    out[o] = 0;
}

// The end of the object starting at p ('{'), strings minded; NULL when cut off.
static const char *pl_end(const char *p, const char *e)
{
    int depth = 0, str = 0;
    for (; p < e; p++)
    {
        if (str) { if (*p == '\\') p++; else if (*p == '"') str = 0; continue; }
        if (*p == '"') str = 1;
        else if (*p == '{' || *p == '[') depth++;
        else if ((*p == '}' || *p == ']') && --depth == 0) return p + 1;
    }
    return NULL;
}

struct PlutoCh { int chno; TvChannel c; };
static int pl_cmp(const void *a, const void *b) { return ((const PlutoCh *)a)->chno - ((const PlutoCh *)b)->chno; }

// The region's channels from the list (after the `n` already in `all`): their names, groups (`group`: that one for all)
// and addresses, those already there left out; Pluto's order kept (chno, plus `base` to keep countries apart).
static int pluto_region_parse(const char *json, u32 len, const char *rc, PlutoCh *all, int n, int max, const char *group, int base)
{
    const char *e = json + len, *p, *chs, *chEnd;
    char pat[16];
    const int before = n;
    _snprintf(pat, sizeof(pat) - 1, "\"%s\":{", rc);
    pat[sizeof(pat) - 1] = 0;
    p = strstr(json, "\"regions\":{");
    if (!p || !(p = strstr(p, pat)) || !(chs = strstr(p, "\"channels\":{"))) return n;
    chs += 11;
    if (!(chEnd = pl_end(chs, e))) return n;
    for (p = chs + 1; p < chEnd && n < max; )
    {
        // "<id>":{...}
        const char *q, *obj, *objEnd;
        char id[32], num[16];
        int k;
        while (p < chEnd && *p != '"') p++;
        if (p >= chEnd) break;
        q = p + 1;
        for (k = 0; q < chEnd && *q != '"' && k < (int)sizeof(id) - 1; q++) id[k++] = *q;
        id[k] = 0;
        obj = strchr(q, '{');
        if (!obj || obj >= chEnd || !(objEnd = pl_end(obj, chEnd))) break;
        memset(&all[n], 0, sizeof(all[n]));
        pl_str(obj, objEnd, "name", all[n].c.name, sizeof(all[n].c.name));
        if (group) copy(all[n].c.group, group, sizeof(all[n].c.group));
        else pl_str(obj, objEnd, "group", all[n].c.group, sizeof(all[n].c.group));
        {
            const char *c = strstr(obj, "\"chno\":");
            all[n].chno = base + (c && c < objEnd ? atoi(c + 7) : 100000);
        }
        (void)num;
        _snprintf(all[n].c.url, sizeof(all[n].c.url) - 1, "https://jmp2.uk/plu-%s.m3u8", id);
        if (all[n].c.name[0] && k == 24)
        {
            // (a channel in several countries: once)
            int j;
            for (j = 0; j < before && strcmp(all[j].c.url, all[n].c.url); j++) {}
            if (j == before) n++;
        }
        p = objEnd;
    }
    return n;
}

// A line-up from the list: one country's (rc), or every country's ("": grouped by country).
static int pluto_parse(const char *json, u32 len, const char *rc, TvChannel *out, int max)
{
    static const char *const codes[] = { "mx", "ar", "cl", "es", "us", "br", "ca", "gb", "fr", "it", "de", "se", "no", "dk" };
    static const char *const names[] = { "M\xC3\xA9xico", "Argentina", "Chile", "Espa\xC3\xB1" "a", "EE. UU.", "Brasil", "Canad\xC3\xA1",
                                         "Reino Unido", "Francia", "Italia", "Alemania", "Suecia", "Noruega", "Dinamarca" };
    PlutoCh *all = (PlutoCh *)malloc(max * sizeof(PlutoCh));
    int n = 0, i;
    if (!all) return 0;
    if (rc[0]) n = pluto_region_parse(json, len, rc, all, 0, max, NULL, 0);
    else
        for (i = 0; i < (int)(sizeof(codes) / sizeof(codes[0])); i++)
            n = pluto_region_parse(json, len, codes[i], all, n, max, L(names[i]), i * 1000000);
    qsort(all, n, sizeof(PlutoCh), pl_cmp);
    for (i = 0; i < n; i++) out[i] = all[i].c;
    free(all);
    return n;
}

static int m3u_parse(char *text, TvChannel *out, int max, int pluto)
{
    char *p = text, *line;
    int n = 0, have = 0;
    TvChannel c;
    memset(&c, 0, sizeof(c));
    while (*p && n < max)
    {
        line = p;
        p += strcspn(p, "\r\n");
        if (*p) *p++ = 0;
        while (*p == '\r' || *p == '\n') p++;
        while (*line == ' ' || *line == '\t') line++;
        if (!_strnicmp(line, "#EXTINF", 7))
        {
            const char *comma = NULL, *q;
            int quoted = 0;
            memset(&c, 0, sizeof(c));
            for (q = line; *q; q++)
            {
                if (*q == '"') quoted = !quoted;
                else if (*q == ',' && !quoted) comma = q;
            }
            if (comma) copy(c.name, comma + 1, sizeof(c.name));
            attr(line, "group-title=\"", c.group, sizeof(c.group));
            if (strchr(c.group, ';')) *strchr(c.group, ';') = 0;
            if (!c.name[0]) attr(line, "tvg-name=\"", c.name, sizeof(c.name));
            have = 1;
        }
        else if (line[0] && line[0] != '#')
        {
            if (!_strnicmp(line, "http://", 7) || !_strnicmp(line, "https://", 8))
            {
                if (!have) { memset(&c, 0, sizeof(c)); copy(c.name, line, sizeof(c.name)); }
                copy(c.url, line, sizeof(c.url));
                if (!c.name[0]) copy(c.name, line, sizeof(c.name));
                if (!pluto || strstr(line, "jmp2.uk/plu-") || strstr(line, "pluto.tv")) out[n++] = c;
            }
            have = 0;
        }
    }
    return n;
}

static volatile LONG s_wantList = -1;
static HANDLE s_loadEvent;

static DWORD WINAPI load_thread(LPVOID)
{
    for (;;)
    {
        TvList l;
        LONG gen;
        char *text = NULL;
        u32 len = 0;
        TvChannel *ch;
        int n = 0;
        WaitForSingleObject(s_loadEvent, INFINITE);
        lock();
        gen = s_loadGen;
        l = s_lists[s_wantList >= 0 && s_wantList < s_listN ? s_wantList : 0];
        unlock();
        if (l.kind == TL_FILE)
        {
            FILE *f = fopen(l.src, "rb");
            if (f)
            {
                fseek(f, 0, SEEK_END);
                len = (u32)ftell(f);
                fseek(f, 0, SEEK_SET);
                if (len < 16 * 1024 * 1024 && (text = (char *)malloc(len + 1)) != NULL) { len = (u32)fread(text, 1, len, f); text[len] = 0; }
                fclose(f);
            }
        }
        else if (NetStart(0))
        {
            NetStreamInfo info;
            NetStream *ns = NetStreamOpen(l.src, &info);
            if (ns)
            {
                u32 cap = 256 * 1024;
                text = (char *)malloc(cap + 1);
                while (text)
                {
                    int r;
                    if (len == cap)
                    {
                        char *more;
                        if (cap >= 16 * 1024 * 1024 || !(more = (char *)realloc(text, cap * 2 + 1))) break;
                        text = more;
                        cap *= 2;
                    }
                    if ((r = NetStreamRead(ns, text + len, (int)(cap - len))) <= 0) break;
                    len += (u32)r;
                }
                if (text) text[len] = 0;
                NetStreamClose(ns);
            }
        }
        ch = (TvChannel *)malloc(TV_CH_MAX * sizeof(TvChannel));
        if (text && ch && l.pluto == 2)
        {
            // Pluto's whole line-up: the gzip'd list inflated, the country's channels taken
            u32 jlen = 0;
            char *json = gunzip((const u8 *)text, len, &jlen);
            if (json) n = pluto_parse(json, jlen, l.region, ch, TV_CH_MAX);
            H64_INFO("[tv] Pluto TV %s: %u KB of list, %d channels", l.region[0] ? l.region : "all", jlen >> 10, n);
            free(json);
        }
        else if (text && ch) n = m3u_parse(text, ch, TV_CH_MAX, l.pluto);
        free(text);
        lock();
        if (gen == s_loadGen)
        {
            free(s_ch);
            s_ch = ch;
            s_chN = n;
            s_loadState = ch && n ? 2 : 3;
            ch = NULL;
        }
        unlock();
        free(ch);
        H64_INFO("[tv] list %s: %d channels", l.name, n);
    }
    return 0;
}

// The next channel of the list loaded not asked lately (marked as being asked), "" when none.
static int ck_next(char *url, int size, LONG *gen)
{
    int i, found = 0, done = 0;
    const unsigned short now = today();
    lock();
    *gen = s_loadGen;
    for (i = 0; i < s_chN; i++)
    {
        const int k = ck_slot(url_hash(s_ch[i].url), 1);
        if (k < 0) continue;
        if (s_ckState[k] == 3 || ((s_ckState[k] == 1 || s_ckState[k] == 2) && (unsigned short)(now - s_ckDay[k]) <= TV_CHECK_DAYS)) { done++; continue; }
        if (!found) { copy(url, s_ch[i].url, size); s_ckState[k] = 3; found = 1; }
    }
    InterlockedExchange(&s_ckDone, done);
    InterlockedExchange(&s_ckTotal, s_chN);
    unlock();
    return found;
}

static DWORD WINAPI check_thread(LPVOID)
{
    for (;;)
    {
        char url[400];
        LONG gen;
        // a channel opening, or playing full screen, has the network and the CPU to itself (the checks' TLS and 4 s waits
        // slowed it down); the small window's preview lets them go on
        {
            const int st = TvState();
            if (st == TV_OPENING || (st == TV_PLAYING && s_full)) { Sleep(500); continue; }
        }
        if (!s_open || s_loadState != 2 || !ck_next(url, sizeof(url), &gen)) { Sleep(1000); ck_save(); continue; }
        {
            NetStreamInfo info;
            NetStream *ns = NetStreamOpen(url, &info);
            unsigned char head[16];
            int n = 0, r, ok = 0;
            if (ns)
            {
                while (n < 7 && (r = NetStreamRead(ns, head + n, (int)sizeof(head) - n)) > 0) n += r;
                NetStreamClose(ns);
                ok = n >= 7 && (!memcmp(head, "#EXTM3U", 7) || head[0] == 0x47 || !memcmp(head, "#EXT", 4));
            }
            ck_mark(url, ok);
        }
    }
    return 0;
}

static void list_load(int i)
{
    lock();
    s_loadGen++;
    s_wantList = i;
    s_loadState = 1;
    s_chN = 0;
    unlock();
    // the old list's groups and view go with it (they pointed into its channels: switching between TV and Pluto TV
    // showed the new list through the old places - other channels and garbled names); its own come once it loads
    s_groupN = 0;
    s_viewN = 0;
    s_sel = s_top = 0;
    if (s_group >= G_FIRST) s_group = G_ALL;   // (the rail follows: TvScreenOpen and list_pick set it from s_group)
    s_listShown = i;
    if (!s_loadEvent)
    {
        HANDLE t;
        s_loadEvent = CreateEvent(NULL, FALSE, FALSE, NULL);
        t = CreateThread(NULL, 256 * 1024, load_thread, NULL, CREATE_SUSPENDED, NULL);
        if (t) { XSetThreadProcessor(t, 4); ResumeThread(t); CloseHandle(t); }
    }
    SetEvent(s_loadEvent);
    {
        // the channels that do not answer: asked on two threads while TV is open the first time (they go on after)
        static int checking;
        int k;
        if (!checking)
            for (checking = 1, k = 0; k < 2; k++)
            {
                HANDLE t = CreateThread(NULL, 256 * 1024, check_thread, NULL, CREATE_SUSPENDED, NULL);
                if (t) { XSetThreadProcessor(t, 4); ResumeThread(t); CloseHandle(t); }
            }
    }
}

// The groups of the loaded list, in their first order (up to TV_GROUPS).
static void groups_build(void)
{
    int i, k;
    s_groupN = 0;
    for (i = 0; i < s_chN && s_groupN < TV_GROUPS; i++)
    {
        if (!s_ch[i].group[0]) continue;
        for (k = 0; k < s_groupN; k++) if (!_stricmp(s_groups[k], s_ch[i].group)) break;
        if (k == s_groupN) copy(s_groups[s_groupN++], s_ch[i].group, sizeof(s_groups[0]));
    }
}

static const TvChannel *view_ch(int i)
{
    if (s_group == G_FAV) return &s_fav[s_view[i]];
    if (s_group == G_RECENT) return &s_recent[s_view[i]];
    return &s_ch[s_view[i]];
}

// ---- What the channels' part shows: a group's, the favourites, the recent ones, or a search's matches ----
static char s_query[96];      // the search ("" none): over the whole list loaded
static int s_rail;            // the rail's place: the groups (G_*), then the list (G_FIRST + s_groupN)

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

// Where `q` is in `name`, letters' case aside: its start, -1 none.
static int find_ci(const char *name, const char *q)
{
    int i, k, n = (int)strlen(q);
    if (!n) return -1;
    for (i = 0; name[i]; i++)
    {
        for (k = 0; k < n && name[i + k] && lower((unsigned char)name[i + k]) == lower((unsigned char)q[k]); k++) {}
        if (k == n) return i;
    }
    return -1;
}

static void view_build(void)
{
    int i;
    s_viewN = 0;
    if (s_query[0])
    {
        for (i = 0; i < s_chN && s_viewN < TV_CH_MAX; i++)
            if (find_ci(s_ch[i].name, s_query) >= 0 && !ck_dead(s_ch[i].url)) s_view[s_viewN++] = i;
    }
    else if (s_group == G_FAV) for (i = 0; i < s_favN; i++) s_view[s_viewN++] = i;
    else if (s_group == G_RECENT) for (i = 0; i < s_recentN; i++) s_view[s_viewN++] = i;
    else
        for (i = 0; i < s_chN && s_viewN < TV_CH_MAX; i++)
            if ((s_group == G_ALL || !_stricmp(s_ch[i].group, s_groups[s_group - G_FIRST])) && !ck_dead(s_ch[i].url)) s_view[s_viewN++] = i;
    if (s_sel >= s_viewN) s_sel = s_viewN ? s_viewN - 1 : 0;
}

// iptv-org's groups (English) in the interface's words (Spanish here; L() makes them the language chosen) and their
// symbols; a group it does not know shown as it comes.
static const struct { const char *en, *es; unsigned char icon; } s_grpNames[] = {
    { "General", "General", UI_ICON_SCREEN }, { "News", "Noticias", UI_ICON_CHAT }, { "Sports", "Deportes", UI_ICON_TROPHY },
    { "Movies", "Pel\xC3\xAD" "culas", UI_ICON_FRAME }, { "Music", "M\xC3\xBAsica", UI_ICON_MUSIC }, { "Kids", "Infantil", UI_ICON_HEART },
    { "Documentary", "Documentales", UI_ICON_GLOBE }, { "Entertainment", "Entretenimiento", UI_ICON_PLAY },
    { "Religious", "Religi\xC3\xB3n", 0 }, { "Lifestyle", "Estilo de vida", 0 }, { "Business", "Negocios", 0 },
    { "Education", "Educaci\xC3\xB3n", 0 }, { "Culture", "Cultura", 0 }, { "Comedy", "Comedia", 0 }, { "Series", "Series", UI_ICON_FRAME },
    { "Animation", "Animaci\xC3\xB3n", UI_ICON_HEART }, { "Classic", "Cl\xC3\xA1sicos", 0 }, { "Cooking", "Cocina", 0 }, { "Family", "Familia", 0 },
    { "Legislative", "Legislativo", 0 }, { "Outdoor", "Aire libre", 0 }, { "Relax", "Relajaci\xC3\xB3n", 0 }, { "Science", "Ciencia", UI_ICON_GLOBE },
    { "Shop", "Compras", 0 }, { "Travel", "Viajes", UI_ICON_GLOBE }, { "Weather", "Clima", UI_ICON_SUN }, { "Auto", "Motor", 0 },
    { "Undefined", "Otros", 0 }, { "Public", "P\xC3\xBA" "blica", 0 } };

static const char *grp_text(const char *g)
{
    int i;
    for (i = 0; i < (int)(sizeof(s_grpNames) / sizeof(s_grpNames[0])); i++)
        if (!_stricmp(s_grpNames[i].en, g)) return L(s_grpNames[i].es);
    return g;
}

static unsigned char grp_icon(const char *g)
{
    int i;
    for (i = 0; i < (int)(sizeof(s_grpNames) / sizeof(s_grpNames[0])); i++)
        if (!_stricmp(s_grpNames[i].en, g)) return s_grpNames[i].icon;
    return 0;
}

static const char *group_name(int g)
{
    if (g == G_FAV) return L("Favoritos");
    if (g == G_RECENT) return L("Recientes");
    if (g == G_ALL) return L("Todos");
    return grp_text(s_groups[g - G_FIRST]);
}

// A channel's name as shown: iptv-org's notes taken out - the picture's height "(720p)", "(1080i)" and anything in
// brackets ("[Not 24/7]", "[Geo-blocked]") - and the spaces left squeezed.
static void clean_name(const char *in, char *out, int size)
{
    int n = 0;
    const char *p = in;
    while (*p && n < size - 1)
    {
        if (*p == '[')
        {
            const char *e = strchr(p, ']');
            if (e) { p = e + 1; continue; }
        }
        if (*p == '(')
        {
            const char *e = strchr(p, ')');
            if (e && e - p >= 3 && (e[-1] == 'p' || e[-1] == 'i') && e[-2] >= '0' && e[-2] <= '9') { p = e + 1; continue; }
        }
        if (*p == ' ' && (n == 0 || out[n - 1] == ' ')) { p++; continue; }
        out[n++] = *p++;
    }
    while (n > 0 && out[n - 1] == ' ') n--;
    out[n] = 0;
    if (!n) copy(out, in, size);
}

// Pluto TV's channels (their addresses): the last one watched is looked for among its own section's.
static int pluto_url(const char *url) { return strstr(url, "pluto.tv") || strstr(url, "/plu-"); }

static char s_resume[400];   // opened like a television: the channel playing, its place in the list found once it loads
static void tv_open(int resume);

static void play(const TvChannel *c)
{
    copy(s_playing, c->url, sizeof(s_playing));
    s_playCh = *c;
    TvPlay(c->url);
}

static void tv_init(void)
{
    if (s_started) return;
    InitializeCriticalSection(&s_lock);
    s_started = 1;
    load_saved();
    ck_load();
}

// Ver y escuchar's "Para ti": the favourites (fav 1) or the ones seen last, one at a time; 0 past the last.
int TvSaved(int fav, int i, char *name, int nameSize, char *url, int urlSize, char *group, int groupSize)
{
    const TvChannel *c;
    tv_init();
    if (i < 0 || i >= (fav ? s_favN : s_recentN)) return 0;
    c = fav ? &s_fav[i] : &s_recent[i];
    copy(name, c->name, nameSize);
    copy(url, c->url, urlSize);
    copy(group, c->group[0] ? grp_text(c->group) : "", groupSize);
    return 1;
}

// A channel full screen at once (from "Para ti"): TV's screen opened, the channel playing, B back to its list.
void TvScreenPlayNow(const char *name, const char *url, const char *group)
{
    TvChannel c;
    memset(&c, 0, sizeof(c));
    copy(c.name, name, sizeof(c.name));
    copy(c.url, url, sizeof(c.url));
    copy(c.group, group, sizeof(c.group));
    tv_open(0);
    play(&c);
    copy(s_resume, c.url, sizeof(s_resume));
    add_recent(&c);
    s_full = 1;
    s_fullInfoAt = GetTickCount();
}

int TvSearch(const char *q, TvHit *out, int max, int *loading)
{
    int n = 0, i, k, pass;
    tv_init();
    if (s_listShown < 0)
    {
        lists_build();
        s_listSel = 0;
        list_load(0);
    }
    *loading = s_loadState == 1;
    lock();
    for (pass = 0; pass < 3; pass++)
    {
        const TvChannel *src = pass == 0 ? s_fav : pass == 1 ? s_recent : s_ch;
        const int cnt = pass == 0 ? s_favN : pass == 1 ? s_recentN : s_loadState == 2 ? s_chN : 0;
        for (i = 0; i < cnt && n < max; i++)
        {
            if (find_ci(src[i].name, q) < 0 || ck_dead(src[i].url)) continue;
            for (k = 0; k < n && strcmp(out[k].url, src[i].url); k++) {}
            if (k < n) continue;
            copy(out[n].name, src[i].name, sizeof(out[n].name));
            copy(out[n].url, src[i].url, sizeof(out[n].url));
            copy(out[n].group, src[i].group[0] ? grp_text(src[i].group) : "TV", sizeof(out[n].group));
            n++;
        }
    }
    unlock();
    return n;
}

void TvScreenOpenMode(int pluto)
{
    if (pluto != s_plutoMode)
    {
        // the other section: its first list (the lists' places are not the same)
        s_plutoMode = pluto;
        s_listShown = -1;
    }
    TvScreenOpen();
}

// `resume`: like a television - the last channel watched in this section (Pluto TV's or TV's) plays at once, full
// screen; with none, the list.
static void tv_open(int resume)
{
    int k;
    tv_init();
    AccountCountryAsk();
    xb_audio_music_hold(1);
    InterlockedExchange(&s_open, 1);
    lists_build();
    s_full = 0;
    s_kb = 0;
    if (s_listShown < 0 || s_listShown >= s_listN) { s_listSel = 0; list_load(0); }
    s_focus = 1;
    s_rail = s_group;
    s_restAt = GetTickCount();
    s_resume[0] = 0;
    if (!resume) return;
    for (k = 0; k < s_recentN && (pluto_url(s_recent[k].url) != 0) != (s_plutoMode == 1); k++) {}
    if (k < s_recentN)
    {
        const TvChannel c = s_recent[k];
        play(&c);
        copy(s_resume, c.url, sizeof(s_resume));
        s_full = 1;
        s_fullInfoAt = GetTickCount();
    }
}

void TvScreenOpen(void) { tv_open(1); }

int TvScreenFull(void) { return s_full; }

static void leave(void)
{
    InterlockedExchange(&s_open, 0);
    ck_save();
    TvStop();
    s_playing[0] = 0;
    xb_audio_music_hold(0);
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

// The console's keyboard: 1 a list's address, 2 a search.
static void keyboard(int what)
{
    memset(&s_kbOv, 0, sizeof(s_kbOv));
    s_kbW[0] = 0;
    if (what == 1 && XShowKeyboardUI(0, VKBD_DEFAULT, L"http://", L"A\x00F1" L"adir lista", L"La direcci\x00F3n de una lista M3U", s_kbW, 255, &s_kbOv) == ERROR_IO_PENDING) s_kb = 1;
    if (what == 2 && XShowKeyboardUI(0, VKBD_DEFAULT, L"", L"Buscar canal", L"El nombre del canal (o parte)", s_kbW, 64, &s_kbOv) == ERROR_IO_PENDING) s_kb = 2;
}

static void list_pick(int i)
{
    s_groupN = 0;
    s_group = s_rail = G_ALL;
    s_sel = s_top = 0;
    s_viewN = 0;
    s_query[0] = 0;
    s_listSel = i;
    list_load(i);
    s_focus = 1;
}

// The channels' part: one column of slim rows (small letters: many channels at a glance).
static int chan_rows(void) { return s_query[0] ? 21 : 22; }
#define TV_ROW_H 23.5f

int TvScreenInput(WORD b)
{
    const int rows = chan_rows(), railN = G_FIRST + s_groupN + 1;
    // the list arriving: its groups, the view
    if (s_loadState == 2 && s_groupN == 0 && s_chN)
    {
        lock();
        groups_build();
        unlock();
        view_build();
    }
    if ((s_group >= G_ALL || s_query[0]) && s_loadState == 2 && !s_viewN && s_chN) view_build();
    {
        static LONG seenSeq;
        if (seenSeq != s_ckSeq && (s_group >= G_ALL || s_query[0]) && s_loadState == 2)
        {
            char keep[400];
            int k;
            seenSeq = s_ckSeq;
            keep[0] = 0;
            if (s_viewN && s_sel < s_viewN) copy(keep, view_ch(s_sel)->url, sizeof(keep));
            view_build();
            for (k = 0; k < s_viewN; k++) if (!strcmp(view_ch(k)->url, keep)) { s_sel = k; break; }
        }
        if (TvState() == TV_FAILED && s_playing[0] && !ck_dead(s_playing) && !strcmp(TvWhy(), "El canal no responde")) ck_mark(s_playing, 0);
    }
    if (s_resume[0] && s_viewN)
    {
        // the channel resumed: its place in the list (up / down go on from it); one not in this group, the list's start
        int k;
        for (k = 0; k < s_viewN && strcmp(view_ch(k)->url, s_resume); k++) {}
        if (k < s_viewN) { s_sel = k; s_top = s_sel > 4 ? s_sel - 4 : 0; }
        s_resume[0] = 0;
    }
    if (s_kb)
    {
        const int what = s_kb;
        if (!XHasOverlappedIoCompleted(&s_kbOv)) return 0;
        s_kb = 0;
        if (XGetOverlappedExtendedError(&s_kbOv) != ERROR_SUCCESS || !s_kbW[0]) return 0;
        if (what == 2)
        {
            WideCharToMultiByte(CP_UTF8, 0, s_kbW, -1, s_query, sizeof(s_query), NULL, NULL);
            s_sel = s_top = 0;
            view_build();
            s_focus = s_viewN ? 1 : 0;
            s_restAt = GetTickCount();
        }
        else if (s_listN < TV_LISTS)
        {
            TvList *l = &s_lists[s_listN];
            char *h;
            WideCharToMultiByte(CP_UTF8, 0, s_kbW, -1, l->src, sizeof(l->src), NULL, NULL);
            if (_strnicmp(l->src, "http://", 7) && _strnicmp(l->src, "https://", 8)) { Toast("La direcci\xC3\xB3n debe empezar con http:// o https://"); return 0; }
            h = strstr(l->src, "://") + 3;
            copy(l->name, h, sizeof(l->name));
            l->name[strcspn(l->name, "/:?")] = 0;
            l->kind = TL_URL;
            l->pluto = 0;
            s_listN++;
            urls_save();
            list_pick(s_listN - 1);
        }
        return 0;
    }
    if (s_full)
    {
        // full screen, like a television: up / down change the channel (in the list's order), A the list (it goes on
        // small), B leaves
        if (b & XINPUT_GAMEPAD_A) { s_full = 0; s_focus = 1; s_restAt = GetTickCount(); return 0; }
        if (b & XINPUT_GAMEPAD_B) { leave(); return 1; }
        if (!s_resume[0])
        {
            const TvChannel *c = NULL;
            if ((b & XINPUT_GAMEPAD_DPAD_UP) && s_sel > 0) c = view_ch(--s_sel);
            if ((b & XINPUT_GAMEPAD_DPAD_DOWN) && s_sel + 1 < s_viewN) c = view_ch(++s_sel);
            if (c)
            {
                const TvChannel ch = *c;   // (add_recent moves the recent ones: a copy)
                play(&ch);
                add_recent(&ch);
                s_fullInfoAt = GetTickCount();
                if (s_sel >= s_top + chan_rows()) s_top = s_sel - chan_rows() + 1;
                if (s_sel < s_top) s_top = s_sel;
            }
        }
        if (b & XINPUT_GAMEPAD_X) { toggle_fav(&s_playCh); Toast(is_fav(s_playCh.url) ? "A\xC3\xB1" "adido a favoritos" : "Quitado de favoritos"); }
        if (b & XINPUT_GAMEPAD_LEFT_SHOULDER) volume(-5);
        if (b & XINPUT_GAMEPAD_RIGHT_SHOULDER) volume(5);
        if (b & XINPUT_GAMEPAD_Y)
        {
            // the picture's size (as the films'): fitted, filling the screen, stretched, zoomed
            g_settings.videoFit = (g_settings.videoFit + 1) % 4;
            SettingsSave(&g_settings);
            s_fitAt = GetTickCount();
        }
        if (b & (XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_DPAD_RIGHT | XINPUT_GAMEPAD_Y)) s_fullInfoAt = GetTickCount();
        return 0;
    }
    if (b & XINPUT_GAMEPAD_LEFT_SHOULDER) volume(-5);
    if (b & XINPUT_GAMEPAD_RIGHT_SHOULDER) volume(5);
    if (s_focus == 2)
    {
        // the lists, in the channels' place (the last one: "Añadir lista")
        if (b & XINPUT_GAMEPAD_B) { s_focus = 0; return 0; }
        const int addRow = s_plutoMode != 1;   // (Pluto TV: no "Añadir lista" - the lists added are TV's)
        if ((b & XINPUT_GAMEPAD_DPAD_DOWN) && s_listSel < s_listN - 1 + addRow) s_listSel++;
        if ((b & XINPUT_GAMEPAD_DPAD_UP) && s_listSel > 0) s_listSel--;
        if (b & XINPUT_GAMEPAD_A)
        {
            if (s_listSel == s_listN) { if (addRow) keyboard(1); }
            else list_pick(s_listSel);
        }
        if ((b & XINPUT_GAMEPAD_X) && s_listSel < s_listN && s_lists[s_listSel].kind == TL_URL)
        {
            memmove(&s_lists[s_listSel], &s_lists[s_listSel + 1], (s_listN - s_listSel - 1) * sizeof(TvList));
            s_listN--;
            urls_save();
            Toast("Lista quitada");
            if (s_listSel >= s_listN) s_listSel = s_listN - 1;
        }
        return 0;
    }
    if (b & XINPUT_GAMEPAD_Y) { keyboard(2); return 0; }
    if (b & XINPUT_GAMEPAD_B)
    {
        if (s_query[0]) { s_query[0] = 0; s_sel = s_top = 0; view_build(); return 0; }   // the search cleared
        leave();
        return 1;
    }
    if (s_focus == 0)
    {
        // the rail: a group chosen shows at once; the list at its foot opens the lists
        if ((b & XINPUT_GAMEPAD_DPAD_DOWN) && s_rail + 1 < railN) s_rail++;
        else if ((b & XINPUT_GAMEPAD_DPAD_UP) && s_rail > 0) s_rail--;
        else
        {
            if ((b & (XINPUT_GAMEPAD_DPAD_RIGHT | XINPUT_GAMEPAD_A)) && s_rail < railN - 1 && s_viewN) { s_focus = 1; s_restAt = GetTickCount(); }
            if ((b & XINPUT_GAMEPAD_A) && s_rail == railN - 1) { s_listSel = s_listShown >= 0 ? s_listShown : 0; s_focus = 2; }
            return 0;
        }
        if (s_rail < railN - 1 && (s_rail != s_group || s_query[0]))
        {
            s_query[0] = 0;
            s_group = s_rail;
            s_sel = s_top = 0;
            view_build();
        }
        return 0;
    }
    if (!s_viewN) { s_focus = 0; return 0; }
    if ((b & XINPUT_GAMEPAD_DPAD_DOWN) && s_sel + 1 < s_viewN) { s_sel++; s_restAt = GetTickCount(); }
    if ((b & XINPUT_GAMEPAD_DPAD_UP) && s_sel > 0) { s_sel--; s_restAt = GetTickCount(); }
    if (b & XINPUT_GAMEPAD_DPAD_RIGHT) { s_sel = s_sel + rows < s_viewN ? s_sel + rows : s_viewN - 1; s_restAt = GetTickCount(); }   // (a page down)
    if (b & XINPUT_GAMEPAD_DPAD_LEFT) { s_focus = 0; s_rail = s_query[0] ? s_rail : s_group; return 0; }
    if (s_sel >= s_top + rows) s_top = s_sel - rows + 1;   // the column scrolls a row at a time
    if (s_sel < s_top) s_top = s_sel;
    if (s_top < 0) s_top = 0;
    if (b & XINPUT_GAMEPAD_A)
    {
        const TvChannel *c = view_ch(s_sel);
        if (strcmp(s_playing, c->url) || TvState() == TV_FAILED || TvState() == TV_OFF) play(c);
        add_recent(c);
        s_full = 1;
        s_fullInfoAt = GetTickCount();
    }
    if (b & XINPUT_GAMEPAD_X)
    {
        const TvChannel c = *view_ch(s_sel);
        toggle_fav(&c);
        Toast(is_fav(c.url) ? "A\xC3\xB1" "adido a favoritos" : "Quitado de favoritos");
        if (s_group == G_FAV && !s_query[0]) view_build();
    }
    return 0;
}

// A channel's picture: a rounded square in a colour of its name's, its initials.
static void ch_logo(const char *name, float x, float y, float size)
{
    static const D3DCOLOR cols[8] = { D3DCOLOR_ARGB(255, 60, 130, 230), D3DCOLOR_ARGB(255, 40, 170, 90), D3DCOLOR_ARGB(255, 200, 160, 70),
                                      D3DCOLOR_ARGB(255, 220, 80, 190), D3DCOLOR_ARGB(255, 250, 120, 60), D3DCOLOR_ARGB(255, 70, 170, 170),
                                      D3DCOLOR_ARGB(255, 230, 90, 70), D3DCOLOR_ARGB(255, 120, 90, 220) };
    unsigned h = 2166136261u;
    const char *p;
    char ini[4];
    int n = 0, word = 1;
    D3DCOLOR c;
    for (p = name; *p; p++) h = (h ^ (unsigned char)*p) * 16777619u;
    c = cols[h % 8];
    for (p = name; *p && n < 3; p++)
    {
        const unsigned char ch = (unsigned char)*p;
        if (ch == ' ' || ch == '-' || ch == '.' || ch == '(') { word = 1; continue; }
        if (word && ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9')))
            ini[n++] = (char)(ch >= 'a' && ch <= 'z' ? ch - 32 : ch);
        word = 0;
    }
    if (!n) ini[n++] = '#';
    if (n == 3 && size < 40) n = 2;
    ini[n] = 0;
    UiRoundRect(x, y, size, size, size * 0.22f, c, D3DCOLOR_ARGB(255, ((c >> 16) & 255) * 6 / 10, ((c >> 8) & 255) * 6 / 10, (c & 255) * 6 / 10));
    UiText(UI_BOLD, size * (n > 2 ? 0.28f : 0.36f), x + size * 0.5f, y + size * 0.5f, COL_TEXT, ini, UI_CENTER);
}

static void star(float cx, float cy, float r, D3DCOLOR c)
{
    int k;
    for (k = 0; k < 5; k++)
    {
        const float a = -1.5708f + k * 1.2566f, tip[4] = { cx, cy, cx + r * cosf(a), cy + r * sinf(a) };
        UiPolyline(tip, 2, r * 0.55f, 1.0f, c);
    }
    UiCircle(cx, cy, r * 0.45f, c);
}

static void live_chip(float x, float cy)
{
    UiRoundRect(x, cy - 9, 66, 18, 9, D3DCOLOR_ARGB(255, 235, 70, 80), D3DCOLOR_ARGB(255, 235, 70, 80));
    UiCircle(x + 12, cy, 3.5f, COL_TEXT);
    UiText(UI_BOLD, 11, x + 21, cy, COL_TEXT, "EN VIVO", UI_LEFT);
}

// Pluto TV's ad break said over the picture: a dark card in its middle (the pause symbol, "Pausa publicitaria", the
// programme coming back, a bar going to and fro), `k` its size.
static void ad_notice(float cx, float cy, float k)
{
    const float w = 420 * k, h = 118 * k, x = cx - w * 0.5f, y = cy - h * 0.5f, bw = w - 48 * k;
    const D3DCOLOR gold = D3DCOLOR_ARGB(255, 250, 200, 60);
    char fit[160];
    float t = UiTime() * 0.6f;
    t -= (float)(int)t;
    t = t < 0.5f ? t * 2 : 2 - t * 2;   // to and fro
    UiShadow(x, y + 6, w, h, 16 * k, 24, D3DCOLOR_ARGB(150, 0, 0, 0));
    UiRoundRect(x, y, w, h, 16 * k, D3DCOLOR_ARGB(228, 22, 24, 34), D3DCOLOR_ARGB(228, 18, 20, 28));
    UiRoundRing(x, y, w, h, 16 * k, 1, D3DCOLOR_ARGB(90, 250, 200, 60));
    UiCircle(x + 34 * k, y + 38 * k, 13 * k, gold);
    UiRect(x + 29 * k, y + 32 * k, 3.5f * k, 12 * k, D3DCOLOR_ARGB(255, 30, 30, 30));
    UiRect(x + 35.5f * k, y + 32 * k, 3.5f * k, 12 * k, D3DCOLOR_ARGB(255, 30, 30, 30));
    UiTextFit(UI_BOLD, 20 * k, w - 82 * k, L("Pausa publicitaria"), fit, sizeof(fit));
    UiText(UI_BOLD, 20 * k, x + 58 * k, y + 38 * k, COL_TEXT, fit, UI_LEFT);
    UiTextFit(UI_REGULAR, 13 * k, w - 48 * k, L("El programa continuar\xC3\xA1 en un momento"), fit, sizeof(fit));
    UiText(UI_REGULAR, 13 * k, x + 24 * k, y + 72 * k, COL_DIM, fit, UI_LEFT);
    UiRoundRect(x + 24 * k, y + 94 * k, bw, 4 * k, 2 * k, D3DCOLOR_ARGB(50, 255, 255, 255), D3DCOLOR_ARGB(50, 255, 255, 255));
    UiRoundRect(x + 24 * k + bw * 0.75f * t, y + 94 * k, bw * 0.25f, 4 * k, 2 * k, gold, gold);
}

// The picture fitted inside the box (black bars round it), or what the player says; full screen (`sized`) as the
// size chosen with Y.
static void video_box(float x, float y, float w, float h, float r, int sized = 0)
{
    int tw = 0, th = 0, st = TvState();
    const int have = TvPictureSize(LLDevice(), &tw, &th);
    UiRoundRect(x, y, w, h, r, D3DCOLOR_ARGB(255, 0, 0, 0), D3DCOLOR_ARGB(255, 0, 0, 0));
    if (have && tw && th && st == TV_PLAYING)
    {
        const float fit = w / tw < h / th ? w / tw : h / th, fill = w / tw > h / th ? w / tw : h / th;
        float vw = tw * fit, vh = th * fit;
        if (sized && g_settings.videoFit == 1) { vw = tw * fill; vh = th * fill; }
        else if (sized && g_settings.videoFit == 2) { vw = w; vh = h; }
        else if (sized && g_settings.videoFit == 3) { vw = tw * (fit + fill) * 0.5f; vh = th * (fit + fill) * 0.5f; }
        TvDrawPicture(x + (w - vw) * 0.5f, y + (h - vh) * 0.5f, vw, vh);
    }
    if (TvReopening())
    {
        // opened again after an ad break: its last picture stays, a quiet word in its corner
        const float k = w >= 1000 ? 1.0f : 0.8f, tw = UiTextWidth(UI_BOLD, 13 * k, L("Reanudando" UI_CH_ELLIPSIS)) + 28 * k;
        UiRoundRect(x + w - tw - 16 * k, y + 16 * k, tw, 30 * k, 15 * k, D3DCOLOR_ARGB(200, 0, 0, 0), D3DCOLOR_ARGB(200, 0, 0, 0));
        UiText(UI_BOLD, 13 * k, x + w - 16 * k - tw * 0.5f, y + 31 * k, COL_TEXT, L("Reanudando" UI_CH_ELLIPSIS), UI_CENTER);
    }
    if (TvAdBreak()) ad_notice(x + w * 0.5f, y + h * 0.5f, w >= 1000 ? 1.25f : w / 560.0f > 1 ? 1.0f : w / 560.0f);
    else if (st == TV_OPENING) UiText(UI_REGULAR, 15, x + w * 0.5f, y + h * 0.5f, COL_DIM, "Abriendo el canal" UI_CH_ELLIPSIS, UI_CENTER);
    else if (st == TV_FAILED)
    {
        char fit[160];
        UiTextFit(UI_REGULAR, 14, w - 24, L(TvWhy()), fit, sizeof(fit));
        UiText(UI_REGULAR, 14, x + w * 0.5f, y + h * 0.5f, D3DCOLOR_ARGB(255, 240, 120, 110), fit, UI_CENTER);
    }
}

static void draw_full(void)
{
    const DWORD age = GetTickCount() - s_fullInfoAt;
    char text[160];
    UiRect(0, 0, UI_WIDTH, UI_HEIGHT, D3DCOLOR_ARGB(255, 0, 0, 0));
    video_box(0, 0, UI_WIDTH, UI_HEIGHT, 0, 1);
    if (GetTickCount() - s_fitAt < 1800)
    {
        static const char *const names[4] = { "Ajustado", "Llenar la pantalla", "Estirado", "Zoom" };
        const char *name = L(names[g_settings.videoFit & 3]);
        const float nw = UiTextWidth(UI_BOLD, 18, name) + 48;
        UiRoundRect((UI_WIDTH - nw) * 0.5f, 150, nw, 44, 22, D3DCOLOR_ARGB(200, 0, 0, 0), D3DCOLOR_ARGB(200, 0, 0, 0));
        UiText(UI_BOLD, 18, UI_WIDTH * 0.5f, 172, COL_TEXT, name, UI_CENTER);
    }
    if (age < 5000 || TvState() != TV_PLAYING)
    {
        // like a television's: a bar at the foot a few seconds after the channel changes - its number, picture, name,
        // group, and the channels above and below (up / down)
        const float a = age < 4500 || TvState() != TV_PLAYING ? 1.0f : 1.0f - (age - 4500) / 500.0f;
        const float bx = 48, by = UI_HEIGHT - 200, bw = UI_WIDTH - 96, bh = 120, mid = by + bh * 0.5f;
        const int known = !s_resume[0] && s_viewN && s_sel < s_viewN;
        char name[160];
        float w;
        UiRoundRect(0, UI_HEIGHT - 280, UI_WIDTH, 280, 0, D3DCOLOR_ARGB(0, 0, 0, 0), D3DCOLOR_ARGB((int)(230 * a), 0, 0, 0));
        UiRoundRect(bx, by, bw, bh, 20, D3DCOLOR_ARGB((int)(225 * a), 20, 22, 32), D3DCOLOR_ARGB((int)(225 * a), 16, 18, 26));
        UiRoundRing(bx, by, bw, bh, 20, 1, D3DCOLOR_ARGB((int)(40 * a), 255, 255, 255));
        if (known)
        {
            _snprintf(text, sizeof(text) - 1, "%d", s_sel + 1);
            text[sizeof(text) - 1] = 0;
            UiText(UI_BOLD, 44, bx + 96, mid, UiAlpha(COL_TEXT, a), text, UI_RIGHT);
        }
        ch_logo(s_playCh.name, bx + 122, mid - 36, 72);
        clean_name(s_playCh.name, name, sizeof(name));
        UiTextFit(UI_BOLD, 28, 560, name, text, sizeof(text));
        w = UiText(UI_BOLD, 28, bx + 214, mid - 16, UiAlpha(COL_TEXT, a), text, UI_LEFT);
        if (TvState() == TV_PLAYING && a > 0.5f) live_chip(bx + 214 + w + 16, mid - 16);
        UiText(UI_REGULAR, 16, bx + 214, mid + 22, UiAlpha(COL_DIM, a), s_playCh.group[0] ? grp_text(s_playCh.group) : "TV", UI_LEFT);
        if (known)
        {
            // the neighbours
            int k;
            for (k = -1; k <= 1; k += 2)
            {
                const int at = s_sel + k;
                if (at < 0 || at >= s_viewN) continue;
                clean_name(view_ch(at)->name, name, sizeof(name));
                const float ny = mid + k * 26;
                _snprintf(text, sizeof(text) - 1, "%d  %s", at + 1, name);
                text[sizeof(text) - 1] = 0;
                UiTextFit(UI_REGULAR, 15, 330, text, name, sizeof(name));
                w = UiText(UI_REGULAR, 15, bx + bw - 28, ny, UiAlpha(COL_DIM, a), name, UI_RIGHT);
                {
                    // its arrow: up above, down below
                    const float ax = bx + bw - 28 - w - 16, d = k * 4.0f;
                    UiLine(ax - 6, ny - d, ax, ny + d, 2.5f, UiAlpha(COL_DIM, a));
                    UiLine(ax, ny + d, ax + 6, ny - d, 2.5f, UiAlpha(COL_DIM, a));
                }
            }
        }
        DrawFooter("DPAD:Cambiar canal|A:Lista de canales|X:Favorito|Y:Tama\xC3\xB1o|LB/RB:Volumen|B:Salir", NULL);
    }
}

// A name with the part searched for lit (a soft band behind those letters).
static void name_lit(int font, float size, float x, float cy, D3DCOLOR col, const char *name, float maxW)
{
    char fit[160], part[160];
    const int at = s_query[0] ? find_ci(name, s_query) : -1;
    UiTextFit(font, size, maxW, name, fit, sizeof(fit));
    if (at >= 0 && at + (int)strlen(s_query) <= (int)strlen(fit))
    {
        float x0, w;
        memcpy(part, fit, at);
        part[at] = 0;
        x0 = x + UiTextWidth(font, size, part);
        memcpy(part, fit + at, strlen(s_query));
        part[strlen(s_query)] = 0;
        w = UiTextWidth(font, size, part);
        UiRoundRect(x0 - 2, cy - size * 0.72f, w + 4, size * 1.44f, 4, D3DCOLOR_ARGB(110, 250, 200, 60), D3DCOLOR_ARGB(110, 250, 200, 60));
    }
    UiText(font, size, x, cy, col, fit, UI_LEFT);
}

// The search field: a white field with what is searched, else a quiet one saying Y searches.
static void search_field(float x, float y, float w)
{
    const int on = s_query[0] != 0;
    const D3DCOLOR c = on ? D3DCOLOR_ARGB(255, 30, 32, 40) : COL_DIM;
    const float mag[4] = { x + 26, y + 24, x + 31, y + 29 };
    char fit[120];
    if (on) UiRoundRect(x, y, w, 40, 20, D3DCOLOR_ARGB(255, 255, 255, 255), D3DCOLOR_ARGB(255, 240, 242, 246));
    else
    {
        UiRoundRect(x, y, w, 40, 20, D3DCOLOR_ARGB(40, 255, 255, 255), D3DCOLOR_ARGB(40, 255, 255, 255));
        UiRoundRing(x, y, w, 40, 20, 1, D3DCOLOR_ARGB(60, 255, 255, 255));
    }
    UiRoundRing(x + 13, y + 11, 15, 15, 7.5f, 2, c);
    UiPolyline(mag, 2, 2.5f, 1.0f, c);
    UiTextFit(UI_REGULAR, 15, w - (on ? 56 : 86), on ? s_query : L("Buscar canal"), fit, sizeof(fit));
    UiText(UI_REGULAR, 15, x + 42, y + 20, c, fit, UI_LEFT);
    if (!on)
    {
        UiCircle(x + w - 22, y + 20, 11, D3DCOLOR_ARGB(255, 230, 180, 40));
        UiText(UI_BOLD, 12, x + w - 22, y + 20, COL_TEXT, "Y", UI_CENTER);
    }
}

// A rail's group: its symbol (or a dot), its name.
static void rail_row(int g, float x, float y, float w, int sel, int dim)
{
    const D3DCOLOR col = dim ? D3DCOLOR_ARGB(255, 112, 116, 132) : sel ? COL_TEXT : COL_DIM;
    unsigned char icon = g == G_RECENT ? UI_ICON_CLOCK : g == G_ALL ? UI_ICON_LAYOUT : g >= G_FIRST ? grp_icon(s_groups[g - G_FIRST]) : 0;
    char fit[96];
    if (sel)
    {
        if (s_focus == 0) DrawSelectRow(x + 8, y, w - 16, 42);
        else UiRoundRect(x + 8, y, w - 16, 42, 10, D3DCOLOR_ARGB(30, 255, 255, 255), D3DCOLOR_ARGB(30, 255, 255, 255));
    }
    if (g == G_FAV) star(x + 32, y + 21, 8, dim ? col : D3DCOLOR_ARGB(255, 250, 200, 60));
    else if (icon) { UiSetScale(x + 32, y + 21, 0.8f); LLIcon(icon, x + 32, y + 21, col); UiSetScale(0, 0, 1); }
    else UiCircle(x + 32, y + 21, 4, dim ? col : COL_ACCENT);
    UiTextFit(sel ? UI_BOLD : UI_REGULAR, 15, w - 80, group_name(g), fit, sizeof(fit));
    UiText(sel ? UI_BOLD : UI_REGULAR, 15, x + 54, y + 21, col, fit, UI_LEFT);
}

// LT / RT: the channels' column scrolled, faster the further pressed (as the games' library); the list taken when the
// groups had the focus.
static void trigger_scroll(void)
{
    static DWORD last, soundAt;
    static float acc;
    XINPUT_STATE st;
    const DWORD now = GetTickCount();
    float dt = last ? (now - last) / 1000.0f : 0.0f, k;
    int dir, t, rows = chan_rows();
    last = now;
    if (dt > 0.1f) dt = 0.1f;
    if (s_full || s_focus == 2 || !s_viewN || XInputGetState(0, &st) != ERROR_SUCCESS) { acc = 0; return; }
    if (st.Gamepad.bRightTrigger > st.Gamepad.bLeftTrigger) { t = st.Gamepad.bRightTrigger; dir = 1; }
    else { t = st.Gamepad.bLeftTrigger; dir = -1; }
    if (t < 24) { acc = 0; return; }
    if (s_focus == 0) s_focus = 1;
    k = (t - 24) / 231.0f;
    acc += dir * (2.0f + 40.0f * k * k) * dt;
    while (acc >= 1 || acc <= -1)
    {
        const int step = acc > 0 ? 1 : -1, to = s_sel + step;
        acc -= step;
        if (to < 0 || to >= s_viewN) { acc = 0; break; }
        s_sel = to;
        s_restAt = now;
        if (now - soundAt > 70) { soundAt = now; xb_audio_ui_sound(XB_SFX_MOVE); }
    }
    if (s_sel >= s_top + rows) s_top = s_sel - rows + 1;
    if (s_sel < s_top) s_top = s_sel;
}

void TvScreenDraw(void)
{
    trigger_scroll();
    const float rx = 48, ry = 76, rw = 232, rh = 536, cx = 296, cw = 276, gap = 8, px = 868, pw = UI_WIDTH - 48 - px;
    const int rows = chan_rows(), groups = G_FIRST + s_groupN, searching = s_query[0] != 0;
    char text[200], fit[200];
    int i;
    if (s_full) { draw_full(); return; }
    // resting on a channel: it plays in the preview
    if (s_focus == 1 && s_viewN && GetTickCount() - s_restAt > TV_PREVIEW_MS)
    {
        const TvChannel *c = view_ch(s_sel);
        if (strcmp(s_playing, c->url)) play(c);
    }
    // ---- the rail: the search, the groups (scrolled to keep the chosen one in view), the list at its foot ----
    UiPanel(rx, ry, rw, rh, 18);
    search_field(rx + 10, ry + 12, rw - 20);
    {
        const int shown = 8, cur = s_rail < groups ? s_rail : s_group;
        int top = cur > shown - 2 ? cur - (shown - 2) : 0;
        float y = ry + 66;
        if (top > groups - shown) top = groups - shown > 0 ? groups - shown : 0;
        UiClip(rx, y - 2, rw, shown * 46 + 4);
        for (i = top; i < groups && i < top + shown; i++, y += 46)
            rail_row(i, rx, y, rw, !searching && (s_focus == 0 ? s_rail == i : s_group == i), searching);
        UiClip(0, 0, 0, 0);
    }
    {
        // the list: A on it opens the lists
        const float ly = ry + rh - 62;
        const int sel = s_focus == 0 && s_rail == groups;
        UiRect(rx + 16, ly - 6, rw - 32, 1, COL_LINE);
        if (sel || s_focus == 2) DrawSelectRow(rx + 8, ly, rw - 16, 52);
        UiText(UI_BOLD, 11, rx + 20, ly + 16, sel || s_focus == 2 ? COL_TEXT : COL_DIM, L("LISTA"), UI_LEFT);
        UiTextFit(UI_REGULAR, 13, rw - 44, s_listShown >= 0 && s_listShown < s_listN ? s_lists[s_listShown].name : "", fit, sizeof(fit));
        UiText(UI_REGULAR, 13, rx + 20, ly + 36, COL_TEXT, fit, UI_LEFT);
    }
    // ---- the middle: the lists to pick, or the channels in two columns ----
    if (s_focus == 2)
    {
        float y = ry + 16;
        UiText(UI_BOLD, 18, cx, ry + 14, COL_TEXT, L("Listas de canales"), UI_LEFT);
        const int addRow = s_plutoMode != 1;
        for (i = 0; i < s_listN + addRow && i < 10; i++)
        {
            const int k = s_listSel > 8 ? i + s_listSel - 8 : i, sel = k == s_listSel;
            float yy = y + 28 + i * 50;
            if (k >= s_listN + addRow) break;
            if (sel) DrawSelectRow(cx - 8, yy, 2 * cw + gap + 8, 46);
            else UiRoundRect(cx - 8, yy, 2 * cw + gap + 8, 46, 12, D3DCOLOR_ARGB(200, 26, 28, 40), D3DCOLOR_ARGB(200, 26, 28, 40));
            if (k == s_listN) UiText(UI_REGULAR, 15, cx + 8, yy + 23, sel ? COL_TEXT : COL_DIM, L("+  A\xC3\xB1" "adir lista"), UI_LEFT);
            else
            {
                const char *tag = s_lists[k].kind == TL_IPTVORG ? (s_lists[k].pluto ? "Pluto TV  " UI_CH_MIDDOT "  iptv-org" : "iptv-org") : s_lists[k].kind == TL_FILE ? "USB" : "web";
                UiTextFit(sel ? UI_BOLD : UI_REGULAR, 15, 2 * cw - 160, s_lists[k].name, fit, sizeof(fit));
                UiText(sel ? UI_BOLD : UI_REGULAR, 15, cx + 8, yy + 23, sel || k == s_listShown ? COL_TEXT : COL_DIM, fit, UI_LEFT);
                if (k == s_listShown) UiCircle(cx + 2 * cw - 130, yy + 23, 4, COL_ACCENT);
                UiText(UI_REGULAR, 12, cx + 2 * cw + gap - 16, yy + 23, COL_DIM, tag, UI_RIGHT);
            }
        }
    }
    else
    {
        float top = ry + 8;
        UiPanel(cx - 6, ry, 2 * cw + gap + 10, rh, 18);   // (the channels' column framed, as the groups and the preview)
        if (searching)
        {
            _snprintf(text, sizeof(text) - 1, L("Resultados de \"%s\"  " UI_CH_MIDDOT "  %d canales"), s_query, s_viewN);
            text[sizeof(text) - 1] = 0;
            UiTextFit(UI_BOLD, 12, 2 * cw + gap, text, fit, sizeof(fit));
            UiText(UI_BOLD, 12, cx, ry + 16, COL_DIM, fit, UI_LEFT);
            top = ry + 36;
        }
        if (s_loadState == 1 && s_group >= G_ALL)
            UiText(UI_REGULAR, 16, cx + cw + gap * 0.5f, ry + rh * 0.5f, COL_DIM, "Cargando la lista" UI_CH_ELLIPSIS, UI_CENTER);
        else if (s_loadState == 3 && s_group >= G_ALL)
        {
            UiText(UI_BOLD, 16, cx + cw + gap * 0.5f, ry + rh * 0.5f - 12, COL_TEXT, "No se pudo cargar la lista", UI_CENTER);
            UiText(UI_REGULAR, 13, cx + cw + gap * 0.5f, ry + rh * 0.5f + 14, COL_DIM, "Revisa la conexi\xC3\xB3n o elige otra lista", UI_CENTER);
        }
        else if (!s_viewN)
            UiText(UI_REGULAR, 15, cx + cw + gap * 0.5f, ry + rh * 0.5f, COL_DIM,
                   searching ? "No hay canales con ese nombre" : s_group == G_FAV ? "Pulsa X en un canal para guardarlo aqu\xC3\xAD" : "No hay canales aqu\xC3\xAD", UI_CENTER);
        else
            for (i = s_top; i < s_viewN && i < s_top + rows; i++)
            {
                // a slim row: its number, the name (the letters searched lit), its group at the right, a star when kept
                const TvChannel *c = view_ch(i);
                const int sel = s_focus == 1 && i == s_sel, on = !strcmp(c->url, s_playing);
                const float x = cx, w = 2 * cw + gap, y = top + (i - s_top) * TV_ROW_H, mid = y + (TV_ROW_H - 2) * 0.5f;
                char num[16], name[160];
                if (sel) DrawSelectRow(x - 4, y, w + 8, TV_ROW_H - 2);
                _snprintf(num, sizeof(num) - 1, "%d", i + 1);
                num[sizeof(num) - 1] = 0;
                UiText(UI_BOLD, 11, x + 34, mid, sel ? COL_TEXT : COL_DIM, num, UI_RIGHT);
                clean_name(c->name, name, sizeof(name));
                name_lit(sel ? UI_BOLD : UI_REGULAR, 13, x + 46, mid, sel || on ? COL_TEXT : COL_DIM, name, w - 230);
                if (on && !sel) UiCircle(x + 40, mid, 2.5f, D3DCOLOR_ARGB(255, 235, 70, 80));   // (the one playing)
                UiTextFit(UI_REGULAR, 11, 150, c->group[0] ? grp_text(c->group) : "", fit, sizeof(fit));
                UiText(UI_REGULAR, 11, x + w - (is_fav(c->url) ? 30 : 10), mid, COL_DIM, fit, UI_RIGHT);
                if (is_fav(c->url)) star(x + w - 14, mid, 6, D3DCOLOR_ARGB(255, 250, 200, 60));
            }
        if (s_viewN > rows)
        {
            // how far: a thin bar under the column
            const float bw = 2 * cw + gap, k = (float)(s_top + rows) / s_viewN;
            UiRoundRect(cx, ry + rh - 4, bw, 3, 1.5f, D3DCOLOR_ARGB(40, 255, 255, 255), D3DCOLOR_ARGB(40, 255, 255, 255));
            UiRoundRect(cx, ry + rh - 4, bw * (k > 1 ? 1 : k), 3, 1.5f, COL_ACCENT, COL_ACCENT);
        }
    }
    // ---- the preview: the channel chosen playing, its name, group and picture's height ----
    UiPanel(px, ry, pw, rh, 18);
    {
        const float vw = pw - 24, vh = vw * 9 / 16, vy = ry + 12;
        video_box(px + 12, vy, vw, vh, 10);
        if (s_playing[0])
        {
            const float ty = vy + vh + 18;
            if (TvState() == TV_PLAYING) live_chip(px + 22, vy + 18);
            ch_logo(s_playCh.name, px + 12, ty, 56);
            clean_name(s_playCh.name, text, sizeof(text));
            UiTextFit(UI_BOLD, 20, pw - 24, text, fit, sizeof(fit));
            UiText(UI_BOLD, 20, px + 12, ty + 84, COL_TEXT, fit, UI_LEFT);
            if (TvVideoHeight() > 0) _snprintf(text, sizeof(text) - 1, "%s  " UI_CH_MIDDOT "  %dp", s_playCh.group[0] ? grp_text(s_playCh.group) : "TV", TvVideoHeight());
            else _snprintf(text, sizeof(text) - 1, "%s", s_playCh.group[0] ? grp_text(s_playCh.group) : "TV");
            text[sizeof(text) - 1] = 0;
            UiTextFit(UI_REGULAR, 13, pw - 24, text, fit, sizeof(fit));
            UiText(UI_REGULAR, 13, px + 12, ty + 108, COL_DIM, fit, UI_LEFT);
            UiTextFit(UI_REGULAR, 13, pw - 24, L("A para verlo en pantalla completa"), fit, sizeof(fit));
            UiText(UI_REGULAR, 13, px + 12, ty + 140, COL_DIM, fit, UI_LEFT);
        }
        else
        {
            UiTextFit(UI_REGULAR, 13, pw - 24, L("Qu\xC3\xA9" "date en un canal para verlo aqu\xC3\xAD"), fit, sizeof(fit));
            UiText(UI_REGULAR, 13, px + pw * 0.5f, vy + vh + 40, COL_DIM, fit, UI_CENTER);
        }
        if (s_listShown >= 0 && s_listShown < s_listN && s_lists[s_listShown].kind == TL_IPTVORG)
            UiText(UI_REGULAR, 11, px + pw - 12, ry + rh - 14, D3DCOLOR_ARGB(255, 112, 116, 132), "iptv-org.github.io", UI_RIGHT);
    }
    if (s_focus == 2)
        DrawFooter(s_listSel < s_listN && s_lists[s_listSel].kind == TL_URL ? "A:Abrir|X:Quitar lista|B:Volver" : "A:Abrir|B:Volver", NULL);
    else if (s_focus == 0) DrawFooter(searching ? "A:Abrir|Y:Buscar otra vez|B:Borrar" : "A:Abrir|Y:Buscar|B:Volver", NULL);
    else if (searching) DrawFooter(s_viewN && is_fav(view_ch(s_sel)->url) ? "A:Pantalla completa|X:Quitar de favoritos|Y:Buscar otra vez|B:Borrar" : "A:Pantalla completa|X:Favorito|Y:Buscar otra vez|B:Borrar", NULL);
    else DrawFooter(s_viewN && is_fav(view_ch(s_sel)->url) ? "A:Pantalla completa|X:Quitar de favoritos|Y:Buscar|B:Volver" : "A:Pantalla completa|X:Favorito|Y:Buscar|B:Volver", NULL);
}
