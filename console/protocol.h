// The wire protocol's numbers, as docs/protocol.md describes them, for what runs on a console.
// src/ps2mcp/protocol.py has the same for the host.
#ifndef PS2MCP_PROTOCOL_H
#define PS2MCP_PROTOCOL_H

#define P2MC_MAGIC 0x434D3250 // "P2MC", read as a little-endian word
// The console's side's own version: the loader's and the module's, which are built together.
#define P2MC_STUB_VERSION "1.3.1"

// What the module knows of the console it's on, which the loader reads from its ps2mcp:
// device to show, and HELLO's identity has too.
struct p2mc_console {
    char model[20];         // "SCPH-30001", from the drive's controller; empty if it doesn't say
    char romver[16];        // rom0:ROMVER, as "0110AC20000727"
    unsigned char drive[4]; // the drive controller's version: 1, 2, 4 for 1.2.4; all 0 if unknown
    unsigned char pads;     // a bit for each controller port a padman has asked of in the last tenth of a second
    char spare[23];
};

#define P2MC_VERSION_MAJOR 1
#define P2MC_VERSION_MINOR 0
#define P2MC_PORT 0x4D43

#define P2MC_FLAG_REPLY 1
#define P2MC_FLAG_EVENT 2

// clang-format off
enum {
    P2MC_HELLO = 0x0001,
    P2MC_PING = 0x0002,
    P2MC_RESET = 0x0003,
    P2MC_QUIET = 0x0004,
    P2MC_READ = 0x0101,
    P2MC_WRITE = 0x0102,
    P2MC_RUN = 0x0201,
    P2MC_STOP = 0x0202,
    P2MC_SEQUENCE = 0x0301,
    P2MC_FILE_OPEN = 0x0401,
    P2MC_FILE_CLOSE = 0x0402,
    P2MC_FILE_READ = 0x0403,
    P2MC_FILE_WRITE = 0x0404,
    P2MC_FILE_SEEK = 0x0405,
    P2MC_TTY = 0x0501,
    P2MC_DISPLAY = 0x0602,
    P2MC_EXIT = 0x0502,
    P2MC_EXCEPTION = 0x0503,
    P2MC_SCREENSHOT = 0x0601,
    P2MC_DEBUG = 0x0701,
    P2MC_HELD = 0x0702,
    P2MC_PAD = 0x0801,
};
// clang-format on

// clang-format off
enum {
    P2MC_OK = 0,
    P2MC_UNSUPPORTED = -1,
    P2MC_BAD_REQUEST = -2,
    P2MC_BAD_ADDRESS = -3,
    P2MC_BUSY = -4,
    P2MC_TIMEOUT = -5,
    P2MC_NOT_FOUND = -6,
    P2MC_IO = -7,
    P2MC_FAULT = -8,
};
// clang-format on

#define P2MC_CAP_MEMORY_EE (1 << 0)
#define P2MC_CAP_MEMORY_IOP (1 << 1)
#define P2MC_CAP_RUN_EE (1 << 2)
#define P2MC_CAP_RUN_IOP (1 << 3)
#define P2MC_CAP_SEQUENCE (1 << 4)
#define P2MC_CAP_CALL (1 << 5)
#define P2MC_CAP_SCREENSHOT (1 << 6)
#define P2MC_CAP_LIVE (1 << 7)
#define P2MC_CAP_DEBUG (1 << 8)
#define P2MC_CAP_SAVESTATE (1 << 9)
#define P2MC_CAP_DETERMINISTIC (1 << 10)
#define P2MC_CAP_HOST_FILES (1 << 11)
#define P2MC_CAP_RESET (1 << 12)
#define P2MC_CAP_SEQUENCE_IOP (1 << 13)
#define P2MC_CAP_DISPLAY (1 << 14)
#define P2MC_CAP_PAD (1 << 15)
#define P2MC_CAP_HAND_OVER (1 << 16)
#define P2MC_CAP_REBOOT (1 << 17)
#define P2MC_CAP_GAME (1 << 18)
#define P2MC_CAP_WATCHDOG (1 << 19)
#define P2MC_CAP_QUIET (1 << 20)

// RESET's modes.
#define P2MC_RESET_STUB 0
#define P2MC_RESET_REBOOT 1
// In RESET's answer, as its body: the EE couldn't take it, and the IOP started the target again from its ROM
#define P2MC_RESET_BY_IOP 2

// RUN's flags.
#define P2MC_RUN_HAND_OVER 1
#define P2MC_RUN_GAME 2

#define P2MC_KIND_CONSOLE 1
#define P2MC_SPACE_EE 0
#define P2MC_SPACE_IOP 1

// A frame's header, 16 bytes.
struct p2mc_header {
    unsigned int magic;
    unsigned short type;
    unsigned short flags;
    unsigned int id;
    unsigned int length;
};

// What READ and WRITE start with, 12 bytes.
struct p2mc_memory {
    unsigned char space;
    unsigned char width;
    unsigned short reserved;
    unsigned int address;
    unsigned int count;
};

// What PAD is: a controller of the target's own making, in a port. 8 bytes.
struct p2mc_pad {
    unsigned char port;      // 0 or 1
    unsigned char plugged;   // 1 for a controller there, 0 for the port as it really is
    unsigned short buttons;  // a bit for each that's down, in the order a controller gives them
    unsigned char sticks[4]; // the right's x and y, the left's: 0x80 is the middle
};

#endif
