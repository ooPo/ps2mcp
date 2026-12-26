// Starting the console's side: its addresses, the IOP afresh, and ps2mcp's modules loaded.
//
// A piece of the loader: loader.c includes it where it stood, and it's built as part of that
// one file. What it shares with the other pieces is declared there.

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

// IPCONFIG.DAT beside the loader, wherever that is: a memory card, a USB drive, the host.
// It's read before the IOP is started afresh, while whatever started the loader still has
// the modules there that it read the loader with.
static int read_beside(void) {
    static const char *names[] = {"IPCONFIG.DAT", "ipconfig.dat"};
    char path[96];
    int i;

    for (i = 0; i < 2 && folder[0]; i++) {
        sprintf(path, "%s%s", folder, names[i]);
        if (read_file(path)) {
            sprintf(address_source, "from %.40s", path);
            return 1;
        }
    }
    return 0;
}

// And where ps2link keeps it, on the card in the first slot, once the IOP is afresh.
static int read_card(void) {
    SifLoadModule("rom0:SIO2MAN", 0, NULL);
    SifLoadModule("rom0:MCMAN", 0, NULL);
    card_ready = 1;
    if (!read_file("mc0:/SYS-CONF/IPCONFIG.DAT"))
        return 0;
    strcpy(address_source, "from mc0:/SYS-CONF/IPCONFIG.DAT");
    return 1;
}

// The IOP started afresh, and what's needed to load modules into it from here.
// Makes the IOP start again without asking it. A start that's asked for is carried out by
// a thread of the IOP's, and one that's being kept from running (a thread above it that
// never sleeps: docs/supervision.md) never gets to it; nor can anything else be asked of
// such an IOP: the loader's start asks for a piece of the IOP's memory before its first line
// is reached, and waits for ever. So before the loader is started, four instructions
// are written over the IOP's exception vector with the SIF's DMA, which asks nothing of
// it: at the next interrupt it takes it jumps to the ROM and starts as it does at power
// on. Five seconds are given for its flag. An IOP with interrupts off isn't reached.
//
// Nothing of PS2SDK's is used, and nothing printed, which goes by the IOP. The time is told
// by the EE's own count of its cycles: the resident and its vertical blanks aren't there yet.
static void iop_force(void) {
    static unsigned int jump[4] __attribute__((aligned(64))) = {
        0x40806000, // mtc0 $0, $12: interrupts off
        0x3c08bfc0, // lui $8, 0xbfc0
        0x01000008, // jr $8
        0x00000000, // nop
    };
    unsigned int before, now, cycles = 0, seconds = 0;
    SifDmaTransfer_t transfer;
    int id = 0, i;

    transfer.src = jump;
    transfer.dest = (void *)0x80;
    transfer.size = sizeof(jump);
    transfer.attr = 0;
    FlushCache(0);
    sceSifStopDma(); // nothing more is taken from the IOP that's going
    SMFLG = 0x70000; // the IOP's flags put down: the ones seen after are the new IOP's
    for (i = 0; i < 1000 && !id; i++) {
        DIntr();
        id = sceSifSetDma(&transfer, 1);
        EIntr();
    }
    // And what the kernel keeps of the IOP that's going, as a start that's asked for clears
    // it: the loader's start then waits for the new IOP's, and doesn't write to the old one's
    sceSifSetReg(SIF_SYSREG_RPCINIT, 0);
    sceSifSetReg(SIF_SYSREG_SUBADDR, 0);
    __asm__ volatile("mfc0 %0, $9" : "=r"(before));
    while (!(SMFLG & 0x40000) && seconds < 5) {
        __asm__ volatile("mfc0 %0, $9" : "=r"(now));
        cycles += now - before;
        before = now;
        if (cycles >= 294912000) {
            cycles -= 294912000;
            seconds++;
        }
    }
}

static void iop_afresh(void) {
    card_ready = 0;
    beat_seen = 0; // no beat is looked for until the module that's about to be loaded gives one
    watching = 0;  // nor then, until a host asks
    quiet_until = fields;
    while (!SifIopReset("", 0)) {
    }
    while (!SifIopSync()) {
    }
    SifInitRpc(0);
    SifLoadFileInit();
    SifInitIopHeap();
    sbv_patch_enable_lmb();
    sbv_patch_disable_prefix_check();
}

