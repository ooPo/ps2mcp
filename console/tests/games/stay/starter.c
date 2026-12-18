// Starts a disc's game with the part that stays beside it (docs/games.md), in Project
// Emotion's emulator under Sony's BIOS, for scripts/game-stay. It reads the disc's
// SYSTEM.CNF for the game's program, loads that where it asks to be, puts the part under
// it at 0xD0000 with the modules it will have the IOP load from 0x91000 (ps2mcp's for a
// game: PS2SDK's three for the adapter and ioptrap as the loader has them inside it, our
// network piece in ps2ip's place and ps2mcp.irx's build for a game; and the trial's asker) and a table of them, and starts the
// game by ExecPS2 through the part's way in. It's linked high in memory, at 0x1F00000. A large
// game's program reaches there, with memory it wants cleared: the starter loads what's
// under itself, and leaves the clearing of what isn't, and the start, to a few
// instructions it puts under where programs are loaded (go.S). Never run on a console.

#include <fcntl.h>
#include <kernel.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

extern unsigned char stay_bin[], answer_irx[], go_bin[];
extern unsigned int size_stay_bin, size_answer_irx, size_go_bin;
extern unsigned char dev9_irx[], netman_irx[], smap_irx[], mcpnet_irx[], ioptrap_irx[], ps2mcp_game_irx[];
extern unsigned int size_dev9_irx, size_netman_irx, size_smap_irx, size_mcpnet_irx, size_ioptrap_irx, size_ps2mcp_game_irx;
extern char _ftext[];

// What's under where programs load, from the kernel's end: the mailbox and the answer's
// place (stay.c), the table of the modules, the modules, the part, and the last step
enum {
    STAY_AT = 0x000D0000, GAME_START_AT = STAY_AT + 8, MAILBOX = 0x00088000, SCRATCH = 0x00090080, TABLE_AT = 0x00090100,
    ARGUMENTS_AT = 0x00090400, MODULES_AT = 0x00091000,
    GO_AT = 0x000F8000, LIST_AT = 0x000FC000, NAME_AT = 0x000FD000, // The last step, its list, and the game's name for it
    LOAD = 1,
};

struct Module { // A row of the table, as stay.c reads it
    char name[12];
    unsigned int at, size, arguments_at, arguments_size;
};
struct Table {
    unsigned int count;
    struct Module module[8];
};

static unsigned int next_module = MODULES_AT;

static void add(const char* name, const unsigned char* bytes, unsigned int size, unsigned int arguments_size) {
    struct Table* table = (struct Table*)TABLE_AT;
    struct Module* module = &table->module[table->count++];
    if (next_module + size > STAY_AT) {
        printf("starter: no room under the part for %s\n", name);
        SleepThread();
    }
    memset(module, 0, sizeof *module);
    strcpy(module->name, name);
    module->at = next_module, module->size = size;
    module->arguments_at = ARGUMENTS_AT, module->arguments_size = arguments_size;
    memcpy((void*)next_module, bytes, size);
    next_module = (next_module + size + 63) & ~63u;
}

// ps2mcp.irx's arguments as the loader gives them: the console's address, netmask and
// gateway, no buffer for a program to start, and the mailbox
static unsigned int arguments(void) {
    static const char* const texts[] = {"192.168.0.10", "255.255.255.0", "192.168.0.1", "0"};
    char* to = (char*)ARGUMENTS_AT;
    unsigned int length = 0;
    for (int i = 0; i < 4; ++i) {
        strcpy(to + length, texts[i]);
        length += strlen(texts[i]) + 1;
    }
    length += sprintf(to + length, "%x", MAILBOX) + 1;
    return length;
}

struct Header { // An ELF file's, and a part's of it to load: 32-bit, as public documentation gives them
    unsigned char ident[16];
    unsigned short type, machine;
    unsigned int version, entry, parts_at, sections_at, flags;
    unsigned short size, part_size, parts, section_size, sections, names;
};
struct Part {
    unsigned int type, at, address, physical, in_file, in_memory, flags, align;
};

static char name[128];

