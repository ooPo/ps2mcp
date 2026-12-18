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

#define SERIAL (*(volatile u8*)0x1000F180) // As a program reaches the hardware, which a handler can too
#define IOP_FLAGS (*(volatile u32*)0x1000F230)
// Memory as the link's transfers leave and find it, past the cache
#define PAST_CACHE(address) ((void*)((u32)(address) | 0x20000000))

enum {
    MAILBOX = 0x00088000,         // Where ps2mcp.irx sends a request
    REPLY = 0x0008C040,           // Where the answer is put together
    SCRATCH = 0x00090080,         // Thirty-two bytes the trial's asker writes its tally to
    TABLE = 0x00090100,           // The starter's table of the modules
    FLAG_REQUEST = 0x400,         // The bit of the link's flags ps2mcp.irx sets for a request
    FLAG_REBOOT = 0x800,          // And for the console to be started again from its ROM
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

struct Transfer {
    void* from;
    void* to;
    s32 size, flags;
};
struct Command { // A command's header on the link
    u32 sizes;   // The packet's size in the low byte, the data's in the rest
    void* data_to;
    s32 number;
    u32 option;
};
struct Client { // What the library keeps of a service it has bound
    void* packet;
    u32 call_id;
    s32 semaphore;
    u32 mode;
    u32 command;
    void* buffer;
    void* second_buffer;
    void* end_function;
    void* end_argument;
    void* server;
};
struct Packet { // A bind's or a call's, 64 bytes
    struct Command command;
    s32 record;
    void* packet;
    s32 call_id;
    struct Client* client;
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
struct Asked { // ps2mcp.irx's request, as the loader's resident takes it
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

s32 stay_set_dma(struct Transfer* transfers, s32 count);
s32 stay_get_reg(s32 number);

extern u8 stay_entry[], stay_fixed_end[];
enum { WAITING, BINDING_MEMORY, BINDING_LOADER, ASKING_MEMORY, LOADING, FREEING, SERVING, GAVE_UP, ASKING_FOR_HANDLER, SETTLING, ASKING_TO_LEAVE, TAKING_BACK };
static const char* const names[] = {"waiting", "binding the memory's service", "binding the loading service",
                                    "asking for memory", "loading", "giving memory back", "serving", "gave up",
                                    "asking for memory for a handler", "letting the game settle",
                                    "asking for memory to leave a driver in", "taking a driver back"};
u32 stay_starts; // Programs started through the way in (entry.S)
static u32 starts_seen, up_at, fresh, left;
static u32 ticks, sum_at_first, modules_at_first, state, since, answered, loads, module, module_at, flag_was, flag_since;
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
#define ANSWER(to) (((volatile s32*)PAST_CACHE(to))[0])

static void say(const char* text) {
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
static u32 sum_of(const u8* at, const u8* end) {
    u32 total = 0;
    for (; at < end; ++at) {
        total = total * 31 + *at;
    }
    return total;
}

// (after the way in's eight words, which the starter and stay_exec write)
static u32 sum(void) { return sum_of(stay_entry + 40, stay_fixed_end); }

// The table and every module's bytes
static u32 sum_of_modules(void) {
    const struct Table* table = (const struct Table*)TABLE;
    u32 total = sum_of((const u8*)table, (const u8*)(table + 1));
    for (u32 i = 0; i < table->count && i < 8; ++i) {
        total += sum_of((const u8*)table->module[i].at, (const u8*)table->module[i].at + table->module[i].size);
    }
    return total;
}

// A packet sent to the IOP as a command, with the bytes that go with it if any
static void send(struct Client* client, s32 number, void* data, void* data_to, u32 data_size) {
    struct Packet* out = PAST_CACHE(&packet);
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
    transfers[count++] = (struct Transfer){&packet, (void*)stay_get_reg(IOP_BUFFER), sizeof packet, WITH_INTERRUPT};
    stay_set_dma(transfers, count);
}

static void bind(struct Client* client, s32 service) {
    struct Packet* out = PAST_CACHE(&packet);
    client->server = 0;
    out->word[0] = service;
    send(client, BIND, 0, 0, 0);
}

// A call of a service bound: what's sent, and where the answer is to come
static void call(struct Client* client, s32 function, void* sent, u32 sent_size, void* answer_at, u32 answer_size) {
    struct Packet* out = PAST_CACHE(&packet);
    ANSWER(answer_at) = NO_ANSWER;
    out->word[0] = function;
    out->word[1] = (s32)sent_size;
    out->word[2] = (s32)answer_at;
    out->word[3] = (s32)answer_size;
    out->word[4] = 1;
    out->word[5] = (s32)client->server;
    send(client, CALL, sent, client->buffer, sent_size);
}

static const struct Module* this_module(void) { return &((const struct Table*)TABLE)->module[module]; }

static void ask_memory(void) {
    ((s32*)PAST_CACHE(memory))[0] = (s32)this_module()->size;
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

static void mode_back(u32 status) { __asm__ volatile("mtc0 %0, $12\n sync.p" : : "r"(status)); }

// The module's bytes are on the IOP: has them loaded and started
static void send_load(void) {
    const struct Module* const now = this_module();
    struct Load* asked = PAST_CACHE(&load);
    asked->at = module_at;
    asked->arguments_size = (s32)now->arguments_size;
    for (u32 i = 0; i < now->arguments_size && i < sizeof asked->arguments; ++i) {
        asked->arguments[i] = ((const char*)now->arguments_at)[i];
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

static const char* give_handler(u32 at) {
    volatile u32* const iop = (volatile u32*)0xBC000000;
    volatile u32* const server = (volatile u32*)(0xBC000000 + ((u32)loader_client.server & 0x1FFFFC));
    const char* problem = 0;
    const u32 status = kernel_mode();
    u32 table = 0;
    // The module loader's table of what it gives: its name after a version, then the functions
    for (u32 i = 0; i < 0x200000 / 4 - 16 && !table; ++i) {
        if (iop[i + 3] == 0x6C646F6D && iop[i + 4] == 0x0064616F && iop[i + 5] - 1 < 0x1FFFFF && !(iop[i + 5] & 3)) { // "modload"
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
        volatile u8* const to = (volatile u8*)(0xBC000000 + at);
        for (u32 i = 0; i < size_lmb_bin; ++i) {
            to[i] = lmb_bin[i];
        }
        volatile u32* const words = (volatile u32*)to;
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
    ((volatile u32*)(0xBC000000 + handler_given))[5] = 1;
    mode_back(status);
    answers_six = 1;
}

// ps2mcp's driver for the bay, left in the IOP's memory for the handler given to load in
// place of a game's own
static void leave_ours(u32 at) {
    const u32 status = kernel_mode();
    ((volatile u32*)(0xBC000000 + handler_given))[19] = at;
    mode_back(status);
}

// Takes it back: the module's number if the handler loaded it, 0 if it wasn't asked for
static u32 take_ours_back(void) {
    const u32 status = kernel_mode();
    volatile u32* const words = (volatile u32*)(0xBC000000 + handler_given);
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
    const u32 count = ((volatile u32*)(0xBC000000 + handler_given))[18];
    mode_back(status);
    return count;
}

static void give_up(const char* why) {
    say("stay: gave up, ");
    say(why);
    say(" ");
    say(this_module()->name);
    say(" while ");
    say(names[state]);
    say("\n");
    if (handler_given) { // How far the IOP got in the handler it was given, and what the last step gave
        const u32 status = kernel_mode();
        const volatile u32* const words = (const volatile u32*)(0xBC000000 + handler_given);
        const u32 reached = words[3], last = words[4], is = ((const volatile u32*)(0xBC000000 + ((u32)loader_client.server & 0x1FFFFC)))[1];
        mode_back(status);
        say("stay: the handler given reached ");
        say_number(reached);
        say(", the last step gave ");
        say_number(last);
        say(", and the service's handler is ");
        say_number(is);
        say("\n");
    }
    state = GAVE_UP;
}

// The modules, one step a field at most
static void load_modules(void) {
    const struct Module* const now = this_module();
    const u32 count = ((const struct Table*)TABLE)->count;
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
            ((s32*)PAST_CACHE(memory))[0] = (s32)((size_lmb_bin + 15) & ~15u);
            call(&memory_client, GIVE_MEMORY, memory, 16, handler_at, 16);
            state = ASKING_FOR_HANDLER, since = ticks;
        }
    } else if (state == ASKING_FOR_HANDLER && ANSWER(handler_at) != NO_ANSWER) {
        const u32 at = (u32)ANSWER(handler_at);
        const char* problem = at ? give_handler(at) : "the IOP had no memory for a handler, for";
        if (problem) {
            give_up(problem);
            return;
        }
        say("stay: the loading service has the part's handler in front of it\n");
        // The bay's driver is left with the handler now, for if the game asks for its own,
        // and everything is loaded once the game has settled
        if (can_answer_six && module == 0 && count && now->name[0] == 'd' && now->name[1] == 'e' && now->name[2] == 'v' && now->name[3] == '9') {
            ((s32*)PAST_CACHE(memory))[0] = (s32)now->size;
            call(&memory_client, GIVE_MEMORY, memory, 16, left_at, 16);
            state = ASKING_TO_LEAVE, since = ticks;
        } else {
            state = SETTLING, since = ticks;
        }
    } else if (state == ASKING_TO_LEAVE && ANSWER(left_at) != NO_ANSWER) {
        left = (u32)ANSWER(left_at);
        if (left) {
            struct Transfer transfer = {(void*)now->at, (void*)left, (s32)((now->size + 15) & ~15u), 0};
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
        ((s32*)PAST_CACHE(memory))[0] = (s32)left;
        call(&memory_client, FREE_MEMORY, memory, 16, freed, 16);
        left = 0;
        state = TAKING_BACK, since = ticks;
    } else if ((state == SETTLING && ticks - up_at >= SETTLE) || (state == TAKING_BACK && ANSWER(freed) != NO_ANSWER)) {
        say(sum_of_modules() == modules_at_first ? "stay: the modules are whole\n" : "stay: the modules are WRITTEN OVER\n");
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
        struct Transfer transfer = {(void*)now->at, (void*)module_at, (s32)((now->size + 15) & ~15u), 0};
        stay_set_dma(&transfer, 1);
        send_load();
    } else if (state == LOADING && !answers_six && can_answer_six && ticks - since >= QUICK && ANSWER(loaded) == NO_ANSWER) {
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
        say_number((u32)((volatile s32*)PAST_CACHE(loaded))[1]);
        say("\n");
        ((s32*)PAST_CACHE(memory))[0] = (s32)module_at;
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
static u8* reach(u32 address, u32 length, u32 writing) {
    const u32 names_it = address >> 28, place = address & 0x1FFFFFFF, end = place + length;
    if (address >= 0x70000000 && address + length <= 0x70004000 && address + length >= address) {
        return (u8*)address;
    }
    if (names_it != 0x0 && names_it != 0x1 && names_it != 0x2 && names_it != 0x3 && names_it != 0x8 && names_it != 0x9 &&
        names_it != 0xA && names_it != 0xB) {
        return 0;
    }
    const u32 past_cache = names_it == 0x2 || names_it == 0x3 || names_it >= 0xA;
    if (end < place) {
        return 0;
    }
    if (end <= MAIN_MEMORY) {
        return (u8*)(place | (past_cache ? 0xA0000000 : 0x80000000));
    }
    if (names_it == 0x2 || names_it == 0x3) {
        return 0; // Those two are names for main memory alone
    }
    if ((place >= 0x10000000 && end <= 0x10010000) || (place >= 0x12000000 && end <= 0x12002000) ||
        (place >= 0x1FC00000 && end <= 0x20000000 && !writing)) {
        return (u8*)(place | 0xA0000000);
    }
    return 0;
}

// A request's accesses, each of exactly its width
static void access(u8* at, u8* data, u32 width, u32 count, u32 writing) {
    u8* const from = writing ? data : at;
    u8* const to = writing ? at : data;
    for (u32 i = 0; i < count; ++i) {
        const u32 step = i * (width ? width : 1);
        switch (width) {
        case 2: *(volatile unsigned short*)(to + step) = *(volatile unsigned short*)(from + step); break;
        case 4: *(volatile u32*)(to + step) = *(volatile u32*)(from + step); break;
        case 8: *(volatile unsigned long long*)(to + step) = *(volatile unsigned long long*)(from + step); break;
        case 16: __asm__ volatile("lq $8, 0(%0)\n sq $8, 0(%1)" : : "r"(from + step), "r"(to + step) : "$8", "memory"); break;
        default: *(volatile u8*)(to + step) = *(volatile u8*)(from + step);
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
extern struct Frame stay_frame;
static volatile u32 held, go;
static u32 holds, passed;
enum { DEBUG_STATE = 0, DEBUG_FLAGS = 1, DEBUG_REGISTERS = 2, DEBUG_CONTINUE = 3, DEBUG_HALT = 5 };
#define HELD_FLAGS (*(volatile u32*)0x1000F220)

void stay_landing(void);

// The breakpoint: off, or on for every instruction a program does under 32 MiB. In kernel mode.
static void breakpoint(u32 on) {
    __asm__ volatile("mtbpc %0\n sync.p\n mtiab $0\n mtiabm %1\n sync.p\n mtbpc %2\n sync.p"
                     : : "r"(1u << 15), "r"(0xFE000000), "r"(on ? 1u << 31 | 1u << 26 | 1u << 17 : 1u << 15));
}

// Called by stay_halt, in the kernel, with the registers in the frame
void* stay_on_halt(struct Frame* frame) {
    if (!(frame->status & 1) || frame->registers[29][0] < 0x00100000 || held) {
        frame->status &= ~0x18u; // A handler: on in kernel mode
        ++passed;
        return 0;
    }
    breakpoint(0);
    frame->cause &= ~0x7Cu; // No exception's code: a halt
    if (frame->cause & 1u << 30) { // In a delay slot, said as the first level says it
        frame->cause |= 1u << 31;
    }
    held = 1;
    return stay_landing;
}

// Called by stay_landing, in the game's thread
void stay_held(void) {
    go = 0;
    ++holds;
    HELD_FLAGS = FLAG_HELD;
    while (!go) {
    }
    held = 0;
}

// The debugger's request: the answer is four words and the frame
static void answer_debug(struct Asked* asked, struct Reply* reply) {
    reply->status = OK;
    switch (asked->address) {
    case DEBUG_STATE:
    case DEBUG_FLAGS: break; // There's nothing to hold a game at but a halt
    case DEBUG_REGISTERS:
        if (!held || go) {
            reply->status = BAD_REQUEST;
        } else {
            const u32 status = stay_frame.status; // The exception's own, which the going on needs
            for (u32 i = 0; i < sizeof stay_frame; ++i) {
                ((u8*)&stay_frame)[i] = asked->data[i];
            }
            stay_frame.status = status;
        }
        break;
    case DEBUG_CONTINUE:
        if (!held || go) {
            reply->status = BAD_REQUEST;
        } else {
            go = 1;
        }
        break;
    case DEBUG_HALT:
        if (!held) {
            const u32 status = kernel_mode();
            breakpoint(1);
            mode_back(status);
        }
        break;
    default: reply->status = UNSUPPORTED; // A step, a watch, and the registers a frame hasn't
    }
    u32* words = (u32*)reply->data;
    words[0] = held && !go;
    words[1] = holds;
    words[2] = 0;
    words[3] = 1; // The game is a program that's running
    for (u32 i = 0; i < sizeof stay_frame; ++i) {
        reply->data[16 + i] = ((const u8*)&stay_frame)[i];
    }
    reply->length = 16 + sizeof stay_frame;
}

// The console started again from its ROM, as the loader does it (reboot_console): the IOP
// is asked first, with the command a kernel's own loader sends it, and waited for, though
// not for ever; then, in kernel mode, to the processor's reset vector with Status as a
// reset leaves it. From the handler, with nothing of the game's asked: it's what gets the
// console back from a game without its button, to whatever it starts by itself.
static void reboot(void) {
    static u32 command[32] __attribute__((aligned(64)));
    static const char how[] = "rom0:UDNL rom0:EELOADCNF";
    u32* out = PAST_CACHE(command);
    for (u32 i = 0; i < 32; ++i) {
        out[i] = 0;
    }
    out[0] = 16 + 22 * 4;
    out[2] = 0x80000003; // The IOP's own command for starting again
    out[4] = sizeof how;
    for (u32 i = 0; i < sizeof how; ++i) {
        ((char*)&out[6])[i] = how[i];
    }
    say("stay: the console is started again from its ROM\n");
    struct Transfer transfer = {command, (void*)stay_get_reg(IOP_BUFFER), 16 + 22 * 4, WITH_INTERRUPT};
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

// A request of ps2mcp.irx's, if its bit is up
static void answer_request(void) {
    if (!(IOP_FLAGS & FLAG_REQUEST)) {
        return;
    }
    IOP_FLAGS = FLAG_REQUEST; // Written from this side, a bit comes down
    struct Asked* asked = PAST_CACHE(MAILBOX);
    struct Reply* reply = PAST_CACHE(REPLY);
    const u32 width = asked->width, count = asked->count, length = count * (width ? width : 1);
    reply->sequence = asked->sequence;
    reply->length = 0;
    u8* at = 0;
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
        reply->status = OK;
        reply->length = asked->what == 1 ? 0 : length;
    }
    ((u32*)PAST_CACHE(done))[0] = asked->sequence;
    struct Transfer transfers[2] = {{(void*)REPLY, (void*)asked->reply_to, (s32)((16 + reply->length + 15) & ~15u), 0},
                                    {done, (void*)asked->done_to, 16, 0}};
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
    }
    ++ticks;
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
        const volatile u32* tally = (const volatile u32*)SCRATCH;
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
            static const char* const what[] = {", free ", ", least ", ", piece ", ", least piece "};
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
