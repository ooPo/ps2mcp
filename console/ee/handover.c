// handover.elf: what the loader leaves the console to another program with. It's inside
// ps2mcp.elf, which puts it low in memory, at 0x000a0000 under where programs go, and starts
// it with ExecPS2 when HAND_OVER is asked for: that ends the loader's threads and interrupt
// handlers, and from then on nothing of the loader runs, so the program can be loaded
// anywhere, the loader's own memory included.
//
// It loads the program itself and starts it, as a launcher does. The kernel's LoadExecPS2
// can't be used for it: on an early BIOS the kernel's loader resets the IOP first, with
// modules that leave out the memory card's, and then has nothing to read the file with.
//
// Its arguments are the program's: the first its path. If the program can't be loaded it
// starts the loader again, which says where and how at HANDOVER_BACK: a file that won't open
// or isn't a program has had nothing of it put in memory, so the loader is as it was. Should
// the loader not be, the console needs its reset button.

#include <kernel.h>
#include <loadfile.h>
#include <sifrpc.h>
#include <string.h>

#include "handover.h"

int main(int argc, char *argv[]) {
    static t_ExecData elf;

    SifInitRpc(0);
    SifLoadFileInit();
    memset(&elf, 0, sizeof(elf));
    if (argc < 1 || SifLoadElf(argv[0], &elf) != 0 || elf.epc == 0) {
        const struct handover_back *back = (const struct handover_back *)HANDOVER_BACK;
        SifLoadFileExit();
        SifExitRpc();
        if (back->magic == HANDOVER_MAGIC)
            ExecPS2(back->entry, back->gp, 1, back->arguments);
        SleepThread();
    }
    SifLoadFileExit();
    SifExitRpc();
    FlushCache(0);
    FlushCache(2);
    ExecPS2((void *)elf.epc, (void *)elf.gp, argc, argv);
    return 0;
}