int main(void) {
    static char text[512];
    int file = open("cdrom0:\\SYSTEM.CNF;1", O_RDONLY);
    if (file < 0) {
        printf("starter: SYSTEM.CNF didn't open: %d\n", file);
        SleepThread();
    }
    const int length = read(file, text, sizeof text - 1);
    close(file);
    text[length > 0 ? length : 0] = 0;
    const char* boot = strstr(text, "cdrom0:");
    if (!boot) {
        printf("starter: SYSTEM.CNF names no program\n");
        SleepThread();
    }
    int letters = 0;
    while (boot[letters] > ' ' && letters < (int)sizeof name - 1) {
        ++letters;
    }
    memcpy(name, boot, letters);
    name[letters] = 0;

    file = open(name, O_RDONLY);
    struct Header header;
    if (file < 0 || read(file, &header, sizeof header) != sizeof header || memcmp(header.ident, "\177ELF", 4)) {
        printf("starter: %s isn't a program that opens\n", name);
        SleepThread();
    }
    unsigned int top = 0, pieces = 0;
    unsigned int* list = (unsigned int*)LIST_AT;
    for (int i = 0; i < header.parts; ++i) {
        struct Part part;
        lseek(file, header.parts_at + i * header.part_size, SEEK_SET);
        read(file, &part, sizeof part);
        if (part.type != LOAD || part.in_memory == 0) {
            continue;
        }
        const unsigned int own = (unsigned int)_ftext, filed = part.address + part.in_file, end = part.address + part.in_memory;
        if (part.address < 0x00100000 || filed > own) {
            printf("starter: a part at %08x with %x bytes of the file doesn't fit under the starter\n", part.address,
                   part.in_file);
            SleepThread();
        }
        lseek(file, part.at, SEEK_SET);
        read(file, (void*)part.address, part.in_file);
        // What's to be cleared: under the starter now, and the rest by the last step
        memset((void*)filed, 0, (end < own ? end : own) - filed);
        if (end > own) {
            list[3 + pieces * 2] = own;
            list[4 + pieces * 2] = end - own;
            ++pieces;
        }
        top = part.address + part.in_memory > top ? part.address + part.in_memory : top;
    }
    close(file);
    // The part's own zeroed memory isn't in its bytes, and what started this left its own there
    memset((void*)STAY_AT, 0, 0x8000);
    memcpy((void*)STAY_AT, stay_bin, size_stay_bin);
    *(unsigned int*)GAME_START_AT = header.entry;
    memset((void*)MAILBOX, 0, MODULES_AT - MAILBOX);
#ifndef MEASURE // With it, the asker alone: what the game leaves free with nothing of ps2mcp's there
    add("dev9", dev9_irx, size_dev9_irx, 0);
    add("netman", netman_irx, size_netman_irx, 0);
    add("smap", smap_irx, size_smap_irx, 0);
    add("mcpnet", mcpnet_irx, size_mcpnet_irx, 0);
    add("ioptrap", ioptrap_irx, size_ioptrap_irx, 0);
    add("ps2mcp", ps2mcp_game_irx, size_ps2mcp_game_irx, arguments());
#else
    (void)arguments;
#endif
#ifndef HOST // With it, no asker: the mailbox is ps2mcp.irx's alone, for a host that connects
    add("asker", answer_irx, size_answer_irx, 0);
#endif
    printf("starter: the modules are %u bytes from %08x\n", next_module - MODULES_AT, MODULES_AT);
    printf("starter: %s loaded to %08x, starting at %08x through the part that stays, %u bytes at %08x\n", name, top,
           header.entry, size_stay_bin, STAY_AT);
    memcpy((void*)GO_AT, go_bin, size_go_bin);
    strcpy((char*)NAME_AT, name);
    ((char**)(NAME_AT + 0x100))[0] = (char*)NAME_AT;
    ((char**)(NAME_AT + 0x100))[1] = 0;
#ifdef PLAIN
    list[0] = header.entry; // For comparison: the game with no part beside it
#else
    list[0] = STAY_AT;
#endif
    list[1] = NAME_AT + 0x100;
    list[2] = pieces;
    FlushCache(0);
    FlushCache(2);
    ((void (*)(void))GO_AT)();
    return 0;
}
