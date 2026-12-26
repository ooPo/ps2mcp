// A module that prints more than ps2mcp's module holds at once, from its own start and
// without waiting, as a probe that times the IOP does: 300 numbered lines, some 12 KB. Every
// line is to reach the host, or the host be told how much didn't. For scripts/console-test's case flood.

#include <intrman.h>
#include <irx.h>
#include <loadcore.h>
#include <stdio.h>
#include <sysclib.h>

IRX_ID("flood_iop", 1, 0);

int _start(int argc, char *argv[]) {
    int i, state, off = argc > 1 && !strcmp(argv[1], "off");
    // With "off" the lines are printed with interrupts off, where nothing can wait for room:
    // what doesn't fit is lost, and the host is to be told how much.
    if (off)
        CpuSuspendIntr(&state);
    for (i = 1; i <= 300; i++)
        printf("flood_iop: line %03d of 300, and some more to fill it\n", i);
    if (off)
        CpuResumeIntr(state);
    printf("flood_iop finished\n");
    return MODULE_NO_RESIDENT_END;
}
