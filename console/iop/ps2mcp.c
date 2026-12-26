// ps2mcp.irx: the module resident on the IOP. It holds the network's end of the link and
// answers the wire protocol (docs/protocol.md), one host at a time.
//
// It answers HELLO, PING, READ and WRITE in the IOP's address space, and RUN, for a module on
// the IOP or a program on the EE. It gives the IOP two devices: host:, whose files are the
// host's, asked for over the link, and tty:, whose writes go to the host as TTY events, so
// what any program prints is seen there. A third, ps2mcp:, is how the loader on the EE tells
// this module things.
//
// An access that raises an exception (an address error, a bus error) is caught and answered
// with FAULT. PS2SDK's ioptrap.irx, loaded before this, hands the exception to on_fault, which
// sends the thread to a landing that jumps back to where the access was started from.
//
// Its arguments are the console's address, netmask and gateway, as dotted numbers, and then
// the address, in hexadecimal, of the buffer on the EE the loader takes a program's arguments
// in.
//
// Threads: the listener reads every frame from the link, answers what's quick itself, and
// hands a reply to a host: request to the thread waiting for it. The runner does RUN, which
// can't be done on the listener: loading a program reads host: files, whose replies the
// listener has to be free to read. The talker sends what tty: has been given.
//
// Built with -DGAME it's the module for a game's IOP, where most games leave under 200 KB
// (docs/games.md): a quarter of the payload, so its three buffers are 4 KB each, no RUN and
// no host: or ps2mcp: device, which a game that's running has no use for, and so no
// runner, and smaller stacks. The rest is as it is: memory on both sides, the controller,
// sequences, and what the game prints.

#include <cdvdman.h>
#include <dev9.h>
#include <intrman.h>
#include <ioman.h>
#include <ioptrap.h>
#include <irx.h>
#include <kerr.h>
#include <loadcore.h>
#include <modload.h>
#ifndef GAME
#include <netman.h>
#endif
#include <ps2ip.h>
#include <setjmp.h>
#include <sifcmd.h>
#include <sifman.h>
#include <sio2man.h>
#include <timrman.h>
#include <stdio.h>
#include <sysclib.h>
#include <sysmem.h>
#include <thbase.h>
#include <thsemap.h>

#include "protocol.h"

#define MODNAME "ps2mcp"
#define VERSION P2MC_STUB_VERSION
IRX_ID(MODNAME, 1, 0);

// The most payload a frame carries either way. The host is told, and asks for no more.
#ifdef GAME
#define MAX_PAYLOAD 4096
#define TTY_RING 1024
#else
#define MAX_PAYLOAD 16384
#define TTY_RING 4096
#endif
#define FILE_CHUNK 8192
#define RUN_MAX 512

static unsigned char request[MAX_PAYLOAD] __attribute__((aligned(4)));

// A reply's payload: the status, then the body.
struct reply {
    int status;
    unsigned char body[MAX_PAYLOAD - 4];
};
static struct reply reply __attribute__((aligned(4)));

static char addresses[3][16];
static int link = -1; // the socket a host is on, or -1
static int send_lock;

// ---------------------------------------------------------------------------------------
// The link.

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

// ---------------------------------------------------------------------------------------
// Memory, with faults caught.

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

// ---------------------------------------------------------------------------------------
// tty: what's written to the console goes to the host. A write only puts bytes in a ring, so
// it can come from any thread, or from an interrupt; the talker sends them.

static char tty_ring[TTY_RING];
static volatile unsigned int tty_in, tty_out;
static int tty_sema;
// Set while the loader is loading a program for a RUN: what the console's own modules print
// of that, the file opened and the ELF read, is nothing of the program's and isn't sent.
static volatile int tty_muted;

static int tty_write(iop_file_t *file, void *data, int size) {
    int state, i;
    (void)file;
    if (guarded || tty_muted)
        return size; // ioptrap's account of a fault that's being caught, or a program being loaded
    // The loader, back from a program, opens the module's own device, and the console's
    // file module says so in two lines: nothing of the program's either.
    {
        static int own_open;
        if (size >= 17 && !memcmp(data, "open name ps2mcp:", 17)) {
            own_open = 1;
            return size;
        }
        if (own_open && size >= 10 && !memcmp(data, "open fd = ", 10)) {
            own_open = 0;
            return size;
        }
    }
    CpuSuspendIntr(&state);
    for (i = 0; i < size && tty_in - tty_out < TTY_RING; i++)
        tty_ring[tty_in++ % TTY_RING] = ((char *)data)[i];
    CpuResumeIntr(state);
    if (QueryIntrContext())
        iSignalSema(tty_sema);
    else
        SignalSema(tty_sema);
    return size;
}

static void talker(void *unused) {
    static struct {
        unsigned int source;
        char text[1024];
    } event;
    (void)unused;
    for (;;) {
        WaitSema(tty_sema);
        while (link >= 0 && tty_in != tty_out) {
            int state, size = 0;
            CpuSuspendIntr(&state);
            while (tty_in != tty_out && size < (int)sizeof(event.text))
                event.text[size++] = tty_ring[tty_out++ % TTY_RING];
            CpuResumeIntr(state);
            event.source = 0;
            if (send_frame(P2MC_TTY, P2MC_FLAG_EVENT, 0, &event, 4 + size, NULL, 0) < 0)
                break;
        }
    }
}

static int device_ok() {
    return 0;
}

static int device_no() {
    return -1;
}

static iop_device_ops_t tty_ops = {
    (void *)device_ok, (void *)device_ok, (void *)device_no, (void *)device_ok, (void *)device_ok, (void *)device_no,
    tty_write,         (void *)device_no, (void *)device_no, (void *)device_no, (void *)device_no, (void *)device_no,
    (void *)device_no, (void *)device_no, (void *)device_no, (void *)device_no, (void *)device_no,
};

static iop_device_t tty_device = {"tty", IOP_DT_CHAR | IOP_DT_CONS, 1, "ps2mcp's console", &tty_ops};

