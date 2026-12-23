// LAIKA Launch - internet radio (see ll_radio.h).
#include <xtl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../core/common/h64_log.h"
#include "../../third_party/minimp3/minimp3.h"
#include "xb_audio.h"
#include "xb_net.h"
#include "ll_radio.h"
#include "ll_tvplay.h"
#include "ll_lang.h"
#include "ll_settings.h"

extern Settings g_settings;

#define RADIO_FILE "game:\\data\\radio.txt"
static const char *const s_hosts[] = { "de1.api.radio-browser.info", "nl1.api.radio-browser.info", "at1.api.radio-browser.info" };

static CRITICAL_SECTION s_lock;
static int s_started;
static RadioStation s_fav[RADIO_MAX], s_recent[RADIO_RECENT_MAX], s_res[RADIO_MAX];
static int s_favN, s_recentN, s_resN, s_resState;
static RadioNow s_now;

static void lock(void) { EnterCriticalSection(&s_lock); }
static void unlock(void) { LeaveCriticalSection(&s_lock); }

static void copy(char *dst, const char *src, int size)
{
    strncpy(dst, src, size - 1);
    dst[size - 1] = 0;
}

// ---- The favourites and the recent ones: one a line, F or R, the fields by tabs ----
static void save(void)
{
    FILE *f;
    int i;
    CreateDirectoryA("game:\\data", NULL);
    f = fopen(RADIO_FILE, "w");
    if (!f) return;
    for (i = 0; i < s_favN + s_recentN; i++)
    {
        const RadioStation *s = i < s_favN ? &s_fav[i] : &s_recent[i - s_favN];
        fprintf(f, "%c\t%s\t%s\t%s\t%s\t%s\t%d\n", i < s_favN ? 'F' : 'R', s->uuid, s->name, s->url, s->cc, s->tags, s->bitrate);
    }
    fclose(f);
}

static int field(char **p, char *out, int size)
{
    char *e = strchr(*p, '\t');
    if (!e) e = *p + strcspn(*p, "\r\n");
    {
        const int n = (int)(e - *p) < size - 1 ? (int)(e - *p) : size - 1;
        memcpy(out, *p, n);
        out[n] = 0;
    }
    *p = *e == '\t' ? e + 1 : e;
    return 1;
}

static void load(void)
{
    char line[1024], kind[4], num[16];
    FILE *f = fopen(RADIO_FILE, "r");
    if (!f) return;
    while (fgets(line, sizeof(line), f))
    {
        RadioStation s;
        char *p = line;
        memset(&s, 0, sizeof(s));
        field(&p, kind, sizeof(kind));
        field(&p, s.uuid, sizeof(s.uuid));
        field(&p, s.name, sizeof(s.name));
        field(&p, s.url, sizeof(s.url));
        field(&p, s.cc, sizeof(s.cc));
        field(&p, s.tags, sizeof(s.tags));
        field(&p, num, sizeof(num));
        s.bitrate = atoi(num);
        if (!s.uuid[0] || !s.url[0]) continue;
        if (kind[0] == 'F' && s_favN < RADIO_MAX) s_fav[s_favN++] = s;
        else if (kind[0] == 'R' && s_recentN < RADIO_RECENT_MAX) s_recent[s_recentN++] = s;
    }
    fclose(f);
}

int ContentLang(void) { return g_settings.contentLang >= 0 && g_settings.contentLang < LANG_COUNT ? g_settings.contentLang : LangGet(); }

const char *ContentLangRadio(void)
{
    static const char *const names[LANG_COUNT] = { "spanish", "english", "portuguese", "french", "german", "italian", "russian", "arabic", "chinese", "chinese" };
    const int l = ContentLang();
    return l >= 0 && l < LANG_COUNT ? names[l] : "spanish";
}

const char *ContentLangIso3(void)
{
    static const char *const codes[LANG_COUNT] = { "spa", "eng", "por", "fra", "deu", "ita", "rus", "ara", "zho", "zho" };
    const int l = ContentLang();
    return l >= 0 && l < LANG_COUNT ? codes[l] : "spa";
}

