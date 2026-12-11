// LAIKA Launch - films and series on demand (see ll_films.h).
#include <xtl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../core/common/h64_log.h"
#include "ll_common.h"
#include "ll_parental.h"
#include "ll_radio.h"
#include "ll_tvplay.h"
#include "ll_films.h"
#include "xb_net.h"

static CRITICAL_SECTION s_lock;
static int s_ready;
static volatile LONG s_resolving;
static char s_why[96];
static Film s_want;
static char s_url[1024];   // the film playing's MP4
static long long s_wantMs;

static void lock(void)
{
    if (!s_ready) { InitializeCriticalSection(&s_lock); s_ready = 1; }
    EnterCriticalSection(&s_lock);
}
static void unlock(void) { LeaveCriticalSection(&s_lock); }

// ---- the adult filter ----
// Words (and names) that leave a film out, as the folded text has them (lower case, no accents, single spaces).
static const char *const s_adult[] = {
    "sex", "sexy", "sexual", "sexo", "sexies", "erotic", "erotica", "erotico", "eroticas", "eroticos", "erotique", "erotik",
    "erotismo", "adult", "adults", "adulto", "adultos", "adultas", "adulte", "adultes", "porn", "porno", "pornography",
    "pornographic", "pornografia", "pornografico", "pornographie", "nude", "nudes", "nudity", "nudist", "nudism", "nudie",
    "nudisme", "nudismo", "desnudo", "desnuda", "desnudos", "desnudas", "desnudez", "nackt", "nu integral", "xxx",
    "sexploitation", "stag film", "burlesque", "striptease", "strip tease", "stripper", "fetish", "bondage", "lesbian",
    "lesbico", "lesbica", "softcore", "soft core", "hardcore", "hentai", "pleasure", "placer", "placeres", "lujuria",
    "lust", "insaciable", "descocada", "picaresca", "destape", "ficheras", "fichera", "cabaretera", "sensual",
    "sensualidad", "seduccion", "seduction", "orgia", "orgy", "prostitute", "prostituta", "prostitucion", "prostitution",
    "burdel", "brothel", "harem", "playboy", "penthouse", "emmanuelle", "amante", "amantes", "lover", "lovers", "telo",
    "isabel sarli", "armando bo", "sabrina love", "jess franco", "jesus franco", "russ meyer", "joe d amato", "tinto brass",
    "sexy comedy", "commedia sexy", "ecchi", "yaoi", "yuri", "doujin", "doujinshi", "oppai", "uncensored", "sin censura", "shoujo tsubaki", "midori 1992", "jav", "gravure", "seins", "busty", "topless", "lingerie", "voyeur", "kinky", "naughty", "obscene",
    "obsceno", "\xD1\x8D\xD1\x80\xD0\xBE\xD1\x82\xD0\xB8\xD0\xBA\xD0\xB0", "\xD1\x81\xD0\xB5\xD0\xBA\xD1\x81", "\xD0\xBF\xD0\xBE\xD1\x80\xD0\xBD\xD0\xBE",   // (Russian: erotica, sex, porn)
};
// With parental control on, the frightening and violent ones too.
static const char *const s_strict[] = {
    "horror", "terror", "gore", "slasher", "zombie", "zombies", "vampire", "vampiro", "vampiros", "blood", "sangre",
    "massacre", "masacre", "killer", "asesino", "asesinos", "murder", "drugs", "drogas", "narco", "violence", "violencia",
    "war", "guerra", "nazi", "exploitation", "devil", "diablo", "demon", "demonio", "satan", "exorcist", "cannibal",
};

