// LAIKA Launch - pictures read off the drawing thread (see ll_texload.h).
#include "ll_texload.h"
#include "../../core/common/h64_log.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <deque>
#include <map>
#include <vector>

#include "../../core/common/h64_png.h"
#include "ll_media.h"
#include "ll_scrape.h"
#include "xb_ui.h"

// ---- DXT1 (LAIKA 64's xb_art.cpp) ----
// 4x4 blocks: two RGB565 end colours and a 2-bit index per pixel into them and
// the two thirds between. Written as the Xbox 360's GPU reads it: the PC
// layout swapped by 16-bit words (GPUENDIAN_8IN16), so the colours are stored
// as native (big-endian) words and the index bytes swapped in pairs. The
// picture is padded to whole blocks (edge pixels repeated).
static u16 rgb565(int r, int g, int b) { return (u16)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)); }
static void unpack565(u16 c, int *rgb)
{
    rgb[0] = ((c >> 11) & 31) * 255 / 31; rgb[1] = ((c >> 5) & 63) * 255 / 63; rgb[2] = (c & 31) * 255 / 31;
}

static u8 *dxt1_encode(const u8 *rgba, int w, int h, int *outW, int *outH)
{
    int bw = (w + 3) / 4, bh = (h + 3) / 4, bx, by;
    u8 *out = (u8 *)malloc((size_t)bw * bh * 8), *d = out;
    if (!out) return NULL;
    for (by = 0; by < bh; by++)
        for (bx = 0; bx < bw; bx++, d += 8)
        {
            int px[16][3], lo[3] = { 255, 255, 255 }, hi[3] = { 0, 0, 0 }, i, k, pal[4][3];
            u16 c0, c1;
            u32 idx = 0;
            for (i = 0; i < 16; i++)
            {
                int x = bx * 4 + (i & 3), y = by * 4 + (i >> 2);
                const u8 *s = rgba + ((size_t)(y < h ? y : h - 1) * w + (x < w ? x : w - 1)) * 4;
                for (k = 0; k < 3; k++)
                {
                    px[i][k] = s[k];
                    if (s[k] < lo[k]) lo[k] = s[k];
                    if (s[k] > hi[k]) hi[k] = s[k];
                }
            }
            // The box's ends pulled in by 1/16 of its size (a little less error than its corners).
            for (k = 0; k < 3; k++) { int in = (hi[k] - lo[k]) >> 4; lo[k] += in; hi[k] -= in; }
            c0 = rgb565(hi[0], hi[1], hi[2]);
            c1 = rgb565(lo[0], lo[1], lo[2]);
            if (c0 < c1) { u16 t = c0; c0 = c1; c1 = t; }
            if (c0 == c1)
                idx = 0;   // one colour: every index 0
            else
            {
                unpack565(c0, pal[0]);
                unpack565(c1, pal[1]);
                for (k = 0; k < 3; k++) { pal[2][k] = (2 * pal[0][k] + pal[1][k]) / 3; pal[3][k] = (pal[0][k] + 2 * pal[1][k]) / 3; }
                for (i = 0; i < 16; i++)
                {
                    int best = 0, bestD = 1 << 30, j;
                    for (j = 0; j < 4; j++)
                    {
                        int dr = px[i][0] - pal[j][0], dg = px[i][1] - pal[j][1], db = px[i][2] - pal[j][2];
                        int dd = dr * dr * 3 + dg * dg * 4 + db * db * 2;
                        if (dd < bestD) { bestD = dd; best = j; }
                    }
                    idx |= (u32)best << (2 * i);
                }
            }
            // PC bytes: c0 lo, c0 hi, c1 lo, c1 hi, then the four index rows; swapped in 16-bit pairs.
            d[0] = (u8)(c0 >> 8); d[1] = (u8)c0;
            d[2] = (u8)(c1 >> 8); d[3] = (u8)c1;
            d[4] = (u8)(idx >> 8); d[5] = (u8)idx;
            d[6] = (u8)(idx >> 24); d[7] = (u8)(idx >> 16);
        }
    *outW = bw * 4;
    *outH = bh * 4;
    return out;
}