// What the IOP's module asks of this side comes as a command, and the library forgets who
// takes it each time the IOP is started afresh.
static void commands_taken(void) {
    // The library has no table for a program's own commands until it's given one.
    SifSetCmdBuffer(command_handlers, 32);
    SifAddCmdHandler(SIF_EXEC, on_exec, NULL);
}

static int network_column = COLUMN_VALUE; // where the next module's name goes on its row

// What the last module to be loaded gave: its number, or why it has none, and what its
// start returned.
static int load_id, load_result;

static int load(const char *name, void *module, unsigned int size, int length, const char *arguments) {
    int result = 0;
    int id = SifExecModuleBuffer(module, size, length, arguments, &result);
    int failed = id < 0 || result == 1;
    load_id = id, load_result = result;
    screen_text(ROW_NETWORK, network_column, failed ? COLOUR_BAD : COLOUR_TEXT, name);
    network_column += strlen(name) + 1;
    return failed;
}

// One of console/iop/bay.c's two modules, loaded for what it has to say and gone again: the
// thirty bits of it, or all ones if it couldn't be asked.
static unsigned int bay_ask(void *module, unsigned int size) {
    int result = 0;
    if (SifExecModuleBuffer(module, size, 0, NULL, &result) < 0 || (result & 3) != 1)
        return 0xffffffff;
    return (unsigned int)result >> 2;
}

static const char *const bay_address[] = {"good", "EEPROM error", "test failed", "all zeros", "sum wrong"};

// What's shown when a network module didn't load, in the two rows a program's name and
// note would have, and printed whether or not one failed: the bay as it was found, how
// long its driver took, the bay and the adapter after, and the module that failed with
// what it gave. docs/games.md has what to make of them.
static void bay_show(const char *failed, unsigned int before, unsigned int after, unsigned int tenths, int dev9_id,
                     int dev9_result, int again, int on_screen) {
    char line[96];
    if (before == 0xffffffff)
        sprintf(line, "not asked");
    else
        sprintf(line, "chip %02x power %02x r60 %x r62 %x r64 %02x%s", before & 0xff, before >> 8 & 0xff,
                before >> 16 & 0xf, before >> 20 & 0xf, before >> 24 & 0x3f, again ? ", again" : "");
    sprintf(line + strlen(line), "; dev9 %u.%u s (%d, %d)", tenths / 10, tenths % 10, dev9_id, dev9_result);
    if (on_screen)
        screen_row(ROW_LAST, "Bay", COLOUR_TEXT, line);
    printf("ps2mcp: the bay %s\n", line);
    if (after == 0xffffffff)
        sprintf(line, "after: not asked");
    else
        sprintf(line, "after: power %02x rev %02x has %02x addr %s", after >> 16 & 0xff, after & 0xff,
                after >> 8 & 0xff, (after >> 24 & 7) < 5 ? bay_address[after >> 24 & 7] : "?");
    sprintf(line + strlen(line), "; %s (%d, %d)", failed, load_id, load_result);
    if (on_screen)
        screen_row(ROW_NOTE, "", COLOUR_TEXT, line);
    printf("ps2mcp: the bay %s\n", line);
}

// What the part that stays beside a game left when its watch for a host ran out and it
// started the console again (console/game/stay.c, leave_word): the one word that outlasts
// that, in the DMA controller's stall address. Taken once, and the register cleared.
static unsigned int last_word; // the word a restart of the loader's own kind left, or 0
static int watch_said(char *to) {
    static const char *const states[] = {"waiting",        "binding memory", "binding loader",  "asking memory",
                                         "loading",        "freeing",        "serving",         "gave up",
                                         "asking handler", "settling",       "asking to leave", "taking back"};
    const unsigned int word = D_STADR;
    last_word = 0;
    if (word >> 23 == LAST_MARK) {
        D_STADR = 0;
        last_word = word;
        self_starting |= (word >> 19 & 3) >= DONE_ROM; // it came back from its ROM to this
        return 0;
    }
    if (word >> 23 != 0xA7)
        return 0;
    D_STADR = 0;
    self_starting = 1;
    return sprintf(to, "%s, module %u, loads %u, %u s, bay %s, asked %s, refused %u",
                   (word >> 19 & 15) < 12 ? states[word >> 19 & 15] : "?", word >> 16 & 7, word >> 14 & 3, word & 255,
                   word >> 13 & 1 ? "shut" : "not shut", word >> 12 & 1 ? "yes" : "no", word >> 8 & 15);
}

