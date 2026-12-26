// The IOP's memory, read and written for a host, with faults caught.
//
// A piece of the module: ps2mcp.c includes it where it stood, and it's built as part of that
// one file. What it shares with the other pieces is declared there.

// Set while an access to memory is under way, with where to go back to if it faults.
static volatile int guarded;
static jmp_buf guard;

static void fault_landing(void) {
    longjmp(guard, 1);
}

// Called by ioptrap in the exception's own context. After it returns, ioptrap steps the
// program counter past the instruction that faulted, unless that was in a branch's delay
// slot, and goes back to the thread: so the landing's address is given less that step.
static void on_fault(exception_type_t type, exception_frame_t *frame) {
    (void)type;
    if (!guarded)
        return;
    guarded = 0;
    frame->epc = (u32)fault_landing - (frame->cause & 0x80000000 ? 0 : 4);
}

// The bytes an access to memory covers, or a status below zero if it isn't one this can make.
static int access_length(const struct p2mc_memory *memory) {
    unsigned int length;
    if (memory->space != P2MC_SPACE_IOP)
        return P2MC_UNSUPPORTED;
    if (memory->width == 0)
        length = memory->count;
    else if (memory->width == 1 || memory->width == 2 || memory->width == 4)
        length = memory->count * memory->width;
    else
        return P2MC_BAD_REQUEST; // the IOP has no wider access
    if (memory->width && memory->address % memory->width)
        return P2MC_BAD_ADDRESS;
    if (memory->count > MAX_PAYLOAD || length > sizeof(reply.body))
        return P2MC_BAD_REQUEST;
    return length;
}

static int read_memory(const struct p2mc_memory *memory, unsigned char *out) {
    unsigned int i;
    int length = access_length(memory);
    if (length < 0)
        return length;
    if (setjmp(guard))
        return P2MC_FAULT;
    guarded = 1;
    switch (memory->width) {
    case 0:
        memcpy(out, (void *)memory->address, length);
        break;
    case 1:
        for (i = 0; i < memory->count; i++)
            out[i] = ((volatile unsigned char *)memory->address)[i];
        break;
    case 2:
        for (i = 0; i < memory->count; i++)
            ((unsigned short *)out)[i] = ((volatile unsigned short *)memory->address)[i];
        break;
    default:
        for (i = 0; i < memory->count; i++)
            ((unsigned int *)out)[i] = ((volatile unsigned int *)memory->address)[i];
    }
    guarded = 0;
    return length;
}

static int write_memory(const struct p2mc_memory *memory, const unsigned char *data, int size) {
    unsigned int i;
    int length = access_length(memory);
    if (length < 0)
        return length;
    if (length != size)
        return P2MC_BAD_REQUEST;
    if (setjmp(guard))
        return P2MC_FAULT;
    guarded = 1;
    switch (memory->width) {
    case 0:
        memcpy((void *)memory->address, data, length);
        break;
    case 1:
        for (i = 0; i < memory->count; i++)
            ((volatile unsigned char *)memory->address)[i] = data[i];
        break;
    case 2:
        for (i = 0; i < memory->count; i++)
            ((volatile unsigned short *)memory->address)[i] = ((const unsigned short *)data)[i];
        break;
    default:
        for (i = 0; i < memory->count; i++)
            ((volatile unsigned int *)memory->address)[i] = ((const unsigned int *)data)[i];
    }
    guarded = 0;
    return 0;
}
