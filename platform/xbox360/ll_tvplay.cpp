// LAIKA Launch - the TV player (see ll_tvplay.h).
#include <xtl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../core/common/h64_log.h"
#include "../../third_party/openh264/codec/api/wels/codec_api.h"
extern volatile int g_welsNoDeblock;   // (third_party/openh264 decoder_core.cpp: deblocking off for big pictures)
#include "../../third_party/faad2/include/neaacdec.h"
#include "../../third_party/minimp3/minimp3.h"
#include "../../third_party/bearssl/inc/bearssl.h"
#include "xb_audio.h"
#include "xb_net.h"
#include "xb_ui.h"
#include "ll_radio.h"
#include "ll_tvplay.h"

#if LL_FFMPEG
// FFmpeg 1.2 (XBMC-360's port) with x360hw: see third_party/x360ffmpeg/README.md.
extern "C" {
#include <libavcodec/avcodec.h>
#include "xbox_dsp.h"
extern AVCodec ff_h264_decoder;
}
#include "x360hw.h"
#pragma comment(lib, "../../third_party/x360ffmpeg/build/x360hw.lib")
#pragma comment(lib, "../../third_party/x360ffmpeg/build/avcodec.lib")
#pragma comment(lib, "../../third_party/x360ffmpeg/build/avutil.lib")
#pragma comment(lib, "../../third_party/x360ffmpeg/build/pthreads.lib")

static void ff_log_line(const char *line) { H64_INFO("[tv] ffmpeg: %s", line); }
static int video_on(void);   // (below: a picture stream open)
extern volatile DWORD g_uiDevWaitMs;   // DIAG (xb_ui.cpp)
static DWORD s_ffDecMs, s_ffWaitMs, s_ffGpu, s_ffCpu;   // DIAG: 5 s sums
static D3DDevice *dev_lock(void) { return x360hw_lock(); }
static void dev_lock_v(void) { dev_lock(); }

// FFmpeg's VMX functions, the ones its self-test finds equal to C (not the loop filter: not bit-exact): once, on a
// thread of its own from the start (it takes a few seconds; every decoder waits for it).
static volatile LONG s_dspReady;   // 0 not yet, 1 testing, 2 done
static DWORD WINAPI dsp_thread(LPVOID)
{
    ff_xbox_dsp_selftest(ff_log_line);
    ff_xbox_vmx_flags = XVMX_ALL & ~XVMX_LOOPFILTER;
    InterlockedExchange(&s_dspReady, 2);
    return 0;
}

// FFmpeg's lock around avcodec_open2 / avcodec_close: a channel's decoder closing while the next one opens (a quick change
// of channel, the preview and the full screen) tripped its "insufficient thread locking" assert - a bug check, and the
// console went off.
static int ff_lockmgr(void **mutex, enum AVLockOp op)
{
    CRITICAL_SECTION *cs = (CRITICAL_SECTION *)*mutex;
    switch (op)
    {
    case AV_LOCK_CREATE:
        cs = (CRITICAL_SECTION *)malloc(sizeof(CRITICAL_SECTION));
        if (!cs) return 1;
        InitializeCriticalSection(cs);
        *mutex = cs;
        return 0;
    case AV_LOCK_OBTAIN: EnterCriticalSection(cs); return 0;
    case AV_LOCK_RELEASE: LeaveCriticalSection(cs); return 0;
    case AV_LOCK_DESTROY: DeleteCriticalSection(cs); free(cs); *mutex = NULL; return 0;
    }
    return 1;
}

void TvGpuInit(IDirect3DDevice9 *dev)
{
    if (av_lockmgr_register(ff_lockmgr)) H64_ERROR("[tv] ffmpeg: no lock manager");
    {
        HANDLE t;
        InterlockedExchange(&s_dspReady, 1);
        t = CreateThread(NULL, 256 * 1024, dsp_thread, NULL, CREATE_SUSPENDED, NULL);
        if (t) { XSetThreadProcessor(t, 5); SetThreadPriority(t, THREAD_PRIORITY_BELOW_NORMAL); ResumeThread(t); CloseHandle(t); }
        else dsp_thread(NULL);
    }
    // the device shared with x360hw's threads: held by the main loop, let go in UiPresent's pause (FFmpeg's VMX
    // self-test waits for the first video: it took the boot's last frames - Laika's flight to the menu)
    x360hw_init(dev);
    UiSetDeviceLock(dev_lock_v, x360hw_unlock);
    UiSetDeviceRelaxed(video_on);
    UiDeviceLock();
}

// One decoder: FFmpeg's, the picture on the GPU while the stream allows it (else on the CPU, as plain FFmpeg).
struct FfDec { AVCodecContext *c; AVFrame *f; int gpu; };

static int ff_open(FfDec *d)
{
    // (the VMX self-test, started at boot: waited for - two decoders once ran it at the same time and LAUNCH fell)
    while (s_dspReady != 2) Sleep(10);
    d->c = avcodec_alloc_context3(&ff_h264_decoder);
    if (!d->c) return 0;
    d->c->thread_type = FF_THREAD_SLICE;
    d->c->thread_count = 4;
    if (d->gpu) d->c->get_format = x360hw_get_format;
    else
    {
        // on the CPU: its fast mode without deblocking (a third of the work)
        d->c->flags2 |= CODEC_FLAG2_FAST;
        d->c->skip_loop_filter = AVDISCARD_ALL;
    }
    if (avcodec_open2(d->c, &ff_h264_decoder, NULL) < 0) { av_free(d->c); d->c = NULL; return 0; }
    if (!d->f) d->f = avcodec_alloc_frame();
    return d->f != NULL;
}

static void ff_close(FfDec *d)
{
    if (!d->c) return;
    x360hw_close(&d->c);
}

// An access unit decoded: 1 when a picture came out, its planes and size in OpenH264's shapes (*patch: a feature the
// GPU path does not build - the decoder to be opened again on the CPU).
static int ff_decode(FfDec *d, const u8 *data, u32 size, long long pts, unsigned char **dst, SBufferInfo *info, int *patch)
{
    AVPacket pkt;
    int got = 0, r, w, h;
    *patch = 0;
    av_init_packet(&pkt);
    pkt.data = (uint8_t *)data;
    pkt.size = (int)size;
    pkt.pts = pts;
    {
        const DWORD t0 = GetTickCount();
        r = avcodec_decode_video2(d->c, d->f, &got, &pkt);
        s_ffDecMs += GetTickCount() - t0;
    }
    if (r == AVERROR_PATCHWELCOME) { *patch = 1; return 0; }
    if (r < 0 || !got) return 0;
    if (d->f->format == AV_PIX_FMT_X360)
    {
        X360HwPicture *p = (X360HwPicture *)d->f->data[3];
        {
            const DWORD t0 = GetTickCount();
            x360hw_wait(d->f);   // (the GPU done with it; the CPU's stale lines dropped: it is copied from here)
            s_ffWaitMs += GetTickCount() - t0;
        }
        s_ffGpu++;
        dst[0] = p->data[0];
        dst[1] = p->data[1];
        dst[2] = p->data[2];
        info->UsrData.sSystemBuffer.iStride[0] = p->pitch[0];
        info->UsrData.sSystemBuffer.iStride[1] = p->pitch[1];
        w = p->width;
        h = p->height;
    }
    else
    {
        dst[0] = d->f->data[0];
        dst[1] = d->f->data[1];
        dst[2] = d->f->data[2];
        s_ffCpu++;
        info->UsrData.sSystemBuffer.iStride[0] = d->f->linesize[0];
        info->UsrData.sSystemBuffer.iStride[1] = d->f->linesize[1];
        w = d->c->width;
        h = d->c->height;
    }
    info->UsrData.sSystemBuffer.iWidth = w;
    info->UsrData.sSystemBuffer.iHeight = h;
    info->uiOutYuvTimeStamp = (unsigned long long)(d->f->pkt_pts != AV_NOPTS_VALUE ? d->f->pkt_pts : pts);
    info->iBufferStatus = 1;
    return 1;
}
#else
void TvGpuInit(IDirect3DDevice9 *) {}
#endif

#define TV_TEXT_MAX (1024 * 1024)       // a playlist read whole
#define TV_AU_MAX 240                   // pictures waiting to be decoded
#define TV_AU_BYTES (12 * 1024 * 1024)
#define TV_PES_MAX (2 * 1024 * 1024)
#if LL_FFMPEG
#define TV_OUT_MAX_W 1920               // (FFmpeg: whole up to 1080p)
#else
#define TV_OUT_MAX_W 1024               // pictures wider are made half as wide and high (720p: 640 x 360)
#endif
#define TV_SEGMENTS 200
// OpenH264's frame threads (0: the decoder on the video's own thread). Three gave flicker and wrong colours, and even
// without deblocking only 15-21 pictures a second at 720p: one thread, 480p (8 ms a picture), until a faster decoder.
#define TV_DEC_THREADS 0

static CRITICAL_SECTION s_lock;
static int s_started;
static volatile LONG s_gen;             // each TvPlay / TvStop: what runs for an older one stops
static DWORD s_playAt;                  // GetTickCount() of the last TvPlay (the log's time to the first picture)
static volatile LONG s_state;
static char s_why[96];
static char s_url[4096];
static volatile LONG s_videoH;
static volatile LONG s_tooSlow;   // the console does not keep up with the pictures: a lower quality wanted
static volatile DWORD s_lastPicAt;   // when a picture last reached the queue (the watchdog: none for 8 s, the channel opened again)
static int s_restarts;

static void lock(void) { EnterCriticalSection(&s_lock); }
static void unlock(void) { LeaveCriticalSection(&s_lock); }

static void fail(LONG gen, const char *why)
{
    lock();
    if (gen == s_gen)
    {
        s_state = TV_FAILED;
        strncpy(s_why, why, sizeof(s_why) - 1);
        s_why[sizeof(s_why) - 1] = 0;
    }
    unlock();
    H64_INFO("[tv] %s", why);
}

// ---- The pictures waiting to be decoded (the stream's thread adds, the video's takes) ----
struct Au { u8 *data; u32 size; long long pts; int key, ref, reset; };   // ref: a picture others are made from; reset: the first after an ad break
static Au s_au[TV_AU_MAX];
static int s_auHead, s_auCount;
static u32 s_auBytes;

static void au_clear(void)
{
    lock();
    while (s_auCount)
    {
        free(s_au[s_auHead].data);
        s_auHead = (s_auHead + 1) % TV_AU_MAX;
        s_auCount--;
    }
    s_auBytes = 0;
    unlock();
}

// ---- The sound's clock: the PTS (ms) of the sample playing now; -1 while there is none ----
static volatile LONG s_audioOn;         // the stream has sound (the pictures follow its clock)
static long long s_clockBase = -1;      // the first sample's PTS
static u32 s_clockRate;
static long long s_wallBase = -1;       // no sound: the first picture's PTS at s_wallAt
static DWORD s_wallAt;

static u64 s_lastPlayed;
static DWORD s_lastPlayedAt;
static long long s_lastClock;

static volatile LONG s_paused;          // a film paused: the clock held where it is
static volatile LONG s_queueDrops;      // pictures left out at a full queue (the decoder behind)
static char s_lastVar[4096], s_lastSnd[4096];   // the variant and sound list playing (a reopening goes straight to them)
static volatile LONG s_fast;        // the next TvPlay a reopening: those two used, the qualities and the last picture kept
static volatile LONG s_reopening;   // a reopening going on (until its first picture): the last picture stays, "Reanudando"
static volatile LONG s_sndPushed;       // DIAG: frames handed to the voice (5 s)
static long long s_pausedAt = -1;
static volatile long long s_seekMs;     // a film: where it starts (ms)
static volatile long long s_durMs;      // a film's length (0: a live channel)

static long long clock_ms(void)
{
    long long c = -1;
    if (s_paused && s_pausedAt >= 0) return s_pausedAt;
    lock();
    if (s_audioOn && s_clockBase >= 0 && s_clockRate)
    {
        // the sound's: where it plays; stalled (nothing more to play) over a second, the console's time from there
        const u64 played = xb_audio_preview_played();
        const DWORD t = GetTickCount();
        if (played != s_lastPlayed || !s_lastPlayedAt)
        {
            s_lastPlayed = played;
            s_lastPlayedAt = t;
            s_lastClock = s_clockBase + (long long)(played * 1000 / s_clockRate);
            c = s_lastClock;
        }
        else c = t - s_lastPlayedAt > 1000 ? s_lastClock + (t - s_lastPlayedAt - 1000) : s_lastClock + (t - s_lastPlayedAt);
    }
    else if (!s_audioOn && s_wallBase >= 0) c = s_wallBase + (GetTickCount() - s_wallAt);
    unlock();
    return c;
}

// The pictures' clock: the console's fine timer, kept on the sound's (corrected a little at a time; set again when they
// are far apart): the sound's alone steps with what the audio has played, and a picture due near a step stayed one
// refresh or three.
static long long s_smoothBase;   // timer ms minus clock ms (0: not set)
static long long timer_ms(void)
{
    static LARGE_INTEGER f;
    LARGE_INTEGER c;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (long long)(c.QuadPart * 1000 / (f.QuadPart ? f.QuadPart : 1));
}

static long long clock_smooth(void)
{
    const long long a = clock_ms(), t = timer_ms();
    long long est;
    if (a < 0 || s_paused) { s_smoothBase = 0; return a; }
    est = t - s_smoothBase;
    if (!s_smoothBase || est - a > 120 || a - est > 120) { s_smoothBase = t - a; return a; }
    s_smoothBase += (est - a) / 32;   // drawn towards the sound's, gently
    return t - s_smoothBase;
}

// ---- The newest picture for the screen ----
struct Conv;
static Conv *s_conv;   // the video thread's queue of pictures, read by the interface (under the lock)
struct TvTex { IDirect3DTexture9 *tex[3]; DWORD fence; int w, h; };   // the planes: Y, U, V
static TvTex s_tex[2];
static int s_texLast = -1, s_texSeq = -1;

static void yuv_to_argb(const u8 *py, const u8 *pu, const u8 *pv, int sy, int suv, int w, int h, int step, u8 *out, int ow, int oh)
{
    int x, y;
    (void)w;
    (void)h;
    for (y = 0; y < oh; y++)
    {
        const u8 *ys = py + y * step * sy, *us = pu + (y * step / 2) * suv, *vs = pv + (y * step / 2) * suv;
        u8 *d = out + (size_t)y * ow * 4;
        for (x = 0; x < ow; x++, d += 4)
        {
            int c = (step == 2 ? (ys[2 * x] + ys[2 * x + 1] + ys[2 * x + sy] + ys[2 * x + 1 + sy] + 2) >> 2 : ys[x]) - 16;
            const int u = us[x * step / 2] - 128, v = vs[x * step / 2] - 128;
            int r, g, b;
            c *= 298;
            r = (c + 409 * v + 128) >> 8;
            g = (c - 100 * u - 208 * v + 128) >> 8;
            b = (c + 516 * u + 128) >> 8;
            d[0] = 255;
            d[1] = (u8)(r < 0 ? 0 : r > 255 ? 255 : r);
            d[2] = (u8)(g < 0 ? 0 : g > 255 ? 255 : g);
            d[3] = (u8)(b < 0 ? 0 : b > 255 ? 255 : b);
        }
    }
}

// ---- The video's thread: the pictures decoded and shown at their time ----
static void dec_trace(void *ctx, int level, const char *text)
{
    (void)ctx;
    (void)level;
    H64_WARN("[tv] decoder: %s", text);
}

static int au_take(LONG gen, Au *out)
{
    int got = 0;
    lock();
    if (gen == s_gen && s_auCount)
    {
        *out = s_au[s_auHead];
        s_auHead = (s_auHead + 1) % TV_AU_MAX;
        s_auCount--;
        s_auBytes -= out->size;
        got = 1;
    }
    unlock();
    return got;
}

// The decoded pictures waiting for their time, as their planes (oldest first; the first one is the one shown): the
// video's thread adds, the interface (TvDrawPicture) takes the newest whose time has come at each refresh and the
// GPU makes its colours.
#define CONV_SLOTS 4
struct Conv
{
    LONG gen;
    u8 *yuv[CONV_SLOTS];           // Y, then U, then V (each plane packed: no stride)
    u32 cap[CONV_SLOTS];
    int w[CONV_SLOTS], h[CONV_SLOTS];
    long long pts[CONV_SLOTS];
    int seq[CONV_SLOTS];
    int head, count, nextSeq;      // under the lock
    int unordered;                 // pictures that came before an earlier-timed one (logged, zeroed there)
    volatile LONG shown, late, convMs;   // for the video thread's log (taken and zeroed there)
};

