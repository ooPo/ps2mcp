// ps2mcp.irx: the module resident on the IOP. It holds the network's end of the link and
// answers the wire protocol (docs/protocol.md), one host at a time.
//
// It answers HELLO, PING, READ and WRITE in the IOP's address space, and RUN, for a module on
// the IOP or a program on the EE. It gives the IOP two devices: host:, whose files are the
// host's, asked for over the link, and tty:, whose writes go to the host as TTY events, so
// what any program prints is seen there. A third, ps2mcp:, is how the loader on the EE tells
// this module things.
//
// An access that raises an exception (an address error, a bus error) is caught and answered
// with FAULT. PS2SDK's ioptrap.irx, loaded before this, hands the exception to on_fault, which
// sends the thread to a landing that jumps back to where the access was started from.
//
// Its arguments are the console's address, netmask and gateway, as dotted numbers, and then
// the address, in hexadecimal, of the buffer on the EE the loader takes a program's arguments
// in.
//
// Threads: the listener reads every frame from the link, answers what's quick itself, and
// hands a reply to a host: request to the thread waiting for it. The runner does RUN, which
// can't be done on the listener: loading a program reads host: files, whose replies the
// listener has to be free to read. The talker sends what tty: has been given.
//
// Built with -DGAME it's the module for a game's IOP, where most games leave under 200 KB
// (docs/games.md): a quarter of the payload, so its three buffers are 4 KB each, no RUN and
// no host: or ps2mcp: device, which a game that's running has no use for, and so no
// runner, no sequences and no beat, and smaller stacks. The rest is as it is: memory on
// both sides, the controller, and what the game prints.

#include <cdvdman.h>
#include <dev9.h>
#include <intrman.h>
#include <ioman.h>
#include <ioptrap.h>
#include <irx.h>
#include <kerr.h>
#include <loadcore.h>
#include <modload.h>
#include <ps2ip.h>
#include <setjmp.h>
#include <sifcmd.h>
#include <sifman.h>
#include <sio2man.h>
#include <timrman.h>
#include <stdio.h>
#include <sysclib.h>
#include <sysmem.h>
#include <thbase.h>
#include <thsemap.h>

#include "eeiop.h"
#include "protocol.h"

#define MODNAME "ps2mcp"
#define VERSION P2MC_STUB_VERSION
IRX_ID(MODNAME, 1, 0);

// Which of the two it's built as. This is the one place that's asked: the pieces say
// `if (BESIDE_GAME)` where the two differ, in C, and what one of them has no use for is
// left out of it by the compiler, as code nothing reaches.
// And the most payload a frame carries either way. The host is told, and asks for no more.
#ifdef GAME
#define BESIDE_GAME 1
#define MAX_PAYLOAD 4096
#define TTY_RING 1024
#else
#define BESIDE_GAME 0
#define MAX_PAYLOAD 16384
#define TTY_RING 4096
#endif
#define FILE_CHUNK 8192
#define RUN_MAX 512

static unsigned char request[MAX_PAYLOAD] __attribute__((aligned(4)));

// A reply's payload: the status, then the body.
struct reply {
    int status;
    unsigned char body[MAX_PAYLOAD - 4];
};
static struct reply reply __attribute__((aligned(4)));

static char addresses[3][16];
static int link = -1; // the socket a host is on, or -1
static int send_lock;

#include "link.c"
#include "memory.c"
#include "devices.c"
#include "run.c"
#include "ee.c"
#include "sequence.c"
#include "pad.c"
#include "answer.c"
#include "threads.c"

static int start_thread(void (*entry)(void *), int priority, int stack) {
    iop_thread_t thread;
    int id;
    thread.attr = TH_C;
    thread.option = 0;
    thread.thread = entry;
    thread.stacksize = stack;
    thread.priority = priority;
    id = CreateThread(&thread);
    return id < 0 || StartThread(id, NULL) < 0 ? -1 : 0;
}

// Puts the SPU2 on the bus. After a reset of the IOP its registers, at 0x1f900000, aren't
// there: an access is a bus error until a sound library sets the bus up for them, as
// PS2SDK's libsd does first thing with these six writes. Nothing of the SPU2 itself is
// touched, so it's as the reset left it, and reachable.
static void spu2_map(void) {
    *(volatile unsigned int *)0xbf801404 = 0xbf900000;
    *(volatile unsigned int *)0xbf80140c = 0xbf900800;
    *(volatile unsigned int *)0xbf8010f0 |= 0x80000;
    *(volatile unsigned int *)0xbf801570 |= 8;
    *(volatile unsigned int *)0xbf801014 = 0x200b31e1;
    *(volatile unsigned int *)0xbf801414 = 0x200b31e1;
}

