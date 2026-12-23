// The part that stays on the EE through a game, as a trial of it (docs/games.md): a
// handler for the vertical blank that the way in (entry.S) adds before the game starts.
//
// It does two things, both over the link to the IOP by the kernel's own calls.
//
// It gets ps2mcp's modules onto the IOP, since the game's restart of the IOP leaves none
// there. Their bytes are in the EE's memory above the part, where the starter left them
// with a table of them. Once the IOP has come up the part binds the IOP's services for
// memory and for loading, and then for each module asks the IOP for memory, sends the
// bytes there, has the loading service start what's there with the module's arguments,
// and gives the memory back: by the remote call's packets made by hand, as a program's
// library makes them. The answers to those come to the game's own library, which fills in
// the record the packets name, as it would its own. The layouts are the ones PS2SDK's
// public headers give.
//
// And it answers ps2mcp.irx as the loader's own resident does (console/ee/loader.c): the
// module sends a request to the mailbox in the EE's memory, whose address is one of its
// arguments, and sets a bit of the link's flags. Each field the handler looks at the bit,
// and answers a READ or a WRITE of the EE's main memory above the kernel's to where the
// request says. The rest of what the loader's resident does (sequences, pictures, the
// debugger, the kernel's memory and what isn't main memory) is answered as unsupported or
// a bad address.
//
// Once a second it says on the EE's serial port, which Project Emotion's emulator shows,
// where it has got to and whether its own bytes are as they were.

typedef unsigned int u32;
typedef int s32;
typedef unsigned char u8;

#define SERIAL (*(volatile u8 *)0x1000F180) // As a program reaches the hardware, which a handler can too
#define IOP_FLAGS (*(volatile u32 *)0x1000F230)
// Memory as the link's transfers leave and find it, past the cache
#define PAST_CACHE(address) ((void *)((u32)(address) | 0x20000000))

// clang-format off
enum {
    MAILBOX = 0x00088000,         // Where ps2mcp.irx sends a request
    REPLY = 0x0008C040,           // Where the answer is put together
    SCRATCH = 0x00090080,         // Thirty-two bytes the trial's asker writes its tally to
    TABLE = 0x00090100,           // The starter's table of the modules
    FLAG_REQUEST = 0x400,         // The bit of the link's flags ps2mcp.irx sets for a request
    FLAG_REBOOT = 0x800,          // And for the console to be started again from its ROM
    FLAG_HOST = 0x1000,           // And once a host has said hello to it
    FLAG_LEFT = 0x2000,           // And once it has shut the bay down, asked to by FLAG_LEAVING the other way
    FLAG_LEAVING = 0x200,
    LEAVE = 180,                  // Fields ps2mcp.irx is given to shut the bay down in, if it's there at all
    WATCHDOG = 0x000900C0,        // The starter's word: the seconds a host is given to say hello, or 0
    FLAG_HELD = 0x100,            // The bit of the flags the other way that says the game is held
    MOST = 16384,                 // The most a request reads or writes
    PROGRAMS_MEMORY = 0x00080000, MAIN_MEMORY = 0x02000000, // Where the kernel's memory ends, and all of it
    IOP_IS_UP = 0x40000,          // The flag a program waits on after it restarts the IOP
    IOP_BUFFER = (s32)0x80000000, // The link's numbered word with the IOP's buffer for commands
    END = (s32)0x80000008, BIND = (s32)0x80000009, CALL = (s32)0x8000000A,
    MEMORY_SERVICE = (s32)0x80000003, GIVE_MEMORY = 1, FREE_MEMORY = 2,
    LOADING_SERVICE = (s32)0x80000006, LOAD_FROM_MEMORY = 6,
    NO_ANSWER = (s32)0xA5A5A5A5, // Left where a call's answer goes, to tell when one has come
    WITH_INTERRUPT = 0x44, // A transfer's flags for a command: PS2SDK's SIF_DMA_ERT | SIF_DMA_INT_O
    PATIENCE = 60,                // Fields before a bind is tried again
    EARLY = 20,                   // Fields after the IOP is up before the first bind
    QUICK = 180,                  // Fields a module's load is given before the service is taken not to have the call
    // SETTLE, from the build: fields after the IOP is up before the modules are loaded
    NO_FLAG = 600,                // Fields with the flag down before the IOP is taken to be up without it
    LONG = 1200,                  // Fields a module is given to start in
    OK = 0, UNSUPPORTED = -1, BAD_REQUEST = -2, BAD_ADDRESS = -3, // The protocol's statuses
};
// clang-format on

struct Transfer {
    void *from;
    void *to;
    s32 size, flags;
};
struct Command { // A command's header on the link
    u32 sizes;   // The packet's size in the low byte, the data's in the rest
    void *data_to;
    s32 number;
    u32 option;
};
struct Client { // What the library keeps of a service it has bound
    void *packet;
    u32 call_id;
    s32 semaphore;
    u32 mode;
    u32 command;
    void *buffer;
    void *second_buffer;
    void *end_function;
    void *end_argument;
    void *server;
};
struct Packet { // A bind's or a call's, 64 bytes
    struct Command command;
    s32 record;
    void *packet;
    s32 call_id;
    struct Client *client;
    s32 word[8]; // A bind: the service. A call: the function, sent size, answer's place and size, mode, server
};
struct Load { // The loading service's argument for a module in the IOP's memory
    u32 at;
    s32 arguments_size;
    char unused[252], arguments[252];
};
struct Module { // A row of the starter's table
    char name[12];
    u32 at, size, arguments_at, arguments_size;
};
struct Table {
    u32 count;
    struct Module module[8];
};
struct Asked {                             // ps2mcp.irx's request, as the loader's resident takes it
    u32 sequence, reply_to, done_to, what; // What: 0 a READ, 1 a WRITE, and more this part hasn't
    u8 space, width;
    unsigned short reserved;
    u32 address, count, unused;
    u8 data[MOST];
};
struct Reply {
    u32 sequence;
    s32 status;
    u32 length, unused;
    u8 data[MOST];
};

s32 stay_set_dma(struct Transfer *transfers, s32 count);
s32 stay_get_reg(s32 number);

extern u8 stay_entry[], stay_fixed_end[];
enum {
    WAITING,
    BINDING_MEMORY,
    BINDING_LOADER,
    ASKING_MEMORY,
    LOADING,
    FREEING,
    SERVING,
    GAVE_UP,
    ASKING_FOR_HANDLER,
    SETTLING,
    ASKING_TO_LEAVE,
    TAKING_BACK
};
static const char *const names[] = {"waiting",
                                    "binding the memory's service",
                                    "binding the loading service",
                                    "asking for memory",
                                    "loading",
                                    "giving memory back",
                                    "serving",
                                    "gave up",
                                    "asking for memory for a handler",
                                    "letting the game settle",
                                    "asking for memory to leave a driver in",
                                    "taking a driver back"};
