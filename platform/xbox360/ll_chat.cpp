// LAIKA Launch - LAIKA 64's general chat (see ll_chat.h).
#include <xtl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../core/common/h64_log.h"
#include "../../core/common/h64_png.h"
#include "ll_common.h"
#include "ll_lang.h"
#include "ll_icons.h"
#include "ll_avatars.h"
#include "ll_account.h"
#include "ll_online.h"
#include "ll_chat.h"
#include "xb_net.h"
#include "xb_audio.h"
#include "xb_emojis.h"
#include "xb_emojis_anim.h"

#define SERVER "laika64.laikaemu.workers.dev"
#define CHAT_MAX 120            // messages kept here
#define CHAT_LEN 80             // the server's longest message

struct ChatMsg { int id, avatar, ago; char tag[24], text[200]; DWORD at; };

static CRITICAL_SECTION s_lock;
static int s_ready;
static ChatMsg s_msg[CHAT_MAX];
static int s_n;
static volatile LONG s_open;              // the screen open: asked every 4 s (else every 30 s, for the home)
static HANDLE s_wake;
static char s_say[CHAT_LEN * 4 + 1];      // a message to send (the thread sends it)
static volatile LONG s_sayState;          // 0 nothing, 1 sending, 2 sent, 3 too soon, 4 failed

static void lock(void) { EnterCriticalSection(&s_lock); }
static void unlock(void) { LeaveCriticalSection(&s_lock); }

// The quick messages ("@qNN"): LAIKA 64's, shown in this console's language.
#define QC_TEXTS 40
static const char *const s_qc[QC_TEXTS] = {
    "\xC2\xA1" "Buena partida!", "\xC2\xA1" "Bien jugado!", "Espera un momento", "\xC2\xBFRevancha?", "Jajaja", "\xC2\xA1Ups!", "\xC2\xA1Vamos!",
    "\xC2\xA1" "Adi\xC3\xB3s!", "\xC2\xA1" "Casi!", "\xC2\xA1Qu\xC3\xA9 suerte!", "\xC2\xA1Te gan\xC3\xA9!", "Una m\xC3\xA1s", "\xC2\xA1Soy el mejor jugador!",
    "\xC2\xA1Qu\xC3\xA9 mal perdedor!", "\xC2\xA1" "Eso fue trampa!", "\xC2\xA1Ni lo viste venir!", "\xC2\xA1" "Est\xC3\xA1s muy lento!", "\xC2\xA1Llor\xC3\xB3n!",
    "\xC2\xA1" "F\xC3\xA1" "cil!", "\xC2\xA1Te salv\xC3\xB3 la campana!", "Ir\xC3\xA9 al ba\xC3\xB1o", "Ya vuelvo", "Se me fue el internet", "Me llaman a comer",
    "Voy por algo de tomar", "Hay lag", "Pausa, por favor", "\xC2\xA1Hola!", "Gracias", "\xC2\xA1Lo siento!", "Buenas noches", "\xC2\xA1Nos vemos ma\xC3\xB1" "ana!",
    "\xC2\xA1Hablemos por Discord!", "\xC2\xA1Hablemos por Telegram!", "\xC2\xA1" "Agr\xC3\xA9game de amigo!", "\xC2\xBFHacemos otra sala?", "Te mando invitaci\xC3\xB3n",
    "\xC2\xA1" "Entra a mi sala!", "\xC2\xBFJugamos ma\xC3\xB1" "ana?", "\xC2\xA1" "Fue un gusto jugar!",
};

// A message's text as shown: "@qNN" its quick message in this language ("@eNN" stays: drawn as its emoji).
static void expand(const char *in, char *out, int size)
{
    int o = 0;
    while (*in && o < size - 1)
    {
        if (in[0] == '@' && in[1] == 'q' && in[2] >= '0' && in[2] <= '9' && in[3] >= '0' && in[3] <= '9' && (in[4] == 0 || in[4] == ' '))
        {
            const int n = (in[2] - '0') * 10 + (in[3] - '0');
            if (n < QC_TEXTS)
            {
                const char *t = L(s_qc[n]);
                while (*t && o < size - 1) out[o++] = *t++;
                in += 4;
                continue;
            }
        }
        out[o++] = *in++;
    }
    out[o] = 0;
}