// A decoded picture copied for the converter (waiting while its slots are full): 0 when the channel changed.
static int conv_put(LONG gen, Conv *c, unsigned char **dst, const SBufferInfo *info, long long pts)
{
    const int w = info->UsrData.sSystemBuffer.iWidth & ~1, h = info->UsrData.sSystemBuffer.iHeight & ~1;
    const int sy = info->UsrData.sSystemBuffer.iStride[0], suv = info->UsrData.sSystemBuffer.iStride[1];
    const u32 need = (u32)(w * h + 2 * (w / 2) * (h / 2));
    int k, row;
    u8 *o;
    for (;;)
    {
        int room;
        lock();
        room = c->count < CONV_SLOTS;
        k = (c->head + c->count) % CONV_SLOTS;
        unlock();
        if (room) break;
        if (gen != s_gen) return 0;
        Sleep(2);
    }
    if (c->cap[k] < need)
    {
        free(c->yuv[k]);
        c->yuv[k] = (u8 *)malloc(need);
        c->cap[k] = c->yuv[k] ? need : 0;
        if (!c->yuv[k]) return 1;
    }
    o = c->yuv[k];
    for (row = 0; row < h; row++, o += w) memcpy(o, dst[0] + row * sy, w);
    for (row = 0; row < h / 2; row++, o += w / 2) memcpy(o, dst[1] + row * suv, w / 2);
    for (row = 0; row < h / 2; row++, o += w / 2) memcpy(o, dst[2] + row * suv, w / 2);
    c->w[k] = w;
    c->h[k] = h;
    c->pts[k] = pts;
    s_lastPicAt = GetTickCount();
    lock();
    c->seq[k] = ++c->nextSeq;
    c->count++;
    {
        // in the queue by time: a decoder with threads may hand the pictures over in their decoding order (B pictures
        // after the ones they come before); moved back past the later ones, never before the one shown
        int at = c->count - 1;
        if (at > 0 && c->pts[(c->head + at - 1) % CONV_SLOTS] > pts) c->unordered++;
        while (at > 1)
        {
            const int a = (c->head + at - 1) % CONV_SLOTS, b2 = (c->head + at) % CONV_SLOTS;
            u8 *ty;
            u32 tc;
            int tw, th, ts;
            long long tp;
            if (c->pts[a] <= c->pts[b2]) break;
            ty = c->yuv[a]; c->yuv[a] = c->yuv[b2]; c->yuv[b2] = ty;
            tc = c->cap[a]; c->cap[a] = c->cap[b2]; c->cap[b2] = tc;
            tw = c->w[a]; c->w[a] = c->w[b2]; c->w[b2] = tw;
            th = c->h[a]; c->h[a] = c->h[b2]; c->h[b2] = th;
            ts = c->seq[a]; c->seq[a] = c->seq[b2]; c->seq[b2] = ts;
            tp = c->pts[a]; c->pts[a] = c->pts[b2]; c->pts[b2] = tp;
            at--;
        }
    }
    if (s_state == TV_OPENING && gen == s_gen) s_state = TV_PLAYING;
    unlock();
    return 1;
}

static DWORD WINAPI video_thread(LPVOID param)
{
    const LONG gen = (LONG)(INT_PTR)param;
    ISVCDecoder *dec = NULL;
    SDecodingParam dp;
    int level = WELS_LOG_ERROR, shownAny = 0, dropped = 0, stRetime = 0;
    long long vAdj = 0;   // ms added to the pictures' times (re-timed to the sound's clock)
    int keyed = 0, skipped = 0;   // a key picture decoded since the start (or the last ad break); pictures left before it
    int slowRuns = 0;             // 5 s spells in a row the pictures did not keep up
    int lateRun = 0;              // pictures in a row that came late
    int behind = 0;               // skipping to a key picture in time (far behind the sound)
    DWORD settledAt = GetTickCount();   // the last start, ad break or change of quality (the slow test waits 10 s)
    Conv *conv = NULL;
    // how it goes, logged every 5 s: pictures decoded, shown, late (not shown), left out; ms decoding, converting
    int stDec = 0, stShown = 0, stLate = 0, stDrop = 0, stErr = 0;
    DWORD stDecMs = 0, stConvMs = 0, stAt = GetTickCount();
    WelsTraceCallback trace = dec_trace;
    u8 *buf = NULL;
    int bufW = 0, bufH = 0;
#if LL_FFMPEG
    FfDec ff;
    memset(&ff, 0, sizeof(ff));
    ff.gpu = 1;
    (void)level;
    (void)trace;
    if (!ff_open(&ff)) { fail(gen, "No se pudo abrir el decodificador de v\xC3\xAD" "deo"); return 0; }
    conv = (Conv *)calloc(1, sizeof(Conv));
    if (!conv) { ff_close(&ff); fail(gen, "No hay memoria para el canal"); return 0; }
#else
    if (WelsCreateDecoder(&dec) || !dec) { fail(gen, "No se pudo abrir el decodificador de v\xC3\xAD" "deo"); return 0; }
    dec->SetOption(DECODER_OPTION_TRACE_LEVEL, &level);
    dec->SetOption(DECODER_OPTION_TRACE_CALLBACK, &trace);
    {
        // three pictures decoded at once, on three cores (OpenH264's frame threads; see WelsThreadLib.cpp)
        int threads = TV_DEC_THREADS;
        dec->SetOption(DECODER_OPTION_NUM_OF_THREADS, &threads);
    }
    memset(&dp, 0, sizeof(dp));
    dp.uiTargetDqLayer = (unsigned char)-1;
    dp.eEcActiveIdc = ERROR_CON_SLICE_COPY;
    dp.sVideoProperty.size = sizeof(dp.sVideoProperty);
    dp.sVideoProperty.eVideoBsType = VIDEO_BITSTREAM_AVC;
    if (dec->Initialize(&dp)) { WelsDestroyDecoder(dec); fail(gen, "No se pudo abrir el decodificador de v\xC3\xAD" "deo"); return 0; }
    conv = (Conv *)calloc(1, sizeof(Conv));
    if (!conv) { dec->Uninitialize(); WelsDestroyDecoder(dec); fail(gen, "No hay memoria para el canal"); return 0; }
#endif
    conv->gen = gen;
    lock();
    if (gen == s_gen) s_conv = conv;
    unlock();
    // the decoder's output: the same three pointers and info for the whole channel (with threads, OpenH264 keeps
    // their address and a worker fills them in later - ones made again each round were filled behind our back)
    SBufferInfo info;
    unsigned char *dst[3];
    while (gen == s_gen)
    {
        Au au;
        dst[0] = dst[1] = dst[2] = NULL;
        if (GetTickCount() - stAt >= 5000)
        {
            stShown = (int)InterlockedExchange(&conv->shown, 0);
            stLate += (int)InterlockedExchange(&conv->late, 0);
            stConvMs = (DWORD)InterlockedExchange(&conv->convMs, 0);
            {
                int un;
                lock();
                un = conv->unordered;
                conv->unordered = 0;
                unlock();
                if (un) H64_DEBUG("[tv] 5 s: %d pictures came out of order", un);
            }
#if LL_FFMPEG
            {
                // DIAG: the sound
                static u64 playedBefore;
                const u64 played = xb_audio_preview_played();
                float vol, lev;
                int voice;
                xb_audio_preview_diag(&vol, &lev, &voice);
                H64_DEBUG("[tv] sound 5 s: %d frames handed, %d played, volume %d%%, fade %d%%, voice %d, audio %d, paused %d", (int)InterlockedExchange(&s_sndPushed, 0),
                         (int)(played - playedBefore), (int)(vol * 100), (int)(lev * 100), voice, (int)s_audioOn, (int)s_paused);
                playedBefore = played;
            }
            if (s_queueDrops) H64_DEBUG("[tv] 5 s: %d pictures left out at the queue (the decoder behind)", (int)InterlockedExchange(&s_queueDrops, 0));
            H64_DEBUG("[tv] ffmpeg 5 s: %u on the GPU, %u on the CPU; decode %u ms, GPU wait %u ms; the main loop waited %u ms for the device; %d pictures waiting to be decoded",
                     s_ffGpu, s_ffCpu, s_ffDecMs, s_ffWaitMs, (unsigned)InterlockedExchange((volatile LONG *)&g_uiDevWaitMs, 0), s_auCount);
            s_ffGpu = s_ffCpu = s_ffDecMs = s_ffWaitMs = 0;
#endif
            H64_DEBUG("[tv] 5 s: %d decoded (%d ms each, %d with errors), %d shown, %d late, %d left out, %d ms converting each, %d re-timed (%d ms behind the sound)", stDec,
                     stDec ? (int)(stDecMs / stDec) : 0, stErr, stShown, stLate, stDrop + dropped, stShown ? (int)(stConvMs / stShown) : 0, stRetime, (int)vAdj);
            {
                // over a quarter left out or late, twice in a row, 10 s past a start, an ad break or a change of quality
                // (waiting for a key picture there, the pictures count as behind): a lower quality asked for
                const int bad = stDec + stDrop + dropped >= 60 && (stDrop + dropped + stLate) * 4 > stDec + stDrop + dropped;
                if (GetTickCount() - settledAt < 10000) slowRuns = 0;
                else if (!bad) slowRuns = 0;
                else if (++slowRuns >= 2) { InterlockedExchange(&s_tooSlow, 1); slowRuns = 0; settledAt = GetTickCount(); }
            }
            stDec = stShown = stLate = stDrop = dropped = stRetime = stErr = 0;
            stDecMs = stConvMs = 0;
            stAt = GetTickCount();
        }
        if (!au_take(gen, &au)) { Sleep(5); continue; }
        if (au.reset)
        {
            // an ad break: a decoder of its own for what follows (another size; the old one's pictures let go)
#if LL_FFMPEG
            ff_close(&ff);
            ff.gpu = 1;
            if (!ff_open(&ff)) { free(au.data); fail(gen, "No se pudo abrir el decodificador de v\xC3\xAD" "deo"); break; }
        }
        if (0)
        {
#endif
            dec->Uninitialize();
            WelsDestroyDecoder(dec);
            dec = NULL;
            if (WelsCreateDecoder(&dec) || !dec) { free(au.data); fail(gen, "No se pudo abrir el decodificador de v\xC3\xAD" "deo"); break; }
            dec->SetOption(DECODER_OPTION_TRACE_LEVEL, &level);
            dec->SetOption(DECODER_OPTION_TRACE_CALLBACK, &trace);
            {
                int threads = TV_DEC_THREADS;
                dec->SetOption(DECODER_OPTION_NUM_OF_THREADS, &threads);
            }
            if (dec->Initialize(&dp)) { free(au.data); WelsDestroyDecoder(dec); dec = NULL; fail(gen, "No se pudo abrir el decodificador de v\xC3\xAD" "deo"); break; }
        }
        if (au.reset) { keyed = skipped = 0; shownAny = 0; settledAt = GetTickCount(); vAdj = 0; }   // (its size logged again; the times placed
        // anew by the stream's real ones: a re-timing of before no longer holds)
        if (!keyed)
        {
            // until a key picture (those before it have nothing to be made from); a stream with none (open GOPs) after ~3 s
            if (!au.key && ++skipped < 90) { free(au.data); continue; }
            keyed = 1;
        }
        {
            // behind (a picture too big to decode in time: 1080p): the ones nothing refers to left undecoded
            const long long now = clock_ms();
            if (!au.ref && now >= 0 && au.pts + vAdj < now + 60) { free(au.data); dropped++; continue; }
            // the queue growing (the decoder a little slower than the stream: 720p at 30 pictures a second): the ones
            // nothing refers to left out early, a little less fluid but even - not a queue full and cut later
            if (!au.ref && s_auCount > 45) { free(au.data); dropped++; continue; }
            // far behind (a picture too big for the decoder: 1080p films): up to the next key picture still in time,
            // the ones before left undecoded - else every picture decoded came too late to be shown
            if (now >= 0 && au.pts + vAdj < now - 1000 && !au.key) behind = 1;
            if (behind && !(au.key && (now < 0 || au.pts + vAdj >= now - 1000)))
            {
                // (the pictures after a skipped one would be made from what is missing: none until the key one)
                free(au.data);
                dropped++;
                continue;
            }
            behind = 0;
        }
        memset(&info, 0, sizeof(info));
        info.uiInBsTimeStamp = (unsigned long long)au.pts;
        {
            const DWORD t0 = GetTickCount();
#if LL_FFMPEG
            int patch = 0;
            memset(&info, 0, sizeof(info));
            ff_decode(&ff, au.data, au.size, au.pts, dst, &info, &patch);
            const DWORD took = GetTickCount() - t0;
            if (patch)
            {
                // a feature the GPU path does not build yet: plain FFmpeg from the next key picture
                H64_INFO("[tv] ffmpeg: the GPU cannot build this stream, on the CPU from here");
                ff_close(&ff);
                ff.gpu = 0;
                if (!ff_open(&ff)) { free(au.data); fail(gen, "No se pudo abrir el decodificador de v\xC3\xAD" "deo"); break; }
                keyed = skipped = 0;
            }
#else
            const DECODING_STATE st = dec->DecodeFrameNoDelay(au.data, (int)au.size, dst, &info);
            const DWORD took = GetTickCount() - t0;
            if (st != dsErrorFree) stErr++;   // (concealed: parts of the picture guessed - smears)
#endif
            stDecMs += took;
            stDec++;
            if (took > 1000) H64_INFO("[tv] one picture took %u ms to decode", took);
        }
        free(au.data);
        if (info.iBufferStatus != 1 || !dst[0] || !dst[1] || !dst[2]) continue;
        {
            const int w = info.UsrData.sSystemBuffer.iWidth, h = info.UsrData.sSystemBuffer.iHeight;
            const int step = w > TV_OUT_MAX_W ? 2 : 1, ow = (w / step) & ~1, oh = (h / step) & ~1;
            long long pts = (long long)info.uiOutYuvTimeStamp + vAdj;
            long long now = clock_ms();
            InterlockedExchange(&s_videoH, h);
            g_welsNoDeblock = w >= 1000;   // (720p, a channel with nothing smaller: no deblocking - a third of the decoding)
            if (!s_audioOn && now < 0)
            {
                lock();
                s_wallBase = pts;
                s_wallAt = GetTickCount();
                unlock();
                now = pts;
            }
            if (now >= 0 && (pts < now - 1500 || pts > now + 1500) && !s_durMs)   // (a film: the sound and the pictures from one file - never re-timed)
            {
                // far from the sound's clock (an ad break: the pictures' list and the sound's start their times again
                // apart; a long stall): the pictures re-timed to it, from this one
                vAdj += now - pts;
                pts = now;
                stRetime++;
            }
            if (now >= 0 && pts < now - 400)
            {
                // late: not shown - but many in a row (a stream heavier than the console, as Pluto TV's 1216 x 684 after an
                // ad break) re-timed to the clock instead, so the picture goes on at the pace it can (it had frozen)
                stLate++;
                if (++lateRun < 8 || s_durMs > 0 || LL_FFMPEG) continue;   // (a film, or FFmpeg's decoder: never re-timed - the late
                // pictures left out, a key one in time gone to when far behind; the sound stays in step)
                vAdj += now - pts;
                pts = now;
                stRetime++;
            }
            lateRun = 0;
            if (vAdj > 0 && now >= 0 && pts >= now - 100)
            {
                // re-timed later (the pictures fell behind): brought back towards the sound's clock a little each picture -
                // the ones nothing refers to left out meanwhile - else the sound stayed seconds ahead for good
                const long long step = vAdj < 15 ? vAdj : 15;
                vAdj -= step;
                pts -= step;
            }
            // to the converter (it waits for the picture's time; this thread goes on decoding the next ones)
            if (!conv_put(gen, conv, dst, &info, pts)) break;
            if (!shownAny) { shownAny = 1; H64_INFO("[tv] picture %dx%d after %lu ms", w, h, GetTickCount() - s_playAt); InterlockedExchange(&s_reopening, 0); }
        }
    }
    free(buf);
#if LL_FFMPEG
    ff_close(&ff);
    if (ff.f) avcodec_free_frame(&ff.f);
#endif
    if (dec) { dec->Uninitialize(); WelsDestroyDecoder(dec); }
    {
        // the queue taken from the interface (it reads it under the lock), then freed
        int k;
        lock();
        if (s_conv == conv) s_conv = NULL;
        unlock();
        for (k = 0; k < CONV_SLOTS; k++) free(conv->yuv[k]);
        free(conv);
    }
    return 0;
}

// ---- The sound: AAC (ADTS) or MP3 frames from their PES, decoded and handed to the voice ----
enum { AUD_NONE = 0, AUD_AAC, AUD_MP3 };
struct Sound
{
    int codec, rate, ch, open, errors;
    u32 pushed;
    NeAACDecHandle aac;
    mp3dec_t mp3;
    s16 *pcm;
    s16 acc[4096 * 2];   // frames gathered for one of the voice's buffers (one AAC frame alone is ~21 ms)
    u32 accN;
};

