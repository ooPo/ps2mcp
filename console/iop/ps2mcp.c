// ps2mcp.irx: the module resident on the IOP. It holds the network's end of the link and
// answers the wire protocol (docs/protocol.md), one host at a time.
//
// So far it answers HELLO, PING, and READ and WRITE in the IOP's address space. Everything
// else gets UNSUPPORTED.
//
// An access that raises an exception (an address error, a bus error) is caught and answered
// with FAULT. PS2SDK's ioptrap.irx, loaded before this, hands the exception to on_fault, which
// sends the thread to a landing that jumps back to where the access was started from.
//
// Its arguments are the console's address, netmask and gateway, as dotted numbers, and then
// the address of a word of the IOP's memory, in hexadecimal, which it adds one to ten times a
// second for as long as its threads are running. The loader watches that word from the EE, and
// tries to start the IOP again if it stops. (An IOP that died of an exception didn't come back
// that way on a console, so the watch is for threads that hang, if it's for anything.)

#include <ioptrap.h>
#include <irx.h>
#include <loadcore.h>
#include <ps2ip.h>
#include <setjmp.h>
#include <stdio.h>
#include <sysclib.h>
#include <sysmem.h>
#include <thbase.h>

#include "protocol.h"

#define MODNAME "ps2mcp"
#define VERSION "0.1.0"
IRX_ID(MODNAME, 0, 1);

// The most payload a frame carries either way. The host is told, and asks for no more.
#define MAX_PAYLOAD 16384

static unsigned char request[MAX_PAYLOAD] __attribute__((aligned(4)));

// A reply as it's sent: the header, the status, the body.
static struct {
    struct p2mc_header header;
    int status;
    unsigned char body[MAX_PAYLOAD - 4];
} reply __attribute__((aligned(4)));

static char addresses[3][16];
static volatile unsigned int *heartbeat;

static unsigned int processor_id(void) {
    unsigned int value;
    __asm__ volatile("mfc0 %0, $15" : "=r"(value));
    return value;
}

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

// Answers a request into reply.body. Returns the body's length, or a status below zero.
static int answer(int type, int length) {
    switch (type) {
    case P2MC_HELLO: {
        unsigned int *words = (unsigned int *)reply.body;
        if (length < 4)
            return P2MC_BAD_REQUEST;
        words[0] = P2MC_VERSION_MAJOR | P2MC_VERSION_MINOR << 16;
        words[1] = P2MC_KIND_CONSOLE;
        words[2] = P2MC_CAP_MEMORY_IOP | P2MC_CAP_LIVE;
        words[3] = 0;
        return 16 + sprintf((char *)reply.body + 16,
                            "stub=ps2mcp " VERSION "\niop_prid=0x%08x\niop_ram=%u\nmax_payload=%u\n",
                            processor_id(), (unsigned int)QueryMemSize(), MAX_PAYLOAD);
    }
    case P2MC_PING:
        if (length > (int)sizeof(reply.body))
            return P2MC_BAD_REQUEST;
        memcpy(reply.body, request, length);
        return length;
    case P2MC_READ:
        if (length != sizeof(struct p2mc_memory))
            return P2MC_BAD_REQUEST;
        return read_memory((struct p2mc_memory *)request, reply.body);
    case P2MC_WRITE:
        if (length < (int)sizeof(struct p2mc_memory))
            return P2MC_BAD_REQUEST;
        return write_memory((struct p2mc_memory *)request, request + sizeof(struct p2mc_memory),
                            length - sizeof(struct p2mc_memory));
    default:
        return P2MC_UNSUPPORTED;
    }
}

