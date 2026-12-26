// Sequences: timed reads, writes and waits, run on the EE.
//
// A piece of the loader: loader.c includes it where it stood, and it's built as part of that
// one file. What it shares with the other pieces is declared there.

#define OP_READ 1
#define OP_WRITE 2
#define OP_DELAY 3
#define OP_TIME 4
#define OP_WAIT 5
#define OP_REPEAT 6
#define OP_END 7
#define OP_CALL 8

#define RESULTS_MAX (MEMORY_MAX - 8)
#define CYCLES_MAX (25ull * 294912000) // a sequence is given up after 25 seconds

static unsigned char sequence_steps[MEMORY_MAX] __attribute__((aligned(16)));
static unsigned char sequence_results[MEMORY_MAX] __attribute__((aligned(16)));
static volatile unsigned int sequence_done, sequence_length; // as far as it got, for a fault

static inline unsigned int count_now(void) {
    unsigned int value;
    __asm__ volatile("mfc0 %0, $9" : "=r"(value));
    return value;
}

static inline unsigned int word_at(const unsigned char *from) {
    return *(const unsigned int *)from;
}

// One access of exactly `width` bytes, through `value`, which is aligned for any width.
static inline void access_once(unsigned int address, unsigned int width, void *value, int write) {
    if (write) {
        switch (width) {
        case 1:
            *(volatile unsigned char *)address = *(unsigned char *)value;
            break;
        case 2:
            *(volatile unsigned short *)address = *(unsigned short *)value;
            break;
        case 4:
            *(volatile unsigned int *)address = *(unsigned int *)value;
            break;
        case 8:
            *(volatile unsigned long long *)address = *(unsigned long long *)value;
            break;
        default:
            __asm__ volatile("lq $8, 0(%0)\n sq $8, 0(%1)" : : "r"(value), "r"(address) : "$8", "memory");
        }
    } else {
        switch (width) {
        case 1:
            *(unsigned char *)value = *(volatile unsigned char *)address;
            break;
        case 2:
            *(unsigned short *)value = *(volatile unsigned short *)address;
            break;
        case 4:
            *(unsigned int *)value = *(volatile unsigned int *)address;
            break;
        case 8:
            *(unsigned long long *)value = *(volatile unsigned long long *)address;
            break;
        default:
            __asm__ volatile("lq $8, 0(%0)\n sq $8, 0(%1)" : : "r"(address), "r"(value) : "$8", "memory");
        }
    }
}

// Runs the steps. How far it got is left in sequence_done and sequence_length, whatever the
// status.
static int sequence_run(const unsigned char *steps, unsigned int size, unsigned int limit, int interrupts_off) {
    static union {
        unsigned char bytes[16];
        unsigned long long doubles[2];
    } value __attribute__((aligned(16)));
    struct {
        unsigned int at, count;
    } loops[3];
    unsigned int at = 0, done = 0, length = 0, depth = 0, last, now, i;
    unsigned long long elapsed = 0;
    int status = P2MC_OK;

    sequence_done = sequence_length = 0;
    if (limit > RESULTS_MAX)
        return P2MC_BAD_REQUEST;
    if (setjmp(memory_guard)) {
        ee_kmode_exit();
        EIntr();
        return P2MC_FAULT;
    }
    if (interrupts_off)
        DIntr();
    ee_kmode_enter();
    memory_guarded = 1;
    last = count_now();
    while (at + 8 <= size) {
        unsigned int op = steps[at], width = steps[at + 1], operand = word_at(steps + at + 4);
        unsigned int padded = (width + 3) & ~3u, start;
        int sized = width == 1 || width == 2 || width == 4 || width == 8 || width == 16;
        at += 8;
        switch (op) {
        case OP_READ:
            if (!sized || length + width > limit)
                status = P2MC_BAD_REQUEST;
            else if (operand % width)
                status = P2MC_BAD_ADDRESS;
            else {
                access_once(operand, width, &value, 0);
                for (i = 0; i < width; i++)
                    sequence_results[length++] = value.bytes[i];
            }
            break;
        case OP_WRITE:
            if (!sized || at + padded > size)
                status = P2MC_BAD_REQUEST;
            else if (operand % width)
                status = P2MC_BAD_ADDRESS;
            else {
                for (i = 0; i < width; i++)
                    value.bytes[i] = steps[at + i];
                at += padded;
                access_once(operand, width, &value, 1);
            }
            break;
        case OP_DELAY:
            start = count_now();
            while (count_now() - start < operand) {
            }
            break;
        case OP_TIME:
        case OP_CALL:
            if (length + 4 > limit)
                status = P2MC_BAD_REQUEST;
            else {
                now = op == OP_TIME ? count_now() : ((unsigned int (*)(void))operand)();
                for (i = 0; i < 4; i++)
                    sequence_results[length++] = now >> (8 * i);
            }
            break;
        case OP_WAIT:
            if (!sized || width > 8 || at + 4 + 2 * padded > size || length + 4 > limit)
                status = P2MC_BAD_REQUEST;
            else if (operand % width)
                status = P2MC_BAD_ADDRESS;
            else {
                unsigned int timeout = word_at(steps + at);
                unsigned long long mask = 0, wanted = 0;
                for (i = 0; i < width; i++) {
                    mask |= (unsigned long long)steps[at + 4 + i] << (8 * i);
                    wanted |= (unsigned long long)steps[at + 4 + padded + i] << (8 * i);
                }
                at += 4 + 2 * padded;
                start = count_now();
                for (;;) {
                    value.doubles[0] = 0;
                    access_once(operand, width, &value, 0);
                    now = count_now() - start;
                    if ((value.doubles[0] & mask) == (wanted & mask))
                        break;
                    if (now >= timeout) {
                        status = P2MC_TIMEOUT;
                        break;
                    }
                }
                if (status == P2MC_OK)
                    for (i = 0; i < 4; i++)
                        sequence_results[length++] = now >> (8 * i);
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
        now = count_now();
        elapsed += now - last;
        last = now;
        if (elapsed > CYCLES_MAX) {
            status = P2MC_TIMEOUT;
            break;
        }
    }
    memory_guarded = 0;
    ee_kmode_exit();
    if (interrupts_off)
        EIntr();
    return status;
}

// Answers a SEQUENCE: its payload is the request's data, and the reply's body the answer's.
static void serve_sequence(struct memory_request *request, struct memory_reply *reply) {
    unsigned int size = request->count, limit;

    reply->length = 0;
    if (size < 8 || size > MEMORY_MAX) {
        reply->status = P2MC_BAD_REQUEST;
        return;
    }
    if (request->data[0] != 0) {
        reply->status = P2MC_UNSUPPORTED; // the IOP's sequences are to come
        return;
    }
    memcpy(sequence_steps, request->data, size);
    limit = word_at(sequence_steps + 4);
    // Code a CALL is to run is in memory, and nothing stale of it in the cache.
    FlushCache(0);
    FlushCache(2);
    reply->status = sequence_run(sequence_steps + 8, size - 8, limit, sequence_steps[1] & 1);
    ((unsigned int *)reply->data)[0] = sequence_done;
    ((unsigned int *)reply->data)[1] = sequence_length;
    memcpy(reply->data + 8, sequence_results, sequence_length);
    reply->length = 8 + sequence_length;
}
