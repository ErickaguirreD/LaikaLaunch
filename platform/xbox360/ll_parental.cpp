// LAIKA Launch - parental control (see ll_parental.h).
#include <xtl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>

#include "../../core/common/h64_log.h"
#include "ll_common.h"
#include "ll_lang.h"
#include "ll_parental.h"
#include "xb_audio.h"

#define PARENTAL_FILE "game:\\data\\parental.txt"
#define PIN_TRIES 5             // wrong PINs in a row before a wait
#define PIN_WAIT_MS 30000

static ParentalCfg s_cfg;
static std::vector<std::string> s_locked;   // the locked games' paths

void ParentalLoad(void)
{
    char line[400];
    FILE *f;
    memset(&s_cfg, 0, sizeof(s_cfg));
    s_cfg.play = PLAY_PIN_LOCKED;
    s_cfg.settings = s_cfg.hidden = 1;
    s_locked.clear();
    if ((f = fopen(PARENTAL_FILE, "r")) == NULL) return;
    while (fgets(line, sizeof(line), f))
    {
        char *eq;
        line[strcspn(line, "\r\n")] = 0;
        if ((eq = strchr(line, '=')) == NULL) continue;
        *eq++ = 0;
        if (!strcmp(line, "on")) s_cfg.on = atoi(eq) != 0;
        else if (!strcmp(line, "pin")) { strncpy(s_cfg.pin, eq, sizeof(s_cfg.pin) - 1); s_cfg.pin[sizeof(s_cfg.pin) - 1] = 0; }
        else if (!strcmp(line, "play")) s_cfg.play = atoi(eq);
        else if (!strcmp(line, "settings")) s_cfg.settings = atoi(eq) != 0;
        else if (!strcmp(line, "hidden")) s_cfg.hidden = atoi(eq) != 0;
        else if (!strcmp(line, "exit")) s_cfg.exit = atoi(eq) != 0;
        else if (!strcmp(line, "lock") && eq[0]) s_locked.push_back(eq);
    }
    fclose(f);
    if (s_cfg.play < 0 || s_cfg.play >= PLAY_PIN_COUNT) s_cfg.play = PLAY_PIN_LOCKED;
    if (strlen(s_cfg.pin) != 4) { s_cfg.pin[0] = 0; s_cfg.on = 0; }   // (no PIN: nothing can be asked)
}

void ParentalSave(void)
{
    FILE *f;
    size_t k;
    CreateDirectoryA("game:\\data", NULL);
    if ((f = fopen(PARENTAL_FILE ".new", "w")) == NULL) return;
    fprintf(f, "on=%d\npin=%s\nplay=%d\nsettings=%d\nhidden=%d\nexit=%d\n", s_cfg.on, s_cfg.pin, s_cfg.play, s_cfg.settings, s_cfg.hidden, s_cfg.exit);
    for (k = 0; k < s_locked.size(); k++) fprintf(f, "lock=%s\n", s_locked[k].c_str());
    fclose(f);
    DeleteFileA(PARENTAL_FILE);
    MoveFileA(PARENTAL_FILE ".new", PARENTAL_FILE);
}

ParentalCfg *ParentalGet(void) { return &s_cfg; }

int ParentalLocked(const char *path)
{
    size_t k;
    for (k = 0; k < s_locked.size(); k++)
        if (!_stricmp(s_locked[k].c_str(), path)) return 1;
    return 0;
}

void ParentalSetLocked(const char *path, int on)
{
    size_t k;
    for (k = 0; k < s_locked.size(); k++)
        if (!_stricmp(s_locked[k].c_str(), path)) { if (!on) s_locked.erase(s_locked.begin() + k); ParentalSave(); return; }
    if (on) s_locked.push_back(path);
    ParentalSave();
}

int ParentalLockedCount(void) { return (int)s_locked.size(); }

