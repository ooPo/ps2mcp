// A program that dies: of a TLB miss reading address 4 (the default, or "tlb"), of an address
// error storing a word at an odd address ("address"), or of a break ("break").

#include <stdio.h>
#include <string.h>

int main(int argc, char *argv[]) {
    const char *how = argc > 1 ? argv[1] : "tlb";
    volatile int *volatile nowhere = (volatile int *)4;
    setbuf(stdout, NULL);
    printf("crash_test: about to die of %s\n", how);
    if (!strcmp(how, "address"))
        // In assembly: the compiler stores to an address it knows is odd in pieces that fit.
        __asm__ volatile("li $8, 0x00100001\n sw $0, 0($8)" ::: "$8");
    else if (!strcmp(how, "break"))
        __asm__ volatile("break");
    else
        printf("crash_test: read %d\n", *nowhere);
    printf("crash_test: still alive, which it shouldn't be\n");
    return 1;
}
