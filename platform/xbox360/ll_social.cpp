// LAIKA Launch - LAIKA 64's Social (see ll_social.h).
#include <xtl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../core/common/h64_log.h"
#include "ll_common.h"
#include "ll_lang.h"
#include "ll_avatars.h"
#include "ll_account.h"
#include "ll_online.h"
#include "ll_social.h"
#include "ll_chat.h"
#include "xb_net.h"
#include "xb_audio.h"

#define SERVER "laika64.laikaemu.workers.dev"
#define DM_LEN 120              // a message's longest (the server cuts there)
#define CONV_MAX 40
#define MSG_MAX 40
#define FRIEND_MAX 100
#define REQ_MAX 20
#define SUGGEST_MAX 6
#define RANK_MAX 50
// The server's database has a daily limit of rows read (Cloudflare D1's free plan) shared by every player: "convs"
// reads every message of the account (thousands for one that sent many: LAIKA's) - asked every minute it took the whole
// server down on 2026-12-22. Now LAIKA 64's way (the ping, below); convs only as the page opens or a message came.
#define POLL_CONV_MS 15000      // the conversation open

struct SConv { char name[24], country[4], status[44]; int avatar, online, isFriend, ago, mine, unread; char text[DM_LEN * 2]; DWORD at; };
struct SMsg { int id, mine, ago, state; char text[DM_LEN * 2]; DWORD at; };
struct SUser { char name[24], country[4], status[44]; int avatar, online, isFriend, n; };   // n: requests' and suggestions' games together
struct SRank { int pos, avatar, value, online; char name[24], country[4], top[48]; };      // value: minutes (week: seconds); top: Xbox 360's most played
struct STop { int pos, minutes, players, mine; char game[64], title[12]; };   // mine, title: the Xbox 360 ranking's
struct SProfile { int ok, minutes, games, rank, isFriend, friendDays, together, avatar, online, inRoom, nGames; char name[24], country[4], status[44];
                  char game[6][64]; int gameMin[6]; };

// ---- What the thread read (under s_lock) ----
static CRITICAL_SECTION s_lock;
static int s_ready;
static HANDLE s_wake;
static volatile LONG s_open;            // the page open
static volatile LONG s_quiet;           // "No molestar": nothing asked behind the page's back, no notices
static SConv s_conv[CONV_MAX];
static int s_convN, s_convOk;
static SMsg s_msg[MSG_MAX];
static int s_msgN;
static char s_with[24];                 // the conversation open ("" none): asked every POLL_CONV_MS
static SUser s_friend[FRIEND_MAX], s_req[REQ_MAX], s_sug[SUGGEST_MAX];
static int s_friendN, s_reqN, s_sugN, s_friendOk, s_reqOk;
static SRank s_rank[RANK_MAX];
static STop s_top[RANK_MAX];
static int s_rankN, s_topN, s_rankOk, s_rankKind = -1, s_weekLeft, s_weekPos;
static int s_x3Pos, s_x3Min;   // the Xbox 360 players' ranking: this player's place (0 out of the list) and minutes
static SProfile s_prof;
static char s_profName[24];
// the news (notices): messages and requests not seen before
struct SNews { char who[24], title[64], sub[96]; int avatar; };
static SNews s_news[8];
static int s_newsN, s_newsBase;         // s_newsBase: the first answers only learnt from (no notices)

// ---- Jobs the screen asks the thread for ----
enum { J_NONE = 0, J_FRIENDS, J_SUGGEST, J_RANK, J_STATS, J_DM, J_ANSWER, J_FRIEND };
struct Job { int kind, n; char name[24]; char text[DM_LEN * 4]; };
static Job s_jobs[8];
static int s_jobN;
static char s_result[96];               // a job's outcome for a toast ("" none), taken by the screen

static void lock(void) { EnterCriticalSection(&s_lock); }
static void unlock(void) { LeaveCriticalSection(&s_lock); }

static void copy(char *dst, const char *src, int size)
{
    strncpy(dst, src, size - 1);
    dst[size - 1] = 0;
}

static void url_enc(const char *s, char *out, int size)
{
    static const char hex[] = "0123456789ABCDEF";
    int o = 0;
    for (; *s && o < size - 4; s++)
    {
        const unsigned char c = (unsigned char)*s;
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.') out[o++] = (char)c;
        else { out[o++] = '%'; out[o++] = hex[c >> 4]; out[o++] = hex[c & 15]; }
    }
    out[o] = 0;
}

static void field(const char *row, int k, char *out, int size)
{
    const char *p = row;
    int o = 0;
    while (k-- > 0) { p = strchr(p, '\t'); if (!p) { out[0] = 0; return; } p++; }
    while (*p && *p != '\t' && *p != '\n' && o < size - 1) out[o++] = *p++;
    out[o] = 0;
}

static int ifield(const char *row, int k)
{
    char t[16];
    field(row, k, t, sizeof(t));
    return atoi(t);
}

// A request as the linked player: /v1/<cmd>?g=..&t=..&<query>. Its rows (after the "OK" line) one after another in
// *body (free it), *first what followed "OK\t"; 1 when the server said OK, else its "ERR" word in `why`.
static int ask(const char *cmd, const char *query, char **body, char **rows, char *first, int firstSize, char *why, int whySize)
{
    AccountInfo acc;
    char token[96], name[64], path[1400];
    u8 *b = NULL;
    u32 len = 0;
    int st;
    *body = NULL;
    *rows = NULL;
    if (first) first[0] = 0;
    copy(why, "net", whySize);
    AccountGet(&acc);
    if (!acc.linked) { copy(why, "auth", whySize); return 0; }
    AccountToken(token, sizeof(token));
    url_enc(acc.name, name, sizeof(name));
    _snprintf(path, sizeof(path) - 1, "/v1/%s?g=%s&t=%s%s%s", cmd, name, token, query[0] ? "&" : "", query);
    path[sizeof(path) - 1] = 0;
    SecureZeroMemory(token, sizeof(token));
    st = NetStart(0) ? NetGet(SERVER, path, 0, &b, &len, 256 * 1024, NULL, 0) : 0;
    SecureZeroMemory(path, sizeof(path));
    if (st != 200 || !b) { H64_INFO("[social] %s: HTTP %d", cmd, st); free(b); return 0; }
    *body = (char *)b;
    if (strncmp((char *)b, "OK", 2))
    {
        if (!strncmp((char *)b, "ERR ", 4)) { _snprintf(why, whySize - 1, "%.*s", (int)strcspn((char *)b + 4, "\n"), (char *)b + 4); why[whySize - 1] = 0; }
        else copy(why, "answer", whySize);
        H64_INFO("[social] %s: %s", cmd, why);
        return 0;
    }
    {
        char *nl = strchr((char *)b, '\n');
        if (first && b[2] == '\t') { int n = (int)(nl ? nl - (char *)b - 3 : (int)strlen((char *)b) - 3); _snprintf(first, firstSize - 1, "%.*s", n, (char *)b + 3); first[firstSize - 1] = 0; }
        *rows = nl ? nl + 1 : (char *)b + strlen((char *)b);
    }
    why[0] = 0;
    return 1;
}

// A request as the linked player from elsewhere (ll_play360.cpp): 1 when the server said OK.
int SocialRequest(const char *cmd, const char *query)
{
    char *body = NULL, *rows = NULL, why[32];
    const int ok = ask(cmd, query, &body, &rows, NULL, 0, why, sizeof(why));
    free(body);
    return ok;
}

// The next row of an answer (NULL at its end: the lone ".").
static char *next_row(char **p)
{
    char *r = *p, *nl;
    if (!r || !*r || (r[0] == '.' && (r[1] == '\n' || !r[1]))) return NULL;
    nl = strchr(r, '\n');
    if (nl) { *nl = 0; *p = nl + 1; }
    else *p = r + strlen(r);
    return r;
}

static void news_add(const char *who, int avatar, const char *title, const char *sub)
{
    SNews *n;
    if (s_newsN >= 8 || s_quiet) return;
    n = &s_news[s_newsN++];
    copy(n->who, who, sizeof(n->who));
    copy(n->title, title, sizeof(n->title));
    copy(n->sub, sub, sizeof(n->sub));
    n->avatar = avatar;
}

// ---- The thread's reads ----
static void read_convs(void)
{
    static SConv got[CONV_MAX];
    char *body, *rows, *r, why[32];
    int n = 0, i, k;
    if (!ask("convs", "", &body, &rows, NULL, 0, why, sizeof(why))) { free(body); return; }
    while ((r = next_row(&rows)) != NULL && n < CONV_MAX)
    {
        SConv *c = &got[n];
        memset(c, 0, sizeof(*c));
        field(r, 0, c->name, sizeof(c->name));
        field(r, 1, c->country, sizeof(c->country));
        c->avatar = ifield(r, 2);
        c->online = ifield(r, 3);
        field(r, 4, c->status, sizeof(c->status));
        c->isFriend = ifield(r, 5);
        c->ago = ifield(r, 6);
        c->mine = ifield(r, 7);
        c->unread = ifield(r, 8);
        field(r, 9, c->text, sizeof(c->text));
        c->at = GetTickCount();
        if (c->name[0]) n++;
    }
    free(body);
    lock();
    for (i = 0; i < n; i++)
    {
        // a message more than before from someone (not the conversation open): a notice
        int before = 0;
        for (k = 0; k < s_convN; k++)
            if (!_stricmp(s_conv[k].name, got[i].name)) { before = s_conv[k].unread; break; }
        if (s_convOk && got[i].unread > before && !got[i].mine && !(s_open && !_stricmp(s_with, got[i].name)))
        {
            char t[64];
            _snprintf(t, sizeof(t) - 1, L("Mensaje de %s"), got[i].name);
            t[sizeof(t) - 1] = 0;
            news_add(got[i].name, got[i].avatar, t, got[i].text);
        }
    }
    memcpy(s_conv, got, sizeof(SConv) * n);
    s_convN = n;
    s_convOk = 1;
    unlock();
}

// users / friends rows: name country avatar online status friend ...
static int read_users(const char *cmd, const char *query, SUser *out, int max, int kind)
{
    char *body, *rows, *r, why[32];
    int n = 0;
    if (!ask(cmd, query, &body, &rows, NULL, 0, why, sizeof(why))) { free(body); return -1; }
    while ((r = next_row(&rows)) != NULL && n < max)
    {
        SUser u;
        memset(&u, 0, sizeof(u));
        field(r, 0, u.name, sizeof(u.name));
        field(r, 1, u.country, sizeof(u.country));
        u.avatar = ifield(r, 2);
        if (kind == 0) { u.online = ifield(r, 3); field(r, 4, u.status, sizeof(u.status)); u.isFriend = ifield(r, 5); }   // friends
        else if (kind == 1) u.n = ifield(r, 4);                                                                            // requests: ago games
        else { u.n = ifield(r, 3); u.online = ifield(r, 4); }                                                               // suggest: games online
        if (u.name[0]) out[n++] = u;
    }
    free(body);
    return n;
}

