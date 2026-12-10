// LAIKA Launch - the LAIKA Online page, the file manager and the settings.
#include <xtl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "ll_common.h"
#include "ll_avatars.h"
#include "ll_files.h"
#include "ll_ftp.h"
#include "ll_fx.h"
#include "ll_icons.h"
#include "ll_online.h"
#include "ll_ss.h"
#include "xb_audio.h"

// ---- LAIKA Online ----
static OnlineState s_on;   // (large: not on the stack)
static int s_onSel;

static void format_clock(int seconds, char *out, int size)
{
    _snprintf(out, size - 1, "%02d:%02d", seconds / 60 % 100, seconds % 60);
    out[size - 1] = 0;
}

void OnlineScreenInput(WORD b)
{
    OnlineGet(&s_on);
    if (b & XINPUT_GAMEPAD_DPAD_DOWN) { if (s_onSel + 1 < s_on.users) s_onSel++; }
    if (b & XINPUT_GAMEPAD_DPAD_UP) { if (s_onSel > 0) s_onSel--; }
    if (b & XINPUT_GAMEPAD_Y) { OnlineRefresh(); Toast("Actualizando" UI_CH_ELLIPSIS); }
    if (b & XINPUT_GAMEPAD_A)
        if (!LaunchLaika64()) Toast("LAIKA 64 no est\xC3\xA1 en la biblioteca");
}

void OnlineScreenDraw(void)
{
    char text[160];
    int i, first;
    float y;
    OnlineGet(&s_on);
    UiText(UI_BOLD, 26, 48, 104, COL_TEXT, "LAIKA Online", UI_LEFT);
    if (s_on.ok)
    {
        _snprintf(text, sizeof(text) - 1, "%d en l\xC3\xAD" "nea  " UI_CH_MIDDOT "  %d salas  " UI_CH_MIDDOT "  %d partidas", s_on.online, s_on.roomCount, s_on.gameCount);
        text[sizeof(text) - 1] = 0;
        UiCircle(262, 104, 5, COL_GREEN);
        UiText(UI_REGULAR, 15, 276, 104, COL_DIM, text, UI_LEFT);
        _snprintf(text, sizeof(text) - 1, "actualizado hace %d s", (int)((GetTickCount() - s_on.at) / 1000));
        text[sizeof(text) - 1] = 0;
        UiText(UI_REGULAR, 13, UI_WIDTH - 48, 104, COL_DIM, text, UI_RIGHT);
    }
    else UiText(UI_REGULAR, 15, 262, 104, COL_DIM, "Conectando con LAIKA" UI_CH_ELLIPSIS, UI_LEFT);

    // the players
    UiPanel(48, 128, 592, 484, 12);
    UiText(UI_BOLD, 12, 66, 150, COL_DIM, "JUGADORES EN L\xC3\x8D" "NEA", UI_LEFT);
    if (s_onSel >= s_on.users) s_onSel = s_on.users ? s_on.users - 1 : 0;
    first = s_onSel > 7 ? s_onSel - 7 : 0;
    for (i = first, y = 166; i < s_on.users && i < first + 8; i++, y += 54)
    {
        const OnlineUser &u = s_on.user[i];
        float nw;
        if (i == s_onSel) DrawSelectRow(58, y, 572, 48);
        LLAvatar(88, y + 24, 18, u.avatar, u.name);
        UiCircle(101, y + 37, 5, COL_GREEN);
        // a premium avatar's player: the name pink, "Avatar premium" after the country (as LAIKA 64's)
        nw = UiText(UI_BOLD, 15, 120, y + 16, LLAvatarPremium(u.avatar) ? D3DCOLOR_ARGB(255, 255, 120, 205) : COL_TEXT, u.name, UI_LEFT);
        nw += UiText(UI_BOLD, 11, 130 + nw, y + 16, COL_DIM, u.country, UI_LEFT);
        if (LLAvatarPremium(u.avatar)) LLPremiumTag(142 + nw, y + 16, 10);
        UiText(UI_REGULAR, 13, 120, y + 35, u.status[0] ? COL_PLAYING : COL_DIM, u.status[0] ? u.status : u.inRoom ? "En una sala" : "En el lobby", UI_LEFT);
        if (u.playingS)
        {
            format_clock(u.playingS, text, sizeof(text));
            UiText(UI_BOLD, 14, 612, y + 24, COL_TEXT, text, UI_RIGHT);
        }
    }
    if (!s_on.users) UiText(UI_REGULAR, 15, 344, 370, COL_DIM, s_on.ok ? "Nadie conectado ahora" : "Sin datos todav\xC3\xAD" "a", UI_CENTER);

    // rooms
    UiPanel(660, 128, 572, 232, 12);
    UiText(UI_BOLD, 12, 678, 150, COL_DIM, "SALAS ABIERTAS", UI_LEFT);
    for (i = 0, y = 166; i < s_on.rooms && i < 3; i++, y += 62)
    {
        const OnlineRoom &r = s_on.room[i];
        UiRoundRect(672, y, 548, 54, 10, COL_PANEL2, COL_PANEL2);
        UiText(UI_BOLD, 15, 688, y + 17, COL_TEXT, r.name[0] ? r.name : r.host, UI_LEFT);
        UiText(UI_REGULAR, 13, 688, y + 38, COL_DIM, r.game, UI_LEFT);
        UiText(UI_BOLD, 12, 1204, y + 17, r.locked ? D3DCOLOR_ARGB(255, 251, 192, 45) : D3DCOLOR_ARGB(255, 100, 210, 140), r.locked ? "Con clave" : "Abierta", UI_RIGHT);
        _snprintf(text, sizeof(text) - 1, "%d/%d", r.players, r.size);
        text[sizeof(text) - 1] = 0;
        UiText(UI_BOLD, 13, 1204, y + 38, COL_TEXT, text, UI_RIGHT);
    }
    if (!s_on.rooms) UiText(UI_REGULAR, 14, 946, 250, COL_DIM, "No hay salas abiertas", UI_CENTER);

    // games
    UiPanel(660, 372, 572, 240, 12);
    UiText(UI_BOLD, 12, 678, 394, COL_DIM, "PARTIDAS EN CURSO", UI_LEFT);
    for (i = 0, y = 410; i < s_on.games && i < 2; i++, y += 62)
    {
        const OnlineGame &g = s_on.game[i];
        char who[120];
        UiRoundRect(672, y, 548, 54, 10, COL_PANEL2, COL_PANEL2);
        UiText(UI_BOLD, 15, 688, y + 17, COL_TEXT, g.game, UI_LEFT);
        UiTextFit(UI_REGULAR, 13, 400, g.players, who, sizeof(who));
        UiText(UI_REGULAR, 13, 688, y + 38, COL_DIM, who, UI_LEFT);
        UiCircle(1135, y + 27, 5, COL_GREEN);
        format_clock(g.seconds + (int)((GetTickCount() - s_on.at) / 1000), text, sizeof(text));
        UiText(UI_BOLD, 15, 1204, y + 27, COL_TEXT, text, UI_RIGHT);
    }
    if (!s_on.games) UiText(UI_REGULAR, 14, 946, 470, COL_DIM, "Nadie est\xC3\xA1 jugando en l\xC3\xAD" "nea", UI_CENTER);
    UiRoundRect(672, 548, 548, 52, 10, D3DCOLOR_ARGB(200, 40, 60, 110), D3DCOLOR_ARGB(200, 40, 60, 110));
    UiRoundRing(672, 548, 548, 52, 10, 2, AccentColor(255));
    UiCircle(698, 574, 10, COL_GREEN);
    UiText(UI_BOLD, 12, 698, 574, D3DCOLOR_ARGB(255, 255, 255, 255), "A", UI_CENTER);
    UiText(UI_BOLD, 15, 720, 574, COL_TEXT, "Abrir LAIKA 64 y unirme", UI_LEFT);
    DrawFooter("A:Abrir LAIKA 64|Y:Actualizar|B:Atr\xC3\xA1s", "Se actualiza cada 30 s");
}

