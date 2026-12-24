// A module that restarts the console from the IOP alone, some seconds after it's loaded:
// the trial of docs/failures.md's "Whether the IOP can act alone". Nothing on the EE is
// asked. The SIF's DMA writes the EE's memory whatever is running there, so a few
// instructions are written over each of the kernel's five exception vectors: they put the
// IOP's flags down, wait for the new IOP's, and jump to the ROM, as the loader's own reboot
// does. The EE runs them at the next exception it takes from memory, an interrupt if
// nothing else; then this module starts the IOP again.
//
// Its argument is the seconds to wait first, 10 if there's none: time to start, on the EE,
// whatever it's to be tried against.

#include <dev9.h>
#include <intrman.h>
#include <irx.h>
#include <loadcore.h>
#include <modload.h>
#include <sifman.h>
#include <stdio.h>
#include <sysclib.h>
#include <thbase.h>

IRX_ID("restart_iop", 1, 0);

__asm__(".section .data\n.set push\n.set noreorder\n.set noat\n.align 4\n"
        "payload_start:\n"
        "lui $8, 0x0040\n" // the ROM's vectors, and the error level: nothing interrupts this
        "ori $8, $8, 0x0004\n"
        "mtc0 $8, $12\n"
        ".word 0x0000040f\n" // sync.p
        "lui $8, 0xb000\n"
        "ori $8, $8, 0xf230\n" // the SIF's flags from the IOP, which the EE puts down
        "lui $9, 0x0007\n"
        "sw $9, 0($8)\n"
        "lui $10, 0x0100\n" // and waits for the new IOP's, so far and no further
        "1: lw $9, 0($8)\n"
        "lui $11, 0x0004\n"
        "and $9, $9, $11\n"
        "bnez $9, 2f\n"
        "addiu $10, $10, -1\n"
        "bnez $10, 1b\n"
        "nop\n"
        "2: lui $8, 0xbfc0\n"
        "jr $8\n"
        "nop\n"
        "payload_end:\n"
        ".set pop\n.section .text\n");

extern const unsigned int payload_start[], payload_end[];

// The EE's first 0x280 bytes: its vectors are at 0x000, 0x080, 0x100, 0x180 and 0x200.
static unsigned int low[0x280 / 4] __attribute__((aligned(16)));
static int seconds = 10;

static void restart(void *unused) {
    SifDmaTransfer_t transfer;
    int state, id, i, length = (payload_end - payload_start) * 4;

    (void)unused;
    DelayThread(seconds * 1000000);
    for (i = 0; i < 5; i++)
        memcpy((char *)low + i * 0x80, payload_start, length);
    printf("restart_iop: writing %d bytes over each of the EE's vectors, then starting the IOP again\n", length);
    DelayThread(200000); // for that to leave, and then the bay shut down as before any restart
    Dev9CardStop();
    transfer.src = low;
    transfer.dest = (void *)0;
    transfer.size = sizeof(low);
    transfer.attr = 0;
    do {
        CpuSuspendIntr(&state);
        id = sceSifSetDma(&transfer, 1);
        CpuResumeIntr(state);
        if (!id)
            DelayThread(1000);
    } while (!id);
    for (i = 0; i < 1000 && sceSifDmaStat(id) >= 0; i++)
        DelayThread(500);
    DelayThread(100000); // six vertical blanks: the EE is in the payload, waiting on the IOP
    ReBootStart("rom0:UDNL rom0:EELOADCNF", 0);
}

int _start(int argc, char *argv[]) {
    iop_thread_t thread;
    int id;

    if (argc > 1)
        seconds = strtol(argv[1], NULL, 10);
    memset(&thread, 0, sizeof(thread));
    thread.attr = TH_C;
    thread.thread = restart;
    thread.priority = 20;
    thread.stacksize = 0x1000;
    id = CreateThread(&thread);
    if (id <= 0 || StartThread(id, NULL))
        return MODULE_NO_RESIDENT_END;
    printf("restart_iop: the console is started again in %d s\n", seconds);
    return MODULE_RESIDENT_END;
}
