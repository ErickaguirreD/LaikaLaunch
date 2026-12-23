// LAIKA Launch - DashLaunch's plugins (Ajustes > Consola > Plugins) and LAUNCH's own plugin in launch.ini (see
// ll_dlplug.h).
//
// launch.ini is read whole and written back line for line: only the [Plugins] section's "pluginN = " lines change.
// Before the first change a copy is kept beside it (launch_laika.bak, once: the user's own launch.ini.bak is left
// alone). A slot "turned off" keeps its path in data\dlplug_off.txt (DashLaunch reads no comment), its line emptied.
//
// LAUNCH's plugin with every dashboard: launch.ini points to a copy of laika_plugin.xex, laika_plugin_a.xex or _b.xex
// (DashLaunch loads it at power-on, before any dashboard; the file is in use until the console is turned off). A new
// plugin goes to the other letter and the line is pointed at it: loaded from the next power-on.
#include <xtl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../core/common/h64_log.h"
#include "ll_common.h"
#include "ll_dlplug.h"
#include "ll_icons.h"
#include "ll_lang.h"

extern "C" LONG __stdcall XexGetModuleHandle(PSZ name, PHANDLE handle);

#define INI_LINES 400
#define INI_LINE 300
#define OFF_FILE "game:\\data\\dlplug_off.txt"
#define PLUGIN_SELF "laika_plugin.xex"

static char s_iniPath[32];             // where launch.ini was found (LAUNCH's mount names: Usb0:\launch.ini)
static char (*s_lines)[INI_LINE];      // its lines, as read
static int s_lineCount;
static int s_slotLine[5];              // each "pluginN" line's index (-1: no such line)
static char s_slot[5][INI_LINE];       // each slot's path as DashLaunch names it ("Usb:\xbdm.xex"; "" free)
static char s_off[5][INI_LINE];        // a slot turned off from here: its path kept aside
static int s_iniOk;                    // read and understood: it can be changed

static void trim(char *s)
{
    char *e = s + strlen(s), *b = s;
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n')) *--e = 0;
    while (*b == ' ' || *b == '\t') b++;
    if (b != s) memmove(s, b, strlen(b) + 1);
}

static const char *file_part(const char *path)
{
    const char *a = strrchr(path, '\\'), *b = strrchr(path, ':');
    if (b > a) a = b;
    return a ? a + 1 : path;
}

static int loaded(const char *name)
{
    HANDLE h = NULL;
    char n[64];
    strncpy(n, name, sizeof(n) - 1);
    n[sizeof(n) - 1] = 0;
    return XexGetModuleHandle(n, &h) == 0 && h;
}

// DashLaunch's device names <-> LAUNCH's mounts: "Usb:" the first USB drive, "Hdd:" the hard disk.
static int to_mount(const char *dl, char *out, int size)
{
    static const char *const usb[] = { "Usb0:", "Usb1:", "Usb2:" };
    int i;
    out[0] = 0;
    if (!_strnicmp(dl, "Usb:", 4))
    {
        for (i = 0; i < 3; i++)
        {
            char probe[16];
            _snprintf(probe, sizeof(probe) - 1, "%s\\", usb[i]);
            probe[sizeof(probe) - 1] = 0;
            if (GetFileAttributesA(probe) != (DWORD)-1) { _snprintf(out, size - 1, "%s%s", usb[i], dl + 4); out[size - 1] = 0; return 1; }
        }
        return 0;
    }
    if (!_strnicmp(dl, "Hdd:", 4)) { _snprintf(out, size - 1, "Hdd1:%s", dl + 4); out[size - 1] = 0; return 1; }
    return 0;
}

static int to_dashlaunch(const char *mount, char *out, int size)
{
    out[0] = 0;
    if (!_strnicmp(mount, "Usb", 3) && mount[3] >= '0' && mount[3] <= '9' && mount[4] == ':') { _snprintf(out, size - 1, "Usb:%s", mount + 5); out[size - 1] = 0; return 1; }
    if (!_strnicmp(mount, "Hdd1:", 5)) { _snprintf(out, size - 1, "Hdd:%s", mount + 5); out[size - 1] = 0; return 1; }
    return 0;
}