// ---- Files ----
static Pane s_pane[2];
static int s_active, s_filesOpen;
enum { POP_NONE = 0, POP_ACTIONS, POP_DELETE };
static int s_pop, s_popSel;
static const char *const s_actions[] = { "Copiar al otro panel", "Mover al otro panel", "Borrar", "Nueva carpeta", "Renombrar" };
#define ACTION_COUNT 5
// The keyboard (new folder / rename): pending while it is open.
static XOVERLAPPED s_kbOv;
static WCHAR s_kbText[128];
static int s_kbWhat;   // 0 none, 3 new folder, 4 rename
static int s_jobWas;

void FilesScreenOpen(void)
{
    if (!s_filesOpen)
    {
        PaneOpen(&s_pane[0], "Hdd1:\\");
        PaneOpen(&s_pane[1], "Usb0:\\");
        if (s_pane[1].items.size() <= 1) PaneOpen(&s_pane[1], "");
        s_filesOpen = 1;
    }
    else { PaneReload(&s_pane[0]); PaneReload(&s_pane[1]); }
}

static int marked_count(const Pane *p)
{
    int i, n = 0;
    for (i = 0; i < (int)p->items.size(); i++) n += p->items[i].marked;
    return n;
}

static void keyboard_open(int what)
{
    Pane *p = &s_pane[s_active];
    WCHAR def[128] = L"";
    if (!p->dir[0]) { Toast("Elige primero una carpeta"); return; }
    if (what == 4)
    {
        if (p->items.empty() || p->items[p->sel].name == "..") return;
        MultiByteToWideChar(CP_ACP, 0, p->items[p->sel].name.c_str(), -1, def, 128);
    }
    memset(&s_kbOv, 0, sizeof(s_kbOv));
    s_kbText[0] = 0;
    if (XShowKeyboardUI(0, VKBD_DEFAULT, def, what == 3 ? L"Nueva carpeta" : L"Renombrar", L"Nombre:", s_kbText, 128, &s_kbOv) == ERROR_IO_PENDING)
        s_kbWhat = what;
}

static void keyboard_poll(void)
{
    char name[128], path[300], from[300];
    Pane *p = &s_pane[s_active];
    if (!s_kbWhat || !XHasOverlappedIoCompleted(&s_kbOv)) return;
    if (XGetOverlappedExtendedError(&s_kbOv) == ERROR_SUCCESS && s_kbText[0])
    {
        WideCharToMultiByte(CP_ACP, 0, s_kbText, -1, name, sizeof(name), NULL, NULL);
        _snprintf(path, sizeof(path) - 1, "%s%s%s", p->dir, p->dir[strlen(p->dir) - 1] == '\\' ? "" : "\\", name);
        path[sizeof(path) - 1] = 0;
        if (s_kbWhat == 3) Toast(CreateDirectoryA(path, NULL) ? "Carpeta creada" : "No se pudo crear la carpeta");
        else
        {
            PanePath(p, p->sel, from, sizeof(from));
            Toast(MoveFileA(from, path) ? "Renombrado" : "No se pudo renombrar");
        }
        PaneReload(&s_pane[0]);
        PaneReload(&s_pane[1]);
    }
    s_kbWhat = 0;
}

int FilesScreenInput(WORD b)
{
    Pane *p = &s_pane[s_active], *o = &s_pane[!s_active];
    JobStatus js;
    keyboard_poll();
    JobGet(&js);
    if (s_jobWas && !js.busy)
    {
        PaneReload(&s_pane[0]);
        PaneReload(&s_pane[1]);
        Toast(js.failed ? "Terminado, con errores" : "Terminado");
    }
    s_jobWas = js.busy;
    if (s_kbWhat) return 0;
    if (s_pop == POP_ACTIONS)
    {
        if (b & XINPUT_GAMEPAD_DPAD_DOWN) s_popSel = (s_popSel + 1) % ACTION_COUNT;
        if (b & XINPUT_GAMEPAD_DPAD_UP) s_popSel = (s_popSel + ACTION_COUNT - 1) % ACTION_COUNT;
        if (b & XINPUT_GAMEPAD_B) s_pop = POP_NONE;
        else if (b & XINPUT_GAMEPAD_A)
        {
            s_pop = POP_NONE;
            if (s_popSel <= 1)
            {
                if (js.busy) Toast("Espera a que termine la copia en curso");
                else if (!o->dir[0]) Toast("Abre una carpeta en el otro panel");
                else if (!JobStart(s_popSel == 0 ? JOB_COPY : JOB_MOVE, p, o->dir)) Toast("Nada que copiar aqu\xC3\xAD");
            }
            else if (s_popSel == 2) { if (p->dir[0]) { s_pop = POP_DELETE; s_popSel = 0; } }
            else keyboard_open(s_popSel);
        }
        return 0;
    }
    if (s_pop == POP_DELETE)
    {
        if (b & XINPUT_GAMEPAD_A)
        {
            if (!JobStart(JOB_DELETE, p, NULL)) Toast("Nada que borrar");
            s_pop = POP_NONE;
        }
        else if (b & XINPUT_GAMEPAD_B) s_pop = POP_NONE;
        return 0;
    }
    if (b & (XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_RIGHT_SHOULDER | XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_DPAD_RIGHT)) s_active = !s_active;
    if (b & XINPUT_GAMEPAD_DPAD_DOWN) { if (p->sel + 1 < (int)p->items.size()) p->sel++; }
    if (b & XINPUT_GAMEPAD_DPAD_UP) { if (p->sel > 0) p->sel--; }
    if (b & XINPUT_GAMEPAD_A)
    {
        if (!PaneEnter(p) && !p->items.empty() && !p->items[p->sel].dir)
        {
            char path[300];
            PanePath(p, p->sel, path, sizeof(path));
            if (strlen(path) > 4 && !_stricmp(path + strlen(path) - 4, ".xex"))
            {
                xb_audio_ui_sound(XB_SFX_LAUNCH);
                UiImageFlush(LLDevice());
                XLaunchNewImage(path, 0);
                Toast("No se pudo iniciar");
            }
        }
    }
    if ((b & XINPUT_GAMEPAD_Y) && !p->items.empty() && p->items[p->sel].name != ".." && p->dir[0])
    {
        p->items[p->sel].marked = !p->items[p->sel].marked;
        if (p->sel + 1 < (int)p->items.size()) p->sel++;
    }
    if (b & XINPUT_GAMEPAD_X) { s_pop = POP_ACTIONS; s_popSel = 0; }
    if (b & XINPUT_GAMEPAD_B)
    {
        if (!p->dir[0]) return 1;
        PaneUp(p);
    }
    return 0;
}

