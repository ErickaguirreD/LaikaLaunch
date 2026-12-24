// LAIKA Launch - the Xbox 360 games' time for the global ranking (see ll_play360.h).
//
// LAUNCH's plugin logs each title change (data\plugin_log.txt, "<unix s> <title ID>"; "<seen> 00000000" at a start:
// the last session ended when it was last seen). A sitting lasts until the next line. Counted here: the titles the
// library has as Xbox 360 or Arcade games (LAUNCH, LAIKA 64, apps and the dashboard are not), a sitting a day at most.
// What was read is remembered (data\play360.txt, "done=<unix s>": the lines before it counted); the minutes not sent
// yet wait in data\play360_pending.txt ("<title ID> <minutes> <name>"), sent on a thread of their own.
#include <xtl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <map>
#include <string>
#include "../../core/common/h64_log.h"
#include "ll_games.h"
#include "ll_play360.h"
#include "ll_social.h"

#define LOG_FILE "game:\\data\\plugin_log.txt"
#define DONE_FILE "game:\\data\\play360.txt"
#define PENDING_FILE "game:\\data\\play360_pending.txt"
#define NAMES_FILE "game:\\data\\names360.txt"
#define SITTING_MAX_S (24 * 60 * 60)
#define PENDING_MAX 200

struct LogLine { DWORD at, title; };

static DWORD read_done(void)
{
    char line[64];
    DWORD done = 0;
    FILE *f = fopen(DONE_FILE, "r");
    if (!f) return 0;
    if (fgets(line, sizeof(line), f) && !strncmp(line, "done=", 5)) done = strtoul(line + 5, NULL, 10);
    fclose(f);
    return done;
}

static void write_done(DWORD done)
{
    FILE *f;
    CreateDirectoryA("game:\\data", NULL);
    if ((f = fopen(DONE_FILE, "w")) == NULL) return;
    fprintf(f, "done=%lu\n", done);
    fclose(f);
}

void Play360Collect(const std::vector<Game> &games)
{
    std::vector<LogLine> lines;
    std::map<DWORD, DWORD> seconds;   // title -> its time read now
    char text[128];
    const DWORD done = read_done();
    DWORD upTo = done;
    size_t i;
    FILE *f = fopen(LOG_FILE, "r");
    if (!f) return;
    while (fgets(text, sizeof(text), f))
    {
        // "<unix s> <8 hex digits>" (the other lines: the inbox's, ignored)
        LogLine l;
        char hex[16];
        if (sscanf(text, "%lu %15s", &l.at, hex) != 2 || strlen(hex) != 8 || strspn(hex, "0123456789ABCDEFabcdef") != 8) continue;
        l.title = strtoul(hex, NULL, 16);
        lines.push_back(l);
    }
    fclose(f);
    for (i = 0; i + 1 < lines.size(); i++)
    {
        const LogLine &l = lines[i];
        DWORD len;
        size_t k;
        if (l.at < done) continue;
        upTo = lines[i + 1].at;   // (read up to here: the last line, still running, waits for the next time)
        if (!l.title || lines[i + 1].at <= l.at) continue;
        len = lines[i + 1].at - l.at;
        if (len > SITTING_MAX_S) len = SITTING_MAX_S;
        for (k = 0; k < games.size(); k++)
            if (games[k].titleId == l.title && (games[k].cat == CAT_360 || games[k].cat == CAT_ARCADE)) break;
        if (k == games.size()) continue;
        seconds[l.title] += len;
    }
    if (upTo == done) return;
    if (!seconds.empty())
    {
        // added to the minutes waiting (with each game's name as the library has it)
        FILE *p;
        int count = 0;
        char row[200];
        if ((p = fopen(PENDING_FILE, "r")) != NULL)
        {
            while (fgets(row, sizeof(row), p)) count++;
            fclose(p);
        }
        CreateDirectoryA("game:\\data", NULL);
        if (count < PENDING_MAX && (p = fopen(PENDING_FILE, "a")) != NULL)
        {
            std::map<DWORD, DWORD>::const_iterator it;
            for (it = seconds.begin(); it != seconds.end(); ++it)
            {
                const DWORD minutes = it->second / 60;
                const char *name = "";
                for (i = 0; i < games.size(); i++)
                    if (games[i].titleId == it->first) { name = games[i].name; break; }
                if (minutes) fprintf(p, "%08lX %lu %s\n", it->first, minutes, name);
            }
            fclose(p);
        }
    }
    write_done(upTo);
    H64_INFO("[play360] %u games counted (read up to %lu)", (unsigned)seconds.size(), upTo);
}

