// LAIKA Launch - the linked LAIKA 64 account (see ll_account.h).
#include <xtl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../../core/common/h64_log.h"
#include "xb_net.h"
#include "ll_account.h"

#define SERVER "laika64.laikaemu.workers.dev"
#define ACCOUNT_FILE "game:\\data\\account.txt"
#define PENDING_FILE "game:\\data\\link_pending.txt"   // a code waiting: code, wait, until (time())
#define DEV_NAME "LAIKA%20Launch"
#define WAIT_POLL_MS 3000

static CRITICAL_SECTION s_lock;
static AccountInfo s_acc;
static char s_token[48];
static volatile LONG s_state, s_cancel, s_busy;
static char s_code[8], s_wait[48], s_why[64];
static time_t s_until;

static void copy(char *dst, const char *src, int size)
{
    strncpy(dst, src, size - 1);
    dst[size - 1] = 0;
}

// A GET to the server: its answer's first line after "OK" (fields tab-separated) in `first`, the next line in
// `second`; 0 with the server's "ERR why" word in `why` ("net" unreachable).
static int ask(const char *path, char *first, int firstSize, char *second, int secondSize, char *why, int whySize)
{
    u8 *body = NULL;
    u32 len = 0;
    int status, ok = 0;
    if (first) first[0] = 0;
    if (second) second[0] = 0;
    copy(why, "net", whySize);
    if (!NetStart(0)) return 0;
    status = NetGet(SERVER, path, 1, &body, &len, 16 * 1024, NULL, 0);
    if (body && len)
    {
        char *text = (char *)malloc(len + 1), *nl, *line2;
        memcpy(text, body, len);
        text[len] = 0;
        nl = strchr(text, '\n');
        if (nl) *nl = 0;
        if (!strncmp(text, "OK", 2))
        {
            ok = 1;
            if (first) copy(first, text[2] == '\t' ? text + 3 : "", firstSize);
            if (second && nl)
            {
                line2 = nl + 1;
                nl = strchr(line2, '\n');
                if (nl) *nl = 0;
                if (strcmp(line2, ".")) copy(second, line2, secondSize);
            }
            why[0] = 0;
        }
        else if (!strncmp(text, "ERR ", 4)) copy(why, text + 4, whySize);
        free(text);
    }
    else if (status) H64_INFO("[account] %s: HTTP %d", path[0] == '/' ? "request" : path, status);
    free(body);
    return ok;
}

// Tab-separated fields of `line` (written in place).
static int split(char *line, char **f, int max)
{
    int n = 0;
    char *p = line;
    while (n < max)
    {
        f[n++] = p;
        p = strchr(p, '\t');
        if (!p) break;
        *p++ = 0;
    }
    return n;
}

static void save(void)
{
    FILE *f = fopen(ACCOUNT_FILE ".new", "w");
    if (!f) return;
    EnterCriticalSection(&s_lock);
    fprintf(f, "name=%s\ntoken=%s\navatar=%d\ncountry=%s\n", s_acc.name, s_token, s_acc.avatar, s_acc.country);
    LeaveCriticalSection(&s_lock);
    fclose(f);
    DeleteFileA(ACCOUNT_FILE);
    MoveFileA(ACCOUNT_FILE ".new", ACCOUNT_FILE);
}

static void load(void)
{
    char line[160];
    FILE *f = fopen(ACCOUNT_FILE, "r");
    if (!f) return;
    while (fgets(line, sizeof(line), f))
    {
        line[strcspn(line, "\r\n")] = 0;
        if (!strncmp(line, "name=", 5)) copy(s_acc.name, line + 5, sizeof(s_acc.name));
        else if (!strncmp(line, "token=", 6)) copy(s_token, line + 6, sizeof(s_token));
        else if (!strncmp(line, "avatar=", 7)) s_acc.avatar = atoi(line + 7);
        else if (!strncmp(line, "country=", 8)) copy(s_acc.country, line + 8, sizeof(s_acc.country));
    }
    fclose(f);
    s_acc.linked = s_acc.name[0] && s_token[0];
}

