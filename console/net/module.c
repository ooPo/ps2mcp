// mcpnet.irx: the network piece for a game's IOP (net.h, docs/games.md) as a module. It
// stands where PS2SDK's ps2ip.irx does: under it is netman.irx, which brings the adapter's
// frames and takes ours, and over it is ps2mcp.irx, to which it gives the eleven functions
// ps2mcp.irx uses of ps2ip, under ps2ip's name and numbers. So ps2mcp.irx is the same file
// over either, and the two can't both be loaded.
//
// It has one socket to listen on and one for the connection: lwip_socket gives 1, and
// lwip_accept gives 2 when a host has connected, again each time after 2 is closed. recv
// and send wait as a socket's do.
//
// Frames. netman asks for memory for each frame that comes and says when it's filled, and
// asks for each frame to send and says when it's gone: three of each are kept here, and a
// frame there's no room for is dropped, which TCP makes up for. Frames that came are worked
// through by a thread of this module's, not where netman says they've come, which may be
// an interrupt's handler. A second thread counts the time, a twentieth of a second at a
// time.
//
// Everything of net.c's is called with the lock held.

#include <intrman.h>
#include <irx.h>
#include <loadcore.h>
#include <netman.h>
#include <thbase.h>
#include <thsemap.h>

#include "net.h"

IRX_ID("ps2mcp_net", 1, 0);

enum {
    FRAMES = 3,
    FRAME_ROOM = 1536,
    TICK = 50,
    QUIET = 3000,
    FREE = 0,
    FILLING = 1,
    CAME = 2,
    LISTENER = 1,
    CONNECTION = 2
};

extern struct irx_export_table _exp_ps2ip;

static unsigned char in_frames[FRAMES][FRAME_ROOM] __attribute__((aligned(64)));
static unsigned char out_frames[FRAMES][FRAME_ROOM] __attribute__((aligned(64)));
static volatile unsigned char in_state[FRAMES];
static volatile unsigned in_length[FRAMES], in_order[FRAMES], in_count;
static volatile unsigned out_length[FRAMES], out_first, out_count;
static volatile unsigned ticks, link_came_up;
static int lock, wake, readable, writable, connected;
static int accepted; // The connection has been given out by lwip_accept
static unsigned char mac[6], address[4] = {192, 168, 0, 10}, netmask[4] = {255, 255, 255, 0},
                             gateway[4] = {192, 168, 0, 1};
static unsigned short port;
// Nothing is sent, and what comes is dropped, until three seconds after ps2mcp.irx has given
// the address: on an SCPH-70011 an answer sent while the drivers and ps2mcp.irx were still
// starting, to a host already asking for the address, left ps2mcp not there beside the game
// half the time, and a piece that sent nothing came up eleven times of twelve
// (docs/games.md, 2026-12-23). What a host sends in those seconds it sends again.
static volatile unsigned quiet = 1, speaks_at;

static int semaphore(int initial) {
    iop_sema_t sema;
    sema.attr = 0, sema.option = 0, sema.initial = initial, sema.max = 1;
    return CreateSema(&sema);
}

static void signal(int sema) {
    if (QueryIntrContext()) {
        iSignalSema(sema);
    } else {
        SignalSema(sema);
    }
}

// --- What netman calls

static void link_up(void) {
    link_came_up = 1;
    signal(wake);
}

static void link_down(void) {
}

static void *frame_for(unsigned size, void **payload) {
    int state, i;
    void *frame = 0;
    if (size > FRAME_ROOM) {
        return 0;
    }
    CpuSuspendIntr(&state);
    for (i = 0; i < FRAMES; ++i) {
        if (in_state[i] == FREE) {
            in_state[i] = FILLING;
            in_length[i] = size;
            frame = (void *)(i + 1);
            *payload = in_frames[i];
            break;
        }
    }
    CpuResumeIntr(state);
    return frame;
}

static void frame_unwanted(void *frame) {
    in_state[(int)frame - 1] = FREE;
}

static void frame_came(void *frame) {
    int state;
    CpuSuspendIntr(&state);
    in_order[(int)frame - 1] = ++in_count;
    in_state[(int)frame - 1] = CAME;
    CpuResumeIntr(state);
    signal(wake);
}

