// Pictures: the GS's memory read back.
//
// A piece of the loader: loader.c includes it where it stood, and it's built as part of that
// one file. What it shares with the other pieces is declared there.

#define CAPTURE_MAX 0x140000 // 640 by 512 at four bytes a pixel

#define REG32(address) (*(volatile unsigned int *)(address))
#define GS_CSR 0x12001000
#define GS_BUSDIR 0x12001040
#define VIF1_STAT 0x10003c00
#define VIF1_FIFO 0x10005000
#define D1_CHCR 0x10009000
#define D1_MADR 0x10009010
#define D1_QWC 0x10009020
#define D2_CHCR 0x1000a000
#define D_CTRL 0x1000e000
#define D_ENABLER 0x1000f520
#define VIF1_FBRST 0x10003c10
#define GIF_STAT 0x10003020
#define GIF_CTRL 0x10003000
#define CSR_FINISH 2
#define SPIN_MAX 3000000 // of a loop of a few instructions: some tens of milliseconds

struct capture {
    unsigned int base;                   // where in the GS's memory, in units of 64 pixels of 32 bits
    unsigned short buffer_width, format; // the buffer's width in units of 64 pixels; the GS's PSM
    unsigned short x, y, width, height;
};

// What the registers held when a capture last went wrong, and at which wait: for finding
// out why, by reading this as memory.
unsigned int capture_trouble[8] KEPT = {0};

static unsigned char capture_buffer[CAPTURE_MAX] __attribute__((aligned(64)));

static int pixel_bytes(int format) {
    switch (format) {
    case 0x00: // PSMCT32
    case 0x30: // PSMZ32
        return 4;
    case 0x01: // PSMCT24
    case 0x31: // PSMZ24
        return 3;
    case 0x02: // PSMCT16
    case 0x0a: // PSMCT16S
    case 0x32: // PSMZ16
    case 0x3a: // PSMZ16S
        return 2;
    }
    return 0;
}

// Reads `rows` rows from `y` into `to`, 65535 quadwords at most. Interrupts are off.
static int capture_band(const struct capture *capture, unsigned int y, unsigned int rows, void *to) {
    static unsigned int chain[28] __attribute__((aligned(64)));
    unsigned int *words = (unsigned int *)UNCACHED_SEG(chain);
    unsigned int quads = (capture->width * rows * pixel_bytes(capture->format) + 15) / 16;
    unsigned int spins, stage = 0, before = REG32(GIF_STAT);

    words[0] = 0;          // NOP
    words[1] = 0x06008000; // MSKPATH3: nothing else reaches the GS meanwhile
    words[2] = 0x13000000; // FLUSHA
    words[3] = 0x50000006; // DIRECT, six quadwords
    words[4] = 0x00008005; // a GIF tag: five registers, the last of the packet
    words[5] = 0x10000000;
    words[6] = 0x0000000e; // each an address and its data
    words[7] = 0;
    words[8] = capture->base | capture->buffer_width << 16 | capture->format << 24;
    words[9] = 0, words[10] = 0x50, words[11] = 0; // BITBLTBUF
    words[12] = capture->x | y << 16;
    words[13] = 0, words[14] = 0x51, words[15] = 0; // TRXPOS
    words[16] = capture->width;
    words[17] = rows, words[18] = 0x52, words[19] = 0;             // TRXREG
    words[20] = 0, words[21] = 0, words[22] = 0x61, words[23] = 0; // FINISH
    words[24] = 1, words[25] = 0, words[26] = 0x53, words[27] = 0; // TRXDIR: out of the GS

    // The GIF can be left part way through a packet on PATH3 with nothing coming to finish
    // it: it is after the kernel has started a program that draws nothing. VIF1's packet
    // would wait behind it for ever, so the GIF is reset, which ends that packet. Neither
    // DMA is under way, so it's nobody's packet in flight.
    if ((before >> 10 & 3) == 3 && !(before >> 24 & 31))
        REG32(GIF_CTRL) = 1;
    REG32(GS_CSR) = CSR_FINISH;
    REG32(D1_QWC) = 7;
    REG32(D1_MADR) = (unsigned int)chain;
    REG32(D1_CHCR) = 0x101;
    for (spins = 0; !stage && REG32(D1_CHCR) & 0x100; spins++)
        if (spins > SPIN_MAX)
            stage = 1;
    for (spins = 0; !stage && !(REG32(GS_CSR) & CSR_FINISH); spins++)
        if (spins > SPIN_MAX)
            stage = 2;
    for (spins = 0; !stage && REG32(VIF1_STAT) & 0x1f000000; spins++)
        if (spins > SPIN_MAX)
            stage = 3;
    if (!stage) {
        REG32(VIF1_STAT) = 0x00800000; // the FIFO runs from the GS
        REG32(GS_BUSDIR) = 1;
        REG32(D1_QWC) = quads;
        REG32(D1_MADR) = (unsigned int)to;
        REG32(D1_CHCR) = 0x100;
        for (spins = 0; !stage && REG32(D1_CHCR) & 0x100; spins++)
            if (spins > 20 * SPIN_MAX)
                stage = 4;
    }
    if (stage) {
        capture_trouble[0] = stage;
        capture_trouble[1] = REG32(D_CTRL);
        capture_trouble[2] = y << 16 | rows; // which band
        capture_trouble[3] = REG32(D1_CHCR);
        capture_trouble[4] = before; // GIF_STAT, before anything was sent
        capture_trouble[5] = REG32(VIF1_STAT);
        capture_trouble[6] = REG32(GS_CSR);
        capture_trouble[7] = REG32(GIF_STAT);
    }
    // Everything is put back however far it got: a GS left facing outward, or PATH3 left
    // masked, stops whatever draws next, the loader's own screen included.
    REG32(D1_CHCR) = 0;
    REG32(GS_BUSDIR) = 0;
    if (stage)
        REG32(VIF1_FBRST) = 1; // VIF1 as it starts, with nothing of the chain left in it
    REG32(VIF1_STAT) = 0;
    REG32(GS_CSR) = CSR_FINISH;
    return stage ? P2MC_IO : P2MC_OK;
}

