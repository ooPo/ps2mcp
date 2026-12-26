// The controller: one of the host's making, put in a port.
//
// A piece of the module: ps2mcp.c includes it where it stood, and it's built as part of that
// one file. What it shares with the other pieces is declared there.

// The controller. A program reads one through the IOP's sio2man, whose transfer function is
// given a list of commands, each for a port, and the bytes to send for them, and gives back
// the bytes that came. The module puts a function of its own in that one's place, in
// sio2man's table of exports and in the jumps of whatever was already linked to it. Its
// function has the real one make the transfer, and then, for a port the host has put a
// controller in, writes over what came with what a DualShock 2 would have said, and takes
// the command out of those the transfer says failed. So padman, the console's or a
// program's own, finds a controller there, whatever is in the port.
//
// sio2man is a program's to load: the watcher looks for it every hundredth of a second,
// and a request for the controller does too.

struct pad {
    unsigned char plugged;
    unsigned char analog;   // the mode: its sticks are given too
    unsigned char pressure; // and how hard each button is pressed
    unsigned char config;   // in the mode commands are given in
    unsigned short buttons; // a bit for each that's down
    unsigned char sticks[4];
    unsigned char motors[6];
    unsigned int polls; // times it's been asked what's pressed, plugged or not
};

static struct pad pads[2] = {{.sticks = {0x80, 0x80, 0x80, 0x80}}, {.sticks = {0x80, 0x80, 0x80, 0x80}}};
static int pad_hooked = 0; // a sio2man has the module's function in it

static void pad_set(const struct p2mc_pad *wanted) {
    struct pad *pad = &pads[wanted->port];
    int state;
    CpuSuspendIntr(&state);
    if (wanted->plugged && !pad->plugged) {
        // As one just plugged in: digital, until it's told otherwise.
        pad->analog = pad->pressure = pad->config = 0;
        memset(pad->motors, 0xff, sizeof(pad->motors));
    }
    pad->plugged = wanted->plugged;
    pad->buttons = wanted->buttons;
    memcpy(pad->sticks, wanted->sticks, 4);
    CpuResumeIntr(state);
}

// What a DualShock 2 answers a command with.
static void pad_answer(struct pad *pad, const unsigned char *in, int in_length, unsigned char *out, int out_length) {
    // The order the pressures come in, as bits of the buttons.
    static const unsigned char pressures[12] = {5, 7, 4, 6, 12, 13, 14, 15, 10, 11, 8, 9};
    unsigned char said[32], *data = said + 3;
    int command = in_length > 1 ? in[1] : 0, argument = in_length > 3 ? in[3] : 0, i;

    memset(said, 0, sizeof(said));
    said[0] = 0xff;
    said[1] = pad->config ? 0xf3 : pad->analog ? pad->pressure ? 0x79 : 0x73 : 0x41;
    said[2] = 0x5a;
    switch (command) {
    case 0x42: // what's pressed
    case 0x43: // the same, and into or out of the mode for commands
        if (command == 0x42)
            pad->polls++;
        if (command == 0x42 || !pad->config) {
            data[0] = ~pad->buttons;
            data[1] = ~pad->buttons >> 8;
            if (pad->analog || pad->config)
                memcpy(data + 2, pad->sticks, 4);
            if (pad->pressure || pad->config)
                for (i = 0; i < 12; i++)
                    data[6 + i] = pad->buttons >> pressures[i] & 1 ? 0xff : 0;
        }
        if (command == 0x43)
            pad->config = argument == 1;
        break;
    case 0x40:
        data[2] = 0x02, data[5] = 0x5a;
        break;
    case 0x41: // which buttons it has pressures for
        if (pad->analog)
            data[0] = data[1] = 0xff, data[2] = 0x03, data[5] = 0x5a;
        break;
    case 0x44: // the mode set
        pad->analog = argument == 1;
        pad->pressure = 0;
        break;
    case 0x45: // what it is: a DualShock 2
        data[0] = 0x03, data[1] = 0x02, data[2] = pad->analog, data[3] = 0x02, data[4] = 0x01;
        break;
    case 0x46:
        data[2] = 0x01;
        if (argument == 0)
            data[3] = 0x02, data[5] = 0x0a;
        else
            data[3] = 0x01, data[4] = 0x01, data[5] = 0x14;
        break;
    case 0x47:
        data[2] = 0x02, data[4] = 0x01;
        break;
    case 0x4c:
        data[3] = argument == 0 ? 0x04 : 0x07;
        break;
    case 0x4d: // its motors, which it hasn't
        memcpy(data, pad->motors, 6);
        for (i = 0; i < 6 && 3 + i < in_length; i++)
            pad->motors[i] = in[3 + i];
        break;
    case 0x4f: // the pressures asked for
        data[5] = 0x5a;
        pad->pressure = pad->analog;
        break;
    }
    for (i = 0; i < out_length; i++)
        out[i] = i < (int)sizeof(said) ? said[i] : 0;
}

