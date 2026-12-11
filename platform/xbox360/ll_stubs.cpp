// LAIKA Launch - what the shared LAIKA 64 drawing code expects from the emulator.
#include <xtl.h>
#include <xgraphics.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "xb_lang.h"
#include "../../render/xenos/h64_xenos.h"

const char *Tr(int id) { return id == T_SCREENSHOT_SAVED ? "Captura guardada" : "No se pudo guardar la captura"; }

// 0xAARRGGBB rows (bits/pitch, w x h) as a 24-bit BMP (LAIKA 64's render/xenos/h64_xenos.cpp write_argb_bmp).
static int write_argb_bmp(const char *path, const unsigned char *bits, unsigned pitch, unsigned w, unsigned h)
{
    unsigned rowBytes = (w * 3 + 3) & ~3u, y, xx;
    unsigned char header[54], *row;
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    memset(header, 0, sizeof(header));
    header[0] = 'B'; header[1] = 'M';
    #define PUT32(o, v) do { header[o] = (unsigned char)(v); header[o + 1] = (unsigned char)((v) >> 8); header[o + 2] = (unsigned char)((v) >> 16); header[o + 3] = (unsigned char)((v) >> 24); } while (0)
    PUT32(2, 54 + rowBytes * h);
    PUT32(10, 54);
    PUT32(14, 40);
    PUT32(18, w);
    PUT32(22, h);
    header[26] = 1;
    header[28] = 24;
    PUT32(34, rowBytes * h);
    #undef PUT32
    fwrite(header, 1, sizeof(header), f);
    row = (unsigned char *)malloc(rowBytes);
    if (!row) { fclose(f); return -1; }
    for (y = 0; y < h; y++)
    {
        // bottom-up rows; the texture holds 0xAARRGGBB words
        const unsigned *src = (const unsigned *)(bits + (h - 1 - y) * pitch);
        memset(row, 0, rowBytes);
        for (xx = 0; xx < w; xx++)
        {
            unsigned c = src[xx];
            row[xx * 3] = (unsigned char)c;
            row[xx * 3 + 1] = (unsigned char)(c >> 8);
            row[xx * 3 + 2] = (unsigned char)(c >> 16);
        }
        fwrite(row, 1, rowBytes, f);
    }
    free(row);
    fclose(f);
    return 0;
}

// L3 + R3: the screen as it is (render target 0, the interface drawn on it) to a BMP in game:\UI Screenshots
// (LAIKA 64's h64_xenos_save_backbuffer).
int h64_xenos_save_backbuffer(IDirect3DDevice9 *dev, const char *path)
{
    static IDirect3DTexture9 *s_cap;
    static unsigned s_capW, s_capH;
    D3DLOCKED_RECT lr;
    IDirect3DSurface9 *bb;
    D3DSURFACE_DESC d;
    unsigned *untiled;
    unsigned i;
    int ok;
    if (FAILED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb))) return -1;
    bb->GetDesc(&d);
    bb->Release();
    if (!s_cap || s_capW != d.Width || s_capH != d.Height)
    {
        if (s_cap) { s_cap->Release(); s_cap = NULL; }
        if (FAILED(dev->CreateTexture(d.Width, d.Height, 1, D3DUSAGE_CPU_CACHED_MEMORY, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &s_cap, NULL)))
            return -1;
        s_capW = d.Width;
        s_capH = d.Height;
    }
    dev->Resolve(D3DRESOLVE_RENDERTARGET0, NULL, s_cap, NULL, 0, 0, NULL, 0.0f, 0, NULL);
    dev->BlockUntilIdle();
    if (FAILED(s_cap->LockRect(0, &lr, NULL, D3DLOCK_READONLY))) return -1;
    for (i = 0; i < d.Width * d.Height * 4; i += 128) __dcbf(i, lr.pBits);   // the GPU wrote behind the caches
    untiled = (unsigned *)malloc(d.Width * d.Height * 4);
    if (!untiled) { s_cap->UnlockRect(0); return -1; }
    XGUntileSurface(untiled, d.Width * 4, NULL, lr.pBits, d.Width, d.Height, NULL, 4);
    s_cap->UnlockRect(0);
    ok = write_argb_bmp(path, (const unsigned char *)untiled, d.Width * 4, d.Width, d.Height);
    free(untiled);
    return ok;
}