static void url_enc(const char *s, char *out, int size)
{
    static const char hex[] = "0123456789ABCDEF";
    int o = 0;
    for (; *s && o < size - 4; s++)
    {
        const unsigned char c = (unsigned char)*s;
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.') out[o++] = (char)c;
        else { out[o++] = '%'; out[o++] = hex[c >> 4]; out[o++] = hex[c & 15]; }
    }
    out[o] = 0;
}

// A request to the server: its lines after "OK" (rows of tab-separated fields), 1 when it answered OK.
static int ask(const char *path, char **body, char *why, int whySize)
{
    u8 *b = NULL;
    u32 len = 0;
    const int st = NetStart(0) ? NetGet(SERVER, path, 0, &b, &len, 256 * 1024, NULL, 0) : 0;
    *body = (char *)b;
    if (why) why[0] = 0;
    if (st != 200 || !b) { if (why) _snprintf(why, whySize - 1, "net"); return 0; }
    if (strncmp((char *)b, "OK", 2))
    {
        if (why && !strncmp((char *)b, "ERR ", 4)) { _snprintf(why, whySize - 1, "%.*s", (int)strcspn((char *)b + 4, "\n"), (char *)b + 4); why[whySize - 1] = 0; }
        return 0;
    }
    return 1;
}

static void field(const char *row, int k, char *out, int size)
{
    const char *p = row;
    int o = 0;
    while (k-- > 0) { p = strchr(p, '\t'); if (!p) { out[0] = 0; return; } p++; }
    while (*p && *p != '\t' && *p != '\n' && o < size - 1) out[o++] = *p++;
    out[o] = 0;
}

// The messages after the newest one here (the last 40 the first time): with the account linked as the player
// (/v1/chat), else as anyone (/v1/chatread).
static void fetch(void)
{
    AccountInfo acc;
    char token[96], path[400], *body = NULL;
    int since;
    lock();
    since = s_n ? s_msg[s_n - 1].id : 0;
    unlock();
    AccountGet(&acc);
    AccountToken(token, sizeof(token));
    if (acc.linked && token[0]) _snprintf(path, sizeof(path) - 1, "/v1/chat?g=%s&t=%s&since=%d", acc.name, token, since);
    else _snprintf(path, sizeof(path) - 1, "/v1/chatread?since=%d", since);
    path[sizeof(path) - 1] = 0;
    if (ask(path, &body, NULL, 0))
    {
        // "OK", then "id tag avatar text ago" lines, then "."
        char *line = strchr(body, '\n');
        while (line && line[1] && line[1] != '.')
        {
            ChatMsg m;
            char f[16];
            char *next = strchr(line + 1, '\n');
            memset(&m, 0, sizeof(m));
            field(line + 1, 0, f, sizeof(f));
            m.id = atoi(f);
            field(line + 1, 1, m.tag, sizeof(m.tag));
            field(line + 1, 2, f, sizeof(f));
            m.avatar = atoi(f);
            field(line + 1, 3, m.text, sizeof(m.text));
            field(line + 1, 4, f, sizeof(f));
            m.ago = atoi(f);
            m.at = GetTickCount();
            lock();
            if (m.id > (s_n ? s_msg[s_n - 1].id : 0))
            {
                if (s_n == CHAT_MAX) { memmove(s_msg, s_msg + 1, (CHAT_MAX - 1) * sizeof(ChatMsg)); s_n--; }
                s_msg[s_n++] = m;
            }
            unlock();
            line = next;
        }
    }
    free(body);
}

static DWORD WINAPI chat_thread(LPVOID)
{
    for (;;)
    {
        char text[sizeof(s_say)];
        // (closed: nothing asked - the home's line comes with /v1/launch)
        WaitForSingleObject(s_wake, s_open ? 5000 : INFINITE);
        lock();
        strcpy(text, s_say);
        s_say[0] = 0;
        unlock();
        if (text[0])
        {
            // a message: sent as the linked player
            AccountInfo acc;
            char token[96], enc[sizeof(text) * 3 + 1], path[1200], *body = NULL, why[32];
            AccountGet(&acc);
            AccountToken(token, sizeof(token));
            url_enc(text, enc, sizeof(enc));
            _snprintf(path, sizeof(path) - 1, "/v1/say?g=%s&t=%s&text=%s", acc.name, token, enc);
            path[sizeof(path) - 1] = 0;
            if (ask(path, &body, why, sizeof(why))) InterlockedExchange(&s_sayState, 2);
            else InterlockedExchange(&s_sayState, !strcmp(why, "busy") ? 3 : 4);
            if (strcmp(why, "")) H64_INFO("[chat] say: %s", why);
            free(body);
        }
        fetch();
    }
    return 0;
}

