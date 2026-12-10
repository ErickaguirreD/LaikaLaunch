// LAIKA Launch - the DVD drive (see ll_disc.h).
#include "ll_disc.h"

#include <string.h>

#include "../../core/common/h64_log.h"
#include "ll_games.h"

extern "C" VOID __stdcall HalSendSMCMessage(LPVOID input, LPVOID output);

static DiscState s_state;
static CRITICAL_SECTION s_lock;

static DWORD WINAPI disc_thread(LPVOID)
{
    for (;;)
    {
        // A drive spinning up blocks this for a few seconds: never the interface's thread.
        DWORD a = GetFileAttributesA(DISC_PATH);
        int there = a != 0xFFFFFFFF && !(a & FILE_ATTRIBUTE_DIRECTORY);
        DiscState now;
        EnterCriticalSection(&s_lock);
        now = s_state;
        LeaveCriticalSection(&s_lock);
        if (there && !now.present)
        {
            PackageInfo pi;
            if (GamesMediaInfo(DISC_PATH, KIND_XEX, &pi) && pi.titleId)
            {
                now.present = 1;
                now.titleId = pi.titleId;
                now.mediaId = pi.mediaId;
                now.disc = pi.disc;
                now.discs = pi.discs;
                if (now.checked) now.insertions++;
                H64_INFO("[disc] %08X (media %08X), disc %d of %d", pi.titleId, pi.mediaId, pi.disc, pi.discs);
            }
        }
        else if (!there && now.present)
        {
            H64_INFO("[disc] taken out");
            now.present = 0;
            now.titleId = now.mediaId = 0;
        }
        now.checked = 1;
        EnterCriticalSection(&s_lock);
        s_state = now;
        LeaveCriticalSection(&s_lock);
        Sleep(1500);
    }
}

void DiscStart(void)
{
    HANDLE t;
    InitializeCriticalSection(&s_lock);
    t = CreateThread(NULL, 64 * 1024, disc_thread, NULL, CREATE_SUSPENDED, NULL);
    if (!t) return;
    XSetThreadProcessor(t, 4);
    SetThreadPriority(t, THREAD_PRIORITY_BELOW_NORMAL);
    ResumeThread(t);
    CloseHandle(t);
}

void DiscGet(DiscState *out)
{
    EnterCriticalSection(&s_lock);
    *out = s_state;
    LeaveCriticalSection(&s_lock);
}

void DiscEject(void)
{
    unsigned char msg[16];
    memset(msg, 0, sizeof(msg));
    msg[0] = 0x8B;
    msg[1] = 0x60;
    HalSendSMCMessage(msg, NULL);
    H64_INFO("[disc] tray opened");
}
