// dirt_test: leaves marks in the hardware's registers for the next program to find, or not:
// the other half of state_test, for scripts/console-test's case repeat. Both VIFs are given a cycle, a mode,
// a mask, a mark, rows and columns through their FIFOs, VIF1 a base and an offset too;
// timers 0 and 1 a mode and a compare; the DMA controller a stall control, a ring buffer,
// and six channels their addresses and
// counts with none started;
// the FPU's flags are raised. Nothing here is what a program should do: each is a value
// chosen to be seen.

#include <stdio.h>
#include <string.h>

#define REG(address) (*(volatile unsigned int *)(address))

static void fifo(unsigned int address, unsigned int a, unsigned int b, unsigned int c, unsigned int d) {
    static unsigned int words[4] __attribute__((aligned(16)));
    words[0] = a, words[1] = b, words[2] = c, words[3] = d;
    __asm__ volatile("lq $8, 0(%0)\nsq $8, 0(%1)" : : "r"(words), "r"(address) : "$8", "memory");
}

#define CODE(command, number, immediate) ((unsigned int)(command) << 24 | (number) << 16 | (immediate))
enum {
    NOP = 0,
    STCYCL = 1,
    OFFSET = 2,
    BASE = 3,
    ITOP = 4,
    STMOD = 5,
    MARK = 7,
    STMASK = 0x20,
    STROW = 0x30,
    STCOL = 0x31
};

static void vif(unsigned int address, unsigned int salt) {
    fifo(address, CODE(STCYCL, 0, 0x0204), CODE(STMOD, 0, 1), CODE(MARK, 0, 0x1200 + salt), CODE(ITOP, 0, 0x30 + salt));
    fifo(address, CODE(STMASK, 0, 0), 0x55aa00ff + salt, CODE(NOP, 0, 0), CODE(NOP, 0, 0));
    fifo(address, CODE(STROW, 0, 0), 0x11110000 + salt, 0x22220000 + salt, 0x33330000 + salt);
    fifo(address, 0x44440000 + salt, CODE(STCOL, 0, 0), 0x55550000 + salt, 0x66660000 + salt);
    fifo(address, 0x77770000 + salt, 0x88880000 + salt, CODE(NOP, 0, 0), CODE(NOP, 0, 0));
}

// With arguments, only the marks named: vif0, vif1, timers, dma, fpu.
static int wanted(int argc, char **argv, const char *what) {
    int i;
    for (i = 1; i < argc; i++)
        if (!strcmp(argv[i], what))
            return 1;
    return argc < 2;
}

int main(int argc, char **argv) {
    volatile float tiny = 1e-30f, zero = 0.0f, result;
    static const unsigned int channels[6] = {0x10008000, 0x10009000, 0x1000b000, 0x1000b400, 0x1000d000, 0x1000d400};
    int i;

    setbuf(stdout, NULL);
    if (wanted(argc, argv, "vif0"))
        vif(0x10004000, 0);
    if (wanted(argc, argv, "vif1")) {
        vif(0x10005000, 1);
        fifo(0x10005000, CODE(BASE, 0, 0x40), CODE(OFFSET, 0, 0x20), CODE(NOP, 0, 0), CODE(NOP, 0, 0));
    }
    if (wanted(argc, argv, "timers")) {
        REG(0x10000020) = 0x1234; // T0_COMP
        REG(0x10000010) = 0x0043; // T0_MODE: the bus clock over 256, compared, not counting
        REG(0x10000820) = 0x5678; // T1_COMP
        REG(0x10000810) = 0x0042; // T1_MODE
    }
    if (wanted(argc, argv, "dma")) {
        REG(0x1000e030) = 0x00030005; // D_SQWC
        REG(0x1000e040) = 0x0000fff0; // D_RBSR
        REG(0x1000e050) = 0x00100000; // D_RBOR
        for (i = 0; i < 6; i++) {     // channels 0, 1, 3, 4, 8 and 9: where, how much, the next tag
            REG(channels[i] + 0x10) = 0x00123400 + 0x10000 * i;
            REG(channels[i] + 0x20) = 0x21 + i;
            REG(channels[i] + 0x30) = 0x00156700 + 0x10000 * i;
        }
        REG(0x1000d080) = 0x1230; // D8_SADR
        REG(0x1000d480) = 0x2340; // D9_SADR
    }
    if (wanted(argc, argv, "fpu")) {
        result = tiny * tiny; // the FPU's underflow flags
        result = tiny / zero; // and division by zero
        (void)result;
    }
    printf("dirt_test finished\n");
    return 0;
}
