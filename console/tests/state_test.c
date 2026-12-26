// state_test: prints the hardware's registers as a program finds them when it starts: the
// GIF's, both VIFs', the DMA controller's and its channels', the timers' modes and compares,
// the interrupt mask and the FPU's control register. They're read before anything is printed, so that what's shown is what the
// program was given and not what printing did. Run it twice, with something else between,
// to see what one program leaves for the next.

#include <stdio.h>

static const struct {
    const char *name;
    unsigned int address;
} registers[] = {
    {"GIF_STAT", 0x10003020},  {"GIF_TAG0", 0x10003040}, {"GIF_TAG1", 0x10003050},  {"GIF_TAG2", 0x10003060},
    {"GIF_TAG3", 0x10003070},  {"GIF_CNT", 0x10003080},  {"GIF_P3CNT", 0x10003090}, {"GIF_P3TAG", 0x100030a0},
#define VIF(n, base)                                                                                                   \
    {"VIF" #n "_STAT", base}, {"VIF" #n "_ERR", base + 0x20}, {"VIF" #n "_MARK", base + 0x30},                         \
        {"VIF" #n "_CYCLE", base + 0x40}, {"VIF" #n "_MODE", base + 0x50}, {"VIF" #n "_NUM", base + 0x60},             \
        {"VIF" #n "_MASK", base + 0x70}, {"VIF" #n "_CODE", base + 0x80}, {"VIF" #n "_ITOPS", base + 0x90},            \
        {"VIF" #n "_ITOP", base + 0xd0}, {"VIF" #n "_R0", base + 0x100}, {"VIF" #n "_R1", base + 0x110},               \
        {"VIF" #n "_R2", base + 0x120}, {"VIF" #n "_R3", base + 0x130}, {"VIF" #n "_C0", base + 0x140},                \
        {"VIF" #n "_C1", base + 0x150}, {"VIF" #n "_C2", base + 0x160}, {"VIF" #n "_C3", base + 0x170}
    VIF(0, 0x10003800),        VIF(1, 0x10003c00),       {"VIF1_BASE", 0x10003ca0}, {"VIF1_OFST", 0x10003cb0},
    {"VIF1_TOPS", 0x10003cc0}, {"VIF1_TOP", 0x10003ce0}, {"D_CTRL", 0x1000e000},    {"D_STAT", 0x1000e010},
    {"D_PCR", 0x1000e020},     {"D_SQWC", 0x1000e030},   {"D_RBSR", 0x1000e040},    {"D_RBOR", 0x1000e050},
    {"D_STADR", 0x1000e060},   {"D0_CHCR", 0x10008000},  {"D1_CHCR", 0x10009000},   {"D2_CHCR", 0x1000a000},
    {"D2_MADR", 0x1000a010},   {"D2_QWC", 0x1000a020},   {"D2_TADR", 0x1000a030},   {"IPU_CTRL", 0x10002010},
    {"I_MASK", 0x1000f010},    {"T0_MODE", 0x10000010},  {"T1_MODE", 0x10000810},   {"T2_MODE", 0x10001010},
    {"T3_MODE", 0x10001810},   {"GS_CSR", 0x12001000},   {"T0_COMP", 0x10000020},   {"T1_COMP", 0x10000820},
#define CHANNEL(n, base) {"D" #n "_MADR", base + 0x10}, {"D" #n "_QWC", base + 0x20}, {"D" #n "_TADR", base + 0x30}
    CHANNEL(0, 0x10008000),    CHANNEL(1, 0x10009000),   CHANNEL(3, 0x1000b000),    CHANNEL(4, 0x1000b400),
    CHANNEL(8, 0x1000d000),    CHANNEL(9, 0x1000d400),   {"D8_CHCR", 0x1000d000},   {"D9_CHCR", 0x1000d400},
    {"D8_SADR", 0x1000d080},   {"D9_SADR", 0x1000d480},
};
#define COUNT (sizeof(registers) / sizeof(registers[0]))

int main(void) {
    static unsigned int values[COUNT];
    unsigned int i;
    unsigned int fcr31;
    for (i = 0; i < COUNT; i++)
        values[i] = *(volatile unsigned int *)registers[i].address;
    __asm__ volatile("cfc1 %0, $31" : "=r"(fcr31));
    setbuf(stdout, NULL);
    for (i = 0; i < COUNT; i++)
        printf("state %-10s 0x%08x\n", registers[i].name, values[i]);
    printf("state %-10s 0x%08x\n", "FCR31", fcr31);
    printf("state_test finished\n");
    return 0;
}
