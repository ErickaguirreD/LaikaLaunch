// LAIKA Launch - the LAIKA Online page, the file manager and the settings.
#include <xtl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "ll_hub.h"
#include "ll_common.h"
#include "ll_dlplug.h"
#include "ll_lang.h"
#include "ll_avatars.h"
#include "ll_files.h"
#include "ll_ftp.h"
#include "ll_fx.h"
#include "ll_icons.h"
#include "ll_online.h"
#include "ll_social.h"
#include "ll_account.h"
#include "ll_ss.h"
#include "xb_audio.h"
#include "xb_game_marks.h"
#include "../../core/common/h64_png.h"

// ---- LAIKA Online ----
static OnlineState s_on;   // (large: not on the stack)
static int s_onSel;

static void format_clock(int seconds, char *out, int size)
{
    _snprintf(out, size - 1, "%02d:%02d", seconds / 60 % 100, seconds % 60);
    out[size - 1] = 0;
}

// ---- Mi cuenta > Perfiles de LAIKA 64: every copy of LAIKA 64 on the console and its profile; one used here, copied to
// the other copies, or a new one made from here (registered, saved into the copies chosen, LAIKA Launch linked) ----
enum { PF_LIST = 0, PF_COPY, PF_NEW, PF_WORK };
static int s_profOpen, s_pf, s_pfSel, s_pfRow, s_pfStep, s_pfMade;   // s_pfMade: the work is a new profile (else a copy)
static unsigned s_pfMask;                                            // the copies marked (bit i); in PF_NEW bit 31: LAIKA Launch
static AccountCopy s_pfCopy[ACCOUNT_COPIES_MAX];
static int s_pfN;
static char s_pfName[24], s_pfErr[96];
static int s_pfAvatar = -1, s_pfTab, s_pfCell, s_pfTop;
static WCHAR s_pfKbW[32];
static XOVERLAPPED s_pfKbOv;
static int s_pfKb;
#define PF_LAUNCH 0x80000000u

static void prof_open(void)
{
    s_profOpen = 1;
    s_pf = PF_LIST;
    s_pfSel = 0;
    AccountOpClear();
    AccountCopiesScan();
}

static int prof_name_ok(const char *t)
{
    const int n = (int)strlen(t);
    int k;
    if (n < 3 || n > 15) return 0;
    for (k = 0; k < n; k++)
        if (!((t[k] >= 'a' && t[k] <= 'z') || (t[k] >= 'A' && t[k] <= 'Z') || (t[k] >= '0' && t[k] <= '9') || t[k] == '_')) return 0;
    return 1;
}

static void prof_keyboard(void)
{
    WCHAR def[24];
    MultiByteToWideChar(CP_UTF8, 0, s_pfName, -1, def, 24);
    memset(&s_pfKbOv, 0, sizeof(s_pfKbOv));
    s_pfKbW[0] = 0;
    if (XShowKeyboardUI(0, VKBD_DEFAULT, def, L"Nombre en LAIKA Online", L"De 3 a 15 letras, n\x00FAmeros o _", s_pfKbW, 16, &s_pfKbOv) == ERROR_IO_PENDING) s_pfKb = 1;
}

// The new profile's "Guardar en" rows: LAIKA Launch, then each copy.
static int prof_save_rows(void) { return 1 + s_pfN; }

static void prof_new_open(void)
{
    AccountInfo acc;
    int k;
    AccountGet(&acc);
    s_pf = PF_NEW;
    s_pfStep = 0;
    s_pfErr[0] = 0;
    s_pfName[0] = 0;
    if (s_pfAvatar < 0) s_pfAvatar = LLAvatarTabAt(0, 0);   // (the first animal, as LAIKA 64's picker opens)
    s_pfTab = LLAvatarTabOf(s_pfAvatar, &s_pfCell);
    s_pfTop = 0;
    s_pfRow = 0;
    // saved where there is no profile yet; LAIKA Launch linked to it unless linked already
    s_pfMask = acc.linked ? 0 : PF_LAUNCH;
    for (k = 0; k < s_pfN; k++)
        if (!s_pfCopy[k].hasProfile) s_pfMask |= 1u << k;
    prof_keyboard();
}

static const char *prof_why(const char *why)
{
    return !strcmp(why, "taken") ? L("Ese nombre ya lo tiene otro jugador") : !strcmp(why, "name") ? L("Ese nombre no est\xC3\xA1 permitido") :
           !strcmp(why, "busy") ? L("Demasiados perfiles nuevos desde esta conexi\xC3\xB3n: prueba en una hora") :
           !strcmp(why, "net") ? L("No se pudo conectar con LAIKA Online") : !strcmp(why, "write") ? L("No se pudo escribir en alguna copia de LAIKA 64") :
           !strcmp(why, "read") ? L("No se pudo leer el perfil") : !strcmp(why, "linkafter") ? L("Perfil creado, pero no se pudo vincular LAIKA Launch") :
           L("No se pudo completar");
}

static int prof_input(WORD b)
{
    AccountInfo acc;
    const int n = s_pfN;
    AccountGet(&acc);
    if (s_pfKb)
    {
        if (!XHasOverlappedIoCompleted(&s_pfKbOv)) return 0;
        s_pfKb = 0;
        if (XGetOverlappedExtendedError(&s_pfKbOv) == ERROR_SUCCESS && s_pfKbW[0])
        {
            char t[48];
            WideCharToMultiByte(CP_UTF8, 0, s_pfKbW, -1, t, sizeof(t), NULL, NULL);
            strncpy(s_pfName, t, sizeof(s_pfName) - 1);
            s_pfName[sizeof(s_pfName) - 1] = 0;
            if (prof_name_ok(s_pfName)) { s_pfErr[0] = 0; s_pfStep = 1; }
            else strcpy(s_pfErr, "De 3 a 15 letras, n\xC3\xBAmeros o _ (sin espacios ni acentos)");
        }
        return 0;
    }
    if (s_pf == PF_WORK)
    {
        char why[32];
        const int st = AccountOpState(why, sizeof(why), NULL);
        if (st == OP_WORKING || !(b & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_B))) return 0;
        AccountOpClear();
        // a name taken or not allowed: back to it, the rest kept
        if (st == OP_FAILED && s_pfMade && (!strcmp(why, "taken") || !strcmp(why, "name")))
        {
            strcpy(s_pfErr, prof_why(why));
            s_pf = PF_NEW;
            s_pfStep = 0;
            return 0;
        }
        s_pf = PF_LIST;
        return 0;
    }
    if (s_pf == PF_COPY)
    {
        if (b & XINPUT_GAMEPAD_B) { s_pf = PF_LIST; return 0; }
        if ((b & XINPUT_GAMEPAD_DPAD_DOWN) && s_pfRow + 1 < n) s_pfRow++;
        if ((b & XINPUT_GAMEPAD_DPAD_UP) && s_pfRow > 0) s_pfRow--;
        if ((b & XINPUT_GAMEPAD_A) && s_pfRow != s_pfSel && !(s_pfCopy[s_pfRow].hasProfile && !_stricmp(s_pfCopy[s_pfRow].tag, s_pfCopy[s_pfSel].tag)))
            s_pfMask ^= 1u << s_pfRow;
        if ((b & XINPUT_GAMEPAD_X) && s_pfMask)
        {
            s_pfMade = 0;
            AccountCopyProfile(s_pfSel, s_pfMask);
            s_pf = PF_WORK;
        }
        return 0;
    }
    if (s_pf == PF_NEW)
    {
        if (b & XINPUT_GAMEPAD_B)
        {
            if (s_pfStep == 0) s_pf = PF_LIST;
            else s_pfStep--;
            return 0;
        }
        if (s_pfStep == 0)
        {
            if (b & XINPUT_GAMEPAD_A) prof_keyboard();
            if ((b & XINPUT_GAMEPAD_RIGHT_SHOULDER) && prof_name_ok(s_pfName)) s_pfStep = 1;
            return 0;
        }
        if (s_pfStep == 1)
        {
            const int cols = 8, cells = LLAvatarTabCount(s_pfTab), rows = (cells + cols - 1) / cols;
            int row = s_pfCell / cols, col = s_pfCell % cols;
            if (b & (XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_RIGHT_SHOULDER))
            {
                s_pfTab = (s_pfTab + ((b & XINPUT_GAMEPAD_RIGHT_SHOULDER) ? 1 : LL_AVATAR_TABS - 1)) % LL_AVATAR_TABS;
                s_pfCell = s_pfTop = 0;
                s_pfAvatar = LLAvatarTabAt(s_pfTab, 0);
                return 0;
            }
            if (b & XINPUT_GAMEPAD_DPAD_LEFT) col = (col + cols - 1) % cols;
            if (b & XINPUT_GAMEPAD_DPAD_RIGHT) col = (col + 1) % cols;
            if (b & XINPUT_GAMEPAD_DPAD_UP) row = (row + rows - 1) % rows;
            if (b & XINPUT_GAMEPAD_DPAD_DOWN) row = (row + 1) % rows;
            s_pfCell = row * cols + col;
            if (s_pfCell >= cells) s_pfCell = cells - 1;
            s_pfAvatar = LLAvatarTabAt(s_pfTab, s_pfCell);
            if (b & XINPUT_GAMEPAD_A) { s_pfStep = 2; s_pfRow = 0; }
            return 0;
        }
        if ((b & XINPUT_GAMEPAD_DPAD_DOWN) && s_pfRow + 1 < prof_save_rows()) s_pfRow++;
        if ((b & XINPUT_GAMEPAD_DPAD_UP) && s_pfRow > 0) s_pfRow--;
        if (b & XINPUT_GAMEPAD_A) s_pfMask ^= s_pfRow ? 1u << (s_pfRow - 1) : PF_LAUNCH;
        if ((b & XINPUT_GAMEPAD_X) && s_pfMask)
        {
            s_pfMade = 1;
            AccountCreate(s_pfName, s_pfAvatar, s_pfMask & ~PF_LAUNCH, (s_pfMask & PF_LAUNCH) != 0);
            s_pf = PF_WORK;
        }
        return 0;
    }
    // the list
    if (b & XINPUT_GAMEPAD_B) { s_profOpen = 0; return 0; }
    if ((b & XINPUT_GAMEPAD_DPAD_DOWN) && s_pfSel + 1 < n) s_pfSel++;
    if ((b & XINPUT_GAMEPAD_DPAD_UP) && s_pfSel > 0) s_pfSel--;
    if (b & XINPUT_GAMEPAD_Y) { prof_new_open(); return 0; }
    if (s_pfSel >= n || !s_pfCopy[s_pfSel].hasProfile) return 0;
    if (b & XINPUT_GAMEPAD_A)
    {
        // linked with it: the account page shows how it goes
        AccountLinkCopy(s_pfSel);
        s_profOpen = 0;
        return 0;
    }
    if ((b & XINPUT_GAMEPAD_X) && n > 1)
    {
        int k;
        s_pf = PF_COPY;
        s_pfRow = s_pfSel == 0 ? 1 : 0;
        s_pfMask = 0;
        for (k = 0; k < n; k++)
            if (k != s_pfSel && !(s_pfCopy[k].hasProfile && !_stricmp(s_pfCopy[k].tag, s_pfCopy[s_pfSel].tag))) s_pfMask |= 1u << k;
    }
    return 0;
}

