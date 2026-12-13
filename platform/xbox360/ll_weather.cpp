// LAIKA Launch - the weather (see ll_weather.h).
#include <xtl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../core/common/h64_log.h"
#include "ll_common.h"
#include "ll_lang.h"
#include "ll_icons.h"
#include "ll_weather.h"
#include "xb_net.h"

#define WEATHER_FILE "game:\\data\\weather.txt"
#define WEATHER_HOST "api.open-meteo.com"
#define GEO_HOST "geocoding-api.open-meteo.com"
#define REFRESH_MS (30 * 60 * 1000)

static CRITICAL_SECTION s_lock;
static HANDLE s_wake;
static WeatherCity s_city[WEATHER_MAX_CITIES];
static int s_cities;
static volatile LONG s_dirty;            // the cities changed: saved and asked again by the thread
static char s_query[96];                 // a search waiting for the thread ("": none)
static WeatherPlace s_found[WEATHER_MAX_RESULTS];
static int s_foundCount, s_searchState;

static unsigned long now_unix(void)
{
    FILETIME ft;
    ULARGE_INTEGER u;
    GetSystemTimeAsFileTime(&ft);
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    return (unsigned long)((u.QuadPart - 116444736000000000ULL) / 10000000ULL);
}

// ---- The file: a city a line, its fields between tabs ----
static void save_locked(void)
{
    FILE *f;
    int i, d;
    CreateDirectoryA("game:\\data", NULL);
    f = fopen(WEATHER_FILE, "w");
    if (!f) return;
    for (i = 0; i < s_cities; i++)
    {
        const WeatherCity *c = &s_city[i];
        fprintf(f, "%s\t%s\t%.4f\t%.4f\t%d\t%.1f\t%.1f\t%d\t%d\t%d\t%lu", c->name, c->region, c->lat, c->lon, c->ok, c->temp, c->wind, c->code,
                c->isDay, c->humidity, c->at);
        for (d = 0; d < WEATHER_DAYS; d++) fprintf(f, "\t%d,%.1f,%.1f", c->dayCode[d], c->dayMax[d], c->dayMin[d]);
        fputc('\n', f);
    }
    fclose(f);
}

static void load(void)
{
    char line[1024];
    FILE *f = fopen(WEATHER_FILE, "r");
    s_cities = 0;
    if (!f) return;
    while (s_cities < WEATHER_MAX_CITIES && fgets(line, sizeof(line), f))
    {
        char *fld[20], *p = line;
        int n = 0, d;
        WeatherCity *c = &s_city[s_cities];
        line[strcspn(line, "\r\n")] = 0;
        while (n < 20)
        {
            char *tab = strchr(p, '\t');
            fld[n++] = p;
            if (!tab) break;
            *tab = 0;
            p = tab + 1;
        }
        if (n < 4 || !fld[0][0]) continue;
        memset(c, 0, sizeof(*c));
        strncpy(c->name, fld[0], sizeof(c->name) - 1);
        strncpy(c->region, fld[1], sizeof(c->region) - 1);
        c->lat = (float)atof(fld[2]);
        c->lon = (float)atof(fld[3]);
        if (n >= 11)
        {
            c->ok = atoi(fld[4]);
            c->temp = (float)atof(fld[5]);
            c->wind = (float)atof(fld[6]);
            c->code = atoi(fld[7]);
            c->isDay = atoi(fld[8]);
            c->humidity = atoi(fld[9]);
            c->at = strtoul(fld[10], NULL, 10);
            for (d = 0; d < WEATHER_DAYS && 11 + d < n; d++)
            {
                c->dayCode[d] = atoi(fld[11 + d]);
                p = strchr(fld[11 + d], ',');
                if (p) { c->dayMax[d] = (float)atof(p + 1); p = strchr(p + 1, ','); }
                if (p) c->dayMin[d] = (float)atof(p + 1);
            }
        }
        s_cities++;
    }
    fclose(f);
}

// ---- A little JSON: a member's value anywhere after `from`, numbers of an array ----
static const char *find_key(const char *p, const char *key)
{
    char pat[48];
    _snprintf(pat, sizeof(pat) - 1, "\"%s\"", key);
    pat[sizeof(pat) - 1] = 0;
    p = p ? strstr(p, pat) : NULL;
    if (!p) return NULL;
    p += strlen(pat);
    while (*p == ' ' || *p == ':') p++;
    return p;
}

static float num_of(const char *obj, const char *key, float def)
{
    const char *p = find_key(obj, key);
    return p && *p != 'n' ? (float)atof(p) : def;
}

