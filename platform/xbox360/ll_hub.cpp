// LAIKA Launch - "Ver y escuchar" (see ll_hub.h).
#include <xtl.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../../core/common/h64_log.h"
#include "ll_common.h"
#include "ll_lang.h"
#include "ll_icons.h"
#include "ll_settings.h"
#include "ll_account.h"
#include "ll_radio.h"
#include "ll_tv.h"
#include "ll_tvplay.h"
#include "ll_hub.h"
#include "ll_films.h"
#include "xb_audio.h"

// The rail's places: the search field (-1), the kinds, then the content's language at its foot.
#define HR_SEARCH -1
enum { HR_FORYOU = 0, HR_TV, HR_RADIO, HR_PODCASTS, HR_MOVIES, HR_SERIES, HR_MUSIC, HR_FILES, HR_PLUTO, HR_LANG, HR_COUNT };
static const char *const s_railNames[HR_LANG] = { "Para ti", "TV en vivo", "Radio", "Podcasts", "Pel\xC3\xAD" "culas", "Series", "M\xC3\xBAsica", "Mis archivos",
                                                  "Pluto TV" };
static const unsigned char s_railIcons[HR_LANG] = { UI_ICON_HEART, UI_ICON_SCREEN, UI_ICON_MUSIC, UI_ICON_CHAT, UI_ICON_FRAME, UI_ICON_PLAY, UI_ICON_MUSIC, UI_ICON_SAVE,
                                                    UI_ICON_SCREEN };
static const D3DCOLOR s_railCols[HR_LANG] = { 0, D3DCOLOR_ARGB(255, 226, 120, 40), D3DCOLOR_ARGB(255, 206, 62, 110), D3DCOLOR_ARGB(255, 120, 90, 220),
                                              D3DCOLOR_ARGB(255, 60, 130, 230), D3DCOLOR_ARGB(255, 40, 160, 120), D3DCOLOR_ARGB(255, 230, 180, 40),
                                              D3DCOLOR_ARGB(255, 110, 120, 140), D3DCOLOR_ARGB(255, 232, 186, 0) };
// The rail as shown (the approved design B): Pluto TV on its own (it worked without a fault), Radio, TV marked
// experimental (iptv-org's channels can fail), the files. Podcasts, music, films and series wait out of it.
static const int s_railOrder[] = { HR_FORYOU, HR_PLUTO, HR_RADIO, HR_TV, HR_FILES };
#define RAIL_N ((int)(sizeof(s_railOrder) / sizeof(s_railOrder[0])))
// The place of a rail row: -1 the search, 0 .. RAIL_N - 1 the rows, RAIL_N the content's language.
static int rail_pos(int rail)
{
    int k;
    if (rail == HR_SEARCH) return -1;
    if (rail == HR_LANG) return RAIL_N;
    for (k = 0; k < RAIL_N; k++)
        if (s_railOrder[k] == rail) return k;
    return 0;
}
static int rail_at(int pos) { return pos < 0 ? HR_SEARCH : pos >= RAIL_N ? HR_LANG : s_railOrder[pos]; }
static int s_tvWarn;   // TV's experimental warning shown (A enters, Y goes to Pluto TV, X never again, B back)
#define RAIL_STEP 42   // a rail row (eight of them above the content's language)

// Where the buttons go: the rail, "Para ti"'s cards, a grid (films or series), the search's results, a series' page.
enum { F_RAIL = 0, F_CARDS, F_GRID, F_FIND, F_SERIES };

// The cards: TV channels, radio stations, films, series.
enum { HK_TV = 0, HK_RADIO, HK_FILM, HK_SERIES, HK_FILE };
struct HubCard { int kind; char name[120], sub[80], url[512], group[40]; RadioStation st; Film film; };
#define HUB_ROWS 3
#define HUB_COLS 4
static HubCard s_cards[HUB_ROWS][HUB_COLS];
static int s_cardN[HUB_ROWS];
static int s_focus, s_rail, s_row, s_col;

// The radio's answers: the suggestions (the most heard in the content's language) and a search's, each kept.
static RadioStation s_suggest[HUB_COLS], s_findRadio[24];
static int s_suggestN, s_findRadioN, s_radioAsk = -1;

// A grid: the films' or the series' shelf, its copy, the one chosen and the top row seen of each.
#define GRID_COLS 4
#define GRID_ROWS_SEEN 3
static Film *s_grid;
static int s_gridN, s_gridFor = -1, s_gsel[3], s_gtop[3];
#define SH_MINE 100   // the grid of the videos on the console's drives

// ---- The videos of the console's drives opened before (no drive scanned: the file manager opens them) ----
#define MINE_MAX 30
static Film s_mineF[MINE_MAX];
static int s_mineN;

int HubIsVideo(const char *name)
{
    static const char *const ext[] = { ".mp4", ".m4v", ".mov", ".mkv", ".ts", ".m2ts", ".mts" };
    const char *dot = strrchr(name, '.');
    int i;
    if (!dot) return 0;
    for (i = 0; i < (int)(sizeof(ext) / sizeof(ext[0])); i++) if (!_stricmp(dot, ext[i])) return 1;
    return 0;
}

// The ones opened before, the last first (from where the films were left).
static void mine_load(void)
{
    Film st[30];
    const int n = FilmsStarted(st, 30);
    int i;
    s_mineN = 0;
    for (i = 0; i < n && s_mineN < MINE_MAX; i++) if (FilmIsFile(&st[i])) s_mineF[s_mineN++] = st[i];
}

static void mine_film(int i, Film *f) { *f = s_mineF[i]; }


// The search: its words, the console's keyboard, the results of each kind (the one chosen, the first seen).
enum { G_FILMS = 0, G_SERIES, G_TV, G_RADIO, G_MINE, G_COUNT };
#define FIND_MAX 24
static char s_query[128];
static WCHAR s_kbW[128];
static XOVERLAPPED s_kbOv;
static int s_kb;
static Film s_findFilm[2][FIND_MAX];
static int s_findFilmN[2];
static TvHit s_findTv[FIND_MAX];
static int s_findTvN, s_findTvLoading;
static Film s_findMine[FIND_MAX];
static int s_findMineN;
static DWORD s_findTvAt;
static int s_fRow, s_fCol, s_fOff[G_COUNT];

// A series' page: the series, its seasons, the one chosen, the episode chosen (in the season) and the first seen; where
// B goes back to; an episode to play once it is read (from "Seguir viendo").
static Film s_ser;
static char s_seasons[SERIES_SEASONS][48];
static int s_seasonN, s_season, s_ep, s_epTop, s_seasonTop, s_serBack, s_autoEp = -1;
static int s_seasonEps[SERIES_EPISODES], s_seasonEpN;

// Something full screen: which film (or series and episode), when the bar was last shown, a time it is going to, when
// it was last saved.
static int s_watch;
static Film s_wf;
static DWORD s_osdAt, s_seekAt, s_savedAt;
static long long s_seekTo = -1;
static DWORD s_fitAt;   // when Y last changed the picture's size (its name shown a moment)
static const char *const s_fitNames[4] = { "Ajustado", "Llenar la pantalla", "Estirado", "Zoom" };

static void copy(char *dst, const char *src, int size)
{
    strncpy(dst, src, size - 1);
    dst[size - 1] = 0;
}

static void card_film(HubCard *c, const Film *f)
{
    memset(c, 0, sizeof(*c));
    c->kind = f->series ? HK_SERIES : HK_FILM;
    c->film = *f;
    copy(c->name, f->title, sizeof(c->name));
    if (FilmIsFile(f))
    {
        // a video of the console's: its drive
        char drive[8];
        int k;
        c->kind = HK_FILE;
        for (k = 0; f->id[k] && f->id[k] != ':' && k < 6; k++) drive[k] = f->id[k];
        drive[k] = 0;
        _snprintf(c->sub, sizeof(c->sub) - 1, "%s  \xC2\xB7  %s", L("Mis archivos"), drive);
    }
    else if (f->series && f->sub[0]) copy(c->sub, f->sub, sizeof(c->sub));
    else if (f->year) _snprintf(c->sub, sizeof(c->sub) - 1, "%d", f->year);
}

// The radio's answer, kept as what was asked.
static void radio_take(void)
{
    static RadioStation rs[RADIO_MAX];
    int st = 0, n, i;
    if (s_radioAsk < 0) return;
    n = RadioResults(rs, RADIO_MAX, &st);
    if (st != RQS_DONE && st != RQS_FAILED) return;
    if (s_radioAsk == RQ_TOP)
        for (s_suggestN = 0, i = 0; i < n && s_suggestN < HUB_COLS; i++) s_suggest[s_suggestN++] = rs[i];
    else
    {
        for (s_findRadioN = 0, i = 0; i < n && s_findRadioN < 24; i++) s_findRadio[s_findRadioN++] = rs[i];
        // (the suggestions asked again: Radio's own lists use the same answer)
        RadioQuery(RQ_TOP, NULL);
        s_radioAsk = RQ_TOP;
        return;
    }
    s_radioAsk = -1;
}