// A UTF-8 text folded for the words: lower case, the Latin accents gone, every other sign a space (Cyrillic kept).
static int fold(const char *s, char *out, int size)
{
    static const char a0[65] = "aaaaaaaceeeeiiii" "dnooooo ouuuuy  " "aaaaaaaceeeeiiii" "dnooooo ouuuuy y";
    int o = 0, space = 1;
    out[o++] = ' ';
    while (*s && o < size - 4)
    {
        const unsigned char c = (unsigned char)*s;
        char ch = 0;
        if (c == '\\' && s[1] == 'u' && s[2] == '0' && s[3] == '0' && s[4] && s[5])
        {
            // a JSON escape of the Latin-1 range
            char hex[3] = { s[4], s[5], 0 };
            const unsigned v = (unsigned)strtoul(hex, NULL, 16);
            s += 6;
            ch = v >= 0xC0 ? a0[v - 0xC0] : (v >= 'A' && v <= 'Z') ? (char)(v + 32) : (v >= 'a' && v <= 'z') || (v >= '0' && v <= '9') ? (char)v : ' ';
        }
        else if (c == 0xC3 && (unsigned char)s[1] >= 0x80 && (unsigned char)s[1] < 0xC0) { ch = a0[(unsigned char)s[1] - 0x80]; s += 2; }
        else if ((c == 0xD0 || c == 0xD1) && s[1])
        {
            // Cyrillic, kept (lower case: А-Я -> а-я)
            unsigned char c2 = (unsigned char)s[1];
            unsigned char lc1 = c, lc2 = c2;
            if (c == 0xD0 && c2 >= 0x90 && c2 <= 0x9F) lc2 = c2 + 0x20;
            else if (c == 0xD0 && c2 >= 0xA0 && c2 <= 0xAF) { lc1 = 0xD1; lc2 = c2 - 0x20; }
            out[o++] = (char)lc1;
            out[o++] = (char)lc2;
            s += 2;
            space = 0;
            continue;
        }
        else
        {
            ch = (c >= 'A' && c <= 'Z') ? (char)(c + 32) : (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ? (char)c : ' ';
            s++;
        }
        if (ch == ' ' || !ch) { if (!space) out[o++] = ' '; space = 1; }
        else { out[o++] = ch; space = 0; }
    }
    if (!space) out[o++] = ' ';
    out[o] = 0;
    return o;
}

static int has_word(const char *folded, const char *w)
{
    char pat[48];
    _snprintf(pat, sizeof(pat) - 1, " %s ", w);
    pat[sizeof(pat) - 1] = 0;
    return strstr(folded, pat) != NULL;
}

static int adult(const char *folded)
{
    int i;
    for (i = 0; i < (int)(sizeof(s_adult) / sizeof(s_adult[0])); i++) if (has_word(folded, s_adult[i])) return 1;
    if (ParentalGet()->on)
        for (i = 0; i < (int)(sizeof(s_strict) / sizeof(s_strict[0])); i++) if (has_word(folded, s_strict[i])) return 1;
    return 0;
}

// ---- JSON ----
// The string after "key": in [p, e) (escapes decoded, \uXXXX to UTF-8); "" when it has none.
static void json_str(const char *p, const char *e, const char *key, char *out, int size)
{
    char pat[48];
    const char *v;
    int o = 0;
    out[0] = 0;
    _snprintf(pat, sizeof(pat) - 1, "\"%s\":", key);
    pat[sizeof(pat) - 1] = 0;
    for (v = p; v < e; v++)
        if (*v == '"' && !strncmp(v, pat, strlen(pat))) break;
    if (v >= e) return;
    v += strlen(pat);
    while (v < e && *v == ' ') v++;
    if (v < e && *v == '[') v++;   // (a list: its first one)
    if (v >= e || *v != '"')
    {
        // a number
        while (v < e && o < size - 1 && ((*v >= '0' && *v <= '9') || *v == '-')) out[o++] = *v++;
        out[o] = 0;
        return;
    }
    v++;
    while (v < e && *v != '"' && o < size - 4)
    {
        if (*v == '\\' && v + 1 < e)
        {
            v++;
            if (*v == 'u' && v + 4 < e)
            {
                char hex[5];
                unsigned c;
                memcpy(hex, v + 1, 4);
                hex[4] = 0;
                c = (unsigned)strtoul(hex, NULL, 16);
                v += 5;
                if (c < 0x80) out[o++] = (char)c;
                else if (c < 0x800) { out[o++] = (char)(0xC0 | (c >> 6)); out[o++] = (char)(0x80 | (c & 63)); }
                else { out[o++] = (char)(0xE0 | (c >> 12)); out[o++] = (char)(0x80 | ((c >> 6) & 63)); out[o++] = (char)(0x80 | (c & 63)); }
                continue;
            }
            out[o++] = *v == 'n' || *v == 't' || *v == 'r' ? ' ' : *v;
            v++;
            continue;
        }
        out[o++] = *v++;
    }
    out[o] = 0;
}

// The end of the object (or list) that starts at p ('{' / '['): past its closing one; NULL when cut off.
static const char *json_end(const char *p, const char *e)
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

static void url_enc(const char *s, char *out, int size)
{
    static const char hex[] = "0123456789ABCDEF";
    int o = 0;
    for (; *s && o < size - 4; s++)
    {
        const unsigned char c = (unsigned char)*s;
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.') out[o++] = (char)c;
        else { out[o++] = '%'; out[o++] = hex[c >> 4]; out[o++] = hex[c & 15]; }
    }
    out[o] = 0;
}

// ---- the shelves ----
struct Shelf
{
    Film *items;
    int n, total, pages, state;
    volatile LONG busy;
    char key[96];       // the language's code, or the search's words
};
static Shelf s_sh[SH_COUNT];

// The ways the Internet Archive's "language" field names each language.
static const char *lang_query(const char *iso3)
{
    if (!strcmp(iso3, "spa")) return "spa OR Spanish OR Espa\xC3\xB1ol OR Espanol OR espa\xC3\xB1ol";
    if (!strcmp(iso3, "eng")) return "eng OR English";
    if (!strcmp(iso3, "por")) return "por OR Portuguese OR Portugu\xC3\xAAs OR Portugues";
    if (!strcmp(iso3, "fra")) return "fre OR fra OR French OR Fran\xC3\xA7" "ais OR Francais";
    if (!strcmp(iso3, "deu")) return "ger OR deu OR German OR Deutsch";
    if (!strcmp(iso3, "ita")) return "ita OR Italian OR Italiano";
    if (!strcmp(iso3, "rus")) return "rus OR Russian";
    if (!strcmp(iso3, "ara")) return "ara OR Arabic";
    return NULL;
}

// A search's words as the query's: letters and digits kept (each word required).
static void words_query(const char *in, char *out, int size)
{
    int o = 0, word = 0;
    for (; *in && o < size - 8; in++)
    {
        const unsigned char c = (unsigned char)*in;
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c >= 0x80)
        {
            if (!word && o) { memcpy(out + o, " AND ", 5); o += 5; }
            out[o++] = (char)c;
            word = 1;
        }
        else word = 0;
    }
    out[o] = 0;
}

#define SHELF_PAGE 100

// The series' categories as the Internet Archive's subjects (Todo: all of them, and its TV collection).
static int s_seriesCat;
static const char *const s_catQuery[SC_COUNT] = {
    "(collection:(classic_tv) OR subject:(serie OR series OR \"tv series\" OR \"serie de tv\" OR \"serie de television\" OR telenovela OR telenovelas "
    "OR caricaturas OR \"dibujos animados\" OR cartoons OR anime OR episodios OR episodes OR \"programa de tv\" OR \"tv show\" OR documental OR documentales "
    "OR documentary))",
    "(subject:(anime OR \"anime latino\" OR \"anime en espa\xC3\xB1ol\") OR title:(anime))",
    "subject:(caricaturas OR \"dibujos animados\" OR cartoons OR cartoon OR animaci\xC3\xB3n OR animacion OR animation)",
    "subject:(telenovela OR telenovelas OR \"soap opera\")",
    "subject:(\"programa de tv\" OR \"programa de television\" OR \"programa de televisi\xC3\xB3n\" OR \"programas de tv\" OR \"tv show\" OR \"television program\")",
    "subject:(documental OR documentales OR documentary OR documentaries)",
};