// ---------------------------------------------------------------------------------------
// host: the host's files.

static int host_open(iop_file_t *file, const char *name, int flags) {
    // The IOP's flags: 1 to read, 2 to write, 0x100 to append, 0x200 to create, 0x400 to empty.
    unsigned int ours = (flags & 3) | (flags & 0x100 ? 4 : 0) | (flags & 0x200 ? 8 : 0) | (flags & 0x400 ? 16 : 0);
    int fd;
    int result = host_call(P2MC_FILE_OPEN, &ours, 4, name, strlen(name) + 1, &fd, 4);
    if (result != 4)
        return result == P2MC_NOT_FOUND ? -2 : -5; // ENOENT, EIO
    file->privdata = (void *)fd;
    return 0;
}

static int host_close(iop_file_t *file) {
    int fd = (int)file->privdata;
    return host_call(P2MC_FILE_CLOSE, &fd, 4, NULL, 0, NULL, 0) < 0 ? -5 : 0;
}

static int host_read(iop_file_t *file, void *to, int size) {
    int done = 0;
    while (done < size) {
        int head[2], got;
        head[0] = (int)file->privdata;
        head[1] = size - done < FILE_CHUNK ? size - done : FILE_CHUNK;
        got = host_call(P2MC_FILE_READ, head, 8, NULL, 0, (char *)to + done, head[1]);
        if (got < 0)
            return -5;
        done += got;
        if (got < head[1])
            break;
    }
    return done;
}

static int host_write(iop_file_t *file, void *from, int size) {
    int done = 0;
    while (done < size) {
        int fd = (int)file->privdata, written;
        int some = size - done < FILE_CHUNK ? size - done : FILE_CHUNK;
        if (host_call(P2MC_FILE_WRITE, &fd, 4, (char *)from + done, some, &written, 4) != 4)
            return -5;
        done += written;
        if (written < some)
            break;
    }
    return done;
}

static int host_lseek(iop_file_t *file, int offset, int whence) {
    int head[3], position;
    head[0] = (int)file->privdata;
    head[1] = offset;
    head[2] = whence;
    if (host_call(P2MC_FILE_SEEK, head, 12, NULL, 0, &position, 4) != 4)
        return -5;
    return position;
}

static iop_device_ops_t host_ops = {
    (void *)device_ok, (void *)device_ok, (void *)device_no, host_open,         host_close,        host_read,
    host_write,        host_lseek,        (void *)device_no, (void *)device_no, (void *)device_no, (void *)device_no,
    (void *)device_no, (void *)device_no, (void *)device_no, (void *)device_no, (void *)device_no,
};

static iop_device_t host_device = {"host", IOP_DT_FS, 1, "the host's files", &host_ops};

// ---------------------------------------------------------------------------------------
// ps2mcp: what the loader on the EE writes to this module. A write is a record: a word saying
// what it is, and then what it has to say.

#define RECORD_STARTED 1 // a status: the program asked for was started, or why not
#define RECORD_ENDED 2   // the loader is back from a program, and how the program ended
#define RECORD_CONSOLE 3 // what the loader found of the EE and the GS
#define ENDED_EXITED 1
#define ENDED_CRASHED 2
#define ENDED_STOPPED 3

// The bits of the SIF's SMFLG register the loader's resident looks at, sixty times a second.
#define FLAG_STOP 0x100
#define FLAG_RESET 0x200
#define FLAG_REBOOT 0x800
#define FLAG_REQUEST 0x400
#define FLAG_HOST 0x1000 // a host has said hello: for the part's watch on that beside a game, and the resident's count
#define FLAG_BEAT 0x8000 // the beat, once a second, that says this module's threads are being run

struct ended {
    int record, kind, code;
    unsigned int cause, epc, bad_address, status;
    unsigned int registers[32][4];
};

static int exec_done;
static volatile int exec_status;
static volatile int ee_idle;      // the loader is there, waiting to be given a program
static volatile int reset_wanted; // 1 a RESET, 2 one that's a reboot
static volatile int run_busy;     // a RUN is with the runner, unanswered

// The loader is back. The host is told how the program ended, after the last of what it
// printed, unless it was the host that stopped it.
static void program_ended(const struct ended *ended, int size) {
    static struct {
        unsigned int processor, cause, epc, bad_address, status;
    } exception;
    int i;

    // A program can be over before the runner has said it started: the host hears that first.
    for (i = 0; i < 100 && run_busy; i++)
        DelayThread(10000);
    for (i = 0; i < 50 && link >= 0 && tty_in != tty_out; i++)
        DelayThread(10000);
    if (ended->kind == ENDED_EXITED) {
        send_frame(P2MC_EXIT, P2MC_FLAG_EVENT, 0, &ended->code, 4, NULL, 0);
    } else if (ended->kind == ENDED_CRASHED && size >= (int)sizeof(*ended)) {
        exception.processor = P2MC_SPACE_EE;
        exception.cause = ended->cause;
        exception.epc = ended->epc;
        exception.bad_address = ended->bad_address;
        exception.status = ended->status;
        send_frame(P2MC_EXCEPTION, P2MC_FLAG_EVENT, 0, &exception, sizeof(exception), ended->registers,
                   sizeof(ended->registers));
    }
    ee_idle = 1;
}

// What the loader says of the EE's side: its PRId, its FPU's FCR0, and the GS's revision and ID.
static unsigned int ee_says[4];

static int control_write(iop_file_t *file, void *data, int size) {
    static struct ended ended;
    int words[2];
    (void)file;
    if (size >= 8) {
        memcpy(words, data, 8);
        if (words[0] == RECORD_STARTED) {
            exec_status = words[1];
            if (exec_status == P2MC_OK)
                ee_idle = 0; // the program has the EE now
            SignalSema(exec_done);
        } else if (words[0] == RECORD_CONSOLE && size >= 20) {
            memcpy(ee_says, (int *)data + 1, sizeof(ee_says));
        } else if (words[0] == RECORD_ENDED && size >= 12) {
            memset(&ended, 0, sizeof(ended));
            memcpy(&ended, data, size < (int)sizeof(ended) ? size : (int)sizeof(ended));
            program_ended(&ended, size);
        }
    }
    return size;
}