// ---- The worker ----
struct TexJob { DWORD titleId; int kind, index, blur; };
static CRITICAL_SECTION s_lock;
static HANDLE s_wake;
static std::deque<TexJob> s_jobs;
static std::deque<TexResult> s_done;

static void bg_path(DWORD titleId, int index, char *out, int size)
{
    if (!index) BackgroundFile(titleId, out, size);
    else
    {
        _snprintf(out, size - 1, "game:\\cache\\backgrounds\\%08X_%d.raw", titleId, index);
        out[size - 1] = 0;
    }
}

// A cover ready-made: game:\cache\covers\<title ID>.dxt - "LLD1", width, height, blocks' width and height (big-endian),
// then the DXT1 blocks. Used while it is newer than the cover itself (a cover picked again makes it again).
static void dxt_path(DWORD titleId, char *out, int size)
{
    _snprintf(out, size - 1, "game:\\cache\\covers\\%08X.dxt", titleId);
    out[size - 1] = 0;
}

static int newer(const char *a, const char *b)
{
    WIN32_FILE_ATTRIBUTE_DATA fa, fb;
    if (!GetFileAttributesEx(a, GetFileExInfoStandard, &fa)) return 0;
    if (!GetFileAttributesEx(b, GetFileExInfoStandard, &fb)) return 1;
    return CompareFileTime(&fa.ftLastWriteTime, &fb.ftLastWriteTime) >= 0;
}

static void put32(unsigned char *p, int v) { p[0] = (unsigned char)(v >> 24); p[1] = (unsigned char)(v >> 16); p[2] = (unsigned char)(v >> 8); p[3] = (unsigned char)v; }
static int get32(const unsigned char *p) { return (p[0] << 24) | (p[1] << 16) | (p[2] << 8) | p[3]; }

// ---- Every cover in one file (as LAIKA 64's box art cache): game:\cache\covers.pak - "LLCP", the count, then per cover
// its title ID, width, height, blocks' width and height (big-endian) and its DXT1 blocks. Read whole when the loader
// starts: the home's covers come out of memory. One by one (three look-ups and a read each on a FAT32 drive) a Slim's
// USB stick took 40 to 280 ms a cover - 13 s for 160, Canales filling in over its first seconds. Covers read or made
// otherwise are added; it is written again once the loader has rested a moment. A cover changed (TexCoverChanged)
// leaves it. The loader's thread only, but for TexCoverChanged (s_pakLock).
struct PakCover { int w, h, dw, dh; std::vector<unsigned char> blocks; };
static std::map<DWORD, PakCover> s_pak;
static CRITICAL_SECTION s_pakLock;
static volatile LONG s_pakDirty;
static DWORD s_pakDirtyAt;
#define PAK_PATH "game:\\cache\\covers.pak"

