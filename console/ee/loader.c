// ps2mcp.elf: the loader. It starts the IOP afresh, loads the network's modules and ps2mcp.irx
// from inside itself, shows the address the console is listening on (screen.h has what's on
// the television), and then waits to be given programs to start, and takes the EE back when
// one ends.
//
// It's linked high in memory (scripts/build-console says where), out of the way of the
// programs it starts, which load from 0x00100000 as PS2 programs do.
//
// The console's address, netmask and gateway are its three arguments if it has them. Otherwise
// they come from IPCONFIG.DAT, three dotted numbers with spaces between, as ps2link's is. It's
// looked for beside this program first, wherever that is (a memory card, a USB drive), and
// that's done before the IOP is started afresh, with the modules of whatever started the
// loader. Then in mc0:/SYS-CONF, where ps2link's is kept. Without either they're 192.168.0.10,
// 255.255.255.0 and 192.168.0.1, as ps2link's are. The screen says which it was.
//
// A program to start comes from ps2mcp.irx as a SIF command, SIF_EXEC, with RUN's payload sent
// along into exec_buffer. The loader loads the program, tells the module how that went by
// writing a record to its ps2mcp: device, and hands the EE to the program with ExecPS2, which
// ends every thread of the loader's. Its code and data stay where they are.
//
// Getting the EE back. Two things send a program that ends to the loader:
//
// - Its own Exit, which a program calls when its main returns or it calls exit, and which
//   would otherwise start the console's browser and take the IOP's modules with it. After a
//   program is loaded and before it's started, the loader finds the Exit syscall in it (the
//   two instructions `li v1, 4` and `syscall`) and puts a jump to exit_landing in its place,
//   which keeps the exit code and calls ExecPS2 on the loader's entry. A program in which
//   that isn't found is started all the same, and its exit is the console's.
// - The exceptions a program dies of, which the kernel is told to send to crash_vector
//   (entry.S). The registers are kept, and the program is sent to crash_landing, which calls
//   ExecPS2 on the loader's entry too.
//
// - STOP and RESET from the host, which ps2mcp.irx passes on by setting a bit of the SIF's
//   SMFLG register, the one thing the IOP can change that the EE can see without the EE's
//   help. A program isn't started at its own entry but through program_shim (entry.S),
//   which leaves two things of the loader's with it, the resident: a handler on the vertical
//   blank's interrupt, which looks at SMFLG sixty times a second, and a thread of the highest
//   priority, which the handler wakes and which calls ExecPS2 on the loader's entry. The
//   loader has the same two while it waits, for a RESET.
//
// Either way the loader starts again from its first instruction, with its .bss cleared and
// its .data as it was left, which is where what has to be remembered is kept. It finds `warm`
// set, leaves the IOP alone, tells the module how the program ended, and waits for the next.
//
// The EE's memory. The same handler and thread answer READ and WRITE for the EE's addresses,
// beside the loader or a program alike. ps2mcp.irx puts the request in memory_request with
// the SIF's DMA, which needs nothing of the program, and sets a third bit of SMFLG. The
// thread makes the accesses in kernel mode, so that every address the kernel has is reachable,
// with the exceptions sent to on_crash as a program's are: one raised here is answered with
// FAULT. The answer goes back by the kernel's own SifSetDma, to where the request said.
//
// Sequences. A SEQUENCE comes the same way as a READ, and the same thread runs its steps, in
// kernel mode, back to back, with the EE's Count register for a clock. With interrupts off
// if it was asked for, nothing else runs until the last step is done.
//
// Pictures. The GS's memory is read back as the GS allows it, a rectangle sent out through
// VIF1's FIFO, into capture_buffer, which ps2mcp.irx then reads as memory. It's done with
// interrupts off and when neither VIF1's nor the GIF's DMA is under way, in one go, so a
// picture is of one moment. What the GS is showing can't be asked of it (the registers that
// say are write-only), so the rectangle is the host's to give.
//
// What's being shown. The GS's registers that say (PMODE, DISPFB, DISPLAY and their
// neighbours, at 0x12000000) can be written and not read, so they're watched instead. The
// kernel maps them with one entry of the TLB, a pair of 64 KiB pages. The loader puts a
// pair of 4 KiB pages in its place: the first, with those registers, marked invalid, and the
// second, with CSR and the others that are read all the time, valid. An access to the first
// then raises an exception, which comes to on_crash like any other; display_trap does what
// the instruction was doing through the kernel's own address for the register, keeps what
// was written in display_registers, and goes on after the instruction, taking the branch
// itself if the instruction was in a branch's delay slot. If it meets an instruction it
// doesn't know it puts the kernel's entry back, and the program goes on unwatched.
//
// A REBOOT is the third bit: the same thread starts the whole console again from its ROM
// (reboot_console), and ps2mcp isn't there after unless the console starts it by itself.
//
// A RESET clears `warm` first, so the loader starts as it did the first time: the IOP afresh,
// the modules loaded again. The loader may also be started by something that isn't its own
// resident, a kernel that watches SMFLG for it when a program has left no resident behind:
// so a loader that starts and finds RESET's bit still set starts as the first time too.
//
// What it can't do: stop a program that keeps interrupts off, takes the vertical blank's
// interrupt away, or writes over the loader, which is at the top of memory where a heap of
// 25 MB would reach it. A program that resets the IOP loses ps2mcp.irx with it, and the
// console then needs its reset button.
//
// Built with -DSELFTEST, it loads no modules and takes no commands, but runs test programs
// from host: one after another and writes what became of each to host:selftest.log: for
// trying the way back in an emulator, with no network.

#include <debug.h>
#include <fcntl.h>
#include <iopcontrol.h>
#include <iopheap.h>
#include <kernel.h>
#include <loadfile.h>
#include <setjmp.h>
#include <sbv_patches.h>

#include "handover.h"
#include <sifcmd.h>
#include <sifrpc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "protocol.h"
#include "screen.h"

#define SIF_EXEC 20
#define RUN_MAX 512
#define MAX_ARGUMENTS 16

// The records written to ps2mcp.irx's device.
#define RECORD_STARTED 1
#define RECORD_ENDED 2
#define RECORD_CONSOLE 3
#define ENDED_EXITED 1
#define ENDED_CRASHED 2
#define ENDED_STOPPED 3

// The bits of SMFLG that ps2mcp.irx sets. The SIF's own are 0x10000 and up. The register is
// reached as a program reaches it: the kernel calls an interrupt's handler in user mode.
#define SMFLG (*(volatile unsigned int *)0x1000f230)
#define FLAG_STOP 0x100
#define FLAG_RESET 0x200
#define FLAG_REQUEST 0x400
#define FLAG_REBOOT 0x800

#define MEMORY_MAX 16384

extern unsigned char dev9_irx[], netman_irx[], smap_irx[], ps2ip_irx[], ioptrap_irx[], ps2mcp_irx[];
extern unsigned int size_dev9_irx, size_netman_irx, size_smap_irx, size_ps2ip_irx, size_ioptrap_irx, size_ps2mcp_irx;
extern unsigned char baybefore_irx[], bayafter_irx[], baystop_irx[], bayoff_irx[];
extern unsigned int size_baybefore_irx, size_bayafter_irx, size_baystop_irx, size_bayoff_irx;
extern void __start(void);
extern unsigned char handover_elf[];
extern unsigned int size_handover_elf;

#define KEPT __attribute__((section(".data")))

// What outlasts a program: in .data, which starting again doesn't clear.
static int warm KEPT = 0;            // the loader has started before, and the IOP is set up
static int program_running KEPT = 0; // the EE was handed to a program
static int card_ready KEPT = 0;      // the memory card's modules are on the IOP
static char last_name[64] KEPT = ""; // the program last started, for the screen
static int addresses_known KEPT = 0; // the addresses have been found, and aren't looked for again
unsigned int program_entry KEPT = 0; // where program_shim goes on to
unsigned int program_gp KEPT = 0;
static char addresses[3][16] KEPT = {"192.168.0.10", "255.255.255.0", "192.168.0.1"};

static volatile unsigned int fields KEPT = 0; // vertical blanks since the resident was there: for telling time by

// What a restart that ps2mcp makes leaves for the loader started next to say (`last` in the
// identity; docs/supervision.md): who noticed what, what was done about it, what was running,
// and for how long things had been so. One word, in the DMA controller's stall address,
// which a start through the ROM leaves alone on an SCPH-70011 where it clears the EE's
// memory (docs/games.md). The part beside a game leaves its own there, with another mark
// (console/game/stay.c). The register's low four bits are left alone: an SCPH-70011 gave back
// a word left with 2 in them without it.
#define D_STADR (*(volatile unsigned int *)0x1000E060)
#define LAST_MARK 0xA6u
enum { WHO_NO_BEAT, WHO_EE_SILENT, WHO_ADAPTER, WHO_HOST };
enum { DONE_NOTHING, DONE_IOP_AFRESH, DONE_ROM, DONE_ROM_BY_IOP };
enum { WAS_IDLE, WAS_PROGRAM, WAS_MODULE, WAS_GAME };
static int self_starting KEPT = 0;  // a loader before this one found a word: the console comes back to ps2mcp
static unsigned int steps KEPT = 0; // restarts made with nobody asking, in a row
static void leave_last(unsigned int who, unsigned int done, unsigned int seconds) {
    D_STADR = LAST_MARK << 23 | who << 21 | done << 19 | (program_running ? WAS_PROGRAM : WAS_IDLE) << 17 |
              (self_starting ? 1u : 0) << 16 | (steps < 3 ? steps : 3) << 14 | (seconds < 255 ? seconds : 255) << 4;
}

// The beat (docs/supervision.md): ps2mcp's module on the IOP raises a bit of SMFLG once a
// second, from a thread run when its listener would be. The resident puts it down and counts
// vertical blanks since. None for the time allowed, and nobody can reach the console: the
// IOP is starved, or dead, or a program started it again without ps2mcp's module. So the
// loader is started as it first started, the IOP afresh, as a host's reset would have it,
// with a word left to say so. Not before a first beat has been seen, not while a silence a
// host agreed is running, and not a fourth time with no host's hello between.
#define FLAG_BEAT 0x8000
#define FLAG_HELLO 0x1000                          // a host has said hello to the module
#define BEAT_ALLOWED (20 * 60)                     // vertical blanks
static volatile unsigned int beat_seen KEPT = 0;   // one has been, since the IOP was last started
static volatile unsigned int beat_at KEPT = 0;     // the vertical blank the last was put down at
static volatile unsigned int quiet_until KEPT = 0; // the vertical blank a silence is agreed until
static volatile unsigned int beat_off KEPT = 0;    // a host has said not to watch
// When the IOP afresh isn't enough (stage 4): a step was taken for want of a beat, and none
// has been seen since. Twenty seconds of that from where the loader has its resident again,
// and the console is started from its ROM, if it's known to come back to ps2mcp from there;
// if it isn't, or that would be a fourth step with no host's hello, it's left as it is and
// its screen says so. beat_at is where the twenty seconds are counted from.
// The module's other sign (stage 5): its threads are run, and its network isn't there. No
// beat, then, and the same step for it, with the word saying which. But an IOP that says so
// after a step is one the step reached: nothing more is done about it, and its beat is
// waited for.
#define FLAG_NET 0x4000
static volatile unsigned int net_seen KEPT = 0; // the sign has been, since the last beat
static volatile unsigned int net_at KEPT = 0;   // and the vertical blank it last was at
static volatile unsigned int stepped KEPT = 0;  // 1 as the step is taken, 2 once the loader started next is watching
// How the last program ended: RECORD_ENDED as it's written to the module.
//
// A record is aligned to 64 bytes, as started_record is too. The C library's write sends what
// comes before a 64-byte boundary on its own, as a write of its own, and the module would get
// the record in two pieces.
static struct {
    int record;
    int kind;
    int code;
    unsigned int cause, epc, bad_address, status;
    unsigned int registers[32][4];
} ended KEPT __attribute__((aligned(64))) = {RECORD_ENDED};

static const char *source = "the defaults";
static char folder[64];
static char address_source[64] KEPT = ""; // where the addresses came from, for the screen

// Where the IOP puts a RUN's payload. It's only ever read through the uncached segment, since
// the IOP writes it behind the cache's back.
static unsigned char exec_buffer[RUN_MAX] __attribute__((aligned(64)));
static int exec_sema;
static SifCmdHandlerData_t command_handlers[32];

// ---------------------------------------------------------------------------------------
// The way back.

// What the loader is started again with. With no arguments at all, the C library's start
// reads ones that aren't there.
static char restart_name[] KEPT = "ps2mcp";
static char *restart_arguments[] KEPT = {restart_name};

// crash.S's.
extern void crash_vector(void);
extern void program_shim(void);
extern void frame_resume(void *frame) __attribute__((noreturn));
extern void halt_vector(void);
struct frame {
    unsigned int registers[32][4];
    unsigned int status, cause, epc, bad_address;
    unsigned long long hi, lo;
};
extern struct frame crash_frame;

// The debugger's, which on_crash needs to know of. A program that's held is one stopped at
// an exception with everything of it kept, to be looked at, changed, and sent on.
#define DEBUG_HOLD 1  // an exception holds the program where it is, and doesn't end it
#define DEBUG_ENTRY 2 // the next program is held at its first instruction
static unsigned int debug_flags KEPT = 0;
static volatile int debug_held KEPT = 0;  // a program is held
static unsigned int debug_stops KEPT = 0; // how many times one has been, to tell them apart
static struct frame debug_frame KEPT __attribute__((aligned(16))) = {{{1}}}; // its registers
static unsigned int step_address KEPT = 0; // where a break of the debugger's own is, for a step
static unsigned int step_word KEPT = 0;    // and the instruction it's in the place of
static void debug_landing(void);
static void debug_break_take(void);
static void halt_arm(void);
static volatile int halt_wanted KEPT = 0; // the breakpoint that halts a program is to be set again
#define FLAG_NO_BEAT 0x20000000           // of stop_flags too: the reset is the resident's own, for want of a beat
#define FLAG_LEFT 0x40000000              // of stop_flags only: the watching has stopped, and the screen is to say so
#define FLAG_HALT_AGAIN 0x10000000        // of stop_flags, the resident's own: not one of SMFLG's

// ---------------------------------------------------------------------------------------
// What's being shown: the GS's display registers, watched.

#define GS_PAGE 0x12000000
#define KERNEL_SEGMENT 0xa0000000 // where the kernel reaches the same registers, unmapped

// What's been written to each register of the first page's first sixteen (PMODE is 0,
// DISPFB1 7, DISPLAY1 8, DISPFB2 9, DISPLAY2 10), and which have been written at all.
struct display {
    unsigned int written, count;
    unsigned long long registers[16];
};
static struct display display KEPT = {0};
#ifdef SELFTEST
static struct display display_before KEPT = {0};
#endif
static int trap_index KEPT = -1; // the TLB's entry that was replaced, or -1 if none is
static unsigned int trap_original[4] KEPT = {0};
unsigned int trap_gave_up KEPT = 0; // the instruction it didn't know, if it met one

// Reads or writes an entry of the TLB. In kernel mode, with interrupts off.
static void tlb_read(int index, unsigned int entry[4]) {
    unsigned int mask, hi, lo0, lo1;
    __asm__ volatile("mfc0 $9, $10\n mtc0 %4, $0\n sync.p\n tlbr\n sync.p\n"
                     "mfc0 %0, $5\n mfc0 %1, $10\n mfc0 %2, $2\n mfc0 %3, $3\n mtc0 $9, $10\n sync.p"
                     : "=&r"(mask), "=&r"(hi), "=&r"(lo0), "=&r"(lo1) : "r"(index) : "$9");
    entry[0] = mask, entry[1] = hi, entry[2] = lo0, entry[3] = lo1;
}

