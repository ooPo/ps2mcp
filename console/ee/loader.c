// ps2mcp.elf: the loader. It starts the IOP afresh, loads the network's modules and ps2mcp.irx
// from inside itself, and shows the address the console is listening on.
//
// The console's address, netmask and gateway come from mc0:/SYS-CONF/IPCONFIG.DAT, three
// dotted numbers with spaces between, which is where ps2link keeps them, so a console set up
// for ps2link needs nothing new. Without the file they're 192.168.0.10, 255.255.255.0 and
// 192.168.0.1, as ps2link's are.

#include <debug.h>
#include <fcntl.h>
#include <iopcontrol.h>
#include <kernel.h>
#include <loadfile.h>
#include <sbv_patches.h>
#include <sifrpc.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "protocol.h"

extern unsigned char dev9_irx[], netman_irx[], smap_irx[], ps2ip_irx[], ps2mcp_irx[];
extern unsigned int size_dev9_irx, size_netman_irx, size_smap_irx, size_ps2ip_irx, size_ps2mcp_irx;

static char addresses[3][16] = {"192.168.0.10", "255.255.255.0", "192.168.0.1"};

static void read_addresses(void) {
    char text[64];
    int fd, length;

    SifLoadModule("rom0:SIO2MAN", 0, NULL);
    SifLoadModule("rom0:MCMAN", 0, NULL);
    fd = open("mc0:/SYS-CONF/IPCONFIG.DAT", O_RDONLY);
    if (fd < 0)
        return;
    length = read(fd, text, sizeof(text) - 1);
    close(fd);
    if (length > 0) {
        char found[3][16];
        text[length] = 0;
        if (sscanf(text, "%15s %15s %15s", found[0], found[1], found[2]) == 3)
            memcpy(addresses, found, sizeof(addresses));
    }
}

static int load(const char *name, void *module, unsigned int size, int length, const char *arguments) {
    int result = 0;
    int id = SifExecModuleBuffer(module, size, length, arguments, &result);
    int failed = id < 0 || result == 1;
    scr_printf("  %-8s %s\n", name, failed ? "didn't load" : "loaded");
    return failed;
}

int main(void) {
    char arguments[48];
    int length = 0, failed = 0, i;

    SifInitRpc(0);
    while (!SifIopReset("", 0)) {
    }
    while (!SifIopSync()) {
    }
    SifInitRpc(0);
    SifLoadFileInit();
    sbv_patch_enable_lmb();
    sbv_patch_disable_prefix_check();

    init_scr();
    scr_printf("ps2mcp\n\n");
    read_addresses();
    for (i = 0; i < 3; i++) {
        strcpy(arguments + length, addresses[i]);
        length += strlen(addresses[i]) + 1;
    }

    failed |= load("dev9", dev9_irx, size_dev9_irx, 0, NULL);
    failed |= load("netman", netman_irx, size_netman_irx, 0, NULL);
    failed |= load("smap", smap_irx, size_smap_irx, 0, NULL);
    failed |= load("ps2ip", ps2ip_irx, size_ps2ip_irx, 0, NULL);
    failed |= load("ps2mcp", ps2mcp_irx, size_ps2mcp_irx, length, arguments);

    if (failed)
        scr_printf("\nA module didn't load. Is there a network adapter?\n");
    else
        scr_printf("\nListening on %s, port %d.\n", addresses[0], P2MC_PORT);
    SleepThread();
    return 0;
}
