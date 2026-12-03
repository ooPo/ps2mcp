// vu_test: something for a debugger to read of VU0's registers. It gives vf10 and vf11 four
// numbers each and vi5 a value, stops at a break instruction, and then adds the two and says
// what it finds: (11, 22, 33, 44) and 0x123 if it's only sent on past the break, and
// otherwise whatever the debugger put there. It exits with the sum's x: 11.

#include <stdio.h>

int main(void) {
    static const float values[8] __attribute__((aligned(16))) = {1, 2, 3, 4, 10, 20, 30, 40};
    static float sum[4] __attribute__((aligned(16)));
    unsigned int vi5;

    setbuf(stdout, NULL);
    printf("vu_test: about to break\n");
    __asm__ volatile(".set push\n .set noreorder\n"
                     "lqc2 $vf10, 0(%[v])\n lqc2 $vf11, 16(%[v])\n"
                     "li $t0, 0x123\n ctc2 $t0, $vi5\n"
                     ".globl vu_break\nvu_break: break\n"
                     "vadd.xyzw $vf12, $vf10, $vf11\n sqc2 $vf12, 0(%[sum])\n"
                     "cfc2 %[vi5], $vi5\n"
                     ".set pop"
                     : [vi5] "=&r"(vi5)
                     : [v] "r"(values), [sum] "r"(sum)
                     : "$8", "memory");
    printf("vu_test finished: the sum is %d %d %d %d, vi5 0x%x\n", (int)sum[0], (int)sum[1], (int)sum[2], (int)sum[3], vi5);
    return (int)sum[0];
}