static void prof_check(float x, float cy, int on, int enabled)
{
    UiRoundRect(x, cy - 11, 22, 22, 5, on ? D3DCOLOR_ARGB(255, 70, 150, 90) : D3DCOLOR_ARGB(255, 40, 46, 62),
                on ? D3DCOLOR_ARGB(255, 70, 150, 90) : D3DCOLOR_ARGB(255, 40, 46, 62));
    UiRoundRing(x, cy - 11, 22, 22, 5, 1, enabled ? D3DCOLOR_ARGB(140, 255, 255, 255) : D3DCOLOR_ARGB(50, 255, 255, 255));
    if (on) UiLine(x + 5, cy, x + 10, cy + 6, 3, COL_TEXT), UiLine(x + 10, cy + 6, x + 18, cy - 6, 3, COL_TEXT);
}

static void prof_key(float x, float cy, const char *k, D3DCOLOR col, const char *label, const char *sub)
{
    UiCircle(x, cy, 11, col);
    UiText(UI_BOLD, 12, x, cy, COL_TEXT, k, UI_CENTER);
    UiText(UI_BOLD, 16, x + 20, cy, COL_TEXT, label, UI_LEFT);
    if (sub) UiText(UI_REGULAR, 12, x + 20, cy + 24, COL_DIM, sub, UI_LEFT);
}

#define PF_GREEN D3DCOLOR_ARGB(255, 70, 170, 90)
#define PF_BLUE D3DCOLOR_ARGB(255, 70, 120, 230)
#define PF_YELLOW D3DCOLOR_ARGB(255, 230, 190, 60)
#define PF_RED D3DCOLOR_ARGB(255, 220, 80, 80)