static void tlb_write(int index, const unsigned int entry[4]) {
    __asm__ volatile("mfc0 $9, $10\n mfc0 $10, $5\n mtc0 %0, $0\n mtc0 %1, $5\n mtc0 %2, $10\n"
                     "mtc0 %3, $2\n mtc0 %4, $3\n sync.p\n tlbwi\n sync.p\n mtc0 $9, $10\n mtc0 $10, $5\n sync.p" :
                     : "r"(index), "r"(entry[0]), "r"(entry[1]), "r"(entry[2]), "r"(entry[3]) : "$9", "$10");
}

// Starts watching, if the kernel's entry is as it's expected to be. From a thread.
static void display_trap_install(void) {
    unsigned int entry[4], watched[4];
    int i, found = -1;

    DIntr();
    ee_kmode_enter();
    for (i = 0; i < 48 && found < 0; i++) {
        tlb_read(i, entry);
        if ((entry[1] & 0xffffe000) == GS_PAGE)
            found = i;
    }
    if (found >= 0 && entry[0] == 0x0001e000 && (entry[2] & 0xffffffc2) == (GS_PAGE >> 12 << 6 | 2)) {
        // The kernel's: 64 KiB from 0x12000000, valid. Its flags are kept.
        watched[0] = 0;
        watched[1] = GS_PAGE;
        watched[2] = entry[2] & ~2u;                                      // 0x12000000, invalid
        watched[3] = ((GS_PAGE + 0x1000) >> 12 << 6) | (entry[2] & 0x3f); // 0x12001000
        trap_original[0] = entry[0], trap_original[1] = entry[1];
        trap_original[2] = entry[2], trap_original[3] = entry[3];
        tlb_write(found, watched);
        trap_index = found;
    } else if (!(found >= 0 && entry[0] == 0 && !(entry[2] & 2) && trap_index == found)) {
        trap_index = -1; // not as expected, and not this already: left alone
    }
    ee_kmode_exit();
    EIntr();
}

// Stops watching. In the kernel.
static void display_trap_remove(void) {
    if (trap_index >= 0)
        tlb_write(trap_index, trap_original);
    trap_index = -1;
}

static long long register_of(int number) {
    return (long long)(crash_frame.registers[number][0] | (unsigned long long)crash_frame.registers[number][1] << 32);
}

static void set_register(int number, long long value) {
    if (number) {
        crash_frame.registers[number][0] = (unsigned int)value;
        crash_frame.registers[number][1] = (unsigned int)((unsigned long long)value >> 32);
    }
}

// Where the branch at `at` goes, its link made, or 0 if it isn't a branch this knows.
static unsigned int branch_target(unsigned int at) {
    unsigned int instruction = *(unsigned int *)at;
    unsigned int op = instruction >> 26, rs = instruction >> 21 & 31, rt = instruction >> 16 & 31;
    unsigned int taken = at + 4 + ((int)(short)instruction << 2), fcr31;
    long long a = register_of(rs), b = register_of(rt);
    int condition;

    switch (op) {
    case 0:
        if ((instruction & 0x3f) == 8) // jr
            return (unsigned int)a;
        if ((instruction & 0x3f) == 9) { // jalr
            set_register(instruction >> 11 & 31, (int)(at + 8));
            return (unsigned int)a;
        }
        return 0;
    case 1:
        if ((rt & 0x0c) || (rt & 0x10 && rt & 0x0c))
            return 0;
        condition = rt & 1 ? a >= 0 : a < 0; // bgez and bltz, likely or not, linking or not
        if (rt & 0x10)
            set_register(31, (int)(at + 8));
        break;
    case 2: // j
    case 3: // jal
        if (op == 3)
            set_register(31, (int)(at + 8));
        return ((at + 4) & 0xf0000000) | (instruction & 0x03ffffff) << 2;
    case 4:
    case 20:
        condition = a == b;
        break;
    case 5:
    case 21:
        condition = a != b;
        break;
    case 6:
    case 22:
        condition = a <= 0;
        break;
    case 7:
    case 23:
        condition = a > 0;
        break;
    case 17:
        if (rs != 8) // bc1f and bc1t, likely or not
            return 0;
        __asm__ volatile("cfc1 %0, $31" : "=r"(fcr31));
        condition = (fcr31 >> 23 & 1) == (rt & 1);
        break;
    default:
        return 0;
    }
    return condition ? taken : at + 8;
}

// An access to the watched page: done here, and noted. Returns 0 if it wasn't one. In the
// kernel, at the exception.
static int display_trap(void) {
    unsigned int code = crash_frame.cause >> 2 & 31, address = crash_frame.bad_address;
    unsigned int delayed = crash_frame.cause >> 31, at, instruction, op, rt, next;
    volatile void *to;
    unsigned int *value;
    unsigned long long written = 0;
    int store;

    if (trap_index < 0 || (code != 2 && code != 3) || address < GS_PAGE || address >= GS_PAGE + 0x20000)
        return 0;
    at = crash_frame.epc + (delayed ? 4 : 0);
    instruction = *(unsigned int *)at;
    op = instruction >> 26;
    rt = instruction >> 16 & 31;
    store = op == 0x28 || op == 0x29 || op == 0x2b || op == 0x3f || op == 0x1f;
    next = delayed ? branch_target(crash_frame.epc) : crash_frame.epc + 4;
    if (!next || !(store || op == 0x20 || op == 0x21 || op == 0x23 || op == 0x24 || op == 0x25 || op == 0x27 ||
                   op == 0x37 || op == 0x1e)) {
        // Not known: the kernel's entry goes back and the instruction is run as it is.
        trap_gave_up = instruction;
        display_trap_remove();
        return 1;
    }
    to = (volatile void *)(KERNEL_SEGMENT | address);
    value = crash_frame.registers[rt];
    switch (op) {
    case 0x28: // sb
        *(volatile unsigned char *)to = written = (unsigned char)value[0];
        break;
    case 0x29: // sh
        *(volatile unsigned short *)to = written = (unsigned short)value[0];
        break;
    case 0x2b: // sw
        *(volatile unsigned int *)to = written = value[0];
        break;
    case 0x3f: // sd
        *(volatile unsigned long long *)to = written = (unsigned long long)register_of(rt);
        break;
    case 0x1f: // sq
        written = (unsigned long long)register_of(rt);
        __asm__ volatile("lq $8, 0(%0)\n sq $8, 0(%1)" : : "r"(value), "r"(to) : "$8", "memory");
        break;
    case 0x20: // lb
        set_register(rt, *(volatile signed char *)to);
        break;
    case 0x24: // lbu
        set_register(rt, *(volatile unsigned char *)to);
        break;
    case 0x21: // lh
        set_register(rt, *(volatile short *)to);
        break;
    case 0x25: // lhu
        set_register(rt, *(volatile unsigned short *)to);
        break;
    case 0x23: // lw
        set_register(rt, *(volatile int *)to);
        break;
    case 0x27: // lwu
        set_register(rt, *(volatile unsigned int *)to);
        break;
    case 0x37: // ld
        set_register(rt, *(volatile long long *)to);
        break;
    default: // lq
        if (rt)
            __asm__ volatile("lq $8, 0(%0)\n sq $8, 0(%1)" : : "r"(to), "r"(value) : "$8", "memory");
    }
    if (store && address < GS_PAGE + 0x100) {
        display.registers[(address & 0xff) >> 4] = written;
        display.written |= 1u << ((address & 0xff) >> 4);
        display.count++;
    }
    crash_frame.epc = next;
    return 1;
}

// Where a program's Exit is sent: in the program's own thread, with its exit code.
static void exit_landing(int code) {
    program_running = 0;
    ended.kind = ENDED_EXITED;
    ended.code = code;
    _ExecPS2(__start, &_gp, 1, restart_arguments);
    for (;;) {
    }
}

// Where a program that crashed is sent, in place of the instruction it died at.
static void crash_landing(void) {
    _ExecPS2(__start, &_gp, 1, restart_arguments);
    for (;;) {
    }
}

// Where the loader is sent if it's the one that crashed.
static void loader_landing(void) {
    init_scr();
    scr_printf("ps2mcp crashed: cause 0x%08x at 0x%08x,\naddress 0x%08x, ra 0x%08x, sp 0x%08x.\n", ended.cause,
               ended.epc, ended.bad_address, ended.registers[31][0], ended.registers[29][0]);
    for (;;) {
    }
}

// An access to the EE's memory that the host asked for is under way, and where it goes if it
// raises an exception.
static jmp_buf memory_guard;
static volatile int memory_guarded KEPT = 0;

static void memory_landing(void) {
    longjmp(memory_guard, 1);
}

// Called by crash_vector, in the kernel, with the registers of what crashed in crash_frame.
// Returns where to go on from.
void *on_crash(void) {
    unsigned int i, j;
    int loader = !program_running;
    if (display_trap())
        return NULL; // on from crash_frame
    if (memory_guarded) {
        // Not a crash but an access the host asked for, which gets FAULT for an answer.
        memory_guarded = 0;
        return memory_landing;
    }
    if (program_running && !debug_held && (debug_flags & DEBUG_HOLD || step_address)) {
        // Held, not ended: the registers are kept apart, since crash_frame is used again
        // by whatever comes through here while the program waits.
        memcpy(&debug_frame, &crash_frame, sizeof(debug_frame));
        debug_held = 1;
        return debug_landing;
    }
    program_running = 0;
    ended.kind = ENDED_CRASHED;
    ended.cause = crash_frame.cause;
    ended.epc = crash_frame.epc;
    ended.bad_address = crash_frame.bad_address;
    ended.status = crash_frame.status;
    for (i = 0; i < 32; i++)
        for (j = 0; j < 4; j++)
            ended.registers[i][j] = crash_frame.registers[i][j];
    // The loader itself has nothing to go back to, and says so on the screen.
    return loader ? (void *)loader_landing : (void *)crash_landing;
}

// ---------------------------------------------------------------------------------------
// The EE's memory.

struct memory_request {
    unsigned int sequence;      // repeated in the answer
    unsigned int reply_address; // where on the IOP the answer goes
    unsigned int done_address;  // and the word that says it's all there
    unsigned int
        write; // 0 a READ, 1 a WRITE, 2 a SEQUENCE (its payload the data, `count` its size), 3 a picture (a struct capture the data), 4 the display's registers
    unsigned char space, width;
    unsigned short reserved;
    unsigned int address, count;
    unsigned int unused;
    unsigned char data[MEMORY_MAX];
};

struct memory_reply {
    unsigned int sequence;
    int status;
    unsigned int length;
    unsigned int unused;
    unsigned char data[MEMORY_MAX];
};

// Both are only ever touched through the uncached segment: DMA goes behind the cache.
static struct memory_request memory_request __attribute__((aligned(64)));
static struct memory_reply memory_reply __attribute__((aligned(64)));
static unsigned int memory_done[4] __attribute__((aligned(64)));

// Makes a request's accesses, each of exactly its width, into or out of `data`.
static int memory_access(const struct memory_request *request, unsigned char *data, unsigned int length) {
    unsigned int i, address = request->address;

    if (setjmp(memory_guard)) {
        ee_kmode_exit();
        EIntr();
        return P2MC_FAULT;
    }
    DIntr();
    ee_kmode_enter();
    memory_guarded = 1;
    for (i = 0; i < request->count; i++) {
        unsigned int at = i * (request->width ? request->width : 1);
        if (request->write) {
            switch (request->width) {
            case 0:
                memcpy((void *)address, data, length);
                i = request->count;
                break;
            case 1:
                *(volatile unsigned char *)(address + at) = data[at];
                break;
            case 2:
                *(volatile unsigned short *)(address + at) = *(unsigned short *)(data + at);
                break;
            case 4:
                *(volatile unsigned int *)(address + at) = *(unsigned int *)(data + at);
                break;
            case 8:
                *(volatile unsigned long long *)(address + at) = *(unsigned long long *)(data + at);
                break;
            default:
                __asm__ volatile("lq $8, 0(%0)\n sq $8, 0(%1)" : : "r"(data + at), "r"(address + at) : "$8", "memory");
            }
        } else {
            switch (request->width) {
            case 0:
                memcpy(data, (void *)address, length);
                i = request->count;
                break;
            case 1:
                data[at] = *(volatile unsigned char *)(address + at);
                break;
            case 2:
                *(unsigned short *)(data + at) = *(volatile unsigned short *)(address + at);
                break;
            case 4:
                *(unsigned int *)(data + at) = *(volatile unsigned int *)(address + at);
                break;
            case 8:
                *(unsigned long long *)(data + at) = *(volatile unsigned long long *)(address + at);
                break;
            default:
                __asm__ volatile("lq $8, 0(%0)\n sq $8, 0(%1)" : : "r"(address + at), "r"(data + at) : "$8", "memory");
            }
        }
    }
    memory_guarded = 0;
    ee_kmode_exit();
    EIntr();
    return P2MC_OK;
}

// ---------------------------------------------------------------------------------------
// Sequences.

#define OP_READ 1
#define OP_WRITE 2
#define OP_DELAY 3
#define OP_TIME 4
#define OP_WAIT 5
#define OP_REPEAT 6
#define OP_END 7
#define OP_CALL 8

#define RESULTS_MAX (MEMORY_MAX - 8)
#define CYCLES_MAX (25ull * 294912000) // a sequence is given up after 25 seconds

static unsigned char sequence_steps[MEMORY_MAX] __attribute__((aligned(16)));
static unsigned char sequence_results[MEMORY_MAX] __attribute__((aligned(16)));
static volatile unsigned int sequence_done, sequence_length; // as far as it got, for a fault

static inline unsigned int count_now(void) {
    unsigned int value;
    __asm__ volatile("mfc0 %0, $9" : "=r"(value));
    return value;
}

static inline unsigned int word_at(const unsigned char *from) {
    return *(const unsigned int *)from;
}

// One access of exactly `width` bytes, through `value`, which is aligned for any width.
static inline void access_once(unsigned int address, unsigned int width, void *value, int write) {
    if (write) {
        switch (width) {
        case 1:
            *(volatile unsigned char *)address = *(unsigned char *)value;
            break;
        case 2:
            *(volatile unsigned short *)address = *(unsigned short *)value;
            break;
        case 4:
            *(volatile unsigned int *)address = *(unsigned int *)value;
            break;
        case 8:
            *(volatile unsigned long long *)address = *(unsigned long long *)value;
            break;
        default:
            __asm__ volatile("lq $8, 0(%0)\n sq $8, 0(%1)" : : "r"(value), "r"(address) : "$8", "memory");
        }
    } else {
        switch (width) {
        case 1:
            *(unsigned char *)value = *(volatile unsigned char *)address;
            break;
        case 2:
            *(unsigned short *)value = *(volatile unsigned short *)address;
            break;
        case 4:
            *(unsigned int *)value = *(volatile unsigned int *)address;
            break;
        case 8:
            *(unsigned long long *)value = *(volatile unsigned long long *)address;
            break;
        default:
            __asm__ volatile("lq $8, 0(%0)\n sq $8, 0(%1)" : : "r"(address), "r"(value) : "$8", "memory");
        }
    }
}

