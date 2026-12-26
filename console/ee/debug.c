// The debugger: holds, steps, breakpoints, a watch, and the registers.
//
// A piece of the loader: loader.c includes it where it stood, and it's built as part of that
// one file. What it shares with the other pieces is declared there.

// The debugger. A program is held when an exception of its own comes to on_crash with
// step, or what would have been a crash. on_crash keeps its registers in debug_frame and
// sends it to debug_landing, as it would send it to crash_landing: out of the exception, on
// the landing's stack, still the program's own thread.
//
// There it waits, its priority raised over every other thread's so that none of the
// program's runs, answering the host's requests itself as the resident otherwise does: memory,
// pictures, and the debugger's own, which read and change the registers kept and say when to
// go on. Going on puts every register back and returns to the program as from the exception.
// The program's interrupt handlers go on running all the while: it's its threads that wait.
//
// A step is the instruction the program is at and no more. The debugger works out where
// that leaves the program (after a branch and the instruction in its delay slot, wherever
// the branch goes), puts a break there, and goes on; the break brings the program back, and
// is taken out again. Breaks for the host's own breakpoints are the host's to put in and
// take out, with WRITE.
//
// The module on the IOP is told of a hold by a bit of MSFLG, SMFLG's twin the other way.
// A break or a crash inside one of the program's interrupt handlers isn't a thread's to
// wait at, and can't be held: the console needs its reset button after one.
#define MSFLG (*(volatile unsigned int *)0x1000f220) // set by the EE's writes, cleared by the IOP's
#define BREAK_INSTRUCTION 0x0000000d

#define DEBUG_STATE 0     // the answer: whether a program is held, and its registers if so
#define DEBUG_FLAGS 1     // `count` is the new DEBUG_ flags
#define DEBUG_REGISTERS 2 // the data is the registers to give the held program, as STATE gave them
#define DEBUG_CONTINUE 3
#define DEBUG_STEP 4
#define DEBUG_HALT 5      // the program that's running is held at the next instruction a thread of its does
#define DEBUG_EXTRA 7     // the answer has the registers a frame hasn't in the frame's place
#define DEBUG_EXTRA_SET 8 // the data is those registers, as DEBUG_EXTRA gave them and changed
#define DEBUG_VU0 9       // the answer has VU0's registers in the frame's place
#define DEBUG_VU0_SET 10  // the data is those registers, as DEBUG_VU0 gave them and changed
#define DEBUG_WATCH 6     // `count` is what to catch (1 loads, 2 stores, 0 nothing); the data an address and a mask

static volatile int debug_go; // what the host has said to do: DEBUG_CONTINUE or DEBUG_STEP

// Halting a program that's running. There's no reaching into a thread that an interrupt has
// set aside, so the EE's own breakpoint is used: its instruction breakpoint, set to match
// any address in the first 16 MiB, where programs are, in user mode. The resident's thread
// sets it, and the first instruction the program does after that raises the breakpoint's
// exception, which comes to halt_vector and on_halt.
//
// The first instruction may be one of an interrupt handler's, which is no place to hold a
// thread. The kernel calls a handler in user mode too, but with interrupts off in Status
// (its IE bit clear, which a thread's never is: a thread turns them off with EIE) and on a
// stack of the kernel's own, below where programs are; tests/thread_dump.c shows both. on_halt
// lets a handler be, with the breakpoint off, and the resident's thread sets it again at the
// next vertical blank. A program all of whose threads are waiting is held when one next runs.
#define BPC_IAE (1u << 31) // the instruction breakpoint is on,
#define BPC_IUE (1 << 26)  // in user mode,
#define BPC_ITE (1 << 17)
#define BPC_BED (1 << 15)                 // and this is what turns the breakpoint's exception off
static unsigned int halt_passed KEPT = 0; // how many times it's been let be