void SeriesCategory(int cat)
{
    if (cat < 0 || cat >= SC_COUNT || cat == s_seriesCat) return;
    s_seriesCat = cat;
    ShelfAsk(SH_SERIES, NULL);
}

int SeriesCategoryNow(void) { return s_seriesCat; }

// A catalogue shelf's key: the content language's code, the series' with their category ("spa#1").
static const char *shelf_key(int sh)
{
    static char k[16];
    if (sh != SH_SERIES) return ContentLangIso3();
    _snprintf(k, sizeof(k) - 1, "%s#%d", ContentLangIso3(), s_seriesCat);
    k[sizeof(k) - 1] = 0;
    return k;
}

static DWORD WINAPI shelf_thread(LPVOID param)
{
    const int sh = (int)(INT_PTR)param, series = sh == SH_SERIES || sh == SH_FIND_SERIES, find = sh >= SH_FIND_FILMS;
    char key[96], q[1200], words[300], qe[3600], path[4400];
    const char *lq = NULL;
    u8 *body = NULL;
    u32 len = 0;
    int st, page, got = 0, left = 0, total = -1;
    static Film batch[SHELF_PAGE];
    lock();
    strcpy(key, s_sh[sh].key);
    page = s_sh[sh].pages + 1;
    unlock();
    if (!find)
    {
        char lang[8];
        strncpy(lang, key, 3);
        lang[3] = 0;
        lq = lang_query(lang);   // ("spa#1": the language, then the series' category)
    }
    else words_query(key, words, sizeof(words));
    _snprintf(q, sizeof(q) - 1, "%s AND mediatype:movies AND format:(h.264 OR MPEG4) AND -title:(sex OR sexy OR erotic OR porn OR porno OR xxx OR nude "
              "OR desnudas) AND -subject:(sex OR erotic OR porn OR adult OR nudity OR sexploitation OR erotica)%s%s%s%s%s%s",
              series ? s_catQuery[find ? SC_ALL : (strchr(key, '#') ? atoi(strchr(key, '#') + 1) % SC_COUNT : SC_ALL)] : "collection:(feature_films)",
              lq ? " AND language:(" : "", lq ? lq : "", lq ? ")" : "", find ? " AND title:(" : "", find ? words : "", find ? ")" : "");
    q[sizeof(q) - 1] = 0;
    url_enc(q, qe, sizeof(qe));
    _snprintf(path, sizeof(path) - 1, "/advancedsearch.php?q=%s&fl%%5B%%5D=identifier&fl%%5B%%5D=title&fl%%5B%%5D=year&fl%%5B%%5D=description"
              "&fl%%5B%%5D=subject&fl%%5B%%5D=creator&rows=%d&page=%d&sort%%5B%%5D=downloads+desc&output=json", qe, SHELF_PAGE, page);
    path[sizeof(path) - 1] = 0;
    st = NetStart(0) ? NetGet("archive.org", path, 1, &body, &len, 6 * 1024 * 1024, NULL, 0) : 0;
    if (st == 200 && body)
    {
        const char *e = (const char *)body + len, *p = strstr((const char *)body, "\"docs\":["), *nf = strstr((const char *)body, "\"numFound\":");
        static char folded[16384], rec[16384];
        if (nf) total = atoi(nf + 11);
        if (p) p += 8;
        while (p && p < e && got < SHELF_PAGE)
        {
            const char *end;
            int k;
            while (p < e && *p != '{' && *p != ']') p++;
            if (p >= e || *p == ']') break;
            if (!(end = json_end(p, e))) break;
            // the whole record folded: the title, the description, the subjects, the people
            k = (int)(end - p) < (int)sizeof(rec) - 1 ? (int)(end - p) : (int)sizeof(rec) - 1;
            memcpy(rec, p, k);
            rec[k] = 0;
            fold(rec, folded, sizeof(folded));
            if (adult(folded)) left++;
            else
            {
                Film *f = &batch[got];
                char year[16];
                memset(f, 0, sizeof(*f));
                json_str(p, end, "identifier", f->id, sizeof(f->id));
                json_str(p, end, "title", f->title, sizeof(f->title));
                json_str(p, end, "year", year, sizeof(year));
                f->year = atoi(year);
                f->series = series;
                f->episode = -1;
                if (f->id[0] && f->title[0]) got++;
            }
            p = end;
        }
    }
    free(body);
    H64_INFO("[films] shelf %d \"%s\" page %d: %d (%d left out, %d in all), HTTP %d", sh, key, page, got, left, total, st);
    lock();
    if (!strcmp(key, s_sh[sh].key))
    {
        Shelf *h = &s_sh[sh];
        if (!h->items) h->items = (Film *)malloc(SHELF_MAX * sizeof(Film));
        if (h->items && st == 200)
        {
            const int room = SHELF_MAX - h->n, k = got < room ? got : room;
            memcpy(h->items + h->n, batch, k * sizeof(Film));
            h->n += k;
            h->pages = page;
            if (total >= 0) h->total = total;
            if (!got && !left) h->total = h->n;   // (nothing more)
        }
        h->state = st == 200 ? FILMS_DONE : h->n ? FILMS_DONE : FILMS_FAILED;
    }
    unlock();
    InterlockedExchange(&s_sh[sh].busy, 0);
    return 0;
}