static void sound_send(LONG gen, Sound *s)
{
    while (gen == s_gen && s->accN && !xb_audio_preview_push(s->acc, s->accN)) Sleep(5);
    InterlockedExchangeAdd(&s_sndPushed, (LONG)s->accN);
    s->pushed += s->accN;
    s->accN = 0;
}

static void sound_push(LONG gen, Sound *s, const s16 *pcm, u32 frames, int rate, int ch, long long pts)
{
    if (!frames) return;
    if (!s->open || rate != s->rate || ch != s->ch)
    {
        if (xb_audio_preview_open((u32)rate, ch)) { H64_INFO("[tv] the sound's voice did not open (%d Hz, %d ch)", rate, ch); return; }
        H64_INFO("[tv] sound %d Hz, %d ch", rate, ch);
        s->open = 1;
        s->rate = rate;
        s->ch = ch;
        s->accN = 0;
        lock();
        s_clockBase = pts;
        s_clockRate = (u32)rate;
        unlock();
    }
    while (gen == s_gen && frames)
    {
        const u32 n = frames > 4096 - s->accN ? 4096 - s->accN : frames;
        memcpy(s->acc + s->accN * ch, pcm, n * ch * sizeof(s16));
        s->accN += n;
        pcm += n * ch;
        frames -= n;
        if (s->accN == 4096) sound_send(gen, s);
    }
}

static void sound_pes(LONG gen, Sound *s, const u8 *p, u32 size, long long pts)
{
    if (s->codec == AUD_AAC)
    {
        while (size >= 7 && gen == s_gen)
        {
            u32 len;
            NeAACDecFrameInfo fi;
            void *out;
            if (p[0] != 0xFF || (p[1] & 0xF0) != 0xF0) { p++; size--; continue; }   // to the next ADTS frame
            len = ((u32)(p[3] & 3) << 11) | ((u32)p[4] << 3) | (p[5] >> 5);
            if (len < 7 || len > size) break;
            if (!s->aac)
            {
                unsigned long rate = 0;
                unsigned char ch = 0;
                NeAACDecConfigurationPtr cfg;
                s->aac = NeAACDecOpen();
                if (!s->aac) return;
                cfg = NeAACDecGetCurrentConfiguration(s->aac);
                cfg->outputFormat = FAAD_FMT_16BIT;
                cfg->downMatrix = 1;
                NeAACDecSetConfiguration(s->aac, cfg);
                if (NeAACDecInit(s->aac, (unsigned char *)p, len, &rate, &ch) < 0)
                {
                    H64_INFO("[tv] the AAC sound did not set up (%02X %02X %02X %02X)", p[0], p[1], p[2], p[3]);
                    NeAACDecClose(s->aac);
                    s->aac = NULL;
                    return;
                }
                H64_INFO("[tv] AAC: %lu Hz, %u ch", rate, ch);
            }
            memset(&fi, 0, sizeof(fi));
            out = NeAACDecDecode(s->aac, &fi, (unsigned char *)p, len);
            if (fi.error && s->errors++ < 5) H64_INFO("[tv] AAC frame: %s", NeAACDecGetErrorMessage(fi.error));
            if (out && !fi.error && fi.samples && fi.channels)
            {
                const int ch = fi.channels > 2 ? 2 : fi.channels;
                sound_push(gen, s, (const s16 *)out, (u32)(fi.samples / fi.channels), (int)fi.samplerate, ch, pts);
                pts += (long long)(fi.samples / fi.channels) * 1000 / (fi.samplerate ? fi.samplerate : 48000);
            }
            p += len;
            size -= len;
        }
    }
    else if (s->codec == AUD_MP3)
    {
        while (size && gen == s_gen)
        {
            mp3dec_frame_info_t fi;
            const int n = mp3dec_decode_frame(&s->mp3, p, (int)size, s->pcm, &fi);
            if (!fi.frame_bytes) break;
            p += fi.frame_bytes;
            size -= (u32)fi.frame_bytes;
            if (n)
            {
                sound_push(gen, s, s->pcm, (u32)n, fi.hz, fi.channels, pts);
                pts += (long long)n * 1000 / (fi.hz ? fi.hz : 44100);
            }
        }
    }
}

// ---- MPEG-TS: the packets split into their programs' streams ----
struct Pes { u8 *buf; u32 size; long long pts; int on; };
struct Demux
{
    int pmtPid, videoPid, audioPid;
    int noSound;               // the sound comes from a list of its own: this stream's left out
    int disc;                  // an ad break began: the next PTS sets ptsOffset
    long long segAt;           // the real start (ms since 1970) of the segment being split, -1 unknown
    char segClip[64];          // its Pluto TV clip ("" none)
    int segStart;              // its first PTS not seen yet
    long long anchor;          // real time minus stream time, from this stream's first segment (0: not known yet)
    int vreset;                // the next picture's decoder made again (an ad break)
    long long ptsOffset;       // ms added to this stream's times (ad breaks make them start again)
    int noVideo;               // a sound list's stream: only its sound taken
    long long ptsFirst;        // the first PTS seen (90 kHz): the times are from it, in ms
    long long ptsLast;
    Pes video, audio;
    u8 carry[188];
    int carried;
};

// (the times are from the first PTS of either stream, the pictures' or a sound list's of its own: one clock)
static long long s_ptsFirst = -1;
static long long pts_ms(Demux *d, long long pts90)
{
    long long diff, first;
    (void)d;
    lock();
    if (s_ptsFirst < 0) s_ptsFirst = pts90;
    first = s_ptsFirst;
    unlock();
    diff = (pts90 - first) & ((1LL << 33) - 1);   // (the 33-bit counter wraps after 26 h)
    if (diff > (1LL << 32)) diff -= 1LL << 33;
    return diff / 90;
}

// A picture into the queue (its bytes copied), waiting while the queue is full: the stream's reading slows to the decoding.
static int s_dropToKey;          // the queue was full too long: pictures left out up to the next key one

static void au_queue(LONG gen, Au *au, const u8 *bytes)
{
    DWORD waited = 0;
    if (s_dropToKey && !au->key && !au->reset) { InterlockedIncrement(&s_queueDrops); return; }
    s_dropToKey = 0;
    while (gen == s_gen)
    {
        int room;
        lock();
        room = s_auCount < TV_AU_MAX && s_auBytes + au->size < TV_AU_BYTES;
        unlock();
        if (room) break;
        Sleep(10);
        if (s_paused) { waited = 0; continue; }   // (paused: the queue waits, nothing left out)
        waited += 10;
        // the decoder behind: the reading goes on (the sound with it), pictures left out - first the ones nothing refers
        // to, then (still full) up to the next key picture
        if ((waited > 150 && !au->ref && !au->key) || waited > 1500)
        {
            if (au->ref || au->key) s_dropToKey = 1;
            InterlockedIncrement(&s_queueDrops);
            return;
        }
    }
    au->data = (u8 *)malloc(au->size);
    if (au->data && gen == s_gen)
    {
        memcpy(au->data, bytes, au->size);
        lock();
        s_au[(s_auHead + s_auCount) % TV_AU_MAX] = *au;
        s_auCount++;
        s_auBytes += au->size;
        unlock();
    }
    else free(au->data);
}

// Pluto TV's clips on both lists (the pictures' and the sound's): where each one began on the shared clock. The one that
// reaches a clip second starts it where the first one did - each list's own count of real times could differ by
// seconds after an ad break (the pictures left on Pluto's filler while the sound already played the programme).
#define TV_CLIPS 16
static char s_clipId[TV_CLIPS][64];
static long long s_clipMs[TV_CLIPS];
static int s_clipNext;

static long long clip_start(const char *clip, long long ms, int sound)
{
    int i;
    lock();
    for (i = 0; i < TV_CLIPS; i++)
        if (!strcmp(s_clipId[i], clip))
        {
            const long long at = s_clipMs[i];
            unlock();
            if (at != ms) H64_INFO("[tv] clip %.12s: the %s placed with the other list (%+lld ms)", clip, sound ? "sound" : "pictures", at - ms);
            return at;
        }
    strcpy(s_clipId[s_clipNext], clip);
    s_clipMs[s_clipNext] = ms;
    s_clipNext = (s_clipNext + 1) % TV_CLIPS;
    unlock();
    return ms;
}

static void pes_flush(LONG gen, Demux *d, Pes *pe, int video, Sound *snd)
{
    u32 hdr;
    long long pts = -1;
    const u8 *p = pe->buf;
    if (!pe->on || pe->size < 9 || p[0] || p[1] || p[2] != 1) { pe->size = 0; pe->on = 0; return; }
    hdr = 9 + p[8];
    if ((p[7] & 0x80) && pe->size >= 14)
        pts = ((long long)(p[9] & 0x0E) << 29) | ((long long)p[10] << 22) | ((long long)(p[11] & 0xFE) << 14) | ((long long)p[12] << 7) | (p[13] >> 1);
    if (hdr < pe->size)
    {
        long long ms;
        if (pts >= 0 && d->segStart)
        {
            // a segment's first time: the stream's real clock learnt from its first one; after an ad break, the times
            // placed by the segment's real start (the pictures' list and the sound's then agree), else followed on
            const long long raw = pts_ms(d, pts);
            if (d->segAt >= 0 && !d->anchor) d->anchor = d->segAt - (raw + d->ptsOffset);
            if (d->disc)
            {
                d->ptsOffset = d->segAt >= 0 && d->anchor ? d->segAt - d->anchor - raw : d->ptsLast + 33 - raw;
                if (d->segClip[0]) d->ptsOffset = clip_start(d->segClip, raw + d->ptsOffset, d->noVideo) - raw;
            }
            d->disc = 0;
            d->segStart = 0;
        }
        else if (pts >= 0 && d->disc)
        {
            d->ptsOffset = d->ptsLast + 33 - pts_ms(d, pts);
            d->disc = 0;
        }
        ms = pts >= 0 ? pts_ms(d, pts) + d->ptsOffset : d->ptsLast;
        if (pts >= 0) d->ptsLast = ms;
        if (video)
        {
            Au au;
            u32 k;
            au.size = pe->size - hdr;
            au.pts = ms;
            au.key = 0;
            au.ref = 1;
            au.reset = d->vreset;
            d->vreset = 0;
            for (k = 0; k + 4 < au.size; k++)
            {
                // its first slice: a key picture (type 5), or one nothing refers to (nal_ref_idc 0)
                const u8 *q = p + hdr + k;
                if (q[0] || q[1] || q[2] != 1) continue;
                if ((q[3] & 0x1F) == 5) { au.key = 1; break; }
                if ((q[3] & 0x1F) == 1) { au.ref = (q[3] & 0x60) != 0; break; }
            }
            au_queue(gen, &au, p + hdr);
        }
        else sound_pes(gen, snd, p + hdr, pe->size - hdr, ms);
    }
    pe->size = 0;
    pe->on = 0;
}

static void pes_add(Pes *pe, const u8 *p, u32 n)
{
    if (!pe->on || pe->size + n > TV_PES_MAX) return;
    memcpy(pe->buf + pe->size, p, n);
    pe->size += n;
}

static void ts_tables(Demux *d, Sound *snd, const u8 *p, u32 n, int pid)
{
    u32 sec, len, i;
    if (n < 1) return;
    sec = 1 + p[0];   // the pointer field
    if (sec + 8 > n) return;
    p += sec;
    n -= sec;
    len = ((u32)(p[1] & 0x0F) << 8) | p[2];
    if (len + 3 > n) len = n - 3;
    if (pid == 0 && p[0] == 0x00)
    {
        for (i = 8; i + 4 <= len + 3 - 4; i += 4)
        {
            const int prog = (p[i] << 8) | p[i + 1];
            if (prog) { d->pmtPid = ((p[i + 2] & 0x1F) << 8) | p[i + 3]; break; }
        }
    }
    else if (pid == d->pmtPid && p[0] == 0x02 && d->videoPid < 0)
    {
        const u32 info = ((u32)(p[10] & 0x0F) << 8) | p[11];
        for (i = 12 + info; i + 5 <= len + 3 - 4;)
        {
            const int type = p[i], esPid = ((p[i + 1] & 0x1F) << 8) | p[i + 2], esLen = ((p[i + 3] & 0x0F) << 8) | p[i + 4];
            if (type == 0x1B && d->videoPid < 0 && !d->noVideo) d->videoPid = esPid;
            else if (type == 0x0F && d->audioPid < 0 && !d->noSound) { d->audioPid = esPid; snd->codec = AUD_AAC; }
            else if ((type == 0x03 || type == 0x04) && d->audioPid < 0 && !d->noSound) { d->audioPid = esPid; snd->codec = AUD_MP3; }
            i += 5 + esLen;
        }
        H64_INFO("[tv] program: video pid %d, sound pid %d (%s), %lu ms after play", d->videoPid, d->audioPid, snd->codec == AUD_AAC ? "AAC" : snd->codec == AUD_MP3 ? "MP3" : "none", GetTickCount() - s_playAt);
        if (d->audioPid >= 0) InterlockedExchange(&s_audioOn, 1);
        if (d->videoPid < 0) d->videoPid = 0x1FFF + 1;   // (none: not asked again)
    }
}

static void ts_packet(LONG gen, Demux *d, Sound *snd, const u8 *pk)
{
    const int pusi = pk[1] & 0x40, pid = ((pk[1] & 0x1F) << 8) | pk[2], afc = (pk[3] >> 4) & 3;
    u32 off = 4;
    if (!(afc & 1)) return;
    if (afc & 2) off += 1 + pk[4];
    if (off >= 188) return;
    if (pid == 0 || pid == d->pmtPid) { if (pusi) ts_tables(d, snd, pk + off, 188 - off, pid); return; }
    if (pid == d->videoPid || pid == d->audioPid)
    {
        Pes *pe = pid == d->videoPid ? &d->video : &d->audio;
        if (pusi)
        {
            pes_flush(gen, d, pe, pid == d->videoPid, snd);
            pe->on = 1;
        }
        pes_add(pe, pk + off, 188 - off);
    }
}

// Bytes of the stream: whole packets split (a packet cut between two reads kept for the next).
static void ts_feed(LONG gen, Demux *d, Sound *snd, const u8 *p, u32 n)
{
    while (n && gen == s_gen)
    {
        if (d->carried)
        {
            const u32 k = 188 - d->carried < n ? 188 - d->carried : n;
            memcpy(d->carry + d->carried, p, k);
            d->carried += k;
            p += k;
            n -= k;
            if (d->carried == 188) { if (d->carry[0] == 0x47) ts_packet(gen, d, snd, d->carry); d->carried = 0; }
            continue;
        }
        if (p[0] != 0x47) { p++; n--; continue; }   // to the next sync byte
        if (n < 188) { memcpy(d->carry, p, n); d->carried = n; return; }
        ts_packet(gen, d, snd, p);
        p += 188;
        n -= 188;
    }
}

// ---- Fetching: whole small files (the playlists), the stream as it comes ----
static int read_all(const char *url, char **text, u32 *len, char *final = NULL, int finalSize = 0)
{
    NetStreamInfo info;
    NetStream *ns = NetStreamOpen(url, &info);
    if (ns && final && info.url[0]) { strncpy(final, info.url, finalSize - 1); final[finalSize - 1] = 0; }
    char *buf;
    u32 n = 0, cap = 64 * 1024;
    *text = NULL;
    *len = 0;
    if (!ns) return 0;
    buf = (char *)malloc(cap + 1);
    while (buf)
    {
        int r;
        if (n == cap)
        {
            char *more;
            if (cap >= TV_TEXT_MAX) break;
            cap *= 2;
            more = (char *)realloc(buf, cap + 1);
            if (!more) break;
            buf = more;
        }
        r = NetStreamRead(ns, buf + n, (int)(cap - n));
        if (r <= 0) break;
        n += (u32)r;
    }
    NetStreamClose(ns);
    if (!buf) return 0;
    buf[n] = 0;
    *text = buf;
    *len = n;
    return 1;
}

// `uri` as a whole address, from the playlist's `base` when it is relative.
static void url_join(const char *base, const char *uri, char *out, int size)
{
    if (!_strnicmp(uri, "http://", 7) || !_strnicmp(uri, "https://", 8)) { _snprintf(out, size - 1, "%s", uri); out[size - 1] = 0; return; }
    if (uri[0] == '/')
    {
        const char *h = strstr(base, "://");
        const char *e = h ? strchr(h + 3, '/') : NULL;
        const int n = e ? (int)(e - base) : (int)strlen(base);
        _snprintf(out, size - 1, "%.*s%s", n, base, uri);
    }
    else
    {
        const char *q = strchr(base, '?');
        int n = q ? (int)(q - base) : (int)strlen(base);
        while (n > 0 && base[n - 1] != '/') n--;
        _snprintf(out, size - 1, "%.*s%s", n, base, uri);
    }
    out[size - 1] = 0;
}

