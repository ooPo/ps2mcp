// A request from a host, answered.
//
// A piece of the module: ps2mcp.c includes it where it stood, and it's built as part of that
// one file. What it shares with the other pieces is declared there.

// Answers a request into reply.body. Returns the body's length, or a status below zero.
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
#ifdef GAME
        // The part that stays beside a game starts the console again if no host comes in the
        // time it was given: one has come
        sceSifSetSMFlag(FLAG_HOST);
#endif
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
        // A host asks the target to watch itself, and says how long a silence that's coming
        // is to be let be; or, with all ones, not to. The resident on the EE does the
        // watching, of this module's beat, which is given only while it's watched for
        struct p2mc_memory memory;
        int result;
        if (length < 4)
            return P2MC_BAD_REQUEST;
        memset(&memory, 0, sizeof(memory));
        memcpy(&memory.count, request, 4);
        result = ee_ask(EE_QUIET, &memory, NULL, 0, NULL, 2);
        if (result < 0)
            return result;
        beating = memory.count != 0xffffffff;
        return 0;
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
