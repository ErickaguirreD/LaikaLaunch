// LAIKA Launch - a game's options (see ll_gameopts.h).
#include "ll_gameopts.h"

#include <xtl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ll_common.h"
#include "ll_lang.h"
#include "ll_files.h"
#include "ll_icons.h"
#include "ll_media.h"
#include "ll_parental.h"
#include "ll_scrape.h"
#include "ll_ss.h"
#include "../../core/common/h64_log.h"

enum { GO_CLOSED = 0, GO_MENU, GO_COVERS, GO_BG, GO_NAMES, GO_FILES, GO_MOVE, GO_DELETE };   // GO_MOVE: the sections to move it to; GO_DELETE: its confirmation
static int s_state;
static Game *s_game;
static int s_sel;

// ---- The lists, fetched on a thread of their own when a picker opens ----
#define MAX_THUMBS 48
struct Thumb
{
    char host[64], path[600];   // its download (the full picture's: the thumbnail asks for the same, smaller)
    char label[48];
    IDirect3DTexture9 *tex;
    int w, h, state;            // 0 waiting, 1 shown, 2 failed
};
static SsInfo s_ss;
static UnityCover s_unity[MAX_THUMBS];
static Thumb s_thumb[MAX_THUMBS];
static int s_thumbs, s_unityCount, s_ssBoxes;   // thumbnails: XboxUnity's first, then ScreenScraper's boxes
static volatile LONG s_listsReady;              // 0 fetching, 1 ready
static int s_gen;                               // media job ids: (gen << 8) | index; a picker closed changes it
static int s_tab;                               // covers: 0 XboxUnity, 1 ScreenScraper, 2 own picture
static int s_pending;                           // a save in progress (cover / background chosen): its job id, 0 none
static int s_filesFor;                          // the file picker: GO_COVERS or GO_BG
static Pane s_pane;

static const char *region_label(const char *code)
{
    static const char *const map[][2] = {
        { "us", "EE.UU." }, { "eu", "Europa" }, { "sp", "Espa\xC3\xB1" "a" }, { "fr", "Francia" }, { "de", "Alemania" }, { "it", "Italia" },
        { "uk", "Reino Unido" }, { "jp", "Jap\xC3\xB3n" }, { "wor", "Mundial" }, { "mex", "M\xC3\xA9xico" }, { "br", "Brasil" }, { "ru", "Rusia" },
        { "se", "Suecia" }, { "kr", "Corea" }, { "ca", "Canad\xC3\xA1" }, { "asi", "Asia" }, { "ss", "ScreenScraper" }, { "au", "Australia" },
    };
    int i;
    for (i = 0; i < (int)(sizeof(map) / sizeof(map[0])); i++)
        if (!strcmp(code, map[i][0])) return map[i][1];
    return code;
}

static void thumbs_free(void)
{
    int i;
    for (i = 0; i < s_thumbs; i++)
        if (s_thumb[i].tex) UiImageRelease(LLDevice(), s_thumb[i].tex);
    memset(s_thumb, 0, sizeof(s_thumb));
    s_thumbs = s_unityCount = s_ssBoxes = 0;
}

static DWORD WINAPI lists_thread(LPVOID p)
{
    Game g = *(Game *)p;
    int i, n;
    free(p);
    n = UnityCoverList(g.titleId, s_unity, MAX_THUMBS);
    SsLookup(g.titleId, g.name, &s_ss);
    // XboxUnity's oldest first (the shops' own covers were the first uploaded)
    for (i = 0; i < n; i++)
    {
        int j;
        for (j = i + 1; j < n; j++)
            if (s_unity[j].id < s_unity[i].id) { UnityCover t = s_unity[i]; s_unity[i] = s_unity[j]; s_unity[j] = t; }
    }
    s_thumbs = 0;
    for (i = 0; i < n && s_thumbs < MAX_THUMBS; i++)
    {
        Thumb *t = &s_thumb[s_thumbs];
        UnityCoverPath(g.titleId, s_unity[i].id, t->host, sizeof(t->host), t->path, sizeof(t->path));
        if (s_unity[i].official) _snprintf(t->label, sizeof(t->label) - 1, L("Oficial  " UI_CH_MIDDOT "  %d"), s_unity[i].year);
        else _snprintf(t->label, sizeof(t->label) - 1, "%d", s_unity[i].year);
        s_thumbs++;
    }
    s_unityCount = s_thumbs;
    for (i = 0; i < s_ss.boxes && s_thumbs < MAX_THUMBS; i++)
    {
        Thumb *t = &s_thumb[s_thumbs];
        if (!SsMediaPath(s_ss.gameId, s_ss.box[i].media, 0, t->host, sizeof(t->host), t->path, sizeof(t->path))) break;
        _snprintf(t->label, sizeof(t->label) - 1, "%s", region_label(s_ss.box[i].region));
        s_thumbs++;
    }
    s_ssBoxes = s_thumbs - s_unityCount;
    H64_INFO("[opts] %08X: %d XboxUnity covers, %d ScreenScraper boxes; first %s%s", g.titleId, s_unityCount, s_ssBoxes,
             s_thumbs ? s_thumb[0].host : "-", s_unityCount ? s_thumb[0].path : "");
    InterlockedExchange(&s_listsReady, 1);
    return 0;
}

static void lists_fetch(void)
{
    Game *copy = (Game *)malloc(sizeof(Game));
    HANDLE t;
    MediaClear();
    thumbs_free();
    memset(&s_ss, 0, sizeof(s_ss));
    s_gen = (s_gen + 1) & 0x7FFF;
    InterlockedExchange(&s_listsReady, 0);
    if (!copy) return;
    *copy = *s_game;
    t = CreateThread(NULL, 256 * 1024, lists_thread, copy, CREATE_SUSPENDED, NULL);
    if (!t) { free(copy); InterlockedExchange(&s_listsReady, 1); return; }
    XSetThreadProcessor(t, 1);
    ResumeThread(t);
    CloseHandle(t);
}

// The thumbnails' downloads, asked once the lists are in: the covers fitted to 150 x 300, the backgrounds' 400 x 225.
static int s_thumbsAsked;
static void thumbs_ask(void)
{
    int i;
    if (s_thumbsAsked || !s_listsReady) return;
    s_thumbsAsked = 1;
    if (s_state == GO_COVERS)
        for (i = 0; i < s_thumbs; i++)
        {
            MediaJob j;
            memset(&j, 0, sizeof(j));
            j.id = (s_gen << 8) | i;
            strcpy(j.host, s_thumb[i].host);
            strcpy(j.path, s_thumb[i].path);
            if (i >= s_unityCount) strncat(j.path, "&maxwidth=300", sizeof(j.path) - strlen(j.path) - 1);
            j.fit = FIT_COVER;
            j.w = 150;
            j.h = 300;
            MediaRequest(&j);
        }
}

// ---- The background rows: as Ajustes says, the animated one, the cover blurred, a picture of your own, then
// ScreenScraper's fan art and screenshots ----
enum { BGROW_DEFAULT = 0, BGROW_EFFECT, BGROW_BLURRED, BGROW_OWN, BGROW_PICTURES };
static int bg_rows(void) { return BGROW_PICTURES + (s_listsReady ? s_ss.fanarts + s_ss.shots : 0); }
static const SsMedia *bg_media(int row)
{
    int k = row - BGROW_PICTURES;
    if (k < 0) return NULL;
    if (k < s_ss.fanarts) return &s_ss.fanart[k];
    k -= s_ss.fanarts;
    return k < s_ss.shots ? &s_ss.shot[k] : NULL;
}
static IDirect3DTexture9 *s_bgPreview;
static int s_bgPreviewRow = -1, s_bgPreviewW, s_bgPreviewH;

