// ps2mcp.elf: the loader. It starts the IOP afresh, loads the network's modules and ps2mcp.irx
// from inside itself, shows the address the console is listening on, and then waits to be
// given programs to start.
//
// It's linked high in memory (scripts/build-console says where), out of the way of the
// programs it starts, which load from 0x00100000 as PS2 programs do.
//
// The console's address, netmask and gateway are its three arguments if it has them. Otherwise
// they come from IPCONFIG.DAT, three dotted numbers with spaces between, looked for where
// ps2link looks: beside this program, then in mc0:/SYS-CONF. Without either they're
// 192.168.0.10, 255.255.255.0 and 192.168.0.1, as ps2link's are.
//
// A program to start comes from ps2mcp.irx as a SIF command, SIF_EXEC, with RUN's payload sent
// along into exec_buffer. The loader loads the program, tells the module how that went by
// writing a record to its ps2mcp: device, and hands the EE to the program. From then on the
// loader isn't running: nothing here gets the EE back from a program yet.

#include <debug.h>
#include <fcntl.h>
#include <iopcontrol.h>
#include <iopheap.h>
#include <kernel.h>
#include <loadfile.h>
#include <sbv_patches.h>
#include <sifcmd.h>
#include <sifrpc.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "protocol.h"

#define SIF_EXEC 20
#define RUN_MAX 512
#define RECORD_STARTED 1
#define MAX_ARGUMENTS 16

extern unsigned char dev9_irx[], netman_irx[], smap_irx[], ps2ip_irx[], ioptrap_irx[], ps2mcp_irx[];
extern unsigned int size_dev9_irx, size_netman_irx, size_smap_irx, size_ps2ip_irx, size_ioptrap_irx,
    size_ps2mcp_irx;

static char addresses[3][16] = {"192.168.0.10", "255.255.255.0", "192.168.0.1"};
static const char *source = "the defaults";
static char folder[64];

// Where the IOP puts a RUN's payload. It's only ever read through the uncached segment, since
// the IOP writes it behind the cache's back.
static unsigned char exec_buffer[RUN_MAX] __attribute__((aligned(64)));
static int exec_sema;
static SifCmdHandlerData_t command_handlers[32];

static int read_file(const char *path) {
    char text[64], found[3][16];
    int fd, length;

    fd = open(path, O_RDONLY);
    if (fd < 0)
        return 0;
    length = read(fd, text, sizeof(text) - 1);
    close(fd);
    if (length <= 0)
        return 0;
    text[length] = 0;
    if (sscanf(text, "%15s %15s %15s", found[0], found[1], found[2]) != 3)
        return 0;
    memcpy(addresses, found, sizeof(addresses));
    return 1;
}

// Looks for IPCONFIG.DAT where ps2link does: beside the program, then in mc0:/SYS-CONF.
static int read_addresses(void) {
    static const char *names[] = {"IPCONFIG.DAT", "ipconfig.dat"};
    char path[96];
    int i;

    SifLoadModule("rom0:SIO2MAN", 0, NULL);
    SifLoadModule("rom0:MCMAN", 0, NULL);
    for (i = 0; i < 2 && folder[0]; i++) {
        sprintf(path, "%s%s", folder, names[i]);
        if (read_file(path))
            return 1;
    }
    return read_file("mc0:/SYS-CONF/IPCONFIG.DAT");
}

static int load(const char *name, void *module, unsigned int size, int length, const char *arguments) {
    int result = 0;
    int id = SifExecModuleBuffer(module, size, length, arguments, &result);
    int failed = id < 0 || result == 1;
    scr_printf("  %-8s %s\n", name, failed ? "didn't load" : "loaded");
    return failed;
}

// Called from the SIF's interrupt when ps2mcp.irx has a program to start.
static void on_exec(void *data, void *unused) {
    (void)data;
    (void)unused;
    iSignalSema(exec_sema);
}

