// Starting programs: the same start for each, the resident put beside it, and the handing over
// of the EE.
//
// A piece of the loader: loader.c includes it where it stood, and it's built as part of that
// one file. What it shares with the other pieces is declared there.

// Called by program_shim before a program's first instruction: what the kernel's start of a
// program leaves as the one before had it is put as a console's reset leaves it, so that a
// program finds the same whatever ran before (docs/contract.md). That's VIF0's rows and
// columns, which VIF0's own reset doesn't touch; the counts of the DMA channels that nothing
// of the kernel's or ps2mcp's uses (0, 1, 3, 4, 8 and 9); and the FPU's flags.
void same_start(void) {
    static const unsigned int rows[12]
        __attribute__((aligned(16))) = {0x30000000, 0, 0, 0, 0, 0x31000000}; // STROW, STCOL
    static const unsigned int idle_channels[6] = {0x10008000, 0x10009000, 0x1000b000,
                                                  0x1000b400, 0x1000d000, 0x1000d400};
    int i;
    for (i = 0; i < 3; i++)
        __asm__ volatile("lq $8, 0(%0)\n sq $8, 0(%1)" : : "r"(rows + 4 * i), "r"(0x10004000) : "$8", "memory");
    for (i = 0; i < 6; i++)
        REG32(idle_channels[i] + 0x20) = 0; // Dn_QWC
    __asm__ volatile("ctc1 $0, $31");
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

#ifndef PREVIEW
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