static void pak_load(void)
{
    // one read of the whole file (a read per cover, through the C library's 4 KB buffer, took 7 s for 6.5 MB)
    HANDLE h = CreateFileA(PAK_PATH, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    DWORD size, got = 0, pos = 8;
    unsigned char *buf;
    int n, i, kept = 0;
    const DWORD t0 = GetTickCount();
    if (h == INVALID_HANDLE_VALUE) return;
    size = GetFileSize(h, NULL);
    buf = size >= 8 && size < (64u << 20) ? (unsigned char *)malloc(size) : NULL;
    if (buf && !(ReadFile(h, buf, size, &got, NULL) && got == size)) { free(buf); buf = NULL; }
    CloseHandle(h);
    if (!buf) return;
    if (!memcmp(buf, "LLCP", 4))
    {
        n = get32(buf + 4);
        EnterCriticalSection(&s_pakLock);
        for (i = 0; i < n && pos + 20 <= size; i++)
        {
            const unsigned char *e = buf + pos;
            const DWORD tid = (DWORD)get32(e);
            const int w = get32(e + 4), hh = get32(e + 8), dw = get32(e + 12), dh = get32(e + 16);
            size_t bytes;
            if (w <= 0 || hh <= 0 || dw < w || dh < hh || dw > 2048 || dh > 2048) break;
            bytes = (size_t)dw * dh / 2;
            if (pos + 20 + bytes > size) break;
            PakCover &c = s_pak[tid];
            c.w = w; c.h = hh; c.dw = dw; c.dh = dh;
            c.blocks.assign(e + 20, e + 20 + bytes);
            pos += 20 + (DWORD)bytes;
            kept++;
        }
        LeaveCriticalSection(&s_pakLock);
    }
    free(buf);
    H64_INFO("[tex] %d covers from covers.pak in %u ms", kept, GetTickCount() - t0);
}

static void pak_write(void)
{
    std::map<DWORD, PakCover>::const_iterator it;
    unsigned char head[20];
    FILE *f = fopen(PAK_PATH ".tmp", "wb");
    int ok = f != NULL;
    if (!f) return;
    EnterCriticalSection(&s_pakLock);
    InterlockedExchange(&s_pakDirty, 0);
    memcpy(head, "LLCP", 4);
    put32(head + 4, (int)s_pak.size());
    ok = ok && fwrite(head, 1, 8, f) == 8;
    for (it = s_pak.begin(); ok && it != s_pak.end(); ++it)
    {
        put32(head, (int)it->first); put32(head + 4, it->second.w); put32(head + 8, it->second.h);
        put32(head + 12, it->second.dw); put32(head + 16, it->second.dh);
        ok = fwrite(head, 1, 20, f) == 20 && fwrite(&it->second.blocks[0], 1, it->second.blocks.size(), f) == it->second.blocks.size();
    }
    LeaveCriticalSection(&s_pakLock);
    fclose(f);
    if (ok)
    {
        DeleteFileA(PAK_PATH);
        ok = MoveFileA(PAK_PATH ".tmp", PAK_PATH) != 0;
    }
    if (!ok) DeleteFileA(PAK_PATH ".tmp");
}

static int pak_take(DWORD titleId, TexResult *r)
{
    std::map<DWORD, PakCover>::const_iterator it;
    int ok = 0;
    EnterCriticalSection(&s_pakLock);
    it = s_pak.find(titleId);
    if (it != s_pak.end() && (r->dxt = (unsigned char *)malloc(it->second.blocks.size())) != NULL)
    {
        memcpy(r->dxt, &it->second.blocks[0], it->second.blocks.size());
        r->w = it->second.w; r->h = it->second.h; r->dxtW = it->second.dw; r->dxtH = it->second.dh;
        ok = 1;
    }
    LeaveCriticalSection(&s_pakLock);
    return ok;
}

static void pak_put(DWORD titleId, const TexResult *r)
{
    EnterCriticalSection(&s_pakLock);
    PakCover &c = s_pak[titleId];
    c.w = r->w; c.h = r->h; c.dw = r->dxtW; c.dh = r->dxtH;
    c.blocks.assign(r->dxt, r->dxt + (size_t)r->dxtW * r->dxtH / 2);
    LeaveCriticalSection(&s_pakLock);
    InterlockedExchange(&s_pakDirty, 1);
    s_pakDirtyAt = GetTickCount();
}

void TexCoverChanged(DWORD titleId)
{
    EnterCriticalSection(&s_pakLock);
    if (s_pak.erase(titleId)) { InterlockedExchange(&s_pakDirty, 1); s_pakDirtyAt = GetTickCount(); }
    LeaveCriticalSection(&s_pakLock);
}

static int dxt_read(DWORD titleId, TexResult *r)
{
    char dxt[64], raw[128];
    unsigned char head[20];
    FILE *f;
    int ok = 0;
    dxt_path(titleId, dxt, sizeof(dxt));
    CoverFile(titleId, raw, sizeof(raw));
    if (!newer(dxt, raw)) return 0;
    f = fopen(dxt, "rb");
    if (!f) return 0;
    if (fread(head, 1, 20, f) == 20 && !memcmp(head, "LLD1", 4))
    {
        int w = get32(head + 4), h = get32(head + 8), dw = get32(head + 12), dh = get32(head + 16);
        size_t bytes = (size_t)dw * dh / 2;   // 8 bytes per 4x4 block
        if (w > 0 && h > 0 && dw >= w && dh >= h && dw <= 2048 && dh <= 2048 && (r->dxt = (unsigned char *)malloc(bytes)) != NULL)
        {
            if (fread(r->dxt, 1, bytes, f) == bytes) { r->w = w; r->h = h; r->dxtW = dw; r->dxtH = dh; ok = 1; }
            else { free(r->dxt); r->dxt = NULL; }
        }
    }
    fclose(f);
    return ok;
}

static void dxt_write(DWORD titleId, const TexResult *r)
{
    char dxt[64];
    unsigned char head[20];
    FILE *f;
    dxt_path(titleId, dxt, sizeof(dxt));
    f = fopen(dxt, "wb");
    if (!f) return;
    memcpy(head, "LLD1", 4);
    put32(head + 4, r->w); put32(head + 8, r->h); put32(head + 12, r->dxtW); put32(head + 16, r->dxtH);
    if (fwrite(head, 1, 20, f) != 20 || fwrite(r->dxt, 1, (size_t)r->dxtW * r->dxtH / 2, f) != (size_t)r->dxtW * r->dxtH / 2)
    {
        fclose(f);
        DeleteFileA(dxt);
        return;
    }
    fclose(f);
}

// A box blur `rad` wide each way, across then down, on w x h RGBA (three passes look like a gaussian).
static void box_blur(unsigned char *px, int w, int h, int rad)
{
    unsigned char *tmp = (unsigned char *)malloc((size_t)w * h * 4);
    int x, y, c, k;
    if (!tmp) return;
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++)
            for (c = 0; c < 4; c++)
            {
                int sum = 0, n = 0;
                for (k = -rad; k <= rad; k++)
                {
                    const int xx = x + k < 0 ? 0 : x + k >= w ? w - 1 : x + k;
                    sum += px[(y * w + xx) * 4 + c];
                    n++;
                }
                tmp[(y * w + x) * 4 + c] = (unsigned char)(sum / n);
            }
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++)
            for (c = 0; c < 4; c++)
            {
                int sum = 0, n = 0;
                for (k = -rad; k <= rad; k++)
                {
                    const int yy = y + k < 0 ? 0 : y + k >= h ? h - 1 : y + k;
                    sum += tmp[(yy * w + x) * 4 + c];
                    n++;
                }
                px[(y * w + x) * 4 + c] = (unsigned char)(sum / n);
            }
    free(tmp);
}

