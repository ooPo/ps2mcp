// A program that makes the IOP start again without asking it: the trial of what
// docs/supervision.md's stage 3 couldn't do. It waits the seconds it's given (10 if none),
// writes four instructions over the IOP's exception vector with the SIF's DMA (interrupts
// off, a jump to the ROM), and spins. An IOP that's taking interrupts runs them at its
// next one. Run after starve_iop, which leaves nothing on the IOP to ask.

#include <kernel.h>
#include <sifdma.h>
#include <stdio.h>
#include <stdlib.h>

#define GS_CSR (*(volatile unsigned long *)0x12001000)
#define SMFLG (*(volatile unsigned int *)0x1000F230)

static unsigned int jump[4] __attribute__((aligned(64))) = {
    0x40806000, // mtc0 $0, $12: interrupts off
    0x3c08bfc0, // lui $8, 0xbfc0
    0x01000008, // jr $8
    0x00000000, // nop
};

int main(int argc, char *argv[]) {
    int seconds = argc > 1 ? atoi(argv[1]) : 10, fields, id = 0, i;
    volatile unsigned int count = 0;
    SifDmaTransfer_t transfer;

    setbuf(stdout, NULL);
    printf("iopforce_test: the IOP's exception vector is written over in %d s, then spinning for ever\n", seconds);
    for (fields = 0; fields < seconds * 60; fields++) {
        GS_CSR = 8; // the vertical blank's bit put down, and the next waited for
        while (!(GS_CSR & 8)) {
        }
    }
    FlushCache(0);
    SMFLG = 0x70000; // the IOP's flags put down: one seen after is a new IOP's
    transfer.src = jump;
    transfer.dest = (void *)0x80;
    transfer.size = sizeof(jump);
    transfer.attr = 0;
    for (i = 0; i < 1000 && !id; i++) {
        DIntr();
        id = sceSifSetDma(&transfer, 1);
        EIntr();
    }
    for (;;)
        count++;
    return 0;
}