int ParentalNeeds(int what, const char *path)
{
    if (!s_cfg.on || !s_cfg.pin[0]) return 0;
    switch (what)
    {
    case PA_PLAY: return s_cfg.play == PLAY_PIN_ALL || (s_cfg.play == PLAY_PIN_LOCKED && path && ParentalLocked(path));
    case PA_SETTINGS: return s_cfg.settings;
    case PA_HIDDEN: return s_cfg.hidden;
    case PA_EXIT: return s_cfg.exit;
    }
    return 1;
}

void ParentalLockIcon(float cx, float cy, float s, D3DCOLOR col)
{
    // the shackle (a ring whose foot the body hides), then the body
    UiRoundRing(cx - s * 0.3f, cy - s * 0.62f, s * 0.6f, s * 0.8f, s * 0.3f, s * 0.11f > 1.5f ? s * 0.11f : 1.5f, col);
    UiRoundRect(cx - s * 0.5f, cy - s * 0.08f, s, s * 0.62f, s * 0.12f, col, col);
}

// ---- The PIN asked ----
enum { PIN_ASK = 0, PIN_NEW1, PIN_NEW2 };
static int s_open, s_what, s_arg, s_step, s_turnOn, s_len, s_wrong, s_panelOk;
static char s_digits[8], s_first[8];
static const Game *s_game;
static DWORD s_errAt, s_waitUntil;
static const char *s_err;

void PinOpen(int what, const Game *g, int arg)
{
    s_open = 1;
    s_what = what;
    s_arg = arg;
    s_game = g;
    s_step = PIN_ASK;
    s_len = 0;
    s_err = NULL;
}

void PinNewOpen(int turnOn)
{
    PinOpen(PA_NEWPIN, NULL, 0);
    s_turnOn = turnOn;
    if (!s_cfg.pin[0]) s_step = PIN_NEW1;   // (none yet: straight to the new one)
}

int PinActive(void) { return s_open; }
int PinWhat(void) { return s_what; }
int PinArg(void) { return s_arg; }
int ParentalPanelTake(void) { int k = s_panelOk; s_panelOk = 0; return k; }

static void pin_error(const char *e)
{
    s_err = e;
    s_errAt = GetTickCount();
    s_len = 0;
    xb_audio_ui_sound(XB_SFX_BACK);
}

// Four digits typed: checked (or kept, a new PIN); 1 when done right.
static int pin_entered(void)
{
    s_digits[4] = 0;
    if (s_step == PIN_ASK)
    {
        if (strcmp(s_digits, s_cfg.pin))
        {
            if (++s_wrong >= PIN_TRIES) { s_wrong = 0; s_waitUntil = GetTickCount() + PIN_WAIT_MS; }
            pin_error("PIN incorrecto");
            return 0;
        }
        s_wrong = 0;
        if (s_what == PA_NEWPIN) { s_step = PIN_NEW1; s_len = 0; return 0; }
        return 1;
    }
    if (s_step == PIN_NEW1) { strcpy(s_first, s_digits); s_step = PIN_NEW2; s_len = 0; return 0; }
    if (strcmp(s_first, s_digits)) { s_step = PIN_NEW1; pin_error("No coinciden: escr\xC3\xAD" "belo otra vez"); return 0; }
    return 1;
}

