# The wire protocol

Version 1.0. The console's side (`console/`) answers it, `src/ps2mcp/protocol.py` has its
numbers, and `src/ps2mcp/mock.py` is a target that answers it too. It grows by capabilities: a
target says in HELLO which of the requests here it answers, and what's added later is added
as another. Version 0.1 was this protocol while it was being written, and a host answers a
target that says so.

This is what passes between the **host** (the computer running the MCP server) and a **target**
(a PlayStation 2 running the resident stubs, an emulator, or the mock). The MCP client never
sees it. It's kept apart from MCP so that a target has little to do: no JSON, no HTTP, nothing
that needs more than a few kilobytes on the IOP.

## What it's for

Three things shaped it:

- **An agent can't watch a television or press reset.** So a program's end is an event with
  the facts in it, a crash is a record of the registers, and nothing waits without a bound.
- **Measuring hardware.** How a register is accessed is part of the question: its width, the
  order, what else happened in between. So an access is of an exact width, and a *sequence*
  runs a list of accesses on the target back to back, with none of the link's traffic between
  them.
- **More than one kind of target.** A console, an emulator and a mock answer the same
  requests, and each says what it can do, so the same question can be put to a console and to
  an emulator and the answers set side by side.

## The link

One TCP connection, made by the host to the target's port 19779 (0x4D43, "MC"). Everything is
little-endian, as the PS2 is.

Either end sends **frames**: a header of 16 bytes and then a payload.

| Offset | Size | Field | |
|---|---|---|---|
| 0 | 4 | magic | The bytes `P2MC` |
| 4 | 2 | type | What the frame is, from the tables below |
| 6 | 2 | flags | Bit 0, REPLY: this answers the request of the same id. Bit 1, EVENT: this wants no answer |
| 8 | 4 | id | A request's number, which its reply repeats; 0 in an event |
| 12 | 4 | length | The payload's length in bytes, 16 MiB at most |

A frame with neither flag is a **request**, and gets exactly one reply, of the same type and
id. Both ends make requests: the host asks the target to do things, and the target asks the
host for files. Each end numbers its own requests, and the REPLY flag says whose number an id
is. Replies may come in any order: the target asks for a program's file while RUN is still
unanswered.

A **reply**'s payload starts with a status, a signed 32-bit number, and then the body the
request's description gives. A status other than OK has no body, except where one is described.

| Status | | Meaning |
|---|---|---|
| 0 | OK | |
| -1 | UNSUPPORTED | The target has no such ability; see its capabilities |
| -2 | BAD_REQUEST | The request is malformed |
| -3 | BAD_ADDRESS | Nothing is at that address, or it's misaligned for the width |
| -4 | BUSY | A program is running |
| -5 | TIMEOUT | The target gave up waiting |
| -6 | NOT_FOUND | No such file |
| -7 | IO | A file operation failed |
| -8 | FAULT | The access raised an exception on the target, which it caught |

## The session

### HELLO (0x0001)

The host's first request. Its payload is the protocol version the host speaks: major and
minor, 16 bits each. A change to the major version is one an older end can't follow.

The reply's body:

| Size | Field | |
|---|---|---|
| 2, 2 | version | The target's, major and minor |
| 4 | kind | 1 a console, 2 an emulator, 3 a mock |
| 8 | capabilities | A bit for each ability, below |
| the rest | identity | UTF-8 text, a line of `key=value` for each thing known |

The identity is what a measurement is recorded against. A console gives what tells one
revision of the hardware from another, and a line costs it a `sprintf`:

| Key | |
|---|---|
| `stub` | The target's software and its version |
| `ee_prid`, `ee_fcr0` | The EE's processor and FPU revisions |
| `gs_revision`, `gs_id` | From the GS's CSR |
| `model` | The console's model, as its drive controller gives it: `SCPH-30001`. Empty if it doesn't say |
| `romver` | The BIOS's version, as `rom0:ROMVER` has it: `0110AC20000727` |
| `drive_controller` | The drive controller's version: `1.2.4` |
| `iop_prid` | The IOP's processor revision |
| `ee_ram`, `iop_ram` | Bytes of memory |
| `iop_free`, `iop_free_piece` | Bytes of the IOP's memory nothing has, at this HELLO: in all, and in the largest piece. A HELLO may be sent again for them |
| `program` | `running`, if a program an earlier session left has the EE: the line is there only then |
| `max_payload` | The most payload the target takes or sends in a frame, if that's less than 16 MiB. The host splits what it reads and writes of memory to fit |
| `watch` | What the part beside a game left when its watch for a host ran out and it started the console again, said once by the loader started next: `serving, module 0, loads 1, 19 s, bay shut, asked no, refused 0` is the part's state, the module it was loading (0 to 5, in the order they're loaded), how many times all six had been, the seconds in that state, whether ps2mcp.irx shut the bay down when asked, whether it had ever asked the part for anything, and how many of the game's own drivers were refused. Absent after any other start |
| `last` | What the console last did by itself, or was asked to, that started it again, said by the loader started next until it's reset: `a host asked for it while the loader was idle; the console was started again from its ROM`. Who noticed what and for how long, what was running, what was done, and in brackets how many such there have been in a row with nobody asking. From the word a restart leaves ([supervision.md](supervision.md)); a watch beside a game that ran out gives one too, beside its `watch` |
| `beat_late` | From a target that watches itself: the most milliseconds its sign to the EE, due every second, has been late since the stub was started. What the EE acts on is 20 seconds of none |
| `bay` | How the loader found the expansion bay as it loaded the network's modules: `chip 30 power 00; dev9 1.0 s; after power 05 rev 11 addr good`, with `, shut down` after the power if the loader found the bay on and shut it down for the driver to power on, and `; again` at its end if the adapter didn't answer and the modules were loaded a second time. [games.md](games.md) has how to read it. Absent beside a game |
| `mode` | `game` from a target that's beside a game it was asked to start, and able to do less. Otherwise absent |

A target may add others, and the host keeps them all.

| Bit | Capability | |
|---|---|---|
| 0 | MEMORY_EE | READ and WRITE in the EE's address space |
| 1 | MEMORY_IOP | READ and WRITE in the IOP's |
| 2 | RUN_EE | RUN for the EE |
| 3 | RUN_IOP | RUN for an IOP module |
| 4 | SEQUENCE | SEQUENCE |
| 5 | CALL | A sequence's CALL step |
| 6 | SCREENSHOT | SCREENSHOT |
| 7 | LIVE | Memory can be reached while a program runs |
| 8 | DEBUG | DEBUG and HELD: a program held at an exception, its registers, steps |
| 9 | SAVESTATE | The target's state can be saved and restored (not yet described) |
| 10 | DETERMINISTIC | The same requests from the same state give the same answers and times |
| 11 | HOST_FILES | The target asks the host for `host:` files |
| 12 | RESET | RESET |
| 13 | SEQUENCE_IOP | SEQUENCE for the IOP as well as the EE |
| 14 | DISPLAY | DISPLAY: the GS's display registers as they've been written |
| 15 | PAD | PAD: a controller of the target's own making |
| 16 | HAND_OVER | RUN's flag for a program that takes the target's place |
| 17 | REBOOT | RESET's mode 1: the target started again from its ROM |
| 18 | GAME | RUN's flag for a game started with the target beside it |
| 19 | WATCHDOG | With RUN's game flag, a second argument: the seconds a host is given to say hello beside the game |
| 20 | QUIET | QUIET: the target can watch itself, when a host asks it to |

### PING (0x0002)

The reply's body is the request's payload.

### RESET (0x0003)

Puts the target back as it starts: any program ended, the stubs idle. The payload is a mode, 32
bits: 0 for that, and 1, of a target with the REBOOT ability, for the whole target started
again from its ROM, with ps2mcp gone from it unless the target starts it by itself. A mode
a target doesn't know is BAD_REQUEST. The target replies and then resets, which on a console
takes the network down: **the link closes**, and the host connects and says HELLO again,
trying for as long as a console takes to come back.

