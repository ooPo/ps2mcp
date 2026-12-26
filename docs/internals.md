# How ps2mcp is put together

## On the console

`ps2mcp.elf`, the loader, restarts the IOP, loads the network's modules and `ps2mcp.irx` from
inside itself, and then stays, high in memory, to load the programs it's given and to take the
EE back when one ends, crashes or is stopped. `ps2mcp.irx`, the module resident on the IOP,
answers the protocol over TCP and serves the IOP's side itself. The comments at the top of
`console/ee/loader.c` and `console/iop/ps2mcp.c` say how each part works.

The console's address is the loader's arguments, or `IPCONFIG.DAT`'s, looked for beside the
loader and then in `mc0:/SYS-CONF`, where ps2link keeps its own.

For a game the loader loads the game's program itself and goes, leaving the part that stays
(`console/game`) under where programs load, with ps2mcp's modules for the game's IOP. The
game is started through it: it's called at every vertical blank from then on, waits for the
game's IOP to settle, has it load the modules, and answers `ps2mcp.irx`'s requests for the
EE's side as the loader's resident does. On that IOP the network is a piece of ps2mcp's own
(`console/net`), a third the size of the stack it stands in for, and `ps2mcp.irx` is built
smaller. [docs/games.md](games.md) is the account of it, game by game.

The loader can be tried in an emulator before a console. One found a write through a null
pointer that a PS2 showed only as an exception on its screen. `build/console/tests/preview.elf`
is the loader's screen alone, for looking at in one.

## How it's put together

```
  MCP client  <--MCP, stdio-->  ps2mcp (Python, on the host)  <--the wire protocol, TCP-->  a target
  (an agent)                    tools, files, journal                                     console, emulator or mock
```

Anything that answers the wire protocol is a target, so the host has one way of talking to all
of them:

- **A console**, running the loader and the module in `console/`.
- **An emulator** with the protocol built in, saying in its greeting that it's one and what it
  can do. The first to have it isn't public yet.
- **The mock** (`src/ps2mcp/mock.py`), for building the host's side and trying clients.

The loader and the module are each built as one file: `loader.c` and `ps2mcp.c` include
their pieces in order, so a piece can use what stands before it and nothing is declared
twice. Each piece is one job and can be read alone; what they share (the state kept from
one start of the loader to the next, the buffers) is at the top of the file that includes
them.

