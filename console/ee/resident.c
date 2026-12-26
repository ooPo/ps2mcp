// The resident: what stays beside a program. The vertical blank's handler, which takes what the
// module asks, and the thread that ends the program.
//
// A piece of the loader: loader.c includes it where it stood, and it's built as part of that
// one file. What it shares with the other pieces is declared there.

// Answers the request ps2mcp.irx has put in memory_request.
static void serve_debug(struct memory_request *request, struct memory_reply *reply);

static void serve_memory(void) {
    struct memory_request *request = (struct memory_request *)UNCACHED_SEG(&memory_request);
    struct memory_reply *reply = (struct memory_reply *)UNCACHED_SEG(&memory_reply);
    unsigned int *done = (unsigned int *)UNCACHED_SEG(memory_done);
    unsigned int width = request->width;
    unsigned int length = request->count * (width ? width : 1);
    SifDmaTransfer_t transfers[2];
    int id, tries;

    reply->sequence = done[0] = request->sequence;
    reply->length = 0;
    if (request->write == EE_SEQUENCE)
        serve_sequence(request, reply);
    else if (request->write == EE_DEBUG)
        serve_debug(request, reply);
    else if (request->write == EE_QUIET) {
        // A silence is coming: so many seconds from now, none to go back to the resident's
        // own time, or all ones not to watch at all until the loader is next started afresh
        if (request->count == 0xffffffff) {
            watching = 0;
        } else {
            if (!watching) // the asking came through the module: as good as a beat
                beat_seen = 1, beat_at = fields;
            watching = 1;
            quiet_until = fields + request->count * 60;
        }
        reply->status = P2MC_OK;
    } else if (request->write == EE_DISPLAY) {
        // The display's registers as they've been written.
        memcpy(reply->data, &display, sizeof(display));
        reply->status = P2MC_OK;
        reply->length = sizeof(display);
    } else if (request->write == EE_CAPTURE) {
        serve_capture(request, reply);
    } else if (width != 0 && width != 1 && width != 2 && width != 4 && width != 8 && width != 16)
        reply->status = P2MC_BAD_REQUEST;
    else if (request->count > MEMORY_MAX || length > MEMORY_MAX)
        reply->status = P2MC_BAD_REQUEST;
    else if (width && request->address % width)
        reply->status = P2MC_BAD_ADDRESS;
    else
        reply->status = memory_access(request, request->write ? request->data : reply->data, length);
    if (reply->status == P2MC_OK && !request->write)
        reply->length = length;
    if (request->write == EE_WRITE) {
        // What was written is in memory itself, not waiting in the cache to land on top of
        // a program loaded there later, and is what's run if it was code.
        FlushCache(0);
        FlushCache(2);
    }

    transfers[0].src = &memory_reply;
    transfers[0].dest = (void *)request->reply_address;
    transfers[0].size = 16 + reply->length;
    transfers[0].attr = 0;
    transfers[1].src = memory_done;
    transfers[1].dest = (void *)request->done_address;
    transfers[1].size = 16;
    transfers[1].attr = 0;
    for (tries = 0; tries < 1000; tries++) {
        DIntr();
        id = sceSifSetDma(transfers, 2);
        EIntr();
        if (id)
            break;
    }
}

// The resident: what watches for STOP, RESET and requests, beside the loader or a program.
static int stop_sema KEPT = -1;
static volatile unsigned int stop_flags KEPT = 0;
static unsigned char stopper_stack[4096] KEPT __attribute__((aligned(16))) = {1};

static int on_vertical_blank(int cause) {
    unsigned int flags = SMFLG & (FLAG_STOP | FLAG_RESET | FLAG_REQUEST | FLAG_REBOOT);
    (void)cause;
    fields++;
    {
        if (SMFLG & FLAG_BEAT) {
            SMFLG = FLAG_BEAT;
            beat_seen = 1;
            beat_at = fields;
        } else if (watching && beat_seen && fields - beat_at > BEAT_ALLOWED && (int)(fields - quiet_until) > 0) {
            beat_seen = 0;
            leave_last(WHO_NO_BEAT, DONE_IOP_AFRESH, (fields - beat_at) / 60);
            debug_held = 0;
            flags |= FLAG_RESET | FLAG_NO_BEAT;
        }
    }
    if (debug_held) { // the held program's own thread is watching, in debug_landing
        ExitHandler();
        return 0;
    }
    if (flags)
        SMFLG = flags; // the EE's writes clear bits
    if (halt_wanted) {
        halt_wanted = 0;
        flags |= FLAG_HALT_AGAIN;
    }
    if (flags) {
        stop_flags |= flags;
        iSignalSema(stop_sema);
    }
    ExitHandler();
    return 0;
}

