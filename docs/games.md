# Staying through a game

**State, 2026-12-23, ps2mcp 1.3.1:** built, under Sony's BIOS. `start_game` starts a
disc's game with ps2mcp beside it, and from there the host has the IOP's memory, the EE's,
the controller, the debugger and `reboot`. In Project Emotion's emulator all ten games
looked at answer, under BIOS 1.10 and 2.00. On a console it has been tried with one disc,
on an SCPH-70011, where all of it worked but what that disc doesn't do: a game that starts
a program of its own, and one with its own driver for the expansion bay. Since 1.3.1 that
console is got back from a game by `reboot`, and by a watchdog when no host comes, with
nobody at its button. One thing there is open: something asking for the console's address
as a game starts can leave ps2mcp not there beside it. What has come since, of a console
getting itself back with no game on it, changes little here: the last dated section says
what.

**For how it works now, in a page, see [game-mode.md](game-mode.md).** This page is the
account of getting there, in the order it was done: what a game does
that ps2mcp didn't survive, what was measured, each piece as it was built and tried, and
at the end what's left. The sections are dated, and an earlier one isn't rewritten when a
later one changes what it says: the later one says so.

ps2mcp before this served programs it starts itself. The goal was for it to go on
answering while a game runs, for probing and debugging, under Sony's BIOS and under
[Project Tabula](https://github.com/ooPo/project-tabula)'s kernel alike. This is
ps2mcp's own work: a kernel can make it easier, and none can do it for it.

## What a game does that ps2mcp doesn't survive

1. **It restarts the IOP with its own image of modules.** Every module there goes, ps2mcp's
   six with the rest. All ten games looked at do it once, early; one does it twice, and
   one again at each program it starts.
2. **It starts another program on the EE.** What ps2mcp leaves on the EE beside a program
   is lost then under Sony's kernel.

## What's known

Watched in Project Emotion's emulator under Sony's BIOS, with ten games; the tables,
and the scripts that made them, are in [game-iop.md](game-iop.md).

- **A game's IOP takes the six the way the loader already loads them,** from the EE's
  memory: all ten images, nine with no patch, the oldest after the patch the loader
  already makes. So something on the EE that sees the restart and waits for the new IOP
  can put them back.
- **The six take 276 KB of the IOP's 2,048 once started** in the emulator, where the
  adapter's two don't stay; at least about 296 KB on a console. ps2ip is 154 KB of it and
  ps2mcp's own module 113 KB, of which 41 KB it asks for as it starts.
- **Eight of the ten games leave over 1,100 KB.** Two, with sound drivers over 1,100 KB
  each, leave at most 347 and 427 KB, and the true figures are lower: too close to call.
- **One game of ten brings its own adapter driver and network stack.** Both can't have the
  adapter.

## What a program can leave for the next

What Sony's kernel keeps when one program starts another decides where a part of ps2mcp on
the EE can live. From Project Tabula's records of the SCPH-30001, and from
`scripts/game-keep` in the emulator under BIOS 1.10 and 1.60 (2026-12-17), which gave the
same answers under both:

| | ExecPS2 | LoadExecPS2 |
|---|---|---|
| Memory | Kept, under the program and above it | Cleared from 0x80000 up, the scratchpad too |
| An interrupt handler | No longer called | (its memory is cleared) |
| A function given with SetSyscall | Kept | Kept |
| The IOP | Left as it is | Started again |

- **A handler added on the way into the next program is called from then on.** ExecPS2
  was given a few instructions of the first program's that add a handler for the vertical
  blank and go on to the next program's start. After that program's own start-up code had
  run, the handler was called 36 times in the while it had been called 36 times in before;
  started plainly, it was called 0 times. It held a second time.
- **So a program ps2mcp starts itself can carry a handler of ps2mcp's with nothing of the
  kernel changed:** the loader has the program in memory, leaves its own part beside it,
  and starts it by ExecPS2 through that part. Where beside it is to choose: a game may
  use any memory from 0x100000 up, and Sony's kernel has its own loader at 0x82000.
- **That covers a game's first program, not one it starts itself.** A game that starts
  another by LoadExecPS2 clears the part away with the rest. One of the ten does at each
  program it starts. Staying through that needs the one thing that outlasts it, a function
  given with SetSyscall, and code where the clearing doesn't reach, which is the kernel's
  own memory: a change to the running kernel, and Naomi's say before any console.

Not asked yet: whether a handler stays through what a game's own start does after the
start-up code, its restart of the IOP above all, and which interrupt serves: the one the
IOP raises is the one a game's own link uses.

## A first trial with the ten games

`scripts/game-stay`, 2026-12-17, in the emulator under BIOS 1.10: a starter of ours loads
the disc's program, leaves a part of 1 KB at 0xD0000 and starts the game by ExecPS2 through
it (`console/tests/games/stay`). The part is a handler for the vertical blank that says
each second, on the EE's serial port, that it's called, what a word of the game's memory
is, and whether its own bytes are whole. It answers nothing yet. Each game was run for
90 s, and again started the same way with no part, to compare.

| Game | The part was called | Why it ended |
|---|---|---|
| Final Fantasy X, Ōkami, Shadow of the Colossus, Tekken 5, Katamari Damacy, Disgaea | To the run's end, through the game's restart of the IOP | |
| Gran Turismo 4 | For 5 s | The game starts its main program by ExecPS2: memory is kept, the handler isn't |
| Sega Genesis Collection | For 22 s | The game starts a program with memory cleared, after one by ExecPS2 |
| Jak and Daxter, Tekken Tag Tournament | Not started then | The game's program reaches up to where the starter itself is: mended since, below |

- **Nothing wrote over the part** in any run, and in every game the same steps of its
  recipe came with the part as without, and the same restarts of the IOP.
- **Six of the eight games started need nothing more** for their first 90 s. Two start a
  program of their own, which is the limit the measurements above gave: Gran Turismo 4's
  way leaves the part in memory with only its handler dropped.
- **The starter's place is the trial's own limit, not the part's.** A loader that isn't in
  the game's way, or one that moves out of it before it loads, starts the other two.
- **A handler reaches the hardware as a program does,** at 0x10000000 and up. The first
  try wrote to the serial port at its address in the kernel's own segment and the game
  never started.

Run to 90 s only, with the games' steps timed for a start by the BIOS: the comparison is
between the two runs, and how a game goes later isn't known.

## The part answering, in the ten games

The same trial, later on 2026-12-17, with the part doing two things more, both by the
kernel's own calls for the link, made in the form a handler makes them:

1. **It gets a module onto the game's IOP, from the EE's memory.** The loader leaves the
   module's bytes beside the part, at 0xD8000. Two seconds after the IOP is up, the part
   binds the IOP's service for memory and asks it for a piece, sends the bytes there, binds
   the loading service and has it start what's there as a module: two binds and two calls,
   with the remote call's packets made by hand in the layouts PS2SDK's public headers
   give. The answers come to the game's own library, which fills in the record the packets
   name as it would one of its own. (The first try had the loading service load a file
   from the emulator's `host:`, one bind and one call; the table was the same.)
2. **It answers the module.** The module sends sixteen bytes to a place in the EE's memory:
   a number, an address, and where on the IOP the answer goes. The part looks there each
   field and sends back the number and the word at the address. The module asks twice a
   second for a word of the game's program, and counts the answers that come back right.

| Game | Module loaded | Requests answered | Right, as the module had them |
|---|---|---|---|
| Final Fantasy X | once | 171 | all |
| Ōkami | once | 170 | all |
| Shadow of the Colossus | once | 171 | all |
| Tekken 5 | once | 173 | all |
| Katamari Damacy | once | 149 | all |
| Disgaea | once | 163 | all |
| Gran Turismo 4 | once | 5 | all, until the game started its main program |
| Sega Genesis Collection | once | 39 | all, until the game started a program with memory cleared |

| Jak and Daxter | once | 169 | all |
| Tekken Tag Tournament | asked for nine times, never started | 0 | |

Each game made the same restarts of the IOP and reached the same steps of its recipe as
without the part.

- **Jak and Daxter and Tekken Tag Tournament start since the starter's last step was moved
  under where programs load** (`go.S`): their programs reach nearly to the top of memory,
  over the starter, so it loads what's under itself and leaves the clearing of the rest,
  and the start, to a few instructions at 0xE0000. Those turn interrupts off first: the
  starter's own library has handlers in the memory being cleared, and the first try hung
  there.
- **Tekken Tag Tournament's IOP, the oldest image of the ten, differs twice.** It never
  puts up the flag a program waits on after a restart, so the part takes an IOP to be up
  where the flag has been down for ten seconds. And its loading service refuses a module
  from memory, the call ps2mcp's loader makes PS2SDK's patch for
  ([game-iop.md](game-iop.md)): the part gets memory, sends the bytes and asks, and nothing
  starts. The part would have to make that patch itself; it's called throughout, and
  answers nothing there. (It does since: "An early game's loading service", below.)

What this isn't yet:

- **A request waits for the next field,** a sixtieth of a second at most. The interrupt the
  IOP raises would be sooner, and is the one the game's own link uses.
- **Two seconds after the IOP is up is a guess at when the game's library can take an
  answer.** It held in the nine that answered. A bind sent before then is lost, and is tried again
  after five seconds; one sent to an IOP that's mid-restart hasn't been tried.
- **What the link brings is put down on a 16th byte,** whatever address it's sent to: an
  answer asked for 8 bytes into a buffer came at the buffer's start, over what was there.
  Every place the part has an answer sent is on one now.
- **The game's library was taken to keep a bound service's record as PS2SDK's does.** In
  these eight it did. A game whose library differs would leave the bind unanswered.

## ps2mcp's own six modules beside the ten games

*2026-12-18, `scripts/game-stay`, BIOS 1.10.* The part now has the IOP load ps2mcp's six
modules as the loader carries them, with ps2mcp.irx's own arguments, and answers
ps2mcp.irx's request as the loader's resident does: the request sent to a mailbox whose
address is one of the arguments, a bit of the link's flags set, the answer and a word that
says it's there sent back to where the request names. It answers READ and WRITE of main
memory above the kernel's. Each module's memory on the IOP is asked for, filled, started
from and given back. Under where programs load there's room: the seven are 166 KB as
files, from 0x91000, with the mailbox under them and the part above.

**The emulator has no network adapter, so no host can ask ps2mcp.irx anything there.** A
seventh module asks in its place, by the same request: a round is a write of sixteen
bytes, a read of them back, and a read of 16 KB of the game's program. What a console
alone can show is a host's request through ps2mcp.irx itself, mid-game.

Loaded twenty seconds after the IOP is up, when the game's own modules have theirs
(`--settle 20`, 120 s):

| Game | The network stack, ps2ip | ps2mcp.irx | Rounds right | The game |
|---|---|---|---|---|
| Ōkami | loaded | loaded | 175, all | as without |
| Katamari Damacy | loaded | loaded | 156, all | as without |
| Sega Genesis Collection | loaded | loaded | 1, and then the game's next program | as without |
| Final Fantasy X | no memory (-400) | not without ps2ip (-200) | 176, all | as without |
| Shadow of the Colossus | no memory | not without ps2ip | 175, all | as without |
| Jak and Daxter | no memory | not without ps2ip | 174, all | as without |
| Tekken 5 | no memory | not without ps2ip | 178, all | as without |
| Disgaea | no memory | not without ps2ip | 173, all | as without |
| Gran Turismo 4 | not reached: its main program starts at 5 s | | | as without |
| Tekken Tag Tournament | nothing loads from memory on its image | | | as without |

In every game netman, ioptrap and the asker loaded and stayed, and the adapter's two
(ps2dev9, smap) left, as they do with no adapter.

- **The network stack is the whole of the problem.** It wants 154 KB of the IOP's 2 MB,
  and five of the eight games that got as far have less than that left once their own
  modules are in. Everything else of ps2mcp's fits in all eight. ps2mcp.irx itself was
  never refused for memory, only for want of the stack; what it takes for itself, 113 KB
  ([game-iop.md](game-iop.md)), is still to be tried in those five.
- **Loaded early it's worse: ours take what the game wants after.** Two seconds after the
  IOP is up (`--settle 2`, 90 s) the stack loaded in six games, Shadow of the Colossus and
  Disgaea among them, and Shadow of the Colossus then stopped: the part was called no
  more three seconds in. With the stack left out, or loaded late and refused, it goes on.
  So the modules go in after the game's, and a game is never short for ours.
- **The part's answering held throughout:** every round right in every game that had the
  asker, about 1.5 rounds a second.
- **A handler hasn't the kernel's addresses.** A read of main memory by its name from
  0x80000000 in the handler stopped the game, as a write to the serial port by its name
  from 0xB0000000 did before. The handler reaches memory as a program does, so the
  kernel's own, under 0x80000, is answered as a bad address, where the loader's resident
  reads it from a thread in kernel mode.
- **Not here, of what the loader's resident does:** sequences, pictures, the display's
  registers, the debugger, starting and stopping programs, and an address that faults,
  which in a handler would stop the game: only main memory is taken.

**What it says.** Beside a game the monitor needs a network piece much smaller than
PS2SDK's whole stack: one connection's worth of what ps2mcp uses. That, or the stack's
memory found elsewhere, is the next question, ahead of a console trial.

## What each game leaves free on the IOP

*2026-12-18, `scripts/game-stay --measure --seconds 150`, BIOS 1.10.* The asker alone was
loaded, two seconds after the IOP was up, and asked SYSMEM twice a second what was free,
in all and in its largest piece. The asker's own 18 KB is added back here, so the figures
are what the game leaves with nothing of ours there, in KB.

| Game | Free at first | Least free | Least largest piece | Seconds measured |
|---|---|---|---|---|
| Katamari Damacy | 759 | 628 | 497 | 135 |
| Ōkami | 571 | 307 | 307 | 145 |
| Final Fantasy X | 214 | 214 | 211 | 146 |
| Tekken 5 | 185 | 185 | 185 | 147 |
| Shadow of the Colossus | 1,296 | 182 | 159 | 146 |
| Disgaea | 1,104 | 182 | 159 | 141 |
| Jak and Daxter | 185 | 170 | 170 | 145 |
| Sega Genesis Collection | 1,357 | 1,171 | 1,157 | 19, until its next program |
| Gran Turismo 4 | 1,422 | 1,422 | 1,419 | 3, until its main program |
| Tekken Tag Tournament | | | | nothing loads from memory on its image |

Against what ps2mcp's take once started ([game-iop.md](game-iop.md)): netman 12, ps2ip 154,
ioptrap 3 and ps2mcp.irx 113, 282 KB, and with an adapter there ps2dev9 and smap as well,
about 300 KB and whatever a connection asks for.

- **Five of the seven games measured through leave 170 to 214 KB,** and in pieces of 159
  KB at the least. The whole of ps2mcp's as it is fits in two, Katamari Damacy and Ōkami,
  and in Ōkami by a few KB at its tightest moment.
- **It's not the stack alone.** Without ps2ip the rest is about 150 KB with the adapter's
  two, which leaves the tightest game, Jak and Daxter, some 20 KB: no network piece fits
  in that, however small. ps2mcp.irx's own 113 KB has to come down too. 41 KB of it is
  asked for as it starts, and its buffers are 16 KB each for the most a request carries.
- **The aim it sets: everything of ps2mcp's on a game's IOP in about 120 KB,** in pieces
  of no more than that: the adapter's two at 20, and 100 for the monitor and its network
  piece together. That leaves a margin of 50 KB in the tightest game seen.
- **A game's free memory is what it has at its tightest, not as it starts.** Shadow of the
  Colossus and Disgaea start with over a megabyte and come down to 182 KB as their own
  modules load, seconds later; Ōkami's falls by 260 KB for a while and comes back.
- **What these aren't:** the game deep into play. The runs are the first two and a half
  minutes, to a title screen or just past for most; a level's sounds may ask for more.
  And the two games that start another program were measured only before it.

## The plan for a monitor that fits beside a game

*Agreed 2026-12-18.* What ps2mcp's take today, in KB: ps2ip 154 (86 of code, 66 of buffers
and tables), ps2mcp.irx 113 (15 of code, 56 of buffers, 40 of stacks for five threads),
netman 12, smap 11, ps2dev9 8, ioptrap 3: about 300 on a console.

| Piece | Now | For a game | How |
|---|---|---|---|
| ps2dev9, smap, netman | 32 | 32 | PS2SDK's, as built |
| The network stack | 154 | 33, measured (12 was the guess) | A piece of our own for the one thing ps2mcp uses, a TCP connection it listens for: ARP answered, IPv4, one connection, nothing put back together or kept out of order. It gives the nine functions ps2mcp.irx imports under ps2ip's name, so ps2mcp.irx is the same over either |
| ps2mcp.irx | 113 | 49, measured | Its build for a game, below |
| ioptrap | 3 | 3 | Kept, so a bad address on the IOP is a FAULT and not the IOP's end |
| | **about 300** | **about 117** | Against 120 aimed at and 170 in the tightest game |

The wire protocol and the host stay as they are: a UDP link would be smaller still and
would change both.

The order: ps2mcp.irx's build for a game (done, below); the network piece, written to be
compiled for a PC too and tried there against Linux's own TCP, since the emulator had
no adapter then (done, below); both loaded by the part beside the ten games (done, below); and only then the network piece
on a console, in ordinary use under the loader with no game, in ps2ip's place.

### ps2mcp.irx for a game (`-DGAME`, `build/console/ps2mcp-game.irx`)

- A payload of 4 KB at most where it was 16, which the host is told in HELLO as it always
  was: three buffers of 4 KB for three of 16, and 1 KB for what's printed where it was 4.
- No RUN, and no `host:` or `ps2mcp:` device: a game that's running has no use for them,
  and HELLO's capabilities say so. Their thread, the runner, goes with them, and the other
  four have 18 KB of stacks between them where the five had 40.
- The rest as it is: memory on both sides, the controller, sequences, what's printed.

Its code, data and zeroed memory are 28 KB where they were 71. **On a game's IOP it takes
48,640 bytes where it took 112,896:** free memory in Ōkami and in Katamari Damacy was
217,856 less with netman, ps2ip, ioptrap and it loaded than with none, and the other three
take 169,216. In both games all loaded and stayed, and the asker's rounds came back right.

That's 20 KB more than its size, of which the stacks are 18 (an earlier count here said
14 and left 6 unexplained; it was the count that was wrong). **Measured directly** on
2026-12-18, in Ōkami with the asker loaded first and one module added a run: netman and
ioptrap take 15,104 bytes, mcpnet 32,768, ps2mcp.irx 48,640. mcpnet's is its size and its
two stacks to the byte, in the memory's 256-byte blocks. ps2mcp.irx's is its size and four
stacks and 2,048 more. Where those go wasn't found: it asks for no memory itself, so they're
the kernel's, perhaps its own list of threads and semaphores growing by a piece.