// A watch is the EE's other breakpoint, the one on data: an address and a mask, and whether
// loads, stores or both are to be caught, in user mode. There's one. Its exception is the
// halt's, and on a PS2 it comes before the access is made, with ErrorEPC at the instruction
// that would make it: the host takes the watch off for the step that passes it, as it takes
// a breakpoint out. An access made by an interrupt handler is counted and
// let be, as a halt there is. What the loader does for the host it does in kernel mode, which
// the watch isn't for: reading the watched address from the host doesn't trip it.
#define BPC_DRE (1 << 30) // loads,
#define BPC_DWE (1 << 29) // stores,
#define BPC_DUE (1 << 21) // in user mode
#define BPC_DTE (1 << 16)
#define BPC_DVE (1 << 28) // and only for a value
#define BPC_HIT_DATA 6    // a load or a store was what raised the exception: bits 1 and 2

static unsigned int watch_bits KEPT = 0; // BPC's bits for the watch, or 0 for none
static unsigned int watch_address KEPT = 0, watch_mask KEPT = 0;
static unsigned int watch_value KEPT = 0, watch_value_mask KEPT = 0;
static unsigned int watch_passed KEPT = 0; // accesses by interrupt handlers, let be
static unsigned int watch_hit KEPT = 0;    // what the last hold for it was: 1 a load, 2 a store

// Sets the breakpoint registers to what's wanted now: the watch if there is one, and the halt
// if asked. In kernel mode.
static void breakpoints_set(int halt) {
    unsigned int control = watch_bits | (halt ? BPC_IAE | BPC_IUE | BPC_ITE : 0);
    __asm__ volatile("mtbpc %0\n sync.p\n mtiab $0\n mtiabm %1\n mtdab %2\n mtdabm %3\n mtdvb %5\n mtdvbm %6\n sync.p\n"
                     "mtbpc %4\n sync.p" : : "r"(BPC_BED), "r"(0xff000000), "r"(watch_address), "r"(watch_mask),
                                             "r"(control ? control : BPC_BED), "r"(watch_value), "r"(watch_value_mask));
}

// Called in a thread of the resident's or the loader's, not in an exception.
static void halt_arm(void) {
    halt_wanted = 0;
    DIntr();
    ee_kmode_enter();
    breakpoints_set(1);
    ee_kmode_exit();
    EIntr();
}

static void watch_set(unsigned int access, const unsigned int *what) {
    watch_bits = access & 3 ? (access & 1 ? BPC_DRE : 0) | (access & 2 ? BPC_DWE : 0) | BPC_DUE | BPC_DTE : 0;
    if (watch_bits && access & 4)
        watch_bits |= BPC_DVE;
    watch_address = what[0] & what[1];
    watch_mask = what[1];
    watch_value = access & 4 ? what[2] : 0;
    watch_value_mask = access & 4 ? what[3] : 0;
    DIntr();
    ee_kmode_enter();
    breakpoints_set(0);
    ee_kmode_exit();
    EIntr();
}

// Called by halt_vector, in the kernel, with the registers in crash_frame.
void *on_halt(void) {
    unsigned int sp = crash_frame.registers[29][0], control, data;
    int handler = !(crash_frame.status & 1) || sp < 0x00100000;
    __asm__ volatile("mfbpc %0" : "=r"(control));
    data = control & BPC_HIT_DATA;
    breakpoints_set(0); // the halt is off, the watch stays, and what was hit is forgotten
    if (!program_running || debug_held)
        return NULL;
    if (handler) {
        if (data)
            watch_passed++;
        else {
            halt_passed++;
            halt_wanted = 1;
        }
        return NULL;
    }
    memcpy(&debug_frame, &crash_frame, sizeof(debug_frame));
    debug_frame.cause &= ~0x7cu; // no exception's code: a halt
    if (data) {
        debug_frame.cause |= 23 << 2; // the code MIPS has for a watch
        debug_frame.bad_address = watch_address;
        watch_hit = data >> 1;
    }
    if (debug_frame.cause & 1u << 30) // in a delay slot, said as the first level says it
        debug_frame.cause |= 1u << 31;
    debug_held = 1;
    return debug_landing;
}