// The cover's middle at the screen's shape (16:9), made 160 x 90 and blurred soft (the GPU's filtering
// smooths it the rest of the way); a little more saturated, as the approved design.
static unsigned char *cinema_soft(const unsigned char *cover, int w, int h, int *ow, int *oh)
{
    const int tw = 160, th = 90;
    int cw = w, ch = (int)(w * 720.0f / 1280.0f), y0, i, p;
    unsigned char *cut, *small;
    if (ch > h) { ch = h; cw = (int)(h * 1280.0f / 720.0f); }
    y0 = (h - ch) / 3;   // a little above the middle: the art, not the bottom's ratings
    cut = (unsigned char *)malloc((size_t)cw * ch * 4);
    if (!cut) return NULL;
    for (i = 0; i < ch; i++) memcpy(cut + (size_t)i * cw * 4, cover + ((size_t)(y0 + i) * w + (w - cw) / 2) * 4, (size_t)cw * 4);
    small = h64_image_scale(cut, cw, ch, tw, th);
    free(cut);
    if (!small) return NULL;
    for (p = 0; p < 3; p++) box_blur(small, tw, th, 4);
    for (i = 0; i < tw * th; i++)
    {
        unsigned char *q = small + i * 4;
        const int l = (q[0] * 299 + q[1] * 587 + q[2] * 114) / 1000;
        for (p = 0; p < 3; p++)
        {
            int v = l + (q[p] - l) * 13 / 10;
            q[p] = (unsigned char)(v < 0 ? 0 : v > 255 ? 255 : v);
        }
        q[3] = 255;
    }
    *ow = tw;
    *oh = th;
    return small;
}

