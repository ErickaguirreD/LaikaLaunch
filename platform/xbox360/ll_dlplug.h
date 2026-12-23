// LAIKA Launch - DashLaunch's plugins (launch.ini's [Plugins]) and LAUNCH's own plugin in it (ll_dlplug.cpp).
#pragma once
#include <xtl.h>

// LAUNCH's plugin in launch.ini (loaded at power-on with any dashboard): is it, put it in or take it out.
int PluginAnyDash(void);
void PluginAnyDashSet(int on);
// At start: a newer laika_plugin.xex copied for launch.ini's line (the other of _a / _b), the line pointed at it.
void PluginIniRefresh(void);
// A copy of the plugin loaded (laika_plugin.xex, _a or _b).
int PluginLoadedAny(void);
// Its state in words; A on it puts back a plugin set aside after a failure.
void PluginStateText(char *out, int size);
void PluginRetry(void);
// The downloaded plugin (laika_plugin.xex.avail, from the updater) put in place and loaded now (main.cpp).
void PluginActivate(void);

// The page Ajustes > Consola > Plugins: opened (launch.ini read), drawn in the right pane, its pad (1 while it keeps
// it, 0 when B leaves), its footer.
void DlPlugOpen(void);
void DlPlugDraw(float px, float pw, int focus);
int DlPlugInput(WORD b);
const char *DlPlugFooter(void);