static void linked(const char *name, const char *token, int avatar, const char *country)
{
    EnterCriticalSection(&s_lock);
    copy(s_acc.name, name, sizeof(s_acc.name));
    copy(s_token, token, sizeof(s_token));
    copy(s_acc.country, country, sizeof(s_acc.country));
    s_acc.avatar = avatar;
    s_acc.linked = 1;
    s_acc.minutes = s_acc.games = s_acc.rank = -1;
    LeaveCriticalSection(&s_lock);
    save();
    DeleteFileA(PENDING_FILE);
    H64_INFO("[account] linked as %s", name);
    InterlockedExchange(&s_state, ACC_LINKED);
}

static void fail(const char *why)
{
    EnterCriticalSection(&s_lock);
    copy(s_why, why, sizeof(s_why));
    LeaveCriticalSection(&s_lock);
    H64_INFO("[account] link failed: %s", why);
    InterlockedExchange(&s_state, ACC_FAILED);
}

static void stats_read(void)
{
    char path[160], first[16], second[200], why[32], *f[4];
    AccountInfo a;
    AccountGet(&a);
    if (!a.linked) return;
    EnterCriticalSection(&s_lock);
    _snprintf(path, sizeof(path) - 1, "/v1/stats?g=%s&t=%s&name=%s", s_acc.name, s_token, s_acc.name);
    LeaveCriticalSection(&s_lock);
    path[sizeof(path) - 1] = 0;
    if (!ask(path, first, sizeof(first), second, sizeof(second), why, sizeof(why)))
    {
        // the server no longer knows this LAIKA Launch (removed in LAIKA 64): unlinked here too
        if (!strcmp(why, "auth"))
        {
            EnterCriticalSection(&s_lock);
            memset(&s_acc, 0, sizeof(s_acc));
            s_token[0] = 0;
            LeaveCriticalSection(&s_lock);
            DeleteFileA(ACCOUNT_FILE);
            H64_INFO("[account] the server refused the token: unlinked");
        }
        return;
    }
    if (split(second, f, 4) >= 3)
    {
        EnterCriticalSection(&s_lock);
        s_acc.minutes = atoi(f[0]);
        s_acc.games = atoi(f[1]);
        s_acc.rank = atoi(f[2]);
        LeaveCriticalSection(&s_lock);
    }
}

// Waits for the code to be confirmed (every few seconds, until it expires or is cancelled).
static void wait_code(void)
{
    char path[160], first[160], why[32], *f[6];
    InterlockedExchange(&s_state, ACC_WAITING);
    while (!s_cancel)
    {
        if (time(NULL) > s_until + 5) { DeleteFileA(PENDING_FILE); InterlockedExchange(&s_state, ACC_EXPIRED); return; }
        _snprintf(path, sizeof(path) - 1, "/v1/linkwait?code=%s&wait=%s", s_code, s_wait);
        path[sizeof(path) - 1] = 0;
        if (ask(path, first, sizeof(first), NULL, 0, why, sizeof(why)))
        {
            if (!strncmp(first, "linked\t", 7) && split(first + 7, f, 6) >= 4) { linked(f[0], f[1], atoi(f[2]), f[3]); stats_read(); return; }
        }
        else if (!strcmp(why, "expired")) { DeleteFileA(PENDING_FILE); InterlockedExchange(&s_state, ACC_EXPIRED); return; }
        Sleep(WAIT_POLL_MS);
    }
}

static DWORD WINAPI code_thread(LPVOID)
{
    char first[160], why[32], *f[4];
    FILE *pf;
    InterlockedExchange(&s_state, ACC_ASKING);
    if (!ask("/v1/linkcode?dev=" DEV_NAME, first, sizeof(first), NULL, 0, why, sizeof(why)) || split(first, f, 4) < 3)
    {
        fail(why[0] ? why : "answer");
        InterlockedExchange(&s_busy, 0);
        return 0;
    }
    EnterCriticalSection(&s_lock);
    copy(s_code, f[0], sizeof(s_code));
    copy(s_wait, f[1], sizeof(s_wait));
    s_until = time(NULL) + atoi(f[2]);
    LeaveCriticalSection(&s_lock);
    // kept: LAIKA Launch may be closed to confirm it in LAIKA 64 on this same console
    if ((pf = fopen(PENDING_FILE, "w")) != NULL) { fprintf(pf, "%s\n%s\n%ld\n", s_code, s_wait, (long)s_until); fclose(pf); }
    wait_code();
    InterlockedExchange(&s_busy, 0);
    return 0;
}

