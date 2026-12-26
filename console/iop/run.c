// RUN: a program for the EE handed to the loader, or a module started here.
//
// A piece of the module: ps2mcp.c includes it where it stood, and it's built as part of that
// one file. What it shares with the other pieces is declared there.

// A program for the EE goes to the loader as a SIF command, SIF_EXEC (eeiop.h), with its
// arguments sent along to the loader's buffer.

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