static void read_requests(void)
{
    static SUser got[REQ_MAX];
    const int n = read_users("requests", "", got, REQ_MAX, 1);
    int i, k;
    if (n < 0) return;
    lock();
    for (i = 0; i < n; i++)
    {
        for (k = 0; k < s_reqN && _stricmp(s_req[k].name, got[i].name); k++) {}
        if (s_reqOk && k == s_reqN)
        {
            char t[64];
            _snprintf(t, sizeof(t) - 1, L("%s quiere ser tu amigo"), got[i].name);
            t[sizeof(t) - 1] = 0;
            news_add(got[i].name, got[i].avatar, t, L("LAIKA Online  " UI_CH_RCHEVRON "  Solicitudes"));
        }
    }
    memcpy(s_req, got, sizeof(SUser) * n);
    s_reqN = n;
    s_reqOk = 1;
    unlock();
}

static void read_conv(const char *with)
{
    static SMsg got[MSG_MAX];
    char q[80], name[64], *body, *rows, *r, why[32];
    int n = 0;
    url_enc(with, name, sizeof(name));
    _snprintf(q, sizeof(q) - 1, "with=%s", name);
    q[sizeof(q) - 1] = 0;
    if (!ask("conv", q, &body, &rows, NULL, 0, why, sizeof(why))) { free(body); return; }
    while ((r = next_row(&rows)) != NULL && n < MSG_MAX)
    {
        SMsg *m = &got[n++];
        memset(m, 0, sizeof(*m));
        m->id = ifield(r, 0);
        m->mine = ifield(r, 1);
        field(r, 2, m->text, sizeof(m->text));
        m->ago = ifield(r, 3);
        m->state = ifield(r, 4);
        m->at = GetTickCount();
    }
    free(body);
    lock();
    if (!_stricmp(s_with, with))
    {
        memcpy(s_msg, got, sizeof(SMsg) * n);
        s_msgN = n;
        {
            // read now: its unread count gone from the list
            int k;
            for (k = 0; k < s_convN; k++) if (!_stricmp(s_conv[k].name, with)) s_conv[k].unread = 0;
        }
    }
    unlock();
}

// Rankings: 0 the week's players (seconds), 1 all time (minutes), 2 the most played games (the week's); 3..6 Xbox 360's
// (3 + period * 2 + list: period 0 this week, 1 all time; list 0 the games, 1 the players - minutes).
static void read_rank(int kind)
{
    static SRank got[RANK_MAX];
    static STop top[RANK_MAX];
    char *body, *rows, *r, why[32], first[64], query[40];
    int n = 0, x3Pos = 0, x3Min = 0;
    const int x3 = kind >= 3, x3List = x3 ? (kind - 3) & 1 : 0, x3All = x3 ? (kind - 3) >> 1 : 0;
    if (x3) _snprintf(query, sizeof(query) - 1, "period=%s&list=%s", x3All ? "a" : "w", x3List ? "p" : "g");
    else strcpy(query, kind == 0 ? "list=1&offset=0" : kind == 1 ? "offset=0" : "period=m");
    query[sizeof(query) - 1] = 0;
    if (!ask(x3 ? "top360" : kind == 0 ? "week" : kind == 1 ? "rank" : "top", query, &body, &rows, first, sizeof(first), why, sizeof(why))) { free(body); return; }
    while ((r = next_row(&rows)) != NULL && n < RANK_MAX)
    {
        if (x3)
        {
            if (!x3List && r[0] == 'T')
            {
                memset(&top[n], 0, sizeof(top[n]));
                top[n].pos = ifield(r, 1);
                field(r, 2, top[n].title, sizeof(top[n].title));
                field(r, 3, top[n].game, sizeof(top[n].game));
                top[n].minutes = ifield(r, 4);
                top[n].players = ifield(r, 5);
                n++;
            }
            else if (!x3List && r[0] == 'M')
            {
                // this player's own minutes with one of the games
                char title[12];
                int k;
                field(r, 1, title, sizeof(title));
                for (k = 0; k < n; k++)
                    if (!strcmp(top[k].title, title)) top[k].mine = ifield(r, 2);
            }
            else if (x3List && r[0] == 'P')
            {
                memset(&got[n], 0, sizeof(got[n]));
                got[n].pos = ifield(r, 1);
                field(r, 2, got[n].name, sizeof(got[n].name));
                field(r, 3, got[n].country, sizeof(got[n].country));
                got[n].avatar = ifield(r, 4);
                got[n].value = ifield(r, 5);
                field(r, 6, got[n].top, sizeof(got[n].top));
                if (got[n].name[0]) n++;
            }
            else if (x3List && r[0] == 'Y') { x3Pos = ifield(r, 1); x3Min = ifield(r, 2); }
            continue;
        }
        if (kind == 2)
        {
            if (r[0] != 'T') continue;
            memset(&top[n], 0, sizeof(top[n]));
            top[n].pos = ifield(r, 1);
            field(r, 3, top[n].game, sizeof(top[n].game));
            top[n].minutes = ifield(r, 4);
            top[n].players = ifield(r, 5);
            n++;
            continue;
        }
        memset(&got[n], 0, sizeof(got[n]));
        got[n].pos = ifield(r, 0);
        field(r, 1, got[n].name, sizeof(got[n].name));
        field(r, 2, got[n].country, sizeof(got[n].country));
        got[n].avatar = ifield(r, 3);
        got[n].value = ifield(r, 4);
        got[n].online = ifield(r, 5);
        if (got[n].name[0]) n++;
    }
    free(body);
    H64_INFO("[social] ranking %d: %d rows", kind, n);
    lock();
    if (kind == 2 || (x3 && !x3List)) { memcpy(s_top, top, sizeof(STop) * n); s_topN = n; }
    else { memcpy(s_rank, got, sizeof(SRank) * n); s_rankN = n; }
    if (x3 && x3List) { s_x3Pos = x3Pos; s_x3Min = x3Min; }
    if (kind == 0) { s_weekLeft = atoi(first); { char t[16]; field(first, 1, t, sizeof(t)); s_weekPos = atoi(t); } }
    s_rankKind = kind;
    s_rankOk = 1;
    unlock();
}

static void read_stats(const char *who)
{
    static SProfile p;
    char q[80], name[64], *body, *rows, *r, why[32];
    memset(&p, 0, sizeof(p));
    url_enc(who, name, sizeof(name));
    _snprintf(q, sizeof(q) - 1, "name=%s", name);
    q[sizeof(q) - 1] = 0;
    if (!ask("stats", q, &body, &rows, NULL, 0, why, sizeof(why)))
    {
        free(body);
        lock();
        if (!_stricmp(s_profName, who)) { s_prof.ok = !strcmp(why, "name") ? -2 : -1; }
        unlock();
        return;
    }
    copy(p.name, who, sizeof(p.name));
    if ((r = next_row(&rows)) != NULL)
    {
        // minutes games rank friend friendDays together avatar country online status ms conn inRoom
        p.minutes = ifield(r, 0);
        p.games = ifield(r, 1);
        p.rank = ifield(r, 2);
        p.isFriend = ifield(r, 3);
        p.friendDays = ifield(r, 4);
        p.together = ifield(r, 5);
        p.avatar = ifield(r, 6);
        field(r, 7, p.country, sizeof(p.country));
        p.online = ifield(r, 8);
        field(r, 9, p.status, sizeof(p.status));
        p.inRoom = ifield(r, 12);
    }
    while ((r = next_row(&rows)) != NULL && p.nGames < 6)
    {
        field(r, 0, p.game[p.nGames], sizeof(p.game[0]));
        p.gameMin[p.nGames] = ifield(r, 1);
        p.nGames++;
    }
    free(body);
    p.ok = 1;
    lock();
    if (!_stricmp(s_profName, who)) s_prof = p;
    unlock();
}

static void result(const char *text)
{
    lock();
    copy(s_result, text, sizeof(s_result));
    unlock();
}

static void run_job(const Job *j)
{
    char q[DM_LEN * 12 + 64], name[64], enc[DM_LEN * 12], *body, *rows, why[32], first[32];
    url_enc(j->name, name, sizeof(name));
    switch (j->kind)
    {
    case J_FRIENDS:
    {
        static SUser got[FRIEND_MAX];
        const int n = read_users("friends", "", got, FRIEND_MAX, 0);
        if (n < 0) return;
        lock();
        memcpy(s_friend, got, sizeof(SUser) * n);
        s_friendN = n;
        s_friendOk = 1;
        unlock();
        return;
    }
    case J_SUGGEST:
    {
        static SUser got[SUGGEST_MAX];
        const int n = read_users("suggest", "", got, SUGGEST_MAX, 2);
        if (n < 0) return;
        lock();
        memcpy(s_sug, got, sizeof(SUser) * n);
        s_sugN = n;
        unlock();
        return;
    }
    case J_RANK: read_rank(j->n); return;
    case J_STATS: read_stats(j->name); return;
    case J_DM:
        url_enc(j->text, enc, sizeof(enc));
        _snprintf(q, sizeof(q) - 1, "to=%s&text=%s", name, enc);
        q[sizeof(q) - 1] = 0;
        if (!ask("dm", q, &body, &rows, NULL, 0, why, sizeof(why)))
            result(!strcmp(why, "busy") ? L("Espera un momento entre mensajes") : L("No se pudo enviar"));
        free(body);
        read_conv(j->name);
        read_convs();
        return;
    case J_ANSWER:
        _snprintf(q, sizeof(q) - 1, "name=%s&yes=%d", name, j->n);
        q[sizeof(q) - 1] = 0;
        if (ask("answer", q, &body, &rows, NULL, 0, why, sizeof(why)))
        {
            char t[96];
            _snprintf(t, sizeof(t) - 1, j->n ? L("%s ya es tu amigo") : L("Solicitud de %s rechazada"), j->name);
            t[sizeof(t) - 1] = 0;
            result(t);
        }
        else result(L("No se pudo responder"));
        free(body);
        read_requests();
        { Job f = { J_FRIENDS }; run_job(&f); }
        return;
    case J_FRIEND:
        _snprintf(q, sizeof(q) - 1, "name=%s&add=%d", name, j->n);
        q[sizeof(q) - 1] = 0;
        if (ask("friend", q, &body, &rows, first, sizeof(first), why, sizeof(why)))
        {
            char t[96];
            if (!j->n) _snprintf(t, sizeof(t) - 1, L("%s ya no es tu amigo"), j->name);
            else if (!strcmp(first, "sent")) _snprintf(t, sizeof(t) - 1, L("Solicitud enviada a %s"), j->name);
            else _snprintf(t, sizeof(t) - 1, L("%s ya es tu amigo"), j->name);
            t[sizeof(t) - 1] = 0;
            result(t);
        }
        else result(!strcmp(why, "name") ? L("No hay ning\xC3\xBAn jugador con ese nombre") : !strcmp(why, "full") ? L("Tu lista est\xC3\xA1 llena")
                    : L("No se pudo enviar"));
        free(body);
        { Job f = { J_FRIENDS }; run_job(&f); }
        { Job s = { J_SUGGEST }; run_job(&s); }
        lock();
        if (!_stricmp(s_profName, j->name)) { char who[24]; copy(who, j->name, sizeof(who)); unlock(); read_stats(who); }
        else unlock();
        return;
    }
}