static int nums_of(const char *obj, const char *key, float *out, int max)
{
    const char *p = find_key(obj, key);
    int n = 0;
    if (!p || *p != '[') return 0;
    p++;
    while (*p && *p != ']' && n < max)
    {
        char *e;
        while (*p == ' ' || *p == ',') p++;
        if (*p == ']') break;
        out[n++] = (float)strtod(p, &e);
        if (e == p) { while (*p && *p != ',' && *p != ']') p++; }
        else p = e;
    }
    return n;
}

static void str_of(const char *obj, const char *end, const char *key, char *out, int size)
{
    const char *p = find_key(obj, key);
    int o = 0;
    out[0] = 0;
    if (!p || (end && p >= end) || *p != '"') return;
    for (p++; *p && *p != '"' && o < size - 1; p++)
    {
        if (*p == '\\' && p[1] == 'u' && p[2] && p[3] && p[4] && p[5])
        {
            char hex[5];
            unsigned c;
            memcpy(hex, p + 2, 4);
            hex[4] = 0;
            c = (unsigned)strtoul(hex, NULL, 16);
            p += 5;
            if (c < 0x80) out[o++] = (char)c;
            else if (c < 0x800 && o < size - 2) { out[o++] = (char)(0xC0 | (c >> 6)); out[o++] = (char)(0x80 | (c & 63)); }
            else if (o < size - 3) { out[o++] = (char)(0xE0 | (c >> 12)); out[o++] = (char)(0x80 | ((c >> 6) & 63)); out[o++] = (char)(0x80 | (c & 63)); }
            continue;
        }
        if (*p == '\\' && p[1]) p++;
        out[o++] = *p;
    }
    out[o] = 0;
}

// The words of a name for a URL.
static void url_put(char *dst, int size, const char *s)
{
    int o = (int)strlen(dst);
    for (; *s && o < size - 4; s++)
    {
        unsigned char c = (unsigned char)*s;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '.' || c == '_') dst[o++] = (char)c;
        else { _snprintf(dst + o, 4, "%%%02X", c); o += 3; }
    }
    dst[o] = 0;
}

// One city's weather now and its seven days (no lock held while asking).
static int fetch(WeatherCity *c)
{
    char path[400];
    u8 *body = NULL;
    u32 len = 0;
    int status, d;
    float codes[WEATHER_DAYS], mx[WEATHER_DAYS], mn[WEATHER_DAYS];
    const char *cur, *daily;
    _snprintf(path, sizeof(path) - 1, L("/v1/forecast?latitude=%.4f&longitude=%.4f&current=temperature_2m,relative_humidity_2m,weather_code,"
              "wind_speed_10m,is_day&daily=weather_code,temperature_2m_max,temperature_2m_min&timezone=auto&forecast_days=7"), c->lat, c->lon);
    path[sizeof(path) - 1] = 0;
    status = NetGet(WEATHER_HOST, path, 1, &body, &len, 64 * 1024, NULL, 0);
    if (status != 200 || !body) { H64_INFO("[weather] %s: HTTP %d", c->name, status); free(body); return 0; }
    cur = find_key((const char *)body, "current");
    daily = find_key((const char *)body, "daily");
    if (!cur || !daily) { free(body); return 0; }
    c->temp = num_of(cur, "temperature_2m", 0);
    c->humidity = (int)num_of(cur, "relative_humidity_2m", 0);
    c->code = (int)num_of(cur, "weather_code", 0);
    c->wind = num_of(cur, "wind_speed_10m", 0);
    c->isDay = (int)num_of(cur, "is_day", 1);
    memset(codes, 0, sizeof(codes));
    memset(mx, 0, sizeof(mx));
    memset(mn, 0, sizeof(mn));
    nums_of(daily, "weather_code", codes, WEATHER_DAYS);
    nums_of(daily, "temperature_2m_max", mx, WEATHER_DAYS);
    nums_of(daily, "temperature_2m_min", mn, WEATHER_DAYS);
    for (d = 0; d < WEATHER_DAYS; d++)
    {
        c->dayCode[d] = (int)codes[d];
        c->dayMax[d] = mx[d];
        c->dayMin[d] = mn[d];
    }
    c->ok = 1;
    c->at = now_unix();
    free(body);
    return 1;
}