// Runs the steps. How far it got is left in sequence_done and sequence_length, whatever the
// status.
static int sequence_run(const unsigned char *steps, unsigned int size, unsigned int limit, int interrupts_off) {
    static union {
        unsigned char bytes[16];
        unsigned long long doubles[2];
    } value __attribute__((aligned(16)));
    struct {
        unsigned int at, count;
    } loops[3];
    unsigned int at = 0, done = 0, length = 0, depth = 0, last, now, i;
    unsigned long long elapsed = 0;
    int status = P2MC_OK;

    sequence_done = sequence_length = 0;
    if (limit > RESULTS_MAX)
        return P2MC_BAD_REQUEST;
    if (setjmp(memory_guard)) {
        ee_kmode_exit();
        EIntr();
        return P2MC_FAULT;
    }
    if (interrupts_off)
        DIntr();
    ee_kmode_enter();
    memory_guarded = 1;
    last = count_now();
    while (at + 8 <= size) {
        unsigned int op = steps[at], width = steps[at + 1], operand = word_at(steps + at + 4);
        unsigned int padded = (width + 3) & ~3u, start;
        int sized = width == 1 || width == 2 || width == 4 || width == 8 || width == 16;
        at += 8;
        switch (op) {
        case OP_READ:
            if (!sized || length + width > limit)
                status = P2MC_BAD_REQUEST;
            else if (operand % width)
                status = P2MC_BAD_ADDRESS;
            else {
                access_once(operand, width, &value, 0);
                for (i = 0; i < width; i++)
                    sequence_results[length++] = value.bytes[i];
            }
            break;
        case OP_WRITE:
            if (!sized || at + padded > size)
                status = P2MC_BAD_REQUEST;
            else if (operand % width)
                status = P2MC_BAD_ADDRESS;
            else {
                for (i = 0; i < width; i++)
                    value.bytes[i] = steps[at + i];
                at += padded;
                access_once(operand, width, &value, 1);
            }
            break;
        case OP_DELAY:
            start = count_now();
            while (count_now() - start < operand) {
            }
            break;
        case OP_TIME:
        case OP_CALL:
            if (length + 4 > limit)
                status = P2MC_BAD_REQUEST;
            else {
                now = op == OP_TIME ? count_now() : ((unsigned int (*)(void))operand)();
                for (i = 0; i < 4; i++)
                    sequence_results[length++] = now >> (8 * i);
            }
            break;
        case OP_WAIT:
            if (!sized || width > 8 || at + 4 + 2 * padded > size || length + 4 > limit)
                status = P2MC_BAD_REQUEST;
            else if (operand % width)
                status = P2MC_BAD_ADDRESS;
            else {
                unsigned int timeout = word_at(steps + at);
                unsigned long long mask = 0, wanted = 0;
                for (i = 0; i < width; i++) {
                    mask |= (unsigned long long)steps[at + 4 + i] << (8 * i);
                    wanted |= (unsigned long long)steps[at + 4 + padded + i] << (8 * i);
                }
                at += 4 + 2 * padded;
                start = count_now();
                for (;;) {
                    value.doubles[0] = 0;
                    access_once(operand, width, &value, 0);
                    now = count_now() - start;
                    if ((value.doubles[0] & mask) == (wanted & mask))
                        break;
                    if (now >= timeout) {
                        status = P2MC_TIMEOUT;
                        break;
                    }
                }
                if (status == P2MC_OK)
                    for (i = 0; i < 4; i++)
                        sequence_results[length++] = now >> (8 * i);
            }
            break;
        case OP_REPEAT:
            if (depth == 3 || operand < 1)
                status = P2MC_BAD_REQUEST;
            else {
                loops[depth].at = at;
                loops[depth++].count = operand;
            }
            break;
        case OP_END:
            if (!depth)
                status = P2MC_BAD_REQUEST;
            else if (--loops[depth - 1].count)
                at = loops[depth - 1].at;
            else
                depth--;
            break;
        default:
            status = P2MC_BAD_REQUEST;
        }
        if (status != P2MC_OK)
            break;
        sequence_done = ++done;
        sequence_length = length;
        now = count_now();
        elapsed += now - last;
        last = now;
        if (elapsed > CYCLES_MAX) {
            status = P2MC_TIMEOUT;
            break;
        }
    }
    memory_guarded = 0;
    ee_kmode_exit();
    if (interrupts_off)
        EIntr();
    return status;
}

// Answers a SEQUENCE: its payload is the request's data, and the reply's body the answer's.
static void serve_sequence(struct memory_request *request, struct memory_reply *reply) {
    unsigned int size = request->count, limit;

    reply->length = 0;
    if (size < 8 || size > MEMORY_MAX) {
        reply->status = P2MC_BAD_REQUEST;
        return;
    }
    if (request->data[0] != 0) {
        reply->status = P2MC_UNSUPPORTED; // the IOP's sequences are to come
        return;
    }
    memcpy(sequence_steps, request->data, size);
    limit = word_at(sequence_steps + 4);
    // Code a CALL is to run is in memory, and nothing stale of it in the cache.
    FlushCache(0);
    FlushCache(2);
    reply->status = sequence_run(sequence_steps + 8, size - 8, limit, sequence_steps[1] & 1);
    ((unsigned int *)reply->data)[0] = sequence_done;
    ((unsigned int *)reply->data)[1] = sequence_length;
    memcpy(reply->data + 8, sequence_results, sequence_length);
    reply->length = 8 + sequence_length;
}

// ---------------------------------------------------------------------------------------
// Pictures: the GS's memory read back.

#define CAPTURE_MAX 0x140000 // 640 by 512 at four bytes a pixel

#define REG32(address) (*(volatile unsigned int *)(address))
#define GS_CSR 0x12001000
#define GS_BUSDIR 0x12001040
#define VIF1_STAT 0x10003c00
#define VIF1_FIFO 0x10005000
#define D1_CHCR 0x10009000
#define D1_MADR 0x10009010
#define D1_QWC 0x10009020
#define D2_CHCR 0x1000a000
#define D_CTRL 0x1000e000
#define D_ENABLER 0x1000f520
#define VIF1_FBRST 0x10003c10
#define GIF_STAT 0x10003020
#define GIF_CTRL 0x10003000
#define CSR_FINISH 2
#define SPIN_MAX 3000000 // of a loop of a few instructions: some tens of milliseconds

struct capture {
    unsigned int base;                   // where in the GS's memory, in units of 64 pixels of 32 bits
    unsigned short buffer_width, format; // the buffer's width in units of 64 pixels; the GS's PSM
    unsigned short x, y, width, height;
};

#ifdef SELFTEST
static volatile int selftest_capture_status KEPT = 99;
#endif

// What the registers held when a capture last went wrong, and at which wait: for finding
// out why, by reading this as memory.
unsigned int capture_trouble[8] KEPT = {0};

static unsigned char capture_buffer[CAPTURE_MAX] __attribute__((aligned(64)));

static int pixel_bytes(int format) {
    switch (format) {
    case 0x00: // PSMCT32
    case 0x30: // PSMZ32
        return 4;
    case 0x01: // PSMCT24
    case 0x31: // PSMZ24
        return 3;
    case 0x02: // PSMCT16
    case 0x0a: // PSMCT16S
    case 0x32: // PSMZ16
    case 0x3a: // PSMZ16S
        return 2;
    }
    return 0;
}

// Reads `rows` rows from `y` into `to`, 65535 quadwords at most. Interrupts are off.
static int capture_band(const struct capture *capture, unsigned int y, unsigned int rows, void *to) {
    static unsigned int chain[28] __attribute__((aligned(64)));
    unsigned int *words = (unsigned int *)UNCACHED_SEG(chain);
    unsigned int quads = (capture->width * rows * pixel_bytes(capture->format) + 15) / 16;
    unsigned int spins, stage = 0, before = REG32(GIF_STAT);

    words[0] = 0;          // NOP
    words[1] = 0x06008000; // MSKPATH3: nothing else reaches the GS meanwhile
    words[2] = 0x13000000; // FLUSHA
    words[3] = 0x50000006; // DIRECT, six quadwords
    words[4] = 0x00008005; // a GIF tag: five registers, the last of the packet
    words[5] = 0x10000000;
    words[6] = 0x0000000e; // each an address and its data
    words[7] = 0;
    words[8] = capture->base | capture->buffer_width << 16 | capture->format << 24;
    words[9] = 0, words[10] = 0x50, words[11] = 0; // BITBLTBUF
    words[12] = capture->x | y << 16;
    words[13] = 0, words[14] = 0x51, words[15] = 0; // TRXPOS
    words[16] = capture->width;
    words[17] = rows, words[18] = 0x52, words[19] = 0;             // TRXREG
    words[20] = 0, words[21] = 0, words[22] = 0x61, words[23] = 0; // FINISH
    words[24] = 1, words[25] = 0, words[26] = 0x53, words[27] = 0; // TRXDIR: out of the GS

    // The GIF can be left part way through a packet on PATH3 with nothing coming to finish
    // it: it is after the kernel has started a program that draws nothing. VIF1's packet
    // would wait behind it for ever, so the GIF is reset, which ends that packet. Neither
    // DMA is under way, so it's nobody's packet in flight.
    if ((before >> 10 & 3) == 3 && !(before >> 24 & 31))
        REG32(GIF_CTRL) = 1;
    REG32(GS_CSR) = CSR_FINISH;
    REG32(D1_QWC) = 7;
    REG32(D1_MADR) = (unsigned int)chain;
    REG32(D1_CHCR) = 0x101;
    for (spins = 0; !stage && REG32(D1_CHCR) & 0x100; spins++)
        if (spins > SPIN_MAX)
            stage = 1;
    for (spins = 0; !stage && !(REG32(GS_CSR) & CSR_FINISH); spins++)
        if (spins > SPIN_MAX)
            stage = 2;
    for (spins = 0; !stage && REG32(VIF1_STAT) & 0x1f000000; spins++)
        if (spins > SPIN_MAX)
            stage = 3;
    if (!stage) {
        REG32(VIF1_STAT) = 0x00800000; // the FIFO runs from the GS
        REG32(GS_BUSDIR) = 1;
        REG32(D1_QWC) = quads;
        REG32(D1_MADR) = (unsigned int)to;
        REG32(D1_CHCR) = 0x100;
        for (spins = 0; !stage && REG32(D1_CHCR) & 0x100; spins++)
            if (spins > 20 * SPIN_MAX)
                stage = 4;
    }
    if (stage) {
        capture_trouble[0] = stage;
        capture_trouble[1] = REG32(D_CTRL);
        capture_trouble[2] = y << 16 | rows; // which band
        capture_trouble[3] = REG32(D1_CHCR);
        capture_trouble[4] = before; // GIF_STAT, before anything was sent
        capture_trouble[5] = REG32(VIF1_STAT);
        capture_trouble[6] = REG32(GS_CSR);
        capture_trouble[7] = REG32(GIF_STAT);
    }
    // Everything is put back however far it got: a GS left facing outward, or PATH3 left
    // masked, stops whatever draws next, the loader's own screen included.
    REG32(D1_CHCR) = 0;
    REG32(GS_BUSDIR) = 0;
    if (stage)
        REG32(VIF1_FBRST) = 1; // VIF1 as it starts, with nothing of the chain left in it
    REG32(VIF1_STAT) = 0;
    REG32(GS_CSR) = CSR_FINISH;
    return stage ? P2MC_IO : P2MC_OK;
}

// Lets PATH3 through again, which each band's packet masked, and waits until it is. Done once
// after the last band: VIF1 takes a moment over it, and a third band sent straight after two
// unmaskings was never taken.
static void capture_unmask(void) {
    static unsigned int unmask[4] __attribute__((aligned(16))) = {0x06000000, 0, 0, 0}; // MSKPATH3(0)
    unsigned int spins;
    __asm__ volatile("lq $8, 0(%0)\n sq $8, 0(%1)" : : "r"(unmask), "r"(VIF1_FIFO) : "$8", "memory");
    for (spins = 0; REG32(GIF_STAT) & 2 && spins < SPIN_MAX; spins++) {
    }
}

// The rectangle that's being shown, from what the program has written to the display's
// registers: the second read circuit's if PMODE has it on or nothing says, else the first's.
// With nothing written, 640 by 448 at the start of the GS's memory.
static void shown(struct capture *capture) {
    unsigned int second = display.written & 1 ? display.registers[0] >> 1 & 1 : display.written >> 9 & 1;
    unsigned long long buffer = display.registers[second ? 9 : 7], area = display.registers[second ? 10 : 8];
    unsigned int width, height;

    capture->base = 0, capture->buffer_width = 10, capture->format = 0;
    capture->x = capture->y = 0, capture->width = 640, capture->height = 448;
    if ((display.written >> (second ? 9 : 7) & 3) != 3)
        return;
    width = ((unsigned int)(area >> 32 & 0xfff) + 1) / ((unsigned int)(area >> 23 & 15) + 1);
    height = ((unsigned int)(area >> 44 & 0x7ff) + 1) / ((unsigned int)(area >> 27 & 3) + 1);
    if (!(buffer >> 9 & 63) || !pixel_bytes(buffer >> 15 & 31) || !width || !height)
        return;
    capture->base = (buffer & 0x1ff) * 32;
    capture->buffer_width = buffer >> 9 & 63;
    capture->format = buffer >> 15 & 31;
    capture->x = buffer >> 32 & 0x7ff;
    capture->y = buffer >> 43 & 0x7ff;
    capture->width = width > capture->buffer_width * 64u ? capture->buffer_width * 64u : width;
    capture->height = height;
    while (capture->width * capture->height * pixel_bytes(capture->format) > CAPTURE_MAX)
        capture->height--;
}

// Answers a request for a picture: the rectangle is read into capture_buffer, and the answer
// says where that is and how much.
static void serve_capture(struct memory_request *request, struct memory_reply *reply) {
    struct capture capture;
    unsigned int bytes, row_bytes, band, y, tries, masked, *answer = (unsigned int *)reply->data;
    unsigned long long mask;
    int status = P2MC_OK;

    memcpy(&capture, request->data, sizeof(capture));
    if (!capture.buffer_width)
        shown(&capture);
    bytes = pixel_bytes(capture.format);
    row_bytes = capture.width * bytes;
    reply->length = 0;
    if (!bytes || !capture.width || !capture.height || capture.x + capture.width > 2048 ||
        capture.y + capture.height > 2048 || !capture.buffer_width || capture.buffer_width > 32 ||
        ((row_bytes * capture.height + 15) & ~15u) > CAPTURE_MAX) {
        reply->status = P2MC_BAD_REQUEST;
        return;
    }
    band = 0xffff * 16 / row_bytes; // the most rows a DMA's count of quadwords takes
    // A band must be whole quadwords, for the next to start where it ended.
    while (band > 1 && (band * row_bytes) % 16)
        band--;
    if ((band * row_bytes) % 16 && band < capture.height) {
        reply->status = P2MC_BAD_REQUEST;
        return;
    }

    FlushCache(0);
    for (tries = 0;; tries++) {
        DIntr();
        if (!((REG32(D1_CHCR) | REG32(D2_CHCR)) & 0x100))
            break;
        EIntr();
        if (tries > 100000) {
            reply->status = P2MC_BUSY; // the program's DMA to the GS never rests
            return;
        }
    }
    masked = REG32(GIF_STAT) & 2;         // PATH3 masked already: the program's doing, and left so
    mask = GsPutIMR(GsGetIMR() | 0x0200); // FINISH interrupts nobody
    for (y = 0; y < capture.height && status == P2MC_OK; y += band) {
        unsigned int rows = capture.height - y < band ? capture.height - y : band;
        status = capture_band(&capture, capture.y + y, rows, capture_buffer + y * row_bytes);
    }
    if (!masked)
        capture_unmask();
    GsPutIMR(mask);
    EIntr();

    reply->status = status;
    if (status == P2MC_OK) {
        answer[0] = (unsigned int)UNCACHED_SEG(capture_buffer); // DMA went behind the cache
        answer[1] = row_bytes * capture.height;
        answer[2] = capture.width | capture.height << 16;
        answer[3] = capture.format;
        reply->length = 16;
    }
}

