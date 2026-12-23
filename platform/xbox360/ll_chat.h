// LAIKA Launch - LAIKA 64's general chat (ll_chat.cpp): the same messages as LAIKA 64's lobby, read by anyone
// (/v1/chatread; /v1/chat with the account linked), written only with the LAIKA 64 profile linked (/v1/say: 80
// characters, 3 s apart); quick messages ("@qNN", read in the console's language) and emojis ("@eNN") as LAIKA 64's.
#ifndef LL_CHAT_H
#define LL_CHAT_H

#include <xtl.h>

void ChatStart(void);
// The newest message as one line ("name: text", the emojis left out; "" none yet): the home's section.
void ChatLast(char *out, int size);

// The screen: ChatScreenInput's CHAT_* (CHAT_LINK: the account to be linked - LAIKA Online > Cuenta).
enum { CHAT_STAY = 0, CHAT_BACK, CHAT_LINK };
void ChatScreenOpen(void);
int ChatScreenInput(WORD b);
void ChatScreenDraw(void);
// LAIKA Online's "Chat general" tab: drawn from `top` down (embedded: its footer with LB/RB); closed when it is left.
void ChatScreenDrawAt(float top, int embedded);
void ChatScreenClose(void);

#endif