int PinInput(WORD b)
{
    static const WORD keys[10] = { XINPUT_GAMEPAD_DPAD_DOWN, XINPUT_GAMEPAD_A, XINPUT_GAMEPAD_B, XINPUT_GAMEPAD_X, XINPUT_GAMEPAD_Y,
                                   XINPUT_GAMEPAD_LEFT_SHOULDER, XINPUT_GAMEPAD_RIGHT_SHOULDER, XINPUT_GAMEPAD_DPAD_LEFT,
                                   XINPUT_GAMEPAD_DPAD_RIGHT, XINPUT_GAMEPAD_DPAD_UP };   // (0..9)
    int k;
    if (!s_open) return 0;
    if (b & XINPUT_GAMEPAD_START) { s_open = 0; return -1; }
    if ((b & XINPUT_GAMEPAD_BACK) && s_len > 0) s_len--;
    if (s_waitUntil && (int)(s_waitUntil - GetTickCount()) > 0) return 0;
    s_waitUntil = 0;
    for (k = 1; k <= 10 && s_len < 4; k++)
        if (b & keys[k % 10])
        {
            s_digits[s_len++] = (char)('0' + k % 10);
            xb_audio_ui_sound(XB_SFX_MOVE);
            if (s_len == 4 && pin_entered())
            {
                s_open = 0;
                // the ones done here
                switch (s_what)
                {
                case PA_NEWPIN:
                    strcpy(s_cfg.pin, s_digits);
                    if (s_turnOn) s_cfg.on = 1;
                    ParentalSave();
                    Toast(s_turnOn ? "Control parental activado" : "PIN cambiado");
                    break;
                case PA_OFF: s_cfg.on = 0; ParentalSave(); Toast("Control parental desactivado"); break;
                case PA_PANEL: s_panelOk = 1; break;
                case PA_UNLOCK:
                    if (s_game) ParentalSetLocked(s_game->path, 0);
                    Toast("Juego desbloqueado");
                    break;
                }
                return 1;
            }
            break;
        }
    return 0;
}