static void bg_preview_ask(void)
{
    const SsMedia *m = bg_media(s_sel);
    MediaJob j;
    if (s_bgPreviewRow == s_sel) return;
    s_bgPreviewRow = s_sel;
    if (s_bgPreview) { UiImageRelease(LLDevice(), s_bgPreview); s_bgPreview = NULL; }
    if (!m) return;
    memset(&j, 0, sizeof(j));
    j.id = (s_gen << 8) | 0xF0;
    if (!SsMediaPath(s_ss.gameId, m->media, 640, j.host, sizeof(j.host), j.path, sizeof(j.path))) return;
    j.fit = FIT_FILL;
    j.w = 640;
    j.h = 360;
    MediaClear();
    MediaRequest(&j);
}

// ---- Saving what was chosen ----
static void save_cover_from(const char *host, const char *path, const char *file)
{
    MediaJob j;
    memset(&j, 0, sizeof(j));
    j.id = (s_gen << 8) | 0xFE;
    if (host) { strcpy(j.host, host); strcpy(j.path, path); }
    else strncpy(j.file, file, sizeof(j.file) - 1);
    j.fit = FIT_COVER;
    j.w = 256;
    j.h = 512;
    CoverFile(s_game->titleId, j.saveTo, sizeof(j.saveTo));
    MediaClear();
    MediaRequest(&j);
    s_pending = j.id;
    Toast("Guardando la portada" UI_CH_ELLIPSIS);
}

static void save_bg_from(const char *host, const char *path, const char *file)
{
    MediaJob j;
    memset(&j, 0, sizeof(j));
    j.id = (s_gen << 8) | 0xFD;
    if (host) { strcpy(j.host, host); strcpy(j.path, path); }
    else strncpy(j.file, file, sizeof(j.file) - 1);
    j.fit = FIT_FILL;
    j.w = BG_SAVE_W;
    j.h = BG_SAVE_H;
    BackgroundFile(s_game->titleId, j.saveTo, sizeof(j.saveTo));
    MediaClear();
    MediaRequest(&j);
    s_pending = j.id;
    Toast("Guardando el fondo" UI_CH_ELLIPSIS);
}

// ---- The keyboard (Renombrar) ----
static XOVERLAPPED s_kbOv;
static WCHAR s_kbText[96];
static int s_kbOpen;

static void rename_open(void)
{
    WCHAR def[96];
    MultiByteToWideChar(CP_UTF8, 0, s_game->name, -1, def, 96);
    memset(&s_kbOv, 0, sizeof(s_kbOv));
    s_kbText[0] = 0;
    if (XShowKeyboardUI(0, VKBD_DEFAULT, def, L"Renombrar", L"El nombre que ver\x00E1s en la biblioteca", s_kbText, 96, &s_kbOv) == ERROR_IO_PENDING)
        s_kbOpen = 1;
}

static void rename_poll(void)
{
    if (!s_kbOpen || !XHasOverlappedIoCompleted(&s_kbOv)) return;
    s_kbOpen = 0;
    if (XGetOverlappedExtendedError(&s_kbOv) == ERROR_SUCCESS && s_kbText[0])
    {
        WideCharToMultiByte(CP_UTF8, 0, s_kbText, -1, s_game->name, sizeof(s_game->name), NULL, NULL);
        GamesCleanName(s_game->name);
        s_game->renamed = 1;
        GameEdited(s_game, EDIT_NAME);
        Toast("Renombrado");
    }
}

// ---- Opening, closing ----
// The options: each group's rows (ACT_*), in plain words.
enum { ACT_RENAME = 0, ACT_COVER, ACT_BG, ACT_NAMES, ACT_HIDE, ACT_RESCRAPE, ACT_TU, ACT_CONTENT, ACT_INFO, ACT_LOCK, ACT_MOVE, ACT_DELETE, ACT_COUNT };
static const char *const s_actNames[ACT_COUNT] = { "Cambiar nombre", "Cambiar portada", "Cambiar fondo", "Nombre de tu regi\xC3\xB3n",
                                                   "Ocultar de la biblioteca", "Buscar de nuevo portada y datos", "Actualizaciones (TU)",
                                                   "Partidas y contenido", "Informaci\xC3\xB3n t\xC3\xA9" "cnica", "Bloquear con PIN",
                                                   "Mover a otra secci\xC3\xB3n", "Eliminar juego" };
static const unsigned char s_actIcons[ACT_COUNT] = { UI_ICON_INTERFACE, UI_ICON_FRAME, UI_ICON_TEXTURE, UI_ICON_GLOBE, UI_ICON_EYE, UI_ICON_RESET,
                                                     UI_ICON_LOAD, UI_ICON_SAVE, UI_ICON_INFO, UI_ICON_NONE, UI_ICON_LIST, UI_ICON_NONE };   // (the padlock and the bin drawn)
static const int s_groupLook[] = { ACT_COVER, ACT_BG, ACT_RENAME, ACT_NAMES };
static const int s_groupMore[] = { ACT_TU, ACT_CONTENT, ACT_MOVE, ACT_HIDE, ACT_LOCK, ACT_RESCRAPE, ACT_INFO, ACT_DELETE };
static const int *s_rows = s_groupMore;
static int s_rowCount = 7, s_group = GOGROUP_MORE;
#define MENU_ROWS s_rowCount
static int s_wants;   // GOWANT_*: a page of main.cpp's asked for (GameOptsWants)

int GameOptsWants(void)
{
    int w = s_wants;
    s_wants = GOWANT_NONE;
    return w;
}

void GameOptsOpenGroup(Game *g, int group)
{
    s_game = g;
    s_group = group;
    s_rows = group == GOGROUP_LOOK ? s_groupLook : s_groupMore;
    // (a game on the disc in the tray: nothing to delete, the row left out)
    s_rowCount = group == GOGROUP_LOOK ? 4 : _strnicmp(g->path, "dvd", 3) && _strnicmp(g->path, "cdrom", 5) ? 8 : 7;
    s_state = GO_MENU;
    s_sel = 0;
}

void GameOptsOpen(Game *g) { GameOptsOpenGroup(g, GOGROUP_MORE); }

// ---- Eliminar juego (proto_eliminar): what goes - a folder game's folder, a package (GOD, Arcade) and its .data -
// counted, then deleted, on a thread; Cancelar chosen first, A held 2 s to delete ----
enum { DEL_COUNTING = 0, DEL_READY, DEL_REFUSED, DEL_DELETING, DEL_DONE, DEL_FAILED };
static volatile LONG s_delState;
static int s_delSel, s_delTargets;
static float s_delHold;                 // when A began to be held on "Eliminar" (0 not held)
static char s_delTarget[2][300], s_delWhy[96];
static volatile LONG s_delFiles;
static volatile __int64 s_delBytes;

