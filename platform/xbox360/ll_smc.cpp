// LAIKA Launch - the console's fans (see ll_smc.h).
#include <xtl.h>
#include <string.h>

#include "../../core/common/h64_log.h"
#include "ll_smc.h"

// xboxkrnl.lib: a 16-byte message to the SMC, its answer (NULL: none wanted).
extern "C" VOID __stdcall HalSendSMCMessage(LPVOID input, LPVOID output);

static void fan_message(unsigned char command, unsigned char value)
{
    unsigned char msg[16];
    memset(msg, 0, sizeof(msg));
    msg[0] = command;
    msg[1] = value;
    HalSendSMCMessage(msg, NULL);
}

static unsigned char fan_value(int percent)
{
    if (percent > 100) percent = 100;   // never past full speed
    if (percent < FAN_MIN) return 0x7F; // too slow: the SMC's own control
    return (unsigned char)(percent | 0x80);
}

void FanSet(int cpuPercent, int gpuPercent)
{
    fan_message(0x94, fan_value(cpuPercent));
    fan_message(0x89, fan_value(gpuPercent));
    H64_INFO("[fan] CPU %d %%, GPU %d %%", cpuPercent, gpuPercent);
}

void FanAuto(void)
{
    fan_message(0x94, 0x7F);
    fan_message(0x89, 0x7F);
    H64_INFO("[fan] automatic");
}