// LAUNCH's own folder as DashLaunch names it ("Usb:\LAIKA_LAUNCH"), from the loader's record of default.xex.
static int own_folder(char *out, int size)
{
    struct KWStr { USHORT length, maxLength; PWSTR buffer; };
    struct Ldr { LIST_ENTRY a, b, c; PVOID ntHeaders, imageBase; DWORD sizeOfImage; KWStr fullName; };
    HANDLE me = NULL;
    char path[300];
    int n, i, cut = -1;
    out[0] = 0;
    if (XexGetModuleHandle("default.xex", &me) < 0 || !me) return 0;
    {
        const Ldr *e = (const Ldr *)me;
        n = e->fullName.buffer ? e->fullName.length / 2 : 0;
        if (n <= 4 || n >= (int)sizeof(path)) return 0;
        for (i = 0; i < n; i++) { path[i] = (char)e->fullName.buffer[i]; if (path[i] == '\\') cut = i; }
        path[cut > 0 ? cut : 0] = 0;
    }
    if (!_strnicmp(path, "\\Device\\Mass", 12) && path[12] >= '0' && path[12] <= '9' && path[13] == '\\')
        _snprintf(out, size - 1, "Usb:%s", path + 13);
    else if (!_strnicmp(path, "\\Device\\Harddisk0\\Partition1\\", 29)) _snprintf(out, size - 1, "Hdd:%s", path + 28);
    else return 0;
    out[size - 1] = 0;
    return 1;
}

static void read_off(void)
{
    FILE *f = fopen(OFF_FILE, "r");
    char line[INI_LINE + 8];
    memset(s_off, 0, sizeof(s_off));
    if (!f) return;
    while (fgets(line, sizeof(line), f))
    {
        trim(line);
        if (line[0] >= '1' && line[0] <= '5' && line[1] == ' ') strncpy(s_off[line[0] - '1'], line + 2, INI_LINE - 1);
    }
    fclose(f);
}

static void write_off(void)
{
    FILE *f;
    int i;
    CreateDirectoryA("game:\\data", NULL);
    if ((f = fopen(OFF_FILE, "w")) == NULL) return;
    for (i = 0; i < 5; i++)
        if (s_off[i][0]) fprintf(f, "%d %s\n", i + 1, s_off[i]);
    fclose(f);
}

// launch.ini read: on a USB drive first, else the hard disk (where DashLaunch looks).
static void ini_read(void)
{
    static const char *const where[] = { "Usb0:\\launch.ini", "Usb1:\\launch.ini", "Usb2:\\launch.ini", "Hdd1:\\launch.ini" };
    FILE *f = NULL;
    int i, inPlugins = 0;
    s_iniOk = 0;
    s_lineCount = 0;
    s_iniPath[0] = 0;
    for (i = 0; i < 5; i++) { s_slotLine[i] = -1; s_slot[i][0] = 0; }
    if (!s_lines) s_lines = (char (*)[INI_LINE])malloc(INI_LINES * INI_LINE);
    if (!s_lines) return;
    for (i = 0; i < 4 && !f; i++)
        if ((f = fopen(where[i], "r")) != NULL) strcpy(s_iniPath, where[i]);
    if (!f) return;
    while (s_lineCount < INI_LINES && fgets(s_lines[s_lineCount], INI_LINE, f))
    {
        char work[INI_LINE], *eq;
        char *l = s_lines[s_lineCount];
        const int len = (int)strlen(l);
        if (len && l[len - 1] != '\n' && !feof(f)) { fclose(f); return; }   // a line too long: not understood, not touched
        strcpy(work, l);
        trim(work);
        if (work[0] == '[') inPlugins = !_stricmp(work, "[Plugins]");
        else if (inPlugins && work[0] != ';' && (eq = strchr(work, '=')) != NULL)
        {
            *eq = 0;
            trim(work);
            if (!_strnicmp(work, "plugin", 6) && work[6] >= '1' && work[6] <= '5' && !work[7])
            {
                const int k = work[6] - '1';
                char value[INI_LINE];
                strcpy(value, eq + 1);
                trim(value);
                s_slotLine[k] = s_lineCount;
                strncpy(s_slot[k], value, INI_LINE - 1);
            }
        }
        s_lineCount++;
    }
    fclose(f);
    if (s_lineCount >= INI_LINES) return;
    for (i = 0; i < 5; i++)
        if (s_slotLine[i] < 0) return;   // its five lines all there: else only shown
    s_iniOk = 1;
}