// Answers the request ps2mcp.irx has put in memory_request.
static void serve_debug(struct memory_request *request, struct memory_reply *reply);

static void serve_memory(void) {
    struct memory_request *request = (struct memory_request *)UNCACHED_SEG(&memory_request);
    struct memory_reply *reply = (struct memory_reply *)UNCACHED_SEG(&memory_reply);
    unsigned int *done = (unsigned int *)UNCACHED_SEG(memory_done);
    unsigned int width = request->width;
    unsigned int length = request->count * (width ? width : 1);
    SifDmaTransfer_t transfers[2];
    int id, tries;

    reply->sequence = done[0] = request->sequence;
    reply->length = 0;
    if (request->write == 2)
        serve_sequence(request, reply);
    else if (request->write == 5)
        serve_debug(request, reply);
    else if (request->write == 6) {
        // A silence is coming: so many seconds from now, none to go back to the resident's
        // own time, or all ones not to watch at all until the loader is next started afresh
        beat_off = request->count == 0xffffffff;
        quiet_until = fields + (beat_off ? 0 : request->count * 60);
        reply->status = P2MC_OK;
    } else if (request->write == 4) {
        // The display's registers as they've been written.
        memcpy(reply->data, &display, sizeof(display));
        reply->status = P2MC_OK;
        reply->length = sizeof(display);
    } else if (request->write == 3) {
        serve_capture(request, reply);
#ifdef SELFTEST
        selftest_capture_status = reply->status;
#endif
    } else if (width != 0 && width != 1 && width != 2 && width != 4 && width != 8 && width != 16)
        reply->status = P2MC_BAD_REQUEST;
    else if (request->count > MEMORY_MAX || length > MEMORY_MAX)
        reply->status = P2MC_BAD_REQUEST;
    else if (width && request->address % width)
        reply->status = P2MC_BAD_ADDRESS;
    else
        reply->status = memory_access(request, request->write ? request->data : reply->data, length);
    if (reply->status == P2MC_OK && !request->write)
        reply->length = length;
    if (request->write == 1) {
        // What was written is in memory itself, not waiting in the cache to land on top of
        // a program loaded there later, and is what's run if it was code.
        FlushCache(0);
        FlushCache(2);
    }

#ifndef SELFTEST
    transfers[0].src = &memory_reply;
    transfers[0].dest = (void *)request->reply_address;
    transfers[0].size = 16 + reply->length;
    transfers[0].attr = 0;
    transfers[1].src = memory_done;
    transfers[1].dest = (void *)request->done_address;
    transfers[1].size = 16;
    transfers[1].attr = 0;
    for (tries = 0; tries < 1000; tries++) {
        DIntr();
        id = sceSifSetDma(transfers, 2);
        EIntr();
        if (id)
            break;
    }
#else
    (void)transfers;
    (void)id;
    (void)tries;
#endif
}

// The resident: what watches for STOP, RESET and requests, beside the loader or a program.
static int stop_sema KEPT = -1;
static volatile unsigned int stop_flags KEPT = 0;
static unsigned char stopper_stack[4096] KEPT __attribute__((aligned(16))) = {1};
#ifdef SELFTEST
static volatile int selftest_countdown KEPT = 0;
#endif

static int on_vertical_blank(int cause) {
    unsigned int flags = SMFLG & (FLAG_STOP | FLAG_RESET | FLAG_REQUEST | FLAG_REBOOT);
    (void)cause;
    fields++;
#ifndef SELFTEST
    {
        const unsigned int beats = SMFLG & (FLAG_BEAT | FLAG_HELLO | FLAG_NET);
        if (beats)
            SMFLG = beats;
        if (beats & FLAG_HELLO)
            steps = 0;
        if (beats & FLAG_NET) {
            net_seen = 1;
            net_at = fields;
            stepped = 0;
        }
        if (beats & FLAG_BEAT) {
            beat_seen = 1;
            beat_at = fields;
            stepped = 0;
            net_seen = 0;
        } else if (beat_seen && !beat_off && steps < 3 && fields - beat_at > BEAT_ALLOWED &&
                   (int)(fields - quiet_until) > 0) {
            beat_seen = 0;
            stepped = 1;
            steps++;
            leave_last(net_seen && fields - net_at < 180 ? WHO_ADAPTER : WHO_NO_BEAT, DONE_IOP_AFRESH,
                       (fields - beat_at) / 60);
            net_seen = 0;
            debug_held = 0;
            flags |= FLAG_RESET | FLAG_NO_BEAT;
        } else if (stepped == 2 && !beat_seen && fields - beat_at > BEAT_ALLOWED) {
            stepped = 0;
            if (self_starting && steps < 3) {
                steps++;
                leave_last(WHO_NO_BEAT, DONE_ROM, (fields - beat_at) / 60);
                flags |= FLAG_REBOOT | FLAG_NO_BEAT;
            } else {
                flags |= FLAG_LEFT;
            }
        }
    }
#endif
    if (debug_held) { // the held program's own thread is watching, in debug_landing
        ExitHandler();
        return 0;
    }
#ifdef SELFTEST
    flags = 0;
    if (selftest_countdown && !--selftest_countdown)
        flags = FLAG_STOP;
    else if (selftest_countdown == 90)
        flags = FLAG_REQUEST; // a picture, beside the program
    else if (selftest_countdown == 120)
        halt_wanted = 1; // and a halt, which the script sends on from
    if (flags == FLAG_REQUEST) {
        struct memory_request *request = (struct memory_request *)UNCACHED_SEG(&memory_request);
        static const struct capture whole = {0, 10, 0, 0, 0, 640, 448};
        request->write = 3;
        memcpy(request->data, &whole, sizeof(whole));
    }
#else
    if (flags)
        SMFLG = flags; // the EE's writes clear bits
#endif
    if (halt_wanted) {
        halt_wanted = 0;
        flags |= FLAG_HALT_AGAIN;
    }
    if (flags) {
        stop_flags |= flags;
        iSignalSema(stop_sema);
    }
    ExitHandler();
    return 0;
}

// A program is ended by the host, or the loader started afresh.
// A program that ends leaves the IOP as it had it. If it read a controller, padman still has
// the port open: it goes on writing what's pressed into the EE's memory where that program
// asked, sixty times a second, into whatever program is there next, and it doesn't open the
// port afresh for the next one that asks. So the loader, back from a program, asks padman to
// close the ports it has open, as the program would have done had it ended tidily. It asks
// as libpad does, of whichever padman there is, the console's first or its later one.
//
// Which ports are open is the module's to say: those it has just seen a controller asked
// through. A padman asked to close a port it hasn't open, or one that was never started,
// may not answer.
static __attribute__((unused)) void pads_close(unsigned int ports) {
    static const unsigned int servers[2] = {0x80000100, 0x8000010f}, closes[2] = {0x0e, 0x8000010d};
    static SifRpcClientData_t client __attribute__((aligned(64)));
    static int words[32] __attribute__((aligned(64)));
    int which, port;

    for (which = 0; which < 2 && ports; which++) {
        client.server = NULL;
        if (SifBindRpc(&client, servers[which], 0) < 0 || !client.server)
            continue;
        for (port = 0; port < 2; port++) {
            if (!(ports >> port & 1))
                continue;
            memset(words, 0, sizeof(words));
            words[0] = closes[which];
            words[1] = port;
            words[4] = 1; // and wait for it
            SifCallRpc(&client, 1, 0, words, sizeof(words), words, sizeof(words), NULL, NULL);
        }
        return;
    }
}

// REBOOT: the console started again from its ROM, as its reset button nearly does, with
// ps2mcp gone from it. A reset starts both processors, and a program can only start one, so
// the IOP is asked first, with the command a kernel's own loader sends it, and waited for,
// though not for ever: a ROM whose IOP was left running was seen, in an emulator, to wait
// on it and never start. Then, in kernel mode, to the processor's reset vector with Status
// as a reset leaves it. On the SCPH-30001 it brought the console up as its button does.
//
// `forced` is for an IOP that gave no beat, and can't be asked: it's made to start, by
// iop_force, which goes to the ROM's start too. Nothing shuts the bay down first then.
static void iop_force(void);
static void reboot_console(int forced) {
    static unsigned int packet[32] __attribute__((aligned(64)));
    static const char how[] = "rom0:UDNL rom0:EELOADCNF";
    unsigned int *out = (unsigned int *)UNCACHED_SEG(packet);
    SifDmaTransfer_t transfer;
    int id, i;

    if (forced) {
        iop_force();
        goto rom;
    }
    memset(out, 0, sizeof(packet));
    out[0] = 16 + 22 * 4;
    out[2] = 0x80000003; // the IOP's own command for starting again
    out[4] = sizeof(how);
    memcpy(&out[6], how, sizeof(how));
    transfer.src = packet;
    transfer.dest = (void *)SifGetReg(2); // where the IOP takes commands
    transfer.size = 16 + 22 * 4;
    transfer.attr = 0x44;  // the IOP is told, and its transfer ends
    SifSetReg(4, 0x70000); // the IOP's flags put down: the one seen after is the new IOP's
    for (i = 0, id = 0; i < 1000 && !id; i++) {
        DIntr();
        id = sceSifSetDma(&transfer, 1);
        EIntr();
    }
    for (i = 0; i < 20000000 && !(SifGetReg(4) & 0x40000); i++) {
    }
rom:
    DIntr();
    ee_kmode_enter();
    __asm__ volatile(".set push\n.set noreorder\n"
                     "lui $8, 0x0040\n" // the ROM's vectors, and the error level
                     "ori $8, $8, 0x0004\n"
                     "mtc0 $8, $12\n"
                     "sync.p\n"
                     "lui $8, 0xbfc0\n"
                     "jr $8\n"
                     "nop\n.set pop\n");
    for (;;) {
    }
}

static void end_program(unsigned int flags) {
    if (flags & FLAG_RESET)
        warm = 0;
    // An IOP that gave no beat is made to start again here, before the loader is: the
    // loader's own start asks the IOP for things before its first line is reached
    if (flags & FLAG_NO_BEAT)
        iop_force();
    if (program_running)
        ended.kind = ENDED_STOPPED;
    program_running = 0;
    debug_break_take();
    _ExecPS2(__start, &_gp, 1, restart_arguments);
    for (;;) {
    }
}

static void stopper(void *unused) {
    (void)unused;
    unsigned int flags;
    for (;;) {
        WaitSema(stop_sema);
        DIntr();
        flags = stop_flags;
        stop_flags = 0;
        EIntr();
        if (flags & FLAG_REBOOT) {
            if (flags & FLAG_NO_BEAT) { // the resident's own, its word left already
                screen_row(ROW_NOW, "Now", COLOUR_BAD, "No beat from the IOP, afresh: starting again from the ROM");
                printf("ps2mcp: no beat from the IOP after it was started afresh: starting again from the ROM\n");
                reboot_console(1);
            }
            leave_last(WHO_HOST, DONE_ROM, 0);
            reboot_console(0);
        }
        if (flags & FLAG_LEFT) {
            const int counted = steps >= 3;
            screen_row(ROW_NOW, "Now", COLOUR_BAD,
                       counted ? "No beat from the IOP after three restarts: left as it is"
                               : "No beat from the IOP, afresh. Not known to start by itself: left as it is");
            printf("ps2mcp: no beat from the IOP after it was started afresh; %s: left as it is\n",
                   counted ? "three restarts made" : "not known to start by itself here");
        }
        if (flags & (FLAG_STOP | FLAG_RESET))
            break;
        if (flags & FLAG_REQUEST)
            serve_memory();
        if (flags & FLAG_HALT_AGAIN && program_running && !debug_held)
            halt_arm();
    }
    end_program(flags);
}

// ---------------------------------------------------------------------------------------
// The debugger. A program is held when an exception of its own comes to on_crash with
// step, or what would have been a crash. on_crash keeps its registers in debug_frame and
// sends it to debug_landing, as it would send it to crash_landing: out of the exception, on
// the landing's stack, still the program's own thread.
//
// There it waits, its priority raised over every other thread's so that none of the
// program's runs, answering the host's requests itself as the resident otherwise does: memory,
// pictures, and the debugger's own, which read and change the registers kept and say when to
// go on. Going on puts every register back and returns to the program as from the exception.
// The program's interrupt handlers go on running all the while: it's its threads that wait.
//
// A step is the instruction the program is at and no more. The debugger works out where
// that leaves the program (after a branch and the instruction in its delay slot, wherever
// the branch goes), puts a break there, and goes on; the break brings the program back, and
// is taken out again. Breaks for the host's own breakpoints are the host's to put in and
// take out, with WRITE.
//
// The module on the IOP is told of a hold by a bit of MSFLG, SMFLG's twin the other way.
// A break or a crash inside one of the program's interrupt handlers isn't a thread's to
// wait at, and can't be held: the console needs its reset button after one.
#define MSFLG (*(volatile unsigned int *)0x1000f220) // set by the EE's writes, cleared by the IOP's
#define FLAG_HELD 0x100
#define BREAK_INSTRUCTION 0x0000000d

#define DEBUG_STATE 0     // the answer: whether a program is held, and its registers if so
#define DEBUG_FLAGS 1     // `count` is the new DEBUG_ flags
#define DEBUG_REGISTERS 2 // the data is the registers to give the held program, as STATE gave them
#define DEBUG_CONTINUE 3
#define DEBUG_STEP 4
#define DEBUG_HALT 5      // the program that's running is held at the next instruction a thread of its does
#define DEBUG_EXTRA 7     // the answer has the registers a frame hasn't in the frame's place
#define DEBUG_EXTRA_SET 8 // the data is those registers, as DEBUG_EXTRA gave them and changed
#define DEBUG_VU0 9       // the answer has VU0's registers in the frame's place
#define DEBUG_VU0_SET 10  // the data is those registers, as DEBUG_VU0 gave them and changed
#define DEBUG_WATCH 6     // `count` is what to catch (1 loads, 2 stores, 0 nothing); the data an address and a mask

static volatile int debug_go; // what the host has said to do: DEBUG_CONTINUE or DEBUG_STEP

// Halting a program that's running. There's no reaching into a thread that an interrupt has
// set aside, so the EE's own breakpoint is used: its instruction breakpoint, set to match
// any address in the first 16 MiB, where programs are, in user mode. The resident's thread
// sets it, and the first instruction the program does after that raises the breakpoint's
// exception, which comes to halt_vector and on_halt.
//
// The first instruction may be one of an interrupt handler's, which is no place to hold a
// thread. The kernel calls a handler in user mode too, but with interrupts off in Status
// (its IE bit clear, which a thread's never is: a thread turns them off with EIE) and on a
// stack of the kernel's own, below where programs are; tests/thread_dump.c shows both. on_halt
// lets a handler be, with the breakpoint off, and the resident's thread sets it again at the
// next vertical blank. A program all of whose threads are waiting is held when one next runs.
#define BPC_IAE (1u << 31) // the instruction breakpoint is on,
#define BPC_IUE (1 << 26)  // in user mode,
#define BPC_ITE (1 << 17)
#define BPC_BED (1 << 15)                 // and this is what turns the breakpoint's exception off
static unsigned int halt_passed KEPT = 0; // how many times it's been let be

