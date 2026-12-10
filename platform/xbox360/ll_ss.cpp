// LAIKA Launch - ScreenScraper (see ll_ss.h).
#include "ll_ss.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../core/common/h64_log.h"
#include "xb_net.h"
#include "ll_games.h"

#ifdef HAVE_SS_SECRET
#include "xb_ss_secret.h"
#endif

#define SS_HOST "api.screenscraper.fr"
#define SS_SYSTEM 33   // Xbox 360

static int ss_secret(char *id, char *pass)
{
#ifdef HAVE_SS_SECRET
    int i;
    for (i = 0; i < 63; i++)
        if (!(id[i] = (char)(s_ssDevId[i] ^ SS_SECRET_KEY ^ (i * 29 & 0xFF)))) break;
    id[63] = 0;
    for (i = 0; i < 63; i++)
        if (!(pass[i] = (char)(s_ssDevPass[i] ^ SS_SECRET_KEY ^ (i * 29 & 0xFF)))) break;
    pass[63] = 0;
    return id[0] && pass[0];
#else
    (void)id;
    (void)pass;
    return 0;   // a build without the developer credentials: no ScreenScraper
#endif
}

static void url_put(char *out, size_t size, const char *text)
{
    static const char hex[] = "0123456789ABCDEF";
    size_t n = strlen(out);
    for (; *text && n + 4 < size; text++)
    {
        unsigned char ch = (unsigned char)*text;
        if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '-' || ch == '_' || ch == '.')
            out[n++] = (char)ch;
        else
        {
            out[n++] = '%';
            out[n++] = hex[ch >> 4];
            out[n++] = hex[ch & 15];
        }
    }
    out[n] = 0;
}

static int ss_path(char *out, size_t size, const char *page)
{
    char id[64], pass[64];
    if (!ss_secret(id, pass)) return 0;
    _snprintf(out, size - 1, "/api2/%s?devid=", page);
    out[size - 1] = 0;
    url_put(out, size, id);
    strncat(out, "&devpassword=", size - strlen(out) - 1);
    url_put(out, size, pass);
    strncat(out, "&softname=laika64&output=json", size - strlen(out) - 1);
    memset(id, 0, sizeof(id));
    memset(pass, 0, sizeof(pass));
    return 1;
}

int SsMediaPath(int gameId, const char *media, int maxWidth, char *host, int hostSize, char *path, int pathSize)
{
    char tail[96];
    if (!ss_path(path, pathSize, "mediaJeu.php")) return 0;
    _snprintf(tail, sizeof(tail) - 1, "&systemeid=%d&jeuid=%d&media=", SS_SYSTEM, gameId);
    tail[sizeof(tail) - 1] = 0;
    strncat(path, tail, pathSize - strlen(path) - 1);
    url_put(path, pathSize, media);
    if (maxWidth > 0)
    {
        _snprintf(tail, sizeof(tail) - 1, "&maxwidth=%d", maxWidth);
        tail[sizeof(tail) - 1] = 0;
        strncat(path, tail, pathSize - strlen(path) - 1);
    }
    strncpy(host, SS_HOST, hostSize - 1);
    host[hostSize - 1] = 0;
    return 1;
}

// ---- A little JSON, spaces allowed (ScreenScraper's has them round the colons) ----
static const char *ws(const char *p) { while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++; return p; }

// The end of the value starting at p (an object, array, string or bare word): just after it.
static const char *skip_value(const char *p, const char *end)
{
    p = ws(p);
    if (*p == '"')
    {
        for (p++; p < end && *p != '"'; p++)
            if (*p == '\\' && p + 1 < end) p++;
        return p < end ? p + 1 : end;
    }
    if (*p == '{' || *p == '[')
    {
        int depth = 0;
        for (; p < end; p++)
        {
            if (*p == '"')
            {
                for (p++; p < end && *p != '"'; p++)
                    if (*p == '\\' && p + 1 < end) p++;
            }
            else if (*p == '{' || *p == '[') depth++;
            else if (*p == '}' || *p == ']')
            {
                if (--depth == 0) return p + 1;
            }
        }
        return end;
    }
    while (p < end && *p != ',' && *p != '}' && *p != ']') p++;
    return p;
}