### The network piece (`console/net`, `build/console/mcpnet.irx`)

One file of C with no memory of its own to ask for (`net.c`), and the glue that makes it a
module under netman (`module.c`). It answers ARP and ping, and carries the one TCP
connection ps2mcp listens for: no fragments, nothing kept that comes out of order, one
segment sent again when the other end says three times it's missing one or a timer runs
out, a shut window asked after. A second host is refused outright while one is connected,
where ps2ip let it connect and ps2mcp told it "busy". It gives the functions ps2mcp.irx
imports, under ps2ip's name and numbers, so ps2mcp.irx is the same file over either.

**On this PC** (`scripts/net-test`, in a network of its own with a tap device, no root):
18 of 18 against Linux's TCP, under the address and undefined-behaviour checkers. Ping
with a kilobyte; 1,000 small exchanges at 0.56 ms; a megabyte each way the same; a second
connection refused and the first going on; twenty connections in a row; one after a reset
and one after a host that went without a word; 300,000 bytes through windows that shut for
three seconds; 100,000 bytes with every seventh frame lost one way, every fifth the other,
and every ninth and eighth both; a reader taking 100 bytes at a time.

**On a game's IOP** it takes 32,768 bytes: 28 KB of code, data and zeroed memory, of which
six frames of 1.5 KB are 9, and two threads' stacks. With netman, ioptrap and ps2mcp.irx's
build for a game that's 97 KB of ours, and 116 with the adapter's two drivers.