static int pad_transfer(int (*real)(sio2_transfer_data_t *), sio2_transfer_data_t *transfer) {
    int result = real(transfer), i, answered = 0;
    unsigned char *in = transfer->in, *out = transfer->out;

    for (i = 0; i < 16 && transfer->regdata[i]; i++) {
        unsigned int command = transfer->regdata[i], port = command & 3;
        int in_length = command >> 8 & 0x1ff, out_length = command >> 18 & 0x1ff;
        if (in + in_length > transfer->in + transfer->in_size || out + out_length > transfer->out + transfer->out_size)
            break;
        if (port < 2 && in_length > 1 && in[0] == 0x01) {
            pad_fresh[port] = 10;
            if (pads[port].plugged) {
                pad_answer(&pads[port], in, in_length, out, out_length);
                transfer->stat6c &= ~(0x10000u << i);
                answered = 1;
            } else if (in[1] == 0x42)
                pads[port].polls++;
        }
        in += in_length;
        out += out_length;
    }
    // With none of its commands failed, the transfer is as one that went well.
    if (answered && !(transfer->stat6c & 0xffff0000))
        transfer->stat6c = (transfer->stat6c & ~0xe000u) | 0x1100;
    return result;
}

static int (*sio2_real[2])(sio2_transfer_data_t *);

static int pad_transfer_first(sio2_transfer_data_t *transfer) {
    return pad_transfer(sio2_real[0], transfer);
}

static int pad_transfer_second(sio2_transfer_data_t *transfer) {
    return pad_transfer(sio2_real[1], transfer);
}

// Puts a function in the place of a library's export, for those yet to link to it and those
// that have.
static void *export_replace(iop_library_t *library, int ordinal, void *with) {
    void *was = library->exports[ordinal];
    struct irx_import_table *table;
    library->exports[ordinal] = with;
    for (table = library->caller; table; table = table->next) {
        struct irx_import_stub *stub = (struct irx_import_stub *)table->stubs;
        for (; stub->jump || stub->fno || stub->ori_zero; stub++)
            if (stub->fno == ordinal && stub->ori_zero == 0x2400)
                stub->jump = 0x08000000 | ((unsigned int)with >> 2 & 0x03ffffff);
    }
    return was;
}

// Looks for a sio2man that hasn't the module's function in it, and puts it there.
static void pad_hook(void) {
    iop_library_t *library;
    int state, changed = 0;

    CpuSuspendIntr(&state);
    for (library = GetLoadcoreInternalData()->let_next; library; library = library->prev) {
        if (memcmp(library->name, "sio2man", 8))
            continue;
        if (library->exports[25] != (void *)pad_transfer_first) {
            sio2_real[0] = export_replace(library, 25, pad_transfer_first);
            changed = 1;
        }
        // From its version 1.2 there's a second, which the later padman uses.
        if (library->version >= 0x102 && library->exports[51] != (void *)pad_transfer_second) {
            sio2_real[1] = export_replace(library, 51, pad_transfer_second);
            changed = 1;
        }
        pad_hooked = 1;
        break;
    }
    if (!library)
        pad_hooked = 0;
    CpuResumeIntr(state);
    if (changed) {
        FlushIcache();
        FlushDcache();
    }
}