u32 stay_starts; // Programs started through the way in (entry.S)
static u32 starts_seen, up_at, fresh, left;
static u32 leaving_since;
static u32 iop_restarts, gave_up_in, gave_up_at;
static const char *gave_up_why = "";
static u32 watch_fields, host_met; // The watch for a host: the fields it's given, and whether one has come
static u32 ticks, sum_at_first, modules_at_first, state, since, answered, loads, module, module_at, flag_was,
    flag_since;
static struct Client memory_client __attribute__((aligned(64)));
static struct Client loader_client __attribute__((aligned(64)));
static struct Packet packet __attribute__((aligned(64)));
static struct Load load __attribute__((aligned(64)));
// What's sent to the memory's service, and what each call answers: each on a 16th byte,
// since what the link brings is put down on one whatever address it's given
static s32 memory[4] __attribute__((aligned(64)));
static s32 given[4] __attribute__((aligned(64)));
static s32 loaded[4] __attribute__((aligned(64)));
static s32 freed[4] __attribute__((aligned(64)));
static s32 handler_at[4] __attribute__((aligned(64)));
static s32 left_at[4] __attribute__((aligned(64)));
static u32 done[4] __attribute__((aligned(64)));
#define ANSWER(to) (((volatile s32 *)PAST_CACHE(to))[0])

static void say(const char *text) {
    for (; *text; ++text) {
        SERIAL = (u8)*text;
    }
}

static void say_number(u32 value) {
    char digits[9];
    for (int i = 0; i < 8; ++i) {
        digits[i] = "0123456789abcdef"[value >> (28 - 4 * i) & 15];
    }
    digits[8] = 0;
    say(digits);
}

// Its own instructions and what they read, added up: what changes comes after
static u32 sum_of(const u8 *at, const u8 *end) {
    u32 total = 0;
    for (; at < end; ++at) {
        total = total * 31 + *at;
    }
    return total;
}

// (after the way in's eight words, which the starter and stay_exec write)
static u32 sum(void) {
    return sum_of(stay_entry + 40, stay_fixed_end);
}

// The table and every module's bytes
static u32 sum_of_modules(void) {
    const struct Table *table = (const struct Table *)TABLE;
    u32 total = sum_of((const u8 *)table, (const u8 *)(table + 1));
    for (u32 i = 0; i < table->count && i < 8; ++i) {
        total += sum_of((const u8 *)table->module[i].at, (const u8 *)table->module[i].at + table->module[i].size);
    }
    return total;
}

// A packet sent to the IOP as a command, with the bytes that go with it if any
static void send(struct Client *client, s32 number, void *data, void *data_to, u32 data_size) {
    struct Packet *out = PAST_CACHE(&packet);
    struct Transfer transfers[2];
    s32 count = 0;
    out->command.sizes = sizeof packet | data_size << 8;
    out->command.data_to = data_size ? data_to : 0;
    out->command.number = number;
    out->command.option = 0;
    out->record = 2;
    out->packet = &packet;
    out->call_id = (s32)++client->call_id;
    out->client = client;
    client->packet = &packet;
    client->semaphore = -1; // Nobody waits: the handler looks again each field
    client->end_function = 0;
    if (data_size) {
        transfers[count++] = (struct Transfer){data, data_to, (s32)data_size, 0};
    }
    transfers[count++] = (struct Transfer){&packet, (void *)stay_get_reg(IOP_BUFFER), sizeof packet, WITH_INTERRUPT};
    stay_set_dma(transfers, count);
}

static void bind(struct Client *client, s32 service) {
    struct Packet *out = PAST_CACHE(&packet);
    client->server = 0;
    out->word[0] = service;
    send(client, BIND, 0, 0, 0);
}

// A call of a service bound: what's sent, and where the answer is to come
static void call(struct Client *client, s32 function, void *sent, u32 sent_size, void *answer_at, u32 answer_size) {
    struct Packet *out = PAST_CACHE(&packet);
    ANSWER(answer_at) = NO_ANSWER;
    out->word[0] = function;
    out->word[1] = (s32)sent_size;
    out->word[2] = (s32)answer_at;
    out->word[3] = (s32)answer_size;
    out->word[4] = 1;
    out->word[5] = (s32)client->server;
    send(client, CALL, sent, client->buffer, sent_size);
}

static const struct Module *this_module(void) {
    return &((const struct Table *)TABLE)->module[module];
}

static void ask_memory(void) {
    ((s32 *)PAST_CACHE(memory))[0] = (s32)this_module()->size;
    call(&memory_client, GIVE_MEMORY, memory, 16, given, 16);
    state = ASKING_MEMORY, since = ticks;
}

// The processor's mode as the kernel has it, for the kernel's side of memory: a handler is
// called as a program is, with interrupts off, and a program may say so in the status
// register and unsay it after
static u32 kernel_mode(void) {
    u32 status;
    __asm__ volatile("mfc0 %0, $12" : "=r"(status));
    __asm__ volatile("mtc0 %0, $12\n sync.p" : : "r"(status & ~0x18u));
    return status;
}

static void mode_back(u32 status) {
    __asm__ volatile("mtc0 %0, $12\n sync.p" : : "r"(status));
}

// The module's bytes are on the IOP: has them loaded and started
static void send_load(void) {
    const struct Module *const now = this_module();
    struct Load *asked = PAST_CACHE(&load);
    asked->at = module_at;
    asked->arguments_size = (s32)now->arguments_size;
    for (u32 i = 0; i < now->arguments_size && i < sizeof asked->arguments; ++i) {
        asked->arguments[i] = ((const char *)now->arguments_at)[i];
    }
    call(&loader_client, LOAD_FROM_MEMORY, &load, sizeof load, loaded, 8);
    state = LOADING, since = ticks;
}

// An early game's loading service hasn't the call that loads from memory, and answers it
// with nothing, though the module loader under it can. The service is given a handler of
// ours (lmb.S) that answers that call and passes every other to the one that was there.
// The IOP's memory is the EE's to read and write at 0x1C000000. Returns what's wrong, or
// nothing.
extern u8 lmb_bin[];
extern u32 size_lmb_bin;
static u32 handler_given;

// A game's own files that are answered as modules that left (lmb.S): its driver for the
// network adapter's Ethernet, which ps2mcp's own has. The game then finds no network, and
// that's the price of ps2mcp beside it. Twelve bytes each with the end.
// The first is the game's driver for the bay, which ps2mcp's goes in place of.
static const char refused[][12] = {"DEV9.IRX", "SMAP.IRX"};
static u32 can_answer_six, answers_six;