static void del_walk(const char *path, int remove)
{
    WIN32_FIND_DATA fd;
    HANDLE h;
    char pattern[320], sub[320];
    DWORD a = GetFileAttributesA(path);
    if (a == 0xFFFFFFFF) return;
    if (!(a & FILE_ATTRIBUTE_DIRECTORY))
    {
        WIN32_FILE_ATTRIBUTE_DATA d;
        if (remove) { SetFileAttributesA(path, FILE_ATTRIBUTE_NORMAL); DeleteFileA(path); }
        else if (GetFileAttributesExA(path, GetFileExInfoStandard, &d)) s_delBytes += ((__int64)d.nFileSizeHigh << 32) | d.nFileSizeLow;
        InterlockedIncrement(&s_delFiles);
        return;
    }
    _snprintf(pattern, sizeof(pattern) - 1, "%s\\*", path);
    pattern[sizeof(pattern) - 1] = 0;
    h = FindFirstFile(pattern, &fd);
    if (h != INVALID_HANDLE_VALUE)
    {
        do
        {
            if (!strcmp(fd.cFileName, ".") || !strcmp(fd.cFileName, "..")) continue;
            _snprintf(sub, sizeof(sub) - 1, "%s\\%s", path, fd.cFileName);
            sub[sizeof(sub) - 1] = 0;
            del_walk(sub, remove);
        } while (FindNextFile(h, &fd));
        FindClose(h);
    }
    if (remove) RemoveDirectoryA(path);
}

static DWORD WINAPI del_thread(LPVOID param)
{
    const int remove = param != NULL;
    int k;
    s_delFiles = 0;
    if (!remove) s_delBytes = 0;
    for (k = 0; k < s_delTargets; k++) del_walk(s_delTarget[k], remove);
    if (!remove) { InterlockedExchange(&s_delState, DEL_READY); return 0; }
    for (k = 0; k < s_delTargets; k++)
        if (GetFileAttributesA(s_delTarget[k]) != 0xFFFFFFFF) { InterlockedExchange(&s_delState, DEL_FAILED); return 0; }
    InterlockedExchange(&s_delState, DEL_DONE);
    return 0;
}

static void del_start(int remove)
{
    HANDLE t = CreateThread(NULL, 64 * 1024, del_thread, remove ? (LPVOID)1 : NULL, CREATE_SUSPENDED, NULL);
    if (t) { XSetThreadProcessor(t, 5); ResumeThread(t); CloseHandle(t); }
    else InterlockedExchange(&s_delState, remove ? DEL_FAILED : DEL_READY);
}

// What would go, and whether it may: never a drive's root, LAUNCH itself, nor a folder holding other games.
static void del_open(void)
{
    char folder[300];
    char *cut;
    int k;
    s_state = GO_DELETE;
    s_delSel = 0;
    s_delHold = 0;
    s_delTargets = 0;
    s_delWhy[0] = 0;
    s_delBytes = 0;
    s_delFiles = 0;
    if (s_game->titleId == 0x4C4C4E43) { strcpy(s_delWhy, L("LAIKA Launch no se puede eliminar desde aqu\xC3\xAD")); s_delState = DEL_REFUSED; return; }
    if (s_game->kind == KIND_STFS)
    {
        // a package: its file and the .data folder beside it (the title's DLC and updates, in other folders, stay)
        _snprintf(s_delTarget[s_delTargets++], 300, "%s", s_game->path);
        _snprintf(s_delTarget[s_delTargets], 300, "%s.data", s_game->path);
        if (GetFileAttributesA(s_delTarget[s_delTargets]) != 0xFFFFFFFF) s_delTargets++;
    }
    else
    {
        _snprintf(folder, sizeof(folder) - 1, "%s", s_game->path);
        folder[sizeof(folder) - 1] = 0;
        cut = strrchr(folder, '\\');
        if (cut) *cut = 0;
        if (!cut || !strchr(folder, '\\')) { strcpy(s_delWhy, L("Est\xC3\xA1 en la ra\xC3\xADz de la unidad: b\xC3\xB3rralo desde Archivos")); s_delState = DEL_REFUSED; return; }
        for (k = 0; k < GamesCount(); k++)
        {
            const Game *o = GameAt(k);
            const size_t n = strlen(folder);
            if (o != s_game && !_strnicmp(o->path, folder, n) && o->path[n] == '\\')
            {
                strcpy(s_delWhy, L("En su carpeta hay otros juegos: b\xC3\xB3rralo desde Archivos"));
                s_delState = DEL_REFUSED;
                return;
            }
        }
        _snprintf(s_delTarget[s_delTargets++], 300, "%s", folder);
    }
    s_delState = DEL_COUNTING;
    del_start(0);
}

int GameOptsActive(void) { return s_state != GO_CLOSED; }

static void open_picker(int state)
{
    s_state = state;
    s_sel = 0;
    s_tab = 0;
    s_thumbsAsked = 0;
    s_bgPreviewRow = -1;
    lists_fetch();
}

static void close_picker(void)
{
    MediaClear();
    s_gen = (s_gen + 1) & 0x7FFF;
    thumbs_free();
    if (s_bgPreview) { UiImageRelease(LLDevice(), s_bgPreview); s_bgPreview = NULL; }
    s_state = GO_MENU;
}

static void files_open(int forState)
{
    s_filesFor = forState;
    s_state = GO_FILES;
    if (!s_pane.dir[0] && s_pane.items.empty()) PaneOpen(&s_pane, "");
    else PaneReload(&s_pane);
}

static int is_picture(const char *name)
{
    size_t n = strlen(name);
    return n > 4 && (!_stricmp(name + n - 4, ".jpg") || !_stricmp(name + n - 4, ".png") || !_stricmp(name + n - 4, ".bmp") ||
                     (n > 5 && !_stricmp(name + n - 5, ".jpeg")));
}

// ---- Input ----
static int tab_first(void) { return s_tab == 0 ? 0 : s_unityCount; }
static int tab_count(void) { return s_tab == 0 ? s_unityCount : s_ssBoxes; }