void RadioStart(void)
{
    if (s_started) return;
    InitializeCriticalSection(&s_lock);
    s_started = 1;
    load();
}

int RadioFavs(RadioStation *out, int max)
{
    int n;
    lock();
    n = s_favN < max ? s_favN : max;
    memcpy(out, s_fav, n * sizeof(RadioStation));
    unlock();
    return n;
}

int RadioRecents(RadioStation *out, int max)
{
    int n;
    lock();
    n = s_recentN < max ? s_recentN : max;
    memcpy(out, s_recent, n * sizeof(RadioStation));
    unlock();
    return n;
}

int RadioIsFav(const char *uuid)
{
    int i, on = 0;
    lock();
    for (i = 0; i < s_favN && !on; i++) on = !strcmp(s_fav[i].uuid, uuid);
    unlock();
    return on;
}

void RadioToggleFav(const RadioStation *s)
{
    int i;
    lock();
    for (i = 0; i < s_favN; i++)
        if (!strcmp(s_fav[i].uuid, s->uuid)) break;
    if (i < s_favN)
    {
        memmove(&s_fav[i], &s_fav[i + 1], (s_favN - i - 1) * sizeof(RadioStation));
        s_favN--;
    }
    else if (s_favN < RADIO_MAX) s_fav[s_favN++] = *s;
    save();
    unlock();
}

static void add_recent(const RadioStation *s)
{
    int i;
    lock();
    for (i = 0; i < s_recentN; i++)
        if (!strcmp(s_recent[i].uuid, s->uuid)) break;
    if (i == s_recentN && s_recentN == RADIO_RECENT_MAX) i = s_recentN - 1;   // the oldest goes
    if (i == s_recentN) s_recentN++;
    memmove(&s_recent[1], &s_recent[0], i * sizeof(RadioStation));
    s_recent[0] = *s;
    save();
    unlock();
}

