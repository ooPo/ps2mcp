// fpu_test: something for a debugger to read of the registers that aren't the general ones.
// It gives f20 and f21, the accumulator, HI1, LO1 and the shift amount values it knows, stops
// at a break instruction, and then says what's in them: unchanged, if it's only sent on past
// the break, and otherwise whatever the debugger put there. It exits with f20 + f21, 3.75
// times four as it stands: 15.

#include <stdio.h>

int main(void) {
    static const float values[4] = {1.5f, 2.25f, 8.0f, 0.5f};
    unsigned int sum, acc, sa;
    unsigned long long hi1, lo1;

    setbuf(stdout, NULL);
    printf("fpu_test: about to break\n");
    __asm__ volatile(".set push\n .set noreorder\n"
                     "lwc1 $f20, 0(%[v])\n lwc1 $f21, 4(%[v])\n lwc1 $f22, 8(%[v])\n lwc1 $f23, 12(%[v])\n"
                     "mula.s $f22, $f23\n" // the accumulator: 8 * 0.5
                     "li $t0, 0x1234\n mthi1 $t0\n li $t0, 0x5678\n mtlo1 $t0\n"
                     "li $t0, 5\n mtsa $t0\n"
                     ".globl fpu_break\nfpu_break: break\n"
                     "add.s $f22, $f20, $f21\n mfc1 %[sum], $f22\n"
                     "mtc1 $0, $f23\n madd.s $f22, $f23, $f23\n mfc1 %[acc], $f22\n"
                     "mfhi1 %[hi1]\n mflo1 %[lo1]\n mfsa %[sa]\n"
                     ".set pop"
                     : [sum] "=&r"(sum), [acc] "=&r"(acc), [hi1] "=&r"(hi1), [lo1] "=&r"(lo1), [sa] "=&r"(sa)
                     : [v] "r"(values)
                     : "$8", "$f20", "$f21", "$f22", "$f23");
    printf("fpu_test finished: f20 + f21 is 0x%08x, acc 0x%08x, hi1 0x%x, lo1 0x%x, sa %u\n", sum, acc,
           (unsigned int)hi1, (unsigned int)lo1, sa);
    {
        union {
            unsigned int bits;
            float value;
        } u = {sum};
        return (int)(u.value * 4);
    }
}
