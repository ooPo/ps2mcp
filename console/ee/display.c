// What a program shows: the GS's display registers, watched as it writes them.
//
// A piece of the loader: loader.c includes it where it stood, and it's built as part of that
// one file. What it shares with the other pieces is declared there.

#define GS_PAGE 0x12000000
#define KERNEL_SEGMENT 0xa0000000 // where the kernel reaches the same registers, unmapped

// What's been written to each register of the first page's first sixteen (PMODE is 0,
// DISPFB1 7, DISPLAY1 8, DISPFB2 9, DISPLAY2 10), and which have been written at all.
struct display {
    unsigned int written, count;
    unsigned long long registers[16];
};
static struct display display KEPT = {0};
static int trap_index KEPT = -1; // the TLB's entry that was replaced, or -1 if none is
static unsigned int trap_original[4] KEPT = {0};
unsigned int trap_gave_up KEPT = 0; // the instruction it didn't know, if it met one

// Reads or writes an entry of the TLB. In kernel mode, with interrupts off.
static void tlb_read(int index, unsigned int entry[4]) {
    unsigned int mask, hi, lo0, lo1;
    __asm__ volatile("mfc0 $9, $10\n mtc0 %4, $0\n sync.p\n tlbr\n sync.p\n"
                     "mfc0 %0, $5\n mfc0 %1, $10\n mfc0 %2, $2\n mfc0 %3, $3\n mtc0 $9, $10\n sync.p"
                     : "=&r"(mask), "=&r"(hi), "=&r"(lo0), "=&r"(lo1) : "r"(index) : "$9");
    entry[0] = mask, entry[1] = hi, entry[2] = lo0, entry[3] = lo1;
}

static void tlb_write(int index, const unsigned int entry[4]) {
    __asm__ volatile("mfc0 $9, $10\n mfc0 $10, $5\n mtc0 %0, $0\n mtc0 %1, $5\n mtc0 %2, $10\n"
                     "mtc0 %3, $2\n mtc0 %4, $3\n sync.p\n tlbwi\n sync.p\n mtc0 $9, $10\n mtc0 $10, $5\n sync.p" :
                     : "r"(index), "r"(entry[0]), "r"(entry[1]), "r"(entry[2]), "r"(entry[3]) : "$9", "$10");
}

// Starts watching, if the kernel's entry is as it's expected to be. From a thread.
static void display_trap_install(void) {
    unsigned int entry[4], watched[4];
    int i, found = -1;

    DIntr();
    ee_kmode_enter();
    for (i = 0; i < 48 && found < 0; i++) {
        tlb_read(i, entry);
        if ((entry[1] & 0xffffe000) == GS_PAGE)
            found = i;
    }
    if (found >= 0 && entry[0] == 0x0001e000 && (entry[2] & 0xffffffc2) == (GS_PAGE >> 12 << 6 | 2)) {
        // The kernel's: 64 KiB from 0x12000000, valid. Its flags are kept.
        watched[0] = 0;
        watched[1] = GS_PAGE;
        watched[2] = entry[2] & ~2u;                                      // 0x12000000, invalid
        watched[3] = ((GS_PAGE + 0x1000) >> 12 << 6) | (entry[2] & 0x3f); // 0x12001000
        trap_original[0] = entry[0], trap_original[1] = entry[1];
        trap_original[2] = entry[2], trap_original[3] = entry[3];
        tlb_write(found, watched);
        trap_index = found;
    } else if (!(found >= 0 && entry[0] == 0 && !(entry[2] & 2) && trap_index == found)) {
        trap_index = -1; // not as expected, and not this already: left alone
    }
    ee_kmode_exit();
    EIntr();
}

// Stops watching. In the kernel.
static void display_trap_remove(void) {
    if (trap_index >= 0)
        tlb_write(trap_index, trap_original);
    trap_index = -1;
}

static long long register_of(int number) {
    return (long long)(crash_frame.registers[number][0] | (unsigned long long)crash_frame.registers[number][1] << 32);
}

static void set_register(int number, long long value) {
    if (number) {
        crash_frame.registers[number][0] = (unsigned int)value;
        crash_frame.registers[number][1] = (unsigned int)((unsigned long long)value >> 32);
    }
}