**Beside the ten games** (`scripts/game-stay --seconds 150 --settle 20`, 2026-12-18), with
it in ps2ip's place and ps2mcp.irx's build for a game:

| | ps2ip and ps2mcp.irx as they were | mcpnet and the build for a game |
|---|---|---|
| All loaded, ps2mcp.irx too | Ōkami, Katamari Damacy, Sonic | those, and Final Fantasy X, Shadow of the Colossus, Jak and Daxter, Disgaea |
| Refused for memory | Final Fantasy X, Shadow of the Colossus, Jak and Daxter, Tekken 5, Disgaea | none |

Least free after all were in, in KB, in all and in the largest piece: Katamari Damacy 529
and 497, Ōkami 460 and 423, Shadow of the Colossus 135 and 97, Final Fantasy X 105 and
80, Disgaea 69 and 18, Jak and Daxter 57 and 21. Each game ran as it does without, and
the asker's rounds came back right throughout (210 to 231 rounds in the six that ran to
the end).

- **Tekken 5:** every module loaded, ps2mcp.irx among them, and then the part gave up
  waiting for an answer about it. The asker never loaded. (Found later the same day: the
  timer ps2mcp.irx took, below.)
- Gran Turismo 4 and Tekken Tag are as before: the one starts its main program at 5 s,
  the other's old loading service refuses a module from memory.
- The adapter's drivers weren't resident in these runs: the emulator had no adapter then,
  so ps2dev9 left and smap was refused for want of it.

**With an adapter, and the host connecting** (`scripts/game-net --seconds 150`,
2026-12-18). Project Emotion has a network adapter as of that day (its
`docs/network-adapter.md`), so both drivers stay, frames pass through the piece's glue to
netman, and ps2mcp's host code on this PC connects to ps2mcp.irx beside the game: hello,
256 KB of the BIOS read through the IOP and compared with the image, then a 64-byte read
each second of this PC's time to the run's end.

| Game | The host | Least free on the IOP, KB: in all, largest piece |
|---|---|---|
| Final Fantasy X | Connected; the 256 KB the same; 758 reads right, none wrong | 81, 53 |
| Ōkami | The same; 220 right | 435, 411 |
| Shadow of the Colossus | The same; 286 right | 111, 82 |
| Jak and Daxter | The same; 146 right | 33, 18 |
| Katamari Damacy | The same; 218 right | 505, 475 |
| Disgaea | The same; 51 right | 45, 18 |
| Sonic (Sega Genesis Collection) | All seven loaded; the game starts a program with memory cleared at 22 s, before the host got in | |
| Tekken 5 | All but the asker loaded, as without an adapter; nothing answered the host | |
| Gran Turismo 4, Tekken Tag | Nothing loaded, as before | |

Every game ran as far as it does without, with its recipe's steps all come where it has
one. So in six of the ten the whole chain holds beside a game: the adapter's drivers,
netman, our network piece, and ps2mcp.irx's build for a game with its smaller stacks, for
two and a half minutes. Only the IOP's side was asked in that run; the EE's is next.

**The EE's memory, the same day.** ps2mcp.irx asks the EE as it does under the loader: a
request sent to a mailbox by the link's DMA and a bit put up. Beside a game the part that
stays takes it at each vertical blank and answers READ and WRITE. The asker used the same
mailbox, so the starter for this run loads none (`-DHOST`), and ps2mcp.irx's build for a
game now offers of the EE's side only its memory in HELLO, where it offered everything the
loader's resident does. `scripts/game-net` then also reads the part that stays through the
EE and compares what of it doesn't change with its file (but for the word the starter
writes the game's start to), reads 256 KB of the game's memory, and each second writes
four random bytes to the EE and reads them back.

In the same six games: the part's 5,592 bytes the same as the file, the 256 KB read in 0.6
to 3.7 s of this PC's time, and every write read back right, with every read through the
IOP beside it (49 to 597 of each a game, none wrong). The games ran as before, steps and
all. The other four are as they were.

**What the EE's side reached then was main memory from 0x80000 up**, by any of its names:
a read by a kernel address had stopped a game. One request is answered each vertical
blank, so 4 KB sixty times a second at the most.

**Why, and the rest of the EE's memory** (later the same day). The status register read
inside the handler was 0x70030C10: Sony's kernel calls a handler for an interrupt as it
runs a program, in user mode, with interrupts off. A kernel address is an address error
there. A program may write that register, and with the two mode bits cleared the handler
read the kernel's first word, the scratchpad, the ROM and a register by their kernel
names, and went on. So the part now makes its accesses that way, each of exactly the
width asked, and reaches:

| | |
|---|---|
| Main memory, all 32 MB, the kernel's included | By any name: through the cache by 0x0 and 0x8, past it by 0x2, 0x3 and 0xA |
| The scratchpad | 0x70000000 to 0x70003FFF |
| The EE's registers and the GS's | 0x10000000 to 0x1000FFFF and 0x12000000 to 0x12001FFF, by 0x1 or 0xB |
| The ROM, read only | 0x1FC00000 to 0x1FFFFFFF |

Anything else is BAD_ADDRESS. **It's a list because nothing catches a fault here**: the
loader's resident has a handler for a bad address and can try any, and the part has none
and wouldn't come back from one. Whether every address in the registers' two ranges reads
without a fault on a console isn't known; in the emulator they do.

In the ten games' run (`scripts/game-net --launch --seconds 150`), in each of the seven
that answer: 256 KB of the BIOS read through the EE the same as the image; the kernel's
first 128 KB read by words, some 68,000 bytes of it not zero; the scratchpad's 16 KB read
by quadwords; a timer's count and the interrupt mask read as registers; a read of
0x40000000 and a write to the ROM each refused; and the reads and writes a second apart
all right as before. The games ran as they had.

**Jak and Daxter and Disgaea are left 33 and 45 KB**, in pieces of 18 at most. That's inside
what they need in their first minutes and no margin to speak of for later.

