// The link to the IOP as a program speaks it with no interrupt handler and nothing of
// PS2SDK's. From Project Tabula's EELOAD (its eeload/link.h, Naomi's own and under the same
// licence), taken whole for the part's loading of a program (load.c). Commands and remote calls are
// in PS2SDK's public layouts (sifcmd.h, sifrpc-common.h). An answer is waited for by
// watching the channel it comes in on stop. Buffers are written and read by the addresses
// that go around the cache, since they're the DMA controller's to fill and send.

typedef unsigned char u8;
typedef signed int s32;
typedef unsigned int u32;

// clang-format off
enum {
    K_LoadExecPS2 = 0x06, K_ExecPS2 = 0x07, K_SleepThread = 0x32, K_FlushCache = 0x64,
    K_SifDmaStat = 0x76,
    K_SifSetDma = 0x77, K_SifSetDChain = 0x78, K_SifSetReg = 0x79, K_SifGetReg = 0x7A,

    IOP_BUFFER = 2, IOP_FLAGS = 4, // The link's registers, by the kernel's numbers
    LINK_UP = 0x10000, COMMANDS_UP = 0x20000, STARTED = 0x40000,

    START = 0x80000002, SET_NUMBER = 0x80000001, RESET = 0x80000003,
    FETCH = 0x8000000C, // The IOP asks for memory of this side's
    CALL_END = 0x80000008, BIND = 0x80000009, CALL = 0x8000000A,
    INTERRUPT_AND_END = 0x44, // A transfer's attributes: the IOP is told, and its chain ends
    WORDS = 32,
};
// clang-format on

#define D5_CHCR (*(volatile u32 *)0x1000C000) // The channel from the IOP, which is going or not
#define SERIAL (*(volatile u8 *)0x1000F180)

struct Arguments { // As the kernel fills it in for a program's start-up code
    s32 count;
    char *text[16];
    char kept[256];
};

struct Transfer {
    u32 from, to;
    s32 size;
    u32 attributes;
};

// A call of the kernel's. Sony's kernel doesn't hand back every register as it found it,
// which Tabula's does and its EELOAD leaned on: here the compiler is told so, and the call
// is kept a function of its own so that nothing is carried across it in a register the
// caller's side of a function call wouldn't keep.
__attribute__((noinline)) static s32 sys(s32 number, u32 a, u32 b, u32 c, u32 d) {
    register s32 v1 __asm__("$3") = number;
    register u32 a0 __asm__("$4") = a;
    register u32 a1 __asm__("$5") = b;
    register u32 a2 __asm__("$6") = c;
    register u32 a3 __asm__("$7") = d;
    register s32 v0 __asm__("$2");
    __asm__ volatile("syscall" : "=r"(v0) : "r"(v1), "r"(a0), "r"(a1), "r"(a2), "r"(a3)
                     : "memory", "$1", "$8", "$9", "$10", "$11", "$12", "$13", "$14", "$15", "$24", "$25", "hi", "lo");
    return v0;
}

static u32 out[WORDS] __attribute__((aligned(64)));
static u32 in[WORDS] __attribute__((aligned(64)));
static u32 got[WORDS] __attribute__((aligned(64))); // Not on a line with `in`, which is read around the cache
static u32 answer[16] __attribute__((aligned(64)));

#define AROUND_THE_CACHE(what) ((__typeof__(&(what)[0]))((u32)(what) | 0x20000000))

static void say(const char *text) {
    while (*text) {
        SERIAL = (u8)*text++;
    }
}