A console's EE may have nothing left on it to be asked: a program that took the kernel's
exception vectors, or keeps interrupts off. The stub on the IOP finds that out before it
answers, and does what it can alone, which for either mode is a start from the ROM
([supervision.md](supervision.md)). Its answer then has a body, 32 bits, 2: the target
is starting again from its ROM whichever mode was asked for. If that couldn't be done either
the answer is TIMEOUT, nothing has been changed that the host can see, the stub goes on
answering, and the console needs its button.

### QUIET (0x0004)

From a target with the QUIET ability, which can watch itself ([supervision.md](supervision.md)):
a console's EE starts its IOP afresh, by itself, when the stub on the IOP has given no sign
for 20 seconds. **It does so only once a host has asked**, with this request, and a target
that starts afresh has forgotten the asking: a target nobody asked is still, with no sign
given and nothing watched.

The payload is 32 bits. All ones: don't watch. Anything else: watch, and let a silence be
for that many seconds from now, 0 for none beyond the target's own 20. The asking outlasts
the link, so a host sends it as each link begins, whichever it wants: a target watched for
the host before is then still for one that runs probes. And again before asking for
something it knows will keep the IOP from answering. TIMEOUT if the EE can't be told,
which is no reason not to go on with the link.

What a target did by itself is `last` in the identity of the stub started next.

## Memory

### READ (0x0101) and WRITE (0x0102)

| Size | Field | |
|---|---|---|
| 1 | space | 0 the EE's addresses, 1 the IOP's |
| 1 | width | 1, 2, 4, 8 or 16: each access is of exactly this many bytes. 0: a block of bytes, copied however is quickest |
| 2 | | Reserved, 0 |
| 4 | address | As the processor's kernel sees it |
| 4 | count | How many values, or bytes when the width is 0 |

WRITE's data follows its header. READ's reply is the data.

A width other than 0 is for hardware registers: the target makes `count` accesses of that
width and no others, in ascending order of address, the address a multiple of the width. A
width of 0 is for memory, where it doesn't matter.

A target that can't reach memory at the moment answers TIMEOUT: a console whose EE has
interrupts off, or is between one program and the next. A console writes what it's given
through to memory and flushes the instruction cache, so that code written is the code run.

A target should catch the exception a bad access raises and answer BAD_ADDRESS or FAULT rather
than die of it.

## Programs

### RUN (0x0201)

| Size | Field | |
|---|---|---|
| 1 | processor | 0 an ELF for the EE, 1 a module for the IOP |
| 1 | flags | Bit 0, for a target with HAND_OVER: the program is given the target for good. Bit 1, for a target with GAME: the program is a game, and the target comes back beside it. The rest 0 |
| 2 | argc | How many arguments, 1 at least |
| the rest | arguments | Each ended with a zero byte. The first is the program's path, such as `host:demo.elf` |

The target loads the program, from the host through FILE requests if its path is on `host:`,
and replies once it has started: OK, or NOT_FOUND, BAD_REQUEST for a file that isn't a program,
or BUSY. What the program prints then comes as TTY events, and its end as one EXIT or EXCEPTION
event.

With the hand-over flag, for the EE only, the reply is OK once the target has found the file
and is about to load it in its own place, and nothing follows: no events, and no target, until
something starts one there again. The path may be on `host:`, and the host then goes on
answering FILE requests until the file is closed or the link drops. On a console the stub
leaves the EE to a small loader low in memory, which loads the program wherever it goes and
starts it, or starts the stub again if the file turns out not to be a program; the module on
the IOP answers on until the program resets the IOP. A target that has no loader to be rid of,
an emulator with the protocol built in, has no use for it and doesn't claim it.