**Still untried:** all of it on a console; a game past its first minutes; the EE's side
beyond memory (registers, a stop, what the game prints, a crash's report); and the emulator's adapter is itself only what PS2SDK's drivers were seen
to use, not a measured one.

### Asked for from ps2mcp as it ordinarily is (`start_game`)

*Built 2026-12-18, and tried in the emulator only.* The start of a game is the loader's
own now, so it's one tool and not a second program: the host's `start_game` sends RUN with
a flag for a game, and the loader (`start_game` in `console/ee/loader.c`, with
`console/game/start.h`, which the trial's starter is now a few lines around):

1. finds the game's program, the one the disc's SYSTEM.CNF names unless a path is given,
   and answers NOT_FOUND if it can't be started from where the loader is: a part whose
   bytes would fall on the loader's own memory, from 0x1A00000 to its heap's end, or on its
   stack at the top;
2. answers OK, waits half a second for that to leave, and takes off what it put on the EE,
   as for a hand-over;
3. loads the program's parts, puts the part that stays at 0xD0000 with the modules and
   their table under it, the console's own three addresses as ps2mcp.irx's arguments, and
   starts the game through the part by the last step (`go.S`).

The loader has the part, the network piece and ps2mcp.irx's build for a game inside it,
60 KB more of ps2mcp.elf. The part there waits twenty seconds after the game's IOP is up.
The host closes, then asks HELLO of whatever answers at the address every two seconds
until one says `mode=game`: until the game restarts the IOP, the ordinary ps2mcp.irx is
still there and answers.

**In the ten games** (`scripts/game-net --launch --seconds 150`: the emulator starts
ps2mcp.elf with the disc in, the host connects, asks for the game, and then makes the same
checks as before): **six answer from beside the game**, 14 to 68 s of this PC's time after
being asked, with the part read back the same, 256 KB of the game's memory read, and every
read and write each second right to the end (46 to 574 of each): Final Fantasy X, Ōkami,
Shadow of the Colossus, Jak and Daxter, Katamari Damacy and Disgaea. Final Fantasy X's and
Katamari Damacy's steps all came. The other four are started and don't answer, each for
the reason it had: Gran Turismo 4, Tekken Tag, Tekken 5, Sonic.

Jak and Daxter was refused at first. Its program has a part at 0x1DE7E80, above where the
loader is linked, and the rule was the starter's: nothing of the file above one's own
start. The memory between the loader's heap and its stack is free, and the rule is now
what it says in 1.

**Tekken 5, found the same day.** Every module loaded and then the IOP answered nothing
more, the part's own next call to it included. With ps2mcp.irx made to do nothing as it
started, all was well; putting its start back a piece at a time, it was the hardware timer
it takes and sets counting freely, to time sequences by. What Tekken 5 does with that
timer wasn't looked at. The build for a game offers no sequences, so it takes no timer
now, and it leaves the SPU2's place on the bus as the game has put it. **With that Tekken
5 is the seventh:** asked for under the loader, it answered from beside the game 53 s
later and 422 reads and writes a second apart were right to the end. The other six were
as before in the same run, and the three left are Gran Turismo 4, Tekken Tag and Sonic
(Tekken Tag answers since: "An early game's loading service", below).

A game's IOP is the game's. The controller's hook, the console's device taken over and
the handlers for a bad address are still put in beside a game, and each is a thing of the
same kind to suspect first when a game misbehaves.

**Ten minutes of each of the seven** (`scripts/game-net ... --launch --seconds 600`,
2026-12-18). ps2mcp.irx now says the IOP's free memory in HELLO (`iop_free`,
`iop_free_piece`), which the host may ask again, and the script asks every five seconds.
Every game ran to the end with the part called throughout, and every read and write a
second apart was right: none wrong in 268 to 2,172 of each.

| Game | Reads and writes right | The IOP's free memory, KB: in all, largest piece |
|---|---|---|
| Final Fantasy X, its 105 steps come | 2,172 | 107, 79, the same from first to last |
| Ōkami | 1,016 | 462, 437, the same |
| Shadow of the Colossus | 1,388 | 137, 108, the same |
| Jak and Daxter | 755 | 60, 35, the same |
| Tekken 5 | 2,013 | 78, 50, the same |
| Katamari Damacy, its 212 steps come | 1,365 | 659, 632 at first and last; least 528, 501 |
| Disgaea | 268 | 72, 30, the same |

These are more than the earlier runs had free: no asker is loaded (18 KB), and ps2mcp.irx
takes no timer. **Only Katamari Damacy's changed in ten minutes**, and it has the most to
spare. But only Final Fantasy X and Katamari Damacy have steps that play them; the other
five sit at their titles and opening films, where a game asks nothing new of its IOP. What
Jak and Daxter or Disgaea ask for when a level loads isn't seen here.

**When a game won't have it** nothing on the console is left to say so: the loader has
gone, and the part has no way to the host but the modules that didn't load. So the host
says what it saw. `start_game` notes when the ps2mcp that was there stopped answering,
which is the game restarting the IOP, and if nothing has answered from beside the game by
the end of its wait it reports that: either the old one never went quiet (the game may not
have started), or it did so many seconds after the asking and nothing came after (still
starting, a program of the game's own started since, or the modules refused).

**An early game's loading service** (2026-12-18). Tekken Tag Tournament's IOP image is
from 1999, and its loading service hasn't the call that loads a module from memory: the
call comes back with no answer, and nothing starts. The module loader under the service
can do it, though. The listing of the libraries registered on that IOP, read from the EE,
has `modload` at version 1.1 giving sixteen functions, the tenth and eighth of them the
ones PS2SDK's header names LoadModuleBuffer and StartModule. Only the service doesn't
offer them.

So the part gives the service a handler of its own. When the first module's load has had
no answer for three seconds, the part asks the IOP for a little memory, and writes there
some sixty instructions of the IOP's (`console/game/lmb.S`, ours) through the EE's view
of the IOP's memory at 0x1C000000. It finds the module loader's table by its name, fills
in the two functions' addresses and the handler the service had, and writes the new
handler's address into the service's record, which is at the address the bind gave. The
handler answers call 6 as a later service does, with the module's number and what its
start gave back, and passes any other call to the handler that was there. Then the load
is asked for again, and the rest goes as in any game.

In the emulator, Tekken Tag Tournament then loads all six modules and answers from beside
the game: **eight of the ten games** in `scripts/game-net --launch --seconds 150`, with
462 reads and writes right there and none wrong, and the seven others as they were. Each
of those took as long to answer as before, to a second or three, so none was given the
handler, which costs three seconds; the script says so outright from now on. In the trial
without an adapter (`scripts/game-stay ttt`) its IOP has 189 KB free with everything
loaded.

Three things were learned the slow way. The IOP's processor has a loaded value only an
instruction after the load, and the handler's first form jumped through a register it had
just loaded: to address 1. The handler grew past the 256 bytes first asked for, and its
last instruction, the one that gives the stack back, was written over by the IOP's own
record of the next piece of memory. And the part's own interrupt handler has to be in
kernel mode to see the IOP's memory, as for the kernel's.

**Untried on a console, and with two things to doubt there.** The IOP keeps a cache of
instructions, and nothing here empties it for the memory the handler is written to: if
that memory held code before, the IOP could run what it remembers. The emulator has no
such cache. And three seconds is a guess: a service that has the call but is slower than
that would be given the handler too, and the module might be loaded twice.

### On a console for the first time (2026-12-18)

An unmodified SCPH-70011 (BIOS 2.00), started from its card into ps2mcp by FreeMcBoot,
with an original demo disc of Final Fantasy XII in its drive. The same disc's image was
tried in the emulator first, under the 1.10 BIOS and under this console's 2.00, and
answered in both 35 s after the asking with every read and write right.

`scripts/update-console` put this build in place of the 1.2.2 running, with no hand on
the console. Then the one try Naomi agreed to: `start_game`, two reads, and no more.

| | The console | The emulator, the same disc and BIOS |
|---|---|---|
| ps2mcp as it was last answered | 2 s after the asking | |
| and first didn't | 9 s after | 9 s |
| It answered from beside the game | within the three minutes waited (the time wasn't noted) | 35 s |
| HELLO | `mode=game`, SCPH-70011, 4,096 bytes a message | the same |
| The IOP's free memory, and its largest piece | 384,256 and 359,424 | 384,512 and 359,680 |
| 256 bytes of the IOP's memory at 0x1000 | read, 173 not zero | |
| 256 bytes of the EE's at 0x100000, through the part | read, 44 not zero | |

So on a console's own kernel and IOP, under FreeMcBoot: the part that stays is called,
the game's IOP loads the six modules from the EE's memory, the adapter comes up beside
the game, and a request for the EE's memory is answered from the interrupt handler. The
free memory is within 256 bytes of the emulator's. The game went on: Naomi, at the console, said it
was running fine and still going some minutes after.

One thing differed: **a connection made straight after closing the last was refused**,
and one a few seconds later was taken. The network piece has one connection's worth of
everything and takes a moment to listen again; the emulator's runs keep one connection
open and never met it. A host that closes and comes back should try again.

**The wider reads, some twenty minutes on, with the game still running** (a second try
Naomi agreed to; each read was said before it was made, the registers last):

| Through the EE, beside the game | The console | The emulator, the same disc and BIOS |
|---|---|---|
| A read of 0x40000000 | refused, BAD_ADDRESS | the same |
| The kernel's first 128 KB, by words | read in 0.6 s, 72,874 bytes not zero | 72,715 not zero |
| The scratchpad's 16 KB, by quadwords | read in 0.1 s, 12,953 bytes not zero | read |
| 256 KB of the ROM at 0xBFC00000 | the same as the 2.00 image, every byte, in 1.1 s | the same, in 1.9 s |
| The first timer's count, twice | 0 and 0 | 0 and 0 |
| The interrupt mask | 0x1806 | 0x1806 |

So an interrupt's handler on a console is let into kernel mode by the status register as
in the emulator, and the kernel's memory, the scratchpad, the ROM and two registers read
from there without a fault. The IOP's free memory was the same after as before, to the
byte, and the game went on.

**Writes, for three minutes** (a third try agreed to). Four random bytes written through
the EE to the part's own scratch at 0x90080 and read back, and 64 bytes of the IOP's
memory read, once a second: 175 writes read back right and none wrong, 175 reads of the
IOP the same each time, and the IOP's free memory the same at each of eighteen askings.
The four bytes were put back as they were found.

Not tried there: a write to anything but that scratch; the registers past those two, and
the GS's; the controller; a stay of hours; the handler for an early loading service; and
no other game or console.

### Through a program the game starts itself: ExecPS2 (2026-12-18, the emulator only)

Naomi agreed to a change to the running kernel for this, in the emulator, and asked that
it be made only when it's needed: **ps2mcp as it ordinarily runs leaves the kernel as it
found it, and the change is made by the start of a game.**

A game that starts another program by ExecPS2 keeps its memory and loses its handlers
(above), the part's with them. So `game_go()` gives the kernel a few instructions of the
part's in place of its own ExecPS2, with SetSyscall. They keep the start the game asked
for, and have the kernel's own ExecPS2 start the program at the part's way in instead,
which adds the handler again as it did for the first program and goes on to that start.

**The kernel has no call that says where its own ExecPS2 is**, and the part needs it. So
the starter copies the kernel's 512 KB, gives the call, and looks for the word that
follows what's given: what the copy has there is the kernel's own. Nothing of the
kernel's insides is assumed but that its table of calls is in its memory. Under BIOS 1.10
the words are at 0x8001259C for ExecPS2 and 0x80012598 for LoadExecPS2. If one isn't
found once the start stops there and says so, since the call is ours by then and goes
nowhere.

**Two faults in the first form of that, both only from the loader and neither in the
trial's starter**, which is why they were committed for some hours: started through
`start_game`, seven games of the ten and then a different six never began.
- The loops over the kernel's memory ran in kernel mode with interrupts on. An interrupt
  that finds a thread in kernel mode doesn't come back to it properly under Sony's
  kernel, and the loader has interrupts coming where the starter has none. The loader's
  own kernel-mode code turns them off first, and so does this now.
- What was given was looked for once, and the kernel keeps a thread's registers in its
  memory too. It's given three times now, ours, another value and ours again, and only
  the table's word follows all three.

And what the start says from there on goes to the EE's serial port, not through the
loader's printing, which may no longer have anywhere to go.

With both mended, all ten in `scripts/game-net --launch --seconds 150`: the eight that
answered answer, Gran Turismo 4's part is called to the end, and Sonic's twelve steps
come.

The part counts the programs started through its way in. One started while modules were
being loaded has the loading begin again at its module after the settling, since the
answers under way went to a library that's gone; one started while it serves changes
nothing, as the IOP is as it was.

**Gran Turismo 4** starts its main program this way at 5 s. With the change the part is
called to the run's end (148 s of 150, where it had been 5), through that start and the
restart of the IOP after it, and in the trial without an adapter the EE's side answered
666 requests. Final Fantasy X and Disgaea, tried again with it, are as they were.

**LoadExecPS2 has to be given too, to take the change away.** It clears programs'
memory, the part's instructions with it, and the kernel was left calling cleared memory
for the ExecPS2 that ends every LoadExecPS2: Sonic stopped in the kernel at its program's
start, where without the part it had gone on. (The first form of this was committed that
way, for an hour.) So the kernel is given a second few instructions, in place of its own
LoadExecPS2, which write the kernel's own two back into its words for them and go on to
its LoadExecPS2. The game then starts its program as if nothing had been there: Sonic's
12 steps come again, and the part is lost at 22 s as before the change.

**But ps2mcp doesn't answer beside Gran Turismo 4, and for another reason: it's the one
game of the ten with its own network.** Its IOP has Sony's `dev9`, version 1.9 with
fourteen functions, and `inet`, `netdev`, `netcnf` and `inetctl` besides. ps2mcp's dev9
finds the name taken and leaves, and its smap doesn't link against Sony's, which has two
functions fewer (-200). The adapter is the game's there. What to do about a game that
wants the adapter itself was an open question, and this is its first case.

### Through LoadExecPS2: the part does it itself (2026-12-18, the emulator only)

What the kernel's LoadExecPS2 clears is everything a part could be in but the kernel's
own memory, so there's no staying through it. With Naomi's word the part does the call
itself instead (`console/game/load.c`), and the kernel's own is kept for if that fails.

1. The instructions given to the kernel for LoadExecPS2 keep the file's name and the
   arguments in the part's memory, and have the kernel's own **ExecPS2**, which ends the
   old program and clears nothing, start a stage of the part's through its way in.
2. The stage is then the only program there is. It clears memory from 0x100000 to the
   top and the scratchpad, restarts the IOP with the ROM's own modules by the command
   Sony's loader was watched to send, starts the link, has the IOP's loading service put
   the file's program in memory (its call 1), and asks for it with ExecPS2, which comes
   through the part's way in like any program a game starts.
3. If the IOP doesn't load the file, the stage sets a word and asks for LoadExecPS2
   again: the kernel is then given back its own two calls and does it, without the part.

**The stage and its link are Project Tabula's EELOAD**, Naomi's own under the same
licence, taken nearly whole (`console/game/link.h`): it was written to do what Sony's
loader was watched to do, with no interrupt handler and nothing of PS2SDK's. So the IOP's
restart came with it, and nothing was left out to add later. The part grew to 11.8 KB of
instructions, 22 KB with its memory, in a place of 64 KB.

**One thing Tabula's didn't have to know: Sony's kernel doesn't hand back every register
across a call.** The compiler had kept the command being waited for in a register across
the call that lets the next packet in; under Tabula's kernel it was still there, and
under Sony's it wasn't, so the stage waited for ever with the program already loaded.
Here the call is a function of its own and the compiler is told what it may lose.

**Sonic** (Sega Genesis Collection), whose menu starts each game's program this way:
the part is called to the run's end, the modules are loaded a second time on the new
IOP, the game's twelve steps come, and the host connects and reads and writes right
after it. **Nine of the ten games answer** in `scripts/game-net --launch --seconds 150`;
the others are as they were, and the tenth is Gran Turismo 4, whose adapter is its own.

What a game might miss: the kernel's own also initializes the GS, the timers, the DMA
controller and the rest "with memory clear", and ours goes through ExecPS2's
initializing, "without". Memory is cleared by the stage from 0x100000, not from 0x80000.
One game is all it has been tried with.

### Gran Turismo 4 and the adapter: what was found (2026-12-18, the emulator)

A study, with nothing changed. The game was run by itself with an adapter plugged in and
the link and the adapter watched (`--watch-sif`, `--watch-network`).

- **Its main program loads its modules by file name, through the loading service's
  call 0**, after its second restart of the IOP, in this order: SIO2MAN, MCMAN, MCSERV,
  SIO2D, DBCMAN, DS2U_D, LIBSD, USBD, **INET, NETCNF, INETCTL, DEV9**, MSIFRPC, LIBPDI,
  PDICDVD, PDISPU2, PDISTR, PDIUSB, USTORAGE, LGDEV, POWOFF, **RTINETB**, all from
  `cdrom0:\IRX\`. The restart's own image, `IOPRP300.IMG`, brings none of the network's.
- **The game's driver goes to the adapter as the game starts**, not when a network mode
  is chosen: it resets the adapter and tests it by the link chip's loop-back, within
  seconds of the modules loading. So ps2mcp's driver on top of Sony's `dev9`, with the
  game's own driver not there yet, isn't to be had: the game's is there from the start.
- **In the emulator that test never passes**, and the game's driver begins again every
  ten seconds, with the bay's power off and on each time. The emulator's adapter was made
  from PS2SDK's driver and doesn't do what this one asks (Project Emotion's
  docs/discoveries.md). So what the game's driver does once settled can't be seen here.

**What that leaves.** The game asks for `DEV9.IRX` by name, twelfth of its loads, and
everything of its network that touches the adapter needs that library. A handler of the
part's on the loading service, of the kind an early game is already given, could answer
that one load as a module that started and left, which is what Sony's `dev9` does on a
console with no adapter. The game would then find no adapter, ps2mcp's own `dev9` would
find the name free, and the rest would go as in the other nine. It would cost the game
its network play while ps2mcp is beside it, and it means being on the loading service
within the first seconds of an IOP, where the part now waits twenty for it to settle.
None of that needs the emulator's adapter to be any better than it is.

### ps2mcp's driver for the bay in place of a game's, and the game's Ethernet driver refused (2026-12-18, the emulator)

Naomi's choice, over refusing the game's `DEV9.IRX`: the bay's driver is one both sides
can share, since PS2SDK's has Sony's name, version and functions and two more, so a
game's other modules for the bay find what they ask for. What can't be shared is the
Ethernet driver above it, one chip with one set of tables and interrupts, and the two
answer to different network stacks. So the game's is refused, and the game has no
network while ps2mcp is beside it.

**The part's handler is now in front of every game's loading service**, not only an early
game's, from within a second of an IOP coming up (`console/game/lmb.S`):

- A load by name of a file with `DEV9.IRX` in its name is answered by loading ps2mcp's
  `dev9`, whose bytes the part has left in the IOP's memory, once. The part takes them
  back after the settling, and loads its own `dev9` then only if the game never asked.
- A load by name of a file with `SMAP.IRX` in its name is answered as a module that
  started and left, with nothing loaded. That's the name of Gran Turismo 4's Ethernet
  driver, which it loads after the list above was taken.
- A load from memory is answered by the handler where the service hasn't the call, as
  before, and every other call goes on to the service's own.

**Two forms of this stopped the game, and say what's safe.**
- *The part acting within a second of a program's start.* The program was about to
  restart the IOP, and what was asked of an IOP then stopped the restart. The part is
  early only on an IOP it has just seen come up; after a program's start, as at the
  first, it waits the twenty seconds.
- *The part loading its `dev9` itself, early.* A call of the part's to the loading
  service fell across the game's own, which were going one after another through the
  same service: a service has one place for what's sent it, and a program's library
  sends one call at a time, which the part's calls go round. So the loading is done by
  the handler, on the service's own thread, in the game's own turn. The part's one early
  call is to the memory's service, for the two pieces it leaves.

**PS2SDK's netman registers a second library, `netdev`**, the name of the library of
Sony's stack that an Ethernet driver registers with, so a driver written for Sony's can
be used with it. Gran Turismo 4's `INET.IRX` has a `netdev` there first, netman's
registering fails, and netman leaves, which is why it had always left in this game and
taken the modules after it with it. Nothing of ps2mcp's uses that library, so in the copy
a game's IOP is given, the name is changed in the table that gives it
(`game_rename_netdev()`).

**All ten games answer** in `scripts/game-net --launch --seconds 150`. Gran Turismo 4:
ps2mcp's `dev9` in place of the game's, one file refused, 160 reads and writes right and
none wrong, 644 KB of the IOP free, and its 20 steps come as without ps2mcp. The other
nine as they were; none asks for a `dev9` or an Ethernet driver of its own.

What isn't known: what the game does in its network menus with its driver refused; a
game that wants `dev9` for a hard disk, which should find ps2mcp's as good as its own and
hasn't been tried; and whether one early call to the memory's service can fall across a
game's own, which none of the ten showed.

**What isn't there:** a way back to the full ps2mcp but the console's reset, and the
things listed under what's still untried above.

### Holding the game, its registers, and the way back (2026-12-18, the emulator only)

**`halt`, `registers`, a register set, and `resume` work beside a game**, as they do for a
program the loader started, and by the same means: the processor's instruction
breakpoint, set for user mode on every address under 32 MiB. The exception comes to
`stay_halt` in the part (`console/game/entry.S`), by a jump at the kernel's vector for
it, 0x80000100, which the starter writes as it starts a game and at no other time. Every
general register, HI, LO, Status, Cause and where it was are kept, and the game's thread
is sent to wait in the part above every other thread, with interrupts on: the game's
handlers go on being called, the part's with them, and it answers the host as before.

**A handler is in user mode too**, on the kernel's stack with interrupts off (Status
0x70030C10, stack 0x81F70, called from 0x81FEC under BIOS 1.10), and the breakpoint is
set from the part's own handler, so that's what it finds first. The loader's way, to take
the breakpoint off and set it again at the next vertical blank, would find the handler
every time. So an instruction caught in a handler is gone on with in kernel mode, where
the breakpoint doesn't look, and the breakpoint stays: the handler ends, the kernel
returns to a thread, and the thread is held.

**So a game is held where the vertical blank found it**, which for most is one place,
the turn it waits in: of the ten, eight were held at the same instruction every time,
Ōkami at five places and Tekken Tag at six.

**`reboot` works beside a game**: ps2mcp.irx puts its bit up, and the part, from its
handler, has the IOP start again with the command a kernel's loader sends it and goes to
the processor's reset vector, as the loader does it. In the emulator the ROM starts over
from its first line. It's the way back from a game without the console's button, to
whatever the console starts by itself, which on a console set up to start ps2mcp is
ps2mcp. `reset` isn't taken beside a game: there's no loader there to start again.

**All ten games**, `scripts/game-net --launch --seconds 150`, each held every eight
seconds: 216 holds, all right (the registers the same at two readings half a second
apart, a register written, the game sent on and found running), every read and write
between them right, and the games' own steps come as before.

### The rest of the debugger, a crash, and what's printed (2026-12-18, the emulator only)

**A step, the host's breakpoints, the watch, and the registers a frame hasn't** (the
FPU's, HI1, LO1 and the shift amount, COP0's, VU0's) work beside a game as they do for a
program the loader started, and by the loader's own means, which the part now has too.

**The exceptions a program dies of are asked of the kernel** (`SetVCommonHandler`,
`SetVTLBRefillHandler`) at each program's start, from the way in, and come to
`stay_crash`. In a thread, the game is held there whatever it was: a step's break, a
breakpoint of the host's, or **a crash, which holds the game where it died**, and the
host is told as of any hold, with the exception and its address. A host that connects
later asks whether the game is held, and finds it so. An exception in an interrupt
handler has no thread to wait in its place: it's said on the EE's serial line and stopped
at, and the console needs its button, as under the loader.

**A write to main memory is followed by the kernel's flush of the caches**, in the form
a handler makes it: a breakpoint is a write, and what's run has to be what was written.

**No other thread of the game's runs between the exception and the game's being sent
on.** There's one frame and one stack to hold a thread with. Interrupts are off from the
exception until the held thread's priority is over every other's, and off again before
it's put back, and it's put back in the form a handler uses, which changes nothing until
the next interrupt ends. The form a thread uses gives the processor to a thread above at
once: in Final Fantasy X one ran on, to the host's breakpoint, while the held one was
still leaving, and the part had nowhere to hold it.

**A game may ask for the exceptions itself**, after its start, for a screen of its own
to die at. Shadow of the Colossus does: a step's break went there and never came back.
So they're asked for again at each hold, and from a game's first hold on they're the
part's. Before it, such a game's crash goes to its own screen and the host isn't told.

**What's printed**: ps2mcp.irx takes the IOP's `tty` on a game's IOP as on its own, so
what's printed there, by the IOP's modules or by the game through the IOP's files, comes
to the host as output. In ninety seconds of five games nothing was printed after ps2mcp
was in, on the IOP or on the EE's serial line, so only ps2mcp's own drivers' lines were
seen to arrive. What a game prints in the twenty seconds before ps2mcp is there isn't
kept for it.

**All ten games**, each held every eight seconds, 217 holds, all right, and at the
second of each: three steps, the other registers read and one written, a breakpoint
come to, a watch on stores to the 64 bytes under the stack's top come to (in nine;
Shadow of the Colossus's thread stores nothing there in five seconds), and a crash, made
by sending the game on from an address that isn't an instruction's, held as an address
error at that address, after which the game was put back where it was and went on. Every
read and write between right, and the games' steps come as before.

**A handler is told from a thread by its stack**, the kernel's at 0x81F70 under BIOS 1.10
and 2.00 both, and the kernel's own few instructions that call one, which begin on the
thread's stack with interrupts off in Status, by where they are, at 0x81Fxx. A thread of
the game's with interrupts off in Status is neither, and is held; the first form went by
Status alone and would have sent it on in kernel mode. (Going by the stack alone held
the kernel's calling instructions as a thread, and both games it was tried on stopped.)
A held thread waits with interrupts on by both of Status's bits, whatever it had, and
has its own back as it's sent on. Tried by having every third hold look so: under both
BIOSes, Ōkami and Final Fantasy X answered and went on.

**Under BIOS 2.00**, the slim's, all ten the same as under 1.10: 214 holds right, the
steps, a breakpoint and a crash in ten and the watch in nine, every read and write
right. The kernel's two calls are found there at other addresses (ExecPS2's word at
0x80014F5C, LoadExecPS2's at 0x80014F58).

Not done: a game whose threads all wait is held when one runs. A break instruction of
the game's own holds it, where the kernel would have stopped it.

### On a console again: the kernel's calls, the debugger and the way back (2026-12-18)

The SCPH-70011 again (BIOS 0200AC20040614, unmodified, ps2mcp 1.2.2 started from its
memory card), with the same demo disc, Final Fantasy XII's. Six tries, each asked of
Naomi first, each with what it was new for a console to do. All six passed, and Naomi
saw the demo stop for a moment at each hold and play on.

| Try | What was new on a console | What came of it |
|---|---|---|
| `scripts/update-console` | nothing | this build in place of the card's, with the game ability |
| `start_game` | the kernel's two calls given, the jump at the breakpoint's vector, the exceptions asked for, the handler in front of the loading service | answered from beside the game 28 s after the asking; the one before last answered at 2 s and was gone at 9, as in the morning; 383,488 bytes of the IOP free |
| Reads and writes, 181 s | the caches' flush from the handler after each write to main memory | 256 KB of the BIOS the same through both processors; 175 reads and 175 writes read back right, none wrong; the vector reads `lui k0, 0x000D`, `ori k0, 0x0168`, `jr k0`; free memory unchanged |
| `halt`, registers, `resume`, five times | the breakpoint's exception from a game; a handler sent on in kernel mode; the thread's calls by number | held 0.6 s after each asking, at 0x0046E828 (a `jr ra`) each time, the registers the same at two readings, sent on and running after each |
| Steps, the other registers, a breakpoint, a watch | a break written in the game's code; an exception come to the part's hooks; the data breakpoint; the flush from the held thread | three steps, through the return to 0x00254A90, 0x00254A94 and 0x00254A9C; the FPU's, COP0's (PRId 0x2E42) and VU0's read and one written; the breakpoint at 0x0046E828 come to in 0.13 s and the instruction there the game's own again after; the watch on stores under the stack's top come to in 0.08 s, at 0x00471D34; the game running ten seconds on |
| `reboot` | the reset vector from a handler beside a game | the console started over, and the ps2mcp its card starts answered 31 s after the asking |

Not tried on a console: a crash; a game that starts a program of its own (ExecPS2,
LoadExecPS2 and the part's own loading); a game with its own driver for the bay; any
disc but this one; the SCPH-30001.

### A watch for a host, for a game that can't be stayed beside (2026-12-22)

A game ps2mcp couldn't stay beside left a console that nothing reached: the IOP with no
memory for a module, a driver of the game's own in the way, a network that never came up.
`start_game` could only say "started, not answering", and someone had to press the button.

So the starter can be told how long a host is given (RUN's second argument with the game
flag, the WATCHDOG ability: [protocol.md](protocol.md)). The loader writes the seconds to a
word under the table of modules (0x900C0), and the part that stays keeps them at its first
call. ps2mcp.irx's build for a game raises a bit of the link's flags of its own (0x1000)
each time it answers a HELLO. The part looks for the bit at every vertical blank, in
whatever state its loading is in: seen once, the watch is over for good. If the time
comes first, it starts the console again from its ROM as it does for the host's `reboot`.

The watch is for the start alone, on purpose. Once a host has said hello nothing starts
the console again: not the host leaving, not the game restarting the IOP and the modules
being loaded a second time. A console started over under someone playing would be worse
than one that needs its button. What it costs is that a game whose IOP won't take the
modules the second time is as it was before this.

It ends the game where it is, as `reboot` does. A game that writes to a memory card in
its first minutes, with no host yet come, could be caught mid-write; the host's
`start_game` can turn the watch off for one.

Before either restart the adapter is shut down, for the reason the next section gives. A
host's `reboot` has ps2mcp.irx do it, by the bay's driver's own call (`Dev9CardStop`). The
watch has no host to have asked, so the part asks: a bit of the flags the other way
(0x200), which ps2mcp.irx's build for a game takes as a request to shut the bay down,
answering with a bit of its own (0x2000). The part waits three seconds for that and
restarts the console either way.

Tekken 5 in Project Emotion (BIOS 1.10), through ps2mcp's own loader, 60 seconds given:

| The host | What came of it |
|---|---|
| Asked for the game and never came back | The part loaded all six modules and was serving; at 59 s into the game it said no host had said hello, had the bay shut down, and started the console again |
| Asked and waited, as `start_game` does | Answered from beside the game 31 s after the asking; the part said the watch was over 24 s into the game; the reads, writes, holds, steps, breakpoint, watch and crash of the earlier trials all right, and the part still being called at the run's end, 143 s in |

The host's side is tried against the mock, which has the ability: a game nothing comes
back from, one that's there and never said hello to, and one said hello to and left.

Not tried: a game that fails before the part's first call (the part's handler never
added), where there's nothing to count the time.

### Coming back from a restart, on an SCPH-70011 (2026-12-22 and 23)

*This section and the next were put in order on the 23rd from two days' notes, some of
which had concluded things the next run took back. What's here is what stood.*

The console is an unmodified SCPH-70011 that starts ps2mcp from its memory card, with
Final Fantasy XII's demo in it. The watch worked the first time it was tried there, and
what came after it didn't: the ps2mcp the card starts next either said a module hadn't
loaded, with smap in red, or stopped at "Starting" with the Network row empty. A `reboot`
did the same, from beside a game or with none. The reset button cured it each time. A
`reboot` on the 18th and one on the 19th had come back; why those did isn't known.

**What PS2SDK's two drivers do at their start**, read in its public source at the commit
the toolchain's image was built from (ps2sdk `e349fa3c`, 2026-10-27; `iop/dev9/dev9` and
`iop/network/smap` haven't changed since):

- The bay's driver first writes three registers of the IOP's bus controller (0x1F801418,
  141C and 1420), which say how the bay's part of the bus is driven. Then it looks at one
  bit of the bay's power register. **Set**, it takes the adapter as running: no power-on,
  no test, only the Ethernet address read from the adapter's EEPROM. **Clear**, it powers
  the bay on (a second), then tests the Ethernet chip by sending itself one frame through
  the PHY in loop-back. A test that fails is tried again after the bay is shut down and
  four and a half seconds waited, eight times in all: about fifty seconds. After the
  eighth the driver still loads, and marks the Ethernet address as not to be had.
- Its interrupt handler loops while the adapter's interrupt status and mask have a bit in
  common.
- The Ethernet driver refuses to load if the address isn't to be had (that mark, or an
  EEPROM that answered with an error), if its sum is wrong, if the chip's revision reads
  wrong, or if a reset of the chip's FIFOs or of the EMAC doesn't finish in ten milliseconds.

**What the console is like after a restart through its ROM.** The restart leaves the bay
as it was, where the button doesn't: the power register still says on, and **the adapter
answers every read with ones**. The driver takes it as running and does nothing; the
EEPROM's error bit is one of the ones; and the Ethernet driver leaves. That is smap in
red. The start that stops at "Starting" is most likely the driver's interrupt handler: an
adapter reading all ones always has a bit of status and mask in common, so if the bay
raises its interrupt once the driver has enabled it, the IOP never leaves the handler.
That one is inferred from the source and the screen, not measured.

**The loader says what it found**, on the screen when a module doesn't load, in what it
prints at every start, and to the host as `bay` in the identity `status` gives. Modules
of a few instructions (`console/iop/bay.c`) are loaded around the bay's driver: one before
it reads the bay's own registers, the driver's load is timed, and one after asks the
driver for the Ethernet address and reads the adapter's revision. On the screen, two rows,
"Bay" and the one under "Now":

| On the screen | What it is |
|---|---|
| `chip 30 power 00 r60 0 r62 0 r64 00` | Before the driver: the bay's controller (30 an expansion bay, 20 a PC card slot, 00 none; the SCPH-70011 says 32), its power register (bit 2, the 04, is "already on"), and three more of its registers |
| `dev9 1.0 s (28, 0)` | How long the driver took, its module's number and what its start returned. A second is a bay powered on and a test passed at once; six and a half more for each test that failed, fifty-odd for all eight; next to nothing is a bay found on |
| `after: power 05 rev 11 has 01` | After the driver: the power register again, the adapter's revision and what it says it has (bit 0 Ethernet). The Ethernet driver wants a revision of 11 or more |
| `addr good` | What the driver says of the Ethernet address: `good`, `EEPROM error`, `test failed` (the chip's, all eight times), `all zeros` or `sum wrong`. Anything but the first is why smap won't load |
| `smap (-200, 1)` | The module that failed, its number or the loader's error, and what its start returned |

The identity's `bay` is the same in one line: `chip 32 power 00; dev9 1.0 s; after power
05 rev 13 addr good` is this console come up from its button and well. `, shut down` after
the power says the loader found the bay on and shut it down first, and `; again` at the
end that it started over, both below. After the restart that failed the screen said `chip
32 power 05 r60 0 r62 0 r64 03; dev9 0.0 s`, then `after: power 05 adapter rev ff has ff
address EEPROM error`.

**What cures it**, three things, each for a restart the one before doesn't reach:

1. **The adapter is shut down before a restart**, by `reboot` and by the watch, as above.
   The next driver finds the bay off and powers it on afresh.
2. **A bay found on is shut down before the driver loads**, every time. A restart nothing
   shut the adapter down for (a game's module that wasn't there to be asked, a program
   that jumped to the ROM) would otherwise meet the driver as above. The module that does
   it writes only the bay's own registers, as `Dev9CardStop` writes them, and waits a
   second. It costs two seconds at a start that found the adapter running and well, as
   after `update-console`.
3. **If the adapter still reads all ones or zeros after the driver**, the loader has the
   driver shut the bay down, starts the IOP afresh and loads everything again, once. The
   EE's library forgets who takes its SIF commands each time the IOP is started afresh, so
   the loader gives its handler again: without that the console answered a hello after
   such a start and ran nothing.

**The adapter mustn't be read before the bay's driver has loaded.** A first form of the
second cure looked at the adapter's revision to decide, and the console stayed at
"Starting" with no module named, three times, from the card and from ps2link. The module
that reads the same register after the driver has never hung. Most likely a read of the
adapter's addresses with the bus controller's three registers as a fresh IOP leaves them
is a bus error on the IOP, which stops it with nothing shown; nothing has read those
registers on the console, and Project Emotion answers the read whatever they hold. The
card was put back by starting 1.3.0 from ps2link, which the owner had started by hand. **A
build that changes how ps2mcp starts shouldn't go on a card before it has started on that
console from ps2link or `update-console`**, and a backup on a card wants `.elf` at its
end, since uLaunchELF runs nothing else.

What the console did with all three, the build on its card:

| What | How it went |
|---|---|
| A start from the button | `chip 32 power 00; dev9 1.0 s; after power 05 rev 13 addr good`, every time |
| `reboot`, with no game and from beside one | Back in 13 to 18 s, every time of more than ten |
| The watch's restart, no host, 60 s given | ps2mcp answering again 86 to 112 s after the game was asked for, nobody touching the console, a program run after each: four of four the first night, and every one of some thirty since |
| The start-over (3) | Seen once, before the second cure was in: it brought the network up. Not needed since |
| Released 1.3.0, for comparison | Stays beside the game from the card as it did on the 18th. Its `reboot` from beside the game didn't come back |

Two ways of having the part say why a start had failed were tried and dropped. A record
left in the EE's memory before the watch's restart: memory doesn't outlive a start through
the ROM here (a pattern written at 0x01000000 and 0x01800000 read as zeros after a
`reboot`), nor the button; and the one run with the record's writing in the part ended at
a black screen with nothing answering, for a reason not found.

The loader also has the bay shut down, by the driver's own call, before it starts a game,
so that the driver loaded beside the game powers the adapter on as the loader's own now
does. It isn't shown to help or to hurt: games started without it came up as often.

### Pings as a game starts, on the same console (2026-12-22 and 23)

Some starts of the game left ps2mcp not there beside it: no ping answered while the game
ran, and at the watch's restart no module of ps2mcp's to shut the bay down. What sorted
the runs, after two sortings that didn't hold (by how the adapter had been powered, and by
whether a host was waiting), was the test's own pings: **something asking for the
console's address while the game starts.**

| While the game started | ps2mcp came up beside the game |
|---|---|
| Nothing sent to the console's address: a host waiting (9), with broadcasts for another address (1), or no host at all (4) | 14 of 14 |
| The console's address pinged every three seconds, a host waiting or not | 12 of 24 |
| The same, on a build whose network piece ignores pings | 3 of 4 |
| The same, on a build whose piece sends no frame at all | 11 of 12 |
| The same, with the piece quiet for its first three seconds, as it now is | 10 of 12 |

The trial builds were a line changed and sent with `update-console` before each start,
not kept. What the rows say:

- It's by chance each time, and the odds aren't steady: none of eight on the first
  evening, five of six in one hour of the second. A host waiting doesn't save it. One
  failure had a host waiting, and `start_game` said "restarted without the game" 110 s
  after the asking.
- It isn't the answer to a ping, since a piece that ignores them failed too.
- It's mostly something the piece sends, since one that sends nothing nearly always came
  up; and since a piece that came up went on answering pings for half a minute with no
  harm, it's something sent early, as the drivers and ps2mcp's module are still starting.
  The first such frame is the answer to a request for the console's address.
- Broadcasts for another address did nothing, the once it was tried.
- The loader's own start, with PS2SDK's stack over the same drivers and the same pings
  running after every restart, never failed. So it's in ps2mcp's own network piece or in
  how it meets the drivers.
- Project Emotion doesn't show it: Tekken 5 pinged five times a second, and this
  console's disc and BIOS at five a second, one a second and one every three, all came up
  (`PING=<seconds>` with `scripts/game-net`).

**So the piece keeps quiet at its start.** It sends nothing, and drops what comes, until
three seconds after ps2mcp's module has given it the address; then it announces itself
and answers as before. A host's request for the address and its connection are asked
again, so the cost is those seconds. Ten of twelve against twelve of twenty-four is
better and isn't proof, the odds having wandered as they have; it's kept as costing
little.

What isn't known: what an early frame runs into. And the count has a soft place. Whether
a start came up was judged, where no ping could be answered, by the bay being found off
after the watch's restart, a module there to shut it down. One of the quiet build's two
failures was found with the bay off and yet had answered no ping: a module there and a
network that wasn't. The bay can't tell that from a start that worked, so the eleven of
twelve may hide one.

For a user it comes to this: on a network where nothing else asks for the console as a
game starts, `start_game` has not failed here; where something does, it may, and the
watch brings the console back.

On the 23rd, as 1.3.1 from the card: the game asked for with a host waiting answered from
beside it in 32 s, 382,720 bytes of the IOP free, its reads right, and `reboot` had the
console back in 18 s.

And one run of `scripts/watchdog-test` the same day, 1.3.1 from the card, no host and
nothing sent: the console was back by itself 101 s after the asking, and **the bay was
found on**, `power 05, shut down`. By that sign ps2mcp's module wasn't there beside the
game, on a network nothing was asking the console on, which is the first such start of
fifteen. One run: it may be the fault above showing without the pings, or something of the
quiet start's, or the bay's sign being wrong the other way. Not yet looked into.

Five more the same way: the bay found on after two, off after three. So three of six
starts of 1.3.1 with nothing sent show the sign of a module that wasn't there, where the
build before the quiet start showed it in none of four, and no start with a host waiting
has. It isn't one bad run. Whether it's the quiet start's doing is the next thing to ask,
by the same test on the build before it, turn about.

Begun, and not got far. Four more of 1.3.1 first (the older build's sending had failed
unnoticed): the bay on after three. So four of ten starts of 1.3.1 with nothing sent came
up, by that sign. Then the build before the quiet start, sent with `update-console`, and
the game asked for the same way: **nothing answered again, not in 240 s, not a ping, until
the reset button.** It's the first restart that didn't come back since the loader began
shutting the bay down before its driver, of forty-odd, and what the screen showed wasn't
noted. The comparison isn't made.

**Reading and the emulator find nothing in the quiet start.** In Project Emotion, this
console's disc and BIOS, 1.3.1, no host and nothing sent: all six modules loaded, the
part was serving from then to the watch's end, and ps2mcp's module shut the bay down when
asked. Read again, the quiet start touches only what the piece sends and takes in; the
answer to the part's request to shut the bay down is ps2mcp.irx's own thread, which
doesn't wait on the network.

**The bay's sign may not mean what it's been taken to.** PS2SDK's bay driver, when its
test of the Ethernet chip fails, shuts the bay down, waits four and a half seconds and
tries again, eight times. A start caught in that at the watch's end has no module of
ps2mcp's yet and a bay that is off most of the time: found off after, and counted here as
a start that worked. And a bay found on says only that nothing shut it down in the three
seconds given, whether ps2mcp.irx wasn't loaded or was and didn't answer. So the counts
above, where they rest on the bay alone, are less than they look. What the part knows at
the watch's end (which module it was loading, and what each returned) is what's wanted,
and nothing carries it past the restart yet.

**What outlasts a restart through the ROM, and the word left in it.** On the SCPH-70011,
written through ps2mcp as it idles and read after a `reboot`: sixteen bytes of the EE's
memory at 0x00090080 came back zeros, as those at 0x01000000 and 0x01800000 had; timer 0's
and timer 1's compare and hold registers came back as a start leaves them, and so did the
DMA controller's ring buffer's size and offset. **Its stall address (D_STADR, 0x1000E060)
kept what was written**, and before that held 0x5DFABF30, which nothing had written: the
ROM doesn't touch it. (Project Emotion read it as 0 whatever was written, and now keeps
it.)

So the part leaves one word there when its watch runs out: a mark, its state, the module
it was loading, how many times all six had loaded, whether ps2mcp.irx shut the bay down
when asked, whether it had ever asked the part for anything, the game's drivers refused,
and the seconds in the state. The loader started next takes it, clears the register, and
gives it once as `watch` in the identity; `scripts/watchdog-test` prints it, reading the
register itself when the console's own ps2mcp is too old to. In the emulator, Tekken 5
with 40 s given: `serving, module 0, loads 1, 19 s, bay shut, asked no, refused 0`. Not
yet tried on the console. One earlier try at a record, in the EE's memory, ended once at a
black screen for a reason not found; this writes one hardware register and nothing else.

On the console it works: six starts with the build sent by `update-console` before each,
no host and nothing sent, and after each restart the register said `serving, module 0,
loads 1, 32 s, bay shut, asked no, refused 0`. All six modules were loaded 28 s into the
watch every time, ps2mcp.irx shut the bay down when asked, and the bay was found off by
the loader after, so there the bay's sign and the word agree. **Six of six**, where 1.3.1
started from the card had the bay on after six of ten: the same code beside the game but
for the word. What differs is how the ps2mcp that started the game was itself started,
sent over the link or from the card after a restart. The starts from the card can't say
their word until the card's ps2mcp is one that leaves it.

Then with that build on the card (1.3.1 kept beside it as `ps2mcp-131.elf`), six more
straight from the card: the same word each time, the modules loaded 28 s in and the bay
shut. **Twelve of twelve that evening**, where that morning six of ten on 1.3.1 had the bay
on after. So it isn't how the ps2mcp that started the game was started, and no start has
failed yet with the word there to say how. The fault comes and goes by the hour, as the
pings' count did, and the word is on the card for when it comes again.

Six more the same evening with a ping every three seconds, to provoke it: all six came
up, a ping answered 33 or 37 s after the asking and the same word after. Eighteen of
eighteen that evening, pinged or not.

### What the work on a console getting itself back changed here (2026-12-25 and 26)

ps2mcp's loader now watches its IOP and leaves a word of its own when it restarts
anything ([supervision.md](supervision.md)). Beside a game little of that applies, and
what does:

- **The register doesn't keep its low four bits on the SCPH-70011.** A word left there
  with 2 in them read back without. The watch's seconds are in the word's low eight bits,
  so on that console they read in sixteens: the `32 s` above is 32 to 47, and agrees with
  the modules loaded 28 s in only as far as that. The word is left as it is, since a
  card's ps2mcp older or newer than the one that started the game has to read it; whether
  the bits go as they're written or over the restart isn't known.
- **The loader's own word has another mark and form** (`0xA6`, where the part's is
  `0xA7`), in the same register, and the loader started next tells them apart. It gives
  `last` in the identity, in words; a watch that ran out gives a `last` as well, beside
  its `watch`.
- **Nothing watches the IOP beside a game.** The loader stops looking for its module's
  sign as it starts a game, the game's module gives none, and the part's watch for a host
  is as it was.
- **A program that restarts the IOP, given to `run`, is no longer the button:** the loader
  notices in twenty seconds and starts itself afresh. A game still wants `start_game`,
  which is what keeps ps2mcp beside it.

### A driver for both stacks, kept for if it's wanted

*Decided 2026-12-18: not now.* A game with Sony's network stack could keep its network
beside ps2mcp if one Ethernet driver served both: ps2mcp's, registered with Sony's
`netdev` as well as with netman. Sony's side of that isn't in any public header, and
would have to be learned from what a game's driver and its stack say to each other.

### Two ways to make it smaller, kept for if they're needed

*Decided 2026-12-18: not now.* The set is inside the 120 KB aimed at, and these stay open
for a game that proves tighter deep into play than in its first minutes. The figures are
estimates, to 10 KB or so, for everything of ours without the adapter's two.

- **One module for the monitor, the network piece, netman's part and ioptrap's:** about 75
  KB where the four are 97. Little of it is a module's own overhead. It's what being one
  allows: bytes that come and go are held once where they're held twice (8), threads are
  shared (1 to 3), netman's 12 becomes the few functions smap uses of it, given under
  netman's name (10), and ioptrap's 3 the one hook used (2). Nothing changes on the wire.
  Against it: each joining is glue that nothing here can run without an adapter, and
  separate pieces are proven one at a time.
- **UDP in place of TCP, in that one module:** about 40 KB. Nothing is held for a stream
  (8), a message is one frame so the most it carries is 1.4 KB where it was 4 (8), TCP's
  code goes (4), one thread does it all (5 to 8), and fewer frames are kept (3). Against
  it: the wire protocol and the host change, with a second way to carry the protocol to
  keep; the host sends again what's unanswered and the console must know a repeat and not
  do it twice; what a game prints may be lost; and one host at a time needs another way
  to be said.

## What's left

The four pieces of work this page began with are done: something of ps2mcp's on the EE
that outlasts the game's programs and loads the modules again (the part that stays); the
EE's side of the protocol without the loader (memory, the debugger, a crash's report, the
reboot); less of the IOP's memory (a network piece of ps2mcp's own, and a smaller
ps2mcp.irx); and a game that wants the adapter itself (given ps2mcp's driver for the bay,
and its Ethernet driver refused).

| | What | Where it stands |
|---|---|---|
| 1 | **More discs on more consoles** | One demo disc on an SCPH-70011. A game that starts its own program, and one with its own driver for the bay, are from the emulator alone. The SCPH-30001 hasn't started a game, nor started 1.3.1 |
| 1a | **Pings as a game starts** | Half of such starts failed on the SCPH-70011, ten of twelve came up with the network piece quiet at its start, and why isn't known. The emulator doesn't show it |
| 2 | **The picture and a sequence beside a game** | Not begun: `screenshot`, `display`, `measure` and `transfer` are the loader's |
| 3 | **A game's own network kept beside ps2mcp's** | An avenue kept, above: one Ethernet driver for both stacks |
| 4 | **A game that uses the hard disk** | Not tried: it should find ps2mcp's driver for the bay as good as its own |
| 5 | **A crash before a game's first hold**, in a game that asks for the exceptions itself | Goes to the game's own screen. Asking again from the handler isn't tried |
| 6 | **Under Project Tabula's kernel** | Not begun here: this is all under Sony's |
| 7 | **2,048 bytes of the IOP's memory** ps2mcp.irx takes beyond its size and stacks | Not placed |
| 8 | **The watch's seconds on an SCPH-70011** | Read in sixteens, the register not keeping its low four bits there. Moving them would change a word that cards' older builds read |
