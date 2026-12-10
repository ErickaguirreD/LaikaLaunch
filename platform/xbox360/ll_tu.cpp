// LAIKA Launch - title updates (see ll_tu.h).
#include "ll_tu.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <deque>

#include "../../core/common/h64_log.h"
#include "xb_net.h"

#define UNITY "xboxunity.net"
#define TU_TYPE 0x000B0000
#define STORE "game:\\data\\tu"
static const char *const s_devices[] = { "Hdd1:", "Usb0:", "Usb1:", "Usb2:" };
#define DEVICES 4

enum { TASK_LIST = 0, TASK_INSTALL, TASK_DISABLE, TASK_DELETE, TASK_CHECK };
struct Task
{
    int kind;
    DWORD titleId;
    Game game;              // TASK_LIST / TASK_CHECK
    TuRow row;              // TASK_INSTALL / TASK_DELETE
    int index;              // TASK_CHECK: its place in s_checks
};

static CRITICAL_SECTION s_lock;
static HANDLE s_wake;
static std::deque<Task> s_tasks;
static TuList s_list;       // (large: off the stack)
static TuStatus s_status;
static std::vector<TuCheck> s_checks;
static int s_checkDone;
static NetProgress s_pr;    // the download's, read by TuGetStatus while s_downloading
static volatile long s_downloading;

static void copy_str(char *dst, const char *src, size_t size)
{
    strncpy(dst, src, size - 1);
    dst[size - 1] = 0;
}

static void set_what(const char *what, long got, long total)
{
    EnterCriticalSection(&s_lock);
    copy_str(s_status.what, what, sizeof(s_status.what));
    s_status.got = got;
    s_status.total = total;
    LeaveCriticalSection(&s_lock);
}

static void set_last(const char *text)
{
    EnterCriticalSection(&s_lock);
    copy_str(s_status.last, text, sizeof(s_status.last));
    LeaveCriticalSection(&s_lock);
    H64_INFO("[tu] %s", text);
}

// "X:\a\b\c": every folder of it made (the last part too).
static void make_dirs(const char *path)
{
    char p[300];
    size_t i;
    copy_str(p, path, sizeof(p));
    for (i = 0; p[i]; i++)
        if (p[i] == '\\' && i > 0 && p[i - 1] != ':')
        {
            p[i] = 0;
            CreateDirectoryA(p, NULL);
            p[i] = '\\';
        }
    CreateDirectoryA(p, NULL);
}

static ULONGLONG file_size(const char *path)
{
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!GetFileAttributesExA(path, GetFileExInfoStandard, &a)) return 0;
    return ((ULONGLONG)a.nFileSizeHigh << 32) | a.nFileSizeLow;
}

