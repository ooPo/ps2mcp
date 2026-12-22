// Starts a game with the part that stays beside it (docs/games.md): for the loader, when
// it's asked to start one (RUN's flag for a game), and for the trial's starter. The file
// that includes this has <fcntl.h>, <kernel.h>, <stdio.h>, <string.h> and <unistd.h>.
//
// game_check() finds the game's program, the one the disc's SYSTEM.CNF names unless a path is
// given, and says whether it can be started from here, touching nothing. game_go() then
// loads it where it asks to be, puts the part under it at 0xD0000 with the modules it will
// have the IOP load from 0x91000 and a table of them, and starts the game by ExecPS2
// through the part's way in. It doesn't come back.
//
// Whoever calls is in memory the game may want: a large game's program reaches high, with
// memory it wants cleared. The caller's own memory is from its start to where its heap has
// got to, and its stack at the top of memory. The game's bytes are loaded here wherever
// they don't fall on those (one that does can't be started from here). The clearing of
// anything from the caller's start up, and the start itself, are left to a few
// instructions put under where programs are loaded (go.S), run with interrupts off.

extern unsigned char stay_bin[], go_bin[];
extern unsigned int size_stay_bin, size_go_bin;
extern unsigned char dev9_irx[], netman_irx[], smap_irx[], mcpnet_irx[], ioptrap_irx[], ps2mcp_game_irx[];
extern unsigned int size_dev9_irx, size_netman_irx, size_smap_irx, size_mcpnet_irx, size_ioptrap_irx,
    size_ps2mcp_game_irx;
extern char _ftext[];

// What's under where programs load, from the kernel's end: the mailbox and the answer's
// place (stay.c), the table of the modules, the modules, the part, and the last step
// clang-format off
enum {
    GAME_STAY_AT = 0x000D0000, GAME_START_AT = GAME_STAY_AT + 8, GAME_MAILBOX = 0x00088000, GAME_TABLE_AT = 0x00090100,
    GAME_ARGUMENTS_AT = 0x00090400, GAME_MODULES_AT = 0x00091000,
    GAME_WATCHDOG_AT = 0x000900C0, // The seconds a host is given to say hello beside the game, for the part
    GAME_GO_AT = 0x000F8000, GAME_LIST_AT = 0x000FC000, GAME_NAME_AT = 0x000FD000, // The last step, its list, the game's name for it
    GAME_PLAIN = 1,      // For comparison: the game started with no part beside it
    GAME_NO_MODULES = 2, // Nothing of ps2mcp for the IOP: what's given as extra alone
};
// clang-format on

struct game_module { // A row of the table, as stay.c reads it
    char name[12];
    unsigned int at, size, arguments_at, arguments_size;
};
struct game_table {
    unsigned int count;
    struct game_module module[8];
};
struct game_header { // An ELF file's, and a part's of it to load: 32-bit, as public documentation gives them
    unsigned char ident[16];
    unsigned short type, machine;
    unsigned int version, entry, parts_at, sections_at, flags;
    unsigned short size, part_size, parts, section_size, sections, names;
};
struct game_part {
    unsigned int type, at, address, physical, in_file, in_memory, flags, align;
};

// The caller's own memory: what it's linked at to its heap's end and a little over, and the
// top of memory, where its stack is
static int game_on_caller(unsigned int from, unsigned int to) {
    const unsigned int own = (unsigned int)_ftext, own_end = (unsigned int)sbrk(0) + 0x10000;
    return (from < own_end && to > own) || to > 0x02000000 - 0x40000;
}

static char game_name[128];
static char game_problem[160];
static unsigned int game_next_module;

