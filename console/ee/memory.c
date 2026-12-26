// The EE's memory, read and written for a host.
//
// A piece of the loader: loader.c includes it where it stood, and it's built as part of that
// one file. What it shares with the other pieces is declared there.

struct memory_request {
    unsigned int sequence;      // repeated in the answer
    unsigned int reply_address; // where on the IOP the answer goes
    unsigned int done_address;  // and the word that says it's all there
    unsigned int
        write; // 0 a READ, 1 a WRITE, 2 a SEQUENCE (its payload the data, `count` its size), 3 a picture (a struct capture the data), 4 the display's registers
    unsigned char space, width;
    unsigned short reserved;
    unsigned int address, count;
    unsigned int unused;
    unsigned char data[MEMORY_MAX];
};

struct memory_reply {
    unsigned int sequence;
    int status;
    unsigned int length;
    unsigned int unused;
    unsigned char data[MEMORY_MAX];
};

// Both are only ever touched through the uncached segment: DMA goes behind the cache.
static struct memory_request memory_request __attribute__((aligned(64)));
static struct memory_reply memory_reply __attribute__((aligned(64)));
static unsigned int memory_done[4] __attribute__((aligned(64)));

// Makes a request's accesses, each of exactly its width, into or out of `data`.
static int memory_access(const struct memory_request *request, unsigned char *data, unsigned int length) {
    unsigned int i, address = request->address;

    if (setjmp(memory_guard)) {
        ee_kmode_exit();
        EIntr();
        return P2MC_FAULT;
    }
    DIntr();
    ee_kmode_enter();
    memory_guarded = 1;
    for (i = 0; i < request->count; i++) {
        unsigned int at = i * (request->width ? request->width : 1);
        if (request->write) {
            switch (request->width) {
            case 0:
                memcpy((void *)address, data, length);
                i = request->count;
                break;
            case 1:
                *(volatile unsigned char *)(address + at) = data[at];
                break;
            case 2:
                *(volatile unsigned short *)(address + at) = *(unsigned short *)(data + at);
                break;
            case 4:
                *(volatile unsigned int *)(address + at) = *(unsigned int *)(data + at);
                break;
            case 8:
                *(volatile unsigned long long *)(address + at) = *(unsigned long long *)(data + at);
                break;
            default:
                __asm__ volatile("lq $8, 0(%0)\n sq $8, 0(%1)" : : "r"(data + at), "r"(address + at) : "$8", "memory");
            }
        } else {
            switch (request->width) {
            case 0:
                memcpy(data, (void *)address, length);
                i = request->count;
                break;
            case 1:
                data[at] = *(volatile unsigned char *)(address + at);
                break;
            case 2:
                *(unsigned short *)(data + at) = *(volatile unsigned short *)(address + at);
                break;
            case 4:
                *(unsigned int *)(data + at) = *(volatile unsigned int *)(address + at);
                break;
            case 8:
                *(unsigned long long *)(data + at) = *(volatile unsigned long long *)(address + at);
                break;
            default:
                __asm__ volatile("lq $8, 0(%0)\n sq $8, 0(%1)" : : "r"(address + at), "r"(data + at) : "$8", "memory");
            }
        }
    }
    memory_guarded = 0;
    ee_kmode_exit();
    EIntr();
    return P2MC_OK;
}
