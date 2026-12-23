// card_copy: looks at a memory card and copies one file, for putting a new ps2mcp.elf on the
// card a console starts it from. It's given what to do:
//
//   card_copy list <folder>        the folder's entries, with their sizes
//   card_copy sum <file>           a file's length and a sum of its bytes
//   card_copy copy <from> <to>     the file read whole, written, closed, read back and compared
//   card_copy mkdir <folder>       a folder made, for a rehearsal's empty card
//   card_copy remove <file> <sum>  the file removed, if its sum is the one given
//
// A copy never writes over a file it hasn't first read whole into memory, and says at each
// step what it's about to do. A file is removed only when the sum given with it, as sum
// printed it, is that of the bytes it holds. It exits with 0 if what was asked was done and found right.

#include <dirent.h>
#include <fcntl.h>
#include <loadfile.h>
#include <sifrpc.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define MOST (2 * 1024 * 1024)
static unsigned char bytes[MOST] __attribute__((aligned(64)));
static unsigned char back[MOST] __attribute__((aligned(64)));

static unsigned int sum_of(const unsigned char *at, int length) {
    unsigned int sum = 0x811c9dc5; // FNV-1a
    for (int i = 0; i < length; i++)
        sum = (sum ^ at[i]) * 16777619u;
    return sum;
}

// A file read whole. Its length, or less than 0.
static int read_whole(const char *name, unsigned char *into) {
    int fd = open(name, O_RDONLY), total = 0, got;
    if (fd < 0)
        return fd;
    while (total < MOST && (got = read(fd, into + total, MOST - total > 16384 ? 16384 : MOST - total)) > 0)
        total += got;
    close(fd);
    return total == MOST ? -1000 : total;
}

static int list(const char *folder) {
    DIR *dir = opendir(folder);
    struct dirent *entry;
    int count = 0;
    printf("card_copy: %s opened as a folder: %s\n", folder, dir ? "yes" : "NO");
    if (!dir)
        return 1;
    while ((entry = readdir(dir)) && count < 200) {
        static char path[400];
        struct stat about;
        snprintf(path, sizeof(path), "%s%s%s", folder, folder[strlen(folder) - 1] == '/' ? "" : "/", entry->d_name);
        if (stat(path, &about) == 0)
            printf("card_copy:   %-32s %8u bytes%s\n", entry->d_name, (unsigned int)about.st_size,
                   S_ISDIR(about.st_mode) ? ", a folder" : "");
        else
            printf("card_copy:   %-32s\n", entry->d_name);
        count++;
    }
    closedir(dir);
    printf("card_copy: %d entries\n", count);
    return 0;
}

// Whether a file's folder has its name among its entries
static int listed(const char *file) {
    static char folder[400];
    const char *name = strrchr(file, '/');
    DIR *dir;
    struct dirent *entry;
    int found = 0;
    if (!name || (size_t)(name - file) >= sizeof(folder))
        return 1;
    memcpy(folder, file, name - file);
    folder[name - file] = 0;
    if (!(dir = opendir(folder)))
        return 1;
    while ((entry = readdir(dir)))
        found |= !strcmp(entry->d_name, name + 1);
    closedir(dir);
    return found;
}

int main(int argc, char *argv[]) {
    setbuf(stdout, NULL);
    if (argc < 3) {
        printf("card_copy: list <folder>, sum <file>, copy <from> <to>, or remove <file> <sum>\n");
        return 100;
    }
    // The card's modules, if a card isn't reached yet
    if (!strncmp(argv[2], "mc", 2) || (argc > 3 && !strncmp(argv[3], "mc", 2))) {
        DIR *dir = opendir("mc0:/");
        if (dir) {
            closedir(dir);
        } else {
            printf("card_copy: the card isn't reached: loading the ROM's modules for it\n");
            printf("card_copy: SIO2MAN %d, MCMAN %d\n", SifLoadModule("rom0:SIO2MAN", 0, NULL),
                   SifLoadModule("rom0:MCMAN", 0, NULL));
        }
    }
    if (!strcmp(argv[1], "list"))
        return list(argv[2]);
    if (!strcmp(argv[1], "mkdir")) { // For a rehearsal's card, which has no folder yet
        int made = mkdir(argv[2], 0777);
        printf("card_copy: folder %s made: %d\n", argv[2], made);
        return made < 0;
    }
    int length = read_whole(argv[2], bytes);
    printf("card_copy: %s read: %d bytes, sum %08x\n", argv[2], length, length > 0 ? sum_of(bytes, length) : 0);
    if (length <= 0)
        return 2;
    if (!strcmp(argv[1], "sum"))
        return 0;
    if (!strcmp(argv[1], "remove")) {
        char is[16];
        snprintf(is, sizeof(is), "%08x", sum_of(bytes, length));
        if (argc < 4 || strcmp(argv[3], is)) {
            printf("card_copy: NOT removed: the sum given isn't the file's\n");
            return 6;
        }
        // The ROM's file module goes on from removing a file to making a folder of its
        // name: one is there after, empty, and is taken away again. PS2SDK has a patch
        // for the module, which this does without
        int gone = unlink(argv[2]);
        printf("card_copy: %s removed: %d\n", argv[2], gone);
        struct stat left;
        if (gone >= 0 && stat(argv[2], &left) == 0 && S_ISDIR(left.st_mode))
            printf("card_copy: a folder of its name was left, and removed: %d\n", gone = rmdir(argv[2]));
        // The card's module still answers for a name that's gone, so it's the folder's
        // own list that says whether it is
        if (gone >= 0 && listed(argv[2])) {
            printf("card_copy: FAILED: something of that name is still there\n");
            return 8;
        }
        return gone < 0 ? 7 : 0;
    }
    if (strcmp(argv[1], "copy") || argc < 4)
        return 100;
    printf("card_copy: writing %d bytes to %s\n", length, argv[3]);
    int fd = open(argv[3], O_WRONLY | O_CREAT | O_TRUNC, 0666);
    printf("card_copy: opened to write: %d\n", fd);
    if (fd < 0)
        return 3;
    int total = 0, put = 1;
    while (total < length && put > 0) {
        put = write(fd, bytes + total, length - total > 16384 ? 16384 : length - total);
        if (put > 0)
            total += put;
        if (total % (16384 * 8) == 0 || put <= 0)
            printf("card_copy: %d written, the last write answering %d\n", total, put);
    }
    printf("card_copy: closing: %d\n", close(fd));
    if (total != length) {
        printf("card_copy: FAILED: %d of %d written\n", total, length);
        return 4;
    }
    int again = read_whole(argv[3], back);
    int same = again == length && !memcmp(bytes, back, length);
    printf("card_copy: %s read back: %d bytes, sum %08x: %s\n", argv[3], again, again > 0 ? sum_of(back, again) : 0,
           same ? "the same" : "DIFFERENT");
    return same ? 0 : 5;
}