static void search(const char *name)
{
    char path[300];
    u8 *body = NULL;
    u32 len = 0;
    int status, n = 0;
    WeatherPlace found[WEATHER_MAX_RESULTS];
    strcpy(path, "/v1/search?count=8&language=es&format=json&name=");
    url_put(path, sizeof(path), name);
    status = NetGet(GEO_HOST, path, 1, &body, &len, 64 * 1024, NULL, 0);
    if (status == 200 && body)
    {
        const char *p = find_key((const char *)body, "results");
        // each result: an object; its end is the next "id" (or the end)
        while (p && n < WEATHER_MAX_RESULTS)
        {
            const char *obj = find_key(p, "id"), *next;
            char country[48], admin[48];
            WeatherPlace *w = &found[n];
            if (!obj) break;
            next = strstr(obj, "\"id\"");
            memset(w, 0, sizeof(*w));
            str_of(obj, next, "name", w->name, sizeof(w->name));
            str_of(obj, next, "admin1", admin, sizeof(admin));
            str_of(obj, next, "country", country, sizeof(country));
            w->lat = num_of(obj, "latitude", 0);
            w->lon = num_of(obj, "longitude", 0);
            {
                const char *pop = find_key(obj, "population");
                w->population = pop && (!next || pop < next) ? atoi(pop) : 0;
            }
            if (admin[0] && country[0]) _snprintf(w->region, sizeof(w->region) - 1, "%s, %s", admin, country);
            else _snprintf(w->region, sizeof(w->region) - 1, "%s", country[0] ? country : admin);
            if (w->name[0]) n++;
            p = next;
        }
    }
    free(body);
    EnterCriticalSection(&s_lock);
    memcpy(s_found, found, sizeof(found));
    s_foundCount = n;
    s_searchState = status == 200 ? WSEARCH_DONE : WSEARCH_FAILED;
    LeaveCriticalSection(&s_lock);
}

static DWORD WINAPI weather_thread(LPVOID)
{
    static WeatherCity work[WEATHER_MAX_CITIES];
    DWORD lastAll = 0;
    for (;;)
    {
        char q[96];
        int n, i, all;
        EnterCriticalSection(&s_lock);
        strcpy(q, s_query);
        s_query[0] = 0;
        if (s_dirty) save_locked();
        all = s_dirty || !lastAll || GetTickCount() - lastAll >= REFRESH_MS;
        InterlockedExchange(&s_dirty, 0);
        n = s_cities;
        memcpy(work, s_city, sizeof(work));
        LeaveCriticalSection(&s_lock);
        if (q[0] && NetStart(0)) search(q);
        else if (q[0]) { EnterCriticalSection(&s_lock); s_searchState = WSEARCH_FAILED; LeaveCriticalSection(&s_lock); }
        if (all && n && NetStart(0))
        {
            int got = 0;
            for (i = 0; i < n; i++)
                if (fetch(&work[i]))
                {
                    got++;
                    EnterCriticalSection(&s_lock);
                    // the same city still at that place (the list may have changed meanwhile)
                    if (i < s_cities && !strcmp(s_city[i].name, work[i].name) && s_city[i].lat == work[i].lat) s_city[i] = work[i];
                    LeaveCriticalSection(&s_lock);
                }
            if (got)
            {
                EnterCriticalSection(&s_lock);
                save_locked();
                LeaveCriticalSection(&s_lock);
            }
            lastAll = GetTickCount();
        }
        WaitForSingleObject(s_wake, n ? 60000 : INFINITE);
    }
}

void WeatherStart(void)
{
    HANDLE t;
    InitializeCriticalSection(&s_lock);
    load();
    s_wake = CreateEvent(NULL, FALSE, FALSE, NULL);
    t = CreateThread(NULL, 64 * 1024, weather_thread, NULL, CREATE_SUSPENDED, NULL);
    if (t)
    {
        XSetThreadProcessor(t, 4);
        ResumeThread(t);
        CloseHandle(t);
    }
}

int WeatherGet(WeatherCity *out)
{
    int n;
    EnterCriticalSection(&s_lock);
    n = s_cities;
    memcpy(out, s_city, sizeof(s_city));
    LeaveCriticalSection(&s_lock);
    return n;
}

// (lock held) The list changed: saved now, or by the thread with the new city's weather asked (ask).
static void changed(int ask)
{
    if (ask) InterlockedExchange(&s_dirty, 1);
    else save_locked();
    SetEvent(s_wake);
}

void WeatherMakeMain(int i)
{
    EnterCriticalSection(&s_lock);
    if (i > 0 && i < s_cities)
    {
        WeatherCity c = s_city[i];
        memmove(&s_city[1], &s_city[0], i * sizeof(WeatherCity));
        s_city[0] = c;
        changed(0);
    }
    LeaveCriticalSection(&s_lock);
}

void WeatherRemove(int i)
{
    EnterCriticalSection(&s_lock);
    if (i >= 0 && i < s_cities)
    {
        memmove(&s_city[i], &s_city[i + 1], (s_cities - i - 1) * sizeof(WeatherCity));
        s_cities--;
        changed(0);
    }
    LeaveCriticalSection(&s_lock);
}

