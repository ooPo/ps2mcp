// What asks the part that stays, in its trial (docs/games.md): a module on the IOP that
// asks as ps2mcp.irx asks the EE's resident (ee_ask in console/iop/ps2mcp.c), since the
// emulator has no network adapter for a host to ask ps2mcp.irx itself through. A round,
// twice a second: it writes sixteen bytes to a place in the EE's memory, reads them back,
// and reads the most a request can of the game's program. The bytes written carry how many
// rounds have come back right, which the part says on the EE's side: a game's IOP may show
// nothing a module prints. They carry too what the IOP has free as SYSMEM says it, in all
// and in its largest piece, now and at the least seen, for scripts/game-stay --measure.
// The part has the IOP load it after ps2mcp's own modules.

#include <intrman.h>
#include <irx.h>
#include <loadcore.h>
#include <sifman.h>
#include <sysmem.h>
#include <thbase.h>

#include "../../../eeiop.h"

IRX_ID("ps2mcp_stay_answer", 1, 2);

enum {
    MAILBOX = 0x00088000,
    SCRATCH = 0x00090080,
    PROGRAM = 0x00100000,
    MOST = 16384,
    READ = EE_READ,
    WRITE = EE_WRITE
};

static struct {
    unsigned sequence, reply_address, done_address, write;
    unsigned char space, width;
    unsigned short reserved;
    unsigned address, count, unused;
    unsigned data[8];
} request __attribute__((aligned(16)));

static struct {
    unsigned sequence;
    int status;
    unsigned length, unused;
    unsigned char data[MOST + 16];
} reply __attribute__((aligned(16)));

static volatile unsigned done[4] __attribute__((aligned(16)));
static SifDmaTransfer_t transfer;
static iop_thread_t thread;

// One request, and whether an answer came within a second
static int ask(int what, int width, unsigned address, unsigned count) {
    static unsigned sequence;
    int state, i;
    request.sequence = ++sequence;
    request.reply_address = (unsigned)&reply & 0x1fffffff;
    request.done_address = (unsigned)done & 0x1fffffff;
    request.write = what;
    request.space = 0, request.width = width, request.reserved = 0;
    request.address = address, request.count = count;
    transfer.src = &request, transfer.dest = (void *)MAILBOX, transfer.attr = 0;
    transfer.size = what == WRITE ? sizeof request : 32;
    CpuSuspendIntr(&state);
    const int id = sceSifSetDma(&transfer, 1);
    CpuResumeIntr(state);
    for (i = 0; i < 1000 && sceSifDmaStat(id) >= 0; i++) {
        DelayThread(500);
    }
    sceSifSetSMFlag(FLAG_REQUEST);
    for (i = 0; i < 2000 && done[0] != sequence; i++) {
        DelayThread(500);
    }
    return done[0] == sequence && reply.sequence == sequence;
}

static void rounds(void *unused) {
    unsigned right = 0, least = ~0u, least_piece = ~0u;
    (void)unused;
    for (unsigned round = 1;; ++round) {
        int good = 1;
        const unsigned free = QueryTotalFreeMemSize(), piece = QueryMaxFreeMemSize();
        least = free < least ? free : least;
        least_piece = piece < least_piece ? piece : least_piece;
        request.data[0] = round, request.data[1] = right, request.data[2] = 0x600D600D, request.data[3] = ~round;
        request.data[4] = free, request.data[5] = least, request.data[6] = piece, request.data[7] = least_piece;
        good &= ask(WRITE, 4, SCRATCH, 8) && reply.status == 0 && reply.length == 0;
        good &= ask(READ, 1, SCRATCH, 16) && reply.status == 0 && reply.length == 16;
        for (int i = 0; i < 16; ++i) {
            good &= reply.data[i] == ((const unsigned char *)request.data)[i];
        }
        good &= ask(READ, 0, PROGRAM, MOST) && reply.status == 0 && reply.length == MOST;
        right += good;
        DelayThread(500000);
    }
}

int _start(int argc, char **argv) {
    (void)argc, (void)argv;
    thread.attr = TH_C, thread.thread = rounds, thread.stacksize = 0x1000, thread.priority = 40;
    const int number = CreateThread(&thread);
    if (number < 0 || StartThread(number, 0) < 0) {
        return MODULE_NO_RESIDENT_END;
    }
    return MODULE_RESIDENT_END;
}
