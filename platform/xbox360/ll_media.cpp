// LAIKA Launch - pictures (see ll_media.h).
#include "ll_media.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <deque>

#include "../../core/common/h64_log.h"
#include "../../core/common/h64_png.h"
#include "xb_net.h"
#include "xb_ui.h"

// ---- Raw files ----
int RawSave(const char *path, const unsigned char *rgba, int w, int h)
{
    unsigned char head[12];
    FILE *f;
    int ok;
    char dir[260], *cut;
    strncpy(dir, path, sizeof(dir) - 1);
    dir[sizeof(dir) - 1] = 0;
    cut = strrchr(dir, '\\');
    if (cut) { *cut = 0; CreateDirectoryA(dir, NULL); }
    f = fopen(path, "wb");
    if (!f) return 0;
    memcpy(head, "LLC1", 4);
    head[4] = (unsigned char)(w >> 24); head[5] = (unsigned char)(w >> 16); head[6] = (unsigned char)(w >> 8); head[7] = (unsigned char)w;
    head[8] = (unsigned char)(h >> 24); head[9] = (unsigned char)(h >> 16); head[10] = (unsigned char)(h >> 8); head[11] = (unsigned char)h;
    ok = fwrite(head, 1, 12, f) == 12 && fwrite(rgba, 1, (size_t)w * h * 4, f) == (size_t)w * h * 4;
    fclose(f);
    if (!ok) DeleteFileA(path);
    return ok;
}

unsigned char *RawLoad(const char *path, int *w, int *h)
{
    unsigned char head[12], *px = NULL;
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fread(head, 1, 12, f) == 12 && !memcmp(head, "LLC1", 4))
    {
        *w = (head[4] << 24) | (head[5] << 16) | (head[6] << 8) | head[7];
        *h = (head[8] << 24) | (head[9] << 16) | (head[10] << 8) | head[11];
        if (*w > 0 && *h > 0 && *w <= 2048 && *h <= 2048)
        {
            px = (unsigned char *)malloc((size_t)*w * *h * 4);
            if (px && fread(px, 1, (size_t)*w * *h * 4, f) != (size_t)*w * *h * 4) { free(px); px = NULL; }
        }
    }
    fclose(f);
    return px;
}

void CoverFile(DWORD titleId, char *out, int size)
{
    _snprintf(out, size - 1, "game:\\cache\\covers\\%08X.raw", titleId);
    out[size - 1] = 0;
}

void BackgroundFile(DWORD titleId, char *out, int size)
{
    _snprintf(out, size - 1, "game:\\cache\\backgrounds\\%08X.raw", titleId);
    out[size - 1] = 0;
}

// ---- Fitting ----
static unsigned char *crop(const unsigned char *img, int w, int x0, int y0, int cw, int ch)
{
    unsigned char *out = (unsigned char *)malloc((size_t)cw * ch * 4);
    int y;
    if (!out) return NULL;
    for (y = 0; y < ch; y++) memcpy(out + (size_t)y * cw * 4, img + ((size_t)(y0 + y) * w + x0) * 4, (size_t)cw * 4);
    return out;
}

unsigned char *MediaFit(const unsigned char *enc, long size, int fit, int w, int h, int *ow, int *oh)
{
    int iw, ih, x0 = 0, y0 = 0, cw, ch, tw, th;
    unsigned char *img = UiDecodeImage(enc, size, 4096, 4096, &iw, &ih), *part, *out;
    if (!img) return NULL;
    cw = iw;
    ch = ih;
    if (fit == FIT_COVER && iw > ih)
    {
        // back, spine, front: the front is the right part, 422 x 600 of a 900 x 600 one
        cw = ih * 422 / 600;
        x0 = iw - cw;
    }
    else if (fit == FIT_FILL)
    {
        // cut to w x h's shape, the middle kept
        if ((float)iw / ih > (float)w / h) { cw = ih * w / h; x0 = (iw - cw) / 2; }
        else { ch = iw * h / w; y0 = (ih - ch) / 2; }
    }
    part = x0 || y0 || cw != iw || ch != ih ? crop(img, iw, x0, y0, cw, ch) : img;
    if (part != img) free(img);
    if (!part) return NULL;
    if (fit == FIT_FILL) { tw = w; th = h; if (tw > cw) { tw = cw; th = ch; } }
    else h64_image_fit(cw, ch, w, h, &tw, &th);
    if (tw == cw && th == ch) out = part;
    else
    {
        out = h64_image_scale(part, cw, ch, tw, th);
        free(part);
    }
    if (out) { *ow = tw; *oh = th; }
    return out;
}