void ChatStart(void)
{
    HANDLE t;
    if (s_ready) return;
    InitializeCriticalSection(&s_lock);
    s_wake = CreateEvent(NULL, FALSE, FALSE, NULL);
    s_ready = 1;
    t = CreateThread(NULL, 64 * 1024, chat_thread, NULL, CREATE_SUSPENDED, NULL);
    if (t) { XSetThreadProcessor(t, 4); ResumeThread(t); CloseHandle(t); }
}

void ChatLast(char *out, int size)
{
    static OnlineState on;
    char text[260], clean[260];
    int i, o = 0;
    out[0] = 0;
    if (!s_ready) return;
    OnlineGet(&on);
    lock();
    if (on.chatId && (!s_n || on.chatId > s_msg[s_n - 1].id))
    {
        // the newest one as /v1/launch told it (the chat not asked while closed)
        expand(on.chatText, text, sizeof(text));
        _snprintf(out, size - 1, "%s: ", on.chatTag);
        out[size - 1] = 0;
    }
    else if (s_n) { expand(s_msg[s_n - 1].text, text, sizeof(text)); _snprintf(out, size - 1, "%s: ", s_msg[s_n - 1].tag); out[size - 1] = 0; }
    else text[0] = 0;
    unlock();
    // (the emojis left out of the line)
    for (i = 0; text[i] && o < (int)sizeof(clean) - 1; i++)
    {
        if (text[i] == '@' && text[i + 1] == 'e' && text[i + 2] >= '0' && text[i + 2] <= '9' && text[i + 3] >= '0' && text[i + 3] <= '9') { i += 3; continue; }
        clean[o++] = text[i];
    }
    clean[o] = 0;
    strncat(out, clean, size - 1 - strlen(out));
}

// ---- The emojis ("@eNN"): LAIKA 64's - Fluent Emoji Animated strips (16 frames), Twemoji where there is none ----
static IDirect3DTexture9 *s_emojiAnim[EMOJI_ALL], *s_emojiStill[EMOJI_COUNT];
static unsigned char s_emojiTried[EMOJI_ALL];

static void emoji_draw(int k, float x, float y, float s, D3DCOLOR color)
{
    const D3DCOLOR white = D3DCOLOR_ARGB((color >> 24) & 0xFF, 255, 255, 255);
    if (k < 0 || k >= EMOJI_ALL) return;
    if (!s_emojiTried[k] && LLDevice())
    {
        s_emojiTried[k] = 1;
        if (s_emojiAnimPng[k])
        {
            int aw = 0, ah = 0;
            u8 *px = h64_png_decode(s_emojiAnimPng[k], s_emojiAnimPngSize[k], &aw, &ah, EMOJI_ANIM_SIZE * EMOJI_ANIM_SIZE * EMOJI_ANIM_FRAMES);
            s_emojiAnim[k] = px ? UiImageCreate(LLDevice(), px, aw, ah) : NULL;
            free(px);
        }
        if (!s_emojiAnim[k] && k < EMOJI_COUNT) s_emojiStill[k] = UiImageCreate(LLDevice(), s_emojiRgba[k], EMOJI_SIZE, EMOJI_SIZE);
    }
    if (s_emojiAnim[k])
    {
        // its frame of now, 12 a second
        const int f = (int)(UiTime() * 12.0f) % EMOJI_ANIM_FRAMES;
        UiImagePart(s_emojiAnim[k], x, y, s, s, (float)f / EMOJI_ANIM_FRAMES, 0, (float)(f + 1) / EMOJI_ANIM_FRAMES, 1, white);
    }
    else if (k < EMOJI_COUNT && s_emojiStill[k]) UiImage(s_emojiStill[k], x, y, s, s, 0, white);
}

// "@eNN" at t (two digits): its emoji, else -1; `whole`: a message "@eN" that is only its emoji.
static int emoji_at(const char *t, int whole)
{
    if (t[0] != '@' || t[1] != 'e' || t[2] < '0' || t[2] > '9') return -1;
    if (t[3] >= '0' && t[3] <= '9') return (t[2] - '0') * 10 + (t[3] - '0');
    return whole ? t[2] - '0' : -1;
}