static void shelf_fetch(int sh)
{
    HANDLE t;
    s_sh[sh].busy = 1;
    t = CreateThread(NULL, 256 * 1024, shelf_thread, (LPVOID)(INT_PTR)sh, CREATE_SUSPENDED, NULL);
    if (!t) { s_sh[sh].busy = 0; s_sh[sh].state = FILMS_FAILED; return; }
    XSetThreadProcessor(t, 4);
    ResumeThread(t);
    CloseHandle(t);
}

void ShelfAsk(int sh, const char *query)
{
    const char *key = query ? query : shelf_key(sh);
    if (sh < 0 || sh >= SH_COUNT) return;
    lock();
    if (!strcmp(key, s_sh[sh].key) && s_sh[sh].state != FILMS_FAILED && s_sh[sh].state != FILMS_IDLE) { unlock(); return; }
    if (s_sh[sh].busy) { unlock(); return; }   // (asked again once this one is over)
    strncpy(s_sh[sh].key, key, sizeof(s_sh[sh].key) - 1);
    s_sh[sh].key[sizeof(s_sh[sh].key) - 1] = 0;
    s_sh[sh].n = s_sh[sh].pages = 0;
    s_sh[sh].total = -1;
    s_sh[sh].state = FILMS_LOADING;
    shelf_fetch(sh);
    unlock();
}

void ShelfMore(int sh)
{
    lock();
    if (!s_sh[sh].busy && s_sh[sh].state == FILMS_DONE && s_sh[sh].n < s_sh[sh].total && s_sh[sh].n < SHELF_MAX) shelf_fetch(sh);
    unlock();
}

int ShelfState(int sh)
{
    // (the content's language changed: its shelves asked again)
    if (sh < SH_FIND_FILMS && !s_sh[sh].busy && s_sh[sh].state != FILMS_IDLE && strcmp(shelf_key(sh), s_sh[sh].key)) ShelfAsk(sh, NULL);
    return s_sh[sh].state;
}

int ShelfCount(int sh, int *total)
{
    if (total) *total = s_sh[sh].total;
    return s_sh[sh].n;
}

int ShelfGet(int sh, int from, Film *out, int max)
{
    int n;
    lock();
    n = s_sh[sh].n - from;
    if (n > max) n = max;
    if (n > 0) memcpy(out, s_sh[sh].items + from, n * sizeof(Film));
    unlock();
    return n > 0 ? n : 0;
}

// ---- opening one: its MP4 ----
// An item's file that can be played: an MP4 ("h.264" - the Internet Archive's own H.264 copy, ".ia.mp4" - or "MPEG4", the
// one uploaded: H.264 most times); 2 the first kind, 1 the second, 0 neither.
static int mp4_kind(const char *name, const char *format)
{
    const size_t n = strlen(name);
    if (n < 5 || _stricmp(name + n - 4, ".mp4")) return 0;
    return !strncmp(format, "h.264", 5) ? 2 : !strcmp(format, "MPEG4") ? 1 : 0;
}

// Too big a picture for the console to decode in time (OpenH264 on one thread: ~45 ms at 854 x 480).
#if LL_FFMPEG
#define FILM_MAX_PIXELS (1920 * 1088)   // (FFmpeg with x360hw: 1080p in time)
#else
#define FILM_MAX_PIXELS (1024 * 600)
#endif

static DWORD WINAPI resolve_thread(LPVOID)
{
    char path[256], idEnc[200], best[256], url[1024], nameEnc[600];
    Film f;
    long long ms, bestSize = 0, bestPx = 0;
    int bestKind = 0, bestH = 0;
    u8 *body = NULL;
    u32 len = 0;
    int st;
    lock();
    f = s_want;
    ms = s_wantMs;
    unlock();
    best[0] = 0;
    url_enc(f.id, idEnc, sizeof(idEnc));
    _snprintf(path, sizeof(path) - 1, "/metadata/%s/files", idEnc);
    path[sizeof(path) - 1] = 0;
    st = NetStart(0) ? NetGet("archive.org", path, 1, &body, &len, 4 * 1024 * 1024, NULL, 0) : 0;
    if (st == 200 && body)
    {
        // the H.264 MP4s: the smallest one (the lightest to play)
        const char *e = (const char *)body + len, *p = strchr((const char *)body, '[');
        while (p && p < e)
        {
            const char *end;
            char name[256], format[48], size[24], wd[16], ht[16];
            int kind;
            while (p < e && *p != '{') p++;
            if (p >= e || !(end = json_end(p, e))) break;
            json_str(p, end, "name", name, sizeof(name));
            json_str(p, end, "format", format, sizeof(format));
            json_str(p, end, "size", size, sizeof(size));
            json_str(p, end, "width", wd, sizeof(wd));
            json_str(p, end, "height", ht, sizeof(ht));
            if ((kind = mp4_kind(name, format)) != 0 && strlen(name) < sizeof(best))
            {
                // the lightest picture, then the Internet Archive's own copy, then the smallest file
                const long long sz = _atoi64(size), px = (long long)atoi(wd) * atoi(ht);
                if (!best[0] || (px && px < bestPx) || (px == bestPx && (kind > bestKind || (kind == bestKind && sz && sz < bestSize))))
                {
                    strcpy(best, name);
                    bestSize = sz;
                    bestPx = px;
                    bestKind = kind;
                    bestH = atoi(ht);
                }
            }
            p = end;
        }
    }
    free(body);
    if (best[0] && bestPx > FILM_MAX_PIXELS)
    {
        H64_INFO("[films] %s: only %s (%dp), too big", f.id, best, bestH);
        lock();
        strcpy(s_why, "Solo est\xC3\xA1 en alta definici\xC3\xB3n: la consola todav\xC3\xAD" "a no puede reproducirla");
        unlock();
    }
    else if (best[0])
    {
        url_enc(best, nameEnc, sizeof(nameEnc));
        _snprintf(url, sizeof(url) - 1, "https://archive.org/download/%s/%s", idEnc, nameEnc);
        url[sizeof(url) - 1] = 0;
        H64_INFO("[films] %s: %s (%lld MB), from %lld s", f.id, best, bestSize >> 20, ms / 1000);
        lock();
        if (!strcmp(f.id, s_want.id)) { TvPlayAt(url, ms); strcpy(s_url, url); s_why[0] = 0; }
        unlock();
    }
    else
    {
        H64_INFO("[films] %s: no H.264 MP4 (HTTP %d)", f.id, st);
        lock();
        strcpy(s_why, st == 200 ? "Esta pel\xC3\xAD" "cula no tiene un v\xC3\xAD" "deo que LAIKA Launch pueda leer" : "Internet Archive no responde");
        unlock();
    }
    InterlockedExchange(&s_resolving, 0);
    return 0;
}

