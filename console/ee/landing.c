// Where a program that ends lands: its Exit, a crash, and the way back to the loader's start.
//
// A piece of the loader: loader.c includes it where it stood, and it's built as part of that
// one file. What it shares with the other pieces is declared there.

// Where a program's Exit is sent: in the program's own thread, with its exit code.
static void exit_landing(int code) {
    program_running = 0;
    ended.kind = ENDED_EXITED;
    ended.code = code;
    _ExecPS2(__start, &_gp, 1, restart_arguments);
    for (;;) {
    }
}

// Where a program that crashed is sent, in place of the instruction it died at.
static void crash_landing(void) {
    _ExecPS2(__start, &_gp, 1, restart_arguments);
    for (;;) {
    }
}

// Where the loader is sent if it's the one that crashed.
static void loader_landing(void) {
    init_scr();
    scr_printf("ps2mcp crashed: cause 0x%08x at 0x%08x,\naddress 0x%08x, ra 0x%08x, sp 0x%08x.\n", ended.cause,
               ended.epc, ended.bad_address, ended.registers[31][0], ended.registers[29][0]);
    for (;;) {
    }
}

// An access to the EE's memory that the host asked for is under way, and where it goes if it
// raises an exception.
static jmp_buf memory_guard;
static volatile int memory_guarded KEPT = 0;

static void memory_landing(void) {
    longjmp(memory_guard, 1);
}

// Called by crash_vector, in the kernel, with the registers of what crashed in crash_frame.
// Returns where to go on from.
void *on_crash(void) {
    unsigned int i, j;
    int loader = !program_running;
    if (display_trap())
        return NULL; // on from crash_frame
    if (memory_guarded) {
        // Not a crash but an access the host asked for, which gets FAULT for an answer.
        memory_guarded = 0;
        return memory_landing;
    }
    if (program_running && !debug_held && (debug_flags & DEBUG_HOLD || step_address)) {
        // Held, not ended: the registers are kept apart, since crash_frame is used again
        // by whatever comes through here while the program waits.
        memcpy(&debug_frame, &crash_frame, sizeof(debug_frame));
        debug_held = 1;
        return debug_landing;
    }
    program_running = 0;
    ended.kind = ENDED_CRASHED;
    ended.cause = crash_frame.cause;
    ended.epc = crash_frame.epc;
    ended.bad_address = crash_frame.bad_address;
    ended.status = crash_frame.status;
    for (i = 0; i < 32; i++)
        for (j = 0; j < 4; j++)
            ended.registers[i][j] = crash_frame.registers[i][j];
    // The loader itself has nothing to go back to, and says so on the screen.
    return loader ? (void *)loader_landing : (void *)crash_landing;
}