// The value of "key" among the members of the object (or anywhere in) [p, end): its first character, NULL when none.
// Only this object's own members are looked at (values are skipped whole).
static const char *member(const char *p, const char *end, const char *key)
{
    size_t kl = strlen(key);
    p = ws(p);
    if (*p == '{') p++;
    while (p < end)
    {
        const char *k;
        p = ws(p);
        if (*p == '}' || p >= end) return NULL;
        if (*p == ',') { p++; continue; }
        if (*p != '"') return NULL;
        k = p + 1;
        p = skip_value(p, end);
        p = ws(p);
        if (*p != ':') return NULL;
        p = ws(p + 1);
        if ((size_t)(p - k) >= kl + 1 && !strncmp(k, key, kl) && k[kl] == '"') return p;
        p = skip_value(p, end);
    }
    return NULL;
}

static void read_string(const char *p, char *out, int size)
{
    int o = 0;
    out[0] = 0;
    if (!p || *p != '"') return;
    for (p++; *p && *p != '"' && o < size - 4; p++)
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
                p += 4;
                if (c < 0x80) out[o++] = (char)c;
                else if (c < 0x800) { out[o++] = (char)(0xC0 | (c >> 6)); out[o++] = (char)(0x80 | (c & 63)); }
                else { out[o++] = (char)(0xE0 | (c >> 12)); out[o++] = (char)(0x80 | ((c >> 6) & 63)); out[o++] = (char)(0x80 | (c & 63)); }
                continue;
            }
            out[o++] = *p == 'n' || *p == 't' || *p == 'r' ? ' ' : *p;
            continue;
        }
        out[o++] = *p;
    }
    out[o] = 0;
}

// Each element of the array at p: fn(element start, element end).
template <class F> static void each(const char *p, const char *end, F &fn)
{
    if (!p) return;
    p = ws(p);
    if (*p != '[') return;
    for (p++; p < end;)
    {
        const char *e;
        p = ws(p);
        if (*p == ']') return;
        if (*p == ',') { p++; continue; }
        e = skip_value(p, end);
        fn(p, e);
        p = e;
    }
}

struct NameFn
{
    SsInfo *info;
    void operator()(const char *p, const char *e)
    {
        if (info->names >= SS_MAX_NAMES) return;
        read_string(member(p, e, "region"), info->name[info->names].region, sizeof(info->name[0].region));
        read_string(member(p, e, "text"), info->name[info->names].text, sizeof(info->name[0].text));
        if (info->name[info->names].text[0]) info->names++;
    }
};

struct DescFn
{
    SsInfo *info;
    void operator()(const char *p, const char *e)
    {
        if (info->descs >= SS_MAX_LANGS) return;
        read_string(member(p, e, "langue"), info->desc[info->descs].lang, sizeof(info->desc[0].lang));
        read_string(member(p, e, "text"), info->desc[info->descs].text, sizeof(info->desc[0].text));
        if (info->desc[info->descs].text[0]) info->descs++;
    }
};

struct GenreNameFn
{
    SsInfo *info;
    void operator()(const char *p, const char *e)
    {
        if (info->genres >= SS_MAX_LANGS) return;
        read_string(member(p, e, "langue"), info->genre[info->genres].lang, sizeof(info->genre[0].lang));
        read_string(member(p, e, "text"), info->genre[info->genres].text, sizeof(info->genre[0].text));
        if (info->genre[info->genres].text[0]) info->genres++;
    }
};