// ---- radio-browser.info ----
// The string after "key": in [p, e) (escapes decoded, \uXXXX to UTF-8); "" when it has none.
static void json_str(const char *p, const char *e, const char *key, char *out, int size)
{
    char pat[48];
    const char *v;
    int o = 0;
    out[0] = 0;
    _snprintf(pat, sizeof(pat) - 1, "\"%s\":\"", key);
    pat[sizeof(pat) - 1] = 0;
    for (v = p; v < e; v++)
        if (*v == '"' && !strncmp(v, pat, strlen(pat))) break;
    if (v >= e) return;
    v += strlen(pat);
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

static int json_int(const char *p, const char *e, const char *key)
{
    char pat[48];
    const char *v;
    _snprintf(pat, sizeof(pat) - 1, "\"%s\":", key);
    pat[sizeof(pat) - 1] = 0;
    for (v = p; v < e; v++)
        if (*v == '"' && !strncmp(v, pat, strlen(pat))) return atoi(v + strlen(pat));
    return 0;
}

// The tags made shorter for a line ("jazz,smooth jazz,lounge" -> "jazz, smooth jazz").
static void short_tags(char *t)
{
    char out[80];
    int o = 0, parts = 0;
    const char *p = t;
    while (*p && parts < 2 && o < (int)sizeof(out) - 4)
    {
        if (*p == ',') { parts++; if (parts < 2) { out[o++] = ','; out[o++] = ' '; } p++; continue; }
        out[o++] = *p++;
    }
    out[o] = 0;
    strcpy(t, out);
}

static int parse(const char *body, RadioStation *out, int max)
{
    const char *p = strstr(body, "\"changeuuid\":"), *next;
    int n = 0;
    while (p && n < max)
    {
        RadioStation s;
        char codec[16];
        next = strstr(p + 13, "\"changeuuid\":");
        {
            const char *e = next ? next : p + strlen(p);
            memset(&s, 0, sizeof(s));
            json_str(p, e, "stationuuid", s.uuid, sizeof(s.uuid));
            json_str(p, e, "name", s.name, sizeof(s.name));
            json_str(p, e, "url_resolved", s.url, sizeof(s.url));
            json_str(p, e, "countrycode", s.cc, sizeof(s.cc));
            json_str(p, e, "tags", s.tags, sizeof(s.tags));
            json_str(p, e, "codec", codec, sizeof(codec));
            s.bitrate = json_int(p, e, "bitrate");
        }
        {
            // the name without the spaces round it
            char *q = s.name;
            int k;
            while (*q == ' ') q++;
            memmove(s.name, q, strlen(q) + 1);
            for (k = (int)strlen(s.name); k > 0 && s.name[k - 1] == ' '; k--) s.name[k - 1] = 0;
        }
        short_tags(s.tags);
        if (s.uuid[0] && s.name[0] && s.url[0] && !_stricmp(codec, "MP3")) out[n++] = s;
        p = next;
    }
    return n;
}

static void url_encode(const char *in, char *out, int size)
{
    static const char hex[] = "0123456789ABCDEF";
    int o = 0;
    for (; *in && o < size - 4; in++)
    {
        const unsigned char c = (unsigned char)*in;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.') out[o++] = (char)c;
        else { out[o++] = '%'; out[o++] = hex[c >> 4]; out[o++] = hex[c & 15]; }
    }
    out[o] = 0;
}

static volatile LONG s_askGen;
static int s_askKind;
static char s_askArg[96];
static char s_clickUuid[40];
static HANDLE s_askEvent;

// A GET to the first server that answers.
static int api_get(const char *path, u8 **body, u32 *len)
{
    int i;
    for (i = 0; i < (int)(sizeof(s_hosts) / sizeof(s_hosts[0])); i++)
    {
        const int st = NetGet(s_hosts[i], path, 1, body, len, 2 * 1024 * 1024, NULL, 0);
        if (st == 200 && *body) return 1;
        free(*body);
        *body = NULL;
    }
    return 0;
}

static DWORD WINAPI ask_thread(LPVOID)
{
    for (;;)
    {
        char path[512], arg[300], click[40];
        int kind;
        LONG gen;
        u8 *body = NULL;
        u32 len = 0;
        WaitForSingleObject(s_askEvent, INFINITE);
        lock();
        gen = s_askGen;
        kind = s_askKind;
        url_encode(s_askArg, arg, sizeof(arg));
        copy(click, s_clickUuid, sizeof(click));
        s_clickUuid[0] = 0;
        unlock();
        if (click[0])
        {
            // a station played: told to radio-browser, as its rules ask (its list of the most heard)
            _snprintf(path, sizeof(path) - 1, "/json/url/%s", click);
            path[sizeof(path) - 1] = 0;
            if (api_get(path, &body, &len)) free(body);
            body = NULL;
        }
        if (kind < 0) continue;
        if (!NetStart(0)) { lock(); if (gen == s_askGen) s_resState = RQS_FAILED; unlock(); continue; }
        _snprintf(path, sizeof(path) - 1, "/json/stations/search?limit=%d&hidebroken=true&codec=MP3&order=clickcount&reverse=true%s%s%s%s",
                  RADIO_MAX, kind == RQ_COUNTRY ? "&countrycode=" : kind == RQ_TAG ? "&tag=" : kind == RQ_NAME ? "&name=" : "", kind == RQ_TOP ? "" : arg,
                  kind == RQ_TOP || kind == RQ_TAG ? "&language=" : "", kind == RQ_TOP || kind == RQ_TAG ? ContentLangRadio() : "");   // (the content's language)
        path[sizeof(path) - 1] = 0;
        if (api_get(path, &body, &len))
        {
            static RadioStation got[RADIO_MAX];
            const int n = parse((const char *)body, got, RADIO_MAX);
            lock();
            if (gen == s_askGen) { memcpy(s_res, got, n * sizeof(RadioStation)); s_resN = n; s_resState = RQS_DONE; }
            unlock();
            H64_INFO("[radio] list %d: %d stations", kind, n);
        }
        else
        {
            lock();
            if (gen == s_askGen) s_resState = RQS_FAILED;
            unlock();
            H64_INFO("[radio] list %d: no answer", kind);
        }
        free(body);
    }
    return 0;
}

static void ask_wake(void)
{
    if (!s_askEvent)
    {
        HANDLE t;
        s_askEvent = CreateEvent(NULL, FALSE, FALSE, NULL);
        t = CreateThread(NULL, 256 * 1024, ask_thread, NULL, CREATE_SUSPENDED, NULL);
        if (t) { XSetThreadProcessor(t, 4); ResumeThread(t); CloseHandle(t); }
    }
    SetEvent(s_askEvent);
}

void RadioQuery(int kind, const char *arg)
{
    lock();
    s_askGen++;
    s_askKind = kind;
    copy(s_askArg, arg ? arg : "", sizeof(s_askArg));
    s_resN = 0;
    s_resState = RQS_BUSY;
    unlock();
    ask_wake();
}

int RadioResults(RadioStation *out, int max, int *state)
{
    int n;
    lock();
    n = s_resN < max ? s_resN : max;
    memcpy(out, s_res, n * sizeof(RadioStation));
    if (state) *state = s_resState;
    unlock();
    return n;
}

// ---- The player ----
static volatile LONG s_playGen;
static RadioStation s_playSt;

// "StreamTitle='Artist - Song';" -> "Artist - Song" (Latin-1 made UTF-8 when it is not UTF-8 already).
static void stream_title(const char *meta, char *out, int size)
{
    const char *p = strstr(meta, "StreamTitle='"), *e;
    int o = 0, utf8 = 1;
    const unsigned char *u;
    out[0] = 0;
    if (!p) return;
    p += 13;
    e = strstr(p, "';");
    if (!e) e = p + strlen(p);
    for (u = (const unsigned char *)p; u < (const unsigned char *)e; u++)
    {
        if (*u < 0x80) continue;
        if ((*u & 0xE0) == 0xC0 && u + 1 < (const unsigned char *)e && (u[1] & 0xC0) == 0x80) { u++; continue; }
        if ((*u & 0xF0) == 0xE0 && u + 2 < (const unsigned char *)e && (u[1] & 0xC0) == 0x80 && (u[2] & 0xC0) == 0x80) { u += 2; continue; }
        utf8 = 0;
        break;
    }
    for (u = (const unsigned char *)p; u < (const unsigned char *)e && o < size - 3; u++)
    {
        if (*u < 0x80 || utf8) out[o++] = (char)*u;
        else { out[o++] = (char)(0xC0 | (*u >> 6)); out[o++] = (char)(0x80 | (*u & 63)); }
    }
    out[o] = 0;
    if (!strcmp(out, " - ") || !strcmp(out, "-")) out[0] = 0;
}

static void set_state(LONG gen, int state, const char *song)
{
    lock();
    if (gen == s_playGen)
    {
        s_now.state = state;
        if (song) copy(s_now.song, song, sizeof(s_now.song));
    }
    unlock();
}

#define RADIO_BUF (64 * 1024)
#define RADIO_RING (512 * 1024)   // the stream read ahead (~30 s at 128 kbps)

// What the reader hands the player: the sound's bytes (the songs' names taken out), in a ring.
struct RadioRing
{
    LONG gen;
    RadioStation st;
    u8 *data;
    u32 head, count;           // under the lock
    int bitrate;               // the stream's, kbps (icy-br, else the station's), for the bytes to wait for
    volatile LONG done;        // the reader has ended (the stream is over for good)
    volatile LONG opened;      // a stream answered at least once
};

static DWORD WINAPI reader_thread(LPVOID param)
{
    RadioRing *ring = (RadioRing *)param;
    const LONG gen = ring->gen;
    unsigned char net[4096], meta[4096 + 1];
    int tries = 0;
    while (gen == s_playGen && tries < 3)
    {
        NetStreamInfo info;
        NetStream *ns;
        int toMeta, got = 0;
        if (!NetStart(0)) break;
        ns = NetStreamOpen(ring->st.url, &info);
        if (!ns) { tries++; H64_INFO("[radio] %s: could not open (%d)", ring->st.name, info.status); continue; }
        H64_INFO("[radio] %s: %s, metaint %d", ring->st.name, info.type, info.metaint);
        InterlockedExchange(&ring->opened, 1);
        toMeta = info.metaint;
        while (gen == s_playGen)
        {
            int r = NetStreamRead(ns, net, sizeof(net)), k = 0;
            if (r <= 0) break;
            got = 1;
            while (k < r && gen == s_playGen)
            {
                // the sound, the songs' names taken out of it (ICY: a length byte x 16, then the text, every metaint bytes)
                int take = r - k;
                if (info.metaint && toMeta == 0)
                {
                    int mlen = net[k++] * 16, m = 0;
                    while (m < mlen && gen == s_playGen)
                    {
                        if (k == r)
                        {
                            r = NetStreamRead(ns, net, sizeof(net));
                            k = 0;
                            if (r <= 0) break;
                        }
                        {
                            int c = r - k < mlen - m ? r - k : mlen - m;
                            if (m + c <= 4096) memcpy(meta + m, net + k, c);
                            m += c;
                            k += c;
                        }
                    }
                    if (r <= 0) break;
                    if (mlen)
                    {
                        char song[160];
                        meta[mlen < 4096 ? mlen : 4096] = 0;
                        stream_title((const char *)meta, song, sizeof(song));
                        lock();
                        if (gen == s_playGen) copy(s_now.song, song, sizeof(s_now.song));
                        unlock();
                    }
                    toMeta = info.metaint;
                    continue;
                }
                if (info.metaint && take > toMeta) take = toMeta;
                // into the ring (waiting for room: the player takes at the sound's pace)
                for (;;)
                {
                    u32 room;
                    lock();
                    room = RADIO_RING - ring->count;
                    if (room)
                    {
                        u32 n = (u32)take < room ? (u32)take : room, at = (ring->head + ring->count) % RADIO_RING, first = RADIO_RING - at;
                        if (first > n) first = n;
                        memcpy(ring->data + at, net + k, first);
                        memcpy(ring->data, net + k + first, n - first);
                        ring->count += n;
                        k += (int)n;
                        if (info.metaint) toMeta -= (int)n;
                        take -= (int)n;
                    }
                    unlock();
                    if (!take || gen != s_playGen) break;
                    Sleep(20);
                }
            }
            if (r <= 0) break;
        }
        NetStreamClose(ns);
        if (gen == s_playGen) { tries = got ? 0 : tries + 1; H64_INFO("[radio] %s: the stream ended, again", ring->st.name); }
    }
    InterlockedExchange(&ring->done, 1);
    return 0;
}

static DWORD WINAPI play_thread(LPVOID param)
{
    const LONG gen = (LONG)(INT_PTR)param;
    static mp3dec_t dec;
    static mp3d_sample_t pcm[MINIMP3_MAX_SAMPLES_PER_FRAME];
    static s16 acc[4096 * 2];   // the frames gathered for one of the voice's buffers (one MP3 frame alone is ~26 ms)
    unsigned char *buf = (unsigned char *)malloc(RADIO_BUF);
    RadioRing *ring = (RadioRing *)calloc(1, sizeof(RadioRing));
    int have = 0, voiceHz = 0, voiceCh = 0, accN = 0, played = 0, filling = 1;
    HANDLE rt;
    if (!buf || !ring || !(ring->data = (u8 *)malloc(RADIO_RING)))
    {
        free(buf);
        if (ring) free(ring->data);
        free(ring);
        set_state(gen, RP_FAILED, NULL);
        return 0;
    }
    ring->gen = gen;
    lock();
    ring->st = s_playSt;
    unlock();
    ring->bitrate = ring->st.bitrate > 0 && ring->st.bitrate <= 320 ? ring->st.bitrate : 128;
    rt = CreateThread(NULL, 256 * 1024, reader_thread, ring, CREATE_SUSPENDED, NULL);
    if (!rt) { free(ring->data); free(ring); free(buf); set_state(gen, RP_FAILED, NULL); return 0; }
    XSetThreadProcessor(rt, 4);
    ResumeThread(rt);
    CloseHandle(rt);
    mp3dec_init(&dec);
    while (gen == s_playGen)
    {
        u32 take = 0, count, need = (u32)ring->bitrate * 1000 / 8 * 3;   // ~3 s of the stream before the sound starts
        lock();
        count = ring->count;
        unlock();
        if (filling)
        {
            // starting, or run dry: the sound waits for ~3 s of the stream (all there is when the reader has ended)
            if (count < need && !ring->done && count < RADIO_RING) { Sleep(30); continue; }
            filling = 0;
        }
        if (!count)
        {
            if (ring->done) break;
            filling = 1;
            H64_INFO("[radio] %s: the stream is late, filling again", ring->st.name);
            continue;
        }
        lock();
        take = RADIO_BUF - (u32)have < ring->count ? RADIO_BUF - (u32)have : ring->count;
        {
            u32 first = RADIO_RING - ring->head;
            if (first > take) first = take;
            memcpy(buf + have, ring->data + ring->head, first);
            memcpy(buf + have + first, ring->data, take - first);
            ring->head = (ring->head + take) % RADIO_RING;
            ring->count -= take;
        }
        unlock();
        have += (int)take;
        // the frames there are
        for (;;)
        {
            mp3dec_frame_info_t fi;
            const int samples = mp3dec_decode_frame(&dec, buf, have, pcm, &fi);
            if (!fi.frame_bytes) break;   // more is needed
            memmove(buf, buf + fi.frame_bytes, have - fi.frame_bytes);
            have -= fi.frame_bytes;
            if (!samples) continue;
            if (fi.hz != voiceHz || fi.channels != voiceCh)
            {
                if (xb_audio_preview_open((u32)fi.hz, fi.channels)) { voiceHz = voiceCh = 0; continue; }
                voiceHz = fi.hz;
                voiceCh = fi.channels;
                accN = 0;
            }
            if (accN + samples > 4096)
            {
                while (gen == s_playGen && !xb_audio_preview_push(acc, (u32)accN)) Sleep(8);
                accN = 0;
            }
            memcpy(acc + accN * fi.channels, pcm, samples * fi.channels * sizeof(s16));
            accN += samples;
            if (!played) { played = 1; set_state(gen, RP_PLAYING, NULL); }
        }
        if (have == RADIO_BUF) have = 0;   // nothing decodes in it: not MP3
    }
    // the reader's end waited for (it writes the ring), then what was made freed
    while (!ring->done) Sleep(20);
    lock();
    if (gen == s_playGen)
    {
        s_now.state = RP_FAILED;
        xb_audio_preview_close();
    }
    unlock();
    free(ring->data);
    free(ring);
    free(buf);
    return 0;
}

void RadioPlay(const RadioStation *s)
{
    HANDLE t;
    LONG gen;
    TvStop();   // (one sound at a time: the TV's voice is the same)
    lock();
    gen = ++s_playGen;
    xb_audio_preview_close();
    s_playSt = *s;
    memset(&s_now, 0, sizeof(s_now));
    s_now.st = *s;
    s_now.state = RP_CONNECTING;
    copy(s_clickUuid, s->uuid, sizeof(s_clickUuid));
    unlock();
    add_recent(s);
    lock();
    s_askKind = s_resState == RQS_BUSY ? s_askKind : -1;   // (the click told; a list being asked still comes)
    unlock();
    if (s_resState != RQS_BUSY) ask_wake();
    xb_audio_music_hold(1);
    t = CreateThread(NULL, 64 * 1024, play_thread, (LPVOID)(INT_PTR)gen, CREATE_SUSPENDED, NULL);
    if (t) { XSetThreadProcessor(t, 2); ResumeThread(t); CloseHandle(t); }
    else { lock(); s_now.state = RP_FAILED; unlock(); }
}

void RadioStop(void)
{
    if (!s_started) return;
    lock();
    s_playGen++;
    s_now.state = RP_OFF;
    s_now.song[0] = 0;
    xb_audio_preview_close();
    unlock();
}

void RadioNowGet(RadioNow *n)
{
    if (!s_started) { memset(n, 0, sizeof(*n)); return; }
    lock();
    *n = s_now;
    unlock();
}

int RadioPlaying(void)
{
    int on;
    if (!s_started) return 0;
    lock();
    on = s_now.state == RP_CONNECTING || s_now.state == RP_PLAYING;
    unlock();
    return on;
}
