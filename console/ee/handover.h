// What the loader leaves for handover.elf, to start the loader again with if the program it
// was to load can't be: at an address under handover.elf's stack.

#define HANDOVER_BACK 0x000ef000
#define HANDOVER_MAGIC 0x6b636162 // "back"

struct handover_back {
    unsigned int magic;
    void *entry;
    void *gp;
    char **arguments;
};
