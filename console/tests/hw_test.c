// hw_test: touches hardware registers for a watch to catch, as a program finding out about
// hardware does. It stores 0x1234 to timer 1's compare register, T1_COMP at 0x10000820, at
// hw_store; loads timer 1's mode, T1_MODE at 0x10000810, at hw_load; and stores 0x5678 to
// T1_COMP again. It exits with T1_COMP's low byte as it reads back: 0x78.

#include <stdio.h>

#define T1_MODE (*(volatile unsigned int *)0x10000810)
#define T1_COMP (*(volatile unsigned int *)0x10000820)

extern char hw_store[], hw_load[];

__attribute__((noinline)) void store(unsigned int value) {
    __asm__ volatile(".globl hw_store\nhw_store: sw %0, 0(%1)\n nop\n nop" : : "r"(value), "r"(&T1_COMP) : "memory");
}

__attribute__((noinline)) unsigned int load(void) {
    unsigned int value;
    __asm__ volatile(".globl hw_load\nhw_load: lw %0, 0(%1)\n nop\n nop" : "=r"(value) : "r"(&T1_MODE));
    return value;
}

int main(void) {
    unsigned int mode;
    setbuf(stdout, NULL);
    printf("hw_test: the store is at 0x%08x, the load at 0x%08x\n", (unsigned int)hw_store, (unsigned int)hw_load);
    store(0x1234);
    mode = load();
    store(0x5678);
    printf("hw_test finished: T1_MODE was 0x%08x, T1_COMP is 0x%08x\n", mode, T1_COMP);
    return T1_COMP & 0xff;
}
