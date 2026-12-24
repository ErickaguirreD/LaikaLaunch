// LAIKA Launch - the settings (see ll_settings.h).
#include "ll_settings.h"
#include "ll_lang.h"

#include <xtl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ll_fx.h"
#include "ll_ss.h"
#include "ll_games.h"
#include "xb_audio.h"
#include "xb_ui.h"
#include "ll_ftp.h"

#define SETTINGS_FILE "game:\\data\\settings.ini"

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static void defaults(Settings *s)
{
    memset(s, 0, sizeof(*s));
    s->lang = -1;   // the console's
    s->bgEffect = 18;   // BGFX_NEBULA: LAIKA's space
    s->fxSpeed = 100;
    s->musicMode = XB_MUSIC_ORDER;
    s->musicVolume = 60;
    s->mediaVolume = 80;
    s->contentLang = -1;
    s->videoFit = 0;
    s->sfxOn = 1;
    s->sfxVolume = 70;
    s->borderWidth = 1;
    s->borderOpacity = 100;
    s->panelOpacity = 30;
    s->panelRound = 2;
    s->onlineBand = 1;
    s->gameBg = GAMEBG_FANART;
    s->extras = 1;
    s->bgDim = 60;
    s->bgBlur = 0;
    s->kenBurns = 1;
    s->bgCycle = 20;
    s->fxOver = 1;
    s->bgFallback = 1;   // a game with no picture at all: its cover blurred
    s->tempWarn = 75;
    s->descTranslate = 1;
    s->fanProfile = 1;
    s->fanCpu = 65;
    s->fanGpu = 70;
    s->fanSafety = 1;
    s->fanRestore = 0;   // manual speeds kept in the games (as FSD): set back to automatic there, a Slim user thought them ignored
    s->fanAtStart = 1;
    s->saverMinutes = 5;
    s->wallFit = UI_FIT_FILL;
    s->wallSecs = 30;
    s->wallTrans = UI_TRANS_FADE;
    s->wallDim = 40;
    s->noticeRooms = 1;
    s->noticeGames = 1;
    s->gameNotices = s->gameInvites = s->gameMsgs = 1;   // (in-game notices on from 12-24: the invitations reach a 360 game)
    s->plugTemps = s->plugOnline = 1;
    s->homeHints = 1;
    s->uiRes = UIRES_720;
    s->uiZoom = 100;
    s->weatherChip = 1;
    s->ftpOn = 1;
    s->ftpPort = 21;
    strcpy(s->ftpUser, "xbox");
    strcpy(s->ftpPass, "xbox");
}

