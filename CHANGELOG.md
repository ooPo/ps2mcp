# Changelog

## Not released yet

- **A program starts from the same state whatever ran before.** VIF0's rows and columns,
  the counts of the DMA channels nothing uses, and the FPU's flags were left as the
  program before had them, and as noise on a console just switched on; the loader now
  clears them before a program's first instruction. [docs/contract.md](docs/contract.md)
  says what a program is handed and what isn't promised, and `scripts/console-test` shows
  it with two test programs, `state_test.elf` and the new `dirt_test.elf`. Shown in an
  emulator and on an SCPH-70011.
- **A program that takes the kernel's exception handlers can be stopped.** One that asked
  the kernel to send it the exceptions (`SetVCommonHandler`, `SetVTLBRefillHandler`) and
  was then stopped left the console answering nothing, and `reset` couldn't get it back:
  the button was needed. Seen on an SCPH-70011 with a probe of the exceptions. The loader
  now takes the handlers back before it starts again; `scripts/console-test`'s new case
  `handlers` shows it.
- **What a program prints on the IOP is no longer lost without a word.** ps2mcp's module
  holds 4 KB of what's printed until it's sent, and a module that printed more than that
  from its own start lost the rest: a probe's last line, in the case that found it. A
  thread that prints now waits, up to a second, for room. Where nothing can wait (an
  interrupt, interrupts off, beside a game) what's lost is counted, and the host gets a
  line saying how much. `scripts/console-test`'s case `flood` shows both.
- **Shown on an SCPH-70011 (2026-12-26):** some 270 probe suites of the EE's side run
  through this build gave the records an SCPH-30001 gave under ps2link, and the eight
  items of [docs/testing.md](docs/testing.md)'s list for a console passed.
- **The loader's self-test build is gone:** nothing ran it.
- **`scripts/console-test`**, one runner for the console's side: twelve cases, at a console's
  address or each in an emulator of its own (`--emulator`). [docs/testing.md](docs/testing.md)
  has the three layers of tests and what's run on a console before a release.
- **A `RUN` sent to ps2mcp beside a game is refused** as unsupported. It was taken and
  never answered, by a slip in how the game's build left `RUN` out; the host's own side
  never sent one there.
- **For those who read the code:** the loader and the module are each cut into pieces of
  one job, the link between the EE and the IOP is defined in one header, and what the
  module does differently beside a game is asked in C, from one place.
- **A console's EE watches its IOP, when a host asks it to.** Each link says
  which it wants as it begins: the MCP server asks for it, a script that only runs
  programs says not to, and its console has nothing moving by itself. Asked, ps2mcp's module gives a sign once a second; twenty
  seconds without one and the EE starts the loader and the IOP afresh by itself, and `last`
  says so. That brings back a console whose program started the IOP again without ps2mcp,
  which needed the button. `QUIET`, a new request, and `run`'s `quiet` say how long a
  silence that's expected is to be let be, or turn the watching off. The IOP isn't asked
  to start again, which one kept from running never gets to: the EE writes a jump to the
  ROM over its exception vector. An IOP with interrupts off isn't reached.
  Tried in an emulator and on an SCPH-70011.