static volatile LONG s_pollNow;   // the page just opened: the conversations and requests asked now (not again within 30 s)
static volatile LONG s_idle;      // nobody at the console (the screen saver, a long while untouched): nothing asked

// ---- LAIKA 64's ping (its own way of staying cheap): every 90 s one request tells the friends online, the
// friendships asked and only the messages after the last one told (read by its index: none, most times). LAUNCH
// is seen online with it ("LAIKA Launch"). The conversations' list, the heavy read, only when the page opens. ----
#define PING_MS 90000
#define PING_CATCHUP_MS 2000    // the first time: the messages already there gone through quickly, told to no one
#define SOCIAL_FILE "game:\\data\\social.txt"
struct SFriendOn { char name[24]; int avatar, online; };
static SFriendOn s_fon[FRIEND_MAX];
static int s_fonN, s_fonOk, s_pingOk;
static int s_dmSeen = -1;       // the last message told (social.txt; -1: never pinged here - the old ones gone through first)
static int s_catchUp;
struct SUnread { char name[24]; int n; };
static SUnread s_pingUnread[CONV_MAX];   // messages the ping brought since the list was read (the dot), per player
static int s_pingUnreadN;
static volatile LONG s_convDirty;        // the ping brought a message: the list (and the conversation open) read again

static void dm_seen_load(void)
{
    FILE *f = fopen(SOCIAL_FILE, "r");
    char line[64];
    if (!f) return;
    while (fgets(line, sizeof(line), f))
        if (!strncmp(line, "dmseen=", 7)) s_dmSeen = atoi(line + 7);
    fclose(f);
}

static void dm_seen_save(void)
{
    FILE *f = fopen(SOCIAL_FILE, "w");
    if (!f) return;
    fprintf(f, "dmseen=%d\n", s_dmSeen);
    fclose(f);
}

static void unread_add(const char *name)
{
    int k;
    for (k = 0; k < s_pingUnreadN; k++)
        if (!_stricmp(s_pingUnread[k].name, name)) { s_pingUnread[k].n++; return; }
    if (s_pingUnreadN < CONV_MAX) { copy(s_pingUnread[s_pingUnreadN].name, name, sizeof(s_pingUnread[0].name)); s_pingUnread[s_pingUnreadN++].n = 1; }
}

static void read_ping(void)
{
    static SFriendOn fon[FRIEND_MAX];
    static SUser req[REQ_MAX];
    char q[160], *body, *rows, *r, why[32], kind[4];
    int nf = 0, nr = 0, nm = 0, top = s_dmSeen, k, j;
    // ms: the last connection's time there and back (one trip, its TCP connect - no handshake counted), as LAIKA 64's
    _snprintf(q, sizeof(q) - 1, "status=LAIKA%%20Launch&ms=%d&conn=0&room=0&since=%d", NetHostConnectMs(), s_dmSeen > 0 ? s_dmSeen : 0);
    q[sizeof(q) - 1] = 0;
    if (!ask("ping", q, &body, &rows, NULL, 0, why, sizeof(why))) { free(body); return; }
    lock();
    while ((r = next_row(&rows)) != NULL)
    {
        field(r, 0, kind, sizeof(kind));
        if (!strcmp(kind, "f") && nf < FRIEND_MAX)
        {
            field(r, 1, fon[nf].name, sizeof(fon[nf].name));
            fon[nf].online = ifield(r, 2);
            fon[nf].avatar = ifield(r, 3);
            nf++;
        }
        else if (!strcmp(kind, "r") && nr < REQ_MAX)
        {
            SUser *u = &req[nr++];
            memset(u, 0, sizeof(*u));
            field(r, 1, u->name, sizeof(u->name));
            u->avatar = ifield(r, 2);
            for (k = 0; k < s_reqN; k++)   // (what the requests' own read told: kept)
                if (!_stricmp(s_req[k].name, u->name)) { *u = s_req[k]; break; }
            if (s_pingOk && k == s_reqN)
            {
                char t[64];
                _snprintf(t, sizeof(t) - 1, L("%s quiere ser tu amigo"), u->name);
                t[sizeof(t) - 1] = 0;
                news_add(u->name, u->avatar, t, L("LAIKA Online  " UI_CH_RCHEVRON "  Solicitudes"));
            }
        }
        else if (!strcmp(kind, "m"))
        {
            const int id = ifield(r, 1);
            char name[24], text[DM_LEN * 2];
            field(r, 2, name, sizeof(name));
            field(r, 3, text, sizeof(text));
            nm++;
            if (id <= s_dmSeen && s_dmSeen > 0) continue;
            if (id > top) top = id;
            if (s_catchUp || s_dmSeen < 0) continue;   // (the old ones: not news)
            if (!(s_open && !_stricmp(s_with, name)))
            {
                char t[64];
                int av = 0;
                for (j = 0; j < nf; j++) if (!_stricmp(fon[j].name, name)) av = fon[j].avatar;
                _snprintf(t, sizeof(t) - 1, L("Mensaje de %s"), name);
                t[sizeof(t) - 1] = 0;
                news_add(name, av, t, text);
                unread_add(name);
            }
            InterlockedExchange(&s_convDirty, 1);
        }
    }
    memcpy(s_fon, fon, sizeof(SFriendOn) * nf);
    s_fonN = nf;
    s_fonOk = 1;
    memcpy(s_req, req, sizeof(SUser) * nr);
    s_reqN = nr;
    s_reqOk = 1;
    s_pingOk = 1;
    unlock();
    free(body);
    // the server gives 20 messages at most: a full answer, more after them (gone through quickly the first time)
    s_catchUp = nm >= 20 && (s_catchUp || s_dmSeen < 0);
    if (top < 0) top = 0;
    if (top != s_dmSeen) { s_dmSeen = top; dm_seen_save(); }
}

static DWORD WINAPI social_thread(LPVOID)
{
    DWORD lastPing = 0, lastList = 0, lastConv = 0;
    int j;
    dm_seen_load();
    if (s_dmSeen < 0) s_catchUp = 1;
    for (;;)
    {
        AccountInfo acc;
        Job job;
        int have;
        WaitForSingleObject(s_wake, s_catchUp || (s_with[0] && s_open) ? 1000 : 5000);
        AccountGet(&acc);
        if (!acc.linked) continue;
        for (;;)
        {
            lock();
            have = s_jobN > 0;
            if (have) { job = s_jobs[0]; memmove(s_jobs, s_jobs + 1, sizeof(Job) * (s_jobN - 1)); s_jobN--; }
            unlock();
            if (!have) break;
            run_job(&job);
        }
        if (s_idle || (s_quiet && !s_open)) continue;   // (a console left on all night asked all night: 2026-12-22)
        {
            const DWORD now = GetTickCount();
            if (!lastPing || now - lastPing >= (DWORD)(s_catchUp ? PING_CATCHUP_MS : PING_MS))
            {
                lastPing = now;
                read_ping();
            }
            // the page: its list as it opens, and again when a message came (not more than every 20 s)
            if (s_open && (!lastList || now - lastList > 20000) && (InterlockedExchange(&s_pollNow, 0) | InterlockedExchange(&s_convDirty, 0)))
            {
                lastList = now;
                read_convs();
                read_requests();
                lock();
                s_pingUnreadN = 0;   // (the list's own counts now)
                s_newsBase = 1;
                unlock();
                lastConv = 0;
            }
        }
        if (s_open && s_with[0] && GetTickCount() - lastConv >= POLL_CONV_MS)
        {
            char with[24];
            lastConv = GetTickCount();
            lock();
            copy(with, s_with, sizeof(with));
            unlock();
            if (with[0])
            {
                read_conv(with);
                lock();
                for (j = 0; j < s_pingUnreadN; j++)   // (read: no longer counted)
                    if (!_stricmp(s_pingUnread[j].name, with)) { s_pingUnread[j] = s_pingUnread[--s_pingUnreadN]; break; }
                unlock();
            }
        }
    }
    return 0;
}

static void job(int kind, const char *name, int n, const char *text)
{
    lock();
    if (s_jobN < 8)
    {
        Job *j = &s_jobs[s_jobN++];
        memset(j, 0, sizeof(*j));
        j->kind = kind;
        j->n = n;
        if (name) copy(j->name, name, sizeof(j->name));
        if (text) copy(j->text, text, sizeof(j->text));
    }
    unlock();
    SetEvent(s_wake);
}

void SocialStart(void)
{
    HANDLE t;
    if (s_ready) return;
    NetTimeHost(SERVER);   // (the ping's ms: the server's connect time, as LAIKA 64's)
    InitializeCriticalSection(&s_lock);
    s_wake = CreateEvent(NULL, FALSE, FALSE, NULL);
    s_ready = 1;
    t = CreateThread(NULL, 64 * 1024, social_thread, NULL, CREATE_SUSPENDED, NULL);
    if (t) { XSetThreadProcessor(t, 4); ResumeThread(t); CloseHandle(t); }
}

int SocialPending(void)
{
    int n = 0, k;
    AccountInfo acc;
    if (!s_ready) return 0;
    AccountGet(&acc);
    if (!acc.linked) return 0;
    lock();
    for (k = 0; k < s_convN; k++) n += s_conv[k].unread;
    for (k = 0; k < s_pingUnreadN; k++) n += s_pingUnread[k].n;
    n += s_reqN;
    unlock();
    return n;
}

int SocialNews(char *who, int whoSize, char *title, int titleSize, char *sub, int subSize, int *avatar)
{
    int ok = 0;
    if (!s_ready) return 0;
    lock();
    if (s_newsN)
    {
        copy(who, s_news[0].who, whoSize);
        copy(title, s_news[0].title, titleSize);
        copy(sub, s_news[0].sub, subSize);
        *avatar = s_news[0].avatar;
        memmove(s_news, s_news + 1, sizeof(SNews) * (s_newsN - 1));
        s_newsN--;
        ok = 1;
    }
    unlock();
    return ok;
}

// ---- The screen ----
enum { T_INBOX = SOC_INBOX, T_REQ = SOC_REQ, T_FRIENDS = SOC_FRIENDS, T_ONLINE = SOC_ONLINE, T_CHAT = SOC_CHAT, T_RANK = SOC_RANK, T_SEARCH = SOC_SEARCH,
       T_COUNT = SOC_COUNT };
