// LAIKA Launch - the file manager's model: a folder's listing, and copying,
// moving and deleting on a worker thread (whole folders too), with progress.
#ifndef LL_FILES_H
#define LL_FILES_H

#include <xtl.h>
#include <vector>
#include <string>

struct FileEntry
{
    std::string name;
    int dir;
    ULONGLONG size;
    int marked;
};

// A folder ("" is the list of drives), its entries (folders first, by name; ".." first inside a drive).
struct Pane
{
    char dir[260];
    std::vector<FileEntry> items;
    int sel;
    float scroll;
    ULONGLONG freeBytes;
};

void PaneOpen(Pane *p, const char *dir);
void PaneReload(Pane *p);
// Into the selected folder, or up with "..". 1 when it changed folder.
int PaneEnter(Pane *p);
void PaneUp(Pane *p);
// "Hdd1:\Games\x" of the selected entry.
void PanePath(const Pane *p, int i, char *out, int size);

enum { JOB_COPY = 0, JOB_MOVE, JOB_DELETE };
struct JobStatus
{
    int busy, op;
    ULONGLONG done, total;
    int files;
    char current[128];
    int failed;             // files that could not be done (last job)
};
// The marked entries of `from` (or its selection when none is marked) copied / moved to `toDir`, or deleted.
int JobStart(int op, const Pane *from, const char *toDir);
void JobGet(JobStatus *s);
void JobCancel(void);

void FormatSize(ULONGLONG bytes, char *out, int size);

#endif
