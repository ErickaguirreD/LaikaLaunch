// LAIKA Launch - the Xbox 360 games' time for the global ranking (ll_play360.cpp): read from what LAUNCH's plugin
// logged, sent to the server (/v1/played360) as the linked player.
#pragma once
#include <vector>
#include "ll_games.h"

// The sittings logged since the last time, of the library's Xbox 360 and Arcade games: their minutes put aside to send.
void Play360Collect(const std::vector<Game> &games);
// The minutes put aside sent, on a thread of its own (those not sent wait for the next start).
void Play360Send(void);
// The library's Xbox 360 and Arcade games' names by title ID, for the plugin to say which one is playing.
void Play360Names(const std::vector<Game> &games);
