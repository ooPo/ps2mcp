// The part that stays on the EE through a game, as a first trial of it (docs/games.md):
// a handler for the vertical blank that the way in (entry.S) adds before the game starts.
// It answers nothing yet. Once a second it says on the EE's serial port, which Project
// Emotion's emulator shows, that it's still called, what the first word of the game's
// program is, and whether its own bytes are as they were: so a run shows how long it's
// called for, that it reads the game's memory, and whether the game wrote over it.

typedef unsigned int u32;
typedef unsigned char u8;

#define SERIAL (*(volatile u8*)0x1000F180) // As a program reaches the hardware, which a handler can too

extern u8 stay_entry[], stay_end[];
u32 stay_watched = 0x00100000; // Where in the game's memory it reads: the loader may change it
static u32 ticks, sum_at_first;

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

// Its own instructions and what they read, added up: the words that change aren't counted
static u32 sum(void) {
    u32 total = 0;
    for (const u8* at = stay_entry; at < (const u8*)&stay_watched; ++at) {
        total = total * 31 + *at;
    }
    return total;
}

int stay_tick(int cause) {
    (void)cause;
    if (ticks == 0) {
        sum_at_first = sum();
        say("stay: called for the first time\n");
    }
    if (++ticks % 60 == 0) {
        say("stay: field ");
        say_number(ticks);
        say(" the game's word ");
        say_number(*(volatile u32*)stay_watched);
        say(sum() == sum_at_first ? " whole\n" : " WRITTEN OVER\n");
    }
    __asm__("sync.l; ei");
    return 0;
}