static const char *give_handler(u32 at) {
    volatile u32 *const iop = (volatile u32 *)0xBC000000;
    volatile u32 *const server = (volatile u32 *)(0xBC000000 + ((u32)loader_client.server & 0x1FFFFC));
    const char *problem = 0;
    const u32 status = kernel_mode();
    u32 table = 0;
    // The module loader's table of what it gives: its name after a version, then the functions
    for (u32 i = 0; i < 0x200000 / 4 - 16 && !table; ++i) {
        if (iop[i + 3] == 0x6C646F6D && iop[i + 4] == 0x0064616F && iop[i + 5] - 1 < 0x1FFFFF &&
            !(iop[i + 5] & 3)) { // "modload"
            table = i;
        }
    }
    u32 functions = 0;
    while (table && functions < 16 && iop[table + 5 + functions] - 1 < 0x1FFFFF) {
        ++functions;
    }
    if ((u32)server[0] != (u32)LOADING_SERVICE) {
        problem = "the loading service isn't where it said, for";
    } else {
        volatile u8 *const to = (volatile u8 *)(0xBC000000 + at);
        for (u32 i = 0; i < size_lmb_bin; ++i) {
            to[i] = lmb_bin[i];
        }
        volatile u32 *const words = (volatile u32 *)to;
        words[0] = server[1];
        can_answer_six = functions >= 11;
        if (can_answer_six) {
            words[1] = iop[table + 5 + 10]; // LoadModuleBuffer
            words[2] = iop[table + 5 + 8];  // StartModule
        }
        for (u32 name = 0; name < sizeof refused / sizeof refused[0] && name < 4; ++name) {
            for (u32 i = 0; i < 12; ++i) {
                to[24 + name * 12 + i] = (u8)refused[name][i];
            }
        }
        server[1] = at + 84;
        handler_given = at;
    }
    mode_back(status);
    return problem;
}

// The word of the handler given that has it answer a load from memory itself
static void answer_six(void) {
    const u32 status = kernel_mode();
    ((volatile u32 *)(0xBC000000 + handler_given))[5] = 1;
    mode_back(status);
    answers_six = 1;
}

// ps2mcp's driver for the bay, left in the IOP's memory for the handler given to load in
// place of a game's own
static void leave_ours(u32 at) {
    const u32 status = kernel_mode();
    ((volatile u32 *)(0xBC000000 + handler_given))[19] = at;
    mode_back(status);
}

// Takes it back: the module's number if the handler loaded it, 0 if it wasn't asked for
static u32 take_ours_back(void) {
    const u32 status = kernel_mode();
    volatile u32 *const words = (volatile u32 *)(0xBC000000 + handler_given);
    words[19] = 0;
    const u32 is = words[20];
    mode_back(status);
    return is;
}

// How many loads the handler given has answered as modules that left
static u32 refusals(void) {
    if (!handler_given) {
        return 0;
    }
    const u32 status = kernel_mode();
    const u32 count = ((volatile u32 *)(0xBC000000 + handler_given))[18];
    mode_back(status);
    return count;
}

static void give_up(const char *why) {
    say("stay: gave up, ");
    say(why);
    say(" ");
    say(this_module()->name);
    say(" while ");
    say(names[state]);
    say("\n");
    if (handler_given) { // How far the IOP got in the handler it was given, and what the last step gave
        const u32 status = kernel_mode();
        const volatile u32 *const words = (const volatile u32 *)(0xBC000000 + handler_given);
        const u32 reached = words[3], last = words[4],
                  is = ((const volatile u32 *)(0xBC000000 + ((u32)loader_client.server & 0x1FFFFC)))[1];
        mode_back(status);
        say("stay: the handler given reached ");
        say_number(reached);
        say(", the last step gave ");
        say_number(last);
        say(", and the service's handler is ");
        say_number(is);
        say("\n");
    }
    gave_up_in = state, gave_up_at = module, gave_up_why = why;
    state = GAVE_UP;
}

// The modules, one step a field at most
static void load_modules(void) {
    const struct Module *const now = this_module();
    const u32 count = ((const struct Table *)TABLE)->count;
    // Early only on an IOP seen to come up: one that's been there a while may be about to
    // be restarted by a program just started, and what's asked of it then stops the restart
    if (state == WAITING && ticks - since >= (fresh ? EARLY : SETTLE)) {
        bind(&memory_client, MEMORY_SERVICE);
        state = BINDING_MEMORY, since = ticks;
    } else if (state == BINDING_MEMORY && memory_client.server) {
        bind(&loader_client, LOADING_SERVICE);
        state = BINDING_LOADER, since = ticks;
    } else if (state == BINDING_LOADER && loader_client.server) {
        if (handler_given) {
            state = SETTLING, since = ticks; // A program's start broke in: nothing new for this IOP
        } else {
            ((s32 *)PAST_CACHE(memory))[0] = (s32)((size_lmb_bin + 15) & ~15u);
            call(&memory_client, GIVE_MEMORY, memory, 16, handler_at, 16);
            state = ASKING_FOR_HANDLER, since = ticks;
        }
    } else if (state == ASKING_FOR_HANDLER && ANSWER(handler_at) != NO_ANSWER) {
        const u32 at = (u32)ANSWER(handler_at);
        const char *problem = at ? give_handler(at) : "the IOP had no memory for a handler, for";
        if (problem) {
            give_up(problem);
            return;
        }
        say("stay: the loading service has the part's handler in front of it\n");
        // The bay's driver is left with the handler now, for if the game asks for its own,
        // and everything is loaded once the game has settled
        if (can_answer_six && module == 0 && count && now->name[0] == 'd' && now->name[1] == 'e' &&
            now->name[2] == 'v' && now->name[3] == '9') {
            ((s32 *)PAST_CACHE(memory))[0] = (s32)now->size;
            call(&memory_client, GIVE_MEMORY, memory, 16, left_at, 16);
            state = ASKING_TO_LEAVE, since = ticks;
        } else {
            state = SETTLING, since = ticks;
        }
    } else if (state == ASKING_TO_LEAVE && ANSWER(left_at) != NO_ANSWER) {
        left = (u32)ANSWER(left_at);
        if (left) {
            struct Transfer transfer = {(void *)now->at, (void *)left, (s32)((now->size + 15) & ~15u), 0};
            stay_set_dma(&transfer, 1);
            leave_ours(left);
        }
        state = SETTLING, since = ticks;
    } else if (state == SETTLING && ticks - up_at >= SETTLE && left) {
        // What was left is taken back and its memory given back. If the handler loaded it,
        // the bay's driver is in and the rest follow.
        const u32 is = take_ours_back();
        if (is) {
            say("stay: the game asked for its own driver for the bay and was given ps2mcp's, ");
            say_number(is);
            say("\n");
            module = 1;
        }
        ((s32 *)PAST_CACHE(memory))[0] = (s32)left;
        call(&memory_client, FREE_MEMORY, memory, 16, freed, 16);
        left = 0;
        state = TAKING_BACK, since = ticks;
    } else if ((state == SETTLING && ticks - up_at >= SETTLE) || (state == TAKING_BACK && ANSWER(freed) != NO_ANSWER)) {
        say(sum_of_modules() == modules_at_first ? "stay: the modules are whole\n"
                                                 : "stay: the modules are WRITTEN OVER\n");
        if (module < count) {
            ask_memory(); // From the next module, or where a program's start broke in
        } else {
            module = 0, ++loads, state = SERVING;
        }
    } else if (state == ASKING_MEMORY && ANSWER(given) != NO_ANSWER) {
        module_at = (u32)ANSWER(given);
        if (!module_at) {
            give_up("the IOP had no memory for");
            return;
        }
        // The bytes go as they are, and are there before the call that starts them
        struct Transfer transfer = {(void *)now->at, (void *)module_at, (s32)((now->size + 15) & ~15u), 0};
        stay_set_dma(&transfer, 1);
        send_load();
    } else if (state == LOADING && !answers_six && can_answer_six && ticks - since >= QUICK &&
               ANSWER(loaded) == NO_ANSWER) {
        // Unanswered for three seconds: a service that hasn't the call
        say("stay: the loading service doesn't answer a load from memory: the part's handler does from now\n");
        answer_six();
        send_load();
    } else if (state == LOADING && ANSWER(loaded) != NO_ANSWER) {
        say("stay: loaded ");
        say(now->name);
        say(" ");
        say_number((u32)ANSWER(loaded));
        say(" ");
        say_number((u32)((volatile s32 *)PAST_CACHE(loaded))[1]);
        say("\n");
        ((s32 *)PAST_CACHE(memory))[0] = (s32)module_at;
        call(&memory_client, FREE_MEMORY, memory, 16, freed, 16);
        state = FREEING, since = ticks;
    } else if (state == FREEING && ANSWER(freed) != NO_ANSWER) {
        ++module;
        if (module < count) {
            ask_memory();
        } else {
            module = 0, ++loads, state = SERVING;
        }
    } else if ((state == BINDING_MEMORY || state == BINDING_LOADER) && ticks - since >= PATIENCE) {
        state = WAITING, since = ticks; // A bind sent too soon is lost: again
    } else if ((state == ASKING_MEMORY || state == LOADING || state == FREEING || state == ASKING_FOR_HANDLER ||
                state == ASKING_TO_LEAVE || state == TAKING_BACK) &&
               ticks - since >= LONG) {
        give_up("no answer for");
    }
}

