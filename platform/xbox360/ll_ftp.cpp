// LAIKA Launch - the FTP server (see ll_ftp.h).
#include <xtl.h>
#include <winsockx.h>
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../core/common/h64_log.h"
#include "ll_ftp.h"
#include "xb_net.h"

#define SO_MARKINSECURE 0x5801   // RGH homebrew: allow this socket outside Xbox Live
#define MAX_CLIENTS 4
#define XFER_BUF (512 * 1024)   // each of a client's two transfer buffers
#define SOCK_BUF (1024 * 1024)   // a data connection's socket buffers (TCP's window)

static int cfg_login_ok(const char *user, const char *pass);   // the user and password as set (FtpConfigure)
static char s_ipText[32];
static volatile LONG s_clients;
static volatile LONG s_nextPort = 50000;

const char *FtpAddress(void) { return s_ipText; }
int FtpClients(void) { return (int)s_clients; }

static void insecure(SOCKET s)
{
    BOOL one = TRUE;
    setsockopt(s, SOL_SOCKET, SO_MARKINSECURE, (const char *)&one, sizeof(one));
}

// Big socket buffers (before listen / connect: the window is agreed then): XNet's own are a few KB.
static void big_buffers(SOCKET s)
{
    static int logged;
    int size = SOCK_BUF, got = 0, len = sizeof(got);
    if (setsockopt(s, SOL_SOCKET, SO_RCVBUF, (const char *)&size, sizeof(size)) != 0)
    {
        size = 256 * 1024;
        setsockopt(s, SOL_SOCKET, SO_RCVBUF, (const char *)&size, sizeof(size));
    }
    setsockopt(s, SOL_SOCKET, SO_SNDBUF, (const char *)&size, sizeof(size));
    if (!logged)
    {
        logged = 1;
        getsockopt(s, SOL_SOCKET, SO_RCVBUF, (char *)&got, &len);
        H64_INFO("[ftp] data socket buffers %d KB", got / 1024);
    }
}

static void timeouts(SOCKET s, int ms)
{
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char *)&ms, sizeof(ms));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (const char *)&ms, sizeof(ms));
}

// ---- One client ----
struct Client
{
    SOCKET ctl, pasv, data;
    unsigned long ip;            // ours, network order
    sockaddr_in port;            // PORT's address (active mode)
    int havePort, loggedIn;
    char user[32];
    char cwd[300];               // virtual: "/", "/Hdd1", "/Hdd1/Games"
    char renameFrom[300];
    LONGLONG rest;
    char *buf;
};

static void reply(Client *c, const char *fmt, ...)
{
    char line[512];
    va_list ap;
    int n;
    va_start(ap, fmt);
    n = _vsnprintf(line, sizeof(line) - 3, fmt, ap);
    va_end(ap);
    if (n < 0) n = sizeof(line) - 3;
    line[n++] = '\r';
    line[n++] = '\n';
    send(c->ctl, line, n, 0);
}

// The drives of "/", their real names.
static const char *const s_drives[][2] = {
    { "Hdd1", "Hdd1:" }, { "Usb0", "Usb0:" }, { "Usb1", "Usb1:" }, { "Usb2", "Usb2:" }, { "Dvd", "Dvd:" }, { "Game", "game:" },
};
#define DRIVE_COUNT ((int)(sizeof(s_drives) / sizeof(s_drives[0])))

static int drive_there(int i)
{
    char root[16];
    _snprintf(root, sizeof(root) - 1, "%s\\", s_drives[i][1]);
    root[sizeof(root) - 1] = 0;
    return GetFileAttributesA(root) != 0xFFFFFFFF;
}