// The next line of `text` (from *p) without its end; 0 at the end.
static int next_line(const char **p, char *out, int size)
{
    const char *s = *p, *e;
    int n;
    if (!*s) return 0;
    e = s + strcspn(s, "\r\n");
    n = (int)(e - s) < size - 1 ? (int)(e - s) : size - 1;
    memcpy(out, s, n);
    out[n] = 0;
    while (*e == '\r' || *e == '\n') e++;
    *p = e;
    return 1;
}

// The tallest picture and the highest rate a channel starts with (FFmpeg with x360hw: 1080p in time).
#if LL_FFMPEG
#define TV_START_H 720                  // (FFmpeg with x360hw: 720p ~34 ms a picture; 1080p ~72 ms, too slow)
#define TV_START_BW 4500000
#else
#define TV_START_H 576
#define TV_START_BW 2400000
#endif
// A master playlist's variant to start with: the tallest picture up to 576 lines, else the smallest; without sizes,
// the best up to ~2.4 Mbps (Pluto TV's 854 x 480: OpenH264 does not keep up with 720p here). The quality goes down
// from there when the console does not keep up (s_tooSlow).
// The master list's usable variants, lowest bandwidth first, and the one playing (under the lock): the quality goes
// down one when the console cannot keep up (s_tooSlow, set by the picture's thread).
#define TV_VARIANTS 8
static char s_var[TV_VARIANTS][4096];   // (Pluto TV's run near 2,500 characters)
static int s_varBw[TV_VARIANTS], s_varN, s_varAt;

static void variant_keep(const char *url, int bw)
{
    int i, k;
    if (s_varN == TV_VARIANTS || strlen(url) >= sizeof(s_var[0])) return;
    for (i = 0; i < s_varN && s_varBw[i] <= bw; i++) {}
    for (k = s_varN; k > i; k--) { strcpy(s_var[k], s_var[k - 1]); s_varBw[k] = s_varBw[k - 1]; }
    strcpy(s_var[i], url);
    s_varBw[i] = bw;
    s_varN++;
}

static int pick_variant(const char *text, const char *base, char *out, int size, char *group, int groupSize)
{
    const char *p = text;
    char line[4096], grp[64];
    int best = -1, bestBw = 0, bad = 0, h = 0, bw = 0, inf = 0, found = 0;
    group[0] = grp[0] = 0;
    lock();
    s_varN = 0;
    unlock();
    while (next_line(&p, line, sizeof(line)))
    {
        if (!strncmp(line, "#EXT-X-STREAM-INF:", 18))
        {
            const char *r = strstr(line, "RESOLUTION="), *b = strstr(line, "BANDWIDTH="), *c = strstr(line, "CODECS=");
            h = r ? atoi(strchr(r, 'x') ? strchr(r, 'x') + 1 : r) : 0;
            bw = b ? atoi(b + 10) : 0;
            bad = c && !strstr(c, "avc1") && (strstr(c, "hvc1") || strstr(c, "hev1") || strstr(c, "av01") || strstr(c, "vp09"));
            {
                const char *a = strstr(line, "AUDIO=\"");
                int n = 0;
                grp[0] = 0;
                if (a) for (a += 7; *a && *a != '"' && n < (int)sizeof(grp) - 1; a++) grp[n++] = *a;
                grp[n] = 0;
            }
            inf = 1;
        }
        else if (inf && line[0] && line[0] != '#')
        {
            int better;
            inf = 0;
            if (bad) continue;
            {
                static char abs[4096];
                url_join(base, line, abs, sizeof(abs));
                lock();
                variant_keep(abs, bw);
                unlock();
            }
            if (best < 0) better = 1;
            else if (h && best && (h <= TV_START_H) != (best <= TV_START_H)) better = h <= TV_START_H;
            else if (h && best) better = h <= TV_START_H ? h > best || (h == best && bw < bestBw) : h < best;
            else better = (bw <= TV_START_BW) != (bestBw <= TV_START_BW) ? bw <= TV_START_BW : bw <= TV_START_BW ? bw > bestBw : bw < bestBw;
            if (better) { best = h; bestBw = bw; url_join(base, line, out, size); found = 1; strncpy(group, grp, groupSize - 1); group[groupSize - 1] = 0; }
        }
    }
    return found;
}

// The sound list of `group` (#EXT-X-MEDIA:TYPE=AUDIO): its default one, else the first; 0 when there is none.
static int sound_list(const char *text, const char *base, const char *group, char *out, int size)
{
    const char *p = text;
    char line[4096], want[80], first[4096];
    int found = 0;
    first[0] = 0;
    if (!group[0]) return 0;
    _snprintf(want, sizeof(want) - 1, "GROUP-ID=\"%s\"", group);
    want[sizeof(want) - 1] = 0;
    while (next_line(&p, line, sizeof(line)))
    {
        const char *u;
        char uri[4096];
        int n = 0;
        if (strncmp(line, "#EXT-X-MEDIA:", 13) || !strstr(line, "TYPE=AUDIO") || !strstr(line, want) || !(u = strstr(line, "URI=\""))) continue;
        for (u += 5; *u && *u != '"' && n < (int)sizeof(uri) - 1; u++) uri[n++] = *u;
        uri[n] = 0;
        if (!first[0]) url_join(base, uri, first, sizeof(first));
        if (strstr(line, "DEFAULT=YES")) { url_join(base, uri, out, size); found = 1; break; }
    }
    if (!found && first[0]) { _snprintf(out, size - 1, "%s", first); out[size - 1] = 0; found = 1; }
    return found;
}

struct Seg { char url[1024], key[1024]; long long seq; int disc, enc; unsigned char iv[16]; float dur; long long at; };   // dur: #EXTINF's seconds; at: its real start (ms since 1970, -1 unknown)   // disc: after #EXT-X-DISCONTINUITY (an ad break); enc: AES-128 with key/iv
static char s_soundUrl[4096];
static void hls_run(LONG gen, const char *media, char *text, Demux *d, Sound *snd, int main);
static DWORD WINAPI sound_thread(LPVOID param);

// "2026-12-11T06:55:18.179+0100" (or ...Z, or +01:00) as ms since 1970; -1 when it is not one.
static long long iso_ms(const char *t)
{
    int y, mo, d, hh, mi;
    double sec;
    long long days, ms;
    const char *z;
    if (sscanf(t, "%d-%d-%dT%d:%d:%lf", &y, &mo, &d, &hh, &mi, &sec) != 6) return -1;
    // days from 1970-01-01 (civil calendar)
    y -= mo <= 2;
    {
        const long long era = (y >= 0 ? y : y - 399) / 400, yoe = y - era * 400;
        const long long doy = (153 * (mo + (mo > 2 ? -3 : 9)) + 2) / 5 + d - 1, doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
        days = era * 146097 + doe - 719468;
    }
    ms = days * 86400000LL + hh * 3600000LL + mi * 60000LL + (long long)(sec * 1000);
    // the zone after the time (the date has dashes of its own: looked for past it)
    z = strchr(t + 10, '+') ? strchr(t + 10, '+') : strchr(t + 10, 'Z') ? strchr(t + 10, 'Z') : strrchr(t + 10, '-');
    if (z && (*z == '+' || *z == '-'))
    {
        int oh = 0, om = 0;
        if (sscanf(z + 1, "%2d:%2d", &oh, &om) < 2) sscanf(z + 1, "%2d%2d", &oh, &om);
        ms -= (*z == '+' ? 1 : -1) * (oh * 3600000LL + om * 60000LL);
    }
    return ms;
}

static int media_list(const char *text, const char *base, Seg *segs, int max, int *target, int *ended, const char **why)
{
    const char *p = text;
    char line[4096], abs[1024], key[1024];
    unsigned char iv[16];
    long long seq = 0;
    int n = 0, disc = 0, enc = 0, haveIv = 0;
    float dur = 0;
    long long at = -1;   // the real time of the next segment (#EXT-X-PROGRAM-DATE-TIME, then the lengths added)
    key[0] = 0;
    *target = 6;
    *ended = 0;
    while (next_line(&p, line, sizeof(line)))
    {
        if (!strncmp(line, "#EXT-X-TARGETDURATION:", 22)) *target = atoi(line + 22);
        else if (!strncmp(line, "#EXTINF:", 8)) dur = (float)atof(line + 8);
        else if (!strncmp(line, "#EXT-X-PROGRAM-DATE-TIME:", 25)) at = iso_ms(line + 25);
        else if (!strncmp(line, "#EXT-X-MEDIA-SEQUENCE:", 22)) seq = _atoi64(line + 22);
        else if (!strncmp(line, "#EXT-X-ENDLIST", 14)) *ended = 1;
        else if (!strncmp(line, "#EXT-X-DISCONTINUITY", 20) && strncmp(line, "#EXT-X-DISCONTINUITY-SEQUENCE", 29)) disc = 1;
        else if (!strncmp(line, "#EXT-X-KEY:", 11))
        {
            // AES-128 (the whole segment, CBC; its key at URI, the IV given or the segment's number); others refused
            const char *u = strstr(line, "URI=\""), *v = strstr(line, "IV=0x");
            int k;
            if (strstr(line, "METHOD=NONE")) { enc = 0; continue; }
            if (!strstr(line, "METHOD=AES-128") || !u) { *why = "Este canal est\xC3\xA1 cifrado (no se puede ver aqu\xC3\xAD)"; return -1; }
            for (u += 5, k = 0; *u && *u != '"' && k < (int)sizeof(abs) - 1; u++) abs[k++] = *u;
            abs[k] = 0;
            url_join(base, abs, key, sizeof(key));
            haveIv = 0;
            if (v)
            {
                char hex[3] = { 0, 0, 0 };
                for (v += 5, k = 0; k < 16 && v[0] && v[1]; k++, v += 2) { hex[0] = v[0]; hex[1] = v[1]; iv[k] = (unsigned char)strtoul(hex, NULL, 16); }
                haveIv = k == 16;
            }
            enc = 1;
        }
        else if (!strncmp(line, "#EXT-X-MAP:", 11)) { *why = "Este canal usa un formato que LAIKA Launch no lee"; return -1; }
        else if (line[0] && line[0] != '#')
        {
            url_join(base, line, abs, sizeof(abs));
            if (n < max)
            {
                Seg *g = &segs[n++];
                strcpy(g->url, abs);
                g->dur = dur;
                g->at = at;
                g->seq = seq;
                g->disc = disc;
                g->enc = enc;
                if (enc)
                {
                    int k;
                    strcpy(g->key, key);
                    if (haveIv) memcpy(g->iv, iv, 16);
                    else for (memset(g->iv, 0, 16), k = 0; k < 8; k++) g->iv[15 - k] = (unsigned char)(seq >> (8 * k));
                }
            }
            disc = 0;
            seq++;
            if (at >= 0) at += (long long)(dur * 1000);
        }
    }
    if (*target <= 0) *target = 6;
    return n;
}

// A stream read and split until it ends (or the channel changes).
static int play_stream(LONG gen, NetStream *ns, Demux *d, Sound *snd, const u8 *first, u32 firstLen)
{
    u8 *buf = (u8 *)malloc(32 * 1024);   // (its own: the pictures' and a sound list's threads read at once)
    int any = 0;
    if (!buf) return 0;
    if (firstLen) ts_feed(gen, d, snd, first, firstLen);
    while (gen == s_gen)
    {
        const int r = NetStreamRead(ns, buf, sizeof(buf));
        if (r <= 0) break;
        any = 1;
        ts_feed(gen, d, snd, buf, (u32)r);
    }
    free(buf);
    return any;
}


// ---- Films: an MP4 read by parts ----
static u32 be16(const u8 *p) { return ((u32)p[0] << 8) | p[1]; }
static u32 be32(const u8 *p) { return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3]; }

// The first box of `type` in [p, end): its payload and that payload's size; NULL when there is none (LAIKA 64's).
static const u8 *box_find(const u8 *p, const u8 *end, const char *type, u32 *size)
{
    while (end - p >= 8)
    {
        u32 n = be32(p), head = 8;
        if (n == 1)
        {
            if (end - p < 16 || be32(p + 8)) return NULL;
            n = be32(p + 12);
            head = 16;
        }
        else if (n == 0) n = (u32)(end - p);
        if (n < head || n > (u32)(end - p)) return NULL;
        if (!memcmp(p + 4, type, 4)) { *size = n - head; return p + head; }
        p += n;
    }
    return NULL;
}

// A track: each sample's place, size, time (ms, presentation) and whether it is a key one.
struct Mp4Track { u32 n, *off, *size, *ms; u8 *key; };
struct Mp4
{
    Mp4Track v, a;
    const u8 *avcc, *asc;
    u32 avccSize, ascSize, lenSize;
    int aac;
    long long durMs;
    u8 params[1024];   // the SPS and PPS as start-coded NALs (before each key picture)
    u32 paramsSize;
};

static void mp4_free(Mp4 *m)
{
    Mp4Track *t[2] = { &m->v, &m->a };
    int i;
    for (i = 0; i < 2; i++) { free(t[i]->off); free(t[i]->size); free(t[i]->ms); free(t[i]->key); }
}

static int mp4_samples(Mp4Track *t, const u8 *stbl, u32 nStbl, u32 timescale, int video)
{
    const u8 *end = stbl + nStbl, *stsz, *stsc, *stco, *stts, *ctts, *stss;
    u32 nStsz, nStsc, nStco, nStts, nCtts = 0, nStss = 0, i, chunks, runs, run = 0, sample = 0, fixed, co64 = 0;
    stsz = box_find(stbl, end, "stsz", &nStsz);
    stsc = box_find(stbl, end, "stsc", &nStsc);
    stco = box_find(stbl, end, "stco", &nStco);
    if (!stco) { stco = box_find(stbl, end, "co64", &nStco); co64 = 1; }
    stts = box_find(stbl, end, "stts", &nStts);
    ctts = video ? box_find(stbl, end, "ctts", &nCtts) : NULL;
    stss = video ? box_find(stbl, end, "stss", &nStss) : NULL;
    if (!stsz || !stsc || !stco || !stts || nStsz < 12 || nStsc < 8 || nStco < 8 || nStts < 8 || !timescale) return 0;
    fixed = be32(stsz + 4);
    t->n = be32(stsz + 8);
    runs = be32(stsc + 4);
    chunks = be32(stco + 4);
    if (!t->n || t->n > 2000000 || (!fixed && (nStsz - 12) / 4 < t->n)) return 0;
    if (!runs || (nStsc - 8) / 12 < runs || (nStco - 8) / (co64 ? 8 : 4) < chunks) return 0;
    t->off = (u32 *)malloc(t->n * 4);
    t->size = (u32 *)malloc(t->n * 4);
    t->ms = (u32 *)malloc(t->n * 4);
    t->key = (u8 *)malloc(t->n);
    if (!t->off || !t->size || !t->ms || !t->key) return 0;
    for (i = 0; i < t->n; i++) { t->size[i] = fixed ? fixed : be32(stsz + 12 + 4 * i); t->key[i] = !stss; }
    for (i = 0; i < chunks && sample < t->n; i++)
    {
        u32 per, k, off;
        while (run + 1 < runs && be32(stsc + 8 + 12 * (run + 1)) <= i + 1) run++;
        per = be32(stsc + 8 + 12 * run + 4);
        if (co64) { if (be32(stco + 8 + 8 * i)) return 0; off = be32(stco + 8 + 8 * i + 4); }
        else off = be32(stco + 8 + 4 * i);
        for (k = 0; k < per && sample < t->n; k++, sample++) { t->off[sample] = off; off += t->size[sample]; }
    }
    if (sample != t->n) return 0;
    {
        // the times: decoding times from stts, plus ctts's offsets (pictures shown in another order)
        u32 entries = be32(stts + 4), e, cE = ctts && nCtts >= 8 ? be32(ctts + 4) : 0, cAt = 0, cLeft = 0;
        unsigned long long dts = 0;
        int cOff = 0;
        sample = 0;
        for (e = 0; e < entries && 8 + 8 * e + 8 <= nStts; e++)
        {
            u32 count = be32(stts + 8 + 8 * e), delta = be32(stts + 12 + 8 * e), k;
            for (k = 0; k < count && sample < t->n; k++, sample++)
            {
                if (cE && !cLeft && cAt < cE && 8 + 8 * cAt + 8 <= nCtts)
                {
                    cLeft = be32(ctts + 8 + 8 * cAt);
                    cOff = (int)be32(ctts + 12 + 8 * cAt);
                    cAt++;
                }
                t->ms[sample] = (u32)(((long long)dts + (cLeft ? cOff : 0)) * 1000 / timescale);
                if (cLeft) cLeft--;
                dts += delta;
            }
        }
        for (; sample < t->n; sample++) t->ms[sample] = sample ? t->ms[sample - 1] : 0;
    }
    if (stss && nStss >= 8)
        for (i = 0; i < be32(stss + 4) && 8 + 4 * i + 4 <= nStss; i++)
        {
            const u32 k = be32(stss + 8 + 4 * i);
            if (k >= 1 && k <= t->n) t->key[k - 1] = 1;
        }
    return 1;
}