void FilesScreenDraw(void)
{
    int k, i;
    char text[160];
    JobStatus js;
    JobGet(&js);
    UiText(UI_BOLD, 26, 48, 104, COL_TEXT, "Archivos", UI_LEFT);
    if (FtpAddress()[0])
    {
        _snprintf(text, sizeof(text) - 1, "FTP activo  ftp://%s  " UI_CH_MIDDOT "  xbox / xbox", FtpAddress());
        text[sizeof(text) - 1] = 0;
    }
    else strcpy(text, "FTP sin red");
    {
        float w = UiTextWidth(UI_BOLD, 13, text) + 44;
        UiPanel(UI_WIDTH - 48 - w, 86, w, 30, 15);
        UiCircle(UI_WIDTH - 48 - w + 16, 101, 5, FtpAddress()[0] ? COL_GREEN : D3DCOLOR_ARGB(255, 200, 90, 80));
        UiText(UI_BOLD, 13, UI_WIDTH - 48 - w + 30, 101, COL_TEXT, text, UI_LEFT);
    }
    for (k = 0; k < 2; k++)
    {
        Pane *p = &s_pane[k];
        float x0 = 48.0f + k * 600, y, target;
        int first, rows = 9;
        UiPanel(x0, 132, 584, 480, 12);
        if (k == s_active) UiRoundRing(x0, 132, 584, 480, UiPanelRadius(12), 2, AccentColor(255));
        UiTextFit(UI_BOLD, 15, 400, p->dir[0] ? p->dir : "Unidades", text, sizeof(text));
        UiText(UI_BOLD, 15, x0 + 16, 154, k == s_active ? COL_TEXT : COL_DIM, text, UI_LEFT);
        if (p->dir[0])
        {
            char fr[32];
            FormatSize(p->freeBytes, fr, sizeof(fr));
            _snprintf(text, sizeof(text) - 1, "%s libres", fr);
            text[sizeof(text) - 1] = 0;
            UiText(UI_REGULAR, 12, x0 + 568, 154, COL_DIM, text, UI_RIGHT);
        }
        UiRect(x0 + 12, 172, 560, 1, COL_LINE);
        target = (float)(p->sel > rows - 2 ? p->sel - (rows - 2) : 0);
        p->scroll += (target - p->scroll) * 0.3f;
        first = (int)p->scroll;
        for (i = first, y = 184; i < (int)p->items.size() && i < first + rows + 1; i++, y += 44)
        {
            const FileEntry &e = p->items[i];
            float yy = y - (p->scroll - first) * 44;
            if (yy > 590) break;
            if (i == p->sel && k == s_active) DrawSelectRow(x0 + 8, yy, 568, 38);
            if (e.marked) UiRoundRect(x0 + 14, yy + 11, 16, 16, 3, D3DCOLOR_ARGB(255, 251, 192, 45), D3DCOLOR_ARGB(255, 251, 192, 45));
            if (e.dir)
            {
                UiRoundRect(x0 + 40, yy + 12, 22, 15, 3, AccentColor(255), AccentColor(255));
                UiRoundRect(x0 + 40, yy + 9, 9, 6, 2, AccentColor(255), AccentColor(255));
            }
            else UiRoundRing(x0 + 43, yy + 9, 16, 20, 3, 2, COL_DIM);
            UiTextFit(i == p->sel && k == s_active ? UI_BOLD : UI_REGULAR, 15, 400, e.name.c_str(), text, sizeof(text));
            UiText(i == p->sel && k == s_active ? UI_BOLD : UI_REGULAR, 15, x0 + 74, yy + 19, COL_TEXT, text, UI_LEFT);
            if (!e.dir)
            {
                FormatSize(e.size, text, sizeof(text));
                UiText(UI_REGULAR, 13, x0 + 564, yy + 19, COL_DIM, text, UI_RIGHT);
            }
        }
    }
    text[0] = 0;
    if (js.busy)
    {
        float f = js.total ? (float)((double)js.done / js.total) : 0.0f;
        UiRoundRect(48, 620, UI_WIDTH - 96, 8, 4, D3DCOLOR_ARGB(255, 45, 50, 66), D3DCOLOR_ARGB(255, 45, 50, 66));
        UiRoundRect(48, 620, (UI_WIDTH - 96) * f, 8, 4, AccentColor(255), AccentColor(255));
        _snprintf(text, sizeof(text) - 1, "%s %s  " UI_CH_MIDDOT "  %d %%", js.op == JOB_DELETE ? "Borrando" : js.op == JOB_MOVE ? "Moviendo" : "Copiando",
                  js.current, (int)(f * 100));
        text[sizeof(text) - 1] = 0;
    }
    else if (marked_count(&s_pane[s_active]))
    {
        _snprintf(text, sizeof(text) - 1, "%d marcados", marked_count(&s_pane[s_active]));
        text[sizeof(text) - 1] = 0;
    }
    DrawFooter("A:Abrir|X:Acciones|Y:Marcar|LB/RB:Panel|B:Atr\xC3\xA1s", text);

    if (s_pop == POP_ACTIONS)
    {
        UiRect(0, 0, UI_WIDTH, UI_HEIGHT, D3DCOLOR_ARGB(150, 4, 5, 10));
        UiPanel(440, 200, 400, ACTION_COUNT * 52 + 40, 16);
        for (i = 0; i < ACTION_COUNT; i++)
        {
            if (i == s_popSel) DrawSelectRow(456, 220 + i * 52, 368, 46);
            UiText(i == s_popSel ? UI_BOLD : UI_REGULAR, 17, 480, 243 + i * 52, COL_TEXT, s_actions[i], UI_LEFT);
        }
    }
    else if (s_pop == POP_DELETE)
    {
        int n = marked_count(&s_pane[s_active]);
        UiRect(0, 0, UI_WIDTH, UI_HEIGHT, D3DCOLOR_ARGB(150, 4, 5, 10));
        UiPanel(390, 260, 500, 170, 16);
        if (n) _snprintf(text, sizeof(text) - 1, "\xC2\xBF" "Borrar %d elementos?", n);
        else _snprintf(text, sizeof(text) - 1, "\xC2\xBF" "Borrar %s?", s_pane[s_active].items.empty() ? "" : s_pane[s_active].items[s_pane[s_active].sel].name.c_str());
        text[sizeof(text) - 1] = 0;
        UiTextFit(UI_BOLD, 20, 440, text, text, sizeof(text));
        UiText(UI_BOLD, 20, 640, 310, COL_TEXT, text, UI_CENTER);
        UiText(UI_REGULAR, 14, 640, 344, COL_DIM, "Las carpetas se borran con todo su contenido", UI_CENTER);
        UiFooter(540, 396, "A:Borrar|B:Cancelar");
    }
}