void PinDraw(void)
{
    static const char *const glyph[10] = { NULL, "A", "B", "X", "Y", "LB", "RB", NULL, NULL, NULL };   // (NULL: a D-pad arrow, drawn)
    static const float arrow[10][2] = { { 0, 1 }, { 0, 0 }, { 0, 0 }, { 0, 0 }, { 0, 0 }, { 0, 0 }, { 0, 0 }, { -1, 0 }, { 1, 0 }, { 0, -1 } };
    static const D3DCOLOR keyCol[10] = { D3DCOLOR_ARGB(255, 110, 116, 136), D3DCOLOR_ARGB(255, 90, 190, 90), D3DCOLOR_ARGB(255, 220, 70, 70),
                                         D3DCOLOR_ARGB(255, 70, 120, 230), D3DCOLOR_ARGB(255, 230, 190, 60), D3DCOLOR_ARGB(255, 110, 116, 136),
                                         D3DCOLOR_ARGB(255, 110, 116, 136), D3DCOLOR_ARGB(255, 110, 116, 136), D3DCOLOR_ARGB(255, 110, 116, 136),
                                         D3DCOLOR_ARGB(255, 110, 116, 136) };
    const float x = 330, y = 130, w = 620, h = 460, tx = x + (s_game ? 230 : 60);
    const char *title, *sub, *ask;
    char fit[96], t[64];
    int k;
    if (!s_open) return;
    UiRect(0, 0, UI_WIDTH, UI_HEIGHT, D3DCOLOR_ARGB(190, 4, 5, 10));
    UiShadow(x, y + 12, w, h, 22, 40, D3DCOLOR_ARGB(170, 0, 0, 0));
    UiRoundRect(x, y, w, h, 22, D3DCOLOR_ARGB(252, 26, 30, 44), D3DCOLOR_ARGB(252, 22, 25, 36));
    UiRoundRing(x, y, w, h, 22, 2, AccentColor(150));
    switch (s_what)
    {
    case PA_PLAY: title = s_game ? s_game->name : "Jugar"; sub = "Este juego est\xC3\xA1 bloqueado"; break;
    case PA_SETTINGS: case PA_PANEL: title = "Ajustes"; sub = "Protegidos con el control parental"; break;
    case PA_HIDDEN: title = "Juegos ocultos"; sub = "Protegidos con el control parental"; break;
    case PA_EXIT: title = "Salir"; sub = "Reiniciar pide el PIN"; break;
    case PA_OFF: title = "Control parental"; sub = "Para desactivarlo"; break;
    case PA_UNLOCK: title = s_game ? s_game->name : "Desbloquear"; sub = "Para desbloquear este juego"; break;
    default: title = "PIN del control parental"; sub = "Cuatro cifras"; break;
    }
    ask = s_step == PIN_NEW1 ? "Escribe el PIN nuevo" : s_step == PIN_NEW2 ? "Escr\xC3\xAD" "belo otra vez" : "Introduce el PIN";
    if (s_game)
    {
        DrawGameCover(s_game, x + 40, y + 56, 150, 210);
        UiRect(x + 40, y + 56, 150, 210, D3DCOLOR_ARGB(110, 0, 0, 0));
        ParentalLockIcon(x + 115, y + 164, 44, COL_TEXT);
    }
    else ParentalLockIcon(x + w - 70, y + 76, 40, AccentColor(255));
    UiTextFit(UI_BOLD, 26, x + w - tx - 30, title, fit, sizeof(fit));
    UiText(UI_BOLD, 26, tx, y + 54, COL_TEXT, fit, UI_LEFT);
    UiText(UI_REGULAR, 15, tx, y + 84, COL_DIM, sub, UI_LEFT);
    UiText(UI_BOLD, 16, tx, y + 132, COL_TEXT, ask, UI_LEFT);
    for (k = 0; k < 4; k++)
    {
        const float bx = tx + k * 74, by = y + 154;
        UiRoundRect(bx, by, 62, 72, 12, D3DCOLOR_ARGB(255, 36, 41, 58), D3DCOLOR_ARGB(255, 36, 41, 58));
        if (k == s_len) UiRoundRing(bx, by, 62, 72, 12, 2, COL_TEXT);
        if (k < s_len) UiCircle(bx + 31, by + 36, 9, COL_TEXT);
    }
    if (s_waitUntil && (int)(s_waitUntil - GetTickCount()) > 0)
    {
        _snprintf(t, sizeof(t) - 1, L("Demasiados intentos: espera %d s"), (int)((s_waitUntil - GetTickCount()) / 1000) + 1);
        t[sizeof(t) - 1] = 0;
        UiText(UI_BOLD, 14, tx, y + 248, D3DCOLOR_ARGB(255, 240, 100, 90), t, UI_LEFT);
    }
    else if (s_err && GetTickCount() - s_errAt < 2500) UiText(UI_BOLD, 14, tx, y + 248, D3DCOLOR_ARGB(255, 240, 100, 90), s_err, UI_LEFT);
    // each button a digit
    UiText(UI_REGULAR, 13, tx, y + 276, COL_DIM, "Cada bot\xC3\xB3n es una cifra:", UI_LEFT);
    for (k = 0; k < 10; k++)
    {
        const int d = (k + 1) % 10;
        const float kx = tx + (k % 5) * 66, ky = y + 314 + (k / 5) * 54;
        char n[4] = { (char)('0' + d), 0 };
        UiCircle(kx + 16, ky, 16, keyCol[d]);
        if (glyph[d]) UiText(UI_BOLD, d == 5 || d == 6 ? 11.0f : 14.0f, kx + 16, ky, COL_TEXT, glyph[d], UI_CENTER);
        else
        {
            // a chevron pointing that way
            const float ax = arrow[d][0], ay = arrow[d][1], cx = kx + 16 + ax * 2, cy = ky + ay * 2;
            UiLine(cx + ax * 4 - ay * 6 - ax * 6, cy + ay * 4 + ax * 6 - ay * 6, cx + ax * 4, cy + ay * 4, 2.5f, COL_TEXT);
            UiLine(cx + ax * 4 + ay * 6 - ax * 6, cy + ay * 4 - ax * 6 - ay * 6, cx + ax * 4, cy + ay * 4, 2.5f, COL_TEXT);
        }
        UiText(UI_BOLD, 18, kx + 38, ky, COL_TEXT, n, UI_LEFT);
    }
    UiText(UI_REGULAR, 13, x + w * 0.5f, y + h - 26, COL_DIM, "BACK borra   " UI_CH_MIDDOT "   START cancela", UI_CENTER);
}