// `arg` against the current folder, "." and ".." resolved: a virtual path ("/" or "/Hdd1/...", no trailing '/').
static void virt_path(const Client *c, const char *arg, char *out, int size)
{
    char tmp[600], *parts[64], *p, *tok;
    int n = 0, i, o;
    if (!arg || !arg[0]) _snprintf(tmp, sizeof(tmp) - 1, "%s", c->cwd);
    else if (arg[0] == '/' || arg[0] == '\\') _snprintf(tmp, sizeof(tmp) - 1, "%s", arg);
    else _snprintf(tmp, sizeof(tmp) - 1, "%s/%s", c->cwd, arg);
    tmp[sizeof(tmp) - 1] = 0;
    for (p = tmp; *p; p++)
        if (*p == '\\') *p = '/';
    for (tok = strtok(tmp, "/"); tok && n < 64; tok = strtok(NULL, "/"))
    {
        if (!strcmp(tok, ".")) continue;
        if (!strcmp(tok, "..")) { if (n) n--; continue; }
        parts[n++] = tok;
    }
    o = 0;
    out[0] = 0;
    for (i = 0; i < n && o < size - 2; i++)
        o += _snprintf(out + o, size - o - 1, "/%s", parts[i]);
    if (!o) strcpy(out, "/");
    out[size - 1] = 0;
}

// A virtual path's real one ("Hdd1:\Games"); 0 for "/" (the drives' list) or an unknown drive.
static int real_path(const char *virt, char *out, int size)
{
    const char *rest;
    char drive[16];
    int i, len;
    if (!strcmp(virt, "/")) return 0;
    rest = strchr(virt + 1, '/');
    len = rest ? (int)(rest - virt - 1) : (int)strlen(virt + 1);
    if (len <= 0 || len >= (int)sizeof(drive)) return 0;
    memcpy(drive, virt + 1, len);
    drive[len] = 0;
    for (i = 0; i < DRIVE_COUNT; i++)
        if (!_stricmp(drive, s_drives[i][0])) break;
    if (i == DRIVE_COUNT) return 0;
    if (!rest || !rest[1]) _snprintf(out, size - 1, "%s\\", s_drives[i][1]);
    else
    {
        char *p;
        _snprintf(out, size - 1, "%s%s", s_drives[i][1], rest);
        for (p = out; *p; p++)
            if (*p == '/') *p = '\\';
    }
    out[size - 1] = 0;
    return 1;
}

static int arg_path(Client *c, const char *arg, char *virt, char *real)
{
    virt_path(c, arg, virt, 300);
    return real_path(virt, real, 300);
}

// ---- Data connections ----
static int open_data(Client *c)
{
    if (c->pasv != INVALID_SOCKET)
    {
        fd_set fs;
        timeval tv = { 15, 0 };
        FD_ZERO(&fs);
        FD_SET(c->pasv, &fs);
        if (select(0, &fs, NULL, NULL, &tv) <= 0) return 0;
        c->data = accept(c->pasv, NULL, NULL);
        closesocket(c->pasv);
        c->pasv = INVALID_SOCKET;
    }
    else if (c->havePort)
    {
        c->data = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (c->data != INVALID_SOCKET)
        {
            insecure(c->data);
            big_buffers(c->data);
            if (connect(c->data, (sockaddr *)&c->port, sizeof(c->port)) != 0) { closesocket(c->data); c->data = INVALID_SOCKET; }
        }
        c->havePort = 0;
    }
    if (c->data == INVALID_SOCKET) return 0;
    insecure(c->data);
    big_buffers(c->data);
    timeouts(c->data, 30000);
    return 1;
}

static void close_data(Client *c)
{
    if (c->data != INVALID_SOCKET) { shutdown(c->data, SD_BOTH); closesocket(c->data); }
    c->data = INVALID_SOCKET;
}

static int send_all(SOCKET s, const char *p, int n)
{
    while (n > 0)
    {
        int k = send(s, p, n, 0);
        if (k <= 0) return 0;
        p += k;
        n -= k;
    }
    return 1;
}

