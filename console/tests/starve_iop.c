// A module that takes all the IOP's time for a while, or for good: the trial of
// docs/supervision.md's beat. Its thread, above every thread of ps2mcp's and the network's,
// spins without sleeping for the seconds it's given (30 if none), so nothing answers a host
// until it's done. "die" has the thread read a word at an odd address instead: an exception
// nothing has asked to catch.

#include <irx.h>
#include <loadcore.h>
#include <stdio.h>
#include <sysclib.h>
#include <thbase.h>

IRX_ID("starve_iop", 1, 0);

static int seconds = 30;
static int die;
static int wait; // seconds before it begins, its second argument

static void starve(void *unused) {
    iop_sys_clock_t start, now;
    u32 s, us;

    (void)unused;
    DelayThread(500000 + wait * 1000000); // for what the start printed to leave, and what's asked for
    if (die) {
        volatile unsigned int odd = 0x00100001; // hidden from the compiler, which knows better
        seconds = *(volatile int *)odd;
    }
    GetSystemTime(&start);
    do {
        GetSystemTime(&now);
        // The low word alone, which wraps every 116 s and still gives the difference. With
        // the high word left in, an IOP up for two minutes was done at once.
        now.lo -= start.lo;
        now.hi = 0;
        SysClock2USec(&now, &s, &us);
    } while ((int)s < seconds);
    printf("starve_iop: done, after %d s\n", seconds);
}

int _start(int argc, char *argv[]) {
    iop_thread_t thread;
    int id;

    if (argc > 1 && argv[1][0] == 'd')
        die = 1;
    else if (argc > 1)
        seconds = strtol(argv[1], NULL, 10);
    if (argc > 2)
        wait = strtol(argv[2], NULL, 10);
    memset(&thread, 0, sizeof(thread));
    thread.attr = TH_C;
    thread.thread = starve;
    thread.priority = 8;
    thread.stacksize = 0x1000;
    id = CreateThread(&thread);
    if (id <= 0 || StartThread(id, NULL))
        return MODULE_NO_RESIDENT_END;
    if (die)
        printf("starve_iop: reading a word at an odd address\n");
    else
        printf("starve_iop: taking the IOP for %d s\n", seconds);
    return MODULE_RESIDENT_END;
}
