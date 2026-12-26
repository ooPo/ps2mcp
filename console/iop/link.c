// The link to a host: frames sent and taken, and what the module asks the host for.
//
// A piece of the module: ps2mcp.c includes it where it stood, and it's built as part of that
// one file. What it shares with the other pieces is declared there.

static unsigned int processor_id(void) {
    unsigned int value;
    __asm__ volatile("mfc0 %0, $15" : "=r"(value));
    return value;
}

static int semaphore(int initial) {
    iop_sema_t sema;
    sema.attr = 0;
    sema.option = 0;
    sema.initial = initial;
    sema.max = 1;
    return CreateSema(&sema);
}

static int receive(int sock, void *to, int size) {
    unsigned char *at = to;
    while (size > 0) {
        int got = lwip_recv(sock, at, size, 0);
        if (got <= 0)
            return -1;
        at += got;
        size -= got;
    }
    return 0;
}

// Takes bytes off the link that there's nowhere to put.
static int discard(int sock, unsigned int size) {
    static unsigned char waste[256];
    while (size) {
        unsigned int some = size < sizeof(waste) ? size : sizeof(waste);
        if (receive(sock, waste, some))
            return -1;
        size -= some;
    }
    return 0;
}

static int transmit(int sock, const void *from, int size) {
    const unsigned char *at = from;
    while (size > 0) {
        int sent = lwip_send(sock, (void *)at, size, 0);
        if (sent <= 0)
            return -1;
        at += sent;
        size -= sent;
    }
    return 0;
}

// Sends a frame whose payload is in up to two pieces. Any thread may; one at a time.
static int send_frame(int type, int flags, unsigned int id, const void *first, int first_size, const void *second,
                      int second_size) {
    struct p2mc_header header;
    int sock, failed;

    WaitSema(send_lock);
    sock = link;
    header.magic = P2MC_MAGIC;
    header.type = type;
    header.flags = flags;
    header.id = id;
    header.length = first_size + second_size;
    failed = sock < 0 || transmit(sock, &header, sizeof(header)) || (first_size && transmit(sock, first, first_size)) ||
             (second_size && transmit(sock, second, second_size));
    SignalSema(send_lock);
    return failed ? -1 : 0;
}

// ---------------------------------------------------------------------------------------
// Requests to the host, for its files. One at a time: the thread that asks waits for the
// listener to read the reply, which it reads straight into the asker's buffer.

static int call_lock, call_done;
static volatile int call_waiting;
static unsigned int call_id;
static void *call_buffer;
static int call_capacity, call_status, call_length;

// Returns the length of the reply's body, of which up to `capacity` bytes are in `out`, or a
// status below zero.
static int host_call(int type, const void *head, int head_size, const void *data, int data_size, void *out,
                     int capacity) {
    int result;
    if (link < 0)
        return P2MC_IO;
    WaitSema(call_lock);
    call_buffer = out;
    call_capacity = capacity;
    call_id++;
    call_waiting = 1;
    if (send_frame(type, 0, call_id, head, head_size, data, data_size) < 0) {
        call_waiting = 0;
        SignalSema(call_lock);
        return P2MC_IO;
    }
    WaitSema(call_done);
    result = call_status < 0 ? call_status : call_length;
    SignalSema(call_lock);
    return result;
}

// The listener's part: a reply has come, with its header read.
static int take_reply(int sock, const struct p2mc_header *header) {
    int status, length, kept;
    if (!call_waiting || header->id != call_id || header->length < 4)
        return discard(sock, header->length);
    if (receive(sock, &status, 4))
        return -1;
    length = header->length - 4;
    kept = length < call_capacity ? length : call_capacity;
    if ((kept && receive(sock, call_buffer, kept)) || discard(sock, length - kept))
        return -1;
    call_status = status;
    call_length = kept;
    call_waiting = 0;
    SignalSema(call_done);
    return 0;
}

// The link has dropped: whoever is waiting for the host is told it isn't coming.
static void abandon_call(void) {
    if (call_waiting) {
        call_status = P2MC_IO;
        call_waiting = 0;
        SignalSema(call_done);
    }
}
