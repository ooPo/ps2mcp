// The part that stays on the EE through a game, as a trial of it (docs/games.md): a
// handler for the vertical blank that the way in (entry.S) adds before the game starts.
//
// It does two things, both over the link to the IOP by the kernel's own calls.
//
// It answers. A request is sixteen bytes that something on the IOP sends to a place in the
// EE's memory, the mailbox: a number that changes with each request, an address, and where
// on the IOP the answer goes. Each field the handler looks at the mailbox, and for a new
// request sends back the number and the word at the address.
//
// And it gets a module onto the IOP to ask, since the game's restart of the IOP leaves
// none of ours there. The module's bytes are in the EE's memory beside the part, where the
// loader left them. Once the IOP has come up the part asks the IOP for memory, sends the
// bytes there, and asks the IOP's loading service to start what's there as a module:
// two services bound and two calls made, by the remote call's packets made by hand, as a
// program's library makes them. The answers to those come to the game's own library, which
// fills in the record the packets name, as it would its own. The layouts are the ones
// PS2SDK's public headers give.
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
    MAILBOX = 0x000CFFC0,
    IOP_IS_UP = 0x40000,          // The flag a program waits on after it restarts the IOP
    IOP_BUFFER = (s32)0x80000000, // The link's numbered word with the IOP's buffer for commands
    END = (s32)0x80000008, BIND = (s32)0x80000009, CALL = (s32)0x8000000A,
    MEMORY_SERVICE = (s32)0x80000003, GIVE_MEMORY = 1,
    LOADING_SERVICE = (s32)0x80000006, LOAD_FROM_MEMORY = 6,
    NO_ANSWER = (s32)0xA5A5A5A5, // Left where a call's answer goes, to tell when one has come
    WITH_INTERRUPT = 0x44, // A transfer's flags for a command: PS2SDK's SIF_DMA_ERT | SIF_DMA_INT_O
    SETTLE = 120, PATIENCE = 300, // Fields: after the IOP is up before asking, and before trying again
    NO_FLAG = 600,                // Fields with the flag down before the IOP is taken to be up without it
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
struct Request {
    u32 number, address;
    void* answer_to;
    u32 got; // How many answers the asker has had back right
};

s32 stay_set_dma(struct Transfer* transfers, s32 count);
s32 stay_get_reg(s32 number);

extern u8 stay_entry[], stay_fixed_end[];
extern u32 stay_module[2]; // Where the module's bytes are in the EE's memory, and how many
enum { WAITING, BINDING_MEMORY, ASKING_MEMORY, BINDING_LOADER, LOADING, ASKED };
static const char* const names[] = {"waiting", "binding the memory's service", "asking for memory",
                                    "binding the loading service", "loading", "asked"};
static u32 ticks, sum_at_first, state, since, last_request, answered, loads, got;
static struct Client client __attribute__((aligned(64)));
static struct Packet packet __attribute__((aligned(64)));
static struct Load load __attribute__((aligned(64)));
static u32 answer[4] __attribute__((aligned(64)));
// The size asked for, and the address given: each on a 16th byte, since what the link
// brings is put down on one whatever address it's given
static s32 memory[4] __attribute__((aligned(64)));
static s32 given[4] __attribute__((aligned(64)));
static u32 module_at, flag_was, flag_since;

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
static u32 sum(void) {
    u32 total = 0;
    for (const u8* at = stay_entry; at < stay_fixed_end; ++at) {
        total = total * 31 + *at;
    }
    return total;
}

// A packet sent to the IOP as a command, with the bytes that go with it if any
static void send(s32 number, void* data, void* data_to, u32 data_size) {
    struct Packet* out = PAST_CACHE(&packet);
    struct Transfer transfers[2];
    s32 count = 0;
    out->command.sizes = sizeof packet | data_size << 8;
    out->command.data_to = data_size ? data_to : 0;
    out->command.number = number;
    out->command.option = 0;
    out->record = 2;
    out->packet = &packet;
    out->call_id = (s32)++client.call_id;
    out->client = &client;
    client.packet = &packet;
    client.semaphore = -1; // Nobody waits: the handler looks again each field
    client.end_function = 0;
    if (data_size) {
        transfers[count++] = (struct Transfer){data, data_to, (s32)data_size, 0};
    }
    transfers[count++] = (struct Transfer){&packet, (void*)stay_get_reg(IOP_BUFFER), sizeof packet, WITH_INTERRUPT};
    stay_set_dma(transfers, count);
}

