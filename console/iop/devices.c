// The module's three devices: tty, for what's printed; host:, for the host's files; and ps2mcp:,
// which the loader on the EE writes its records to.
//
// A piece of the module: ps2mcp.c includes it where it stood, and it's built as part of that
// one file. What it shares with the other pieces is declared there.

// tty: what's written to the console goes to the host. A write only puts bytes in a ring, so
// it can come from any thread, or from an interrupt; the talker sends them. A thread that
// finds the ring full, with a host there to send to, waits for the talker to make room: a
// module that prints more than the ring holds from its own start would otherwise lose the
// rest, and nothing said so. An interrupt can't wait, nor a thread with interrupts off, and
// beside a game nothing of the game's is made to; what's lost then is counted, and said.

static char tty_ring[TTY_RING];
static volatile unsigned int tty_in, tty_out;
static int tty_sema;
static volatile unsigned int tty_lost; // characters that found no room, not yet told of
#define TTY_WAIT 1000                  // the most a write waits for room, in milliseconds
// Set while the loader is loading a program for a RUN: what the console's own modules print
// of that, the file opened and the ELF read, is nothing of the program's and isn't sent.
static volatile int tty_muted;

static int tty_write(iop_file_t *file, void *data, int size) {
    int state, i, waited, can_wait;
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
    for (i = 0, waited = 0;;) {
        can_wait = CpuSuspendIntr(&state) != KE_CPUDI && !QueryIntrContext() && !BESIDE_GAME;
        for (; i < size && tty_in - tty_out < TTY_RING; i++)
            tty_ring[tty_in++ % TTY_RING] = ((char *)data)[i];
        if (i < size && !(can_wait && link >= 0 && waited < TTY_WAIT)) {
            tty_lost += size - i;
            i = size;
        }
        CpuResumeIntr(state);
        if (QueryIntrContext())
            iSignalSema(tty_sema);
        else
            SignalSema(tty_sema);
        if (i == size)
            return size;
        DelayThread(1000);
        waited++;
    }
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
            if (tty_lost && tty_in == tty_out) {
                CpuSuspendIntr(&state);
                size = tty_lost;
                tty_lost = 0;
                CpuResumeIntr(state);
                size = sprintf(event.text, "\n[ps2mcp: %d characters printed here were lost]\n", size);
                if (send_frame(P2MC_TTY, P2MC_FLAG_EVENT, 0, &event, 4 + size, NULL, 0) < 0)
                    break;
            }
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
// what it is, and then what it has to say (eeiop.h).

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
static char last[BESIDE_GAME ? 1 : 160]; // not carried beside a game, whose IOP has little room

static const char *beat_text(void);
static int beating; // the EE is watching for the beat: a host asked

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
