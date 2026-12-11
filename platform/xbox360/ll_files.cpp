// LAIKA Launch - the file manager's model (see ll_files.h).
#include "ll_files.h"
#include "ll_lang.h"

#include <stdio.h>
#include <string.h>
#include <algorithm>

#include "../../core/common/h64_log.h"

static const char *const s_drives[] = { "Hdd1:", "Usb0:", "Usb1:", "Usb2:", "Dvd:", "game:" };
#define DRIVE_COUNT ((int)(sizeof(s_drives) / sizeof(s_drives[0])))

void FormatSize(ULONGLONG b, char *out, int size)
{
    if (b >= 1024ULL * 1024 * 1024) _snprintf(out, size - 1, L("%.1f GB"), b / (1024.0 * 1024 * 1024));
    else if (b >= 1024 * 1024) _snprintf(out, size - 1, L("%.1f MB"), b / (1024.0 * 1024));
    else if (b >= 1024) _snprintf(out, size - 1, L("%d KB"), (int)(b / 1024));
    else _snprintf(out, size - 1, L("%d B"), (int)b);
    out[size - 1] = 0;
}

struct EntryOrder
{
    bool operator()(const FileEntry &a, const FileEntry &b) const
    {
        if (a.name == "..") return b.name != "..";
        if (b.name == "..") return false;
        if (a.dir != b.dir) return a.dir > b.dir;
        return _stricmp(a.name.c_str(), b.name.c_str()) < 0;
    }
};