static void prof_draw(void)
{
    AccountInfo acc;
    char t[200], country[4];
    int k;
    AccountGet(&acc);
    AccountCountry(country, sizeof(country));
    s_pfN = AccountCopies(s_pfCopy, ACCOUNT_COPIES_MAX);
    if (s_pfSel >= s_pfN) s_pfSel = s_pfN ? s_pfN - 1 : 0;
    UiText(UI_BOLD, 26, 48, 104, COL_TEXT, s_pf == PF_NEW ? "Crear perfil de LAIKA" : "Perfiles de LAIKA 64", UI_LEFT);

    if (s_pf == PF_NEW)
    {
        static const char *const steps[3] = { "1  Nombre", "2  Avatar", "3  Guardar" };
        const int cols = 8, cells = LLAvatarTabCount(s_pfTab), rows = (cells + cols - 1) / cols, vis = 3;
        UiPanel(48, 128, 772, 484, 12);
        for (k = 0; k < 3; k++)
        {
            const float x = 72 + k * 248;
            const D3DCOLOR c = k == s_pfStep ? AccentColor(255) : k < s_pfStep ? D3DCOLOR_ARGB(255, 50, 90, 170) : D3DCOLOR_ARGB(255, 40, 46, 62);
            UiRoundRect(x, 146, 232, 30, 15, c, c);
            UiText(UI_BOLD, 13, x + 116, 161, COL_TEXT, steps[k], UI_CENTER);
        }
        if (s_pfStep == 0)
        {
            UiText(UI_REGULAR, 13, 72, 214, COL_DIM, "Nombre en LAIKA Online", UI_LEFT);
            UiRoundRect(72, 230, 460, 46, 8, D3DCOLOR_ARGB(255, 40, 46, 62), D3DCOLOR_ARGB(255, 40, 46, 62));
            UiRoundRing(72, 230, 460, 46, 8, 2, AccentColor(200));
            UiText(UI_BOLD, 20, 88, 253, s_pfName[0] ? COL_TEXT : COL_DIM, s_pfName[0] ? s_pfName : "Pulsa A para escribirlo", UI_LEFT);
            if (s_pfErr[0]) UiText(UI_BOLD, 14, 72, 300, PF_RED, s_pfErr, UI_LEFT);
            else UiText(UI_REGULAR, 13, 72, 300, COL_DIM, "De 3 a 15 letras, n\xC3\xBAmeros o _. Si ya existe, se avisa al crear.", UI_LEFT);
            if (country[0])
            {
                _snprintf(t, sizeof(t) - 1, L("Pa\xC3\xAD" "s: %s (lo pone LAIKA Online seg\xC3\xBAn tu conexi\xC3\xB3n)"), country);
                t[sizeof(t) - 1] = 0;
                UiText(UI_REGULAR, 14, 72, 352, COL_TEXT, t, UI_LEFT);
            }
            DrawFooter(prof_name_ok(s_pfName) ? "A:Escribir|RB:Siguiente|B:Volver" : "A:Escribir|B:Volver", NULL);
        }
        else if (s_pfStep == 1)
        {
            // the picker as LAIKA 64's: the tabs (LB/RB), the grid of the one shown, scrolled by rows
            float x = 72;
            for (k = 0; k < LL_AVATAR_TABS; k++)
            {
                const char *name = L(LLAvatarTabName(k));
                const float w = UiTextWidth(k == s_pfTab ? UI_BOLD : UI_REGULAR, 13, name) + 20;
                if (k == s_pfTab) UiRoundRect(x, 196, w, 28, 14, AccentColor(255), AccentColor(255));
                UiText(k == s_pfTab ? UI_BOLD : UI_REGULAR, 13, x + w * 0.5f, 210, k == s_pfTab ? COL_TEXT : COL_DIM, name, UI_CENTER);
                x += w + 4;
            }
            if (s_pfCell / cols < s_pfTop) s_pfTop = s_pfCell / cols;
            if (s_pfCell / cols >= s_pfTop + vis) s_pfTop = s_pfCell / cols - vis + 1;
            for (k = s_pfTop * cols; k < cells && k < (s_pfTop + vis) * cols; k++)
            {
                const float cx = 112 + (k % cols) * 88, cy = 290 + (k / cols - s_pfTop) * 96;
                const int av = LLAvatarTabAt(s_pfTab, k);
                if (k == s_pfCell)
                {
                    UiRoundRect(cx - 40, cy - 40, 80, 80, 18, D3DCOLOR_ARGB(60, 255, 255, 255), D3DCOLOR_ARGB(40, 255, 255, 255));
                    UiRoundRing(cx - 40, cy - 40, 80, 80, 18, 3, COL_TEXT);
                }
                LLAvatar(cx, cy, k == s_pfCell ? 34 : 30, av, s_pfName);
            }
            if (rows > vis)
            {
                const float trackH = vis * 96 - 16;
                UiRect(796, 250, 3, trackH, D3DCOLOR_ARGB(60, 255, 255, 255));
                UiRect(796, 250 + (trackH - trackH * vis / rows) * s_pfTop / (rows - vis), 3, trackH * vis / rows, AccentColor(255));
            }
            DrawFooter("A:Elegir|LB/RB:Pesta\xC3\xB1" "a|B:Atr\xC3\xA1s", NULL);
        }
        else
        {
            UiText(UI_REGULAR, 13, 72, 214, COL_DIM, "Guardar en", UI_LEFT);
            for (k = 0; k < prof_save_rows(); k++)
            {
                const float y = 248 + k * 46;
                const int on = k ? (s_pfMask >> (k - 1)) & 1 : (s_pfMask & PF_LAUNCH) != 0;
                if (k == s_pfRow) DrawSelectRow(64, y - 21, 740, 42);
                prof_check(80, y, on, 1);
                if (!k) UiText(UI_BOLD, 15, 116, y, COL_TEXT, acc.linked ? "LAIKA Launch (cambia la cuenta vinculada)" : "LAIKA Launch (vincular)", UI_LEFT);
                else
                {
                    const AccountCopy &c = s_pfCopy[k - 1];
                    const float w = UiText(UI_BOLD, 15, 116, y, COL_TEXT, c.where, UI_LEFT);
                    if (c.hasProfile) _snprintf(t, sizeof(t) - 1, L("tiene %s: se guarda una copia de seguridad"), c.tag);
                    else _snprintf(t, sizeof(t) - 1, "%s", L("sin perfil"));
                    t[sizeof(t) - 1] = 0;
                    UiText(UI_REGULAR, 13, 116 + w + 12, y, c.hasProfile ? PF_YELLOW : COL_DIM, t, UI_LEFT);
                }
            }
            DrawFooter(s_pfMask ? "A:Marcar|X:Crear perfil|B:Atr\xC3\xA1s" : "A:Marcar|B:Atr\xC3\xA1s", NULL);
        }
        // how it will look
        UiPanel(840, 128, 392, 484, 12);
        UiText(UI_BOLD, 14, 1036, 160, COL_DIM, "As\xC3\xAD se ver\xC3\xA1", UI_CENTER);
        UiShadow(1036 - 70, 250 - 70, 140, 140, 70, 26, D3DCOLOR_ARGB(110, 150, 120, 255));
        LLAvatar(1036, 250, 64, s_pfAvatar, s_pfName[0] ? s_pfName : "?");
        UiText(UI_BOLD, 26, 1036, 350, COL_TEXT, s_pfName[0] ? s_pfName : "-", UI_CENTER);
        _snprintf(t, sizeof(t) - 1, "%s  " UI_CH_MIDDOT "  %s", country[0] ? country : "--", L("Nuevo en LAIKA Online"));
        t[sizeof(t) - 1] = 0;
        UiText(UI_REGULAR, 13, 1036, 380, COL_DIM, t, UI_CENTER);
        UiRect(870, 410, 332, 1, D3DCOLOR_ARGB(60, 255, 255, 255));
        UiCircle(882, 440, 5, COL_GREEN);
        UiText(UI_REGULAR, 13, 896, 440, COL_TEXT, "En LAIKA Launch: tu cabecera y Mi cuenta", UI_LEFT);
        UiCircle(882, 474, 5, COL_GREEN);
        UiText(UI_REGULAR, 13, 896, 474, COL_TEXT, "En LAIKA 64: listo para jugar online", UI_LEFT);
        UiCircle(882, 508, 5, COL_GREEN);
        UiText(UI_REGULAR, 13, 896, 508, COL_TEXT, "El mismo perfil en los dos", UI_LEFT);
        return;
    }

    // the list of copies (and, over it, the copy or the work's window)
    if (!s_pfN)
        UiText(UI_REGULAR, 16, 374, 300, COL_DIM, AccountCopiesScanning() ? "Buscando LAIKA 64 en la consola" UI_CH_ELLIPSIS : "No se encontr\xC3\xB3 LAIKA 64 en esta consola", UI_CENTER);
    else UiText(UI_REGULAR, 14, 48, 140, COL_DIM, "Copias de LAIKA 64 encontradas en esta consola", UI_LEFT);
    for (k = 0; k < s_pfN && k < 5; k++)
    {
        const int i = s_pfSel > 4 ? s_pfSel - 4 + k : k;
        const AccountCopy &c = s_pfCopy[i];
        const float y = 160 + k * 92;
        const int sel = i == s_pfSel, mine = acc.linked && c.hasProfile && !_stricmp(c.tag, acc.name);
        if (sel) UiRoundRect(44, y - 4, 660, 88, 14, 0xFFFFFFFF, 0xFFFFFFFF);
        UiRoundRect(48, y, 652, 80, 12, D3DCOLOR_ARGB(235, 30, 36, 52), D3DCOLOR_ARGB(235, 24, 28, 42));
        if (c.hasProfile) LLAvatar(92, y + 40, 26, c.avatar, c.tag);
        else { UiCircle(92, y + 40, 26, D3DCOLOR_ARGB(255, 60, 64, 80)); UiText(UI_BOLD, 22, 92, y + 40, COL_DIM, "?", UI_CENTER); }
        UiText(UI_BOLD, 19, 134, y + 28, c.hasProfile ? COL_TEXT : COL_DIM, c.hasProfile ? c.tag : "Sin perfil todav\xC3\xAD" "a", UI_LEFT);
        UiText(UI_REGULAR, 13, 134, y + 56, COL_DIM, c.where, UI_LEFT);
        UiCircle(452, y + 40, 5, mine ? COL_GREEN : COL_DIM);
        UiText(UI_BOLD, 13, 464, y + 40, mine ? D3DCOLOR_ARGB(255, 150, 225, 160) : COL_DIM, mine ? "Vinculado a LAIKA Launch" : c.hasProfile ? "Sin vincular" : "Sin perfil", UI_LEFT);
    }
    // the one chosen: what can be done with it
    UiPanel(730, 140, 502, 400, 12);
    if (s_pfN && s_pfCopy[s_pfSel].hasProfile)
    {
        const AccountCopy &c = s_pfCopy[s_pfSel];
        LLAvatar(790, 204, 36, c.avatar, c.tag);
        UiText(UI_BOLD, 24, 842, 192, COL_TEXT, c.tag, UI_LEFT);
        UiText(UI_REGULAR, 14, 842, 220, COL_DIM, c.where, UI_LEFT);
        UiRect(754, 262, 454, 1, D3DCOLOR_ARGB(60, 255, 255, 255));
        prof_key(770, 300, "A", PF_GREEN, "Usar en LAIKA Launch", "Tu nombre y avatar aqu\xC3\xAD, y tus n\xC3\xBAmeros de LAIKA Online");
        if (s_pfN > 1) prof_key(770, 370, "X", PF_BLUE, "Copiar a otra copia de LAIKA 64", "El mismo perfil en las dem\xC3\xA1s carpetas");
        prof_key(770, s_pfN > 1 ? 440.0f : 370.0f, "Y", PF_YELLOW, "Crear un perfil nuevo", "Desde aqu\xC3\xAD, y guardarlo en LAIKA 64");
    }
    else
    {
        UiText(UI_BOLD, 20, 981, 220, COL_TEXT, s_pfN ? "Esta copia no tiene perfil" : "Sin LAIKA 64", UI_CENTER);
        UiText(UI_REGULAR, 14, 981, 252, COL_DIM, "Crea uno aqu\xC3\xAD o copia el de otra carpeta.", UI_CENTER);
        prof_key(770, 330, "Y", PF_YELLOW, "Crear un perfil nuevo", "Desde aqu\xC3\xAD, y guardarlo en LAIKA 64");
    }
    UiText(UI_REGULAR, 12, 754, 520, COL_DIM, "Se busca en Hdd1, Usb0, Usb1 y Usb2", UI_LEFT);

    if (s_pf == PF_COPY)
    {
        const AccountCopy &src = s_pfCopy[s_pfSel];
        int marked = 0;
        UiRect(0, 0, UI_WIDTH, UI_HEIGHT, D3DCOLOR_ARGB(150, 0, 0, 0));
        UiRoundRect(290, 120, 700, 480, 16, D3DCOLOR_ARGB(250, 24, 28, 42), D3DCOLOR_ARGB(250, 20, 23, 34));
        LLAvatar(350, 180, 28, src.avatar, src.tag);
        _snprintf(t, sizeof(t) - 1, L("Pasar %s a:"), src.tag);
        t[sizeof(t) - 1] = 0;
        UiText(UI_BOLD, 22, 396, 170, COL_TEXT, t, UI_LEFT);
        _snprintf(t, sizeof(t) - 1, L("Desde %s"), src.where);
        t[sizeof(t) - 1] = 0;
        UiText(UI_REGULAR, 13, 396, 196, COL_DIM, t, UI_LEFT);
        for (k = 0; k < s_pfN && k < 5; k++)
        {
            const AccountCopy &c = s_pfCopy[k];
            const float y = 250 + k * 50;
            const int self = k == s_pfSel, same = !self && c.hasProfile && !_stricmp(c.tag, src.tag), on = (s_pfMask >> k) & 1;
            marked += on;
            if (k == s_pfRow) DrawSelectRow(312, y - 22, 656, 44);
            prof_check(330, y, on, !self && !same);
            UiText(UI_BOLD, 15, 366, y - 8, self || same ? COL_DIM : COL_TEXT, c.where, UI_LEFT);
            if (self) strcpy(t, L("De aqu\xC3\xAD se copia"));
            else if (c.hasProfile) _snprintf(t, sizeof(t) - 1, L("Ahora: %s"), c.tag);
            else strcpy(t, L("Ahora: sin perfil"));
            t[sizeof(t) - 1] = 0;
            UiText(UI_REGULAR, 12, 366, y + 12, COL_DIM, t, UI_LEFT);
            UiText(UI_REGULAR, 13, 950, y, same || self ? COL_DIM : c.hasProfile ? PF_YELLOW : D3DCOLOR_ARGB(255, 150, 225, 160),
                   self ? "" : same ? "Ya es el mismo" : c.hasProfile ? "Se reemplaza (con copia de seguridad)" : "Se crea", UI_RIGHT);
        }
        UiRoundRect(312, 512, 656, 36, 8, D3DCOLOR_ARGB(40, 220, 160, 40), D3DCOLOR_ARGB(40, 220, 160, 40));
        UiText(UI_REGULAR, 13, 328, 530, D3DCOLOR_ARGB(255, 240, 210, 140), "Es tu cuenta: quien use esa copia de LAIKA 64 jugar\xC3\xA1 online como t\xC3\xBA.", UI_LEFT);
        _snprintf(t, sizeof(t) - 1, marked ? L("A:Marcar|X:Copiar (%d)|B:Cancelar") : "A:Marcar|B:Cancelar", marked);
        t[sizeof(t) - 1] = 0;
        DrawFooter(t, NULL);
        return;
    }
    if (s_pf == PF_WORK)
    {
        char why[32];
        int written = 0;
        const int st = AccountOpState(why, sizeof(why), &written);
        UiRect(0, 0, UI_WIDTH, UI_HEIGHT, D3DCOLOR_ARGB(150, 0, 0, 0));
        UiRoundRect(340, 170, 600, 380, 16, D3DCOLOR_ARGB(250, 24, 28, 42), D3DCOLOR_ARGB(250, 20, 23, 34));
        if (st == OP_WORKING)
        {
            UiText(UI_BOLD, 22, 640, 330, COL_TEXT, s_pfMade ? "Creando el perfil" UI_CH_ELLIPSIS : "Copiando el perfil" UI_CH_ELLIPSIS, UI_CENTER);
            for (k = 0; k < 3; k++) UiCircle(614 + k * 26, 380, 6, (int)(GetTickCount() / 400 % 3) == k ? AccentColor(255) : D3DCOLOR_ARGB(255, 70, 78, 100));
            DrawFooter("", NULL);
            return;
        }
        UiCircle(640, 240, 40, st == OP_DONE ? D3DCOLOR_ARGB(255, 40, 140, 80) : PF_RED);
        if (st == OP_DONE) { UiLine(620, 240, 636, 256, 7, COL_TEXT); UiLine(636, 256, 662, 224, 7, COL_TEXT); }
        else UiText(UI_BOLD, 40, 640, 240, COL_TEXT, "!", UI_CENTER);
        if (st == OP_DONE && s_pfMade) _snprintf(t, sizeof(t) - 1, L("Perfil %s creado"), s_pfName);
        else if (st == OP_DONE) strcpy(t, L("Perfil copiado"));
        else strcpy(t, prof_why(why));
        t[sizeof(t) - 1] = 0;
        UiText(UI_BOLD, 22, 640, 320, COL_TEXT, t, UI_CENTER);
        if (st == OP_DONE)
        {
            float y = 370;
            if (s_pfMade) { UiCircle(430, y, 6, COL_GREEN); UiText(UI_REGULAR, 15, 446, y, COL_TEXT, "Registrado en LAIKA Online", UI_LEFT); y += 36; }
            if (s_pfMade && (s_pfMask & PF_LAUNCH)) { UiCircle(430, y, 6, COL_GREEN); UiText(UI_REGULAR, 15, 446, y, COL_TEXT, "Vinculado a LAIKA Launch", UI_LEFT); y += 36; }
            if (written)
            {
                _snprintf(t, sizeof(t) - 1, written == 1 ? L("Guardado en 1 copia de LAIKA 64") : L("Guardado en %d copias de LAIKA 64"), written);
                t[sizeof(t) - 1] = 0;
                UiCircle(430, y, 6, COL_GREEN);
                UiText(UI_REGULAR, 15, 446, y, COL_TEXT, t, UI_LEFT);
            }
            UiText(UI_REGULAR, 13, 640, 520, COL_DIM, "Abre LAIKA 64 desde esa carpeta y ya entra con este perfil.", UI_CENTER);
        }
        DrawFooter("A:Aceptar", NULL);
        return;
    }
    DrawFooter(s_pfN && s_pfCopy[s_pfSel].hasProfile ? (s_pfN > 1 ? "A:Usar|X:Copiar|Y:Crear|B:Volver" : "A:Usar|Y:Crear|B:Volver") : "Y:Crear|B:Volver", NULL);
}