// The jump to halt_vector at the kernel's vector for the second level of exception.
static void halt_install(void) {
    unsigned int *vector = (unsigned int *)0x80000100, to = (unsigned int)halt_vector;
    DIntr();
    ee_kmode_enter();
    breakpoints_set(0);                     // a watch is kept from one program to the next
    vector[0] = vector[1] = 0;              // as PS2SDK's own begins: nothing, twice
    vector[2] = 0x3c1a0000 | to >> 16;      // lui k0
    vector[3] = 0x375a0000 | (to & 0xffff); // ori k0, k0
    vector[4] = 0x03400008;                 // jr k0
    vector[5] = 0;
    ee_kmode_exit();
    EIntr();
    FlushCache(0);
    FlushCache(2);
}

// The registers a frame hasn't: the FPU's, the halves of HI and LO that the R5900 added, and
// the shift amount. Nothing of the loader's uses them, but they're a thread's, so they're
// kept from the held program's own thread as it lands and put back as it leaves, changed if
// the host changed them. COP0's are read when they're asked for, and aren't to be set.
struct extra {
    unsigned int fpr[32];
    unsigned int fcr31, acc, fcr0, sa;
    unsigned long long hi1, lo1;
    unsigned int cop0[32];
};
#define EXTRA_SET 160 // what of it the host can set: all but COP0

static struct extra debug_extra KEPT;

static void extra_keep(struct extra *extra) {
    __asm__ volatile(".set push\n .set noreorder\n .set noat\n"
                     ".irp n,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31\n"
                     "swc1 $f\\n, (\\n*4)(%0)\n .endr\n"
                     "cfc1 $t0, $31\n sw $t0, 128(%0)\n"
                     "cfc1 $t0, $0\n sw $t0, 136(%0)\n"
                     // The accumulator can't be read but as the sum of itself and a product.
                     "mtc1 $0, $f0\n madd.s $f1, $f0, $f0\n swc1 $f1, 132(%0)\n"
                     "lwc1 $f0, 0(%0)\n lwc1 $f1, 4(%0)\n"
                     "lw $t0, 128(%0)\n ctc1 $t0, $31\n"
                     "mfsa $t0\n sw $t0, 140(%0)\n"
                     "mfhi1 $t0\n sd $t0, 144(%0)\n mflo1 $t0\n sd $t0, 152(%0)\n"
                     ".set pop" : : "r"(extra) : "$8", "memory");
}

static void extra_put(const struct extra *extra) {
    __asm__ volatile(".set push\n .set noreorder\n .set noat\n"
                     "lwc1 $f0, 132(%0)\n mtc1 $0, $f1\n adda.s $f0, $f1\n"
                     ".irp n,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31\n"
                     "lwc1 $f\\n, (\\n*4)(%0)\n .endr\n"
                     "lw $t0, 128(%0)\n ctc1 $t0, $31\n"
                     "lw $t0, 140(%0)\n mtsa $t0\n"
                     "ld $t0, 144(%0)\n mthi1 $t0\n ld $t0, 152(%0)\n mtlo1 $t0\n"
                     ".set pop" : : "r"(extra) : "$8");
}

// VU0's registers, which the EE has as its second coprocessor: vf0 to vf31, vi0 to vi15, and
// the control registers numbered 16 to 31, those that aren't there left as 0. They're not a
// thread's but the console's, and nothing of the loader's uses them: they're read and set as
// they are, when asked. If VU0 is running a program of its own they're changing as they're
// read.
struct vu0 {
    unsigned int vf[32][4]; // x, y, z, w
    unsigned int vi[16];
    unsigned int control[16];
};
#define VU0_SET 576 // what of it the host can set: vf and vi

static struct vu0 vu0_now __attribute__((aligned(16)));

static void vu0_read(struct vu0 *vu0) {
    memset(vu0, 0, sizeof(*vu0));
    __asm__ volatile(".set push\n .set noreorder\n"
                     ".irp n,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31\n"
                     "sqc2 $vf\\n, (\\n*16)(%0)\n .endr\n"
                     ".irp n,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15\n"
                     "cfc2 $t0, $\\n\n sw $t0, (512+\\n*4)(%0)\n .endr\n"
                     "cfc2 $t0, $16\n sw $t0, 576(%0)\n"
                     "cfc2 $t0, $17\n sw $t0, 580(%0)\n"
                     "cfc2 $t0, $18\n sw $t0, 584(%0)\n"
                     "cfc2 $t0, $20\n sw $t0, 592(%0)\n"
                     "cfc2 $t0, $21\n sw $t0, 596(%0)\n"
                     "cfc2 $t0, $22\n sw $t0, 600(%0)\n"
                     "cfc2 $t0, $26\n sw $t0, 616(%0)\n"
                     "cfc2 $t0, $27\n sw $t0, 620(%0)\n"
                     "cfc2 $t0, $28\n sw $t0, 624(%0)\n"
                     "cfc2 $t0, $29\n sw $t0, 628(%0)\n"
                     "cfc2 $t0, $31\n sw $t0, 636(%0)\n"
                     ".set pop" : : "r"(vu0) : "$8", "memory");
}