void SettingsLoad(Settings *s)
{
    FILE *f = fopen(SETTINGS_FILE, "r");
    char line[256];
    int viewNew = 0;   // "view2" read (else "view", of before 0.6, moved past the 3D box)
    int tabViews = 0;  // "tabviews" read (else every tab on the one view of before)
    defaults(s);
    if (!f) return;
    while (fgets(line, sizeof(line), f))
    {
        char *eq = strchr(line, '='), *end;
        int v;
        if (!eq) continue;
        *eq++ = 0;
        end = eq + strlen(eq);
        while (end > eq && (end[-1] == '\n' || end[-1] == '\r')) *--end = 0;
        v = atoi(eq);
        if (!strcmp(line, "bgfx")) s->bgEffect = v;
        else if (!strcmp(line, "fxcolor1")) s->fxColor[0] = v;
        else if (!strcmp(line, "fxcolor2")) s->fxColor[1] = v;
        else if (!strcmp(line, "fxcolor3")) s->fxColor[2] = v;
        else if (!strcmp(line, "fxspeed")) s->fxSpeed = v;
        else if (!strcmp(line, "music")) s->musicMode = v;
        else if (!strcmp(line, "musictrack")) { strncpy(s->musicTrack, eq, sizeof(s->musicTrack) - 1); }
        else if (!strcmp(line, "musicvolume")) s->musicVolume = v;
        else if (!strcmp(line, "mediavolume")) s->mediaVolume = v;
        else if (!strcmp(line, "contentlang")) s->contentLang = v;
        else if (!strcmp(line, "videofit")) s->videoFit = v;
        else if (!strcmp(line, "sfx")) s->sfxOn = v;
        else if (!strcmp(line, "sfxvolume")) s->sfxVolume = v;
        else if (!strcmp(line, "sfxstyle")) s->sfxStyle = v;
        else if (!strcmp(line, "bordercolor")) s->borderColor = v;
        else if (!strcmp(line, "borderwidth")) s->borderWidth = v;
        else if (!strcmp(line, "borderopacity")) s->borderOpacity = v;
        else if (!strcmp(line, "panelopacity")) s->panelOpacity = v;
        else if (!strcmp(line, "panelcolor")) s->panelColor = v;
        else if (!strcmp(line, "panelround")) s->panelRound = v;
        else if (!strcmp(line, "font")) s->font = v;
        else if (!strcmp(line, "onlineband")) s->onlineBand = v;
        else if (!strcmp(line, "coverregion")) s->coverRegion = v;
        else if (!strcmp(line, "namelang")) s->nameLang = v;
        else if (!strcmp(line, "namesource")) s->nameSource = v;
        else if (!strcmp(line, "regionfallback")) s->regionFallback = v;
        else if (!strcmp(line, "gamebg")) s->gameBg = v;
        else if (!strcmp(line, "extras")) s->extras = v;
        else if (!strcmp(line, "bgdim")) s->bgDim = v;
        else if (!strcmp(line, "bgblur")) s->bgBlur = 0;   // (the background is no longer blurred: the option is gone)
        else if (!strcmp(line, "kenburns")) s->kenBurns = v;
        else if (!strcmp(line, "bgcycle")) s->bgCycle = v;
        else if (!strcmp(line, "fxover")) s->fxOver = v;
        else if (!strcmp(line, "bgtransition")) s->bgTransition = v;
        else if (!strcmp(line, "bgfallback")) s->bgFallback = v;
        else if (!strcmp(line, "view")) { if (!viewNew) s->view = v == 7 ? 0 : v > 7 ? v - 1 : v; }   // before 0.6: 7 was the 3D box
        else if (!strcmp(line, "view2")) { s->view = v; viewNew = 1; }
        else if (!strcmp(line, "tabviews"))
        {
            const char *p = eq;
            int k;
            for (k = 0; k < SETTINGS_TABS && *p; k++)
            {
                s->tabView[k] = atoi(p);
                while (*p && *p != ',') p++;
                if (*p == ',') p++;
            }
            tabViews = 1;
        }
        else if (!strcmp(line, "showhidden")) s->showHidden = v;
        else if (!strcmp(line, "temps")) s->temps = v;
        else if (!strcmp(line, "tempwarn")) s->tempWarn = v;
        else if (!strcmp(line, "desctranslate")) s->descTranslate = v;
        else if (!strcmp(line, "tempunit")) s->tempUnit = v ? 1 : 0;
        else if (!strcmp(line, "fanmode")) s->fanMode = v ? 1 : 0;
        else if (!strcmp(line, "fanprofile")) s->fanProfile = clampi(v, 0, 4);
        else if (!strcmp(line, "fancpu")) s->fanCpu = clampi(v, 45, 100);
        else if (!strcmp(line, "fangpu")) s->fanGpu = clampi(v, 45, 100);
        else if (!strcmp(line, "fansafety")) s->fanSafety = v ? 1 : 0;
        // "fanrestore2": "fanrestore" (1, back to automatic, the default until 1.2) is left unread once - the speeds
        // then kept in the games for everyone, as the new default (a Slim user found them dropped in every game)
        else if (!strcmp(line, "fanrestore2")) s->fanRestore = v ? 1 : 0;
        else if (!strcmp(line, "fanatstart")) s->fanAtStart = v ? 1 : 0;
        else if (!strcmp(line, "saver")) s->saverMinutes = clampi(v, 0, 60);
        else if (!strcmp(line, "noticerooms")) s->noticeRooms = v ? 1 : 0;
        else if (!strcmp(line, "noticegames")) s->noticeGames = v ? 1 : 0;
        else if (!strcmp(line, "noticeplayers")) s->noticePlayers = v ? 1 : 0;
        // "gamenotices2": the in-game notices as chosen since they came on by default (12-24); the "gamenotices" of
        // before (0 for everyone who never touched it) is not read, so they come on once
        else if (!strcmp(line, "gamenotices2")) s->gameNotices = v ? 1 : 0;
        else if (!strcmp(line, "gameinvites")) s->gameInvites = v ? 1 : 0;
        else if (!strcmp(line, "gamemsgs")) s->gameMsgs = v ? 1 : 0;
        else if (!strcmp(line, "gamefriends")) s->gameFriends = v ? 1 : 0;
        else if (!strcmp(line, "plugtemps")) s->plugTemps = v ? 1 : 0;
        else if (!strcmp(line, "plugonline")) s->plugOnline = v ? 1 : 0;
        else if (!strcmp(line, "homehints")) s->homeHints = v ? 1 : 0;
        else if (!strcmp(line, "discaction")) s->discAction = clampi(v, 0, DISC_ACTION_COUNT - 1);
        else if (!strcmp(line, "uires")) s->uiRes = clampi(v, 0, UIRES_COUNT - 1);
        else if (!strcmp(line, "uizoom")) s->uiZoom = clampi(v, 80, 110);
        else if (!strcmp(line, "menustyle")) s->menuStyle = clampi(v, 0, MENUSTYLE_COUNT - 1);
        else if (!strcmp(line, "weatherchip")) s->weatherChip = v ? 1 : 0;
        else if (!strcmp(line, "homestyle")) s->homeStyle = clampi(v, 0, HOME_COUNT - 1);
        else if (!strcmp(line, "viewlock")) s->viewLock = v ? 1 : 0;
        else if (!strcmp(line, "homehide")) s->homeHide = clampi(v, 0, 0xFF);
        else if (!strcmp(line, "starttab")) s->startTab = clampi(v, 0, 5);
        else if (!strcmp(line, "lang")) s->lang = LangFromCode(eq);
        else if (!strcmp(line, "ftp")) s->ftpOn = v ? 1 : 0;
        else if (!strcmp(line, "ftpport")) s->ftpPort = clampi(v, 1, 65535);
        else if (!strcmp(line, "ftpuser")) { if (eq[0]) { strncpy(s->ftpUser, eq, sizeof(s->ftpUser) - 1); s->ftpUser[sizeof(s->ftpUser) - 1] = 0; } }
        else if (!strcmp(line, "ftppass")) { strncpy(s->ftpPass, eq, sizeof(s->ftpPass) - 1); s->ftpPass[sizeof(s->ftpPass) - 1] = 0; }
        else if (!strcmp(line, "wall")) s->wallOn = v ? 1 : 0;
        else if (!strcmp(line, "wallfile")) { strncpy(s->wallFile, eq, sizeof(s->wallFile) - 1); s->wallFile[sizeof(s->wallFile) - 1] = 0; }
        else if (!strcmp(line, "wallfit")) s->wallFit = clampi(v, 0, UI_FIT_COUNT - 1);
        else if (!strcmp(line, "wallsecs")) s->wallSecs = clampi(v, 0, 3600);
        else if (!strcmp(line, "walltrans")) s->wallTrans = clampi(v, 0, UI_TRANS_COUNT - 1);
        else if (!strcmp(line, "wallshuffle")) s->wallShuffle = v ? 1 : 0;
        else if (!strcmp(line, "walldim")) s->wallDim = clampi(v, 0, 80);
        else if (!strcmp(line, "musicorder")) s->musicOrder = clampi(v, 0, XB_MUSIC_TRACK);
    }
    fclose(f);
    if (!FxValid(s->bgEffect)) s->bgEffect = 18;   // (BGFX_NEBULA, the default; LAUNCH's own are numbered from 200)
    s->fxSpeed = clampi(s->fxSpeed, 25, 300);
    s->musicMode = clampi(s->musicMode, 0, XB_MUSIC_OFF);
    if (s->musicMode != XB_MUSIC_OFF) s->musicOrder = s->musicMode;
    s->musicVolume = clampi(s->musicVolume, 0, 100);
    s->mediaVolume = clampi(s->mediaVolume, 0, 100);
    s->contentLang = clampi(s->contentLang, -1, LANG_COUNT - 1);
    s->videoFit = clampi(s->videoFit, 0, 3);
    s->sfxVolume = clampi(s->sfxVolume, 0, 100);
    s->sfxStyle = clampi(s->sfxStyle, 0, XB_SFX_STYLE_COUNT - 1);
    s->borderColor = clampi(s->borderColor, 0, FxPaletteCount());
    s->borderWidth = clampi(s->borderWidth, 0, 4);
    s->borderOpacity = clampi(s->borderOpacity, 0, 100);
    s->panelOpacity = clampi(s->panelOpacity, 0, 100);
    s->panelColor = clampi(s->panelColor, 0, FxPaletteCount());
    s->panelRound = clampi(s->panelRound, 0, 3);
    s->font = clampi(s->font, 0, UiFontCount() - 1);
    s->coverRegion = clampi(s->coverRegion, 0, REGION_COUNT - 1);
    s->nameLang = clampi(s->nameLang, 0, NAMELANG_COUNT - 1);
    s->nameSource = clampi(s->nameSource, 0, NAMESRC_COUNT - 1);
    s->regionFallback = clampi(s->regionFallback, 0, 1);
    s->gameBg = clampi(s->gameBg, 0, GAMEBG_COUNT - 1);
    s->extras = clampi(s->extras, 0, 1);
    s->bgDim = clampi(s->bgDim, 0, 90);
    s->bgBlur = clampi(s->bgBlur, 0, 2);
    s->kenBurns = clampi(s->kenBurns, 0, 1);
    s->bgCycle = clampi(s->bgCycle, 0, 120);
    s->fxOver = clampi(s->fxOver, 0, 2);
    s->bgTransition = clampi(s->bgTransition, 0, 2);
    s->bgFallback = clampi(s->bgFallback, 0, 1);
    s->view = clampi(s->view, 0, VIEW_COUNT - 1);
    {
        int k;
        for (k = 0; k < SETTINGS_TABS; k++) s->tabView[k] = tabViews ? clampi(s->tabView[k], 0, VIEW_COUNT - 1) : s->view;
        for (k = 0; k < SETTINGS_TABS; k++) if (s->tabView[k] == VIEW_SHELF) s->tabView[k] = VIEW_GRID;   // (the shelf view is gone)
    }
    s->showHidden = clampi(s->showHidden, 0, 1);
    s->temps = clampi(s->temps, 0, TEMPS_COUNT - 1);
    s->tempWarn = clampi(s->tempWarn, 60, 95);
}