void GameOptsInput(WORD b)
{
    rename_poll();
    if (s_kbOpen || !s_game) return;
    switch (s_state)
    {
    case GO_MENU:
        if (b & XINPUT_GAMEPAD_DPAD_DOWN) s_sel = (s_sel + 1) % MENU_ROWS;
        if (b & XINPUT_GAMEPAD_DPAD_UP) s_sel = (s_sel + MENU_ROWS - 1) % MENU_ROWS;
        if (b & XINPUT_GAMEPAD_B) s_state = GO_CLOSED;
        else if (b & XINPUT_GAMEPAD_A)
        {
            const int act = s_rows[s_sel];
            if (act == ACT_RENAME) rename_open();
            else if (act == ACT_COVER) open_picker(GO_COVERS);
            else if (act == ACT_BG) open_picker(GO_BG);
            else if (act == ACT_NAMES) open_picker(GO_NAMES);
            else if (act == ACT_TU || act == ACT_CONTENT || act == ACT_INFO)
            {
                s_wants = act == ACT_TU ? GOWANT_TU : act == ACT_CONTENT ? GOWANT_CONTENT : GOWANT_INFO;
                s_state = GO_CLOSED;
            }
            else if (act == ACT_LOCK)
            {
                // locking needs nothing; unlocking the PIN (parental control on)
                s_state = GO_CLOSED;
                if (!ParentalLocked(s_game->path))
                {
                    ParentalSetLocked(s_game->path, 1);
                    Toast(ParentalGet()->on ? "Juego bloqueado con PIN" : "Bloqueado: activa el control parental en Ajustes > Consola");
                }
                else if (ParentalGet()->on) PinOpen(PA_UNLOCK, s_game, 0);
                else { ParentalSetLocked(s_game->path, 0); Toast("Juego desbloqueado"); }
            }
            else if (act == ACT_MOVE)
            {
                // the list starts on the section it was put in by hand (Automática when none)
                int k;
                s_state = GO_MOVE;
                s_sel = 0;
                for (k = 0; k <= CAT_COUNT; k++)
                    if (GamesSectionAt(k) == s_game->catHand) s_sel = k;
            }
            else if (act == ACT_DELETE) del_open();
            else if (act == ACT_HIDE)
            {
                s_game->hidden = !s_game->hidden;
                Toast(s_game->hidden ? "Juego oculto (START > Juegos ocultos para verlo)" : "El juego vuelve a la biblioteca");
                s_state = GO_CLOSED;
                GameEdited(s_game, EDIT_HIDE);
            }
            else
            {
                char ss[64];
                s_game->renamed = 0;
                s_game->coverLocked = 0;
                _snprintf(ss, sizeof(ss) - 1, "game:\\cache\\ss\\%08X.txt", s_game->titleId);
                ss[sizeof(ss) - 1] = 0;
                DeleteFileA(ss);
                BackgroundFile(s_game->titleId, ss, sizeof(ss));
                if (s_game->bgMode == BG_DEFAULT || s_game->bgMode == BG_PICTURE) DeleteFileA(ss);
                GameEdited(s_game, EDIT_RESCRAPE | EDIT_BACKGROUND);
                Toast("Buscando portada, nombre y fondo" UI_CH_ELLIPSIS);
                s_state = GO_CLOSED;
            }
        }
        break;
    case GO_DELETE:
        if (s_delState == DEL_DELETING) break;
        if (s_delState == DEL_DONE) { s_wants = GOWANT_DELETED; s_state = GO_CLOSED; break; }
        if (b & XINPUT_GAMEPAD_B) { s_state = GO_MENU; s_sel = MENU_ROWS - 1; break; }
        if (s_delState == DEL_REFUSED || s_delState == DEL_FAILED) { if (b & XINPUT_GAMEPAD_A) { s_state = GO_MENU; s_sel = MENU_ROWS - 1; } break; }
        if (b & (XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_DPAD_RIGHT)) { s_delSel ^= 1; s_delHold = 0; }
        if ((b & XINPUT_GAMEPAD_A) && !s_delSel) { s_state = GO_MENU; s_sel = MENU_ROWS - 1; break; }
        if (s_delSel && s_delState == DEL_READY)
        {
            XINPUT_STATE st;
            const int held = XInputGetState(0, &st) == ERROR_SUCCESS && (st.Gamepad.wButtons & XINPUT_GAMEPAD_A);
            if (!held) s_delHold = 0;
            else if (!s_delHold) s_delHold = UiTime();
            else if (UiTime() - s_delHold >= 2.0f)
            {
                s_delHold = 0;
                H64_INFO("[gameopts] deleting %s (%d places)", s_game->path, s_delTargets);
                InterlockedExchange(&s_delState, DEL_DELETING);
                del_start(1);
            }
        }
        break;
    case GO_MOVE:
        if (b & XINPUT_GAMEPAD_DPAD_DOWN) s_sel = (s_sel + 1) % (CAT_COUNT + 1);
        if (b & XINPUT_GAMEPAD_DPAD_UP) s_sel = (s_sel + CAT_COUNT) % (CAT_COUNT + 1);
        if (b & XINPUT_GAMEPAD_B) { s_state = GO_MENU; s_sel = 2; }
        else if (b & XINPUT_GAMEPAD_A)
        {
            char t[96];
            s_game->catHand = GamesSectionAt(s_sel);
            GameEdited(s_game, EDIT_SECTION);
            _snprintf(t, sizeof(t) - 1, L("Ahora en %s"), L(GamesSectionName(s_game->cat + 1)));
            t[sizeof(t) - 1] = 0;
            Toast(t);
            s_state = GO_CLOSED;
        }
        break;
    case GO_COVERS:
        if (b & XINPUT_GAMEPAD_B) { close_picker(); break; }
        if (b & (XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_RIGHT_SHOULDER))
        {
            s_tab = (s_tab + (b & XINPUT_GAMEPAD_RIGHT_SHOULDER ? 1 : 2)) % 3;
            s_sel = 0;
            if (s_tab == 2) files_open(GO_COVERS);
            break;
        }
        if (b & XINPUT_GAMEPAD_DPAD_RIGHT) { if (s_sel + 1 < tab_count()) s_sel++; }
        if (b & XINPUT_GAMEPAD_DPAD_LEFT) { if (s_sel > 0) s_sel--; }
        if (b & XINPUT_GAMEPAD_DPAD_DOWN) { if (s_sel + 6 < tab_count()) s_sel += 6; }
        if (b & XINPUT_GAMEPAD_DPAD_UP) { if (s_sel >= 6) s_sel -= 6; }
        if ((b & XINPUT_GAMEPAD_A) && s_sel < tab_count())
        {
            const Thumb *t = &s_thumb[tab_first() + s_sel];
            save_cover_from(t->host, t->path, NULL);
        }
        break;
    case GO_BG:
        if (b & XINPUT_GAMEPAD_B) { close_picker(); break; }
        if (b & XINPUT_GAMEPAD_DPAD_DOWN) { if (s_sel + 1 < bg_rows()) s_sel++; }
        if (b & XINPUT_GAMEPAD_DPAD_UP) { if (s_sel > 0) s_sel--; }
        if (b & XINPUT_GAMEPAD_A)
        {
            if (s_sel == BGROW_DEFAULT || s_sel == BGROW_EFFECT || s_sel == BGROW_BLURRED)
            {
                s_game->bgMode = s_sel == BGROW_DEFAULT ? BG_DEFAULT : s_sel == BGROW_EFFECT ? BG_EFFECT : BG_BLURRED;
                GameEdited(s_game, EDIT_BACKGROUND);
                Toast("Fondo cambiado");
                close_picker();
            }
            else if (s_sel == BGROW_OWN) files_open(GO_BG);
            else
            {
                const SsMedia *m = bg_media(s_sel);
                char host[64], path[600];
                if (m && SsMediaPath(s_ss.gameId, m->media, 1280, host, sizeof(host), path, sizeof(path))) save_bg_from(host, path, NULL);
            }
        }
        break;
    case GO_NAMES:
    {
        int rows = 1 + (s_listsReady ? s_ss.names : 0);
        if (b & XINPUT_GAMEPAD_B) { close_picker(); break; }
        if (b & XINPUT_GAMEPAD_DPAD_DOWN) { if (s_sel + 1 < rows) s_sel++; }
        if (b & XINPUT_GAMEPAD_DPAD_UP) { if (s_sel > 0) s_sel--; }
        if (b & XINPUT_GAMEPAD_A)
        {
            if (s_sel == 0)
            {
                // back to what Ajustes says: looked up again
                s_game->renamed = 0;
                GameEdited(s_game, EDIT_RESCRAPE);
                Toast("Nombre seg\xC3\xBAn Ajustes");
            }
            else
            {
                strncpy(s_game->name, s_ss.name[s_sel - 1].text, sizeof(s_game->name) - 1);
                s_game->name[sizeof(s_game->name) - 1] = 0;
                GamesCleanName(s_game->name);
                s_game->renamed = 1;
                GameEdited(s_game, EDIT_NAME);
                Toast("Nombre cambiado");
            }
            close_picker();
        }
        break;
    }
    case GO_FILES:
    {
        Pane *p = &s_pane;
        if (b & XINPUT_GAMEPAD_DPAD_DOWN) { if (p->sel + 1 < (int)p->items.size()) p->sel++; }
        if (b & XINPUT_GAMEPAD_DPAD_UP) { if (p->sel > 0) p->sel--; }
        if (b & XINPUT_GAMEPAD_B)
        {
            if (!p->dir[0]) { s_state = s_filesFor; if (s_filesFor == GO_COVERS) s_tab = 0; }
            else PaneUp(p);
        }
        else if ((b & XINPUT_GAMEPAD_A) && !p->items.empty())
        {
            if (!PaneEnter(p) && !p->items[p->sel].dir && is_picture(p->items[p->sel].name.c_str()))
            {
                char file[300];
                PanePath(p, p->sel, file, sizeof(file));
                s_state = s_filesFor;
                if (s_filesFor == GO_COVERS) { s_tab = 0; save_cover_from(NULL, NULL, file); }
                else save_bg_from(NULL, NULL, file);
            }
        }
        break;
    }
    }
}

