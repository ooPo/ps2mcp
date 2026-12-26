// The EE, asked through its resident: its memory, a reset it can't take, and a picture.
//
// A piece of the module: ps2mcp.c includes it where it stood, and it's built as part of that
// one file. What it shares with the other pieces is declared there.

// The EE's memory. The loader's resident on the EE makes the accesses: beside the loader or
// a program, it looks at SMFLG at every vertical blank. The request is put in its buffer with
// the SIF's DMA, which asks nothing of whatever is running there, and its answer comes back
// the same way, followed by a word that says the answer is all here.

static void *ee_memory; // the resident's buffer for a request

static struct {
    unsigned int sequence, reply_address, done_address, write;
    struct p2mc_memory memory;
    unsigned int unused;
} ee_request __attribute__((aligned(16)));

static struct {
    unsigned int sequence;
    int status;
    unsigned int length, unused;
    unsigned char data[MAX_PAYLOAD + 16];
} ee_reply __attribute__((aligned(16)));

static volatile unsigned int ee_done[4] __attribute__((aligned(16)));

static int failed_body; // how much of reply.body goes with a status that isn't OK

// Has the resident do what's asked, and waits `seconds` for its answer.
static int ee_ask(int what, const struct p2mc_memory *memory, void *data, int data_length, unsigned char *out,
                  int seconds) {
    static unsigned int sequence;
    SifDmaTransfer_t transfers[2];
    int state, id, i, count = 1;

    if (!ee_memory)
        return P2MC_UNSUPPORTED;
    if (data_length > MAX_PAYLOAD)
        return P2MC_BAD_REQUEST;
    ee_request.sequence = ++sequence;
    ee_request.reply_address = (unsigned int)&ee_reply & 0x1fffffff;
    ee_request.done_address = (unsigned int)ee_done & 0x1fffffff;
    ee_request.write = what;
    if (memory)
        ee_request.memory = *memory;
    else
        ee_request.memory.count = data_length;
    transfers[0].src = &ee_request;
    transfers[0].dest = ee_memory;
    transfers[0].size = sizeof(ee_request);
    transfers[0].attr = 0;
    if (data_length) {
        transfers[1].src = data;
        transfers[1].dest = (char *)ee_memory + sizeof(ee_request);
        transfers[1].size = data_length;
        transfers[1].attr = 0;
        count = 2;
    }
    CpuSuspendIntr(&state);
    id = sceSifSetDma(transfers, count);
    CpuResumeIntr(state);
    if (!id)
        return P2MC_BUSY;
    for (i = 0; i < 1000 && sceSifDmaStat(id) >= 0; i++)
        DelayThread(500);
    if (i == 1000)
        return P2MC_TIMEOUT;
    sceSifSetSMFlag(FLAG_REQUEST);
    for (i = 0; i < seconds * 2000 && ee_done[0] != sequence; i++)
        DelayThread(500);
    if (ee_done[0] != sequence || ee_reply.sequence != sequence)
        return P2MC_TIMEOUT; // nothing on the EE is answering: interrupts are off, or it's between programs
    if (ee_reply.length > MAX_PAYLOAD - 4)
        return P2MC_IO;
    if (out)
        memcpy(out, ee_reply.data, ee_reply.length);
    if (ee_reply.status != P2MC_OK) {
        if (what == EE_SEQUENCE)
            failed_body = ee_reply.length;
        return ee_reply.status;
    }
    return ee_reply.length;
}

#ifndef GAME
// ---------------------------------------------------------------------------------------
// A reset the EE can't take (docs/supervision.md, step 3). A program that has taken the
// kernel's exception vectors, or written over the loader, has left nothing on the EE to be
// asked: the resident is one of the kernel's handlers. The IOP is still here, and the SIF's
// DMA writes the EE's memory whatever runs there. So these instructions are written over
// each of the EE's five vectors, and the EE runs them at the next exception it takes from
// memory, an interrupt if nothing else. They leave the word that says what happened
// (console/ee/loader.c, leave_last), say they've been reached with a bit of MSFLG, put the
// IOP's flags down, wait for the new IOP's, and jump to the ROM, as the loader's reboot does.
//
// The EE runs its vectors from its instruction cache, which nothing tells of the write. A
// program that runs through enough code pushes the vector's line out and comes to this
// within a frame; one in a small loop, or with interrupts off, never does (tried on an
// SCPH-70011, 2026-12-24). So the bit is waited for, and without it nothing more is done:
// the IOP isn't started again, and this module goes on answering.

__asm__(".section .data\n.set push\n.set noreorder\n.set noat\n.align 4\n"
        "rescue_start:\n"
        "lui $8, 0x0040\n" // the ROM's vectors, and the error level: nothing interrupts this
        "ori $8, $8, 0x0004\n"
        "mtc0 $8, $12\n"
        ".word 0x0000040f\n" // sync.p
        "lui $8, 0xb000\n"
        "ori $8, $8, 0xe060\n" // the word, in the DMA controller's stall address
        "rescue_word:\n"
        "lui $9, 0\n" // its two halves are put in before it's sent
        "ori $9, $9, 0\n"
        "sw $9, 0($8)\n"
        "lui $8, 0xb000\n"
        "ori $8, $8, 0xf220\n" // MSFLG, where the EE's writes raise bits
        "ori $9, $0, 0x4000\n"
        "sw $9, 0($8)\n"
        "lui $9, 0x0007\n" // SMFLG, where they put the IOP's down
        "sw $9, 0x10($8)\n"
        "lui $10, 0x1000\n" // and the new IOP's is waited for, so far and no further
        "1: lw $9, 0x10($8)\n"
        "lui $11, 0x0004\n"
        "and $9, $9, $11\n"
        "bnez $9, 2f\n"
        "addiu $10, $10, -1\n"
        "bnez $10, 1b\n"
        "nop\n"
        "2: lui $8, 0xbfc0\n"
        "jr $8\n"
        "nop\n"
        "rescue_end:\n"
        ".set pop\n.section .text\n");