// ---- Commands ----
static void list_line(char *out, int size, const char *name, int dir, ULONGLONG bytes, const FILETIME *ft, int names)
{
    static const char *const mon[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
    SYSTEMTIME st;
    if (names) { _snprintf(out, size - 1, "%s\r\n", name); out[size - 1] = 0; return; }
    memset(&st, 0, sizeof(st));
    if (!ft || !FileTimeToSystemTime(ft, &st) || st.wYear < 1980) { st.wYear = 2000; st.wMonth = 1; st.wDay = 1; }
    _snprintf(out, size - 1, "%crwxrwxrwx   1 root root %14I64u %s %02d %4d %s\r\n", dir ? 'd' : '-', bytes, mon[(st.wMonth + 11) % 12],
              st.wDay, st.wYear, name);
    out[size - 1] = 0;
}

static void cmd_list(Client *c, const char *arg, int names)
{
    char virt[300], real[300], pattern[310], line[512];
    WIN32_FIND_DATA fd;
    HANDLE h;
    int i, there;
    // "LIST -la" and the like: options, not a path
    while (arg && arg[0] == '-')
    {
        arg = strchr(arg, ' ');
        if (arg) arg++;
    }
    there = arg_path(c, arg, virt, real);
    if (!there && strcmp(virt, "/")) { reply(c, "550 No such directory"); return; }
    reply(c, "150 Here comes the listing");
    if (!open_data(c)) { reply(c, "425 No data connection"); return; }
    if (!there)
    {
        for (i = 0; i < DRIVE_COUNT; i++)
            if (drive_there(i))
            {
                list_line(line, sizeof(line), s_drives[i][0], 1, 0, NULL, names);
                send_all(c->data, line, (int)strlen(line));
            }
    }
    else
    {
        _snprintf(pattern, sizeof(pattern) - 1, "%s%s*", real, real[strlen(real) - 1] == '\\' ? "" : "\\");
        pattern[sizeof(pattern) - 1] = 0;
        h = FindFirstFile(pattern, &fd);
        if (h != INVALID_HANDLE_VALUE)
        {
            do
            {
                if (!strcmp(fd.cFileName, ".") || !strcmp(fd.cFileName, "..")) continue;
                list_line(line, sizeof(line), fd.cFileName, (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0,
                          ((ULONGLONG)fd.nFileSizeHigh << 32) | fd.nFileSizeLow, &fd.ftLastWriteTime, names);
                if (!send_all(c->data, line, (int)strlen(line))) break;
            } while (FindNextFile(h, &fd));
            FindClose(h);
        }
    }
    close_data(c);
    reply(c, "226 Directory send OK");
}

static void cmd_retr(Client *c, const char *arg)
{
    char virt[300], real[300];
    HANDLE f;
    LARGE_INTEGER at;
    DWORD got;
    int ok = 1;
    if (!arg_path(c, arg, virt, real)) { reply(c, "550 No such file"); return; }
    f = CreateFile(real, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN | FILE_FLAG_OVERLAPPED, NULL);
    if (f == INVALID_HANDLE_VALUE) { reply(c, "550 Cannot open file"); return; }
    at.QuadPart = c->rest;
    c->rest = 0;
    reply(c, "150 Opening BINARY mode data connection");
    if (!open_data(c)) { CloseHandle(f); reply(c, "425 No data connection"); return; }
    {
        // two buffers: the file's next part read (overlapped) while this one is sent
        OVERLAPPED ov;
        int cur = 0, pending;
        memset(&ov, 0, sizeof(ov));
        ov.hEvent = CreateEvent(NULL, TRUE, FALSE, NULL);
        ov.Offset = at.LowPart;
        ov.OffsetHigh = (DWORD)at.HighPart;
        pending = ReadFile(f, c->buf, XFER_BUF, NULL, &ov) || GetLastError() == ERROR_IO_PENDING;
        while (pending)
        {
            char *part = c->buf + cur * XFER_BUF;
            if (!GetOverlappedResult(f, &ov, &got, TRUE) || !got) break;
            at.QuadPart += got;
            ov.Offset = at.LowPart;
            ov.OffsetHigh = (DWORD)at.HighPart;
            ResetEvent(ov.hEvent);
            cur ^= 1;
            pending = ReadFile(f, c->buf + cur * XFER_BUF, XFER_BUF, NULL, &ov) || GetLastError() == ERROR_IO_PENDING;
            if (!send_all(c->data, part, (int)got)) { ok = 0; break; }
        }
        if (pending) { CancelIo(f); GetOverlappedResult(f, &ov, &got, TRUE); }
        CloseHandle(ov.hEvent);
    }
    CloseHandle(f);
    close_data(c);
    if (ok) reply(c, "226 Transfer complete");
    else reply(c, "426 Transfer aborted");
}

static void cmd_stor(Client *c, const char *arg, int append)
{
    char virt[300], real[300];
    HANDLE f;
    LARGE_INTEGER at;
    int ok = 1, n;
    DWORD put;
    if (!arg_path(c, arg, virt, real)) { reply(c, "553 Cannot write there"); return; }
    f = CreateFile(real, GENERIC_WRITE, FILE_SHARE_READ, NULL, append || c->rest ? OPEN_ALWAYS : CREATE_ALWAYS, FILE_FLAG_OVERLAPPED, NULL);
    if (f == INVALID_HANDLE_VALUE) { reply(c, "553 Cannot create file"); return; }
    at.QuadPart = 0;
    if (append) GetFileSizeEx(f, &at);
    else if (c->rest) { at.QuadPart = c->rest; SetFilePointerEx(f, at, NULL, FILE_BEGIN); SetEndOfFile(f); }
    c->rest = 0;
    reply(c, "150 Ok to send data");
    if (!open_data(c)) { CloseHandle(f); reply(c, "425 No data connection"); return; }
    {
        // two buffers: one written to the file (overlapped) while the other fills from the network (filled whole
        // before it is written: fewer, bigger writes)
        OVERLAPPED ov;
        int cur = 0, writing = 0, fill = 0;
        memset(&ov, 0, sizeof(ov));
        ov.hEvent = CreateEvent(NULL, TRUE, FALSE, NULL);
        for (;;)
        {
            char *part = c->buf + cur * XFER_BUF;
            n = recv(c->data, part + fill, XFER_BUF - fill, 0);
            if (n > 0) fill += n;
            if (n > 0 && fill < XFER_BUF) continue;
            if (writing)
            {
                if (!GetOverlappedResult(f, &ov, &put, TRUE)) { ok = 0; writing = 0; break; }
                writing = 0;
            }
            if (fill)
            {
                ov.Offset = at.LowPart;
                ov.OffsetHigh = (DWORD)at.HighPart;
                ResetEvent(ov.hEvent);
                if (!WriteFile(f, part, (DWORD)fill, NULL, &ov) && GetLastError() != ERROR_IO_PENDING) { ok = 0; break; }
                writing = 1;
                at.QuadPart += fill;
                fill = 0;
                cur ^= 1;
            }
            if (n <= 0) break;
        }
        if (writing && !GetOverlappedResult(f, &ov, &put, TRUE)) ok = 0;
        if (n < 0) ok = 0;
        CloseHandle(ov.hEvent);
    }
    CloseHandle(f);
    close_data(c);
    if (ok) reply(c, "226 Transfer complete");
    else reply(c, "451 Transfer failed");
}

static int remove_tree(const char *dir)
{
    char pattern[310], path[310];
    WIN32_FIND_DATA fd;
    HANDLE h;
    _snprintf(pattern, sizeof(pattern) - 1, "%s\\*", dir);
    pattern[sizeof(pattern) - 1] = 0;
    h = FindFirstFile(pattern, &fd);
    if (h != INVALID_HANDLE_VALUE)
    {
        do
        {
            if (!strcmp(fd.cFileName, ".") || !strcmp(fd.cFileName, "..")) continue;
            _snprintf(path, sizeof(path) - 1, "%s\\%s", dir, fd.cFileName);
            path[sizeof(path) - 1] = 0;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) remove_tree(path);
            else DeleteFileA(path);
        } while (FindNextFile(h, &fd));
        FindClose(h);
    }
    return RemoveDirectoryA(dir) != 0;
}

static void cmd_pasv(Client *c)
{
    sockaddr_in sa;
    int tries;
    if (c->pasv != INVALID_SOCKET) closesocket(c->pasv);
    c->pasv = INVALID_SOCKET;
    for (tries = 0; tries < 20; tries++)
    {
        int port = 50000 + (int)(InterlockedIncrement(&s_nextPort) % 1000);
        SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s == INVALID_SOCKET) break;
        insecure(s);
        big_buffers(s);
        memset(&sa, 0, sizeof(sa));
        sa.sin_family = AF_INET;
        sa.sin_port = htons((u_short)port);
        sa.sin_addr.s_addr = INADDR_ANY;
        if (bind(s, (sockaddr *)&sa, sizeof(sa)) == 0 && listen(s, 1) == 0)
        {
            const unsigned char *ip = (const unsigned char *)&c->ip;
            c->pasv = s;
            reply(c, "227 Entering Passive Mode (%d,%d,%d,%d,%d,%d)", ip[0], ip[1], ip[2], ip[3], port >> 8, port & 255);
            return;
        }
        closesocket(s);
    }
    reply(c, "425 Cannot open passive connection");
}

