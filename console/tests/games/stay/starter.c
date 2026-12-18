// Starts a disc's game with the part that stays beside it (docs/games.md), in Project
// Emotion's emulator under Sony's BIOS, for scripts/game-stay. It reads the disc's
// SYSTEM.CNF for the game's program, loads that where it asks to be, puts the part under
// it at 0xD0000 with the module it will have the IOP load at 0xD8000, and starts the game
// by ExecPS2 through the part's way in. It's linked high in memory, at 0x1F00000. A large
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
extern char _ftext[];

// The module for the IOP is left a little above the part, which says where by two words
enum {
    STAY_AT = 0x000D0000, GAME_START_AT = STAY_AT + 8, MODULE_WORDS_AT = STAY_AT + 12, MODULE_AT = 0x000D8000,
    GO_AT = 0x000E0000, LIST_AT = 0x000E8000, NAME_AT = 0x000E9000, // The last step, its list, and the game's name for it
    LOAD = 1,
};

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
    memcpy((void*)STAY_AT, stay_bin, size_stay_bin);
    *(unsigned int*)GAME_START_AT = header.entry;
    memcpy((void*)MODULE_AT, answer_irx, size_answer_irx);
    ((unsigned int*)MODULE_WORDS_AT)[0] = MODULE_AT;
    ((unsigned int*)MODULE_WORDS_AT)[1] = size_answer_irx;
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