// vf0 and vi0 are what they are, whatever is written to them.
static void vu0_write(const struct vu0 *vu0) {
    __asm__ volatile(".set push\n .set noreorder\n"
                     ".irp n,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31\n"
                     "lqc2 $vf\\n, (\\n*16)(%0)\n .endr\n"
                     ".irp n,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15\n"
                     "lw $t0, (512+\\n*4)(%0)\n ctc2 $t0, $\\n\n .endr\n"
                     ".set pop" : : "r"(vu0) : "$8");
}

// COP0 as it is now, but for what the exception left, which is the held program's.
static void extra_cop0(unsigned int *into) {
    memset(into, 0, 32 * sizeof(*into));
    DIntr();
    ee_kmode_enter();
    __asm__ volatile("mfc0 %0, $0" : "=r"(into[0]));
    __asm__ volatile("mfc0 %0, $1" : "=r"(into[1]));
    __asm__ volatile("mfc0 %0, $2" : "=r"(into[2]));
    __asm__ volatile("mfc0 %0, $3" : "=r"(into[3]));
    __asm__ volatile("mfc0 %0, $4" : "=r"(into[4]));
    __asm__ volatile("mfc0 %0, $5" : "=r"(into[5]));
    __asm__ volatile("mfc0 %0, $6" : "=r"(into[6]));
    __asm__ volatile("mfc0 %0, $8" : "=r"(into[8]));
    __asm__ volatile("mfc0 %0, $9" : "=r"(into[9]));
    __asm__ volatile("mfc0 %0, $10" : "=r"(into[10]));
    __asm__ volatile("mfc0 %0, $11" : "=r"(into[11]));
    __asm__ volatile("mfc0 %0, $12" : "=r"(into[12]));
    __asm__ volatile("mfc0 %0, $13" : "=r"(into[13]));
    __asm__ volatile("mfc0 %0, $14" : "=r"(into[14]));
    __asm__ volatile("mfc0 %0, $15" : "=r"(into[15]));
    __asm__ volatile("mfc0 %0, $16" : "=r"(into[16]));
    __asm__ volatile("mfc0 %0, $23" : "=r"(into[23]));
    __asm__ volatile("mfc0 %0, $24" : "=r"(into[24]));
    __asm__ volatile("mfc0 %0, $25" : "=r"(into[25]));
    __asm__ volatile("mfc0 %0, $28" : "=r"(into[28]));
    __asm__ volatile("mfc0 %0, $29" : "=r"(into[29]));
    __asm__ volatile("mfc0 %0, $30" : "=r"(into[30]));
    ee_kmode_exit();
    EIntr();
    into[8] = debug_frame.bad_address;
    into[12] = debug_frame.status;
    into[13] = debug_frame.cause;
    into[14] = debug_frame.epc;
}

