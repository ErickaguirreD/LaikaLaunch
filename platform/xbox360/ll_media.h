// LAIKA Launch - pictures: raw RGBA files on disk ("LLC1", width, height, then
// the pixels), and a worker thread that downloads or reads pictures, cuts a
// wrap-around box's front out, fits them to a size and hands them back (the
// cover and background pickers' thumbnails) or saves them (covers, backgrounds).
#ifndef LL_MEDIA_H
#define LL_MEDIA_H

#include <xtl.h>

int RawSave(const char *path, const unsigned char *rgba, int w, int h);
unsigned char *RawLoad(const char *path, int *w, int *h);

// Where a game's cover and background are kept.
void CoverFile(DWORD titleId, char *out, int size);
void BackgroundFile(DWORD titleId, char *out, int size);

// What to do with the picture got.
enum { FIT_INSIDE = 0,   // as large as fits w x h, its shape kept
       FIT_COVER,        // a box: a wrap-around one's front (its right part) cut out first, then FIT_INSIDE
       FIT_FILL };       // filling w x h, cut to its shape (backgrounds)

struct MediaJob
{
    int id;                 // the caller's (results are matched by it)
    char host[64];          // a download from https://host/path ...
    char path[600];
    char file[260];         // ... or a picture file on the console (when host is "")
    int fit, w, h;
    char saveTo[128];       // saved there as raw RGBA (and no pixels handed back) when set
};

struct MediaResult
{
    int id, ok;
    unsigned char *rgba;    // malloc'd, NULL when saved or failed
    int w, h;
};

void MediaStart(void);
void MediaRequest(const MediaJob *job);
int MediaTake(MediaResult *r);
// Jobs not started yet dropped, and results not taken freed (a picker closed).
void MediaClear(void);
int MediaBusy(void);

// The picture of `enc` (JPEG, PNG, BMP) fitted as `fit` says: malloc'd RGBA, NULL when unreadable. Any thread.
unsigned char *MediaFit(const unsigned char *enc, long size, int fit, int w, int h, int *ow, int *oh);

#endif