// The slots written back (each pluginN line rebuilt); 1 when written.
static int ini_write(void)
{
    char tmp[40], bak[40];
    FILE *f;
    int i;
    if (!s_iniOk) return 0;
    for (i = 0; i < 5; i++)
        _snprintf(s_lines[s_slotLine[i]], INI_LINE - 1, "plugin%d = %s\n", i + 1, s_slot[i]);
    strcpy(bak, s_iniPath);
    strcpy(strrchr(bak, '\\') + 1, "launch_laika.bak");
    if (GetFileAttributesA(bak) == (DWORD)-1) CopyFileA(s_iniPath, bak, TRUE);
    strcpy(tmp, s_iniPath);
    strcat(tmp, ".new");
    if ((f = fopen(tmp, "w")) == NULL) return 0;
    for (i = 0; i < s_lineCount; i++) fputs(s_lines[i], f);
    if (fclose(f) != 0) { DeleteFileA(tmp); return 0; }
    DeleteFileA(s_iniPath);
    if (!MoveFileA(tmp, s_iniPath)) { H64_ERROR("[dlplug] launch.ini not replaced"); return 0; }
    H64_INFO("[dlplug] launch.ini written");
    return 1;
}

static int self_slot(void)
{
    int i;
    for (i = 0; i < 5; i++)
        if (s_slot[i][0] && !_strnicmp(file_part(s_slot[i]), "laika_plugin", 12)) return i;
    return -1;
}

int PluginAnyDash(void)
{
    if (!s_lines) ini_read();
    return self_slot() >= 0;
}

void PluginAnyDashSet(int on)
{
    char folder[INI_LINE], src[300], dst[300], mount[300];
    int k;
    ini_read();
    if (!s_iniOk) { Toast(s_iniPath[0] ? "launch.ini no se puede cambiar (formato desconocido)" : "No hay launch.ini (DashLaunch)"); return; }
    k = self_slot();
    if (!on)
    {
        if (k < 0) return;
        s_slot[k][0] = 0;
        if (ini_write()) Toast("Plugin quitado de launch.ini: se aplica al reiniciar");
        return;
    }
    if (k >= 0) return;
    for (k = 0; k < 5 && s_slot[k][0]; k++) {}
    if (k == 5) { Toast("No hay huecos libres en launch.ini"); return; }
    if (!own_folder(folder, sizeof(folder))) { Toast("LAUNCH no est\xC3\xA1 en un USB ni en el disco duro"); return; }
    // the copy DashLaunch loads: _a (the plugin LAUNCH loads itself stays free to be updated)
    _snprintf(src, sizeof(src) - 1, "game:\\" PLUGIN_SELF);
    _snprintf(dst, sizeof(dst) - 1, "game:\\laika_plugin_a.xex");
    if (!CopyFileA(src, dst, FALSE)) { Toast("No se pudo copiar el plugin"); return; }
    _snprintf(s_slot[k], INI_LINE - 1, "%s\\laika_plugin_a.xex", folder);
    if (ini_write()) Toast("Plugin a\xC3\xB1" "adido a launch.ini: se carga con cualquier dash desde el pr\xC3\xB3ximo encendido");
    (void)mount;
}

// A new plugin (laika_plugin.xex newer than the copy launch.ini points to): copied to the other letter, the line
// pointed at it. Called at start, before LAUNCH loads its own plugin.
void PluginIniRefresh(void)
{
    WIN32_FILE_ATTRIBUTE_DATA mine, theirs;
    char cur[300], next[300], folder[INI_LINE];
    int k;
    ini_read();
    if (!s_iniOk || (k = self_slot()) < 0) return;
    if (!to_mount(s_slot[k], cur, sizeof(cur))) return;
    if (!GetFileAttributesExA("game:\\" PLUGIN_SELF, GetFileExInfoStandard, &mine)) return;
    if (GetFileAttributesExA(cur, GetFileExInfoStandard, &theirs) && theirs.nFileSizeLow == mine.nFileSizeLow &&
        !CompareFileTime(&theirs.ftLastWriteTime, &mine.ftLastWriteTime))
        return;
    if (!own_folder(folder, sizeof(folder))) return;
    {
        const int b = !_stricmp(file_part(s_slot[k]), "laika_plugin_b.xex");
        const char *name = b ? "laika_plugin_a.xex" : "laika_plugin_b.xex";
        _snprintf(next, sizeof(next) - 1, "game:\\%s", name);
        next[sizeof(next) - 1] = 0;
        if (!CopyFileA("game:\\" PLUGIN_SELF, next, FALSE)) { H64_ERROR("[dlplug] %s not written", name); return; }
        _snprintf(s_slot[k], INI_LINE - 1, "%s\\%s", folder, name);
        if (ini_write()) H64_INFO("[dlplug] launch.ini now loads %s (from the next power-on)", name);
    }
}

