// LAIKA Launch - LAIKA 64's Social (proto_social.png): the messages, the friends and their requests, the rankings,
// with the linked account (the server takes LAUNCH's device token as the player's: /v1/convs, conv, dm, friends,
// requests, answer, friend, suggest, rank, week, top, stats). LAIKA Online's page holds it as tabs, its players'
// list one of them ("En línea", ll_screens.cpp).
#ifndef LL_SOCIAL_H
#define LL_SOCIAL_H

#include <xtl.h>

void SocialStart(void);
// Nobody at the console (the screen saver, 20 minutes untouched): the server is not asked meanwhile.
void SocialSetIdle(int idle);
// "No molestar" (START): nothing asked while LAIKA Online's page is closed, no notices of messages or requests.
void SocialSetQuiet(int quiet);
// Messages not read plus friendships asked (the home's LAIKA Online tile shows a dot).
int SocialPending(void);
// The news since the last call, one each time: a message or a friendship asked (the notices); 0 none.
int SocialNews(char *who, int whoSize, char *title, int titleSize, char *sub, int subSize, int *avatar);

// The page's tabs; SocialWantTab: the one the page opens on next (the home's LAIKA Online tiles).
enum { SOC_INBOX = 0, SOC_REQ, SOC_FRIENDS, SOC_ONLINE, SOC_CHAT, SOC_RANK, SOC_SEARCH, SOC_COUNT };
void SocialWantTab(int tab);
// What the home's tiles show: messages not read, friendships asked, friends online and all (-1 not read yet).
void SocialCounts(int *unread, int *requests, int *friendsOn, int *friends);

// The screen (LAIKA Online's page): SocialScreenInput 1 when it took B (a conversation or a profile closed).
void SocialScreenOpen(void);
int SocialScreenInput(WORD b);
void SocialScreenDraw(void);
void SocialScreenClose(void);

// A request as the linked player (/v1/<cmd>?g=..&t=..&<query>): 1 when the server said OK.
int SocialRequest(const char *cmd, const char *query);

// "En línea"'s players: 1 a friend, 2 a friendship asked (this session), 0 neither; asking it; writing to a friend.
int SocialFriendState(const char *name);
void SocialAddFriend(const char *name);
void SocialOpenChat(const char *name);

// The "En línea" tab: the players, rooms and games (ll_screens.cpp), its title row left to the tabs.
int OnlineTabInput(WORD b);
void OnlineTabDraw(void);

#endif
