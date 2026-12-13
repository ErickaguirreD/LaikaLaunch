// LAIKA Launch - the console's fans (see ll_smc.h).
#include <xtl.h>
#include <string.h>

#include "../../core/common/h64_log.h"
#include "ll_smc.h"

// xboxkrnl.lib: a 16-byte message to the SMC, its answer (NULL: none wanted).
extern "C" VOID __stdcall HalSendSMCMessage(LPVOID input, LPVOID output);

static int s_touched;   // LAUNCH set the fans since it started (else it leaves them alone)

static void fan_message(unsigned char command, unsigned char value)
{
    unsigned char msg[16];
    memset(msg, 0, sizeof(msg));
    msg[0] = command;
    msg[1] = value;
    HalSendSMCMessage(msg, NULL);
}

// A Slim (Trinity, Corona, Winchester) has one fan. The board is the high digit of the SMC version's second byte (5
// and up: a Slim; a Jasper answered 12 41 02 03, a Corona 12 62 02 05). Both commands are sent to it too: a Corona
// sent only the CPU's (0x94) did not speed up: its one fan follows the GPU's (0x89).
static int is_slim(void)
{
    static int known = -1;
    if (known < 0)
    {
        unsigned char in[16], out[16];
        memset(in, 0, sizeof(in));
        memset(out, 0, sizeof(out));
        in[0] = 0x12;
        HalSendSMCMessage(in, out);
        known = (out[1] >> 4) >= 5;
        H64_INFO("[fan] %s (SMC %02X %d.%d)", known ? "Slim: one fan" : "Fat: two fans", out[1], out[2], out[3]);
    }
    return known;
}

static unsigned char fan_value(int percent)
{
    if (percent > 100) percent = 100;   // never past full speed
    if (percent < FAN_MIN) return 0x7F; // too slow: the SMC's own control
    return (unsigned char)(percent | 0x80);
}

void FanSet(int cpuPercent, int gpuPercent)
{
    const int slim = is_slim();
    if (slim && gpuPercent > cpuPercent) cpuPercent = gpuPercent;   // (its one fan: the faster of the two, on both)
    if (slim) gpuPercent = cpuPercent;
    fan_message(0x94, fan_value(cpuPercent));
    fan_message(0x89, fan_value(gpuPercent));
    s_touched = 1;
    H64_INFO("[fan] CPU %d %%, GPU %d %%", cpuPercent, gpuPercent);
}

void FanAuto(void)
{
    fan_message(0x94, 0x7F);
    fan_message(0x89, 0x7F);
    H64_INFO("[fan] automatic");
}

void FanLogModel(void) { is_slim(); }

void FanRelease(void)
{
    if (!s_touched) return;   // never set here: as the console had them
    FanAuto();
    s_touched = 0;
    Sleep(60);                // (the SMC takes it before the next title starts)
}
