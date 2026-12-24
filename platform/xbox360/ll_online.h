// LAIKA Launch - LAIKA 64's online players, rooms and games, from the
// server's /v1/launch (no sign-in; the server keeps the answer 30 s, this
// asks every 30 s on its own thread).
#ifndef LL_ONLINE_H
#define LL_ONLINE_H

#define ONLINE_MAX_USERS 60
#define ONLINE_MAX_ROOMS 30

struct OnlineUser { char name[24]; char country[4]; int avatar; char status[44]; int inRoom; int playingS, ms, minutes; int plat; };   // ms, minutes: -1 not told; plat: what `status` is played on, 0 LAIKA 64, 1 Xbox 360
struct OnlineRoom { char host[24]; int avatar, players, size, locked; char game[64]; char name[44]; };
struct OnlineGame { char game[64]; int seconds; char players[124]; };

struct OnlineState
{
    int ok;                 // 0 not yet / no network, 1 answered
    DWORD at;               // GetTickCount() of the answer
    int online, roomCount, gameCount;
    int users, rooms, games;
    OnlineUser user[ONLINE_MAX_USERS];
    OnlineRoom room[ONLINE_MAX_ROOMS];
    OnlineGame game[ONLINE_MAX_ROOMS];
    // the general chat's newest message (a server that tells it: chatId 0 otherwise)
    int chatId, chatAvatar;
    char chatTag[24], chatText[200];
};

void OnlineStart(void);
// Asks again now (Y on the online page).
void OnlineRefresh(void);
// 1 while a screen shows the list (the home, LAIKA Online, the chat): asked every 30 s then, else seldom.
void OnlineSetWanted(int on);
// A copy of the latest answer.
void OnlineGet(OnlineState *out);

#endif