// The first genre's names (each language's).
struct GenreFn
{
    SsInfo *info;
    int done;
    void operator()(const char *p, const char *e)
    {
        GenreNameFn f;
        if (done) return;
        f.info = info;
        each(member(p, e, "noms"), e, f);
        done = info->genres > 0;
    }
};

// The first date's year ("2007-09-25" -> "2007").
struct DateFn
{
    SsInfo *info;
    void operator()(const char *p, const char *e)
    {
        char text[32];
        if (info->year[0]) return;
        read_string(member(p, e, "text"), text, sizeof(text));
        if (strlen(text) >= 4) { memcpy(info->year, text, 4); info->year[4] = 0; }
    }
};

// The game's information from its record [p, e).
static void read_info(const char *p, const char *e, SsInfo *info)
{
    DescFn df;
    GenreFn gf;
    DateFn dt;
    const char *v;
    char note[16];
    df.info = info;
    gf.info = info;
    gf.done = 0;
    dt.info = info;
    each(member(p, e, "synopsis"), e, df);
    each(member(p, e, "genres"), e, gf);
    each(member(p, e, "dates"), e, dt);
    if ((v = member(p, e, "note")) != NULL && *v == '{') { read_string(member(v, skip_value(v, e), "text"), note, sizeof(note)); info->score = atoi(note); }
    if ((v = member(p, e, "developpeur")) != NULL && *v == '{') read_string(member(v, skip_value(v, e), "text"), info->developer, sizeof(info->developer));
    if ((v = member(p, e, "editeur")) != NULL && *v == '{') read_string(member(v, skip_value(v, e), "text"), info->publisher, sizeof(info->publisher));
    if ((v = member(p, e, "joueurs")) != NULL && *v == '{') read_string(member(v, skip_value(v, e), "text"), info->players, sizeof(info->players));
}

struct MediaFn
{
    SsInfo *info;
    void operator()(const char *p, const char *e)
    {
        char type[32], region[8], spec[32];
        SsMedia *list;
        int *count;
        read_string(member(p, e, "type"), type, sizeof(type));
        read_string(member(p, e, "region"), region, sizeof(region));
        if (!strcmp(type, "box-2D")) { list = info->box; count = &info->boxes; if (*count >= SS_MAX_BOXES) return; }
        else if (!strcmp(type, "fanart")) { list = info->fanart; count = &info->fanarts; if (*count >= SS_MAX_ART) return; }
        else if (!strcmp(type, "ss")) { list = info->shot; count = &info->shots; if (*count >= SS_MAX_ART) return; }
        else return;
        if (region[0]) _snprintf(spec, sizeof(spec) - 1, "%s(%s)", type, region);
        else _snprintf(spec, sizeof(spec) - 1, "%s", type);
        spec[sizeof(spec) - 1] = 0;
        strcpy(list[*count].region, region);
        strcpy(list[*count].media, spec);
        (*count)++;
    }
};

// ---- Is a ScreenScraper game the one searched? ----
// Names compared by their words (letters and digits, lower case; roman numerals II..X as numbers): the same words,
// or the one's words the start of the other's with only an edition's words after ("Halo 3: ODST Campaign Edition" =
// "Halo 3 : ODST"; "Resident Evil" = "Resident Evil HD Remaster"); written together the same ("Halo 3: ODST" =
// "Halo3 ODST"). A search answers the whole series, best guess first: "Crysis" answered Crysis 3, "BioShock"
// BioShock Infinite, "Dark Souls" Dark Souls II.
#define SS_WORDS 24
static void cache_path_of(DWORD titleId, char *out, int size);
static int words(const char *in, char w[][32], int max)
{
    static const char *const roman[] = { "ii", "iii", "iv", "v", "vi", "vii", "viii", "ix", "x" };
    int n = 0, o = 0, k;
    for (;; in++)
    {
        unsigned char c = (unsigned char)*in;
        if (c >= 'A' && c <= 'Z') c = (unsigned char)(c - 'A' + 'a');
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))
        {
            if (n < max && o < 31) w[n][o++] = (char)c;
            continue;
        }
        if (o && n < max)
        {
            w[n][o] = 0;
            for (k = 0; k < 9; k++)
                if (!strcmp(w[n], roman[k])) { _snprintf(w[n], 31, "%d", k + 2); break; }
            n++;
        }
        o = 0;
        if (!c) break;
    }
    return n;
}