// A message's text with its emojis in it, over up to maxLines lines (LAIKA 64's RichText): the lines it took.
static int rich_text(int font, float size, float x, float cy, float maxW, int maxLines, D3DCOLOR color, const char *text, int draw)
{
    const float em = size * 1.4f, sp = size * 0.3f, lineH = size * 1.35f;
    const int n = (int)strlen(text), whole = emoji_at(text, 1) >= 0 && n <= 4;
    float lineW = 0;
    int line = 0, i = 0;
    while (i < n && line < maxLines)
    {
        int j = i, cut;
        float ww = 0;
        while (j < n && text[j] != ' ')
        {
            if (emoji_at(text + j, whole) >= 0) { ww += em; j += whole ? n - j : 4; continue; }
            {
                int k = j;
                char seg[200];
                while (k < n && text[k] != ' ' && emoji_at(text + k, whole) < 0 && k - j < (int)sizeof(seg) - 1) k++;
                memcpy(seg, text + j, k - j);
                seg[k - j] = 0;
                ww += UiTextWidth(font, size, seg);
                j = k;
            }
        }
        if (lineW > 0 && lineW + sp + ww > maxW)
        {
            if (line + 1 >= maxLines) { if (draw) UiText(font, size, x + lineW + sp * 0.5f, cy + line * lineH, color, "...", UI_LEFT); line++; break; }
            line++;
            lineW = 0;
        }
        if (lineW > 0) lineW += sp;
        for (cut = i; cut < j;)
        {
            const int e = emoji_at(text + cut, whole);
            if (e >= 0)
            {
                if (draw) emoji_draw(e, x + lineW, cy + line * lineH - em * 0.5f, em, color);
                lineW += em;
                cut += whole ? n - cut : 4;
            }
            else
            {
                int k = cut;
                char seg[200];
                while (k < j && emoji_at(text + k, whole) < 0 && k - cut < (int)sizeof(seg) - 1) k++;
                memcpy(seg, text + cut, k - cut);
                seg[k - cut] = 0;
                lineW += draw ? UiText(font, size, x + lineW, cy + line * lineH, color, seg, UI_LEFT) : UiTextWidth(font, size, seg);
                cut = k;
            }
        }
        i = j;
        while (i < n && text[i] == ' ') i++;
        if (i >= n) line++;
    }
    return line > 0 ? (line < maxLines ? line : maxLines) : (n ? 1 : 0);
}

// ---- The screen ----
enum { POP_NONE = 0, POP_QUICK, POP_EMOJI };
static int s_scroll;                      // messages scrolled back from the newest
static int s_pop, s_popSel, s_popTop;
static WCHAR s_kbW[CHAT_LEN + 1];
static XOVERLAPPED s_kbOv;
static int s_kb;
static DWORD s_sayShownAt;

static int linked(void)
{
    AccountInfo acc;
    AccountGet(&acc);
    return acc.linked;
}

static void say(const char *text)
{
    if (!text[0]) return;
    lock();
    strncpy(s_say, text, sizeof(s_say) - 1);
    s_say[sizeof(s_say) - 1] = 0;
    unlock();
    InterlockedExchange(&s_sayState, 1);
    s_sayShownAt = GetTickCount();
    s_scroll = 0;
    SetEvent(s_wake);
}

void ChatScreenOpen(void)
{
    ChatStart();
    InterlockedExchange(&s_open, 1);
    SetEvent(s_wake);
    s_scroll = 0;
    s_pop = POP_NONE;
    s_kb = 0;
    OnlineRefresh();
}

