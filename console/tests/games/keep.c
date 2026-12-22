// What a program can leave behind for the one started after it, toward a part of ps2mcp
// that stays on the EE through a game (docs/games.md). Run in Project Emotion's emulator
// under Sony's BIOS by scripts/game-keep; never on a console, where a program that starts
// another this way ends ps2mcp's part and costs the button.
//
// Known already, from Project Tabula's records of a console: ExecPS2 clears no memory and a
// program's interrupt handler is no longer called after it; LoadExecPS2 clears memory from
// 0x80000 up and restarts the IOP; a function given with SetSyscall outlasts both.
//
// Asked here, each by a start of this same program again:
//   1. ExecPS2 straight to the program's start: is the first run's handler still called,
//      and are marks left under the program and above it still there?
//   2. ExecPS2 to a few instructions that add the handler and then go on to the program's
//      start: is the handler called once the program's own start-up code has run? If so a
//      program ps2mcp starts needs nothing of the kernel changed to keep a handler.
//   3. The same again, to see it holds a second time.

#include <kernel.h>
#include <stdio.h>

enum { VBLANK = 2, UNDER = 0x000F0000, ABOVE = 0x01800000, MARK = 0x4B454550 };

extern void *_gp;
extern void __start(void);

// Kept from one run to the next: in data, which the start-up code doesn't clear
int run = 1;
volatile int ticks = 1;
int handler_number = -1;
char argument_0[] = "keep";
char *arguments[2] = {argument_0, 0};

static int tick(int cause) {
    (void)cause;
    ++ticks;
    ExitHandler();
    return 0;
}

// Where ExecPS2 goes in runs 2 and 3: the handler added, then the program's own start
static void resident_start(void) {
    handler_number = AddIntcHandler(VBLANK, tick, 0);
    EnableIntc(VBLANK);
    __start();
}

static int counted(void) {
    const int before = ticks;
    for (volatile int i = 0; i < 20000000; ++i) {
    }
    return ticks - before;
}

int main(void) {
    volatile unsigned *under = (volatile unsigned *)UNDER;
    volatile unsigned *above = (volatile unsigned *)ABOVE;
    if (run == 1) {
        handler_number = AddIntcHandler(VBLANK, tick, 0);
        EnableIntc(VBLANK);
        printf("keep: run 1: the handler is number %d and was called %d times in a while\n", handler_number, counted());
        *under = *above = MARK;
    } else {
        printf("keep: run %d: the handler was called %d times in a while; added as number %d\n", run, counted(),
               handler_number);
        printf("keep: run %d: the mark under the program is %s and the one above is %s\n", run,
               *under == MARK ? "there" : "gone", *above == MARK ? "there" : "gone");
    }
    if (run == 4) {
        printf("keep: all finished\n");
        SleepThread();
    }
    ++run;
    // Run 2 is started plainly; runs 3 and 4 through the instructions that add the handler
    ExecPS2(run == 2 ? (void *)__start : (void *)resident_start, &_gp, 1, arguments);
    printf("keep: ExecPS2 came back\n");
    return 0;
}