// Is a copy of the plugin loaded (by LAUNCH, or by DashLaunch from launch.ini)?
int PluginLoadedAny(void)
{
    return loaded(PLUGIN_SELF) || loaded("laika_plugin_a.xex") || loaded("laika_plugin_b.xex");
}

// ---- The page: Ajustes > Consola > Plugins ----
enum { DP_LIST = 0, DP_MENU, DP_PICK, DP_CONFIRM };
enum { MN_REMOVE = 0, MN_OFF, MN_UP, MN_DOWN, MN_CANCEL, MN_COUNT };
enum { MN2_ON = 0, MN2_CANCEL, MN2_COUNT };   // a slot turned off from here
#define PICK_MAX 200
struct PickEntry { char name[64]; int folder; DWORD size; };
static int s_mode, s_sel, s_menuSel, s_pickSel, s_pickTop, s_pickCount, s_pickSlot;
static char s_pickDir[260];   // "" the drives; else "Usb0:\Plugins"
static PickEntry *s_pick;
static int s_loadedSlot[5];

void DlPlugOpen(void)
{
    int i;
    ini_read();
    read_off();
    for (i = 0; i < 5; i++) s_loadedSlot[i] = s_slot[i][0] && loaded(file_part(s_slot[i]));
    s_mode = DP_LIST;
    s_sel = 0;
}

static void pick_list(void)
{
    static const char *const drives[] = { "Usb0:", "Usb1:", "Usb2:", "Hdd1:" };
    WIN32_FIND_DATAA fd;
    HANDLE h;
    char pattern[300];
    int i;
    if (!s_pick) s_pick = (PickEntry *)malloc(PICK_MAX * sizeof(PickEntry));
    s_pickCount = s_pickSel = s_pickTop = 0;
    if (!s_pick) return;
    if (!s_pickDir[0])
    {
        for (i = 0; i < 4; i++)
        {
            _snprintf(pattern, sizeof(pattern) - 1, "%s\\", drives[i]);
            pattern[sizeof(pattern) - 1] = 0;
            if (GetFileAttributesA(pattern) == (DWORD)-1) continue;
            strcpy(s_pick[s_pickCount].name, drives[i]);
            s_pick[s_pickCount].folder = 1;
            s_pick[s_pickCount++].size = 0;
        }
        return;
    }
    strcpy(s_pick[0].name, "..");
    s_pick[0].folder = 1;
    s_pick[0].size = 0;
    s_pickCount = 1;
    _snprintf(pattern, sizeof(pattern) - 1, "%s\\*", s_pickDir);
    pattern[sizeof(pattern) - 1] = 0;
    if ((h = FindFirstFileA(pattern, &fd)) == INVALID_HANDLE_VALUE) return;
    do
    {
        const int folder = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        const int n = (int)strlen(fd.cFileName);
        if (!strcmp(fd.cFileName, ".") || !strcmp(fd.cFileName, "..")) continue;
        if (!folder && (n < 5 || _stricmp(fd.cFileName + n - 4, ".xex"))) continue;
        if (n >= (int)sizeof(s_pick[0].name)) continue;
        strcpy(s_pick[s_pickCount].name, fd.cFileName);
        s_pick[s_pickCount].folder = folder;
        s_pick[s_pickCount].size = fd.nFileSizeLow;
        s_pickCount++;
    } while (s_pickCount < PICK_MAX && FindNextFileA(h, &fd));
    FindClose(h);
    // folders first, then by name
    {
        int a, b;
        for (a = 1; a < s_pickCount; a++)
            for (b = a + 1; b < s_pickCount; b++)
            {
                const int swap = s_pick[a].folder != s_pick[b].folder ? s_pick[b].folder : _stricmp(s_pick[a].name, s_pick[b].name) > 0;
                if (swap) { PickEntry t = s_pick[a]; s_pick[a] = s_pick[b]; s_pick[b] = t; }
            }
    }
}