// The cover's colours as a gradient: its average over a 2 x 3 grid, a little darker and more saturated (stretched over
// the screen, the GPU's filtering blends them) - a game with no fan art.
static unsigned char *cover_grid(const unsigned char *px, int w, int h)
{
    unsigned char *g = (unsigned char *)malloc(2 * 3 * 4);
    int gx, gy, x, y;
    if (!g) return NULL;
    for (gy = 0; gy < 3; gy++)
        for (gx = 0; gx < 2; gx++)
        {
            const int x0 = gx * w / 2, x1 = (gx + 1) * w / 2, y0 = gy * h / 3, y1 = (gy + 1) * h / 3;
            unsigned long sum[3] = { 0, 0, 0 }, n = 0;
            float c[3], mean;
            int k;
            for (y = y0; y < y1; y += 2)
                for (x = x0; x < x1; x += 2)
                {
                    const unsigned char *p = px + ((size_t)y * w + x) * 4;
                    sum[0] += p[0]; sum[1] += p[1]; sum[2] += p[2]; n++;
                }
            if (!n) n = 1;
            for (k = 0; k < 3; k++) c[k] = (float)sum[k] / n;
            mean = (c[0] + c[1] + c[2]) / 3.0f;
            for (k = 0; k < 3; k++)
            {
                float v = (mean + (c[k] - mean) * 1.35f) * 0.72f;
                g[(gy * 2 + gx) * 4 + k] = (unsigned char)(v < 0 ? 0 : v > 255 ? 255 : v);
            }
            g[(gy * 2 + gx) * 4 + 3] = 255;
        }
    return g;
}

static void load(const TexJob &j, TexResult *r)
{
    int w = 0, h = 0;
    unsigned char *px = NULL;
    memset(r, 0, sizeof(*r));
    r->titleId = j.titleId;
    r->kind = j.kind;
    r->index = j.index;
    if (j.kind == TEX_COVER)
    {
        if (pak_take(j.titleId, r)) return;   // in covers.pak (memory)
        if (dxt_read(j.titleId, r)) { pak_put(j.titleId, r); return; }   // ready-made: nothing to read but the blocks
        px = CoverLoad(j.titleId, &w, &h);
    }
    else if (j.kind == TEX_BACKGROUND || j.kind == TEX_FANART || j.kind == TEX_THUMB)
    {
        char file[128];
        bg_path(j.titleId, j.index, file, sizeof(file));
        px = RawLoad(file, &w, &h);
    }
    else if (j.kind == TEX_GRADIENT)
    {
        unsigned char *cover = CoverLoad(j.titleId, &w, &h);
        if (cover) { r->rgba = cover_grid(cover, w, h); free(cover); }
        if (r->rgba) { r->w = 2; r->h = 3; }
        return;
    }
    else if (j.kind == TEX_CINEMA)
    {
        int cw = 0, chh = 0;
        unsigned char *cover = CoverLoad(j.titleId, &cw, &chh);
        if (cover) { px = cinema_soft(cover, cw, chh, &w, &h); free(cover); }
        if (px) { r->rgba = px; r->w = w; r->h = h; }
        return;
    }
    else
    {
        // the cover shrunk to a few pixels: stretched over the screen, the GPU's filtering blurs it
        unsigned char *cover = CoverLoad(j.titleId, &w, &h);
        if (cover) { px = h64_image_scale(cover, w, h, 16, 24); w = 16; h = 24; free(cover); }
    }
    if (!px) return;
    if (j.kind == TEX_THUMB)
    {
        // a card's: small, then DXT1 as the covers (about 29 KB each)
        unsigned char *small = h64_image_scale(px, w, h, 320, 180);
        free(px);
        if (!small) return;
        px = small;
        w = 320;
        h = 180;
    }
    if (j.kind == TEX_BACKGROUND && j.blur)
    {
        // blurred: made small (the GPU's filtering stretching it smooths it); small enough to stay RGBA
        int tw = j.blur == 1 ? 160 : 48, th = tw * h / w;
        unsigned char *small = h64_image_scale(px, w, h, tw, th);
        free(px);
        if (!small) return;
        r->rgba = small;
        r->w = tw;
        r->h = th;
        return;
    }
    // the small blurred cover, and the backgrounds: as they are (a background is stretched over the screen: DXT1's
    // 4x4 blocks showed, the cinema view's most)
    if (j.kind == TEX_BLURRED || j.kind == TEX_BACKGROUND || j.kind == TEX_FANART) { r->rgba = px; r->w = w; r->h = h; return; }
    r->dxt = dxt1_encode(px, w, h, &r->dxtW, &r->dxtH);
    r->w = w;
    r->h = h;
    if (!r->dxt) { r->rgba = px; return; }
    free(px);
    if (j.kind == TEX_COVER) { dxt_write(j.titleId, r); pak_put(j.titleId, r); }   // ready next time
}