// A command of `words` after its header, already in `out`, with `bytes` of memory sent ahead
// of it to `to` in the IOP's memory when there are any. It has gone when this returns.
static void send(u32 id, u32 option, u32 words, const void *memory, u32 to, u32 bytes) {
    u32 *packet = AROUND_THE_CACHE(out);
    struct Transfer transfers[2];
    u32 count = 0;
    packet[0] = (16 + words * 4) | bytes << 8;
    packet[1] = to;
    packet[2] = id;
    packet[3] = option;
    if (bytes) {
        transfers[count++] = (struct Transfer){(u32)memory, to, (s32)bytes, 0};
    }
    transfers[count++] = (struct Transfer){(u32)out, (u32)sys(K_SifGetReg, IOP_BUFFER, 0, 0, 0), (s32)(16 + words * 4),
                                           INTERRUPT_AND_END};
    s32 sent;
    do {
        sent = sys(K_SifSetDma, (u32)transfers, count, 0, 0);
    } while (sent == 0);
    while (sys(K_SifDmaStat, (u32)sent, 0, 0, 0) >= 0) {
    }
}

// The next command from the IOP with this id: the channel stops when one is in. It stops as
// well when the IOP has sent memory with no command, so a command is taken once and its
// place cleared. A command that asks for memory of this side's is answered with it on the
// way: the memory goes ahead of a call's end that says what it's the end of.
static const u32 *receive(u32 id) {
    for (;;) {
        while (D5_CHCR & 0x100) {
        }
        u32 *packet = AROUND_THE_CACHE(in);
        for (u32 i = 0; i < WORDS; ++i) {
            got[i] = packet[i];
        }
        packet[2] = 0;
        sys(K_SifSetDChain, 0, 0, 0, 0);
        if (got[2] == FETCH) {
            u32 *reply = AROUND_THE_CACHE(out);
            for (u32 i = 4; i < 16; ++i) {
                reply[i] = got[i];
            }
            reply[8] = FETCH;
            send(CALL_END, 0, 12, (const void *)got[8], got[9], got[10]);
            continue;
        }
        if (got[2] == id) {
            return got;
        }
    }
}

// Commands, then remote calls: the IOP is told where this takes commands, and says when it
// has calls ready by setting the EE's number 0. It says so once for each time it starts, to
// the first that asks: Sony's IOP gives a second asking no answer. So a program that didn't
// start the IOP itself asks only when the link's word 2 says nobody has, which is how a
// program's library knows too (docs/ee-kernel/loadexec.md).
static void start_link(int started_the_iop) {
    u32 *packet = AROUND_THE_CACHE(out);
    sys(K_SifSetDChain, 0, 0, 0, 0);
    packet[4] = (u32)in;
    send(START, 0, 1, 0, 0, 0);
    if (started_the_iop || !sys(K_SifGetReg, 0x80000002, 0, 0, 0)) {
        packet[4] = 0;
        send(START, 1, 1, 0, 0, 0);
        receive(SET_NUMBER);
        sys(K_SifSetReg, 0x80000002, 1, 0, 0);
    }
}

// A server of the IOP's by its number: what calls to it name, and where on the IOP what a
// call sends goes. 0 if there's none.
static u32 bind(u32 service, u32 *buffer) {
    u32 *packet = AROUND_THE_CACHE(out);
    for (u32 i = 4; i < 14; ++i) {
        packet[i] = 0;
    }
    packet[5] = (u32)out;
    packet[7] = (u32)answer; // The client's, which only comes back
    packet[8] = service;
    send(BIND, 0, 5, 0, 0, 0);
    const u32 *bound = receive(CALL_END);
    *buffer = bound[10];
    return bound[9];
}

// A call of a bound server: `bytes` of `sent`, which starts on a 64th byte and is a count
// of 16s, go to its buffer, and its answer's first `answer_bytes` come back in `answer`,
// read around the cache.
static const u32 *call(u32 server, u32 buffer, u32 number, const void *sent, u32 bytes, u32 answer_bytes) {
    u32 *packet = AROUND_THE_CACHE(out);
    u32 *result = AROUND_THE_CACHE(answer);
    result[0] = result[1] = 0;
    packet[4] = packet[6] = 0;
    packet[5] = (u32)out;
    packet[7] = (u32)answer;
    packet[8] = number;
    packet[9] = bytes;
    packet[10] = (u32)answer;
    packet[11] = answer_bytes;
    packet[12] = 1; // An answer is wanted
    packet[13] = server;
    send(CALL, 0, 10, sent, buffer, bytes);
    receive(CALL_END);
    return result;
}