static const char *const s_tabNames[T_COUNT] = { "Bandeja", "Solicitudes", "Amigos", "En l\xC3\xAD" "nea", "Chat general", "Ranking", "Buscar" };
static int s_tab = T_ONLINE, s_sel[T_COUNT], s_side;   // s_side: Amigos' right column (the requests, the suggestions) chosen
static int s_wantTab = -1;                             // SocialWantTab's, for the next opening
static int s_inConv, s_chip, s_unreadOnly, s_rankSel;  // s_inConv: the conversation chosen (its quick replies and writing)
static int s_profOpen;                                 // a player's profile over the page
static WCHAR s_kbW[DM_LEN + 1];
static XOVERLAPPED s_kbOv;
static int s_kb;                                       // 1 a message, 2 a name to look for, 3 a name to add
static float s_tabX;
#define QUICK_N 5
static const char *const s_quick[QUICK_N] = { "\xC2\xA1Voy!", "Dame 5 min", "\xC2\xBFRevancha?", "Jajaja", "\xC2\xA1" "Entra a mi sala!" };
static const char *const s_rankNames[4] = { "Semana", "Total", "M\xC3\xA1s jugados", "Xbox 360" };
static int s_x3List, s_x3All;   // the Xbox 360 chip: its players (else its games), all time (else this week)
// The ranking shown now as read_rank's kind; and whether it lists games (s_top), else players (s_rank).
static int rank_kind(void) { return s_rankSel == 3 ? 3 + s_x3All * 2 + s_x3List : s_rankSel; }
static int rank_games(void) { return s_rankSel == 2 || (s_rankSel == 3 && !s_x3List); }

static int linked(void)
{
    AccountInfo acc;
    AccountGet(&acc);
    return acc.linked;
}

static void tab_enter(int t)
{
    if (s_tab == T_CHAT && t != T_CHAT) ChatScreenClose();
    if (t == T_CHAT && s_tab != T_CHAT) ChatScreenOpen();
    s_tab = t;
    s_side = 0;
    s_inConv = 0;
    if (t == T_FRIENDS || t == T_REQ) { job(J_FRIENDS, NULL, 0, NULL); job(J_SUGGEST, NULL, 0, NULL); }
    if (t == T_RANK) job(J_RANK, NULL, rank_kind(), NULL);
    if (t == T_INBOX || t == T_REQ) SetEvent(s_wake);
}

void SocialScreenOpen(void)
{
    SocialStart();
    InterlockedExchange(&s_open, 1);
    InterlockedExchange(&s_pollNow, 1);
    s_profOpen = 0;
    s_kb = 0;
    if (s_wantTab >= 0)
    {
        // a tile of the home's chose it
        const int t = s_wantTab;
        s_wantTab = -1;
        if (s_tab == T_CHAT && t == T_CHAT) ChatScreenOpen();
        tab_enter(t);
    }
    // on the inbox when something waits there, else where it was left
    else if (linked() && SocialPending())
    {
        int k, unread = 0;
        lock();
        for (k = 0; k < s_convN; k++) unread += s_conv[k].unread;
        unlock();
        tab_enter(unread ? T_INBOX : T_REQ);
    }
    else
    {
        if (s_tab == T_CHAT) ChatScreenOpen();
        tab_enter(s_tab);
    }
    SetEvent(s_wake);
}

void SocialSetIdle(int idle) { InterlockedExchange(&s_idle, idle ? 1 : 0); }
void SocialSetQuiet(int quiet) { InterlockedExchange(&s_quiet, quiet ? 1 : 0); }

void SocialWantTab(int tab) { s_wantTab = tab >= 0 && tab < T_COUNT ? tab : -1; }

void SocialCounts(int *unread, int *requests, int *friendsOn, int *friends)
{
    int k;
    *unread = *requests = 0;
    *friendsOn = *friends = -1;
    if (!s_ready || !linked()) return;
    lock();
    for (k = 0; k < s_convN; k++) *unread += s_conv[k].unread;
    for (k = 0; k < s_pingUnreadN; k++) *unread += s_pingUnread[k].n;
    *requests = s_reqN;
    if (s_fonOk)
    {
        // (the ping's: every 90 s, no read of its own)
        *friends = s_fonN;
        for (*friendsOn = 0, k = 0; k < s_fonN; k++) *friendsOn += s_fon[k].online;
    }
    else if (s_friendOk)
    {
        *friends = s_friendN;
        for (*friendsOn = 0, k = 0; k < s_friendN; k++) *friendsOn += s_friend[k].online;
    }
    unlock();
}

void SocialScreenClose(void)
{
    if (s_tab == T_CHAT) ChatScreenClose();
    InterlockedExchange(&s_open, 0);
    lock();
    s_with[0] = 0;
    unlock();
    s_inConv = 0;
}

static void open_conv(const char *name)
{
    lock();
    if (_stricmp(s_with, name)) { copy(s_with, name, sizeof(s_with)); s_msgN = 0; }
    unlock();
    s_inConv = 1;
    s_chip = 0;
    SetEvent(s_wake);
}

// "En línea"'s players (ll_screens.cpp): 1 a friend, 2 asked (this session), 0 neither.
static char s_asked[16][24];
static int s_askedN;
int SocialFriendState(const char *name)
{
    int k, r = 0;
    lock();
    for (k = 0; k < s_friendN && !r; k++) if (!_stricmp(s_friend[k].name, name)) r = 1;
    for (k = 0; k < s_fonN && !r; k++) if (!_stricmp(s_fon[k].name, name)) r = 1;
    unlock();
    for (k = 0; k < s_askedN && !r; k++) if (!_stricmp(s_asked[k], name)) r = 2;
    return r;
}

void SocialAddFriend(const char *name)
{
    if (SocialFriendState(name)) return;
    if (s_askedN < 16) copy(s_asked[s_askedN++], name, sizeof(s_asked[0]));
    job(J_FRIEND, name, 1, NULL);
}

void SocialOpenChat(const char *name) { s_tab = T_INBOX; open_conv(name); }

static void profile_open(const char *name)
{
    lock();
    copy(s_profName, name, sizeof(s_profName));
    memset(&s_prof, 0, sizeof(s_prof));
    unlock();
    s_profOpen = 1;
    job(J_STATS, name, 0, NULL);
}

static void keyboard(int what, const WCHAR *title, const WCHAR *desc)
{
    memset(&s_kbOv, 0, sizeof(s_kbOv));
    s_kbW[0] = 0;
    if (XShowKeyboardUI(0, VKBD_DEFAULT, L"", title, desc, s_kbW, what == 1 ? DM_LEN + 1 : 17, &s_kbOv) == ERROR_IO_PENDING) s_kb = what;
}

// A message to the conversation open (shown at once as sending).
static void send_dm(const char *text)
{
    char with[24];
    if (!text[0]) return;
    lock();
    copy(with, s_with, sizeof(with));
    if (with[0] && s_msgN < MSG_MAX)
    {
        SMsg *m = &s_msg[s_msgN++];
        memset(m, 0, sizeof(*m));
        m->mine = 1;
        m->state = -1;   // (sending)
        copy(m->text, text, sizeof(m->text));
        m->at = GetTickCount();
    }
    unlock();
    if (with[0]) job(J_DM, with, 0, text);
}

// The players of the current list (the inbox's conversations filtered, the friends, ...): their count.
static int conv_list(int *idx)
{
    int k, n = 0;
    for (k = 0; k < s_convN; k++)
        if (!s_unreadOnly || s_conv[k].unread) idx[n++] = k;
    return n;
}

static int move_sel(int sel, int n, WORD b)
{
    if ((b & XINPUT_GAMEPAD_DPAD_DOWN) && sel + 1 < n) sel++;
    if ((b & XINPUT_GAMEPAD_DPAD_UP) && sel > 0) sel--;
    if (sel >= n) sel = n > 0 ? n - 1 : 0;
    return sel;
}

static int profile_input(WORD b)
{
    char name[24];
    int fr;
    lock();
    copy(name, s_profName, sizeof(name));
    fr = s_prof.ok == 1 ? s_prof.isFriend : -1;
    unlock();
    if (b & XINPUT_GAMEPAD_B) { s_profOpen = 0; return 1; }
    if (b & XINPUT_GAMEPAD_X) { s_profOpen = 0; s_tab = T_INBOX; open_conv(name); return 0; }
    if ((b & XINPUT_GAMEPAD_Y) && fr >= 0) job(J_FRIEND, name, fr ? 0 : 1, NULL);
    return 0;
}

// LT / RT pressed this frame: -1 / +1 (the triggers are analogue: UiInputPoll reads the buttons only).
static int trig_edge(void)
{
    static int was;
    XINPUT_STATE st;
    int now = 0, edge;
    if (XInputGetState(0, &st) == ERROR_SUCCESS)
        now = st.Gamepad.bRightTrigger > 120 ? 1 : st.Gamepad.bLeftTrigger > 120 ? -1 : 0;
    edge = now && now != was ? now : 0;
    was = now;
    return edge;
}