// The rows: what was watched and heard last (the films and series started first), the favourites (TV's and the
// radio's in turn), the most heard stations in the content's language.
static void cards_build(void)
{
    static RadioStation rs[RADIO_MAX];
    int row, i;
    radio_take();
    for (row = 0; row < 2; row++)
    {
        const int fav = row == 1;
        int nr = fav ? RadioFavs(rs, RADIO_MAX) : RadioRecents(rs, RADIO_MAX), ti = 0, ri = 0, n = 0;
        if (!fav)
        {
            Film fs[2];
            const int nf = FilmsStarted(fs, 2);
            for (i = 0; i < nf; i++, n++) card_film(&s_cards[row][n], &fs[i]);
        }
        while (n < HUB_COLS)
        {
            HubCard *c = &s_cards[row][n];
            int got = 0;
            memset(c, 0, sizeof(*c));
            if ((n % 2 == 0 || ri >= nr) && TvSaved(fav, ti, c->name, sizeof(c->name), c->url, sizeof(c->url), c->group, sizeof(c->group)))
            {
                c->kind = HK_TV;
                copy(c->sub, c->group[0] ? c->group : "TV", sizeof(c->sub));
                ti++;
                got = 1;
            }
            else if (ri < nr)
            {
                c->kind = HK_RADIO;
                c->st = rs[ri++];
                copy(c->name, c->st.name, sizeof(c->name));
                copy(c->sub, c->st.tags[0] ? c->st.tags : "Radio", sizeof(c->sub));
                got = 1;
            }
            if (!got) break;
            n++;
        }
        s_cardN[row] = n;
    }
    for (s_cardN[2] = 0, i = 0; i < s_suggestN; i++)
    {
        HubCard *c = &s_cards[2][s_cardN[2]++];
        memset(c, 0, sizeof(*c));
        c->kind = HK_RADIO;
        c->st = s_suggest[i];
        copy(c->name, s_suggest[i].name, sizeof(c->name));
        copy(c->sub, s_suggest[i].tags[0] ? s_suggest[i].tags : "Radio", sizeof(c->sub));
    }
}

void HubScreenOpen(void)
{
    RadioStart();
    AccountCountryAsk();
    xb_audio_music_hold(1);
    RadioQuery(RQ_TOP, NULL);   // (the suggestions: the most heard in the content's language)
    s_radioAsk = RQ_TOP;
    ShelfAsk(SH_FILMS, NULL);
    ShelfAsk(SH_SERIES, NULL);
    cards_build();
    if (s_focus != F_SERIES && s_focus != F_FIND) s_focus = F_RAIL;
}

static int leave_to(int what)
{
    if (!RadioPlaying() && what == HUB_BACK) xb_audio_music_hold(0);
    return what;
}

// ---- full screen ----
static void watch_film(const Film *f)
{
    s_wf = *f;
    s_wf.series = 0;
    s_watch = 1;
    s_osdAt = s_savedAt = GetTickCount();
    s_seekTo = -1;
    if (FilmIsFile(f)) FilmPlayFile(f->id, f->posMs > 15000 ? f->posMs - 5000 : 0);
    else FilmPlay(f, f->posMs > 15000 ? f->posMs - 5000 : 0);   // (where it was left, a little before)
}

// An episode of the series open (`ep` its place in the whole list), from where it was left.
static void watch_episode(int ep)
{
    int n, k, inSeason = 0;
    const Episode *e = SeriesEpisodes(&n);
    long long dur, pos;
    if (!e || ep < 0 || ep >= n) return;
    for (k = 0; k < ep; k++) if (e[k].season == e[ep].season) inSeason++;
    pos = EpisodeSeen(s_ser.id, ep, &dur);
    if (dur > 0 && pos > dur * 9 / 10) pos = 0;   // (seen: from the start again)
    s_wf = s_ser;
    s_wf.series = 1;
    s_wf.episode = ep;
    if (s_seasonN > 1) _snprintf(s_wf.sub, sizeof(s_wf.sub) - 1, "T%d \xC2\xB7 E%d", e[ep].season + 1, inSeason + 1);
    else _snprintf(s_wf.sub, sizeof(s_wf.sub) - 1, "E%d", inSeason + 1);
    s_wf.sub[sizeof(s_wf.sub) - 1] = 0;
    s_watch = 1;
    s_osdAt = s_savedAt = GetTickCount();
    s_seekTo = -1;
    EpisodePlay(&s_ser, ep, pos > 15000 ? pos - 5000 : 0);
}

static void watch_save(void)
{
    const long long pos = TvState() == TV_PLAYING ? TvPositionMs() : -1;
    if (pos > 0)
    {
        FilmProgress(&s_wf, pos, TvDurationMs());
        if (s_wf.series) EpisodeProgress(s_wf.id, s_wf.episode, pos, TvDurationMs());
    }
    s_savedAt = GetTickCount();
}

static void watch_input(WORD b)
{
    s_osdAt = GetTickCount();
    if (b & XINPUT_GAMEPAD_B)
    {
        watch_save();
        TvStop();
        s_watch = 0;
        cards_build();
        return;
    }
    if (b & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_START)) TvPause(!TvPaused());
    if (b & XINPUT_GAMEPAD_Y)
    {
        // the picture's size: fitted, filling the screen, stretched, zoomed
        g_settings.videoFit = (g_settings.videoFit + 1) % 4;
        SettingsSave(&g_settings);
        s_fitAt = GetTickCount();
    }
    if (b & (XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_DPAD_RIGHT))
    {
        // -10 s / +30 s, gathered while they are pressed (opened there once they stop)
        const long long dur = TvDurationMs();
        long long to = s_seekTo >= 0 ? s_seekTo : TvPositionMs();
        to += (b & XINPUT_GAMEPAD_DPAD_RIGHT) ? 30000 : -10000;
        if (to < 0) to = 0;
        if (dur > 0 && to > dur - 5000) to = dur - 5000;
        s_seekTo = to;
        s_seekAt = GetTickCount();
    }
}

// The clock: a time going to opened once the presses stop, where it is saved every half minute, its end (a series:
// the next episode).
static void watch_tick(void)
{
    const DWORD now = GetTickCount();
    if (s_seekTo >= 0 && now - s_seekAt > 800)
    {
        if (TvPaused()) TvPause(0);
        FilmSeek(s_seekTo);
        s_seekTo = -1;
    }
    if (TvState() == TV_PLAYING && !TvPaused() && now - s_savedAt > 30000) watch_save();
    if (TvState() == TV_FAILED && !strcmp(TvWhy(), "Fin"))
    {
        const long long dur = TvDurationMs();
        int n = 0;
        if (s_wf.series)
        {
            EpisodeProgress(s_wf.id, s_wf.episode, dur, dur);
            SeriesEpisodes(&n);
            if (s_wf.episode + 1 < n && !strcmp(s_ser.id, s_wf.id)) { watch_episode(s_wf.episode + 1); return; }
        }
        FilmProgress(&s_wf, dur, dur);   // (a film over: out of "Seguir viendo")
        TvStop();
        s_watch = 0;
        cards_build();
    }
}

int HubScreenFull(void) { return s_watch; }

// ---- a series' page ----
static void season_build(void)
{
    int n, k;
    const Episode *e = SeriesEpisodes(&n);
    s_seasonEpN = 0;
    for (k = 0; e && k < n && s_seasonEpN < SERIES_EPISODES; k++) if (e[k].season == s_season) s_seasonEps[s_seasonEpN++] = k;
    if (s_ep >= s_seasonEpN) s_ep = s_seasonEpN ? s_seasonEpN - 1 : 0;
}

static void series_open(const Film *f, int back, int autoEp)
{
    s_ser = *f;
    s_ser.series = 1;
    s_serBack = back;
    s_focus = F_SERIES;
    s_season = s_ep = s_epTop = s_seasonTop = 0;
    s_seasonN = s_seasonEpN = 0;
    s_autoEp = autoEp;
    SeriesOpen(f);
}

// Once its episodes are read: its seasons, the episode to go on with (the one after the last seen) chosen.
static void series_tick(void)
{
    int n, k, next = 0;
    const Episode *e;
    if (s_seasonN || SeriesState() != FILMS_DONE) return;
    s_seasonN = SeriesSeasons(s_seasons, SERIES_SEASONS);
    e = SeriesEpisodes(&n);
    for (k = 0; k < n; k++)
    {
        long long dur, pos = EpisodeSeen(s_ser.id, k, &dur);
        if (pos > 0) next = dur > 0 && pos > dur * 9 / 10 && k + 1 < n ? k + 1 : k;
    }
    if (s_autoEp >= 0 && s_autoEp < n) next = s_autoEp;
    if (e && n)
    {
        s_season = e[next].season;
        season_build();
        for (k = 0; k < s_seasonEpN; k++) if (s_seasonEps[k] == next) s_ep = k;
    }
    if (s_season >= s_seasonTop + 7) s_seasonTop = s_season - 6;
    if (s_ep >= s_epTop + 6) s_epTop = s_ep - 5;
    if (s_autoEp >= 0 && s_autoEp < n) watch_episode(s_autoEp);
    s_autoEp = -1;
}