static void changed(const char *what)
{
    if (ini_write()) Toast(what);
    else Toast("No se pudo guardar launch.ini");
    write_off();
    DlPlugOpen();
}

static void act_menu(void)
{
    const int k = s_sel;
    if (!s_slot[k][0] && s_off[k][0])
    {
        if (s_menuSel == MN2_ON) { strcpy(s_slot[k], s_off[k]); s_off[k][0] = 0; changed("Plugin activado: se carga al reiniciar"); }
        s_mode = DP_LIST;
        return;
    }
    switch (s_menuSel)
    {
    case MN_REMOVE:
        if (!_stricmp(file_part(s_slot[k]), "xbdm.xex")) { s_mode = DP_CONFIRM; return; }
        s_slot[k][0] = 0;
        changed("Plugin quitado: se aplica al reiniciar");
        break;
    case MN_OFF:
        strcpy(s_off[k], s_slot[k]);
        s_slot[k][0] = 0;
        changed("Plugin desactivado: se aplica al reiniciar");
        break;
    case MN_UP: case MN_DOWN:
    {
        const int o = s_menuSel == MN_UP ? k - 1 : k + 1;
        char t[INI_LINE];
        if (o < 0 || o > 4) break;
        strcpy(t, s_slot[o]);
        strcpy(s_slot[o], s_slot[k]);
        strcpy(s_slot[k], t);
        changed("Orden cambiado: se aplica al reiniciar");
        s_sel = o;
        break;
    }
    }
    s_mode = DP_LIST;
}

// 1 while the page keeps the pad; 0 when B leaves it.
int DlPlugInput(WORD b)
{
    const int up = (b & XINPUT_GAMEPAD_DPAD_UP) != 0, down = (b & XINPUT_GAMEPAD_DPAD_DOWN) != 0;
    switch (s_mode)
    {
    case DP_LIST:
        if (b & XINPUT_GAMEPAD_B) return 0;
        if (up && s_sel > 0) s_sel--;
        if (down && s_sel < 4) s_sel++;
        if (!s_iniOk) return 1;
        if ((b & XINPUT_GAMEPAD_A) && (s_slot[s_sel][0] || s_off[s_sel][0])) { s_mode = DP_MENU; s_menuSel = 0; }
        else if ((b & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_Y)) && !s_slot[s_sel][0]) { s_mode = DP_PICK; s_pickSlot = s_sel; s_pickDir[0] = 0; pick_list(); }
        else if ((b & XINPUT_GAMEPAD_X) && s_slot[s_sel][0]) { s_mode = DP_MENU; s_menuSel = MN_REMOVE; act_menu(); }
        return 1;
    case DP_MENU:
    {
        const int count = !s_slot[s_sel][0] && s_off[s_sel][0] ? MN2_COUNT : MN_COUNT;
        if (b & XINPUT_GAMEPAD_B) { s_mode = DP_LIST; return 1; }
        if (up && s_menuSel > 0) s_menuSel--;
        if (down && s_menuSel + 1 < count) s_menuSel++;
        if (b & XINPUT_GAMEPAD_A)
        {
            if ((count == MN_COUNT && s_menuSel == MN_CANCEL) || (count == MN2_COUNT && s_menuSel == MN2_CANCEL)) s_mode = DP_LIST;
            else act_menu();
        }
        return 1;
    }
    case DP_CONFIRM:
        if (b & XINPUT_GAMEPAD_A) { s_slot[s_sel][0] = 0; changed("xbdm.xex quitado: se aplica al reiniciar"); s_mode = DP_LIST; }
        if (b & XINPUT_GAMEPAD_B) s_mode = DP_LIST;
        return 1;
    case DP_PICK:
        if (up && s_pickSel > 0) s_pickSel--;
        if (down && s_pickSel + 1 < s_pickCount) s_pickSel++;
        if (b & XINPUT_GAMEPAD_LEFT_SHOULDER) { s_pickDir[0] = 0; pick_list(); return 1; }
        if (b & XINPUT_GAMEPAD_B)
        {
            char *cut = strrchr(s_pickDir, '\\');
            if (!s_pickDir[0]) { s_mode = DP_LIST; return 1; }
            if (cut) *cut = 0;
            else s_pickDir[0] = 0;
            pick_list();
            return 1;
        }
        if ((b & XINPUT_GAMEPAD_A) && s_pickSel < s_pickCount)
        {
            const PickEntry *e = &s_pick[s_pickSel];
            if (!s_pickDir[0]) { strcpy(s_pickDir, e->name); pick_list(); return 1; }
            if (!strcmp(e->name, ".."))
            {
                char *cut = strrchr(s_pickDir, '\\');
                if (cut) *cut = 0;
                else s_pickDir[0] = 0;
                pick_list();
                return 1;
            }
            if (e->folder)
            {
                if (strlen(s_pickDir) + strlen(e->name) + 2 < sizeof(s_pickDir)) { strcat(s_pickDir, "\\"); strcat(s_pickDir, e->name); pick_list(); }
                return 1;
            }
            {
                char mount[300], dl[INI_LINE];
                _snprintf(mount, sizeof(mount) - 1, "%s\\%s", s_pickDir, e->name);
                mount[sizeof(mount) - 1] = 0;
                if (!to_dashlaunch(mount, dl, sizeof(dl))) { Toast("DashLaunch solo carga plugins del USB o del disco duro"); return 1; }
                strcpy(s_slot[s_pickSlot], dl);
                s_off[s_pickSlot][0] = 0;
                changed("Plugin a\xC3\xB1" "adido: se carga al reiniciar");
                s_mode = DP_LIST;
            }
        }
        return 1;
    }
    return 1;
}