static int next_to_send(void **payload) {
    if (!out_count) {
        return 0;
    }
    *payload = out_frames[out_first];
    return (int)out_length[out_first];
}

static void sent(void) {
    int state;
    CpuSuspendIntr(&state);
    if (out_count) {
        out_first = (out_first + 1) % FRAMES;
        --out_count;
    }
    CpuResumeIntr(state);
}

static const struct NetManNetProtStack stack = {link_up, link_down, frame_for, frame_unwanted, frame_came, next_to_send,
                                                sent,    0,         0};

// --- What net.c calls

unsigned char *net_frame_to_send(void) {
    return out_count < FRAMES ? out_frames[(out_first + out_count) % FRAMES] : 0;
}

void net_send(unsigned char *frame, unsigned length) {
    int state;
    if (quiet) {
        return;
    }
    for (; length < 60; ++length) { // The least a frame is
        frame[length] = 0;
    }
    CpuSuspendIntr(&state);
    out_length[(out_first + out_count) % FRAMES] = length;
    ++out_count;
    CpuResumeIntr(state);
    NetManNetIFXmit();
}

void net_changed(void) {
    SignalSema(readable);
    SignalSema(writable);
    SignalSema(connected);
}

// --- Its threads

static void who(void) {
    NetManIoctl(NETMAN_NETIF_IOCTL_ETH_GET_MAC, 0, 0, mac, sizeof mac);
    net_is(mac, address, port);
}

static void worker(void *unused) {
    (void)unused;
    for (;;) {
        WaitSema(wake);
        WaitSema(lock);
        if (link_came_up) {
            link_came_up = 0;
            who();
            net_announce();
        }
        if (quiet && speaks_at && (int)(ticks - speaks_at) >= 0) {
            quiet = 0;
            who();
            net_announce();
        }
        for (;;) { // The frames that came, in the order they came
            int i, first = -1;
            for (i = 0; i < FRAMES; ++i) {
                if (in_state[i] == CAME && (first < 0 || (int)(in_order[i] - in_order[first]) < 0)) {
                    first = i;
                }
            }
            if (first < 0) {
                break;
            }
            if (!quiet) {
                net_frame(in_frames[first], in_length[first]);
            }
            in_state[first] = FREE;
        }
        net_time(ticks * TICK);
        SignalSema(lock);
    }
}

static void clock(void *unused) {
    (void)unused;
    for (;;) {
        DelayThread(TICK * 1000);
        ++ticks;
        SignalSema(wake);
    }
}

static int start_thread(void (*entry)(void *), int priority, int stack_size) {
    iop_thread_t thread;
    int id;
    thread.attr = TH_C, thread.option = 0, thread.thread = entry, thread.stacksize = stack_size,
    thread.priority = priority;
    id = CreateThread(&thread);
    return id < 0 ? id : StartThread(id, 0);
}

// --- What ps2mcp.irx calls, by ps2ip's names

int lwip_socket(int domain, int type, int protocol) {
    (void)domain, (void)type, (void)protocol;
    return LISTENER;
}

// The address is a sockaddr_in's: the port is its third and fourth bytes
int lwip_bind(int socket, const unsigned char *to, int size) {
    if (socket != LISTENER || size < 4) {
        return -1;
    }
    WaitSema(lock);
    port = (unsigned short)(to[2] << 8 | to[3]);
    who();
    SignalSema(lock);
    return 0;
}

int lwip_listen(int socket, int waiting) {
    (void)waiting;
    return socket == LISTENER ? 0 : -1;
}

int lwip_accept(int socket, void *from, void *size) {
    (void)from, (void)size;
    if (socket != LISTENER) {
        return -1;
    }
    for (;;) {
        WaitSema(lock);
        if (net_open() && !accepted) {
            accepted = 1;
            SignalSema(lock);
            return CONNECTION;
        }
        SignalSema(lock);
        WaitSema(connected);
    }
}

int lwip_recv(int socket, void *to, int size, unsigned flags) {
    (void)flags;
    if (socket != CONNECTION || size <= 0) {
        return -1;
    }
    for (;;) {
        int got, over, lost;
        WaitSema(lock);
        got = accepted ? (int)net_take(to, (unsigned)size) : 0;
        over = !accepted || !net_open() || net_ended();
        lost = !accepted || net_lost();
        SignalSema(lock);
        if (got) {
            return got;
        }
        if (over) {
            return lost ? -1 : 0;
        }
        WaitSema(readable);
    }
}

