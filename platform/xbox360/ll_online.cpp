// LAIKA Launch - LAIKA 64's online players (see ll_online.h).
#include <xtl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../core/common/h64_log.h"
#include "ll_online.h"
#include "ll_account.h"
#include "ll_radio.h"
#include "ll_tvplay.h"
#include "xb_net.h"

#define SERVER "laika64.laikaemu.workers.dev"
#define POLL_MS 30000
#define PRESENCE_MS 240000   // the linked account told to the server this often (with the list): online in LAIKA 64
                             // (the server counts 5 minutes as online)

static CRITICAL_SECTION s_lock;
static HANDLE s_wake;
static volatile int s_wanted;   // a screen showing the list (OnlineSetWanted)
static OnlineState s_state;

static void copy_field(char *dst, const char *src, size_t size)
{
    strncpy(dst, src ? src : "", size - 1);
    dst[size - 1] = 0;
}

// Splits `line` at tabs into at most `max` fields; returns how many.
static int split(char *line, char **f, int max)
{
    int n = 0;
    while (n < max)
    {
        char *tab;
        f[n++] = line;
        tab = strchr(line, '\t');
        if (!tab) break;
        *tab = 0;
        line = tab + 1;
    }
    return n;
}

static void parse(char *body, OnlineState *st)
{
    char *line = body, *next;
    memset(st, 0, sizeof(*st));
    if (strncmp(body, "OK", 2)) return;
    for (; line && *line; line = next)
    {
        char *f[10];
        int n;
        next = strchr(line, '\n');
        if (next) *next++ = 0;
        if (line[0] && line[strlen(line) - 1] == '\r') line[strlen(line) - 1] = 0;
        n = split(line, f, 10);
        if (!strcmp(f[0], "N") && n >= 4)
        {
            st->online = atoi(f[1]);
            st->roomCount = atoi(f[2]);
            st->gameCount = atoi(f[3]);
        }
        else if (!strcmp(f[0], "U") && n >= 7 && st->users < ONLINE_MAX_USERS)
        {
            OnlineUser *u = &st->user[st->users++];
            copy_field(u->name, f[1], sizeof(u->name));
            copy_field(u->country, f[2], sizeof(u->country));
            u->avatar = atoi(f[3]);
            copy_field(u->status, f[4], sizeof(u->status));
            u->inRoom = atoi(f[5]);
            u->playingS = atoi(f[6]);
            u->ms = n >= 8 ? atoi(f[7]) : -1;
            u->minutes = n >= 9 ? atoi(f[8]) : -1;
            u->plat = n >= 10 ? atoi(f[9]) : 0;
        }
        else if (!strcmp(f[0], "R") && n >= 8 && st->rooms < ONLINE_MAX_ROOMS)
        {
            OnlineRoom *r = &st->room[st->rooms++];
            copy_field(r->host, f[1], sizeof(r->host));
            r->avatar = atoi(f[2]);
            r->players = atoi(f[3]);
            r->size = atoi(f[4]);
            copy_field(r->game, f[5], sizeof(r->game));
            copy_field(r->name, f[6], sizeof(r->name));
            r->locked = atoi(f[7]);
        }
        else if (!strcmp(f[0], "C") && n >= 5)
        {
            st->chatId = atoi(f[1]);
            copy_field(st->chatTag, f[2], sizeof(st->chatTag));
            st->chatAvatar = atoi(f[3]);
            copy_field(st->chatText, f[4], sizeof(st->chatText));
        }
        else if (!strcmp(f[0], "G") && n >= 4 && st->games < ONLINE_MAX_ROOMS)
        {
            OnlineGame *g = &st->game[st->games++];
            copy_field(g->game, f[1], sizeof(g->game));
            g->seconds = atoi(f[2]);
            copy_field(g->players, f[3], sizeof(g->players));
        }
    }
    st->ok = 1;
}

static DWORD WINAPI online_thread(LPVOID)
{
    static OnlineState fresh;   // (large: off the stack)
    DWORD presenceAt = 0;
    for (;;)
    {
        if (NetStart(0))
        {
            u8 *body = NULL;
            u32 len = 0;
            char path[200] = "/v1/launch?p=1";   // (p=1: each player's plat too)
            int status;
            {
                // every two minutes the linked LAIKA 64 account with it: the player shows online in LAIKA 64
                // ("LAIKA Launch") at no cost of a request of its own
                AccountInfo acc;
                char token[64];
                AccountGet(&acc);
                AccountToken(token, sizeof(token));
                if (acc.linked && token[0] && (!presenceAt || GetTickCount() - presenceAt >= PRESENCE_MS))
                {
                    _snprintf(path, sizeof(path) - 1, "/v1/launch?g=%s&t=%s&p=1", acc.name, token);
                    path[sizeof(path) - 1] = 0;
                    presenceAt = GetTickCount();
                }
                SecureZeroMemory(token, sizeof(token));
            }
            status = NetGet(SERVER, path, 1, &body, &len, 128 * 1024, NULL, 0);
            SecureZeroMemory(path, sizeof(path));
            if (status == 200 && body)
            {
                parse((char *)body, &fresh);
                fresh.at = GetTickCount();
                EnterCriticalSection(&s_lock);
                if (fresh.ok) s_state = fresh;
                LeaveCriticalSection(&s_lock);
            }
            else H64_INFO("[online] /v1/launch: HTTP %d", status);
            free(body);
        }
        // how often: every 30 s with a screen that shows it (the home, LAIKA Online, the chat), every 2 minutes while a
        // video, TV or the radio plays (hours of it), else every 4 minutes - for the notices, and the account kept online
        WaitForSingleObject(s_wake, s_wanted ? POLL_MS : TvState() == TV_PLAYING || RadioPlaying() ? 120000 : PRESENCE_MS);
    }
}

void OnlineStart(void)
{
    HANDLE t;
    InitializeCriticalSection(&s_lock);
    s_wake = CreateEvent(NULL, FALSE, FALSE, NULL);
    t = CreateThread(NULL, 128 * 1024, online_thread, NULL, CREATE_SUSPENDED, NULL);
    if (t)
    {
        XSetThreadProcessor(t, 4);
        ResumeThread(t);
        CloseHandle(t);
    }
}

void OnlineRefresh(void) { SetEvent(s_wake); }

void OnlineSetWanted(int on)
{
    static DWORD askedAt;
    if (on && !s_wanted && GetTickCount() - askedAt > POLL_MS) SetEvent(s_wake);   // (shown again: fresh at once)
    if (on) askedAt = GetTickCount();
    s_wanted = on;
}

void OnlineGet(OnlineState *out)
{
    EnterCriticalSection(&s_lock);
    *out = s_state;
    LeaveCriticalSection(&s_lock);
}
