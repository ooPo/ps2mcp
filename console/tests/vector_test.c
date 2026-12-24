// A program that takes the kernel's exception vectors and never ends: what ps2mcp's part on
// the EE doesn't survive (docs/failures.md, class G). Its own few instructions go at the
// common vector and the interrupt vector; they put down whatever interrupt is asking and
// return. The kernel's handlers don't run again, so nor does ps2mcp's resident, which is one
// of them: `stop`, `reset` and `reboot` are taken by the IOP and nothing comes of them.
//
// Interrupts are left on, so the EE still goes to the interrupt vector sixty times a second.
// "busy" has it run through 64 KB of code between them, four times the instruction cache,
// where the default is a loop of a few instructions that never leaves the cache.

#include <kernel.h>
#include <stdio.h>
#include <string.h>

__asm__(".section .text\n.set push\n.set noreorder\n.set noat\n"
        ".globl vector_start\n.globl vector_end\n"
        "vector_start:\n"
        "lui $26, 0xb000\n"
        "ori $26, $26, 0xf000\n" // I_STAT: what's asking is put down by writing it back
        "lw $27, 0($26)\n"
        "sw $27, 0($26)\n"
        "lui $26, 0xb000\n"
        "ori $26, $26, 0xe010\n" // D_STAT: the same for its low ten bits, the channels'
        "lw $27, 0($26)\n"
        "andi $27, $27, 0x03ff\n"
        "sw $27, 0($26)\n"
        "eret\n"
        "nop\n"
        "vector_end:\n"
        // 16,384 instructions and a return: 64 KB, each line of it a miss by the next time round.
        ".globl long_way\nlong_way:\n.rept 16384\naddiu $2, $2, 1\n.endr\njr $31\nnop\n"
        ".set pop\n");

extern const unsigned int vector_start[], vector_end[];
extern unsigned int long_way(unsigned int);

int main(int argc, char *argv[]) {
    int busy = argc > 1 && !strcmp(argv[1], "busy");
    volatile unsigned int count = 0;
    unsigned int length = (vector_end - vector_start) * 4, at, status;

    setbuf(stdout, NULL);
    printf("vector_test: taking the common and interrupt vectors, then %s for ever\n",
           busy ? "running through 64 KB of code" : "spinning in a few instructions");
    DIntr();
    ee_kmode_enter();
    // Written past the data cache, and the instruction cache's lines for them put out, both ways.
    memcpy((void *)0xA0000180, vector_start, length);
    memcpy((void *)0xA0000200, vector_start, length);
    for (at = 0x80000180; at < 0x80000280; at += 64) {
        __asm__ volatile("sync.l\ncache 0x07, 0(%0)\nsync.p\ncache 0x07, 1(%0)\nsync.p" : : "r"(at));
    }
    __asm__ volatile("mfc0 %0, $12" : "=r"(status));
    status = (status & ~0x00400006) | 0x00010001; // interrupts on, in the kernel's mode
    __asm__ volatile("mtc0 %0, $12\nsync.p" : : "r"(status));
    for (;;) {
        if (busy)
            count = long_way(count);
        else
            count++;
    }
    return 0;
}
