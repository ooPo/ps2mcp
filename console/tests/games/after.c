// For scripts/game-iop-load: after a game's own restart of the IOP, with the image of
// modules from its disc, does that IOP take ps2mcp's modules from the EE's memory, the way
// ps2mcp's loader loads them? Watched in the emulator under Sony's BIOS (docs/game-iop.md). The image's name and the modules are read from the emulator's host: before the
// restart; after it only the disc's image and the EE's memory are used.
//
// A module from memory is the loading service's call 6. Sony's ROM refuses it until
// PS2SDK's patch is made to its module in memory, as the loader makes it; what a game's
// own image does, with and without the patch, is what's asked here.

#include <fcntl.h>
#include <iopcontrol.h>
#include <iopheap.h>
#include <kernel.h>
#include <loadfile.h>
#include <sbv_patches.h>
#include <sifrpc.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static const char *const names[] = {"free", "ps2dev9", "netman", "smap", "ps2ip-nm", "ioptrap", "ps2mcp"};
enum { COUNT = sizeof names / sizeof names[0], FREE = 0 };
static unsigned char files[COUNT][262144] __attribute__((aligned(64)));
static int sizes[COUNT];
static char image[256];

// Straight to the EE's own console port: nothing of the IOP's is needed for it.
static void say(const char *text) {
    for (; *text; ++text) {
        *(volatile unsigned char *)0x1000F180 = (unsigned char)*text;
    }
}

// The module that says how much is free, with a word for when.
static void free_now(const char *when) {
    int result;
    SifExecModuleBuffer(files[FREE], sizes[FREE], strlen(when) + 1, when, &result);
}

int main(void) {
    SifInitRpc(0);
    int fd = open("host:image.txt", O_RDONLY);
    const int length = fd >= 0 ? read(fd, image, sizeof image - 1) : 0;
    close(fd);
    while (length > 0 && (image[strlen(image) - 1] == '\n' || image[strlen(image) - 1] == '\r')) {
        image[strlen(image) - 1] = 0;
    }
    for (int i = 0; i < COUNT; ++i) {
        char path[64];
        sprintf(path, "host:%s.irx", names[i]);
        fd = open(path, O_RDONLY);
        sizes[i] = fd >= 0 ? read(fd, files[i], sizeof files[i]) : -1;
        close(fd);
    }
    printf("after: the image asked for is '%s'\n", image);
    if (image[0]) { // With no image named, the IOP is left as it is: the ROM's own modules
        while (!SifIopReset(image, 0)) {
        }
        say("after: asked\n");
        while (!SifIopSync()) {
        }
        say("after: the IOP says it has started\n");
    }
    SifInitRpc(0);
    say("after: calls are set up\n");
    SifLoadFileInit();
    say("after: the loading service is bound\n");
    SifInitIopHeap();
    say("after: the memory service is bound\n");
    // From here printf isn't used: PS2SDK's own, which goes by the IOP's file service, was
    // seen to wait for ever after a game's image.
    static char line[200];

    int result = 0x1234;
    int id = SifExecModuleBuffer(files[0], sizes[0], 0, NULL, &result);
    sprintf(line, "after: a small module from memory, nothing patched: returns %d, its start's answer %d\n", id,
            result);
    say(line);
    sprintf(line, "after: the patch returns %d\n", sbv_patch_enable_lmb());
    say(line);
    result = 0x1234;
    id = SifExecModuleBuffer(files[0], sizes[0], 0, NULL, &result);
    sprintf(line, "after: a small module from memory, patched: returns %d, its start's answer %d\n", id, result);
    say(line);
    free_now("before any of the six");
    for (int i = 1; i < COUNT; ++i) {
        result = 0x1234;
        id = SifExecModuleBuffer(files[i], sizes[i], 0, NULL, &result);
        sprintf(line, "after: %s, %d bytes: returns %d, its start's answer %d\n", names[i], sizes[i], id, result);
        say(line);
        free_now(names[i]);
    }
    for (volatile int i = 0; i < 400000000; ++i) { // Some seconds, for what their threads ask for
    }
    free_now("some seconds later");
    sprintf(line, "after: all finished\n");
    say(line);
    SleepThread();
    return 0;
}