// A watch is the EE's other breakpoint, the one on data: an address and a mask, and whether
// loads, stores or both are to be caught, in user mode. There's one. Its exception is the
// halt's, and on a PS2 it comes before the access is made, with ErrorEPC at the instruction
// that would make it: the host takes the watch off for the step that passes it, as it takes
// a breakpoint out. An access made by an interrupt handler is counted and
// let be, as a halt there is. What the loader does for the host it does in kernel mode, which
// the watch isn't for: reading the watched address from the host doesn't trip it.
#define BPC_DRE (1 << 30) // loads,
#define BPC_DWE (1 << 29) // stores,
#define BPC_DUE (1 << 21) // in user mode
#define BPC_DTE (1 << 16)
#define BPC_DVE (1 << 28) // and only for a value
#define BPC_HIT_DATA 6    // a load or a store was what raised the exception: bits 1 and 2

static unsigned int watch_bits KEPT = 0; // BPC's bits for the watch, or 0 for none
static unsigned int watch_address KEPT = 0, watch_mask KEPT = 0;
static unsigned int watch_value KEPT = 0, watch_value_mask KEPT = 0;
static unsigned int watch_passed KEPT = 0; // accesses by interrupt handlers, let be
static unsigned int watch_hit KEPT = 0;    // what the last hold for it was: 1 a load, 2 a store

// Sets the breakpoint registers to what's wanted now: the watch if there is one, and the halt
// if asked. In kernel mode.
static void breakpoints_set(int halt) {
    unsigned int control = watch_bits | (halt ? BPC_IAE | BPC_IUE | BPC_ITE : 0);
    __asm__ volatile("mtbpc %0\n sync.p\n mtiab $0\n mtiabm %1\n mtdab %2\n mtdabm %3\n mtdvb %5\n mtdvbm %6\n sync.p\n"
                     "mtbpc %4\n sync.p" : : "r"(BPC_BED), "r"(0xff000000), "r"(watch_address), "r"(watch_mask),
                                             "r"(control ? control : BPC_BED), "r"(watch_value), "r"(watch_value_mask));
}

// Called in a thread of the resident's or the loader's, not in an exception.
static void halt_arm(void) {
    halt_wanted = 0;
    DIntr();
    ee_kmode_enter();
    breakpoints_set(1);
    ee_kmode_exit();
    EIntr();
}

static void watch_set(unsigned int access, const unsigned int *what) {
    watch_bits = access & 3 ? (access & 1 ? BPC_DRE : 0) | (access & 2 ? BPC_DWE : 0) | BPC_DUE | BPC_DTE : 0;
    if (watch_bits && access & 4)
        watch_bits |= BPC_DVE;
    watch_address = what[0] & what[1];
    watch_mask = what[1];
    watch_value = access & 4 ? what[2] : 0;
    watch_value_mask = access & 4 ? what[3] : 0;
    DIntr();
    ee_kmode_enter();
    breakpoints_set(0);
    ee_kmode_exit();
    EIntr();
}

// Called by halt_vector, in the kernel, with the registers in crash_frame.
void *on_halt(void) {
    unsigned int sp = crash_frame.registers[29][0], control, data;
    int handler = !(crash_frame.status & 1) || sp < 0x00100000;
    __asm__ volatile("mfbpc %0" : "=r"(control));
    data = control & BPC_HIT_DATA;
    breakpoints_set(0); // the halt is off, the watch stays, and what was hit is forgotten
    if (!program_running || debug_held)
        return NULL;
    if (handler) {
        if (data)
            watch_passed++;
        else {
            halt_passed++;
            halt_wanted = 1;
        }
        return NULL;
    }
    memcpy(&debug_frame, &crash_frame, sizeof(debug_frame));
    debug_frame.cause &= ~0x7cu; // no exception's code: a halt
    if (data) {
        debug_frame.cause |= 23 << 2; // the code MIPS has for a watch
        debug_frame.bad_address = watch_address;
        watch_hit = data >> 1;
    }
    if (debug_frame.cause & 1u << 30) // in a delay slot, said as the first level says it
        debug_frame.cause |= 1u << 31;
    debug_held = 1;
    return debug_landing;
}

// The jump to halt_vector at the kernel's vector for the second level of exception.
static void halt_install(void) {
    unsigned int *vector = (unsigned int *)0x80000100, to = (unsigned int)halt_vector;
    DIntr();
    ee_kmode_enter();
    breakpoints_set(0);                     // a watch is kept from one program to the next
    vector[0] = vector[1] = 0;              // as PS2SDK's own begins: nothing, twice
    vector[2] = 0x3c1a0000 | to >> 16;      // lui k0
    vector[3] = 0x375a0000 | (to & 0xffff); // ori k0, k0
    vector[4] = 0x03400008;                 // jr k0
    vector[5] = 0;
    ee_kmode_exit();
    EIntr();
    FlushCache(0);
    FlushCache(2);
}

// The registers a frame hasn't: the FPU's, the halves of HI and LO that the R5900 added, and
// the shift amount. Nothing of the loader's uses them, but they're a thread's, so they're
// kept from the held program's own thread as it lands and put back as it leaves, changed if
// the host changed them. COP0's are read when they're asked for, and aren't to be set.
struct extra {
    unsigned int fpr[32];
    unsigned int fcr31, acc, fcr0, sa;
    unsigned long long hi1, lo1;
    unsigned int cop0[32];
};
#define EXTRA_SET 160 // what of it the host can set: all but COP0

static struct extra debug_extra KEPT;

static void extra_keep(struct extra *extra) {
    __asm__ volatile(".set push\n .set noreorder\n .set noat\n"
                     ".irp n,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31\n"
                     "swc1 $f\\n, (\\n*4)(%0)\n .endr\n"
                     "cfc1 $t0, $31\n sw $t0, 128(%0)\n"
                     "cfc1 $t0, $0\n sw $t0, 136(%0)\n"
                     // The accumulator can't be read but as the sum of itself and a product.
                     "mtc1 $0, $f0\n madd.s $f1, $f0, $f0\n swc1 $f1, 132(%0)\n"
                     "lwc1 $f0, 0(%0)\n lwc1 $f1, 4(%0)\n"
                     "lw $t0, 128(%0)\n ctc1 $t0, $31\n"
                     "mfsa $t0\n sw $t0, 140(%0)\n"
                     "mfhi1 $t0\n sd $t0, 144(%0)\n mflo1 $t0\n sd $t0, 152(%0)\n"
                     ".set pop" : : "r"(extra) : "$8", "memory");
}

static void extra_put(const struct extra *extra) {
    __asm__ volatile(".set push\n .set noreorder\n .set noat\n"
                     "lwc1 $f0, 132(%0)\n mtc1 $0, $f1\n adda.s $f0, $f1\n"
                     ".irp n,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31\n"
                     "lwc1 $f\\n, (\\n*4)(%0)\n .endr\n"
                     "lw $t0, 128(%0)\n ctc1 $t0, $31\n"
                     "lw $t0, 140(%0)\n mtsa $t0\n"
                     "ld $t0, 144(%0)\n mthi1 $t0\n ld $t0, 152(%0)\n mtlo1 $t0\n"
                     ".set pop" : : "r"(extra) : "$8");
}

// VU0's registers, which the EE has as its second coprocessor: vf0 to vf31, vi0 to vi15, and
// the control registers numbered 16 to 31, those that aren't there left as 0. They're not a
// thread's but the console's, and nothing of the loader's uses them: they're read and set as
// they are, when asked. If VU0 is running a program of its own they're changing as they're
// read.
struct vu0 {
    unsigned int vf[32][4]; // x, y, z, w
    unsigned int vi[16];
    unsigned int control[16];
};
#define VU0_SET 576 // what of it the host can set: vf and vi

static struct vu0 vu0_now __attribute__((aligned(16)));

static void vu0_read(struct vu0 *vu0) {
    memset(vu0, 0, sizeof(*vu0));
    __asm__ volatile(".set push\n .set noreorder\n"
                     ".irp n,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31\n"
                     "sqc2 $vf\\n, (\\n*16)(%0)\n .endr\n"
                     ".irp n,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15\n"
                     "cfc2 $t0, $\\n\n sw $t0, (512+\\n*4)(%0)\n .endr\n"
                     "cfc2 $t0, $16\n sw $t0, 576(%0)\n"
                     "cfc2 $t0, $17\n sw $t0, 580(%0)\n"
                     "cfc2 $t0, $18\n sw $t0, 584(%0)\n"
                     "cfc2 $t0, $20\n sw $t0, 592(%0)\n"
                     "cfc2 $t0, $21\n sw $t0, 596(%0)\n"
                     "cfc2 $t0, $22\n sw $t0, 600(%0)\n"
                     "cfc2 $t0, $26\n sw $t0, 616(%0)\n"
                     "cfc2 $t0, $27\n sw $t0, 620(%0)\n"
                     "cfc2 $t0, $28\n sw $t0, 624(%0)\n"
                     "cfc2 $t0, $29\n sw $t0, 628(%0)\n"
                     "cfc2 $t0, $31\n sw $t0, 636(%0)\n"
                     ".set pop" : : "r"(vu0) : "$8", "memory");
}

// vf0 and vi0 are what they are, whatever is written to them.
static void vu0_write(const struct vu0 *vu0) {
    __asm__ volatile(".set push\n .set noreorder\n"
                     ".irp n,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31\n"
                     "lqc2 $vf\\n, (\\n*16)(%0)\n .endr\n"
                     ".irp n,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15\n"
                     "lw $t0, (512+\\n*4)(%0)\n ctc2 $t0, $\\n\n .endr\n"
                     ".set pop" : : "r"(vu0) : "$8");
}

// COP0 as it is now, but for what the exception left, which is the held program's.
static void extra_cop0(unsigned int *into) {
    memset(into, 0, 32 * sizeof(*into));
    DIntr();
    ee_kmode_enter();
    __asm__ volatile("mfc0 %0, $0" : "=r"(into[0]));
    __asm__ volatile("mfc0 %0, $1" : "=r"(into[1]));
    __asm__ volatile("mfc0 %0, $2" : "=r"(into[2]));
    __asm__ volatile("mfc0 %0, $3" : "=r"(into[3]));
    __asm__ volatile("mfc0 %0, $4" : "=r"(into[4]));
    __asm__ volatile("mfc0 %0, $5" : "=r"(into[5]));
    __asm__ volatile("mfc0 %0, $6" : "=r"(into[6]));
    __asm__ volatile("mfc0 %0, $8" : "=r"(into[8]));
    __asm__ volatile("mfc0 %0, $9" : "=r"(into[9]));
    __asm__ volatile("mfc0 %0, $10" : "=r"(into[10]));
    __asm__ volatile("mfc0 %0, $11" : "=r"(into[11]));
    __asm__ volatile("mfc0 %0, $12" : "=r"(into[12]));
    __asm__ volatile("mfc0 %0, $13" : "=r"(into[13]));
    __asm__ volatile("mfc0 %0, $14" : "=r"(into[14]));
    __asm__ volatile("mfc0 %0, $15" : "=r"(into[15]));
    __asm__ volatile("mfc0 %0, $16" : "=r"(into[16]));
    __asm__ volatile("mfc0 %0, $23" : "=r"(into[23]));
    __asm__ volatile("mfc0 %0, $24" : "=r"(into[24]));
    __asm__ volatile("mfc0 %0, $25" : "=r"(into[25]));
    __asm__ volatile("mfc0 %0, $28" : "=r"(into[28]));
    __asm__ volatile("mfc0 %0, $29" : "=r"(into[29]));
    __asm__ volatile("mfc0 %0, $30" : "=r"(into[30]));
    ee_kmode_exit();
    EIntr();
    into[8] = debug_frame.bad_address;
    into[12] = debug_frame.status;
    into[13] = debug_frame.cause;
    into[14] = debug_frame.epc;
}

static void serve_debug(struct memory_request *request, struct memory_reply *reply) {
    unsigned int *words = (unsigned int *)reply->data;
    int extra = 0;
    reply->status = P2MC_OK;
    switch (request->address) {
    case DEBUG_STATE:
        break;
    case DEBUG_FLAGS:
        debug_flags = request->count & (DEBUG_HOLD | DEBUG_ENTRY);
        break;
    case DEBUG_REGISTERS:
        if (!debug_held)
            reply->status = P2MC_BAD_REQUEST;
        else
            memcpy(&debug_frame, request->data, sizeof(debug_frame));
        break;
    case DEBUG_VU0:
    case DEBUG_VU0_SET:
        if (!debug_held || debug_go) {
            reply->status = P2MC_BAD_REQUEST;
            break;
        }
        if (request->address == DEBUG_VU0_SET) {
            memcpy(&vu0_now, request->data, VU0_SET);
            vu0_write(&vu0_now);
        }
        extra = 2;
        break;
    case DEBUG_EXTRA:
    case DEBUG_EXTRA_SET:
        if (!debug_held || debug_go) {
            reply->status = P2MC_BAD_REQUEST;
            break;
        }
        if (request->address == DEBUG_EXTRA_SET)
            memcpy(&debug_extra, request->data, EXTRA_SET);
        extra = 1;
        break;
    case DEBUG_WATCH: {
        unsigned int what[4]; // an address and its mask, and for a value's watch a value and its mask
        memcpy(what, request->data, sizeof(what));
        watch_set(request->count, what);
        break;
    }
    case DEBUG_HALT:
        if (!program_running)
            reply->status = P2MC_BAD_REQUEST;
        else if (!debug_held)
            halt_arm();
        break;
    case DEBUG_CONTINUE:
    case DEBUG_STEP:
        if (!debug_held)
            reply->status = P2MC_BAD_REQUEST;
        else
            debug_go = request->address;
        break;
    default:
        reply->status = P2MC_BAD_REQUEST;
    }
    words[0] = debug_held && !debug_go;
    words[1] = debug_stops;
    words[2] = debug_flags;
    words[3] = program_running | watch_hit << 8 | (watch_bits ? 1 << 16 : 0);
    if (extra == 2) {
        vu0_read(&vu0_now);
        memcpy(words + 4, &vu0_now, sizeof(vu0_now));
        reply->length = 16 + sizeof(vu0_now);
        return;
    }
    if (extra) {
        extra_cop0(debug_extra.cop0);
        memcpy(words + 4, &debug_extra, sizeof(debug_extra));
        reply->length = 16 + sizeof(debug_extra);
        return;
    }
    memcpy(words + 4, &debug_frame, sizeof(debug_frame));
    reply->length = 16 + sizeof(debug_frame);
}

// Where the held program will be once the instruction it's at is done.
static unsigned int debug_next(void) {
    static struct frame kept;
    unsigned int next;
    // branch_target reads the registers from crash_frame, and writes a link there.
    DIntr();
    kept = crash_frame;
    crash_frame = debug_frame;
    next = branch_target(debug_frame.epc);
    crash_frame = kept;
    EIntr();
    return next ? next : debug_frame.epc + 4;
}

static void debug_break_put(unsigned int address) {
    step_address = address;
    step_word = *(unsigned int *)address;
    *(unsigned int *)address = BREAK_INSTRUCTION;
    FlushCache(0);
    FlushCache(2);
}

static void debug_break_take(void) {
    if (step_address) {
        *(unsigned int *)step_address = step_word;
        step_address = 0;
        FlushCache(0);
        FlushCache(2);
    }
}

#ifdef SELFTEST
static void selftest_debug(void);
#endif

