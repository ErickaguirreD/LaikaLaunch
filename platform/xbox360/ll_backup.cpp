// LAIKA Launch - the backup (see ll_backup.h).
#include <xtl.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "../../core/common/h64_log.h"
#include "ll_backup.h"

#define BK_FOLDER "LAIKA Launch backup"
#define BK_STAGE "game:\\data\\restore"

// The files of each part: "data\x" lives in game:\data, the others in game:\ (BK_IMAGES: the whole game:\cache).
static const char *const s_settingsFiles[] = { "data\\settings.ini", "data\\weather.txt", "data\\search.txt", NULL };
static const char *const s_libraryFiles[] = { "data\\games.db", "launch.ini", "data\\names1", "data\\scrape6", "data\\ssmatch1", "data\\ssmatch2",
                                              "data\\ssretry1", "data\\bgfill1", "data\\bgfill2", "data\\bgres1", NULL };
static const char *const s_activityFiles[] = { "data\\activity.txt", NULL };
static const char *const *const s_partFiles[3] = { s_settingsFiles, s_libraryFiles, s_activityFiles };
static const char *const s_drives[] = { "Usb0:", "Usb1:", "Usb2:", "Hdd1:" };

static CRITICAL_SECTION s_lock;
static volatile LONG s_lockInit, s_busy, s_state;
static BackupInfo s_info;
static int s_driveMap[4];
static ULONGLONG s_done, s_total;
static char s_why[96];
static int s_jobDrive, s_jobParts;

static void lock(void)
{
    if (!InterlockedExchange(&s_lockInit, 1)) InitializeCriticalSection(&s_lock);
    EnterCriticalSection(&s_lock);
}
static void unlock(void) { LeaveCriticalSection(&s_lock); }

static int drive_there(const char *d)
{
    char root[8];
    ULARGE_INTEGER av, tot, fr;
    _snprintf(root, sizeof(root) - 1, "%s\\", d);
    root[sizeof(root) - 1] = 0;
    return GetDiskFreeSpaceExA(root, &av, &tot, &fr) && tot.QuadPart;
}

const char *BackupDrive(int i) { return i >= 0 && i < s_info.drives ? s_drives[s_driveMap[i]] : ""; }

static ULONGLONG file_size(const char *path)
{
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!GetFileAttributesExA(path, GetFileExInfoStandard, &a) || (a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) return 0;
    return ((ULONGLONG)a.nFileSizeHigh << 32) | a.nFileSizeLow;
}

static ULONGLONG tree_size(const char *dir)
{
    char pattern[300], sub[300];
    WIN32_FIND_DATA fd;
    HANDLE h;
    ULONGLONG n = 0;
    _snprintf(pattern, sizeof(pattern) - 1, "%s\\*", dir);
    pattern[sizeof(pattern) - 1] = 0;
    h = FindFirstFile(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do
    {
        if (!strcmp(fd.cFileName, ".") || !strcmp(fd.cFileName, "..")) continue;
        _snprintf(sub, sizeof(sub) - 1, "%s\\%s", dir, fd.cFileName);
        sub[sizeof(sub) - 1] = 0;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) n += tree_size(sub);
        else n += ((ULONGLONG)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
    } while (FindNextFile(h, &fd));
    FindClose(h);
    return n;
}

static ULONGLONG part_size(int k)
{
    ULONGLONG n = 0;
    char path[300];
    int i;
    if (k == 3) return tree_size("game:\\cache");
    for (i = 0; s_partFiles[k][i]; i++)
    {
        _snprintf(path, sizeof(path) - 1, "game:\\%s", s_partFiles[k][i]);
        path[sizeof(path) - 1] = 0;
        n += file_size(path);
    }
    return n;
}

// The newest copy's folder on `d` ("" when none) and what it holds (its parts.txt).
static void newest_copy(const char *d, char *out, int size, int *parts)
{
    char pattern[300], path[300];
    WIN32_FIND_DATA fd;
    HANDLE h;
    FILE *f;
    out[0] = 0;
    *parts = 0;
    _snprintf(pattern, sizeof(pattern) - 1, "%s\\" BK_FOLDER "\\*", d);
    pattern[sizeof(pattern) - 1] = 0;
    h = FindFirstFile(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do
    {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] < '0' || fd.cFileName[0] > '9') continue;
        _snprintf(path, sizeof(path) - 1, "%s\\" BK_FOLDER "\\%s\\parts.txt", d, fd.cFileName);
        path[sizeof(path) - 1] = 0;
        if (GetFileAttributesA(path) == 0xFFFFFFFF) continue;   // (one cut short)
        if (strcmp(fd.cFileName, out) > 0) { strncpy(out, fd.cFileName, size - 1); out[size - 1] = 0; }
    } while (FindNextFile(h, &fd));
    FindClose(h);
    if (!out[0]) return;
    _snprintf(path, sizeof(path) - 1, "%s\\" BK_FOLDER "\\%s\\parts.txt", d, out);
    path[sizeof(path) - 1] = 0;
    if ((f = fopen(path, "r")) != NULL) { if (fscanf(f, "%d", parts) != 1) *parts = 0; fclose(f); }
}