// ---- LAIKA Online > Cuenta: the LAIKA 64 account LAIKA Launch is linked to ----
static int s_acctOpen;     // the account page shown over the online page
static int s_acctSel;      // not linked: a profile of this console (AccountLocalAt), the last one a code
static int s_acctNew;      // a new code asked: started once the old wait has stopped
static int s_acctUnlink;   // linked: A once more unlinks

static int acct_input(WORD b)
{
    AccountInfo acc;
    int st;
    const int profiles = AccountLocalCount() < 4 ? AccountLocalCount() : 4;
    AccountGet(&acc);
    st = AccountLinkState(NULL, 0, NULL, NULL, 0);
    if ((b & XINPUT_GAMEPAD_X) && st != ACC_WAITING && st != ACC_ASKING && !AccountBusy()) { s_acctUnlink = 0; prof_open(); return 0; }
    if (acc.linked)
    {
        if (b & XINPUT_GAMEPAD_B) { s_acctOpen = 0; s_acctUnlink = 0; return 1; }
        if (b & XINPUT_GAMEPAD_Y) AccountStatsRefresh();
        if (b & XINPUT_GAMEPAD_A)
        {
            if (!s_acctUnlink) s_acctUnlink = 1;
            else { s_acctUnlink = 0; AccountUnlink(); Toast("Cuenta desvinculada"); }
        }
        return 0;
    }
    if (st == ACC_WAITING || st == ACC_ASKING)
    {
        if (b & XINPUT_GAMEPAD_B) { s_acctOpen = 0; return 1; }   // only closes: the code keeps waiting (confirmed meanwhile in LAIKA 64)
        if ((b & XINPUT_GAMEPAD_Y) && st == ACC_WAITING) { AccountLinkCancel(); s_acctNew = 1; }
        return 0;
    }
    if (b & XINPUT_GAMEPAD_B) { s_acctOpen = 0; return 1; }
    if (s_acctSel > profiles) s_acctSel = profiles;
    if ((b & XINPUT_GAMEPAD_DPAD_DOWN) && s_acctSel < profiles) s_acctSel++;
    if ((b & XINPUT_GAMEPAD_DPAD_UP) && s_acctSel > 0) s_acctSel--;
    if (b & XINPUT_GAMEPAD_A)
    {
        if (s_acctSel < profiles) AccountLinkLocal(s_acctSel);
        else s_acctNew = 1;
    }
    return 0;
}

static void acct_card(float y, float h, int sel, const char *title, const char *sub)
{
    if (sel) UiRoundRect(286, y - 4, 708, h + 8, 20, 0xFFFFFFFF, 0xFFFFFFFF);
    UiRoundRect(290, y, 700, h, 18, COL_PANEL2, COL_PANEL2);
    UiText(UI_BOLD, 22, 400, y + h * 0.38f, COL_TEXT, title, UI_LEFT);
    UiText(UI_REGULAR, 15, 400, y + h * 0.7f, COL_DIM, sub, UI_LEFT);
}

static void acct_why(const char *why, char *out, int size)
{
    const char *t = !strcmp(why, "net") ? "No se pudo conectar con LAIKA Online" : !strcmp(why, "busy") ? "Demasiados intentos: espera un rato" :
                    !strcmp(why, "auth") ? "LAIKA 64 de esta consola no tiene una cuenta v\xC3\xA1lida" :
                    !strcmp(why, "noprofile") ? "No hay una cuenta de LAIKA 64 en esta consola" : !strcmp(why, "banned") ? "Esa cuenta est\xC3\xA1 suspendida" :
                    "No se pudo vincular";
    strncpy(out, t, size - 1);
    out[size - 1] = 0;
}

static void acct_draw(void)
{
    AccountInfo acc;
    char tag[24], where[48], code[8], why[64], t[160];
    int avatar = 0, left = 0, st, k;
    const int profiles = AccountLocalCount() < 4 ? AccountLocalCount() : 4;
    if (s_acctNew && !AccountBusy()) { s_acctNew = 0; AccountLinkCode(); }
    AccountGet(&acc);
    st = AccountLinkState(code, sizeof(code), &left, why, sizeof(why));
    if (acc.linked)
    {
        // linked: the player, its numbers, unlink
        static const char *const labels[3] = { "Tiempo jugado", "Juegos", "Posici\xC3\xB3n" };
        char v[3][24];
        LLAvatar(UI_WIDTH * 0.5f, 210, 64, acc.avatar, acc.name);
        UiCircle(UI_WIDTH * 0.5f + 46, 256, 12, COL_BG);
        UiCircle(UI_WIDTH * 0.5f + 46, 256, 9, COL_GREEN);
        _snprintf(t, sizeof(t) - 1, L("Vinculado como %s"), acc.name);
        t[sizeof(t) - 1] = 0;
        UiText(UI_BOLD, 30, UI_WIDTH * 0.5f, 312, COL_TEXT, t, UI_CENTER);
        UiText(UI_REGULAR, 16, UI_WIDTH * 0.5f, 344, COL_DIM, acc.country, UI_CENTER);
        if (acc.minutes >= 0) _snprintf(v[0], sizeof(v[0]) - 1, L("%d h %d min"), acc.minutes / 60, acc.minutes % 60); else strcpy(v[0], "-");
        if (acc.games >= 0) _snprintf(v[1], sizeof(v[1]) - 1, "%d", acc.games); else strcpy(v[1], "-");
        if (acc.rank > 0) _snprintf(v[2], sizeof(v[2]) - 1, "#%d", acc.rank); else strcpy(v[2], "-");
        for (k = 0; k < 3; k++)
        {
            const float x = 300 + k * 232;
            v[k][sizeof(v[k]) - 1] = 0;
            UiRoundRect(x, 384, 216, 84, 14, COL_PANEL2, COL_PANEL2);
            UiText(UI_BOLD, 26, x + 20, 414, AccentColor(255), v[k], UI_LEFT);
            UiText(UI_REGULAR, 14, x + 20, 446, COL_DIM, labels[k], UI_LEFT);
        }
        UiRoundRect(436, 496, 408, 56, 14, 0xFFFFFFFF, 0xFFFFFFFF);
        UiRoundRect(440, 500, 400, 48, 12, s_acctUnlink ? D3DCOLOR_ARGB(255, 230, 90, 80) : COL_PANEL2, s_acctUnlink ? D3DCOLOR_ARGB(255, 230, 90, 80) : COL_PANEL2);
        UiText(UI_BOLD, 17, UI_WIDTH * 0.5f, 524, COL_TEXT, s_acctUnlink ? "Pulsa A otra vez para desvincular" : "Desvincular", UI_CENTER);
        UiText(UI_REGULAR, 13, UI_WIDTH * 0.5f, 584, COL_DIM, "Lo puedes quitar tambi\xC3\xA9n desde LAIKA 64: Online > Perfil > LAIKA Launch", UI_CENTER);
        DrawFooter("A:Desvincular|Y:Actualizar|X:Perfiles de LAIKA 64|B:Volver", NULL);
        return;
    }
    if (st == ACC_WAITING || st == ACC_ASKING || s_acctNew)
    {
        // the code, big; it waits by itself
        UiText(UI_BOLD, 26, UI_WIDTH * 0.5f, 160, COL_TEXT, "Escribe este c\xC3\xB3" "digo en LAIKA 64", UI_CENTER);
        for (k = 0; k < 6; k++)
        {
            const float x = 330 + k * 104 + (k >= 3 ? 30 : 0);
            char d[2] = { st == ACC_WAITING && code[k] ? code[k] : '-', 0 };
            UiRoundRect(x, 210, 90, 120, 16, COL_PANEL2, COL_PANEL2);
            UiText(UI_BOLD, 64, x + 45, 270, COL_TEXT, d, UI_CENTER);
        }
        UiText(UI_BOLD, 18, UI_WIDTH * 0.5f, 392, AccentColor(255), "LAIKA 64  " UI_CH_RCHEVRON "  Online  " UI_CH_RCHEVRON "  Perfil  " UI_CH_RCHEVRON "  LAIKA Launch", UI_CENTER);
        for (k = 0; k < 3; k++)
            UiCircle(UI_WIDTH * 0.5f - 26 + k * 26, 452, 6, (int)(GetTickCount() / 400 % 3) == k ? AccentColor(255) : D3DCOLOR_ARGB(255, 70, 78, 100));
        if (st == ACC_WAITING)
        {
            if (left < 0) left = 0;
            _snprintf(t, sizeof(t) - 1, L("Esperando confirmaci\xC3\xB3n" UI_CH_ELLIPSIS "  caduca en %d:%02d"), left / 60, left % 60);
        }
        else _snprintf(t, sizeof(t) - 1, "Pidiendo un c\xC3\xB3" "digo" UI_CH_ELLIPSIS);
        t[sizeof(t) - 1] = 0;
        UiText(UI_REGULAR, 15, UI_WIDTH * 0.5f, 490, COL_DIM, t, UI_CENTER);
        UiText(UI_REGULAR, 13, UI_WIDTH * 0.5f, 560, COL_DIM, "Puedes cerrar LAIKA Launch, abrir LAIKA 64 en esta consola y volver: el c\xC3\xB3" "digo sigue valiendo.", UI_CENTER);
        DrawFooter("Y:C\xC3\xB3" "digo nuevo|B:Atrás", NULL);
        return;
    }
    // not linked: one of this console's LAIKA 64 profiles in one press (each copy of LAIKA 64 has its own), or a code
    UiText(UI_REGULAR, 34, UI_WIDTH * 0.5f, 140, COL_TEXT, "Tu cuenta de LAIKA 64", UI_CENTER);
    if (st == ACC_FAILED || st == ACC_EXPIRED)
    {
        if (st == ACC_EXPIRED) strcpy(t, "El c\xC3\xB3" "digo caduc\xC3\xB3: pide uno nuevo");
        else acct_why(why, t, sizeof(t));
        UiText(UI_BOLD, 16, UI_WIDTH * 0.5f, 180, D3DCOLOR_ARGB(255, 230, 90, 80), t, UI_CENTER);
    }
    else UiText(UI_REGULAR, 16, UI_WIDTH * 0.5f, 180, COL_DIM, profiles > 1 ? "Elige con qu\xC3\xA9 cuenta vincular LAIKA Launch." :
                "Con ella LAIKA Launch muestra tu perfil y tus n\xC3\xBAmeros de LAIKA Online.", UI_CENTER);
    if (s_acctSel > profiles) s_acctSel = profiles;
    for (k = 0; k <= profiles; k++)
    {
        const float h = profiles > 2 ? 76.0f : 96.0f, y = 220 + k * (h + 10);
        if (k < profiles && AccountLocalAt(k, tag, sizeof(tag), &avatar, where, sizeof(where)))
        {
            _snprintf(t, sizeof(t) - 1, L("LAIKA 64 en %s"), where);
            t[sizeof(t) - 1] = 0;
            acct_card(y, h, s_acctSel == k, tag, t);
            LLAvatar(346, y + h * 0.5f, h * 0.36f, avatar, tag);
        }
        else if (k == profiles)
        {
            acct_card(y, h, s_acctSel == k, "Vincular con un c\xC3\xB3" "digo", "Si tu cuenta est\xC3\xA1 en LAIKA 64 de otra consola");
            UiText(UI_BOLD, 40, 346, y + h * 0.5f, AccentColor(255), "#", UI_CENTER);
        }
    }
    DrawFooter("A:Vincular|X:Perfiles de LAIKA 64|B:Volver", NULL);
}

