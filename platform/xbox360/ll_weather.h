// LAIKA Launch - the weather of the cities chosen (Open-Meteo: free, no account or key): asked every 30 min on its
// own thread, kept in game:\data\weather.txt (the last answer shown without internet). The chip next to the clock,
// START > Clima's page (a card per city, the chosen one's 7 days) and the city search.
#ifndef LL_WEATHER_H
#define LL_WEATHER_H

#include <xtl.h>

#define WEATHER_MAX_CITIES 6
#define WEATHER_DAYS 7
#define WEATHER_MAX_RESULTS 8

struct WeatherCity
{
    char name[48], region[80];   // "Lima", "Lima, Perú"
    float lat, lon;
    int ok;                      // the figures below came at least once
    float temp, wind;            // degrees C, km/h
    int code, isDay, humidity;   // WMO weather code (Open-Meteo's), day or night, percent
    int dayCode[WEATHER_DAYS];
    float dayMax[WEATHER_DAYS], dayMin[WEATHER_DAYS];
    unsigned long at;            // when they came: seconds since 1970 (0: never)
};

struct WeatherPlace { char name[48], region[80]; float lat, lon; int population; };

void WeatherStart(void);
// A copy of the cities (the first is the main one); returns how many.
int WeatherGet(WeatherCity *out);
// The cities changed: the first made the main one, one removed, a place added (at the end; 0 when there are 6).
void WeatherMakeMain(int i);
void WeatherRemove(int i);
int WeatherAdd(const WeatherPlace *p);
// A search for places by name (any thread may ask; the answer comes on the weather thread).
void WeatherSearch(const char *name);
enum { WSEARCH_IDLE = 0, WSEARCH_BUSY, WSEARCH_DONE, WSEARCH_FAILED };
int WeatherSearchGet(WeatherPlace *out, int *count);

// The weather's words ("Parcialmente nublado") and its picture drawn `r` pixels about its middle.
const char *WeatherText(int code);
void WeatherIcon(int code, int isDay, float cx, float cy, float r, float alpha);
// The same moving: `t` seconds (UiTime(); < 0 still) - the sun's rays turning, the stars twinkling, clouds drifting,
// rain and snow falling, lightning - and coming in with `intro` (0..1).
void WeatherIconAnim(int code, int isDay, float cx, float cy, float r, float alpha, float t, float intro);
// The pictures drawn after this in greys (1) or in their colours again (0).
void WeatherIconMono(int on);

// A temperature (degrees C, shown in the chosen unit) with its degree sign from x (align UI_*); returns its width.
float WeatherTempDraw(int font, float size, float x, float cy, D3DCOLOR col, float celsius, int align);
// The chip next to the clock: (right edge, vertical middle); returns its width (0: nothing drawn).
float WeatherChipDraw(float right, float cy);
// START > Clima (Input returns 1 when B leaves it).
void WeatherScreenOpen(void);
int WeatherScreenInput(WORD b);
void WeatherScreenDraw(void);
// Its sky (the chosen city's weather over the whole screen), drawn before the header.
void WeatherSkyDraw(void);

#endif