// Where a request's address is reached from the kernel's side, or nothing if it's none of
// what's known to be there: nothing here catches a bad address, so only these are touched.
// Main memory by any of its names (the kernel's own below 0x80000 included), through the
// cache unless the name is one that goes past it; the scratchpad; the EE's and the GS's
// registers; and the ROM, to read.
static u8 *reach(u32 address, u32 length, u32 writing) {
    const u32 names_it = address >> 28, place = address & 0x1FFFFFFF, end = place + length;
    if (address >= 0x70000000 && address + length <= 0x70004000 && address + length >= address) {
        return (u8 *)address;
    }
    if (names_it != 0x0 && names_it != 0x1 && names_it != 0x2 && names_it != 0x3 && names_it != 0x8 &&
        names_it != 0x9 && names_it != 0xA && names_it != 0xB) {
        return 0;
    }
    const u32 past_cache = names_it == 0x2 || names_it == 0x3 || names_it >= 0xA;
    if (end < place) {
        return 0;
    }
    if (end <= MAIN_MEMORY) {
        return (u8 *)(place | (past_cache ? 0xA0000000 : 0x80000000));
    }
    if (names_it == 0x2 || names_it == 0x3) {
        return 0; // Those two are names for main memory alone
    }
    if ((place >= 0x10000000 && end <= 0x10010000) || (place >= 0x12000000 && end <= 0x12002000) ||
        (place >= 0x1FC00000 && end <= 0x20000000 && !writing)) {
        return (u8 *)(place | 0xA0000000);
    }
    return 0;
}

// A request's accesses, each of exactly its width
static void access(u8 *at, u8 *data, u32 width, u32 count, u32 writing) {
    u8 *const from = writing ? data : at;
    u8 *const to = writing ? at : data;
    for (u32 i = 0; i < count; ++i) {
        const u32 step = i * (width ? width : 1);
        switch (width) {
        case 2:
            *(volatile unsigned short *)(to + step) = *(volatile unsigned short *)(from + step);
            break;
        case 4:
            *(volatile u32 *)(to + step) = *(volatile u32 *)(from + step);
            break;
        case 8:
            *(volatile unsigned long long *)(to + step) = *(volatile unsigned long long *)(from + step);
            break;
        case 16:
            __asm__ volatile("lq $8, 0(%0)\n sq $8, 0(%1)" : : "r"(from + step), "r"(to + step) : "$8", "memory");
            break;
        default:
            *(volatile u8 *)(to + step) = *(volatile u8 *)(from + step);
        }
    }
}

// ---------------------------------------------------------------------------------------
// Holding the game. The host's HALT has the processor's instruction breakpoint set on
// every address under 32 MiB, for user mode, which is how the loader holds a program it
// started (console/ee/loader.c): the next instruction a thread of the game's does raises
// the exception, stay_halt (entry.S) keeps every register, and the thread is sent to
// stay_landing in place of where it was, to wait there above every other thread. The
// game's interrupt handlers go on being called, this part's with them, and it answers the
// host as before: memory, the registers kept, and when to go on.
//
// A handler is called in user mode too, with interrupts off and on a stack of the
// kernel's, and it isn't a thread's to hold. The breakpoint finds the part's own handler
// first, since that's where it's set. So an instruction caught there is gone on with in
// kernel mode, where the breakpoint doesn't look, and it stays set: the handler finishes,
// the kernel returns to a thread, and that's where the game is held.
//
// The jump at the kernel's vector is put there by the starter, as a game is started.
struct Frame {
    u32 registers[32][4];
    u32 status, cause, epc, bad_address;
    unsigned long long hi, lo;
};
// stay_now is what the exception that's come has just kept, and what's gone on from if
// it isn't one to hold the game at; stay_frame is the held game's, kept apart, since
// more come through while it waits.
extern struct Frame stay_now, stay_frame;
volatile u32 stay_is_held; // Put down by stay_landing as it leaves
static volatile u32 go;    // What the host has said to do: DEBUG_CONTINUE or DEBUG_STEP
static u32 holds, passed, halting;
// clang-format off
enum { DEBUG_STATE = 0, DEBUG_FLAGS = 1, DEBUG_REGISTERS = 2, DEBUG_CONTINUE = 3, DEBUG_STEP = 4, DEBUG_HALT = 5,
       DEBUG_WATCH = 6, DEBUG_EXTRA = 7, DEBUG_EXTRA_SET = 8, DEBUG_VU0 = 9, DEBUG_VU0_SET = 10 };
#define HELD_FLAGS (*(volatile u32*)0x1000F220)
#define BREAK_INSTRUCTION 0x0000000Du

void stay_landing(void);
void stay_crash(void);
void stay_flush(s32 what);         // FlushCache, as a thread calls it
void stay_flush_handler(s32 what); // and as a handler does
void stay_common(s32 code, void* handler);
void stay_refill(s32 code, void* handler);

static void copy(void* to, const void* from, u32 size) {
    for (u32 i = 0; i < size; ++i) {
        ((u8*)to)[i] = ((const u8*)from)[i];
    }
}
// clang-format on

// The exceptions a program dies of are asked of the kernel, as the loader asks for them:
// the TLB's, address and bus errors, break, reserved instruction, coprocessor unusable,
// overflow and trap. A break is how a step and a host's breakpoint come back, and the
// rest are a crash, which holds the game where it is for the host to look at. Called
// from the way in, at each program's start.
void stay_hooks(void) {
    static const u8 causes[] = {4, 5, 6, 7, 9, 10, 11, 12, 13};
    for (s32 i = 1; i <= 3; ++i) {
        stay_refill(i, stay_crash);
        stay_common(i, stay_crash);
    }
    for (u32 i = 0; i < sizeof causes; ++i) {
        stay_common(causes[i], stay_crash);
    }
}

