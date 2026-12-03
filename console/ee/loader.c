// ps2mcp.elf: the loader. It starts the IOP afresh, loads the network's modules and ps2mcp.irx
// from inside itself, and shows the address the console is listening on.
//
// The console's address, netmask and gateway are its three arguments if it has them. Otherwise
// they come from IPCONFIG.DAT, three dotted numbers with spaces between, looked for where
// ps2link looks: beside this program, then in mc0:/SYS-CONF. Without either they're
// 192.168.0.10, 255.255.255.0 and 192.168.0.1, as ps2link's are.
//
// It then watches ps2mcp.irx's heartbeat, a word of the IOP's memory, and starts the IOP and
// the modules again if it stops.

#include <debug.h>
#include <fcntl.h>
#include <iopcontrol.h>
#include <iopheap.h>
#include <kernel.h>
#include <loadfile.h>
#include <sbv_patches.h>
#include <sifrpc.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "protocol.h"

extern unsigned char dev9_irx[], netman_irx[], smap_irx[], ps2ip_irx[], ioptrap_irx[], ps2mcp_irx[];
extern unsigned int size_dev9_irx, size_netman_irx, size_smap_irx, size_ps2ip_irx, size_ioptrap_irx,
    size_ps2mcp_irx;

static char addresses[3][16] = {"192.168.0.10", "255.255.255.0", "192.168.0.1"};
static const char *source = "the defaults";
static char folder[64];
static int addressed;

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

// Starts the IOP afresh and loads the modules. Returns the address the EE sees ps2mcp.irx's
// heartbeat at, or 0 if a module didn't load.
static volatile unsigned int *start(void) {
    char arguments[64];
    void *heartbeat;
    int length = 0, failed = 0, i;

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

    if (!addressed) {
        addressed = 1;
        if (read_addresses())
            source = "IPCONFIG.DAT";
        scr_printf("Address %s, netmask %s, gateway %s,\nfrom %s.\n\n", addresses[0],
                   addresses[1], addresses[2], source);
    }
    heartbeat = SifAllocIopHeap(16);
    for (i = 0; i < 3; i++) {
        strcpy(arguments + length, addresses[i]);
        length += strlen(addresses[i]) + 1;
    }
    length += sprintf(arguments + length, "%x", (unsigned int)heartbeat) + 1;

    failed |= load("dev9", dev9_irx, size_dev9_irx, 0, NULL);
    failed |= load("netman", netman_irx, size_netman_irx, 0, NULL);
    failed |= load("smap", smap_irx, size_smap_irx, 0, NULL);
    failed |= load("ps2ip", ps2ip_irx, size_ps2ip_irx, 0, NULL);
    failed |= load("ioptrap", ioptrap_irx, size_ioptrap_irx, 0, NULL);
    failed |= load("ps2mcp", ps2mcp_irx, size_ps2mcp_irx, length, arguments);

    if (failed || !heartbeat) {
        scr_printf("\nA module didn't load. Is there a network adapter?\n");
        return NULL;
    }
    scr_printf("\nListening on %s, port %d.\n", addresses[0], P2MC_PORT);
    // The IOP's memory, as the EE's kernel sees it.
    return (volatile unsigned int *)(0xBC000000 + (unsigned int)heartbeat);
}

static unsigned int read_heartbeat(volatile unsigned int *heartbeat) {
    unsigned int value;
    ee_kmode_enter();
    value = *heartbeat;
    ee_kmode_exit();
    return value;
}

// Waits a number of fields by the GS's own flag, which needs nothing of the kernel or the IOP.
static void wait_fields(int fields) {
    volatile unsigned long *csr = (volatile unsigned long *)0x12001000;
    while (fields-- > 0) {
        *csr = 8;
        while (!(*csr & 8)) {
        }
    }
}

int main(int argc, char *argv[]) {
    volatile unsigned int *heartbeat;
    unsigned int last = 0, restarts = 0;
    int still = 0, i;

    init_scr();
    scr_printf("ps2mcp\n\n");
    // The addresses as arguments come first: scripts/start-from-ps2link gives the ones the
    // console already has. Then IPCONFIG.DAT's, then the defaults.
    if (argc >= 4 && strlen(argv[1]) < 16 && strlen(argv[2]) < 16 && strlen(argv[3]) < 16) {
        for (i = 0; i < 3; i++)
            strcpy(addresses[i], argv[i + 1]);
        source = "its arguments";
        addressed = 1;
        scr_printf("Address %s, netmask %s, gateway %s,\nfrom %s.\n\n", addresses[0],
                   addresses[1], addresses[2], source);
    } else if (argc >= 1) {
        // Where IPCONFIG.DAT is looked for first: beside this program.
        const char *end = strrchr(argv[0], '/');
        if (!end)
            end = strrchr(argv[0], ':');
        if (end && (unsigned int)(end - argv[0]) + 1 < sizeof(folder))
            memcpy(folder, argv[0], end - argv[0] + 1);
    }

    heartbeat = start();
    if (!heartbeat)
        SleepThread();

    // The watch: if the IOP's heartbeat stays still for about six seconds, the IOP has
    // stopped, and with it the network, so it's started again from here.
    for (;;) {
        unsigned int now;
        wait_fields(120);
        now = read_heartbeat(heartbeat);
        still = now == last ? still + 1 : 0;
        last = now;
        if (still >= 3) {
            scr_printf("\nThe IOP stopped. Starting it again (%u).\n", ++restarts);
            heartbeat = start();
            if (!heartbeat)
                SleepThread();
            still = 0;
            last = 0;
        }
    }
    return 0;
}