static void series_input(WORD b)
{
    if (b & XINPUT_GAMEPAD_B) { s_focus = s_serBack; return; }
    if (!s_seasonN) return;
    if (b & (XINPUT_GAMEPAD_RIGHT_SHOULDER | XINPUT_GAMEPAD_DPAD_RIGHT)) { if (s_season + 1 < s_seasonN) { s_season++; s_ep = s_epTop = 0; season_build(); } }
    if (b & (XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_DPAD_LEFT)) { if (s_season > 0) { s_season--; s_ep = s_epTop = 0; season_build(); } }
    if ((b & XINPUT_GAMEPAD_DPAD_DOWN) && s_ep + 1 < s_seasonEpN) s_ep++;
    if ((b & XINPUT_GAMEPAD_DPAD_UP) && s_ep > 0) s_ep--;
    if (s_ep < s_epTop) s_epTop = s_ep;
    if (s_ep >= s_epTop + 6) s_epTop = s_ep - 5;
    if (s_season < s_seasonTop) s_seasonTop = s_season;
    if (s_season >= s_seasonTop + 7) s_seasonTop = s_season - 6;
    if ((b & XINPUT_GAMEPAD_A) && s_ep < s_seasonEpN) watch_episode(s_seasonEps[s_ep]);
}

// ---- the grids (films, series) ----
static int grid_shelf(void) { return s_rail == HR_SERIES ? SH_SERIES : s_rail == HR_FILES ? SH_MINE : SH_FILMS; }
static int grid_index(int sh) { return sh == SH_SERIES ? 1 : sh == SH_MINE ? 2 : 0; }

static void grid_sync(int sh)
{
    int n;
    if (sh == SH_MINE) mine_load();
    n = sh == SH_MINE ? s_mineN : ShelfCount(sh, NULL);
    if (sh == s_gridFor && n == s_gridN) return;
    if (!s_grid) s_grid = (Film *)malloc(SHELF_MAX * sizeof(Film));
    if (!s_grid) s_gridN = 0;
    else if (sh == SH_MINE)
    {
        int i;
        for (i = 0; i < n; i++) mine_film(i, &s_grid[i]);
        s_gridN = n;
    }
    else s_gridN = ShelfGet(sh, 0, s_grid, SHELF_MAX);
    s_gridFor = sh;
}

static void open_film(const Film *f, int back)
{
    if (f->series) { series_open(f, back, -1); return; }
    {
        // where it was left, when it was started before
        Film g = *f, st[30];
        const int n = FilmsStarted(st, 30);
        int i;
        for (i = 0; i < n; i++) if (!strcmp(st[i].id, g.id)) g.posMs = st[i].posMs;
        watch_film(&g);
        (void)back;
    }
}

static void grid_input(WORD b)
{
    const int sh = grid_shelf(), g = grid_index(sh);
    int *sel = &s_gsel[g], *top = &s_gtop[g];
    grid_sync(sh);
    if (b & XINPUT_GAMEPAD_B) { s_focus = F_RAIL; return; }
    if (sh == SH_SERIES && (b & (XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_RIGHT_SHOULDER)))
    {
        // the series' category: the next or the one before
        const int c = SeriesCategoryNow() + ((b & XINPUT_GAMEPAD_RIGHT_SHOULDER) ? 1 : SC_COUNT - 1);
        SeriesCategory(c % SC_COUNT);
        *sel = *top = 0;
        s_gridFor = -1;
        return;
    }
    if (b & XINPUT_GAMEPAD_DPAD_LEFT) { if (*sel % GRID_COLS) (*sel)--; else s_focus = F_RAIL; }
    if ((b & XINPUT_GAMEPAD_DPAD_RIGHT) && *sel % GRID_COLS < GRID_COLS - 1 && *sel + 1 < s_gridN) (*sel)++;
    if ((b & XINPUT_GAMEPAD_DPAD_DOWN) && *sel + GRID_COLS < s_gridN) *sel += GRID_COLS;
    else if ((b & XINPUT_GAMEPAD_DPAD_DOWN) && *sel / GRID_COLS < (s_gridN - 1) / GRID_COLS) *sel = s_gridN - 1;
    if ((b & XINPUT_GAMEPAD_DPAD_UP) && *sel >= GRID_COLS) *sel -= GRID_COLS;
    if (*sel / GRID_COLS < *top) *top = *sel / GRID_COLS;
    if (*sel / GRID_COLS >= *top + GRID_ROWS_SEEN) *top = *sel / GRID_COLS - GRID_ROWS_SEEN + 1;
    if (*sel + GRID_COLS * 3 >= s_gridN && sh != SH_MINE) ShelfMore(sh);   // (near the end: the next page)
    if ((b & XINPUT_GAMEPAD_A) && *sel < s_gridN) open_film(&s_grid[*sel], F_GRID);
}

// ---- the search ----
static void find_keyboard(void)
{
    memset(&s_kbOv, 0, sizeof(s_kbOv));
    MultiByteToWideChar(CP_UTF8, 0, s_query, -1, s_kbW, 128);
    if (XShowKeyboardUI(0, VKBD_DEFAULT, s_kbW, L"Buscar en todo", L"Pel\x00ED" L"culas, series, canales y emisoras", s_kbW, 64, &s_kbOv) == ERROR_IO_PENDING) s_kb = 1;
}

static void find_start(void)
{
    ShelfAsk(SH_FIND_FILMS, s_query);
    ShelfAsk(SH_FIND_SERIES, s_query);
    RadioQuery(RQ_NAME, s_query);
    s_radioAsk = RQ_NAME;
    s_findRadioN = s_findTvN = 0;
    s_findTvAt = 0;
    s_fRow = s_fCol = 0;
    memset(s_fOff, 0, sizeof(s_fOff));
    s_focus = F_FIND;
    s_rail = HR_SEARCH;
}

static int group_n(int g)
{
    return g == G_FILMS ? s_findFilmN[0] : g == G_SERIES ? s_findFilmN[1] : g == G_TV ? s_findTvN : g == G_MINE ? s_findMineN : s_findRadioN;
}

// The user's videos whose name has the words searched (case not minded).
static void find_mine(void)
{
    int i, n;
    mine_load();
    n = s_mineN;
    s_findMineN = 0;
    for (i = 0; i < n && s_findMineN < FIND_MAX; i++)
    {
        Film f;
        const char *t, *q = s_query;
        mine_film(i, &f);
        for (t = f.title; *t; t++) if (!_strnicmp(t, q, strlen(q))) break;
        if (*t) s_findMine[s_findMineN++] = f;
    }
}

// The keyboard's answer; the results as they come.
static void find_tick(void)
{
    if (s_kb && XHasOverlappedIoCompleted(&s_kbOv))
    {
        s_kb = 0;
        if (XGetOverlappedExtendedError(&s_kbOv) == ERROR_SUCCESS && s_kbW[0])
        {
            WideCharToMultiByte(CP_UTF8, 0, s_kbW, -1, s_query, sizeof(s_query), NULL, NULL);
            find_start();
        }
    }
    if (!s_query[0]) return;
    radio_take();
    s_findFilmN[0] = ShelfGet(SH_FIND_FILMS, 0, s_findFilm[0], FIND_MAX);
    s_findFilmN[1] = ShelfGet(SH_FIND_SERIES, 0, s_findFilm[1], FIND_MAX);
    find_mine();
    if (!s_findTvAt || (s_findTvLoading && GetTickCount() - s_findTvAt > 700))
    {
        s_findTvN = TvSearch(s_query, s_findTv, FIND_MAX, &s_findTvLoading);
        s_findTvAt = GetTickCount();
    }
}

static void find_input(WORD b, int *ret)
{
    int rows[G_COUNT], rn = 0, g, k;
    for (g = 0; g < G_COUNT; g++) if (group_n(g)) rows[rn++] = g;
    if (b & XINPUT_GAMEPAD_B) { s_focus = F_RAIL; return; }
    if (!rn) { if (b & XINPUT_GAMEPAD_DPAD_LEFT) s_focus = F_RAIL; return; }
    if (s_fRow >= rn) s_fRow = rn - 1;
    g = rows[s_fRow];
    if (b & XINPUT_GAMEPAD_DPAD_LEFT) { if (s_fCol > 0) s_fCol--; else s_focus = F_RAIL; }
    if ((b & XINPUT_GAMEPAD_DPAD_RIGHT) && s_fCol + 1 < group_n(g)) s_fCol++;
    if ((b & XINPUT_GAMEPAD_DPAD_DOWN) && s_fRow + 1 < rn) { s_fRow++; s_fCol = s_fCol < group_n(rows[s_fRow]) ? s_fCol : group_n(rows[s_fRow]) - 1; }
    if ((b & XINPUT_GAMEPAD_DPAD_UP) && s_fRow > 0) { s_fRow--; s_fCol = s_fCol < group_n(rows[s_fRow]) ? s_fCol : group_n(rows[s_fRow]) - 1; }
    g = rows[s_fRow];
    if (s_fCol < s_fOff[g]) s_fOff[g] = s_fCol;
    if (s_fCol >= s_fOff[g] + 4) s_fOff[g] = s_fCol - 3;
    if (!(b & XINPUT_GAMEPAD_A)) return;
    k = s_fCol;
    if (g == G_FILMS || g == G_SERIES) open_film(&s_findFilm[g][k], F_FIND);
    else if (g == G_MINE) open_film(&s_findMine[k], F_FIND);
    else if (g == G_TV) { TvScreenPlayNow(s_findTv[k].name, s_findTv[k].url, s_findTv[k].group); *ret = HUB_TV; }
    else
    {
        char t[160];
        RadioPlay(&s_findRadio[k]);
        _snprintf(t, sizeof(t) - 1, L("Sonando:  %s"), s_findRadio[k].name);
        t[sizeof(t) - 1] = 0;
        Toast(t);
    }
}