With the game flag, for the EE only, the path is a game's program on a device of the
target's, or `cdrom0:` with no file for the one the disc's SYSTEM.CNF names. The reply is OK
once the target has found the program and can load it from where it is, NOT_FOUND if not,
and then the target goes as for a hand-over. Another comes at the same address once the
game has settled, some twenty seconds after the game's own modules are up on the IOP: it
says `mode=game` in HELLO's identity, and its abilities are what it can do beside a game,
which is less (on a console: the IOP's memory, the EE's memory at the addresses known to
be there, the controller, DEBUG, and RESET's mode 1 alone). It says `program=running`
too: the game is the program, DEBUG's halt holds it, and an exception it would have died
of holds it as a program run with the hold flag is held, with HELD sent. A host that
connects later asks DEBUG's state to learn of a hold it wasn't there for. A
host asks HELLO again of whatever answers until it's the one that says so.

A target with WATCHDOG takes a second argument with the game flag: a number of seconds in
decimal, counted from the game's start. If no host has had HELLO answered from beside the
game by then, the target starts itself again as for RESET's mode 1, whatever state the game
or the target's own loading is in. The first HELLO answered there ends the watch for good:
a host that leaves after it, or a game that restarts the IOP, starts nothing again. No
second argument, or 0, is no watch, and a target without the ability ignores the argument.
A console counts the seconds as sixty vertical blanks each, so they're a fifth longer on a
PAL game. If the game
won't have it, nothing comes. [games.md](games.md) has how it's done on a console and what's
been seen of it.

A module for the IOP is different: it's over when its start function returns, so there's no
event to follow, and the reply's body is the module's number and what the start returned, 32
bits each.

A target that can't tell when a program has ended sends no EXIT or EXCEPTION, and answers the
next RUN for that processor with BUSY. The console's stub can tell, for a program that ends by
exiting or by an exception; one that resets the IOP takes the stub with it, and a target
that was asked to watch itself (QUIET) then starts itself afresh, the program ended, some
twenty seconds after.

### STOP (0x0202)

Ends the program that's running, with no EXIT event, and leaves the target idle.

With no program running it's OK and does nothing. TIMEOUT means the program couldn't be made to
stop: on a console, one that keeps interrupts off or has taken the vertical blank's interrupt,
which is how the stub gets a word in. RESET is then worth trying: it says whether it could do anything.

## Measurement

### SEQUENCE (0x0301)

A list of steps the target runs back to back, in one go, keeping the results until the end. The
link is silent meanwhile. This is what a measurement is made of.

| Size | Field | |
|---|---|---|
| 1 | processor | 0 the EE, 1 the IOP if the target has SEQUENCE_IOP: which runs the steps, in its own address space |
| 1 | flags | Bit 0: run with interrupts disabled |
| 2 | | Reserved, 0 |
| 4 | result limit | The most bytes of results to keep |
| the rest | steps | |

Each step is a header of 8 bytes, and for some, more:

| Size | Field |
|---|---|
| 1 | op |
| 1 | width |
| 2 | reserved, 0 |
| 4 | operand |

A value in a step takes its width rounded up to whole 32-bit words.

| Op | | Operand | Then | Result |
|---|---|---|---|---|
| 1 | READ | Address | | The value, `width` bytes |
| 2 | WRITE | Address | The value | |
| 3 | DELAY | Cycles | | |
| 4 | TIME | 0 | | The processor's cycle counter, 4 bytes: the EE's Count; for the IOP, which has none, a count of its 36.864 MHz system clock |
| 5 | WAIT | Address | A timeout in cycles, 4 bytes; a mask; a value | The cycles waited, 4 bytes |
| 6 | REPEAT | A count, 1 at least | | |
| 7 | END | 0 | | |
| 8 | CALL | Address | | What the code returned in `v0`, 4 bytes |

- READ and WRITE are single accesses of the width, as in READ and WRITE above.
- DELAY waits at least that many cycles of the processor, busily.
- WAIT reads the address, at a width of 8 at most, until what it reads, masked, is the value,
  masked. If the timeout passes first the sequence ends with TIMEOUT.
- REPEAT runs the steps up to its END that many times. Repeats nest three deep.
- CALL calls code at the address, which the host has put there with WRITE, as a C function of
  no arguments. The target flushes its caches first. It's for what steps can't express.

The reply's body is how many steps were done (a repeat's steps counted each time round), how
many bytes of results follow, 32 bits each, and the results, in the order they were made, with
nothing between them. **A sequence that fails part way replies with its status and this body
too**, with the steps and results it got to: what happened before a wait timed out is usually
what was wanted.