const char *DlPlugFooter(void)
{
    switch (s_mode)
    {
    case DP_MENU: return "A:Elegir|B:Volver";
    case DP_CONFIRM: return "A:Quitar|B:Cancelar";
    case DP_PICK: return "A:Abrir / agregar|LB:Unidades|B:Atr\xC3\xA1s";
    }
    if (!s_iniOk) return "B:Volver";
    return s_slot[s_sel][0] ? "A:Opciones|X:Quitar|B:Volver" : "A:Agregar|B:Volver";
}

static void row_sel(float x, float y, float w, float h) { UiRoundRect(x, y, w, h, 10, COL_PANEL2, COL_PANEL2); UiRect(x, y + 8, 3, h - 16, AccentColor(255)); }

void DlPlugDraw(float px, float pw, int focus)
{
    char t[300], fit[300];
    int i;
    UiText(UI_BOLD, 24, px, 156, COL_TEXT, "Plugins de DashLaunch", UI_LEFT);
    _snprintf(t, sizeof(t) - 1, "%s", s_iniPath[0] ? s_iniPath : L("No hay launch.ini"));
    t[sizeof(t) - 1] = 0;
    UiText(UI_REGULAR, 14, px + pw, 160, COL_DIM, t, UI_RIGHT);
    if (s_mode == DP_PICK)
    {
        const int rows = 8;
        UiText(UI_BOLD, 17, px, 200, COL_TEXT, s_pickDir[0] ? s_pickDir : L("Elige una unidad"), UI_LEFT);
        UiText(UI_REGULAR, 13, px + pw, 200, COL_DIM, "Solo archivos .xex", UI_RIGHT);
        if (s_pickSel < s_pickTop) s_pickTop = s_pickSel;
        if (s_pickSel >= s_pickTop + rows) s_pickTop = s_pickSel - rows + 1;
        for (i = 0; i < rows && s_pickTop + i < s_pickCount; i++)
        {
            const PickEntry *e = &s_pick[s_pickTop + i];
            const float y = 226 + i * 44;
            const int sel = s_pickTop + i == s_pickSel;
            if (sel) row_sel(px - 10, y, pw + 20, 40);
            LLIcon(e->folder ? UI_ICON_SAVE : UI_ICON_PLAY, px + 14, y + 20, e->folder ? COL_DIM : AccentColor(255));
            UiTextFit(sel ? UI_BOLD : UI_REGULAR, 16, pw - 160, e->name, fit, sizeof(fit));
            UiText(sel ? UI_BOLD : UI_REGULAR, 16, px + 38, y + 20, COL_TEXT, fit, UI_LEFT);
            if (!e->folder) { _snprintf(t, sizeof(t) - 1, "%lu KB", (unsigned long)((e->size + 1023) / 1024)); t[sizeof(t) - 1] = 0; UiText(UI_REGULAR, 13, px + pw, y + 20, COL_DIM, t, UI_RIGHT); }
        }
        if (!s_pickCount) UiText(UI_REGULAR, 15, px, 240, COL_DIM, "No hay unidades", UI_LEFT);
        _snprintf(t, sizeof(t) - 1, L("Ir\xC3\xA1 al hueco %d  " UI_CH_MIDDOT "  se carga al reiniciar"), s_pickSlot + 1);
        t[sizeof(t) - 1] = 0;
        UiText(UI_REGULAR, 13, px, 590, COL_DIM, t, UI_LEFT);
        return;
    }
    for (i = 0; i < 5; i++)
    {
        const float y = 196 + i * 62, cy = y + 28;
        const int sel = focus && s_sel == i;
        if (sel) row_sel(px - 10, y, pw + 20, 56);
        _snprintf(t, sizeof(t) - 1, "%d", i + 1);
        UiText(UI_BOLD, 16, px + 8, cy, COL_DIM, t, UI_CENTER);
        if (s_slot[i][0])
        {
            const int self = !_strnicmp(file_part(s_slot[i]), "laika_plugin", 12);
            UiTextFit(UI_BOLD, 17, pw - 200, file_part(s_slot[i]), fit, sizeof(fit));
            UiText(UI_BOLD, 17, px + 32, cy - 10, COL_TEXT, fit, UI_LEFT);
            UiTextFit(UI_REGULAR, 13, pw - 200, s_slot[i], fit, sizeof(fit));
            UiText(UI_REGULAR, 13, px + 32, cy + 12, COL_DIM, fit, UI_LEFT);
            UiCircle(px + pw - 110, cy, 5, s_loadedSlot[i] ? COL_GREEN : COL_DIM);
            UiText(UI_REGULAR, 14, px + pw - 98, cy, s_loadedSlot[i] ? COL_GREEN : COL_DIM,
                   s_loadedSlot[i] ? (self ? "LAUNCH" : "Cargado") : "Al reiniciar", UI_LEFT);
        }
        else if (s_off[i][0])
        {
            UiTextFit(UI_REGULAR, 17, pw - 200, file_part(s_off[i]), fit, sizeof(fit));
            UiText(UI_REGULAR, 17, px + 32, cy - 10, COL_DIM, fit, UI_LEFT);
            UiText(UI_REGULAR, 13, px + 32, cy + 12, COL_DIM, "Desactivado (A para activarlo)", UI_LEFT);
        }
        else
        {
            UiText(UI_REGULAR, 17, px + 32, cy, COL_DIM, "Hueco libre", UI_LEFT);
            if (sel && s_iniOk) UiText(UI_BOLD, 14, px + pw, cy, AccentColor(255), "A  Agregar", UI_RIGHT);
        }
    }
    if (!s_iniPath[0]) UiText(UI_REGULAR, 14, px, 520, COL_DIM, "Sin DashLaunch (launch.ini) no se pueden cargar plugins.", UI_LEFT);
    else if (!s_iniOk) UiText(UI_REGULAR, 14, px, 520, COL_DIM, "launch.ini tiene un formato desconocido: solo se muestra.", UI_LEFT);
    UiText(UI_REGULAR, 13, px, 560, COL_DIM, "Los cambios se aplican al reiniciar la consola  " UI_CH_MIDDOT "  copia en launch_laika.bak", UI_LEFT);
    if (!focus) UiText(UI_BOLD, 14, px, 600, COL_DIM, "A para elegir", UI_LEFT);
    if (s_mode == DP_MENU || s_mode == DP_CONFIRM)
    {
        // the slot's options (or xbdm's confirmation) over the list
        static const char *const opts[MN_COUNT] = { "Quitar de launch.ini", "Desactivar (no cargar, sin borrarlo)", "Subir un hueco", "Bajar un hueco", "Cancelar" };
        static const char *const opts2[MN2_COUNT] = { "Activar", "Cancelar" };
        const int two = !s_slot[s_sel][0] && s_off[s_sel][0], count = two ? MN2_COUNT : MN_COUNT;
        const float bw = pw - 80, bx = px + 40, by = 210, bh = s_mode == DP_CONFIRM ? 190 : 110 + count * 44;
        UiRoundRect(bx, by, bw, bh, 16, D3DCOLOR_ARGB(250, 26, 30, 50), D3DCOLOR_ARGB(250, 20, 23, 40));
        UiRoundRing(bx, by, bw, bh, 16, 1.5f, AccentColor(200));
        UiTextFit(UI_BOLD, 20, bw - 40, file_part(two ? s_off[s_sel] : s_slot[s_sel]), fit, sizeof(fit));
        UiText(UI_BOLD, 20, bx + 24, by + 34, COL_TEXT, fit, UI_LEFT);
        if (s_mode == DP_CONFIRM)
        {
            UiText(UI_REGULAR, 15, bx + 24, by + 74, COL_TEXT, "\xC2\xBFQuitar xbdm.xex?", UI_LEFT);
            UiText(UI_REGULAR, 14, bx + 24, by + 102, COL_DIM, "Sin \xC3\xA9l no funciona la conexi\xC3\xB3n de depuraci\xC3\xB3n (XBDM)", UI_LEFT);
            UiText(UI_REGULAR, 14, bx + 24, by + 126, COL_DIM, "ni las herramientas del PC que la usan.", UI_LEFT);
            UiText(UI_BOLD, 15, bx + 24, by + 162, AccentColor(255), "A  Quitar     B  Cancelar", UI_LEFT);
            return;
        }
        _snprintf(t, sizeof(t) - 1, L("Hueco %d"), s_sel + 1);
        t[sizeof(t) - 1] = 0;
        UiText(UI_REGULAR, 13, bx + 24, by + 60, COL_DIM, t, UI_LEFT);
        for (i = 0; i < count; i++)
        {
            const float y = by + 84 + i * 44;
            if (i == s_menuSel) UiRoundRect(bx + 14, y, bw - 28, 38, 9, AccentColor(255), AccentColor(220));
            UiText(i == s_menuSel ? UI_BOLD : UI_REGULAR, 16, bx + 30, y + 19, COL_TEXT, two ? opts2[i] : opts[i], UI_LEFT);
        }
    }
}