void FilmPlay(const Film *f, long long fromMs)
{
    HANDLE t;
    TvStop();
    lock();
    s_url[0] = 0;
    s_want = *f;
    s_wantMs = fromMs;
    s_why[0] = 0;
    unlock();
    InterlockedExchange(&s_resolving, 1);
    t = CreateThread(NULL, 256 * 1024, resolve_thread, NULL, CREATE_SUSPENDED, NULL);
    if (!t) { s_resolving = 0; strcpy(s_why, "No hay memoria"); return; }
    XSetThreadProcessor(t, 4);
    ResumeThread(t);
    CloseHandle(t);
}

int FilmResolving(void) { return s_resolving != 0; }

int FilmIsFile(const Film *f) { return strstr(f->id, ":\\") != NULL; }

void FilmPlayFile(const char *path, long long fromMs)
{
    TvStop();
    lock();
    strncpy(s_url, path, sizeof(s_url) - 1);
    s_url[sizeof(s_url) - 1] = 0;
    s_why[0] = 0;
    unlock();
    H64_INFO("[films] file %s, from %lld s", path, fromMs / 1000);
    TvPlayAt(path, fromMs);
}

void FilmSeek(long long ms)
{
    char url[1024];
    lock();
    strcpy(url, s_url);
    unlock();
    if (url[0] && !s_resolving) TvPlayAt(url, ms);
}
const char *FilmWhy(void) { return s_why; }


// ---- a series: its seasons and episodes ----
static Episode *s_eps;
static int s_epN, s_seasonN;
static char s_seasons[SERIES_SEASONS][48];
static char s_seriesId[96], s_seriesDesc[400];
static volatile LONG s_seriesState, s_seriesGen;

// Names compared with their numbers as numbers ("Ep 2" before "Ep 10").
static int natural_cmp(const char *a, const char *b)
{
    while (*a && *b)
    {
        if (*a >= '0' && *a <= '9' && *b >= '0' && *b <= '9')
        {
            unsigned long x = strtoul(a, (char **)&a, 10), y = strtoul(b, (char **)&b, 10);
            if (x != y) return x < y ? -1 : 1;
            continue;
        }
        {
            const int ca = *a >= 'A' && *a <= 'Z' ? *a + 32 : *a, cb = *b >= 'A' && *b <= 'Z' ? *b + 32 : *b;
            if (ca != cb) return ca - cb;
        }
        a++;
        b++;
    }
    return *a ? 1 : *b ? -1 : 0;
}

static int ep_cmp(const void *x, const void *y)
{
    const Episode *a = (const Episode *)x, *b = (const Episode *)y;
    if (a->season != b->season) return a->season - b->season;   // (the season's order number for now)
    return natural_cmp(a->file, b->file);
}

// The season an episode's file says: "S02E05" / "2x05" / "Season 2" / "Temporada 2" (0 when it says none).
static int season_of(const char *s)
{
    const char *p;
    for (p = s; *p; p++)
    {
        if ((*p == 'S' || *p == 's') && p[1] >= '0' && p[1] <= '9')
        {
            const char *q = p + 1;
            int n = (int)strtol(q, (char **)&q, 10);
            if ((*q == 'E' || *q == 'e') && q[1] >= '0' && q[1] <= '9' && (p == s || !((p[-1] | 32) >= 'a' && (p[-1] | 32) <= 'z'))) return n;
        }
        if (*p >= '0' && *p <= '9' && (p == s || p[-1] < '0' || p[-1] > '9'))
        {
            const char *q = p;
            int n = (int)strtol(q, (char **)&q, 10);
            if ((*q == 'x' || *q == 'X') && q[1] >= '0' && q[1] <= '9' && n < 50) return n;
        }
        if (!_strnicmp(p, "season ", 7) || !_strnicmp(p, "temporada ", 10))
            return atoi(p + (p[0] == 's' || p[0] == 'S' ? 7 : 10));
    }
    return 0;
}

