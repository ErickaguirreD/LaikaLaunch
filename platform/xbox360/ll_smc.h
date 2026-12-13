// LAIKA Launch - the console's fans through the SMC (System Management
// Controller), as Freestyle Dash and Aurora set them: a fan's command byte
// (0x94 the CPU's, 0x89 the GPU's) and its speed in percent with bit 7 set
// (a manual speed), or 0x7F (the SMC's own control again). The same
// messages as LaunchCode's smc.cpp (MIT, Lander Brandt) and free60.org/SMC.
#ifndef LL_SMC_H
#define LL_SMC_H

// Below this the fans are not set (the SMC keeps its own control): too slow to trust.
#define FAN_MIN 45

// Both fans at these speeds (FAN_MIN..100 percent).
void FanSet(int cpuPercent, int gpuPercent);
// The SMC's own control of both fans again (what the console does without a dashboard setting them).
void FanAuto(void);
// Leaving LAUNCH: the SMC's own control again, only when LAUNCH set the fans (else nothing is sent).
void FanRelease(void);
// The console's model as the fans see it (one fan or two), in the log.
void FanLogModel(void);

#endif