// A copy shown as progress; the half-written copy deleted when it fails.
static int copy_file(const char *from, const char *to)
{
    static char buf[256 * 1024];
    HANDLE in, out;
    DWORD got, put;
    long done = 0, total = (long)file_size(from);
    int ok = 1;
    in = CreateFile(from, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (in == INVALID_HANDLE_VALUE) return 0;
    out = CreateFile(to, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (out == INVALID_HANDLE_VALUE) { CloseHandle(in); return 0; }
    while (ReadFile(in, buf, sizeof(buf), &got, NULL) && got)
    {
        if (!WriteFile(out, buf, got, &put, NULL) || put != got) { ok = 0; break; }
        done += got;
        EnterCriticalSection(&s_lock);
        s_status.got = done;
        s_status.total = total;
        LeaveCriticalSection(&s_lock);
    }
    CloseHandle(in);
    CloseHandle(out);
    if (!ok || file_size(to) != (ULONGLONG)total) { DeleteFileA(to); return 0; }
    return 1;
}

// A title update of that title: its header read. 1 when it is one.
static int is_update(const char *file, DWORD titleId, PackageInfo *pi)
{
    return GamesPackageInfo(file, pi) && pi->titleId == titleId && pi->contentType == TU_TYPE;
}

// The update's number from its display name ("Halo 3 FINAL (Japan) Title Update #3"): after a '#', else the last number.
static int name_version(const char *name)
{
    const char *p = strrchr(name, '#'), *last = NULL;
    if (p && p[1] >= '0' && p[1] <= '9') return atoi(p + 1);
    for (p = name; *p; p++)
        if (*p >= '0' && *p <= '9' && (p == name || p[-1] < '0' || p[-1] > '9')) last = p;
    return last ? atoi(last) : 0;
}

// ---- Where the files are ----
struct LocalFile { char path[300], name[64]; PackageInfo pi; DWORD sizeKb; int installed; };

static void add_local(std::vector<LocalFile> *out, const char *dir, const char *name, DWORD titleId, int installed)
{
    LocalFile lf;
    _snprintf(lf.path, sizeof(lf.path) - 1, "%s\\%s", dir, name);
    lf.path[sizeof(lf.path) - 1] = 0;
    if (!is_update(lf.path, titleId, &lf.pi)) return;
    copy_str(lf.name, name, sizeof(lf.name));
    lf.sizeKb = (DWORD)(file_size(lf.path) / 1024);
    lf.installed = installed;
    out->push_back(lf);
}

static void scan_dir(std::vector<LocalFile> *out, const char *dir, const char *prefix, DWORD titleId, int installed)
{
    char pattern[300];
    WIN32_FIND_DATA fd;
    HANDLE h;
    _snprintf(pattern, sizeof(pattern) - 1, "%s\\%s*", dir, prefix);
    pattern[sizeof(pattern) - 1] = 0;
    h = FindFirstFile(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do
    {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        add_local(out, dir, fd.cFileName, titleId, installed);
    } while (FindNextFile(h, &fd));
    FindClose(h);
}

// The updates active now (where the console loads them) and those kept in game:\data\tu.
static void scan_local(DWORD titleId, std::vector<LocalFile> *out)
{
    char dir[300], pattern[300];
    int d;
    WIN32_FIND_DATA fd;
    HANDLE h;
    out->clear();
    scan_dir(out, "Hdd1:\\Cache", "TU_", titleId, 1);
    for (d = 0; d < DEVICES; d++)
    {
        _snprintf(dir, sizeof(dir) - 1, "%s\\Content\\0000000000000000\\%08X\\000B0000", s_devices[d], titleId);
        dir[sizeof(dir) - 1] = 0;
        scan_dir(out, dir, "", titleId, 1);
    }
    _snprintf(pattern, sizeof(pattern) - 1, STORE "\\%08X\\*", titleId);
    pattern[sizeof(pattern) - 1] = 0;
    h = FindFirstFile(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do
    {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == '.') continue;
        _snprintf(dir, sizeof(dir) - 1, STORE "\\%08X\\%s", titleId, fd.cFileName);
        dir[sizeof(dir) - 1] = 0;
        scan_dir(out, dir, "", titleId, 0);
    } while (FindNextFile(h, &fd));
    FindClose(h);
}

static void store_dir(DWORD titleId, DWORD mediaId, DWORD sizeKb, char *out, int size)
{
    _snprintf(out, size - 1, STORE "\\%08X\\%08X_%lu", titleId, mediaId, sizeKb);
    out[size - 1] = 0;
}

// Where the console loads an update from, by its file name.
static void install_dir(DWORD titleId, const char *name, char *out, int size)
{
    if (!strncmp(name, "TU_", 3)) _snprintf(out, size - 1, "Hdd1:\\Cache");
    else _snprintf(out, size - 1, "Hdd1:\\Content\\0000000000000000\\%08X\\000B0000", titleId);
    out[size - 1] = 0;
}

// ---- XboxUnity's list ----
static const char *json_field(const char *from, const char *end, const char *key, char *out, int size)
{
    char pat[48];
    const char *p, *q;
    int n = 0;
    out[0] = 0;
    _snprintf(pat, sizeof(pat) - 1, "\"%s\":\"", key);
    pat[sizeof(pat) - 1] = 0;
    p = strstr(from, pat);
    if (!p || (end && p >= end)) return NULL;
    p += strlen(pat);
    for (q = p; *q && *q != '"' && n < size - 1; q++) out[n++] = *q;
    out[n] = 0;
    return q;
}

static int fetch_remote(DWORD titleId, DWORD mediaId, TuRow *rows, int max)
{
    char path[96], media[16], v[32];
    u8 *body = NULL;
    u32 len = 0;
    int status, n = 0;
    const char *p;
    if (!NetStart(0)) return -1;
    _snprintf(path, sizeof(path) - 1, "/Resources/Lib/TitleUpdateInfo.php?titleid=%08X", titleId);
    path[sizeof(path) - 1] = 0;
    status = NetGet(UNITY, path, 1, &body, &len, 256 * 1024, NULL, 0);
    if (status != 200 || !body) { free(body); return -1; }
    // {"MediaIDS":[{"MediaID":"1B3DCDA5","Updates":[{"TitleUpdateID":"24171","Version":"3",...,"Size":"952",
    //  "UploadDate":"2015-01-16 00:00:00",...,"BaseVersion":"00000008"}],...}]}
    media[0] = 0;
    p = (const char *)body;
    while (n < max)
    {
        const char *m = strstr(p, "\"MediaID\":\""), *u = strstr(p, "\"TitleUpdateID\":\""), *end;
        TuRow *r;
        if (!u) break;
        if (m && m < u) { json_field(m, NULL, "MediaID", media, sizeof(media)); p = m + 10; continue; }
        end = strchr(u, '}');
        r = &rows[n];
        memset(r, 0, sizeof(*r));
        json_field(u, end, "TitleUpdateID", v, sizeof(v)); r->tuid = strtoul(v, NULL, 10);
        json_field(u, end, "Version", v, sizeof(v)); r->version = atoi(v);
        json_field(u, end, "Size", v, sizeof(v)); r->sizeKb = strtoul(v, NULL, 10);
        json_field(u, end, "UploadDate", v, sizeof(v)); copy_str(r->date, v, 11);
        json_field(u, end, "BaseVersion", v, sizeof(v)); r->baseVersion = strtoul(v, NULL, 16);
        r->mediaId = strtoul(media, NULL, 16);
        r->mine = !mediaId || r->mediaId == mediaId;
        if (r->tuid) n++;
        p = end ? end : u + 16;
    }
    free(body);
    return n;
}

// XboxUnity's updates of the title with what is here: active, downloaded, or files XboxUnity does not list.
static int build_rows(DWORD titleId, DWORD mediaId, TuRow *rows, int max, int *remoteOk)
{
    std::vector<LocalFile> local;
    int n = fetch_remote(titleId, mediaId, rows, max), i, j;
    *remoteOk = n >= 0;
    if (n < 0) n = 0;
    scan_local(titleId, &local);
    for (i = 0; i < (int)local.size(); i++)
    {
        const LocalFile &lf = local[i];
        int st = lf.installed ? TU_ACTIVE : TU_STORED;
        for (j = 0; j < n; j++)
            if (rows[j].mediaId == lf.pi.mediaId && rows[j].sizeKb == lf.sizeKb) break;
        if (j == n)
        {
            if (n >= max) continue;
            memset(&rows[n], 0, sizeof(rows[n]));
            rows[n].mediaId = lf.pi.mediaId;
            rows[n].baseVersion = lf.pi.baseVersion;
            rows[n].sizeKb = lf.sizeKb;
            rows[n].version = name_version(lf.pi.name);
            rows[n].mine = !mediaId || lf.pi.mediaId == mediaId;
            n++;
        }
        if (st > rows[j].state || !rows[j].file[0])
        {
            if (st > rows[j].state) rows[j].state = st;
            copy_str(rows[j].file, lf.name, sizeof(rows[j].file));
        }
    }
    // the game's own media first, then the newest
    for (i = 0; i < n; i++)
        for (j = i + 1; j < n; j++)
        {
            int ki = rows[i].mine * 1000 + rows[i].version, kj = rows[j].mine * 1000 + rows[j].version;
            if (kj > ki) { TuRow t = rows[i]; rows[i] = rows[j]; rows[j] = t; }
        }
    return n;
}

// ---- The jobs ----
// Every active update of the title taken out; a copy kept in game:\data\tu first. 0 when one could not be kept.
static int disable_all(DWORD titleId)
{
    std::vector<LocalFile> local;
    int i, ok = 1;
    scan_local(titleId, &local);
    for (i = 0; i < (int)local.size(); i++)
    {
        const LocalFile &lf = local[i];
        char dir[300], kept[300];
        if (!lf.installed) continue;
        store_dir(titleId, lf.pi.mediaId, lf.sizeKb, dir, sizeof(dir));
        _snprintf(kept, sizeof(kept) - 1, "%s\\%s", dir, lf.name);
        kept[sizeof(kept) - 1] = 0;
        if (file_size(kept) != file_size(lf.path))
        {
            make_dirs(dir);
            set_what("Guardando el TU activo", 0, 0);
            if (!copy_file(lf.path, kept)) { ok = 0; continue; }
        }
        if (DeleteFileA(lf.path)) H64_INFO("[tu] %s taken out (kept in %s)", lf.path, dir);
        else ok = 0;
    }
    return ok;
}

// The stored file of a row: its path (empty when it is not here).
static void find_stored(DWORD titleId, const TuRow *r, char *out, int size)
{
    std::vector<LocalFile> local;
    int i;
    out[0] = 0;
    scan_local(titleId, &local);
    for (i = 0; i < (int)local.size(); i++)
        if (!local[i].installed && local[i].pi.mediaId == r->mediaId && local[i].sizeKb == r->sizeKb)
        {
            copy_str(out, local[i].path, size);
            return;
        }
}

static int download(DWORD titleId, const TuRow *r)
{
    char path[96], name[128], tmp[64], dir[300], dest[300], what[96];
    FILE *f;
    u32 len = 0;
    int status, i, k;
    PackageInfo pi;
    if (!NetStart(0)) { set_last("Sin conexi\xC3\xB3n a internet"); return 0; }
    CreateDirectoryA("game:\\data", NULL);
    CreateDirectoryA(STORE, NULL);
    strcpy(tmp, STORE "\\download.tmp");
    f = fopen(tmp, "wb");
    if (!f) { set_last("No se pudo escribir en game:\\data\\tu"); return 0; }
    _snprintf(path, sizeof(path) - 1, "/Resources/Lib/TitleUpdate.php?tuid=%lu", r->tuid);
    path[sizeof(path) - 1] = 0;
    _snprintf(what, sizeof(what) - 1, "Descargando TU %d", r->version);
    what[sizeof(what) - 1] = 0;
    set_what(what, 0, (long)r->sizeKb * 1024);
    s_pr.got = s_pr.total = 0;
    name[0] = 0;
    InterlockedExchange(&s_downloading, 1);
    status = NetDownloadNamed(UNITY, path, f, &len, &s_pr, NULL, name, sizeof(name));
    InterlockedExchange(&s_downloading, 0);
    fclose(f);
    // only letters, digits, '_' and '.' kept: it becomes a file name
    for (i = 0, k = 0; name[i]; i++)
    {
        char c = name[i];
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '.') name[k++] = c;
    }
    name[k > 42 ? 42 : k] = 0;   // the hard disk's file names are at most 42 characters
    if (status != 200 || !name[0] || !is_update(tmp, titleId, &pi))
    {
        H64_INFO("[tu] download of %lu: status %d, name \"%s\", %lu bytes", r->tuid, status, name, len);
        DeleteFileA(tmp);
        set_last(status == 200 ? "XboxUnity no dio un TU v\xC3\xA1lido" : "No se pudo descargar el TU");
        return 0;
    }
    store_dir(titleId, pi.mediaId, (DWORD)(file_size(tmp) / 1024), dir, sizeof(dir));
    make_dirs(dir);
    _snprintf(dest, sizeof(dest) - 1, "%s\\%s", dir, name);
    dest[sizeof(dest) - 1] = 0;
    DeleteFileA(dest);
    if (!MoveFileA(tmp, dest))
    {
        DeleteFileA(tmp);
        set_last("No se pudo guardar el TU");
        return 0;
    }
    H64_INFO("[tu] %08X TU %d downloaded: %s (%lu bytes)", titleId, r->version, dest, len);
    return 1;
}

static void install(DWORD titleId, const TuRow *r)
{
    char stored[300], dir[300], dest[300], text[96];
    const char *name;
    if (r->state == TU_ACTIVE) { set_last("Ese TU ya est\xC3\xA1 activo"); return; }
    find_stored(titleId, r, stored, sizeof(stored));
    if (!stored[0])
    {
        if (!r->tuid) { set_last("Ese TU ya no est\xC3\xA1 guardado"); return; }
        if (!download(titleId, r)) return;
        find_stored(titleId, r, stored, sizeof(stored));
        if (!stored[0]) { set_last("El TU descargado no es el esperado"); return; }
    }
    if (!disable_all(titleId)) { set_last("No se pudo desactivar el TU anterior"); return; }
    name = strrchr(stored, '\\') + 1;
    install_dir(titleId, name, dir, sizeof(dir));
    make_dirs(dir);
    _snprintf(dest, sizeof(dest) - 1, "%s\\%s", dir, name);
    dest[sizeof(dest) - 1] = 0;
    _snprintf(text, sizeof(text) - 1, "Activando TU %d", r->version);
    text[sizeof(text) - 1] = 0;
    set_what(text, 0, 0);
    if (!copy_file(stored, dest)) { set_last("No se pudo copiar el TU a su sitio"); return; }
    H64_INFO("[tu] %08X TU %d active: %s", titleId, r->version, dest);
    _snprintf(text, sizeof(text) - 1, "TU %d activo", r->version);
    text[sizeof(text) - 1] = 0;
    set_last(text);
    // the library's check shows it
    EnterCriticalSection(&s_lock);
    {
        int i;
        for (i = 0; i < (int)s_checks.size(); i++)
            if (s_checks[i].titleId == titleId)
            {
                s_checks[i].active = r->version;
                s_checks[i].mark = 0;
                if (s_checks[i].best.mediaId == r->mediaId && s_checks[i].best.sizeKb == r->sizeKb) s_checks[i].best.state = TU_ACTIVE;
            }
    }
    LeaveCriticalSection(&s_lock);
}

static void delete_stored(DWORD titleId, const TuRow *r)
{
    char stored[300], dir[300];
    find_stored(titleId, r, stored, sizeof(stored));
    if (!stored[0]) { set_last("No hay copia descargada"); return; }
    DeleteFileA(stored);
    copy_str(dir, stored, sizeof(dir));
    *strrchr(dir, '\\') = 0;
    RemoveDirectoryA(dir);
    set_last("Copia descargada borrada");
}

static void list(const Game *g)
{
    PackageInfo pi;
    int remoteOk, n;
    TuList *l = (TuList *)malloc(sizeof(TuList));
    if (!l) return;
    memset(l, 0, sizeof(*l));
    l->titleId = g->titleId;
    if (GamesMediaInfo(g->path, g->kind, &pi)) l->mediaId = pi.mediaId;
    n = build_rows(g->titleId, l->mediaId, l->row, TU_MAX_ROWS, &remoteOk);
    l->rows = n;
    l->state = remoteOk || n ? TU_LIST_READY : TU_LIST_FAILED;
    H64_INFO("[tu] %08X (media %08X): %d updates%s", g->titleId, l->mediaId, n, remoteOk ? "" : " (XboxUnity did not answer)");
    EnterCriticalSection(&s_lock);
    if (s_list.titleId == l->titleId) s_list = *l;
    LeaveCriticalSection(&s_lock);
    free(l);
}

static void check(const Task *t)
{
    static TuRow rows[TU_MAX_ROWS];
    PackageInfo pi;
    DWORD mediaId = 0;
    int remoteOk, n, i;
    TuCheck c;
    if (t->index < 0) return;
    if (GamesMediaInfo(t->game.path, t->game.kind, &pi)) mediaId = pi.mediaId;
    n = build_rows(t->game.titleId, mediaId, rows, TU_MAX_ROWS, &remoteOk);
    memset(&c, 0, sizeof(c));
    for (i = 0; i < n; i++)
    {
        if (rows[i].state == TU_ACTIVE && rows[i].version > c.active) c.active = rows[i].version;
        if (rows[i].mine && rows[i].tuid && rows[i].version > c.newest) { c.newest = rows[i].version; c.best = rows[i]; }
    }
    c.state = !remoteOk ? TUC_FAILED : c.newest ? TUC_READY : TUC_NONE;
    c.mark = c.state == TUC_READY && c.best.state != TU_ACTIVE && c.newest > c.active;
    EnterCriticalSection(&s_lock);
    if (t->index < (int)s_checks.size() && s_checks[t->index].titleId == t->game.titleId)
    {
        c.titleId = s_checks[t->index].titleId;
        memcpy(c.name, s_checks[t->index].name, sizeof(c.name));
        s_checks[t->index] = c;
        s_checkDone++;
    }
    LeaveCriticalSection(&s_lock);
}

static DWORD WINAPI tu_thread(LPVOID)
{
    for (;;)
    {
        Task t;
        int have = 0;
        WaitForSingleObject(s_wake, 1000);
        EnterCriticalSection(&s_lock);
        if (!s_tasks.empty())
        {
            t = s_tasks.front();
            s_tasks.pop_front();
            s_status.busy = t.kind == TASK_INSTALL || t.kind == TASK_DISABLE || t.kind == TASK_DELETE;
            s_status.queued = (int)s_tasks.size();
            have = 1;
        }
        LeaveCriticalSection(&s_lock);
        if (!have) continue;
        switch (t.kind)
        {
        case TASK_LIST: list(&t.game); break;
        case TASK_INSTALL: install(t.titleId, &t.row); break;
        case TASK_DISABLE: set_last(disable_all(t.titleId) ? "TU desactivado (sigue guardado)" : "No se pudo desactivar"); break;
        case TASK_DELETE: delete_stored(t.titleId, &t.row); break;
        case TASK_CHECK: check(&t); break;
        }
        EnterCriticalSection(&s_lock);
        if (t.kind != TASK_LIST && t.kind != TASK_CHECK) s_status.done++;
        s_status.busy = 0;
        s_status.what[0] = 0;
        s_status.got = s_status.total = 0;
        LeaveCriticalSection(&s_lock);
        if (!s_tasks.empty()) SetEvent(s_wake);
    }
}

static void push(const Task &t, int front)
{
    EnterCriticalSection(&s_lock);
    if (front) s_tasks.push_front(t);
    else s_tasks.push_back(t);
    s_status.queued = (int)s_tasks.size();
    LeaveCriticalSection(&s_lock);
    SetEvent(s_wake);
}

void TuStart(void)
{
    HANDLE t;
    InitializeCriticalSection(&s_lock);
    s_wake = CreateEvent(NULL, FALSE, FALSE, NULL);
    t = CreateThread(NULL, 128 * 1024, tu_thread, NULL, CREATE_SUSPENDED, NULL);
    if (!t) return;
    XSetThreadProcessor(t, 3);
    ResumeThread(t);
    CloseHandle(t);
}

void TuOpen(const Game *g)
{
    Task t;
    memset(&t, 0, sizeof(t));
    t.kind = TASK_LIST;
    t.titleId = g->titleId;
    t.game = *g;
    EnterCriticalSection(&s_lock);
    memset(&s_list, 0, sizeof(s_list));
    s_list.titleId = g->titleId;
    s_list.state = TU_LIST_LOADING;
    LeaveCriticalSection(&s_lock);
    push(t, 1);   // before a library check's lookups
}

void TuGetList(TuList *out)
{
    EnterCriticalSection(&s_lock);
    *out = s_list;
    LeaveCriticalSection(&s_lock);
}

void TuInstall(DWORD titleId, const TuRow *r)
{
    Task t;
    memset(&t, 0, sizeof(t));
    t.kind = TASK_INSTALL;
    t.titleId = titleId;
    t.row = *r;
    push(t, 0);
}

void TuDisableAll(DWORD titleId)
{
    Task t;
    memset(&t, 0, sizeof(t));
    t.kind = TASK_DISABLE;
    t.titleId = titleId;
    push(t, 0);
}

void TuDeleteStored(DWORD titleId, const TuRow *r)
{
    Task t;
    memset(&t, 0, sizeof(t));
    t.kind = TASK_DELETE;
    t.titleId = titleId;
    t.row = *r;
    push(t, 0);
}

void TuGetStatus(TuStatus *out)
{
    EnterCriticalSection(&s_lock);
    *out = s_status;
    LeaveCriticalSection(&s_lock);
    if (s_downloading)
    {
        out->got = s_pr.got;
        if (s_pr.total) out->total = s_pr.total;
    }
}

void TuCheckAll(const std::vector<Game> &games)
{
    int i;
    EnterCriticalSection(&s_lock);
    // the old check's lookups dropped
    {
        std::deque<Task> keep;
        for (i = 0; i < (int)s_tasks.size(); i++)
            if (s_tasks[i].kind != TASK_CHECK) keep.push_back(s_tasks[i]);
        s_tasks.swap(keep);
    }
    s_checks.clear();
    s_checkDone = 0;
    for (i = 0; i < (int)games.size(); i++)
    {
        const Game &g = games[i];
        TuCheck c;
        Task t;
        int j, dup = 0;
        if (!g.titleId || (g.cat != CAT_360 && g.cat != CAT_ARCADE)) continue;
        for (j = 0; j < (int)s_checks.size(); j++)
            if (s_checks[j].titleId == g.titleId) dup = 1;
        if (dup) continue;
        memset(&c, 0, sizeof(c));
        c.titleId = g.titleId;
        copy_str(c.name, g.name, sizeof(c.name));
        s_checks.push_back(c);
        memset(&t, 0, sizeof(t));
        t.kind = TASK_CHECK;
        t.titleId = g.titleId;
        t.game = g;
        t.index = (int)s_checks.size() - 1;
        s_tasks.push_back(t);
    }
    s_status.queued = (int)s_tasks.size();
    LeaveCriticalSection(&s_lock);
    SetEvent(s_wake);
}

void TuCheckGet(std::vector<TuCheck> *out, int *done, int *total)
{
    EnterCriticalSection(&s_lock);
    *out = s_checks;
    *done = s_checkDone;
    *total = (int)s_checks.size();
    LeaveCriticalSection(&s_lock);
}

void TuCheckMark(int index, int mark)
{
    EnterCriticalSection(&s_lock);
    if (index >= 0 && index < (int)s_checks.size()) s_checks[index].mark = mark;
    LeaveCriticalSection(&s_lock);
}
