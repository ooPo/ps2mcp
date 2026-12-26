// The module's threads: the one that listens for a host and serves it, the one that watches
// for what the EE says, and the beat.
//
// A piece of the module: ps2mcp.c includes it where it stood, and it's built as part of that
// one file. What it shares with the other pieces is declared there.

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
                if (BESIDE_GAME) {
                    result = P2MC_UNSUPPORTED; // a game has the EE
                } else if (run_busy) {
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
        if (!BESIDE_GAME && reset_wanted == 3) {
            // The EE is in what was written over its vectors, waiting for the IOP that this starts
            ReBootStart("rom0:UDNL rom0:EELOADCNF", 0);
            reset_wanted = 0;
        }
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
// Beside a game, the part that stays is about to start the console again with no host to
// have asked (its watch for one): it says so with this bit of MSFLG, for the bay to be shut
// down as it is before a reboot a host asks for, and is told when that's done by FLAG_LEFT.

static void watcher(void *unused) {
    (void)unused;
    for (;;) {
        DelayThread(10000);
        pad_hook();
        if (pad_fresh[0])
            pad_fresh[0]--;
        if (pad_fresh[1])
            pad_fresh[1]--;
        // The part beside a game is about to start the console again, its watch for a host
        // run out, and asks for the bay to be shut down first
        if (BESIDE_GAME && sceSifGetMSFlag() & FLAG_LEAVING) {
            sceSifSetMSFlag(FLAG_LEAVING);
            Dev9CardStop();
            sceSifSetSMFlag(FLAG_LEFT);
        }
        if (run_busy || !(sceSifGetMSFlag() & FLAG_HELD))
            continue; // a RUN is answered before anything is said of its program
        sceSifSetMSFlag(FLAG_HELD);
        send_frame(P2MC_HELD, P2MC_FLAG_EVENT, 0, NULL, 0, NULL, 0);
    }
}

// The beat: a bit of SMFLG raised once a second, for the resident on the EE to see that this
// module's threads are being run (console/ee/loader.c), and only while it's watching: a
// console nobody asked to watch itself has nothing moving. At a priority just under the
// listener's, so that it's kept waiting whenever the listener would be. How late the latest
// has been is kept, for the identity: what silences a console's ordinary work has.
static unsigned int beat_late; // milliseconds past the second, the most so far
static char beat_said[32];

static void beater(void *unused) {
    iop_sys_clock_t before, now;
    u32 s, us;

    (void)unused;
    GetSystemTime(&before);
    for (;;) {
        if (beating)
            sceSifSetSMFlag(FLAG_BEAT);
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

static const char *beat_text(void) {
    if (BESIDE_GAME)
        return "";
    sprintf(beat_said, "beat_late=%u\n", beat_late);
    return beat_said;
}
