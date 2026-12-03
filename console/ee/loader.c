// ps2mcp.elf: the loader. It starts the IOP afresh, loads the network's modules and ps2mcp.irx
// from inside itself, shows the address the console is listening on, and then waits to be
// given programs to start, and takes the EE back when one ends.
//
// It's linked high in memory (scripts/build-console says where), out of the way of the
// programs it starts, which load from 0x00100000 as PS2 programs do.
//
// The console's address, netmask and gateway are its three arguments if it has them. Otherwise
// they come from IPCONFIG.DAT, three dotted numbers with spaces between, looked for where
// ps2link looks: beside this program, then in mc0:/SYS-CONF. Without either they're
// 192.168.0.10, 255.255.255.0 and 192.168.0.1, as ps2link's are.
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
//   (crash.S). The registers are kept, and the program is sent to crash_landing, which calls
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
// A RESET clears `warm` first, so the loader starts as it did the first time: the IOP afresh,
// the modules loaded again.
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
#include <sifcmd.h>
#include <sifrpc.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "protocol.h"

#define SIF_EXEC 20
#define RUN_MAX 512
#define MAX_ARGUMENTS 16

// The records written to ps2mcp.irx's device.
#define RECORD_STARTED 1
#define RECORD_ENDED 2
#define ENDED_EXITED 1
#define ENDED_CRASHED 2
#define ENDED_STOPPED 3

// The bits of SMFLG that ps2mcp.irx sets. The SIF's own are 0x10000 and up. The register is
// reached as a program reaches it: the kernel calls an interrupt's handler in user mode.
#define SMFLG (*(volatile unsigned int *)0x1000f230)
#define FLAG_STOP 0x100
#define FLAG_RESET 0x200
#define FLAG_REQUEST 0x400

#define MEMORY_MAX 16384


extern unsigned char dev9_irx[], netman_irx[], smap_irx[], ps2ip_irx[], ioptrap_irx[], ps2mcp_irx[];
extern unsigned int size_dev9_irx, size_netman_irx, size_smap_irx, size_ps2ip_irx, size_ioptrap_irx,
    size_ps2mcp_irx;
extern void __start(void);

#define KEPT __attribute__((section(".data")))

// What outlasts a program: in .data, which starting again doesn't clear.
static int warm KEPT = 0;            // the loader has started before, and the IOP is set up
static int program_running KEPT = 0; // the EE was handed to a program
static int addresses_known KEPT = 0; // the addresses have been found, and aren't looked for again
unsigned int program_entry KEPT = 0; // where program_shim goes on to
unsigned int program_gp KEPT = 0;
static char addresses[3][16] KEPT = {"192.168.0.10", "255.255.255.0", "192.168.0.1"};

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
extern struct {
    unsigned int registers[32][4];
    unsigned int status, cause, epc, bad_address;
} crash_frame;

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
    scr_printf("ps2mcp crashed: cause 0x%08x at 0x%08x,\naddress 0x%08x, ra 0x%08x, sp 0x%08x.\n",
               ended.cause, ended.epc, ended.bad_address, ended.registers[31][0],
               ended.registers[29][0]);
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
    if (memory_guarded) {
        // Not a crash but an access the host asked for, which gets FAULT for an answer.
        memory_guarded = 0;
        return memory_landing;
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
    unsigned int write;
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

// Answers the request ps2mcp.irx has put in memory_request.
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
    if (width != 0 && width != 1 && width != 2 && width != 4 && width != 8 && width != 16)
        reply->status = P2MC_BAD_REQUEST;
    else if (request->count > MEMORY_MAX || length > MEMORY_MAX)
        reply->status = P2MC_BAD_REQUEST;
    else if (width && request->address % width)
        reply->status = P2MC_BAD_ADDRESS;
    else
        reply->status = memory_access(request, request->write ? request->data : reply->data, length);
    if (reply->status == P2MC_OK && !request->write)
        reply->length = length;
    if (request->write) {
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
    unsigned int flags = SMFLG & (FLAG_STOP | FLAG_RESET | FLAG_REQUEST);
    (void)cause;
#ifdef SELFTEST
    if (selftest_countdown && !--selftest_countdown)
        flags = FLAG_STOP;
    else
        flags = 0;
#else
    if (flags)
        SMFLG = flags; // the EE's writes clear bits
#endif
    if (flags) {
        stop_flags |= flags;
        iSignalSema(stop_sema);
    }
    ExitHandler();
    return 0;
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
        if (flags & (FLAG_STOP | FLAG_RESET))
            break;
        if (flags & FLAG_REQUEST)
            serve_memory();
    }
    if (flags & FLAG_RESET)
        warm = 0;
    if (program_running)
        ended.kind = ENDED_STOPPED;
    program_running = 0;
    _ExecPS2(__start, &_gp, 1, restart_arguments);
    for (;;) {
    }
}