void OnlineOpenAccount(int profiles)
{
    s_acctOpen = 1;
    s_acctUnlink = 0;
    if (profiles) prof_open();
}

// LAIKA Online's page: its account pages over it, else Social's tabs (ll_social.cpp), the players' list one of them.
int OnlineScreenInput(WORD b)
{
    if (s_profOpen) return prof_input(b);
    if (s_acctOpen) return acct_input(b);
    return SocialScreenInput(b);
}

void OnlineScreenDraw(void)
{
    if (s_profOpen) { prof_draw(); return; }
    if (s_acctOpen) { acct_draw(); return; }
    SocialScreenDraw();
}

// Social's "En línea" tab (proto_enlinea B): the players - their country, what they play and for how long, the hours
// they played, their time to the server - with the rooms and the games on the right. A on a player: a friendship asked,
// or (a friend) a message.
static void online_me(char *me, int size)
{
    AccountInfo acc;
    AccountGet(&acc);
    _snprintf(me, size - 1, "%s", acc.linked ? acc.name : "");
    me[size - 1] = 0;
}

int OnlineTabInput(WORD b)
{
    if (b & XINPUT_GAMEPAD_X) { s_acctOpen = 1; s_acctUnlink = 0; return 0; }
    OnlineGet(&s_on);
    if (b & XINPUT_GAMEPAD_DPAD_DOWN) { if (s_onSel + 1 < s_on.users) s_onSel++; }
    if (b & XINPUT_GAMEPAD_DPAD_UP) { if (s_onSel > 0) s_onSel--; }
    if (b & XINPUT_GAMEPAD_Y) { OnlineRefresh(); Toast("Actualizando" UI_CH_ELLIPSIS); }
    if ((b & XINPUT_GAMEPAD_A) && s_onSel < s_on.users)
    {
        const char *name = s_on.user[s_onSel].name;
        char me[24];
        int fr;
        online_me(me, sizeof(me));
        if (!me[0]) { s_acctOpen = 1; s_acctUnlink = 0; return 0; }   // (not linked: its account first)
        if (!_stricmp(name, me)) return 0;
        fr = SocialFriendState(name);
        if (fr == 1) SocialOpenChat(name);
        else if (!fr) SocialAddFriend(name);
    }
    return 0;
}

// What a player plays, marked before it (xb_game_marks.h, proto_insignias_rojo): LAIKA 64's cube, the Xbox 360's ring of
// light (its plugin told the game), Laika's head for LAIKA Launch itself. The mark's width, 0 with none.
enum { MARK_NONE = -1, MARK_L64 = 0, MARK_X360, MARK_LAUNCH, MARKS };
static int game_mark(const char *status, int plat)
{
    return !status[0] ? MARK_NONE : !strcmp(status, "LAIKA Launch") ? MARK_LAUNCH : plat == 1 ? MARK_X360 : MARK_L64;
}

static float draw_mark(int mark, float x, float cy, float h)
{
    static IDirect3DTexture9 *tex[MARKS];
    static int tried[MARKS], tw[MARKS], th[MARKS];
    static const unsigned char *const png[MARKS] = { s_markCubePng, s_markRingPng, s_markLaikaPng };
    static const unsigned size[MARKS] = { sizeof(s_markCubePng), sizeof(s_markRingPng), sizeof(s_markLaikaPng) };
    float w;
    if (mark < 0 || mark >= MARKS) return 0;
    if (!tried[mark])
    {
        u8 *px = h64_png_decode(png[mark], size[mark], &tw[mark], &th[mark], 128 * 128);
        tried[mark] = 1;
        if (px && LLDevice()) tex[mark] = UiImageCreate(LLDevice(), px, tw[mark], th[mark]);
        free(px);
    }
    if (!tex[mark] || !th[mark]) return 0;
    w = h * tw[mark] / th[mark];
    UiImage(tex[mark], x, cy - h * 0.5f, w, h, 0, D3DCOLOR_ARGB(255, 255, 255, 255));
    return w;
}

// "37 min", "1 h 05 min"
static void online_since(int s, char *out, int size)
{
    const int m = s / 60;
    if (m >= 60) _snprintf(out, size - 1, L("%d h %02d min"), m / 60, m % 60);
    else _snprintf(out, size - 1, L("%d min"), m < 1 ? 1 : m);
    out[size - 1] = 0;
}

