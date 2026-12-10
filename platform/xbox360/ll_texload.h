// LAIKA Launch - pictures read off the drawing thread, as LAIKA 64 does its box
// art: a worker reads a cover or background (raw RGBA, ll_media.cpp), makes it
// DXT1 as the Xbox 360's GPU reads it (an eighth of the bytes to upload and to
// draw), and hands it back; the drawing thread only makes the textures, a few
// a frame (a page of covers made at once was a visible hitch).
#ifndef LL_TEXLOAD_H
#define LL_TEXLOAD_H

#include <xtl.h>

enum { TEX_COVER = 0, TEX_BACKGROUND, TEX_BLURRED, TEX_CINEMA };   // TEX_CINEMA: the cover cut wide and blurred (the cinema view without fan art)

struct TexResult
{
    DWORD titleId;
    int kind, index;        // TEX_*, the background's picture
    unsigned char *dxt;     // DXT1 blocks (dxtW x dxtH, whole 4x4 blocks), or NULL ...
    unsigned char *rgba;    // ... RGBA instead (the small blurred ones), or NULL: no picture
    int w, h;               // the picture's own size
    int dxtW, dxtH;
};

void TexStart(void);
// Asked again while waiting changes nothing. `blur`: a background made small first (0 none, 1 soft, 2 strong).
void TexRequest(DWORD titleId, int kind, int index, int blur);
// Covers asked and not read yet dropped (the views moved on): those still shown are asked again.
void TexDropCovers(void);
int TexTake(TexResult *r);
void TexResultFree(TexResult *r);
// The texture of a result (DXT1 or RGBA), NULL when none.
IDirect3DTexture9 *TexCreate(IDirect3DDevice9 *dev, const TexResult *r);

#endif