static void debug_landing(void) {
    ee_thread_status_t status;
    int self = GetThreadId(), priority = 64;

    extra_keep(&debug_extra);
    debug_break_take();
    if (ReferThreadStatus(self, &status) >= 0)
        priority = status.current_priority;
    ChangeThreadPriority(self, 0);
    debug_go = 0;
    debug_stops++;
    MSFLG = FLAG_HELD;
#ifdef SELFTEST
    selftest_debug();
#else
    while (!debug_go) {
        unsigned int flags = SMFLG & (FLAG_STOP | FLAG_RESET | FLAG_REQUEST | FLAG_REBOOT);
        if (!flags)
            continue;
        SMFLG = flags;
        if (flags & FLAG_REBOOT) {
            leave_last(WHO_HOST, DONE_ROM, 0);
            reboot_console(0);
        }
        if (flags & (FLAG_STOP | FLAG_RESET)) {
            debug_held = 0;
            end_program(flags);
        }
        serve_memory();
    }
#endif
    if (debug_go == DEBUG_STEP)
        debug_break_put(debug_next());
    ChangeThreadPriority(self, priority);
    extra_put(&debug_extra);
    DIntr();
    debug_held = 0;
    ee_kmode_enter();
    frame_resume(&debug_frame);
}

// Called by program_shim before a program's first instruction, and by the loader for itself.
void resident_install(void) {
    ee_sema_t sema;
    ee_thread_t thread;

    display_trap_install(); // again, in case the kernel made the TLB afresh for the program

    memset(&sema, 0, sizeof(sema));
    sema.max_count = 1;
    stop_sema = CreateSema(&sema);
    memset(&thread, 0, sizeof(thread));
    thread.func = stopper;
    thread.stack = stopper_stack;
    thread.stack_size = sizeof(stopper_stack);
    thread.gp_reg = &_gp;
    thread.initial_priority = 0;
    StartThread(CreateThread(&thread), NULL);
    AddIntcHandler(INTC_VBLANK_S, on_vertical_blank, 0);
    EnableIntc(INTC_VBLANK_S);
}

static void install_hooks(void) {
    // TLB modified and the TLB misses have a table of their own. Then address errors, bus
    // errors, break, reserved instruction, coprocessor unusable, overflow and trap. Not
    // interrupts or syscalls.
    static const int causes[] = {4, 5, 6, 7, 9, 10, 11, 12, 13};
    unsigned int i;

    // The first three both ways: an address with no entry at all, and one whose entry is
    // marked invalid, as the watched page's is.
    for (i = 1; i <= 3; i++) {
        SetVTLBRefillHandler(i, crash_vector);
        SetVCommonHandler(i, crash_vector);
    }
    for (i = 0; i < sizeof(causes) / sizeof(causes[0]); i++)
        SetVCommonHandler(causes[i], crash_vector);
    FlushCache(0);
    FlushCache(2);
    halt_install();
}

// A program on a memory card needs the card's modules on the IOP, which the loader has only
// loaded if it went to the card for its address.
static void card_modules(const char *path) {
    if (strncmp(path, "mc", 2) || card_ready)
        return;
    SifLoadModule("rom0:SIO2MAN", 0, NULL);
    SifLoadModule("rom0:MCMAN", 0, NULL);
    card_ready = 1;
}

// Puts a jump to exit_landing where a loaded program makes its Exit syscall. Returns how many
// places that was. The program's file says where its code is.
static int patch_exit(const char *path) {
    struct {
        unsigned char ident[16];
        unsigned short type, machine;
        unsigned int version, entry, phoff, shoff, flags;
        unsigned short ehsize, phentsize, phnum, shentsize, shnum, shstrndx;
    } header;
    struct {
        unsigned int type, offset, vaddr, paddr, filesz, memsz, flags, align;
    } segment;
    int fd, i, patched = 0;

    fd = open(path, O_RDONLY);
    if (fd < 0)
        return 0;
    if (read(fd, &header, sizeof(header)) == sizeof(header) && header.phentsize == sizeof(segment)) {
        for (i = 0; i < header.phnum && i < 8; i++) {
            unsigned int *word, *end;
            lseek(fd, header.phoff + i * sizeof(segment), SEEK_SET);
            if (read(fd, &segment, sizeof(segment)) != sizeof(segment))
                break;
            if (segment.type != 1 || segment.vaddr < 0x00100000 || segment.vaddr + segment.filesz > 0x01a00000)
                continue;
            word = (unsigned int *)(segment.vaddr & ~3);
            end = (unsigned int *)((segment.vaddr + segment.filesz) & ~3) - 1;
            for (; word < end; word++) {
                if (word[0] == 0x24030004 && word[1] == 0x0000000c) { // li v1, 4; syscall
                    word[0] = 0x08000000 | (((unsigned int)exit_landing >> 2) & 0x03ffffff);
                    word[1] = 0;
                    patched++;
                }
            }
        }
    }
    close(fd);
    return patched;
}

// ---------------------------------------------------------------------------------------
// Starting programs.

// Loads a program and hands the EE to it. Returns a status only if it couldn't.
static int start_program(int argc, char *argv[], int control) {
    t_ExecData elf;
    static int record[2] __attribute__((aligned(64)));
    char line[80];
    int fd;

    record[0] = RECORD_STARTED;
    record[1] = P2MC_OK;
    memset(&elf, 0, sizeof(elf));
    if (argc)
        card_modules(argv[0]);
    fd = argc ? open(argv[0], O_RDONLY) : -1;
    if (fd < 0) {
        record[1] = P2MC_NOT_FOUND;
    } else {
        close(fd);
        if (SifLoadElf(argv[0], &elf) != 0 || elf.epc == 0)
            record[1] = P2MC_BAD_REQUEST;
    }
    strncpy(last_name, argc ? argv[0] : "?", sizeof(last_name) - 1);
    screen_row(ROW_NOTE, "", COLOUR_DIM, "");
    if (record[1] == P2MC_OK) {
        if (!patch_exit(argv[0]))
            screen_row(ROW_NOTE, "", COLOUR_DIM,
                       "It has no Exit to be found: if it exits, the console is its own again.");
        sprintf(line, "Running %.56s", last_name);
        screen_row(ROW_NOW, "Now", COLOUR_BUSY, line);
    } else {
        sprintf(line, "%.48s %s", last_name, record[1] == P2MC_NOT_FOUND ? "wasn't found" : "isn't a program");
        screen_row(ROW_LAST, "Last", COLOUR_BAD, line);
    }
    if (control >= 0)
        write(control, record, sizeof(record));
    if (record[1] != P2MC_OK)
        return record[1];

    if (control >= 0)
        close(control);
    ended.kind = 0;
    program_running = 1;
    FlushCache(0);
    FlushCache(2);
    memset(&display, 0, sizeof(display)); // the kernel starts the GS afresh for a program
    program_entry = elf.epc;
    program_gp = elf.gp;
    debug_held = 0;
    step_address = 0;
    if (debug_flags & DEBUG_ENTRY) {
        debug_flags &= ~DEBUG_ENTRY;
        step_address = program_entry;
        step_word = *(unsigned int *)program_entry;
        *(unsigned int *)program_entry = BREAK_INSTRUCTION;
        FlushCache(0);
        FlushCache(2);
    }
    ExecPS2(program_shim, &_gp, argc, argv);
    return P2MC_IO;
}

static inline unsigned int ee_count(void) {
    unsigned int count;
    __asm__ volatile("mfc0 %0, $9" : "=r"(count));
    return count;
}

// Puts handover.elf, which is inside this one, where it runs: low in memory, where nothing is
// while no program is running. Returns its entry, or 0 if it isn't what's expected.
static void *handover_place(void) {
    const unsigned char *file = handover_elf;
    unsigned int entry, phoff, phnum, i;

    if (size_handover_elf < 52 || memcmp(file, "\177ELF", 4))
        return NULL;
    memcpy(&entry, file + 0x18, 4);
    memcpy(&phoff, file + 0x1c, 4);
    phnum = file[0x2c] | file[0x2d] << 8;
    for (i = 0; i < phnum; i++) {
        unsigned int header[8];
        memcpy(header, file + phoff + 32 * i, sizeof(header));
        if (header[0] != 1) // PT_LOAD
            continue;
        if (header[2] < 0x000a0000 || header[2] + header[5] > 0x000e0000)
            return NULL;
        memcpy((void *)header[2], file + header[1], header[4]);
        memset((void *)(header[2] + header[4]), 0, header[5] - header[4]);
    }
    FlushCache(0);
    FlushCache(2);
    return (void *)entry;
}

// Gives the console to another program for good: another loader, a launcher. The loader
// takes off what it put on the EE that a program would trip over, its watch on the GS's
// registers and its breakpoints, and starts handover.elf with ExecPS2, which ends its
// threads and its interrupt handlers; that loads the program and starts it. Two things do
// stay. The kernel's handlers for the exceptions a program dies of still point at where the
// loader was, since the kernel won't say what was there before; a loader sets its own. And
// ps2mcp.irx is on the IOP, answering for the IOP's side, until the new program resets the
// IOP, as loaders do.
static __attribute__((unused)) int hand_over(int argc, char *argv[], int control) {
    static int record[2] __attribute__((aligned(64)));
    char line[80];
    struct handover_back *back = (struct handover_back *)HANDOVER_BACK;
    unsigned int since;
    void *entry;
    int fd;

    record[0] = RECORD_STARTED;
    record[1] = P2MC_OK;
    if (argc)
        card_modules(argv[0]);
    fd = argc ? open(argv[0], O_RDONLY) : -1;
    if (fd < 0)
        record[1] = P2MC_NOT_FOUND;
    else
        close(fd);
    entry = record[1] == P2MC_OK ? handover_place() : NULL;
    if (record[1] == P2MC_OK && !entry)
        record[1] = P2MC_IO;
    if (record[1] == P2MC_OK) {
        sprintf(line, "Handing the console to %.48s", argv[0]);
        screen_row(ROW_NOTE, "", COLOUR_DIM, "");
        screen_row(ROW_NOW, "Now", COLOUR_BUSY, line);
    }
    if (control >= 0)
        write(control, record, sizeof(record));
    if (record[1] != P2MC_OK)
        return record[1];
    if (control >= 0)
        close(control);
    // Half a second, for the answer to leave before a new loader resets the IOP.
    for (since = ee_count(); ee_count() - since < 147456000;) {
    }
    DIntr();
    ee_kmode_enter();
    watch_bits = 0;
    breakpoints_set(0);
    display_trap_remove();
    ee_kmode_exit();
    EIntr();
    back->magic = HANDOVER_MAGIC;
    back->entry = __start;
    back->gp = &_gp;
    back->arguments = restart_arguments;
    program_running = 0;
    ended.kind = ENDED_STOPPED; // should the loader be started again: nothing ran
    ExecPS2(entry, NULL, argc, argv);
    return P2MC_IO;
}

#if !defined(SELFTEST) && !defined(PREVIEW)
#define CAN_START_GAMES
#include "../game/start.h"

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
#endif

// Called from the SIF's interrupt when ps2mcp.irx has a program to start.
static void on_exec(void *data, void *unused) {
    (void)data;
    (void)unused;
    iSignalSema(exec_sema);
}

// Starts the program a RUN asked for.
static __attribute__((unused)) void run(int control) {
    unsigned char payload[RUN_MAX];
    char *argv[MAX_ARGUMENTS];
    int argc, count = 0;
    char *at, *end;

    memcpy(payload, UNCACHED_SEG(exec_buffer), RUN_MAX);
    payload[RUN_MAX - 1] = 0;
    argc = payload[2] | payload[3] << 8;
    at = (char *)payload + 4;
    end = (char *)payload + RUN_MAX;
    while (count < argc && count < MAX_ARGUMENTS && at < end) {
        argv[count++] = at;
        at += strlen(at) + 1;
    }
#ifdef CAN_START_GAMES
    if (payload[1] & P2MC_RUN_GAME)
        start_game(count, argv, control);
    else
#endif
        if (payload[1] & P2MC_RUN_HAND_OVER)
        hand_over(count, argv, control);
    else
        start_program(count, argv, control);
}

// ---------------------------------------------------------------------------------------
// Starting the console's side.

static int read_file(const char *path) {
    char text[64], found[3][16];
    int fd, length;

    fd = open(path, O_RDONLY);
    if (fd < 0)
        return 0;
    length = read(fd, text, sizeof(text) - 1);
    close(fd);
    if (length <= 0)
        return 0;
    text[length] = 0;
    if (sscanf(text, "%15s %15s %15s", found[0], found[1], found[2]) != 3)
        return 0;
    memcpy(addresses, found, sizeof(addresses));
    return 1;
}

// IPCONFIG.DAT beside the loader, wherever that is: a memory card, a USB drive, the host.
// It's read before the IOP is started afresh, while whatever started the loader still has
// the modules there that it read the loader with.
static int read_beside(void) {
    static const char *names[] = {"IPCONFIG.DAT", "ipconfig.dat"};
    char path[96];
    int i;

    for (i = 0; i < 2 && folder[0]; i++) {
        sprintf(path, "%s%s", folder, names[i]);
        if (read_file(path)) {
            sprintf(address_source, "from %.40s", path);
            return 1;
        }
    }
    return 0;
}

// And where ps2link keeps it, on the card in the first slot, once the IOP is afresh.
static int read_card(void) {
    SifLoadModule("rom0:SIO2MAN", 0, NULL);
    SifLoadModule("rom0:MCMAN", 0, NULL);
    card_ready = 1;
    if (!read_file("mc0:/SYS-CONF/IPCONFIG.DAT"))
        return 0;
    strcpy(address_source, "from mc0:/SYS-CONF/IPCONFIG.DAT");
    return 1;
}

// The IOP started afresh, and what's needed to load modules into it from here.
// Makes the IOP start again without asking it. A start that's asked for is carried out by
// a thread of the IOP's, and one that's being kept from running (a thread above it that
// never sleeps: docs/supervision.md) never gets to it; nor can anything else be asked of
// such an IOP: the loader's start asks for a piece of the IOP's memory before its first line
// is reached, and waits for ever. So before the loader is started, four instructions
// are written over the IOP's exception vector with the SIF's DMA, which asks nothing of
// it: at the next interrupt it takes it jumps to the ROM and starts as it does at power
// on. Five seconds are given for its flag. An IOP with interrupts off isn't reached.
//
// Nothing of PS2SDK's is used, and nothing printed, which goes by the IOP. The time is told
// by the EE's own count of its cycles: the resident and its vertical blanks aren't there yet.
static void iop_force(void) {
    static unsigned int jump[4] __attribute__((aligned(64))) = {
        0x40806000, // mtc0 $0, $12: interrupts off
        0x3c08bfc0, // lui $8, 0xbfc0
        0x01000008, // jr $8
        0x00000000, // nop
    };
    unsigned int before, now, cycles = 0, seconds = 0;
    SifDmaTransfer_t transfer;
    int id = 0, i;

    transfer.src = jump;
    transfer.dest = (void *)0x80;
    transfer.size = sizeof(jump);
    transfer.attr = 0;
    FlushCache(0);
    sceSifStopDma(); // nothing more is taken from the IOP that's going
    SMFLG = 0x70000; // the IOP's flags put down: the ones seen after are the new IOP's
    for (i = 0; i < 1000 && !id; i++) {
        DIntr();
        id = sceSifSetDma(&transfer, 1);
        EIntr();
    }
    // And what the kernel keeps of the IOP that's going, as a start that's asked for clears
    // it: the loader's start then waits for the new IOP's, and doesn't write to the old one's
    sceSifSetReg(SIF_SYSREG_RPCINIT, 0);
    sceSifSetReg(SIF_SYSREG_SUBADDR, 0);
    __asm__ volatile("mfc0 %0, $9" : "=r"(before));
    while (!(SMFLG & 0x40000) && seconds < 5) {
        __asm__ volatile("mfc0 %0, $9" : "=r"(now));
        cycles += now - before;
        before = now;
        if (cycles >= 294912000) {
            cycles -= 294912000;
            seconds++;
        }
    }
}