// ---- The thread ----
static CRITICAL_SECTION s_lock;
static HANDLE s_wake;
static std::deque<MediaJob> s_jobs;
static std::deque<MediaResult> s_results;
static volatile LONG s_busy;

static void run(const MediaJob &job, MediaResult *r)
{
    u8 *body = NULL;
    u32 len = 0;
    memset(r, 0, sizeof(*r));
    r->id = job.id;
    if (job.host[0])
    {
        if (NetStart(0))
        {
            int status = NetGet(job.host, job.path, 1, &body, &len, 8 * 1024 * 1024, NULL, 0);
            if (status != 200)
            {
                // the path's start only (ScreenScraper's carries the credentials)
                char shown[48];
                strncpy(shown, job.path, sizeof(shown) - 1);
                shown[sizeof(shown) - 1] = 0;
                if (strchr(shown, '?')) *strchr(shown, '?') = 0;
                H64_WARN("[media] %d: %s%s -> HTTP %d", job.id & 0xFF, job.host, shown, status);
                free(body);
                body = NULL;
            }
        }
    }
    else
    {
        FILE *f = fopen(job.file, "rb");
        if (f)
        {
            long n;
            fseek(f, 0, SEEK_END);
            n = ftell(f);
            fseek(f, 0, SEEK_SET);
            if (n > 0 && n < 16 * 1024 * 1024 && (body = (u8 *)malloc(n)) != NULL)
            {
                len = (u32)fread(body, 1, n, f);
            }
            fclose(f);
        }
    }
    if (body)
    {
        int w, h;
        unsigned char *px = MediaFit(body, (long)len, job.fit, job.w, job.h, &w, &h);
        if (px)
        {
            if (job.saveTo[0])
            {
                r->ok = RawSave(job.saveTo, px, w, h);
                free(px);
            }
            else
            {
                r->rgba = px;
                r->ok = 1;
            }
            r->w = w;
            r->h = h;
        }
        else H64_WARN("[media] %d: %u bytes not a picture", job.id & 0xFF, len);
        free(body);
    }
}

static DWORD WINAPI media_thread(LPVOID)
{
    for (;;)
    {
        MediaJob job;
        int have;
        EnterCriticalSection(&s_lock);
        have = !s_jobs.empty();
        if (have) { job = s_jobs.front(); s_jobs.pop_front(); InterlockedExchange(&s_busy, 1); }
        LeaveCriticalSection(&s_lock);
        if (!have)
        {
            InterlockedExchange(&s_busy, 0);
            WaitForSingleObject(s_wake, INFINITE);
            continue;
        }
        {
            MediaResult r;
            run(job, &r);
            EnterCriticalSection(&s_lock);
            s_results.push_back(r);
            LeaveCriticalSection(&s_lock);
        }
    }
}

void MediaStart(void)
{
    HANDLE t;
    InitializeCriticalSection(&s_lock);
    s_wake = CreateEvent(NULL, FALSE, FALSE, NULL);
    t = CreateThread(NULL, 256 * 1024, media_thread, NULL, CREATE_SUSPENDED, NULL);
    if (t)
    {
        XSetThreadProcessor(t, 2);
        ResumeThread(t);
        CloseHandle(t);
    }
}

void MediaRequest(const MediaJob *job)
{
    EnterCriticalSection(&s_lock);
    s_jobs.push_back(*job);
    LeaveCriticalSection(&s_lock);
    SetEvent(s_wake);
}

int MediaTake(MediaResult *r)
{
    int got;
    EnterCriticalSection(&s_lock);
    got = !s_results.empty();
    if (got) { *r = s_results.front(); s_results.pop_front(); }
    LeaveCriticalSection(&s_lock);
    return got;
}

void MediaClear(void)
{
    EnterCriticalSection(&s_lock);
    s_jobs.clear();
    while (!s_results.empty())
    {
        free(s_results.front().rgba);
        s_results.pop_front();
    }
    LeaveCriticalSection(&s_lock);
}

int MediaBusy(void) { return s_busy || !s_jobs.empty(); }