What a sequence doesn't promise is that its steps cost nothing. Each step takes the target some
cycles of its own. On a console, between one TIME and the next there are 61 cycles of the EE,
now and then 113, and some 200 the first time round while the stub's code comes into the
cache: measure what's wanted against an empty pair of TIMEs in the same sequence, and repeat.

On a console's IOP the widths are 1, 2 and 4, the clock is one of its 32-bit timers that
nothing else is using, and a step costs some 125 of its ticks.

A console's limits: the steps and the results each fit a frame's payload, 16 KiB less a few
bytes, and a sequence that has run for 25 seconds ends with TIMEOUT. With interrupts disabled
nothing else on the EE runs until it's done, a running program included. A step that raises an
exception ends the sequence with FAULT.

## The host's files

Requests the target makes of the host, for the files a program reaches as `host:`. The host
serves them from one folder and nothing outside it.

| Type | | Payload | Reply's body |
|---|---|---|---|
| 0x0401 | FILE_OPEN | Flags, 32 bits; the path, ended with a zero byte | A descriptor, 32 bits |
| 0x0402 | FILE_CLOSE | The descriptor | |
| 0x0403 | FILE_READ | The descriptor; a size, 32 bits | The bytes read, fewer than asked at the file's end |
| 0x0404 | FILE_WRITE | The descriptor; the bytes | How many were written, 32 bits |
| 0x0405 | FILE_SEEK | The descriptor; an offset, signed; from where (0 the start, 1 here, 2 the end) | The new position |

FILE_OPEN's flags: 1 to read, 2 to write, 4 to append, 8 to make the file if it isn't there,
16 to empty it. A stub translates the PS2's own flags to these. Directories, removing and
renaming are to come.

## Events

Frames from the target with the EVENT flag and an id of 0.

| Type | | Payload |
|---|---|---|
| 0x0501 | TTY | The source, a byte (0 the EE, 1 the IOP), and three reserved; the text printed. A console sends 0 for both: the EE's printing reaches it through the IOP's console, where the two can't be told apart |
| 0x0502 | EXIT | The program's exit code, signed |
| 0x0503 | EXCEPTION | Below |
| 0x0702 | HELD | Nothing. A program is held: DEBUG says where and why |
| 0x0001 | HELLO | A status, BUSY. Sent to a host that connects while the target has another, in place of any reply; the target then closes the link |

An EXCEPTION is a program dying of an exception it didn't handle. One that's held for the
debugger instead sends HELD, and no EXCEPTION:

| Size | Field |
|---|---|
| 1 | processor (0 the EE, 1 the IOP), and three reserved |
| 4 | Cause |
| 4 | EPC |
| 4 | BadVAddr |
| 4 | Status |
| the rest | The 32 general registers in order, 16 bytes each for the EE and 4 for the IOP |

## Video

### SCREENSHOT (0x0601)

The payload is which picture, 32 bits: 0 for what's being shown. The reply's body is a width
and a height, 16 bits each, a format, 32 bits, and the pixels, row by row from the top. The
reply may be far more than the target's `max_payload`: it's the one that is.

| Format | Pixels |
|---|---|
| 0 | Four bytes each: red, green, blue, alpha |
| 0x100 + a PSM | As the GS reads them back in that pixel storage mode: 0x00 and 0x30 four bytes, 0x01 and 0x31 three, 0x02, 0x0A, 0x32 and 0x3A two |

The payload may go on to say which rectangle of the GS's memory is wanted instead, for a
target that reads the GS's memory back, as a console does: a texture, the buffer that isn't
being shown, the depth buffer.

| Size | Field | |
|---|---|---|
| 4 | base | The buffer's address in units of 64 words, as in BITBLTBUF: a frame buffer's FBP times 32 |
| 2 | buffer width | In units of 64 pixels |
| 2 | format | The PSM to read it as |
| 2, 2 | x, y | The rectangle's corner |
| 2, 2 | width, height | |