int _start(int argc, char *argv[]) {
    int i;

    for (i = 0; i < 3 && i + 1 < argc; i++) {
        unsigned int length = strlen(argv[i + 1]);
        if (length < sizeof(addresses[i]))
            memcpy(addresses[i], argv[i + 1], length + 1);
    }
    if (argc < 4)
        addresses[0][0] = 0;
    if (argc >= 5) {
        ee_buffer = (void *)strtoul(argv[4], NULL, 16);
        ee_idle = ee_buffer != NULL;
    }
    if (argc >= 6)
        ee_memory = (void *)strtoul(argv[5], NULL, 16);
    if (argc >= 7 && strlen(argv[6]) < sizeof(bay))
        memcpy(bay, argv[6], strlen(argv[6]) + 1);
    if (argc >= 8 && strlen(argv[7]) < sizeof(watch) && memcmp(argv[7], "-", 2))
        memcpy(watch, argv[7], strlen(argv[7]) + 1);
    if (!BESIDE_GAME && watch[0]) {
        static const char game[] =
            "no host said hello beside a game in the time given; the console was started again from its ROM";
        memcpy(last, game, sizeof(game));
    }
    if (!BESIDE_GAME && argc >= 9) {
        static const char *const who[] = {"no beat from the IOP", "the EE didn't take what a host asked",
                                          "the adapter didn't start", "a host asked for it"};
        static const char *const done[] = {"nothing more is tried", "the IOP was started afresh",
                                           "the console was started again from its ROM",
                                           "the console was started again from its ROM, by the IOP"};
        static const char *const was[] = {"the loader was idle", "a program was running", "a module was starting",
                                          "a game was running"};
        const unsigned int word = strtoul(argv[8], NULL, 16);
        char *to = last + sprintf(last, "%s", who[word >> 21 & 3]);
        if ((word >> 21 & 3) != 3)
            to += sprintf(to, " for %u s", word >> 4 & 255);
        to += sprintf(to, " while %s; %s", was[word >> 17 & 3], done[word >> 19 & 3]);
    }

    // Beside a game neither: a timer taken and set counting is one the game may be using
    // (Tekken 5's IOP answered nothing more once it was), no sequence is offered there to
    // time with it, and the SPU2 is on the bus as the game has put it.
    if (!BESIDE_GAME) {
        sequence_setup();
        spu2_map();
    }
    send_lock = semaphore(1);
    call_lock = semaphore(1);
    call_done = semaphore(0);
    tty_sema = semaphore(0);
    serve_sema = semaphore(0);
    run_sema = semaphore(0);
    exec_done = semaphore(0);

    set_exception_handler(EXCEPTION_AdEL, on_fault);
    set_exception_handler(EXCEPTION_AdES, on_fault);
    set_exception_handler(EXCEPTION_IBE, on_fault);
    set_exception_handler(EXCEPTION_DBE, on_fault);

    // The console: whatever had it lets go, and descriptors 0 and 1 are opened on ours.
    close(0);
    close(1);
    DelDrv("tty");
    AddDrv(&tty_device);
    open("tty00:", O_RDONLY);
    open("tty00:", O_WRONLY);
    if (BESIDE_GAME) { // no host: or ps2mcp: device, no runner and no beat, and smaller stacks
        if (start_thread(listener, 0x40, 0x1000) < 0 || start_thread(server, 0x40, 0x2000) < 0 ||
            start_thread(talker, 0x44, 0x1000) < 0 || start_thread(watcher, 0x46, 0x800) < 0)
            return MODULE_NO_RESIDENT_END;
        return MODULE_RESIDENT_END;
    }
    DelDrv("host");
    AddDrv(&host_device);
    AddDrv(&control_device);

    if (start_thread(listener, 0x40, 0x2000) < 0 || start_thread(server, 0x40, 0x2000) < 0 ||
        start_thread(runner, 0x48, 0x4000) < 0 || start_thread(talker, 0x44, 0x1000) < 0 ||
        start_thread(watcher, 0x46, 0x1000) < 0)
        return MODULE_NO_RESIDENT_END;
    if (start_thread(beater, 0x41, 0x800) < 0)
        return MODULE_NO_RESIDENT_END;
    return MODULE_RESIDENT_END;
}