// ---- Downloads finished ----
void GameOptsUpdate(void)
{
    MediaResult r;
    rename_poll();
    if (s_state == GO_COVERS) thumbs_ask();
    if (s_state == GO_BG && s_listsReady) bg_preview_ask();
    while (MediaTake(&r))
    {
        int gen = r.id >> 8, k = r.id & 0xFF;
        if (r.id >= 0x01000000) { BgMediaResult(&r); continue; }
        if (r.id == s_pending)
        {
            s_pending = 0;
            if (!r.ok) Toast("No se pudo guardar");
            else if (k == 0xFE)
            {
                s_game->coverLocked = 1;
                s_game->scraped = SCRAPE_DONE;
                GameEdited(s_game, EDIT_COVER);
                Toast("Portada cambiada");
                close_picker();
            }
            else if (k == 0xFD)
            {
                s_game->bgMode = BG_PICTURE;
                GameEdited(s_game, EDIT_BACKGROUND);
                Toast("Fondo cambiado");
                close_picker();
            }
        }
        else if (gen == s_gen && k == 0xF0 && r.rgba)
        {
            if (s_bgPreview) UiImageRelease(LLDevice(), s_bgPreview);
            s_bgPreview = UiImageCreate(LLDevice(), r.rgba, r.w, r.h);
            s_bgPreviewW = r.w;
            s_bgPreviewH = r.h;
        }
        else if (gen == s_gen && k < s_thumbs)
        {
            Thumb *t = &s_thumb[k];
            if (r.rgba && (t->tex = UiImageCreate(LLDevice(), r.rgba, r.w, r.h)) != NULL) { t->w = r.w; t->h = r.h; t->state = 1; }
            else t->state = 2;
        }
        free(r.rgba);
    }
}

// ---- Drawing ----
// A bin: its lid, handle and body with three lines.
static void draw_bin(float cx, float cy, D3DCOLOR c)
{
    UiRect(cx - 11, cy - 8, 22, 2, c);
    UiRect(cx - 4, cy - 12, 8, 2, c);
    UiRoundRing(cx - 8, cy - 5, 16, 18, 2, 2, c);
    UiRect(cx - 3.5f, cy - 1, 1.5f, 10, c);
    UiRect(cx - 0.75f, cy - 1, 1.5f, 10, c);
    UiRect(cx + 2, cy - 1, 1.5f, 10, c);
}

static void draw_delete(void)
{
    const float w = 720, h = 400, x = (UI_WIDTH - w) * 0.5f, y = (UI_HEIGHT - h) * 0.5f, bw = (w - 90) / 2, by = y + h - 96;
    const D3DCOLOR red = D3DCOLOR_ARGB(255, 232, 72, 72);
    const int st = (int)s_delState;
    char t[160], fit[160];
    int k;
    UiRect(0, 0, UI_WIDTH, UI_HEIGHT, D3DCOLOR_ARGB(170, 4, 5, 10));
    UiShadow(x, y + 12, w, h, 20, 40, D3DCOLOR_ARGB(170, 0, 0, 0));
    UiRoundRect(x, y, w, h, UiPanelRadius(20), D3DCOLOR_ARGB(252, 30, 24, 30), D3DCOLOR_ARGB(252, 22, 18, 24));
    UiRoundRing(x, y, w, h, UiPanelRadius(20), 2, red);
    DrawGameCover(s_game, x + 30, y + 30, 150, 210);
    UiText(UI_BOLD, 24, x + 204, y + 46, COL_TEXT, st == DEL_DONE ? "Juego eliminado" : "\xC2\xBF" "Eliminar este juego?", UI_LEFT);
    UiTextFit(UI_BOLD, 17, w - 230, s_game->name, fit, sizeof(fit));
    UiText(UI_BOLD, 17, x + 204, y + 80, COL_TEXT, fit, UI_LEFT);
    for (k = 0; k < s_delTargets && k < 1; k++)
    {
        UiTextFit(UI_REGULAR, 13, w - 230, s_delTarget[k], fit, sizeof(fit));
        UiText(UI_REGULAR, 13, x + 204, y + 108, COL_DIM, fit, UI_LEFT);
    }
    if (st == DEL_COUNTING) _snprintf(t, sizeof(t) - 1, L("Calculando" UI_CH_ELLIPSIS "  %d archivos"), (int)s_delFiles);
    else if (st == DEL_DELETING) _snprintf(t, sizeof(t) - 1, L("Eliminando" UI_CH_ELLIPSIS "  %d archivos"), (int)s_delFiles);
    else if (s_delBytes >= (__int64)1 << 30) _snprintf(t, sizeof(t) - 1, L("%.1f GB  " UI_CH_MIDDOT "  %d archivos"), (double)s_delBytes / (1 << 30), (int)s_delFiles);
    else _snprintf(t, sizeof(t) - 1, L("%d MB  " UI_CH_MIDDOT "  %d archivos"), (int)(s_delBytes >> 20), (int)s_delFiles);
    t[sizeof(t) - 1] = 0;
    if (st != DEL_REFUSED) UiText(UI_REGULAR, 13, x + 204, y + 130, COL_DIM, t, UI_LEFT);
    if (st == DEL_REFUSED || st == DEL_FAILED)
    {
        UiCircle(x + 210, y + 166, 4, red);
        UiText(UI_REGULAR, 13, x + 222, y + 166, D3DCOLOR_ARGB(255, 240, 170, 170), st == DEL_FAILED ? L("No se pudo borrar todo: mira la carpeta en Archivos") : s_delWhy, UI_LEFT);
        UiRoundRect(x + 30, by, w - 60, 56, 12, D3DCOLOR_ARGB(255, 48, 52, 70), D3DCOLOR_ARGB(255, 48, 52, 70));
        UiRoundRing(x + 30, by, w - 60, 56, 12, 3, COL_TEXT);
        UiText(UI_BOLD, 18, x + w * 0.5f, by + 28, COL_TEXT, "Volver", UI_CENTER);
        DrawFooter("A:Volver|B:Volver", NULL);
        return;
    }
    UiCircle(x + 210, y + 166, 4, red);
    UiText(UI_REGULAR, 13, x + 222, y + 166, D3DCOLOR_ARGB(255, 240, 170, 170), s_game->kind == KIND_STFS ? L("Se borra su paquete del disco. No se puede deshacer.") :
           L("Se borra su carpeta del disco. No se puede deshacer."), UI_LEFT);
    UiCircle(x + 210, y + 190, 4, COL_GREEN);
    UiText(UI_REGULAR, 13, x + 222, y + 190, D3DCOLOR_ARGB(255, 180, 230, 180), "Tus partidas guardadas y su portada se quedan.", UI_LEFT);
    for (k = 0; k < 2; k++)
    {
        const float bx = x + 30 + k * (bw + 30);
        const int sel = k == s_delSel;
        const D3DCOLOR fill = k ? (sel ? D3DCOLOR_ARGB(255, 150, 36, 44) : D3DCOLOR_ARGB(255, 90, 28, 34)) : D3DCOLOR_ARGB(255, 48, 52, 70);
        UiRoundRect(bx, by, bw, 56, 12, fill, fill);
        if (sel) UiRoundRing(bx, by, bw, 56, 12, 3, COL_TEXT);
        UiText(UI_BOLD, k ? 16 : 18, bx + bw * 0.5f, by + 28, COL_TEXT, k ? (st == DEL_DELETING ? "Eliminando" UI_CH_ELLIPSIS : "Mant\xC3\xA9n A para eliminar") : "Cancelar", UI_CENTER);
        if (k && (s_delHold > 0 || st == DEL_DELETING))
        {
            float f = st == DEL_DELETING ? 1.0f : (UiTime() - s_delHold) / 2.0f;
            if (f > 1) f = 1;
            UiRoundRect(bx + 4, by + 50, (bw - 8) * f, 4, 2, red, red);
        }
    }
    if (st == DEL_COUNTING) UiText(UI_REGULAR, 11, x + 60 + bw * 1.5f, by + 72, COL_DIM, "Calculando su tama\xC3\xB1o" UI_CH_ELLIPSIS, UI_CENTER);
    else UiText(UI_REGULAR, 11, x + 60 + bw * 1.5f, by + 72, COL_DIM, "(2 segundos: la barra se llena)", UI_CENTER);
    DrawFooter("A:Elegir|B:Cancelar", NULL);
}