static DWORD WINAPI measure_thread(LPVOID p)
{
    const int d = (int)(INT_PTR)p;
    ULONGLONG sizes[BK_PARTS];
    char latest[32];
    int parts = 0, k;
    ULARGE_INTEGER av, tot, fr;
    char root[8];
    for (k = 0; k < BK_PARTS; k++) sizes[k] = part_size(k);
    latest[0] = 0;
    av.QuadPart = 0;
    if (d >= 0 && d < s_info.drives)
    {
        newest_copy(s_drives[s_driveMap[d]], latest, sizeof(latest), &parts);
        _snprintf(root, sizeof(root) - 1, "%s\\", s_drives[s_driveMap[d]]);
        root[sizeof(root) - 1] = 0;
        if (!GetDiskFreeSpaceExA(root, &av, &tot, &fr)) av.QuadPart = 0;
    }
    lock();
    memcpy(s_info.partBytes, sizes, sizeof(sizes));
    strcpy(s_info.latest, latest);
    s_info.latestParts = parts;
    s_info.freeBytes = av.QuadPart;
    s_info.measured = 1;
    unlock();
    InterlockedExchange(&s_busy, 0);
    return 0;
}

static void start_thread(LPTHREAD_START_ROUTINE fn, void *arg)
{
    HANDLE t = CreateThread(NULL, 64 * 1024, fn, arg, CREATE_SUSPENDED, NULL);
    if (!t) { InterlockedExchange(&s_busy, 0); return; }
    XSetThreadProcessor(t, 4);
    SetThreadPriority(t, THREAD_PRIORITY_BELOW_NORMAL);
    ResumeThread(t);
    CloseHandle(t);
}

void BackupMeasure(int drive)
{
    int i, n = 0;
    if (InterlockedExchange(&s_busy, 1)) return;
    for (i = 0; i < 4; i++) if (drive_there(s_drives[i])) s_driveMap[n++] = i;
    lock();
    s_info.drives = n;
    unlock();
    start_thread(measure_thread, (void *)(INT_PTR)drive);
}

void BackupGetInfo(BackupInfo *out)
{
    lock();
    *out = s_info;
    unlock();
}

// ---- copying ----
static void fail(const char *why)
{
    lock();
    strncpy(s_why, why, sizeof(s_why) - 1);
    s_why[sizeof(s_why) - 1] = 0;
    unlock();
    H64_INFO("[backup] failed: %s", why);
    InterlockedExchange(&s_state, BK_FAILED);
}

