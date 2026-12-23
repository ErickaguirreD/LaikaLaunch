// LAIKA Launch - what the screens share: colours, the frame's pieces (the
// background, the header, the LAIKA players' band), toasts, the settings.
#ifndef LL_COMMON_H
#define LL_COMMON_H

#include <xtl.h>
#include <vector>
#include "ll_games.h"
#include "ll_settings.h"
#include "xb_ui.h"

#define COL_BG       D3DCOLOR_ARGB(255, 11, 14, 22)
#define COL_PANEL2   D3DCOLOR_ARGB(150, 50, 58, 82)
#define COL_LINE     D3DCOLOR_ARGB(60, 255, 255, 255)
#define COL_TEXT     D3DCOLOR_ARGB(255, 235, 238, 245)
#define COL_DIM      D3DCOLOR_ARGB(255, 150, 158, 178)
#define COL_ACCENT   D3DCOLOR_ARGB(255, 110, 150, 255)
#define COL_GREEN    D3DCOLOR_ARGB(255, 76, 175, 80)
#define COL_PLAYING  D3DCOLOR_ARGB(255, 160, 205, 160)
#define COL_X360     D3DCOLOR_ARGB(255, 118, 185, 0)

extern Settings g_settings;

// The device the screens draw with, at any time (UiDevice() is NULL outside UiBegin/UiEnd).
IDirect3DDevice9 *LLDevice(void);

void Toast(const char *text);
// A title's cover by its ID from the library's cache (asked when missing): 1 when drawn.
int CoverDrawById(DWORD titleId, float x, float y, float w, float h, float r);
// Starts a title: an .xex or a package (Games on Demand, Arcade); returns only when it did not start (main.cpp).
void LaunchImage(const char *path);
// A package (Games on Demand, Arcade): an STFS file ("CON ", "LIVE", "PIRS") (main.cpp).
int IsPackage(const char *path);
// A highlight gliding to (x, y, w, h) instead of jumping; `id` names it (main.cpp).
void GlideRect(int id, float *x, float *y, float *w, float *h);
// The selection's ring and the accent, in the borders' colour.
D3DCOLOR AccentColor(int alpha);
// A row picked in a list: a lighter body and the accent bar on its left.
void DrawSelectRow(float x, float y, float w, float h);
// A player's picture: a disc in a colour of the name's, its first letter.
void DrawAvatar(float cx, float cy, float r, const char *name);
// The screen's title on the left under the header.
void DrawTitle(const char *title, const char *sub);
void DrawFooter(const char *hints, const char *right);
// TV and Radio: their volume's card shown a moment (main.cpp, as the music's).
void MediaVolumeShown(void);
// LAIKA Launch's brand (Laika and the chrome name) fitted in a box: Ajustes' logo.
void DrawBrand(float x, float y, float w, float h);
// LAIKA Online opened on Mi cuenta (profiles: on its LAIKA 64 profiles page).
void OnlineOpenAccount(int profiles);

