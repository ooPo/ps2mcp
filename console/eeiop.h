// What ps2mcp's side of the EE and its side of the IOP say to each other, in one place: for
// the loader and its resident (ee/loader.c), the module (iop/ps2mcp.c) and the part that
// stays beside a game (game/stay.c). Numbers only, so that each can take it as it's built.
//
// The two talk through the SIF: a pair of flag registers, one for each way, that either
// side can see without the other's help; commands; and its DMA, by which the module puts a
// request in the EE's memory and gets the answer back.

#ifndef PS2MCP_EEIOP_H
#define PS2MCP_EEIOP_H

// SMFLG (0x1000F230 from the EE): set by the IOP, cleared by the EE writing the bit back.
// The SIF's own bits are 0x10000 and up.
#define FLAG_STOP 0x100    // end the program
#define FLAG_RESET 0x200   // start the loader afresh. Beside a game it's FLAG_LEAVING's twin, below
#define FLAG_REQUEST 0x400 // a request is in the EE's buffer
#define FLAG_REBOOT 0x800  // start the console again from its ROM
#define FLAG_HOST 0x1000   // beside a game: a host has said hello, for the part's watch on that
#define FLAG_LEFT 0x2000   // beside a game: the bay is shut down, as FLAG_LEAVING asked
#define FLAG_BEAT 0x8000   // once a second while the EE watches for it: this module's threads are being run

// MSFLG (0x1000F220 from the EE): set by the EE, cleared by the IOP.
#define FLAG_HELD 0x100    // a program is held by the debugger
#define FLAG_LEAVING 0x200 // beside a game: the part is about to start the console again, and the bay is to be shut
#define FLAG_TAKEN 0x4000  // the EE has reached what the module wrote over its exception vectors

// What a request in the EE's buffer asks, in its fourth word.
#define EE_READ 0
#define EE_WRITE 1
#define EE_SEQUENCE 2 // the data is a SEQUENCE's payload, and the answer's a body whatever the status
#define EE_CAPTURE 3  // the data is the rectangle of the GS's memory wanted; the answer is where it was put
#define EE_DISPLAY 4  // the answer is the display's registers as the program has written them
#define EE_DEBUG 5    // the debugger's: the memory header's address is what to do, its count an argument
#define EE_QUIET 6    // the memory header's count is the seconds of silence to let be, or all ones not to watch

// The SIF command the loader takes a program to start by, with the program's arguments sent
// along to its buffer.
#define SIF_EXEC 20

// The records the loader writes to the module's ps2mcp: device.
#define RECORD_STARTED 1 // a status: the program asked for was started, or why not
#define RECORD_ENDED 2   // the loader is back from a program, and how the program ended
#define RECORD_CONSOLE 3 // what the loader found of the EE and the GS
#define ENDED_EXITED 1
#define ENDED_CRASHED 2
#define ENDED_STOPPED 3

#endif