// The program's name into game_name. Returns what's wrong, or nothing.
static const char *game_check(const char *program) {
    static char text[512];
    struct game_header header;
    if (program && program[0]) {
        if (strlen(program) >= sizeof game_name) {
            return "the program's path is too long";
        }
        strcpy(game_name, program);
    } else {
        int file = open("cdrom0:\\SYSTEM.CNF;1", O_RDONLY);
        if (file < 0) {
            return "the disc's SYSTEM.CNF didn't open";
        }
        const int length = read(file, text, sizeof text - 1);
        close(file);
        text[length > 0 ? length : 0] = 0;
        const char *boot = strstr(text, "cdrom0:");
        if (!boot) {
            return "the disc's SYSTEM.CNF names no program";
        }
        int letters = 0;
        while (boot[letters] > ' ' && letters < (int)sizeof game_name - 1) {
            ++letters;
        }
        memcpy(game_name, boot, letters);
        game_name[letters] = 0;
    }
    int file = open(game_name, O_RDONLY);
    if (file < 0 || read(file, &header, sizeof header) != sizeof header || memcmp(header.ident, "\177ELF", 4)) {
        if (file >= 0) {
            close(file);
        }
        sprintf(game_problem, "%.100s isn't a program that opens", game_name);
        return game_problem;
    }
    for (int i = 0; i < header.parts; ++i) {
        struct game_part part;
        lseek(file, header.parts_at + i * header.part_size, SEEK_SET);
        read(file, &part, sizeof part);
        if (part.type == 1 && part.in_memory != 0 &&
            (part.address < 0x00100000 ||
             (part.in_file && game_on_caller(part.address, part.address + part.in_file)))) {
            close(file);
            sprintf(game_problem, "a part at %08x with %x bytes of the file falls on what's starting it, %08x to %08x",
                    part.address, part.in_file, (unsigned int)_ftext, (unsigned int)sbrk(0));
            return game_problem;
        }
    }
    close(file);
    return NULL;
}

static void game_add(const char *name, const unsigned char *bytes, unsigned int size, unsigned int arguments_size) {
    struct game_table *table = (struct game_table *)GAME_TABLE_AT;
    struct game_module *module = &table->module[table->count++];
    if (game_next_module + size > GAME_STAY_AT) {
        printf("game: no room under the part for %s\n", name);
        SleepThread();
    }
    memset(module, 0, sizeof *module);
    strcpy(module->name, name);
    module->at = game_next_module, module->size = size;
    module->arguments_at = GAME_ARGUMENTS_AT, module->arguments_size = arguments_size;
    memcpy((void *)game_next_module, bytes, size);
    game_next_module = (game_next_module + size + 63) & ~63u;
}

// What the start has to say once the caller's own way of printing may be gone: on the
// EE's serial port, which an emulator shows and a console leaves unconnected
static void game_note(const char *text) {
    for (; *text; ++text) {
        *(volatile unsigned char *)0x1000F180 = (unsigned char)*text;
    }
}

// Gives the kernel a function of the part's in place of one of its own calls (entry.S),
// and says where the kernel's own was. The kernel has no call that says that: the
// kernel's memory is copied, the call is given, and the one word of it that follows what's given
// is where the kernel's own was. Returns the word's address, or 0 if it wasn't found once.
static unsigned int game_kernel_was[0x80000 / 4];

static unsigned int game_give(int number, unsigned int ours, unsigned int *kernels) {
    volatile unsigned int *const kernel = (volatile unsigned int *)0x80000000;
    static unsigned int places[64]; // Where what's given has been found each time so far
    unsigned int found = 0, at = 0;
    ours |= 0x80000000;
    DIntr(); // No interrupt is to find the thread in kernel mode
    ee_kmode_enter();
    for (unsigned int i = 0; i < 0x80000 / 4; ++i) {
        game_kernel_was[i] = kernel[i];
    }
    ee_kmode_exit();
    EIntr();
    // Given three times, ours the last: the kernel keeps a thread's registers in its
    // memory too, and the first form of this found the value there as well as in the
    // table, in seven games of ten. Only the table's word follows all three.
    for (unsigned int round = 0; round < 3; ++round) {
        const unsigned int given = round == 1 ? ours + 4 : ours;
        SetSyscall(number, (void *)given);
        DIntr();
        ee_kmode_enter();
        if (round == 0) {
            for (unsigned int i = 0; i < 0x80000 / 4 && found < 64; ++i) {
                if (kernel[i] == given && game_kernel_was[i] != given) {
                    places[found++] = i;
                }
            }
        } else {
            unsigned int still = 0;
            for (unsigned int i = 0; i < found; ++i) {
                if (kernel[places[i]] == given) {
                    places[still++] = places[i];
                }
            }
            found = still;
        }
        ee_kmode_exit();
        EIntr();
    }
    at = places[0];
    *kernels = game_kernel_was[at];
    if (found != 1) {
        static char text[96];
        sprintf(text, "game: call %d's word was looked for in the kernel's memory and found %u times\n", number, found);
        game_note(text);
    }
    return found == 1 ? 0x80000000 + at * 4 : 0;
}