static DWORD WINAPI resume_thread(LPVOID)
{
    wait_code();
    InterlockedExchange(&s_busy, 0);
    return 0;
}

// LAIKA 64's profiles (online.txt): each copy of LAIKA 64 keeps its own in its folder (game:\config), so looked for in
// each drive's root and the folders one or two levels down - one per gamertag (its newest file), newest first.
// Searched once, on a thread at start.
struct Profile { char path[MAX_PATH], tag[24], where[48]; int avatar; FILETIME at; };
static Profile s_profiles[ACCOUNT_PROFILES_MAX];
static int s_profileCount;
static char s_linkFile[MAX_PATH];   // the online.txt the next local link reads

// Its gamertag and avatar only (the file also holds the sign-in token: never read here).
static int profile_read(const char *path, char *tag, int tagSize, int *avatar)
{
    char line[160];
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    tag[0] = 0;
    *avatar = 0;
    while (fgets(line, sizeof(line), f))
    {
        line[strcspn(line, "\r\n")] = 0;
        if (!strncmp(line, "gamertag=", 9)) copy(tag, line + 9, tagSize);
        else if (!strncmp(line, "avatar=", 7)) *avatar = atoi(line + 7);
    }
    fclose(f);
    return tag[0] != 0;
}

static void profile_try(const char *dir, Profile *list, int *count)
{
    Profile p;
    WIN32_FILE_ATTRIBUTE_DATA a;
    int k;
    memset(&p, 0, sizeof(p));
    _snprintf(p.path, sizeof(p.path) - 1, "%s\\config\\online.txt", dir);
    if (!GetFileAttributesExA(p.path, GetFileExInfoStandard, &a) || (a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) return;
    if (!profile_read(p.path, p.tag, sizeof(p.tag), &p.avatar)) return;
    copy(p.where, dir, sizeof(p.where));
    p.at = a.ftLastWriteTime;
    for (k = 0; k < *count && _stricmp(list[k].tag, p.tag); k++) {}
    if (k < *count) { if (CompareFileTime(&p.at, &list[k].at) > 0) list[k] = p; return; }   // the same player: its newest copy
    if (*count < ACCOUNT_PROFILES_MAX) list[(*count)++] = p;
}

static void profile_scan(const char *dir, int depth, Profile *list, int *count)
{
    char pattern[MAX_PATH], sub[MAX_PATH];
    WIN32_FIND_DATA fd;
    HANDLE h;
    profile_try(dir, list, count);
    if (!depth) return;
    _snprintf(pattern, sizeof(pattern) - 1, "%s\\*", dir);
    pattern[sizeof(pattern) - 1] = 0;
    h = FindFirstFile(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do
    {
        // (the dashboard's own content folders hold no LAIKA 64)
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == '.' || !_stricmp(fd.cFileName, "Content") ||
            !_stricmp(fd.cFileName, "config") || !_stricmp(fd.cFileName, "cache"))
            continue;
        _snprintf(sub, sizeof(sub) - 1, "%s\\%s", dir, fd.cFileName);
        sub[sizeof(sub) - 1] = 0;
        profile_scan(sub, depth - 1, list, count);
    } while (FindNextFile(h, &fd));
    FindClose(h);
}

static DWORD WINAPI profile_thread(LPVOID)
{
    static const char *const drives[] = { "Hdd1:", "Usb0:", "Usb1:", "Usb2:" };
    static Profile list[ACCOUNT_PROFILES_MAX];
    int count = 0, i, k;
    for (i = 0; i < 4; i++) profile_scan(drives[i], 2, list, &count);
    for (i = 1; i < count; i++)   // newest first
        for (k = i; k > 0 && CompareFileTime(&list[k].at, &list[k - 1].at) > 0; k--) { Profile t = list[k]; list[k] = list[k - 1]; list[k - 1] = t; }
    EnterCriticalSection(&s_lock);
    memcpy(s_profiles, list, sizeof(list));
    s_profileCount = count;
    LeaveCriticalSection(&s_lock);
    for (i = 0; i < count; i++) H64_INFO("[account] LAIKA 64 profile %s: %s", list[i].tag, list[i].path);
    return 0;
}

int AccountLocalCount(void)
{
    int n;
    EnterCriticalSection(&s_lock);
    n = s_profileCount;
    LeaveCriticalSection(&s_lock);
    return n;
}

int AccountLocalAt(int i, char *tag, int tagSize, int *avatar, char *where, int whereSize)
{
    int ok = 0;
    EnterCriticalSection(&s_lock);
    if (i >= 0 && i < s_profileCount)
    {
        copy(tag, s_profiles[i].tag, tagSize);
        *avatar = s_profiles[i].avatar;
        if (where) copy(where, s_profiles[i].where, whereSize);
        ok = 1;
    }
    LeaveCriticalSection(&s_lock);
    return ok;
}

int AccountLocal(char *tag, int tagSize, int *avatar)
{
    char path[MAX_PATH] = "";
    EnterCriticalSection(&s_lock);
    if (s_profileCount) copy(path, s_profiles[0].path, sizeof(path));
    LeaveCriticalSection(&s_lock);
    return path[0] && profile_read(path, tag, tagSize, avatar);
}

static DWORD WINAPI local_thread(LPVOID)
{
    char tag[24] = "", token[48] = "", path[200], first[160], why[32], *f[4];
    char file[MAX_PATH] = "";
    FILE *fl;
    int i;
    InterlockedExchange(&s_state, ACC_ASKING);
    // LAIKA 64's token read only for this request (never kept nor logged), wiped after it
    EnterCriticalSection(&s_lock);
    copy(file, s_linkFile, sizeof(file));
    LeaveCriticalSection(&s_lock);
    if (file[0] && (fl = fopen(file, "r")) != NULL)
    {
        char line[160];
        while (fgets(line, sizeof(line), fl))
        {
            line[strcspn(line, "\r\n")] = 0;
            if (!strncmp(line, "gamertag=", 9)) copy(tag, line + 9, sizeof(tag));
            else if (!strncmp(line, "token=", 6)) copy(token, line + 6, sizeof(token));
        }
        fclose(fl);
        SecureZeroMemory(line, sizeof(line));
    }
    if (!tag[0] || !token[0]) { fail("noprofile"); InterlockedExchange(&s_busy, 0); return 0; }
    _snprintf(path, sizeof(path) - 1, "/v1/linkself?g=%s&t=%s&dev=%s", tag, token, DEV_NAME);   // (DEV_NAME holds a %: an argument, not the format)
    path[sizeof(path) - 1] = 0;
    SecureZeroMemory(token, sizeof(token));
    i = ask(path, first, sizeof(first), NULL, 0, why, sizeof(why));
    SecureZeroMemory(path, sizeof(path));
    if (!i || split(first, f, 4) < 3) { fail(why[0] ? why : "answer"); InterlockedExchange(&s_busy, 0); return 0; }
    linked(tag, f[0], atoi(f[1]), f[2]);
    stats_read();
    InterlockedExchange(&s_busy, 0);
    return 0;
}

static DWORD WINAPI stats_thread(LPVOID)
{
    stats_read();
    InterlockedExchange(&s_busy, 0);
    return 0;
}

static DWORD WINAPI unlink_thread(LPVOID)
{
    char path[160], why[32];
    EnterCriticalSection(&s_lock);
    _snprintf(path, sizeof(path) - 1, "/v1/unlink?g=%s&t=%s&self=1", s_acc.name, s_token);
    memset(&s_acc, 0, sizeof(s_acc));
    s_token[0] = 0;
    LeaveCriticalSection(&s_lock);
    path[sizeof(path) - 1] = 0;
    DeleteFileA(ACCOUNT_FILE);
    ask(path, NULL, 0, NULL, 0, why, sizeof(why));   // (gone here whatever the server says)
    H64_INFO("[account] unlinked");
    InterlockedExchange(&s_state, ACC_IDLE);
    InterlockedExchange(&s_busy, 0);
    return 0;
}

static void run(LPTHREAD_START_ROUTINE fn)
{
    HANDLE t;
    if (InterlockedExchange(&s_busy, 1)) return;
    InterlockedExchange(&s_cancel, 0);
    t = CreateThread(NULL, 64 * 1024, fn, NULL, CREATE_SUSPENDED, NULL);
    if (!t) { InterlockedExchange(&s_busy, 0); return; }
    XSetThreadProcessor(t, 4);
    ResumeThread(t);
    CloseHandle(t);
}

void AccountStart(void)
{
    FILE *pf;
    HANDLE t;
    InitializeCriticalSection(&s_lock);
    s_acc.minutes = s_acc.games = s_acc.rank = -1;
    t = CreateThread(NULL, 32 * 1024, profile_thread, NULL, CREATE_SUSPENDED, NULL);
    if (t) { XSetThreadProcessor(t, 4); ResumeThread(t); CloseHandle(t); }
    load();
    if (s_acc.linked) { run(stats_thread); return; }
    // a code asked before LAIKA Launch was closed (to confirm it in LAIKA 64 here): watched again while it lasts
    if ((pf = fopen(PENDING_FILE, "r")) != NULL)
    {
        long until = 0;
        if (fscanf(pf, "%7s %47s %ld", s_code, s_wait, &until) == 3 && until > (long)time(NULL))
        {
            s_until = (time_t)until;
            fclose(pf);
            H64_INFO("[account] a link code still waiting: watched again");
            run(resume_thread);
            return;
        }
        fclose(pf);
        DeleteFileA(PENDING_FILE);
    }
}

void AccountGet(AccountInfo *out)
{
    EnterCriticalSection(&s_lock);
    *out = s_acc;
    LeaveCriticalSection(&s_lock);
}

void AccountToken(char *out, int size)
{
    EnterCriticalSection(&s_lock);
    copy(out, s_token, size);
    LeaveCriticalSection(&s_lock);
}

void AccountLinkCode(void)
{
    if (s_busy) { InterlockedExchange(&s_cancel, 1); return; }   // (the old one stops; asked again after)
    run(code_thread);
}

void AccountLinkLocal(int profile)
{
    if (s_busy) return;
    EnterCriticalSection(&s_lock);
    s_linkFile[0] = 0;
    if (profile >= 0 && profile < s_profileCount) copy(s_linkFile, s_profiles[profile].path, sizeof(s_linkFile));
    LeaveCriticalSection(&s_lock);
    run(local_thread);
}

int AccountBusy(void) { return (int)s_busy; }

void AccountLinkCancel(void)
{
    InterlockedExchange(&s_cancel, 1);
    DeleteFileA(PENDING_FILE);
    if (s_state != ACC_LINKED) InterlockedExchange(&s_state, ACC_IDLE);
}

int AccountLinkState(char *code, int codeSize, int *secondsLeft, char *why, int whySize)
{
    EnterCriticalSection(&s_lock);
    if (code) copy(code, s_code, codeSize);
    if (secondsLeft) *secondsLeft = s_until ? (int)(s_until - time(NULL)) : 0;
    if (why) copy(why, s_why, whySize);
    LeaveCriticalSection(&s_lock);
    return (int)s_state;
}

void AccountUnlink(void) { run(unlink_thread); }

void AccountStatsRefresh(void) { run(stats_thread); }

// ---- The copies of LAIKA 64 on this console and their profiles (Mi cuenta > Perfiles de LAIKA 64) ----
// A copy: a folder with LAIKA 64's default.xex and something only it writes there (its settings, its log, its
// profile) - with or without a profile. Looked for as the profiles are (each drive, two levels down).
static AccountCopy s_copies[ACCOUNT_COPIES_MAX];
static int s_copyCount;
static volatile LONG s_op, s_scanning;   // OP_* of the last copy or creation; a search going on
static char s_opWhy[32], s_country[4];
static char s_newTag[24];
static int s_newAvatar, s_newLink, s_opFrom, s_opMask, s_opDone;

static int exists(const char *path)
{
    const DWORD a = GetFileAttributesA(path);
    return a != (DWORD)-1 && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

static int is_laika64(const char *dir)
{
    static const char *const marks[] = { "harissa64v2.ini", "laika64.log", "config\\online.txt" };
    char p[MAX_PATH];
    int k;
    _snprintf(p, sizeof(p) - 1, "%s\\default.xex", dir);
    p[sizeof(p) - 1] = 0;
    if (!exists(p)) return 0;
    for (k = 0; k < 3; k++)
    {
        _snprintf(p, sizeof(p) - 1, "%s\\%s", dir, marks[k]);
        p[sizeof(p) - 1] = 0;
        if (exists(p)) return 1;
    }
    return 0;
}

static void copies_scan(const char *dir, int depth, AccountCopy *list, int *count)
{
    char pattern[MAX_PATH], sub[MAX_PATH];
    WIN32_FIND_DATA fd;
    HANDLE h;
    if (*count < ACCOUNT_COPIES_MAX && is_laika64(dir))
    {
        AccountCopy *c = &list[(*count)++];
        char file[MAX_PATH];
        memset(c, 0, sizeof(*c));
        copy(c->where, dir, sizeof(c->where));
        _snprintf(file, sizeof(file) - 1, "%s\\config\\online.txt", dir);
        file[sizeof(file) - 1] = 0;
        c->hasProfile = profile_read(file, c->tag, sizeof(c->tag), &c->avatar);
    }
    if (!depth) return;
    _snprintf(pattern, sizeof(pattern) - 1, "%s\\*", dir);
    pattern[sizeof(pattern) - 1] = 0;
    h = FindFirstFile(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do
    {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == '.' || !_stricmp(fd.cFileName, "Content") ||
            !_stricmp(fd.cFileName, "config") || !_stricmp(fd.cFileName, "cache"))
            continue;
        _snprintf(sub, sizeof(sub) - 1, "%s\\%s", dir, fd.cFileName);
        sub[sizeof(sub) - 1] = 0;
        copies_scan(sub, depth - 1, list, count);
    } while (FindNextFile(h, &fd));
    FindClose(h);
}

static DWORD WINAPI copies_thread(LPVOID)
{
    static const char *const drives[] = { "Hdd1:", "Usb0:", "Usb1:", "Usb2:" };
    static AccountCopy list[ACCOUNT_COPIES_MAX];
    int count = 0, i;
    for (i = 0; i < 4; i++) copies_scan(drives[i], 2, list, &count);
    EnterCriticalSection(&s_lock);
    memcpy(s_copies, list, sizeof(list));
    s_copyCount = count;
    LeaveCriticalSection(&s_lock);
    InterlockedExchange(&s_scanning, 0);
    return 0;
}

// The country the server sees this console in (shown on a new profile: the server sets it).
static DWORD WINAPI country_thread(LPVOID)
{
    char first[16], why[32];
    if (ask("/v1/whereami", first, sizeof(first), NULL, 0, why, sizeof(why)) && strlen(first) == 2)
    {
        EnterCriticalSection(&s_lock);
        copy(s_country, first, sizeof(s_country));
        LeaveCriticalSection(&s_lock);
    }
    return 0;
}

void AccountCopiesScan(void)
{
    HANDLE t;
    if (InterlockedExchange(&s_scanning, 1)) return;
    t = CreateThread(NULL, 32 * 1024, copies_thread, NULL, CREATE_SUSPENDED, NULL);
    if (!t) { InterlockedExchange(&s_scanning, 0); return; }
    XSetThreadProcessor(t, 4);
    ResumeThread(t);
    CloseHandle(t);
    if (!s_country[0] && (t = CreateThread(NULL, 32 * 1024, country_thread, NULL, CREATE_SUSPENDED, NULL)) != NULL)
    {
        XSetThreadProcessor(t, 4);
        ResumeThread(t);
        CloseHandle(t);
    }
}

int AccountCopiesScanning(void) { return (int)s_scanning; }

void AccountCountryAsk(void)
{
    static volatile LONG asked;
    HANDLE t;
    if (s_country[0] || InterlockedExchange(&asked, 1)) return;
    if ((t = CreateThread(NULL, 32 * 1024, country_thread, NULL, CREATE_SUSPENDED, NULL)) != NULL)
    {
        XSetThreadProcessor(t, 4);
        ResumeThread(t);
        CloseHandle(t);
    }
}

int AccountCopies(AccountCopy *out, int max)
{
    int n;
    EnterCriticalSection(&s_lock);
    n = s_copyCount < max ? s_copyCount : max;
    memcpy(out, s_copies, n * sizeof(AccountCopy));
    LeaveCriticalSection(&s_lock);
    return n;
}

void AccountCountry(char *out, int size)
{
    EnterCriticalSection(&s_lock);
    copy(out, s_country, size);
    LeaveCriticalSection(&s_lock);
}

void AccountLinkCopy(int i)
{
    if (s_busy) return;
    EnterCriticalSection(&s_lock);
    s_linkFile[0] = 0;
    if (i >= 0 && i < s_copyCount && s_copies[i].hasProfile) _snprintf(s_linkFile, sizeof(s_linkFile) - 1, "%s\\config\\online.txt", s_copies[i].where);
    LeaveCriticalSection(&s_lock);
    run(local_thread);
}

// A profile written into a copy of LAIKA 64 (its config folder made when missing; the one it replaces kept as
// online.txt.bak); 0 when it could not be written.
static int profile_put(const char *where, const char *data, int len)
{
    char dir[MAX_PATH], file[MAX_PATH], bak[MAX_PATH];
    FILE *f;
    _snprintf(dir, sizeof(dir) - 1, "%s\\config", where);
    dir[sizeof(dir) - 1] = 0;
    CreateDirectoryA(dir, NULL);
    _snprintf(file, sizeof(file) - 1, "%s\\online.txt", dir);
    file[sizeof(file) - 1] = 0;
    _snprintf(bak, sizeof(bak) - 1, "%s\\online.txt.bak", dir);
    bak[sizeof(bak) - 1] = 0;
    if (exists(file)) { DeleteFileA(bak); MoveFileA(file, bak); }
    if ((f = fopen(file, "wb")) == NULL) return 0;
    len = (int)fwrite(data, 1, len, f) == len;
    fclose(f);
    return len;
}

static void op_end(int state, const char *why)
{
    EnterCriticalSection(&s_lock);
    copy(s_opWhy, why, sizeof(s_opWhy));
    LeaveCriticalSection(&s_lock);
    InterlockedExchange(&s_op, state);
    InterlockedExchange(&s_busy, 0);
    AccountCopiesScan();   // (what each copy has now)
}

// The profile of one copy written into the others marked (the file as it is: it holds the account's token, never
// kept here - wiped after).
static DWORD WINAPI copy_thread(LPVOID)
{
    char from[MAX_PATH] = "", to[ACCOUNT_COPIES_MAX][MAX_PATH], data[1024];
    int n = 0, len = 0, i, done = 0;
    FILE *f;
    EnterCriticalSection(&s_lock);
    if (s_opFrom >= 0 && s_opFrom < s_copyCount) _snprintf(from, sizeof(from) - 1, "%s\\config\\online.txt", s_copies[s_opFrom].where);
    for (i = 0; i < s_copyCount; i++)
        if ((s_opMask >> i) & 1) copy(to[n++], s_copies[i].where, MAX_PATH);
    LeaveCriticalSection(&s_lock);
    if (from[0] && (f = fopen(from, "rb")) != NULL) { len = (int)fread(data, 1, sizeof(data), f); fclose(f); }
    if (len <= 0) { op_end(OP_FAILED, "read"); return 0; }
    for (i = 0; i < n; i++) done += profile_put(to[i], data, len);
    SecureZeroMemory(data, sizeof(data));
    H64_INFO("[account] profile copied to %d of %d copies", done, n);
    s_opDone = done;
    op_end(done == n ? OP_DONE : OP_FAILED, done == n ? "" : "write");
    return 0;
}

// A new LAIKA Online player: registered (the server gives its token), written into the copies marked, LAIKA Launch
// linked to it when asked; the token wiped after.
static DWORD WINAPI create_thread(LPVOID)
{
    char path[200], token[48], why[32], data[512], where[ACCOUNT_COPIES_MAX][MAX_PATH], country[4], first[160], *f[4];
    int n = 0, i, len, done = 0;
    EnterCriticalSection(&s_lock);
    for (i = 0; i < s_copyCount; i++)
        if ((s_opMask >> i) & 1) copy(where[n++], s_copies[i].where, MAX_PATH);
    copy(country, s_country[0] ? s_country : "--", sizeof(country));
    LeaveCriticalSection(&s_lock);
    _snprintf(path, sizeof(path) - 1, "/v1/register?tag=%s&country=%s&avatar=%d", s_newTag, country, s_newAvatar);
    path[sizeof(path) - 1] = 0;
    if (!ask(path, token, sizeof(token), NULL, 0, why, sizeof(why)) || !token[0]) { op_end(OP_FAILED, why[0] ? why : "answer"); return 0; }
    H64_INFO("[account] %s registered", s_newTag);
    len = _snprintf(data, sizeof(data) - 1, "gamertag=%s\ntoken=%s\ncountry=%s\navatar=%d\ndmseen=0\n", s_newTag, token, country, s_newAvatar);
    data[sizeof(data) - 1] = 0;
    for (i = 0; i < n; i++) done += profile_put(where[i], data, len);
    SecureZeroMemory(data, sizeof(data));
    s_opDone = done;
    if (s_newLink)
    {
        _snprintf(path, sizeof(path) - 1, "/v1/linkself?g=%s&t=%s&dev=%s", s_newTag, token, DEV_NAME);
        path[sizeof(path) - 1] = 0;
        i = ask(path, first, sizeof(first), NULL, 0, why, sizeof(why));
        SecureZeroMemory(path, sizeof(path));
        if (i && split(first, f, 4) >= 3) { linked(s_newTag, f[0], atoi(f[1]), f[2]); stats_read(); }
        else { SecureZeroMemory(token, sizeof(token)); op_end(OP_FAILED, "linkafter"); return 0; }
    }
    SecureZeroMemory(token, sizeof(token));
    op_end(done == n ? OP_DONE : OP_FAILED, done == n ? "" : "write");
    return 0;
}

void AccountCopyProfile(int from, unsigned mask)
{
    if (s_busy) return;
    s_opFrom = from;
    s_opMask = (int)mask;
    s_opDone = 0;
    InterlockedExchange(&s_op, OP_WORKING);
    run(copy_thread);
}

void AccountCreate(const char *tag, int avatar, unsigned mask, int link)
{
    if (s_busy) return;
    copy(s_newTag, tag, sizeof(s_newTag));
    s_newAvatar = avatar;
    s_newLink = link;
    s_opMask = (int)mask;
    s_opDone = 0;
    InterlockedExchange(&s_op, OP_WORKING);
    run(create_thread);
}

int AccountOpState(char *why, int whySize, int *written)
{
    EnterCriticalSection(&s_lock);
    if (why) copy(why, s_opWhy, whySize);
    LeaveCriticalSection(&s_lock);
    if (written) *written = s_opDone;
    return (int)s_op;
}

void AccountOpClear(void) { InterlockedExchange(&s_op, OP_IDLE); }