A console reads the rectangle in one go with interrupts off, so the picture is of one moment,
and answers BUSY if the program's DMA to the GS never rests, IO if the GS didn't give the
pixels up, and BAD_REQUEST for more than it has room for (1.3 MB of pixels).

What a console is showing it can't ask the GS: the registers that say are write-only. It
watches what's written to them instead (DISPLAY, below), and with no rectangle given reads
the frame buffer they describe: the second read circuit's if PMODE has it on, else the
first's, DISPLAY's width and height divided by its magnifications, from DISPFB's corner. With
none of them written yet it reads 640 by 448 pixels of PSMCT32 from the start of memory.

### DISPLAY (0x0602)

For a target with the DISPLAY capability. No payload. The reply's body is what has been
written to the GS's privileged registers that can't be read, since the program started:

| Size | Field | |
|---|---|---|
| 4 | written | A bit for each register that has been written, bit 0 the first |
| 4 | writes | How many writes there have been |
| 16 x 8 | registers | Each as last written, from 0x12000000 every 16 bytes: PMODE, SMODE1, SMODE2, SRFSH, SYNCH1, SYNCH2, SYNCV, DISPFB1, DISPLAY1, DISPFB2, DISPLAY2, EXTBUF, EXTDATA, EXTWRITE, BGCOLOR, and the one after |

A write narrower than the register is kept as it was written, no wider. The kernel's own
writes are seen too, those of its SetGsCrt among them.

## The debugger

### DEBUG (0x0701)

For a target with the DEBUG capability, and for a program on the EE. The target's part is
small: it holds a program at an exception in place of ending it, gives and takes its
registers, and sends it on, by a whole run or an instruction. Breakpoints are the host's to
make of that: a `break` instruction (0x0000000d) written over an instruction with WRITE,
which the program is held at when it reaches it, and which the host puts back before it
sends the program on past it with a step.

| Size | Field | |
|---|---|---|
| 4 | what | Below |
| 4 | argument | |
| the rest | data | |

| What | | |
|---|---|---|
| 0 | STATE | Nothing but the reply |
| 1 | FLAGS | The argument is the new flags: 1, an exception of the program's holds it and doesn't end it; 2, the next program run is held at its first instruction, which clears the flag |
| 2 | REGISTERS | The data is a frame, below, for the held program's registers to be |
| 3 | CONTINUE | The held program goes on |
| 4 | STEP | The held program does the instruction it's at, and is held again. A branch and the instruction in its delay slot are done together |
| 5 | HALT | The program that's running is held where it is, as soon as it can be: HELD says when. Nothing happens if one is held already |
| 6 | WATCH | Sets the watch: the argument is what's caught, 1 for loads, 2 for stores, 3 for both, 0 for nothing, and 4 added for only those of a value; the data is an address and a mask, 4 bytes each, and for a value's watch a value and its mask, 4 bytes each. A program is held when it makes such an access to an address that's the same as the watch's in the mask's bits, of 32 bits that are the same as the value in its mask's. There is one watch, and it's kept until it's set again |
| 7 | EXTRA | The reply has the registers a frame hasn't, below, in the frame's place |
| 8 | EXTRA_SET | The data is those registers, as EXTRA gave them and changed: the held program has them when it goes on. COP0's are left as they are |
| 9 | VU0 | The reply has VU0's registers, below, in the frame's place |
| 10 | VU0_SET | The data is those registers, as VU0 gave them and changed: vf1 to vf31 and vi1 to vi15 are set, there and then |

REGISTERS, CONTINUE and STEP are answered BAD_REQUEST if no program is held, and HALT if
none is running. The reply's body
is the same for all of them:

| Size | Field | |
|---|---|---|
| 4 | held | 1 if a program is held and hasn't been sent on |
| 4 | holds | How many times one has been held |
| 4 | flags | |
| 4 | running | Bit 0, the EE is a program's. Bits 8 and 9, what the watch last caught: a load, a store. Bit 16, a watch is set |
| 32 x 16 | registers | The frame from here: the general registers, 128 bits each |
| 4, 4, 4, 4 | Status, Cause, EPC, BadVAddr | As the exception left them. EPC is where the program goes on from. After a HALT the Cause's exception code is 0; held by the watch it's 23, and BadVAddr is the watch's address |
| 8, 8 | HI, LO | |

