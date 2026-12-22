// watch_test: something for a watch to catch. It stores 1 to `watched` at watch_store, loads
// it at watch_load, stores 2, and exits with what it loaded and what's there: 12. Between
// them it writes to `other`, beside it, which a watch on `watched` alone shouldn't catch.

#include <stdio.h>

volatile int watched = 0;
volatile int other = 0;

extern char watch_store[], watch_load[];

__attribute__((noinline)) void store(int value) {
    __asm__ volatile(".globl watch_store\nwatch_store: sw %0, 0(%1)\n nop\n nop" : : "r"(value),
                                                                                     "r"(&watched) : "memory");
}

__attribute__((noinline)) int load(void) {
    int value;
    __asm__ volatile(".globl watch_load\nwatch_load: lw %0, 0(%1)\n nop\n nop" : "=r"(value) : "r"(&watched));
    return value;
}

int main(void) {
    int loaded;
    setbuf(stdout, NULL);
    printf("watch_test: watched is at 0x%08x, the store at 0x%08x, the load at 0x%08x\n", (unsigned int)&watched,
           (unsigned int)watch_store, (unsigned int)watch_load);
    other = 5;
    store(1);
    other = 6;
    loaded = load();
    other = 7;
    store(2);
    printf("watch_test finished: loaded %d, left %d\n", loaded, watched);
    return loaded * 10 + watched;
}