static int edition_word(const char *w)
{
    static const char *const ed[] = { "edition", "goty", "game", "of", "the", "year", "campaign", "hd", "remaster", "remastered",
                                      "collection", "complete", "ultimate", "deluxe", "special", "limited", "legendary", "gold",
                                      "platinum", "classics", "definitive", "enhanced", "director", "directors", "cut", "pack",
                                      "bundle", "anniversary", "standard", "premium", "full", "version", "xbox", "360", NULL };
    int i;
    for (i = 0; ed[i]; i++)
        if (!strcmp(w, ed[i])) return 1;
    return 0;
}

static int same_game(const char *a, const char *b)
{
    static char wa[SS_WORDS][32], wb[SS_WORDS][32];
    char ja[256], jb[256];
    int na = words(a, wa, SS_WORDS), nb = words(b, wb, SS_WORDS), i, n;
    if (!na || !nb) return 0;
    // written together: all the words joined the same
    ja[0] = jb[0] = 0;
    for (i = 0; i < na; i++) strncat(ja, wa[i], sizeof(ja) - strlen(ja) - 1);
    for (i = 0; i < nb; i++) strncat(jb, wb[i], sizeof(jb) - strlen(jb) - 1);
    if (!strcmp(ja, jb)) return 1;
    // the shorter's words the start of the longer's, the rest an edition's words
    n = na < nb ? na : nb;
    for (i = 0; i < n; i++)
        if (strcmp(wa[i], wb[i])) return 0;
    for (i = n; i < na; i++)
        if (!edition_word(wa[i])) return 0;
    for (i = n; i < nb; i++)
        if (!edition_word(wb[i])) return 0;
    return 1;
}

int SsMatches(const SsInfo *info, const char *name)
{
    int i;
    for (i = 0; i < info->names; i++)
        if (same_game(info->name[i].text, name)) return 1;
    return 0;
}

void SsForget(DWORD titleId)
{
    char path[64];
    cache_path_of(titleId, path, sizeof(path));
    DeleteFileA(path);
}

// ---- The cache: "G\t<id>", "N\t<region>\t<name>", "B|F|S\t<region>\t<media>"; "G\t0": not found ----
static void cache_path(DWORD titleId, char *out, int size)
{
    _snprintf(out, size - 1, "game:\\cache\\ss\\%08X.txt", titleId);
    out[size - 1] = 0;
}