int WeatherAdd(const WeatherPlace *p)
{
    int ok = 0;
    EnterCriticalSection(&s_lock);
    if (s_cities < WEATHER_MAX_CITIES)
    {
        WeatherCity *c = &s_city[s_cities++];
        memset(c, 0, sizeof(*c));
        strncpy(c->name, p->name, sizeof(c->name) - 1);
        strncpy(c->region, p->region, sizeof(c->region) - 1);
        c->lat = p->lat;
        c->lon = p->lon;
        changed(1);
        ok = 1;
    }
    LeaveCriticalSection(&s_lock);
    return ok;
}

void WeatherSearch(const char *name)
{
    EnterCriticalSection(&s_lock);
    strncpy(s_query, name, sizeof(s_query) - 1);
    s_query[sizeof(s_query) - 1] = 0;
    s_searchState = WSEARCH_BUSY;
    s_foundCount = 0;
    LeaveCriticalSection(&s_lock);
    SetEvent(s_wake);
}

int WeatherSearchGet(WeatherPlace *out, int *count)
{
    int st;
    EnterCriticalSection(&s_lock);
    st = s_searchState;
    *count = s_foundCount;
    memcpy(out, s_found, sizeof(s_found));
    LeaveCriticalSection(&s_lock);
    return st;
}

// ---- Words and pictures ----
const char *WeatherText(int code)
{
    if (code == 0) return "Despejado";
    if (code == 1) return "Casi despejado";
    if (code == 2) return "Parcialmente nublado";
    if (code == 3) return "Nublado";
    if (code == 45 || code == 48) return "Niebla";
    if (code >= 51 && code <= 57) return "Llovizna";
    if (code == 61 || code == 66) return "Lluvia ligera";
    if (code == 63) return "Lluvia";
    if (code == 65 || code == 67) return "Lluvia fuerte";
    if (code >= 71 && code <= 77) return "Nieve";
    if (code >= 80 && code <= 82) return "Chubascos";
    if (code == 85 || code == 86) return "Chubascos de nieve";
    if (code >= 95) return "Tormenta";
    return "";
}

#define W_SUN   D3DCOLOR_ARGB(255, 255, 200, 80)
#define W_CLOUD D3DCOLOR_ARGB(255, 196, 206, 224)
#define W_DARK  D3DCOLOR_ARGB(255, 150, 160, 186)
#define W_RAIN  D3DCOLOR_ARGB(255, 90, 170, 255)
#define W_MOON  D3DCOLOR_ARGB(255, 230, 225, 190)

static void sun(float cx, float cy, float r, float a)
{
    int k;
    for (k = 0; k < 8; k++)
    {
        const float an = k * 0.785398f, c = cosf(an), s = sinf(an);
        UiLine(cx + c * r * 1.35f, cy + s * r * 1.35f, cx + c * r * 1.75f, cy + s * r * 1.75f, r * 0.2f > 1.5f ? r * 0.2f : 1.5f, UiAlpha(W_SUN, a));
    }
    UiCircle(cx, cy, r, UiAlpha(W_SUN, a));
}

static void moon(float cx, float cy, float r, float a)
{
    UiCircle(cx, cy, r, UiAlpha(W_MOON, a));
    UiCircle(cx + r * 0.45f, cy - r * 0.3f, r * 0.85f, UiAlpha(D3DCOLOR_ARGB(255, 27, 31, 44), a));
}

static void cloud(float cx, float cy, float r, D3DCOLOR col, float a)
{
    col = UiAlpha(col, a);
    UiCircle(cx - r * 0.9f, cy + r * 0.4f, r * 0.6f, col);
    UiCircle(cx - r * 0.1f, cy - r * 0.05f, r * 0.82f, col);
    UiCircle(cx + r * 0.8f, cy + r * 0.3f, r * 0.68f, col);
    UiRoundRect(cx - r * 0.9f, cy + r * 0.3f, r * 1.7f, r * 0.7f, r * 0.35f, col, col);
}