// Called by program_shim before a program's first instruction, and by the loader for itself.
void resident_install(void) {
    ee_sema_t sema;
    ee_thread_t thread;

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

    for (i = 1; i <= 3; i++)
        SetVTLBRefillHandler(i, crash_vector);
    for (i = 0; i < sizeof(causes) / sizeof(causes[0]); i++)
        SetVCommonHandler(causes[i], crash_vector);
    FlushCache(0);
    FlushCache(2);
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
            if (segment.type != 1 || segment.vaddr < 0x00100000 ||
                segment.vaddr + segment.filesz > 0x01a00000)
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
    int fd;

    record[0] = RECORD_STARTED;
    record[1] = P2MC_OK;
    memset(&elf, 0, sizeof(elf));
    fd = argc ? open(argv[0], O_RDONLY) : -1;
    if (fd < 0) {
        record[1] = P2MC_NOT_FOUND;
    } else {
        close(fd);
        if (SifLoadElf(argv[0], &elf) != 0 || elf.epc == 0)
            record[1] = P2MC_BAD_REQUEST;
    }
    if (record[1] == P2MC_OK && !patch_exit(argv[0]))
        scr_printf("%s: no Exit found in it: if it exits, the console is its own again\n", argv[0]);
    scr_printf("%s: %s\n", argc ? argv[0] : "?", record[1] == P2MC_OK ? "starting" : "can't be run");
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
    program_entry = elf.epc;
    program_gp = elf.gp;
    ExecPS2(program_shim, &_gp, argc, argv);
    return P2MC_IO;
}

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

// Looks for IPCONFIG.DAT where ps2link does: beside the program, then in mc0:/SYS-CONF.
static int read_addresses(void) {
    static const char *names[] = {"IPCONFIG.DAT", "ipconfig.dat"};
    char path[96];
    int i;

    SifLoadModule("rom0:SIO2MAN", 0, NULL);
    SifLoadModule("rom0:MCMAN", 0, NULL);
    for (i = 0; i < 2 && folder[0]; i++) {
        sprintf(path, "%s%s", folder, names[i]);
        if (read_file(path))
            return 1;
    }
    return read_file("mc0:/SYS-CONF/IPCONFIG.DAT");
}

#ifndef SELFTEST
static int load(const char *name, void *module, unsigned int size, int length, const char *arguments) {
    int result = 0;
    int id = SifExecModuleBuffer(module, size, length, arguments, &result);
    int failed = id < 0 || result == 1;
    scr_printf("  %-8s %s\n", name, failed ? "didn't load" : "loaded");
    return failed;
}

static int load_modules(void) {
    char arguments[96];
    int length = 0, failed = 0, i;

    for (i = 0; i < 3; i++) {
        strcpy(arguments + length, addresses[i]);
        length += strlen(addresses[i]) + 1;
    }
    length += sprintf(arguments + length, "%x", (unsigned int)exec_buffer) + 1;
    length += sprintf(arguments + length, "%x", (unsigned int)&memory_request) + 1;

    failed |= load("dev9", dev9_irx, size_dev9_irx, 0, NULL);
    failed |= load("netman", netman_irx, size_netman_irx, 0, NULL);
    failed |= load("smap", smap_irx, size_smap_irx, 0, NULL);
    failed |= load("ps2ip", ps2ip_irx, size_ps2ip_irx, 0, NULL);
    failed |= load("ioptrap", ioptrap_irx, size_ioptrap_irx, 0, NULL);
    failed |= load("ps2mcp", ps2mcp_irx, size_ps2mcp_irx, length, arguments);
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
    while (!SifIopReset("", 0)) {
    }
    while (!SifIopSync()) {
    }
    SifInitRpc(0);
    SifLoadFileInit();
    SifInitIopHeap();
    sbv_patch_enable_lmb();
    sbv_patch_disable_prefix_check();

    if (!source)
        source = read_addresses() ? "IPCONFIG.DAT" : "the defaults";
    addresses_known = 1;
    scr_printf("Address %s, netmask %s, gateway %s,\nfrom %s.\n\n", addresses[0], addresses[1],
               addresses[2], source);
}