static int cache_read(DWORD titleId, SsInfo *info)
{
    static char line[SS_DESC_LEN + 64];   // (a description is one line)
    char path[64];
    FILE *f;
    int version = 0;
    cache_path(titleId, path, sizeof(path));
    f = fopen(path, "r");
    if (!f) return 0;
    memset(info, 0, sizeof(*info));
    while (fgets(line, sizeof(line), f))
    {
        char *a, *b, *end = line + strlen(line);
        while (end > line && (end[-1] == '\n' || end[-1] == '\r')) *--end = 0;
        a = strchr(line, '\t');
        if (!a) continue;
        *a++ = 0;
        b = strchr(a, '\t');
        if (b) *b++ = 0;
        if (!strcmp(line, "V")) version = atoi(a);
        else if (!strcmp(line, "K")) info->score = atoi(a);
        else if (!strcmp(line, "A")) strncpy(info->year, a, sizeof(info->year) - 1);
        else if (!strcmp(line, "W")) strncpy(info->developer, a, sizeof(info->developer) - 1);
        else if (!strcmp(line, "P")) strncpy(info->publisher, a, sizeof(info->publisher) - 1);
        else if (!strcmp(line, "J")) strncpy(info->players, a, sizeof(info->players) - 1);
        else if (b && !strcmp(line, "D") && info->descs < SS_MAX_LANGS)
        {
            strncpy(info->desc[info->descs].lang, a, 3);
            strncpy(info->desc[info->descs].text, b, SS_DESC_LEN - 1);
            info->descs++;
        }
        else if (b && !strcmp(line, "Y") && info->genres < SS_MAX_LANGS)
        {
            strncpy(info->genre[info->genres].lang, a, 3);
            strncpy(info->genre[info->genres].text, b, 47);
            info->genres++;
        }
        else if (!strcmp(line, "G")) { info->gameId = atoi(a); info->found = info->gameId != 0; }
        else if (b && !strcmp(line, "N") && info->names < SS_MAX_NAMES)
        {
            strncpy(info->name[info->names].region, a, 7);
            strncpy(info->name[info->names].text, b, 95);
            info->names++;
        }
        else if (b && (!strcmp(line, "B") || !strcmp(line, "F") || !strcmp(line, "S")))
        {
            SsMedia *list = line[0] == 'B' ? info->box : line[0] == 'F' ? info->fanart : info->shot;
            int *count = line[0] == 'B' ? &info->boxes : line[0] == 'F' ? &info->fanarts : &info->shots;
            if (*count < (line[0] == 'B' ? SS_MAX_BOXES : SS_MAX_ART))
            {
                strncpy(list[*count].region, a, 7);
                strncpy(list[*count].media, b, 31);
                (*count)++;
            }
        }
    }
    fclose(f);
    if (version >= 3 && !info->found)
    {
        // "not found" asked again after a week (Crysis 3 stayed not found for ever after one failed search)
        WIN32_FILE_ATTRIBUTE_DATA fa;
        FILETIME now;
        ULARGE_INTEGER a, b;
        if (GetFileAttributesExA(path, GetFileExInfoStandard, &fa))
        {
            GetSystemTimeAsFileTime(&now);
            a.LowPart = fa.ftLastWriteTime.dwLowDateTime; a.HighPart = fa.ftLastWriteTime.dwHighDateTime;
            b.LowPart = now.dwLowDateTime; b.HighPart = now.dwHighDateTime;
            if (b.QuadPart > a.QuadPart && b.QuadPart - a.QuadPart > 7ULL * 24 * 3600 * 10000000ULL) return 0;
        }
    }
    return version >= 3;
}

static void cache_write(DWORD titleId, const SsInfo *info)
{
    char path[64];
    FILE *f;
    int i;
    CreateDirectoryA("game:\\cache", NULL);
    CreateDirectoryA("game:\\cache\\ss", NULL);
    cache_path(titleId, path, sizeof(path));
    f = fopen(path, "w");
    if (!f) return;
    fprintf(f, "V\t3\nG\t%d\n", info->found ? info->gameId : 0);
    if (info->score) fprintf(f, "K\t%d\n", info->score);
    if (info->year[0]) fprintf(f, "A\t%s\n", info->year);
    if (info->developer[0]) fprintf(f, "W\t%s\n", info->developer);
    if (info->publisher[0]) fprintf(f, "P\t%s\n", info->publisher);
    if (info->players[0]) fprintf(f, "J\t%s\n", info->players);
    for (i = 0; i < info->genres; i++) fprintf(f, "Y\t%s\t%s\n", info->genre[i].lang, info->genre[i].text);
    for (i = 0; i < info->descs; i++)
    {
        // one line each: its line breaks and tabs as spaces
        static char one[SS_DESC_LEN];
        char *c;
        strncpy(one, info->desc[i].text, sizeof(one) - 1);
        one[sizeof(one) - 1] = 0;
        for (c = one; *c; c++)
            if (*c == '\n' || *c == '\r' || *c == '\t') *c = ' ';
        fprintf(f, "D\t%s\t%s\n", info->desc[i].lang, one);
    }
    for (i = 0; i < info->names; i++) fprintf(f, "N\t%s\t%s\n", info->name[i].region, info->name[i].text);
    for (i = 0; i < info->boxes; i++) fprintf(f, "B\t%s\t%s\n", info->box[i].region, info->box[i].media);
    for (i = 0; i < info->fanarts; i++) fprintf(f, "F\t%s\t%s\n", info->fanart[i].region, info->fanart[i].media);
    for (i = 0; i < info->shots; i++) fprintf(f, "S\t%s\t%s\n", info->shot[i].region, info->shot[i].media);
    fclose(f);
}