// A program is ended by the host, or the loader started afresh.
// A program that ends leaves the IOP as it had it. If it read a controller, padman still has
// the port open: it goes on writing what's pressed into the EE's memory where that program
// asked, sixty times a second, into whatever program is there next, and it doesn't open the
// port afresh for the next one that asks. So the loader, back from a program, asks padman to
// close the ports it has open, as the program would have done had it ended tidily. It asks
// as libpad does, of whichever padman there is, the console's first or its later one.
//
// Which ports are open is the module's to say: those it has just seen a controller asked
// through. A padman asked to close a port it hasn't open, or one that was never started,
// may not answer.
static __attribute__((unused)) void pads_close(unsigned int ports) {
    static const unsigned int servers[2] = {0x80000100, 0x8000010f}, closes[2] = {0x0e, 0x8000010d};
    static SifRpcClientData_t client __attribute__((aligned(64)));
    static int words[32] __attribute__((aligned(64)));
    int which, port;

    for (which = 0; which < 2 && ports; which++) {
        client.server = NULL;
        if (SifBindRpc(&client, servers[which], 0) < 0 || !client.server)
            continue;
        for (port = 0; port < 2; port++) {
            if (!(ports >> port & 1))
                continue;
            memset(words, 0, sizeof(words));
            words[0] = closes[which];
            words[1] = port;
            words[4] = 1; // and wait for it
            SifCallRpc(&client, 1, 0, words, sizeof(words), words, sizeof(words), NULL, NULL);
        }
        return;
    }
}

// REBOOT: the console started again from its ROM, as its reset button nearly does, with
// ps2mcp gone from it. A reset starts both processors, and a program can only start one, so
// the IOP is asked first, with the command a kernel's own loader sends it, and waited for,
// though not for ever: a ROM whose IOP was left running was seen, in an emulator, to wait
// on it and never start. Then, in kernel mode, to the processor's reset vector with Status
// as a reset leaves it. On the SCPH-30001 it brought the console up as its button does.
static void reboot_console(void) {
    static unsigned int packet[32] __attribute__((aligned(64)));
    static const char how[] = "rom0:UDNL rom0:EELOADCNF";
    unsigned int *out = (unsigned int *)UNCACHED_SEG(packet);
    SifDmaTransfer_t transfer;
    int id, i;

    memset(out, 0, sizeof(packet));
    out[0] = 16 + 22 * 4;
    out[2] = 0x80000003; // the IOP's own command for starting again
    out[4] = sizeof(how);
    memcpy(&out[6], how, sizeof(how));
    transfer.src = packet;
    transfer.dest = (void *)SifGetReg(2); // where the IOP takes commands
    transfer.size = 16 + 22 * 4;
    transfer.attr = 0x44;  // the IOP is told, and its transfer ends
    SifSetReg(4, 0x70000); // the IOP's flags put down: the one seen after is the new IOP's
    for (i = 0, id = 0; i < 1000 && !id; i++) {
        DIntr();
        id = sceSifSetDma(&transfer, 1);
        EIntr();
    }
    for (i = 0; i < 20000000 && !(SifGetReg(4) & 0x40000); i++) {
    }
    DIntr();
    ee_kmode_enter();
    __asm__ volatile(".set push\n.set noreorder\n"
                     "lui $8, 0x0040\n" // the ROM's vectors, and the error level
                     "ori $8, $8, 0x0004\n"
                     "mtc0 $8, $12\n"
                     "sync.p\n"
                     "lui $8, 0xbfc0\n"
                     "jr $8\n"
                     "nop\n.set pop\n");
    for (;;) {
    }
}

static void iop_force(void);

static void install_hooks(void);
static void end_program(unsigned int flags) {
    if (flags & FLAG_RESET)
        warm = 0;
    // An IOP that gave no beat is made to start again here, before the loader is: the
    // loader's own start asks the IOP for things before its first line is reached
    if (flags & FLAG_NO_BEAT)
        iop_force();
    if (program_running)
        ended.kind = ENDED_STOPPED;
    program_running = 0;
    debug_break_take();
    // The kernel's exception handlers are taken back before the loader is started again. A
    // program that asked for them itself (a probe of the exceptions does) leaves the kernel's
    // tables pointing into itself, and the loader's start, from here, then never reached
    // its first line: the console answered nothing more, and the IOP's rescue didn't reach
    // it either. Seen on an SCPH-70011 and in an emulator; a program that exits by itself
    // comes back without this, and why the two differ isn't known.
    install_hooks();
    _ExecPS2(__start, &_gp, 1, restart_arguments);
    for (;;) {
    }
}

static void stopper(void *unused) {
    (void)unused;
    unsigned int flags;
    for (;;) {
        WaitSema(stop_sema);
        DIntr();
        flags = stop_flags;
        stop_flags = 0;
        EIntr();
        if (flags & FLAG_REBOOT) {
            leave_last(WHO_HOST, DONE_ROM, 0);
            reboot_console();
        }
        if (flags & (FLAG_STOP | FLAG_RESET))
            break;
        if (flags & FLAG_REQUEST)
            serve_memory();
        if (flags & FLAG_HALT_AGAIN && program_running && !debug_held)
            halt_arm();
    }
    end_program(flags);
}