int lwip_send(int socket, const void *from, int size, unsigned flags) {
    int done = 0;
    (void)flags;
    if (socket != CONNECTION || size < 0) {
        return -1;
    }
    while (done < size) {
        int some, can;
        WaitSema(lock);
        can = accepted && net_takes();
        some = can ? (int)net_give((const char *)from + done, (unsigned)(size - done)) : 0;
        SignalSema(lock);
        if (!can) {
            return -1;
        }
        done += some;
        if (!some) {
            WaitSema(writable);
        }
    }
    return done;
}

int lwip_close(int socket) {
    if (socket == CONNECTION) {
        WaitSema(lock);
        if (accepted) {
            net_hang_up();
            accepted = 0;
        }
        SignalSema(lock);
        SignalSema(readable); // Whoever waits on it finds it gone
        SignalSema(writable);
    }
    return 0;
}

int lwip_setsockopt(int socket, int level, int name, const void *value, int size) {
    (void)socket, (void)level, (void)name, (void)value, (void)size;
    return 0;
}

// PS2SDK's t_ip_info: the interface's name in four bytes, then the address, the netmask
// and the gateway as they go on the wire, two words for DHCP, and the hardware's address
struct Config {
    char name[4];
    unsigned char address[4], netmask[4], gateway[4];
    unsigned dhcp_enabled, dhcp_status;
    unsigned char mac[8];
};

int ps2ip_getconfig(char *name, struct Config *config) {
    int i;
    (void)name;
    WaitSema(lock);
    who();
    config->name[0] = 's', config->name[1] = 'm', config->name[2] = '0', config->name[3] = 0;
    for (i = 0; i < 4; ++i) {
        config->address[i] = address[i], config->netmask[i] = netmask[i], config->gateway[i] = gateway[i];
    }
    config->dhcp_enabled = config->dhcp_status = 0;
    for (i = 0; i < 8; ++i) {
        config->mac[i] = i < 6 ? mac[i] : 0;
    }
    SignalSema(lock);
    return 1;
}

int ps2ip_setconfig(const struct Config *config) {
    int i;
    WaitSema(lock);
    for (i = 0; i < 4; ++i) {
        address[i] = config->address[i], netmask[i] = config->netmask[i], gateway[i] = config->gateway[i];
    }
    who();
    if (quiet && !speaks_at) {
        speaks_at = ticks + QUIET / TICK;
        speaks_at += !speaks_at; // 0 is for not yet given
    }
    net_announce();
    SignalSema(lock);
    return 1;
}

// A dotted address as the four bytes it is on the wire, which is how they're kept in a word
unsigned ipaddr_addr(const char *text) {
    unsigned char parts[4] = {0, 0, 0, 0};
    int part = 0;
    for (; *text && part < 4; ++text) {
        if (*text == '.') {
            ++part;
        } else if (*text >= '0' && *text <= '9') {
            parts[part] = (unsigned char)(parts[part] * 10 + (*text - '0'));
        } else {
            return 0xFFFFFFFF;
        }
    }
    return (unsigned)parts[0] | (unsigned)parts[1] << 8 | (unsigned)parts[2] << 16 | (unsigned)parts[3] << 24;
}

// What ps2ip has at a number ps2mcp.irx doesn't use
int net_has_not(void) {
    return -1;
}

int _start(int argc, char **argv) {
    (void)argc, (void)argv;
    net_start();
    lock = semaphore(1), wake = semaphore(0), readable = semaphore(0), writable = semaphore(0),
    connected = semaphore(0);
    if (lock < 0 || wake < 0 || readable < 0 || writable < 0 || connected < 0 ||
        RegisterLibraryEntries(&_exp_ps2ip) != 0) {
        return MODULE_NO_RESIDENT_END; // The real ps2ip is there, or there's no room
    }
    if (start_thread(worker, 0x28, 0x1000) < 0 || start_thread(clock, 0x28, 0x400) < 0 ||
        NetManRegisterNetworkStack(&stack) != 0) {
        ReleaseLibraryEntries(&_exp_ps2ip);
        return MODULE_NO_RESIDENT_END;
    }
    return MODULE_RESIDENT_END;
}
