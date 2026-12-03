// update.elf: puts a new ps2mcp.elf in the place of the one that's running, with no hands on
// the console. Run it as any program, with the console's address, netmask and gateway as its
// arguments and the new ps2mcp.elf beside it under the server's root.
//
// The loader that's running can't load its successor: it would be loading over itself. So
// this does, from down here where programs go. It first starts itself again with ExecPS2,
// which takes away the old loader's interrupt handler and thread, the only things of it
// still to be run. Then it loads host:ps2mcp.elf, which the old module on the IOP still
// serves, and starts it with the addresses, as scripts/start-from-ps2link does. The new
// loader starts the IOP afresh: the link drops, and comes back as the new version.

#include <kernel.h>
#include <loadfile.h>
#include <sifrpc.h>
#include <stdio.h>
#include <string.h>

extern void __start(void);

int main(int argc, char *argv[]) {
    static char path[] = "host:ps2mcp.elf";
    static char *arguments[4];
    t_ExecData elf;
    int i;

    setbuf(stdout, NULL);
    if (argc < 5 || strcmp(argv[4], "again")) {
        if (argc < 4) {
            printf("update: give the console's address, netmask and gateway\n");
            return 1;
        }
        arguments[0] = argv[0];
        for (i = 1; i < 4; i++)
            arguments[i] = argv[i];
        {
            char *again[5] = {argv[0], argv[1], argv[2], argv[3], "again"};
            _ExecPS2(__start, &_gp, 5, again);
        }
    }
    SifInitRpc(0);
    SifLoadFileInit();
    memset(&elf, 0, sizeof(elf));
    if (SifLoadElf(path, &elf) != 0 || elf.epc == 0) {
        printf("update: host:ps2mcp.elf couldn't be loaded. The console needs its reset button.\n");
        SleepThread();
    }
    printf("update: starting the new ps2mcp\n");
    arguments[0] = path;
    for (i = 1; i < 4; i++)
        arguments[i] = argv[i];
    FlushCache(0);
    FlushCache(2);
    ExecPS2((void *)elf.epc, (void *)elf.gp, 4, arguments);
    return 1;
}