void WeatherIcon(int code, int isDay, float cx, float cy, float r, float a)
{
    const int clear = code <= 1, part = code == 2, fog = code == 45 || code == 48;
    const int rain = (code >= 51 && code <= 67) || (code >= 80 && code <= 82), snow = (code >= 71 && code <= 77) || code == 85 || code == 86;
    const int storm = code >= 95;
    int k;
    if (clear)
    {
        if (isDay) sun(cx, cy, r * 0.55f, a);
        else moon(cx, cy, r * 0.6f, a);
        return;
    }
    if (part)
    {
        if (isDay) sun(cx + r * 0.35f, cy - r * 0.3f, r * 0.38f, a);
        else moon(cx + r * 0.35f, cy - r * 0.35f, r * 0.42f, a);
        cloud(cx - r * 0.1f, cy + r * 0.1f, r * 0.55f, W_CLOUD, a);
        return;
    }
    if (fog)
    {
        for (k = 0; k < 3; k++)
            UiRoundRect(cx - r * (0.8f - 0.15f * (k & 1)), cy - r * 0.45f + k * r * 0.42f, r * (1.6f - 0.3f * (k & 1)), r * 0.16f, r * 0.08f,
                        UiAlpha(W_CLOUD, a), UiAlpha(W_CLOUD, a));
        return;
    }
    cloud(cx, cy - ((rain || snow || storm) ? r * 0.25f : 0), r * 0.62f, rain || snow || storm ? W_DARK : W_CLOUD, a);
    if (rain)
        for (k = 0; k < 3; k++)
        {
            const float x = cx - r * 0.45f + k * r * 0.45f;
            UiLine(x, cy + r * 0.5f, x - r * 0.15f, cy + r * 0.85f, r * 0.11f > 1.5f ? r * 0.11f : 1.5f, UiAlpha(W_RAIN, a));
        }
    if (snow)
        for (k = 0; k < 3; k++) UiCircle(cx - r * 0.45f + k * r * 0.45f, cy + r * 0.7f, r * 0.1f > 1.5f ? r * 0.1f : 1.5f, UiAlpha(D3DCOLOR_ARGB(255, 255, 255, 255), a));
    if (storm)
    {
        const float t = r * 0.12f > 1.5f ? r * 0.12f : 1.5f;
        UiLine(cx + r * 0.1f, cy + r * 0.35f, cx - r * 0.12f, cy + r * 0.68f, t, UiAlpha(W_SUN, a));
        UiLine(cx - r * 0.12f, cy + r * 0.68f, cx + r * 0.12f, cy + r * 0.68f, t, UiAlpha(W_SUN, a));
        UiLine(cx + r * 0.12f, cy + r * 0.68f, cx - r * 0.08f, cy + r * 1.0f, t, UiAlpha(W_SUN, a));
    }
}

// A temperature with its degree sign (a small ring: the font has none) from x; returns the width.
static float temp_draw(int font, float size, float x, float cy, D3DCOLOR col, float celsius, int align)
{
    char t[16];
    // the ring about a quarter of the digits' height across, as a degree sign is (a fifth of the size as its radius
    // made it nearly half the digits' height next to the big temperatures)
    float w, ring = size * 0.11f, thick = size * 0.045f;
    if (ring < 2.0f) ring = 2.0f;
    if (thick < 1.2f) thick = 1.2f;
    if (thick > 3.0f) thick = 3.0f;
    _snprintf(t, sizeof(t) - 1, "%d", (int)floorf((g_settings.tempUnit ? celsius * 9 / 5 + 32 : celsius) + 0.5f));
    t[sizeof(t) - 1] = 0;
    w = UiTextWidth(font, size, t) + size * 0.06f + ring * 2;
    if (align == UI_CENTER) x -= w * 0.5f;
    else if (align == UI_RIGHT) x -= w;
    UiText(font, size, x, cy, col, t, UI_LEFT);
    UiRoundRing(x + w - ring * 2, cy - size * 0.36f, ring * 2, ring * 2, ring, thick, col);
    return w;
}

float WeatherTempDraw(int font, float size, float x, float cy, D3DCOLOR col, float celsius, int align) { return temp_draw(font, size, x, cy, col, celsius, align); }

// ---- The chip next to the clock: the main city, then the others in turn every 10 s ----
float WeatherChipDraw(float right, float cy)
{
    static WeatherCity c[WEATHER_MAX_CITIES];
    static DWORD at;
    static int n;
    int shown;
    float w, x, tw, nw;
    char fit[64];
    if (GetTickCount() - at > 1000 || !at) { at = GetTickCount(); n = WeatherGet(c); }
    if (!n) return 0;
    {
        int okCount = 0, k;
        for (k = 0; k < n; k++) okCount += c[k].ok;
        if (!okCount) return 0;
    }
    shown = (int)(GetTickCount() / 10000) % n;
    while (!c[shown].ok) shown = (shown + 1) % n;
    UiTextFit(UI_REGULAR, 14, 110, c[shown].name, fit, sizeof(fit));
    nw = UiTextWidth(UI_REGULAR, 14, fit);
    tw = UiTextWidth(UI_BOLD, 18, "00") + 8;
    w = 14 + 26 + 6 + tw + 8 + nw + 16;
    x = right - w;
    UiPanel(x, cy - 20, w, 40, 20);
    WeatherIcon(c[shown].code, c[shown].isDay, x + 28, cy, 15, 1.0f);
    tw = temp_draw(UI_BOLD, 18, x + 46, cy, COL_TEXT, c[shown].temp, UI_LEFT);
    UiText(UI_REGULAR, 14, x + 46 + tw + 8, cy, COL_DIM, fit, UI_LEFT);
    return w;
}

