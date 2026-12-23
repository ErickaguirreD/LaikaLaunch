// LAIKA Launch - the settings (game:\data\settings.ini), as LAIKA 64's:
// background effect and its colours, music and interface sounds, the panels'
// borders, opacity, colour and corners, the font.
#ifndef LL_SETTINGS_H
#define LL_SETTINGS_H

#define SETTINGS_TABS 8   // the library's tabs (main.cpp TAB_COUNT)

struct Settings
{
    int bgEffect, fxColor[3], fxSpeed;
    int musicMode;          // XB_MUSIC_ORDER, _RANDOM, _TRACK, _OFF
    char musicTrack[128];
    int musicVolume, sfxOn, sfxVolume, sfxStyle;
    int borderColor;        // 0: the accent, else a swatch of the effects' palette
    int borderWidth;        // 0..4
    int borderOpacity;      // 0..100
    int panelOpacity;       // 0..100
    int panelColor;         // 0: the interface's own, else a swatch
    int panelRound;         // 0..3
    int font;
    int onlineBand;         // the LAIKA players' band over the library
    // Ajustes > Biblioteca
    int coverRegion;        // REGION_* (ll_ss.h): ScreenScraper's box of that region
    int nameLang;           // NAMELANG_*: the names' language (0: the console's)
    int nameSource;         // NAMESRC_*
    int regionFallback;     // 0: another region of ScreenScraper's, 1: XboxUnity's cover
    int gameBg;             // GAMEBG_*: each game's background when it has none of its own
    int extras;             // fan art and screenshots downloaded (ScreenScraper)
    // each game's background picture
    int bgDim;              // 0..90: darkened by that much
    int bgBlur;             // 0 none, 1 soft, 2 strong
    int kenBurns;           // a slow pan and zoom
    int bgCycle;            // seconds between its pictures (fan art, screenshots); 0: one picture
    int fxOver;             // the animated background over it: 0 no, 1 soft, 2 yes
    int bgTransition;       // 0 fade, 1 quick fade, 2 cut
    int bgFallback;         // without a picture: 0 the animated background, 1 the cover blurred
    // the library
    int view;               // VIEW_*: the tab's now (BACK changes it)
    int tabView[SETTINGS_TABS];   // each library tab's own view
    int showHidden;         // hidden games shown (dimmed)
    int temps;              // TEMPS_*: the header's temperatures
    int tempWarn;           // degrees C from which a temperature shows red
    int descTranslate;      // the descriptions in the names' language (else in English), as LAIKA 64's
    int tempUnit;           // 0 Celsius, 1 Fahrenheit (tempWarn stays in Celsius)
    // the fans (ll_smc.h)
    int fanMode;            // 0 the console's own control, 1 manual
    int fanProfile;         // 0 quiet, 1 normal, 2 game, 3 full, 4 own
    int fanCpu, fanGpu;     // FAN_MIN..100 percent
    int fanSafety;          // full speed from tempWarn (manual only)
    int fanRestore;         // the console's control again when LAUNCH is left
    int fanAtStart;         // the manual speeds set when LAUNCH starts
    int saverMinutes;       // the screen saver after this long untouched (0: never)
    int noticeRooms, noticeGames, noticePlayers;   // LAIKA Online's notices
    // the plugin (platform/xbox360/plugin, it reads them from settings.ini): LAIKA's notices inside the games (off at first),
    // which ones; the Guide's temperatures and its LAIKA Online button
    int gameNotices, gameInvites, gameMsgs, gameFriends;
    int plugTemps, plugOnline;
    int discAction;         // DISC_ASK / DISC_PLAY / DISC_NOTHING: a game disc put in the tray
    int uiRes;              // UIRES_*: the back buffer LAUNCH draws into (from the next start)
    int uiZoom;             // 80..110 percent: the whole interface scaled around the screen's middle (TVs that cut the edges)
    int menuStyle;          // MENUSTYLE_*: START's look
    int weatherChip;        // the weather next to the clock
    int homeStyle;          // HOME_*: the home's look (BACK on it changes it)
    int homeHints;          // the home's buttons at its foot (START > Interfaz), every style
    int viewLock;           // the views locked (START > Interfaz): BACK changes neither the home's style nor a list's view
    int startTab;           // what opens at start: 0 the home, else a library tab (main.cpp TAB_*: Xbox 360 .. Emuladores)
    int homeHide;           // the home's sections hidden (START > Interfaz), a bit per DOCK_* (main.cpp); one always stays
    int lang;               // LANG_* (ll_lang.h); -1 the console's
    int ftpOn, ftpPort;     // LAUNCH's FTP server: on, its port (1..65535)
    char ftpUser[24], ftpPass[24];   // its user and password
    // wallpapers (game:\wallpapers, as LAIKA 64's): shown, the picture chosen ("": the first), its layout (UI_FIT_*),
    // seconds each (0: never changes), the transition (UI_TRANS_*), at random, darkened by (0..80)
    int wallOn, wallFit, wallSecs, wallTrans, wallShuffle, wallDim;
    char wallFile[128];
    int musicOrder;         // XB_MUSIC_ORDER / _RANDOM / _TRACK: the music's order (kept while it is off)
    int mediaVolume;        // TV's and Radio's volume (LB/RB there), apart from the music's
    int contentLang;        // LANG_*: the language of what Ver y escuchar offers first (-1: the interface's)
    int videoFit;           // a film full screen (Y changes it): 0 fitted, 1 filling the screen (cut), 2 stretched, 3 zoomed (4:3 in 16:9)
};