void PaneReload(Pane *p)
{
    char pattern[300];
    WIN32_FIND_DATA fd;
    HANDLE h;
    p->items.clear();
    p->freeBytes = 0;
    if (!p->dir[0])
    {
        int i;
        for (i = 0; i < DRIVE_COUNT; i++)
        {
            char root[16];
            _snprintf(root, sizeof(root) - 1, "%s\\", s_drives[i]);
            root[sizeof(root) - 1] = 0;
            if (GetFileAttributesA(root) != 0xFFFFFFFF)
            {
                FileEntry e;
                e.name = s_drives[i];
                e.dir = 1;
                e.size = 0;
                e.marked = 0;
                p->items.push_back(e);
            }
        }
    }
    else
    {
        ULARGE_INTEGER av, tot, fr;
        FileEntry up;
        char root[16];
        const char *colon = strchr(p->dir, ':');
        up.name = "..";
        up.dir = 1;
        up.size = 0;
        up.marked = 0;
        p->items.push_back(up);
        _snprintf(pattern, sizeof(pattern) - 1, "%s%s*", p->dir, p->dir[strlen(p->dir) - 1] == '\\' ? "" : "\\");
        pattern[sizeof(pattern) - 1] = 0;
        h = FindFirstFile(pattern, &fd);
        if (h != INVALID_HANDLE_VALUE)
        {
            do
            {
                FileEntry e;
                if (!strcmp(fd.cFileName, ".") || !strcmp(fd.cFileName, "..")) continue;
                e.name = fd.cFileName;
                e.dir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
                e.size = ((ULONGLONG)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
                e.marked = 0;
                p->items.push_back(e);
            } while (FindNextFile(h, &fd));
            FindClose(h);
        }
        if (colon && colon - p->dir < 12)
        {
            memcpy(root, p->dir, colon - p->dir + 1);
            root[colon - p->dir + 1] = '\\';
            root[colon - p->dir + 2] = 0;
            if (GetDiskFreeSpaceExA(root, &av, &tot, &fr)) p->freeBytes = av.QuadPart;
        }
    }
    std::sort(p->items.begin(), p->items.end(), EntryOrder());
    if (p->sel >= (int)p->items.size()) p->sel = (int)p->items.size() - 1;
    if (p->sel < 0) p->sel = 0;
}

void PaneOpen(Pane *p, const char *dir)
{
    strncpy(p->dir, dir, sizeof(p->dir) - 1);
    p->dir[sizeof(p->dir) - 1] = 0;
    p->sel = 0;
    p->scroll = 0;
    PaneReload(p);
}

void PanePath(const Pane *p, int i, char *out, int size)
{
    if (i < 0 || i >= (int)p->items.size()) { out[0] = 0; return; }
    if (!p->dir[0]) _snprintf(out, size - 1, "%s\\", p->items[i].name.c_str());
    else _snprintf(out, size - 1, "%s%s%s", p->dir, p->dir[strlen(p->dir) - 1] == '\\' ? "" : "\\", p->items[i].name.c_str());
    out[size - 1] = 0;
}

void PaneUp(Pane *p)
{
    char was[260], *cut;
    int i;
    if (!p->dir[0]) return;
    strcpy(was, p->dir);
    cut = strrchr(p->dir, '\\');
    if (!cut || !cut[1]) p->dir[0] = 0;                  // "Hdd1:\" -> the drives
    else if (cut > p->dir && cut[-1] == ':') cut[1] = 0;  // "Hdd1:\Games" -> "Hdd1:\"
    else *cut = 0;
    PaneOpen(p, p->dir);
    // the folder we came out of selected
    {
        const char *name = strrchr(was, '\\');
        name = name && name[1] ? name + 1 : was;
        for (i = 0; i < (int)p->items.size(); i++)
            if (!_stricmp(p->items[i].name.c_str(), name) || (!p->dir[0] && !_strnicmp(was, p->items[i].name.c_str(), p->items[i].name.size())))
            {
                p->sel = i;
                break;
            }
    }
}

int PaneEnter(Pane *p)
{
    char path[300];
    if (p->items.empty()) return 0;
    if (!p->items[p->sel].dir) return 0;
    if (p->items[p->sel].name == "..") { PaneUp(p); return 1; }
    PanePath(p, p->sel, path, sizeof(path));
    PaneOpen(p, path);
    return 1;
}

// ---- Jobs ----
static CRITICAL_SECTION s_lock;
static int s_lockMade;
static JobStatus s_job;
static volatile LONG s_cancel;
static std::vector<std::string> s_srcs;
static char s_toDir[260];

static void lock_init(void)
{
    if (!s_lockMade) { InitializeCriticalSection(&s_lock); s_lockMade = 1; }
}

static ULONGLONG tree_size(const char *path, int *files)
{
    WIN32_FILE_ATTRIBUTE_DATA fa;
    ULONGLONG total = 0;
    if (!GetFileAttributesEx(path, GetFileExInfoStandard, &fa)) return 0;
    if (!(fa.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
    {
        (*files)++;
        return ((ULONGLONG)fa.nFileSizeHigh << 32) | fa.nFileSizeLow;
    }
    {
        char pattern[300], sub[300];
        WIN32_FIND_DATA fd;
        HANDLE h;
        _snprintf(pattern, sizeof(pattern) - 1, "%s\\*", path);
        pattern[sizeof(pattern) - 1] = 0;
        h = FindFirstFile(pattern, &fd);
        if (h == INVALID_HANDLE_VALUE) return 0;
        do
        {
            if (!strcmp(fd.cFileName, ".") || !strcmp(fd.cFileName, "..")) continue;
            _snprintf(sub, sizeof(sub) - 1, "%s\\%s", path, fd.cFileName);
            sub[sizeof(sub) - 1] = 0;
            total += tree_size(sub, files);
        } while (FindNextFile(h, &fd));
        FindClose(h);
    }
    return total;
}

static void set_current(const char *path)
{
    const char *name = strrchr(path, '\\');
    EnterCriticalSection(&s_lock);
    strncpy(s_job.current, name ? name + 1 : path, sizeof(s_job.current) - 1);
    s_job.current[sizeof(s_job.current) - 1] = 0;
    LeaveCriticalSection(&s_lock);
}

static int copy_file(const char *from, const char *to)
{
    static char buf[1024 * 1024];
    HANDLE in, out;
    DWORD got, put;
    int ok = 1;
    set_current(from);
    in = CreateFile(from, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (in == INVALID_HANDLE_VALUE) return 0;
    out = CreateFile(to, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (out == INVALID_HANDLE_VALUE) { CloseHandle(in); return 0; }
    while (ReadFile(in, buf, sizeof(buf), &got, NULL) && got)
    {
        if (s_cancel || !WriteFile(out, buf, got, &put, NULL) || put != got) { ok = 0; break; }
        EnterCriticalSection(&s_lock);
        s_job.done += got;
        LeaveCriticalSection(&s_lock);
    }
    CloseHandle(in);
    CloseHandle(out);
    if (!ok) DeleteFileA(to);
    return ok;
}

static int copy_tree(const char *from, const char *to)
{
    DWORD a = GetFileAttributesA(from);
    int ok = 1;
    if (a == 0xFFFFFFFF) return 0;
    if (!(a & FILE_ATTRIBUTE_DIRECTORY)) return copy_file(from, to);
    CreateDirectoryA(to, NULL);
    {
        char pattern[300], s1[300], s2[300];
        WIN32_FIND_DATA fd;
        HANDLE h;
        _snprintf(pattern, sizeof(pattern) - 1, "%s\\*", from);
        pattern[sizeof(pattern) - 1] = 0;
        h = FindFirstFile(pattern, &fd);
        if (h == INVALID_HANDLE_VALUE) return 1;
        do
        {
            if (!strcmp(fd.cFileName, ".") || !strcmp(fd.cFileName, "..")) continue;
            if (s_cancel) { ok = 0; break; }
            _snprintf(s1, sizeof(s1) - 1, "%s\\%s", from, fd.cFileName);
            s1[sizeof(s1) - 1] = 0;
            _snprintf(s2, sizeof(s2) - 1, "%s\\%s", to, fd.cFileName);
            s2[sizeof(s2) - 1] = 0;
            if (!copy_tree(s1, s2)) { ok = 0; s_job.failed++; }
        } while (FindNextFile(h, &fd));
        FindClose(h);
    }
    return ok;
}

static int delete_tree(const char *path)
{
    DWORD a = GetFileAttributesA(path);
    if (a == 0xFFFFFFFF) return 0;
    set_current(path);
    if (!(a & FILE_ATTRIBUTE_DIRECTORY)) return DeleteFileA(path) != 0;
    {
        char pattern[300], sub[300];
        WIN32_FIND_DATA fd;
        HANDLE h;
        _snprintf(pattern, sizeof(pattern) - 1, "%s\\*", path);
        pattern[sizeof(pattern) - 1] = 0;
        h = FindFirstFile(pattern, &fd);
        if (h != INVALID_HANDLE_VALUE)
        {
            do
            {
                if (!strcmp(fd.cFileName, ".") || !strcmp(fd.cFileName, "..")) continue;
                if (s_cancel) break;
                _snprintf(sub, sizeof(sub) - 1, "%s\\%s", path, fd.cFileName);
                sub[sizeof(sub) - 1] = 0;
                delete_tree(sub);
            } while (FindNextFile(h, &fd));
            FindClose(h);
        }
    }
    return RemoveDirectoryA(path) != 0;
}

static DWORD WINAPI job_thread(LPVOID)
{
    int i, op = s_job.op, files = 0;
    ULONGLONG total = 0;
    for (i = 0; i < (int)s_srcs.size(); i++) total += op == JOB_DELETE ? 0 : tree_size(s_srcs[i].c_str(), &files);
    EnterCriticalSection(&s_lock);
    s_job.total = total;
    s_job.files = files;
    LeaveCriticalSection(&s_lock);
    for (i = 0; i < (int)s_srcs.size() && !s_cancel; i++)
    {
        const char *src = s_srcs[i].c_str(), *name = strrchr(src, '\\');
        char dst[300];
        name = name ? name + 1 : src;
        _snprintf(dst, sizeof(dst) - 1, "%s%s%s", s_toDir, s_toDir[0] && s_toDir[strlen(s_toDir) - 1] == '\\' ? "" : "\\", name);
        dst[sizeof(dst) - 1] = 0;
        if (op == JOB_DELETE) { if (!delete_tree(src)) s_job.failed++; continue; }
        // a move on the same drive is a rename
        if (op == JOB_MOVE && !_strnicmp(src, dst, (size_t)(strchr(src, ':') - src + 1)) && MoveFileA(src, dst)) continue;
        if (!copy_tree(src, dst)) { s_job.failed++; continue; }
        if (op == JOB_MOVE) delete_tree(src);
    }
    H64_INFO("[files] job %d: %d items, %d failed", op, (int)s_srcs.size(), s_job.failed);
    EnterCriticalSection(&s_lock);
    s_job.busy = 0;
    LeaveCriticalSection(&s_lock);
    return 0;
}

int JobStart(int op, const Pane *from, const char *toDir)
{
    int i, any = 0;
    HANDLE t;
    char path[300];
    lock_init();
    if (s_job.busy || !from->dir[0]) return 0;
    s_srcs.clear();
    for (i = 0; i < (int)from->items.size(); i++)
        if (from->items[i].marked) { PanePath(from, i, path, sizeof(path)); s_srcs.push_back(path); any = 1; }
    if (!any && from->sel < (int)from->items.size() && from->items[from->sel].name != "..")
    {
        PanePath(from, from->sel, path, sizeof(path));
        s_srcs.push_back(path);
    }
    if (s_srcs.empty()) return 0;
    if (op != JOB_DELETE)
    {
        if (!toDir || !toDir[0] || !_stricmp(toDir, from->dir)) return 0;
        strncpy(s_toDir, toDir, sizeof(s_toDir) - 1);
        s_toDir[sizeof(s_toDir) - 1] = 0;
    }
    memset(&s_job, 0, sizeof(s_job));
    s_job.busy = 1;
    s_job.op = op;
    s_cancel = 0;
    t = CreateThread(NULL, 64 * 1024, job_thread, NULL, CREATE_SUSPENDED, NULL);
    if (!t) { s_job.busy = 0; return 0; }
    XSetThreadProcessor(t, 2);
    ResumeThread(t);
    CloseHandle(t);
    return 1;
}

void JobGet(JobStatus *s)
{
    lock_init();
    EnterCriticalSection(&s_lock);
    *s = s_job;
    LeaveCriticalSection(&s_lock);
}

void JobCancel(void) { s_cancel = 1; }
