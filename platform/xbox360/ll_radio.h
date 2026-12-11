// LAIKA Launch - internet radio: the stations from radio-browser.info (free, open, no account; only MP3 ones, what
// minimp3 plays), the favourites and the ones heard last (game:\data\radio.txt), and the player: a station's
// stream read and decoded on its own thread, its sound on the audio's preview voice (the music silent meanwhile),
// the song's name from its ICY metadata. Its screen is ll_radioscr.cpp.
#ifndef LL_RADIO_H
#define LL_RADIO_H

#include <xtl.h>

#define RADIO_MAX 80
#define RADIO_RECENT_MAX 20

struct RadioStation
{
    char uuid[40], name[96], url[512], cc[4], tags[80];
    int bitrate;
};

// What a list asks of radio-browser: the most heard, a country's (arg its code), a genre's (arg the tag), by name.
enum { RQ_TOP = 0, RQ_COUNTRY, RQ_TAG, RQ_NAME };
// How the last question is: nothing asked yet, being asked, answered, failed (no internet, no server answering).
enum { RQS_IDLE = 0, RQS_BUSY, RQS_DONE, RQS_FAILED };
// The player: off, connecting, playing, cut (it could not be opened or played).
enum { RP_OFF = 0, RP_CONNECTING, RP_PLAYING, RP_FAILED };

struct RadioNow
{
    int state;
    RadioStation st;
    char song[160];    // "Artist - Song" as the station says it ("" when it says nothing)
};

void RadioStart(void);                                   // the favourites and recent ones read (once)
// The content's language (Settings.contentLang, else the interface's) as LANG_*, and as radio-browser and iptv-org
// name it ("spanish", "spa").
int ContentLang(void);
const char *ContentLangRadio(void);
const char *ContentLangIso3(void);
void RadioQuery(int kind, const char *arg);              // asked on a thread; the answer in RadioResults
int RadioResults(RadioStation *out, int max, int *state); // the stations of the last answer, its state
int RadioFavs(RadioStation *out, int max);
int RadioRecents(RadioStation *out, int max);
int RadioIsFav(const char *uuid);
void RadioToggleFav(const RadioStation *s);
void RadioPlay(const RadioStation *s);                   // stops the one playing first
void RadioStop(void);
void RadioNowGet(RadioNow *n);
int RadioPlaying(void);                                  // a station connecting or playing

// The screen (ll_radioscr.cpp): its input 1 when B leaves it.
void RadioScreenOpen(void);
int RadioScreenInput(WORD b);
void RadioScreenDraw(void);

#endif