static int load_modules(void) {
    char arguments[256], watch[96];
    int length = 0, failed = 0, i;
    const int watched = watch_said(watch);

    for (i = 0; i < 3; i++) {
        strcpy(arguments + length, addresses[i]);
        length += strlen(addresses[i]) + 1;
    }
    length += sprintf(arguments + length, "%x", (unsigned int)exec_buffer) + 1;
    length += sprintf(arguments + length, "%x", (unsigned int)&memory_request) + 1;

    // The bay is asked how it is before its driver has touched it, and the driver is timed:
    // it tries the adapter up to eight times, six and a half seconds apart, when it finds
    // the bay off. Neither is shown unless a module then fails.
    {
        static const struct {
            const char *name;
            unsigned char *module;
            unsigned int *size;
        } modules[] = {{"dev9", dev9_irx, &size_dev9_irx},          {"netman", netman_irx, &size_netman_irx},
                       {"smap", smap_irx, &size_smap_irx},          {"ps2ip", ps2ip_irx, &size_ps2ip_irx},
                       {"ioptrap", ioptrap_irx, &size_ioptrap_irx}, {"ps2mcp", ps2mcp_irx, &size_ps2mcp_irx}};
        const unsigned int before = bay_ask(baybefore_irx, size_baybefore_irx);
        // A bay that says it is on is shut down, for its driver to power on: bay.c has why
        const int shut = bay_ask(bayoff_irx, size_bayoff_irx) == 1;
        unsigned int since = fields, tenths = 0, after = 0xffffffff;
        int again = 0;
        int dev9_id = 0, dev9_result = 0;
        for (i = 0; i < 6; i++) {
            const int last = i == 5;
            int this_failed;
            if (last) {
                // The module is told how the bay was, to say in what it says of the console:
                // a start that had to begin again is then known to a host with no screen to read
                char *bay = arguments + length;
                if (before == 0xffffffff)
                    bay += sprintf(bay, "not asked");
                else
                    bay += sprintf(bay, "chip %02x power %02x%s", before & 0xff, before >> 8 & 0xff,
                                   shut ? ", shut down" : "");
                bay += sprintf(bay, "; dev9 %u.%u s", tenths / 10, tenths % 10);
                if (after != 0xffffffff)
                    bay += sprintf(bay, "; after power %02x rev %02x addr %s", after >> 16 & 0xff, after & 0xff,
                                   (after >> 24 & 7) < 5 ? bay_address[after >> 24 & 7] : "?");
                if (again)
                    bay += sprintf(bay, "; again");
                length = bay + 1 - arguments;
                // And what a watch that ran out before this start left, if one did
                if (watched && length + watched + 1 <= 250) {
                    strcpy(arguments + length, watch);
                    length += watched + 1;
                } else if (last_word && length + 11 <= 250) {
                    // or the word another restart left, for the module to put into words
                    length += sprintf(arguments + length, "-") + 1;
                    length += sprintf(arguments + length, "%x", last_word) + 1;
                }
            }
            this_failed =
                load(modules[i].name, modules[i].module, *modules[i].size, last ? length : 0, last ? arguments : NULL);
            if (i == 0) {
                tenths = (fields - since) / 6;
                dev9_id = load_id, dev9_result = load_result;
                // A bay the driver took as running, whose adapter answers with ones or zeros:
                // the driver shuts it down, and everything is begun again, once, on an IOP
                // afresh, where the driver finds the bay off and powers it on. bay.c has why.
                after = this_failed ? 0xffffffff : bay_ask(bayafter_irx, size_bayafter_irx);
                if (!this_failed && !again) {
                    const unsigned int revision = after & 0xff;
                    if (after != 0xffffffff && (after >> 16 & 4) && (revision == 0xff || revision == 0)) {
                        bay_ask(baystop_irx, size_baystop_irx);
                        iop_afresh();
                        commands_taken(); // or no program is ever run: the module's asking goes unheard
                        screen_row(ROW_NETWORK, "Network", COLOUR_TEXT, "");
                        network_column = COLUMN_VALUE;
                        again = 1;
                        since = fields;
                        i = -1;
                        continue;
                    }
                }
            }
            if (this_failed && !failed) {
                bay_show(modules[i].name, before, after, tenths, dev9_id, dev9_result, again, 1);
            }
            failed |= this_failed;
        }
        if (!failed) // Printed all the same, for whoever reads what the console prints
            bay_show("all loaded, the last", before, after, tenths, dev9_id, dev9_result, again, 0);
    }
    return failed;
}