static void draw_menu(void)
{
    const float w = 540, rowH = 74, h = 76 + s_rowCount * rowH, x = (UI_WIDTH - w) * 0.5f, y = (UI_HEIGHT - h) * 0.5f;
    int i;
    char sub[128], fit[128];
    UiRect(0, 0, UI_WIDTH, UI_HEIGHT, D3DCOLOR_ARGB(150, 4, 5, 10));
    UiShadow(x, y + 12, w, h, 18, 40, D3DCOLOR_ARGB(170, 0, 0, 0));
    UiRoundRect(x, y, w, h, UiPanelRadius(18), D3DCOLOR_ARGB(250, 26, 30, 44), D3DCOLOR_ARGB(250, 20, 23, 34));
    UiRoundRing(x, y, w, h, UiPanelRadius(18), 1.5f, AccentColor(160));
    UiText(UI_BOLD, 22, x + 30, y + 36, COL_TEXT, s_group == GOGROUP_LOOK ? "Personalizar" : "M\xC3\xA1s opciones", UI_LEFT);
    for (i = 0; i < s_rowCount; i++)
    {
        const int act = s_rows[i], sel = i == s_sel;
        const float ry = y + 66 + i * rowH;
        if (sel) DrawSelectRow(x + 14, ry, w - 28, rowH - 8);
        UiSetScale(x + 56, ry + (rowH - 8) * 0.5f, 1.3f);
        if (act == ACT_LOCK) ParentalLockIcon(x + 56, ry + (rowH - 8) * 0.5f + 2, 20, sel ? COL_TEXT : COL_DIM);
        else if (act == ACT_DELETE) draw_bin(x + 56, ry + (rowH - 8) * 0.5f, D3DCOLOR_ARGB(255, 232, 72, 72));
        else LLIconCol(s_actIcons[act], x + 56, ry + (rowH - 8) * 0.5f, sel);
        UiSetScale(0, 0, 1);
        UiText(sel ? UI_BOLD : UI_REGULAR, 18, x + 92, ry + 22, act == ACT_DELETE ? D3DCOLOR_ARGB(255, 240, 96, 96) : COL_TEXT, act == ACT_HIDE && s_game->hidden ? "Mostrar en la biblioteca" :
                 act == ACT_LOCK && ParentalLocked(s_game->path) ? "Desbloquear" : s_actNames[act], UI_LEFT);
        switch (act)
        {
        case ACT_RENAME: _snprintf(sub, sizeof(sub) - 1, "%s%s", s_game->name, s_game->renamed ? L("  (puesto a mano)") : ""); break;
        case ACT_COVER: _snprintf(sub, sizeof(sub) - 1, "%s", s_game->coverLocked ? L("Elegida a mano") : L("Otra de XboxUnity, ScreenScraper o una tuya")); break;
        case ACT_BG:
            _snprintf(sub, sizeof(sub) - 1, "%s", s_game->bgMode == BG_EFFECT ? L("Ahora: fondo animado de LAUNCH") : s_game->bgMode == BG_BLURRED ? L("Ahora: portada difuminada") :
                                                  s_game->bgMode == BG_PICTURE ? L("Ahora: una imagen elegida") : L("Fanart, capturas, portada difuminada o una tuya"));
            break;
        case ACT_NAMES: _snprintf(sub, sizeof(sub) - 1, "El nombre como sali\xC3\xB3 en otro pa\xC3\xADs"); break;
        case ACT_HIDE: _snprintf(sub, sizeof(sub) - 1, "%s", s_game->hidden ? L("Est\xC3\xA1 oculto ahora") : L("Se puede volver a ver desde START")); break;
        case ACT_RESCRAPE: _snprintf(sub, sizeof(sub) - 1, "Si sali\xC3\xB3 el juego equivocado"); break;
        case ACT_LOCK: _snprintf(sub, sizeof(sub) - 1, "%s", ParentalLocked(s_game->path) ? L("Pide el PIN para jugar") : L("Pedir\xC3\xA1 el PIN del control parental para jugar")); break;
        case ACT_TU: _snprintf(sub, sizeof(sub) - 1, "Bajar y activar actualizaciones de XboxUnity"); break;
        case ACT_DELETE: _snprintf(sub, sizeof(sub) - 1, "%s", s_game->kind == KIND_STFS ? L("Borra su paquete del disco") : L("Borra su carpeta del disco")); break;
        case ACT_CONTENT: _snprintf(sub, sizeof(sub) - 1, "Guardados, DLC y temas de este juego"); break;
        case ACT_MOVE:
            _snprintf(sub, sizeof(sub) - 1, L(s_game->catHand ? "Ahora en %s (elegida a mano)" : "Ahora en %s"), L(GamesSectionName(s_game->cat + 1)));
            break;
        default: _snprintf(sub, sizeof(sub) - 1, "Title ID, carpeta, tipo"); break;
        }
        sub[sizeof(sub) - 1] = 0;
        UiTextFit(UI_REGULAR, 13, w - 130, sub, fit, sizeof(fit));
        UiText(UI_REGULAR, 13, x + 92, ry + 45, COL_DIM, fit, UI_LEFT);
    }
    DrawFooter("A:Elegir|B:Cerrar", NULL);
}

