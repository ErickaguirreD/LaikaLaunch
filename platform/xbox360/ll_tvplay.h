// LAIKA Launch - the TV player: a channel's address (HLS .m3u8 or an MPEG-TS stream, http or https) played on its
// own threads: the stream read and split (MPEG-TS), its H.264 pictures decoded by OpenH264 and its AAC or MP3 sound
// by FAAD2 / minimp3 on the audio's preview voice; the pictures shown by the sound's clock. Its screen is ll_tvscr.cpp.
#ifndef LL_TVPLAY_H
#define LL_TVPLAY_H

#include <xtl.h>

// How it is: nothing, opening, playing, ended or refused (TvWhy says why).
enum { TV_OFF = 0, TV_OPENING, TV_PLAYING, TV_FAILED };

// The video decoder: 1 FFmpeg's H.264 with x360hw (third_party/x360ffmpeg: the picture built on the GPU, 720p and 1080p
// in time; its libraries built in third_party/x360ffmpeg/build), 0 OpenH264 on one thread (up to ~576p).
#ifndef LL_FFMPEG
#define LL_FFMPEG 1
#endif
// LL_FFMPEG: once, on the thread that made the device, before the main loop (the device is shared from there on).
void TvGpuInit(IDirect3DDevice9 *dev);

void TvPlay(const char *url);    // the one playing stops first (and the radio)
void TvStop(void);
// Films (an MP4 on demand): opened at a time, paused, where they are and how long they last (0: a live channel).
void TvPlayAt(const char *url, long long ms);
void TvPause(int on);
int TvPaused(void);
long long TvPositionMs(void);
long long TvDurationMs(void);
int TvState(void);
int TvReopening(void);   // a channel opened again after an ad break (its last picture still shown)
const char *TvWhy(void);         // why it failed, in Spanish (shown through L())
// The picture due now made ready (1 when there is one; its size), then drawn filling a box (the GPU makes its colours).
int TvPictureSize(IDirect3DDevice9 *dev, int *w, int *h);
void TvDrawPicture(float x, float y, float w, float h);
int TvVideoHeight(void);
// Pluto TV: an ad break plays now (another clip than the programme's), for the screen's notice.
int TvAdBreak(void);

#endif
