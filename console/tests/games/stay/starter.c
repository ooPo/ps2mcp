// Starts a disc's game with the part that stays beside it (docs/games.md), in Project
// Emotion's emulator under Sony's BIOS, for scripts/game-stay. It reads the disc's
// SYSTEM.CNF for the game's program, loads that where it asks to be, puts the part under
// it at 0xD0000 with the module it will have the IOP load at 0xD8000, and starts the game
// by ExecPS2 through the part's way in. It's linked
// high in memory, out of the game's way. Never run on a console.

#include <fcntl.h>
#include <kernel.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

extern unsigned char stay_bin[], answer_irx[];
extern unsigned int size_stay_bin, size_answer_irx;
extern char _ftext[];

// The module for the IOP is left a little above the part, which says where by two words
enum { STAY_AT = 0x000D0000, GAME_START_AT = STAY_AT + 8, MODULE_WORDS_AT = STAY_AT + 12, MODULE_AT = 0x000D8000, LOAD = 1 };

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
static char* arguments[2] = {name, 0};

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
    unsigned int top = 0;
    for (int i = 0; i < header.parts; ++i) {
        struct Part part;
        lseek(file, header.parts_at + i * header.part_size, SEEK_SET);
        read(file, &part, sizeof part);
        if (part.type != LOAD || part.in_memory == 0) {
            continue;
        }
        if (part.address < 0x00100000 || part.address + part.in_memory > (unsigned int)_ftext) {
            printf("starter: a part at %08x of %x bytes doesn't fit under the starter\n", part.address, part.in_memory);
            SleepThread();
        }
        lseek(file, part.at, SEEK_SET);
        read(file, (void*)part.address, part.in_file);
        memset((char*)part.address + part.in_file, 0, part.in_memory - part.in_file);
        top = part.address + part.in_memory > top ? part.address + part.in_memory : top;
    }
    close(file);
    memcpy((void*)STAY_AT, stay_bin, size_stay_bin);
    *(unsigned int*)GAME_START_AT = header.entry;
    memcpy((void*)MODULE_AT, answer_irx, size_answer_irx);
    ((unsigned int*)MODULE_WORDS_AT)[0] = MODULE_AT;
    ((unsigned int*)MODULE_WORDS_AT)[1] = size_answer_irx;
    printf("starter: %s loaded to %08x, starting at %08x through the part that stays, %u bytes at %08x\n", name, top,
           header.entry, size_stay_bin, STAY_AT);
    FlushCache(0);
    FlushCache(2);
#ifdef PLAIN
    ExecPS2((void*)header.entry, 0, 1, arguments); // For comparison: the game with no part beside it
#else
    ExecPS2((void*)STAY_AT, 0, 1, arguments);
#endif
    return 0;
}