// ---- the buttons ----
static int s_watchExit;   // a video from the file manager: leaving it leaves Ver y escuchar

void HubWatchFile(const char *path)
{
    Film f, st[30];
    const char *name = strrchr(path, '\\');
    char *dot;
    int n, i;
    memset(&f, 0, sizeof(f));
    strncpy(f.id, path, sizeof(f.id) - 1);
    strncpy(f.title, name ? name + 1 : path, sizeof(f.title) - 1);
    if ((dot = strrchr(f.title, '.')) != NULL) *dot = 0;
    f.episode = -1;
    n = FilmsStarted(st, 30);
    for (i = 0; i < n; i++) if (!strcmp(st[i].id, f.id)) f.posMs = st[i].posMs;   // (where it was left)
    xb_audio_music_hold(1);
    s_watchExit = 1;
    watch_film(&f);
}

int HubScreenInput(WORD b)
{
    int ret = HUB_STAY;
    if (s_watch)
    {
        watch_input(b);
        if (!s_watch && s_watchExit) { s_watchExit = 0; return leave_to(HUB_BACK); }
        return HUB_STAY;
    }
    if (s_watchExit) { s_watchExit = 0; return leave_to(HUB_BACK); }   // (it ended by itself)
    if (s_kb) return HUB_STAY;
    cards_build();
    if (s_tvWarn)
    {
        // TV's warning: A in anyway, Y to Pluto TV, X in and never again, B back
        if (b & XINPUT_GAMEPAD_B) { s_tvWarn = 0; return HUB_STAY; }
        if (b & XINPUT_GAMEPAD_Y) { s_tvWarn = 0; s_rail = HR_PLUTO; TvScreenOpenMode(1); return HUB_TV; }
        if (b & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_X))
        {
            if (b & XINPUT_GAMEPAD_X) { g_settings.tvNoWarn = 1; SettingsSave(&g_settings); }
            s_tvWarn = 0;
            TvScreenOpenMode(0);
            return HUB_TV;
        }
        return HUB_STAY;
    }
    if ((b & XINPUT_GAMEPAD_Y) && s_focus != F_SERIES) { find_keyboard(); return HUB_STAY; }
    if (s_focus == F_SERIES) { series_input(b); return HUB_STAY; }
    if (s_focus == F_GRID) { grid_input(b); return HUB_STAY; }
    if (s_focus == F_FIND) { find_input(b, &ret); return ret; }
    if (s_focus == F_RAIL)
    {
        if (b & XINPUT_GAMEPAD_B) return leave_to(HUB_BACK);
        if ((b & XINPUT_GAMEPAD_DPAD_DOWN) && rail_pos(s_rail) < RAIL_N) s_rail = rail_at(rail_pos(s_rail) + 1);
        if ((b & XINPUT_GAMEPAD_DPAD_UP) && rail_pos(s_rail) > -1) s_rail = rail_at(rail_pos(s_rail) - 1);
        if (b & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_DPAD_RIGHT))
        {
            const int a = (b & XINPUT_GAMEPAD_A) != 0;
            if (s_rail == HR_SEARCH)
            {
                if (a || !s_query[0]) find_keyboard();
                else s_focus = F_FIND;
            }
            if (s_rail == HR_PLUTO && a) { TvScreenOpenMode(1); return HUB_TV; }
            if (s_rail == HR_TV && a)
            {
                if (!g_settings.tvNoWarn) { s_tvWarn = 1; return HUB_STAY; }
                TvScreenOpenMode(0);
                return HUB_TV;
            }
            if (s_rail == HR_RADIO && a) { RadioScreenOpen(); return HUB_RADIO; }
            if (s_rail == HR_FILES && a) return HUB_FILES;   // (the file manager; B there comes back here)
            if (s_rail == HR_MOVIES || s_rail == HR_SERIES || s_rail == HR_FILES)
            {
                s_gridFor = -1;
                grid_sync(grid_shelf());
                if (s_gridN) s_focus = F_GRID;
            }
            if (s_rail == HR_FORYOU && (s_cardN[0] || s_cardN[1] || s_cardN[2]))
            {
                s_focus = F_CARDS;
                for (s_row = 0; s_row < HUB_ROWS - 1 && !s_cardN[s_row]; s_row++) {}
                s_col = 0;
            }
            if (s_rail == HR_LANG && a)
            {
                // the content's language: the next one (TV's lists, the radio's, the films' and series' follow it)
                g_settings.contentLang = (ContentLang() + 1) % LANG_COUNT;
                SettingsSave(&g_settings);
                RadioQuery(RQ_TOP, NULL);
                s_radioAsk = RQ_TOP;
                s_gsel[0] = s_gsel[1] = s_gtop[0] = s_gtop[1] = 0;
            }
        }
        return HUB_STAY;
    }
    // "Para ti"'s cards
    if (b & XINPUT_GAMEPAD_B) { s_focus = F_RAIL; return HUB_STAY; }
    if (b & XINPUT_GAMEPAD_DPAD_LEFT) { if (s_col > 0) s_col--; else s_focus = F_RAIL; }
    if ((b & XINPUT_GAMEPAD_DPAD_RIGHT) && s_col + 1 < s_cardN[s_row]) s_col++;
    if (b & XINPUT_GAMEPAD_DPAD_DOWN) { int r = s_row + 1; while (r < HUB_ROWS && !s_cardN[r]) r++; if (r < HUB_ROWS) s_row = r; }
    if (b & XINPUT_GAMEPAD_DPAD_UP) { int r = s_row - 1; while (r >= 0 && !s_cardN[r]) r--; if (r >= 0) s_row = r; }
    if (s_col >= s_cardN[s_row]) s_col = s_cardN[s_row] ? s_cardN[s_row] - 1 : 0;
    if ((b & XINPUT_GAMEPAD_A) && s_cardN[s_row])
    {
        HubCard *c = &s_cards[s_row][s_col];
        if (c->kind == HK_TV) { TvScreenPlayNow(c->name, c->url, c->group); return HUB_TV; }
        if (c->kind == HK_FILM || c->kind == HK_FILE) { watch_film(&c->film); return HUB_STAY; }
        if (c->kind == HK_SERIES) { series_open(&c->film, F_CARDS, c->film.episode); return HUB_STAY; }
        RadioPlay(&c->st);
        {
            char t[160];
            _snprintf(t, sizeof(t) - 1, L("Sonando:  %s"), c->name);
            t[sizeof(t) - 1] = 0;
            Toast(t);
        }
    }
    return HUB_STAY;
}

// ---- drawing ----
static const D3DCOLOR s_cols[8] = { D3DCOLOR_ARGB(255, 60, 130, 230), D3DCOLOR_ARGB(255, 40, 170, 90), D3DCOLOR_ARGB(255, 200, 160, 70),
                                    D3DCOLOR_ARGB(255, 220, 80, 190), D3DCOLOR_ARGB(255, 250, 120, 60), D3DCOLOR_ARGB(255, 70, 170, 170),
                                    D3DCOLOR_ARGB(255, 230, 90, 70), D3DCOLOR_ARGB(255, 120, 90, 220) };