static const u8 *desc_len(const u8 *p, const u8 *end, u32 *len)
{
    int k;
    *len = 0;
    for (k = 0; k < 4 && p < end; k++)
    {
        u8 c = *p++;
        *len = (*len << 7) | (c & 0x7Fu);
        if (!(c & 0x80)) return *len <= (u32)(end - p) ? p : NULL;
    }
    return NULL;
}

// "esds": an AAC track's AudioSpecificConfig.
static int mp4_esds(Mp4 *m, const u8 *p, u32 size)
{
    const u8 *end = p + size;
    u32 len;
    u8 flags;
    if (size < 4) return 0;
    p += 4;
    if (p >= end || *p++ != 0x03 || !(p = desc_len(p, end, &len)) || len < 3) return 0;
    end = p + len;
    p += 2;
    flags = *p++;
    if (flags & 0x80) p += 2;
    if (flags & 0x40) { if (p >= end) return 0; p += 1 + *p; }
    if (flags & 0x20) p += 2;
    if (p >= end || *p++ != 0x04 || !(p = desc_len(p, end, &len)) || len < 13) return 0;
    if (p[0] != 0x40 && p[0] != 0x66 && p[0] != 0x67 && p[0] != 0x68) return 0;
    end = p + len;
    p += 13;
    if (p >= end || *p++ != 0x05 || !(p = desc_len(p, end, &len)) || len < 2) return 0;
    m->asc = p;
    m->ascSize = len;
    m->aac = 1;
    return 1;
}

static u32 put_nal(u8 *out, const u8 *nal, u32 size)
{
    out[0] = out[1] = out[2] = 0;
    out[3] = 1;
    memcpy(out + 4, nal, size);
    return size + 4;
}

// The "moov": its H.264 track (needed) and its AAC one; the film's length.
static int mp4_read(Mp4 *m, const u8 *moov, u32 nMoov)
{
    const u8 *trak, *p, *mvhd;
    u32 nTrak, nMvhd;
    memset(m, 0, sizeof(*m));
    if ((mvhd = box_find(moov, moov + nMoov, "mvhd", &nMvhd)) != NULL && nMvhd >= 20)
    {
        const u32 ts = mvhd[0] == 1 ? be32(mvhd + 20) : be32(mvhd + 12);
        const long long du = mvhd[0] == 1 ? (((long long)be32(mvhd + 24)) << 32 | be32(mvhd + 28)) : be32(mvhd + 16);
        if (ts) m->durMs = du * 1000 / ts;
    }
    for (p = moov; (trak = box_find(p, moov + nMoov, "trak", &nTrak)) != NULL; p = trak + nTrak)
    {
        const u8 *mdia, *hdlr, *mdhd, *minf, *stbl, *stsd, *entry;
        u32 nMdia, nHdlr, nMdhd, nMinf, nStbl, nStsd, timescale = 0;
        int video, audio;
        if (!(mdia = box_find(trak, trak + nTrak, "mdia", &nMdia))) continue;
        if (!(hdlr = box_find(mdia, mdia + nMdia, "hdlr", &nHdlr)) || nHdlr < 12) continue;
        video = !memcmp(hdlr + 8, "vide", 4) && !m->v.n;
        audio = !memcmp(hdlr + 8, "soun", 4) && !m->a.n;
        if (!video && !audio) continue;
        mdhd = box_find(mdia, mdia + nMdia, "mdhd", &nMdhd);
        if (mdhd && mdhd[0] == 0 && nMdhd >= 20) timescale = be32(mdhd + 12);
        else if (mdhd && mdhd[0] == 1 && nMdhd >= 32) timescale = be32(mdhd + 20);
        minf = box_find(mdia, mdia + nMdia, "minf", &nMinf);
        stbl = minf ? box_find(minf, minf + nMinf, "stbl", &nStbl) : NULL;
        stsd = stbl ? box_find(stbl, stbl + nStbl, "stsd", &nStsd) : NULL;
        if (!stsd || nStsd < 16) continue;
        entry = stsd + 8;
        if (video)
        {
            if (nStsd < 8 + 86 || be32(entry) > nStsd - 8 || (memcmp(entry + 4, "avc1", 4) && memcmp(entry + 4, "avc3", 4))) continue;
            m->avcc = box_find(entry + 86, entry + be32(entry), "avcC", &m->avccSize);
            if (!m->avcc || m->avccSize < 7 || m->avcc[0] != 1) continue;
            m->lenSize = (m->avcc[4] & 3u) + 1;
            if (!mp4_samples(&m->v, stbl, nStbl, timescale, 1)) return 0;
        }
        else
        {
            const u8 *esds;
            u32 nEsds, version;
            if (nStsd < 8 + 36 || be32(entry) > nStsd - 8 || memcmp(entry + 4, "mp4a", 4)) continue;
            version = be16(entry + 16);
            esds = box_find(entry + 36 + (version == 1 ? 16 : version == 2 ? 36 : 0), entry + be32(entry), "esds", &nEsds);
            if (!esds || !mp4_esds(m, esds, nEsds) || !mp4_samples(&m->a, stbl, nStbl, timescale, 0)) { m->aac = 0; m->a.n = 0; continue; }
        }
    }
    if (!m->v.n) return 0;
    {
        // the SPS and PPS of avcC, start-coded
        const u8 *q = m->avcc + 5, *e = m->avcc + m->avccSize;
        u32 set, count, size;
        for (set = 0; set < 2 && q < e; set++)
        {
            count = set ? *q : (*q & 0x1Fu);
            q++;
            for (; count && e - q >= 2; count--)
            {
                size = be16(q);
                q += 2;
                if (size > (u32)(e - q) || m->paramsSize + size + 4 > sizeof(m->params)) break;
                m->paramsSize += put_nal(m->params + m->paramsSize, q, size);
                q += size;
            }
        }
    }
    return 1;
}

// Bytes from a stream, exactly `n` of them (from `pre` first): 1 when they all came.
struct Reader { NetStream *ns; const u8 *pre; int preLen; long long pos; };
static int rd(Reader *r, u8 *out, u32 n)
{
    while (n)
    {
        int got;
        if (r->preLen > 0)
        {
            got = (int)n < r->preLen ? (int)n : r->preLen;
            if (out) memcpy(out, r->pre, got);
            r->pre += got;
            r->preLen -= got;
        }
        else
        {
            u8 skip[4096];
            got = NetStreamRead(r->ns, out ? out : skip, out ? (int)n : (int)(n < sizeof(skip) ? n : sizeof(skip)));
            if (got <= 0) return 0;
        }
        if (out) out += got;
        n -= (u32)got;
        r->pos += got;
    }
    return 1;
}

// A film: its index found (at the start, or after its data: read from there), then its samples from s_seekMs on.
static int mp4_play(LONG gen, const char *url, NetStream *ns0, const u8 *head, int headLen, long long total, Sound *snd)
{
    Reader r;
    u8 *moov = NULL, hdr[16], *buf = NULL;
    u32 nMoov = 0, bufCap = 0;
    Mp4 m;
    int ok = 0;
    u32 iv, ia;
    r.ns = ns0;
    r.pre = head;
    r.preLen = headLen;
    r.pos = 0;
    // the top boxes in order, to "moov"
    for (;;)
    {
        long long size;
        u32 hl = 8;
        if (!rd(&r, hdr, 8)) break;
        size = be32(hdr);
        if (size == 1) { if (!rd(&r, hdr + 8, 8)) break; size = ((long long)be32(hdr + 8) << 32) | be32(hdr + 12); hl = 16; }
        if (size < hl) break;
        if (!memcmp(hdr + 4, "moov", 4))
        {
            if (size - hl > 64 * 1024 * 1024) break;
            nMoov = (u32)(size - hl);
            moov = (u8 *)malloc(nMoov);
            if (!moov || !rd(&r, moov, nMoov)) { free(moov); moov = NULL; }
            break;
        }
        if (size - hl > 1024 * 1024)
        {
            // the data before the index: the rest of the file asked from after it
            const long long next = r.pos + (size - hl);
            NetStreamInfo info;
            if (r.ns != ns0) NetStreamClose(r.ns);
            r.ns = NetStreamOpen(url, &info, next);
            r.preLen = 0;
            r.pos = next;
            if (!r.ns) break;
        }
        else if (!rd(&r, NULL, (u32)(size - hl))) break;
    }
    if (r.ns != ns0 && r.ns) NetStreamClose(r.ns);
    if (!moov) { fail(gen, "Este v\xC3\xAD" "deo no se puede leer"); return 0; }
    if (!mp4_read(&m, moov, nMoov)) { free(moov); mp4_free(&m); fail(gen, "Este v\xC3\xAD" "deo usa un formato que LAIKA Launch no lee"); return 0; }
    InterlockedExchange64((volatile LONG64 *)&s_durMs, m.durMs);
    // where to start: the key picture at or before s_seekMs, the sound from its time
    {
        u32 k, best = 0;
        for (k = 0; k < m.v.n; k++) if (m.v.key[k] && m.v.ms[k] <= (u32)s_seekMs) best = k;
        iv = best;
    }
    for (ia = 0; ia < m.a.n && m.a.ms[ia] < m.v.ms[iv]; ia++) {}
    if (m.aac && m.a.n)
    {
        unsigned long rate = 0;
        unsigned char ch = 0;
        NeAACDecConfigurationPtr cfg;
        snd->aac = NeAACDecOpen();
        if (snd->aac)
        {
            cfg = NeAACDecGetCurrentConfiguration(snd->aac);
            cfg->outputFormat = FAAD_FMT_16BIT;
            cfg->downMatrix = 1;
            NeAACDecSetConfiguration(snd->aac, cfg);
            if (NeAACDecInit2(snd->aac, (unsigned char *)m.asc, m.ascSize, &rate, &ch) < 0) { NeAACDecClose(snd->aac); snd->aac = NULL; }
        }
        InterlockedExchange(&s_audioOn, snd->aac != NULL);
    }
    H64_INFO("[tv] film: %u pictures, %u sound frames, %lld s, from %lld s", m.v.n, m.a.n, m.durMs / 1000, (long long)m.v.ms[iv] / 1000);
    {
        // the samples in the file's order from the first one needed
        const long long from = (long long)(ia < m.a.n && m.a.off[ia] < m.v.off[iv] ? m.a.off[ia] : m.v.off[iv]);
        NetStreamInfo info;
        int retries = 0;
        r.ns = NetStreamOpen(url, &info, from);
        r.preLen = 0;
        r.pos = from;
        (void)total;
        while (gen == s_gen && (iv < m.v.n || ia < m.a.n))
        {
            const int video = ia >= m.a.n || (iv < m.v.n && m.v.off[iv] <= m.a.off[ia]);
            const u32 off = video ? m.v.off[iv] : m.a.off[ia], size = video ? m.v.size[iv] : m.a.size[ia];
            if ((long long)off < r.pos) { if (video) iv++; else ia++; continue; }   // (behind: left)
            if (off - r.pos > 4 * 1024 * 1024 || !r.ns)
            {
                if (r.ns) NetStreamClose(r.ns);
                r.ns = NetStreamOpen(url, &info, off);
                r.pos = off;
                if (!r.ns && gen == s_gen && ++retries <= 6) { H64_INFO("[tv] film: no answer at %lld MB, asked again", off >> 20); Sleep(1000); continue; }
                if (!r.ns) break;
            }
            if (size + m.paramsSize * 2 + 64 > bufCap)
            {
                free(buf);
                bufCap = size * 2 + m.paramsSize * 2 + 4096;
                buf = (u8 *)malloc(bufCap);
                if (!buf) break;
            }
            if (!rd(&r, NULL, (u32)(off - r.pos)) || !rd(&r, buf, size))
            {
                // the connection ended (the server's, a time-out): asked again from this sample, as many times as needed
                // in a row (6)
                if (gen != s_gen || ++retries > 6) break;
                H64_INFO("[tv] film: the connection ended at %lld MB, asked again from there", (long long)off >> 20);
                NetStreamClose(r.ns);
                r.ns = NULL;
                r.preLen = 0;
                r.pos = off;   // (this sample read again whole)
                continue;
            }
            retries = 0;
            if (video)
            {
                // the sample's NALs start-coded (the SPS and PPS before a key one), into the queue
                static u8 *ann;
                static u32 annCap;
                const u8 *q = buf, *e = buf + size;
                u32 n = 0, k, len;
                Au au;
                if (size * 2 + m.paramsSize + 64 > annCap) { free(ann); annCap = size * 2 + m.paramsSize + 65536; ann = (u8 *)malloc(annCap); }
                if (!ann) break;
                if (m.v.key[iv]) { memcpy(ann, m.params, m.paramsSize); n = m.paramsSize; }
                au.ref = 1;
                au.key = m.v.key[iv];
                au.reset = 0;
                while ((u32)(e - q) >= m.lenSize)
                {
                    for (len = 0, k = 0; k < m.lenSize; k++) len = (len << 8) | *q++;
                    if (len > (u32)(e - q) || n + len + 4 > annCap) break;
                    if ((q[0] & 0x1F) == 1 && n == (m.v.key[iv] ? m.paramsSize : 0)) au.ref = (q[0] & 0x60) != 0;
                    n += put_nal(ann + n, q, len);
                    q += len;
                }
                au.size = n;
                au.pts = m.v.ms[iv];
                if (n) au_queue(gen, &au, ann);
                iv++;
            }
            else
            {
                if (snd->aac)
                {
                    NeAACDecFrameInfo fi;
                    void *out;
                    memset(&fi, 0, sizeof(fi));
                    out = NeAACDecDecode(snd->aac, &fi, buf, size);
                    if (out && !fi.error && fi.samples && fi.channels)
                    {
                        sound_push(gen, snd, (const s16 *)out, (u32)(fi.samples / fi.channels), (int)fi.samplerate, fi.channels > 2 ? 2 : fi.channels, m.a.ms[ia]);
                        snd->errors = 0;
                    }
                    else if (fi.error && (++snd->errors == 1 || snd->errors == 40))
                    {
                        H64_INFO("[tv] film sound frame %u: %s (%u ch, %lu Hz)", ia, NeAACDecGetErrorMessage(fi.error), fi.channels, fi.samplerate);
                        if (snd->errors == 40 && !snd->open)
                        {
                            // never decoded: the film without its sound (the pictures on the wall clock), not frozen
                            NeAACDecClose(snd->aac);
                            snd->aac = NULL;
                            InterlockedExchange(&s_audioOn, 0);
                        }
                    }
                }
                ia++;
            }
        }
        if (r.ns) NetStreamClose(r.ns);
        ok = iv >= m.v.n;
        if (!ok && gen == s_gen)
        {
            H64_INFO("[tv] film: reading stopped at picture %u of %u", iv, m.v.n);
            fail(gen, "Se perdi\xC3\xB3 la conexi\xC3\xB3n con Internet Archive");
        }
    }
    free(buf);
    free(moov);
    mp4_free(&m);
    return ok;
}

// ---- Films: Matroska (MKV) ----
#define MKV_SEGMENT 0x18538067u
#define MKV_CLUSTER 0x1F43B675u
#define MKV_UNKNOWN (-1LL)

// An element's ID (its length marker kept, as the specification writes them) and size from the stream.
static int mkv_head(Reader *r, u32 *id, long long *size)
{
    u8 c[8];
    int len = 1, k;
    u32 m = 0x80;
    long long v;
    if (!rd(r, c, 1)) return 0;
    while (len <= 4 && !(c[0] & m)) { m >>= 1; len++; }
    if (len > 4) return 0;
    *id = c[0];
    for (k = 1; k < len; k++) { if (!rd(r, c + k, 1)) return 0; *id = (*id << 8) | c[k]; }
    if (!rd(r, c, 1)) return 0;
    for (len = 1, m = 0x80; len <= 8 && !(c[0] & m); m >>= 1) len++;
    if (len > 8) return 0;
    v = c[0] & (m - 1);
    {
        int ones = v == (long long)(m - 1);
        for (k = 1; k < len; k++)
        {
            if (!rd(r, c + k, 1)) return 0;
            v = (v << 8) | c[k];
            if (c[k] != 0xFF) ones = 0;
        }
        *size = ones ? MKV_UNKNOWN : v;
    }
    return 1;
}

