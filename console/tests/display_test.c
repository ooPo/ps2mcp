// Writes the GS's display registers in every way the loader's watch has to follow: stores of
// each width, alone and in the delay slots of each kind of branch, and loads. Then says what
// it wrote, and exits with how many checks failed: after each write a register that the write
// shouldn't have changed is looked at, and after each branch where it went. With "stay" it
// then sleeps instead.

#include <kernel.h>
#include <stdio.h>

#define PMODE 0x12000000
#define DISPFB1 0x12000070
#define DISPLAY1 0x12000080
#define DISPFB2 0x12000090
#define DISPLAY2 0x120000a0
#define BGCOLOR 0x120000e0

static int failed;

static void check(const char *what, long got, long wanted) {
    if (got != wanted) {
        printf("display_test: %s: got %ld, wanted %ld\n", what, got, wanted);
        failed++;
    }
}

int main(int argc, char *argv[]) {
    long went, kept;
    volatile float one = 1.0f, two = 2.0f;

    setbuf(stdout, NULL);
    *(volatile unsigned long long *)DISPFB1 = 0x1400;                 // 640 wide, at the start
    *(volatile unsigned long long *)DISPLAY1 = 0x000df9ff0182427cull; // 640 by 224
    *(volatile unsigned int *)BGCOLOR = 0x00102030;
    *(volatile unsigned short *)BGCOLOR = 0x4050;
    *(volatile unsigned char *)BGCOLOR = 0x60;

// In delay slots. $8 holds what's stored, $9 where the branch went, $10 a bystander.
#define SLOT(name, branch, wanted)                                                                                     \
    __asm__ volatile(".set push\n .set noreorder\n li $9, 0\n li $10, 77\n" branch "\n sd $8, 0($11)\n"                \
                     "li $9, 1\n b 2f\n nop\n 1: li $9, 2\n 2: move %0, $9\n move %1, $10\n .set pop"                  \
                     : "=&r"(went), "=&r"(kept) : "r"(0x1400ull), "r"(DISPFB2) : "$8", "$9", "$10", "$11", "$31");     \
    check(name, went, wanted), check(name " bystander", kept, 77)
    __asm__ volatile("li $8, 0x1400\n lui $11, 0x1200\n ori $11, $11, 0x90" ::: "$8", "$11");
    SLOT("beq taken", "li $8, 0x1400\n lui $11, 0x1200\n ori $11, 0x90\n beq $0, $0, 1f", 2);
    SLOT("bne not taken", "li $8, 0x1400\n lui $11, 0x1200\n ori $11, 0x90\n bne $0, $0, 1f", 1);
    SLOT("bne taken", "li $8, 0x1400\n lui $11, 0x1200\n ori $11, 0x90\n bne $8, $0, 1f", 2);
    SLOT("blez taken", "li $8, 0x1400\n lui $11, 0x1200\n ori $11, 0x90\n blez $0, 1f", 2);
    SLOT("bgtz taken", "li $8, 0x1400\n lui $11, 0x1200\n ori $11, 0x90\n bgtz $8, 1f", 2);
    SLOT("bltz not taken", "li $8, 0x1400\n lui $11, 0x1200\n ori $11, 0x90\n bltz $8, 1f", 1);
    SLOT("bgez taken", "li $8, 0x1400\n lui $11, 0x1200\n ori $11, 0x90\n bgez $8, 1f", 2);
    SLOT("beql taken", "li $8, 0x1400\n lui $11, 0x1200\n ori $11, 0x90\n beql $0, $0, 1f", 2);
    SLOT("j", "li $8, 0x1400\n lui $11, 0x1200\n ori $11, 0x90\n j 1f", 2);
    SLOT("jal", "li $8, 0x1400\n lui $11, 0x1200\n ori $11, 0x90\n jal 1f", 2);
    SLOT("jr", "li $8, 0x1400\n lui $11, 0x1200\n ori $11, 0x90\n la $12, 1f\n jr $12", 2);
    SLOT("jalr", "li $8, 0x1400\n lui $11, 0x1200\n ori $11, 0x90\n la $12, 1f\n jalr $12", 2);
    SLOT("bgezal taken", "li $8, 0x1400\n lui $11, 0x1200\n ori $11, 0x90\n bgezal $0, 1f", 2);
    (void)one, (void)two;
    SLOT("bc1t taken",
         "li $8, 0x1400\n lui $11, 0x1200\n ori $11, 0x90\n mtc1 $0, $f0\n mtc1 $0, $f1\n c.eq.s $f0, $f1\n bc1t 1f",
         2);
    SLOT("bc1f not taken",
         "li $8, 0x1400\n lui $11, 0x1200\n ori $11, 0x90\n mtc1 $0, $f0\n mtc1 $0, $f1\n c.eq.s $f0, $f1\n bc1f 1f",
         1);

    // Loads: these registers give nothing worth having, but the program must go on, and a
    // load in a jal's delay slot must leave the link right.
    kept = *(volatile unsigned int *)PMODE;
    kept = *(volatile unsigned long long *)DISPFB1;
    __asm__ volatile(".set push\n .set noreorder\n lui $11, 0x1200\n jal 1f\n lw $8, 0($11)\n li $9, 1\n b 2f\n nop\n"
                     "1: li $9, 2\n jr $31\n nop\n 2: move %0, $9\n .set pop" : "=&r"(went) :
                     : "$8", "$9", "$11", "$31");
    check("a load in jal's slot, and back", went, 1);

    *(volatile unsigned long long *)DISPLAY2 = 0x000df9ff0182427cull;
    *(volatile unsigned long long *)PMODE = 0x8066; // the second circuit on
    printf("display_test: wrote DISPFB1 and 2 0x1400, DISPLAY1 and 2 0x000df9ff0182427c, BGCOLOR 0x00104060, PMODE "
           "0x8066\n");
    printf("display_test finished, %d wrong\n", failed);
    if (argc > 1 && argv[1][0] == 's') // "stay": for looking at what it left
        SleepThread();
    return failed;
}