// Screens of ll_screens.cpp. Each returns 1 when B leaves it.
int OnlineScreenInput(WORD b);    // 1: B taken (the account page closed), else B leaves the page
void OnlineScreenDraw(void);
int FilesScreenInput(WORD b);   // 1 B left it, 2 a video to play (FilesVideo)
const char *FilesVideo(void);
void FilesScreenDraw(void);
void FilesScreenOpen(void);
// The settings' rows (Ajustes' groups list them by these).
enum
{
    ROW_REGION = 0, ROW_NAMELANG, ROW_NAMESRC, ROW_FALLBACK, ROW_TRANSDESC, ROW_DISC,
    ROW_GAMEBG, ROW_EXTRAS, ROW_BGDIM, ROW_KENBURNS, ROW_BGCYCLE, ROW_FXOVER, ROW_BGTRANS, ROW_BGFALLBACK,
    ROW_FX, ROW_FXC1, ROW_FXC2, ROW_FXC3, ROW_FXSPEED,
    ROW_MUSIC, ROW_TRACK, ROW_MUSICVOL, ROW_SKIP,
    ROW_SFX, ROW_SFXSTYLE, ROW_SFXVOL,
    ROW_UIRES, ROW_UIZOOM, ROW_MENUSTYLE, ROW_BWIDTH, ROW_BCOLOR, ROW_BOPACITY, ROW_POPACITY, ROW_PCOLOR, ROW_PROUND, ROW_FONT, ROW_BAND, ROW_WEATHER, ROW_TEMPS, ROW_TEMPWARN, ROW_TEMPUNIT, ROW_SAVER,
    ROW_NROOMS, ROW_NGAMES, ROW_NPLAYERS,
    ROW_HOMESTYLE, ROW_FTP, ROW_FTPUSER, ROW_FTPPASS, ROW_FTPPORT,
    ROW_LANG, ROW_MUSICORDER,
    ROW_GNOTICE, ROW_GINVITE, ROW_GMSG, ROW_GFRIEND,   // the plugin's notices inside the games (Online > Avisos en juegos)
    ROW_PGTEMPS, ROW_PGONLINE, ROW_PANYDASH,           // the plugin (Consola > Plugin de LAUNCH)
    ROW_BGBLUR,   // (in no page since 2026-12: the background is never blurred; kept last, out of the groups' ranges)
    ROW_COUNT
};
// A row shown as a switch: 1 on, 0 off (-1: not a switch); a row shown as a bar: its level 0..1 (0: not a bar).
int SettingsRowSwitch(int row);
int SettingsRowBar(int row, float *level);
// The settings' rows by group (Sistema's sections): a group's count and first row, a row's name, icon, value
// (*swatch > 0: a colour of the effects' palette instead of words) and its change (dir -1 / +1).
enum { SETGROUP_LIBRARY = 0, SETGROUP_FX, SETGROUP_GAMEBG, SETGROUP_MUSIC, SETGROUP_INTERFACE, SETGROUP_NOTICES, SETGROUP_COUNT };
int SettingsGroupRows(int group, int *first);
const char *SettingsRowName(int row);
unsigned char SettingsRowIcon(int row);
void SettingsRowValue(int row, char *out, int size, int *swatch);
void SettingsRowChange(int row, int dir);
const char *SettingsRowHelp(int row);   // what the row does, a sentence or two
// A row's keyboard (the FTP's user, password, port): 1 while it is open (it takes the pad), applied as it closes.
int SettingsKeyboardBusy(void);
const char *SettingsGroupNote(int group);
// The fans' rows (main.cpp), their temperatures now and the last five minutes' graph.
int FanRowCount(void);
const char *FanRowName(int row);
unsigned char FanRowIcon(int row);
void FanRowValue(int row, char *out, int size, float *bar);   // *bar: 0..1 a speed shown under it, < 0 none
void FanRowChange(int row, int dir);
const char *FanRowHelp(int row);
void FanTemps(float *now3);
void FanGraphDraw(float x, float y, float w, float h);
const char *FanStatusLine(int *hot);
// LAIKA 64 started (the online page's A): 0 when it is not in the library.
int LaunchLaika64(void);

// main.cpp's library, for the pages of ll_screens2.cpp: a game's cover as the library draws it, a game by title ID.
struct Game;
void DrawGameCover(const Game *g, float x, float y, float w, float h);
const Game *FindGameByTitle(DWORD titleId);
// Pages of ll_screens2.cpp (Input returns 1 when B leaves it).
void TuScreenOpen(const Game *g);
int TuScreenInput(WORD b);
void TuScreenDraw(void);
void TuAllScreenOpen(const std::vector<Game> &games);
int TuAllScreenInput(WORD b);        // 2: Y, the selected game's versions (TuAllSelected)
void TuAllScreenDraw(void);
DWORD TuAllSelected(void);
void ContentScreenOpen(const Game *g);
int ContentScreenInput(WORD b);
void ContentScreenDraw(void);
void SystemScreenOpen(void);
int SystemScreenInput(WORD b);       // 3: the files' page, 4: LAIKA Online's
void SystemScreenDraw(void);
void SystemSetBackupFlush(void (*flush)(void));   // what saves LAUNCH's state before a backup

#endif