int ChatScreenInput(WORD b)
{
    if (s_kb)
    {
        if (!XHasOverlappedIoCompleted(&s_kbOv)) return CHAT_STAY;
        s_kb = 0;
        if (XGetOverlappedExtendedError(&s_kbOv) == ERROR_SUCCESS && s_kbW[0])
        {
            char text[CHAT_LEN * 4 + 1];
            WideCharToMultiByte(CP_UTF8, 0, s_kbW, -1, text, sizeof(text), NULL, NULL);
            say(text);
        }
        return CHAT_STAY;
    }
    if (s_pop)
    {
        // the quick messages (a list) or the emojis (a grid of 6)
        const int n = s_pop == POP_QUICK ? QC_TEXTS : EMOJI_ALL, cols = s_pop == POP_QUICK ? 1 : 6;
        if (b & XINPUT_GAMEPAD_B) { s_pop = POP_NONE; return CHAT_STAY; }
        if ((b & XINPUT_GAMEPAD_DPAD_DOWN) && s_popSel + cols < n) s_popSel += cols;
        if ((b & XINPUT_GAMEPAD_DPAD_UP) && s_popSel - cols >= 0) s_popSel -= cols;
        if ((b & XINPUT_GAMEPAD_DPAD_RIGHT) && cols > 1 && s_popSel + 1 < n) s_popSel++;
        if ((b & XINPUT_GAMEPAD_DPAD_LEFT) && cols > 1 && s_popSel > 0) s_popSel--;
        if (s_popSel < s_popTop) s_popTop = s_popSel;
        if (s_popSel >= s_popTop + 9) s_popTop = s_popSel - 8;
        if (b & XINPUT_GAMEPAD_A)
        {
            char msg[16];
            _snprintf(msg, sizeof(msg) - 1, s_pop == POP_QUICK ? "@q%02d" : "@e%02d", s_popSel);
            msg[sizeof(msg) - 1] = 0;
            say(msg);
            s_pop = POP_NONE;
        }
        return CHAT_STAY;
    }
    if (b & XINPUT_GAMEPAD_B) { InterlockedExchange(&s_open, 0); return CHAT_BACK; }
    if (b & XINPUT_GAMEPAD_DPAD_UP) s_scroll++;
    if ((b & XINPUT_GAMEPAD_DPAD_DOWN) && s_scroll > 0) s_scroll--;
    if (!linked())
    {
        if (b & XINPUT_GAMEPAD_A) { InterlockedExchange(&s_open, 0); return CHAT_LINK; }
        return CHAT_STAY;
    }
    if (b & XINPUT_GAMEPAD_A)
    {
        memset(&s_kbOv, 0, sizeof(s_kbOv));
        s_kbW[0] = 0;
        if (XShowKeyboardUI(0, VKBD_DEFAULT, L"", L"Chat general", L"Tu mensaje (80 caracteres)", s_kbW, CHAT_LEN + 1, &s_kbOv) == ERROR_IO_PENDING) s_kb = 1;
    }
    if (b & XINPUT_GAMEPAD_X) { s_pop = POP_QUICK; s_popSel = s_popTop = 0; }
    if (b & XINPUT_GAMEPAD_Y) { s_pop = POP_EMOJI; s_popSel = s_popTop = 0; }
    return CHAT_STAY;
}

// A name's colour (the same each time).
static D3DCOLOR name_col(const char *name)
{
    static const D3DCOLOR cols[8] = { D3DCOLOR_ARGB(255, 230, 110, 90), D3DCOLOR_ARGB(255, 240, 150, 80), D3DCOLOR_ARGB(255, 110, 170, 240),
                                      D3DCOLOR_ARGB(255, 160, 130, 240), D3DCOLOR_ARGB(255, 90, 200, 130), D3DCOLOR_ARGB(255, 240, 200, 90),
                                      D3DCOLOR_ARGB(255, 90, 200, 210), D3DCOLOR_ARGB(255, 230, 120, 200) };
    unsigned h = 2166136261u;
    for (; *name; name++) h = (h ^ (unsigned char)(*name | 32)) * 16777619u;
    return cols[h % 8];
}

// "HH:MM" of a message (`ago` seconds before it came here).
static void msg_time(const ChatMsg *m, char *out)
{
    SYSTEMTIME st;
    FILETIME ft;
    ULARGE_INTEGER u;
    GetLocalTime(&st);
    SystemTimeToFileTime(&st, &ft);
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    u.QuadPart -= ((ULONGLONG)(m->ago > 0 ? m->ago : 0) + (GetTickCount() - m->at) / 1000) * 10000000ull;
    ft.dwLowDateTime = u.LowPart;
    ft.dwHighDateTime = u.HighPart;
    FileTimeToSystemTime(&ft, &st);
    _snprintf(out, 7, "%02d:%02d", st.wHour, st.wMinute);
    out[6] = 0;
}

void ChatScreenClose(void) { InterlockedExchange(&s_open, 0); }

void ChatScreenDraw(void) { ChatScreenDrawAt(76, 0); }