// An episode's name from its file: the folder, ".ia", the extension and the series' name in front left out; dots and
// underscores as spaces.
static void ep_name(const char *file, const char *series, char *out, int size)
{
    const char *base = strrchr(file, '/');
    char t[200];
    int n, k, o = 0;
    base = base ? base + 1 : file;
    strncpy(t, base, sizeof(t) - 1);
    t[sizeof(t) - 1] = 0;
    n = (int)strlen(t);
    if (n > 4 && !_stricmp(t + n - 4, ".mp4")) t[n -= 4] = 0;
    if (n > 3 && !_stricmp(t + n - 3, ".ia")) t[n -= 3] = 0;
    for (k = 0; k < n; k++) if (t[k] == '_' || t[k] == '.') t[k] = ' ';
    k = (int)strlen(series);
    if (k > 3 && !_strnicmp(t, series, k))
    {
        const char *r = t + k;
        while (*r == ' ' || *r == '-' || *r == ':') r++;
        if (*r) memmove(t, r, strlen(r) + 1);
    }
    for (k = 0; t[k] && o < size - 1; k++) if (!(t[k] == ' ' && (o == 0 || out[o - 1] == ' '))) out[o++] = t[k];
    while (o && out[o - 1] == ' ') o--;
    out[o] = 0;
}

static int secs_of(const char *s)
{
    // "1534.12" or "25:34" / "1:02:03"
    int v = 0;
    if (!strchr(s, ':')) return (int)atof(s);
    while (*s)
    {
        v = v * 60 + atoi(s);
        s = strchr(s, ':');
        if (!s) break;
        s++;
    }
    return v;
}

static DWORD WINAPI series_thread(LPVOID param)
{
    const LONG gen = (LONG)(INT_PTR)param;
    char id[96], title[120], path[256], idEnc[200];
    u8 *body = NULL;
    u32 len = 0;
    int st, n = 0, k;
    static Episode eps[SERIES_EPISODES];
    static long long sizes[SERIES_EPISODES];
    static char seasons[SERIES_SEASONS][48], folders[SERIES_SEASONS][120], desc[400];
    int seasonNum[SERIES_SEASONS], seasonN = 0;
    lock();
    strcpy(id, s_want.id);
    strcpy(title, s_want.title);
    unlock();
    desc[0] = 0;
    url_enc(id, idEnc, sizeof(idEnc));
    _snprintf(path, sizeof(path) - 1, "/metadata/%s", idEnc);
    path[sizeof(path) - 1] = 0;
    st = NetStart(0) ? NetGet("archive.org", path, 1, &body, &len, 12 * 1024 * 1024, NULL, 0) : 0;
    if (st == 200 && body)
    {
        const char *e = (const char *)body + len, *files = strstr((const char *)body, "\"files\":["), *meta = strstr((const char *)body, "\"metadata\":{");
        if (meta)
        {
            const char *me = json_end(meta + 11, e);
            if (me) json_str(meta, me, "description", desc, sizeof(desc));
            {
                // the description without its HTML
                int i, o = 0, tag = 0;
                for (i = 0; desc[i]; i++)
                {
                    if (desc[i] == '<') { tag = 1; continue; }
                    if (tag) { if (desc[i] == '>') { tag = 0; desc[o++] = ' '; } continue; }
                    desc[o++] = desc[i];
                }
                desc[o] = 0;
            }
        }
        if (files)
        {
            const char *p = files + 9, *fe = json_end(files + 8, e);
            while (p && fe && p < fe && n < SERIES_EPISODES)
            {
                const char *end, *r;
                char name[256], format[48], size[24], length[24], folder[120], key[200], wd[16], ht[16];
                int kind;
                while (p < fe && *p != '{') p++;
                if (p >= fe || !(end = json_end(p, fe))) break;
                r = p;
                p = end;
                json_str(r, end, "name", name, sizeof(name));
                json_str(r, end, "format", format, sizeof(format));
                if (!(kind = mp4_kind(name, format)) || strlen(name) >= sizeof(eps[0].file)) continue;
                json_str(r, end, "size", size, sizeof(size));
                json_str(r, end, "length", length, sizeof(length));
                json_str(r, end, "width", wd, sizeof(wd));
                json_str(r, end, "height", ht, sizeof(ht));
                // one per episode: "x.ia.mp4" and "x.mp4" the same one (the Internet Archive's H.264 copy kept)
                strcpy(key, name);
                {
                    const int kl = (int)strlen(key);
                    key[kl - 4] = 0;
                    if (kl > 7 && !_stricmp(key + kl - 7, ".ia")) key[kl - 7] = 0;
                }
                for (k = 0; k < n; k++)
                {
                    char other[200];
                    int ol;
                    strcpy(other, eps[k].file);
                    ol = (int)strlen(other);
                    other[ol - 4] = 0;
                    if (ol > 7 && !_stricmp(other + ol - 7, ".ia")) other[ol - 7] = 0;
                    if (!strcmp(other, key)) break;
                }
                if (k < n)
                {
                    if (kind == 2) { strcpy(eps[k].file, name); sizes[k] = _atoi64(size); }
                    if (!eps[k].secs) eps[k].secs = secs_of(length);
                    if (!eps[k].w) { eps[k].w = atoi(wd); eps[k].h = atoi(ht); }
                    continue;
                }
                memset(&eps[n], 0, sizeof(eps[n]));
                strcpy(eps[n].file, name);
                eps[n].w = atoi(wd);
                eps[n].h = atoi(ht);
                sizes[n] = _atoi64(size);
                eps[n].secs = secs_of(length);
                ep_name(name, title, eps[n].name, sizeof(eps[n].name));
                // its season: the folder it is in, else what its name says
                {
                    const char *slash = strrchr(name, '/');
                    int sn = 0, j;
                    folder[0] = 0;
                    if (slash && slash - name < (int)sizeof(folder)) { memcpy(folder, name, slash - name); folder[slash - name] = 0; }
                    sn = season_of(folder[0] ? folder : name);
                    if (!folder[0] && sn) _snprintf(folder, sizeof(folder) - 1, "#%d", sn);
                    for (j = 0; j < seasonN; j++) if (!strcmp(folders[j], folder)) break;
                    if (j == seasonN && seasonN < SERIES_SEASONS)
                    {
                        strcpy(folders[seasonN], folder);
                        seasonNum[seasonN] = sn ? sn : folder[0] ? 1000 + seasonN : 0;
                        seasonN++;
                    }
                    eps[n].season = j < SERIES_SEASONS ? j : SERIES_SEASONS - 1;
                }
                n++;
            }
        }
    }
    free(body);
    {
        // the seasons in their order (by number, else as found), their names; the episodes by season, then by name
        int order[SERIES_SEASONS], j, i;
        for (j = 0; j < seasonN; j++) order[j] = j;
        for (j = 1; j < seasonN; j++)
            for (i = j; i > 0 && seasonNum[order[i - 1]] > seasonNum[order[i]]; i--) { const int t = order[i]; order[i] = order[i - 1]; order[i - 1] = t; }
        for (j = 0; j < seasonN; j++)
        {
            const int o = order[j];
            if (seasonNum[o] > 0 && seasonNum[o] < 1000) _snprintf(seasons[j], 47, "Temporada %d", seasonNum[o]);
            else if (folders[o][0]) { strncpy(seasons[j], folders[o], 47); }
            else strcpy(seasons[j], seasonN > 1 ? "Otros" : "Episodios");
            seasons[j][47] = 0;
        }
        for (i = 0; i < n; i++)
            for (j = 0; j < seasonN; j++) if (order[j] == eps[i].season) { eps[i].season = j; break; }
        qsort(eps, n, sizeof(Episode), ep_cmp);
    }
    H64_INFO("[films] series %s: %d episodes in %d seasons, HTTP %d", id, n, seasonN, st);
    lock();
    if (gen == s_seriesGen)
    {
        if (!s_eps) s_eps = (Episode *)malloc(SERIES_EPISODES * sizeof(Episode));
        if (s_eps) memcpy(s_eps, eps, n * sizeof(Episode));
        s_epN = s_eps ? n : 0;
        s_seasonN = seasonN;
        memcpy(s_seasons, seasons, sizeof(seasons));
        strcpy(s_seriesDesc, desc);
        s_seriesState = n ? FILMS_DONE : FILMS_FAILED;
    }
    unlock();
    return 0;
}