// The same from memory: the element at *p (before end), its data and size; 0 at the end or broken.
static int mkv_mem(const u8 **p, const u8 *end, u32 *id, const u8 **data, u32 *size)
{
    const u8 *q = *p;
    int len, k;
    u32 m;
    unsigned long long v;
    if (q >= end) return 0;
    for (len = 1, m = 0x80; len <= 4 && !(q[0] & m); m >>= 1) len++;
    if (len > 4 || end - q < len) return 0;
    for (*id = 0, k = 0; k < len; k++) *id = (*id << 8) | q[k];
    q += len;
    if (q >= end) return 0;
    for (len = 1, m = 0x80; len <= 8 && !(q[0] & m); m >>= 1) len++;
    if (len > 8 || end - q < len) return 0;
    for (v = q[0] & (m - 1), k = 1; k < len; k++) v = (v << 8) | q[k];
    q += len;
    if (v > (unsigned long long)(end - q)) v = (unsigned long long)(end - q);   // (unknown or cut: to the end)
    *data = q;
    *size = (u32)v;
    *p = q + v;
    return 1;
}

static unsigned long long mkv_uint(const u8 *d, u32 n)
{
    unsigned long long v = 0;
    while (n--) v = (v << 8) | *d++;
    return v;
}

static double mkv_float(const u8 *d, u32 n)
{
    if (n == 4) { union { u32 i; float f; } u; u.i = (u32)mkv_uint(d, 4); return u.f; }
    if (n == 8) { union { unsigned long long i; double f; } u; u.i = mkv_uint(d, 8); return u.f; }
    return 0;
}

// A lacing size as an EBML number: its value and length (0 broken).
static int mkv_vint(const u8 *q, const u8 *end, long long *v, int sign)
{
    int len, k;
    u32 m;
    if (q >= end) return 0;
    for (len = 1, m = 0x80; len <= 8 && !(q[0] & m); m >>= 1) len++;
    if (len > 8 || end - q < len) return 0;
    for (*v = q[0] & (m - 1), k = 1; k < len; k++) *v = (*v << 8) | q[k];
    if (sign) *v -= (1LL << (7 * len - 1)) - 1;
    return len;
}

struct MkvTrack
{
    int num, video, audio;    // its number; 1 the H.264 picture, 1 an MP3 / AAC sound
    int aac;
    const u8 *priv;           // CodecPrivate (avcC, or AAC's AudioSpecificConfig)
    u32 privN;
    u8 strip[32];             // header stripping: the bytes taken off each frame
    u32 stripN;
    int bad;                  // compressed in a way not read (zlib)
};

struct Mkv
{
    long long segData, cuesAt, durMs;
    double scale;             // ms per timecode
    MkvTrack v, a;
    u8 params[1024];          // the SPS and PPS of avcC, start-coded
    u32 paramsSize, lenSize;
    long long cueMs[4096], cuePos[4096];
    int cueN;
    long long clusterTc;
    u8 *ann;
    u32 annCap;
};

static void mkv_track(Mkv *k, const u8 *p, const u8 *end)
{
    MkvTrack t;
    u32 id, n;
    const u8 *d;
    char codec[48];
    int type = 0;
    memset(&t, 0, sizeof(t));
    codec[0] = 0;
    while (mkv_mem(&p, end, &id, &d, &n))
    {
        if (id == 0xD7) t.num = (int)mkv_uint(d, n);
        else if (id == 0x83) type = (int)mkv_uint(d, n);
        else if (id == 0x86 && n < sizeof(codec)) { memcpy(codec, d, n); codec[n] = 0; }
        else if (id == 0x63A2) { t.priv = d; t.privN = n; }
        else if (id == 0x6D80)
        {
            // ContentEncodings > ContentEncoding > ContentCompression: algorithm 3 (header stripping) read, others not
            const u8 *e1 = d, *e1end = d + n, *d2, *d3, *d4;
            u32 i2, n2, i3, n3, i4, n4;
            while (mkv_mem(&e1, e1end, &i2, &d2, &n2))
            {
                const u8 *e2 = d2, *e2end = d2 + n2;
                while (i2 == 0x6240 && mkv_mem(&e2, e2end, &i3, &d3, &n3))
                {
                    const u8 *e3 = d3, *e3end = d3 + n3;
                    int algo = 0;
                    if (i3 != 0x5034) continue;
                    while (mkv_mem(&e3, e3end, &i4, &d4, &n4))
                    {
                        if (i4 == 0x4254) algo = (int)mkv_uint(d4, n4);
                        else if (i4 == 0x4255 && n4 <= sizeof(t.strip)) { memcpy(t.strip, d4, n4); t.stripN = n4; }
                    }
                    if (algo != 3) t.bad = 1;
                }
            }
        }
    }
    if (type == 1 && !k->v.num && (!strcmp(codec, "V_MPEG4/ISO/AVC")) && !t.bad) { t.video = 1; k->v = t; }
    else if (type == 2 && !k->a.num && !t.bad && (!strncmp(codec, "A_MPEG/L3", 9) || !strncmp(codec, "A_MPEG/L2", 9) || !strncmp(codec, "A_AAC", 5)))
    {
        t.audio = 1;
        t.aac = !strncmp(codec, "A_AAC", 5);
        k->a = t;
    }
    H64_INFO("[tv] mkv track %d: %s%s", t.num, codec, t.bad ? " (compressed: not read)" : "");
}

// The top elements before the first cluster that matter, read from memory.
static void mkv_top(Mkv *k, u32 id, const u8 *d, u32 n)
{
    const u8 *p = d, *end = d + n, *e;
    u32 i, m;
    if (id == 0x1549A966)   // Info: the timecode's scale, the length
    {
        double dur = 0;
        while (mkv_mem(&p, end, &i, &e, &m))
        {
            if (i == 0x2AD7B1) k->scale = (double)mkv_uint(e, m) / 1000000.0;
            else if (i == 0x4489) dur = mkv_float(e, m);
        }
        k->durMs = (long long)(dur * k->scale);
    }
    else if (id == 0x1654AE6B)   // Tracks
    {
        while (mkv_mem(&p, end, &i, &e, &m)) if (i == 0xAE) mkv_track(k, e, e + m);
    }
    else if (id == 0x114D9B74)   // SeekHead: where the Cues are
    {
        while (mkv_mem(&p, end, &i, &e, &m))
        {
            const u8 *q = e, *qe = e + m, *f;
            u32 j, fn;
            unsigned long long sid = 0, pos = 0;
            if (i != 0x4DBB) continue;
            while (mkv_mem(&q, qe, &j, &f, &fn))
            {
                if (j == 0x53AB) sid = mkv_uint(f, fn);
                else if (j == 0x53AC) pos = mkv_uint(f, fn);
            }
            if (sid == 0x1C53BB6B) k->cuesAt = k->segData + (long long)pos;
        }
    }
    else if (id == 0x1C53BB6B)   // Cues: the clusters' times and places (the video's)
    {
        while (mkv_mem(&p, end, &i, &e, &m) && k->cueN < 4096)
        {
            const u8 *q = e, *qe = e + m, *f;
            u32 j, fn;
            long long t = -1, pos = -1;
            if (i != 0xBB) continue;
            while (mkv_mem(&q, qe, &j, &f, &fn))
            {
                if (j == 0xB3) t = (long long)mkv_uint(f, fn);
                else if (j == 0xB7)
                {
                    const u8 *r2 = f, *r2e = f + fn, *g;
                    u32 l, gn;
                    while (mkv_mem(&r2, r2e, &l, &g, &gn)) if (l == 0xF1 && pos < 0) pos = (long long)mkv_uint(g, gn);
                }
            }
            if (t >= 0 && pos >= 0)
            {
                k->cueMs[k->cueN] = (long long)(t * k->scale);
                k->cuePos[k->cueN] = k->segData + pos;
                k->cueN++;
            }
        }
    }
}

// The avcC's SPS and PPS start-coded, its NAL length size.
static int mkv_avcc(Mkv *k)
{
    const u8 *q = k->v.priv + 5, *e = k->v.priv + k->v.privN;
    u32 set, count, size;
    if (!k->v.priv || k->v.privN < 7 || k->v.priv[0] != 1) return 0;
    k->lenSize = (k->v.priv[4] & 3u) + 1;
    for (set = 0; set < 2 && q < e; set++)
    {
        count = set ? *q : (*q & 0x1Fu);
        q++;
        for (; count && e - q >= 2; count--)
        {
            size = be16(q);
            q += 2;
            if (size > (u32)(e - q) || k->paramsSize + size + 4 > sizeof(k->params)) break;
            k->paramsSize += put_nal(k->params + k->paramsSize, q, size);
            q += size;
        }
    }
    return k->paramsSize > 0;
}

// One frame of the picture: its NALs start-coded (the SPS and PPS before a key one) into the queue.
static void mkv_video(LONG gen, Mkv *k, const u8 *f, u32 n, long long ms)
{
    static u8 joined[64];
    const u8 *q, *e;
    u32 o = 0, len, j;
    int key = 0, ref = 1, first = 1;
    Au au;
    if (n + k->v.stripN + k->paramsSize + 64 > k->annCap / 2)
    {
        free(k->ann);
        k->annCap = (n + k->v.stripN + k->paramsSize) * 2 + 65536;
        k->ann = (u8 *)malloc(k->annCap);
        if (!k->ann) { k->annCap = 0; return; }
    }
    if (k->v.stripN)
    {
        // header stripping: the bytes put back in front
        u8 *whole = k->ann + k->annCap / 2;
        memcpy(whole, k->v.strip, k->v.stripN);
        memcpy(whole + k->v.stripN, f, n);
        f = whole;
        n += k->v.stripN;
    }
    (void)joined;
    // first what it is (a key picture: an IDR slice; referred to or not: its first slice's nal_ref_idc), then its NALs
    for (q = f, e = f + n; (u32)(e - q) >= k->lenSize; q += len)
    {
        for (len = 0, j = 0; j < k->lenSize; j++) len = (len << 8) | *q++;
        if (len > (u32)(e - q) || !len) break;
        if ((q[0] & 0x1F) == 5) key = 1;
        if (((q[0] & 0x1F) == 1 || (q[0] & 0x1F) == 5) && first) { ref = (q[0] & 0x60) != 0; first = 0; }
    }
    if (key) { memcpy(k->ann, k->params, k->paramsSize); o = k->paramsSize; }
    for (q = f; (u32)(e - q) >= k->lenSize; q += len)
    {
        for (len = 0, j = 0; j < k->lenSize; j++) len = (len << 8) | *q++;
        if (len > (u32)(e - q) || !len || o + len + 4 > k->annCap / 2) break;
        o += put_nal(k->ann + o, q, len);
    }
    if (!o) return;
    au.data = NULL;
    au.size = o;
    au.pts = ms;
    au.key = key;
    au.ref = ref;
    au.reset = 0;
    au_queue(gen, &au, k->ann);
}

// A block (SimpleBlock, or a BlockGroup's Block): its track, time and frames (lacing undone).
static void mkv_block(LONG gen, Mkv *k, const u8 *p, u32 n, Sound *snd)
{
    const u8 *end = p + n;
    long long track, rel;
    int len, lacing, frames = 1, i;
    u32 sizes[256];
    long long ms;
    if (!(len = mkv_vint(p, end, &track, 0)) || end - p < len + 3) return;
    p += len;
    rel = (short)((p[0] << 8) | p[1]);
    lacing = (p[2] >> 1) & 3;
    p += 3;
    ms = (long long)((k->clusterTc + rel) * k->scale);
    if (track != k->v.num && track != k->a.num) return;
    if (lacing)
    {
        long long total = 0;
        if (p >= end) return;
        frames = *p++ + 1;
        if (lacing == 1)   // Xiph
        {
            for (i = 0; i < frames - 1; i++)
            {
                u32 sz = 0;
                while (p < end && *p == 255) { sz += 255; p++; }
                if (p >= end) return;
                sz += *p++;
                sizes[i] = sz;
                total += sz;
            }
        }
        else if (lacing == 3)   // EBML
        {
            long long sz, d;
            if (!(len = mkv_vint(p, end, &sz, 0))) return;
            p += len;
            sizes[0] = (u32)sz;
            total = sz;
            for (i = 1; i < frames - 1; i++)
            {
                if (!(len = mkv_vint(p, end, &d, 1))) return;
                p += len;
                sz += d;
                sizes[i] = (u32)sz;
                total += sz;
            }
        }
        else   // fixed
        {
            for (i = 0; i < frames - 1; i++) sizes[i] = (u32)((end - p) / frames);
            total = (long long)sizes[0] * (frames - 1);
        }
        if (total > end - p) return;
        sizes[frames - 1] = (u32)((end - p) - total);
    }
    else sizes[0] = (u32)(end - p);
    for (i = 0; i < frames && gen == s_gen; i++)
    {
        if (track == k->v.num) mkv_video(gen, k, p, sizes[i], ms);
        else if (!k->a.aac) sound_pes(gen, snd, p, sizes[i], ms);   // (MP3: its frames as they come)
        else if (snd->aac)
        {
            NeAACDecFrameInfo fi;
            void *out;
            memset(&fi, 0, sizeof(fi));
            out = NeAACDecDecode(snd->aac, &fi, (unsigned char *)p, sizes[i]);
            if (out && !fi.error && fi.samples && fi.channels)
            {
                sound_push(gen, snd, (const s16 *)out, (u32)(fi.samples / fi.channels), (int)fi.samplerate, fi.channels > 2 ? 2 : fi.channels, ms);
                ms += (long long)(fi.samples / fi.channels) * 1000 / (fi.samplerate ? fi.samplerate : 48000);
            }
        }
        p += sizes[i];
    }
}