// Where the branch at `at` goes, its link made, or 0 if it isn't a branch this knows.
static unsigned int branch_target(unsigned int at) {
    unsigned int instruction = *(unsigned int *)at;
    unsigned int op = instruction >> 26, rs = instruction >> 21 & 31, rt = instruction >> 16 & 31;
    unsigned int taken = at + 4 + ((int)(short)instruction << 2), fcr31;
    long long a = register_of(rs), b = register_of(rt);
    int condition;

    switch (op) {
    case 0:
        if ((instruction & 0x3f) == 8) // jr
            return (unsigned int)a;
        if ((instruction & 0x3f) == 9) { // jalr
            set_register(instruction >> 11 & 31, (int)(at + 8));
            return (unsigned int)a;
        }
        return 0;
    case 1:
        if ((rt & 0x0c) || (rt & 0x10 && rt & 0x0c))
            return 0;
        condition = rt & 1 ? a >= 0 : a < 0; // bgez and bltz, likely or not, linking or not
        if (rt & 0x10)
            set_register(31, (int)(at + 8));
        break;
    case 2: // j
    case 3: // jal
        if (op == 3)
            set_register(31, (int)(at + 8));
        return ((at + 4) & 0xf0000000) | (instruction & 0x03ffffff) << 2;
    case 4:
    case 20:
        condition = a == b;
        break;
    case 5:
    case 21:
        condition = a != b;
        break;
    case 6:
    case 22:
        condition = a <= 0;
        break;
    case 7:
    case 23:
        condition = a > 0;
        break;
    case 17:
        if (rs != 8) // bc1f and bc1t, likely or not
            return 0;
        __asm__ volatile("cfc1 %0, $31" : "=r"(fcr31));
        condition = (fcr31 >> 23 & 1) == (rt & 1);
        break;
    default:
        return 0;
    }
    return condition ? taken : at + 8;
}

// An access to the watched page: done here, and noted. Returns 0 if it wasn't one. In the
// kernel, at the exception.
static int display_trap(void) {
    unsigned int code = crash_frame.cause >> 2 & 31, address = crash_frame.bad_address;
    unsigned int delayed = crash_frame.cause >> 31, at, instruction, op, rt, next;
    volatile void *to;
    unsigned int *value;
    unsigned long long written = 0;
    int store;

    if (trap_index < 0 || (code != 2 && code != 3) || address < GS_PAGE || address >= GS_PAGE + 0x20000)
        return 0;
    at = crash_frame.epc + (delayed ? 4 : 0);
    instruction = *(unsigned int *)at;
    op = instruction >> 26;
    rt = instruction >> 16 & 31;
    store = op == 0x28 || op == 0x29 || op == 0x2b || op == 0x3f || op == 0x1f;
    next = delayed ? branch_target(crash_frame.epc) : crash_frame.epc + 4;
    if (!next || !(store || op == 0x20 || op == 0x21 || op == 0x23 || op == 0x24 || op == 0x25 || op == 0x27 ||
                   op == 0x37 || op == 0x1e)) {
        // Not known: the kernel's entry goes back and the instruction is run as it is.
        trap_gave_up = instruction;
        display_trap_remove();
        return 1;
    }
    to = (volatile void *)(KERNEL_SEGMENT | address);
    value = crash_frame.registers[rt];
    switch (op) {
    case 0x28: // sb
        *(volatile unsigned char *)to = written = (unsigned char)value[0];
        break;
    case 0x29: // sh
        *(volatile unsigned short *)to = written = (unsigned short)value[0];
        break;
    case 0x2b: // sw
        *(volatile unsigned int *)to = written = value[0];
        break;
    case 0x3f: // sd
        *(volatile unsigned long long *)to = written = (unsigned long long)register_of(rt);
        break;
    case 0x1f: // sq
        written = (unsigned long long)register_of(rt);
        __asm__ volatile("lq $8, 0(%0)\n sq $8, 0(%1)" : : "r"(value), "r"(to) : "$8", "memory");
        break;
    case 0x20: // lb
        set_register(rt, *(volatile signed char *)to);
        break;
    case 0x24: // lbu
        set_register(rt, *(volatile unsigned char *)to);
        break;
    case 0x21: // lh
        set_register(rt, *(volatile short *)to);
        break;
    case 0x25: // lhu
        set_register(rt, *(volatile unsigned short *)to);
        break;
    case 0x23: // lw
        set_register(rt, *(volatile int *)to);
        break;
    case 0x27: // lwu
        set_register(rt, *(volatile unsigned int *)to);
        break;
    case 0x37: // ld
        set_register(rt, *(volatile long long *)to);
        break;
    default: // lq
        if (rt)
            __asm__ volatile("lq $8, 0(%0)\n sq $8, 0(%1)" : : "r"(to), "r"(value) : "$8", "memory");
    }
    if (store && address < GS_PAGE + 0x100) {
        display.registers[(address & 0xff) >> 4] = written;
        display.written |= 1u << ((address & 0xff) >> 4);
        display.count++;
    }
    crash_frame.epc = next;
    return 1;
}