enum { VIEW_CAROUSEL = 0, VIEW_GRID, VIEW_LIST, VIEW_SPOTLIGHT, VIEW_SHELF, VIEW_ROWS, VIEW_MOSAIC, VIEW_CINEMA, VIEW_WHEEL,
       VIEW_COMPACT, VIEW_BOX3D, VIEW_TILES, VIEW_METRO, VIEW_COLUMNS, VIEW_COUNT };   // ROWS: the gallery, COMPACT: the table   // VIEW_BOX3D: the carousel of green 3D cases
enum { DISC_ASK = 0, DISC_PLAY, DISC_NOTHING, DISC_ACTION_COUNT };
enum { UIRES_480 = 0, UIRES_720, UIRES_1080, UIRES_COUNT };
enum { MENUSTYLE_TILES = 0, MENUSTYLE_ROW, MENUSTYLE_COUNT };
enum { HOME_GREET = 0, HOME_CLOCK, HOME_LIST, HOME_CHANNELS, HOME_TILES, HOME_X360, HOME_COUNT };   // CHANNELS: a row per section; X360: tabs over tiles
enum { TEMPS_OFF = 0, TEMPS_CPU_GPU, TEMPS_ALL, TEMPS_COUNT };

enum { NAMELANG_AUTO = 0, NAMELANG_ES, NAMELANG_EN, NAMELANG_PT, NAMELANG_FR, NAMELANG_DE, NAMELANG_IT, NAMELANG_JA, NAMELANG_COUNT };
enum { NAMESRC_GAME = 0, NAMESRC_UNITY, NAMESRC_SS, NAMESRC_COUNT };
enum { GAMEBG_OFF = 0, GAMEBG_FANART, GAMEBG_BLURRED, GAMEBG_COUNT };
// The STFS header's display name slot of nameLang (the console's language for NAMELANG_AUTO).
int SettingsNameSlot(const Settings *s);
// The ScreenScraper region of the names' language (REGION_*).
int SettingsNameRegion(const Settings *s);
// The descriptions' language ("es", "en"...): the names' one when translating, else English.
const char *SettingsDescLang(const Settings *s);

void SettingsLoad(Settings *s);
void SettingsSave(const Settings *s);
// Everything set at once: the drawing's panels, the effect, the music, the sounds.
void SettingsApply(const Settings *s);
// The back buffer's size for uiRes.
void SettingsResolution(const Settings *s, int *w, int *h);
// The border colour as drawn (the accent or the swatch), with alpha `a`.
unsigned long SettingsEdge(const Settings *s, int a);

#define MUSIC_DIR "game:\\music"
#define WALL_DIR "game:\\wallpapers"

#endif