// The Xbox 360 and Arcade games' names by title ID for the plugin (data\names360.txt, "<title ID> <name>"): playing one,
// it tells the server its name - the player shows playing it, as LAIKA 64's games show. Written only when it changed.
void Play360Names(const std::vector<Game> &games)
{
    std::string text, had;
    char row[200];
    size_t i;
    FILE *f;
    for (i = 0; i < games.size(); i++)
        if (games[i].titleId && (games[i].cat == CAT_360 || games[i].cat == CAT_ARCADE))
        {
            _snprintf(row, sizeof(row) - 1, "%08lX %s\n", games[i].titleId, games[i].name);
            row[sizeof(row) - 1] = 0;
            if (text.find(row, 0, 9) == std::string::npos) text += row;   // (one line a title)
        }
    if ((f = fopen(NAMES_FILE, "rb")) != NULL)
    {
        size_t n;
        while ((n = fread(row, 1, sizeof(row), f)) > 0) had.append(row, n);
        fclose(f);
    }
    if (had == text) return;
    CreateDirectoryA("game:\\data", NULL);
    if ((f = fopen(NAMES_FILE, "wb")) == NULL) return;
    fwrite(text.data(), 1, text.size(), f);
    fclose(f);
}

static void url_enc(const char *s, char *out, int size)
{
    static const char hex[] = "0123456789ABCDEF";
    int o = 0;
    for (; *s && o < size - 4; s++)
    {
        const unsigned char c = (unsigned char)*s;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.') out[o++] = (char)c;
        else { out[o++] = '%'; out[o++] = hex[c >> 4]; out[o++] = hex[c & 15]; }
    }
    out[o] = 0;
}

static DWORD WINAPI send_thread(LPVOID)
{
    std::vector<std::string> left;
    char row[200];
    int sent = 0;
    FILE *f;
    Sleep(20000);   // (after LAUNCH's own first requests)
    if ((f = fopen(PENDING_FILE, "r")) == NULL) return 0;
    while (fgets(row, sizeof(row), f))
    {
        char title[16] = "", name[120] = "", nameEnc[360], query[460];
        unsigned long minutes = 0;
        row[strcspn(row, "\r\n")] = 0;
        if (sscanf(row, "%15s %lu", title, &minutes) != 2) continue;
        {
            const char *n = strchr(row, ' ');
            if (n) n = strchr(n + 1, ' ');
            if (n) { strncpy(name, n + 1, sizeof(name) - 1); name[sizeof(name) - 1] = 0; }
        }
        url_enc(name, nameEnc, sizeof(nameEnc));
        _snprintf(query, sizeof(query) - 1, "title=%s&minutes=%lu&name=%s", title, minutes, nameEnc);
        query[sizeof(query) - 1] = 0;
        if (SocialRequest("played360", query)) sent++;
        else left.push_back(row);
    }
    fclose(f);
    if (left.empty()) DeleteFileA(PENDING_FILE);
    else if ((f = fopen(PENDING_FILE, "w")) != NULL)
    {
        size_t i;
        for (i = 0; i < left.size(); i++) fprintf(f, "%s\n", left[i].c_str());
        fclose(f);
    }
    H64_INFO("[play360] %d sent, %u waiting", sent, (unsigned)left.size());
    return 0;
}

void Play360Send(void)
{
    HANDLE t;
    if (GetFileAttributesA(PENDING_FILE) == (DWORD)-1) return;
    t = CreateThread(NULL, 64 * 1024, send_thread, NULL, CREATE_SUSPENDED, NULL);
    if (t)
    {
        XSetThreadProcessor(t, 4);
        ResumeThread(t);
        CloseHandle(t);
    }
}