int SocialScreenInput(WORD b)
{
    int idx[CONV_MAX], n;
    const int trig = trig_edge();
    char name[24];
    if (s_kb)
    {
        int what = s_kb;
        if (!XHasOverlappedIoCompleted(&s_kbOv)) return 0;
        s_kb = 0;
        if (XGetOverlappedExtendedError(&s_kbOv) == ERROR_SUCCESS && s_kbW[0])
        {
            char text[DM_LEN * 4 + 1];
            WideCharToMultiByte(CP_UTF8, 0, s_kbW, -1, text, sizeof(text), NULL, NULL);
            if (what == 1) send_dm(text);
            else if (what == 2) profile_open(text);
            else job(J_FRIEND, text, 1, NULL);
        }
        return 0;
    }
    if (s_profOpen) return profile_input(b);
    if (b & (XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_RIGHT_SHOULDER))
    {
        tab_enter((s_tab + ((b & XINPUT_GAMEPAD_RIGHT_SHOULDER) ? 1 : T_COUNT - 1)) % T_COUNT);
        xb_audio_ui_sound(XB_SFX_TAB);
        return 0;
    }
    if (s_tab == T_ONLINE) return OnlineTabInput(b);
    if (s_tab == T_CHAT)
    {
        // the general chat (ll_chat.cpp): its B leaves the page, its popups' B closes them
        const int r = ChatScreenInput(b);
        if (r == CHAT_BACK) return 0;
        if (r == CHAT_LINK) { OnlineOpenAccount(0); return 1; }
        return (b & XINPUT_GAMEPAD_B) ? 1 : 0;
    }
    if (!linked())
    {
        if (b & XINPUT_GAMEPAD_A) OnlineOpenAccount(0);
        return 0;
    }
    switch (s_tab)
    {
    case T_INBOX:
        if (s_inConv)
        {
            if (b & XINPUT_GAMEPAD_B) { s_inConv = 0; lock(); s_with[0] = 0; unlock(); return 1; }
            if ((b & XINPUT_GAMEPAD_DPAD_RIGHT) && s_chip + 1 < QUICK_N) s_chip++;
            if ((b & XINPUT_GAMEPAD_DPAD_LEFT) && s_chip > 0) s_chip--;
            if (b & XINPUT_GAMEPAD_A) send_dm(L(s_quick[s_chip]));
            if (b & XINPUT_GAMEPAD_X) keyboard(1, L"LAIKA Online", L"Tu mensaje");
            if (b & XINPUT_GAMEPAD_Y) { if (!LaunchLaika64()) Toast("LAIKA 64 no est\xC3\xA1 en la biblioteca"); }
            return 0;
        }
        if (trig) { s_unreadOnly = !s_unreadOnly; s_sel[T_INBOX] = 0; }
        lock();
        n = conv_list(idx);
        s_sel[T_INBOX] = move_sel(s_sel[T_INBOX], n, b);
        name[0] = 0;
        if (n) copy(name, s_conv[idx[s_sel[T_INBOX]]].name, sizeof(name));
        unlock();
        if ((b & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_X)) && name[0]) open_conv(name);
        if ((b & XINPUT_GAMEPAD_Y) && name[0]) profile_open(name);
        return 0;
    case T_REQ:
    {
        // the requests, then the suggestions under them
        int r, sug;
        lock();
        r = s_reqN;
        sug = s_sugN;
        s_sel[T_REQ] = move_sel(s_sel[T_REQ], r + sug, b);
        name[0] = 0;
        if (s_sel[T_REQ] < r) copy(name, s_req[s_sel[T_REQ]].name, sizeof(name));
        else if (s_sel[T_REQ] - r < sug) copy(name, s_sug[s_sel[T_REQ] - r].name, sizeof(name));
        unlock();
        if (!name[0]) return 0;
        if (s_sel[T_REQ] < r)
        {
            if (b & XINPUT_GAMEPAD_A) job(J_ANSWER, name, 1, NULL);
            if (b & XINPUT_GAMEPAD_X) job(J_ANSWER, name, 0, NULL);
        }
        else if (b & XINPUT_GAMEPAD_A) job(J_FRIEND, name, 1, NULL);
        if (b & XINPUT_GAMEPAD_Y) profile_open(name);
        return 0;
    }
    case T_FRIENDS:
        if (b & XINPUT_GAMEPAD_START) { keyboard(3, L"Agregar un amigo", L"Nombre del jugador"); return 0; }
        lock();
        n = s_friendN;
        s_sel[T_FRIENDS] = move_sel(s_sel[T_FRIENDS], n, b);
        name[0] = 0;
        if (n) copy(name, s_friend[s_sel[T_FRIENDS]].name, sizeof(name));
        unlock();
        if ((b & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_X)) && name[0]) { s_tab = T_INBOX; open_conv(name); }
        if ((b & XINPUT_GAMEPAD_Y) && name[0]) profile_open(name);
        return 0;
    case T_RANK:
        if (trig)
        {
            s_rankSel = (s_rankSel + (trig > 0 ? 1 : 3)) % 4;
            s_sel[T_RANK] = 0;
            job(J_RANK, NULL, rank_kind(), NULL);
            return 0;
        }
        if (s_rankSel == 3 && (b & (XINPUT_GAMEPAD_X | XINPUT_GAMEPAD_Y)))
        {
            // Xbox 360: X its games / its players, Y this week / all time
            if (b & XINPUT_GAMEPAD_X) s_x3List = !s_x3List;
            if (b & XINPUT_GAMEPAD_Y) s_x3All = !s_x3All;
            s_sel[T_RANK] = 0;
            job(J_RANK, NULL, rank_kind(), NULL);
            return 0;
        }
        lock();
        n = rank_games() ? s_topN : s_rankN;
        s_sel[T_RANK] = move_sel(s_sel[T_RANK], n, b);
        name[0] = 0;
        if (!rank_games() && n) copy(name, s_rank[s_sel[T_RANK]].name, sizeof(name));
        unlock();
        if ((b & XINPUT_GAMEPAD_A) && name[0]) profile_open(name);
        if ((b & XINPUT_GAMEPAD_X) && name[0] && s_rankSel != 3) { s_tab = T_INBOX; open_conv(name); }
        return 0;
    case T_SEARCH:
        if (b & XINPUT_GAMEPAD_A) keyboard(2, L"Buscar jugador", L"Nombre del jugador");
        return 0;
    }
    return 0;
}

// ---- Drawing ----
#define TOP 140.0f
#define BOTTOM 650.0f

// "HH:MM" today, "Ayer", else the day and month (seconds ago, `at` when they were read).
static void when(int ago, DWORD at, char *out, int size)
{
    SYSTEMTIME now, st;
    FILETIME ft;
    ULARGE_INTEGER u;
    const int secs = ago + (int)((GetTickCount() - at) / 1000);
    GetLocalTime(&now);
    SystemTimeToFileTime(&now, &ft);
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    u.QuadPart -= (ULONGLONG)(secs > 0 ? secs : 0) * 10000000ull;
    ft.dwLowDateTime = u.LowPart;
    ft.dwHighDateTime = u.HighPart;
    FileTimeToSystemTime(&ft, &st);
    if (st.wDay == now.wDay && secs < 86400) _snprintf(out, size - 1, "%02d:%02d", st.wHour, st.wMinute);
    else if (secs < 2 * 86400) _snprintf(out, size - 1, "%s", L("Ayer"));
    else _snprintf(out, size - 1, "%d/%d", st.wDay, st.wMonth);
    out[size - 1] = 0;
}

static void count_pill(float x, float cy, int n, D3DCOLOR col)
{
    char t[8];
    float w;
    _snprintf(t, sizeof(t) - 1, n > 99 ? "99+" : "%d", n);
    t[sizeof(t) - 1] = 0;
    w = UiTextWidth(UI_BOLD, 11, t) + 12;
    if (w < 20) w = 20;
    UiRoundRect(x, cy - 10, w, 20, 10, col, col);
    UiText(UI_BOLD, 11, x + w * 0.5f, cy, COL_TEXT, t, UI_CENTER);
}

static void draw_tabs(void)
{
    static const D3DCOLOR blue = D3DCOLOR_ARGB(255, 70, 160, 255), pink = D3DCOLOR_ARGB(255, 255, 92, 130), navy = D3DCOLOR_ARGB(255, 40, 70, 120);
    static OnlineState on;
    float w[T_COUNT], x, total = 0;
    int cnt[T_COUNT], k, unread = 0;
    OnlineGet(&on);
    lock();
    for (k = 0; k < s_convN; k++) unread += s_conv[k].unread;
    for (k = 0; k < s_pingUnreadN; k++) unread += s_pingUnread[k].n;
    cnt[T_INBOX] = unread;
    cnt[T_REQ] = s_reqN;
    cnt[T_FRIENDS] = s_friendOk ? s_friendN : 0;
    unlock();
    cnt[T_ONLINE] = on.ok ? on.online : 0;
    cnt[T_CHAT] = cnt[T_RANK] = cnt[T_SEARCH] = 0;
    if (!linked()) cnt[T_INBOX] = cnt[T_REQ] = cnt[T_FRIENDS] = 0;
    for (k = 0; k < T_COUNT; k++)
    {
        w[k] = UiTextWidth(k == s_tab ? UI_BOLD : UI_REGULAR, 17, s_tabNames[k]) + (cnt[k] ? 30 : 0);
        total += w[k] + (k ? 36 : 0);
    }
    x = (UI_WIDTH - total) * 0.5f;
    for (k = 0; k < T_COUNT; k++)
    {
        const float tw = UiText(k == s_tab ? UI_BOLD : UI_REGULAR, 17, x, 100, k == s_tab ? COL_TEXT : COL_DIM, s_tabNames[k], UI_LEFT);
        if (cnt[k]) count_pill(x + tw + 8, 100, cnt[k], k == T_REQ ? pink : k == T_INBOX ? blue : navy);
        if (k == s_tab)
        {
            float gx = x, gy = 118, gw = w[k], gh = 3;
            GlideRect(0x50C1, &gx, &gy, &gw, &gh);
            UiRoundRect(gx, gy, gw, gh, 1.5f, blue, blue);
        }
        x += w[k] + 36;
    }
    (void)s_tabX;
    UiRect(48, 130, UI_WIDTH - 96, 1, D3DCOLOR_ARGB(40, 255, 255, 255));
}

// A player's row: the avatar (its dot: green playing, blue online, grey not), the name and country, a line under it.
static void player_row(float x, float y, float w, float h, int sel, const char *name, const char *country, int avatar, int online, const char *line,
                       D3DCOLOR lineCol)
{
    char fit[96];
    float nw;
    if (sel) DrawSelectRow(x, y, w, h);
    LLAvatar(x + 30, y + h * 0.5f, 18, avatar, name);
    if (online >= 0)
        UiCircle(x + 43, y + h * 0.5f + 13, 5, online == 2 ? COL_GREEN : online ? D3DCOLOR_ARGB(255, 70, 160, 255) : D3DCOLOR_ARGB(255, 90, 92, 105));
    nw = UiText(UI_BOLD, 15, x + 60, y + h * 0.5f - 9, LLAvatarPremium(avatar) ? D3DCOLOR_ARGB(255, 255, 120, 205) : COL_TEXT, name, UI_LEFT);
    if (country && country[0]) UiText(UI_BOLD, 11, x + 68 + nw, y + h * 0.5f - 9, COL_DIM, country, UI_LEFT);
    if (line && line[0])
    {
        UiTextFit(UI_REGULAR, 13, w - 80, line, fit, sizeof(fit));
        UiText(UI_REGULAR, 13, x + 60, y + h * 0.5f + 11, lineCol, fit, UI_LEFT);
    }
}

static void empty_note(float cx, float cy, const char *t) { UiText(UI_REGULAR, 15, cx, cy, COL_DIM, t, UI_CENTER); }