// The chat from `top` down (LAIKA Online's tab: under its tabs, its footer with LB/RB).
void ChatScreenDrawAt(float top, int embedded)
{
    const float px = 48, py = top, pw = 860, ph = 470 - (top - 76), ox = 920, ow = UI_WIDTH - 48 - ox;
    static OnlineState on;
    char text[300], fit[300], tm[8];
    int i, me = linked();
    AccountInfo acc;
    AccountGet(&acc);
    OnlineGet(&on);
    // ---- the messages, the newest at the foot ----
    UiPanel(px, py, pw, ph, 18);
    UiText(UI_BOLD, 15, px + 20, py + 24, COL_TEXT, L("Chat general"), UI_LEFT);
    _snprintf(text, sizeof(text) - 1, L("el mismo de LAIKA 64  " UI_CH_MIDDOT "  %d conectados"), on.ok ? on.online : 0);
    text[sizeof(text) - 1] = 0;
    UiText(UI_REGULAR, 12, px + 32 + UiTextWidth(UI_BOLD, 15, L("Chat general")), py + 24, COL_DIM, text, UI_LEFT);
    lock();
    {
        float y = py + ph - 14;
        int last = s_n - 1 - s_scroll;
        if (s_scroll > s_n - 1) s_scroll = s_n > 0 ? s_n - 1 : 0;
        if (!s_n) UiText(UI_REGULAR, 14, px + pw * 0.5f, py + ph * 0.5f, COL_DIM, L("Leyendo el chat" UI_CH_ELLIPSIS), UI_CENTER);
        for (i = last; i >= 0; i--)
        {
            const ChatMsg *m = &s_msg[i];
            const int mine = me && !_stricmp(m->tag, acc.name);
            int lines;
            float h;
            expand(m->text, text, sizeof(text));
            lines = rich_text(UI_REGULAR, 13, 0, 0, pw - 90, 2, COL_TEXT, text, 0);
            h = 24 + lines * 18 + 6;
            if (y - h < py + 44) break;
            y -= h;
            LLAvatar(px + 34, y + 16, 14, m->avatar, m->tag);
            UiText(UI_BOLD, 13, px + 58, y + 9, name_col(m->tag), m->tag, UI_LEFT);
            msg_time(m, tm);
            UiText(UI_REGULAR, 11, px + 66 + UiTextWidth(UI_BOLD, 13, m->tag), y + 9, COL_DIM, tm, UI_LEFT);
            rich_text(UI_REGULAR, 13, px + 58, y + 27, pw - 90, 2, mine ? D3DCOLOR_ARGB(255, 250, 220, 120) : COL_TEXT, text, 1);
        }
    }
    unlock();
    if (s_scroll > 0) UiText(UI_REGULAR, 11, px + pw - 20, py + 24, COL_DIM, L("Mensajes anteriores  " UI_CH_MIDDOT "  DPAD abajo: lo nuevo"), UI_RIGHT);
    // ---- writing: with the profile linked, else what it takes ----
    {
        const float wy = py + ph + 10, wh = 44;
        if (me)
        {
            const DWORD age = GetTickCount() - s_sayShownAt;
            const char *state = s_sayState == 1 ? L("Enviando" UI_CH_ELLIPSIS) : s_sayState == 3 && age < 4000 ? L("Espera unos segundos entre mensajes")
                              : s_sayState == 4 && age < 4000 ? L("No se pudo enviar") : NULL;
            UiRoundRect(px, wy, pw, wh, 22, D3DCOLOR_ARGB(40, 255, 255, 255), D3DCOLOR_ARGB(40, 255, 255, 255));
            UiRoundRing(px, wy, pw, wh, 22, 1, D3DCOLOR_ARGB(70, 255, 255, 255));
            _snprintf(text, sizeof(text) - 1, L("Escribe como %s" UI_CH_ELLIPSIS "   (A)"), acc.name);
            text[sizeof(text) - 1] = 0;
            UiText(UI_REGULAR, 14, px + 22, wy + wh * 0.5f, COL_DIM, state ? state : text, UI_LEFT);
            UiText(UI_REGULAR, 11, px + pw - 18, wy + wh * 0.5f, COL_DIM, "80", UI_RIGHT);
        }
        else
        {
            const D3DCOLOR gold = D3DCOLOR_ARGB(255, 250, 200, 60);
            const float bw = UiTextWidth(UI_BOLD, 12, L("A  Vincular perfil")) + 32;
            UiRoundRect(px, wy, pw, wh, 22, D3DCOLOR_ARGB(200, 40, 34, 20), D3DCOLOR_ARGB(200, 40, 34, 20));
            UiRoundRing(px, wy, pw, wh, 22, 1, D3DCOLOR_ARGB(120, 250, 200, 60));
            UiTextFit(UI_BOLD, 13, pw - bw - 60, L("Para escribir, vincula tu perfil de LAIKA 64"), fit, sizeof(fit));
            UiText(UI_BOLD, 13, px + 22, wy + wh * 0.5f, D3DCOLOR_ARGB(255, 250, 210, 110), fit, UI_LEFT);
            UiRoundRect(px + pw - bw - 14, wy + 8, bw, 28, 14, gold, gold);
            UiText(UI_BOLD, 12, px + pw - 14 - bw * 0.5f, wy + 22, D3DCOLOR_ARGB(255, 30, 30, 30), L("A  Vincular perfil"), UI_CENTER);
        }
    }
    // ---- who is online ----
    UiPanel(ox, py, ow, ph + 54, 18);
    _snprintf(text, sizeof(text) - 1, L("CONECTADOS  %d"), on.ok ? on.users : 0);
    text[sizeof(text) - 1] = 0;
    UiText(UI_BOLD, 12, ox + 18, py + 24, COL_DIM, text, UI_LEFT);
    for (i = 0; on.ok && i < on.users && i < 9; i++)
    {
        const float y = py + 48 + i * 52;
        LLAvatar(ox + 34, y + 16, 15, on.user[i].avatar, on.user[i].name);
        UiCircle(ox + 45, y + 27, 4, D3DCOLOR_ARGB(255, 80, 210, 120));
        UiTextFit(UI_BOLD, 13, ow - 76, on.user[i].name, fit, sizeof(fit));
        UiText(UI_BOLD, 13, ox + 60, y + 9, COL_TEXT, fit, UI_LEFT);
        UiTextFit(UI_REGULAR, 11, ow - 76, on.user[i].status[0] ? on.user[i].status : L("En el lobby"), fit, sizeof(fit));
        UiText(UI_REGULAR, 11, ox + 60, y + 27, COL_DIM, fit, UI_LEFT);
    }
    // ---- the quick messages / the emojis ----
    if (s_pop)
    {
        const float bx = 300, by = 120, bw = 560, bh = 440;
        UiShadow(bx, by, bw, bh, 18, 30, D3DCOLOR_ARGB(160, 0, 0, 0));
        UiPanel(bx, by, bw, bh, 18);
        UiText(UI_BOLD, 16, bx + 24, by + 28, COL_TEXT, s_pop == POP_QUICK ? L("Mensajes r\xC3\xA1pidos") : L("Emojis"), UI_LEFT);
        if (s_pop == POP_QUICK)
            for (i = s_popTop; i < QC_TEXTS && i < s_popTop + 9; i++)
            {
                const float y = by + 56 + (i - s_popTop) * 40;
                if (i == s_popSel) DrawSelectRow(bx + 14, y, bw - 28, 36);
                UiText(i == s_popSel ? UI_BOLD : UI_REGULAR, 14, bx + 30, y + 18, i == s_popSel ? COL_TEXT : COL_DIM, L(s_qc[i]), UI_LEFT);
            }
        else
            for (i = 0; i < EMOJI_ALL; i++)
            {
                const float x = bx + 30 + (i % 6) * 84, y = by + 60 + (i / 6) * 84;
                if (i == s_popSel) DrawSelectRow(x - 6, y - 6, 76, 76);
                emoji_draw(i, x, y, 64, COL_TEXT);
            }
        DrawFooter("A:Enviar|B:Cerrar", NULL);
    }
    else if (embedded && me) DrawFooter("A:Escribir|X:Mensajes r\xC3\xA1pidos|Y:Emojis|LB/RB:Secci\xC3\xB3n|B:Volver", NULL);
    else if (embedded) DrawFooter("A:Vincular perfil|LB/RB:Secci\xC3\xB3n|B:Volver", NULL);
    else if (me) DrawFooter("A:Escribir|X:Mensajes r\xC3\xA1pidos|Y:Emojis|DPAD:Anteriores|B:Volver", NULL);
    else DrawFooter("A:Vincular perfil|DPAD:Anteriores|B:Volver", NULL);
}
