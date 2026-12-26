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
// 25 MB would reach it. A program that resets the IOP loses ps2mcp.irx with it: the
// resident, if a host has asked it to watch for the IOP's beat, then starts the loader
// afresh (below).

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

#include "eeiop.h"
#include "protocol.h"
#include "screen.h"

#define RUN_MAX 512
#define MAX_ARGUMENTS 16

// The bits of SMFLG that ps2mcp.irx sets. The SIF's own are 0x10000 and up. The register is
// reached as a program reaches it: the kernel calls an interrupt's handler in user mode.
#define SMFLG (*(volatile unsigned int *)0x1000f230)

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
static int self_starting KEPT = 0; // a loader before this one found a word: the console comes back to ps2mcp
static void leave_last(unsigned int who, unsigned int done, unsigned int seconds) {
    D_STADR = LAST_MARK << 23 | who << 21 | done << 19 | (program_running ? WAS_PROGRAM : WAS_IDLE) << 17 |
              (self_starting ? 1u : 0) << 16 | (seconds < 255 ? seconds : 255) << 4;
}

// The beat (docs/supervision.md): ps2mcp's module on the IOP raises a bit of SMFLG once a
// second, from a thread run when its listener would be. The resident puts it down and counts
// vertical blanks since. None for the time allowed, and nobody can reach the console: the
// IOP is starved, or dead, or a program started it again without ps2mcp's module. So the
// loader is started as it first started, the IOP afresh, as a host's reset would have it,
// with a word left to say so. Only once a host has asked for the watching (QUIET), which
// the module then starts beating for, and not while a silence a host agreed is running. A
// loader that starts afresh watches nothing until it's asked again: a console that was
// asked for nothing is still.
#define BEAT_ALLOWED (20 * 60)                     // vertical blanks
static volatile unsigned int beat_seen KEPT = 0;   // one has been, since the IOP was last started
static volatile unsigned int beat_at KEPT = 0;     // the vertical blank the last was put down at
static volatile unsigned int quiet_until KEPT = 0; // the vertical blank a silence is agreed until
static volatile unsigned int watching KEPT = 0;    // a host has asked for it, since the IOP was last started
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
#define FLAG_HALT_AGAIN 0x10000000        // of stop_flags, the resident's own: not one of SMFLG's

#include "display.c"
#include "landing.c"
#include "memory.c"
#include "sequence.c"
#include "capture.c"
#include "resident.c"
#include "debug.c"
#include "programs.c"
#include "start.c"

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

int main(int argc, char *argv[]) {
    ee_sema_t sema;
    int was_warm, control = -1;
    char text[160];

#ifndef PREVIEW
    if (SMFLG & FLAG_RESET) // a RESET that nothing of the loader's was there to take
        warm = 0;
#endif
    was_warm = warm;

    // Before anything is drawn: the loader's own screen is watched as a program's is.
    install_hooks();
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
    SMFLG = FLAG_STOP | FLAG_RESET | FLAG_REQUEST | FLAG_REBOOT |
            FLAG_BEAT; // nothing asked of an earlier program is meant for this one
    // The resident is there before anything is asked of the IOP, which may not answer: a
    // padman asked to close a port, a module that doesn't load. Its thread comes before this
    // one, so RESET starts the loader afresh wherever this one is waiting.
    resident_install();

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
    return 0;
}