static void serve_debug(struct memory_request *request, struct memory_reply *reply) {
    unsigned int *words = (unsigned int *)reply->data;
    int extra = 0;
    reply->status = P2MC_OK;
    switch (request->address) {
    case DEBUG_STATE:
        break;
    case DEBUG_FLAGS:
        debug_flags = request->count & (DEBUG_HOLD | DEBUG_ENTRY);
        break;
    case DEBUG_REGISTERS:
        if (!debug_held)
            reply->status = P2MC_BAD_REQUEST;
        else
            memcpy(&debug_frame, request->data, sizeof(debug_frame));
        break;
    case DEBUG_VU0:
    case DEBUG_VU0_SET:
        if (!debug_held || debug_go) {
            reply->status = P2MC_BAD_REQUEST;
            break;
        }
        if (request->address == DEBUG_VU0_SET) {
            memcpy(&vu0_now, request->data, VU0_SET);
            vu0_write(&vu0_now);
        }
        extra = 2;
        break;
    case DEBUG_EXTRA:
    case DEBUG_EXTRA_SET:
        if (!debug_held || debug_go) {
            reply->status = P2MC_BAD_REQUEST;
            break;
        }
        if (request->address == DEBUG_EXTRA_SET)
            memcpy(&debug_extra, request->data, EXTRA_SET);
        extra = 1;
        break;
    case DEBUG_WATCH: {
        unsigned int what[4]; // an address and its mask, and for a value's watch a value and its mask
        memcpy(what, request->data, sizeof(what));
        watch_set(request->count, what);
        break;
    }
    case DEBUG_HALT:
        if (!program_running)
            reply->status = P2MC_BAD_REQUEST;
        else if (!debug_held)
            halt_arm();
        break;
    case DEBUG_CONTINUE:
    case DEBUG_STEP:
        if (!debug_held)
            reply->status = P2MC_BAD_REQUEST;
        else
            debug_go = request->address;
        break;
    default:
        reply->status = P2MC_BAD_REQUEST;
    }
    words[0] = debug_held && !debug_go;
    words[1] = debug_stops;
    words[2] = debug_flags;
    words[3] = program_running | watch_hit << 8 | (watch_bits ? 1 << 16 : 0);
    if (extra == 2) {
        vu0_read(&vu0_now);
        memcpy(words + 4, &vu0_now, sizeof(vu0_now));
        reply->length = 16 + sizeof(vu0_now);
        return;
    }
    if (extra) {
        extra_cop0(debug_extra.cop0);
        memcpy(words + 4, &debug_extra, sizeof(debug_extra));
        reply->length = 16 + sizeof(debug_extra);
        return;
    }
    memcpy(words + 4, &debug_frame, sizeof(debug_frame));
    reply->length = 16 + sizeof(debug_frame);
}

// Where the held program will be once the instruction it's at is done.
static unsigned int debug_next(void) {
    static struct frame kept;
    unsigned int next;
    // branch_target reads the registers from crash_frame, and writes a link there.
    DIntr();
    kept = crash_frame;
    crash_frame = debug_frame;
    next = branch_target(debug_frame.epc);
    crash_frame = kept;
    EIntr();
    return next ? next : debug_frame.epc + 4;
}

static void debug_break_put(unsigned int address) {
    step_address = address;
    step_word = *(unsigned int *)address;
    *(unsigned int *)address = BREAK_INSTRUCTION;
    FlushCache(0);
    FlushCache(2);
}

static void debug_break_take(void) {
    if (step_address) {
        *(unsigned int *)step_address = step_word;
        step_address = 0;
        FlushCache(0);
        FlushCache(2);
    }
}

static void debug_landing(void) {
    ee_thread_status_t status;
    int self = GetThreadId(), priority = 64;

    extra_keep(&debug_extra);
    debug_break_take();
    if (ReferThreadStatus(self, &status) >= 0)
        priority = status.current_priority;
    ChangeThreadPriority(self, 0);
    debug_go = 0;
    debug_stops++;
    MSFLG = FLAG_HELD;
    while (!debug_go) {
        unsigned int flags = SMFLG & (FLAG_STOP | FLAG_RESET | FLAG_REQUEST | FLAG_REBOOT);
        if (!flags)
            continue;
        SMFLG = flags;
        if (flags & FLAG_REBOOT) {
            leave_last(WHO_HOST, DONE_ROM, 0);
            reboot_console();
        }
        if (flags & (FLAG_STOP | FLAG_RESET)) {
            debug_held = 0;
            end_program(flags);
        }
        serve_memory();
    }
    if (debug_go == DEBUG_STEP)
        debug_break_put(debug_next());
    ChangeThreadPriority(self, priority);
    extra_put(&debug_extra);
    DIntr();
    debug_held = 0;
    ee_kmode_enter();
    frame_resume(&debug_frame);
}
