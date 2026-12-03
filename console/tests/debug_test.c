// debug_test: something for a debugger to hold. It adds the numbers below five, comes to a
// break of its own, adds a hundred, and exits with the total: 110 if it was sent on past the
// break with everything as it was.

#include <stdio.h>

volatile int total = 0;

__attribute__((noinline)) void add(int number) {
    total += number;
}

int main(void) {
    int i;
    setbuf(stdout, NULL);
    printf("debug_test: started\n");
    for (i = 0; i < 5; i++)
        add(i);
    printf("debug_test: at the break, total %d\n", total);
    __asm__ volatile("break");
    add(100);
    printf("debug_test finished, total %d\n", total);
    return total;
}