// STOP: the resident beside the program is asked to bring the loader back, and the loader
// says when it's there.
static int stop_program(void) {
    int i;
    if (ee_idle)
        return 0;
    sceSifSetSMFlag(FLAG_STOP);
    for (i = 0; i < 300 && !ee_idle; i++)
        DelayThread(10000);
    return ee_idle ? 0 : P2MC_TIMEOUT;
}

// What console this is. The model and the drive controller's version are asked of the
// controller with its S commands, 0x17 and 0x03, as the console's own browser asks them: a
// controller too old to know its model answers with the top bit of its first byte set. The
// BIOS's version is the file rom0:ROMVER.
static struct p2mc_console console;

// How the loader found the expansion bay as it loaded the network's modules, in its words
static char bay[96];
// And what the part beside a game left when its watch for a host ran out before this start
static char watch[96];
// What the console last did by itself, in words, from the word a restart left the loader
// (console/ee/loader.c, leave_last; docs/supervision.md)
#ifdef GAME
static const char last[1] = ""; // not carried beside a game, whose IOP has little room
#else
static char last[160];
#endif

#ifdef GAME
#define beat_text() ""
#else
static const char *beat_text(void);
#endif

static void console_gather(void) {
    static int gathered;
    unsigned char in[16], out[16];
    int half, tries, fd;
    if (gathered)
        return;
    gathered = 1;
    memset(&console, 0, sizeof(console));
    for (half = 0; half < 2; half++) {
        memset(in, 0, sizeof(in));
        in[0] = half * 8;
        for (tries = 0; tries < 10; tries++) {
            memset(out, 0x80, sizeof(out));
            if (sceCdApplySCmd(0x17, in, 1, out))
                break;
            DelayThread(10000);
        }
        if (out[0] & 0x80) {
            console.model[0] = 0;
            break;
        }
        memcpy(console.model + half * 8, out + 1, 8);
    }
    console.model[16] = 0;
    memset(in, 0, sizeof(in));
    for (tries = 0; tries < 10; tries++) {
        memset(out, 0x80, sizeof(out));
        if (sceCdApplySCmd(0x03, in, 1, out))
            break;
        DelayThread(10000);
    }
    if (!(out[0] & 0x80))
        memcpy(console.drive, out, 4);
    fd = open("rom0:ROMVER", O_RDONLY);
    if (fd >= 0) {
        read(fd, console.romver, 14);
        close(fd);
    }
    for (tries = 0; tries < 15; tries++)
        if (console.romver[tries] < ' ')
            console.romver[tries] = 0;
}

// Set to 10 when a port is sent a controller's command and counted down by the watcher, a
// hundred times a second: not 0 while a padman has the port open.
static volatile unsigned char pad_fresh[2];

static int control_read(iop_file_t *file, void *data, int size) {
    (void)file;
    console_gather();
    console.pads = (pad_fresh[0] ? 1 : 0) | (pad_fresh[1] ? 2 : 0);
    if (size > (int)sizeof(console))
        size = sizeof(console);
    memcpy(data, &console, size);
    return size;
}

static iop_device_ops_t control_ops = {
    (void *)device_ok, (void *)device_ok, (void *)device_no, (void *)device_ok, (void *)device_ok, control_read,
    control_write,     (void *)device_no, (void *)device_no, (void *)device_no, (void *)device_no, (void *)device_no,
    (void *)device_no, (void *)device_no, (void *)device_no, (void *)device_no, (void *)device_no,
};

static iop_device_t control_device = {"ps2mcp", IOP_DT_CHAR, 1, "the loader's word", &control_ops};

// ---------------------------------------------------------------------------------------
// RUN.

// The command the loader on the EE takes a program to start by, with the program's arguments
// sent along to its buffer.
#define SIF_EXEC 20

static int run_sema;
static unsigned int run_id;
static int run_size;
static unsigned char run_request[RUN_MAX] __attribute__((aligned(16)));
static void *ee_buffer;

// Loads and starts a module on the IOP. The body is its number and what its start returned.
static int run_module(const char *arguments, int size, int *body) {
    int path_size = strlen(arguments) + 1;
    int result = 0;
    int id = LoadStartModule(arguments, size - path_size, arguments + path_size, &result);
    if (id == KE_NOFILE)
        return P2MC_NOT_FOUND;
    if (id == KE_ILLEGAL_OBJECT)
        return P2MC_BAD_REQUEST;
    if (id < 0)
        return P2MC_IO;
    body[0] = id;
    body[1] = result;
    return 8;
}

// Has the loader on the EE load and start a program, and waits to hear that it did.
static int run_program(void) {
    static struct {
        SifCmdHeader_t header;
        int size;
        int unused[3];
    } command __attribute__((aligned(16)));

    if (!ee_idle || !ee_buffer)
        return P2MC_BUSY;
    command.size = run_size;
    tty_muted = 1;
    sceSifSendCmd(SIF_EXEC, &command, sizeof(command), run_request, ee_buffer, RUN_MAX);
    WaitSema(exec_done);
    tty_muted = 0;
    return exec_status;
}

static void runner(void *unused) {
    static struct {
        int status;
        int body[2];
    } answer;
    (void)unused;
    for (;;) {
        int result, argc, size;
        const char *arguments;

        WaitSema(run_sema);
        argc = run_request[2] | run_request[3] << 8;
        arguments = (const char *)run_request + 4;
        size = run_size - 4;
        if (size < 2 || argc < 1 || arguments[size - 1] != 0)
            result = P2MC_BAD_REQUEST;
        else if (run_request[0] == P2MC_SPACE_IOP)
            result = run_module(arguments, size, answer.body);
        else if (run_request[0] == P2MC_SPACE_EE)
            result = run_program();
        else
            result = P2MC_BAD_REQUEST;
        answer.status = result < 0 ? result : P2MC_OK;
        send_frame(P2MC_RUN, P2MC_FLAG_REPLY, run_id, &answer, 4 + (result > 0 ? result : 0), NULL, 0);
        run_busy = 0;
    }
}

