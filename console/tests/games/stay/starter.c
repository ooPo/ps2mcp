// Starts a disc's game with the part that stays beside it (docs/games.md), in Project
// Emotion's emulator under Sony's BIOS, for scripts/game-stay and scripts/game-net. All it
// does is the loader's own start of a game (console/game/start.h), with the trial's asker as
// one more module for the IOP. It's linked high in memory, at 0x1F00000. Never run on a
// console.
//
// -DPLAIN starts the game with no part, for comparison; -DMEASURE gives the IOP the asker
// alone, for what the game leaves free with nothing of ps2mcp there; -DHOST gives it no
// asker, so the mailbox is ps2mcp.irx's alone, for a host that connects.

#include <fcntl.h>
#include <kernel.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "../../../game/start.h"

extern unsigned char answer_irx[];
extern unsigned int size_answer_irx;

int main(void) {
    static const char* const addresses[3] = {"192.168.0.10", "255.255.255.0", "192.168.0.1"};
    const char* problem = game_check(NULL);
    if (problem) {
        printf("starter: %s\n", problem);
        SleepThread();
    }
    int how = 0;
#ifdef PLAIN
    how |= GAME_PLAIN;
#endif
#ifdef MEASURE
    how |= GAME_NO_MODULES;
#endif
#ifdef HOST
    game_go(addresses, how, NULL, NULL, 0);
#else
    game_go(addresses, how, "asker", answer_irx, size_answer_irx);
#endif
    return 0;
}
