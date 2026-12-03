// Prints the EE's TLB as the kernel has left it for a program: for finding out how the
// hardware's addresses are mapped.

#include <kernel.h>
#include <stdio.h>

static unsigned int entries[48][4];
static unsigned int wired;

int main(void) {
    int i;

    setbuf(stdout, NULL);
    DIntr();
    ee_kmode_enter();
    for (i = 0; i < 48; i++) {
        unsigned int mask, hi, lo0, lo1;
        __asm__ volatile("mfc0 $9, $10\n mtc0 %4, $0\n sync.p\n tlbr\n sync.p\n"
                         "mfc0 %0, $5\n mfc0 %1, $10\n mfc0 %2, $2\n mfc0 %3, $3\n mtc0 $9, $10\n sync.p"
                         : "=&r"(mask), "=&r"(hi), "=&r"(lo0), "=&r"(lo1) : "r"(i) : "$9");
        entries[i][0] = mask, entries[i][1] = hi, entries[i][2] = lo0, entries[i][3] = lo1;
    }
    __asm__ volatile("mfc0 %0, $6" : "=r"(wired));
    ee_kmode_exit();
    EIntr();
    printf("tlb_dump: wired %u\n", wired);
    for (i = 0; i < 48; i++)
        printf("tlb_dump: %2d mask %08x hi %08x lo0 %08x lo1 %08x\n", i, entries[i][0], entries[i][1],
               entries[i][2], entries[i][3]);
    printf("tlb_dump finished\n");
    return 0;
}
