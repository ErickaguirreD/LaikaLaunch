// LAIKA Launch - films and series on demand from the Internet Archive (ll_films.cpp): its "feature_films" collection
// and its series (the "classic_tv" collection, items tagged as series) in the content's language, page after page;
// a search of both by title in every language; the adult ones left out (words in the title, the description, the
// subjects and the people, in several languages; more of them with parental control on); a film's MP4 found and
// played (ll_tvplay), a series' seasons and episodes; where each one was left (data\films.txt, data\series.txt).
#ifndef LL_FILMS_H
#define LL_FILMS_H

#include <xtl.h>

struct Film
{
    char id[260];      // the Internet Archive's identifier, or a video's path on the console ("Hdd1:\\Videos\\x.mp4")
    char title[120];
    int year;
    int series;        // 1 a series (its episodes in SeriesOpen)
    int episode;       // a series left: the episode (its place in SeriesEpisodes' list)
    char sub[48];      // a series left: "T2 · E5"
    long long posMs, durMs;   // where it was left (the "Seguir viendo" ones)
};

// The shelves: the films and the series in the content's language, and a search's of each.
enum { SH_FILMS = 0, SH_SERIES, SH_FIND_FILMS, SH_FIND_SERIES, SH_COUNT };
enum { FILMS_IDLE = 0, FILMS_LOADING, FILMS_DONE, FILMS_FAILED };
#define SHELF_MAX 600

// A shelf asked (`query` the search's words; NULL the content's language - asked again when it changed); its next
// page (once the shown ones near its end); how it is; its films (`total` what the Internet Archive has).
void ShelfAsk(int sh, const char *query);
// The series' category (SC_*): the series' shelf asked again for it.
enum { SC_ALL = 0, SC_ANIME, SC_CARTOONS, SC_NOVELAS, SC_SHOWS, SC_DOCS, SC_COUNT };
void SeriesCategory(int cat);
int SeriesCategoryNow(void);
void ShelfMore(int sh);
int ShelfState(int sh);
int ShelfCount(int sh, int *total);
int ShelfGet(int sh, int from, Film *out, int max);

// A film opened (its MP4 looked for, then played from `fromMs`); 1 while its file is still looked for.
void FilmPlay(const Film *f, long long fromMs);
int FilmResolving(void);
void FilmSeek(long long ms);
void FilmPlayFile(const char *path, long long fromMs);   // a video on the console's drives
int FilmIsFile(const Film *f);   // the film opened again at that time (its file already found)
const char *FilmWhy(void);   // why it could not be opened ("" when it could)

// A series: its seasons and episodes read (FILMS_* in SeriesState), one played.
struct Episode
{
    char file[200];    // its MP4 in the item
    char name[100];
    int season;        // the place in SeriesSeasons' names
    int secs;          // its length (0 unknown)
    int w, h;          // its picture (0 unknown)
};
#define SERIES_EPISODES 600
#define SERIES_SEASONS 40
void SeriesOpen(const Film *s);
int SeriesState(void);
int SeriesSeasons(char (*names)[48], int max);
const Episode *SeriesEpisodes(int *n);   // (read on the interface's thread once SeriesState is FILMS_DONE)
void SeriesInfo(char *description, int size);
void EpisodePlay(const Film *s, int episode, long long fromMs);
// How much of an episode was seen (0 none), its length; saved as it plays.
long long EpisodeSeen(const char *seriesId, int episode, long long *durMs);
void EpisodeProgress(const char *seriesId, int episode, long long posMs, long long durMs);

// Where the films and series were left: saved as they play, the ones nearly over taken out.
void FilmProgress(const Film *f, long long posMs, long long durMs);
int FilmsStarted(Film *out, int max);   // the last first

#endif