// ---- START > Clima ----
static WeatherCity s_view[WEATHER_MAX_CITIES];
static int s_viewN, s_sel, s_mode;      // s_mode: 0 the cities, 1 the keyboard open, 2 the search's answers
static float s_scroll;
static int s_resSel;
static WCHAR s_kbW[64];
static XOVERLAPPED s_kbOv;
static char s_asked[96];

static void keyboard(void)
{
    memset(&s_kbOv, 0, sizeof(s_kbOv));
    s_kbW[0] = 0;
    if (XShowKeyboardUI(0, VKBD_DEFAULT, L"", L"A\x00F1" L"adir ciudad", L"El nombre de la ciudad", s_kbW, 64, &s_kbOv) == ERROR_IO_PENDING) s_mode = 1;
}

void WeatherScreenOpen(void)
{
    s_viewN = WeatherGet(s_view);
    s_mode = 0;
    if (s_sel >= s_viewN) s_sel = 0;
    if (!s_viewN) keyboard();
}

int WeatherScreenInput(WORD b)
{
    s_viewN = WeatherGet(s_view);
    if (s_mode == 1)
    {
        if (!XHasOverlappedIoCompleted(&s_kbOv)) return 0;
        s_mode = 0;
        if (XGetOverlappedExtendedError(&s_kbOv) == ERROR_SUCCESS && s_kbW[0])
        {
            WideCharToMultiByte(CP_UTF8, 0, s_kbW, -1, s_asked, sizeof(s_asked), NULL, NULL);
            WeatherSearch(s_asked);
            s_mode = 2;
            s_resSel = 0;
        }
        return 0;
    }
    if (s_mode == 2)
    {
        WeatherPlace res[WEATHER_MAX_RESULTS];
        int n, st = WeatherSearchGet(res, &n);
        if (b & XINPUT_GAMEPAD_B) { s_mode = 0; return 0; }
        if (b & XINPUT_GAMEPAD_X) { keyboard(); return 0; }
        if (st != WSEARCH_DONE || !n) return 0;
        if (b & XINPUT_GAMEPAD_DPAD_DOWN) { if (s_resSel + 1 < n) s_resSel++; }
        if (b & XINPUT_GAMEPAD_DPAD_UP) { if (s_resSel > 0) s_resSel--; }
        if (b & XINPUT_GAMEPAD_A)
        {
            if (WeatherAdd(&res[s_resSel]))
            {
                Toast("Ciudad a\xC3\xB1" "adida: buscando su clima");
                s_viewN = WeatherGet(s_view);
                s_sel = s_viewN - 1;
            }
            s_mode = 0;
        }
        return 0;
    }
    if (b & XINPUT_GAMEPAD_B) return 1;
    if (b & XINPUT_GAMEPAD_X)
    {
        if (s_viewN >= WEATHER_MAX_CITIES) Toast("Ya hay 6 ciudades: quita una con Y");
        else keyboard();
    }
    if (!s_viewN) return 0;
    if (b & XINPUT_GAMEPAD_DPAD_RIGHT) { if (s_sel + 1 < s_viewN) s_sel++; }
    if (b & XINPUT_GAMEPAD_DPAD_LEFT) { if (s_sel > 0) s_sel--; }
    if ((b & XINPUT_GAMEPAD_A) && s_sel > 0)
    {
        WeatherMakeMain(s_sel);
        s_sel = 0;
        Toast("Ciudad principal cambiada");
    }
    if (b & XINPUT_GAMEPAD_Y)
    {
        WeatherRemove(s_sel);
        s_viewN = WeatherGet(s_view);
        if (s_sel >= s_viewN && s_sel > 0) s_sel--;
        Toast("Ciudad quitada");
    }
    return 0;
}