#define PL_W 900.0f                 // (proto_salas2 L1-A: the players wide, the rooms and games narrow on the right)
#define PL_R (48 + PL_W - 10)
#define RX (48 + PL_W + 16)
#define RW (UI_WIDTH - 48 - RX)
void OnlineTabDraw(void)
{
    char text[160], me[24];
    int i, first, fr = -1;
    float y;
    const char *act = NULL;
    OnlineGet(&s_on);
    online_me(me, sizeof(me));

    // the players (the counts on their panel's title row: the tabs took the page's)
    UiPanel(48, 140, PL_W, 472, 12);
    UiText(UI_BOLD, 12, 66, 160, COL_DIM, "JUGADORES EN L\xC3\x8D" "NEA", UI_LEFT);
    if (s_on.ok)
    {
        _snprintf(text, sizeof(text) - 1, L("%d en l\xC3\xAD" "nea  " UI_CH_MIDDOT "  %d salas  " UI_CH_MIDDOT "  %d partidas"), s_on.online, s_on.roomCount, s_on.gameCount);
        text[sizeof(text) - 1] = 0;
        UiText(UI_REGULAR, 12, 30 + PL_W, 160, COL_DIM, text, UI_RIGHT);
    }
    else UiText(UI_REGULAR, 12, 30 + PL_W, 160, COL_DIM, "Conectando con LAIKA" UI_CH_ELLIPSIS, UI_RIGHT);
    if (s_onSel >= s_on.users) s_onSel = s_on.users ? s_on.users - 1 : 0;
    first = s_onSel > 6 ? s_onSel - 6 : 0;
    for (i = first, y = 176; i < s_on.users && i < first + 7; i++, y += 61)
    {
        const OnlineUser &u = s_on.user[i];
        const int sel = i == s_onSel, cy = (int)y + 27;
        float nw, cw;
        char line[96];
        UiRoundRect(58, y, PL_W - 20, 54, 8, sel ? D3DCOLOR_ARGB(255, 38, 46, 72) : D3DCOLOR_ARGB(255, 36, 40, 56), sel ? D3DCOLOR_ARGB(255, 38, 46, 72) : D3DCOLOR_ARGB(255, 36, 40, 56));
        if (sel) UiRect(58, y + 9, 4, 36, COL_TEXT);
        LLAvatar(92, (float)cy, 20, u.avatar, u.name);
        UiCircle(106, cy + 14.0f, 6, COL_BG);
        UiCircle(106, cy + 14.0f, 4.5f, COL_GREEN);
        // the name (a premium avatar's pink, as LAIKA 64's), its country as a small tag
        nw = UiText(UI_BOLD, 16, 124, cy - 10.0f, LLAvatarPremium(u.avatar) ? D3DCOLOR_ARGB(255, 255, 120, 205) : COL_TEXT, u.name, UI_LEFT);
        if (u.country[0] && strcmp(u.country, "--") && (cw = LLFlag(u.country, 132 + nw, cy - 10.0f, 13)) > 0) nw += cw + 8;
        else if (u.country[0] && strcmp(u.country, "--"))
        {
            cw = UiTextWidth(UI_BOLD, 10, u.country) + 10;
            UiRoundRect(132 + nw, cy - 18.0f, cw, 16, 4, D3DCOLOR_ARGB(255, 56, 62, 84), D3DCOLOR_ARGB(255, 56, 62, 84));
            UiText(UI_BOLD, 10, 132 + nw + cw * 0.5f, cy - 10.0f, D3DCOLOR_ARGB(255, 205, 210, 225), u.country, UI_CENTER);
            nw += cw + 8;
        }
        if (LLAvatarPremium(u.avatar)) LLPremiumTag(142 + nw, cy - 10.0f, 10);
        // what it plays and for how long
        _snprintf(line, sizeof(line) - 1, "%s", u.status[0] ? u.status : u.inRoom ? L("En una sala") : L("En el lobby"));
        line[sizeof(line) - 1] = 0;
        if (u.playingS > 0)
        {
            char since[32];
            online_since(u.playingS + (int)((GetTickCount() - s_on.at) / 1000), since, sizeof(since));
            strncat(line, "  " UI_CH_MIDDOT "  ", sizeof(line) - strlen(line) - 1);
            strncat(line, since, sizeof(line) - strlen(line) - 1);
        }
        {
            // its mark first: the cube, the ring of light, Laika
            const float mw = draw_mark(game_mark(u.status, u.plat), 124, cy + 11.0f, 18), tx = mw > 0 ? 124 + mw + 6 : 124;
            UiTextFit(UI_REGULAR, 12, PL_W - 250 - (tx - 124), line, text, sizeof(text));
            UiText(UI_REGULAR, 12, tx, cy + 11.0f, u.status[0] ? COL_PLAYING : COL_DIM, text, UI_LEFT);
        }
        // the hours played (LAIKA 64's), the time to the server as a pill: green, yellow, red
        if (u.minutes >= 0)
        {
            _snprintf(text, sizeof(text) - 1, L("%d h"), u.minutes / 60);
            text[sizeof(text) - 1] = 0;
            UiText(UI_BOLD, 14, PL_R - 76, cy - 9.0f, COL_TEXT, text, UI_RIGHT);
            UiText(UI_REGULAR, 11, PL_R - 76, cy + 10.0f, COL_DIM, "jugadas", UI_RIGHT);
        }
        UiRoundRect(PL_R - 66, cy - 12.0f, 56, 24, 12, D3DCOLOR_ARGB(255, 24, 26, 34), D3DCOLOR_ARGB(255, 24, 26, 34));
        if (u.ms > 0)
        {
            _snprintf(text, sizeof(text) - 1, "%d", u.ms);
            text[sizeof(text) - 1] = 0;
            UiText(UI_BOLD, 13, PL_R - 38, (float)cy, u.ms < 80 ? D3DCOLOR_ARGB(255, 90, 220, 90) : u.ms < 150 ? D3DCOLOR_ARGB(255, 240, 200, 60) : D3DCOLOR_ARGB(255, 235, 90, 80),
                   text, UI_CENTER);
        }
        else UiText(UI_BOLD, 13, PL_R - 38, (float)cy, COL_DIM, "-", UI_CENTER);
    }
    if (!s_on.users) UiText(UI_REGULAR, 15, 48 + PL_W * 0.5f, 370, COL_DIM, s_on.ok ? "Nadie conectado ahora" : "Sin datos todav\xC3\xAD" "a", UI_CENTER);

    // the rooms and the games: one narrow panel, the rooms above, the games under a line (two lines each)
    UiPanel(RX, 140, RW, 472, 12);
    UiText(UI_BOLD, 11, RX + 16, 160, COL_DIM, "SALAS ABIERTAS", UI_LEFT);
    _snprintf(text, sizeof(text) - 1, "%d", s_on.rooms);
    text[sizeof(text) - 1] = 0;
    UiText(UI_BOLD, 11, RX + RW - 16, 160, COL_DIM, text, UI_RIGHT);
    for (i = 0, y = 176; i < s_on.rooms && i < 3; i++, y += 50)
    {
        const OnlineRoom &r = s_on.room[i];
        UiRoundRect(RX + 10, y, RW - 20, 44, 7, COL_PANEL2, COL_PANEL2);
        UiTextFit(UI_BOLD, 13, RW - 110, r.name[0] ? r.name : r.host, text, sizeof(text));
        UiText(UI_BOLD, 13, RX + 22, y + 14, COL_TEXT, text, UI_LEFT);
        UiTextFit(UI_REGULAR, 11, RW - 90, r.game, text, sizeof(text));
        UiText(UI_REGULAR, 11, RX + 22, y + 31, COL_DIM, text, UI_LEFT);
        UiText(UI_BOLD, 11, RX + RW - 22, y + 14, r.locked ? D3DCOLOR_ARGB(255, 251, 192, 45) : D3DCOLOR_ARGB(255, 100, 210, 140), r.locked ? "Con clave" : "Abierta", UI_RIGHT);
        _snprintf(text, sizeof(text) - 1, "%d/%d", r.players, r.size);
        text[sizeof(text) - 1] = 0;
        UiText(UI_BOLD, 12, RX + RW - 22, y + 31, COL_TEXT, text, UI_RIGHT);
    }
    if (!s_on.rooms) UiText(UI_REGULAR, 12, RX + RW * 0.5f, 220, COL_DIM, "No hay salas abiertas", UI_CENTER);
    y = (float)(s_on.rooms > 3 ? 3 : s_on.rooms < 1 ? 1 : s_on.rooms) * 50 + 186;
    UiRect(RX + 16, y, RW - 32, 1, D3DCOLOR_ARGB(40, 255, 255, 255));
    y += 20;
    UiText(UI_BOLD, 11, RX + 16, y, COL_DIM, "PARTIDAS EN CURSO", UI_LEFT);
    _snprintf(text, sizeof(text) - 1, "%d", s_on.games);
    text[sizeof(text) - 1] = 0;
    UiText(UI_BOLD, 11, RX + RW - 16, y, COL_DIM, text, UI_RIGHT);
    y += 16;
    for (i = 0; i < s_on.games && i < 4 && y + 44 < 600; i++, y += 50)
    {
        const OnlineGame &g = s_on.game[i];
        UiRoundRect(RX + 10, y, RW - 20, 44, 7, COL_PANEL2, COL_PANEL2);
        UiTextFit(UI_BOLD, 13, RW - 100, g.game, text, sizeof(text));
        UiText(UI_BOLD, 13, RX + 22, y + 14, COL_TEXT, text, UI_LEFT);
        UiTextFit(UI_REGULAR, 11, RW - 100, g.players, text, sizeof(text));
        UiText(UI_REGULAR, 11, RX + 22, y + 31, COL_DIM, text, UI_LEFT);
        format_clock(g.seconds + (int)((GetTickCount() - s_on.at) / 1000), text, sizeof(text));
        UiCircle(RX + RW - 30 - UiTextWidth(UI_BOLD, 12, text), y + 22, 4, COL_GREEN);
        UiText(UI_BOLD, 12, RX + RW - 22, y + 22, COL_TEXT, text, UI_RIGHT);
    }
    if (!s_on.games) UiText(UI_REGULAR, 12, RX + RW * 0.5f, y + 24, COL_DIM, "Nadie est\xC3\xA1 jugando en l\xC3\xAD" "nea", UI_CENTER);

    // A's action for the player chosen: a friendship asked, or a message to a friend (none on oneself)
    if (s_onSel < s_on.users)
    {
        const char *name = s_on.user[s_onSel].name;
        if (!me[0]) act = "Vincular cuenta";
        else if (_stricmp(name, me))
        {
            fr = SocialFriendState(name);
            act = fr == 1 ? "Enviar mensaje" : fr == 2 ? NULL : "A\xC3\xB1" "adir amigo";
        }
        if (fr == 2) UiText(UI_REGULAR, 12, RX + RW * 0.5f, 590, COL_DIM, "Solicitud de amistad enviada", UI_CENTER);
    }
    if (act)
    {
        char foot[160];
        _snprintf(foot, sizeof(foot) - 1, "A:%s|X:Mi cuenta|Y:Actualizar|LB/RB:Secci\xC3\xB3n|B:Atr\xC3\xA1s", L(act));
        foot[sizeof(foot) - 1] = 0;
        DrawFooter(foot, "Se actualiza cada 30 s");
    }
    else DrawFooter("X:Mi cuenta|Y:Actualizar|LB/RB:Secci\xC3\xB3n|B:Atr\xC3\xA1s", "Se actualiza cada 30 s");
}

#undef PL_W
#undef PL_R
#undef RX
#undef RW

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