// ---- Settings: rows changed with left and right, as LAIKA 64's ----
static const char *const s_rowNames[ROW_COUNT] = {
    "Regi\xC3\xB3n de portadas", "Idioma de los nombres", "Origen de los nombres", "Si no hay en esa regi\xC3\xB3n", "Traducir descripciones",
    "Al meter un disco",
    "Fondo de cada juego", "Bajar fanart y capturas", "Oscurecer", "Desenfoque", "Movimiento lento (Ken Burns)", "Cambiar de imagen cada",
    "Fondo animado encima", "Transici\xC3\xB3n", "Si no tiene",
    "Fondo animado", "Color 1", "Color 2", "Color 3", "Velocidad del fondo",
    "M\xC3\xBAsica", "Pista", "Volumen de la m\xC3\xBAsica", "Siguiente pista",
    "Sonidos del men\xC3\xBA", "Estilo de sonidos", "Volumen de los sonidos",
    "Resoluci\xC3\xB3n de la interfaz", "Tama\xC3\xB1o de la interfaz", "Estilo de Ajustes",
    "Ancho de bordes", "Color de acento", "Opacidad de bordes", "Opacidad de paneles", "Color de paneles", "Esquinas", "Fuente",
    "Jugadores en l\xC3\xAD" "nea arriba", "Clima junto al reloj", "Temperaturas", "Aviso de temperatura", "Unidad de temperatura", "Salvapantallas",
    "Avisar de salas nuevas", "Avisar de partidas", "Avisar de jugadores conectados",
    "Estilo del inicio", "Servidor FTP", "Usuario del FTP", "Contrase\xC3\xB1" "a del FTP", "Puerto del FTP",
};
// Each row's LAIKA 64 icon (ll_icons.h).
static const unsigned char s_rowIcons[ROW_COUNT] = {
    UI_ICON_GLOBE, UI_ICON_GLOBE, UI_ICON_INFO, UI_ICON_LAYOUT, UI_ICON_CHAT, UI_ICON_PLAY,
    UI_ICON_FRAME, UI_ICON_HD, UI_ICON_SUN, UI_ICON_BLUR, UI_ICON_ARROWS_H, UI_ICON_CLOCK, UI_ICON_TEXTURE, UI_ICON_SMOOTH, UI_ICON_FRAME,
    UI_ICON_TEXTURE, UI_ICON_PALETTE, UI_ICON_PALETTE, UI_ICON_PALETTE, UI_ICON_CLOCK,
    UI_ICON_MUSIC, UI_ICON_LIST, UI_ICON_SPEAKERS, UI_ICON_PLAY,
    UI_ICON_SOUND, UI_ICON_SLIDERS, UI_ICON_SPEAKERS,
    UI_ICON_HD, UI_ICON_STRETCH, UI_ICON_LAYOUT,
    UI_ICON_FRAME, UI_ICON_PALETTE, UI_ICON_EYE, UI_ICON_EYE, UI_ICON_PALETTE, UI_ICON_LAYOUT, UI_ICON_INTERFACE, UI_ICON_FRIENDS, UI_ICON_SUN, UI_ICON_CHART,
    UI_ICON_POWER, UI_ICON_SLIDERS, UI_ICON_CLOCK,
    UI_ICON_FRIENDS, UI_ICON_PLAY, UI_ICON_PERSON,
    UI_ICON_LAYOUT, UI_ICON_SAVE, UI_ICON_PERSON, UI_ICON_EYE, UI_ICON_GLOBE,
};
// What each row does: the box under the rows (as LAIKA 64's settings).
static const char *const s_rowHelp[ROW_COUNT] = {
    "De qu\xC3\xA9 regi\xC3\xB3n se bajan las portadas de ScreenScraper. Autom\xC3\xA1tica usa la regi\xC3\xB3n de tu consola.",   // ROW_REGION
    "En qu\xC3\xA9 idioma se muestran los nombres de los juegos cuando el juego o ScreenScraper lo traen.",   // ROW_NAMELANG
    "De d\xC3\xB3nde sale el nombre: del propio juego (como Aurora), de XboxUnity en ingl\xC3\xA9s o de ScreenScraper.",   // ROW_NAMESRC
    "Si un juego no tiene portada en tu regi\xC3\xB3n: usar otra regi\xC3\xB3n de ScreenScraper o la portada de XboxUnity.",   // ROW_FALLBACK
    "Las descripciones en tu idioma cuando ScreenScraper las tiene; si no, en ingl\xC3\xA9s.",   // ROW_TRANSDESC
    "Qu\xC3\xA9 hace LAUNCH al meter un disco de juego: preguntar, arrancarlo directamente o no hacer nada.",   // ROW_DISC
    "El fondo detr\xC3\xA1s de la biblioteca cuando el juego elegido no tiene uno propio.",   // ROW_GAMEBG
    "Bajar fanart y capturas de ScreenScraper para usarlas de fondo. Ocupa algo m\xC3\xA1s de espacio.",   // ROW_EXTRAS
    "Cu\xC3\xA1nto se oscurece la imagen de fondo para que el texto se lea bien encima.",   // ROW_BGDIM
    "Desenfoca la imagen de fondo para que no distraiga de las portadas.",   // ROW_BGBLUR
    "Un movimiento lento de acercamiento y desplazamiento sobre la imagen de fondo.",   // ROW_KENBURNS
    "Cada cu\xC3\xA1nto pasa a la siguiente imagen del juego (fanart y capturas). No cambiar deja una sola.",   // ROW_BGCYCLE
    "El fondo animado de LAUNCH dibujado por encima de la imagen del juego.",   // ROW_FXOVER
    "C\xC3\xB3mo se pasa de un fondo a otro al cambiar de juego.",   // ROW_BGTRANS
    "Qu\xC3\xA9 se ve si el juego no tiene ninguna imagen: el fondo animado o su portada difuminada.",   // ROW_BGFALLBACK
    "El fondo animado de LAUNCH: los mismos efectos espaciales de LAIKA 64.",   // ROW_FX
    "Primer color del fondo animado. Los suyos deja los colores originales del efecto.",   // ROW_FXC1
    "Segundo color del fondo animado, para los efectos que mezclan colores.",   // ROW_FXC2
    "Tercer color del fondo animado, para los efectos que mezclan colores.",   // ROW_FXC3
    "La velocidad del fondo animado: menos es m\xC3\xA1s tranquilo, m\xC3\xA1s es m\xC3\xA1s vivo.",   // ROW_FXSPEED
    "La m\xC3\xBAsica de fondo: en orden, aleatoria, una sola pista o apagada.",   // ROW_MUSIC
    "La pista que suena. Al elegir una, la m\xC3\xBAsica pasa a repetir solo esa pista.",   // ROW_TRACK
    "El volumen de la m\xC3\xBAsica de fondo.",   // ROW_MUSICVOL
    "Izquierda o derecha para saltar a la pista anterior o a la siguiente.",   // ROW_SKIP
    "Los sonidos al moverse por los men\xC3\xBAs, abrir y cerrar.",   // ROW_SFX
    "El juego de sonidos de los men\xC3\xBAs, como en LAIKA 64.",   // ROW_SFXSTYLE
    "El volumen de los sonidos de los men\xC3\xBAs.",   // ROW_SFXVOL
    "A qu\xC3\xA9 resoluci\xC3\xB3n se dibuja LAUNCH: 1080p se ve m\xC3\xA1s n\xC3\xADtida en TV Full HD, 720p es la de siempre (m\xC3\xA1s ligera) y 480p es para TV antiguas. Se aplica al volver a abrir LAUNCH.",   // ROW_UIRES
    "Agranda o achica toda la interfaz desde el centro. B\xC3\xA1jalo si tu TV corta los bordes de la imagen.",   // ROW_UIZOOM
    "C\xC3\xB3mo se ve la pantalla de Ajustes (START > Ajustes): cuadrados grandes con su nombre debajo, o una fila de cuadrados con explicaci\xC3\xB3n.",   // ROW_MENUSTYLE
    "El grosor del borde de los paneles y de la selecci\xC3\xB3n.",   // ROW_BWIDTH
    "El color de los bordes y de la selecci\xC3\xB3n.",   // ROW_BCOLOR
    "Lo visibles que son los bordes de los paneles.",   // ROW_BOPACITY
    "Lo opacos que son los paneles: menos deja ver m\xC3\xA1s el fondo detr\xC3\xA1s.",   // ROW_POPACITY
    "El tono de los paneles.",   // ROW_PCOLOR
    "Lo redondeadas que son las esquinas de paneles y portadas.",   // ROW_PROUND
    "La letra de toda la interfaz.",   // ROW_FONT
    "Cu\xC3\xA1ntos jugadores hay en LAIKA 64 Online, en peque\xC3\xB1o junto a tu perfil en la biblioteca.",   // ROW_BAND
    "El clima de tu ciudad principal junto al reloj (y de las dem\xC3\xA1s por turnos). Las ciudades se eligen en START > Clima.",   // ROW_WEATHER
    "Las temperaturas de la consola en la barra de arriba.",   // ROW_TEMPS
    "Desde qu\xC3\xA9 temperatura se marca en rojo. Con ventiladores manuales, tambi\xC3\xA9n sube al 100 %.",   // ROW_TEMPWARN
    "Mostrar las temperaturas en grados Celsius o Fahrenheit.",   // ROW_TEMPUNIT
    "Tras cu\xC3\xA1ntos minutos sin tocar el mando aparece el salvapantallas.",   // ROW_SAVER
    "Avisar cuando alguien crea una sala en LAIKA 64 Online.",   // ROW_NROOMS
    "Avisar cuando empieza una partida online en LAIKA 64.",   // ROW_NGAMES
    "Avisar cuando un jugador se conecta a LAIKA 64 Online.",   // ROW_NPLAYERS
    "C\xC3\xB3mo se ve la pantalla al abrir LAUNCH: Saludo, Reloj, Lista o Canales. Tambi\xC3\xA9n se cambia con BACK en el inicio.",   // ROW_HOMESTYLE
    "El servidor FTP de LAUNCH, para copiar juegos y archivos desde el PC (FileZilla, el explorador de Windows).",   // ROW_FTP
    "El usuario que pide el FTP. A para escribirlo.",   // ROW_FTPUSER
    "La contrase\xC3\xB1" "a que pide el FTP (puede quedar vac\xC3\xAD" "a). A para escribirla.",   // ROW_FTPPASS
    "El puerto del FTP: el 21 es el de siempre. Izquierda y derecha pasan por los habituales; A para escribir otro.",   // ROW_FTPPORT
};
static int step(int v, int dir, int lo, int hi) { v += dir; return v < lo ? hi : v > hi ? lo : v; }
static int clamp_step(int v, int dir, int lo, int hi) { v += dir; return v < lo ? lo : v > hi ? hi : v; }