// Lets PATH3 through again, which each band's packet masked, and waits until it is. Done once
// after the last band: VIF1 takes a moment over it, and a third band sent straight after two
// unmaskings was never taken.
static void capture_unmask(void) {
    static unsigned int unmask[4] __attribute__((aligned(16))) = {0x06000000, 0, 0, 0}; // MSKPATH3(0)
    unsigned int spins;
    __asm__ volatile("lq $8, 0(%0)\n sq $8, 0(%1)" : : "r"(unmask), "r"(VIF1_FIFO) : "$8", "memory");
    for (spins = 0; REG32(GIF_STAT) & 2 && spins < SPIN_MAX; spins++) {
    }
}

// The rectangle that's being shown, from what the program has written to the display's
// registers: the second read circuit's if PMODE has it on or nothing says, else the first's.
// With nothing written, 640 by 448 at the start of the GS's memory.
static void shown(struct capture *capture) {
    unsigned int second = display.written & 1 ? display.registers[0] >> 1 & 1 : display.written >> 9 & 1;
    unsigned long long buffer = display.registers[second ? 9 : 7], area = display.registers[second ? 10 : 8];
    unsigned int width, height;

    capture->base = 0, capture->buffer_width = 10, capture->format = 0;
    capture->x = capture->y = 0, capture->width = 640, capture->height = 448;
    if ((display.written >> (second ? 9 : 7) & 3) != 3)
        return;
    width = ((unsigned int)(area >> 32 & 0xfff) + 1) / ((unsigned int)(area >> 23 & 15) + 1);
    height = ((unsigned int)(area >> 44 & 0x7ff) + 1) / ((unsigned int)(area >> 27 & 3) + 1);
    if (!(buffer >> 9 & 63) || !pixel_bytes(buffer >> 15 & 31) || !width || !height)
        return;
    capture->base = (buffer & 0x1ff) * 32;
    capture->buffer_width = buffer >> 9 & 63;
    capture->format = buffer >> 15 & 31;
    capture->x = buffer >> 32 & 0x7ff;
    capture->y = buffer >> 43 & 0x7ff;
    capture->width = width > capture->buffer_width * 64u ? capture->buffer_width * 64u : width;
    capture->height = height;
    while (capture->width * capture->height * pixel_bytes(capture->format) > CAPTURE_MAX)
        capture->height--;
}

// Answers a request for a picture: the rectangle is read into capture_buffer, and the answer
// says where that is and how much.
static void serve_capture(struct memory_request *request, struct memory_reply *reply) {
    struct capture capture;
    unsigned int bytes, row_bytes, band, y, tries, masked, *answer = (unsigned int *)reply->data;
    unsigned long long mask;
    int status = P2MC_OK;

    memcpy(&capture, request->data, sizeof(capture));
    if (!capture.buffer_width)
        shown(&capture);
    bytes = pixel_bytes(capture.format);
    row_bytes = capture.width * bytes;
    reply->length = 0;
    if (!bytes || !capture.width || !capture.height || capture.x + capture.width > 2048 ||
        capture.y + capture.height > 2048 || !capture.buffer_width || capture.buffer_width > 32 ||
        ((row_bytes * capture.height + 15) & ~15u) > CAPTURE_MAX) {
        reply->status = P2MC_BAD_REQUEST;
        return;
    }
    band = 0xffff * 16 / row_bytes; // the most rows a DMA's count of quadwords takes
    // A band must be whole quadwords, for the next to start where it ended.
    while (band > 1 && (band * row_bytes) % 16)
        band--;
    if ((band * row_bytes) % 16 && band < capture.height) {
        reply->status = P2MC_BAD_REQUEST;
        return;
    }

    FlushCache(0);
    for (tries = 0;; tries++) {
        DIntr();
        if (!((REG32(D1_CHCR) | REG32(D2_CHCR)) & 0x100))
            break;
        EIntr();
        if (tries > 100000) {
            reply->status = P2MC_BUSY; // the program's DMA to the GS never rests
            return;
        }
    }
    masked = REG32(GIF_STAT) & 2;         // PATH3 masked already: the program's doing, and left so
    mask = GsPutIMR(GsGetIMR() | 0x0200); // FINISH interrupts nobody
    for (y = 0; y < capture.height && status == P2MC_OK; y += band) {
        unsigned int rows = capture.height - y < band ? capture.height - y : band;
        status = capture_band(&capture, capture.y + y, rows, capture_buffer + y * row_bytes);
    }
    if (!masked)
        capture_unmask();
    GsPutIMR(mask);
    EIntr();

    reply->status = status;
    if (status == P2MC_OK) {
        answer[0] = (unsigned int)UNCACHED_SEG(capture_buffer); // DMA went behind the cache
        answer[1] = row_bytes * capture.height;
        answer[2] = capture.width | capture.height << 16;
        answer[3] = capture.format;
        reply->length = 16;
    }
}
