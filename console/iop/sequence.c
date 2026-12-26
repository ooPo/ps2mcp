// Sequences for the IOP: timed reads, writes and waits, run here.
//
// A piece of the module: ps2mcp.c includes it where it stood, and it's built as part of that
// one file. What it shares with the other pieces is declared there.

// Sequences for the IOP, run here. The IOP's processor has no counter of its cycles, so the
// clock is one of its 32-bit timers, counting the system clock, 36.864 MHz, which is the
// processor's: TIME gives its count, and DELAY and a WAIT's timeout are in its ticks. The
// timer is asked of timrman, so it's one nothing else is using.

#define OP_READ 1
#define OP_WRITE 2
#define OP_DELAY 3
#define OP_TIME 4
#define OP_WAIT 5
#define OP_REPEAT 6
#define OP_END 7
#define OP_CALL 8

#define TICKS_MAX (25u * 36864000) // a sequence is given up after 25 seconds

static volatile unsigned int *sequence_clock; // the timer's count register
static volatile unsigned int sequence_done, sequence_length;

static void sequence_setup(void) {
    int timer = AllocHardTimer(1 /* the system clock */, 32, 1);
    int code = timer > 0 ? GetHardTimerIntrCode(timer) : -1;
    if (code < 14 || code > 16)
        return;             // none to be had: sequences for the IOP are refused
    SetTimerMode(timer, 0); // counting freely, interrupting nobody
    sequence_clock = (volatile unsigned int *)(0xbf801480 + 0x10 * (code - 14));
}

static inline unsigned int unaligned_word(const unsigned char *from) {
    return from[0] | from[1] << 8 | from[2] << 16 | (unsigned int)from[3] << 24;
}

static inline unsigned int read_once(unsigned int address, unsigned int width) {
    if (width == 1)
        return *(volatile unsigned char *)address;
    if (width == 2)
        return *(volatile unsigned short *)address;
    return *(volatile unsigned int *)address;
}

// Runs the steps, with results into `results`. How far it got is left in sequence_done and
// sequence_length whatever the status.
static int sequence_run(const unsigned char *steps, unsigned int size, unsigned int limit, int interrupts_off,
                        unsigned char *results) {
    struct {
        unsigned int at, count;
    } loops[3];
    unsigned int at = 0, done = 0, length = 0, depth = 0, began, value, i;
    static int state; // not on the stack: it's read after a fault has unwound it
    int status = P2MC_OK;

    sequence_done = sequence_length = 0;
    if (!sequence_clock)
        return P2MC_UNSUPPORTED;
    if (limit > MAX_PAYLOAD - 12)
        return P2MC_BAD_REQUEST;
    FlushDcache(); // for a CALL: what was written is what's run
    FlushIcache();
    if (setjmp(guard)) {
        if (interrupts_off)
            CpuResumeIntr(state);
        return P2MC_FAULT;
    }
    if (interrupts_off)
        CpuSuspendIntr(&state);
    guarded = 1;
    began = *sequence_clock;
    while (at + 8 <= size) {
        unsigned int op = steps[at], width = steps[at + 1], operand = unaligned_word(steps + at + 4);
        unsigned int padded = (width + 3) & ~3u, start;
        int sized = width == 1 || width == 2 || width == 4;
        at += 8;
        switch (op) {
        case OP_READ:
            if (!sized || length + width > limit)
                status = P2MC_BAD_REQUEST;
            else if (operand % width)
                status = P2MC_BAD_ADDRESS;
            else {
                value = read_once(operand, width);
                for (i = 0; i < width; i++)
                    results[length++] = value >> (8 * i);
            }
            break;
        case OP_WRITE:
            if (!sized || at + padded > size)
                status = P2MC_BAD_REQUEST;
            else if (operand % width)
                status = P2MC_BAD_ADDRESS;
            else {
                value = unaligned_word(steps + at);
                at += padded;
                if (width == 1)
                    *(volatile unsigned char *)operand = value;
                else if (width == 2)
                    *(volatile unsigned short *)operand = value;
                else
                    *(volatile unsigned int *)operand = value;
            }
            break;
        case OP_DELAY:
            start = *sequence_clock;
            while (*sequence_clock - start < operand) {
            }
            break;
        case OP_TIME:
        case OP_CALL:
            if (length + 4 > limit)
                status = P2MC_BAD_REQUEST;
            else {
                value = op == OP_TIME ? *sequence_clock : ((unsigned int (*)(void))operand)();
                for (i = 0; i < 4; i++)
                    results[length++] = value >> (8 * i);
            }
            break;
        case OP_WAIT:
            if (!sized || at + 4 + 2 * padded > size || length + 4 > limit)
                status = P2MC_BAD_REQUEST;
            else if (operand % width)
                status = P2MC_BAD_ADDRESS;
            else {
                unsigned int timeout = unaligned_word(steps + at);
                unsigned int mask = unaligned_word(steps + at + 4);
                unsigned int wanted = unaligned_word(steps + at + 4 + padded);
                unsigned int waited;
                at += 4 + 2 * padded;
                start = *sequence_clock;
                for (;;) {
                    value = read_once(operand, width);
                    waited = *sequence_clock - start;
                    if ((value & mask) == (wanted & mask))
                        break;
                    if (waited >= timeout) {
                        status = P2MC_TIMEOUT;
                        break;
                    }
                }
                if (status == P2MC_OK)
                    for (i = 0; i < 4; i++)
                        results[length++] = waited >> (8 * i);
            }
            break;
        case OP_REPEAT:
            if (depth == 3 || operand < 1)
                status = P2MC_BAD_REQUEST;
            else {
                loops[depth].at = at;
                loops[depth++].count = operand;
            }
            break;
        case OP_END:
            if (!depth)
                status = P2MC_BAD_REQUEST;
            else if (--loops[depth - 1].count)
                at = loops[depth - 1].at;
            else
                depth--;
            break;
        default:
            status = P2MC_BAD_REQUEST;
        }
        if (status != P2MC_OK)
            break;
        sequence_done = ++done;
        sequence_length = length;
        if (*sequence_clock - began > TICKS_MAX) {
            status = P2MC_TIMEOUT;
            break;
        }
    }
    guarded = 0;
    if (interrupts_off)
        CpuResumeIntr(state);
    return status;
}

// Answers a SEQUENCE for the IOP: the reply's body, or a status with failed_body set.
static int iop_sequence(int length) {
    unsigned int *counts = (unsigned int *)reply.body;
    int status = sequence_run(request + 8, length - 8, unaligned_word(request + 4), request[1] & 1, reply.body + 8);
    if (status == P2MC_UNSUPPORTED)
        return status;
    counts[0] = sequence_done;
    counts[1] = sequence_length;
    if (status != P2MC_OK) {
        failed_body = 8 + sequence_length;
        return status;
    }
    return 8 + sequence_length;
}