extern unsigned int rescue_start[], rescue_word[], rescue_end[];

// Whether the resident on the EE answers: a word of its own buffer is asked for.
static int ee_answers(void) {
    static unsigned char word[16];
    struct p2mc_memory memory;
    memory.space = P2MC_SPACE_EE;
    memory.width = 4;
    memory.reserved = 0;
    memory.address = (unsigned int)ee_memory;
    memory.count = 1;
    return ee_ask(EE_READ, &memory, NULL, 0, word, 2) != P2MC_TIMEOUT;
}

// Writes the instructions over the EE's vectors and waits two seconds for the EE to reach
// them. Returns whether it did: it's then waiting on the IOP's restart.
static int ee_rescue(void) {
    static unsigned int low[0x280 / 4] __attribute__((aligned(16))); // the vectors are 0x80 apart from 0
    const unsigned int word = 0xA6u << 23 | 1 << 21 | 3 << 19 | (ee_idle ? 0 : 1) << 17 | 2 << 4;
    SifDmaTransfer_t transfer;
    int state, id = 0, i;

    rescue_word[0] = (rescue_word[0] & 0xffff0000) | word >> 16;
    rescue_word[1] = (rescue_word[1] & 0xffff0000) | (word & 0xffff);
    for (i = 0; i < 5; i++)
        memcpy((char *)low + i * 0x80, rescue_start, (rescue_end - rescue_start) * 4);
    sceSifSetMSFlag(FLAG_TAKEN);
    transfer.src = low;
    transfer.dest = (void *)0;
    transfer.size = sizeof(low);
    transfer.attr = 0;
    for (i = 0; i < 100 && !id; i++) {
        CpuSuspendIntr(&state);
        id = sceSifSetDma(&transfer, 1);
        CpuResumeIntr(state);
        if (!id)
            DelayThread(1000);
    }
    if (!id)
        return 0;
    for (i = 0; i < 100 && !(sceSifGetMSFlag() & FLAG_TAKEN); i++)
        DelayThread(20000);
    return (sceSifGetMSFlag() & FLAG_TAKEN) != 0;
}
#endif

static int ee_access(const struct p2mc_memory *memory, void *data, int data_length, unsigned char *out) {
    if (memory->space != P2MC_SPACE_EE)
        return P2MC_UNSUPPORTED;
    if (memory->count > MAX_PAYLOAD)
        return P2MC_BAD_REQUEST;
    return ee_ask(data ? EE_WRITE : EE_READ, memory, data, data_length, out, 1);
}

// SCREENSHOT. The resident reads the rectangle out of the GS in one go, into memory of its
// own, and the pixels are then fetched from there a piece at a time and sent on as one reply,
// which is far more than this module holds. Returns nonzero if the link failed.
static int screenshot(int sock, unsigned int id, int length) {
    static struct {
        unsigned int base;
        unsigned short buffer_width, format, x, y, width, height;
    } capture;
    static struct {
        int status;
        unsigned short width, height;
        unsigned int format;
    } head;
    struct p2mc_header header;
    struct p2mc_memory memory;
    unsigned int where[4], sent;
    int result, failed;

    // With no rectangle given the buffer's width is 0, and the resident reads what the
    // program's display registers say is being shown.
    memset(&capture, 0, sizeof(capture));
    if (length >= 4 + (int)sizeof(capture))
        memcpy(&capture, request + 4, sizeof(capture));
    result = length < 4 ? P2MC_BAD_REQUEST : ee_ask(EE_CAPTURE, NULL, &capture, sizeof(capture), (void *)where, 2);
    if (result < 0) {
        head.status = result;
        return send_frame(P2MC_SCREENSHOT, P2MC_FLAG_REPLY, id, &head, 4, NULL, 0);
    }
    head.status = P2MC_OK;
    head.width = where[2] & 0xffff;
    head.height = where[2] >> 16;
    head.format = where[3] ? 0x100 | where[3] : 0;
    header.magic = P2MC_MAGIC;
    header.type = P2MC_SCREENSHOT;
    header.flags = P2MC_FLAG_REPLY;
    header.id = id;
    header.length = sizeof(head) + where[1];

    WaitSema(send_lock);
    failed = transmit(sock, &header, sizeof(header)) || transmit(sock, &head, sizeof(head));
    for (sent = 0; !failed && sent < where[1];) {
        unsigned int some = where[1] - sent < 8192 ? where[1] - sent : 8192;
        memory.space = P2MC_SPACE_EE;
        memory.width = 0;
        memory.address = where[0] + sent;
        memory.count = some;
        // A piece that can't be had is sent as it lies: the reply's length is already promised.
        ee_ask(EE_READ, &memory, NULL, 0, reply.body, 1);
        failed = transmit(sock, reply.body, some);
        sent += some;
    }
    SignalSema(send_lock);
    return failed;
}