int SettingsNameSlot(const Settings *s)
{
    static const int slots[NAMELANG_COUNT] = { -1, 4, 0, 8, 3, 2, 5, 1 };
    if (s->nameLang != NAMELANG_AUTO) return slots[s->nameLang];
    switch (XGetLanguage())
    {
    case XC_LANGUAGE_JAPANESE: return 1;
    case XC_LANGUAGE_GERMAN: return 2;
    case XC_LANGUAGE_FRENCH: return 3;
    case XC_LANGUAGE_SPANISH: return 4;
    case XC_LANGUAGE_ITALIAN: return 5;
    case XC_LANGUAGE_PORTUGUESE: return 8;
    }
    return 0;
}

const char *SettingsDescLang(const Settings *s)
{
    // the STFS header's slots: 0 English, 1 Japanese, 2 German, 3 French, 4 Spanish, 5 Italian, 8 Portuguese
    static const char *const codes[9] = { "en", "jp", "de", "fr", "es", "it", "en", "en", "pt" };
    int slot;
    if (!s->descTranslate) return "en";
    slot = SettingsNameSlot(s);
    return slot >= 0 && slot < 9 ? codes[slot] : "en";
}

int SettingsNameRegion(const Settings *s)
{
    static const int regions[NAMELANG_COUNT] = { REGION_AUTO, REGION_SP, REGION_US, REGION_LATAM, REGION_EU, REGION_EU, REGION_EU, REGION_JP };
    return s->nameLang == NAMELANG_AUTO ? s->coverRegion : regions[s->nameLang];
}