// ---------------------------------------------------------------------------------------
// The listener.

// Answers a request into reply.body. Returns the body's length, or a status below zero.
// ---------------------------------------------------------------------------------------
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

#define EE_READ 0
#define EE_WRITE 1
#define EE_DISPLAY 4  // the answer is the display's registers as the program has written them
#define EE_DEBUG 5    // the debugger's: the memory header's address is what to do, its count an argument
#define EE_CAPTURE 3  // the data is the rectangle of the GS's memory wanted; the answer is where it was put
#define EE_QUIET 6    // the memory header's count is the seconds of silence to let be
#define EE_SEQUENCE 2 // the data is a SEQUENCE's payload, and the answer's a body whatever the status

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
#define FLAG_TAKEN 0x4000 // of MSFLG: the EE has reached what was written over its vectors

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

// ---------------------------------------------------------------------------------------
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

// The controller. A program reads one through the IOP's sio2man, whose transfer function is
// given a list of commands, each for a port, and the bytes to send for them, and gives back
// the bytes that came. The module puts a function of its own in that one's place, in
// sio2man's table of exports and in the jumps of whatever was already linked to it. Its
// function has the real one make the transfer, and then, for a port the host has put a
// controller in, writes over what came with what a DualShock 2 would have said, and takes
// the command out of those the transfer says failed. So padman, the console's or a
// program's own, finds a controller there, whatever is in the port.
//
// sio2man is a program's to load: the watcher looks for it every hundredth of a second,
// and a request for the controller does too.

struct pad {
    unsigned char plugged;
    unsigned char analog;   // the mode: its sticks are given too
    unsigned char pressure; // and how hard each button is pressed
    unsigned char config;   // in the mode commands are given in
    unsigned short buttons; // a bit for each that's down
    unsigned char sticks[4];
    unsigned char motors[6];
    unsigned int polls; // times it's been asked what's pressed, plugged or not
};

static struct pad pads[2] = {{.sticks = {0x80, 0x80, 0x80, 0x80}}, {.sticks = {0x80, 0x80, 0x80, 0x80}}};
static int pad_hooked = 0; // a sio2man has the module's function in it

static void pad_set(const struct p2mc_pad *wanted) {
    struct pad *pad = &pads[wanted->port];
    int state;
    CpuSuspendIntr(&state);
    if (wanted->plugged && !pad->plugged) {
        // As one just plugged in: digital, until it's told otherwise.
        pad->analog = pad->pressure = pad->config = 0;
        memset(pad->motors, 0xff, sizeof(pad->motors));
    }
    pad->plugged = wanted->plugged;
    pad->buttons = wanted->buttons;
    memcpy(pad->sticks, wanted->sticks, 4);
    CpuResumeIntr(state);
}

// What a DualShock 2 answers a command with.
static void pad_answer(struct pad *pad, const unsigned char *in, int in_length, unsigned char *out, int out_length) {
    // The order the pressures come in, as bits of the buttons.
    static const unsigned char pressures[12] = {5, 7, 4, 6, 12, 13, 14, 15, 10, 11, 8, 9};
    unsigned char said[32], *data = said + 3;
    int command = in_length > 1 ? in[1] : 0, argument = in_length > 3 ? in[3] : 0, i;

    memset(said, 0, sizeof(said));
    said[0] = 0xff;
    said[1] = pad->config ? 0xf3 : pad->analog ? pad->pressure ? 0x79 : 0x73 : 0x41;
    said[2] = 0x5a;
    switch (command) {
    case 0x42: // what's pressed
    case 0x43: // the same, and into or out of the mode for commands
        if (command == 0x42)
            pad->polls++;
        if (command == 0x42 || !pad->config) {
            data[0] = ~pad->buttons;
            data[1] = ~pad->buttons >> 8;
            if (pad->analog || pad->config)
                memcpy(data + 2, pad->sticks, 4);
            if (pad->pressure || pad->config)
                for (i = 0; i < 12; i++)
                    data[6 + i] = pad->buttons >> pressures[i] & 1 ? 0xff : 0;
        }
        if (command == 0x43)
            pad->config = argument == 1;
        break;
    case 0x40:
        data[2] = 0x02, data[5] = 0x5a;
        break;
    case 0x41: // which buttons it has pressures for
        if (pad->analog)
            data[0] = data[1] = 0xff, data[2] = 0x03, data[5] = 0x5a;
        break;
    case 0x44: // the mode set
        pad->analog = argument == 1;
        pad->pressure = 0;
        break;
    case 0x45: // what it is: a DualShock 2
        data[0] = 0x03, data[1] = 0x02, data[2] = pad->analog, data[3] = 0x02, data[4] = 0x01;
        break;
    case 0x46:
        data[2] = 0x01;
        if (argument == 0)
            data[3] = 0x02, data[5] = 0x0a;
        else
            data[3] = 0x01, data[4] = 0x01, data[5] = 0x14;
        break;
    case 0x47:
        data[2] = 0x02, data[4] = 0x01;
        break;
    case 0x4c:
        data[3] = argument == 0 ? 0x04 : 0x07;
        break;
    case 0x4d: // its motors, which it hasn't
        memcpy(data, pad->motors, 6);
        for (i = 0; i < 6 && 3 + i < in_length; i++)
            pad->motors[i] = in[3 + i];
        break;
    case 0x4f: // the pressures asked for
        data[5] = 0x5a;
        pad->pressure = pad->analog;
        break;
    }
    for (i = 0; i < out_length; i++)
        out[i] = i < (int)sizeof(said) ? said[i] : 0;
}

