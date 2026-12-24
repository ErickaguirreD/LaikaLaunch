// LAIKA Launch - its plugin (phase 1 of the plan "Plan del plugin de LAIKA Launch"): a small system DLL that stays
// loaded beside every game once LAUNCH loads it (XexLoadImage; or DashLaunch's launch.ini). On a thread of its own it
// watches which title runs and writes, every minute, where LAUNCH can read it: the title and since when it runs (the
// hours played even when the console is turned off from the game). It touches nothing of the games.
//
// Files (in LAUNCH's own folder, reached through the "laika:" link made here):
//   data\plugin_session.txt   title=<hex id>, since=<unix s>, seen=<unix s> - rewritten each minute and at each change
//   data\plugin_log.txt       one line a title change: <unix s> <hex id>
#include <xtl.h>
#include <stdio.h>
#include <string.h>
#include <math.h>

// The kernel's counted strings (not in the XDK's headers).
struct KString { USHORT length, maxLength; PCHAR buffer; };
struct KWString { USHORT length, maxLength; PWSTR buffer; };

extern "C" {
DWORD __stdcall ExCreateThread(PHANDLE handle, DWORD stackSize, LPDWORD threadId, PVOID apiStartup, LPTHREAD_START_ROUTINE start,
                               LPVOID param, DWORD flags);
VOID __cdecl XapiThreadStartup(VOID(__cdecl *start)(VOID *), VOID *context);
LONG __stdcall ObCreateSymbolicLink(KString *link, KString *target);
LONG __stdcall ObDeleteSymbolicLink(KString *link);
VOID __stdcall RtlInitAnsiString(KString *out, const char *text);
VOID __stdcall KeQuerySystemTime(PLARGE_INTEGER time);
LONG __stdcall XexGetModuleHandle(PSZ name, PHANDLE handle);
LONG __stdcall XexGetProcedureAddress(HANDLE module, DWORD ordinal, PVOID *address);
}

#define EX_CREATE_FLAG_SYSTEM 0x2   // a system thread: it goes on when the title changes
#define TICK_MS 1000
#define WRITE_S 60

// The loader's record of a module (what the DLL's handle points at): only the fields up to its full path.
struct LdrEntry
{
    LIST_ENTRY inLoadOrder, inClosureOrder, inInitOrder;
    PVOID ntHeadersBase, imageBase;
    DWORD sizeOfNtImage;
    KWString fullName, baseName;
};

typedef DWORD(__stdcall *CurrentTitleFn)(VOID);
// XNotifyQueueUI: the kind of notice, the user (0xFF any), its priority, the words, a context (none).
typedef VOID(__stdcall *NotifyFn)(DWORD kind, DWORD user, ULONGLONG priority, PWCHAR text, PVOID context);
static CurrentTitleFn s_currentTitle;   // xam 463 XamGetCurrentTitleId
static NotifyFn s_notify;               // xam 656 XNotifyQueueUI: the console's own notification
static char s_folder[256];              // the plugin's folder as the kernel names it ("\Device\Mass0\LAIKA_LAUNCH")

static DWORD unix_now(void)
{
    LARGE_INTEGER t;
    KeQuerySystemTime(&t);
    return (DWORD)((t.QuadPart - 116444736000000000LL) / 10000000LL);
}

static void resolve(void)
{
    HANDLE xam = NULL;
    PVOID at = NULL;
    if (XexGetModuleHandle("xam.xex", &xam) < 0 || !xam) return;
    if (XexGetProcedureAddress(xam, 463, &at) >= 0) s_currentTitle = (CurrentTitleFn)at;
    at = NULL;
    if (XexGetProcedureAddress(xam, 656, &at) >= 0) s_notify = (NotifyFn)at;
}

// "laika:" -> the folder the plugin was loaded from (its files are LAUNCH's: the same folder).
static void link_folder(void)
{
    KString link, target;
    char name[] = "\\??\\laika:";
    RtlInitAnsiString(&link, name);
    RtlInitAnsiString(&target, s_folder);
    ObDeleteSymbolicLink(&link);   // (left by an earlier load)
    ObCreateSymbolicLink(&link, &target);
}

// The kernel's own file calls (a path as the kernel names it, from any thread).
struct KObjAttr { HANDLE root; KString *name; ULONG attributes; };
struct KIoStatus { LONG status; ULONG_PTR information; };
extern "C" {
LONG __stdcall NtCreateFile(PHANDLE handle, ACCESS_MASK access, KObjAttr *attr, KIoStatus *io, PLARGE_INTEGER allocation, ULONG fileAttributes,
                            ULONG share, ULONG disposition, ULONG options);
LONG __stdcall NtWriteFile(HANDLE handle, HANDLE ev, PVOID apc, PVOID apcContext, KIoStatus *io, PVOID buffer, ULONG length, PLARGE_INTEGER offset);
LONG __stdcall NtClose(HANDLE handle);
}