static void iop_afresh(void) {
    card_ready = 0;
    beat_seen = 0; // no beat is looked for until the module that's about to be loaded gives one
    beat_off = 0;
    quiet_until = fields;
    while (!SifIopReset("", 0)) {
    }
    while (!SifIopSync()) {
    }
    SifInitRpc(0);
    SifLoadFileInit();
    SifInitIopHeap();
    sbv_patch_enable_lmb();
    sbv_patch_disable_prefix_check();
}

// What the IOP's module asks of this side comes as a command, and the library forgets who
// takes it each time the IOP is started afresh.
static void commands_taken(void) {
    // The library has no table for a program's own commands until it's given one.
    SifSetCmdBuffer(command_handlers, 32);
    SifAddCmdHandler(SIF_EXEC, on_exec, NULL);
}

#ifndef SELFTEST
static int network_column = COLUMN_VALUE; // where the next module's name goes on its row

// What the last module to be loaded gave: its number, or why it has none, and what its
// start returned.
static int load_id, load_result;

static int load(const char *name, void *module, unsigned int size, int length, const char *arguments) {
    int result = 0;
    int id = SifExecModuleBuffer(module, size, length, arguments, &result);
    int failed = id < 0 || result == 1;
    load_id = id, load_result = result;
    screen_text(ROW_NETWORK, network_column, failed ? COLOUR_BAD : COLOUR_TEXT, name);
    network_column += strlen(name) + 1;
    return failed;
}

// One of console/iop/bay.c's two modules, loaded for what it has to say and gone again: the
// thirty bits of it, or all ones if it couldn't be asked.
static unsigned int bay_ask(void *module, unsigned int size) {
    int result = 0;
    if (SifExecModuleBuffer(module, size, 0, NULL, &result) < 0 || (result & 3) != 1)
        return 0xffffffff;
    return (unsigned int)result >> 2;
}

static const char *const bay_address[] = {"good", "EEPROM error", "test failed", "all zeros", "sum wrong"};

// What's shown when a network module didn't load, in the two rows a program's name and
// note would have, and printed whether or not one failed: the bay as it was found, how
// long its driver took, the bay and the adapter after, and the module that failed with
// what it gave. docs/games.md has what to make of them.
static void bay_show(const char *failed, unsigned int before, unsigned int after, unsigned int tenths, int dev9_id,
                     int dev9_result, int again, int on_screen) {
    char line[96];
    if (before == 0xffffffff)
        sprintf(line, "not asked");
    else
        sprintf(line, "chip %02x power %02x r60 %x r62 %x r64 %02x%s", before & 0xff, before >> 8 & 0xff,
                before >> 16 & 0xf, before >> 20 & 0xf, before >> 24 & 0x3f, again ? ", again" : "");
    sprintf(line + strlen(line), "; dev9 %u.%u s (%d, %d)", tenths / 10, tenths % 10, dev9_id, dev9_result);
    if (on_screen)
        screen_row(ROW_LAST, "Bay", COLOUR_TEXT, line);
    printf("ps2mcp: the bay %s\n", line);
    if (after == 0xffffffff)
        sprintf(line, "after: not asked");
    else
        sprintf(line, "after: power %02x rev %02x has %02x addr %s", after >> 16 & 0xff, after & 0xff,
                after >> 8 & 0xff, (after >> 24 & 7) < 5 ? bay_address[after >> 24 & 7] : "?");
    sprintf(line + strlen(line), "; %s (%d, %d)", failed, load_id, load_result);
    if (on_screen)
        screen_row(ROW_NOTE, "", COLOUR_TEXT, line);
    printf("ps2mcp: the bay %s\n", line);
}

// What the part that stays beside a game left when its watch for a host ran out and it
// started the console again (console/game/stay.c, leave_word): the one word that outlasts
// that, in the DMA controller's stall address. Taken once, and the register cleared.
static unsigned int last_word; // the word a restart of the loader's own kind left, or 0
static int watch_said(char *to) {
    static const char *const states[] = {"waiting",        "binding memory", "binding loader",  "asking memory",
                                         "loading",        "freeing",        "serving",         "gave up",
                                         "asking handler", "settling",       "asking to leave", "taking back"};
    const unsigned int word = D_STADR;
    last_word = 0;
    if (word >> 23 == LAST_MARK) {
        D_STADR = 0;
        last_word = word;
        // It came back from its ROM to this, now or before
        self_starting |= (word >> 19 & 3) >= DONE_ROM || (word >> 16 & 1);
        // A step the resident took by itself: counted on from, and a beat looked for
        if ((word >> 21 & 3) == WHO_NO_BEAT && (word >> 19 & 3) != DONE_NOTHING) {
            if ((word >> 19 & 3) >= DONE_ROM)
                steps = word >> 14 & 3; // which a start from the ROM doesn't keep
            stepped = 2;
        }
        return 0;
    }
    if (word >> 23 != 0xA7)
        return 0;
    D_STADR = 0;
    self_starting = 1;
    return sprintf(to, "%s, module %u, loads %u, %u s, bay %s, asked %s, refused %u",
                   (word >> 19 & 15) < 12 ? states[word >> 19 & 15] : "?", word >> 16 & 7, word >> 14 & 3, word & 255,
                   word >> 13 & 1 ? "shut" : "not shut", word >> 12 & 1 ? "yes" : "no", word >> 8 & 15);
}

static int load_modules(void) {
#ifdef STEP1_FAILS
    // For scripts/step-test: an IOP started afresh for want of a beat, and no better for it
    if (stepped)
        return 1;
#endif
    char arguments[256], watch[96];
    int length = 0, failed = 0, i;
    const int watched = watch_said(watch);

    for (i = 0; i < 3; i++) {
        strcpy(arguments + length, addresses[i]);
        length += strlen(addresses[i]) + 1;
    }
    length += sprintf(arguments + length, "%x", (unsigned int)exec_buffer) + 1;
    length += sprintf(arguments + length, "%x", (unsigned int)&memory_request) + 1;

    // The bay is asked how it is before its driver has touched it, and the driver is timed:
    // it tries the adapter up to eight times, six and a half seconds apart, when it finds
    // the bay off. Neither is shown unless a module then fails.
    {
        static const struct {
            const char *name;
            unsigned char *module;
            unsigned int *size;
        } modules[] = {{"dev9", dev9_irx, &size_dev9_irx},          {"netman", netman_irx, &size_netman_irx},
                       {"smap", smap_irx, &size_smap_irx},          {"ps2ip", ps2ip_irx, &size_ps2ip_irx},
                       {"ioptrap", ioptrap_irx, &size_ioptrap_irx}, {"ps2mcp", ps2mcp_irx, &size_ps2mcp_irx}};
        const unsigned int before = bay_ask(baybefore_irx, size_baybefore_irx);
        // A bay that says it is on is shut down, for its driver to power on: bay.c has why
        const int shut = bay_ask(bayoff_irx, size_bayoff_irx) == 1;
        unsigned int since = fields, tenths = 0, after = 0xffffffff;
        int again = 0;
        int dev9_id = 0, dev9_result = 0;
        for (i = 0; i < 6; i++) {
            const int last = i == 5;
            int this_failed;
            if (last) {
                // The module is told how the bay was, to say in what it says of the console:
                // a start that had to begin again is then known to a host with no screen to read
                char *bay = arguments + length;
                if (before == 0xffffffff)
                    bay += sprintf(bay, "not asked");
                else
                    bay += sprintf(bay, "chip %02x power %02x%s", before & 0xff, before >> 8 & 0xff,
                                   shut ? ", shut down" : "");
                bay += sprintf(bay, "; dev9 %u.%u s", tenths / 10, tenths % 10);
                if (after != 0xffffffff)
                    bay += sprintf(bay, "; after power %02x rev %02x addr %s", after >> 16 & 0xff, after & 0xff,
                                   (after >> 24 & 7) < 5 ? bay_address[after >> 24 & 7] : "?");
                if (again)
                    bay += sprintf(bay, "; again");
                length = bay + 1 - arguments;
                // And what a watch that ran out before this start left, if one did
                if (watched && length + watched + 1 <= 250) {
                    strcpy(arguments + length, watch);
                    length += watched + 1;
                } else if (last_word && length + 11 <= 250) {
                    // or the word another restart left, for the module to put into words
                    length += sprintf(arguments + length, "-") + 1;
                    length += sprintf(arguments + length, "%x", last_word) + 1;
                }
            }
            this_failed =
                load(modules[i].name, modules[i].module, *modules[i].size, last ? length : 0, last ? arguments : NULL);
            if (i == 0) {
                tenths = (fields - since) / 6;
                dev9_id = load_id, dev9_result = load_result;
                // A bay the driver took as running, whose adapter answers with ones or zeros:
                // the driver shuts it down, and everything is begun again, once, on an IOP
                // afresh, where the driver finds the bay off and powers it on. bay.c has why.
                after = this_failed ? 0xffffffff : bay_ask(bayafter_irx, size_bayafter_irx);
                if (!this_failed && !again) {
                    const unsigned int revision = after & 0xff;
                    if (after != 0xffffffff && (after >> 16 & 4) && (revision == 0xff || revision == 0)) {
                        bay_ask(baystop_irx, size_baystop_irx);
                        iop_afresh();
                        commands_taken(); // or no program is ever run: the module's asking goes unheard
                        screen_row(ROW_NETWORK, "Network", COLOUR_TEXT, "");
                        network_column = COLUMN_VALUE;
                        again = 1;
                        since = fields;
                        i = -1;
                        continue;
                    }
                }
            }
            if (this_failed && !failed) {
                bay_show(modules[i].name, before, after, tenths, dev9_id, dev9_result, again, 1);
            }
            failed |= this_failed;
        }
        if (!failed) // Printed all the same, for whoever reads what the console prints
            bay_show("all loaded, the last", before, after, tenths, dev9_id, dev9_result, again, 0);
    }
    return failed;
}
#endif

// The first start: the IOP afresh, and the console's addresses found.
static void cold_start(int argc, char *argv[]) {
    int i;

    // The addresses as arguments come first: scripts/start-from-ps2link gives the ones the
    // console already has. Then IPCONFIG.DAT's, then the defaults.
    if (addresses_known) {
        source = "before the reset";
    } else if (argc >= 4 && strlen(argv[1]) < 16 && strlen(argv[2]) < 16 && strlen(argv[3]) < 16) {
        for (i = 0; i < 3; i++)
            strcpy(addresses[i], argv[i + 1]);
        source = "its arguments";
    } else if (argc >= 1) {
        // Where IPCONFIG.DAT is looked for first: beside this program.
        const char *end = strrchr(argv[0], '/');
        if (!end)
            end = strrchr(argv[0], ':');
        if (end && (unsigned int)(end - argv[0]) + 1 < sizeof(folder))
            memcpy(folder, argv[0], end - argv[0] + 1);
        source = NULL;
    }

    SifInitRpc(0);
    if (!source && read_beside())
        source = "IPCONFIG.DAT";
    iop_afresh();

    if (!source && !read_card())
        strcpy(address_source, "no IPCONFIG.DAT: the defaults");
    addresses_known = 1;
}

static __attribute__((unused)) void describe_end(char *text) { // the self-test's
    if (ended.kind == ENDED_EXITED)
        sprintf(text, "exited with %d", ended.code);
    else if (ended.kind == ENDED_CRASHED)
        sprintf(text, "crashed: cause 0x%08x at 0x%08x, address 0x%08x, ra 0x%08x", ended.cause, ended.epc,
                ended.bad_address, ended.registers[31][0]);
    else if (ended.kind == ENDED_STOPPED)
        sprintf(text, "was stopped");
    else
        sprintf(text, "ended, it isn't known how");
}

static unsigned int pads_open; // the controller ports a padman has open, as the module last said

// What console this is, on the screen: the model, the BIOS and the drive as the module found
// them, and the EE and the GS as they say themselves.
static __attribute__((unused)) void show_console(int control) {
    static struct p2mc_console console __attribute__((aligned(64)));
    static unsigned int record[16] __attribute__((aligned(64)));
    static const char *const regions[][2] = {
        {"J", "Japan"}, {"A", "America"}, {"E", "Europe"}, {"H", "Asia"}, {"C", "China"}};
    char text[80], place[24];
    const char *v = console.romver;
    unsigned int prid, fcr0, i;
    unsigned long long csr;

    memset(&console, 0, sizeof(console));
    if (control >= 0)
        read(control, &console, sizeof(console));
    pads_open = console.pads;
#ifdef PREVIEW
    strcpy(console.model, "SCPH-30001");
    strcpy(console.romver, "0110AC20000727");
    console.drive[0] = 1, console.drive[1] = 2, console.drive[2] = 4;
#endif
    console.model[sizeof(console.model) - 1] = console.romver[sizeof(console.romver) - 1] = 0;

    screen_cell(ROW_CONSOLE, COLUMN_LABEL, COLUMN_VALUE, "Console", COLOUR_TITLE,
                console.model[0] ? console.model : "A model that doesn't say");
    if (strlen(v) >= 14) {
        sprintf(place, "region %c", v[4]);
        for (i = 0; i < sizeof(regions) / sizeof(regions[0]); i++)
            if (v[4] == regions[i][0][0])
                strcpy(place, regions[i][1]);
        sprintf(text, "%c.%c%c for %.10s, %.4s-%.2s-%.2s", v[0] == '0' ? v[1] : v[0], v[2], v[3], place, v + 6, v + 10,
                v + 12);
    } else {
        sprintf(text, "Not known");
    }
    screen_cell(ROW_CONSOLE + 2, COLUMN_LABEL, COLUMN_VALUE, "BIOS", COLOUR_TEXT, text);
    if (console.drive[0] | console.drive[1] | console.drive[2])
        sprintf(text, "Controller %d.%d.%d", console.drive[0], console.drive[1], console.drive[2]);
    else
        sprintf(text, "Not known");
    screen_cell(ROW_CONSOLE + 4, COLUMN_LABEL, COLUMN_VALUE, "Drive", COLOUR_TEXT, text);

    __asm__ volatile("mfc0 %0, $15\n cfc1 %1, $0" : "=r"(prid), "=r"(fcr0));
    sprintf(text, "PRId 0x%04x", prid);
    screen_cell(ROW_CONSOLE, COLUMN_SECOND, COLUMN_SECOND_VALUE, "EE", COLOUR_TEXT, text);
    sprintf(text, "FCR0 0x%04x", fcr0);
    screen_cell(ROW_CONSOLE + 2, COLUMN_SECOND, COLUMN_SECOND_VALUE, "FPU", COLOUR_TEXT, text);
    csr = *(volatile unsigned long long *)0x12001000;
    sprintf(text, "Revision 0x%02x, ID 0x%02x", (unsigned int)(csr >> 16) & 0xff, (unsigned int)(csr >> 24) & 0xff);
    screen_cell(ROW_CONSOLE + 4, COLUMN_SECOND, COLUMN_SECOND_VALUE, "GS", COLOUR_TEXT, text);

    // The module is told, for HELLO's identity.
    record[0] = RECORD_CONSOLE;
    record[1] = prid, record[2] = fcr0;
    record[3] = (unsigned int)(csr >> 16) & 0xff, record[4] = (unsigned int)(csr >> 24) & 0xff;
    if (control >= 0)
        write(control, record, sizeof(record));
}

// The same for the screen, with the program's name, and the colour to say it in.
static __attribute__((unused)) unsigned int describe_last(char *text) {
    if (ended.kind == ENDED_EXITED)
        sprintf(text, "%.44s exited with %d", last_name, ended.code);
    else if (ended.kind == ENDED_CRASHED)
        sprintf(text, "%.30s crashed at 0x%08x, cause 0x%08x", last_name, ended.epc, ended.cause);
    else if (ended.kind == ENDED_STOPPED)
        sprintf(text, "%.48s was stopped", last_name);
    else
        sprintf(text, "%.48s ended", last_name);
    return ended.kind == ENDED_CRASHED ? COLOUR_BAD : COLOUR_TEXT;
}