static int mkv_play(LONG gen, const char *url, NetStream *ns0, const u8 *head, int headLen, Sound *snd)
{
    static Mkv k;
    Reader r;
    u32 id;
    long long size, firstCluster = -1;
    u8 *buf = NULL;
    u32 bufCap = 0;
    int ok = 0, inSegment = 0;
    NetStreamInfo info;
    memset(&k, 0, sizeof(k));
    k.scale = 1.0;
    k.cuesAt = -1;
    r.ns = ns0;
    r.pre = head;
    r.preLen = headLen;
    r.pos = 0;
    // the top: the EBML header, the Segment, its elements up to the first cluster
    while (gen == s_gen && mkv_head(&r, &id, &size))
    {
        if (id == MKV_SEGMENT) { inSegment = 1; k.segData = r.pos; continue; }
        if (id == MKV_CLUSTER) { firstCluster = r.pos; break; }
        if (size == MKV_UNKNOWN) break;
        if (inSegment && (id == 0x1549A966 || id == 0x1654AE6B || id == 0x114D9B74 || id == 0x1C53BB6B) && size < 16 * 1024 * 1024)
        {
            u8 *d = (u8 *)malloc((size_t)size + 1);
            if (!d || !rd(&r, d, (u32)size)) { free(d); break; }
            mkv_top(&k, id, d, (u32)size);
            if (id == 0x1654AE6B)
            {
                // (the tracks' CodecPrivate point into it: kept)
                static u8 *tracks;
                free(tracks);
                tracks = d;
            }
            else free(d);
        }
        else if (size > 4 * 1024 * 1024)
        {
            // big (attachments: fonts): the rest asked from after it
            const long long next = r.pos + size;
            if (r.ns != ns0) NetStreamClose(r.ns);
            r.ns = NetStreamOpen(url, &info, next);
            r.preLen = 0;
            r.pos = next;
            if (!r.ns) break;
        }
        else if (!rd(&r, NULL, (u32)size)) break;
    }
    if (firstCluster < 0 || !k.v.num || !mkv_avcc(&k))
    {
        if (r.ns != ns0 && r.ns) NetStreamClose(r.ns);
        fail(gen, k.v.num || firstCluster < 0 ? "Este v\xC3\xAD" "deo no se puede leer" : "Este v\xC3\xAD" "deo usa un formato que LAIKA Launch no lee");
        return 0;
    }
    InterlockedExchange64((volatile LONG64 *)&s_durMs, k.durMs);
    // the sound
    if (k.a.num && k.a.aac && k.a.priv)
    {
        unsigned long rate = 0;
        unsigned char ch = 0;
        NeAACDecConfigurationPtr cfg;
        snd->aac = NeAACDecOpen();
        if (snd->aac)
        {
            cfg = NeAACDecGetCurrentConfiguration(snd->aac);
            cfg->outputFormat = FAAD_FMT_16BIT;
            cfg->downMatrix = 1;
            NeAACDecSetConfiguration(snd->aac, cfg);
            if (NeAACDecInit2(snd->aac, (unsigned char *)k.a.priv, k.a.privN, &rate, &ch) < 0) { NeAACDecClose(snd->aac); snd->aac = NULL; }
        }
    }
    else if (k.a.num && !k.a.aac) snd->codec = AUD_MP3;
    InterlockedExchange(&s_audioOn, (k.a.num && (snd->aac || snd->codec == AUD_MP3)) ? 1 : 0);
    H64_INFO("[tv] mkv: %lld s, %d cues, sound %s", k.durMs / 1000, k.cueN, !k.a.num ? "none read" : k.a.aac ? "AAC" : "MP3");
    if (s_seekMs > 0)
    {
        // going to a time: the cluster of the last cue before it (the Cues read from where the SeekHead says)
        long long at = -1;
        int i;
        if (!k.cueN && k.cuesAt > 0)
        {
            Reader c;
            u32 cid;
            long long csize;
            c.ns = NetStreamOpen(url, &info, k.cuesAt);
            c.pre = NULL;
            c.preLen = 0;
            c.pos = k.cuesAt;
            if (c.ns && mkv_head(&c, &cid, &csize) && cid == 0x1C53BB6B && csize > 0 && csize < 16 * 1024 * 1024)
            {
                u8 *d = (u8 *)malloc((size_t)csize);
                if (d && rd(&c, d, (u32)csize)) mkv_top(&k, cid, d, (u32)csize);
                free(d);
            }
            if (c.ns) NetStreamClose(c.ns);
        }
        for (i = 0; i < k.cueN; i++) if (k.cueMs[i] <= s_seekMs) at = k.cuePos[i];
        if (at > 0)
        {
            if (r.ns != ns0) NetStreamClose(r.ns);
            r.ns = NetStreamOpen(url, &info, at);
            r.preLen = 0;
            r.pos = at;
            if (!r.ns) { fail(gen, "Se perdi\xC3\xB3 la conexi\xC3\xB3n"); return 0; }
            if (!mkv_head(&r, &id, &size) || id != MKV_CLUSTER) { fail(gen, "Este v\xC3\xAD" "deo no se puede leer"); return 0; }
        }
    }
    // the clusters, their blocks in order
    while (gen == s_gen && mkv_head(&r, &id, &size))
    {
        if (id == MKV_CLUSTER || id == MKV_SEGMENT) continue;   // (entered)
        if (size == MKV_UNKNOWN) break;
        if (id == 0xE7 && size <= 8)   // the cluster's timecode
        {
            u8 t[8];
            if (!rd(&r, t, (u32)size)) break;
            k.clusterTc = (long long)mkv_uint(t, (u32)size);
            continue;
        }
        if ((id == 0xA3 || id == 0xA0) && size < 16 * 1024 * 1024)
        {
            if ((u32)size > bufCap)
            {
                free(buf);
                bufCap = (u32)size * 2 + 65536;
                buf = (u8 *)malloc(bufCap);
                if (!buf) break;
            }
            if (!rd(&r, buf, (u32)size)) break;
            if (id == 0xA3) mkv_block(gen, &k, buf, (u32)size, snd);
            else
            {
                // a BlockGroup: its Block
                const u8 *q = buf, *d;
                u32 i2, n2;
                while (mkv_mem(&q, buf + size, &i2, &d, &n2)) if (i2 == 0xA1) mkv_block(gen, &k, d, n2, snd);
            }
            continue;
        }
        if (size > 4 * 1024 * 1024)
        {
            const long long next = r.pos + size;
            if (r.ns != ns0) NetStreamClose(r.ns);
            r.ns = NetStreamOpen(url, &info, next);
            r.preLen = 0;
            r.pos = next;
            if (!r.ns) break;
        }
        else if (!rd(&r, NULL, (u32)size)) break;
    }
    ok = gen == s_gen;   // (the stream's end)
    if (r.ns != ns0 && r.ns) NetStreamClose(r.ns);
    free(buf);
    free(k.ann);
    return ok;
}

static DWORD WINAPI stream_thread(LPVOID param)
{
    const LONG gen = (LONG)(INT_PTR)param;
    char url[4096], media[4096], sound[4096], group[64];
    int fastLists = 0;   // a reopening: media and sound already the known lists
    char *text = NULL;
    u32 len = 0;
    Demux d;
    Sound snd;
    const char *why = NULL;
    HANDLE vt;
    lock();
    strcpy(url, s_url);
    unlock();
    memset(&d, 0, sizeof(d));
    memset(&snd, 0, sizeof(snd));
    d.pmtPid = d.videoPid = d.audioPid = -1;
    d.ptsFirst = -1;
    d.video.buf = (u8 *)malloc(TV_PES_MAX);
    d.audio.buf = (u8 *)malloc(TV_PES_MAX);
    snd.pcm = (s16 *)malloc(MINIMP3_MAX_SAMPLES_PER_FRAME * sizeof(s16));
    mp3dec_init(&snd.mp3);
    if (!d.video.buf || !d.audio.buf || !snd.pcm) { fail(gen, "No hay memoria para el canal"); goto done; }
    if (!NetStart(0)) { fail(gen, "Sin conexi\xC3\xB3n a internet"); goto done; }
    vt = CreateThread(NULL, 256 * 1024, video_thread, (LPVOID)(INT_PTR)gen, CREATE_SUSPENDED, NULL);
    if (!vt) { fail(gen, "No se pudo abrir el decodificador de v\xC3\xAD" "deo"); goto done; }
    XSetThreadProcessor(vt, 2);
    ResumeThread(vt);
    CloseHandle(vt);
    if (InterlockedExchange(&s_fast, 0) && s_lastVar[0])
    {
        // a reopening after an ad break: the variant and the sound list known - straight to the segments
        lock();
        strcpy(media, s_lastVar);
        strcpy(sound, s_lastSnd);
        unlock();
        H64_INFO("[tv] reopening: straight to %s", media);
        if (read_all(media, &text, &len, media, sizeof(media)))
        {
            fastLists = 1;
            goto have_lists;
        }
        H64_INFO("[tv] reopening: the variant did not answer, from the start");
    }
    {
        // what the address is: a playlist (#EXTM3U) or the stream itself (MPEG-TS packets)
        NetStreamInfo info;
        NetStream *ns = NetStreamOpen(url, &info);
        u8 head[8192];
        int n = 0, r;
        if (!ns) { fail(gen, "El canal no responde"); goto done; }
        if (info.url[0]) strcpy(url, info.url);   // (redirected: the playlist's relative addresses are from there)
        while (n < 8 && (r = NetStreamRead(ns, head + n, (int)sizeof(head) - n)) > 0) n += r;
        if (n >= 4 && head[0] == 0x1A && head[1] == 0x45 && head[2] == 0xDF && head[3] == 0xA3)
        {
            // a Matroska film (MKV)
            H64_INFO("[tv] an MKV film (%lld MB)", info.total >> 20);
            if (mkv_play(gen, url, ns, head, n, &snd) && gen == s_gen)
            {
                while (gen == s_gen && (s_auCount || (s_conv && s_conv->count > 1))) Sleep(100);
                Sleep(1500);
                fail(gen, "Fin");
            }
            NetStreamClose(ns);
            goto done;
        }
        if (n >= 8 && !memcmp(head + 4, "ftyp", 4))
        {
            // a film (MP4): read by parts from its index
            H64_INFO("[tv] a film (%lld MB)", info.total >> 20);
            if (mp4_play(gen, url, ns, head, n, info.total, &snd) && gen == s_gen)
            {
                // to the end: what is queued played, then over
                while (gen == s_gen && (s_auCount || (s_conv && s_conv->count > 1))) Sleep(100);
                Sleep(1500);
                fail(gen, "Fin");
            }
            NetStreamClose(ns);
            goto done;
        }
        if (n >= 7 && !memcmp(head, "#EXTM3U", 7))
        {
            u32 cap = 256 * 1024;
            text = (char *)malloc(cap + 1);
            if (text)
            {
                memcpy(text, head, n);
                len = (u32)n;
                while (len < cap && (r = NetStreamRead(ns, text + len, (int)(cap - len))) > 0) len += (u32)r;
                text[len] = 0;
            }
            NetStreamClose(ns);
        }
        else
        {
            H64_INFO("[tv] a stream (%s)", info.type);
            if (!play_stream(gen, ns, &d, &snd, head, (u32)n)) fail(gen, "El canal no env\xC3\xAD" "a nada");
            NetStreamClose(ns);
            if (gen == s_gen && s_state != TV_FAILED) fail(gen, "El canal termin\xC3\xB3");
            goto done;
        }
    }
    if (!text) { fail(gen, "El canal no responde"); goto done; }
have_lists:
    if (fastLists) goto known;   // (a reopening: its lists set at the start)
    strcpy(media, url);
    sound[0] = 0;
    if (strstr(text, "#EXT-X-STREAM-INF"))
    {
        if (!pick_variant(text, url, media, sizeof(media), group, sizeof(group))) { fail(gen, "Este canal usa un formato que LAIKA Launch no lee"); goto done; }
        {
            // where the one picked is among the variants (the quality may go down from it)
            int i;
            lock();
            s_varAt = -1;
            for (i = 0; i < s_varN; i++) if (!strcmp(s_var[i], media)) s_varAt = i;
            unlock();
        }
        if (!sound_list(text, url, group, sound, sizeof(sound))) sound[0] = 0;
        free(text);
        text = NULL;
        H64_INFO("[tv] variant %s (%lu ms after play)", media, GetTickCount() - s_playAt);
        if (!read_all(media, &text, &len, media, sizeof(media))) { fail(gen, "El canal no responde"); goto done; }
    }
    lock();
    strcpy(s_lastVar, media);
    strcpy(s_lastSnd, sound);
    unlock();
known:
    if (sound[0])
    {
        // the sound a list of its own: read beside the pictures (this stream's own sound left out)
        HANDLE at;
        d.noSound = 1;
        lock();
        strcpy(s_soundUrl, sound);
        unlock();
        at = CreateThread(NULL, 256 * 1024, sound_thread, (LPVOID)(INT_PTR)gen, CREATE_SUSPENDED, NULL);
        if (at) { XSetThreadProcessor(at, 4); ResumeThread(at); CloseHandle(at); }
        H64_INFO("[tv] sound list %s", sound);
    }
    hls_run(gen, media, text, &d, &snd, 1);
    text = NULL;
done:
    free(text);
    free(d.video.buf);
    free(d.audio.buf);
    free(snd.pcm);
    if (snd.aac) NeAACDecClose(snd.aac);
    return 0;
}

// A media list's segments one after another (a live list asked again for the new ones) until it ends or the channel
// changes; `text` its first reading (freed here). `main`: its failures are the channel's (a sound list's only logged).
#define TV_AHEAD 3   // segments fetched ahead (~18 s of 6 s ones)
struct Fetch
{
    LONG gen;
    int main;
    char media[4096];
    char *text;               // the list's first reading (the fetcher frees it)
    u8 *buf[TV_AHEAD];
    u32 len[TV_AHEAD];
    int disc[TV_AHEAD];
    float dur[TV_AHEAD];
    long long at[TV_AHEAD];
    char clip[TV_AHEAD][64];
    int head, count;          // under the lock
    volatile LONG done;       // the fetcher has ended (nothing more comes)
    int logged;               // the first segments' times written to the log
};

// Pluto TV's clips: ".../clip/<id>_<name>/..." in a segment's address, URL-encoded in the sound list's ("...p(%2F658_pluto
// %2Fclip%2F<id>_<name>%2F..."); "" when it has none (other channels).
static void seg_clip(const char *url, char *out, int size)
{
    const char *p = strstr(url, "/clip/");
    int n = 0, skip = 6;
    out[0] = 0;
    if (!p) { p = strstr(url, "%2Fclip%2F"); skip = 10; }
    if (!p) return;
    for (p += skip; *p && *p != '/' && *p != '?' && *p != '%' && n < size - 1; p++) out[n++] = *p;
    out[n] = 0;
}

// The ad breaks: the clip played over 45 s is the programme (after a break Pluto TV often goes on with another clip of
// it); while another one plays, an ad break.
static volatile LONG s_adBreak;
static DWORD s_adAt;   // when the break began
static volatile LONG s_reopenAsk;   // the programme back after a break: the channel to be opened again (picture_due)
static volatile long long s_startAt = -1;   // the real time the pictures' list starts at (the sound's list starts there too)
static char s_mainClip[64], s_curClip[64];
static float s_curSecs;

static void ad_follow(LONG gen, const char *clip, float dur)
{
    if (gen != s_gen || !clip[0]) return;
    if (strcmp(clip, s_curClip)) { strcpy(s_curClip, clip); s_curSecs = 0; }
    s_curSecs += dur > 0 ? dur : 5;
    if (s_curSecs >= 45 && strcmp(s_mainClip, s_curClip)) strcpy(s_mainClip, s_curClip);   // (ads and bumpers: 5-30 s each)
    {
        const LONG ad = s_mainClip[0] && strcmp(s_curClip, s_mainClip) != 0;
        if (InterlockedExchange(&s_adBreak, ad) != ad)
        {
            H64_INFO("[tv] %s", ad ? "ad break" : "the programme again");
            if (ad) s_adAt = GetTickCount();
            // the programme back after a break: the channel opened again (as closing and opening it by hand: the
            // pictures and the sound start together from the live edge - after a break they could stay apart)
            else InterlockedExchange(&s_reopenAsk, 1);
        }
    }
}

// Said for ~2 s when a break begins, then gone (its start is known while the segment is read, seconds before it shows:
// a notice the whole break went out of step with the picture).
int TvAdBreak(void) { return s_started && s_state == TV_PLAYING && s_adBreak && GetTickCount() - s_adAt < 2500; }

// A segment whole into memory (NULL when it did not come).
static u8 *fetch_whole(LONG gen, const char *url, u32 *len)
{
    NetStreamInfo info;
    NetStream *ns = NetStreamOpen(url, &info);
    u8 *buf;
    u32 cap = 1024 * 1024, n = 0;
    *len = 0;
    if (!ns) { H64_INFO("[tv] segment did not open (%d)", info.status); return NULL; }
    buf = (u8 *)malloc(cap);
    while (buf && gen == s_gen)
    {
        int r;
        if (n == cap)
        {
            u8 *more;
            if (cap >= 32 * 1024 * 1024 || !(more = (u8 *)realloc(buf, cap * 2))) break;
            buf = more;
            cap *= 2;
        }
        if ((r = NetStreamRead(ns, buf + n, (int)(cap - n))) <= 0) break;
        n += (u32)r;
    }
    NetStreamClose(ns);
    if (!buf || !n || gen != s_gen) { free(buf); return NULL; }
    *len = n;
    return buf;
}

// An AES-128 segment opened: its key (fetched once per address), CBC from the IV, the padding taken off.
static int decrypt(LONG gen, const Seg *g, u8 *data, u32 *len, char *keyUrl, unsigned char *keyBytes)
{
    br_aes_big_cbcdec_keys ctx;
    unsigned char iv[16];
    u32 pad;
    if (strcmp(keyUrl, g->key))
    {
        u32 klen = 0;
        u8 *k = fetch_whole(gen, g->key, &klen);
        if (!k || klen != 16) { free(k); H64_INFO("[tv] the segment's key did not come (%u bytes)", klen); return 0; }
        memcpy(keyBytes, k, 16);
        free(k);
        strcpy(keyUrl, g->key);
    }
    if (*len < 16 || (*len & 15)) return 0;
    memcpy(iv, g->iv, 16);
    br_aes_big_cbcdec_init(&ctx, keyBytes, 16);
    br_aes_big_cbcdec_run(&ctx, iv, data, *len);
    pad = data[*len - 1];
    if (pad >= 1 && pad <= 16) *len -= pad;
    return 1;
}