// A watch is the processor's other breakpoint, the one on data: an address and a mask,
// whether loads, stores or both are caught, and for a value alone if asked, in user mode.
// There's one, and it stays through a hold. Its exception is the halt's.
static u32 watch_bits, watch_address, watch_mask, watch_value, watch_value_mask, watch_hit;

// The breakpoint registers as they're wanted now: the watch if there is one, and every
// instruction a program does under 32 MiB if the game is to be held. In kernel mode.
static void breakpoints(u32 halt) {
    const u32 control = watch_bits | (halt ? 1u << 31 | 1u << 26 | 1u << 17 : 0);
    __asm__ volatile("mtbpc %0\n sync.p\n mtiab $0\n mtiabm %1\n mtdab %2\n mtdabm %3\n mtdvb %5\n mtdvbm %6\n sync.p\n"
                     "mtbpc %4\n sync.p" : : "r"(1u << 15), "r"(0xFE000000), "r"(watch_address), "r"(watch_mask),
                                             "r"(control ? control : 1u << 15), "r"(watch_value),
                                             "r"(watch_value_mask));
}

// The registers a frame hasn't: the FPU's, the halves of HI and LO the R5900 added, and
// the shift amount. They're a thread's, so they're kept from the held thread as it lands,
// before anything else is done there, and put back as it leaves, changed if the host
// changed them. COP0's are read when asked for, and VU0's are the console's, read and set
// as they are.
struct Extra {
    u32 fpr[32];
    u32 fcr31, acc, fcr0, sa;
    unsigned long long hi1, lo1;
    u32 cop0[32];
};
#define EXTRA_SET 160 // What of it the host can set: all but COP0
static struct Extra extra;

static void extra_keep(struct Extra *extra) {
    __asm__ volatile(".set push\n .set noreorder\n .set noat\n"
                     ".irp n,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31\n"
                     "swc1 $f\\n, (\\n*4)(%0)\n .endr\n"
                     "cfc1 $t0, $31\n sw $t0, 128(%0)\n"
                     "cfc1 $t0, $0\n sw $t0, 136(%0)\n"
                     // The accumulator can't be read but as the sum of itself and a product.
                     "mtc1 $0, $f0\n madd.s $f1, $f0, $f0\n swc1 $f1, 132(%0)\n"
                     "lwc1 $f0, 0(%0)\n lwc1 $f1, 4(%0)\n"
                     "lw $t0, 128(%0)\n ctc1 $t0, $31\n"
                     "mfsa $t0\n sw $t0, 140(%0)\n"
                     "mfhi1 $t0\n sd $t0, 144(%0)\n mflo1 $t0\n sd $t0, 152(%0)\n"
                     ".set pop" : : "r"(extra) : "$8", "memory");
}

static void extra_put(const struct Extra *extra) {
    __asm__ volatile(".set push\n .set noreorder\n .set noat\n"
                     "lwc1 $f0, 132(%0)\n mtc1 $0, $f1\n adda.s $f0, $f1\n"
                     ".irp n,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31\n"
                     "lwc1 $f\\n, (\\n*4)(%0)\n .endr\n"
                     "lw $t0, 128(%0)\n ctc1 $t0, $31\n"
                     "lw $t0, 140(%0)\n mtsa $t0\n"
                     "ld $t0, 144(%0)\n mthi1 $t0\n ld $t0, 152(%0)\n mtlo1 $t0\n"
                     ".set pop" : : "r"(extra) : "$8");
}

struct Vu0 {
    u32 vf[32][4];
    u32 vi[16];
    u32 control[16];
};
#define VU0_SET 576
static struct Vu0 vu0_now __attribute__((aligned(16)));

static void vu0_read(struct Vu0 *vu0) {
    for (u32 i = 0; i < sizeof *vu0; ++i) {
        ((u8 *)vu0)[i] = 0;
    }
    __asm__ volatile(".set push\n .set noreorder\n"
                     ".irp n,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31\n"
                     "sqc2 $vf\\n, (\\n*16)(%0)\n .endr\n"
                     ".irp n,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15\n"
                     "cfc2 $t0, $\\n\n sw $t0, (512+\\n*4)(%0)\n .endr\n"
                     "cfc2 $t0, $16\n sw $t0, 576(%0)\n"
                     "cfc2 $t0, $17\n sw $t0, 580(%0)\n"
                     "cfc2 $t0, $18\n sw $t0, 584(%0)\n"
                     "cfc2 $t0, $20\n sw $t0, 592(%0)\n"
                     "cfc2 $t0, $21\n sw $t0, 596(%0)\n"
                     "cfc2 $t0, $22\n sw $t0, 600(%0)\n"
                     "cfc2 $t0, $26\n sw $t0, 616(%0)\n"
                     "cfc2 $t0, $27\n sw $t0, 620(%0)\n"
                     "cfc2 $t0, $28\n sw $t0, 624(%0)\n"
                     "cfc2 $t0, $29\n sw $t0, 628(%0)\n"
                     "cfc2 $t0, $31\n sw $t0, 636(%0)\n"
                     ".set pop" : : "r"(vu0) : "$8", "memory");
}

// vf0 and vi0 are what they are, whatever is written to them.
static void vu0_write(const struct Vu0 *vu0) {
    __asm__ volatile(".set push\n .set noreorder\n"
                     ".irp n,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31\n"
                     "lqc2 $vf\\n, (\\n*16)(%0)\n .endr\n"
                     ".irp n,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15\n"
                     "lw $t0, (512+\\n*4)(%0)\n ctc2 $t0, $\\n\n .endr\n"
                     ".set pop" : : "r"(vu0) : "$8");
}

// COP0 as it is now, but for what the exception left, which is the held game's. In kernel mode.
static void extra_cop0(u32 *into) {
    for (u32 i = 0; i < 32; ++i) {
        into[i] = 0;
    }
    __asm__ volatile("mfc0 %0, $0" : "=r"(into[0]));
    __asm__ volatile("mfc0 %0, $1" : "=r"(into[1]));
    __asm__ volatile("mfc0 %0, $2" : "=r"(into[2]));
    __asm__ volatile("mfc0 %0, $3" : "=r"(into[3]));
    __asm__ volatile("mfc0 %0, $4" : "=r"(into[4]));
    __asm__ volatile("mfc0 %0, $5" : "=r"(into[5]));
    __asm__ volatile("mfc0 %0, $6" : "=r"(into[6]));
    __asm__ volatile("mfc0 %0, $8" : "=r"(into[8]));
    __asm__ volatile("mfc0 %0, $9" : "=r"(into[9]));
    __asm__ volatile("mfc0 %0, $10" : "=r"(into[10]));
    __asm__ volatile("mfc0 %0, $11" : "=r"(into[11]));
    __asm__ volatile("mfc0 %0, $12" : "=r"(into[12]));
    __asm__ volatile("mfc0 %0, $13" : "=r"(into[13]));
    __asm__ volatile("mfc0 %0, $14" : "=r"(into[14]));
    __asm__ volatile("mfc0 %0, $15" : "=r"(into[15]));
    __asm__ volatile("mfc0 %0, $16" : "=r"(into[16]));
    __asm__ volatile("mfc0 %0, $23" : "=r"(into[23]));
    __asm__ volatile("mfc0 %0, $24" : "=r"(into[24]));
    __asm__ volatile("mfc0 %0, $25" : "=r"(into[25]));
    __asm__ volatile("mfc0 %0, $28" : "=r"(into[28]));
    __asm__ volatile("mfc0 %0, $29" : "=r"(into[29]));
    __asm__ volatile("mfc0 %0, $30" : "=r"(into[30]));
    into[8] = stay_frame.bad_address;
    into[12] = stay_frame.status;
    into[13] = stay_frame.cause;
    into[14] = stay_frame.epc;
}