#ifdef SELFTEST
static int step KEPT = 0;

// The log is kept here and written whole each time: not every host: appends.
static char log_text[8192] KEPT = "";

// For the log from where there's no writing a file: beside a program. It's written with the
// next note.
static void note_kept(const char *text) {
    if (strlen(log_text) + strlen(text) + 2 < sizeof(log_text)) {
        strcat(log_text, text);
        strcat(log_text, "\n");
    }
}

// What the debugger is put through with debug_test held: it's held at its first instruction,
// stepped three times, sent on to its own break, moved past that, and sent on to its end.
static void selftest_debug(void) {
    char text[160];
    sprintf(text, "debug: hold %u at 0x%08x, cause 0x%08x, entry 0x%08x, sp 0x%08x", debug_stops, debug_frame.epc,
            debug_frame.cause, program_entry, debug_frame.registers[29][0]);
    note_kept(text);
    if (!(debug_frame.cause & 0x7c)) {
        sprintf(text, "debug: that was a halt, after %u let be; sent on", halt_passed);
        note_kept(text);
        debug_go = DEBUG_CONTINUE;
    } else if (debug_stops <= 3) {
        sprintf(text, "debug: stepping, to 0x%08x", debug_next());
        note_kept(text);
        debug_go = DEBUG_STEP;
    } else {
        if ((debug_frame.cause >> 2 & 31) == 9 && *(unsigned int *)debug_frame.epc == BREAK_INSTRUCTION) {
            note_kept("debug: a break of the program's own, stepped over");
            debug_frame.epc += 4;
        }
        debug_go = DEBUG_CONTINUE;
    }
}

static void note(const char *text) {
    int fd;
    scr_printf("%s\n", text);
    note_kept(text);
    fd = open("host:selftest.log", O_WRONLY | O_CREAT | O_TRUNC);
    if (fd >= 0) {
        write(fd, log_text, strlen(log_text));
        close(fd);
    }
}

static void try_memory(const char *label, unsigned int address, int width, int count, int write, unsigned int value) {
    struct memory_request *request = (struct memory_request *)UNCACHED_SEG(&memory_request);
    struct memory_reply *reply = (struct memory_reply *)UNCACHED_SEG(&memory_reply);
    char text[160];
    unsigned int words[4] = {0, 0, 0, 0};

    request->sequence++;
    request->write = write;
    request->width = width;
    request->address = address;
    request->count = count;
    memcpy(request->data, &value, 4);
    serve_memory();
    memcpy(words, reply->data, reply->length < 16 ? reply->length : 16);
    sprintf(text, "memory: %s: status %d, %u bytes, %08x %08x %08x %08x", label, reply->status, reply->length, words[0],
            words[1], words[2], words[3]);
    note(text);
}

static unsigned int called(void) {
    return 0x12345678;
}

static unsigned char *steps_at;

static void add_step(int op, int width, unsigned int operand) {
    steps_at[0] = op;
    steps_at[1] = width;
    steps_at[2] = steps_at[3] = 0;
    memcpy(steps_at + 4, &operand, 4);
    steps_at += 8;
}

static void word(unsigned int value) {
    memcpy(steps_at, &value, 4);
    steps_at += 4;
}

static void try_sequence(const char *label, int interrupts_off) {
    struct memory_request *request = (struct memory_request *)UNCACHED_SEG(&memory_request);
    struct memory_reply *reply = (struct memory_reply *)UNCACHED_SEG(&memory_reply);
    char text[400];
    unsigned int i, at, words[2 + 12];

    request->sequence++;
    request->write = 2;
    request->count = steps_at - request->data;
    request->data[0] = 0;
    request->data[1] = interrupts_off;
    i = 4096;
    memcpy(request->data + 4, &i, 4);
    serve_memory();
    memset(words, 0, sizeof(words));
    memcpy(words, reply->data, reply->length < sizeof(words) ? reply->length : sizeof(words));
    at = sprintf(text, "sequence: %s: status %d, %u steps, %u bytes:", label, reply->status, words[0], words[1]);
    for (i = 0; i < words[1] / 4 && i < 12; i++)
        at += sprintf(text + at, " %08x", words[2 + i]);
    note(text);
    steps_at = request->data + 8;
}

static void selftest_sequences(void) {
    static unsigned int target[4] __attribute__((aligned(16))) = {0xaaaa0001, 0xaaaa0002, 0xaaaa0003, 0xaaaa0004};
    struct memory_request *request = (struct memory_request *)UNCACHED_SEG(&memory_request);
    int off;

    steps_at = request->data + 8;
    for (off = 0; off < 2; off++) {
        add_step(OP_TIME, 4, 0), add_step(OP_TIME, 4, 0), add_step(OP_TIME, 4, 0), add_step(OP_TIME, 4, 0);
        try_sequence(off ? "four times, interrupts off" : "four times", off);
        add_step(OP_TIME, 4, 0), add_step(OP_DELAY, 0, 100000), add_step(OP_TIME, 4, 0);
        add_step(OP_READ, 4, 0xbfc00000), add_step(OP_TIME, 4, 0);
        try_sequence("a delay of 100000 and a read of the ROM, timed", off);
        add_step(OP_WRITE, 4, (unsigned int)target), word(0xbbbb0001);
        add_step(OP_REPEAT, 0, 3), add_step(OP_READ, 4, (unsigned int)target),
            add_step(OP_READ, 2, (unsigned int)target + 4), add_step(OP_END, 0, 0);
        add_step(OP_READ, 8, (unsigned int)target + 8);
        try_sequence("a write, three rounds of two reads, a read of 8", off);
        add_step(OP_CALL, 4, (unsigned int)called);
        add_step(OP_WAIT, 4, (unsigned int)target), word(1000), word(0xffff0000), word(0xbbbb0000);
        add_step(OP_WAIT, 4, (unsigned int)target), word(50000), word(0xffffffff), word(0x12121212);
        add_step(OP_TIME, 4, 0);
        try_sequence("a call, a wait that's met, one that isn't", off);
        add_step(OP_READ, 4, (unsigned int)target), add_step(OP_READ, 4, 0x40000000),
            add_step(OP_READ, 4, (unsigned int)target);
        try_sequence("a read of nothing in the middle", off);
        add_step(OP_TIME, 4, 0), add_step(OP_DELAY, 0, 30000000), add_step(OP_TIME, 4, 0);
        try_sequence("a tenth of a second", off);
    }
}

static void selftest_capture(void) {
    struct memory_request *request = (struct memory_request *)UNCACHED_SEG(&memory_request);
    struct memory_reply *reply = (struct memory_reply *)UNCACHED_SEG(&memory_reply);
    struct capture capture = {0, 0, 0, 0, 0, 0, 0}; // what's shown
    unsigned int answer[4] = {0, 0, 0, 0};
    char text[160];
    int fd;

    request->sequence++;
    request->write = 3;
    memcpy(request->data, &capture, sizeof(capture));
    serve_memory();
    memcpy(answer, reply->data, 16);
    sprintf(text, "capture: status %d, %u bytes at 0x%08x, %u by %u, format %u", reply->status, answer[1], answer[0],
            answer[2] & 0xffff, answer[2] >> 16, answer[3]);
    note(text);
    if (reply->status == P2MC_OK) {
        fd = open("host:capture.bin", O_WRONLY | O_CREAT | O_TRUNC);
        write(fd, (void *)answer[0], answer[1]);
        close(fd);
    }
}

static void selftest_display(const char *when) {
    char text[300];
    sprintf(text,
            "display %s: watching %d, gave up on %08x, %u writes, mask %04x: PMODE %08x DISPFB1 %08x%08x DISPLAY1 "
            "%08x%08x DISPFB2 %08x%08x DISPLAY2 %08x%08x",
            when, trap_index, trap_gave_up, display.count, display.written, (unsigned int)display.registers[0],
            (unsigned int)(display.registers[7] >> 32), (unsigned int)display.registers[7],
            (unsigned int)(display.registers[8] >> 32), (unsigned int)display.registers[8],
            (unsigned int)(display.registers[9] >> 32), (unsigned int)display.registers[9],
            (unsigned int)(display.registers[10] >> 32), (unsigned int)display.registers[10]);
    note(text);
}

static void selftest_memory(void) {
    static unsigned int target[4] __attribute__((aligned(16))) = {0x11111111, 0x22222222, 0x33333333, 0x44444444};
    try_memory("16 bytes of the loader's", (unsigned int)target, 0, 16, 0, 0);
    try_memory("a word written", (unsigned int)target + 4, 4, 1, 1, 0xcafe0001);
    try_memory("one access of 16", (unsigned int)target, 16, 1, 0, 0);
    try_memory("two of 8", (unsigned int)target, 8, 2, 0, 0);
    try_memory("the ROM, the kernel's address", 0xbfc00000, 4, 4, 0, 0);
    try_memory("the kernel's memory", 0x80000000, 4, 4, 0, 0);
    try_memory("timer 0's count", 0x10000000, 4, 1, 0, 0);
    try_memory("and again", 0x10000000, 4, 1, 0, 0);
    try_memory("nothing there", 0x40000000, 4, 1, 0, 0);
    try_memory("a write to nothing", 0x40000000, 4, 1, 1, 1);
    try_memory("misaligned", 0x00100002, 4, 1, 0, 0);
    try_memory("after the faults", (unsigned int)target, 4, 4, 0, 0);
}

static void selftest(int was_warm) {
    static char *programs[][3] = {
        {"host:exit_test.elf", "7", NULL},        {"host:crash_test.elf", "tlb", NULL},
        {"host:crash_test.elf", "address", NULL}, {"host:hang_test.elf", "spin", NULL},
        {"host:display_test.elf", "", NULL},      {"host:hang_test.elf", "sleep", NULL},
        {"host:debug_test.elf", NULL, NULL},      {"host:file_test.elf", NULL, NULL},
        {"host:pad_test.elf", "2", NULL},         {"host:exit_test.elf", "0", NULL},
    };
    char text[400];

    if (was_warm) {
        describe_end(text);
        note(text);
        {
            struct display now = display;
            display = display_before;
            selftest_display("of the program");
            display = now;
        }
        sprintf(text,
                "capture beside it: status %d; trouble %u: D_CTRL %08x D_ENABLER %08x D1_CHCR %08x GIF_STAT before "
                "%08x VIF1_STAT %08x GS_CSR %08x GIF_STAT %08x",
                selftest_capture_status, capture_trouble[0], capture_trouble[1], capture_trouble[2], capture_trouble[3],
                capture_trouble[4], capture_trouble[5], capture_trouble[6], capture_trouble[7]);
        note(text);
        selftest_capture_status = 99;
        memset(capture_trouble, 0, sizeof(capture_trouble));
    } else {
        note("selftest: started");
        selftest_display("at the start");
        selftest_memory();
        selftest_sequences();
        selftest_capture();
    }
    if (step < (int)(sizeof(programs) / sizeof(programs[0]))) {
        char **argv = programs[step++];
        int count = 0;
        while (argv[count])
            count++;
        sprintf(text, "selftest: starting %s %s", count > 0 ? argv[0] : "?", count > 1 ? argv[1] : "");
        note(text);
        debug_flags = strcmp(argv[0], "host:debug_test.elf") ? 0 : DEBUG_HOLD | DEBUG_ENTRY;
        debug_stops = 0;
        if (!strcmp(argv[0], "host:hang_test.elf"))
            selftest_countdown = 180; // the resident stops it three seconds in
        sprintf(text, "selftest: couldn't start it (%d)", start_program(count, argv, -1));
        note(text);
    }
    note("selftest finished");
    SleepThread();
}
#endif

int main(int argc, char *argv[]) {
    ee_sema_t sema;
    int was_warm, control = -1;
    char text[160];

#if !defined(SELFTEST) && !defined(PREVIEW)
    if (SMFLG & FLAG_RESET) // a RESET that nothing of the loader's was there to take
        warm = 0;
#endif
    was_warm = warm;

    // Before anything is drawn: the loader's own screen is watched as a program's is.
    install_hooks();
#ifdef SELFTEST
    display_before = display; // the program's, for the log
#endif
    memset(&display, 0, sizeof(display));
    display_trap_install();
    screen_start(P2MC_STUB_VERSION);
    screen_row(ROW_NOW, "Now", COLOUR_BUSY, "Starting");
    if (!was_warm)
        cold_start(argc, argv);
    else
        SifInitRpc(0);
    program_running = 0;
    sprintf(text, "%s, port %d", addresses[0], P2MC_PORT);
    screen_row(ROW_ADDRESS, "Address", COLOUR_TITLE, text);
    if (COLUMN_VALUE + strlen(text) + 2 + strlen(address_source) > 78) // it's the path's end that says most
        strcpy(address_source, "from IPCONFIG.DAT");
    screen_text(ROW_ADDRESS, COLUMN_VALUE + strlen(text) + 2, COLOUR_DIM, address_source);
    screen_text(ROW_NETWORK, COLUMN_LABEL, COLOUR_DIM, "Network");

    sema.init_count = 0;
    sema.max_count = 1;
    sema.option = 0;
    exec_sema = CreateSema(&sema);
    commands_taken();
    FlushCache(0); // nothing of exec_buffer is left in the cache to be written over the IOP's
#ifndef SELFTEST
    SMFLG = FLAG_STOP | FLAG_RESET | FLAG_REQUEST | FLAG_REBOOT |
            FLAG_BEAT; // nothing asked of an earlier program is meant for this one
    // The resident is there before anything is asked of the IOP, which may not answer: a
    // padman asked to close a port, a module that doesn't load. Its thread comes before this
    // one, so RESET starts the loader afresh wherever this one is waiting.
    beat_at = fields; // a beat that's owed after a step is waited for from here
    if (stepped)
        stepped = 2;
    resident_install();
#endif

#ifdef SELFTEST
    (void)control;
    (void)text;
    warm = 1;
    selftest(was_warm);
#else
#ifdef PREVIEW
    // For looking at the screen in an emulator, which has no network: as if all were well.
    screen_text(ROW_NETWORK, COLUMN_VALUE, COLOUR_TEXT, "dev9 netman smap ps2ip ioptrap ps2mcp");
    show_console(-1);
    strcpy(last_name, "host:demo.elf");
    ended.kind = ENDED_EXITED;
    screen_row(ROW_LAST, "Last", describe_last(text), text);
    screen_row(ROW_NOW, "Now", COLOUR_GOOD, "Waiting for a program");
    SleepThread();
#endif
    if (!was_warm) {
        if (load_modules()) {
            screen_row(ROW_NOW, "Now", COLOUR_BAD, "A module didn't load. Is there a network adapter?");
            SleepThread();
        }
        warm = 1;
    } else {
        screen_text(ROW_NETWORK, COLUMN_VALUE, COLOUR_TEXT, "dev9 netman smap ps2ip ioptrap ps2mcp");
    }
    control = open("ps2mcp:", O_RDWR);
    show_console(control);
    if (was_warm) {
        pads_close(pads_open);
        if (last_name[0])
            screen_row(ROW_LAST, "Last", describe_last(text), text);
        write(control, &ended, sizeof(ended));
        ended.kind = 0;
    }
    screen_row(ROW_NOW, "Now", COLOUR_GOOD, "Waiting for a program");

    for (;;) {
        WaitSema(exec_sema);
        run(control);
    }
#endif
    return 0;
}