static void track_step(int dir)
{
    int n = xb_audio_music_scan(MUSIC_DIR), i, cur = -1;
    if (n <= 0) { Toast("No hay m\xC3\xBAsica en game:\\music"); return; }
    for (i = 0; i < n; i++)
        if (!_stricmp(xb_audio_music_track(i), g_settings.musicTrack)) cur = i;
    cur = cur < 0 ? 0 : (cur + dir + n) % n;
    strncpy(g_settings.musicTrack, xb_audio_music_track(cur), sizeof(g_settings.musicTrack) - 1);
    g_settings.musicMode = XB_MUSIC_TRACK;
}

// ---- The keyboard of the FTP's rows (the console's own, it runs while the screen goes on) ----
static int s_ftpKbRow = -1;
static WCHAR s_ftpKbText[32];
static XOVERLAPPED s_ftpKbOv;

static void ftp_keyboard_open(int row)
{
    WCHAR def[32];
    const Settings *s = &g_settings;
    char cur[24];
    if (row == ROW_FTPUSER) strcpy(cur, s->ftpUser);
    else if (row == ROW_FTPPASS) strcpy(cur, s->ftpPass);
    else _snprintf(cur, sizeof(cur) - 1, "%d", s->ftpPort);
    cur[sizeof(cur) - 1] = 0;
    MultiByteToWideChar(CP_UTF8, 0, cur, -1, def, 32);
    memset(&s_ftpKbOv, 0, sizeof(s_ftpKbOv));
    s_ftpKbText[0] = 0;
    if (XShowKeyboardUI(0, row == ROW_FTPPORT ? VKBD_LATIN_NUMERIC : VKBD_DEFAULT, def,
                        row == ROW_FTPUSER ? L"Usuario del FTP" : row == ROW_FTPPASS ? L"Contrase\x00F1" L"a del FTP" : L"Puerto del FTP",
                        row == ROW_FTPPORT ? L"Un n\x00FA" L"mero del 1 al 65535" : L"Letras y n\x00FA" L"meros", s_ftpKbText, 23, &s_ftpKbOv) == ERROR_IO_PENDING)
        s_ftpKbRow = row;
}