static void describe_end(char *text) {
    if (ended.kind == ENDED_EXITED)
        sprintf(text, "exited with %d", ended.code);
    else if (ended.kind == ENDED_CRASHED)
        sprintf(text, "crashed: cause 0x%08x at 0x%08x, address 0x%08x, ra 0x%08x", ended.cause,
                ended.epc, ended.bad_address, ended.registers[31][0]);
    else if (ended.kind == ENDED_STOPPED)
        sprintf(text, "was stopped");
    else
        sprintf(text, "ended, it isn't known how");
}

#ifdef SELFTEST
static int step KEPT = 0;

// The log is kept here and written whole each time: not every host: appends.
static char log_text[2048] KEPT = "";

static void note(const char *text) {
    int fd;
    scr_printf("%s\n", text);
    if (strlen(log_text) + strlen(text) + 2 < sizeof(log_text)) {
        strcat(log_text, text);
        strcat(log_text, "\n");
    }
    fd = open("host:selftest.log", O_WRONLY | O_CREAT | O_TRUNC);
    if (fd >= 0) {
        write(fd, log_text, strlen(log_text));
        close(fd);
    }
}

static void try_memory(const char *label, unsigned int address, int width, int count, int write,
                       unsigned int value) {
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
    sprintf(text, "memory: %s: status %d, %u bytes, %08x %08x %08x %08x", label, reply->status,
            reply->length, words[0], words[1], words[2], words[3]);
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
        {"host:exit_test.elf", "7", NULL},
        {"host:crash_test.elf", "tlb", NULL},
        {"host:crash_test.elf", "address", NULL},
        {"host:hang_test.elf", "spin", NULL},
        {"host:hang_test.elf", "sleep", NULL},
        {"host:exit_test.elf", "0", NULL},
    };
    char text[160];

    if (was_warm) {
        describe_end(text);
        note(text);
    } else {
        note("selftest: started");
        selftest_memory();
    }
    if (step < (int)(sizeof(programs) / sizeof(programs[0]))) {
        char **argv = programs[step++];
        sprintf(text, "selftest: starting %s %s", argv[0], argv[1]);
        note(text);
        if (!strcmp(argv[0], "host:hang_test.elf"))
            selftest_countdown = 180; // the resident stops it three seconds in
        sprintf(text, "selftest: couldn't start it (%d)", start_program(2, argv, -1));
        note(text);
    }
    note("selftest finished");
    SleepThread();
}
#endif

int main(int argc, char *argv[]) {
    ee_sema_t sema;
    int was_warm = warm, control = -1;
    char text[160];

    init_scr();
    scr_printf("ps2mcp\n\n");
    if (!was_warm)
        cold_start(argc, argv);
    else
        SifInitRpc(0);
    program_running = 0;

    sema.init_count = 0;
    sema.max_count = 1;
    sema.option = 0;
    exec_sema = CreateSema(&sema);
    // The library has no table for a program's own commands until it's given one.
    SifSetCmdBuffer(command_handlers, 32);
    SifAddCmdHandler(SIF_EXEC, on_exec, NULL);
    FlushCache(0); // nothing of exec_buffer is left in the cache to be written over the IOP's
    install_hooks();
#ifndef SELFTEST
    SMFLG = FLAG_STOP | FLAG_RESET | FLAG_REQUEST; // nothing asked of an earlier program is meant for this one
#endif

#ifdef SELFTEST
    (void)control;
    (void)text;
    warm = 1;
    selftest(was_warm);
#else
    if (!was_warm) {
        if (load_modules()) {
            scr_printf("\nA module didn't load. Is there a network adapter?\n");
            SleepThread();
        }
        warm = 1;
    }
    control = open("ps2mcp:", O_WRONLY);
    if (was_warm) {
        describe_end(text);
        scr_printf("The last program %s.\n", text);
        write(control, &ended, sizeof(ended));
        ended.kind = 0;
    }
    scr_printf("\nListening on %s, port %d.\n\n", addresses[0], P2MC_PORT);
    resident_install();

    for (;;) {
        WaitSema(exec_sema);
        run(control);
    }
#endif
    return 0;
}