| File | What it is |
|---|---|
| `src/ps2mcp/protocol.py` | The protocol's numbers and framing |
| `src/ps2mcp/session.py` | The host's end of a link: requests, events, the journal |
| `src/ps2mcp/hostfiles.py` | The target's `host:` files, kept inside one folder |
| `src/ps2mcp/sequence.py` | `measure`'s steps, to bytes and back |
| `src/ps2mcp/server.py` | The MCP server and its tools |
| `src/ps2mcp/mock.py` | The mock target |
| `console/protocol.h` | The protocol's numbers, for C |
| `console/eeiop.h` | What ps2mcp's side of the EE and its side of the IOP say to each other: the SIF's flag bits each way, what a request to the EE asks, the records the loader writes. The one place they're defined, for the loader, the module and the part beside a game |
| `console/iop/ps2mcp.c` | The module resident on the IOP: what its pieces share, and its start. Built twice, for the loader and smaller for a game's IOP: its top says which (`BESIDE_GAME`), and the pieces ask that in C where the two differ. The pieces are files it includes, each one job, built as part of it: |
| `console/iop/link.c` | The link to a host: frames sent and taken |
| `console/iop/memory.c` | The IOP's memory for a host, with faults caught |
| `console/iop/devices.c` | `tty`, `host:` and `ps2mcp:`, the three devices the module gives the IOP |
| `console/iop/run.c` | RUN: a program handed to the loader, or a module started |
| `console/iop/ee.c` | The EE asked through its resident: memory, a reset it can't take, a picture |
| `console/iop/sequence.c` | Sequences for the IOP |
| `console/iop/pad.c` | The controller put in a port |
| `console/iop/answer.c` | A host's request, answered |
| `console/iop/threads.c` | The listener that serves a host, the watcher of what the EE says, the beat |
| `console/ee/loader.c`, `entry.S` | The loader: what its pieces share, its first start and its `main`; and in `entry.S` the ways into it. The pieces are files `loader.c` includes, each one job, built as part of it: |
| `console/ee/start.c` | Starting the console's side: its addresses, the IOP afresh, ps2mcp's modules loaded |
| `console/ee/programs.c` | Starting a program: the same start for each, the resident put beside it, the EE handed over |
| `console/ee/resident.c` | What stays beside a program: the vertical blank's handler and the thread that ends the program |
| `console/ee/landing.c` | Where a program that ends lands |
| `console/ee/memory.c` | The EE's memory for a host |
| `console/ee/sequence.c` | Sequences on the EE |
| `console/ee/capture.c` | Pictures: the GS's memory read back |
| `console/ee/display.c` | The GS's display registers, watched as a program writes them |
| `console/ee/debug.c` | The debugger |
| `console/ee/screen.h`, `icon.h` | What the loader shows on the television |
| `console/ee/update.c` | Replaces a running ps2mcp with a new build |
| `console/ee/handover.c` | What the loader leaves the console to another program with, kept inside `ps2mcp.elf` |
| `console/game/` | What stays beside a game: the loader's start of one, which is the one piece of a game's the loader includes (`start.c`); the part on the EE, its way in and its hold (`stay.c`, `entry.S`), its own loading of a program the game starts (`load.c`), what the loader does to start a game (`start.h`), and the handler it puts on the IOP's loading service (`lmb.S`) |
| `console/iop/bay.c` | Four modules of a few instructions: two say how the expansion bay and its adapter are, for the loader to show and `status` to give, and two shut the bay down, before its driver loads and through it |
| `console/net/` | `mcpnet.irx`, the network for a game's IOP: one TCP connection listened for, and no more |
| `docs/games.md`, `docs/game-iop.md` | How a game is stayed beside, what was tried and what came of it; what ten games leave free on their IOP |
| `docs/failures.md`, `docs/supervision.md` | The ways a console has stopped answering, sorted by what was gone, and what ps2mcp promises about them; and how each processor watches and restarts the other: what's built of it, what was tried and taken out |
| `console/tests/card_copy.c` | Lists a memory card's folders, copies one file to it, read back and compared, and removes one given the sum of its bytes: how a new `ps2mcp.elf` is put on the card a console starts it from, over the link |
| `console/tests/` | Small programs that exit, crash, hang, read a file, write to the display, read the controller, use the FPU and VU0, touch hardware registers, print the registers a program starts with and wait to be debugged, to try the tools with |
| `scripts/build-console`, `scripts/ps2dev` | Build the console's side in the pinned toolchain image |
| `scripts/check` | Runs the checks a change should pass: lint, layout, versions that agree, the tests, the network piece and the console's build |
| `scripts/start-from-ps2link` | Starts ps2mcp on a console running ps2link |
| `scripts/update-console` | Puts a new build on a console already running ps2mcp |
| `scripts/beat-test` | Makes a console's IOP go silent four ways (a module that takes its time for a while or for good, the same with the silence agreed, an exception, a program that starts it again) and says what the console did about it |
| `scripts/repeat-test` | Reads the hardware's registers as a program finds them, four times: after a reset, after a program that leaves marks in them, after a reset again and after itself. They're to be the same ([contract.md](contract.md)) |
| `scripts/rescue-test` | Runs a program that takes the kernel's exception vectors, or one with interrupts off, and asks for a reset: the IOP is to restart the console in the first case and say it can't in the second. Leaves a console needing its button unless it starts ps2mcp by itself |
| `scripts/last-test` | Puts a word where a restart of ps2mcp's leaves one, resets, and checks what the identity gives as `last`. Writes one hardware register: for an emulator |
| `scripts/watchdog-test` | Asks a console for its disc's game with a watchdog, stays away with nothing sent, and says whether the console came back by itself |
| `scripts/game-net`, `scripts/game-stay` | Start games in an emulator with ps2mcp beside them and say what came of each, with a host asking over a network of their own or without one |
| `console/card/` | What the console's browser shows for ps2mcp's folder on a memory card |
| `scripts/make-icon` | Draws the icon, for this page, for the television and for a memory card |
| `scripts/make-release` | Gathers what a console needs into one archive |