// The part's stay_exec for ExecPS2, so that a program the game starts itself comes through
// the part's way in too, and its stay_load for LoadExecPS2, which takes both away again
// before memory is cleared. Done as a game is started and at no other time: ps2mcp as it
// ordinarily runs leaves the kernel as it found it. Returns what's wrong, or nothing.
static const char *game_hook(void) {
    unsigned int *const part = (unsigned int *)GAME_STAY_AT;
    part[8] = game_give(6, part[6], &part[5]);
    if (!part[8]) {
        return "the kernel's LoadExecPS2 wasn't found in its memory, and it's lost";
    }
    part[7] = game_give(7, part[4], &part[3]);
    if (!part[7]) {
        return "the kernel's ExecPS2 wasn't found in its memory, and it's lost";
    }
    // And the jump to the part at the kernel's vector for the processor's breakpoint, which
    // nothing raises until the host asks for the game to be held (stay.c)
    {
        volatile unsigned int *const vector = (volatile unsigned int *)0x80000100;
        const unsigned int to = part[10];
        DIntr();
        ee_kmode_enter();
        vector[0] = vector[1] = 0;              // As PS2SDK's own begins: nothing, twice
        vector[2] = 0x3c1a0000 | to >> 16;      // lui k0
        vector[3] = 0x375a0000 | (to & 0xffff); // ori k0, k0
        vector[4] = 0x03400008;                 // jr k0
        vector[5] = 0;
        ee_kmode_exit();
        EIntr();
        FlushCache(0);
        FlushCache(2);
    }
    static char text[160];
    sprintf(text,
            "game: the kernel's ExecPS2 was %08x at %08x and its LoadExecPS2 %08x at %08x, and the part's are in their "
            "places\n",
            part[3], part[7], part[5], part[8]);
    game_note(text);
    return NULL;
}

// PS2SDK's netman registers two libraries: its own, and one named netdev, the name of the
// library of Sony's network stack that an Ethernet driver registers with, so that a driver
// written for Sony's can be used with it. A game with Sony's stack has a netdev already,
// netman's second registering fails, and netman leaves (Gran Turismo 4: docs/games.md).
// Nothing of ps2mcp's uses that second library, so in the copy the game's IOP is given its
// name is changed, in the table that gives it. Called with netman the module just added.
static void game_rename_netdev(void) {
    const struct game_table *table = (const struct game_table *)GAME_TABLE_AT;
    const struct game_module *module = &table->module[table->count - 1];
    unsigned char *bytes = (unsigned char *)module->at;
    for (unsigned int at = 0; at + 20 <= module->size; at += 4) {
        if (*(unsigned int *)(bytes + at) == 0x41C00000 && !memcmp(bytes + at + 12, "netdev\0", 8)) {
            memcpy(bytes + at + 12, "netmcp\0", 8);
        }
    }
}

// The seconds the part gives a host to say hello beside the game before it starts the
// console again from its ROM, or 0 for however long it takes. Set before game_go().
static unsigned int game_watchdog;