static void bind(s32 service) {
    struct Packet* out = PAST_CACHE(&packet);
    client.server = 0;
    out->word[0] = service;
    send(BIND, 0, 0, 0);
}

// A call of the service bound: what's sent, and where the answer is to come
static void call(s32 function, void* sent, u32 sent_size, void* answer_at, u32 answer_size) {
    struct Packet* out = PAST_CACHE(&packet);
    out->word[0] = function;
    out->word[1] = (s32)sent_size;
    out->word[2] = (s32)answer_at;
    out->word[3] = (s32)answer_size;
    out->word[4] = 1;
    out->word[5] = (s32)client.server;
    send(CALL, sent, client.buffer, sent_size);
}

static void answer_requests(void) {
    const struct Request* request = PAST_CACHE(MAILBOX);
    if (request->number == last_request) {
        return;
    }
    last_request = request->number;
    got = request->got;
    u32* out = PAST_CACHE(answer);
    out[0] = request->number;
    out[1] = *(volatile u32*)request->address;
    struct Transfer transfer = {answer, request->answer_to, sizeof answer, 0};
    stay_set_dma(&transfer, 1);
    ++answered;
    if (state != ASKED) {
        state = ASKED;
    }
    since = ticks;
}

int stay_tick(int cause) {
    (void)cause;
    if (ticks == 0) {
        sum_at_first = sum();
        last_request = ((const struct Request*)PAST_CACHE(MAILBOX))->number;
        say("stay: called for the first time\n");
    }
    ++ticks;
    // The flag is put up by the IOP's modules of a game's image, and an early game's put
    // none up: where it has been down for a good while, the IOP is taken to be up without it
    const u32 flag = IOP_FLAGS & IOP_IS_UP;
    if (flag != flag_was) {
        flag_was = flag, flag_since = ticks;
    }
    const u32 up = flag || ticks - flag_since >= NO_FLAG;
    if (!up) {
        if (state != WAITING) {
            say("stay: the IOP is restarted\n");
        }
        state = WAITING, since = ticks;
    } else if (state == WAITING && ticks - since >= SETTLE) {
        bind(MEMORY_SERVICE);
        state = BINDING_MEMORY, since = ticks;
    } else if (state == BINDING_MEMORY && client.server) {
        s32* asked = PAST_CACHE(memory);
        asked[0] = (s32)stay_module[1];
        ((s32*)PAST_CACHE(given))[0] = NO_ANSWER;
        call(GIVE_MEMORY, memory, 16, given, 16);
        state = ASKING_MEMORY, since = ticks;
    } else if (state == ASKING_MEMORY && ((s32*)PAST_CACHE(given))[0] != NO_ANSWER) {
        module_at = (u32)((s32*)PAST_CACHE(given))[0];
        if (module_at) {
            // The bytes go as they are, and are there before the call that starts them
            struct Transfer transfer = {(void*)stay_module[0], (void*)module_at, (s32)((stay_module[1] + 15) & ~15u), 0};
            stay_set_dma(&transfer, 1);
            bind(LOADING_SERVICE);
            state = BINDING_LOADER, since = ticks;
        } else {
            say("stay: the IOP gave no memory\n");
            state = WAITING, since = ticks;
        }
    } else if (state == BINDING_LOADER && client.server) {
        struct Load* asked = PAST_CACHE(&load);
        asked->at = module_at;
        asked->arguments_size = 0;
        call(LOAD_FROM_MEMORY, &load, sizeof load, &load, 8);
        ++loads;
        state = LOADING, since = ticks;
    } else if (state != WAITING && ticks - since >= PATIENCE) {
        state = WAITING, since = ticks; // No answer to a bind or a load, or nothing asked for a while
    }
    answer_requests();
    if (ticks % 60 == 0) {
        say("stay: field ");
        say_number(ticks);
        say(" ");
        say(names[state]);
        say(", loads ");
        say_number(loads);
        say(", answered ");
        say_number(answered);
        say(", the IOP got ");
        say_number(got);
        say(sum() == sum_at_first ? " whole\n" : " WRITTEN OVER\n");
    }
    __asm__("sync.l; ei");
    return 0;
}