// Serves one host until it hangs up or sends what isn't the protocol.
static void serve(int sock) {
    struct p2mc_header header;
    for (;;) {
        int result;
        if (receive(sock, &header, sizeof(header)) || header.magic != P2MC_MAGIC)
            return;
        if (header.length > MAX_PAYLOAD) {
            // Too much to hold: taken off the link and refused.
            unsigned int left = header.length;
            while (left) {
                unsigned int some = left < MAX_PAYLOAD ? left : MAX_PAYLOAD;
                if (receive(sock, request, some))
                    return;
                left -= some;
            }
            result = P2MC_BAD_REQUEST;
        } else {
            if (receive(sock, request, header.length))
                return;
            if (header.flags & (P2MC_FLAG_REPLY | P2MC_FLAG_EVENT))
                continue; // nothing here asks the host for anything yet
            result = answer(header.type, header.length);
        }
        reply.header.magic = P2MC_MAGIC;
        reply.header.type = header.type;
        reply.header.flags = P2MC_FLAG_REPLY;
        reply.header.id = header.id;
        reply.header.length = 4 + (result > 0 ? result : 0);
        reply.status = result < 0 ? result : P2MC_OK;
        if (transmit(sock, &reply, sizeof(reply.header) + reply.header.length))
            return;
    }
}

static void configure_network(void) {
    t_ip_info info;
    if (!addresses[0][0] || ps2ip_getconfig("sm0", &info) < 0)
        return;
    info.ipaddr.s_addr = inet_addr(addresses[0]);
    info.netmask.s_addr = inet_addr(addresses[1]);
    info.gw.s_addr = inet_addr(addresses[2]);
    info.dhcp_enabled = 0;
    ps2ip_setconfig(&info);
}

static void listener(void *unused) {
    struct sockaddr_in address;
    int listening;
    (void)unused;

    configure_network();
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_port = (P2MC_PORT & 0xFF) << 8 | P2MC_PORT >> 8;
    address.sin_addr.s_addr = 0;
    listening = lwip_socket(AF_INET, SOCK_STREAM, 0);
    if (listening < 0 || lwip_bind(listening, (struct sockaddr *)&address, sizeof(address)) < 0 ||
        lwip_listen(listening, 1) < 0) {
        printf(MODNAME ": no socket to listen on\n");
        return;
    }
    printf(MODNAME " " VERSION ": listening on port %d\n", P2MC_PORT);
    for (;;) {
        int one = 1;
        int sock = lwip_accept(listening, NULL, NULL);
        if (sock < 0) {
            DelayThread(100 * 1000);
            continue;
        }
        lwip_setsockopt(sock, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
        serve(sock);
        lwip_close(sock);
    }
}

// Runs below the listener, so a listener that never lets go of the processor stops it too.
static void beat(void *unused) {
    (void)unused;
    for (;;) {
        ++*heartbeat;
        DelayThread(100 * 1000);
    }
}

static int start_thread(void (*entry)(void *), int priority) {
    iop_thread_t thread;
    int id;
    thread.attr = TH_C;
    thread.option = 0;
    thread.thread = entry;
    thread.stacksize = 0x2000;
    thread.priority = priority;
    id = CreateThread(&thread);
    return id < 0 || StartThread(id, NULL) < 0 ? -1 : 0;
}

int _start(int argc, char *argv[]) {
    int i;

    for (i = 0; i < 3 && i + 1 < argc; i++) {
        unsigned int length = strlen(argv[i + 1]);
        if (length < sizeof(addresses[i]))
            memcpy(addresses[i], argv[i + 1], length + 1);
    }
    if (argc < 4)
        addresses[0][0] = 0;

    if (argc >= 5)
        heartbeat = (volatile unsigned int *)strtoul(argv[4], NULL, 16);

    set_exception_handler(EXCEPTION_AdEL, on_fault);
    set_exception_handler(EXCEPTION_AdES, on_fault);
    set_exception_handler(EXCEPTION_IBE, on_fault);
    set_exception_handler(EXCEPTION_DBE, on_fault);

    if (start_thread(listener, 0x40) < 0)
        return MODULE_NO_RESIDENT_END;
    if (heartbeat)
        start_thread(beat, 0x60);
    return MODULE_RESIDENT_END;
}