// Mover a otra sección: Automática and the five sections, the one it is in marked.
static void draw_move(void)
{
    const float w = 460, rowH = 54, h = 100 + (CAT_COUNT + 1) * rowH, x = (UI_WIDTH - w) * 0.5f, y = (UI_HEIGHT - h) * 0.5f;
    int i;
    char t[128];
    UiRect(0, 0, UI_WIDTH, UI_HEIGHT, D3DCOLOR_ARGB(150, 4, 5, 10));
    UiShadow(x, y + 12, w, h, 18, 40, D3DCOLOR_ARGB(170, 0, 0, 0));
    UiRoundRect(x, y, w, h, UiPanelRadius(18), D3DCOLOR_ARGB(250, 26, 30, 44), D3DCOLOR_ARGB(250, 20, 23, 34));
    UiRoundRing(x, y, w, h, UiPanelRadius(18), 1.5f, AccentColor(160));
    UiText(UI_BOLD, 22, x + 30, y + 36, COL_TEXT, "Mover a", UI_LEFT);
    _snprintf(t, sizeof(t) - 1, L("Ahora en %s"), L(GamesSectionName(s_game->cat + 1)));
    t[sizeof(t) - 1] = 0;
    UiText(UI_REGULAR, 14, x + 30, y + 62, COL_DIM, t, UI_LEFT);
    for (i = 0; i <= CAT_COUNT; i++)
    {
        const int sec = GamesSectionAt(i), sel = i == s_sel;
        const float ry = y + 84 + i * rowH;
        const char *note = !sec ? "seg\xC3\xBAn su ruta y su tipo" : sec == s_game->cat + 1 ? "actual" : "";
        if (sel) DrawSelectRow(x + 14, ry, w - 28, rowH - 8);
        UiCircle(x + 44, ry + (rowH - 8) * 0.5f, 6, 0xFF000000 | GamesSectionColour(sec));
        UiText(sel ? UI_BOLD : UI_REGULAR, 17, x + 64, ry + (rowH - 8) * 0.5f, COL_TEXT, GamesSectionName(sec), UI_LEFT);
        if (note[0]) UiText(UI_REGULAR, 13, x + w - 34, ry + (rowH - 8) * 0.5f, COL_DIM, note, UI_RIGHT);
    }
    DrawFooter("A:Mover|B:Cancelar", NULL);
}

static void draw_title(const char *title)
{
    float w = UiText(UI_BOLD, 26, 48, 104, COL_TEXT, title, UI_LEFT);
    char fit[128];
    UiTextFit(UI_REGULAR, 15, 700, s_game->name, fit, sizeof(fit));
    UiText(UI_REGULAR, 15, 64 + w, 106, COL_DIM, fit, UI_LEFT);
}

static void draw_covers(void)
{
    static const char *const tabs[3] = { "XboxUnity", "ScreenScraper  " UI_CH_MIDDOT "  regiones", "Imagen propia (USB / HDD)" };
    char label[64];
    float x = 48;
    int i, first, count, top;
    UiRect(0, 72, UI_WIDTH, UI_HEIGHT - 72, D3DCOLOR_ARGB(200, 8, 10, 16));
    draw_title("Cambiar portada");
    for (i = 0; i < 3; i++)
    {
        float tw;
        if (i == 0) _snprintf(label, sizeof(label) - 1, "%s %d", tabs[i], s_unityCount);
        else if (i == 1) _snprintf(label, sizeof(label) - 1, "%s %d", tabs[i], s_ssBoxes);
        else _snprintf(label, sizeof(label) - 1, "%s", tabs[i]);
        label[sizeof(label) - 1] = 0;
        tw = UiTextWidth(i == s_tab ? UI_BOLD : UI_REGULAR, 15, label);
        if (i == s_tab)
        {
            UiRoundRect(x - 12, 124, tw + 24, 28, 14, COL_PANEL2, COL_PANEL2);
            UiRoundRing(x - 12, 124, tw + 24, 28, 14, 1.5f, AccentColor(255));
        }
        UiText(i == s_tab ? UI_BOLD : UI_REGULAR, 15, x, 138, i == s_tab ? COL_TEXT : COL_DIM, label, UI_LEFT);
        x += tw + 40;
    }
    if (!s_listsReady)
    {
        UiText(UI_REGULAR, 18, UI_WIDTH * 0.5f, 360, COL_DIM, "Buscando portadas" UI_CH_ELLIPSIS, UI_CENTER);
        DrawFooter("LB/RB:Fuente|B:Volver", NULL);
        return;
    }
    first = tab_first();
    count = tab_count();
    if (!count)
        UiText(UI_REGULAR, 18, UI_WIDTH * 0.5f, 360, COL_DIM, s_tab == 0 ? "XboxUnity no tiene portadas de este juego" : "ScreenScraper no tiene este juego", UI_CENTER);
    top = s_sel / 6 > 0 ? (s_sel / 6 - 1) * 6 : 0;
    for (i = top; i < count && i < top + 12; i++)
    {
        const Thumb *t = &s_thumb[first + i];
        float cx = 48 + (i % 6) * 200.0f, cy = 172 + ((i - top) / 6) * 232.0f, w = 150, h = 200;
        if (t->state == 1)
        {
            h = w * t->h / t->w;
            if (h > 200) { w = 200 * t->w / (float)t->h; h = 200; }
            UiShadow(cx + 12 + (150 - w) / 2, cy, w, h, 4, 12, D3DCOLOR_ARGB(140, 0, 0, 0));
            UiImage(t->tex, cx + 12 + (150 - w) / 2, cy, w, h, 4, D3DCOLOR_ARGB(255, 255, 255, 255));
        }
        else
        {
            UiRoundRect(cx + 12, cy, 150, 200, 6, COL_PANEL2, COL_PANEL2);
            UiText(UI_REGULAR, 13, cx + 87, cy + 100, COL_DIM, t->state == 2 ? "No se pudo bajar" : "Bajando" UI_CH_ELLIPSIS, UI_CENTER);
        }
        if (i == s_sel) UiRoundRing(cx + 12 + (150 - w) / 2 - 5, cy - 5, w + 10, h + 10, 8, 3, AccentColor(255));
        UiText(i == s_sel ? UI_BOLD : UI_REGULAR, 12, cx + 87, cy + 214, i == s_sel ? COL_TEXT : COL_DIM, t->label, UI_CENTER);
    }
    DrawFooter("A:Usar esta|LB/RB:Fuente|B:Volver", s_pending ? "Guardando" UI_CH_ELLIPSIS : s_game->coverLocked ? "Actual: elegida a mano" : NULL);
}