// Loads the program RUN asked for and hands the EE to it. Returns only if it couldn't.
static void run(int control) {
    unsigned char payload[RUN_MAX];
    char *argv[MAX_ARGUMENTS];
    t_ExecData elf;
    int record[2] = {RECORD_STARTED, P2MC_OK};
    int argc, count = 0, fd;
    char *at, *end;

    memcpy(payload, UNCACHED_SEG(exec_buffer), RUN_MAX);
    payload[RUN_MAX - 1] = 0;
    argc = payload[2] | payload[3] << 8;
    at = (char *)payload + 4;
    end = (char *)payload + RUN_MAX;
    while (count < argc && count < MAX_ARGUMENTS && at < end) {
        argv[count++] = at;
        at += strlen(at) + 1;
    }

    memset(&elf, 0, sizeof(elf));
    fd = count ? open(argv[0], O_RDONLY) : -1;
    if (fd < 0) {
        record[1] = P2MC_NOT_FOUND;
    } else {
        close(fd);
        if (SifLoadElf(argv[0], &elf) != 0 || elf.epc == 0)
            record[1] = P2MC_BAD_REQUEST;
    }
    scr_printf("%s: %s\n", count ? argv[0] : "?", record[1] == P2MC_OK ? "starting" : "can't be run");
    write(control, record, sizeof(record));
    if (record[1] != P2MC_OK)
        return;

    close(control);
    FlushCache(0);
    FlushCache(2);
    ExecPS2((void *)elf.epc, (void *)elf.gp, count, argv);
}

int main(int argc, char *argv[]) {
    char arguments[80];
    ee_sema_t sema;
    int length = 0, failed = 0, control, i;

    init_scr();
    scr_printf("ps2mcp\n\n");
    // The addresses as arguments come first: scripts/start-from-ps2link gives the ones the
    // console already has. Then IPCONFIG.DAT's, then the defaults.
    if (argc >= 4 && strlen(argv[1]) < 16 && strlen(argv[2]) < 16 && strlen(argv[3]) < 16) {
        for (i = 0; i < 3; i++)
            strcpy(addresses[i], argv[i + 1]);
        source = "its arguments";
    } else if (argc >= 1) {
        // Where IPCONFIG.DAT is looked for first: beside this program.
        const char *end = strrchr(argv[0], '/');
        if (!end)
            end = strrchr(argv[0], ':');
        if (end && (unsigned int)(end - argv[0]) + 1 < sizeof(folder))
            memcpy(folder, argv[0], end - argv[0] + 1);
        source = NULL;
    }

    SifInitRpc(0);
    while (!SifIopReset("", 0)) {
    }
    while (!SifIopSync()) {
    }
    SifInitRpc(0);
    SifLoadFileInit();
    SifInitIopHeap();
    sbv_patch_enable_lmb();
    sbv_patch_disable_prefix_check();

    if (!source)
        source = read_addresses() ? "IPCONFIG.DAT" : "the defaults";
    scr_printf("Address %s, netmask %s, gateway %s,\nfrom %s.\n\n", addresses[0], addresses[1],
               addresses[2], source);

    sema.init_count = 0;
    sema.max_count = 1;
    sema.option = 0;
    exec_sema = CreateSema(&sema);
    // The library has no table for a program's own commands until it's given one.
    SifSetCmdBuffer(command_handlers, 32);
    SifAddCmdHandler(SIF_EXEC, on_exec, NULL);
    FlushCache(0); // nothing of exec_buffer is left in the cache to be written over the IOP's

    for (i = 0; i < 3; i++) {
        strcpy(arguments + length, addresses[i]);
        length += strlen(addresses[i]) + 1;
    }
    length += sprintf(arguments + length, "%x", (unsigned int)exec_buffer) + 1;

    failed |= load("dev9", dev9_irx, size_dev9_irx, 0, NULL);
    failed |= load("netman", netman_irx, size_netman_irx, 0, NULL);
    failed |= load("smap", smap_irx, size_smap_irx, 0, NULL);
    failed |= load("ps2ip", ps2ip_irx, size_ps2ip_irx, 0, NULL);
    failed |= load("ioptrap", ioptrap_irx, size_ioptrap_irx, 0, NULL);
    failed |= load("ps2mcp", ps2mcp_irx, size_ps2mcp_irx, length, arguments);
    if (failed) {
        scr_printf("\nA module didn't load. Is there a network adapter?\n");
        SleepThread();
    }
    control = open("ps2mcp:", O_WRONLY);
    scr_printf("\nListening on %s, port %d.\n\n", addresses[0], P2MC_PORT);

    for (;;) {
        WaitSema(exec_sema);
        run(control);
    }
    return 0;
}