static int copy_one(const char *from, const char *to)
{
    static char buf[256 * 1024];
    HANDLE in, out;
    DWORD got, put;
    int ok = 1;
    in = CreateFile(from, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (in == INVALID_HANDLE_VALUE) return -1;   // not there: skipped
    out = CreateFile(to, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (out == INVALID_HANDLE_VALUE) { CloseHandle(in); return 0; }
    while (ReadFile(in, buf, sizeof(buf), &got, NULL) && got)
    {
        if (!WriteFile(out, buf, got, &put, NULL) || put != got) { ok = 0; break; }
        lock();
        s_done += got;
        unlock();
    }
    CloseHandle(in);
    CloseHandle(out);
    if (!ok) DeleteFileA(to);
    return ok;
}

static int copy_tree(const char *from, const char *to)
{
    char pattern[300], a[300], b[300];
    WIN32_FIND_DATA fd;
    HANDLE h;
    int ok = 1;
    CreateDirectoryA(to, NULL);
    _snprintf(pattern, sizeof(pattern) - 1, "%s\\*", from);
    pattern[sizeof(pattern) - 1] = 0;
    h = FindFirstFile(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return 1;
    do
    {
        if (!strcmp(fd.cFileName, ".") || !strcmp(fd.cFileName, "..")) continue;
        _snprintf(a, sizeof(a) - 1, "%s\\%s", from, fd.cFileName);
        _snprintf(b, sizeof(b) - 1, "%s\\%s", to, fd.cFileName);
        a[sizeof(a) - 1] = b[sizeof(b) - 1] = 0;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ok = copy_tree(a, b);
        else ok = copy_one(a, b) != 0;
    } while (ok && FindNextFile(h, &fd));
    FindClose(h);
    return ok;
}

// "data\settings.ini" -> "data_settings.ini" (a copy's files side by side)
static void flat_name(const char *rel, char *out, int size)
{
    int i;
    strncpy(out, rel, size - 1);
    out[size - 1] = 0;
    for (i = 0; out[i]; i++) if (out[i] == '\\') out[i] = '_';
}

static DWORD WINAPI save_thread(LPVOID)
{
    const char *d = s_drives[s_driveMap[s_jobDrive]];
    char dir[200], from[300], to[300], flat[64];
    SYSTEMTIME t;
    FILE *f;
    int k, i;
    GetLocalTime(&t);
    _snprintf(dir, sizeof(dir) - 1, "%s\\" BK_FOLDER, d);
    dir[sizeof(dir) - 1] = 0;
    CreateDirectoryA(dir, NULL);
    _snprintf(dir, sizeof(dir) - 1, "%s\\" BK_FOLDER "\\%04d-%02d-%02d_%02d%02d", d, t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute);
    dir[sizeof(dir) - 1] = 0;
    if (!CreateDirectoryA(dir, NULL) && GetLastError() != ERROR_ALREADY_EXISTS) { fail("no se pudo crear la carpeta"); return 0; }
    H64_INFO("[backup] saving parts %d to %s (%u KB)", s_jobParts, dir, (unsigned)(s_total >> 10));
    for (k = 0; k < 3; k++)
    {
        if (!(s_jobParts & (1 << k))) continue;
        for (i = 0; s_partFiles[k][i]; i++)
        {
            _snprintf(from, sizeof(from) - 1, "game:\\%s", s_partFiles[k][i]);
            flat_name(s_partFiles[k][i], flat, sizeof(flat));
            _snprintf(to, sizeof(to) - 1, "%s\\%s", dir, flat);
            from[sizeof(from) - 1] = to[sizeof(to) - 1] = 0;
            if (!copy_one(from, to)) { fail("no se pudo escribir en la unidad"); return 0; }
        }
    }
    if (s_jobParts & BK_IMAGES)
    {
        _snprintf(to, sizeof(to) - 1, "%s\\cache", dir);
        to[sizeof(to) - 1] = 0;
        if (!copy_tree("game:\\cache", to)) { fail("no se pudo escribir en la unidad"); return 0; }
    }
    // parts.txt last: a copy without it was cut short (never offered to restore)
    _snprintf(to, sizeof(to) - 1, "%s\\parts.txt", dir);
    to[sizeof(to) - 1] = 0;
    if (!(f = fopen(to, "w"))) { fail("no se pudo escribir en la unidad"); return 0; }
    fprintf(f, "%d\nLAIKA Launch\n", s_jobParts);
    fclose(f);
    H64_INFO("[backup] saved (%u KB)", (unsigned)(s_done >> 10));
    InterlockedExchange(&s_state, BK_SAVED);
    InterlockedExchange(&s_busy, 0);
    return 0;
}

static DWORD WINAPI restore_thread(LPVOID)
{
    const char *d = s_drives[s_driveMap[s_jobDrive]];
    char latest[32], dir[200], from[300], to[300], flat[64];
    FILE *f;
    int parts, k, i;
    newest_copy(d, latest, sizeof(latest), &parts);
    if (!latest[0]) { fail("no hay copias en la unidad"); InterlockedExchange(&s_busy, 0); return 0; }
    _snprintf(dir, sizeof(dir) - 1, "%s\\" BK_FOLDER "\\%s", d, latest);
    dir[sizeof(dir) - 1] = 0;
    H64_INFO("[backup] restoring %s (parts %d)", dir, parts);
    // the images straight into the cache (named by title: nothing to undo); the rest staged for the next start
    if (parts & BK_IMAGES)
    {
        _snprintf(from, sizeof(from) - 1, "%s\\cache", dir);
        from[sizeof(from) - 1] = 0;
        lock();
        s_total += tree_size(from);
        unlock();
        CreateDirectoryA("game:\\cache", NULL);
        if (!copy_tree(from, "game:\\cache")) { fail("no se pudieron copiar las portadas"); InterlockedExchange(&s_busy, 0); return 0; }
    }
    CreateDirectoryA(BK_STAGE, NULL);
    for (k = 0; k < 3; k++)
    {
        if (!(parts & (1 << k))) continue;
        for (i = 0; s_partFiles[k][i]; i++)
        {
            flat_name(s_partFiles[k][i], flat, sizeof(flat));
            _snprintf(from, sizeof(from) - 1, "%s\\%s", dir, flat);
            _snprintf(to, sizeof(to) - 1, BK_STAGE "\\%s", flat);
            from[sizeof(from) - 1] = to[sizeof(to) - 1] = 0;
            if (!copy_one(from, to)) { fail("no se pudo leer la copia"); InterlockedExchange(&s_busy, 0); return 0; }
        }
    }
    if (!(f = fopen(BK_STAGE "\\ready", "w"))) { fail("no se pudo preparar"); InterlockedExchange(&s_busy, 0); return 0; }
    fprintf(f, "%d\n", parts);
    fclose(f);
    H64_INFO("[backup] restore of %s staged", latest);
    InterlockedExchange(&s_state, BK_RESTORED);
    InterlockedExchange(&s_busy, 0);
    return 0;
}

void BackupSaveStart(int drive, int parts, void (*flush)(void))
{
    int k;
    if (drive < 0 || drive >= s_info.drives || !parts || InterlockedExchange(&s_busy, 1)) return;
    if (flush) flush();
    s_jobDrive = drive;
    s_jobParts = parts;
    lock();
    s_done = s_total = 0;
    for (k = 0; k < BK_PARTS; k++) if (parts & (1 << k)) s_total += s_info.partBytes[k];   // (as measured)
    s_why[0] = 0;
    unlock();
    InterlockedExchange(&s_state, BK_WORKING);
    start_thread(save_thread, NULL);
}

void BackupRestoreStart(int drive)
{
    int k;
    if (drive < 0 || drive >= s_info.drives || InterlockedExchange(&s_busy, 1)) return;
    s_jobDrive = drive;
    lock();
    s_done = s_total = 0;
    for (k = 0; k < 3; k++) if (s_info.latestParts & (1 << k)) s_total += s_info.partBytes[k];
    s_why[0] = 0;
    unlock();
    InterlockedExchange(&s_state, BK_WORKING);
    start_thread(restore_thread, NULL);
}

int BackupState(ULONGLONG *done, ULONGLONG *total, char *why, int whySize)
{
    lock();
    if (done) *done = s_done;
    if (total) *total = s_total;
    if (why && whySize) { strncpy(why, s_why, whySize - 1); why[whySize - 1] = 0; }
    unlock();
    return (int)s_state;
}

void BackupStateClear(void)
{
    if (s_state != BK_WORKING) InterlockedExchange(&s_state, BK_IDLE);
}

void BackupApplyPending(void)
{
    char from[300], to[300], flat[64];
    int k, i, n = 0;
    if (GetFileAttributesA(BK_STAGE "\\ready") == 0xFFFFFFFF)
    {
        // (a restore cut short: its files dropped)
        if (GetFileAttributesA(BK_STAGE) != 0xFFFFFFFF)
        {
            for (k = 0; k < 3; k++)
                for (i = 0; s_partFiles[k][i]; i++)
                {
                    flat_name(s_partFiles[k][i], flat, sizeof(flat));
                    _snprintf(from, sizeof(from) - 1, BK_STAGE "\\%s", flat);
                    from[sizeof(from) - 1] = 0;
                    DeleteFileA(from);
                }
            RemoveDirectoryA(BK_STAGE);
        }
        return;
    }
    for (k = 0; k < 3; k++)
        for (i = 0; s_partFiles[k][i]; i++)
        {
            flat_name(s_partFiles[k][i], flat, sizeof(flat));
            _snprintf(from, sizeof(from) - 1, BK_STAGE "\\%s", flat);
            _snprintf(to, sizeof(to) - 1, "game:\\%s", s_partFiles[k][i]);
            from[sizeof(from) - 1] = to[sizeof(to) - 1] = 0;
            if (GetFileAttributesA(from) == 0xFFFFFFFF) continue;
            DeleteFileA(to);
            if (MoveFileA(from, to)) n++;
        }
    DeleteFileA(BK_STAGE "\\ready");
    RemoveDirectoryA(BK_STAGE);
    H64_INFO("[backup] restore applied (%d files)", n);
}