// ---- LAUNCH's plugin: its state (Ajustes > Consola > Plugin de LAUNCH) ----
void PluginStateText(char *out, int size)
{
    if (PluginLoadedAny()) _snprintf(out, size - 1, "%s", PluginAnyDash() ? L("Activo (con cualquier dash)") : L("Activo"));
    else if (GetFileAttributesA("game:\\" PLUGIN_SELF ".off") != (DWORD)-1) _snprintf(out, size - 1, "%s", L("Apartado tras un fallo (A: reintentar)"));
    else if (GetFileAttributesA("game:\\" PLUGIN_SELF ".avail") != (DWORD)-1) _snprintf(out, size - 1, "%s", L("Descargado, sin activar (A: activar)"));
    else if (!loaded("launch.xex")) _snprintf(out, size - 1, "%s", L("Necesita DashLaunch"));
    else if (GetFileAttributesA("game:\\" PLUGIN_SELF) == (DWORD)-1) _snprintf(out, size - 1, "%s", L("No instalado"));
    else _snprintf(out, size - 1, "%s", L("Se carga al reiniciar"));
    out[size - 1] = 0;
}

// A on the state: a plugin set aside is put back (loaded from the next start).
void PluginRetry(void)
{
    if (GetFileAttributesA("game:\\" PLUGIN_SELF ".avail") != (DWORD)-1 && !PluginLoadedAny()) { PluginActivate(); return; }
    if (GetFileAttributesA("game:\\" PLUGIN_SELF ".off") == (DWORD)-1) return;
    DeleteFileA("game:\\data\\plugin_try.txt");
    if (GetFileAttributesA("game:\\" PLUGIN_SELF) == (DWORD)-1) MoveFileA("game:\\" PLUGIN_SELF ".off", "game:\\" PLUGIN_SELF);
    else DeleteFileA("game:\\" PLUGIN_SELF ".off");
    Toast("El plugin se cargar\xC3\xA1 al reiniciar la consola");
}