// After game_check() has found nothing wrong. The addresses are the console's, its netmask
// and its gateway, as text; extra is one more module for the IOP, or nothing.
static void game_go(const char *const addresses[3], int how, const char *extra_name, const unsigned char *extra,
                    unsigned int extra_size) {
    struct game_header header;
    int file = open(game_name, O_RDONLY);
    if (file < 0 || read(file, &header, sizeof header) != sizeof header) {
        printf("game: %s opened once and not again\n", game_name);
        SleepThread();
    }
    unsigned int top = 0, pieces = 0;
    unsigned int *list = (unsigned int *)GAME_LIST_AT;
    for (int i = 0; i < header.parts; ++i) {
        struct game_part part;
        lseek(file, header.parts_at + i * header.part_size, SEEK_SET);
        read(file, &part, sizeof part);
        if (part.type != 1 || part.in_memory == 0) {
            continue;
        }
        const unsigned int own = (unsigned int)_ftext, filed = part.address + part.in_file,
                           end = part.address + part.in_memory;
        lseek(file, part.at, SEEK_SET);
        read(file, (void *)part.address, part.in_file);
        // What's to be cleared: under the caller now, and the rest by the last step
        if (filed < own) {
            memset((void *)filed, 0, (end < own ? end : own) - filed);
        }
        if (end > own && end > filed) {
            const unsigned int from = filed > own ? filed : own;
            list[3 + pieces * 2] = from;
            list[4 + pieces * 2] = end - from;
            ++pieces;
        }
        top = end > top ? end : top;
    }
    close(file);
    // The part's own zeroed memory isn't in its bytes, and what was here before left its own
    memset((void *)GAME_STAY_AT, 0, 0x10000);
    memcpy((void *)GAME_STAY_AT, stay_bin, size_stay_bin);
    *(unsigned int *)GAME_START_AT = header.entry;
    memset((void *)GAME_MAILBOX, 0, GAME_MODULES_AT - GAME_MAILBOX);
    *(unsigned int *)GAME_WATCHDOG_AT = game_watchdog;
    game_next_module = GAME_MODULES_AT;
    if (!(how & GAME_NO_MODULES)) {
        // ps2mcp.irx's arguments as the loader gives them: the three addresses, no buffer
        // for a program to start, and the mailbox
        char *to = (char *)GAME_ARGUMENTS_AT;
        unsigned int length = 0;
        for (int i = 0; i < 3; ++i) {
            strcpy(to + length, addresses[i]);
            length += strlen(addresses[i]) + 1;
        }
        strcpy(to + length, "0");
        length += 2;
        length += sprintf(to + length, "%x", GAME_MAILBOX) + 1;
        game_add("dev9", dev9_irx, size_dev9_irx, 0);
        game_add("netman", netman_irx, size_netman_irx, 0);
        game_rename_netdev();
        game_add("smap", smap_irx, size_smap_irx, 0);
        game_add("mcpnet", mcpnet_irx, size_mcpnet_irx, 0);
        game_add("ioptrap", ioptrap_irx, size_ioptrap_irx, 0);
        game_add("ps2mcp", ps2mcp_game_irx, size_ps2mcp_game_irx, length);
    }
    if (extra) {
        game_add(extra_name, extra, extra_size, 0);
    }
    printf("game: the modules are %u bytes from %08x\n", game_next_module - GAME_MODULES_AT, GAME_MODULES_AT);
    printf("game: %s loaded to %08x, starting at %08x through the part that stays, %u bytes at %08x\n", game_name, top,
           header.entry, size_stay_bin, GAME_STAY_AT);
    memcpy((void *)GAME_GO_AT, go_bin, size_go_bin);
    strcpy((char *)GAME_NAME_AT, game_name);
    ((char **)(GAME_NAME_AT + 0x100))[0] = (char *)GAME_NAME_AT;
    ((char **)(GAME_NAME_AT + 0x100))[1] = 0;
    if (!(how & GAME_PLAIN)) {
        game_note("game: giving the kernel the part's two calls\n");
        const char *problem = game_hook();
        if (problem) { // A call of the kernel's goes nowhere by now: nothing can be started
            game_note("game: ");
            game_note(problem);
            game_note("\n");
            SleepThread();
        }
    }
    list[0] = how & GAME_PLAIN ? header.entry : GAME_STAY_AT;
    list[1] = GAME_NAME_AT + 0x100;
    list[2] = pieces;
    FlushCache(0);
    FlushCache(2);
    ((void (*)(void))GAME_GO_AT)();
    for (;;) {
    }
}