static DWORD WINAPI fetch_thread(LPVOID param)
{
    Fetch *f = (Fetch *)param;
    const LONG gen = f->gen;
    Seg *segs = (Seg *)malloc(TV_SEGMENTS * sizeof(Seg));
    char *text = f->text, keyUrl[1024];
    int switched = 0;   // the quality went down: the next segment starts like an ad break's
    unsigned char keyBytes[16];
    keyUrl[0] = 0;
    const char *why = NULL;
    u32 len = 0;
    f->text = NULL;
    if (!segs) { free(text); InterlockedExchange(&f->done, 1); return 0; }
    {
        long long next = -1;
        int misses = 0;
        while (gen == s_gen)
        {
            int target, ended, n, i, played = 0;
            n = media_list(text, f->media, segs, TV_SEGMENTS, &target, &ended, &why);
            if (n < 0) { if (f->main) fail(gen, why); else H64_INFO("[tv] sound list: %s", why); break; }
            if (next < 0 && n)
            {
                // where to start: live, three from the end - a sound list of its own where the pictures' list starts by
                // the real clock (#EXT-X-PROGRAM-DATE-TIME: the two lists' ends are not the same moment, and one could
                // begin in an ad break's filler while the other was in the programme)
                int at = ended ? 0 : n > 3 ? n - 3 : 0;
                if (f->main) { if (segs[at].at >= 0) s_startAt = segs[at].at; }
                else if (segs[0].at >= 0)
                {
                    int k;
                    for (k = 0; k < 60 && s_startAt < 0 && gen == s_gen; k++) Sleep(50);   // (the pictures' list read first: up to 3 s)
                    if (s_startAt >= 0)
                    {
                        for (k = 0; k < n && segs[k].at + (long long)(segs[k].dur * 1000) <= s_startAt; k++) {}
                        at = k < n ? k : n - 1;
                    }
                }
                next = segs[at].seq;
            }
            for (i = 0; i < n && gen == s_gen; i++)
            {
                u8 *seg;
                u32 segLen;
                DWORD t0;
                if (segs[i].seq < next) continue;
                next = segs[i].seq + 1;
                t0 = GetTickCount();
                seg = fetch_whole(gen, segs[i].url, &segLen);
                if (f->main && f->logged < 4)
                {
                    // the first ones: how long a channel takes to start, piece by piece
                    f->logged++;
                    H64_DEBUG("[tv] segment %d: %u KB, %.1f s of video, in %lu ms (%lu ms after play)", f->logged, seg ? segLen >> 10 : 0,
                             segs[i].dur, GetTickCount() - t0, GetTickCount() - s_playAt);
                }
                if (!seg) continue;
                if (segs[i].enc && !decrypt(gen, &segs[i], seg, &segLen, keyUrl, keyBytes)) { free(seg); continue; }
                played = 1;
                // waiting for room (the splitting goes at the sound's pace)
                for (;;)
                {
                    int room;
                    lock();
                    room = f->count < TV_AHEAD;
                    if (room && gen == s_gen)
                    {
                        const int k = (f->head + f->count) % TV_AHEAD;
                        f->buf[k] = seg;
                        f->len[k] = segLen;
                        f->disc[k] = segs[i].disc || switched;   // (another quality: another size, the decoder made again)
                        switched = 0;
                        f->dur[k] = segs[i].dur;
                        f->at[k] = segs[i].at;
                        seg_clip(segs[i].url, f->clip[k], sizeof(f->clip[k]));
                        f->count++;
                        seg = NULL;
                    }
                    unlock();
                    if (room || gen != s_gen) break;
                    Sleep(20);
                }
                free(seg);
            }
            if (ended && !played) { if (f->main) fail(gen, "El canal termin\xC3\xB3"); break; }
            misses = played ? 0 : misses + 1;
            if (misses > 6) { if (f->main) fail(gen, "El canal dej\xC3\xB3 de enviar"); break; }
            if (!played) { int k; for (k = 0; k < target * 5 && gen == s_gen; k++) Sleep(100); }   // half a segment's time
            free(text);
            text = NULL;
            if (gen != s_gen) break;
            if (f->main && s_tooSlow)
            {
                // the console does not keep up: the next lower quality, from the next segment on
                lock();
                if (s_varAt > 0)
                {
                    s_varAt--;
                    strncpy(f->media, s_var[s_varAt], sizeof(f->media) - 1);
                    f->media[sizeof(f->media) - 1] = 0;
                    H64_INFO("[tv] lower quality: %d kbps", s_varBw[s_varAt] / 1000);
                    switched = 1;
                }
                unlock();
                InterlockedExchange(&s_tooSlow, 0);
            }
            if (!read_all(f->media, &text, &len, f->media, sizeof(f->media))) { if (f->main) fail(gen, "El canal no responde"); break; }
        }
    }
    free(text);
    free(segs);
    InterlockedExchange(&f->done, 1);
    return 0;
}

static void hls_run(LONG gen, const char *media, char *text, Demux *d, Sound *snd, int main)
{
    Fetch *f = (Fetch *)calloc(1, sizeof(Fetch));
    HANDLE t;
    if (!f) { free(text); return; }
    f->gen = gen;
    f->main = main;
    f->text = text;
    strncpy(f->media, media, sizeof(f->media) - 1);
    t = CreateThread(NULL, 256 * 1024, fetch_thread, f, CREATE_SUSPENDED, NULL);
    if (!t) { free(text); free(f); return; }
    XSetThreadProcessor(t, 4);
    ResumeThread(t);
    CloseHandle(t);
    // the segments split as they come, in order
    while (gen == s_gen)
    {
        u8 *seg = NULL;
        u32 segLen = 0;
        int disc = 0;
        float dur = 0;
        long long at = -1;
        char clip[64];
        clip[0] = 0;
        lock();
        if (f->count)
        {
            seg = f->buf[f->head];
            segLen = f->len[f->head];
            disc = f->disc[f->head];
            dur = f->dur[f->head];
            at = f->at[f->head];
            strcpy(clip, f->clip[f->head]);
            f->head = (f->head + 1) % TV_AHEAD;
            f->count--;
        }
        unlock();
        if (seg)
        {
            u32 k;
            if (main) ad_follow(gen, clip, dur);
            d->segAt = at;   // (its real start: an ad break's times placed by it)
            strcpy(d->segClip, clip);
            d->segStart = 1;
            if (disc)
            {
                // an ad break: what was gathered goes out on the old times, the next times follow on from them
                pes_flush(gen, d, &d->video, 1, snd);
                pes_flush(gen, d, &d->audio, 0, snd);
                d->carried = 0;
                d->disc = 1;
                d->vreset = 1;
                d->pmtPid = d->videoPid = d->audioPid = -1;   // (the ad's segments may use other PIDs: their table read again)
                if (snd->aac) { NeAACDecClose(snd->aac); snd->aac = NULL; }   // (and their sound another rate: set up again)
                mp3dec_init(&snd->mp3);
                H64_INFO("[tv] discontinuity");
            }
            for (k = 0; k < segLen && gen == s_gen; k += 32 * 1024) ts_feed(gen, d, snd, seg + k, segLen - k < 32 * 1024 ? segLen - k : 32 * 1024);
            free(seg);
            continue;
        }
        if (f->done) break;
        Sleep(10);
    }
    // the fetcher's end waited for (it reads the struct), then what it left
    while (!f->done) Sleep(20);
    while (f->count) { free(f->buf[f->head]); f->head = (f->head + 1) % TV_AHEAD; f->count--; }
    free(f);
}

// A sound list of its own: read and decoded here, its PTS on the pictures' clock.
static DWORD WINAPI sound_thread(LPVOID param)
{
    const LONG gen = (LONG)(INT_PTR)param;
    char url[4096], *text = NULL;
    u32 len = 0;
    Demux d;
    Sound *snd = (Sound *)calloc(1, sizeof(Sound));
    lock();
    strcpy(url, s_soundUrl);
    unlock();
    memset(&d, 0, sizeof(d));
    d.pmtPid = d.videoPid = d.audioPid = -1;
    d.ptsFirst = -1;
    d.noVideo = 1;   // (no pictures here: only the sound is taken)
    d.audio.buf = (u8 *)malloc(TV_PES_MAX);
    if (snd) snd->pcm = (s16 *)malloc(MINIMP3_MAX_SAMPLES_PER_FRAME * sizeof(s16));
    if (snd && d.audio.buf && snd->pcm)
    {
        mp3dec_init(&snd->mp3);
        if (read_all(url, &text, &len, url, sizeof(url))) hls_run(gen, url, text, &d, snd, 0);
        else H64_INFO("[tv] the sound list did not answer");
    }
    free(d.audio.buf);
    if (snd) { free(snd->pcm); if (snd->aac) NeAACDecClose(snd->aac); free(snd); }
    return 0;
}

void TvPlayAt(const char *url, long long ms)
{
    TvPlay(url);
    s_seekMs = ms > 0 ? ms : 0;   // (read by the stream's thread once it has the film's index: well after this)
}

void TvPause(int on)
{
    if (!s_started || (on != 0) == (s_paused != 0)) return;
    if (on) s_pausedAt = clock_ms();
    InterlockedExchange(&s_paused, on);
    xb_audio_preview_pause(on);
    if (!on) { lock(); s_lastPlayedAt = 0; unlock(); s_pausedAt = -1; s_lastPicAt = GetTickCount(); }
}

int TvPaused(void) { return s_paused != 0; }
long long TvPositionMs(void) { return s_started && s_state == TV_PLAYING ? clock_smooth() : (long long)s_seekMs; }
long long TvDurationMs(void) { return s_durMs; }

void TvPlay(const char *url)
{
    HANDLE t;
    LONG gen;
    if (!s_started) { InitializeCriticalSection(&s_lock); s_started = 1; }
    RadioStop();
    lock();
    gen = ++s_gen;
    strncpy(s_url, url, sizeof(s_url) - 1);
    s_url[sizeof(s_url) - 1] = 0;
    s_state = TV_OPENING;
    s_why[0] = 0;
    s_clockBase = -1;
    s_wallBase = -1;
    s_ptsFirst = -1;
    s_lastPlayed = 0;
    s_lastPlayedAt = 0;
    s_smoothBase = 0;
    s_tooSlow = 0;
    if (!s_fast) { s_varN = 0; s_varAt = -1; }   // (a reopening: the qualities kept)
    s_lastPicAt = GetTickCount();
    s_restarts = 0;
    s_adBreak = 0;
    s_reopenAsk = 0;
    s_startAt = -1;
    s_mainClip[0] = s_curClip[0] = 0;
    memset(s_clipId, 0, sizeof(s_clipId));
    s_clipNext = 0;
    s_curSecs = 0;
    s_audioOn = 0;
    s_videoH = 0;
    s_seekMs = 0;
    s_durMs = 0;
    s_paused = 0;
    s_pausedAt = -1;
    xb_audio_preview_pause(0);
    if (!s_reopening) s_texSeq = -1;   // (the last channel's picture not shown on this one; a reopening keeps it)
    unlock();
    au_clear();
    xb_audio_preview_close();
    xb_audio_music_hold(1);
    t = CreateThread(NULL, 256 * 1024, stream_thread, (LPVOID)(INT_PTR)gen, CREATE_SUSPENDED, NULL);
    if (!t) { fail(gen, "No se pudo abrir el canal"); return; }
    XSetThreadProcessor(t, 4);
    ResumeThread(t);
    CloseHandle(t);
    H64_INFO("[tv] play %s", url);
    s_playAt = GetTickCount();
}

void TvStop(void)
{
    if (!s_started) return;
    lock();
    s_gen++;
    s_state = TV_OFF;
    unlock();
    au_clear();
    xb_audio_preview_close();
}

int TvState(void) { return s_started ? (s_reopening && s_state == TV_OPENING ? TV_PLAYING : (int)s_state) : TV_OFF; }   // (a reopening shows as playing)
int TvReopening(void) { return s_started && s_reopening; }
const char *TvWhy(void) { return s_why; }
int TvVideoHeight(void) { return (int)s_videoH; }

// The picture due now (the newest whose time has come; the ones before it given back to the video thread), its planes
// into the L8 textures not drawn last frame (a fence after each draw): 1 when there is one, its size.
static int picture_due(IDirect3DDevice9 *dev, int *w, int *h)
{
    int seq = -1, k = -1, ok = 0;
    if (!s_started || !dev || s_state == TV_OFF) return 0;
    if (s_reopenAsk && s_state == TV_PLAYING && !s_durMs)
    {
        // after an ad break: opened again (on the interface's thread, as the watchdog's)
        char url[4096];
        InterlockedExchange(&s_reopenAsk, 0);
        lock();
        strcpy(url, s_url);
        unlock();
        H64_INFO("[tv] the programme back: the channel opened again");
        InterlockedExchange(&s_fast, 1);
        InterlockedExchange(&s_reopening, 1);
        TvPlay(url);
        return 0;
    }
    if (s_state == TV_PLAYING && !s_paused && GetTickCount() - s_lastPicAt > 8000 && s_restarts < 5)
    {
        // no picture for 8 s while the channel plays (after an ad break, now and then): opened again from where it is
        char url[4096];
        const int n = s_restarts + 1;
        lock();
        strcpy(url, s_url);
        unlock();
        H64_INFO("[tv] no pictures for 8 s: the channel opened again");
        if (s_durMs > 0) TvPlayAt(url, clock_ms());   // (a film: from where it was)
        else TvPlay(url);
        s_restarts = n;
        return 0;
    }
    {
        // how the screen keeps up, logged every 5 s: refreshes, the slowest, how many refreshes each picture stayed
        static long long last, at;
        static int frames, slowest, held, hold[4], lastSeq = -1;
        const long long t = timer_ms();
        if (last && t - last > slowest) slowest = (int)(t - last);
        last = t;
        frames++;
        held++;
        if (s_texSeq != lastSeq) { hold[held > 3 ? 3 : held]++; held = 0; lastSeq = s_texSeq; }
        if (!at) at = t;
        if (t - at >= 5000)
        {
            H64_DEBUG("[tv] screen 5 s: %d refreshes (slowest %d ms); pictures held 1: %d, 2: %d, 3+: %d", frames, slowest, hold[1], hold[2], hold[3]);
            frames = slowest = 0;
            hold[0] = hold[1] = hold[2] = hold[3] = 0;
            at = t;
        }
    }
    if (s_texLast >= 0) s_tex[s_texLast].fence = dev->InsertFence();
    lock();
    if (s_conv && s_conv->gen == s_gen)
    {
        Conv *c = s_conv;
        const long long now = clock_smooth();
        static int shownFor;   // refreshes the picture on screen has stayed
        shownFor++;
        // the next picture once its time has come (half a refresh early: not on a step's edge) - but one shown for a
        // single refresh stays a second unless clearly late (near the edge, 30 pictures a second on 60 refreshes
        // came out as 1 + 3 refreshes instead of 2 + 2)
        while (c->count >= 2 && (now < 0 || c->pts[(c->head + 1) % CONV_SLOTS] <= now + 8) &&
               (shownFor >= 2 || now < 0 || c->pts[(c->head + 1) % CONV_SLOTS] <= now - 12))
        {
            c->head = (c->head + 1) % CONV_SLOTS;
            c->count--;
            shownFor = 0;
        }
        if (c->count) { k = c->head; seq = c->seq[k]; }
        if (k >= 0 && seq != s_texSeq)
        {
            const int pw = c->w[k], ph = c->h[k];
            const u8 *plane[3];
            int j = s_texLast < 0 ? 0 : 1 - s_texLast, i, y;
            TvTex *t = &s_tex[j];
            plane[0] = c->yuv[k];
            plane[1] = plane[0] + pw * ph;
            plane[2] = plane[1] + (pw / 2) * (ph / 2);
            if (t->w != pw || t->h != ph)
                for (i = 0; i < 3; i++) if (t->tex[i]) { UiImageRelease(dev, t->tex[i]); t->tex[i] = NULL; }
            t->w = pw;
            t->h = ph;
            if (t->fence) dev->BlockOnFence(t->fence);
            ok = 1;
            for (i = 0; i < 3 && ok; i++)
            {
                const int tw = i ? pw / 2 : pw, th = i ? ph / 2 : ph;
                D3DLOCKED_RECT lr;
                if (!t->tex[i] && FAILED(dev->CreateTexture(tw, th, 1, 0, D3DFMT_LIN_L8, D3DPOOL_DEFAULT, &t->tex[i], NULL))) t->tex[i] = NULL;
                if (!t->tex[i] || FAILED(t->tex[i]->LockRect(0, &lr, NULL, 0))) { ok = 0; break; }
                for (y = 0; y < th; y++) memcpy((u8 *)lr.pBits + (size_t)y * lr.Pitch, plane[i] + (size_t)y * tw, tw);
                t->tex[i]->UnlockRect(0);
            }
            if (ok) { s_texLast = j; s_texSeq = seq; InterlockedIncrement(&c->shown); }
        }
    }
    unlock();
    if (s_texLast < 0 || !s_tex[s_texLast].tex[2]) return 0;
    *w = s_tex[s_texLast].w;
    *h = s_tex[s_texLast].h;
    return 1;
}

int TvPictureSize(IDirect3DDevice9 *dev, int *w, int *h) { return picture_due(dev, w, h); }

void TvDrawPicture(float x, float y, float w, float h)
{
    const TvTex *t;
    if (s_texLast < 0) return;
    t = &s_tex[s_texLast];
    UiImageYuv(t->tex[0], t->tex[1], t->tex[2], x, y, w, h, D3DCOLOR_ARGB(255, 255, 255, 255));
}

#if LL_FFMPEG
static int video_on(void) { return s_started && s_state != TV_OFF && s_conv != NULL; }
#endif