// `text` written to one of LAUNCH's data files, the whole file or at its end. From a system thread "laika:" was not
// found (error 3): the folder's own path first, with XAPI's CreateFile, then the kernel's NtCreateFile, then the link.
static void write_data(const char *name, const char *text, int append)
{
    char path[320];
    DWORD done;
    HANDLE f;
    _snprintf(path, sizeof(path) - 1, "%s\\data\\%s", s_folder, name);
    path[sizeof(path) - 1] = 0;
    f = CreateFileA(path, append ? FILE_APPEND_DATA : GENERIC_WRITE, 0, NULL, append ? OPEN_ALWAYS : CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f != INVALID_HANDLE_VALUE)
    {
        if (append) SetFilePointer(f, 0, NULL, FILE_END);
        WriteFile(f, text, (DWORD)strlen(text), &done, NULL);
        CloseHandle(f);
        return;
    }
    {
        KString ks;
        KObjAttr attr;
        KIoStatus io;
        LARGE_INTEGER end;
        LONG st;
        RtlInitAnsiString(&ks, path);
        attr.root = NULL;
        attr.name = &ks;
        attr.attributes = 0x40;   // OBJ_CASE_INSENSITIVE
        st = NtCreateFile(&f, (append ? FILE_APPEND_DATA : GENERIC_WRITE) | SYNCHRONIZE, &attr, &io, NULL, FILE_ATTRIBUTE_NORMAL, 0,
                          append ? 3 : 5,   // FILE_OPEN_IF : FILE_OVERWRITE_IF
                          0x20 | 0x40);     // FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE
        if (st >= 0)
        {
            end.LowPart = 0xFFFFFFFF;   // FILE_WRITE_TO_END_OF_FILE
            end.HighPart = -1;
            NtWriteFile(f, NULL, NULL, NULL, &io, (PVOID)text, (ULONG)strlen(text), append ? &end : NULL);
            NtClose(f);
            return;
        }
    }
    _snprintf(path, sizeof(path) - 1, "laika:\\data\\%s", name);
    f = CreateFileA(path, append ? FILE_APPEND_DATA : GENERIC_WRITE, 0, NULL, append ? OPEN_ALWAYS : CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    if (append) SetFilePointer(f, 0, NULL, FILE_END);
    WriteFile(f, text, (DWORD)strlen(text), &done, NULL);
    CloseHandle(f);
}

static void write_session(DWORD title, DWORD since, DWORD now)
{
    char text[96];
    _snprintf(text, sizeof(text) - 1, "title=%08lX\r\nsince=%lu\r\nseen=%lu\r\n", title, since, now);
    text[sizeof(text) - 1] = 0;
    write_data("plugin_session.txt", text, 0);
}

static void log_change(DWORD title, DWORD now)
{
    char text[48];
    _snprintf(text, sizeof(text) - 1, "%lu %08lX\r\n", now, title);
    text[sizeof(text) - 1] = 0;
    write_data("plugin_log.txt", text, 1);
}

static int read_data(const char *name, char *out, int size);

// At the start: the last start's session ended when it was last seen (the console turned off then, maybe inside a
// game) - logged as "<seen> 00000000" (nothing running), so LAUNCH counts no time with the console off.
static void log_last_end(void)
{
    char text[128];
    const char *p;
    DWORD title = 0, seen = 0;
    int n = read_data("plugin_session.txt", text, sizeof(text) - 1);
    if (n <= 0) return;
    text[n] = 0;
    if ((p = strstr(text, "title=")) != NULL) title = strtoul(p + 6, NULL, 16);
    if ((p = strstr(text, "seen=")) != NULL) seen = strtoul(p + 5, NULL, 10);
    if (title && seen) log_change(0, seen);
}

// The console's own notification (as a friend coming online shows): kind 14, any user, high priority. The console
// reads the words after the call returns: kept in buffers that stay (from one on the stack nothing showed), taken in
// turn so a notice still waiting keeps its own.
extern "C" UCHAR __stdcall KeGetCurrentProcessType(VOID);   // 1: the title's process, 2: the system's
struct NoticeSlot { DWORD kind; WCHAR text[120]; };
static NoticeSlot s_slots[4];
static volatile LONG s_slotTurn;

// The notice handed over from a short thread of the title's own process: asked from the plugin's system thread, the
// console showed nothing (from LAUNCH's thread, all of them).
static DWORD __stdcall notice_thread(LPVOID param)
{
    const NoticeSlot *n = (const NoticeSlot *)param;
    s_notify(n->kind, 0xFF, 2, (PWCHAR)n->text, NULL);
    return 0;
}

static void notify(DWORD kind, const WCHAR *text)
{
    NoticeSlot *n = &s_slots[InterlockedIncrement(&s_slotTurn) & 3];
    HANDLE t = NULL;
    DWORD tid = 0;
    if (!s_notify) return;
    n->kind = kind;
    wcsncpy(n->text, text, 119);
    n->text[119] = 0;
    if (KeGetCurrentProcessType() == 1) { notice_thread(n); return; }
    // (no EX_CREATE_FLAG_SYSTEM: the thread belongs to the title on screen; it ends as soon as the notice is queued)
    ExCreateThread(&t, 0x4000, &tid, (PVOID)XapiThreadStartup, notice_thread, n, 0);
    if (t) CloseHandle(t);
}

// The SMC (the Guide's strip reads the temperatures with it: command 0x07, in 1/256 degree).
extern "C" VOID __stdcall HalSendSMCMessage(LPVOID input, LPVOID output);

extern "C" LONG __stdcall NtReadFile(HANDLE handle, HANDLE ev, PVOID apc, PVOID apcContext, KIoStatus *io, PVOID buffer, ULONG length,
                                     PLARGE_INTEGER offset);

// One of LAUNCH's data files read whole into `out` (the kernel's calls, as write_data); its length, -1 none.
static int read_data(const char *name, char *out, int size)
{
    char path[320];
    KString ks;
    KObjAttr attr;
    KIoStatus io;
    HANDLE f;
    LONG st;
    _snprintf(path, sizeof(path) - 1, "%s\\data\\%s", s_folder, name);
    path[sizeof(path) - 1] = 0;
    RtlInitAnsiString(&ks, path);
    attr.root = NULL;
    attr.name = &ks;
    attr.attributes = 0x40;
    if (NtCreateFile(&f, GENERIC_READ | SYNCHRONIZE, &attr, &io, NULL, FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ, 1 /* FILE_OPEN */, 0x20 | 0x40) < 0)
        return -1;
    st = NtReadFile(f, NULL, NULL, NULL, &io, out, size - 1, NULL);
    NtClose(f);
    if (st < 0) return -1;
    out[io.information < (ULONG_PTR)size ? io.information : size - 1] = 0;
    return (int)io.information;
}

// ---- LAIKA Online's players, asked of the server by the plugin itself (whatever dashboard runs: no LAUNCH needed) ----
// xam's sockets as the system's own (NetDll_*, caller XNCALLER_SYSAPP), not the title's: they work whichever title
// runs, with no network of its own. Plain HTTP (no TLS here): the worker answers on port 80 too. Asked once at the
// start, at a game's start and when the Guide opens, never more than every ONLINE_EVERY_MS: one small read.
#define ONLINE_HOST "laika64.laikaemu.workers.dev"
#define ONLINE_EVERY_MS (5 * 60 * 1000)
#define ONLINE_STALE_MS (15 * 60 * 1000)   // older than this: not shown
#define XNCALLER_SYSAPP 2

typedef int(__stdcall *NetStartupFn)(DWORD caller, XNetStartupParams *params);
typedef int(__stdcall *WsaStartupFn)(DWORD caller, WORD version, WSADATA *data);
typedef SOCKET(__stdcall *SocketFn)(DWORD caller, int af, int type, int protocol);
typedef int(__stdcall *CloseSocketFn)(DWORD caller, SOCKET s);
typedef int(__stdcall *SetOptFn)(DWORD caller, SOCKET s, int level, int name, const char *value, int length);
typedef int(__stdcall *ConnectFn)(DWORD caller, SOCKET s, const sockaddr *to, int length);
typedef int(__stdcall *IoFn)(DWORD caller, SOCKET s, char *buffer, int length, int flags);
typedef int(__stdcall *DnsLookupFn)(DWORD caller, const char *host, WSAEVENT ev, XNDNS **dns);
typedef int(__stdcall *DnsReleaseFn)(DWORD caller, XNDNS *dns);
typedef WSAEVENT(__stdcall *CreateEventFn)(VOID);
typedef BOOL(__stdcall *CloseEventFn)(WSAEVENT ev);
typedef int(__stdcall *LastErrorFn)(VOID);
static struct
{
    NetStartupFn xnetStartup;
    WsaStartupFn wsaStartup;
    SocketFn socket;
    CloseSocketFn close;
    SetOptFn setopt;
    ConnectFn connect;
    IoFn send, recv;
    DnsLookupFn dnsLookup;
    DnsReleaseFn dnsRelease;
    CreateEventFn createEvent;
    CloseEventFn closeEvent;
    LastErrorFn lastError;
    int ready;   // 1 resolved and started, -1 not available
} s_xn;

static volatile LONG s_online = -1;   // players online, -1 not known
#define ONLINE_LIST_MAX 24
struct OnlineUser { char name[24], game[48]; int inRoom, playingS, invite; };   // (UTF-8; invite: the Guide's invitation row)
struct OnlineList { int count; OnlineUser user[ONLINE_LIST_MAX]; };
static OnlineList s_lists[2];          // who is on (the first ONLINE_LIST_MAX): the shown one and the next
static volatile LONG s_listShown;
static DWORD s_onlineAt, s_askedAt;   // ticks: the last answer, the last question

static int net_ready(void)
{
    HANDLE xam = NULL;
    PVOID at;
    if (s_xn.ready) return s_xn.ready > 0;
    s_xn.ready = -1;
    if (XexGetModuleHandle("xam.xex", &xam) < 0 || !xam) return 0;
#define NETF(var, type, ord) at = NULL; if (XexGetProcedureAddress(xam, ord, &at) < 0 || !at) return 0; s_xn.var = (type)at
    NETF(wsaStartup, WsaStartupFn, 0x01);
    NETF(socket, SocketFn, 0x03);
    NETF(close, CloseSocketFn, 0x04);
    NETF(setopt, SetOptFn, 0x07);
    NETF(connect, ConnectFn, 0x0C);
    NETF(recv, IoFn, 0x12);
    NETF(send, IoFn, 0x16);
    NETF(lastError, LastErrorFn, 0x1B);
    NETF(createEvent, CreateEventFn, 0x1D);
    NETF(closeEvent, CloseEventFn, 0x1E);
    NETF(xnetStartup, NetStartupFn, 0x33);
    NETF(dnsLookup, DnsLookupFn, 0x43);
    NETF(dnsRelease, DnsReleaseFn, 0x44);
#undef NETF
    {
        // (the system's stack is usually up already: an error here is not the end)
        XNetStartupParams xnsp;
        WSADATA wsa;
        memset(&xnsp, 0, sizeof(xnsp));
        xnsp.cfgSizeOfStruct = sizeof(xnsp);
        xnsp.cfgFlags = XNET_STARTUP_BYPASS_SECURITY;
        s_xn.xnetStartup(XNCALLER_SYSAPP, &xnsp);
        s_xn.wsaStartup(XNCALLER_SYSAPP, MAKEWORD(2, 2), &wsa);
    }
    s_xn.ready = 1;
    return 1;
}

// GET /v1/launch: "N\t<online>\t..." and a "U\t<name>\t..." line per player; 1 when understood.
static int online_fetch(void)
{
    static char buf[4096];
    XNDNS *dns = NULL;
    WSAEVENT ev;
    SOCKET s;
    sockaddr_in to;
    int got = 0, n, ok = 0;
    const DWORD timeout = 6000;
    const char *p;
    s_askedAt = GetTickCount();
    if (!net_ready()) return 0;
    memset(&to, 0, sizeof(to));
    ev = s_xn.createEvent();
    if (ev == WSA_INVALID_EVENT) return 0;
    if (s_xn.dnsLookup(XNCALLER_SYSAPP, ONLINE_HOST, ev, &dns) == 0 && dns)
    {
        WaitForSingleObject(ev, 6000);
        if (dns->iStatus == 0 && dns->cina > 0) { to.sin_addr = dns->aina[0]; ok = 1; }
        s_xn.dnsRelease(XNCALLER_SYSAPP, dns);
    }
    s_xn.closeEvent(ev);
    if (!ok) return 0;
    to.sin_family = AF_INET;
    to.sin_port = htons(80);
    s = s_xn.socket(XNCALLER_SYSAPP, AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) return 0;
    s_xn.setopt(XNCALLER_SYSAPP, s, SOL_SOCKET, SO_RCVTIMEO, (const char *)&timeout, sizeof(timeout));
    s_xn.setopt(XNCALLER_SYSAPP, s, SOL_SOCKET, SO_SNDTIMEO, (const char *)&timeout, sizeof(timeout));
    {
        // the socket marked insecure (0x5801, as homebrew does): else a connection outside Xbox Live never opens
        const BOOL yes = TRUE;
        s_xn.setopt(XNCALLER_SYSAPP, s, SOL_SOCKET, 0x5801, (const char *)&yes, sizeof(yes));
    }
    ok = 0;
    if (s_xn.connect(XNCALLER_SYSAPP, s, (const sockaddr *)&to, sizeof(to)) == 0)
    {
        static const char ask[] = "GET /v1/launch HTTP/1.0\r\nHost: " ONLINE_HOST "\r\nUser-Agent: LAIKA-Plugin\r\nConnection: close\r\n\r\n";
        if (s_xn.send(XNCALLER_SYSAPP, s, (char *)ask, sizeof(ask) - 1, 0) == (int)sizeof(ask) - 1)
        {
            while (got < (int)sizeof(buf) - 1 && (n = s_xn.recv(XNCALLER_SYSAPP, s, buf + got, sizeof(buf) - 1 - got, 0)) > 0) got += n;
            ok = 1;
        }
    }
    if (!ok) { }
    s_xn.close(XNCALLER_SYSAPP, s);
    buf[got] = 0;
    if (!ok || strncmp(buf, "HTTP/1.", 7) || atoi(buf + 9) != 200 || (p = strstr(buf, "\r\n\r\n")) == NULL) return 0;
    {
        // "U\t<name>\t<country>\t<avatar>\t<status>\t<in a room>\t<seconds playing>": into the list not shown now
        // (two lists, the shown one swapped when the new one is whole: the Guide's thread reads it)
        OnlineList *list = &s_lists[s_listShown ^ 1];
        int online = -1;
        list->count = 0;
        for (p += 4; *p; )
        {
            const char *end = strchr(p, '\n');
            if (p[0] == 'N' && p[1] == '\t') online = atoi(p + 2);
            else if (p[0] == 'U' && p[1] == '\t' && list->count < ONLINE_LIST_MAX)
            {
                const char *f[7];
                int n = 0, len[7], k;
                const char *q = p + 2;
                while (n < 7)
                {
                    const char *tab = strchr(q, '\t');
                    const char *stop = tab && (!end || tab < end) ? tab : end ? end : q + strlen(q);
                    f[n] = q;
                    len[n] = (int)(stop - q);
                    if (len[n] > 0 && q[len[n] - 1] == '\r') len[n]--;
                    n++;
                    if (stop != tab) break;
                    q = tab + 1;
                }
                if (n >= 4 && len[0] > 0)
                {
                    OnlineUser *u = &list->user[list->count++];
                    k = len[0] < (int)sizeof(u->name) - 1 ? len[0] : (int)sizeof(u->name) - 1;
                    memcpy(u->name, f[0], k);
                    u->name[k] = 0;
                    k = len[3] < (int)sizeof(u->game) - 1 ? len[3] : (int)sizeof(u->game) - 1;
                    memcpy(u->game, f[3], k);
                    u->game[k] = 0;
                    u->inRoom = n >= 5 ? atoi(f[4]) : 0;
                    u->playingS = n >= 6 ? atoi(f[5]) : 0;
                }
            }
            if (!end) break;
            p = end + 1;
        }
        if (online < 0) return 0;
        InterlockedExchange(&s_listShown, s_listShown ^ 1);
        s_onlineAt = GetTickCount();
        InterlockedExchange(&s_online, online);
    }
    return 1;
}

// Asked again when the last question is old enough.
static void online_refresh(void)
{
    if (!s_askedAt || GetTickCount() - s_askedAt >= ONLINE_EVERY_MS) online_fetch();
}

// ---- The plugin's texts in LAUNCH's languages (its notices, the Guide's strip and window) ----
// The language: LAUNCH's (data\settings.ini "lang=<code>"; "auto" the console's). Drawn with the console's own fonts:
// Russian and Chinese only when the console is in that language too (else English: no boxes), Arabic always English
// (the Xbox 360 has none).
enum { PT_ONLINE = 0, PT_INVITE_ROOM, PT_INVITE, PT_DM, PT_FRIEND, PT_CASE, PT_COUNT_ON, PT_RANGE, PT_NOBODY, PT_PLAYING, PT_INROOM,
       PT_OPEN64, PT_INVITES, PT_ONLINE1, PT_REPLY, PT_SENT, PT_SEND_FAIL, PT_CLOSE_TO_WRITE, PT_TEXTS };   // PT_ONLINE (with PT_ONLINE1): the start's welcome
enum { PL_ES = 0, PL_EN, PL_PT, PL_FR, PL_DE, PL_IT, PL_RU, PL_ZHCN, PL_ZHTW, PL_LANGS };
static const WCHAR *const s_ptext[PL_LANGS][PT_TEXTS] = {
    { L"Bienvenido a LAIKA Online \x00B7 %d usuarios conectados", L"%s te invita: %s (sala %s)", L"%s te invita: %s", L"Mensaje de %s en LAIKA 64",
      L"%s se conect\x00F3 a LAIKA Online", L"Chasis", L"%d en l\x00EDnea", L"%d\x2013%d de %d", L"Nadie en l\x00EDnea ahora", L"jugando %d min",
      L"en sala", L"\x00C1" L"brelo en LAIKA 64", L"invita: %s", L"Bienvenido a LAIKA Online \x00B7 1 usuario conectado",
      L"Responder a %s", L"Mensaje enviado a %s", L"No se pudo enviar a %s", L"Pulsa B y escribe tu respuesta" },
    { L"Welcome to LAIKA Online \x00B7 %d users online", L"%s invites you: %s (room %s)", L"%s invites you: %s", L"Message from %s on LAIKA 64",
      L"%s is now on LAIKA Online", L"Case", L"%d online", L"%d\x2013%d of %d", L"Nobody online right now", L"playing %d min",
      L"in a room", L"Open it in LAIKA 64", L"invites: %s", L"Welcome to LAIKA Online \x00B7 1 user online",
      L"Reply to %s", L"Message sent to %s", L"Could not send to %s", L"Press B to write your answer" },
    { L"Bem-vindo ao LAIKA Online \x00B7 %d usu\x00E1rios conectados", L"%s te convida: %s (sala %s)", L"%s te convida: %s", L"Mensagem de %s no LAIKA 64",
      L"%s entrou no LAIKA Online", L"Gabinete", L"%d online", L"%d\x2013%d de %d", L"Ningu\x00E9m online agora", L"jogando %d min",
      L"em sala", L"Abra no LAIKA 64", L"convida: %s", L"Bem-vindo ao LAIKA Online \x00B7 1 usu\x00E1rio conectado",
      L"Responder a %s", L"Mensagem enviada para %s", L"N\x00E3o foi poss\x00EDvel enviar para %s", L"Aperte B e escreva sua resposta" },
    { L"Bienvenue sur LAIKA Online \x00B7 %d utilisateurs connect\x00E9s", L"%s t'invite : %s (salon %s)", L"%s t'invite : %s", L"Message de %s sur LAIKA 64",
      L"%s s'est connect\x00E9 \x00E0 LAIKA Online", L"Bo\x00EEtier", L"%d en ligne", L"%d\x2013%d sur %d", L"Personne en ligne pour l'instant",
      L"joue depuis %d min", L"dans un salon", L"Ouvre-le dans LAIKA 64", L"invite : %s", L"Bienvenue sur LAIKA Online \x00B7 1 utilisateur connect\x00E9",
      L"R\x00E9pondre \x00E0 %s", L"Message envoy\x00E9 \x00E0 %s", L"Impossible d'envoyer \x00E0 %s", L"Appuie sur B et \x00E9" L"cris ta r\x00E9ponse" },
    { L"Willkommen bei LAIKA Online \x00B7 %d Nutzer online", L"%s l\x00E4" L"dt dich ein: %s (Raum %s)", L"%s l\x00E4" L"dt dich ein: %s", L"Nachricht von %s in LAIKA 64",
      L"%s ist jetzt in LAIKA Online", L"Geh\x00E4use", L"%d online", L"%d\x2013%d von %d", L"Gerade niemand online", L"spielt seit %d Min.",
      L"in einem Raum", L"In LAIKA 64 \x00F6" L"ffnen", L"l\x00E4" L"dt ein: %s", L"Willkommen bei LAIKA Online \x00B7 1 Nutzer online",
      L"%s antworten", L"Nachricht an %s gesendet", L"Senden an %s fehlgeschlagen", L"Dr\x00FC" L"ck B und schreib deine Antwort" },
    { L"Benvenuto su LAIKA Online \x00B7 %d utenti connessi", L"%s ti invita: %s (stanza %s)", L"%s ti invita: %s", L"Messaggio di %s su LAIKA 64",
      L"%s \x00E8 entrato in LAIKA Online", L"Case", L"%d online", L"%d\x2013%d di %d", L"Nessuno online ora", L"gioca da %d min",
      L"in stanza", L"Aprilo in LAIKA 64", L"invita: %s", L"Benvenuto su LAIKA Online \x00B7 1 utente connesso",
      L"Rispondi a %s", L"Messaggio inviato a %s", L"Impossibile inviare a %s", L"Premi B e scrivi la risposta" },
    { L"\x0414\x043E\x0431\x0440\x043E \x043F\x043E\x0436\x0430\x043B\x043E\x0432\x0430\x0442\x044C \x0432 LAIKA Online \x00B7 %d \x0432 \x0441\x0435\x0442\x0438", L"%s \x043F\x0440\x0438\x0433\x043B\x0430\x0448\x0430\x0435\x0442 \x0432\x0430\x0441: %s (\x043A\x043E\x043C\x043D\x0430\x0442\x0430 %s)",
      L"%s \x043F\x0440\x0438\x0433\x043B\x0430\x0448\x0430\x0435\x0442 \x0432\x0430\x0441: %s", L"\x0421\x043E\x043E\x0431\x0449\x0435\x043D\x0438\x0435 \x043E\x0442 %s \x0432 LAIKA 64",
      L"%s \x0442\x0435\x043F\x0435\x0440\x044C \x0432 LAIKA Online", L"\x041A\x043E\x0440\x043F\x0443\x0441", L"%d \x0432 \x0441\x0435\x0442\x0438",
      L"%d\x2013%d \x0438\x0437 %d", L"\x0421\x0435\x0439\x0447\x0430\x0441 \x043D\x0438\x043A\x043E\x0433\x043E \x043D\x0435\x0442 \x0432 \x0441\x0435\x0442\x0438",
      L"\x0438\x0433\x0440\x0430\x0435\x0442 %d \x043C\x0438\x043D", L"\x0432 \x043A\x043E\x043C\x043D\x0430\x0442\x0435",
      L"\x041E\x0442\x043A\x0440\x043E\x0439\x0442\x0435 \x0432 LAIKA 64", L"\x043F\x0440\x0438\x0433\x043B\x0430\x0448\x0430\x0435\x0442: %s", L"\x0414\x043E\x0431\x0440\x043E \x043F\x043E\x0436\x0430\x043B\x043E\x0432\x0430\x0442\x044C \x0432 LAIKA Online \x00B7 1 \x0432 \x0441\x0435\x0442\x0438",
      L"\x041E\x0442\x0432\x0435\x0442\x0438\x0442\x044C %s", L"\x0421\x043E\x043E\x0431\x0449\x0435\x043D\x0438\x0435 \x043E\x0442\x043F\x0440\x0430\x0432\x043B\x0435\x043D\x043E: %s", L"\x041D\x0435 \x0443\x0434\x0430\x043B\x043E\x0441\x044C \x043E\x0442\x043F\x0440\x0430\x0432\x0438\x0442\x044C: %s", L"\x041D\x0430\x0436\x043C\x0438\x0442\x0435 B \x0438 \x043D\x0430\x043F\x0438\x0448\x0438\x0442\x0435 \x043E\x0442\x0432\x0435\x0442" },
    { L"\x6B22\x8FCE\x6765\x5230 LAIKA Online \x00B7 %d \x4F4D\x7528\x6237\x5728\x7EBF", L"%s \x9080\x8BF7\x4F60\xFF1A%s\xFF08\x623F\x95F4 %s\xFF09", L"%s \x9080\x8BF7\x4F60\xFF1A%s",
      L"\x6765\x81EA %s \x7684 LAIKA 64 \x6D88\x606F", L"%s \x5DF2\x4E0A\x7EBF LAIKA Online", L"\x673A\x7BB1", L"%d \x4EBA\x5728\x7EBF", L"%d\x2013%d / %d",
      L"\x73B0\x5728\x6CA1\x6709\x4EBA\x5728\x7EBF", L"\x5DF2\x73A9 %d \x5206\x949F", L"\x5728\x623F\x95F4\x4E2D", L"\x5728 LAIKA 64 \x4E2D\x6253\x5F00",
      L"\x9080\x8BF7\xFF1A%s", L"\x6B22\x8FCE\x6765\x5230 LAIKA Online \x00B7 1 \x4F4D\x7528\x6237\x5728\x7EBF",
      L"\x56DE\x590D %s", L"\x6D88\x606F\x5DF2\x53D1\x9001\x7ED9 %s", L"\x65E0\x6CD5\x53D1\x9001\x7ED9 %s", L"\x6309 B \x540E\x8F93\x5165\x56DE\x590D" },
    { L"\x6B61\x8FCE\x4F86\x5230 LAIKA Online \x00B7 %d \x4F4D\x4F7F\x7528\x8005\x5728\x7DDA", L"%s \x9080\x8ACB\x4F60\xFF1A%s\xFF08\x623F\x9593 %s\xFF09", L"%s \x9080\x8ACB\x4F60\xFF1A%s",
      L"\x4F86\x81EA %s \x7684 LAIKA 64 \x8A0A\x606F", L"%s \x5DF2\x4E0A\x7DDA LAIKA Online", L"\x6A5F\x6BBC", L"%d \x4EBA\x5728\x7DDA", L"%d\x2013%d / %d",
      L"\x73FE\x5728\x6C92\x6709\x4EBA\x5728\x7DDA", L"\x5DF2\x73A9 %d \x5206\x9418", L"\x5728\x623F\x9593\x4E2D", L"\x5728 LAIKA 64 \x4E2D\x958B\x555F",
      L"\x9080\x8ACB\xFF1A%s", L"\x6B61\x8FCE\x4F86\x5230 LAIKA Online \x00B7 1 \x4F4D\x4F7F\x7528\x8005\x5728\x7DDA",
      L"\x56DE\x8986 %s", L"\x8A0A\x606F\x5DF2\x50B3\x9001\x7D66 %s", L"\x7121\x6CD5\x50B3\x9001\x7D66 %s", L"\x6309 B \x5F8C\x8F38\x5165\x56DE\x8986" },
};

static int plugin_lang(void)
{
    static char text[4096];
    static const char *const codes[PL_LANGS] = { "es", "en", "pt", "fr", "de", "it", "ru", "zh-cn", "zh-tw" };
    const DWORD console = XGetLanguage();
    char code[8] = "auto";
    const char *p;
    int n = read_data("settings.ini", text, sizeof(text) - 1), i, lang = -1;
    if (n > 0)
    {
        text[n] = 0;
        p = !strncmp(text, "lang=", 5) ? text + 5 : strstr(text, "\nlang=");
        if (p && p != text + 5) p += 6;
        if (p)
        {
            for (i = 0; i < 7 && p[i] && p[i] != '\r' && p[i] != '\n'; i++) code[i] = p[i];
            code[i] = 0;
        }
    }
    for (i = 0; i < PL_LANGS; i++)
        if (!_stricmp(code, codes[i])) lang = i;
    if (lang < 0)
    {
        // automatic (or Arabic): the console's language
        switch (console)
        {
        case XC_LANGUAGE_SPANISH: lang = !_stricmp(code, "ar") ? PL_EN : PL_ES; break;
        case XC_LANGUAGE_PORTUGUESE: lang = PL_PT; break;
        case XC_LANGUAGE_FRENCH: lang = PL_FR; break;
        case XC_LANGUAGE_GERMAN: lang = PL_DE; break;
        case XC_LANGUAGE_ITALIAN: lang = PL_IT; break;
        case XC_LANGUAGE_RUSSIAN: lang = PL_RU; break;
        case XC_LANGUAGE_SCHINESE: lang = PL_ZHCN; break;
        case XC_LANGUAGE_TCHINESE: lang = PL_ZHTW; break;
        default: lang = PL_EN;
        }
        if (!_stricmp(code, "ar")) lang = PL_EN;
    }
    // the console's fonts: Cyrillic and Chinese only when the console speaks them
    if (lang == PL_RU && console != XC_LANGUAGE_RUSSIAN) lang = PL_EN;
    if ((lang == PL_ZHCN || lang == PL_ZHTW) && console != XC_LANGUAGE_SCHINESE && console != XC_LANGUAGE_TCHINESE) lang = PL_EN;
    return lang;
}

// (read again at most every two seconds: a window asks for several texts at once)
static const WCHAR *ptext(int id)
{
    static int lang = -1;
    static DWORD at;
    if (lang < 0 || GetTickCount() - at > 2000) { lang = plugin_lang(); at = GetTickCount(); }
    return s_ptext[lang][id];
}

// "LAIKA Online: <n> en línea (<names>)" from the last answer; empty when none or too old.
static void online_line(WCHAR *out, int size)
{
    const LONG online = s_online;
    out[0] = 0;
    if (online < 0 || GetTickCount() - s_onlineAt > ONLINE_STALE_MS) return;
    _snwprintf(out, size - 1, ptext(online == 1 ? PT_ONLINE1 : PT_ONLINE), online);   // (the count only: no names shown)
    out[size - 1] = 0;
}

// One of LAUNCH's settings (data\settings.ini, "key=value" a line), read again each time: what is chosen in LAUNCH
// holds at once, and with another dashboard too (the file stays beside the plugin). `fallback` without the file or
// the key.
static int launch_setting(const char *key, int fallback)
{
    static char text[4096];
    char look[40];
    const char *p;
    int n = read_data("settings.ini", text, sizeof(text) - 1);
    if (n <= 0) return fallback;
    text[n] = 0;
    _snprintf(look, sizeof(look) - 1, "\n%s=", key);
    look[sizeof(look) - 1] = 0;
    if (!strncmp(text, look + 1, strlen(look + 1))) p = text + strlen(look + 1);
    else if ((p = strstr(text, look)) != NULL) p += strlen(look);
    else return fallback;
    return atoi(p);
}

// LAUNCH's "No molestar": its three notices of LAIKA Online off. Then the plugin says nothing either.
static int quiet(void)
{
    return !launch_setting("noticerooms", 1) && !launch_setting("noticegames", 1) && !launch_setting("noticeplayers", 1);
}

// UTF-8 (the server's) to UTF-16.
static void from_utf8(WCHAR *out, int size, const char *in)
{
    int n = 0;
    const unsigned char *p = (const unsigned char *)in;
    while (*p && n < size - 1)
    {
        DWORD c = *p++;
        if (c >= 0xE0 && p[0] && p[1]) { c = ((c & 0x0F) << 12) | ((p[0] & 0x3F) << 6) | (p[1] & 0x3F); p += 2; }
        else if (c >= 0xC0 && p[0]) { c = ((c & 0x1F) << 6) | (p[0] & 0x3F); p++; }
        out[n++] = (WCHAR)c;
    }
    out[n] = 0;
}

// ---- LAIKA's notices inside the games: the player's inbox on the server (a WebSocket, as LAIKA 64's) ----
// Opened only with LAUNCH's "Avisos en juegos" on (Ajustes > Online), its account linked (data\account.txt) and not
// "No molestar"; closed again when any of them changes (looked at every few seconds). The server keeps it asleep:
// the "p" every half minute it answers without waking (no database read). Its lines: "invite\t<from>\t<game>\t<code>\t
// <room>" and "dm\t<from>". Inside LAIKA 64 nothing is said (it says it itself). A thread of its own (a connection
// may wait seconds); retried after 30 s, then longer, up to 5 minutes.
#define LAIKA64_TITLE 0x4C4B3634   // (LAIKA 64's own ID since 2026-11-23; 0x48413632 was Harissa64 V2's, shared)
#define INVITE_KEEP_MS (10 * 60 * 1000)
struct Invite { DWORD at; char from[24], game[48], code[8], room[48]; };
static Invite s_invite;                 // the last invitation (the Guide's window shows it on top for a while)
static volatile LONG s_inviteSet;
// The last message received over a game (the Guide's LAIKA row shows it, A answers it: reply_start, below).
#define DM_KEEP_MS (10 * 60 * 1000)
struct LastDm { DWORD at; char from[24], text[160]; };
static LastDm s_dm;
static volatile LONG s_dmSet;

static int account(char *name, int nameSize, char *token, int tokenSize)
{
    char text[400];
    const char *p;
    int n = read_data("account.txt", text, sizeof(text) - 1), i;
    name[0] = token[0] = 0;
    if (n <= 0) return 0;
    text[n] = 0;
    if ((p = strstr(text, "name=")) != NULL)
        for (p += 5, i = 0; *p && *p != '\r' && *p != '\n' && i < nameSize - 1; ) name[i++] = *p++, name[i] = 0;
    if ((p = strstr(text, "token=")) != NULL)
        for (p += 6, i = 0; *p && *p != '\r' && *p != '\n' && i < tokenSize - 1; ) token[i++] = *p++, token[i] = 0;
    return name[0] && token[0];
}

static int inbox_wanted(void)
{
    return launch_setting("gamenotices2", 1) && !quiet();   // (on unless turned off in LAUNCH since 12-24: ll_settings.cpp)
}

// A socket connected to the server (port 80), or INVALID_SOCKET.
static SOCKET server_connect(void)
{
    XNDNS *dns = NULL;
    WSAEVENT ev;
    SOCKET s;
    sockaddr_in to;
    const DWORD timeout = 10000;
    const BOOL yes = TRUE;
    int ok = 0;
    if (!net_ready()) return INVALID_SOCKET;
    memset(&to, 0, sizeof(to));
    ev = s_xn.createEvent();
    if (ev == WSA_INVALID_EVENT) return INVALID_SOCKET;
    if (s_xn.dnsLookup(XNCALLER_SYSAPP, ONLINE_HOST, ev, &dns) == 0 && dns)
    {
        WaitForSingleObject(ev, 6000);
        if (dns->iStatus == 0 && dns->cina > 0) { to.sin_addr = dns->aina[0]; ok = 1; }
        s_xn.dnsRelease(XNCALLER_SYSAPP, dns);
    }
    s_xn.closeEvent(ev);
    if (!ok) return INVALID_SOCKET;
    to.sin_family = AF_INET;
    to.sin_port = htons(80);
    s = s_xn.socket(XNCALLER_SYSAPP, AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) return INVALID_SOCKET;
    s_xn.setopt(XNCALLER_SYSAPP, s, SOL_SOCKET, SO_RCVTIMEO, (const char *)&timeout, sizeof(timeout));
    s_xn.setopt(XNCALLER_SYSAPP, s, SOL_SOCKET, SO_SNDTIMEO, (const char *)&timeout, sizeof(timeout));
    s_xn.setopt(XNCALLER_SYSAPP, s, SOL_SOCKET, 0x5801, (const char *)&yes, sizeof(yes));   // (insecure: outside Xbox Live)
    if (s_xn.connect(XNCALLER_SYSAPP, s, (const sockaddr *)&to, sizeof(to)) != 0) { s_xn.close(XNCALLER_SYSAPP, s); return INVALID_SOCKET; }
    return s;
}

// ---- What the player is playing, told to the server: an Xbox 360 or Arcade game of LAUNCH's library (its name from
// data\names360.txt, "<title ID> <name>") shows in LAIKA Online as what that player plays and for how long, as LAIKA
// 64's games do - LAUNCH itself is closed then. GET /v1/launch?g=&t=&s=<name> (the linked account's), at the game's
// start and every PRESENCE_S; the answer not read. A short thread (a connection may wait seconds).
#define PRESENCE_S 120
static char s_presName[64];

static void url_put(char *out, int size, const char *s)
{
    static const char hex[] = "0123456789ABCDEF";
    int o = (int)strlen(out);
    for (; *s && o < size - 4; s++)
    {
        const unsigned char c = (unsigned char)*s;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.') out[o++] = (char)c;
        else { out[o++] = '%'; out[o++] = hex[c >> 4]; out[o++] = hex[c & 15]; }
    }
    out[o] = 0;
}

// The game's name as the library has it ("" when it is not there).
static void presence_name(DWORD title, char *out, int size)
{
    static char names[16384];
    char key[12];
    const char *p;
    int i;
    out[0] = 0;
    if (read_data("names360.txt", names, sizeof(names)) <= 0) return;
    _snprintf(key, sizeof(key) - 1, "%08lX ", title);
    key[sizeof(key) - 1] = 0;
    for (p = names; (p = strstr(p, key)) != NULL; p++)
        if (p == names || p[-1] == '\n')
        {
            for (p += 9, i = 0; *p && *p != '\r' && *p != '\n' && i < size - 1; ) out[i++] = *p++;
            out[i] = 0;
            return;
        }
}

static DWORD __stdcall presence_thread(LPVOID)
{
    char name[32], token[64], ask[512];
    SOCKET s;
    if (!account(name, sizeof(name), token, sizeof(token))) return 0;
    strcpy(ask, "GET /v1/launch?g=");
    url_put(ask, sizeof(ask), name);
    strcat(ask, "&t=");
    url_put(ask, sizeof(ask), token);
    strcat(ask, "&s=");
    url_put(ask, sizeof(ask), s_presName);
    if (strlen(ask) > sizeof(ask) - 120) return 0;
    strcat(ask, " HTTP/1.0\r\nHost: " ONLINE_HOST "\r\nUser-Agent: LAIKA-Plugin\r\nConnection: close\r\n\r\n");
    SecureZeroMemory(token, sizeof(token));
    if ((s = server_connect()) == INVALID_SOCKET) return 0;
    if (s_xn.send(XNCALLER_SYSAPP, s, ask, (int)strlen(ask), 0) > 0)
    {
        char buf[256];
        while (s_xn.recv(XNCALLER_SYSAPP, s, buf, sizeof(buf), 0) > 0) {}   // (the answer let through, not read)
    }
    SecureZeroMemory(ask, sizeof(ask));
    s_xn.close(XNCALLER_SYSAPP, s);
    return 0;
}

// ---- A message answered from the Guide (proto_guia_responder 1-3, 12-24): A on the LAIKA row while it shows the last
// message opens the console's keyboard (the message under its title); what is typed goes to the server as LAIKA 64's
// messages do (GET /v1/dm, the linked account's) and a notice says it went. A thread of its own: the keyboard waits for
// the player, the connection may wait seconds.
static volatile LONG s_replying;
static DWORD s_replyUser;   // the controller that pressed A in the Guide (XUIMessagePress): the keyboard's

static void to_utf8(char *out, int size, const WCHAR *in)
{
    int n = 0;
    for (; *in && n < size - 4; in++)
    {
        const DWORD c = *in;
        if (c < 0x80) out[n++] = (char)c;
        else if (c < 0x800) { out[n++] = (char)(0xC0 | (c >> 6)); out[n++] = (char)(0x80 | (c & 0x3F)); }
        else { out[n++] = (char)(0xE0 | (c >> 12)); out[n++] = (char)(0x80 | ((c >> 6) & 0x3F)); out[n++] = (char)(0x80 | (c & 0x3F)); }
    }
    out[n] = 0;
}

// The answer sent; 1 when the server said OK (after its headers: ~600 bytes from Cloudflare, more than the 512 read at
// first - "not sent" said of a message that went, 12-24).
static int reply_send(const char *to, const char *text)
{
    static char buf[4096];
    char name[32], token[64], ask[1400];
    const char *body;
    SOCKET s;
    int got = 0, n;
    if (!account(name, sizeof(name), token, sizeof(token))) return 0;
    strcpy(ask, "GET /v1/dm?g=");
    url_put(ask, sizeof(ask), name);
    strcat(ask, "&t=");
    url_put(ask, sizeof(ask), token);
    strcat(ask, "&to=");
    url_put(ask, sizeof(ask), to);
    strcat(ask, "&text=");
    url_put(ask, sizeof(ask), text);
    SecureZeroMemory(token, sizeof(token));
    if (strlen(ask) > sizeof(ask) - 120) { SecureZeroMemory(ask, sizeof(ask)); return 0; }
    strcat(ask, " HTTP/1.0\r\nHost: " ONLINE_HOST "\r\nUser-Agent: LAIKA-Plugin\r\nConnection: close\r\n\r\n");
    if ((s = server_connect()) == INVALID_SOCKET) { SecureZeroMemory(ask, sizeof(ask)); return 0; }
    n = (int)strlen(ask);
    if (s_xn.send(XNCALLER_SYSAPP, s, ask, n, 0) == n)
        while (got < (int)sizeof(buf) - 1 && (n = s_xn.recv(XNCALLER_SYSAPP, s, buf + got, sizeof(buf) - 1 - got, 0)) > 0) got += n;
    SecureZeroMemory(ask, sizeof(ask));
    s_xn.close(XNCALLER_SYSAPP, s);
    buf[got] = 0;
    body = strstr(buf, "\r\n\r\n");
    return body && !strncmp(body + 4, "OK", 2);
}

static DWORD __stdcall reply_thread(LPVOID)
{
    static WCHAR typed[121], head[64], said[121];
    WCHAR who[24];
    char to[24], text[400];
    XOVERLAPPED ov;
    DWORD r;
    __try
    {
        strncpy(to, s_dm.from, sizeof(to) - 1);
        to[sizeof(to) - 1] = 0;
        from_utf8(who, 24, to);
        from_utf8(said, 121, s_dm.text);
        _snwprintf(head, 63, ptext(PT_REPLY), who);
        head[63] = 0;
        typed[0] = 0;
        Sleep(300);   // (the Guide's press done first)
        // The controller that pressed A (12-24: XUSER_INDEX_ANY, then the first controller's, left the keyboard waiting
        // for a pad nobody held - the Guide hung with it).
        {
            // The Guide closed first (12-24: the keyboard over the open Guide hung the console at the first key): the
            // system's XN_SYS_UI saying its UI went away, waited for a minute at most (else no keyboard at all).
            HANDLE l = XNotifyCreateListener(XNOTIFY_SYSTEM);
            DWORD id = 0, waited = 0;
            ULONG_PTR param = 0;
            int closed = 0;
            if (l)
            {
                while (!closed && waited < 60000)
                {
                    while (XNotifyGetNext(l, 0, &id, &param))
                        if (id == XN_SYS_UI && !param) closed = 1;
                    if (!closed) { Sleep(50); waited += 50; }
                }
                CloseHandle(l);
            }
            if (!closed) { InterlockedExchange(&s_replying, 0); return 0; }
            Sleep(250);
        }
        memset(&ov, 0, sizeof(ov));
        r = XShowKeyboardUI(s_replyUser, VKBD_DEFAULT, L"", head, said, typed, 121, &ov);
        if (r == ERROR_IO_PENDING)
        {
            // waited here at most 3 minutes; then taken away (nothing left on the screen holding the Guide)
            DWORD waited = 0;
            while (!XHasOverlappedIoCompleted(&ov) && waited < 180000) { Sleep(100); waited += 100; }
            if (!XHasOverlappedIoCompleted(&ov)) XCancelOverlapped(&ov);
            r = XGetOverlappedResult(&ov, NULL, TRUE);
            if (r == ERROR_SUCCESS && typed[0])
            {
                const int ok = reply_send(to, (to_utf8(text, sizeof(text), typed), text));
                WCHAR note[120];
                _snwprintf(note, 119, ptext(ok ? PT_SENT : PT_SEND_FAIL), who);
                note[119] = 0;
                notify(14, note);
                if (ok) InterlockedExchange(&s_dmSet, 0);   // (answered: the row is LAIKA Online again)
            }
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { }
    InterlockedExchange(&s_replying, 0);
    return 0;
}

static void reply_start(DWORD user)
{
    HANDLE t = NULL;
    DWORD tid = 0;
    if (InterlockedCompareExchange(&s_replying, 1, 0)) return;   // (one keyboard at a time)
    s_replyUser = user < 4 ? user : 0;
    ExCreateThread(&t, 0x8000, &tid, (PVOID)XapiThreadStartup, reply_thread, NULL, EX_CREATE_FLAG_SYSTEM);
    if (t) CloseHandle(t);
    else InterlockedExchange(&s_replying, 0);
}

// A message waiting for an answer (the last one, younger than DM_KEEP_MS).
static int dm_waiting(void) { return s_dmSet && GetTickCount() - s_dm.at < DM_KEEP_MS; }

static void presence_tell(DWORD title)
{
    HANDLE t = NULL;
    DWORD tid = 0;
    presence_name(title, s_presName, sizeof(s_presName));
    if (!s_presName[0]) return;   // (not one of the library's Xbox 360 games)
    ExCreateThread(&t, 0x4000, &tid, (PVOID)XapiThreadStartup, presence_thread, NULL, EX_CREATE_FLAG_SYSTEM);
    if (t) CloseHandle(t);
}

// A text frame to the server (a client's frames are masked).
static int ws_send(SOCKET s, const char *text)
{
    unsigned char frame[160];
    const int n = (int)strlen(text);
    const unsigned char mask[4] = { 0x4C, 0x41, 0x49, 0x4B };
    int i;
    if (n > 120) return 0;
    frame[0] = 0x81;
    frame[1] = (unsigned char)(0x80 | n);
    memcpy(frame + 2, mask, 4);
    for (i = 0; i < n; i++) frame[6 + i] = (unsigned char)text[i] ^ mask[i & 3];
    return s_xn.send(XNCALLER_SYSAPP, s, (char *)frame, 6 + n, 0) == 6 + n;
}

// The next tab-separated field of `p` into `out`; the rest after it.
static const char *field(const char *p, char *out, int size)
{
    int i = 0;
    while (*p && *p != '\t' && *p != '\n' && *p != '\r') { if (i < size - 1) out[i++] = *p; p++; }
    out[i] = 0;
    return *p == '\t' ? p + 1 : p;
}

static void inbox_line(const char *line)
{
    WCHAR text[200], from[24], game[48], room[48];
    char kind[12];
    const DWORD title = s_currentTitle ? s_currentTitle() : 0;
    const char *p = field(line, kind, sizeof(kind));
    write_data("plugin_log.txt", "inbox: ", 1);
    write_data("plugin_log.txt", kind, 1);
    write_data("plugin_log.txt", "\r\n", 1);
    if (!strcmp(kind, "invite"))
    {
        Invite in;
        memset(&in, 0, sizeof(in));
        p = field(p, in.from, sizeof(in.from));
        p = field(p, in.game, sizeof(in.game));
        p = field(p, in.code, sizeof(in.code));
        field(p, in.room, sizeof(in.room));
        in.at = GetTickCount();
        s_invite = in;
        InterlockedExchange(&s_inviteSet, 1);
        if (title == LAIKA64_TITLE || quiet() || !launch_setting("gameinvites", 1)) return;
        from_utf8(from, 24, in.from);
        from_utf8(game, 48, in.game);
        from_utf8(room, 48, in.room);
        if (room[0]) _snwprintf(text, 199, ptext(PT_INVITE_ROOM), from, game, room);
        else _snwprintf(text, 199, ptext(PT_INVITE), from, game);
    }
    else if (!strcmp(kind, "dm"))
    {
        // "dm\t<from>\t<text>": who and what it says ("<from>: <text>"); a server of before told only who
        char who[24], said[160];
        WCHAR words[121];
        field(field(p, who, sizeof(who)), said, sizeof(said));
        if (title == LAIKA64_TITLE) return;
        if (who[0] && said[0])
        {
            // kept for the Guide (its row, A to answer)
            InterlockedExchange(&s_dmSet, 0);
            s_dm.at = GetTickCount();
            strncpy(s_dm.from, who, sizeof(s_dm.from) - 1);
            s_dm.from[sizeof(s_dm.from) - 1] = 0;
            strncpy(s_dm.text, said, sizeof(s_dm.text) - 1);
            s_dm.text[sizeof(s_dm.text) - 1] = 0;
            InterlockedExchange(&s_dmSet, 1);
        }
        if (quiet() || !launch_setting("gamemsgs", 1)) return;
        from_utf8(from, 24, who);
        from_utf8(words, 121, said);
        if (words[0]) _snwprintf(text, 199, L"%s: %s", from, words);
        else _snwprintf(text, 199, ptext(PT_DM), from);
    }
    else if (!strcmp(kind, "friend"))
    {
        // a friend come online (the server tells it once, when it was unseen for five minutes)
        char who[24];
        field(p, who, sizeof(who));
        if (!who[0] || title == LAIKA64_TITLE || quiet() || !launch_setting("gamefriends", 0)) return;
        from_utf8(from, 24, who);
        _snwprintf(text, 199, ptext(PT_FRIEND), from);
    }
    else return;
    text[199] = 0;
    notify(14, text);
}

// One connection, kept until it fails or is not wanted any more; 1 when it opened.
static int inbox_session(void)
{
    static char buf[2048];
    char name[24], token[64], ask[400];
    SOCKET s;
    int got = 0, n, opened = 0;
    DWORD pingAt;
    if (!account(name, sizeof(name), token, sizeof(token))) return 0;
    if ((s = server_connect()) == INVALID_SOCKET) return 0;
    _snprintf(ask, sizeof(ask) - 1, "GET /v1/inbox?g=%s&t=%s&w=1 HTTP/1.1\r\nHost: " ONLINE_HOST "\r\nUser-Agent: LAIKA-Plugin\r\n"
              "Upgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: TEFJS0EgTGF1bmNoIGluYm94IQ==\r\nSec-WebSocket-Version: 13\r\n\r\n", name, token);
    ask[sizeof(ask) - 1] = 0;
    SecureZeroMemory(token, sizeof(token));
    n = (int)strlen(ask);
    if (s_xn.send(XNCALLER_SYSAPP, s, ask, n, 0) != n) { SecureZeroMemory(ask, sizeof(ask)); s_xn.close(XNCALLER_SYSAPP, s); return 0; }
    SecureZeroMemory(ask, sizeof(ask));
    // the answer's head: "HTTP/1.1 101" and its end
    while (got < (int)sizeof(buf) - 1 && !strstr(buf, "\r\n\r\n"))
    {
        n = s_xn.recv(XNCALLER_SYSAPP, s, buf + got, sizeof(buf) - 1 - got, 0);
        if (n <= 0) break;
        got += n;
        buf[got] = 0;
    }
    if (strncmp(buf, "HTTP/1.1 101", 12) || !strstr(buf, "\r\n\r\n")) { s_xn.close(XNCALLER_SYSAPP, s); return 0; }
    {
        // what came after the head: the first frames already
        const int head = (int)(strstr(buf, "\r\n\r\n") + 4 - buf);
        memmove(buf, buf + head, got - head);
        got -= head;
    }
    opened = 1;
    write_data("plugin_log.txt", "inbox: open\r\n", 1);
    pingAt = GetTickCount();
    for (;;)
    {
        // whole frames out of the buffer (the server's are not masked; short ones)
        while (got >= 2)
        {
            const int op = buf[0] & 0x0F;
            int len = buf[1] & 0x7F, hdr = 2;
            if (len == 126) { if (got < 4) break; len = ((unsigned char)buf[2] << 8) | (unsigned char)buf[3]; hdr = 4; }
            else if (len == 127) { got = 0; break; }   // (never this long: dropped)
            if (len >= (int)sizeof(buf) - 8) { got = 0; break; }
            if (got < hdr + len) break;
            if (op == 1)
            {
                char line[400];
                const int k = len < (int)sizeof(line) - 1 ? len : (int)sizeof(line) - 1;
                memcpy(line, buf + hdr, k);
                line[k] = 0;
                inbox_line(line);
            }
            else if (op == 8) { s_xn.close(XNCALLER_SYSAPP, s); return opened; }
            memmove(buf, buf + hdr + len, got - hdr - len);
            got -= hdr + len;
        }
        if (!inbox_wanted()) { s_xn.close(XNCALLER_SYSAPP, s); return opened; }
        if (GetTickCount() - pingAt >= 30000)
        {
            if (!ws_send(s, "p")) break;
            pingAt = GetTickCount();
        }
        n = s_xn.recv(XNCALLER_SYSAPP, s, buf + got, sizeof(buf) - got, 0);
        if (n > 0) got += n;
        else if (n == 0) break;   // closed
        else if (s_xn.lastError() != WSAETIMEDOUT) break;
    }
    s_xn.close(XNCALLER_SYSAPP, s);
    return opened;
}

static DWORD __stdcall inbox_thread(LPVOID)
{
    DWORD wait = 30000;
    for (;;)
    {
        if (!inbox_wanted()) { Sleep(5000); continue; }
        if (inbox_session()) wait = 30000;   // (it had opened: tried again soon)
        else if (wait < 300000) wait *= 2;
        if (!inbox_wanted()) continue;
        Sleep(wait);
    }
}

static void inbox_start(void)
{
    HANDLE t = NULL;
    DWORD tid = 0;
    ExCreateThread(&t, 0x8000, &tid, (PVOID)XapiThreadStartup, inbox_thread, NULL, EX_CREATE_FLAG_SYSTEM);
    if (t) CloseHandle(t);
}

// The notice at the console's start: LAIKA Online's players (none with LAUNCH's "No molestar", nor without an answer).
static void notify_status(DWORD kind)
{
    WCHAR online[160];
    if (quiet()) { write_data("plugin_log.txt", "notice: quiet (No molestar)\r\n", 1); return; }
    online_line(online, 160);
    if (online[0]) notify(kind, online);
}

// ---- The Guide: a line of LAIKA's on its Home tab (the temperatures, LAIKA Online's players) ----
// The Guide is drawn by xam with XUI, the same API as the titles', its functions exported by ordinal: its scenes are
// made by XuiSceneCreate (xam 855). That function is detoured (its first four instructions replaced by a jump to
// scene_hook; they run again from a trampoline, branches among them made absolute); on a scene whose path names
// "HomeTab" a text element is added. Nothing done when data\plugin_noguide.txt exists (a switch off, if it ever
// misbehaves).

typedef void *HXOBJ;
struct XVec3 { float x, y, z; };
struct XPropVal { DWORD type; DWORD value; DWORD pad[4]; };   // XUIElementPropVal: its type, then the union
typedef HRESULT(__stdcall *SceneCreateFn)(LPCWSTR base, LPCWSTR path, void *init, HXOBJ *scene);
typedef HRESULT(__stdcall *CreateObjectFn)(LPCWSTR cls, HXOBJ *obj);
typedef HRESULT(__stdcall *AddChildFn)(HXOBJ parent, HXOBJ child);
typedef HRESULT(__stdcall *SetBoundsFn)(HXOBJ obj, float w, float h);
typedef HRESULT(__stdcall *PositionFn)(HXOBJ obj, XVec3 *pos);
typedef HRESULT(__stdcall *SetTextFn)(HXOBJ obj, LPCWSTR text);
typedef HRESULT(__stdcall *PropIdFn)(HXOBJ obj, LPCWSTR name, DWORD *id);
typedef HRESULT(__stdcall *SetPropFn)(HXOBJ obj, DWORD id, DWORD index, const XPropVal *val);
typedef HRESULT(__stdcall *GetPropFn)(HXOBJ obj, DWORD id, DWORD index, XPropVal *val);
typedef HRESULT(__stdcall *ChildFn)(HXOBJ obj, HXOBJ *next);
typedef HRESULT(__stdcall *GetIdFn)(HXOBJ obj, LPCWSTR *id);
static SceneCreateFn s_sceneCreate;   // the original, through the trampoline
static CreateObjectFn s_xCreate;
static AddChildFn s_xAddChild;
static SetBoundsFn s_xSetBounds;
static PositionFn s_xSetPos, s_xGetPos;
static SetTextFn s_xSetText;
static PropIdFn s_xPropId;
static SetPropFn s_xSetProp;
static GetPropFn s_xGetProp;
static ChildFn s_xFirstChild, s_xNext;
static GetIdFn s_xGetId;

// The trampoline and the instruction-cache flush, in a code section of their own (data is not executable); nops until
// used. Words 56..59: icbi 0,r3 / sync / isync / blr.
#define NOP4 0x60000000, 0x60000000, 0x60000000, 0x60000000
#pragma section(".lltr", read, execute)
__declspec(allocate(".lltr")) DWORD g_llTramp[64] = { NOP4, NOP4, NOP4, NOP4, NOP4, NOP4, NOP4, NOP4, NOP4, NOP4, NOP4, NOP4, NOP4, NOP4,
                                                     0x7C001FAC, 0x7C0004AC, 0x4C00012C, 0x4E800020, NOP4 };

static void flush_code(const DWORD *p, int words)
{
    typedef void(__stdcall * IcbiFn)(const void *line);
    const BYTE *a = (const BYTE *)((DWORD)p & ~31), *end = (const BYTE *)(p + words);
    for (; a < end; a += 32)
    {
        __dcbst(0, a);
        __sync();
        ((IcbiFn)&g_llTramp[56])(a);
    }
}

// A jump to `to` through r11 and the count register (both free at a function's entry), four words at `w`.
static void put_jump(DWORD *w, DWORD to, int link)
{
    w[0] = 0x3D600000 | (to >> 16);       // lis r11, to@h
    w[1] = 0x616B0000 | (to & 0xFFFF);    // ori r11, r11, to@l
    w[2] = 0x7D6903A6;                    // mtctr r11
    w[3] = link ? 0x4E800421 : 0x4E800420;   // bctrl / bctr
}

// `target`'s first four instructions moved to the trampoline (a relative b/bl made absolute; a conditional branch or a
// return among them: not hooked) and replaced by a jump to `hook`; 1, else < 0.
static int detour(DWORD *target, void *hook, void **orig)
{
    DWORD *tr = g_llTramp;
    int i, o = 0;
    for (i = 0; i < 4; i++)
    {
        const DWORD ins = target[i], op = ins >> 26;
        if (op == 16 || (op == 19 && ((ins >> 1) & 0x3FF) == 16)) return -2;
        if (op == 18)
        {
            DWORD li = ins & 0x03FFFFFC, dest;
            if (li & 0x02000000) li |= 0xFC000000;
            dest = (ins & 2) ? li : (DWORD)&target[i] + li;
            if (o + 4 > 48) return -3;
            put_jump(&tr[o], dest, ins & 1);
            o += 4;
        }
        else tr[o++] = ins;
    }
    put_jump(&tr[o], (DWORD)&target[4], 0);
    o += 4;
    flush_code(tr, o);
    *orig = tr;
    put_jump(target, (DWORD)hook, 0);
    flush_code(target, 4);
    return 1;
}

// The lowest shown child's y (the Home tab's buttons: x 0, one every 28); -28 with none. Hidden ones (the sign-in
// buttons of a signed-in profile) skipped: their "Show" property.
static float guide_bottom(HXOBJ scene)
{
    HXOBJ a = NULL;
    float y = -28.0f;
    int n = 0;
    for (s_xFirstChild(scene, &a); a && n < 40; s_xNext(a, &a), n++)
    {
        XVec3 p = { 0, 0, 0 };
        XPropVal shown;
        DWORD showId = 0;
        memset(&shown, 0, sizeof(shown));
        if (s_xPropId(a, L"Show", &showId) >= 0 && s_xGetProp(a, showId, 0, &shown) >= 0 && shown.type == 1 && !shown.value)
            continue;
        s_xGetPos(a, &p);
        if (p.y > y) y = p.y;
    }
    return y;
}

// ---- The strip under the Home tab's buttons (prototype "D en blanco"): a white band, three rings (CPU, GPU, RAM:
// green, amber from 60, red from 75, filled to t/90) with the degrees inside, and LAIKA Online's players on the right.
// Built of the Guide's own XUI pieces: XuiFigure polygons (the band, the rings, the dot) and XuiText. The Guide's
// scene units: its buttons 28 high, the panel about 323 wide.
static HXOBJ s_lastFig;   // the figure guide_poly made last
static int s_marked;           // the guard's mark done this boot
struct XFigPoint { float x, y, c1x, c1y, c2x, c2y; BOOL smooth; };   // XUIFigurePoint
typedef HRESULT(__stdcall *FigFillFn)(HXOBJ obj, DWORD type, DWORD color, void *stops, int count, float angle, const void *scale, const void *trans);
typedef HRESULT(__stdcall *FigShapeFn)(HXOBJ obj, const XFigPoint *points, int count);
typedef HRESULT(__stdcall *FigCloseFn)(HXOBJ obj, BOOL close);
static FigFillFn s_xFigFill;
static FigShapeFn s_xFigShape;
static FigCloseFn s_xFigClose;
#define STRIP_W 323.0f
#define STRIP_H 40.0f

// A filled polygon (its points in the scene's units); placed at its own corner, its bounds those of its points (no
// scaling by XUI).
static int guide_poly(HXOBJ scene, const float *xy, int count, DWORD color)
{
    static XFigPoint pts[64];
    HXOBJ f = NULL;
    XVec3 pos = { 0, 0, 0 };
    float minX = 1e9f, minY = 1e9f, maxX = -1e9f, maxY = -1e9f;
    int i;
    HRESULT hr;
    if (count > 64 || count < 3) return 0;
    for (i = 0; i < count; i++)
    {
        if (xy[2 * i] < minX) minX = xy[2 * i];
        if (xy[2 * i] > maxX) maxX = xy[2 * i];
        if (xy[2 * i + 1] < minY) minY = xy[2 * i + 1];
        if (xy[2 * i + 1] > maxY) maxY = xy[2 * i + 1];
    }
    for (i = 0; i < count; i++)
    {
        pts[i].x = pts[i].c1x = pts[i].c2x = xy[2 * i] - minX;
        pts[i].y = pts[i].c1y = pts[i].c2y = xy[2 * i + 1] - minY;
        pts[i].smooth = FALSE;
    }
    if ((hr = s_xCreate(L"XuiFigure", &f)) < 0 || !f) return 0;
    s_xSetBounds(f, maxX - minX, maxY - minY);
    pos.x = minX;
    pos.y = minY;
    s_xSetPos(f, &pos);
    {
        static const float scale[2] = { 1.0f, 1.0f }, trans[2] = { 0.0f, 0.0f };   // (it reads them: no NULL)
        s_xFigFill(f, 1, color, NULL, 0, 0.0f, scale, trans);   // XUI_FILL_SOLID
    }
    s_xFigShape(f, pts, count);
    s_xFigClose(f, TRUE);
    if ((hr = s_xAddChild(scene, f)) < 0) return 0;
    s_lastFig = f;
    return 1;
}

// A ring's arc from `from` degrees (0 = right, clockwise on screen) over `sweep`, radii r1 < r2: pieces of 10 degrees
// at most (the Guide fills a figure as a fan from its first point: a long curved band came out as a wedge).
static void guide_arc(HXOBJ scene, float cx, float cy, float r1, float r2, float from, float sweep, DWORD color)
{
    float xy[2 * 6];
    int piece, pieces, i, k;
    if (sweep < 2.0f) return;
    pieces = (int)((sweep + 9.9f) / 10.0f);
    for (piece = 0; piece < pieces; piece++)
    {
        const float a0 = from + sweep * piece / pieces, a1 = from + sweep * (piece + 1) / pieces;
        k = 0;
        for (i = 0; i <= 2; i++)
        {
            const float a = (a0 + (a1 - a0) * i / 2) * 3.14159265f / 180.0f;
            xy[k++] = cx + r2 * cosf(a);
            xy[k++] = cy + r2 * sinf(a);
        }
        for (i = 2; i >= 0; i--)
        {
            const float a = (a0 + (a1 - a0) * i / 2) * 3.14159265f / 180.0f;
            xy[k++] = cx + r1 * cosf(a);
            xy[k++] = cy + r1 * sinf(a);
        }
        guide_poly(scene, xy, 6, color);
    }
}

static void guide_rect(HXOBJ scene, float x, float y, float w, float h, DWORD color)
{
    const float xy[8] = { x, y, x + w, y, x + w, y + h, x, y + h };
    guide_poly(scene, xy, 4, color);
}

// A filled circle (convex: one figure).
static void guide_dot(HXOBJ scene, float cx, float cy, float r, DWORD color)
{
    float xy[2 * 40];
    int i;
    for (i = 0; i < 40; i++)
    {
        const float a = i * 2.0f * 3.14159265f / 40;
        xy[2 * i] = cx + r * cosf(a);
        xy[2 * i + 1] = cy + r * sinf(a);
    }
    guide_poly(scene, xy, 40, color);
}

static HXOBJ s_lastText;   // the last text guide_text made
static int s_textMode = 2; // how a text is made smaller: 2 its PointSize (sharp; 0 the element scaled, 1 TextScale: blurred)
typedef HRESULT(__stdcall *ScaleFn)(HXOBJ obj, const XVec3 *v);
static ScaleFn s_xSetScale, s_xSetPivot;   // xam 0x81A XuiElementSetScale, 0x818 XuiElementSetPivot

// A line of text in a box, drawn at `scale` of the Guide's one font size (about 15 units high): shrunk about the box's
// centre when centred (style 0x400), about its left edge otherwise. style: XUI_FONT_STYLE_* (0x400 centred, 0x1000
// vertically, 0x4 bold).
static int guide_text(HXOBJ scene, const WCHAR *text, float x, float y, float w, float h, DWORD color, DWORD style, float scale)
{
    static WCHAR kept[64][48];   // (XUI may keep the pointer: one buffer a text, a Guide's worth)
    static int turn;
    WCHAR *copy = kept[turn++ % 64];
    HXOBJ t = NULL;
    XVec3 pos = { 0, 0, 0 }, v3 = { 0, 0, 0 };
    XPropVal v;
    DWORD id = 0;
    HRESULT hr;
    wcsncpy(copy, text, 47);
    copy[47] = 0;
    pos.x = x;
    pos.y = y;
    if ((hr = s_xCreate(L"XuiText", &t)) < 0 || !t) return 0;
    s_xSetBounds(t, w, h);
    s_xSetPos(t, &pos);
    if (s_xPropId(t, L"TextColor", &id) >= 0)
    {
        memset(&v, 0, sizeof(v));
        v.type = 6;   // XUI_EPT_COLOR
        v.value = color;
        s_xSetProp(t, id, 0, &v);
    }
    if (s_xPropId(t, L"TextStyle", &id) >= 0)
    {
        memset(&v, 0, sizeof(v));
        v.type = 3;   // XUI_EPT_UNSIGNED
        v.value = style | 0x30;   // + no word wrap, a single line
        s_xSetProp(t, id, 0, &v);
    }
    if (scale < 0.99f && s_textMode)
    {
        // (s_textMode: 1 the text's own TextScale, 2 its PointSize - the default's share)
        const WCHAR *prop = s_textMode == 1 ? L"TextScale" : L"PointSize";
        if (s_xPropId(t, prop, &id) >= 0)
        {
            float size = scale;
            if (s_textMode == 2)
            {
                memset(&v, 0, sizeof(v));
                size = (s_xGetProp(t, id, 0, &v) >= 0 && v.type == 4 && *(float *)&v.value > 1.0f ? *(float *)&v.value : 14.0f) * scale;
            }
            memset(&v, 0, sizeof(v));
            v.type = 4;   // XUI_EPT_FLOAT
            *(float *)&v.value = size;
            hr = s_xSetProp(t, id, 0, &v);
        }
    }
    else if (scale < 0.99f && s_xSetScale && s_xSetPivot)
    {
        v3.x = (style & 0x400) ? w / 2 : 0.0f;
        v3.y = h / 2;
        s_xSetPivot(t, &v3);
        v3.x = v3.y = scale;
        v3.z = 1.0f;
        s_xSetScale(t, &v3);
    }
    s_xSetText(t, copy);
    if ((hr = s_xAddChild(scene, t)) < 0) return 0;
    s_lastText = t;
    return 1;
}

static DWORD heat(int t) { return t < 60 ? 0xFF46AA46 : t < 75 ? 0xFFE6AA28 : 0xFFD23C32; }

// The strip under the buttons (prototype T3): CPU, GPU, RAM and the case in two columns, two rows - the name over a thin
// bar (green, amber from 60 C, red from 75 C, filled to t/90 C), both units at its end ("55 oC \x00B7 131 oF": the Guide's
// font has neither the degree sign nor the ordinal one - a small raised "o"). No band: the Guide's own grey behind.
static void guide_line(HXOBJ scene)
{
    const WCHAR *names[4] = { L"CPU", L"GPU", L"RAM", ptext(PT_CASE) };
    unsigned char in[16], out[16];
    WCHAR line[32];
    int t[4], i;
    float top = guide_bottom(scene) + 28.0f + 5.0f;   // (a gap under the last button)
    {
        // at the foot of the tab, the same place with or without a profile signed in (its scene's height), never over
        // the buttons
        XPropVal hv;
        DWORD hid = 0;
        memset(&hv, 0, sizeof(hv));
        if (s_xPropId(scene, L"Height", &hid) >= 0 && s_xGetProp(scene, hid, 0, &hv) >= 0 && hv.type == 4)
        {
            const float foot = *(float *)&hv.value - 32.0f;
            if (foot > top) top = foot;
        }
    }
    memset(in, 0, sizeof(in));
    memset(out, 0, sizeof(out));
    in[0] = 0x07;
    HalSendSMCMessage(in, out);
    for (i = 0; i < 4; i++) t[i] = (out[1 + 2 * i] | out[2 + 2 * i] << 8) / 256;   // CPU, GPU, memory, case
    for (i = 0; i < 4; i++)
    {
        const float x = 10.0f + (i % 2) * 158.0f, y = top + 7.0f + (i / 2) * 16.0f, w = 145.0f;
        const int v = t[i] > 90 ? 90 : t[i] < 0 ? 0 : t[i];
        guide_text(scene, names[i], x, y - 9.0f, 70.0f, 18.0f, 0xFF646464, 0x1000, 0.56f);
        {
            const float endF = x + w - 10.0f, endC = endF - 36.0f;   // where each number ends
            _snwprintf(line, 31, L"%d", t[i]);
            line[31] = 0;
            guide_text(scene, line, endC - 30.0f, y - 9.0f, 30.0f, 18.0f, 0xFF3C3C3C, 0x200 | 0x1000 | 0x4, 0.56f);
            guide_text(scene, L"o", endC + 0.3f, y - 13.5f, 6.0f, 18.0f, 0xFF3C3C3C, 0x1000, 0.34f);
            guide_text(scene, L"C", endC + 3.8f, y - 9.0f, 10.0f, 18.0f, 0xFF3C3C3C, 0x1000 | 0x4, 0.56f);
            guide_text(scene, L"\x00B7", endC + 12.0f, y - 9.0f, 8.0f, 18.0f, 0xFF8C8C8C, 0x1000, 0.56f);
            _snwprintf(line, 31, L"%d", t[i] * 9 / 5 + 32);
            line[31] = 0;
            guide_text(scene, line, endF - 30.0f, y - 9.0f, 30.0f, 18.0f, 0xFF3C3C3C, 0x200 | 0x1000 | 0x4, 0.56f);
            guide_text(scene, L"o", endF + 0.3f, y - 13.5f, 6.0f, 18.0f, 0xFF3C3C3C, 0x1000, 0.34f);
            guide_text(scene, L"F", endF + 3.8f, y - 9.0f, 10.0f, 18.0f, 0xFF3C3C3C, 0x1000 | 0x4, 0.56f);
        }
        guide_rect(scene, x, y + 5.0f, w, 2.5f, 0xFFC8CAC8);
        if (v > 0) guide_rect(scene, x, y + 5.0f, w * v / 90.0f, 2.5f, heat(t[i]));
    }
}

static volatile LONG s_guideAsk;   // the Guide's Home tab opened

// ---- The "LAIKA Online" button on the Home tab, and its window ----
// The button: a class of ours derived from XuiNavButton (the base of the Guide's own buttons: looks and moves as they
// do, its visual "XuiButtonGuide" copied from the last one), put under the last button, the navigation linked both
// ways; on its right a round green dot and the count. A opens the window: a class of ours derived from XuiNavButton
// too (so it takes the focus and the pad), without a visual, drawn of figures and texts over the Guide; A or B close
// it (hidden; the focus back on the button).
struct XMsg { DWORD cbSize, message; BOOL handled; DWORD cbData; void *data; };   // XUIMessage
struct XKey { DWORD keyCode; WCHAR wch; DWORD flags; BYTE user; };                // XUIMessageInput
typedef HRESULT(__stdcall *ObjectProcFn)(HXOBJ obj, XMsg *msg, void *self);
struct XClassDesc   // XUIClass
{
    DWORD cbSize;
    LPCWSTR name, baseName, details;
    ObjectProcFn objectProc;
    HRESULT(__stdcall *createInstance)(HXOBJ obj, void **self);
    HRESULT(__stdcall *destroyInstance)(void *self);
    const void *propDefs;
    DWORD propDefCount;
    BOOL extension;
};
typedef HRESULT(__stdcall *RegisterClassFn)(const XClassDesc *desc, void **cls);
typedef HRESULT(__stdcall *SetFocusFn)(HXOBJ obj);
typedef HRESULT(__stdcall *ParentFn)(HXOBJ obj, HXOBJ *parent);
static RegisterClassFn s_xRegister;
static SetFocusFn s_xSetFocus;
static ParentFn s_xParent;
#define XM_SET_FOCUS_ 12
#define XM_KILL_FOCUS_ 13
#define XM_KEYDOWN_ 36
#define XM_PRESS_ 2021
#define PAD_A 0x5800
#define PAD_B 0x5801

static HXOBJ s_onlineBtn, s_onlineCount, s_window;

static HRESULT __stdcall class_create(HXOBJ, void **self) { static int one; *self = &one; return S_OK; }
static HRESULT __stdcall class_destroy(void *) { return S_OK; }

static int set_string(HXOBJ obj, const WCHAR *name, const WCHAR *text)
{
    XPropVal v;
    DWORD id = 0;
    if (s_xPropId(obj, name, &id) < 0) return 0;
    memset(&v, 0, sizeof(v));
    v.type = 5;   // XUI_EPT_STRING
    v.value = (DWORD)text;
    return s_xSetProp(obj, id, 0, &v) >= 0;
}

static void set_color(HXOBJ obj, DWORD color)
{
    XPropVal v;
    DWORD id = 0;
    if (!obj || s_xPropId(obj, L"TextColor", &id) < 0) return;
    memset(&v, 0, sizeof(v));
    v.type = 6;   // XUI_EPT_COLOR
    v.value = color;
    s_xSetProp(obj, id, 0, &v);
}

static void set_show(HXOBJ obj, BOOL show)
{
    XPropVal v;
    DWORD id = 0;
    if (!obj || s_xPropId(obj, L"Show", &id) < 0) return;
    memset(&v, 0, sizeof(v));
    v.type = 1;   // XUI_EPT_BOOL
    v.value = show;
    s_xSetProp(obj, id, 0, &v);
}

static int copy_prop(HXOBJ from, HXOBJ to, const WCHAR *name)
{
    XPropVal v;
    DWORD id = 0, id2 = 0;
    memset(&v, 0, sizeof(v));
    if (s_xPropId(from, name, &id) < 0 || s_xGetProp(from, id, 0, &v) < 0) return 0;
    if (s_xPropId(to, name, &id2) < 0) return 0;
    return s_xSetProp(to, id2, 0, &v) >= 0;
}


// The last shown button (the lowest), or NULL.
static HXOBJ guide_last(HXOBJ scene)
{
    HXOBJ a = NULL, last = NULL;
    float y = -1e9f;
    int n = 0;
    for (s_xFirstChild(scene, &a); a && n < 40; s_xNext(a, &a), n++)
    {
        XVec3 p = { 0, 0, 0 };
        XPropVal shown;
        DWORD showId = 0;
        memset(&shown, 0, sizeof(shown));
        if (s_xPropId(a, L"Show", &showId) >= 0 && s_xGetProp(a, showId, 0, &shown) >= 0 && shown.type == 1 && !shown.value)
            continue;
        s_xGetPos(a, &p);
        if (p.y > y) { y = p.y; last = a; }
    }
    return last;
}

// The window's state: a copy of the list taken when it opens, the first row shown, each row's pieces (changed in place
// as the list moves: their texts in buffers of their own, XUI keeps the pointer).
#define WINDOW_ROWS 5
#define PAD_UP 0x5810
#define PAD_DOWN 0x5811
#define PAD_STICK_UP 0x5820
#define PAD_STICK_DOWN 0x5821
struct WindowRow { HXOBJ circle, edge, edge2, edge3, initial, name, game, state, line; WCHAR initialText[2], nameText[24], gameText[48], stateText[24]; };
static OnlineList s_winList;
static int s_winTop, s_winSel;   // the first row shown, the selected one (in the list)
static HXOBJ s_winBar;            // the selection's green bar
static WindowRow s_rows[WINDOW_ROWS];
static HXOBJ s_winRange;
static WCHAR s_winRangeText[24];
static const DWORD s_rowColors[4] = { 0xFF5A78C8, 0xFFC86E3C, 0xFF9650AA, 0xFF3C968C };

static void fig_color(HXOBJ f, DWORD color)
{
    static const float scale[2] = { 1.0f, 1.0f }, trans[2] = { 0.0f, 0.0f };
    if (f) s_xFigFill(f, 1, color, NULL, 0, 0.0f, scale, trans);
}

// The rows from s_winTop: their texts and colours; a row without a player hidden.
static void window_rows(void)
{
    int i;
    for (i = 0; i < WINDOW_ROWS; i++)
    {
        WindowRow *r = &s_rows[i];
        const int k = s_winTop + i;
        const BOOL shown = k < s_winList.count;
        set_show(r->circle, shown);
        set_show(r->edge, shown);
        set_show(r->edge2, shown);
        set_show(r->edge3, shown);
        set_show(r->initial, shown);
        set_show(r->name, shown);
        set_show(r->game, shown);
        set_show(r->state, shown);
        set_show(r->line, shown && k != s_winSel && k + 1 != s_winSel);
        if (!shown) continue;
        {
            const OnlineUser *u = &s_winList.user[k];
            const DWORD c = s_rowColors[k & 3];
            from_utf8(r->nameText, 24, u->name);
            from_utf8(r->gameText, 48, u->game);
            if (u->invite)
            {
                WCHAR game[48];
                wcscpy(game, r->gameText);
                _snwprintf(r->gameText, 47, ptext(PT_INVITES), game);
                r->gameText[47] = 0;
            }
            r->initialText[0] = r->nameText[0] >= L'a' && r->nameText[0] <= L'z' ? (WCHAR)(r->nameText[0] - 32) : r->nameText[0];
            r->initialText[1] = 0;
            if (u->invite) wcsncpy(r->stateText, ptext(PT_OPEN64), 23);
            else if (u->playingS > 0) _snwprintf(r->stateText, 23, ptext(PT_PLAYING), (u->playingS + 59) / 60);
            else if (u->inRoom) wcsncpy(r->stateText, ptext(PT_INROOM), 23);
            else r->stateText[0] = 0;
            r->stateText[23] = 0;
            fig_color(r->circle, c);
            fig_color(r->edge3, (c & 0x00FFFFFF) | 0x20000000);
            fig_color(r->edge2, (c & 0x00FFFFFF) | 0x48000000);
            fig_color(r->edge, (c & 0x00FFFFFF) | 0x80000000);
            set_color(r->name, k == s_winSel ? 0xFFFFFFFF : 0xFF282828);
            set_color(r->game, k == s_winSel ? 0xFFD7F0D7 : 0xFF646464);
            set_color(r->state, k == s_winSel ? 0xFFD7F0D7 : 0xFF646464);
            s_xSetText(r->initial, r->initialText);
            s_xSetText(r->name, r->nameText);
            s_xSetText(r->game, r->gameText);
            s_xSetText(r->state, r->stateText);
        }
    }
    if (s_winBar)
    {
        XVec3 at = { 0.0f, 0.0f, 0.0f };
        at.y = 28.0f + (s_winSel - s_winTop) * 34.0f;
        s_xSetPos(s_winBar, &at);
        set_show(s_winBar, s_winList.count > 0);
    }
    if (s_winList.count > WINDOW_ROWS)
    {
        const int last = s_winTop + WINDOW_ROWS < s_winList.count ? s_winTop + WINDOW_ROWS : s_winList.count;
        _snwprintf(s_winRangeText, 23, ptext(PT_RANGE), s_winTop + 1, last, s_winList.count);
    }
    else _snwprintf(s_winRangeText, 23, ptext(PT_COUNT_ON), s_online > 0 ? s_online : s_winList.count);
    s_winRangeText[23] = 0;
    if (s_winRange) s_xSetText(s_winRange, s_winRangeText);
}

static void window_close(void)
{
    set_show(s_window, FALSE);
    if (s_onlineBtn) s_xSetFocus(s_onlineBtn);
}

static HRESULT __stdcall window_proc(HXOBJ, XMsg *msg, void *)
{
    if (!msg) return S_OK;
    if (msg->message == XM_KEYDOWN_ && msg->data)
    {
        const DWORD key = ((const XKey *)msg->data)->keyCode;
        msg->handled = TRUE;   // (the window keeps the pad: nothing moves under it)
        __try
        {
            if (key == PAD_A || key == PAD_B) window_close();
            else if ((key == PAD_DOWN || key == PAD_STICK_DOWN) && s_winSel + 1 < s_winList.count)
            {
                s_winSel++;
                if (s_winSel >= s_winTop + WINDOW_ROWS) s_winTop = s_winSel - WINDOW_ROWS + 1;
                window_rows();
            }
            else if ((key == PAD_UP || key == PAD_STICK_UP) && s_winSel > 0)
            {
                s_winSel--;
                if (s_winSel < s_winTop) s_winTop = s_winSel;
                window_rows();
            }
        }
        __except (EXCEPTION_EXECUTE_HANDLER) { }
    }
    else if (msg->message == XM_PRESS_) msg->handled = TRUE;
    return S_OK;
}

// The window: over the Home tab (its own space: XUI clips to it), drawn as the prototype - no buttons of its own (the
// Guide's footer says A and B already), no green but the dot.
static void window_open(void)
{
    static int registered;
    static WCHAR head[48];
    HXOBJ scene = NULL, w = NULL;
    const LONG online = s_online;
    XVec3 pos = { 0.0f, -2.0f, 0.0f };
    HRESULT hr;
    int i;
    if (!s_onlineBtn || s_xParent(s_onlineBtn, &scene) < 0 || !scene) return;
    if (!registered)
    {
        XClassDesc mine;
        void *handle = NULL;
        memset(&mine, 0, sizeof(mine));
        mine.cbSize = sizeof(mine);
        mine.name = L"LaikaOnlineWindow";
        mine.baseName = L"XuiNavButton";
        mine.objectProc = window_proc;
        mine.createInstance = class_create;
        mine.destroyInstance = class_destroy;
        if ((hr = s_xRegister(&mine, &handle)) < 0) return;
        registered = 1;
    }
    if (s_window) set_show(s_window, FALSE);   // (an earlier one: hidden, freed with the Guide's scene)
    if ((hr = s_xCreate(L"LaikaOnlineWindow", &w)) < 0 || !w) return;
    set_string(w, L"Id", L"LaikaOnlineWindow");
    set_string(w, L"NavUp", L"LaikaOnlineWindow");
    set_string(w, L"NavDown", L"LaikaOnlineWindow");
    s_xSetBounds(w, 323.0f, 208.0f);
    s_xSetPos(w, &pos);
    if ((hr = s_xAddChild(scene, w)) < 0) return;
    s_window = w;
    s_winList = s_lists[s_listShown];
    s_winTop = s_winSel = 0;
    if (s_inviteSet && GetTickCount() - s_invite.at < INVITE_KEEP_MS)
    {
        // the last invitation on top: who, "invita: <game>", and where to answer it
        OnlineUser *u;
        int k;
        if (s_winList.count == ONLINE_LIST_MAX) s_winList.count--;
        for (k = s_winList.count; k > 0; k--) s_winList.user[k] = s_winList.user[k - 1];
        s_winList.count++;
        u = &s_winList.user[0];
        memset(u, 0, sizeof(*u));
        strncpy(u->name, s_invite.from, sizeof(u->name) - 1);
        strncpy(u->game, s_invite.game, sizeof(u->game) - 1);
        u->invite = 1;
    }
    memset(s_rows, 0, sizeof(s_rows));
    // the Guide's light grey, its header lighter, rows 34 high with a line between them; the selected one green
    guide_rect(w, 0.0f, 0.0f, 323.0f, 208.0f, 0xFFDEE0DE);
    guide_rect(w, 0.0f, 0.0f, 323.0f, 28.0f, 0xFFE8E9E8);
    guide_rect(w, 0.0f, 27.0f, 323.0f, 1.0f, 0xFFC8CAC8);
    guide_dot(w, 12.0f, 14.0f, 3.0f, 0xFF4CB84C);
    guide_text(w, L"LAIKA Online", 20.0f, 1.0f, 200.0f, 26.0f, 0xFF282828, 0x1000, 0.66f);
    guide_text(w, L"", 180.0f, 1.0f, 133.0f, 26.0f, 0xFF646464, 0x200 | 0x1000, 0.56f);
    s_winRange = s_lastText;
    guide_rect(w, 0.0f, 0.0f, 323.0f, 34.0f, 0xFF107C10);
    s_winBar = s_lastFig;
    for (i = 0; i < WINDOW_ROWS; i++)
    {
        WindowRow *r = &s_rows[i];
        const float y = 28.0f + i * 34.0f, cy = y + 17.0f;
        guide_rect(w, 8.0f, y + 33.5f, 307.0f, 0.8f, 0xFFC8CAC8);
        r->line = s_lastFig;
        guide_dot(w, 19.0f, cy, 10.9f, 0x20FFFFFF);   // fading edges (XUI draws figures unsmoothed)
        r->edge3 = s_lastFig;
        guide_dot(w, 19.0f, cy, 10.6f, 0x48FFFFFF);
        r->edge2 = s_lastFig;
        guide_dot(w, 19.0f, cy, 10.3f, 0x80FFFFFF);
        r->edge = s_lastFig;
        guide_dot(w, 19.0f, cy, 10.0f, 0xFFFFFFFF);
        r->circle = s_lastFig;
        guide_text(w, L"", 9.0f, cy - 12.0f, 20.0f, 24.0f, 0xFFFFFFFF, 0x400 | 0x1000 | 0x4, 0.56f);
        r->initial = s_lastText;
        guide_text(w, L"", 36.0f, cy - 18.0f, 170.0f, 24.0f, 0xFF282828, 0x1000, 0.64f);
        r->name = s_lastText;
        guide_text(w, L"", 36.0f, cy - 3.0f, 190.0f, 24.0f, 0xFF646464, 0x1000, 0.56f);
        r->game = s_lastText;
        guide_text(w, L"", 180.0f, cy - 12.0f, 133.0f, 24.0f, 0xFF646464, 0x200 | 0x1000, 0.56f);
        r->state = s_lastText;
    }
    if (!s_winList.count) guide_text(w, ptext(PT_NOBODY), 12.0f, 40.0f, 300.0f, 24.0f, 0xFF787878, 0x1000, 0.60f);
    window_rows();
    s_xSetFocus(w);
}

static HRESULT __stdcall online_btn_proc(HXOBJ, XMsg *msg, void *)
{
    if (!msg) return S_OK;
    if (msg->message == XM_PRESS_)
    {
        msg->handled = TRUE;
        s_guideAsk = 1;   // (the list asked again if old)
        __try
        {
            // the row shows the last message: A answers it, on the keyboard of the controller that pressed
            DWORD user = 0;
            __try { if (msg->data && msg->cbData >= 5) user = ((const BYTE *)msg->data)[4]; }   // XUIMessagePress.UserIndex
            __except (EXCEPTION_EXECUTE_HANDLER) { }
            if (dm_waiting())
            {
                static WCHAR hint[48];
                wcsncpy(hint, ptext(PT_CLOSE_TO_WRITE), 47);
                hint[47] = 0;
                set_string(s_onlineBtn, L"Text", hint);   // (the keyboard comes once the Guide is closed: reply_thread)
                reply_start(user);
            }
            else window_open();
        }
        __except (EXCEPTION_EXECUTE_HANDLER) { }
    }
    else if (msg->message == XM_SET_FOCUS_) set_color(s_onlineCount, 0xFFFFFFFF);
    else if (msg->message == XM_KILL_FOCUS_) set_color(s_onlineCount, 0xFF464646);
    return S_OK;
}

static void online_button(HXOBJ scene)
{
    {
    static int registered;
    static WCHAR count[16];
    HXOBJ last = guide_last(scene), btn = NULL;
    XVec3 pos = { 0, 0, 0 };
    LPCWSTR lastId = NULL;
    const LONG online = s_online;
    HRESULT hr;
    s_onlineBtn = s_onlineCount = s_window = NULL;
    if (!last || !s_xRegister || !s_xSetFocus || !s_xParent) return;
    if (!registered)
    {
        XClassDesc mine;
        void *handle = NULL;
        memset(&mine, 0, sizeof(mine));
        mine.cbSize = sizeof(mine);
        mine.name = L"LaikaOnlineButton";
        mine.baseName = L"XuiNavButton";
        mine.objectProc = online_btn_proc;
        mine.createInstance = class_create;
        mine.destroyInstance = class_destroy;
        if ((hr = s_xRegister(&mine, &handle)) < 0) return;
        registered = 1;
    }
    if ((hr = s_xCreate(L"LaikaOnlineButton", &btn)) < 0 || !btn) return;
    set_string(btn, L"Id", L"btnLaikaOnline");
    copy_prop(last, btn, L"Visual");
    copy_prop(last, btn, L"Width");
    copy_prop(last, btn, L"Height");
    s_xGetPos(last, &pos);
    pos.y += 28.0f;
    s_xSetPos(btn, &pos);
    if ((hr = s_xAddChild(scene, btn)) < 0) return;
    if (dm_waiting())
    {
        // the last message received over a game: "<from>: <text>" (cut to the row), a blue 1 on the right
        static WCHAR row[48];
        WCHAR who[24], said[121];
        from_utf8(who, 24, s_dm.from);
        from_utf8(said, 121, s_dm.text);
        _snwprintf(row, 47, L"%s: %s", who, said);
        row[47] = 0;
        if (wcslen(row) > 30) wcscpy(row + 29, L"\x2026");
        set_string(btn, L"Text", row);
    }
    else set_string(btn, L"Text", L"LAIKA Online");   // (after it is in the scene: before, it was lost)
    s_xGetId(last, &lastId);
    if (lastId) set_string(btn, L"NavUp", lastId);
    set_string(last, L"NavDown", L"btnLaikaOnline");
    s_onlineBtn = btn;
    if (dm_waiting())
    {
        guide_dot(btn, 293.0f, 14.0f, 8.0f, 0xFF3C8CFF);
        guide_text(btn, L"1", 285.0f, 3.0f, 16.0f, 22.0f, 0xFFFFFFFF, 0x400 | 0x1000 | 0x4, 0.62f);
    }
    else if (online >= 0 && GetTickCount() - s_onlineAt <= ONLINE_STALE_MS)
    {
        _snwprintf(count, 15, L"%d", online);
        count[15] = 0;
        guide_dot(btn, 282.0f, 14.0f, 3.0f, 0xFF4CB84C);
        guide_text(btn, count, 290.0f, 3.0f, 30.0f, 22.0f, 0xFF464646, 0x1000 | 0x4, 0.75f);
        s_onlineCount = s_lastText;
    }
    }
}


static HRESULT __stdcall scene_hook(LPCWSTR base, LPCWSTR path, void *init, HXOBJ *scene)
{
    const HRESULT hr = s_sceneCreate(base, path, init, scene);
    __try
    {
        if (hr >= 0 && scene && *scene && path)
        {
            const int home = wcsstr(path, L"HomeTab") != NULL || wcsstr(path, L"hometab") != NULL;
            if (home)
            {
                s_guideAsk = 1;   // (the players asked again by the plugin's thread, if old: never from here)
                if (!s_marked) write_data("plugin_boot.txt", "1", 0);   // (the guard: the first time a boot only)
                // as chosen in LAUNCH (Ajustes > Consola > Plugin de LAUNCH)
                if (launch_setting("plugonline", 1)) online_button(*scene);   // (first: the strip goes under it)
                if (launch_setting("plugtemps", 1)) guide_line(*scene);
                if (!s_marked) write_data("plugin_boot.txt", "0", 0);
                s_marked = 1;
            }
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        // caught (no fall of the console: the guard's mark taken away)
        if (!s_marked) write_data("plugin_boot.txt", "0", 0);
        s_marked = 1;
    }
    return hr;
}

static void guide_start(void)
{
    HANDLE xam = NULL;
    PVOID at = NULL;
    char probe[8];
    int st;
    if (read_data("plugin_noguide.txt", probe, sizeof(probe)) >= 0) return;
    if (XexGetModuleHandle("xam.xex", &xam) < 0 || !xam) return;
#define XAM(var, type, ord) at = NULL; if (XexGetProcedureAddress(xam, ord, &at) < 0 || !at) return; var = (type)at
    XAM(s_xCreate, CreateObjectFn, 805);
    XAM(s_xAddChild, AddChildFn, 808);
    XAM(s_xSetBounds, SetBoundsFn, 822);
    XAM(s_xSetPos, PositionFn, 945);
    XAM(s_xGetPos, PositionFn, 991);
    XAM(s_xSetText, SetTextFn, 867);
    XAM(s_xPropId, PropIdFn, 840);
    XAM(s_xSetProp, SetPropFn, 892);
    XAM(s_xGetProp, GetPropFn, 839);
    XAM(s_xFigFill, FigFillFn, 910);
    XAM(s_xFigClose, FigCloseFn, 995);
    XAM(s_xFigShape, FigShapeFn, 1017);
    at = NULL;   // (optional: the text drawn at the Guide's size without them)
    if (XexGetProcedureAddress(xam, 0x81A, &at) >= 0) s_xSetScale = (ScaleFn)at;
    at = NULL;
    if (XexGetProcedureAddress(xam, 0x818, &at) >= 0) s_xSetPivot = (ScaleFn)at;
    at = NULL;   // (the button: optional too)
    if (XexGetProcedureAddress(xam, 0x34A, &at) >= 0) s_xRegister = (RegisterClassFn)at;
    at = NULL;
    if (XexGetProcedureAddress(xam, 0x331, &at) >= 0) s_xParent = (ParentFn)at;
    at = NULL;
    if (XexGetProcedureAddress(xam, 0x337, &at) >= 0) s_xSetFocus = (SetFocusFn)at;
    XAM(s_xFirstChild, ChildFn, 811);
    XAM(s_xNext, ChildFn, 816);
    XAM(s_xGetId, GetIdFn, 814);
#undef XAM
    at = NULL;
    if (XexGetProcedureAddress(xam, 855, &at) < 0 || !at) return;
    __try
    {
        st = detour((DWORD *)at, (void *)scene_hook, (void **)&s_sceneCreate);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        st = -4;   // code not writable
    }
    (void)st;
}

static DWORD __stdcall plugin_thread(LPVOID)
{
    DWORD title = 0, since = 0, written = 0, toldAt = 0;
    Sleep(15000);   // (the title that loaded it settles first: its screen is up when the notice shows)
    resolve();
    link_folder();
    {
        // Its own guard (with any dashboard, LAUNCH's may not be there): plugin_boot.txt is "1" only while the
        // Guide's line is first put in place (scene_hook). Still "1" now = the console fell over right then: the
        // Guide's line (the only part that touches the system's code) stays off until data\plugin_noguide.txt is
        // deleted. (A console turned off in its first minute is no sign of anything.)
        char mark[4] = "";
        if (read_data("plugin_boot.txt", mark, sizeof(mark)) > 0 && mark[0] == '1')
        {
            write_data("plugin_noguide.txt", "the Guide's line did not settle: off\r\n", 0);
            write_data("plugin_log.txt", "guard: the Guide's line off\r\n", 1);
            write_data("plugin_boot.txt", "0", 0);
        }
    }
    log_last_end();
    guide_start();
    online_fetch();
    inbox_start();
    notify_status(14);
    for (;;)
    {
        const DWORD now = unix_now(), id = s_currentTitle ? s_currentTitle() : 0;
        if (id != title)
        {
            title = id;
            since = now;
            log_change(title, now);
            write_session(title, since, now);
            written = now;
            // (the notice of LAIKA Online's players and the temperatures: once, at the console's start - not again
            // with each game; the players asked again then, for the Guide)
            if (title && title != 0x4C4C4E43 && title != 0xFFFE07D1) online_refresh();
            toldAt = now - PRESENCE_S + 20;   // (what is playing told 20 s after it began: a game that only passed by, not)
        }
        else if (now - written >= WRITE_S)
        {
            write_session(title, since, now);
            written = now;
        }
        if (s_guideAsk)
        {
            s_guideAsk = 0;
            online_refresh();
        }
        // a game (not LAUNCH, the dashboard, nor LAIKA 64, which tells its own): what is playing told every PRESENCE_S
        if (title && title != 0x4C4C4E43 && title != 0xFFFE07D1 && title != LAIKA64_TITLE && title != 0x48413632 && now - toldAt >= PRESENCE_S)
        {
            toldAt = now;
            presence_tell(title);
        }
        Sleep(TICK_MS);
    }
}

BOOL APIENTRY DllMain(HANDLE module, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        // its folder from the loader's record (a sane path only), else LAUNCH's usual one on the USB drive
        const LdrEntry *e = (const LdrEntry *)module;
        int n = 0, cut = -1, i;
        if (e && e->fullName.buffer && e->fullName.length > 4 && e->fullName.length < 2 * (sizeof(s_folder) - 1) && e->fullName.buffer[0] == L'\\')
        {
            n = e->fullName.length / 2;
            for (i = 0; i < n; i++)
            {
                s_folder[i] = (char)e->fullName.buffer[i];
                if (s_folder[i] == '\\') cut = i;
            }
        }
        if (cut > 0) s_folder[cut] = 0;
        else strcpy(s_folder, "\\Device\\Mass0\\LAIKA_LAUNCH");
        {
            HANDLE t = NULL;
            DWORD tid = 0;
            ExCreateThread(&t, 0x10000, &tid, (PVOID)XapiThreadStartup, plugin_thread, NULL, EX_CREATE_FLAG_SYSTEM);
            if (t) CloseHandle(t);
        }
    }
    return TRUE;
}