// A step is the instruction the game is at and no more: where that leaves it is worked
// out (after a branch and the instruction in its delay slot, wherever the branch goes), a
// break is put there, and the game is sent on; the break brings it back and is taken out.
static u32 step_address, step_word;
static struct Frame stepping; // The frame the branch is worked out from, its link thrown away

static long long register_of(int number) {
    return (long long)(stepping.registers[number][0] | (unsigned long long)stepping.registers[number][1] << 32);
}

static void set_register(int number, long long value) {
    (void)number, (void)value; // The link is made by the instruction itself, when it's done
}

// Where the branch at `at` goes, its link made, or 0 if it isn't a branch this knows.
static u32 branch_target(u32 at) {
    u32 instruction = *(u32 *)at;
    u32 op = instruction >> 26, rs = instruction >> 21 & 31, rt = instruction >> 16 & 31;
    u32 taken = at + 4 + ((int)(short)instruction << 2), fcr31;
    long long a = register_of(rs), b = register_of(rt);
    int condition;

    switch (op) {
    case 0:
        if ((instruction & 0x3f) == 8) // jr
            return (u32)a;
        if ((instruction & 0x3f) == 9) { // jalr
            set_register(instruction >> 11 & 31, (int)(at + 8));
            return (u32)a;
        }
        return 0;
    case 1:
        if ((rt & 0x0c) || (rt & 0x10 && rt & 0x0c))
            return 0;
        condition = rt & 1 ? a >= 0 : a < 0; // bgez and bltz, likely or not, linking or not
        if (rt & 0x10)
            set_register(31, (int)(at + 8));
        break;
    case 2: // j
    case 3: // jal
        if (op == 3)
            set_register(31, (int)(at + 8));
        return ((at + 4) & 0xf0000000) | (instruction & 0x03ffffff) << 2;
    case 4:
    case 20:
        condition = a == b;
        break;
    case 5:
    case 21:
        condition = a != b;
        break;
    case 6:
    case 22:
        condition = a <= 0;
        break;
    case 7:
    case 23:
        condition = a > 0;
        break;
    case 17:
        if (rs != 8) // bc1f and bc1t, likely or not
            return 0;
        fcr31 = extra.fcr31;
        condition = (fcr31 >> 23 & 1) == (rt & 1);
        break;
    default:
        return 0;
    }
    return condition ? taken : at + 8;
}

static void break_take(void) {
    if (step_address) {
        *(u32 *)step_address = step_word;
        step_address = 0;
        stay_flush(0);
        stay_flush(2);
    }
}

// Whether an exception found a handler and not a thread. A handler is called on a stack
// of the kernel's, under where programs are (0x81F70 under BIOS 1.10 and 2.00 both), with
// interrupts off in Status. The kernel's own few instructions that call it, at 0x81Fxx,
// begin on the thread's stack with interrupts off, so they're told by where they are. A
// thread of the game's with interrupts off in Status is neither, and is held: taken for a
// handler it would be sent on in kernel mode and never held.
static u32 in_handler(const struct Frame *frame) {
    return frame->registers[29][0] < 0x00100000 || (!(frame->status & 1) && frame->epc < 0x00100000);
}

// Called by stay_halt, in the kernel, with the registers in stay_now
void *stay_on_halt(struct Frame *now) {
    u32 control;
    __asm__ volatile("mfbpc %0" : "=r"(control));
    const u32 data = control & 6; // A load or a store was what raised it
    if (in_handler(now) || stay_is_held) {
        now->status &= ~0x18u; // On in kernel mode, where neither breakpoint looks
        ++passed;
        return 0;
    }
    halting = 0;
    breakpoints(0); // The halt is off, the watch stays, and what was hit is forgotten
    copy(&stay_frame, now, sizeof stay_frame);
    stay_frame.cause &= ~0x7Cu; // No exception's code: a halt
    if (data) {
        stay_frame.cause |= 23 << 2; // The code MIPS has for a watch
        stay_frame.bad_address = watch_address;
        watch_hit = data >> 1;
    }
    if (stay_frame.cause & 1u << 30) { // In a delay slot, said as the first level says it
        stay_frame.cause |= 1u << 31;
    }
    stay_is_held = 1;
    return stay_landing;
}

// Called by stay_crash, in the kernel: an exception of the game's that the kernel would
// have stopped at. In a thread, the game is held there, whatever it was: a step's break,
// a breakpoint of the host's, or what the game dies of. In a handler, or in the thread
// that's waiting held, there's no thread to wait in its place: it's said on the serial
// line and stopped at, as the kernel would have.
void *stay_on_crash(struct Frame *now) {
    if (in_handler(now) || stay_is_held) {
        say("stay: an exception that can't be held, cause ");
        say_number(now->cause);
        say(" at ");
        say_number(now->epc);
        say(" address ");
        say_number(now->bad_address);
        say(" status ");
        say_number(now->status);
        say(" sp ");
        say_number(now->registers[29][0]);
        say(stay_is_held ? " while held" : " in a handler");
        say("\n");
        for (;;) {
        }
    }
    halting = 0;
    breakpoints(0);
    copy(&stay_frame, now, sizeof stay_frame);
    stay_is_held = 1;
    return stay_landing;
}

// Called by stay_landing, in the game's thread, before anything else
void stay_landed(void) {
    extra_keep(&extra);
    break_take();
    // Asked for again at each hold: a game may ask for the exceptions itself after its
    // start, for a screen of its own to die at (Shadow of the Colossus does), and a step's
    // break then went there and never came back. From the first hold on they're the part's.
    stay_hooks();
}

// And then, above every other thread, to wait
void stay_held(void) {
    go = 0;
    ++holds;
    HELD_FLAGS = FLAG_HELD;
    while (!go) {
    }
}

// And as it leaves, at its own priority again
void stay_leaving(void) {
    if (go == DEBUG_STEP) {
        copy(&stepping, &stay_frame, sizeof stepping);
        const u32 to = branch_target(stay_frame.epc);
        step_address = to ? to : stay_frame.epc + 4;
        step_word = *(u32 *)step_address;
        *(u32 *)step_address = BREAK_INSTRUCTION;
        stay_flush(0);
        stay_flush(2);
    }
    extra_put(&extra);
}