static void draw_results(void)
{
    WeatherPlace res[WEATHER_MAX_RESULTS];
    int n, i, st = WeatherSearchGet(res, &n);
    char text[160], fit[160];
    UiText(UI_BOLD, 26, 48, 104, COL_TEXT, "Clima  " UI_CH_RCHEVRON "  A\xC3\xB1" "adir ciudad", UI_LEFT);
    UiPanel(48, 132, UI_WIDTH - 96, 50, 25);
    UiRoundRing(48, 132, UI_WIDTH - 96, 50, UiPanelRadius(25), 2, AccentColor(255));
    UiText(UI_BOLD, 20, 76, 157, COL_TEXT, s_asked, UI_LEFT);
    UiText(UI_REGULAR, 13, UI_WIDTH - 76, 157, COL_DIM, "X para escribir otra", UI_RIGHT);
    if (st == WSEARCH_BUSY) UiText(UI_REGULAR, 18, UI_WIDTH * 0.5f, 300, COL_DIM, "Buscando" UI_CH_ELLIPSIS, UI_CENTER);
    else if (st == WSEARCH_FAILED) UiText(UI_REGULAR, 18, UI_WIDTH * 0.5f, 300, COL_DIM, "No se pudo buscar (\xC2\xBFhay internet?)", UI_CENTER);
    else if (!n) UiText(UI_REGULAR, 18, UI_WIDTH * 0.5f, 300, COL_DIM, "No se encontr\xC3\xB3 ninguna ciudad con ese nombre", UI_CENTER);
    for (i = 0; i < n; i++)
    {
        const float y = 200 + i * 52.0f;
        const int sel = i == s_resSel;
        if (sel) DrawSelectRow(48, y, UI_WIDTH - 96, 46);
        UiTextFit(sel ? UI_BOLD : UI_REGULAR, 18, 210, res[i].name, fit, sizeof(fit));
        UiText(sel ? UI_BOLD : UI_REGULAR, 18, 76, y + 23, COL_TEXT, fit, UI_LEFT);
        UiTextFit(UI_REGULAR, 15, 640, res[i].region, fit, sizeof(fit));
        UiText(UI_REGULAR, 15, 300, y + 23, COL_DIM, fit, UI_LEFT);
        if (res[i].population >= 1000000) _snprintf(text, sizeof(text) - 1, L("%.1f M hab."), res[i].population / 1000000.0f);
        else if (res[i].population >= 1000) _snprintf(text, sizeof(text) - 1, L("%d mil hab."), res[i].population / 1000);
        else text[0] = 0;
        text[sizeof(text) - 1] = 0;
        UiText(UI_REGULAR, 13, UI_WIDTH - 76, y + 23, COL_DIM, text, UI_RIGHT);
    }
    DrawFooter(n ? "A:A\xC3\xB1" "adir|X:Escribir otra|B:Cancelar" : "X:Escribir otra|B:Cancelar", "Open-Meteo");
}

