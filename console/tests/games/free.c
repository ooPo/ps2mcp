// Says how much of the IOP's memory is free, in all and in the largest piece, with the word
// it was started with, and leaves. For scripts/game-iop-load: loaded before and after each
// of ps2mcp's modules, the differences are what each one takes, its own size and what it
// asks for as it starts (docs/game-iop.md).

#include <irx.h>
#include <loadcore.h>
#include <stdio.h>
#include <sysmem.h>

IRX_ID("Tabula_free_memory", 1, 1);

int _start(int argc, char **argv) {
    printf("\nafter: free %7u in all, %7u the largest piece: %s\n", (unsigned)QueryTotalFreeMemSize(),
           (unsigned)QueryMaxFreeMemSize(), argc > 1 ? argv[1] : "");
    return 1;
}