void SeriesOpen(const Film *s)
{
    HANDLE t;
    LONG gen;
    lock();
    if (!strcmp(s_seriesId, s->id) && s_seriesState == FILMS_DONE) { unlock(); return; }
    strcpy(s_seriesId, s->id);
    s_want = *s;
    s_epN = s_seasonN = 0;
    s_seriesDesc[0] = 0;
    s_seriesState = FILMS_LOADING;
    gen = ++s_seriesGen;
    unlock();
    t = CreateThread(NULL, 256 * 1024, series_thread, (LPVOID)(INT_PTR)gen, CREATE_SUSPENDED, NULL);
    if (!t) { s_seriesState = FILMS_FAILED; return; }
    XSetThreadProcessor(t, 4);
    ResumeThread(t);
    CloseHandle(t);
}

int SeriesState(void) { return s_seriesState; }

int SeriesSeasons(char (*names)[48], int max)
{
    const int n = s_seasonN < max ? s_seasonN : max;
    memcpy(names, s_seasons, n * 48);
    return n;
}

const Episode *SeriesEpisodes(int *n)
{
    *n = s_seriesState == FILMS_DONE ? s_epN : 0;
    return s_eps;
}

void SeriesInfo(char *description, int size)
{
    lock();
    strncpy(description, s_seriesDesc, size - 1);
    description[size - 1] = 0;
    unlock();
}

void EpisodePlay(const Film *s, int episode, long long fromMs)
{
    char idEnc[200], nameEnc[600], url[1024];
    if (s_seriesState != FILMS_DONE || episode < 0 || episode >= s_epN || strcmp(s_seriesId, s->id)) return;
    if ((long long)s_eps[episode].w * s_eps[episode].h > FILM_MAX_PIXELS)
    {
        TvStop();
        lock();
        strcpy(s_why, "Solo est\xC3\xA1 en alta definici\xC3\xB3n: la consola todav\xC3\xAD" "a no puede reproducirla");
        unlock();
        return;
    }
    url_enc(s->id, idEnc, sizeof(idEnc));
    {
        // the file's path: each part encoded, its slashes kept
        const char *f = s_eps[episode].file;
        int o = 0;
        while (*f && o < (int)sizeof(nameEnc) - 200)
        {
            char part[200], enc[600];
            int k = 0;
            while (*f && *f != '/' && k < (int)sizeof(part) - 1) part[k++] = *f++;
            part[k] = 0;
            url_enc(part, enc, sizeof(enc));
            o += _snprintf(nameEnc + o, sizeof(nameEnc) - o - 1, "%s%s", enc, *f == '/' ? "/" : "");
            if (*f == '/') f++;
        }
        nameEnc[o] = 0;
    }
    _snprintf(url, sizeof(url) - 1, "https://archive.org/download/%s/%s", idEnc, nameEnc);
    url[sizeof(url) - 1] = 0;
    H64_INFO("[films] episode %d of %s, from %lld s", episode, s->id, fromMs / 1000);
    TvStop();
    lock();
    strcpy(s_url, url);
    s_why[0] = 0;
    unlock();
    TvPlayAt(url, fromMs);
}

// ---- the episodes seen: data\series.txt, "series id<TAB>episode<TAB>pos ms<TAB>length ms" ----
#define SEEN_MAX 800
struct Seen { char id[96]; int ep; long long pos, dur; };
static Seen *s_seen;
static int s_seenN = -1;