void WeatherScreenDraw(void)
{
    static const char *const days[] = { "Dom", "Lun", "Mar", "Mi\xC3\xA9", "Jue", "Vie", "S\xC3\xA1" "b" };
    char text[160], fit[160];
    int i, d;
    float target;
    SYSTEMTIME st;
    if (s_mode == 2) { draw_results(); return; }
    UiText(UI_BOLD, 26, 48, 104, COL_TEXT, "Clima", UI_LEFT);
    if (!s_viewN)
    {
        LLIconCol(UI_ICON_SUN, UI_WIDTH * 0.5f, 300, 0);
        UiText(UI_BOLD, 22, UI_WIDTH * 0.5f, 350, COL_TEXT, "Todav\xC3\xAD" "a no hay ciudades", UI_CENTER);
        UiText(UI_REGULAR, 16, UI_WIDTH * 0.5f, 384, COL_DIM, "X para a\xC3\xB1" "adir la tuya (hasta 6)", UI_CENTER);
        DrawFooter("X:A\xC3\xB1" "adir ciudad|B:Volver", "Open-Meteo");
        return;
    }
    {
        unsigned long newest = 0, now = now_unix();
        for (i = 0; i < s_viewN; i++) if (s_view[i].at > newest) newest = s_view[i].at;
        if (!newest) strcpy(text, "Open-Meteo  " UI_CH_MIDDOT "  pidiendo el clima" UI_CH_ELLIPSIS);
        else if (now - newest < 120) strcpy(text, "Open-Meteo  " UI_CH_MIDDOT "  actualizado ahora");
        else if (now - newest < 7200) _snprintf(text, sizeof(text) - 1, L("Open-Meteo  " UI_CH_MIDDOT "  actualizado hace %lu min"), (now - newest) / 60);
        else _snprintf(text, sizeof(text) - 1, L("Open-Meteo  " UI_CH_MIDDOT "  actualizado hace %lu h"), (now - newest) / 3600);
        text[sizeof(text) - 1] = 0;
        UiText(UI_REGULAR, 12, UI_WIDTH - 48, 104, COL_DIM, text, UI_RIGHT);
    }
    // the cards: four in view, scrolled to keep the chosen one in it
    target = (float)(s_sel > 3 ? s_sel - 3 : 0);
    s_scroll += (target - s_scroll) * 0.25f;
    UiClip(40, 120, UI_WIDTH - 80, 324);
    for (i = 0; i < s_viewN; i++)
    {
        const WeatherCity *c = &s_view[i];
        const float x = 48 + (i - s_scroll) * 300, y = 132;
        const int sel = i == s_sel;
        if (x < -300 || x > UI_WIDTH) continue;
        if (sel)
        {
            UiRoundRect(x, y, 284, 300, UiPanelRadius(16), D3DCOLOR_ARGB(210, 38, 43, 64), D3DCOLOR_ARGB(210, 32, 36, 54));
            UiRoundRing(x, y, 284, 300, UiPanelRadius(16), 3, AccentColor(255));
        }
        else UiPanel(x, y, 284, 300, 16);
        UiTextFit(UI_BOLD, 19, i == 0 ? 160 : 240, c->name, fit, sizeof(fit));
        UiText(UI_BOLD, 19, x + 22, y + 30, COL_TEXT, fit, UI_LEFT);
        UiTextFit(UI_REGULAR, 13, 240, c->region, fit, sizeof(fit));
        UiText(UI_REGULAR, 13, x + 22, y + 54, COL_DIM, fit, UI_LEFT);
        if (i == 0)
        {
            UiRoundRect(x + 196, y + 18, 72, 24, 12, AccentColor(255), AccentColor(255));
            UiText(UI_BOLD, 11, x + 232, y + 30, D3DCOLOR_ARGB(255, 255, 255, 255), "Principal", UI_CENTER);
        }
        if (!c->ok)
        {
            UiText(UI_REGULAR, 15, x + 142, y + 150, COL_DIM, "Pidiendo el clima" UI_CH_ELLIPSIS, UI_CENTER);
            continue;
        }
        WeatherIcon(c->code, c->isDay, x + 70, y + 128, 44, 1.0f);
        temp_draw(UI_BOLD, 50, x + 130, y + 130, COL_TEXT, c->temp, UI_LEFT);
        UiText(UI_REGULAR, 14, x + 22, y + 200, COL_DIM, WeatherText(c->code), UI_LEFT);
        {
            float w = UiText(UI_BOLD, 14, x + 22, y + 228, COL_DIM, "M\xC3\xA1x", UI_LEFT) + 6;
            w += temp_draw(UI_BOLD, 14, x + 22 + w, y + 228, COL_TEXT, c->dayMax[0], UI_LEFT) + 16;
            w += UiText(UI_BOLD, 14, x + 22 + w, y + 228, COL_DIM, "M\xC3\xAD" "n", UI_LEFT) + 6;
            temp_draw(UI_BOLD, 14, x + 22 + w, y + 228, COL_TEXT, c->dayMin[0], UI_LEFT);
        }
        _snprintf(text, sizeof(text) - 1, L("Humedad %d %%  " UI_CH_MIDDOT "  Viento %d km/h"), c->humidity, (int)(c->wind + 0.5f));
        text[sizeof(text) - 1] = 0;
        UiText(UI_REGULAR, 12, x + 22, y + 260, COL_DIM, text, UI_LEFT);
    }
    UiClip(0, 0, 0, 0);
    // the chosen city's seven days
    {
        const WeatherCity *c = &s_view[s_sel];
        UiPanel(48, 450, UI_WIDTH - 96, 170, 16);
        _snprintf(text, sizeof(text) - 1, L("%s  " UI_CH_MIDDOT "  pr\xC3\xB3ximos 7 d\xC3\xAD" "as"), c->name);
        text[sizeof(text) - 1] = 0;
        UiText(UI_BOLD, 15, 72, 474, COL_TEXT, text, UI_LEFT);
        GetLocalTime(&st);
        for (d = 0; d < WEATHER_DAYS && c->ok; d++)
        {
            const float x = 130 + d * 170.0f;
            UiText(UI_BOLD, 13, x, 506, COL_DIM, d == 0 ? "Hoy" : days[(st.wDayOfWeek + d) % 7], UI_CENTER);
            WeatherIcon(c->dayCode[d], 1, x, 546, 20, 1.0f);
            // the highest / the lowest, round the slash
            temp_draw(UI_BOLD, 15, x - 6, 590, COL_TEXT, c->dayMax[d], UI_RIGHT);
            UiText(UI_REGULAR, 15, x, 590, COL_DIM, "/", UI_CENTER);
            temp_draw(UI_REGULAR, 15, x + 6, 590, COL_DIM, c->dayMin[d], UI_LEFT);
        }
    }
    if (s_sel > 0) DrawFooter("A:Principal|X:A\xC3\xB1" "adir ciudad|Y:Quitar|DPAD:Elegir|B:Volver", NULL);
    else DrawFooter("X:A\xC3\xB1" "adir ciudad|Y:Quitar|B:Volver", NULL);
}