int SettingsKeyboardBusy(void)
{
    char text[32];
    if (s_ftpKbRow < 0) return 0;
    if (!XHasOverlappedIoCompleted(&s_ftpKbOv)) return 1;
    if (XGetOverlappedExtendedError(&s_ftpKbOv) == ERROR_SUCCESS)
    {
        Settings *s = &g_settings;
        WideCharToMultiByte(CP_UTF8, 0, s_ftpKbText, -1, text, sizeof(text), NULL, NULL);
        if (s_ftpKbRow == ROW_FTPUSER && text[0]) { strncpy(s->ftpUser, text, sizeof(s->ftpUser) - 1); s->ftpUser[sizeof(s->ftpUser) - 1] = 0; }
        else if (s_ftpKbRow == ROW_FTPPASS) { strncpy(s->ftpPass, text, sizeof(s->ftpPass) - 1); s->ftpPass[sizeof(s->ftpPass) - 1] = 0; }
        else if (s_ftpKbRow == ROW_FTPPORT)
        {
            const int p = atoi(text);
            if (p >= 1 && p <= 65535) s->ftpPort = p;
            else Toast("El puerto va del 1 al 65535");
        }
        SettingsApply(s);
        SettingsSave(s);
    }
    s_ftpKbRow = -1;
    return 0;
}

static void row_change(int row, int dir)
{
    Settings *s = &g_settings;
    const int pal = FxPaletteCount();
    switch (row)
    {
    case ROW_REGION: s->coverRegion = step(s->coverRegion, dir, 0, REGION_COUNT - 1); break;
    case ROW_NAMELANG: s->nameLang = step(s->nameLang, dir, 0, NAMELANG_COUNT - 1); break;
    case ROW_NAMESRC: s->nameSource = step(s->nameSource, dir, 0, NAMESRC_COUNT - 1); break;
    case ROW_FALLBACK: s->regionFallback = !s->regionFallback; break;
    case ROW_TRANSDESC: s->descTranslate = !s->descTranslate; break;
    case ROW_DISC: s->discAction = step(s->discAction, dir, 0, DISC_ACTION_COUNT - 1); break;
    case ROW_GAMEBG: s->gameBg = step(s->gameBg, dir, 0, GAMEBG_COUNT - 1); break;
    case ROW_EXTRAS: s->extras = !s->extras; break;
    case ROW_BGDIM: s->bgDim = clamp_step(s->bgDim, dir * 10, 0, 90); break;
    case ROW_BGBLUR: s->bgBlur = step(s->bgBlur, dir, 0, 2); break;
    case ROW_KENBURNS: s->kenBurns = !s->kenBurns; break;
    case ROW_BGCYCLE:
    {
        static const int cycles[] = { 0, 10, 20, 30, 60 };
        int k;
        for (k = 0; k < 5 && cycles[k] != s->bgCycle; k++) {}
        s->bgCycle = cycles[step(k < 5 ? k : 0, dir, 0, 4)];
        break;
    }
    case ROW_FXOVER: s->fxOver = step(s->fxOver, dir, 0, 2); break;
    case ROW_BGTRANS: s->bgTransition = step(s->bgTransition, dir, 0, 2); break;
    case ROW_BGFALLBACK: s->bgFallback = !s->bgFallback; break;
    case ROW_FX: s->bgEffect = FxStep(s->bgEffect, dir); break;
    case ROW_FXC1: case ROW_FXC2: case ROW_FXC3: s->fxColor[row - ROW_FXC1] = step(s->fxColor[row - ROW_FXC1], dir, 0, pal); break;
    case ROW_FXSPEED: s->fxSpeed = clamp_step(s->fxSpeed, dir * 25, 25, 300); break;
    case ROW_MUSIC: s->musicMode = step(s->musicMode, dir, 0, XB_MUSIC_OFF); break;
    case ROW_TRACK: track_step(dir); break;
    case ROW_MUSICVOL: s->musicVolume = clamp_step(s->musicVolume, dir * 10, 0, 100); break;
    case ROW_SKIP: if (xb_audio_music_skip(dir) != 0) Toast("No hay m\xC3\xBAsica sonando"); break;
    case ROW_SFX: s->sfxOn = !s->sfxOn; break;
    case ROW_SFXSTYLE: s->sfxStyle = step(s->sfxStyle, dir, 0, XB_SFX_STYLE_COUNT - 1); break;
    case ROW_SFXVOL: s->sfxVolume = clamp_step(s->sfxVolume, dir * 10, 0, 100); break;
    case ROW_UIRES:
        s->uiRes = clamp_step(s->uiRes, dir, 0, UIRES_COUNT - 1);
        Toast("Se aplica al volver a abrir LAUNCH");
        break;
    case ROW_UIZOOM: s->uiZoom = clamp_step(s->uiZoom, dir * 5, 80, 110); break;
    case ROW_MENUSTYLE: s->menuStyle = step(s->menuStyle, dir, 0, MENUSTYLE_COUNT - 1); break;
    case ROW_BWIDTH: s->borderWidth = clamp_step(s->borderWidth, dir, 0, 4); break;
    case ROW_BCOLOR: s->borderColor = step(s->borderColor, dir, 0, pal); break;
    case ROW_BOPACITY: s->borderOpacity = clamp_step(s->borderOpacity, dir * 10, 0, 100); break;
    case ROW_POPACITY: s->panelOpacity = clamp_step(s->panelOpacity, dir * 10, 0, 100); break;
    case ROW_PCOLOR: s->panelColor = step(s->panelColor, dir, 0, pal); break;
    case ROW_PROUND: s->panelRound = clamp_step(s->panelRound, dir, 0, 3); break;
    case ROW_FONT: s->font = step(s->font, dir, 0, UiFontCount() - 1); break;
    case ROW_BAND: s->onlineBand = !s->onlineBand; break;
    case ROW_WEATHER: s->weatherChip = !s->weatherChip; break;
    case ROW_TEMPS: s->temps = step(s->temps, dir, 0, TEMPS_COUNT - 1); break;
    case ROW_TEMPWARN: s->tempWarn = clamp_step(s->tempWarn, dir * 5, 60, 95); break;
    case ROW_TEMPUNIT: s->tempUnit = !s->tempUnit; break;
    case ROW_SAVER:
    {
        static const int mins[] = { 0, 3, 5, 10, 15 };
        int k;
        for (k = 0; k < 5 && mins[k] != s->saverMinutes; k++) {}
        s->saverMinutes = mins[step(k < 5 ? k : 0, dir, 0, 4)];
        break;
    }
    case ROW_NROOMS: s->noticeRooms = !s->noticeRooms; break;
    case ROW_NGAMES: s->noticeGames = !s->noticeGames; break;
    case ROW_NPLAYERS: s->noticePlayers = !s->noticePlayers; break;
    case ROW_HOMESTYLE: s->homeStyle = step(s->homeStyle, dir, 0, HOME_COUNT - 1); break;
    case ROW_FTP: s->ftpOn = !s->ftpOn; break;
    case ROW_FTPUSER: case ROW_FTPPASS: ftp_keyboard_open(row); return;
    case ROW_FTPPORT:
    {
        // left / right: the usual ones; the change's A (dir 2, from the Ajustes page) the keyboard
        static const int ports[] = { 21, 2121, 2221, 5000, 8021 };
        int k;
        if (dir == 2) { ftp_keyboard_open(row); return; }
        for (k = 0; k < 5 && ports[k] != s->ftpPort; k++) {}
        s->ftpPort = ports[step(k < 5 ? k : 0, dir, 0, 4)];
        break;
    }
    }
    SettingsApply(s);
}