void SettingsSave(const Settings *s)
{
    FILE *f;
    CreateDirectoryA("game:\\data", NULL);
    f = fopen(SETTINGS_FILE, "w");
    if (!f) return;
    fprintf(f, "bgfx=%d\nfxcolor1=%d\nfxcolor2=%d\nfxcolor3=%d\nfxspeed=%d\nmusic=%d\nmusictrack=%s\nmusicvolume=%d\nsfx=%d\nsfxvolume=%d\n"
               "sfxstyle=%d\nbordercolor=%d\nborderwidth=%d\nborderopacity=%d\npanelopacity=%d\npanelcolor=%d\npanelround=%d\nfont=%d\nonlineband=%d\n"
               "coverregion=%d\nnamelang=%d\nnamesource=%d\nregionfallback=%d\ngamebg=%d\nextras=%d\n"
               "bgdim=%d\nbgblur=%d\nkenburns=%d\nbgcycle=%d\nfxover=%d\nbgtransition=%d\nbgfallback=%d\nview2=%d\nshowhidden=%d\n"
               "temps=%d\ntempwarn=%d\ndesctranslate=%d\ntempunit=%d\n"
               "fanmode=%d\nfanprofile=%d\nfancpu=%d\nfangpu=%d\nfansafety=%d\nfanrestore2=%d\nfanatstart=%d\nsaver=%d\n"
               "noticerooms=%d\nnoticegames=%d\nnoticeplayers=%d\ndiscaction=%d\nuires=%d\nuizoom=%d\nmenustyle=%d\nweatherchip=%d\nhomestyle=%d\nftp=%d\nftpport=%d\nftpuser=%s\nftppass=%s\n",
            s->bgEffect, s->fxColor[0], s->fxColor[1], s->fxColor[2], s->fxSpeed, s->musicMode, s->musicTrack, s->musicVolume, s->sfxOn,
            s->sfxVolume, s->sfxStyle, s->borderColor, s->borderWidth, s->borderOpacity, s->panelOpacity, s->panelColor, s->panelRound,
            s->font, s->onlineBand, s->coverRegion, s->nameLang, s->nameSource, s->regionFallback, s->gameBg, s->extras,
            s->bgDim, s->bgBlur, s->kenBurns, s->bgCycle, s->fxOver, s->bgTransition, s->bgFallback, s->view, s->showHidden, s->temps,
            s->tempWarn, s->descTranslate, s->tempUnit, s->fanMode, s->fanProfile, s->fanCpu, s->fanGpu, s->fanSafety, s->fanRestore,
            s->fanAtStart, s->saverMinutes, s->noticeRooms, s->noticeGames, s->noticePlayers, s->discAction,
            s->uiRes, s->uiZoom, s->menuStyle, s->weatherChip, s->homeStyle,
            s->ftpOn, s->ftpPort, s->ftpUser, s->ftpPass);
    {
        int k;
        fprintf(f, "lang=%s\n", s->lang >= 0 ? LangCode(s->lang) : "auto");
        fprintf(f, "mediavolume=%d\ncontentlang=%d\nvideofit=%d\n", s->mediaVolume, s->contentLang, s->videoFit);
        fprintf(f, "homehide=%d\nstarttab=%d\nviewlock=%d\n", s->homeHide, s->startTab, s->viewLock);
        fprintf(f, "gamenotices2=%d\ngameinvites=%d\ngamemsgs=%d\ngamefriends=%d\nplugtemps=%d\nplugonline=%d\n", s->gameNotices, s->gameInvites,
                s->gameMsgs, s->gameFriends, s->plugTemps, s->plugOnline);
        fprintf(f, "homehints=%d\n", s->homeHints);
        fprintf(f, "wall=%d\nwallfile=%s\nwallfit=%d\nwallsecs=%d\nwalltrans=%d\nwallshuffle=%d\nwalldim=%d\nmusicorder=%d\n", s->wallOn, s->wallFile,
                s->wallFit, s->wallSecs, s->wallTrans, s->wallShuffle, s->wallDim, s->musicOrder);
        fprintf(f, "tabviews=");
        for (k = 0; k < SETTINGS_TABS; k++) fprintf(f, k ? ",%d" : "%d", s->tabView[k]);
        fprintf(f, "\n");
    }
    fclose(f);
}