static int pad_transfer(int (*real)(sio2_transfer_data_t *), sio2_transfer_data_t *transfer) {
    int result = real(transfer), i, answered = 0;
    unsigned char *in = transfer->in, *out = transfer->out;

    for (i = 0; i < 16 && transfer->regdata[i]; i++) {
        unsigned int command = transfer->regdata[i], port = command & 3;
        int in_length = command >> 8 & 0x1ff, out_length = command >> 18 & 0x1ff;
        if (in + in_length > transfer->in + transfer->in_size || out + out_length > transfer->out + transfer->out_size)
            break;
        if (port < 2 && in_length > 1 && in[0] == 0x01) {
            pad_fresh[port] = 10;
            if (pads[port].plugged) {
                pad_answer(&pads[port], in, in_length, out, out_length);
                transfer->stat6c &= ~(0x10000u << i);
                answered = 1;
            } else if (in[1] == 0x42)
                pads[port].polls++;
        }
        in += in_length;
        out += out_length;
    }
    // With none of its commands failed, the transfer is as one that went well.
    if (answered && !(transfer->stat6c & 0xffff0000))
        transfer->stat6c = (transfer->stat6c & ~0xe000u) | 0x1100;
    return result;
}

static int (*sio2_real[2])(sio2_transfer_data_t *);

static int pad_transfer_first(sio2_transfer_data_t *transfer) {
    return pad_transfer(sio2_real[0], transfer);
}

static int pad_transfer_second(sio2_transfer_data_t *transfer) {
    return pad_transfer(sio2_real[1], transfer);
}

// Puts a function in the place of a library's export, for those yet to link to it and those
// that have.
static void *export_replace(iop_library_t *library, int ordinal, void *with) {
    void *was = library->exports[ordinal];
    struct irx_import_table *table;
    library->exports[ordinal] = with;
    for (table = library->caller; table; table = table->next) {
        struct irx_import_stub *stub = (struct irx_import_stub *)table->stubs;
        for (; stub->jump || stub->fno || stub->ori_zero; stub++)
            if (stub->fno == ordinal && stub->ori_zero == 0x2400)
                stub->jump = 0x08000000 | ((unsigned int)with >> 2 & 0x03ffffff);
    }
    return was;
}

// Looks for a sio2man that hasn't the module's function in it, and puts it there.
static void pad_hook(void) {
    iop_library_t *library;
    int state, changed = 0;

    CpuSuspendIntr(&state);
    for (library = GetLoadcoreInternalData()->let_next; library; library = library->prev) {
        if (memcmp(library->name, "sio2man", 8))
            continue;
        if (library->exports[25] != (void *)pad_transfer_first) {
            sio2_real[0] = export_replace(library, 25, pad_transfer_first);
            changed = 1;
        }
        // From its version 1.2 there's a second, which the later padman uses.
        if (library->version >= 0x102 && library->exports[51] != (void *)pad_transfer_second) {
            sio2_real[1] = export_replace(library, 51, pad_transfer_second);
            changed = 1;
        }
        pad_hooked = 1;
        break;
    }
    if (!library)
        pad_hooked = 0;
    CpuResumeIntr(state);
    if (changed) {
        FlushIcache();
        FlushDcache();
    }
}