static void draw_inbox(void)
{
    const float lx = 48, lw = 470, rx = lx + lw + 16, rw = UI_WIDTH - 48 - rx;
    int idx[CONV_MAX], n, k, first;
    char t[96];
    lock();
    n = conv_list(idx);
    if (s_sel[T_INBOX] >= n) s_sel[T_INBOX] = n ? n - 1 : 0;
    UiPanel(lx, TOP, lw, BOTTOM - TOP, 16);
    UiText(UI_BOLD, 16, lx + 20, TOP + 24, COL_TEXT, "Conversaciones", UI_LEFT);
    {
        const char *a = L("Todos"), *b = L("No le\xC3\xAD" "dos");
        const float bw = UiTextWidth(UI_BOLD, 12, b) + 20, aw = UiTextWidth(UI_BOLD, 12, a) + 20, bx = lx + lw - 16 - bw, ax = bx - 6 - aw;
        UiRoundRect(s_unreadOnly ? bx : ax, TOP + 13, s_unreadOnly ? bw : aw, 22, 11, D3DCOLOR_ARGB(255, 36, 60, 100), D3DCOLOR_ARGB(255, 36, 60, 100));
        UiText(UI_BOLD, 12, ax + aw * 0.5f, TOP + 24, s_unreadOnly ? COL_DIM : COL_TEXT, a, UI_CENTER);
        UiText(UI_BOLD, 12, bx + bw * 0.5f, TOP + 24, s_unreadOnly ? COL_TEXT : COL_DIM, b, UI_CENTER);
        UiText(UI_BOLD, 10, ax - 8, TOP + 24, COL_DIM, "LT/RT", UI_RIGHT);
    }
    first = s_sel[T_INBOX] > 5 ? s_sel[T_INBOX] - 5 : 0;
    for (k = first; k < n && k < first + 7; k++)
    {
        const SConv *c = &s_conv[idx[k]];
        const float y = TOP + 48 + (k - first) * 64;
        char line[DM_LEN * 2 + 8];
        _snprintf(line, sizeof(line) - 1, c->mine ? L("T\xC3\xBA: %s") : "%s", c->text);
        line[sizeof(line) - 1] = 0;
        player_row(lx + 10, y, lw - 20, 58, k == s_sel[T_INBOX] && !s_inConv, c->name, c->country, c->avatar, c->online ? (c->status[0] ? 2 : 1) : 0, line,
                   c->unread ? COL_TEXT : COL_DIM);
        when(c->ago, c->at, t, sizeof(t));
        UiText(c->unread ? UI_BOLD : UI_REGULAR, 12, lx + lw - 22, y + 20, c->unread ? D3DCOLOR_ARGB(255, 70, 160, 255) : COL_DIM, t, UI_RIGHT);
        if (c->unread) count_pill(lx + lw - 44, y + 40, c->unread, D3DCOLOR_ARGB(255, 70, 160, 255));
    }
    if (!n) empty_note(lx + lw * 0.5f, (TOP + BOTTOM) * 0.5f, !s_convOk ? L("Leyendo" UI_CH_ELLIPSIS) : s_unreadOnly ? L("No tienes mensajes sin leer")
                       : L("A\xC3\xBAn no tienes conversaciones"));
    // the conversation: the chosen one's (open, or a look at it)
    UiPanel(rx, TOP, rw, BOTTOM - TOP, 16);
    {
        const SConv *c = n ? &s_conv[idx[s_sel[T_INBOX]]] : NULL;
        const int open = s_inConv && s_with[0];
        char who[24];
        int avatar = 0, online = 0;
        char status[44] = "";
        copy(who, open ? s_with : c ? c->name : "", sizeof(who));
        for (k = 0; k < s_convN; k++)
            if (!_stricmp(s_conv[k].name, who)) { avatar = s_conv[k].avatar; online = s_conv[k].online; copy(status, s_conv[k].status, sizeof(status)); }
        if (!who[0]) empty_note(rx + rw * 0.5f, (TOP + BOTTOM) * 0.5f, L("Elige una conversaci\xC3\xB3n o escribe a un amigo desde Amigos"));
        else
        {
            float y;
            LLAvatar(rx + 40, TOP + 38, 22, avatar, who);
            if (online) UiCircle(rx + 55, TOP + 52, 5, status[0] ? COL_GREEN : D3DCOLOR_ARGB(255, 70, 160, 255));
            UiText(UI_BOLD, 19, rx + 74, TOP + 28, COL_TEXT, who, UI_LEFT);
            UiText(UI_REGULAR, 13, rx + 74, TOP + 51, status[0] ? COL_GREEN : COL_DIM, status[0] ? status : online ? L("En l\xC3\xAD" "nea") : L("Desconectado"), UI_LEFT);
            if (open && online)
            {
                const char *j = L("Abrir LAIKA 64 y unirse");
                const float bw = UiTextWidth(UI_BOLD, 13, j) + 46, bx = rx + rw - 18 - bw;
                UiRoundRect(bx, TOP + 24, bw, 28, 14, D3DCOLOR_ARGB(255, 40, 44, 58), D3DCOLOR_ARGB(255, 40, 44, 58));
                UiCircle(bx + 16, TOP + 38, 10, D3DCOLOR_ARGB(255, 240, 190, 40));
                UiText(UI_BOLD, 11, bx + 16, TOP + 38, COL_TEXT, "Y", UI_CENTER);
                UiText(UI_BOLD, 13, bx + 32, TOP + 38, COL_TEXT, j, UI_LEFT);
            }
            UiRect(rx + 18, TOP + 74, rw - 36, 1, D3DCOLOR_ARGB(40, 255, 255, 255));
            if (!open) empty_note(rx + rw * 0.5f, (TOP + BOTTOM) * 0.5f, L("A: abrir la conversaci\xC3\xB3n"));
            else
            {
                // the messages, the newest at the foot over the quick replies and the line to write
                y = BOTTOM - 112;
                for (k = s_msgN - 1; k >= 0; k--)
                {
                    const SMsg *m = &s_msg[k];
                    char fit[DM_LEN * 2];
                    float w;
                    UiTextFit(UI_REGULAR, 15, rw - 200, m->text, fit, sizeof(fit));
                    w = UiTextWidth(UI_REGULAR, 15, fit) + 30;
                    y -= 48;
                    if (y < TOP + 84) break;
                    if (m->mine)
                    {
                        const D3DCOLOR bc = D3DCOLOR_ARGB(255, 50, 120, 210);
                        UiRoundRect(rx + rw - 20 - w, y, w, 38, 16, bc, bc);
                        UiText(UI_REGULAR, 15, rx + rw - 20 - w + 15, y + 19, COL_TEXT, fit, UI_LEFT);
                        if (m->state < 0) strcpy(t, L("Enviando" UI_CH_ELLIPSIS));
                        else
                        {
                            when(m->ago, m->at, t, sizeof(t));
                            if (m->state == 2) { strncat(t, "  " UI_CH_MIDDOT "  ", sizeof(t) - strlen(t) - 1); strncat(t, L("Visto"), sizeof(t) - strlen(t) - 1); }
                        }
                        UiText(UI_REGULAR, 11, rx + rw - 28 - w, y + 19, m->state == 2 ? D3DCOLOR_ARGB(255, 70, 160, 255) : COL_DIM, t, UI_RIGHT);
                    }
                    else
                    {
                        UiRoundRect(rx + 20, y, w, 38, 16, D3DCOLOR_ARGB(255, 40, 44, 58), D3DCOLOR_ARGB(255, 40, 44, 58));
                        UiText(UI_REGULAR, 15, rx + 35, y + 19, COL_TEXT, fit, UI_LEFT);
                        when(m->ago, m->at, t, sizeof(t));
                        UiText(UI_REGULAR, 11, rx + 28 + w, y + 19, COL_DIM, t, UI_LEFT);
                    }
                }
                if (!s_msgN) empty_note(rx + rw * 0.5f, (TOP + BOTTOM) * 0.5f - 40, L("Leyendo" UI_CH_ELLIPSIS));
                {
                    float x = rx + 20;
                    for (k = 0; k < QUICK_N; k++)
                    {
                        const char *q = L(s_quick[k]);
                        const float qw = UiTextWidth(UI_BOLD, 13, q) + 26;
                        UiRoundRect(x, BOTTOM - 102, qw, 28, 14, k == s_chip ? D3DCOLOR_ARGB(255, 50, 120, 210) : D3DCOLOR_ARGB(255, 36, 40, 56),
                                    k == s_chip ? D3DCOLOR_ARGB(255, 50, 120, 210) : D3DCOLOR_ARGB(255, 36, 40, 56));
                        UiText(UI_BOLD, 13, x + qw * 0.5f, BOTTOM - 88, COL_TEXT, q, UI_CENTER);
                        x += qw + 8;
                    }
                }
                UiRoundRect(rx + 20, BOTTOM - 62, rw - 40, 42, 21, D3DCOLOR_ARGB(255, 28, 32, 44), D3DCOLOR_ARGB(255, 28, 32, 44));
                UiRoundRing(rx + 20, BOTTOM - 62, rw - 40, 42, 21, 1, D3DCOLOR_ARGB(70, 255, 255, 255));
                _snprintf(t, sizeof(t) - 1, L("Escribe a %s" UI_CH_ELLIPSIS "   (X)"), who);
                t[sizeof(t) - 1] = 0;
                UiText(UI_REGULAR, 15, rx + 40, BOTTOM - 41, COL_DIM, t, UI_LEFT);
            }
        }
    }
    unlock();
}

static void draw_requests(int compact, float x, float y, float w, float h)
{
    char t[96];
    int k, r = s_reqN, sel = compact ? -1 : s_sel[T_REQ];
    float yy = y + 48;
    UiPanel(x, y, w, h, 16);
    UiText(UI_BOLD, 16, x + 20, y + 24, COL_TEXT, "Solicitudes", UI_LEFT);
    if (r) count_pill(x + 30 + UiTextWidth(UI_BOLD, 16, L("Solicitudes")), y + 24, r, D3DCOLOR_ARGB(255, 255, 92, 130));
    for (k = 0; k < r && yy + 56 <= y + h - (compact ? 4 : 150); k++, yy += 60)
    {
        if (s_req[k].n) _snprintf(t, sizeof(t) - 1, s_req[k].n == 1 ? L("1 partida juntos") : L("%d partidas juntos"), s_req[k].n);
        else _snprintf(t, sizeof(t) - 1, "%s", L("Quiere ser tu amigo"));
        t[sizeof(t) - 1] = 0;
        player_row(x + 10, yy, w - 20, 54, k == sel, s_req[k].name, s_req[k].country, s_req[k].avatar, -1, t, COL_DIM);
        if (!compact && k == sel) UiText(UI_BOLD, 13, x + w - 24, yy + 27, COL_DIM, L("A Aceptar    X Rechazar    Y Perfil"), UI_RIGHT);
    }
    if (!r) UiText(UI_REGULAR, 14, x + 20, y + 64, COL_DIM, s_reqOk ? L("Nadie te ha pedido amistad") : L("Leyendo" UI_CH_ELLIPSIS), UI_LEFT);
    if (compact) return;
    // the suggestions: played with, not friends
    yy = y + h - 140;
    UiText(UI_BOLD, 13, x + 20, yy, COL_DIM, "Sugeridos: jugaron contigo", UI_LEFT);
    for (k = 0; k < s_sugN && k < 2; k++)
    {
        _snprintf(t, sizeof(t) - 1, s_sug[k].n == 1 ? L("1 partida juntos") : L("%d partidas juntos"), s_sug[k].n);
        t[sizeof(t) - 1] = 0;
        player_row(x + 10, yy + 16 + k * 60, w - 20, 54, r + k == sel, s_sug[k].name, s_sug[k].country, s_sug[k].avatar, s_sug[k].online, t, COL_DIM);
        if (r + k == sel) UiText(UI_BOLD, 13, x + w - 24, yy + 43 + k * 60, COL_DIM, L("A Agregar    Y Perfil"), UI_RIGHT);
    }
    if (!s_sugN) UiText(UI_REGULAR, 13, x + 20, yy + 30, COL_DIM, "Juega en salas de LAIKA 64 para ver sugerencias", UI_LEFT);
}