int SsCached(DWORD titleId, SsInfo *out)
{
    memset(out, 0, sizeof(*out));
    return titleId && cache_read(titleId, out) && out->found;
}

int SsLookup(DWORD titleId, const char *rawName, SsInfo *out)
{
    char path[700], name[256];
    u8 *body = NULL;
    u32 len = 0;
    int status;
    if (titleId && cache_read(titleId, out)) return out->found;
    memset(out, 0, sizeof(*out));
    strncpy(name, rawName, sizeof(name) - 1);
    name[sizeof(name) - 1] = 0;
    GamesCleanName(name);   // "Crysis\xC2\xA03", "Far Cry\xC2\xAE 4": searched as "Crysis 3", "Far Cry 4"
    if (!name[0] || !ss_path(path, sizeof(path), "jeuRecherche.php") || !NetStart(0)) return 0;
    {
        char tail[48];
        _snprintf(tail, sizeof(tail) - 1, "&systemeid=%d&recherche=", SS_SYSTEM);
        tail[sizeof(tail) - 1] = 0;
        strncat(path, tail, sizeof(path) - strlen(path) - 1);
        url_put(path, sizeof(path), name);
    }
    status = NetGet(SS_HOST, path, 1, &body, &len, 4 * 1024 * 1024, NULL, 0);
    memset(path, 0, sizeof(path));
    if (status == 200 && body)
    {
        const char *end = (const char *)body + len, *resp = member((const char *)body, end, "response");
        const char *jeux = resp ? member(resp, end, "jeux") : NULL;
        // the first game of the answer whose name is the one searched (an empty search answers [{}])
        if (jeux && *ws(jeux) == '[')
        {
            const char *p = ws(jeux) + 1;
            while (p < end && !out->found)
            {
                const char *e;
                p = ws(p);
                if (*p == ',') { p++; continue; }
                if (*p != '{') break;
                e = skip_value(p, end);
                {
                    static SsInfo cand;   // (large: off the stack)
                    NameFn nf;
                    char id[16];
                    int i, match = 0;
                    memset(&cand, 0, sizeof(cand));
                    read_string(member(p, e, "id"), id, sizeof(id));
                    cand.gameId = atoi(id);
                    nf.info = &cand;
                    each(member(p, e, "noms"), e, nf);
                    for (i = 0; i < cand.names && !match; i++) match = same_game(cand.name[i].text, name);
                    if (cand.gameId && match)
                    {
                        MediaFn mf;
                        mf.info = &cand;
                        each(member(p, e, "medias"), e, mf);
                        read_info(p, e, &cand);
                        cand.found = 1;
                        *out = cand;
                    }
                }
                p = e;
            }
        }
    }
    free(body);
    H64_INFO("[ss] %08X %s: %s (HTTP %d, %d boxes, %d fanart, %d shots)", titleId, name, out->found ? "found" : "not found", status,
             out->boxes, out->fanarts, out->shots);
    // remembered: found, or answered "nothing" (not a failed connection, tried again next time)
    if (titleId && (status == 200 || status == 404)) cache_write(titleId, out);
    return out->found;
}