static void seen_load(void)
{
    char line[256];
    FILE *fp;
    s_seenN = 0;
    if (!s_seen) s_seen = (Seen *)malloc(SEEN_MAX * sizeof(Seen));
    if (!s_seen || !(fp = fopen("game:\\data\\series.txt", "r"))) return;
    while (s_seenN < SEEN_MAX && fgets(line, sizeof(line), fp))
    {
        Seen *x = &s_seen[s_seenN];
        char *t = strchr(line, '\t');
        if (!t || t - line >= (int)sizeof(x->id)) continue;
        memcpy(x->id, line, t - line);
        x->id[t - line] = 0;
        if (sscanf(t + 1, "%d\t%I64d\t%I64d", &x->ep, &x->pos, &x->dur) == 3) s_seenN++;
    }
    fclose(fp);
}

long long EpisodeSeen(const char *seriesId, int episode, long long *durMs)
{
    int i;
    long long pos = 0;
    lock();
    if (s_seenN < 0) seen_load();
    if (durMs) *durMs = 0;
    for (i = 0; i < s_seenN; i++)
        if (s_seen[i].ep == episode && !strcmp(s_seen[i].id, seriesId)) { pos = s_seen[i].pos; if (durMs) *durMs = s_seen[i].dur; break; }
    unlock();
    return pos;
}

void EpisodeProgress(const char *seriesId, int episode, long long posMs, long long durMs)
{
    int i;
    FILE *fp;
    lock();
    if (s_seenN < 0) seen_load();
    if (!s_seen) { unlock(); return; }
    for (i = 0; i < s_seenN; i++) if (s_seen[i].ep == episode && !strcmp(s_seen[i].id, seriesId)) break;
    if (i == s_seenN)
    {
        if (s_seenN == SEEN_MAX) { memmove(s_seen, s_seen + 1, (SEEN_MAX - 1) * sizeof(Seen)); i = SEEN_MAX - 1; }
        else s_seenN++;
        strncpy(s_seen[i].id, seriesId, sizeof(s_seen[i].id) - 1);
        s_seen[i].id[sizeof(s_seen[i].id) - 1] = 0;
        s_seen[i].ep = episode;
    }
    s_seen[i].pos = posMs;
    s_seen[i].dur = durMs;
    if ((fp = fopen("game:\\data\\series.txt", "w")) != NULL)
    {
        for (i = 0; i < s_seenN; i++) fprintf(fp, "%s\t%d\t%I64d\t%I64d\n", s_seen[i].id, s_seen[i].ep, s_seen[i].pos, s_seen[i].dur);
        fclose(fp);
    }
    unlock();
}

// ---- where they were left: data\films.txt, "id<TAB>pos ms<TAB>length ms<TAB>year<TAB>title[<TAB>series<TAB>episode<TAB>sub]",
// the last first ----
#define FILMS_KEPT 30
static Film s_started[FILMS_KEPT];
static int s_startedN = -1;

static void started_load(void)
{
    char line[600];
    FILE *fp;
    s_startedN = 0;
    if (!(fp = fopen("game:\\data\\films.txt", "r"))) return;
    while (s_startedN < FILMS_KEPT && fgets(line, sizeof(line), fp))
    {
        Film *f = &s_started[s_startedN];
        char *t[8], *p = line;
        int k;
        line[strcspn(line, "\r\n")] = 0;
        for (k = 0; k < 8; k++) { t[k] = p; p = strchr(p, '\t'); if (!p) { k++; break; } *p++ = 0; }
        if (k < 5) continue;
        memset(f, 0, sizeof(*f));
        strncpy(f->id, t[0], sizeof(f->id) - 1);
        f->posMs = _atoi64(t[1]);
        f->durMs = _atoi64(t[2]);
        f->year = atoi(t[3]);
        strncpy(f->title, t[4], sizeof(f->title) - 1);
        f->episode = -1;
        if (k >= 8)
        {
            f->series = atoi(t[5]);
            f->episode = atoi(t[6]);
            strncpy(f->sub, t[7], sizeof(f->sub) - 1);
        }
        s_startedN++;
    }
    fclose(fp);
}

static void started_save(void)
{
    FILE *fp = fopen("game:\\data\\films.txt", "w");
    int i;
    if (!fp) return;
    for (i = 0; i < s_startedN; i++)
        fprintf(fp, "%s\t%I64d\t%I64d\t%d\t%s\t%d\t%d\t%s\n", s_started[i].id, s_started[i].posMs, s_started[i].durMs, s_started[i].year,
                s_started[i].title, s_started[i].series, s_started[i].episode, s_started[i].sub);
    fclose(fp);
}

void FilmProgress(const Film *f, long long posMs, long long durMs)
{
    int i, at = -1;
    lock();
    if (s_startedN < 0) started_load();
    for (i = 0; i < s_startedN; i++) if (!strcmp(s_started[i].id, f->id)) at = i;
    if (at >= 0) memmove(&s_started[1], &s_started[0], at * sizeof(Film));
    else
    {
        if (s_startedN < FILMS_KEPT) s_startedN++;
        memmove(&s_started[1], &s_started[0], (s_startedN - 1) * sizeof(Film));
    }
    s_started[0] = *f;
    s_started[0].posMs = posMs;
    s_started[0].durMs = durMs;
    if (durMs > 0 && posMs > durMs * 95 / 100 && !f->series && !FilmIsFile(f))   // (a video of the console's stays: "Mis archivos")
    {
        // a film nearly over: out of the list (a series stays: its next episode)
        memmove(&s_started[0], &s_started[1], (s_startedN - 1) * sizeof(Film));
        s_startedN--;
    }
    started_save();
    unlock();
}

int FilmsStarted(Film *out, int max)
{
    int n;
    lock();
    if (s_startedN < 0) started_load();
    n = s_startedN < max ? s_startedN : max;
    memcpy(out, s_started, n * sizeof(Film));
    unlock();
    return n;
}