static int answer(int type, int length) {
    switch (type) {
    case P2MC_HELLO: {
        unsigned int *words = (unsigned int *)reply.body;
        if (length < 4)
            return P2MC_BAD_REQUEST;
        words[0] = P2MC_VERSION_MAJOR | P2MC_VERSION_MINOR << 16;
        words[1] = P2MC_KIND_CONSOLE;
        // Beside a game the EE's side is the part that stays, which reads and writes memory
        // and does nothing else yet
#ifdef GAME
        words[2] =
            (ee_memory ? P2MC_CAP_MEMORY_EE | P2MC_CAP_DEBUG | P2MC_CAP_REBOOT : 0) | P2MC_CAP_PAD |
            P2MC_CAP_MEMORY_IOP | P2MC_CAP_LIVE |
#else
        words[2] =
            (ee_memory ? P2MC_CAP_MEMORY_EE | P2MC_CAP_SEQUENCE | P2MC_CAP_CALL | P2MC_CAP_SCREENSHOT |
                             P2MC_CAP_DISPLAY | P2MC_CAP_DEBUG
                       : 0) |
            P2MC_CAP_PAD | P2MC_CAP_MEMORY_IOP | P2MC_CAP_LIVE |
#endif
#ifndef GAME
            P2MC_CAP_RUN_IOP | P2MC_CAP_RUN_EE | P2MC_CAP_HOST_FILES |
#endif
            P2MC_CAP_RESET |
            (ee_buffer ? P2MC_CAP_HAND_OVER | P2MC_CAP_REBOOT | P2MC_CAP_GAME | P2MC_CAP_WATCHDOG | P2MC_CAP_QUIET
                       : 0) |
            (sequence_clock ? P2MC_CAP_SEQUENCE_IOP : 0);
        words[3] = 0;
        // The part that stays beside a game starts the console again if no host comes in the
        // time it was given, and the loader's resident counts what it does by itself with no
        // host between: one has come
        sceSifSetSMFlag(FLAG_HOST);
        console_gather();
        return 16 + sprintf((char *)reply.body + 16,
                            "stub=ps2mcp " VERSION "\niop_prid=0x%08x\niop_ram=%u\nmax_payload=%u\n"
                            "model=%s\nromver=%s\ndrive_controller=%d.%d.%d\n"
                            "ee_prid=0x%08x\nee_fcr0=0x%08x\ngs_revision=0x%02x\ngs_id=0x%02x\n"
                            "iop_free=%u\niop_free_piece=%u\n%s%s%s%s%s%s%s%s%s%s%s"
#ifdef GAME
                            "mode=game\n" // beside a game, with what the part that stays does of the EE's side
#endif
                            ,
                            processor_id(), (unsigned int)QueryMemSize(), MAX_PAYLOAD, console.model, console.romver,
                            console.drive[0], console.drive[1], console.drive[2], ee_says[0], ee_says[1], ee_says[2],
                            ee_says[3], (unsigned int)QueryTotalFreeMemSize(), (unsigned int)QueryMaxFreeMemSize(),
#ifdef GAME
                            "program=running\n", // the game, which a halt holds
#else
                            ee_buffer && !ee_idle ? "program=running\n" : "",
#endif
                            bay[0] ? "bay=" : "", bay, bay[0] ? "\n" : "", watch[0] ? "watch=" : "", watch,
                            watch[0] ? "\n" : "", last[0] ? "last=" : "", last, last[0] ? "\n" : "", beat_text());
    }
#ifndef GAME
    case P2MC_QUIET: {
        // A silence is coming, and the resident on the EE, which watches for this module's
        // beat, is told how long to let it be
        struct p2mc_memory memory;
        int result;
        if (length < 4)
            return P2MC_BAD_REQUEST;
        memset(&memory, 0, sizeof(memory));
        memcpy(&memory.count, request, 4);
        result = ee_ask(EE_QUIET, &memory, NULL, 0, NULL, 2);
        return result < 0 ? result : 0;
    }
#endif
    case P2MC_PING:
        if (length > (int)sizeof(reply.body))
            return P2MC_BAD_REQUEST;
        memcpy(reply.body, request, length);
        return length;
    case P2MC_READ:
        if (length != sizeof(struct p2mc_memory))
            return P2MC_BAD_REQUEST;
        if (((struct p2mc_memory *)request)->space == P2MC_SPACE_EE)
            return ee_access((struct p2mc_memory *)request, NULL, 0, reply.body);
        return read_memory((struct p2mc_memory *)request, reply.body);
    case P2MC_WRITE:
        if (length < (int)sizeof(struct p2mc_memory))
            return P2MC_BAD_REQUEST;
        if (((struct p2mc_memory *)request)->space == P2MC_SPACE_EE)
            return ee_access((struct p2mc_memory *)request, request + sizeof(struct p2mc_memory),
                             length - sizeof(struct p2mc_memory), NULL);
        return write_memory((struct p2mc_memory *)request, request + sizeof(struct p2mc_memory),
                            length - sizeof(struct p2mc_memory));
    case P2MC_SEQUENCE:
        // The EE's, run by the resident there. A sequence gives up after 25 seconds itself.
        if (length < 8)
            return P2MC_BAD_REQUEST;
        if (request[0] == P2MC_SPACE_IOP)
            return iop_sequence(length);
        if (request[0] != P2MC_SPACE_EE)
            return P2MC_UNSUPPORTED;
        return ee_ask(EE_SEQUENCE, NULL, request, length, reply.body, 30);
    case P2MC_DISPLAY:
        return ee_ask(EE_DISPLAY, NULL, NULL, 0, reply.body, 1);
    case P2MC_DEBUG: {
        // What to do and an argument, then any data: all of it the loader's to make sense of.
        struct p2mc_memory memory;
        unsigned int words[2];
        if (length < 8)
            return P2MC_BAD_REQUEST;
        memcpy(words, request, 8);
        memset(&memory, 0, sizeof(memory));
        memory.address = words[0];
        memory.count = words[1];
        return ee_ask(EE_DEBUG, &memory, length > 8 ? (unsigned char *)request + 8 : NULL, length - 8, reply.body, 1);
    }
    case P2MC_PAD: {
        struct p2mc_pad *wanted = (struct p2mc_pad *)request;
        unsigned int *words = (unsigned int *)reply.body;
        if (length < (int)sizeof(*wanted) || wanted->port > 1)
            return P2MC_BAD_REQUEST;
        pad_set(wanted);
        pad_hook();
        words[0] = pad_hooked;
        words[1] = pads[wanted->port].polls;
        return 8;
    }
    case P2MC_STOP:
        return stop_program();
    case P2MC_RESET:
#ifdef GAME
        if (!ee_memory)
            return P2MC_UNSUPPORTED;
#else
        if (!ee_buffer)
            return P2MC_UNSUPPORTED;
#endif
        {
            int mode = 0;
            if (length >= 4)
                memcpy(&mode, request, 4);
#ifdef GAME
            if (mode == P2MC_RESET_STUB)
                return P2MC_UNSUPPORTED; // beside a game there's no loader to start again: a reboot is the way back
#endif
            if (mode != P2MC_RESET_STUB && mode != P2MC_RESET_REBOOT)
                return P2MC_BAD_REQUEST;
#ifndef GAME
            if (!ee_answers()) {
                // The EE can't be asked. What the IOP can do alone is a restart from the ROM,
                // whichever was asked for, and the answer says so; or nothing, and it says that.
                int taken = P2MC_RESET_BY_IOP;
                if (!ee_rescue())
                    return P2MC_TIMEOUT;
                memcpy(reply.body, &taken, 4);
                reset_wanted = 3;
                return 4;
            }
#endif
            reset_wanted = mode == P2MC_RESET_REBOOT ? 2 : 1; // once it's been answered
        }
        return 0;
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
        if (header.flags & P2MC_FLAG_REPLY) {
            if (take_reply(sock, &header))
                return;
            continue;
        }
        if (header.length > MAX_PAYLOAD) {
            // Too much to hold: taken off the link and refused.
            if (discard(sock, header.length))
                return;
            result = P2MC_BAD_REQUEST;
        } else {
            if (receive(sock, request, header.length))
                return;
            if (header.flags & P2MC_FLAG_EVENT)
                continue;
            if (header.type == P2MC_RUN) {
                // The runner's, which answers it when it's done.
#ifdef GAME
                result = P2MC_UNSUPPORTED;
                if (0) {
#else
                if (run_busy) {
#endif
                    result = P2MC_BUSY;
                } else if (header.length < 5 || header.length > RUN_MAX) {
                    result = P2MC_BAD_REQUEST;
                } else {
                    run_busy = 1;
                    run_id = header.id;
                    run_size = header.length;
                    memset(run_request, 0, RUN_MAX);
                    memcpy(run_request, request, header.length);
                    SignalSema(run_sema);
                    continue;
                }
            } else if (header.type == P2MC_SCREENSHOT && ee_memory) {
                if (screenshot(sock, header.id, header.length))
                    return;
                continue;
            } else {
                failed_body = 0;
                result = answer(header.type, header.length);
                if (result < 0 && failed_body) {
                    // A sequence that failed part way: its status, and what it got to.
                    reply.status = result;
                    if (send_frame(header.type, P2MC_FLAG_REPLY, header.id, &reply, 4 + failed_body, NULL, 0))
                        return;
                    continue;
                }
            }
        }
        reply.status = result < 0 ? result : P2MC_OK;
        if (send_frame(header.type, P2MC_FLAG_REPLY, header.id, &reply, 4 + (result > 0 ? result : 0), NULL, 0))
            return;
        if (reset_wanted >= 2) {
            // A restart through the ROM doesn't touch the adapter as the console's button
            // does: it's left powered and running, and on an SCPH-70011 the bay's driver or
            // the Ethernet driver of the ps2mcp started next then failed to load (2026-12-22).
            // So the bay is shut down first, by its driver's own call, once the answer has
            // had a moment to leave: the next driver finds it as it is after the button.
            DelayThread(200000);
            Dev9CardStop();
        }
#ifndef GAME
        if (reset_wanted == 3) {
            // The EE is in what was written over its vectors, waiting for the IOP that this starts
            ReBootStart("rom0:UDNL rom0:EELOADCNF", 0);
            reset_wanted = 0;
        }
#endif
        if (reset_wanted) {
            // The resident on the EE starts the loader as it first started, which resets the
            // IOP and this module with it.
            sceSifSetSMFlag(reset_wanted == 2 ? FLAG_REBOOT : FLAG_RESET);
            reset_wanted = 0;
        }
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

// One host at a time. The listener takes every connection: the first is the server's, and
// one that comes while that's open is told it's busy, with a HELLO that's an event, and
// closed, where it used to wait unanswered for the first to go.
static int serve_sema, serve_sock;
static volatile int serving;

static void server(void *unused) {
    (void)unused;
    for (;;) {
        int sock;
        WaitSema(serve_sema);
        sock = serve_sock;
        link = sock;
        SignalSema(tty_sema); // what was printed while nobody was listening
        serve(sock);
        // Nothing is sent once the link is marked down, and nobody is mid-send when it closes.
        WaitSema(send_lock);
        link = -1;
        SignalSema(send_lock);
        abandon_call();
        lwip_close(sock);
        serving = 0;
    }
}

static void refuse(int sock) {
    static struct {
        struct p2mc_header header;
        int status;
    } busy;
    busy.header.magic = P2MC_MAGIC;
    busy.header.type = P2MC_HELLO;
    busy.header.flags = P2MC_FLAG_EVENT;
    busy.header.id = 0;
    busy.header.length = 4;
    busy.status = P2MC_BUSY;
    transmit(sock, &busy.header, sizeof(busy.header));
    transmit(sock, &busy.status, 4);
    DelayThread(100 * 1000); // it's on its way before the link closes
    lwip_close(sock);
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
        if (serving) {
            refuse(sock);
            continue;
        }
        serving = 1;
        serve_sock = sock;
        SignalSema(serve_sema);
    }
}

// A program that's held by the debugger says so with a bit of MSFLG, which the EE sets and
// the IOP clears. The host is told, and asks for the rest.
#define FLAG_HELD 0x100
// Beside a game, the part that stays is about to start the console again with no host to
// have asked (its watch for one): it says so with this bit of MSFLG, for the bay to be shut
// down as it is before a reboot a host asks for, and is told when that's done by FLAG_LEFT.
#define FLAG_LEAVING 0x200
#define FLAG_LEFT 0x2000

static void watcher(void *unused) {
    (void)unused;
    for (;;) {
        DelayThread(10000);
        pad_hook();
        if (pad_fresh[0])
            pad_fresh[0]--;
        if (pad_fresh[1])
            pad_fresh[1]--;
#ifdef GAME
        if (sceSifGetMSFlag() & FLAG_LEAVING) {
            sceSifSetMSFlag(FLAG_LEAVING);
            Dev9CardStop();
            sceSifSetSMFlag(FLAG_LEFT);
        }
#endif
        if (run_busy || !(sceSifGetMSFlag() & FLAG_HELD))
            continue; // a RUN is answered before anything is said of its program
        sceSifSetMSFlag(FLAG_HELD);
        send_frame(P2MC_HELD, P2MC_FLAG_EVENT, 0, NULL, 0, NULL, 0);
    }
}

#ifndef GAME
// The beat: a bit of SMFLG raised once a second, for the resident on the EE to see that this
// module's threads are being run (console/ee/loader.c). At a priority just under the
// listener's, so that it's kept waiting whenever the listener would be. How late the latest
// has been is kept, for the identity: what silences a console's ordinary work has.
static unsigned int beat_late; // milliseconds past the second, the most so far
static char beat_said[32];

// And the network (docs/supervision.md, stage 5). A module whose threads are run and whose
// network is gone is as far from a host as one that's starved, so where the beat would be
// raised another bit is, and the resident does as it does for no beat, and says which. What
// can be seen from here: the bay's power and the adapter's revision reading as they did when
// this module started, and the Ethernet driver's own account of its link. A network that's
// wrong further off isn't seen.
#define FLAG_NET 0x4000 // of SMFLG: 0x2000 is the game's module's, for having left
#define BAY(offset) (*(volatile unsigned short *)(0xbf801460 + (offset)))
#define ADAPTER(offset) (*(volatile unsigned short *)(0xb0000000 + (offset)))
static unsigned int bay_power, adapter_revision;

static void network_note(void) {
    bay_power = BAY(0x0c) & 0xff;
    adapter_revision = ADAPTER(0x02) & 0xff;
}

static int network_there(void) {
    if ((BAY(0x0c) & 0xffu) != bay_power || (ADAPTER(0x02) & 0xffu) != adapter_revision)
        return 0;
    return NetManIoctl(NETMAN_NETIF_IOCTL_GET_LINK_STATUS, NULL, 0, NULL, 0) == NETMAN_NETIF_ETH_LINK_STATE_UP;
}

static void beater(void *unused) {
    iop_sys_clock_t before, now;
    u32 s, us;

    (void)unused;
    GetSystemTime(&before);
    network_note();
    for (;;) {
        sceSifSetSMFlag(network_there() ? FLAG_BEAT : FLAG_NET);
        DelayThread(1000000);
        GetSystemTime(&now);
        before.lo = now.lo - before.lo;
        before.hi = 0;
        SysClock2USec(&before, &s, &us);
        if (s && (s - 1) * 1000 + us / 1000 > beat_late)
            beat_late = (s - 1) * 1000 + us / 1000;
        before = now;
    }
}
#endif

#ifndef GAME
static const char *beat_text(void) {
    sprintf(beat_said, "beat_late=%u\n", beat_late);
    return beat_said;
}
#endif

static int start_thread(void (*entry)(void *), int priority, int stack) {
    iop_thread_t thread;
    int id;
    thread.attr = TH_C;
    thread.option = 0;
    thread.thread = entry;
    thread.stacksize = stack;
    thread.priority = priority;
    id = CreateThread(&thread);
    return id < 0 || StartThread(id, NULL) < 0 ? -1 : 0;
}

// Puts the SPU2 on the bus. After a reset of the IOP its registers, at 0x1f900000, aren't
// there: an access is a bus error until a sound library sets the bus up for them, as
// PS2SDK's libsd does first thing with these six writes. Nothing of the SPU2 itself is
// touched, so it's as the reset left it, and reachable.
static void spu2_map(void) {
    *(volatile unsigned int *)0xbf801404 = 0xbf900000;
    *(volatile unsigned int *)0xbf80140c = 0xbf900800;
    *(volatile unsigned int *)0xbf8010f0 |= 0x80000;
    *(volatile unsigned int *)0xbf801570 |= 8;
    *(volatile unsigned int *)0xbf801014 = 0x200b31e1;
    *(volatile unsigned int *)0xbf801414 = 0x200b31e1;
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
    if (argc >= 5) {
        ee_buffer = (void *)strtoul(argv[4], NULL, 16);
        ee_idle = ee_buffer != NULL;
    }
    if (argc >= 6)
        ee_memory = (void *)strtoul(argv[5], NULL, 16);
    if (argc >= 7 && strlen(argv[6]) < sizeof(bay))
        memcpy(bay, argv[6], strlen(argv[6]) + 1);
    if (argc >= 8 && strlen(argv[7]) < sizeof(watch) && memcmp(argv[7], "-", 2))
        memcpy(watch, argv[7], strlen(argv[7]) + 1);
#ifndef GAME
    if (watch[0]) {
        static const char game[] =
            "no host said hello beside a game in the time given; the console was started again from its ROM";
        memcpy(last, game, sizeof(game));
    }
    if (argc >= 9) {
        static const char *const who[] = {"no beat from the IOP", "the EE didn't take what a host asked",
                                          "the network adapter had no link", "a host asked for it"};
        static const char *const done[] = {"nothing more is tried", "the IOP was started afresh",
                                           "the console was started again from its ROM",
                                           "the console was started again from its ROM, by the IOP"};
        static const char *const was[] = {"the loader was idle", "a program was running", "a module was starting",
                                          "a game was running"};
        const unsigned int word = strtoul(argv[8], NULL, 16);
        char *to = last + sprintf(last, "%s", who[word >> 21 & 3]);
        if ((word >> 21 & 3) != 3)
            to += sprintf(to, " for %u s", word >> 4 & 255);
        to += sprintf(to, " while %s; %s", was[word >> 17 & 3], done[word >> 19 & 3]);
        if (word >> 14 & 3)
            sprintf(to, " (%u)", word >> 14 & 3);
    }
#endif

    // Beside a game neither: a timer taken and set counting is one the game may be using
    // (Tekken 5's IOP answered nothing more once it was), no sequence is offered there to
    // time with it, and the SPU2 is on the bus as the game has put it.
#ifndef GAME
    sequence_setup();
    spu2_map();
#endif
    send_lock = semaphore(1);
    call_lock = semaphore(1);
    call_done = semaphore(0);
    tty_sema = semaphore(0);
    serve_sema = semaphore(0);
    run_sema = semaphore(0);
    exec_done = semaphore(0);

    set_exception_handler(EXCEPTION_AdEL, on_fault);
    set_exception_handler(EXCEPTION_AdES, on_fault);
    set_exception_handler(EXCEPTION_IBE, on_fault);
    set_exception_handler(EXCEPTION_DBE, on_fault);

    // The console: whatever had it lets go, and descriptors 0 and 1 are opened on ours.
    close(0);
    close(1);
    DelDrv("tty");
    AddDrv(&tty_device);
    open("tty00:", O_RDONLY);
    open("tty00:", O_WRONLY);
#ifdef GAME
    if (start_thread(listener, 0x40, 0x1000) < 0 || start_thread(server, 0x40, 0x2000) < 0 ||
        start_thread(talker, 0x44, 0x1000) < 0 || start_thread(watcher, 0x46, 0x800) < 0)
        return MODULE_NO_RESIDENT_END;
    return MODULE_RESIDENT_END;
#endif
    DelDrv("host");
    AddDrv(&host_device);
    AddDrv(&control_device);

    if (start_thread(listener, 0x40, 0x2000) < 0 || start_thread(server, 0x40, 0x2000) < 0 ||
        start_thread(runner, 0x48, 0x4000) < 0 || start_thread(talker, 0x44, 0x1000) < 0 ||
        start_thread(watcher, 0x46, 0x1000) < 0)
        return MODULE_NO_RESIDENT_END;
#ifndef GAME
    if (start_thread(beater, 0x41, 0x800) < 0)
        return MODULE_NO_RESIDENT_END;
#endif
    return MODULE_RESIDENT_END;
}