The frame is the last held program's, and means nothing if none has been.

A program that's held is whole: READ, WRITE, SEQUENCE and SCREENSHOT are answered as while
it runs, and STOP ends it. A console holds the program's threads, and its interrupt handlers
go on being called. It can't hold a program at an exception raised inside one of those
handlers.

A console halts a program with the EE's instruction breakpoint, set on every address below
16 MiB in user mode, so the program is held at the next instruction one of its threads does
there. One whose threads are all waiting is held when one next runs, and code above 16 MiB
is run through until it returns below.

A console's watch is the EE's data breakpoint, for user mode. It holds the program at the
instruction that's about to make the access, before it's made, so the host takes the watch
off for the step that passes it, as it does a breakpoint. A load watched for its value is
the exception: what was loaded isn't known until it has been, and the program is held a few
instructions on. It doesn't catch what the kernel
or an interrupt handler does, or an access to the GS's registers at 0x12000000 to
0x12000fff, which a console keeps for DISPLAY by another means.

The registers a frame hasn't, 288 bytes, for a program that's held:

| Size | Field | |
|---|---|---|
| 32 × 4 | f0 to f31 | The FPU's registers, as their bits |
| 4, 4, 4 | FCR31, the accumulator, FCR0 | The FPU's control and status, its accumulator, and what it is |
| 4 | SA | The shift amount |
| 8, 8 | HI1, LO1 | The halves of HI and LO the R5900 added |
| 32 × 4 | COP0 | Its registers by number, 0 for those not given. Status, Cause, EPC and BadVAddr are the held program's, as in the frame; the others are read as the request is answered |

A console reads the accumulator as its sum with a product of zeroes, and sets it as a sum
with zero: a negative zero there comes back positive.

VU0's registers, 640 bytes, for a program that's held:

| Size | Field | |
|---|---|---|
| 32 × 16 | vf0 to vf31 | Each as x, y, z and w, 4 bytes each |
| 16 × 4 | vi0 to vi15 | 16 bits each |
| 16 × 4 | The control registers 16 to 31 | As the EE numbers them: 16 the status flags, 17 the MAC flags, 18 the clipping flags, 20 R, 21 I, 22 Q, 26 TPC, 27 CMSAR0, 28 FBRST, 29 VPU-STAT, 31 CMSAR1; 0 for the others |

A console reads and sets them through the EE's second coprocessor, as they are: they aren't
a thread's, and a VU0 that's running a program of its own goes on changing them. VU1's
aren't given.

## The controller

### PAD (0x0801)

Puts a controller in one of the target's two ports, a DualShock 2 as a program finds it, with
these buttons down and its sticks here; or takes it out, and the port is as it really is. What's
set stays until the next PAD for that port. A controller put in starts as one just plugged in
does, digital, until the program asks it for more.

| Size | Field | |
|---|---|---|
| 1 | port | 0 or 1 |
| 1 | plugged | 1 for a controller there, 0 for none of the target's making |
| 2 | buttons | A bit for each that's down, in the order a controller gives them: from bit 0, select, L3, R3, start, up, right, down, left, L2, R2, L1, R1, triangle, circle, cross, square |
| 4 | sticks | The right stick's x and y, then the left's: 0x80 the middle, 0 left and up, 0xff right and down |

The reply:

| Size | Field | |
|---|---|---|
| 4 | reading | 1 if something on the target is there to read controllers through |
| 4 | polls | How many times the port has been asked what's pressed, since the target started |

A console answers in the place of the port for whatever reads it through the IOP's sio2man,
as the console's own padman does and PS2SDK's: the transfer is made as it was asked, and then
what came back for a port with a controller put in it is written over with what that
controller says. A button that's down is fully pressed, for a program that asks how hard. It
has no motors to turn. A program that reads a controller by some other way than sio2man
doesn't see it.

## What's to come

Not described yet, each waiting on the console's side to say what's possible: VU1's
registers, saved states for the targets that have them, sound captured, and memory cards and
discs.