// The debugger's request: the answer is four words, and the frame or the registers asked for
static void answer_debug(struct Asked *asked, struct Reply *reply) {
    u32 other = 0;
    reply->status = OK;
    switch (asked->address) {
    case DEBUG_STATE:
    case DEBUG_FLAGS:
        break; // A game's exceptions always hold it: there's nothing to end it into
    case DEBUG_REGISTERS:
        if (!stay_is_held || go) {
            reply->status = BAD_REQUEST;
        } else {
            const u32 status = stay_frame.status; // The exception's own, which the going on needs
            copy(&stay_frame, asked->data, sizeof stay_frame);
            stay_frame.status = status;
        }
        break;
    case DEBUG_CONTINUE:
    case DEBUG_STEP:
        if (!stay_is_held || go) {
            reply->status = BAD_REQUEST;
        } else {
            go = asked->address;
        }
        break;
    case DEBUG_HALT:
        if (!stay_is_held) {
            halting = 1;
            const u32 status = kernel_mode();
            breakpoints(1);
            mode_back(status);
        }
        break;
    case DEBUG_WATCH: {
        u32 what[4];
        copy(what, asked->data, sizeof what);
        const u32 how = asked->count;
        watch_bits = how & 3 ? (how & 1 ? 1u << 30 : 0) | (how & 2 ? 1u << 29 : 0) | 1u << 21 | 1u << 16 : 0;
        if (watch_bits && how & 4) {
            watch_bits |= 1u << 28;
        }
        watch_address = what[0] & what[1];
        watch_mask = what[1];
        watch_value = how & 4 ? what[2] : 0;
        watch_value_mask = how & 4 ? what[3] : 0;
        const u32 status = kernel_mode();
        breakpoints(halting);
        mode_back(status);
        break;
    }
    case DEBUG_EXTRA:
    case DEBUG_EXTRA_SET:
    case DEBUG_VU0:
    case DEBUG_VU0_SET:
        if (!stay_is_held || go) {
            reply->status = BAD_REQUEST;
            break;
        }
        other = asked->address >= DEBUG_VU0 ? 2 : 1;
        if (asked->address == DEBUG_EXTRA_SET) {
            copy(&extra, asked->data, EXTRA_SET);
        } else if (asked->address == DEBUG_VU0_SET) {
            copy(&vu0_now, asked->data, VU0_SET);
            const u32 status = kernel_mode();
            vu0_write(&vu0_now);
            mode_back(status);
        }
        break;
    default:
        reply->status = BAD_REQUEST;
    }
    u32 *words = (u32 *)reply->data;
    words[0] = stay_is_held && !go;
    words[1] = holds;
    words[2] = 1;                                                // Its exceptions hold it
    words[3] = 1 | watch_hit << 8 | (watch_bits ? 1u << 16 : 0); // The game is a program that's running
    if (other == 2) {
        const u32 status = kernel_mode();
        vu0_read(&vu0_now);
        mode_back(status);
        copy(words + 4, &vu0_now, sizeof vu0_now);
        reply->length = 16 + sizeof vu0_now;
    } else if (other == 1) {
        const u32 status = kernel_mode();
        extra_cop0(extra.cop0);
        mode_back(status);
        copy(words + 4, &extra, sizeof extra);
        reply->length = 16 + sizeof extra;
    } else {
        copy(words + 4, &stay_frame, sizeof stay_frame);
        reply->length = 16 + sizeof stay_frame;
    }
}

// The console started again from its ROM, as the loader does it (reboot_console): the IOP
// is asked first, with the command a kernel's own loader sends it, and waited for, though
// not for ever; then, in kernel mode, to the processor's reset vector with Status as a
// reset leaves it. From the handler, with nothing of the game's asked: it's what gets the
// console back from a game without its button, to whatever it starts by itself.
static void reboot(void) {
    static u32 command[32] __attribute__((aligned(64)));
    static const char how[] = "rom0:UDNL rom0:EELOADCNF";
    u32 *out = PAST_CACHE(command);
    for (u32 i = 0; i < 32; ++i) {
        out[i] = 0;
    }
    out[0] = 16 + 22 * 4;
    out[2] = 0x80000003; // The IOP's own command for starting again
    out[4] = sizeof how;
    for (u32 i = 0; i < sizeof how; ++i) {
        ((char *)&out[6])[i] = how[i];
    }
    say("stay: the console is started again from its ROM\n");
    struct Transfer transfer = {command, (void *)stay_get_reg(IOP_BUFFER), 16 + 22 * 4, WITH_INTERRUPT};
    IOP_FLAGS = 0x70000; // The IOP's flags put down: the one seen after is the new IOP's
    for (u32 i = 0; i < 1000 && !stay_set_dma(&transfer, 1); ++i) {
    }
    for (volatile u32 i = 0; i < 20000000 && !(IOP_FLAGS & IOP_IS_UP); ++i) {
    }
    kernel_mode();
    __asm__ volatile(".set push\n.set noreorder\n"
                     "lui $8, 0x0040\n" // The ROM's vectors, and the error level
                     "ori $8, $8, 0x0004\n"
                     "mtc0 $8, $12\n"
                     "sync.p\n"
                     "lui $8, 0xbfc0\n"
                     "jr $8\n"
                     "nop\n.set pop\n");
    for (;;) {
    }
}

// The watch for a host. A game ps2mcp couldn't stay beside is a console nothing can reach:
// the IOP had no memory for a module, or a driver of the game's own is in the way, or the
// network never came up. Nobody may be at the console to press its button. So the starter
// can say how long a host is given: if none has said hello to ps2mcp.irx by then, the
// console is started again from its ROM, to whatever it starts by itself. One hello ends
// the watch for good: a host that leaves after it, or a game that restarts the IOP, is
// nothing to start a console again for.
// How the part was when the watch ran out, left in the EE's memory for whoever asks the
// console after it has started again: a start through the ROM doesn't clear the memory, and
// a console with nothing to read the serial port on has no other way to say why no host
// was met. Twenty-four words at four places, since what the console starts next may load
// over some: 'Left', the fields counted, the state and module of the loading, the loads
// done, when the IOP was last seen to come up and the state's own start, the times the IOP
// was restarted under the part, the programs started, where the handler given is, four
// bits (the handler answers loads, it can, the IOP was seen to come up, a driver is left
// with it), the link's flags from the IOP, the state and module it gave up in, the last
// answers to a load and to a request for memory, when the IOP's flag last changed, the
// refusals counted, sixteen letters of why it gave up, the modules there are, and 'Left'
// with every bit turned. The game is ended in the same call, so its memory is nobody's.
static void leave_word(void) {
    static const u32 places[] = {0x01F00000, 0x01800000, 0x01000000, 0x00C00000};
    u32 record[24];
    record[0] = 0x7466654C;
    record[1] = ticks, record[2] = state, record[3] = module, record[4] = loads, record[5] = up_at;
    record[6] = since, record[7] = iop_restarts, record[8] = stay_starts, record[9] = handler_given;
    record[10] = answers_six | can_answer_six << 1 | fresh << 2 | (left ? 8u : 0u);
    record[11] = IOP_FLAGS, record[12] = gave_up_in, record[13] = gave_up_at;
    record[14] = (u32)ANSWER(loaded), record[15] = (u32)ANSWER(given), record[16] = flag_since;
    record[17] = refusals();
    for (u32 i = 0; i < 4; ++i) {
        record[18 + i] = 0;
    }
    for (u32 i = 0; i < 16 && gave_up_why[i]; ++i) {
        record[18 + i / 4] |= (u32)(u8)gave_up_why[i] << (8 * (i % 4));
    }
    record[22] = ((const struct Table *)TABLE)->count;
    record[23] = ~record[0];
    for (u32 place = 0; place < 4; ++place) {
        volatile u32 *const out = PAST_CACHE(places[place]);
        for (u32 i = 0; i < 24; ++i) {
            out[i] = record[i];
        }
    }
}