static char s_filesVideo[300];   // the video A opened (FilesScreenInput's 2)
const char *FilesVideo(void) { return s_filesVideo; }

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
    {
        // LT the left panel, RT the right one (each press once)
        static int held;
        XINPUT_STATE st;
        int now = 0;
        if (XInputGetState(0, &st) == ERROR_SUCCESS) now = (st.Gamepad.bLeftTrigger > 128 ? 1 : 0) | (st.Gamepad.bRightTrigger > 128 ? 2 : 0);
        if ((now & 1) && !(held & 1)) s_active = 0;
        if ((now & 2) && !(held & 2)) s_active = 1;
        held = now;
        p = &s_pane[s_active];
    }
    if (b & XINPUT_GAMEPAD_DPAD_DOWN) { if (p->sel + 1 < (int)p->items.size()) p->sel++; }
    if (b & XINPUT_GAMEPAD_DPAD_UP) { if (p->sel > 0) p->sel--; }
    if (b & XINPUT_GAMEPAD_A)
    {
        if (!PaneEnter(p) && !p->items.empty() && !p->items[p->sel].dir)
        {
            char path[300];
            PanePath(p, p->sel, path, sizeof(path));
            if ((strlen(path) > 4 && !_stricmp(path + strlen(path) - 4, ".xex")) || IsPackage(path))
            {
                xb_audio_ui_sound(XB_SFX_LAUNCH);
                UiImageFlush(LLDevice());
                LaunchImage(path);
                Toast("No se pudo iniciar");
            }
            else if (HubIsVideo(path))
            {
                // a video: Ver y escuchar's player (B comes back here)
                strncpy(s_filesVideo, path, sizeof(s_filesVideo) - 1);
                s_filesVideo[sizeof(s_filesVideo) - 1] = 0;
                return 2;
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
        _snprintf(text, sizeof(text) - 1, L("FTP activo  ftp://%s  " UI_CH_MIDDOT "  xbox / xbox"), FtpAddress());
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
            _snprintf(text, sizeof(text) - 1, L("%s libres"), fr);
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
        _snprintf(text, sizeof(text) - 1, "%s %s  " UI_CH_MIDDOT "  %d %%", js.op == JOB_DELETE ? L("Borrando") : js.op == JOB_MOVE ? L("Moviendo") : L("Copiando"),
                  js.current, (int)(f * 100));
        text[sizeof(text) - 1] = 0;
    }
    else if (marked_count(&s_pane[s_active]))
    {
        _snprintf(text, sizeof(text) - 1, L("%d marcados"), marked_count(&s_pane[s_active]));
        text[sizeof(text) - 1] = 0;
    }
    DrawFooter("A:Abrir|X:Acciones|Y:Marcar|LT/RT:Panel|B:Atr\xC3\xA1s", text);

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
        if (n) _snprintf(text, sizeof(text) - 1, L("\xC2\xBF" "Borrar %d elementos?"), n);
        else _snprintf(text, sizeof(text) - 1, L("\xC2\xBF" "Borrar %s?"), s_pane[s_active].items.empty() ? "" : s_pane[s_active].items[s_pane[s_active].sel].name.c_str());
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
    "Fondo de cada juego", "Bajar fanart y capturas", "Oscurecer", "Movimiento lento (Ken Burns)", "Cambiar de imagen cada",
    "Fondo animado encima", "Transici\xC3\xB3n", "Si no tiene fanart",
    "Fondo animado", "Color 1", "Color 2", "Color 3", "Velocidad del fondo",
    "M\xC3\xBAsica", "Pista", "Volumen de la m\xC3\xBAsica", "Siguiente pista",
    "Sonidos del men\xC3\xBA", "Estilo de sonidos", "Volumen de los sonidos",
    "Resoluci\xC3\xB3n de la interfaz", "Tama\xC3\xB1o de la interfaz", "Estilo del men\xC3\xBA START",
    "Ancho de bordes", "Color de acento", "Opacidad de bordes", "Opacidad de paneles", "Color de paneles", "Esquinas", "Fuente",
    "Jugadores en l\xC3\xAD" "nea arriba", "Clima junto al reloj", "Temperaturas", "Aviso de temperatura", "Unidad de temperatura", "Salvapantallas",
    "Avisar de salas nuevas", "Avisar de partidas", "Avisar de jugadores conectados",
    "Estilo del inicio", "Servidor FTP", "Usuario del FTP", "Contrase\xC3\xB1" "a del FTP", "Puerto del FTP",
    "Idioma", "Orden",
    "Avisos en juegos", "Invitaciones a salas", "Mensajes", "Amigos que se conectan",
    "Temperaturas en la gu\xC3\xAD" "a", "LAIKA Online en la gu\xC3\xAD" "a", "Cargar con cualquier dash",
    "Desenfoque",
};
// Each row's LAIKA 64 icon (ll_icons.h).
static const unsigned char s_rowIcons[ROW_COUNT] = {
    UI_ICON_GLOBE, UI_ICON_GLOBE, UI_ICON_INFO, UI_ICON_LAYOUT, UI_ICON_CHAT, UI_ICON_PLAY,
    UI_ICON_FRAME, UI_ICON_HD, UI_ICON_SUN, UI_ICON_ARROWS_H, UI_ICON_CLOCK, UI_ICON_TEXTURE, UI_ICON_SMOOTH, UI_ICON_FRAME,
    UI_ICON_TEXTURE, UI_ICON_PALETTE, UI_ICON_PALETTE, UI_ICON_PALETTE, UI_ICON_CLOCK,
    UI_ICON_MUSIC, UI_ICON_LIST, UI_ICON_SPEAKERS, UI_ICON_PLAY,
    UI_ICON_SOUND, UI_ICON_SLIDERS, UI_ICON_SPEAKERS,
    UI_ICON_HD, UI_ICON_STRETCH, UI_ICON_LAYOUT,
    UI_ICON_FRAME, UI_ICON_PALETTE, UI_ICON_EYE, UI_ICON_EYE, UI_ICON_PALETTE, UI_ICON_LAYOUT, UI_ICON_INTERFACE, UI_ICON_FRIENDS, UI_ICON_SUN, UI_ICON_CHART,
    UI_ICON_POWER, UI_ICON_SLIDERS, UI_ICON_CLOCK,
    UI_ICON_FRIENDS, UI_ICON_PLAY, UI_ICON_PERSON,
    UI_ICON_LAYOUT, UI_ICON_SAVE, UI_ICON_PERSON, UI_ICON_EYE, UI_ICON_GLOBE,
    UI_ICON_GLOBE, UI_ICON_LIST,
    UI_ICON_CHAT, UI_ICON_FRIENDS, UI_ICON_CHAT, UI_ICON_PERSON,
    UI_ICON_CHART, UI_ICON_GLOBE, UI_ICON_SLIDERS,
    UI_ICON_BLUR,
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
    "Un movimiento lento de acercamiento y desplazamiento sobre la imagen de fondo.",   // ROW_KENBURNS
    "Cada cu\xC3\xA1nto pasa a la siguiente imagen del juego (fanart y capturas). No cambiar deja una sola.",   // ROW_BGCYCLE
    "El fondo animado de LAUNCH dibujado por encima de la imagen del juego.",   // ROW_FXOVER
    "C\xC3\xB3mo se pasa de un fondo a otro al cambiar de juego.",   // ROW_BGTRANS
    "Qu\xC3\xA9 se ve si el juego no tiene fanart: un degradado con los colores de su portada, o nada (el fondo animado).",   // ROW_BGFALLBACK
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
    "C\xC3\xB3mo se ve la pantalla al abrir LAUNCH: Saludo, Reloj, Lista, Canales o Mosaico. Tambi\xC3\xA9n se cambia con BACK en el inicio.",   // ROW_HOMESTYLE
    "El servidor FTP de LAUNCH, para copiar juegos y archivos desde el PC (FileZilla, el explorador de Windows).",   // ROW_FTP
    "El usuario que pide el FTP. A para escribirlo.",   // ROW_FTPUSER
    "La contrase\xC3\xB1" "a que pide el FTP (puede quedar vac\xC3\xAD" "a). A para escribirla.",   // ROW_FTPPASS
    "El puerto del FTP: el 21 es el de siempre. Izquierda y derecha pasan por los habituales; A para escribir otro.",   // ROW_FTPPORT
    "El idioma de LAUNCH. Autom\xC3\xA1tico usa el de la consola.",   // ROW_LANG
    "En qu\xC3\xA9 orden suenan las pistas: en orden, aleatoria o repitiendo siempre la misma.",   // ROW_MUSICORDER
    "Los avisos de LAIKA dentro de los juegos y con otros dash (el plugin de LAUNCH). Usa una conexi\xC3\xB3n ligera con el servidor.",   // ROW_GNOTICE
    "Avisar cuando alguien te invita a una sala de LAIKA 64: qui\xC3\xA9n, el juego y la sala.",   // ROW_GINVITE
    "Avisar de los mensajes que te mandan en LAIKA 64.",   // ROW_GMSG
    "Avisar cuando un amigo entra en LAIKA Online.",   // ROW_GFRIEND
    "Las temperaturas de la consola (CPU, GPU, RAM y chasis) en la gu\xC3\xAD" "a de Xbox, en C y F.",   // ROW_PGTEMPS
    "El bot\xC3\xB3n LAIKA Online en la gu\xC3\xAD" "a de Xbox, con los jugadores en l\xC3\xAD" "nea.",   // ROW_PGONLINE
    "A\xC3\xB1" "ade el plugin a launch.ini de DashLaunch: se carga al encender, tambi\xC3\xA9n con Aurora o FSD. Se aplica al reiniciar.",   // ROW_PANYDASH
    "Desenfoca la imagen de fondo para que no distraiga de las portadas.",   // ROW_BGBLUR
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
    g_settings.musicMode = g_settings.musicOrder = XB_MUSIC_TRACK;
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
    case ROW_MUSIC: s->musicMode = s->musicMode == XB_MUSIC_OFF ? s->musicOrder : XB_MUSIC_OFF; break;
    case ROW_MUSICORDER:
        s->musicOrder = step(s->musicOrder, dir, 0, XB_MUSIC_TRACK);
        if (s->musicOrder == XB_MUSIC_TRACK && !s->musicTrack[0] && xb_audio_music_now()[0])
        {
            strncpy(s->musicTrack, xb_audio_music_now(), sizeof(s->musicTrack) - 1);
            s->musicTrack[sizeof(s->musicTrack) - 1] = 0;
        }
        s->musicMode = s->musicOrder;   // (changing the order turns it on)
        break;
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
    case ROW_GNOTICE: s->gameNotices = !s->gameNotices; break;
    case ROW_GINVITE: s->gameInvites = !s->gameInvites; break;
    case ROW_GMSG: s->gameMsgs = !s->gameMsgs; break;
    case ROW_GFRIEND: s->gameFriends = !s->gameFriends; break;
    case ROW_PGTEMPS: s->plugTemps = !s->plugTemps; break;
    case ROW_PGONLINE: s->plugOnline = !s->plugOnline; break;
    case ROW_PANYDASH: PluginAnyDashSet(!PluginAnyDash()); return;   // (launch.ini, not a setting of LAUNCH's)
    case ROW_HOMESTYLE: s->homeStyle = step(s->homeStyle, dir, 0, HOME_COUNT - 1); break;
    case ROW_LANG:
        // automatic (the console's), then each language; shown at once
        s->lang = s->lang + dir < -1 ? LANG_COUNT - 1 : s->lang + dir >= LANG_COUNT ? -1 : s->lang + dir;
        LangSet(s->lang >= 0 ? s->lang : LangFromConsole());
        break;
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
    static const char *const music[] = { "En orden", "Aleatoria", "Repetir una pista", "Apagada" };
    static const char *const styles[] = { "Cristal", "Suave", "Retro", "Digital" };
    static const char *const rounds[] = { "Rectas", "Suaves", "Redondas", "Muy redondas" };
    const Settings *s = &g_settings;
    *swatch = -1;
    out[0] = 0;
    switch (row)
    {
    case ROW_REGION:
        if (s->coverRegion == REGION_AUTO) _snprintf(out, size - 1, L("Autom\xC3\xA1tica (%s)"), SsRegionName(SsConsoleRegion()));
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
    case ROW_FALLBACK: _snprintf(out, size - 1, "%s", s->regionFallback ? L("Usar XboxUnity") : L("Usar otra regi\xC3\xB3n")); break;
    case ROW_TRANSDESC: _snprintf(out, size - 1, "%s", s->descTranslate ? L("S\xC3\xAD (si hay en tu idioma)") : L("No (en ingl\xC3\xA9s)")); break;
    case ROW_DISC: _snprintf(out, size - 1, "%s", s->discAction == DISC_PLAY ? L("Jugar directo") : s->discAction == DISC_NOTHING ? L("Nada") : L("Preguntar")); break;
    case ROW_GAMEBG:
    {
        static const char *const bgs[GAMEBG_COUNT] = { "No (fondo animado)", "Fanart si hay", "Portada difuminada" };
        _snprintf(out, size - 1, "%s", bgs[s->gameBg]);
        break;
    }
    case ROW_EXTRAS: _snprintf(out, size - 1, "%s", s->extras ? L("S\xC3\xAD") : L("No")); break;
    case ROW_BGDIM: _snprintf(out, size - 1, "%d %%", s->bgDim); break;
    case ROW_BGBLUR: _snprintf(out, size - 1, "%s", s->bgBlur == 0 ? L("No") : s->bgBlur == 1 ? L("Suave") : L("Fuerte")); break;
    case ROW_KENBURNS: _snprintf(out, size - 1, "%s", s->kenBurns ? L("S\xC3\xAD") : L("No")); break;
    case ROW_BGCYCLE:
        if (s->bgCycle) _snprintf(out, size - 1, L("%d s (fanart y capturas)"), s->bgCycle);
        else _snprintf(out, size - 1, "No cambiar");
        break;
    case ROW_FXOVER: _snprintf(out, size - 1, "%s", s->fxOver == 0 ? L("No") : s->fxOver == 1 ? L("S\xC3\xAD, suave") : L("S\xC3\xAD")); break;
    case ROW_BGTRANS: _snprintf(out, size - 1, "%s", s->bgTransition == 0 ? L("Fundido") : s->bgTransition == 1 ? L("Fundido r\xC3\xA1pido") : L("Corte")); break;
    case ROW_BGFALLBACK: _snprintf(out, size - 1, "%s", s->bgFallback ? L("Degradado de su portada") : L("Nada")); break;
    case ROW_FX: _snprintf(out, size - 1, "%s", FxName(s->bgEffect)); break;
    case ROW_FXC1: case ROW_FXC2: case ROW_FXC3:
        if (s->fxColor[row - ROW_FXC1]) *swatch = s->fxColor[row - ROW_FXC1];
        else _snprintf(out, size - 1, "%s", row == ROW_FXC1 ? L("Los suyos") : L("Ninguno"));
        break;
    case ROW_FXSPEED: _snprintf(out, size - 1, "%d %%", s->fxSpeed); break;
    case ROW_MUSIC: _snprintf(out, size - 1, "%s", s->musicMode != XB_MUSIC_OFF ? L("S\xC3\xAD") : L("No")); break;
    case ROW_MUSICORDER: _snprintf(out, size - 1, "%s", L(music[s->musicOrder])); break;
    case ROW_TRACK:
        _snprintf(out, size - 1, "%s", s->musicMode == XB_MUSIC_TRACK && s->musicTrack[0] ? s->musicTrack : xb_audio_music_now()[0] ? xb_audio_music_now() : "-");
        break;
    case ROW_MUSICVOL: _snprintf(out, size - 1, "%d %%", s->musicVolume); break;
    case ROW_SKIP: _snprintf(out, size - 1, "%s", UI_CH_LCHEVRON " " UI_CH_RCHEVRON); break;
    case ROW_SFX: _snprintf(out, size - 1, "%s", s->sfxOn ? L("S\xC3\xAD") : L("No")); break;
    case ROW_SFXSTYLE: _snprintf(out, size - 1, "%s", L(styles[s->sfxStyle])); break;
    case ROW_SFXVOL: _snprintf(out, size - 1, "%d %%", s->sfxVolume); break;
    case ROW_UIRES:
    {
        static const char *const res[UIRES_COUNT] = { "480p (TV antigua)", "720p (normal)", "1080p (n\xC3\xADtida)" };
        _snprintf(out, size - 1, "%s", L(res[s->uiRes]));
        break;
    }
    case ROW_UIZOOM: _snprintf(out, size - 1, "%d %%", s->uiZoom); break;
    case ROW_MENUSTYLE: _snprintf(out, size - 1, "%s", s->menuStyle == MENUSTYLE_ROW ? L("Fila con explicaci\xC3\xB3n") : L("Mosaico grande")); break;
    case ROW_BWIDTH: if (s->borderWidth) _snprintf(out, size - 1, L("%d px"), s->borderWidth); else _snprintf(out, size - 1, "Sin borde"); break;
    case ROW_BCOLOR: if (s->borderColor) *swatch = s->borderColor; else _snprintf(out, size - 1, "Azul LAIKA"); break;
    case ROW_BOPACITY: _snprintf(out, size - 1, "%d %%", s->borderOpacity); break;
    case ROW_POPACITY: _snprintf(out, size - 1, "%d %%", s->panelOpacity); break;
    case ROW_PCOLOR: if (s->panelColor) *swatch = s->panelColor; else _snprintf(out, size - 1, "El de la interfaz"); break;
    case ROW_PROUND: _snprintf(out, size - 1, "%s", rounds[s->panelRound]); break;
    case ROW_FONT: _snprintf(out, size - 1, "%s", UiFontName(s->font)); break;
    case ROW_BAND: _snprintf(out, size - 1, "%s", s->onlineBand ? L("S\xC3\xAD") : L("No")); break;
    case ROW_WEATHER: _snprintf(out, size - 1, "%s", s->weatherChip ? L("S\xC3\xAD") : L("No")); break;
    case ROW_TEMPS: _snprintf(out, size - 1, "%s", s->temps == TEMPS_OFF ? L("Apagadas") : s->temps == TEMPS_CPU_GPU ? L("CPU y GPU") : L("CPU, GPU y RAM")); break;
    case ROW_TEMPWARN:
        if (s->tempUnit) _snprintf(out, size - 1, L("%d grados F"), s->tempWarn * 9 / 5 + 32);
        else _snprintf(out, size - 1, L("%d grados C"), s->tempWarn);
        break;
    case ROW_TEMPUNIT: _snprintf(out, size - 1, "%s", s->tempUnit ? L("Fahrenheit (F)") : L("Celsius (C)")); break;
    case ROW_SAVER: if (s->saverMinutes) _snprintf(out, size - 1, L("A los %d min"), s->saverMinutes); else _snprintf(out, size - 1, "Nunca"); break;
    case ROW_NROOMS: _snprintf(out, size - 1, "%s", s->noticeRooms ? L("S\xC3\xAD") : L("No")); break;
    case ROW_NGAMES: _snprintf(out, size - 1, "%s", s->noticeGames ? L("S\xC3\xAD") : L("No")); break;
    case ROW_NPLAYERS: _snprintf(out, size - 1, "%s", s->noticePlayers ? L("S\xC3\xAD") : L("No")); break;
    case ROW_GNOTICE: _snprintf(out, size - 1, "%s", s->gameNotices ? L("S\xC3\xAD") : L("No")); break;
    case ROW_GINVITE: _snprintf(out, size - 1, "%s", s->gameInvites ? L("S\xC3\xAD") : L("No")); break;
    case ROW_GMSG: _snprintf(out, size - 1, "%s", s->gameMsgs ? L("S\xC3\xAD") : L("No")); break;
    case ROW_GFRIEND: _snprintf(out, size - 1, "%s", s->gameFriends ? L("S\xC3\xAD") : L("No")); break;
    case ROW_PGTEMPS: _snprintf(out, size - 1, "%s", s->plugTemps ? L("S\xC3\xAD") : L("No")); break;
    case ROW_PGONLINE: _snprintf(out, size - 1, "%s", s->plugOnline ? L("S\xC3\xAD") : L("No")); break;
    case ROW_PANYDASH: _snprintf(out, size - 1, "%s", PluginAnyDash() ? L("S\xC3\xAD") : L("No")); break;
    case ROW_LANG:
        if (s->lang >= 0) _snprintf(out, size - 1, "%s", LangName(s->lang));
        else _snprintf(out, size - 1, L("Autom\xC3\xA1tico (%s)"), LangName(LangFromConsole()));
        break;
    case ROW_HOMESTYLE:
    {
        static const char *const st[HOME_COUNT] = { "Saludo", "Reloj", "Lista", "Canales", "Mosaico", "Xbox 360" };
        _snprintf(out, size - 1, "%s", L(st[s->homeStyle]));
        break;
    }
    case ROW_FTP: _snprintf(out, size - 1, "%s", s->ftpOn ? L("Encendido") : L("Apagado")); break;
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

int SettingsRowSwitch(int row)
{
    const Settings *s = &g_settings;
    switch (row)
    {
    case ROW_MUSIC: return s->musicMode != XB_MUSIC_OFF;
    case ROW_SFX: return s->sfxOn;
    case ROW_EXTRAS: return s->extras;
    case ROW_KENBURNS: return s->kenBurns;
    case ROW_BAND: return s->onlineBand;
    case ROW_WEATHER: return s->weatherChip;
    case ROW_NROOMS: return s->noticeRooms;
    case ROW_NGAMES: return s->noticeGames;
    case ROW_NPLAYERS: return s->noticePlayers;
    case ROW_GNOTICE: return s->gameNotices;
    case ROW_GINVITE: return s->gameInvites;
    case ROW_GMSG: return s->gameMsgs;
    case ROW_GFRIEND: return s->gameFriends;
    case ROW_PGTEMPS: return s->plugTemps;
    case ROW_PGONLINE: return s->plugOnline;
    case ROW_PANYDASH: return PluginAnyDash();
    case ROW_FTP: return s->ftpOn;
    }
    return -1;
}

int SettingsRowBar(int row, float *level)
{
    const Settings *s = &g_settings;
    switch (row)
    {
    case ROW_BGDIM: *level = s->bgDim / 90.0f; return 1;
    case ROW_FXSPEED: *level = s->fxSpeed / 300.0f; return 1;
    case ROW_MUSICVOL: *level = s->musicVolume / 100.0f; return 1;
    case ROW_SFXVOL: *level = s->sfxVolume / 100.0f; return 1;
    case ROW_BOPACITY: *level = s->borderOpacity / 100.0f; return 1;
    case ROW_POPACITY: *level = s->panelOpacity / 100.0f; return 1;
    }
    *level = 0;
    return 0;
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