static void draw_friends(void)
{
    const float lx = 48, lw = 700, rx = lx + lw + 16, rw = UI_WIDTH - 48 - rx;
    char t[96];
    int k, first, on = 0;
    lock();
    for (k = 0; k < s_friendN; k++) on += s_friend[k].online;
    if (s_sel[T_FRIENDS] >= s_friendN) s_sel[T_FRIENDS] = s_friendN ? s_friendN - 1 : 0;
    UiPanel(lx, TOP, lw, BOTTOM - TOP, 16);
    UiText(UI_BOLD, 16, lx + 20, TOP + 24, COL_TEXT, "Amigos", UI_LEFT);
    _snprintf(t, sizeof(t) - 1, L("%d en l\xC3\xAD" "nea de %d"), on, s_friendN);
    t[sizeof(t) - 1] = 0;
    UiText(UI_BOLD, 13, lx + lw - 20, TOP + 24, COL_DIM, t, UI_RIGHT);
    first = s_sel[T_FRIENDS] > 6 ? s_sel[T_FRIENDS] - 6 : 0;
    for (k = first; k < s_friendN && k < first + 8; k++)
    {
        const SUser *u = &s_friend[k];
        const float y = TOP + 46 + (k - first) * 58;
        player_row(lx + 10, y, lw - 20, 54, k == s_sel[T_FRIENDS], u->name, u->country, u->avatar, u->online ? (u->status[0] ? 2 : 1) : 0,
                   u->online ? (u->status[0] ? u->status : L("En l\xC3\xAD" "nea")) : L("Desconectado"), u->online && u->status[0] ? COL_GREEN : COL_DIM);
        if (k == s_sel[T_FRIENDS]) UiText(UI_BOLD, 13, lx + lw - 24, y + 27, COL_DIM, L("X Mensaje    Y Perfil"), UI_RIGHT);
    }
    if (!s_friendN) empty_note(lx + lw * 0.5f, (TOP + BOTTOM) * 0.5f, s_friendOk ? L("A\xC3\xBAn no tienes amigos: START para agregar uno") : L("Leyendo" UI_CH_ELLIPSIS));
    draw_requests(1, rx, TOP, rw, 236);
    // adding one by name
    UiPanel(rx, TOP + 252, rw, BOTTOM - TOP - 252, 16);
    UiText(UI_BOLD, 16, rx + 20, TOP + 276, COL_TEXT, "Agregar un amigo", UI_LEFT);
    UiRoundRect(rx + 20, TOP + 298, rw - 40, 40, 20, D3DCOLOR_ARGB(255, 28, 32, 44), D3DCOLOR_ARGB(255, 28, 32, 44));
    UiRoundRing(rx + 20, TOP + 298, rw - 40, 40, 20, 2, D3DCOLOR_ARGB(255, 70, 160, 255));
    UiText(UI_REGULAR, 15, rx + 40, TOP + 318, COL_DIM, "Nombre del jugador" UI_CH_ELLIPSIS, UI_LEFT);
    UiText(UI_BOLD, 11, rx + rw - 40, TOP + 318, COL_DIM, "START", UI_RIGHT);
    UiText(UI_REGULAR, 13, rx + 20, TOP + 362, COL_DIM, "Le llega una solicitud; cuando acepte, ser\xC3\xA1n amigos.", UI_LEFT);
    unlock();
}

// A ranking's time: "13 min", "2 h", "2 h 15 min".
static void rank_time(int minutes, char *out, int size)
{
    if (minutes < 60) _snprintf(out, size - 1, L("%d min"), minutes);
    else if (minutes % 60 == 0) _snprintf(out, size - 1, L("%d h"), minutes / 60);
    else _snprintf(out, size - 1, L("%d h %d min"), minutes / 60, minutes % 60);
    out[size - 1] = 0;
}

static void draw_rank(void)
{
    static const D3DCOLOR medal[3] = { D3DCOLOR_ARGB(255, 240, 196, 70), D3DCOLOR_ARGB(255, 205, 210, 222), D3DCOLOR_ARGB(255, 210, 140, 80) };
    AccountInfo acc;
    char t[96], fit[96];
    int k, n, first;
    float x;
    AccountGet(&acc);
    UiPanel(48, TOP, UI_WIDTH - 96, BOTTOM - TOP, 16);
    const int kind = rank_kind(), games = rank_games();
    UiText(UI_BOLD, 17, 68, TOP + 26, COL_TEXT,
           s_rankSel == 3 ? (s_x3List ? (s_x3All ? L("Jugadores con m\xC3\xA1s horas en Xbox 360") : L("Jugadores con m\xC3\xA1s horas en Xbox 360 esta semana"))
                                      : (s_x3All ? L("Juegos de Xbox 360 m\xC3\xA1s jugados") : L("Juegos de Xbox 360 m\xC3\xA1s jugados esta semana")))
           : s_rankSel == 2 ? L("Los juegos m\xC3\xA1s jugados en l\xC3\xAD" "nea este mes") : L("Jugadores con m\xC3\xA1s horas en l\xC3\xAD" "nea"), UI_LEFT);
    x = UI_WIDTH - 68;
    for (k = 3; k >= 0; k--)
    {
        const char *p = L(s_rankNames[k]);
        const float w = UiTextWidth(UI_BOLD, 13, p) + 22;
        x -= w;
        UiRoundRect(x, TOP + 14, w, 24, 12, k == s_rankSel ? D3DCOLOR_ARGB(255, 36, 60, 100) : D3DCOLOR_ARGB(255, 36, 40, 52),
                    k == s_rankSel ? D3DCOLOR_ARGB(255, 36, 60, 100) : D3DCOLOR_ARGB(255, 36, 40, 52));
        UiText(UI_BOLD, 13, x + w * 0.5f, TOP + 26, k == s_rankSel ? COL_TEXT : COL_DIM, p, UI_CENTER);
        x -= 6;
    }
    UiText(UI_BOLD, 10, x - 6, TOP + 26, COL_DIM, "LT/RT", UI_RIGHT);
    lock();
    n = s_rankKind == kind ? (games ? s_topN : s_rankN) : 0;
    if (s_sel[T_RANK] >= n) s_sel[T_RANK] = n ? n - 1 : 0;
    first = s_sel[T_RANK] > 5 ? s_sel[T_RANK] - 5 : 0;
    for (k = first; k < n && k < first + 7; k++)
    {
        const float y = TOP + 52 + (k - first) * 62;
        const int pos = games ? s_top[k].pos : s_rank[k].pos, me = games ? s_rankSel == 3 && s_top[k].mine > 0 : !_stricmp(s_rank[k].name, acc.name);
        const int sel = k == s_sel[T_RANK];
        const D3DCOLOR bg = me ? D3DCOLOR_ARGB(255, 30, 50, 86) : D3DCOLOR_ARGB(200, 30, 34, 46);
        UiRoundRect(60, y, UI_WIDTH - 120, 54, 12, bg, bg);
        if (sel) UiRoundRing(60, y, UI_WIDTH - 120, 54, 12, 2, AccentColor(255));
        else if (me) UiRoundRing(60, y, UI_WIDTH - 120, 54, 12, 1, D3DCOLOR_ARGB(255, 70, 140, 230));
        _snprintf(t, sizeof(t) - 1, "%d", pos);
        t[sizeof(t) - 1] = 0;
        if (pos >= 1 && pos <= 3) { UiCircle(89, y + 27, 15, medal[pos - 1]); UiText(UI_BOLD, 15, 89, y + 27, D3DCOLOR_ARGB(255, 30, 30, 30), t, UI_CENTER); }
        else UiText(UI_BOLD, 17, 89, y + 27, COL_DIM, t, UI_CENTER);
        if (games)
        {
            const float gx = s_rankSel == 3 ? 166 : 126;
            if (s_rankSel == 3 && !CoverDrawById(strtoul(s_top[k].title, NULL, 16), 124, y + 7, 30, 40, 3))
            {
                // an Xbox 360 game without its cover here: its box with the green band (as the library's)
                UiRoundRect(124, y + 7, 30, 40, 4, D3DCOLOR_ARGB(255, 52, 58, 72), D3DCOLOR_ARGB(255, 40, 44, 56));
                UiRect(124, y + 7, 30, 7, COL_X360);
            }
            UiTextFit(UI_BOLD, 16, UI_WIDTH - 460, s_top[k].game, fit, sizeof(fit));
            UiText(UI_BOLD, 16, gx, y + 18, COL_TEXT, fit, UI_LEFT);
            _snprintf(t, sizeof(t) - 1, s_top[k].players == 1 ? L("1 jugador") : L("%d jugadores"), s_top[k].players);
            t[sizeof(t) - 1] = 0;
            UiText(UI_REGULAR, 12, gx, y + 38, COL_DIM, t, UI_LEFT);
            if (s_top[k].mine > 0)
            {
                char mine[32];
                rank_time(s_top[k].mine, mine, sizeof(mine));
                _snprintf(t, sizeof(t) - 1, L("t\xC3\xBA: %s"), mine);
                t[sizeof(t) - 1] = 0;
                UiText(UI_REGULAR, 13, UI_WIDTH - 220, y + 27, D3DCOLOR_ARGB(255, 170, 200, 255), t, UI_RIGHT);
            }
            rank_time(s_top[k].minutes, t, sizeof(t));
        }
        else
        {
            const SRank *r = &s_rank[k];
            float nw;
            LLAvatar(136, y + 27, 17, r->avatar, r->name);
            if (r->online) UiCircle(148, y + 39, 5, COL_GREEN);
            nw = UiText(UI_BOLD, 16, 166, y + 18, COL_TEXT, r->name, UI_LEFT);
            if (me) UiText(UI_BOLD, 16, 172 + nw, y + 18, COL_DIM, L("(t\xC3\xBA)"), UI_LEFT);
            UiText(UI_BOLD, 11, 166, y + 38, COL_DIM, r->country, UI_LEFT);
            if (s_rankSel == 3 && r->top[0])
            {
                char top[96];
                _snprintf(top, sizeof(top) - 1, L("M\xC3\xA1s jugado: %s"), r->top);
                top[sizeof(top) - 1] = 0;
                UiTextFit(UI_REGULAR, 12, UI_WIDTH - 520, top, fit, sizeof(fit));
                UiText(UI_REGULAR, 12, 196, y + 38, COL_DIM, fit, UI_LEFT);
            }
            rank_time(s_rankSel == 0 ? r->value / 60 : r->value, t, sizeof(t));
        }
        t[sizeof(t) - 1] = 0;
        UiText(UI_BOLD, 18, UI_WIDTH - 80, y + 27, COL_TEXT, t, UI_RIGHT);
    }
    if (!n)
        empty_note(UI_WIDTH * 0.5f, (TOP + BOTTOM) * 0.5f, s_rankKind != kind ? L("Leyendo" UI_CH_ELLIPSIS)
                   : s_rankSel == 3 ? L("Todav\xC3\xAD" "a no hay horas: las mide el plugin de LAUNCH mientras juegas")
                   : s_rankSel == 0 ? L("Nadie ha jugado en l\xC3\xAD" "nea esta semana todav\xC3\xAD" "a: la semana empieza el lunes")
                   : L("Todav\xC3\xAD" "a no hay datos"));
    if (s_rankSel == 3 && s_rankKind == kind)
    {
        // the note under the list: where the hours come from (and this player's own, with the players)
        char mine[32];
        rank_time(s_x3Min, mine, sizeof(mine));
        if (s_x3List && s_x3Min) _snprintf(t, sizeof(t) - 1, s_x3Pos ? L("T\xC3\xBA: %s  " UI_CH_MIDDOT "  vas %d.\xC2\xBA") : L("T\xC3\xBA: %s"), mine, s_x3Pos);
        else _snprintf(t, sizeof(t) - 1, "%s", L("Cuentan las horas medidas por el plugin de LAUNCH en consolas con la cuenta vinculada"));
        t[sizeof(t) - 1] = 0;
        UiText(UI_REGULAR, 12, UI_WIDTH - 68, BOTTOM - 12, COL_DIM, t, UI_RIGHT);
    }
    if (s_rankSel == 0 && s_rankKind == 0)
    {
        if (s_weekPos) _snprintf(t, sizeof(t) - 1, L("Quedan %d d\xC3\xAD" "as  " UI_CH_MIDDOT "  vas %d.\xC2\xBA esta semana"), s_weekLeft, s_weekPos);
        else _snprintf(t, sizeof(t) - 1, L("Quedan %d d\xC3\xAD" "as  " UI_CH_MIDDOT "  juega en l\xC3\xAD" "nea para entrar"), s_weekLeft);
        t[sizeof(t) - 1] = 0;
        UiText(UI_REGULAR, 12, UI_WIDTH - 68, BOTTOM - 12, COL_DIM, t, UI_RIGHT);
    }
    unlock();
}