void SettingsResolution(const Settings *s, int *w, int *h)
{
    if (s->uiRes == UIRES_1080) { *w = 1920; *h = 1080; }
    else if (s->uiRes == UIRES_480) { *w = 848; *h = 480; }
    else { *w = 1280; *h = 720; }
}

unsigned long SettingsEdge(const Settings *s, int a)
{
    int r = 110, g = 150, b = 255;
    if (s->borderColor > 0) FxPaletteRgb(s->borderColor, &r, &g, &b);
    return D3DCOLOR_ARGB(clampi(a, 0, 255), r, g, b);
}

void SettingsApply(const Settings *s)
{
    LangSet(s->lang >= 0 ? s->lang : LangFromConsole());
    static const float rounds[4] = { 0.2f, 0.55f, 1.0f, 1.6f };
    static int musicMode = -1;
    static char musicTrack[128];
    UiSetFont(s->font);
    FtpConfigure(s->ftpOn, s->ftpUser, s->ftpPass, s->ftpPort);
    UiSetZoom(s->uiZoom / 100.0f);
    if (s->panelColor > 0)
    {
        int r, g, b;
        FxPaletteRgb(s->panelColor, &r, &g, &b);
        UiSetPanelColor(r, g, b);
    }
    else UiSetPanelColor(-1, 0, 0);
    // The panel's own fine edge: faint at 1 px, stronger when wider (as LAIKA 64's).
    UiSetPanelStyle((D3DCOLOR)SettingsEdge(s, (int)(s->borderOpacity * (s->borderWidth > 1 ? 1.4f : 0.4f))), (float)s->borderWidth,
                    s->panelOpacity, rounds[s->panelRound]);
    FxSet(s->bgEffect, s->fxColor, s->fxSpeed);
    UiSetWallpapers(WALL_DIR, s->wallOn, s->wallFile, s->wallSecs, s->wallTrans, s->wallDim, s->wallFit, s->wallShuffle);
    GamesSetNameSlot(SettingsNameSlot(s));
    xb_audio_set_music_volume(s->musicVolume);
    xb_audio_set_preview_volume(s->mediaVolume);
    xb_audio_set_sfx_volume(s->sfxVolume);
    xb_audio_ui_enable(s->sfxOn);
    xb_audio_ui_style(s->sfxStyle);
    if (musicMode != s->musicMode || strcmp(musicTrack, s->musicTrack))
    {
        musicMode = s->musicMode;
        strcpy(musicTrack, s->musicTrack);
        if (s->musicMode == XB_MUSIC_OFF) xb_audio_music_stop();
        else xb_audio_music_start(MUSIC_DIR, s->musicMode, s->musicTrack);
    }
}