static void row_value(int row, char *out, int size, int *swatch)
{
    static const char *const music[] = { "En orden", "Aleatoria", "Una pista", "Apagada" };
    static const char *const styles[] = { "Cristal", "Suave", "Retro", "Digital" };
    static const char *const rounds[] = { "Rectas", "Suaves", "Redondas", "Muy redondas" };
    const Settings *s = &g_settings;
    *swatch = -1;
    out[0] = 0;
    switch (row)
    {
    case ROW_REGION:
        if (s->coverRegion == REGION_AUTO) _snprintf(out, size - 1, "Autom\xC3\xA1tica (%s)", SsRegionName(SsConsoleRegion()));
        else _snprintf(out, size - 1, "%s", SsRegionName(s->coverRegion));
        break;
    case ROW_NAMELANG:
    {
        static const char *const langs[NAMELANG_COUNT] = { "El de la consola", "Espa\xC3\xB1ol", "Ingl\xC3\xA9s", "Portugu\xC3\xA9s", "Franc\xC3\xA9s",
                                                           "Alem\xC3\xA1n", "Italiano", "Japon\xC3\xA9s" };
        _snprintf(out, size - 1, "%s", langs[s->nameLang]);
        break;
    }
    case ROW_NAMESRC:
    {
        static const char *const srcs[NAMESRC_COUNT] = { "Del juego (como Aurora)", "XboxUnity (ingl\xC3\xA9s)", "ScreenScraper" };
        _snprintf(out, size - 1, "%s", srcs[s->nameSource]);
        break;
    }
    case ROW_FALLBACK: _snprintf(out, size - 1, "%s", s->regionFallback ? "Usar XboxUnity" : "Usar otra regi\xC3\xB3n"); break;
    case ROW_TRANSDESC: _snprintf(out, size - 1, "%s", s->descTranslate ? "S\xC3\xAD (si hay en tu idioma)" : "No (en ingl\xC3\xA9s)"); break;
    case ROW_DISC: _snprintf(out, size - 1, "%s", s->discAction == DISC_PLAY ? "Jugar directo" : s->discAction == DISC_NOTHING ? "Nada" : "Preguntar"); break;
    case ROW_GAMEBG:
    {
        static const char *const bgs[GAMEBG_COUNT] = { "No (fondo animado)", "Fanart si hay", "Portada difuminada" };
        _snprintf(out, size - 1, "%s", bgs[s->gameBg]);
        break;
    }
    case ROW_EXTRAS: _snprintf(out, size - 1, "%s", s->extras ? "S\xC3\xAD" : "No"); break;
    case ROW_BGDIM: _snprintf(out, size - 1, "%d %%", s->bgDim); break;
    case ROW_BGBLUR: _snprintf(out, size - 1, "%s", s->bgBlur == 0 ? "No" : s->bgBlur == 1 ? "Suave" : "Fuerte"); break;
    case ROW_KENBURNS: _snprintf(out, size - 1, "%s", s->kenBurns ? "S\xC3\xAD" : "No"); break;
    case ROW_BGCYCLE:
        if (s->bgCycle) _snprintf(out, size - 1, "%d s (fanart y capturas)", s->bgCycle);
        else _snprintf(out, size - 1, "No cambiar");
        break;
    case ROW_FXOVER: _snprintf(out, size - 1, "%s", s->fxOver == 0 ? "No" : s->fxOver == 1 ? "S\xC3\xAD, suave" : "S\xC3\xAD"); break;
    case ROW_BGTRANS: _snprintf(out, size - 1, "%s", s->bgTransition == 0 ? "Fundido" : s->bgTransition == 1 ? "Fundido r\xC3\xA1pido" : "Corte"); break;
    case ROW_BGFALLBACK: _snprintf(out, size - 1, "%s", s->bgFallback ? "Portada difuminada" : "Fondo animado"); break;
    case ROW_FX: _snprintf(out, size - 1, "%s", FxName(s->bgEffect)); break;
    case ROW_FXC1: case ROW_FXC2: case ROW_FXC3:
        if (s->fxColor[row - ROW_FXC1]) *swatch = s->fxColor[row - ROW_FXC1];
        else _snprintf(out, size - 1, "%s", row == ROW_FXC1 ? "Los suyos" : "Ninguno");
        break;
    case ROW_FXSPEED: _snprintf(out, size - 1, "%d %%", s->fxSpeed); break;
    case ROW_MUSIC: _snprintf(out, size - 1, "%s", music[s->musicMode]); break;
    case ROW_TRACK:
        _snprintf(out, size - 1, "%s", s->musicMode == XB_MUSIC_TRACK && s->musicTrack[0] ? s->musicTrack : xb_audio_music_now()[0] ? xb_audio_music_now() : "-");
        break;
    case ROW_MUSICVOL: _snprintf(out, size - 1, "%d %%", s->musicVolume); break;
    case ROW_SKIP: _snprintf(out, size - 1, "%s", UI_CH_LCHEVRON " " UI_CH_RCHEVRON); break;
    case ROW_SFX: _snprintf(out, size - 1, "%s", s->sfxOn ? "S\xC3\xAD" : "No"); break;
    case ROW_SFXSTYLE: _snprintf(out, size - 1, "%s", styles[s->sfxStyle]); break;
    case ROW_SFXVOL: _snprintf(out, size - 1, "%d %%", s->sfxVolume); break;
    case ROW_UIRES:
    {
        static const char *const res[UIRES_COUNT] = { "480p (TV antigua)", "720p (normal)", "1080p (n\xC3\xADtida)" };
        _snprintf(out, size - 1, "%s", res[s->uiRes]);
        break;
    }
    case ROW_UIZOOM: _snprintf(out, size - 1, "%d %%", s->uiZoom); break;
    case ROW_MENUSTYLE: _snprintf(out, size - 1, "%s", s->menuStyle == MENUSTYLE_ROW ? "Fila con explicaci\xC3\xB3n" : "Mosaico grande"); break;
    case ROW_BWIDTH: if (s->borderWidth) _snprintf(out, size - 1, "%d px", s->borderWidth); else _snprintf(out, size - 1, "Sin borde"); break;
    case ROW_BCOLOR: if (s->borderColor) *swatch = s->borderColor; else _snprintf(out, size - 1, "Azul LAIKA"); break;
    case ROW_BOPACITY: _snprintf(out, size - 1, "%d %%", s->borderOpacity); break;
    case ROW_POPACITY: _snprintf(out, size - 1, "%d %%", s->panelOpacity); break;
    case ROW_PCOLOR: if (s->panelColor) *swatch = s->panelColor; else _snprintf(out, size - 1, "El de la interfaz"); break;
    case ROW_PROUND: _snprintf(out, size - 1, "%s", rounds[s->panelRound]); break;
    case ROW_FONT: _snprintf(out, size - 1, "%s", UiFontName(s->font)); break;
    case ROW_BAND: _snprintf(out, size - 1, "%s", s->onlineBand ? "S\xC3\xAD" : "No"); break;
    case ROW_WEATHER: _snprintf(out, size - 1, "%s", s->weatherChip ? "S\xC3\xAD" : "No"); break;
    case ROW_TEMPS: _snprintf(out, size - 1, "%s", s->temps == TEMPS_OFF ? "Apagadas" : s->temps == TEMPS_CPU_GPU ? "CPU y GPU" : "CPU, GPU y RAM"); break;
    case ROW_TEMPWARN:
        if (s->tempUnit) _snprintf(out, size - 1, "%d grados F", s->tempWarn * 9 / 5 + 32);
        else _snprintf(out, size - 1, "%d grados C", s->tempWarn);
        break;
    case ROW_TEMPUNIT: _snprintf(out, size - 1, "%s", s->tempUnit ? "Fahrenheit (F)" : "Celsius (C)"); break;
    case ROW_SAVER: if (s->saverMinutes) _snprintf(out, size - 1, "A los %d min", s->saverMinutes); else _snprintf(out, size - 1, "Nunca"); break;
    case ROW_NROOMS: _snprintf(out, size - 1, "%s", s->noticeRooms ? "S\xC3\xAD" : "No"); break;
    case ROW_NGAMES: _snprintf(out, size - 1, "%s", s->noticeGames ? "S\xC3\xAD" : "No"); break;
    case ROW_NPLAYERS: _snprintf(out, size - 1, "%s", s->noticePlayers ? "S\xC3\xAD" : "No"); break;
    case ROW_HOMESTYLE:
    {
        static const char *const st[HOME_COUNT] = { "Saludo", "Reloj", "Lista", "Canales" };
        _snprintf(out, size - 1, "%s", st[s->homeStyle]);
        break;
    }
    case ROW_FTP: _snprintf(out, size - 1, "%s", s->ftpOn ? "Encendido" : "Apagado"); break;
    case ROW_FTPUSER: _snprintf(out, size - 1, "%s", s->ftpUser); break;
    case ROW_FTPPASS:
    {
        // shown as dots (its length), not in letters
        int k, n = (int)strlen(s->ftpPass);
        if (!n) { _snprintf(out, size - 1, "Sin contrase\xC3\xB1" "a"); break; }
        for (k = 0; k < n && k * 3 + 3 < size; k++) memcpy(out + k * 3, UI_CH_BULLET, 3);
        out[k * 3] = 0;
        break;
    }
    case ROW_FTPPORT: _snprintf(out, size - 1, "%d", s->ftpPort); break;
    }
    out[size - 1] = 0;
}