static DWORD WINAPI tex_thread(LPVOID)
{
    pak_load();   // first: the covers asked meanwhile wait for it (one read beats a file each)
    for (;;)
    {
        TexJob j;
        int have;
        EnterCriticalSection(&s_lock);
        have = !s_jobs.empty();
        if (have) { j = s_jobs.front(); s_jobs.pop_front(); }
        LeaveCriticalSection(&s_lock);
        if (!have)
        {
            // rested: covers.pak written again when covers were added or changed (3 s after the last one)
            if (s_pakDirty && GetTickCount() - s_pakDirtyAt >= 3000) { pak_write(); continue; }
            WaitForSingleObject(s_wake, s_pakDirty ? 1000 : INFINITE);
            continue;
        }
        {
            TexResult r;
            load(j, &r);
            EnterCriticalSection(&s_lock);
            s_done.push_back(r);
            LeaveCriticalSection(&s_lock);
        }
    }
}

void TexStart(void)
{
    HANDLE t;
    InitializeCriticalSection(&s_lock);
    InitializeCriticalSection(&s_pakLock);
    s_wake = CreateEvent(NULL, FALSE, FALSE, NULL);
    t = CreateThread(NULL, 64 * 1024, tex_thread, NULL, CREATE_SUSPENDED, NULL);
    if (t)
    {
        XSetThreadProcessor(t, 5);
        ResumeThread(t);
        CloseHandle(t);
    }
}

void TexRequest(DWORD titleId, int kind, int index, int blur)
{
    int i;
    TexJob j;
    EnterCriticalSection(&s_lock);
    for (i = 0; i < (int)s_jobs.size(); i++)
        if (s_jobs[i].titleId == titleId && s_jobs[i].kind == kind && s_jobs[i].index == index) { LeaveCriticalSection(&s_lock); return; }
    j.titleId = titleId;
    j.kind = kind;
    j.index = index;
    j.blur = blur;
    // backgrounds before covers: the one picture the selection waits for
    if (kind == TEX_COVER) s_jobs.push_back(j);
    else s_jobs.push_front(j);
    LeaveCriticalSection(&s_lock);
    SetEvent(s_wake);
}

void TexDropCovers(void)
{
    int i;
    EnterCriticalSection(&s_lock);
    for (i = (int)s_jobs.size() - 1; i >= 0; i--)
        if (s_jobs[i].kind == TEX_COVER) s_jobs.erase(s_jobs.begin() + i);
    LeaveCriticalSection(&s_lock);
}

int TexTake(TexResult *r)
{
    int got;
    EnterCriticalSection(&s_lock);
    got = !s_done.empty();
    if (got) { *r = s_done.front(); s_done.pop_front(); }
    LeaveCriticalSection(&s_lock);
    return got;
}

void TexResultFree(TexResult *r)
{
    free(r->dxt);
    free(r->rgba);
    r->dxt = r->rgba = NULL;
}

IDirect3DTexture9 *TexCreate(IDirect3DDevice9 *dev, const TexResult *r)
{
    if (r->dxt) return UiImageCreateDxt1(dev, r->dxt, r->dxtW, r->dxtH);
    if (r->rgba) return UiImageCreate(dev, r->rgba, r->w, r->h);
    return NULL;
}
