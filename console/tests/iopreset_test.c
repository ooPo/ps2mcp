// A program that starts the IOP again, as a game does, and then never ends: ps2mcp's module
// goes with the IOP's others, and nothing answers a host (docs/failures.md, class F).

#include <iopcontrol.h>
#include <kernel.h>
#include <sifrpc.h>
#include <stdio.h>

int main(void) {
    volatile unsigned int count = 0;

    setbuf(stdout, NULL);
    printf("iopreset_test: starting the IOP again, then spinning for ever\n");
    SifInitRpc(0);
    while (!SifIopReset("", 0)) {
    }
    while (!SifIopSync()) {
    }
    for (;;)
        count++;
    return 0;
}