// ---- The rows, for Sistema's settings sections (ll_screens2.cpp) ----
static const int s_groups[SETGROUP_COUNT][2] = {
    { ROW_REGION, ROW_DISC }, { ROW_FX, ROW_FXSPEED }, { ROW_GAMEBG, ROW_BGFALLBACK }, { ROW_MUSIC, ROW_SFXVOL }, { ROW_UIRES, ROW_SAVER },
    { ROW_NROOMS, ROW_NPLAYERS },
};

int SettingsGroupRows(int group, int *first)
{
    if (group < 0 || group >= SETGROUP_COUNT) { *first = 0; return 0; }
    *first = s_groups[group][0];
    return s_groups[group][1] - s_groups[group][0] + 1;
}

const char *SettingsRowName(int row) { return row >= 0 && row < ROW_COUNT ? s_rowNames[row] : ""; }
unsigned char SettingsRowIcon(int row) { return row >= 0 && row < ROW_COUNT ? s_rowIcons[row] : 0; }
void SettingsRowValue(int row, char *out, int size, int *swatch) { row_value(row, out, size, swatch); }
void SettingsRowChange(int row, int dir) { row_change(row, dir); }
const char *SettingsRowHelp(int row) { return row >= 0 && row < ROW_COUNT ? s_rowHelp[row] : ""; }
// The music's note under its section.
const char *SettingsGroupNote(int group)
{
    if (group == SETGROUP_MUSIC) return "Pon tus .mp3 o .wav en game:\\music (por FTP)";
    if (group == SETGROUP_LIBRARY) return "Las portadas y nombres se buscan de nuevo al salir si cambias la regi\xC3\xB3n o el idioma";
    return NULL;
}