- **A `reset` the EE can't take** no longer answers as if it had been. ps2mcp's module asks
  the EE first; if nothing answers (a program took the kernel's exception vectors) it
  writes a jump to the ROM over them with the SIF's DMA and starts the IOP again once the
  EE has reached it, and `reset` says the console was started from its ROM. If the EE
  never reaches it (interrupts off, or a small loop) `reset` and `reboot` say the console
  needs its button, and the module goes on answering. Tried in an emulator and on an
  SCPH-70011.
- **`last` in the identity, and in `status`:** what started the console again, in words,
  from a word the loader leaves before a `reboot` and the one started next takes. The
  first piece of [docs/supervision.md](docs/supervision.md), a design for a console that
  gets itself back; nothing restarts by itself yet.
- **`run` takes `quiet`**, the seconds a program is expected to leave the target not
  answering: a request with no reply inside them says "quiet, as agreed", and `status`
  gives what's left.
- **`docs/failures.md`**, a proposal and nothing built: the ways a console has stopped
  answering, sorted by what was gone, and what ps2mcp should promise about them. With it
  two test pieces, `vector_test.elf` and `restart_iop.irx`: a program that takes the
  kernel's exception vectors, which ps2mcp doesn't survive, and a module that restarts the
  console from the IOP alone by writing over them. Shown in an emulator; not for a console
  yet, where the first leaves it needing its button.
- **`scripts/watchdog-test`**, for those who change ps2mcp: asks a console for its disc's
  game with a watchdog, stays away, and says whether the console came back by itself.
  Nothing is sent while it waits: the test this was made from pinged the console, which
  on an SCPH-70011 was itself what stopped ps2mcp from coming up beside the game.
- **A watchdog's restart says what it was restarting from.** The part beside a game leaves
  one word when its watch runs out: its state, the module it was loading, and whether
  ps2mcp's module was there to shut the bay down. The loader started next gives it once as
  `watch` in the identity `status` shows. Nothing of the EE's memory outlasts a start
  through the ROM; on an SCPH-70011 the DMA controller's stall address register does, and
  that's where the word goes.

## 1.3.1

The console is got back from a game, and from a game ps2mcp couldn't stay beside, with
nobody at its button: tried on an SCPH-70011 that starts ps2mcp from its memory card, where
1.3.0's `reboot` needed the reset button after. And a guide to working with a game. The
console's side must be this version for the restarts; the protocol is still version 1.0.

- **`guide`**, a new tool: how a piece of work is done from start to end, as the tools'
  own descriptions can't say. The first is `game`: starting a game, looking, holding it, a
  crash, and getting the console back. The same text is an MCP prompt, and a file anyone
  can read, `src/ps2mcp/guides/game.md`.
- **A watchdog for a game ps2mcp can't stay beside.** `start_game` now tells the console
  how long a host has to say hello from beside the game: the time it waits itself, 180
  seconds unless told otherwise. If none has, the part that stays starts the console again
  from its ROM, and a console that starts ps2mcp by itself is back with nobody at its
  button: `start_game` returns "restarted without the game". The first hello ends the
  watch for good, so a game being looked at or played is never started over. `watchdog`
  false turns it off. Seen both ways in an emulator and on an SCPH-70011, with a host
  that left and one that came ([docs/games.md](docs/games.md)). It needs this version on
  the console: an older one starts the game as before, with no watch, and `start_game`
  says so.
- **A network module that won't load says why.** When ps2mcp starts and shows "A module
  didn't load", two more rows now say how the expansion bay was found, how long its driver
  took, what the adapter says after, and which module failed with what it returned. The
  same is printed on every start. [docs/games.md](docs/games.md) has how to read them.
- **An adapter left not answering by a restart is powered on afresh.** A slim started
  again through its ROM can come back with the bay saying it's on and the adapter reading
  as all ones. The loader now has the driver shut such a bay down and starts over once.
  `status` says how the bay was found, as `bay` in the identity, with `again` at its end
  when that happened. A restart could also stop inside the driver's load, at "Starting"; for
  that the loader shuts a bay it finds on down before the driver loads, and the driver
  powers it on. With both, four watchdog restarts of four came back on an SCPH-70011.
- **The bay is shut down before a game is started**, so the driver loaded beside the game
  powers the adapter on itself, as the loader's own now does. Not shown to change anything
  a user would see.
- **`reboot` shuts the network adapter down first.** A restart through the ROM leaves the
  adapter running, and on an SCPH-70011 the ps2mcp started next then failed to load its
  network drivers, three times of three, needing the reset button. With the adapter shut
  down by its driver's own call first, the card's ps2mcp answered again 13 s after a
  `reboot`. It wasn't the whole cure: a restart nothing had shut the adapter down for failed
  as before, which the entry above is for, and which needs this build to be the one the
  console starts by itself.
- **The mock can be beside a game.** `start_game` works against `--target mock`: the mock
  goes, and what comes back says `mode=game` and does what a console does there, down to
  the addresses it will touch and four kilobytes a request. Its game can be halted,
  stepped, stopped at a breakpoint or a watch, and made to crash and be held. So starting a
  game, the debugger beside one, `status` saying why a game is held, and the reboot back
  are all tested now without a console or an emulator.
- `start_game` with a path the target can't find says so in words about a game's path, not
  about the host's files.
- **`scripts/check`**, for those who change ps2mcp: one command runs ruff over the Python,
  clang-format over the C, the tests, the network piece's test and the console's build, and
  says which failed. The Python and the C were put through both formatters first, with
  every program for the console the same bytes after as before.
- **`card_copy.elf`**, a test program: lists a memory card's folders and copies a file to
  it, read back and compared. It put 1.3.0 on the card an SCPH-70011 starts ps2mcp from,
  over the link, with the file that was there copied beside it first.
- **Beside a game the network keeps quiet for its first three seconds.** On an SCPH-70011,
  something pinging the console as a game started left ps2mcp not there beside the game
  about half the time, and the watchdog brought the console back. With the quiet start,
  ten of twelve such starts came up. Why an early answer does it isn't known. A network
  nothing else is asking the console on never showed it.
- `card_copy.elf`, the test program, removes a file from a memory card when given the sum
  of its bytes with its name. The ROM's file module leaves an empty folder of the file's
  name behind a remove, which it takes away, and the folder's own list is what it goes by
  for the file being gone. Three files were removed with it from the card of an SCPH-70011.

## 1.3.0

A game, with ps2mcp beside it. Tried in Project Emotion's emulator with ten games under
two BIOSes, and on one console with one disc: an SCPH-70011 with a demo disc
([docs/games.md](docs/games.md)). The protocol is still version 1.0.

- **`start_game`**, a new tool: starts the disc's game with ps2mcp beside it. The loader
  loads the game's program itself, leaves a small part under where programs load, and
  goes. Once the game has restarted the IOP and settled, that part has the game's IOP load
  the adapter's drivers, a network piece of ps2mcp's own in ps2ip's place (33 KB for 154)
  and a ps2mcp.irx built for a game (49 KB for 113), and the host connects again to the
  same address. Beside a game there's the IOP's memory, the EE's memory and registers at the
  addresses known to be there, the controller, the debugger and `reboot`.
  [docs/games.md](docs/games.md) has which games it holds in and how.
- **A game that starts a program of its own** (a launcher, a second program after its
  logos) is followed: the kernel's ExecPS2 and LoadExecPS2 are given the part's own as a
  game is started, and at no other time. In the emulator only, where nine of the ten
  games answer with it; the tenth, Gran Turismo 4, needed its own driver dealt with, below.
- **The debugger beside a game**: `halt`, `registers` in every group, `set_register`,
  `step`, `breakpoint`, `watchpoint` and `resume`. The game is held where the vertical blank
  found it, by the processor's breakpoint. An exception the game would have died of holds
  it too, and the host is told where and why. On the console all of it but a crash was
  tried, and worked.
- **`reboot` beside a game** is the way back from a game without the console's button.
  On the console it came back to the ps2mcp its memory card starts, in 31 seconds.
- **A refused connection is tried again**, three times in six seconds: a console beside
  a game refused one made straight after the last was closed.
- **A game with its own driver for the expansion bay** (Gran Turismo 4) is given ps2mcp's
  in its place, and its Ethernet driver isn't loaded: ps2mcp answers beside it, and the
  game has no network of its own meanwhile. In the emulator only.
- **The protocol**: RUN's flag bit 1 asks for it, a capability, GAME, says a target can,
  and `mode=game` in HELLO's identity says a target is beside one. Still version 1.0.
- **On a console** `start_game` was tried twice: an SCPH-70011 with one demo disc, and it
  answered from beside the game both times. A game that starts a program of its own, and
  one with its own driver for the expansion bay, are from an emulator alone.

## 1.2.2

- **`reboot`**, a new tool: starts the console again from its ROM, as its reset button
  nearly does, with nobody at the console. ps2mcp ends with it, and comes back only where
  the console starts ps2mcp by itself; `wait` says how long to keep trying. The loader's
  resident asks the IOP to start again and goes to the processor's reset vector. The same
  tool brought an SCPH-30001 back in 21 seconds, to a ps2mcp its memory card's launcher
  started, and in 23 from under another kernel that took the request itself.
- **The protocol**: RESET's mode 1 asks for it, and a capability, REBOOT, says a target
  can. A third bit of SMFLG, 0x800, carries it to the EE, where a kernel that watches the
  flags for ps2mcp can take it when no resident is left. Still version 1.0.

## 1.2.1

From ps2mcp in use under another kernel, where three things cost tries at the console. The
protocol is still version 1.0, and either side works with a 1.2.0 of the other.

- **`reset` is taken however the loader was started.** A loader that starts and finds
  RESET's bit of SMFLG still set starts as it did the first time. A kernel that starts the
  loader again itself, for a program that left no resident, can then answer `reset` as well
  as `stop`.
- **A new session knows a program is running.** The target's HELLO says so, in a line of
  its identity, `program=running`, and `status` and `run` go by it. Before, a session
  that had just begun took the console for idle.
- **A second connection is refused, and told why.** A console serves one host at a time;
  another that connected got no answer and looked like a console that had stopped. It's
  now sent a HELLO as an event, with BUSY, and the link is closed.

## 1.2.0

- **`hand_over`**, a new tool: gives the console to another program for good and ends ps2mcp
  on it. It's the way back to ps2link with nobody at the console, and the way to start what
  can't live under ps2mcp. The program is on the host or on the console's own devices, and is
  loaded wherever it goes in memory, ps2mcp's own included. A file that isn't a program brings
  ps2mcp back. On the SCPH-30001 it went to ps2link on the memory card and, with
  `scripts/start-from-ps2link`, back again, and to ps2mcp itself from the host and from the card.
- **The protocol** has a flag in RUN for it, and a capability, HAND_OVER, that says a target
  can. Nothing else of the protocol has changed: it's still version 1.0.
- **Why LoadExecPS2 hangs a console under ps2mcp** is in the README: the BIOS's own loader
  resets the IOP first, and on an early BIOS can't read a memory card after.

## 1.1.0

From the first reports of ps2mcp in use. The wire protocol is as in 1.0.0, and either side
works with a 1.0.0 of the other.

- **`run` and `measure` take a `count`**, to repeat a program or a sequence and return every
  answer, with whether they agreed. Where timing comes into it a console doesn't always
  answer the same way twice.
- **`transfer`**, a new tool: a list of packets sent by DMA to VIF0, VIF1 or the GIF, each
  with memory filled before and read back after, and a packet that's never finished reported
  with what was there all the same. It's made of `measure`'s steps, so it needs nothing new
  of a target. 350 packets take six seconds on a console.
- **`run` takes a `folder`** under the server's root, where the program and its `host:` files
  are looked for, so one program's files are kept apart from another's.
- **What a program printed is kept in the journal**, with the `run` or `output` it came from.
- **The SPU2's registers can be reached.** The module on the IOP sets the bus up for them when
  it starts, as a sound library does first. Before, an access to 0x1f900000 was a bus error,
  and a module that made one took the console with it.
- **`run` takes a path on the target's own devices**, such as `mc0:`, and the loader loads
  the memory card's modules for one. A path that isn't there is refused; no program has been
  run from a card yet.
- **`state_test.elf`**, a test program that prints the GIF's, VIFs' and DMA controller's
  registers as a program finds them.
- **Said plainly**: a program left running needs `stop` before the next `run`; what `reset`
  does and doesn't reset; that the server's root is best a folder a project doesn't track.

## 1.0.0

The first release: a PlayStation 2 that an AI agent can develop on and find things out from.
Everything here has run on a SCPH-30001 with a network adapter.

- **The MCP server** (`ps2mcp`), with a mock target for trying it with no console, and a
  journal of every request to the hardware and its answer.
- **The console's side**: `ps2mcp.elf`, started from a memory card with an `IPCONFIG.DAT`
  beside it, or over the network from ps2link. It shows what console it is and what it's
  doing on the television, and `scripts/update-console` puts a new build on it over the link.
- **Programs**: `run` an ELF on the EE or a module on the IOP from the host, with its `host:`
  files and what it prints, and how it ended: its exit code, or the exception and registers
  it died with. `stop` and `reset` take the console back.
- **Memory and measurement**: `read_memory`, `write_memory` and `dump_memory` in the EE's
  address space and the IOP's, hardware registers included, while a program runs or none
  does; `measure` for sequences of accesses timed on the console.
- **The picture**: `screenshot` of what's shown or of any of the GS's memory, and `display`
  for the GS's display registers as a program wrote them.
- **A debugger for the EE**: `breakpoint`, `halt`, `step`, `resume`, a `watchpoint` on an
  address or a value, a crash held where it happened, and `registers` and `set_register` for
  the general registers, the FPU's, COP0's and VU0's.
- **The controller**: `controller` puts a DualShock 2 in a port and presses its buttons.
- **The wire protocol**, version 1.0, in `docs/protocol.md`: what a console, an emulator or
  anything else answers to be a target.

Known limits are in the README, under "What it can't do".