static void handle(Client *c, char *line)
{
    char *arg = strchr(line, ' '), virt[300], real[300];
    char cmd[8];
    int i;
    if (arg) *arg++ = 0;
    for (i = 0; line[i] && i < 7; i++) cmd[i] = (char)toupper((unsigned char)line[i]);
    cmd[i] = 0;

    if (!strcmp(cmd, "USER")) { strncpy(c->user, arg ? arg : "", sizeof(c->user) - 1); reply(c, "331 Password please"); return; }
    if (!strcmp(cmd, "PASS"))
    {
        c->loggedIn = cfg_login_ok(c->user, arg);
        reply(c, c->loggedIn ? "230 Logged in" : "530 Login incorrect");
        return;
    }
    if (!strcmp(cmd, "QUIT")) { reply(c, "221 Bye"); return; }
    if (!c->loggedIn) { reply(c, "530 Please log in"); return; }

    if (!strcmp(cmd, "SYST")) reply(c, "215 UNIX Type: L8");
    else if (!strcmp(cmd, "FEAT")) reply(c, "211-Features:\r\n SIZE\r\n REST STREAM\r\n PASV\r\n UTF8\r\n211 End");
    else if (!strcmp(cmd, "OPTS")) reply(c, "200 OK");
    else if (!strcmp(cmd, "NOOP")) reply(c, "200 OK");
    else if (!strcmp(cmd, "TYPE")) reply(c, "200 Type set");
    else if (!strcmp(cmd, "MODE") || !strcmp(cmd, "STRU")) reply(c, "200 OK");
    else if (!strcmp(cmd, "PWD") || !strcmp(cmd, "XPWD")) reply(c, "257 \"%s\" is the current directory", c->cwd);
    else if (!strcmp(cmd, "CWD") || !strcmp(cmd, "XCWD") || !strcmp(cmd, "CDUP"))
    {
        int there;
        DWORD a;
        there = arg_path(c, !strcmp(cmd, "CDUP") ? ".." : arg, virt, real);
        a = there ? GetFileAttributesA(real) : 0;
        if (!strcmp(virt, "/") || (there && a != 0xFFFFFFFF && (a & FILE_ATTRIBUTE_DIRECTORY)))
        {
            strcpy(c->cwd, virt);
            reply(c, "250 Directory changed to %s", virt);
        }
        else reply(c, "550 No such directory");
    }
    else if (!strcmp(cmd, "PASV")) cmd_pasv(c);
    else if (!strcmp(cmd, "PORT"))
    {
        int h1, h2, h3, h4, p1, p2;
        if (arg && sscanf(arg, "%d,%d,%d,%d,%d,%d", &h1, &h2, &h3, &h4, &p1, &p2) == 6)
        {
            memset(&c->port, 0, sizeof(c->port));
            c->port.sin_family = AF_INET;
            c->port.sin_port = htons((u_short)(p1 * 256 + p2));
            c->port.sin_addr.s_addr = htonl(((u_long)h1 << 24) | ((u_long)h2 << 16) | ((u_long)h3 << 8) | (u_long)h4);
            c->havePort = 1;
            if (c->pasv != INVALID_SOCKET) { closesocket(c->pasv); c->pasv = INVALID_SOCKET; }
            reply(c, "200 PORT command successful");
        }
        else reply(c, "501 Bad PORT");
    }
    else if (!strcmp(cmd, "LIST")) cmd_list(c, arg, 0);
    else if (!strcmp(cmd, "NLST")) cmd_list(c, arg, 1);
    else if (!strcmp(cmd, "REST")) { c->rest = arg ? _atoi64(arg) : 0; reply(c, "350 Restarting at %I64d", c->rest); }
    else if (!strcmp(cmd, "RETR")) cmd_retr(c, arg);
    else if (!strcmp(cmd, "STOR")) cmd_stor(c, arg, 0);
    else if (!strcmp(cmd, "APPE")) cmd_stor(c, arg, 1);
    else if (!strcmp(cmd, "SIZE"))
    {
        WIN32_FILE_ATTRIBUTE_DATA fa;
        if (arg_path(c, arg, virt, real) && GetFileAttributesEx(real, GetFileExInfoStandard, &fa) && !(fa.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
            reply(c, "213 %I64u", ((ULONGLONG)fa.nFileSizeHigh << 32) | fa.nFileSizeLow);
        else reply(c, "550 No such file");
    }
    else if (!strcmp(cmd, "DELE"))
    {
        if (arg_path(c, arg, virt, real) && DeleteFileA(real)) reply(c, "250 Deleted");
        else reply(c, "550 Cannot delete");
    }
    else if (!strcmp(cmd, "MKD") || !strcmp(cmd, "XMKD"))
    {
        if (arg_path(c, arg, virt, real) && CreateDirectoryA(real, NULL)) reply(c, "257 \"%s\" created", virt);
        else reply(c, "550 Cannot create directory");
    }
    else if (!strcmp(cmd, "RMD") || !strcmp(cmd, "XRMD"))
    {
        if (arg_path(c, arg, virt, real) && remove_tree(real)) reply(c, "250 Removed");
        else reply(c, "550 Cannot remove directory");
    }
    else if (!strcmp(cmd, "RNFR"))
    {
        if (arg_path(c, arg, virt, real) && GetFileAttributesA(real) != 0xFFFFFFFF)
        {
            strcpy(c->renameFrom, real);
            reply(c, "350 Ready for RNTO");
        }
        else reply(c, "550 No such file");
    }
    else if (!strcmp(cmd, "RNTO"))
    {
        if (c->renameFrom[0] && arg_path(c, arg, virt, real) && MoveFileA(c->renameFrom, real)) reply(c, "250 Renamed");
        else reply(c, "550 Cannot rename");
        c->renameFrom[0] = 0;
    }
    else reply(c, "502 Not implemented");
}

static DWORD WINAPI client_thread(LPVOID p)
{
    Client *c = (Client *)p;
    char line[1024];
    int len = 0;
    reply(c, "220 LAIKA Launch FTP");
    for (;;)
    {
        char ch;
        int n = recv(c->ctl, &ch, 1, 0);
        if (n <= 0) break;
        if (ch == '\n')
        {
            while (len && (line[len - 1] == '\r' || line[len - 1] == ' ')) len--;
            line[len] = 0;
            len = 0;
            if (!line[0]) continue;
            if (!_strnicmp(line, "QUIT", 4)) { reply(c, "221 Bye"); break; }
            handle(c, line);
        }
        else if (len < (int)sizeof(line) - 1) line[len++] = ch;
    }
    if (c->pasv != INVALID_SOCKET) closesocket(c->pasv);
    close_data(c);
    closesocket(c->ctl);
    free(c->buf);
    free(c);
    InterlockedDecrement(&s_clients);
    return 0;
}

// The settings (FtpConfigure; read by the server's and the clients' threads).
static CRITICAL_SECTION s_cfgLock;
static int s_cfgInit, s_cfgOn = 1, s_cfgPort = 21, s_listenPort;
static volatile LONG s_cfgChanged;
static char s_cfgUser[24] = "xbox", s_cfgPass[24] = "xbox";

static void cfg_init(void)
{
    if (!s_cfgInit) { InitializeCriticalSection(&s_cfgLock); s_cfgInit = 1; }
}

void FtpConfigure(int on, const char *user, const char *pass, int port)
{
    cfg_init();
    EnterCriticalSection(&s_cfgLock);
    if (on != s_cfgOn || port != s_cfgPort) InterlockedExchange(&s_cfgChanged, 1);
    s_cfgOn = on;
    s_cfgPort = port > 0 && port < 65536 ? port : 21;
    strncpy(s_cfgUser, user && user[0] ? user : "xbox", sizeof(s_cfgUser) - 1);
    s_cfgUser[sizeof(s_cfgUser) - 1] = 0;
    strncpy(s_cfgPass, pass ? pass : "", sizeof(s_cfgPass) - 1);
    s_cfgPass[sizeof(s_cfgPass) - 1] = 0;
    LeaveCriticalSection(&s_cfgLock);
}

int FtpPort(void) { return s_listenPort; }

static int cfg_login_ok(const char *user, const char *pass)
{
    int ok;
    cfg_init();
    EnterCriticalSection(&s_cfgLock);
    ok = !_stricmp(user, s_cfgUser) && pass && !strcmp(pass, s_cfgPass);
    LeaveCriticalSection(&s_cfgLock);
    return ok;
}

static DWORD WINAPI server_thread(LPVOID)
{
    SOCKET ls;
    sockaddr_in sa;
    XNADDR xna;
    if (!NetStart(0))
    {
        H64_INFO("[ftp] no network: not started");
        return 0;
    }
    cfg_init();
    for (;;)
    {
        int on, port;
        EnterCriticalSection(&s_cfgLock);
        on = s_cfgOn;
        port = s_cfgPort;
        InterlockedExchange(&s_cfgChanged, 0);
        LeaveCriticalSection(&s_cfgLock);
        if (!on)
        {
            s_ipText[0] = 0;
            s_listenPort = 0;
            while (!s_cfgChanged) Sleep(300);
            continue;
        }
        ls = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        insecure(ls);
        memset(&sa, 0, sizeof(sa));
        sa.sin_family = AF_INET;
        sa.sin_port = htons((u_short)port);
        sa.sin_addr.s_addr = INADDR_ANY;
        if (ls == INVALID_SOCKET || bind(ls, (sockaddr *)&sa, sizeof(sa)) != 0 || listen(ls, 4) != 0)
        {
            H64_ERROR("[ftp] cannot listen on port %d (%d)", port, WSAGetLastError());
            if (ls != INVALID_SOCKET) closesocket(ls);
            s_ipText[0] = 0;
            s_listenPort = 0;
            while (!s_cfgChanged) Sleep(300);   // tried again when the settings change
            continue;
        }
        memset(&xna, 0, sizeof(xna));
        XNetGetTitleXnAddr(&xna);
        {
            const unsigned char *ip = (const unsigned char *)&xna.ina.s_addr;
            _snprintf(s_ipText, sizeof(s_ipText) - 1, "%d.%d.%d.%d", ip[0], ip[1], ip[2], ip[3]);
        }
        s_listenPort = port;
        H64_INFO("[ftp] listening on %s:%d", s_ipText, port);
        while (!s_cfgChanged)
        {
            SOCKET cs;
            Client *c;
            HANDLE t;
            fd_set rd;
            timeval tv;
            FD_ZERO(&rd);
            FD_SET(ls, &rd);
            tv.tv_sec = 0;
            tv.tv_usec = 400000;
            if (select(0, &rd, NULL, NULL, &tv) <= 0) continue;   // nothing yet: the settings looked at again
            cs = accept(ls, NULL, NULL);
            if (cs == INVALID_SOCKET) { Sleep(100); continue; }
            if (s_clients >= MAX_CLIENTS)
            {
                send(cs, "421 Too many clients\r\n", 22, 0);
                closesocket(cs);
                continue;
            }
            insecure(cs);
            timeouts(cs, 300000);
            c = (Client *)calloc(1, sizeof(Client));
            if (c) c->buf = (char *)malloc(2 * XFER_BUF);
            if (!c || !c->buf)
            {
                if (c) free(c);
                closesocket(cs);
                continue;
            }
            c->ctl = cs;
            c->pasv = c->data = INVALID_SOCKET;
            c->ip = xna.ina.s_addr;
            strcpy(c->cwd, "/");
            InterlockedIncrement(&s_clients);
            t = CreateThread(NULL, 64 * 1024, client_thread, c, CREATE_SUSPENDED, NULL);
            if (!t)
            {
                InterlockedDecrement(&s_clients);
                closesocket(cs);
                free(c->buf);
                free(c);
                continue;
            }
            XSetThreadProcessor(t, 3);
            ResumeThread(t);
            CloseHandle(t);
        }
        // the settings changed: this socket closed, the loop listens again as they say now
        closesocket(ls);
        H64_INFO("[ftp] settings changed: listening again");
    }
}

void FtpStart(void)
{
    HANDLE t = CreateThread(NULL, 64 * 1024, server_thread, NULL, CREATE_SUSPENDED, NULL);
    if (t)
    {
        XSetThreadProcessor(t, 3);
        ResumeThread(t);
        CloseHandle(t);
    }
}