static void draw_search(void)
{
    UiPanel(48, TOP, UI_WIDTH - 96, BOTTOM - TOP, 16);
    UiText(UI_BOLD, 22, UI_WIDTH * 0.5f, TOP + 120, COL_TEXT, "Buscar un jugador de LAIKA 64", UI_CENTER);
    UiText(UI_REGULAR, 15, UI_WIDTH * 0.5f, TOP + 152, COL_DIM, "Escribe su nombre para ver su perfil, mandarle un mensaje o agregarlo.", UI_CENTER);
    UiRoundRect(UI_WIDTH * 0.5f - 300, TOP + 196, 600, 48, 24, D3DCOLOR_ARGB(255, 28, 32, 44), D3DCOLOR_ARGB(255, 28, 32, 44));
    UiRoundRing(UI_WIDTH * 0.5f - 300, TOP + 196, 600, 48, 24, 2, D3DCOLOR_ARGB(255, 70, 160, 255));
    UiText(UI_REGULAR, 16, UI_WIDTH * 0.5f - 276, TOP + 220, COL_DIM, "Nombre del jugador" UI_CH_ELLIPSIS, UI_LEFT);
    UiCircle(UI_WIDTH * 0.5f + 270, TOP + 220, 11, COL_GREEN);
    UiText(UI_BOLD, 12, UI_WIDTH * 0.5f + 270, TOP + 220, COL_TEXT, "A", UI_CENTER);
}

static void draw_profile(void)
{
    const float w = 640, h = 440, x = (UI_WIDTH - w) * 0.5f, y = 140;
    char t[96], name[24];
    SProfile p;
    int k;
    lock();
    p = s_prof;
    copy(name, s_profName, sizeof(name));
    unlock();
    UiRect(0, 0, UI_WIDTH, UI_HEIGHT, D3DCOLOR_ARGB(150, 4, 5, 10));
    UiShadow(x, y, w, h, 18, 30, D3DCOLOR_ARGB(160, 0, 0, 0));
    UiPanel(x, y, w, h, 18);
    if (p.ok != 1)
    {
        UiText(UI_BOLD, 20, x + w * 0.5f, y + 60, COL_TEXT, name, UI_CENTER);
        empty_note(x + w * 0.5f, y + h * 0.5f, p.ok == -2 ? L("No hay ning\xC3\xBAn jugador con ese nombre") : p.ok == -1 ? L("No se pudo leer") : L("Leyendo" UI_CH_ELLIPSIS));
        DrawFooter("B:Volver", NULL);
        return;
    }
    LLAvatar(x + 70, y + 70, 40, p.avatar, p.name);
    if (p.online) UiCircle(x + 98, y + 98, 8, p.status[0] ? COL_GREEN : D3DCOLOR_ARGB(255, 70, 160, 255));
    {
        const float nw = UiText(UI_BOLD, 26, x + 130, y + 56, COL_TEXT, p.name, UI_LEFT);
        UiText(UI_BOLD, 13, x + 140 + nw, y + 56, COL_DIM, p.country, UI_LEFT);
    }
    UiText(UI_REGULAR, 14, x + 130, y + 86, p.online && p.status[0] ? COL_GREEN : COL_DIM,
           p.online ? (p.status[0] ? p.status : p.inRoom ? L("En una sala") : L("En l\xC3\xAD" "nea")) : L("Desconectado"), UI_LEFT);
    if (p.isFriend)
    {
        if (p.friendDays > 0) _snprintf(t, sizeof(t) - 1, L("Amigos desde hace %d d\xC3\xAD" "as"), p.friendDays);
        else _snprintf(t, sizeof(t) - 1, "%s", L("Es tu amigo"));
        t[sizeof(t) - 1] = 0;
        UiText(UI_BOLD, 13, x + 130, y + 110, D3DCOLOR_ARGB(255, 70, 160, 255), t, UI_LEFT);
    }
    {
        char v[3][32];
        const char *lab[3] = { L("En l\xC3\xAD" "nea"), L("Juegos"), L("Puesto") };
        _snprintf(v[0], sizeof(v[0]) - 1, L("%d h %d min"), p.minutes / 60, p.minutes % 60);
        _snprintf(v[1], sizeof(v[1]) - 1, "%d", p.games);
        _snprintf(v[2], sizeof(v[2]) - 1, "#%d", p.rank);
        for (k = 0; k < 3; k++)
        {
            const float bx = x + 24 + k * ((w - 48 - 24) / 3 + 12), bw = (w - 48 - 24) / 3;
            v[k][sizeof(v[k]) - 1] = 0;
            UiRoundRect(bx, y + 140, bw, 70, 12, COL_PANEL2, COL_PANEL2);
            UiText(UI_BOLD, 22, bx + 16, y + 166, AccentColor(255), v[k], UI_LEFT);
            UiText(UI_REGULAR, 12, bx + 16, y + 194, COL_DIM, lab[k], UI_LEFT);
        }
    }
    UiText(UI_BOLD, 12, x + 24, y + 236, COL_DIM, "M\xC3\x81S JUGADOS", UI_LEFT);
    for (k = 0; k < p.nGames && k < 5; k++)
    {
        char fit[96];
        const float ry = y + 260 + k * 30;
        UiTextFit(UI_REGULAR, 15, w - 180, p.game[k], fit, sizeof(fit));
        UiText(UI_REGULAR, 15, x + 24, ry, COL_TEXT, fit, UI_LEFT);
        _snprintf(t, sizeof(t) - 1, L("%d h %d min"), p.gameMin[k] / 60, p.gameMin[k] % 60);
        t[sizeof(t) - 1] = 0;
        UiText(UI_BOLD, 14, x + w - 24, ry, COL_DIM, t, UI_RIGHT);
    }
    if (!p.nGames) UiText(UI_REGULAR, 14, x + 24, y + 262, COL_DIM, "Todav\xC3\xAD" "a no ha jugado en l\xC3\xAD" "nea", UI_LEFT);
    DrawFooter(p.isFriend ? "X:Mensaje|Y:Quitar amigo|B:Volver" : "X:Mensaje|Y:Agregar amigo|B:Volver", NULL);
}

void SocialScreenDraw(void)
{
    char res[96];
    lock();
    copy(res, s_result, sizeof(res));
    s_result[0] = 0;
    unlock();
    if (res[0]) Toast(res);
    draw_tabs();
    if (s_tab == T_ONLINE) { OnlineTabDraw(); if (s_profOpen) draw_profile(); return; }
    if (s_tab == T_CHAT) { ChatScreenDrawAt(TOP, 1); return; }
    if (!linked())
    {
        UiPanel(48, TOP, UI_WIDTH - 96, BOTTOM - TOP, 16);
        UiText(UI_BOLD, 22, UI_WIDTH * 0.5f, TOP + 150, COL_TEXT, "Vincula tu cuenta de LAIKA 64", UI_CENTER);
        UiText(UI_REGULAR, 15, UI_WIDTH * 0.5f, TOP + 184, COL_DIM, "Con ella ves tus mensajes, tus amigos y el ranking, y puedes escribirles desde aqu\xC3\xAD.", UI_CENTER);
        UiRoundRect(UI_WIDTH * 0.5f - 130, TOP + 230, 260, 48, 24, AccentColor(255), AccentColor(255));
        UiText(UI_BOLD, 16, UI_WIDTH * 0.5f, TOP + 254, COL_TEXT, "A  Vincular cuenta", UI_CENTER);
        DrawFooter("A:Vincular cuenta|LB/RB:Secci\xC3\xB3n|B:Volver", NULL);
        return;
    }
    switch (s_tab)
    {
    case T_INBOX: draw_inbox(); break;
    case T_REQ:
        lock();
        draw_requests(0, 48, TOP, UI_WIDTH - 96, BOTTOM - TOP);
        unlock();
        break;
    case T_FRIENDS: draw_friends(); break;
    case T_RANK: draw_rank(); break;
    case T_SEARCH: draw_search(); break;
    }
    if (s_profOpen) { draw_profile(); return; }
    switch (s_tab)
    {
    case T_INBOX:
        if (s_inConv) DrawFooter("A:Enviar respuesta|X:Escribir|Y:Abrir LAIKA 64|B:Volver", NULL);
        else DrawFooter("A:Abrir|Y:Perfil|LT/RT:Filtro|LB/RB:Secci\xC3\xB3n|B:Volver", NULL);
        break;
    case T_REQ: DrawFooter("A:Aceptar|X:Rechazar|Y:Perfil|LB/RB:Secci\xC3\xB3n|B:Volver", NULL); break;
    case T_FRIENDS: DrawFooter("A:Mensaje|Y:Perfil|START:Agregar por nombre|LB/RB:Secci\xC3\xB3n|B:Volver", NULL); break;
    case T_RANK:
        DrawFooter(s_rankSel == 3 ? (s_x3List ? "A:Ver perfil|X:Juegos|Y:Semana / total|LT/RT:Ranking|B:Volver" : "X:Jugadores|Y:Semana / total|LT/RT:Ranking|B:Volver")
                   : s_rankSel == 2 ? "LT/RT:Periodo|LB/RB:Secci\xC3\xB3n|B:Volver" : "A:Ver perfil|X:Mensaje|LT/RT:Periodo|LB/RB:Secci\xC3\xB3n|B:Volver", NULL);
        break;
    case T_SEARCH: DrawFooter("A:Escribir nombre|LB/RB:Secci\xC3\xB3n|B:Volver", NULL); break;
    }
}
