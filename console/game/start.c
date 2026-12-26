// The loader's start of a game: a piece of the loader, which programs.c includes, and the one
// place the loader knows of games. What it starts is the rest of this folder.

#include "start.h"

// Starts a game with ps2mcp beside it (docs/games.md): the disc's own program, or the one
// at a path. The loader goes as it does for a hand-over, and so does ps2mcp.irx once the
// game restarts the IOP. What's left is the part that stays, under where programs load,
// which has the game's IOP load ps2mcp.irx's build for a game once the game has settled.
// The host connects again then, to the same address, and finds less: HELLO says what.
static unsigned int bay_ask(void *module, unsigned int size);

static __attribute__((unused)) int start_game(int argc, char *argv[], int control) {
    static int record[2] __attribute__((aligned(64)));
    static const char *game_addresses[3];
    // "cdrom0:" with no file is the program the disc itself names
    const char *problem = game_check(argc && strcmp(argv[0], "cdrom0:") ? argv[0] : NULL);
    unsigned int since;
    char line[80];
    int i;

    record[0] = RECORD_STARTED;
    record[1] = problem ? P2MC_NOT_FOUND : P2MC_OK;
    if (problem)
        printf("ps2mcp: no game started: %s\n", problem);
    else {
        sprintf(line, "Starting %.48s with ps2mcp beside it", game_name);
        screen_row(ROW_NOTE, "", COLOUR_DIM, "");
        screen_row(ROW_NOW, "Now", COLOUR_BUSY, line);
    }
    if (control >= 0)
        write(control, record, sizeof(record));
    if (problem)
        return record[1];
    if (control >= 0)
        close(control);
    // Half a second, for the answer to leave before the game resets the IOP.
    for (since = ee_count(); ee_count() - since < 147456000;) {
    }
    // The bay is shut down by its driver, so the driver loaded beside the game powers the
    // adapter on itself, as this loader's does: on an SCPH-70011 a driver that took over an
    // adapter another had just powered on never got the network up beside the game.
    bay_ask(baystop_irx, size_baystop_irx);
    DIntr();
    ee_kmode_enter();
    watch_bits = 0;
    breakpoints_set(0);
    display_trap_remove();
    ee_kmode_exit();
    EIntr();
    program_running = 0;
    for (i = 0; i < 3; i++)
        game_addresses[i] = addresses[i];
    // A second argument is the seconds a host has to say hello beside the game, before the
    // part that stays has the console started again: without one a game ps2mcp couldn't
    // stay beside is a console nothing reaches until its button is pressed.
    beat_seen = 0; // the game's IOP has a module of ps2mcp's that gives no beat
    game_watchdog = argc > 1 ? strtoul(argv[1], NULL, 10) : 0;
    if (game_watchdog)
        printf("ps2mcp: the console starts again if no host has said hello %u s into the game\n", game_watchdog);
    game_go(game_addresses, 0, NULL, NULL, 0);
    return P2MC_IO;
}
