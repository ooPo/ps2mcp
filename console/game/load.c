// LoadExecPS2 for a game that asks for it with the part beside it (docs/games.md). The
// kernel's own clears programs' memory, the part with it, so the kernel is given
// stay_load in its place (entry.S), and that comes here twice.
//
// stay_keep() is called from stay_load, in kernel mode on the game's thread: it keeps the
// file's name and the arguments. stay_load then has the kernel's own ExecPS2 end the old
// program, which keeps memory, and start stay_stage through the part's way in.
//
// stay_stage_main() is then the only program there is. It does what the kernel's
// LoadExecPS2 and its loader were watched to do: clears programs' memory and the
// scratchpad, restarts the IOP with the ROM's own modules, has the IOP's loading service
// put the file's program in memory, and asks for it to be run with ExecPS2, which comes
// through the part's way in like any program the game starts. If the IOP can't load the
// file it's left to the kernel's own LoadExecPS2 after all, and the part is lost there.
//
// The steps and the link (link.h) are Project Tabula's EELOAD's, which is Naomi's own.

#include "link.h"

enum { LOAD_SERVICE = 0x80000006, LOAD_PROGRAM = 1 };

struct Program { // What the loading service's call is given, and answers in its first two
    u32 entry, gp;
    char name[252], part[252];
};

static struct Program program __attribute__((aligned(64)));
static struct Arguments kept;
extern u32 stay_entry[];

void stay_keep(const char *name, s32 count, char **arguments) {
    u32 used = 0;
    kept.count = 0;
    for (s32 i = -1; i < count && kept.count < 16; ++i) {
        const char *text = i < 0 ? name : arguments[i];
        u32 length = 0;
        while (text[length]) {
            ++length;
        }
        if (used + length + 1 > sizeof kept.kept) {
            break;
        }
        kept.text[kept.count++] = &kept.kept[used];
        for (u32 at = 0; at <= length; ++at) {
            kept.kept[used++] = text[at];
        }
    }
}

static void restart_iop(void) {
    static const char how[] = "rom0:UDNL rom0:EELOADCNF";
    u32 *packet = AROUND_THE_CACHE(out);
    for (u32 i = 4; i < 26; ++i) {
        packet[i] = 0;
    }
    packet[4] = sizeof how; // Its length, with its end
    packet[5] = 0;          // The mode
    for (u32 i = 0; i < sizeof how; ++i) {
        ((char *)&packet[6])[i] = how[i];
    }
    sys(K_SifSetReg, IOP_FLAGS, LINK_UP | COMMANDS_UP | STARTED, 0, 0);
    send(RESET, 0, 22, 0, 0, 0);
    while (!(sys(K_SifGetReg, IOP_FLAGS, 0, 0, 0) & STARTED)) {
    }
}

// The file's program is put in memory by the IOP's loading service. Where it starts, or 0.
static u32 load(const char *name, u32 *gp) {
    // Asked for until it's there: the IOP says it's started before its list of modules
    // has reached the loading service
    u32 buffer, server = 0;
    for (u32 tries = 0; tries < 2000 && !(server = bind(LOAD_SERVICE, &buffer)); ++tries) {
        for (volatile u32 wait = 0; wait < 20000; ++wait) {
        }
    }
    if (!server) {
        return 0;
    }
    struct Program *asked = (struct Program *)((u32)&program | 0x20000000);
    asked->entry = asked->gp = 0;
    u32 at = 0;
    for (; at < sizeof asked->name - 1 && name[at]; ++at) {
        asked->name[at] = name[at];
    }
    for (; at < sizeof asked->name; ++at) {
        asked->name[at] = 0;
    }
    for (at = 0; at < sizeof asked->part; ++at) {
        asked->part[at] = at < 3 ? "all"[at] : 0;
    }
    const u32 *result = call(server, buffer, LOAD_PROGRAM, &program, sizeof program, 8);
    *gp = result[1];
    return result[0];
}

void stay_stage_main(void) {
    say("stay: the game asks for a program by LoadExecPS2, and the part starts it: ");
    say(kept.count > 0 ? kept.text[0] : "(none)");
    say("\n");
    for (volatile u32 *at = (volatile u32 *)0x00100000; at < (volatile u32 *)0x02000000; ++at) {
        *at = 0;
    }
    for (volatile u32 *at = (volatile u32 *)0x70000000; at < (volatile u32 *)0x70004000; ++at) {
        *at = 0;
    }
    restart_iop();
    say("stay: the IOP is started again for it\n");
    start_link(1);
    say("stay: the link is up\n");
    // The link's three words for the IOP that's just started, as the kernel's own loader
    // was watched to leave them for the next program's library
    sys(K_SifSetReg, 0x80000000, (u32)sys(K_SifGetReg, IOP_BUFFER, 0, 0, 0), 0, 0);
    sys(K_SifSetReg, 0x80000001, (u32)in, 0, 0);
    sys(K_SifSetReg, 0x80000002, 1, 0, 0);
    u32 gp = 0;
    const u32 entry = kept.count > 0 ? load(kept.text[0], &gp) : 0;
    if (entry) {
        say("stay: it's loaded, and is started through the part\n");
        sys(K_FlushCache, 0, 0, 0, 0);
        sys(K_FlushCache, 2, 0, 0, 0);
        sys(K_ExecPS2, entry, gp, (u32)kept.count, (u32)kept.text);
    }
    say("stay: the IOP didn't load it: left to the kernel's own LoadExecPS2, without the part\n");
    stay_entry[9] = 1;
    sys(K_LoadExecPS2, (u32)kept.text[0], (u32)(kept.count - 1), (u32)&kept.text[1], 0);
    for (;;) {
    }
}