static void draw_bg(void)
{
    static const char *const fixed[BGROW_PICTURES][2] = {
        { "Como en Ajustes", "Lo que diga Ajustes > Fondo de cada juego" },
        { "Fondo animado de LAUNCH", "El de Ajustes, igual para todos" },
        { "Portada difuminada", "Los colores de su portada" },
        { "Imagen propia", "Un .jpg o .png del USB / HDD" },
    };
    int i, rows = bg_rows(), first;
    UiRect(0, 72, UI_WIDTH, UI_HEIGHT - 72, D3DCOLOR_ARGB(170, 8, 10, 16));
    draw_title("Fondo del juego");
    UiPanel(48, 128, 422, 484, 14);
    first = s_sel > 5 ? s_sel - 5 : 0;
    for (i = first; i < rows && i < first + 7; i++)
    {
        float y = 142 + (i - first) * 66.0f;
        char title[64], sub[96];
        int current = (i == BGROW_DEFAULT && s_game->bgMode == BG_DEFAULT) || (i == BGROW_EFFECT && s_game->bgMode == BG_EFFECT) ||
                      (i == BGROW_BLURRED && s_game->bgMode == BG_BLURRED);
        if (i < BGROW_PICTURES) { strcpy(title, fixed[i][0]); strcpy(sub, fixed[i][1]); }
        else
        {
            const SsMedia *m = bg_media(i);
            int fan = i - BGROW_PICTURES < s_ss.fanarts;
            _snprintf(title, sizeof(title) - 1, "%s %d", fan ? L("Fanart") : L("Captura"), fan ? i - BGROW_PICTURES + 1 : i - BGROW_PICTURES - s_ss.fanarts + 1);
            title[sizeof(title) - 1] = 0;
            _snprintf(sub, sizeof(sub) - 1, L("ScreenScraper%s%s"), m && m->region[0] ? "  " UI_CH_MIDDOT "  " : "", m && m->region[0] ? region_label(m->region) : "");
            sub[sizeof(sub) - 1] = 0;
        }
        if (i == s_sel) DrawSelectRow(58, y, 402, 58);
        UiText(i == s_sel ? UI_BOLD : UI_REGULAR, 17, 82, y + 21, COL_TEXT, title, UI_LEFT);
        UiText(UI_REGULAR, 12, 82, y + 42, COL_DIM, sub, UI_LEFT);
        if (current) UiCircle(440, y + 29, 5, COL_GREEN);
    }
    if (!s_listsReady) UiText(UI_REGULAR, 13, 82, 600, COL_DIM, "Buscando fanart y capturas" UI_CH_ELLIPSIS, UI_LEFT);
    UiText(UI_BOLD, 12, 500, 140, COL_DIM, "VISTA PREVIA", UI_LEFT);
    UiPanel(500, 156, 732, 412, 12);
    if (s_sel >= BGROW_PICTURES)
    {
        if (s_bgPreview) UiImageFill(s_bgPreview, 506, 162, 720, 400, 8, (float)s_bgPreviewW, (float)s_bgPreviewH, D3DCOLOR_ARGB(255, 255, 255, 255));
        else UiText(UI_REGULAR, 16, 866, 362, COL_DIM, "Bajando" UI_CH_ELLIPSIS, UI_CENTER);
    }
    else UiText(UI_REGULAR, 16, 866, 362, COL_DIM, s_sel == BGROW_OWN ? "Elige una imagen con A" : "Se ve detr\xC3\xA1s del carrusel y de los detalles", UI_CENTER);
    DrawFooter("A:Usar|B:Volver", s_pending ? "Guardando" UI_CH_ELLIPSIS : NULL);
}

static void draw_names(void)
{
    int i, rows = 1 + (s_listsReady ? s_ss.names : 0);
    UiRect(0, 72, UI_WIDTH, UI_HEIGHT - 72, D3DCOLOR_ARGB(170, 8, 10, 16));
    draw_title("Nombre seg\xC3\xBAn regi\xC3\xB3n");
    UiPanel(48, 128, 760, 484, 14);
    for (i = 0; i < rows && i < 9; i++)
    {
        float y = 142 + i * 52.0f;
        if (i == s_sel) DrawSelectRow(58, y, 740, 46);
        if (i == 0) UiText(i == s_sel ? UI_BOLD : UI_REGULAR, 16, 82, y + 23, COL_TEXT, "Autom\xC3\xA1tico (como diga Ajustes)", UI_LEFT);
        else
        {
            UiText(i == s_sel ? UI_BOLD : UI_REGULAR, 16, 82, y + 23, COL_TEXT, s_ss.name[i - 1].text, UI_LEFT);
            UiText(UI_REGULAR, 13, 776, y + 23, COL_DIM, region_label(s_ss.name[i - 1].region), UI_RIGHT);
        }
    }
    if (!s_listsReady) UiText(UI_REGULAR, 14, 82, 600, COL_DIM, "Buscando en ScreenScraper" UI_CH_ELLIPSIS, UI_LEFT);
    else if (!s_ss.names) UiText(UI_REGULAR, 14, 82, 600, COL_DIM, "ScreenScraper no tiene este juego: usa Renombrar", UI_LEFT);
    DrawFooter("A:Usar|B:Volver", NULL);
}

static void draw_files(void)
{
    Pane *p = &s_pane;
    int i, shown = 0, first;
    char text[160];
    UiRect(0, 72, UI_WIDTH, UI_HEIGHT - 72, D3DCOLOR_ARGB(200, 8, 10, 16));
    draw_title(s_filesFor == GO_COVERS ? "Imagen propia para la portada" : "Imagen propia para el fondo");
    UiPanel(48, 128, UI_WIDTH - 96, 484, 14);
    UiTextFit(UI_BOLD, 15, 800, p->dir[0] ? p->dir : "Unidades", text, sizeof(text));
    UiText(UI_BOLD, 15, 66, 150, COL_TEXT, text, UI_LEFT);
    first = p->sel > 8 ? p->sel - 8 : 0;
    for (i = first; i < (int)p->items.size() && shown < 10; i++)
    {
        const FileEntry &e = p->items[i];
        float y = 172 + shown * 43.0f;
        int pic = !e.dir && is_picture(e.name.c_str());
        if (i == p->sel) DrawSelectRow(58, y, UI_WIDTH - 116, 38);
        UiTextFit(i == p->sel ? UI_BOLD : UI_REGULAR, 15, 900, e.name.c_str(), text, sizeof(text));
        UiText(i == p->sel ? UI_BOLD : UI_REGULAR, 15, 90, y + 19, e.dir || pic ? COL_TEXT : D3DCOLOR_ARGB(255, 90, 96, 112), text, UI_LEFT);
        if (e.dir) UiRoundRect(64, y + 12, 16, 12, 3, AccentColor(255), AccentColor(255));
        else if (pic) UiRoundRing(65, y + 10, 14, 18, 3, 2, COL_GREEN);
        shown++;
    }
    DrawFooter("A:Abrir / usar|B:Atr\xC3\xA1s", "Im\xC3\xA1genes .jpg, .png o .bmp");
}

void GameOptsDraw(void)
{
    if (!s_game) return;
    switch (s_state)
    {
    case GO_MENU: draw_menu(); break;
    case GO_COVERS: draw_covers(); break;
    case GO_BG: draw_bg(); break;
    case GO_NAMES: draw_names(); break;
    case GO_FILES: draw_files(); break;
    case GO_MOVE: draw_move(); break;
    case GO_DELETE: draw_delete(); break;
    }
}