static void watch_for_a_host(void) {
    if (!watch_fields || host_met) {
        return;
    }
    if (IOP_FLAGS & FLAG_HOST) {
        IOP_FLAGS = FLAG_HOST;
        host_met = 1;
        say("stay: a host has said hello, and the watch for one is over\n");
    } else if (ticks >= watch_fields && !leaving_since) {
        say("stay: no host has said hello in the time given, while ");
        say(names[state]);
        say(": the console is started again\n");
        // ps2mcp.irx, if it's there, shuts the bay down first: a restart through the ROM
        // leaves the adapter running, and the ps2mcp a console starts next has then been
        // seen not to get its drivers loaded. Three seconds for it, and on without it.
        HELD_FLAGS = FLAG_LEAVING;
        leaving_since = ticks;
    } else if (leaving_since && ((IOP_FLAGS & FLAG_LEFT) || ticks - leaving_since >= LEAVE)) {
        say(IOP_FLAGS & FLAG_LEFT ? "stay: the bay is shut down\n" : "stay: nothing shut the bay down\n");
        leave_word();
        reboot();
    }
}

// A request of ps2mcp.irx's, if its bit is up
static void answer_request(void) {
    if (!(IOP_FLAGS & FLAG_REQUEST)) {
        return;
    }
    IOP_FLAGS = FLAG_REQUEST; // Written from this side, a bit comes down
    struct Asked *asked = PAST_CACHE(MAILBOX);
    struct Reply *reply = PAST_CACHE(REPLY);
    const u32 width = asked->width, count = asked->count, length = count * (width ? width : 1);
    reply->sequence = asked->sequence;
    reply->length = 0;
    u8 *at = 0;
    if (asked->what == 5) {
        answer_debug(asked, reply);
    } else if (asked->what > 1) {
        reply->status = UNSUPPORTED;
    } else if ((width > 2 && width != 4 && width != 8 && width != 16) || count > MOST || length > MOST) {
        reply->status = BAD_REQUEST;
    } else if ((width && asked->address % width) || !(at = reach(asked->address, length, asked->what == 1))) {
        reply->status = BAD_ADDRESS;
    } else {
        // A handler is called as a program is, with interrupts off: the kernel's side of
        // memory is reached by saying so in the status register, as a program may, and
        // unsaying it after
        const u32 status = kernel_mode();
        access(at, asked->what == 1 ? asked->data : reply->data, width, count, asked->what == 1);
        mode_back(status);
        if (asked->what == 1 && (asked->address & 0x1FFFFFFF) < MAIN_MEMORY) {
            // What was written is in memory itself, and is what's run if it was code: a
            // breakpoint of the host's is a write
            stay_flush_handler(0);
            stay_flush_handler(2);
        }
        reply->status = OK;
        reply->length = asked->what == 1 ? 0 : length;
    }
    ((u32 *)PAST_CACHE(done))[0] = asked->sequence;
    struct Transfer transfers[2] = {
        {(void *)REPLY, (void *)asked->reply_to, (s32)((16 + reply->length + 15) & ~15u), 0},
        {done, (void *)asked->done_to, 16, 0}};
    stay_set_dma(transfers, 2);
    ++answered;
}

int stay_tick(int cause) {
    (void)cause;
    if (ticks == 0) {
        sum_at_first = sum();
        modules_at_first = sum_of_modules();
        say("stay: called for the first time\n");
        starts_seen = stay_starts;
        // Kept here from the first call: the word is in memory a game could write
        watch_fields = *(const volatile u32 *)WATCHDOG * 60;
    }
    ++ticks;
    watch_for_a_host();
    if (stay_starts != starts_seen) {
        // The game started a program of its own, by ExecPS2 through stay_exec. Its memory
        // is kept and the IOP is left as it was, so what was served goes on being served;
        // but answers to a load under way went to a library that's gone, so that begins
        // again at its module once the new program has settled.
        starts_seen = stay_starts;
        say("stay: the game started a program, and the part is called again\n");
        if (state != WAITING && state != SERVING && state != GAVE_UP) {
            state = WAITING, since = ticks, up_at = ticks;
        }
        fresh = 0;
    }
    // The flag is put up by the IOP's modules of a game's image, and an early game's put
    // none up: where it has been down for a good while, the IOP is taken to be up without it
    const u32 flag = IOP_FLAGS & IOP_IS_UP;
    if (flag != flag_was) {
        flag_was = flag, flag_since = ticks;
    }
    if (!flag && ticks - flag_since < NO_FLAG) {
        if (state != WAITING) {
            say("stay: the IOP is restarted\n");
            ++iop_restarts;
        }
        state = WAITING, since = ticks, up_at = ticks;
        module = 0, handler_given = 0, answers_six = 0, left = 0; // Nothing of ours is on a new IOP
        fresh = 1;
    } else {
        load_modules();
        if (state == SERVING) {
            if (IOP_FLAGS & FLAG_REBOOT) {
                IOP_FLAGS = FLAG_REBOOT;
                reboot();
            }
            answer_request();
        }
    }
    if (ticks % 60 == 0) {
        // The trial's asker leaves its tally in the EE's memory, by a WRITE
        const volatile u32 *tally = (const volatile u32 *)SCRATCH;
        say("stay: field ");
        say_number(ticks);
        say(" ");
        say(names[state]);
        say(", loads ");
        say_number(loads);
        say(", answered ");
        say_number(answered);
        say(", the IOP got ");
        say_number(tally[2] == 0x600D600D ? tally[1] : 0);
        if (tally[2] == 0x600D600D) { // What the IOP has free, as the asker had it of SYSMEM
            static const char *const what[] = {", free ", ", least ", ", piece ", ", least piece "};
            for (u32 i = 0; i < 4; ++i) {
                say(what[i]);
                say_number(tally[4 + i]);
            }
        }
        say(", refused ");
        say_number(refusals());
        say(sum() == sum_at_first ? " whole\n" : " WRITTEN OVER\n");
    }
    __asm__("sync.l; ei");
    return 0;
}