// A name's colour (the same each time) and its initials.
static D3DCOLOR name_col(const char *name, char *ini)
{
    unsigned hsh = 2166136261u;
    const char *p;
    int n = 0, word = 1;
    for (p = name; *p; p++) hsh = (hsh ^ (unsigned char)*p) * 16777619u;
    for (p = name; *p && n < 2; p++)
    {
        const unsigned char ch = (unsigned char)*p;
        if (ch == ' ' || ch == '-' || ch == '.') { word = 1; continue; }
        if (word && ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9'))) ini[n++] = (char)(ch >= 'a' && ch <= 'z' ? ch - 32 : ch);
        word = 0;
    }
    if (!n) ini[n++] = '#';
    ini[n] = 0;
    return s_cols[hsh % 8];
}

static D3DCOLOR darker(D3DCOLOR col)
{
    return D3DCOLOR_ARGB(255, ((col >> 16) & 255) * 6 / 10, ((col >> 8) & 255) * 6 / 10, (col & 255) * 6 / 10);
}

static void kind_of(int kind, D3DCOLOR *kc, const char **tag)
{
    *kc = s_railCols[kind == HK_TV ? HR_TV : kind == HK_FILM ? HR_MOVIES : kind == HK_SERIES ? HR_SERIES : kind == HK_FILE ? HR_FILES : HR_RADIO];
    *tag = kind == HK_TV ? L("TV") : kind == HK_FILM ? L("PEL\xC3\x8D" "CULA") : kind == HK_SERIES ? L("SERIE") : kind == HK_FILE ? L("V\xC3\x8D" "DEO") : L("RADIO");
}

// A card: a square of the name's colour with its initials, the kind's tag, the name and a line.
static void card_draw(const HubCard *c, float x, float y, float w, float h, int sel)
{
    D3DCOLOR kc, col;
    const char *tag;
    char ini[4], fit[120];
    kind_of(c->kind, &kc, &tag);
    col = name_col(c->name, ini);
    if (sel) UiShadow(x - 4, y - 4, w + 8, h + 8, 14, 18, AccentColor(150));
    UiRoundRect(x, y, w, h - 44, 10, col, darker(col));
    UiText(UI_BOLD, 30, x + w * 0.5f, y + (h - 44) * 0.5f, COL_TEXT, ini, UI_CENTER);
    UiRoundRect(x, y + h - 44, w, 44, 0, D3DCOLOR_ARGB(235, 22, 24, 34), D3DCOLOR_ARGB(235, 22, 24, 34));
    {
        const float tw = UiTextWidth(UI_BOLD, 10, tag) + 14;
        UiRoundRect(x + 8, y + 8, tw, 16, 8, kc, kc);
        UiText(UI_BOLD, 10, x + 8 + tw * 0.5f, y + 16, COL_TEXT, tag, UI_CENTER);
    }
    UiTextFit(UI_BOLD, 13, w - 20, c->name, fit, sizeof(fit));
    UiText(UI_BOLD, 13, x + 10, y + h - 28, COL_TEXT, fit, UI_LEFT);
    UiTextFit(UI_REGULAR, 11, w - 20, c->sub, fit, sizeof(fit));
    UiText(UI_REGULAR, 11, x + 10, y + h - 11, COL_DIM, fit, UI_LEFT);
    if ((c->kind == HK_FILM || c->kind == HK_SERIES || c->kind == HK_FILE) && c->film.posMs > 0 && c->film.durMs > 0)
    {
        // how much of it was seen
        const float f = (float)c->film.posMs / (float)c->film.durMs;
        UiRect(x, y + h - 47, w, 3, D3DCOLOR_ARGB(90, 0, 0, 0));
        UiRect(x, y + h - 47, w * (f > 1 ? 1 : f), 3, D3DCOLOR_ARGB(255, 250, 200, 60));
    }
    if (sel) UiRoundRing(x - 3, y - 3, w + 6, h + 6, 12, 3, COL_TEXT);
}

// A search's result: a small square of its kind's colour with its initials, the name with the words searched lit.
static void result_draw(int kind, const char *name, const char *sub, float x, float y, float w, int sel)
{
    D3DCOLOR kc;
    const char *tag;
    char ini[4], fit[120];
    kind_of(kind, &kc, &tag);
    name_col(name, ini);
    if (sel) DrawSelectRow(x, y, w, 58);
    else UiRoundRect(x, y, w, 58, 12, D3DCOLOR_ARGB(200, 26, 28, 40), D3DCOLOR_ARGB(200, 26, 28, 40));
    UiRoundRect(x + 10, y + 8, 42, 42, 10, kc, darker(kc));
    UiText(UI_BOLD, 14, x + 31, y + 29, COL_TEXT, ini, UI_CENTER);
    UiTextFit(UI_BOLD, 14, w - 76, name, fit, sizeof(fit));
    {
        // the part searched for lit (a soft band behind it, as TV's search)
        const char *q = s_query, *hit = NULL, *p;
        const int qn = (int)strlen(q);
        for (p = fit; *p && !hit; p++) if (!_strnicmp(p, q, qn)) hit = p;
        if (hit && qn)
        {
            char a[120], m[120];
            const int an = (int)(hit - fit);
            memcpy(a, fit, an); a[an] = 0;
            memcpy(m, hit, qn); m[qn] = 0;
            {
                const float ax = UiTextWidth(UI_BOLD, 14, a), mw = UiTextWidth(UI_BOLD, 14, m);
                UiRoundRect(x + 60 + ax, y + 12, mw + 4, 18, 4, D3DCOLOR_ARGB(150, 200, 150, 30), D3DCOLOR_ARGB(150, 200, 150, 30));
            }
        }
    }
    UiText(UI_BOLD, 14, x + 62, y + 21, sel ? COL_TEXT : COL_DIM, fit, UI_LEFT);
    UiTextFit(UI_REGULAR, 11, w - 76, sub, fit, sizeof(fit));
    UiText(UI_REGULAR, 11, x + 62, y + 40, COL_DIM, fit, UI_LEFT);
}

// A time as h:mm:ss (m:ss under an hour).
static void time_str(long long ms, char *out, int size)
{
    const int s = (int)(ms > 0 ? ms / 1000 : 0);
    if (s >= 3600) _snprintf(out, size - 1, "%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60);
    else _snprintf(out, size - 1, "%d:%02d", s / 60, s % 60);
    out[size - 1] = 0;
}

// Full screen: the picture, what it is doing, the bar (when paused or a few seconds after a button).
static void watch_draw(void)
{
    const DWORD age = GetTickCount() - s_osdAt;
    const int st = TvState();
    int tw = 0, th = 0;
    char text[200], a[24], b[24];
    UiRect(0, 0, UI_WIDTH, UI_HEIGHT, D3DCOLOR_ARGB(255, 0, 0, 0));
    if (TvPictureSize(LLDevice(), &tw, &th) && tw && th && st == TV_PLAYING)
    {
        // the picture's size (Y): fitted (bars), filling the screen (its edges cut), stretched, zoomed (between the two)
        const float fit = (float)UI_WIDTH / tw < (float)UI_HEIGHT / th ? (float)UI_WIDTH / tw : (float)UI_HEIGHT / th;
        const float fill = (float)UI_WIDTH / tw > (float)UI_HEIGHT / th ? (float)UI_WIDTH / tw : (float)UI_HEIGHT / th;
        float vw, vh;
        switch (g_settings.videoFit)
        {
        case 1: vw = tw * fill; vh = th * fill; break;
        case 2: vw = UI_WIDTH; vh = UI_HEIGHT; break;
        case 3: vw = tw * (fit + fill) * 0.5f; vh = th * (fit + fill) * 0.5f; break;
        default: vw = tw * fit; vh = th * fit; break;
        }
        TvDrawPicture((UI_WIDTH - vw) * 0.5f, (UI_HEIGHT - vh) * 0.5f, vw, vh);
    }
    if (GetTickCount() - s_fitAt < 1800)
    {
        // the size chosen, a moment
        const char *name = L(s_fitNames[g_settings.videoFit & 3]);
        const float w = UiTextWidth(UI_BOLD, 18, name) + 48;
        UiRoundRect((UI_WIDTH - w) * 0.5f, 70, w, 44, 22, D3DCOLOR_ARGB(200, 0, 0, 0), D3DCOLOR_ARGB(200, 0, 0, 0));
        UiText(UI_BOLD, 18, UI_WIDTH * 0.5f, 92, COL_TEXT, name, UI_CENTER);
    }
    if (FilmWhy()[0] || (st == TV_FAILED && strcmp(TvWhy(), "Fin")))
    {
        UiTextFit(UI_REGULAR, 16, UI_WIDTH - 200, L(FilmWhy()[0] ? FilmWhy() : TvWhy()), text, sizeof(text));
        UiText(UI_REGULAR, 16, UI_WIDTH * 0.5f, UI_HEIGHT * 0.5f, D3DCOLOR_ARGB(255, 240, 120, 110), text, UI_CENTER);
    }
    else if (FilmResolving() || st == TV_OPENING || st == TV_OFF || s_seekTo >= 0)
        UiText(UI_REGULAR, 16, UI_WIDTH * 0.5f, UI_HEIGHT * 0.5f, COL_DIM, s_seekTo >= 0 ? L("Buscando" UI_CH_ELLIPSIS) : L("Abriendo" UI_CH_ELLIPSIS), UI_CENTER);
    if (TvPaused() || age < 4000 || st != TV_PLAYING || s_seekTo >= 0)
    {
        const long long dur = TvDurationMs(), pos = s_seekTo >= 0 ? s_seekTo : TvPositionMs();
        const float bx = 64, bw = UI_WIDTH - 128, by = UI_HEIGHT - 92;
        UiRoundRect(0, UI_HEIGHT - 190, UI_WIDTH, 190, 0, D3DCOLOR_ARGB(0, 0, 0, 0), D3DCOLOR_ARGB(220, 0, 0, 0));
        UiRoundRect(0, 0, UI_WIDTH, 110, 0, D3DCOLOR_ARGB(200, 0, 0, 0), D3DCOLOR_ARGB(0, 0, 0, 0));
        UiTextFit(UI_BOLD, 24, UI_WIDTH - 160, s_wf.title, text, sizeof(text));
        UiText(UI_BOLD, 24, 64, 50, COL_TEXT, text, UI_LEFT);
        if (s_wf.series)
        {
            int n;
            const Episode *e = SeriesEpisodes(&n);
            if (e && s_wf.episode >= 0 && s_wf.episode < n)
            {
                _snprintf(text, sizeof(text) - 1, "%s  \xC2\xB7  %s", s_wf.sub, e[s_wf.episode].name);
                text[sizeof(text) - 1] = 0;
                UiTextFit(UI_REGULAR, 14, UI_WIDTH - 160, text, text, sizeof(text));
                UiText(UI_REGULAR, 14, 64, 80, COL_DIM, text, UI_LEFT);
            }
        }
        else if (s_wf.year)
        {
            _snprintf(text, sizeof(text) - 1, "%d  \xC2\xB7  Internet Archive", s_wf.year);
            text[sizeof(text) - 1] = 0;
            UiText(UI_REGULAR, 13, 64, 78, COL_DIM, text, UI_LEFT);
        }
        if (TvPaused())
        {
            UiCircle(UI_WIDTH * 0.5f, UI_HEIGHT * 0.5f, 44, D3DCOLOR_ARGB(170, 0, 0, 0));
            UiRect(UI_WIDTH * 0.5f - 14, UI_HEIGHT * 0.5f - 18, 9, 36, COL_TEXT);
            UiRect(UI_WIDTH * 0.5f + 5, UI_HEIGHT * 0.5f - 18, 9, 36, COL_TEXT);
        }
        if (dur > 0)
        {
            const float f = pos > dur ? 1.0f : pos < 0 ? 0.0f : (float)pos / (float)dur;
            UiRoundRect(bx, by, bw, 6, 3, D3DCOLOR_ARGB(70, 255, 255, 255), D3DCOLOR_ARGB(70, 255, 255, 255));
            UiRoundRect(bx, by, bw * f, 6, 3, s_railCols[s_wf.series ? HR_SERIES : HR_MOVIES], s_railCols[s_wf.series ? HR_SERIES : HR_MOVIES]);
            UiCircle(bx + bw * f, by + 3, 9, COL_TEXT);
            time_str(pos, a, sizeof(a));
            time_str(dur, b, sizeof(b));
            UiText(UI_BOLD, 14, bx, by + 26, COL_TEXT, a, UI_LEFT);
            UiText(UI_REGULAR, 14, bx + bw, by + 26, COL_DIM, b, UI_RIGHT);
        }
        DrawFooter(TvPaused() ? "A:Seguir|DPAD:-10 s / +30 s|Y:Tama\xC3\xB1o|B:Salir" : "A:Pausa|DPAD:-10 s / +30 s|Y:Tama\xC3\xB1o|B:Salir", NULL);
    }
}

// The search field at the rail's top: the words searched (or what it is for), Y's sign.
static void search_field(float x, float y, float w, int lit)
{
    const D3DCOLOR c = lit ? D3DCOLOR_ARGB(255, 30, 32, 40) : COL_DIM;
    char fit[140];
    if (lit) UiRoundRect(x, y, w, 40, 20, D3DCOLOR_ARGB(255, 255, 255, 255), D3DCOLOR_ARGB(255, 255, 255, 255));
    else
    {
        UiRoundRect(x, y, w, 40, 20, D3DCOLOR_ARGB(40, 255, 255, 255), D3DCOLOR_ARGB(40, 255, 255, 255));
        UiRoundRing(x, y, w, 40, 20, 1, D3DCOLOR_ARGB(60, 255, 255, 255));
    }
    UiRoundRing(x + 14, y + 10, 15, 15, 7.5f, 2, c);
    UiLine(x + 27, y + 23, x + 32, y + 28, 2.5f, c);
    UiTextFit(UI_REGULAR, 14, w - 80, s_query[0] ? s_query : L("Buscar en todo"), fit, sizeof(fit));
    UiText(UI_REGULAR, 14, x + 42, y + 20, s_query[0] ? c : lit ? D3DCOLOR_ARGB(255, 110, 112, 120) : COL_DIM, fit, UI_LEFT);
    UiCircle(x + w - 22, y + 20, 11, D3DCOLOR_ARGB(255, 230, 180, 40));
    UiText(UI_BOLD, 12, x + w - 22, y + 20, COL_TEXT, "Y", UI_CENTER);
}

static void center_note(const char *big, const char *small)
{
    const float cx = 296 + 470, cy = 76 + 268;
    UiText(UI_BOLD, 20, cx, cy - 16, COL_TEXT, big, UI_CENTER);
    if (small) UiText(UI_REGULAR, 14, cx, cy + 16, COL_DIM, small, UI_CENTER);
}

// The series' categories along the grid's top (LB/RB): the one chosen lit, with how many the Internet Archive has.
static void series_chips(float cx, float ry, int total)
{
    static const char *const names[SC_COUNT] = { "Todo", "Anime", "Caricaturas", "Telenovelas", "Programas", "Documentales" };
    const int cur = SeriesCategoryNow();
    float x = cx;
    int k;
    for (k = 0; k < SC_COUNT; k++)
    {
        char text[64];
        float w;
        const int on = k == cur;
        if (on && total > 0) _snprintf(text, sizeof(text) - 1, "%s  %d", L(names[k]), total);
        else _snprintf(text, sizeof(text) - 1, "%s", L(names[k]));
        text[sizeof(text) - 1] = 0;
        w = UiTextWidth(on ? UI_BOLD : UI_REGULAR, 12, text) + 24;
        if (on) UiRoundRect(x, ry + 1, w, 26, 13, s_railCols[HR_SERIES], s_railCols[HR_SERIES]);
        else
        {
            UiRoundRect(x, ry + 1, w, 26, 13, D3DCOLOR_ARGB(40, 255, 255, 255), D3DCOLOR_ARGB(40, 255, 255, 255));
            UiRoundRing(x, ry + 1, w, 26, 13, 1, D3DCOLOR_ARGB(60, 255, 255, 255));
        }
        UiText(on ? UI_BOLD : UI_REGULAR, 12, x + w * 0.5f, ry + 14, on ? COL_TEXT : COL_DIM, text, UI_CENTER);
        x += w + 8;
    }
}

static void grid_draw(float cx, float ry, float cw, float ch, float gap)
{
    const int sh = grid_shelf(), g = grid_index(sh), st = sh == SH_MINE ? FILMS_DONE : ShelfState(sh);
    char text[96];
    int k, total = 0;
    grid_sync(sh);
    if (sh == SH_MINE) total = s_gridN;
    else ShelfCount(sh, &total);
    if (!s_gridN && sh == SH_MINE)
    {
        center_note(L("Aqu\xC3\xAD aparecer\xC3\xA1n los v\xC3\xAD" "deos que abras"), L("A abre el explorador de archivos (MP4, MKV, MOV o TS)"));
        return;
    }
    if (!s_gridN)
    {
        if (st == FILMS_FAILED) center_note(L("Internet Archive no responde"), NULL);
        else center_note(g ? L("Buscando series" UI_CH_ELLIPSIS) : L("Buscando pel\xC3\xAD" "culas" UI_CH_ELLIPSIS),
                         g ? L("Series cl\xC3\xA1sicas gratuitas, en tu idioma") : L("Cine cl\xC3\xA1sico gratuito, en tu idioma"));
        return;
    }
    if (sh == SH_SERIES) series_chips(cx, ry, total);
    else UiText(UI_BOLD, 15, cx, ry + 14, COL_TEXT, g == 2 ? L("Vistos recientemente") : L("Pel\xC3\xAD" "culas de Internet Archive"), UI_LEFT);
    for (k = 0; k < GRID_COLS * GRID_ROWS_SEEN; k++)
    {
        const int at = s_gtop[g] * GRID_COLS + k;
        HubCard c;
        if (at >= s_gridN) break;
        card_film(&c, &s_grid[at]);
        card_draw(&c, cx + (k % GRID_COLS) * (cw + gap), ry + 30 + (k / GRID_COLS) * (ch + 48), cw, ch, s_focus == F_GRID && at == s_gsel[g]);
    }
    _snprintf(text, sizeof(text) - 1, "%d / %d", (s_focus == F_GRID ? s_gsel[g] : 0) + 1, total > s_gridN ? total : s_gridN);
    text[sizeof(text) - 1] = 0;
    UiText(UI_REGULAR, 12, cx + GRID_COLS * (cw + gap) - gap, ry + 14, COL_DIM, text, UI_RIGHT);
}

static void find_draw(float cx, float ry)
{
    static const char *const names[G_COUNT] = { "Pel\xC3\xAD" "culas", "Series", "TV en vivo", "Radio", "Mis archivos" };
    static const int kinds[G_COUNT] = { HK_FILM, HK_SERIES, HK_TV, HK_RADIO, HK_FILE };
    char text[200];
    int g, rn = 0, k;
    float y = ry + 36;
    const int busy = ShelfState(SH_FIND_FILMS) == FILMS_LOADING || ShelfState(SH_FIND_SERIES) == FILMS_LOADING || s_radioAsk == RQ_NAME || s_findTvLoading;
    _snprintf(text, sizeof(text) - 1, L("Resultados para \"%s\""), s_query);
    text[sizeof(text) - 1] = 0;
    UiText(UI_BOLD, 15, cx, ry + 14, COL_TEXT, text, UI_LEFT);
    if (busy) UiText(UI_REGULAR, 12, cx + 928, ry + 14, COL_DIM, L("Buscando" UI_CH_ELLIPSIS), UI_RIGHT);
    for (g = 0; g < G_COUNT; g++)
    {
        const int n = group_n(g), selRow = s_focus == F_FIND && s_fRow == rn;
        if (!n) continue;
        UiText(UI_BOLD, 14, cx, y + 8, COL_TEXT, L(names[g]), UI_LEFT);
        _snprintf(text, sizeof(text) - 1, "%d", n);
        text[sizeof(text) - 1] = 0;
        UiText(UI_REGULAR, 12, cx + UiTextWidth(UI_BOLD, 14, L(names[g])) + 10, y + 8, COL_DIM, text, UI_LEFT);
        for (k = 0; k < 4 && s_fOff[g] + k < n; k++)
        {
            const int i = s_fOff[g] + k;
            const char *name, *sub;
            char subBuf[80];
            if (g <= G_SERIES)
            {
                name = s_findFilm[g][i].title;
                if (s_findFilm[g][i].year) { _snprintf(subBuf, sizeof(subBuf) - 1, "%d  \xC2\xB7  Internet Archive", s_findFilm[g][i].year); subBuf[sizeof(subBuf) - 1] = 0; sub = subBuf; }
                else sub = "Internet Archive";
            }
            else if (g == G_TV) { name = s_findTv[i].name; sub = s_findTv[i].group; }
            else if (g == G_MINE) { name = s_findMine[i].title; sub = s_findMine[i].id; }
            else { name = s_findRadio[i].name; sub = s_findRadio[i].tags[0] ? s_findRadio[i].tags : "Radio"; }
            result_draw(kinds[g], name, sub, cx + k * 232, y + 22, 220, selRow && s_fCol == i);
        }
        if (s_fOff[g] + 4 < n) UiText(UI_BOLD, 18, cx + 4 * 232 - 2, y + 51, COL_DIM, ">", UI_LEFT);
        y += 96;
        rn++;
    }
    if (!rn && !busy) center_note(L("No se encontr\xC3\xB3 nada"), L("Prueba con otras palabras (Y)"));
}

static void series_draw(float cx, float ry)
{
    char text[400], fit[400], ini[4];
    const int st = SeriesState();
    int n = 0, k;
    const Episode *e;
    D3DCOLOR col = name_col(s_ser.title, ini);
    series_tick();
    e = SeriesEpisodes(&n);
    UiRoundRect(cx, ry + 8, 220, 130, 10, col, darker(col));
    UiText(UI_BOLD, 34, cx + 110, ry + 73, COL_TEXT, ini, UI_CENTER);
    UiTextFit(UI_BOLD, 24, 700, s_ser.title, fit, sizeof(fit));
    UiText(UI_BOLD, 24, cx + 236, ry + 30, COL_TEXT, fit, UI_LEFT);
    if (st == FILMS_LOADING) { UiText(UI_REGULAR, 14, cx + 236, ry + 60, COL_DIM, L("Leyendo los episodios" UI_CH_ELLIPSIS), UI_LEFT); return; }
    if (st == FILMS_FAILED || !n) { UiText(UI_REGULAR, 14, cx + 236, ry + 60, D3DCOLOR_ARGB(255, 240, 120, 110), L("Esta serie no tiene episodios que LAIKA Launch pueda leer"), UI_LEFT); return; }
    {
        char yr[16];
        yr[0] = 0;
        if (s_ser.year) _snprintf(yr, sizeof(yr) - 1, "%d  \xC2\xB7  ", s_ser.year);
        _snprintf(text, sizeof(text) - 1, L("%s%d temporadas  \xC2\xB7  %d episodios  \xC2\xB7  Internet Archive"), yr, s_seasonN, n);
        if (s_seasonN <= 1) _snprintf(text, sizeof(text) - 1, L("%s%d episodios  \xC2\xB7  Internet Archive"), yr, n);
        text[sizeof(text) - 1] = 0;
        UiText(UI_REGULAR, 13, cx + 236, ry + 58, COL_DIM, text, UI_LEFT);
        SeriesInfo(text, sizeof(text));
        UiTextFit(UI_REGULAR, 13, 690, text, fit, sizeof(fit));
        UiText(UI_REGULAR, 13, cx + 236, ry + 86, COL_DIM, fit, UI_LEFT);
    }
    // the seasons
    UiText(UI_BOLD, 11, cx, ry + 164, COL_DIM, L("TEMPORADAS"), UI_LEFT);
    for (k = 0; k < 7 && s_seasonTop + k < s_seasonN; k++)
    {
        const int i = s_seasonTop + k, sel = i == s_season;
        const float y = ry + 178 + k * 46;
        int cnt = 0, j;
        for (j = 0; j < n; j++) if (e[j].season == i) cnt++;
        UiRoundRect(cx, y, 150, 40, 10, sel ? s_railCols[HR_SERIES] : D3DCOLOR_ARGB(200, 26, 28, 40), sel ? s_railCols[HR_SERIES] : D3DCOLOR_ARGB(200, 26, 28, 40));
        UiTextFit(sel ? UI_BOLD : UI_REGULAR, 13, 110, L(s_seasons[i]), fit, sizeof(fit));
        UiText(sel ? UI_BOLD : UI_REGULAR, 13, cx + 14, y + 20, sel ? COL_TEXT : COL_DIM, fit, UI_LEFT);
        _snprintf(text, sizeof(text) - 1, "%d", cnt);
        text[sizeof(text) - 1] = 0;
        UiText(UI_REGULAR, 11, cx + 138, y + 20, sel ? COL_TEXT : COL_DIM, text, UI_RIGHT);
    }
    // its episodes
    _snprintf(text, sizeof(text) - 1, L("%s  \xC2\xB7  %d EPISODIOS"), L(s_seasons[s_season]), s_seasonEpN);
    text[sizeof(text) - 1] = 0;
    {
        char up[160];
        int i;
        for (i = 0; text[i] && i < (int)sizeof(up) - 1; i++) up[i] = text[i] >= 'a' && text[i] <= 'z' ? text[i] - 32 : text[i];
        up[i] = 0;
        UiText(UI_BOLD, 11, cx + 166, ry + 164, COL_DIM, up, UI_LEFT);
    }
    for (k = 0; k < 6 && s_epTop + k < s_seasonEpN; k++)
    {
        const int i = s_epTop + k, ep = s_seasonEps[i], sel = i == s_ep;
        const float x = cx + 166, y = ry + 178 + k * 58, w = UI_WIDTH - 48 - x;
        long long dur, pos = EpisodeSeen(s_ser.id, ep, &dur);
        const int seen = dur > 0 && pos > dur * 9 / 10;
        if (sel) DrawSelectRow(x, y, w, 52);
        else UiRoundRect(x, y, w, 52, 12, D3DCOLOR_ARGB(200, 26, 28, 40), D3DCOLOR_ARGB(200, 26, 28, 40));
        _snprintf(text, sizeof(text) - 1, "%d", i + 1);
        text[sizeof(text) - 1] = 0;
        UiText(UI_BOLD, 18, x + 30, y + 26, sel ? COL_TEXT : COL_DIM, text, UI_CENTER);
        UiTextFit(UI_BOLD, 14, w - 160, e[ep].name, fit, sizeof(fit));
        UiText(UI_BOLD, 14, x + 58, y + 19, sel ? COL_TEXT : COL_DIM, fit, UI_LEFT);
        if (pos > 0 && !seen && dur > 0)
        {
            _snprintf(text, sizeof(text) - 1, L("quedan %d min"), (int)((dur - pos) / 60000) + 1);
            UiRect(x + 58, y + 45, w - 100, 3, D3DCOLOR_ARGB(60, 255, 255, 255));
            UiRect(x + 58, y + 45, (w - 100) * (float)pos / (float)dur, 3, D3DCOLOR_ARGB(255, 250, 200, 60));
        }
        else if (e[ep].secs) _snprintf(text, sizeof(text) - 1, "%d min", (e[ep].secs + 59) / 60);
        else text[0] = 0;
        text[sizeof(text) - 1] = 0;
        UiText(UI_REGULAR, 11, x + 58, y + 36, COL_DIM, text, UI_LEFT);
        if (seen) UiText(UI_BOLD, 11, x + w - 14, y + 26, D3DCOLOR_ARGB(255, 120, 200, 140), L("VISTO"), UI_RIGHT);
    }
}

void HubScreenDraw(void)
{
    const float rx = 48, ry = 76, rw = 232, rh = 536, cx = 296, cw = 220, ch = 136, gap = 12;
    char text[160], fit[160], cc[4];
    int i;
    if (s_watch) { watch_tick(); if (s_watch) { watch_draw(); return; } }
    find_tick();
    // ---- the rail ----
    UiPanel(rx, ry, rw, rh, 18);
    search_field(rx + 10, ry + 12, rw - 20, s_rail == HR_SEARCH && s_focus == F_RAIL);
    for (int k = 0; k < RAIL_N; k++)
    {
        const int i = s_railOrder[k];
        const float y = ry + 62 + k * RAIL_STEP;
        const int sel = s_rail == i, lit = sel && s_focus == F_RAIL;
        const D3DCOLOR col = sel ? COL_TEXT : COL_DIM;
        if (lit) DrawSelectRow(rx + 8, y, rw - 16, 38);
        else if (sel) UiRoundRect(rx + 8, y, rw - 16, 38, 10, D3DCOLOR_ARGB(30, 255, 255, 255), D3DCOLOR_ARGB(30, 255, 255, 255));
        if (s_railCols[i]) UiCircle(rx + 32, y + 19, 12, s_railCols[i]);
        UiSetScale(rx + 32, y + 19, 0.7f);
        LLIcon(s_railIcons[i], rx + 32, y + 19, s_railCols[i] ? COL_TEXT : col);
        UiSetScale(0, 0, 1);
        UiTextFit(sel ? UI_BOLD : UI_REGULAR, 15, rw - 80, i == HR_TV ? "TV" : L(s_railNames[i]), fit, sizeof(fit));
        {
            const float tw = UiText(sel ? UI_BOLD : UI_REGULAR, 15, rx + 54, y + 19, col, fit, UI_LEFT);
            if (i == HR_TV)
            {
                // the experimental mark
                const float bw = UiTextWidth(UI_BOLD, 10, L("EXPERIMENTAL")) + 12;
                UiRoundRect(rx + 62 + tw, y + 10, bw, 18, 9, D3DCOLOR_ARGB(255, 240, 170, 60), D3DCOLOR_ARGB(255, 240, 170, 60));
                UiText(UI_BOLD, 10, rx + 62 + tw + bw * 0.5f, y + 19, D3DCOLOR_ARGB(255, 30, 20, 0), L("EXPERIMENTAL"), UI_CENTER);
            }
        }
    }
    {
        // the content's language (A changes it) and the country
        const float ly = ry + rh - 118;
        const int lit = s_rail == HR_LANG && s_focus == F_RAIL, cl = ContentLang();
        UiRect(rx + 16, ly - 8, rw - 32, 1, COL_LINE);
        if (lit) DrawSelectRow(rx + 8, ly, rw - 16, 52);
        UiText(UI_BOLD, 11, rx + 20, ly + 16, lit ? COL_TEXT : COL_DIM, L("CONTENIDO EN"), UI_LEFT);
        UiTextFit(UI_BOLD, 13, rw - 44, LangName(cl >= 0 && cl < LANG_COUNT ? cl : 0), fit, sizeof(fit));
        UiText(UI_BOLD, 13, rx + 20, ly + 36, D3DCOLOR_ARGB(255, 250, 200, 60), fit, UI_LEFT);
        AccountCountry(cc, sizeof(cc));
        UiText(UI_BOLD, 11, rx + 20, ly + 72, COL_DIM, L("PA\xC3\x8DS"), UI_LEFT);
        UiText(UI_BOLD, 13, rx + 20, ly + 92, COL_TEXT, cc[0] ? cc : "--", UI_LEFT);
    }
    // ---- the right side ----
    if (s_focus == F_SERIES) series_draw(cx, ry);
    else if (s_focus == F_FIND || (s_rail == HR_SEARCH && s_query[0])) find_draw(cx, ry);
    else if (s_rail == HR_SEARCH) center_note(L("Buscar en todo"), L("Pel\xC3\xAD" "culas, series, canales y emisoras a la vez. A o Y para escribir."));
    else if (s_focus == F_GRID || s_rail == HR_MOVIES || s_rail == HR_SERIES || s_rail == HR_FILES)
    {
        grid_draw(cx, ry, cw, ch, gap);
    }
    else if (s_rail == HR_FORYOU || s_focus == F_CARDS)
    {
        static const char *const rowNames[HUB_ROWS] = { "Seguir viendo y escuchando", "Tus favoritos", "Recomendado en tu idioma" };
        int row, shown = 0;
        float y = ry;
        for (row = 0; row < HUB_ROWS; row++)
        {
            if (!s_cardN[row]) continue;
            UiText(UI_BOLD, 15, cx, y + 14, COL_TEXT, L(rowNames[row]), UI_LEFT);
            for (i = 0; i < s_cardN[row]; i++)
                card_draw(&s_cards[row][i], cx + i * (cw + gap), y + 30, cw, ch, s_focus == F_CARDS && s_row == row && s_col == i);
            y += ch + 48;
            shown++;
        }
        if (!shown) center_note(L("Aqu\xC3\xAD aparecer\xC3\xA1 lo que veas y escuches"), L("Empieza por TV en vivo o Radio"));
    }
    else if (s_rail == HR_PLUTO) center_note(L("Pluto TV"), L("Cientos de canales gratis, los de tu pa\xC3\xADs primero"));
    else if (s_rail == HR_TV || s_rail == HR_RADIO)
    {
        const int tv = s_rail == HR_TV;
        center_note(tv ? L("TV en vivo  " UI_CH_MIDDOT "  experimental") : L("Radio"),
                    tv ? L("Canales de todo el mundo (iptv-org, Free-TV). Algunos pueden fallar o cerrar LAIKA Launch.") : L("Emisoras de todo el mundo, en tu idioma primero"));
    }
    else if (s_rail == HR_LANG) center_note(L("El idioma del contenido"), L("TV, Radio, Pel\xC3\xAD" "culas y Series muestran primero lo que est\xC3\xA1 en este idioma. A lo cambia."));
    else center_note(L(s_railNames[s_rail]), L("Muy pronto"));
    {
        // what the radio plays now
        RadioNow now;
        RadioNowGet(&now);
        if (now.state == RP_PLAYING || now.state == RP_CONNECTING)
        {
            _snprintf(text, sizeof(text) - 1, L("Sonando:  %s"), now.st.name);
            text[sizeof(text) - 1] = 0;
            UiTextFit(UI_REGULAR, 13, 520, text, fit, sizeof(fit));
            UiText(UI_REGULAR, 13, UI_WIDTH - 48, ry + rh + 22, D3DCOLOR_ARGB(255, 250, 200, 60), fit, UI_RIGHT);
        }
    }
    if (s_tvWarn)
    {
        // TV's warning over the page
        const float pw = 500, ph = 270, px = (UI_WIDTH - pw) * 0.5f, py = 210;
        const D3DCOLOR orange = D3DCOLOR_ARGB(255, 240, 170, 60);
        float tw, bw;
        UiRect(-60, -60, UI_WIDTH + 120, UI_HEIGHT + 120, D3DCOLOR_ARGB(150, 0, 0, 0));
        UiPanel(px, py, pw, ph, 20);
        UiCircle(px + 52, py + 52, 22, orange);
        UiText(UI_BOLD, 26, px + 52, py + 52, D3DCOLOR_ARGB(255, 30, 20, 0), "!", UI_CENTER);
        tw = UiText(UI_BOLD, 22, px + 92, py + 44, COL_TEXT, L("TV en vivo"), UI_LEFT);
        bw = UiTextWidth(UI_BOLD, 10, L("EXPERIMENTAL")) + 12;
        UiRoundRect(px + 102 + tw, py + 35, bw, 18, 9, orange, orange);
        UiText(UI_BOLD, 10, px + 102 + tw + bw * 0.5f, py + 44, D3DCOLOR_ARGB(255, 30, 20, 0), L("EXPERIMENTAL"), UI_CENTER);
        UiText(UI_REGULAR, 14, px + 92, py + 68, COL_DIM, L("Todav\xC3\xAD" "a en pruebas"), UI_LEFT);
        UiText(UI_REGULAR, 16, px + 32, py + 112, COL_TEXT, L("Algunos canales pueden tardar, verse mal"), UI_LEFT);
        UiText(UI_REGULAR, 16, px + 32, py + 136, COL_TEXT, L("o hacer que LAIKA Launch se cierre."), UI_LEFT);
        UiText(UI_REGULAR, 16, px + 32, py + 172, COL_TEXT, L("Para ver TV sin problemas usa Pluto TV."), UI_LEFT);
        DrawFooter("A:Entrar|Y:Ir a Pluto TV|X:Entrar y no volver a avisar|B:Volver", NULL);
        return;
    }
    if (s_focus == F_SERIES) DrawFooter("A:Ver|LB/RB:Temporada|B:Volver", NULL);
    else if (s_focus == F_GRID && grid_shelf() == SH_SERIES) DrawFooter("A:Episodios|LB/RB:Categor\xC3\xAD" "a|Y:Buscar|B:Volver", NULL);
    else if (s_rail == HR_LANG && s_focus == F_RAIL) DrawFooter("A:Cambiar idioma|Y:Buscar|B:Volver", NULL);
    else if (s_rail == HR_FILES && s_focus == F_RAIL) DrawFooter("A:Explorar archivos|Y:Buscar|B:Volver", NULL);
    else DrawFooter("A:Abrir|Y:Buscar|B:Volver", NULL);
}