const char *SsDescription(const SsInfo *info, const char *lang)
{
    int i;
    for (i = 0; i < info->descs; i++)
        if (!strcmp(info->desc[i].lang, lang)) return info->desc[i].text;
    for (i = 0; i < info->descs; i++)
        if (!strcmp(info->desc[i].lang, "en")) return info->desc[i].text;
    return info->descs ? info->desc[0].text : "";
}

const char *SsGenre(const SsInfo *info, const char *lang, const char **english)
{
    int i;
    const char *en = info->genres ? info->genre[0].text : "", *own = NULL;
    for (i = 0; i < info->genres; i++)
    {
        if (!strcmp(info->genre[i].lang, "en")) en = info->genre[i].text;
        if (!strcmp(info->genre[i].lang, lang)) own = info->genre[i].text;
    }
    if (english) *english = en;
    return own ? own : en;
}

// ---- Regions ----
static const char *const s_eu[] = { "eu", "sp", "fr", "de", "it", "uk", "wor", "us", NULL };
static const char *const s_sp[] = { "sp", "eu", "mex", "wor", "us", NULL };
static const char *const s_us[] = { "us", "wor", "ca", "eu", NULL };
static const char *const s_latam[] = { "mex", "br", "sp", "us", "wor", NULL };
static const char *const s_jp[] = { "jp", "asi", "wor", "us", NULL };
static const char *const s_world[] = { "wor", "us", "eu", NULL };

int SsConsoleRegion(void)
{
    DWORD lang = XGetLanguage(), locale = XGetLocale();
    if (lang == XC_LANGUAGE_JAPANESE) return REGION_JP;
    if (lang == XC_LANGUAGE_SPANISH)
    {
        if (locale == XC_LOCALE_SPAIN) return REGION_SP;
        return REGION_LATAM;
    }
    if (lang == XC_LANGUAGE_PORTUGUESE) return locale == XC_LOCALE_BRAZIL ? REGION_LATAM : REGION_EU;
    if (lang == XC_LANGUAGE_ENGLISH)
        return locale == XC_LOCALE_UNITED_STATES || locale == XC_LOCALE_CANADA ? REGION_US : REGION_EU;
    if (lang == XC_LANGUAGE_FRENCH || lang == XC_LANGUAGE_GERMAN || lang == XC_LANGUAGE_ITALIAN) return REGION_EU;
    return REGION_WORLD;
}

const char *const *SsRegionOrder(int region)
{
    if (region == REGION_AUTO) region = SsConsoleRegion();
    switch (region)
    {
    case REGION_EU: return s_eu;
    case REGION_SP: return s_sp;
    case REGION_US: return s_us;
    case REGION_LATAM: return s_latam;
    case REGION_JP: return s_jp;
    }
    return s_world;
}

const char *SsRegionName(int region)
{
    static const char *const names[REGION_COUNT] = { "Autom\xC3\xA1tica", "Europa", "Espa\xC3\xB1" "a", "EE.UU.", "Latinoam\xC3\xA9rica", "Jap\xC3\xB3n", "Mundial" };
    return region >= 0 && region < REGION_COUNT ? names[region] : "";
}

const SsMedia *SsBestBox(const SsInfo *info, int region, int anyRegion)
{
    const char *const *order = SsRegionOrder(region);
    int i, k;
    for (k = 0; order[k]; k++)
        for (i = 0; i < info->boxes; i++)
            if (!strcmp(info->box[i].region, order[k])) return &info->box[i];
    return anyRegion && info->boxes ? &info->box[0] : NULL;
}

const char *SsBestName(const SsInfo *info, int region)
{
    const char *const *order = SsRegionOrder(region);
    int i, k;
    for (k = 0; order[k]; k++)
        for (i = 0; i < info->names; i++)
            if (!strcmp(info->name[i].region, order[k])) return info->name[i].text;
    return info->names ? info->name[0].text : NULL;
}

static void cache_path_of(DWORD titleId, char *out, int size) { cache_path(titleId, out, size); }
