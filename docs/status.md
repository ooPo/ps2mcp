# What works, and what doesn't

This is version 2.0.0. Everything below but the last has run on a PlayStation 2, a
SCPH-30001 (BIOS 1.10), over its network adapter. A second console, an unmodified
SCPH-70011 (BIOS 2.00), has started ps2mcp from its memory card, taken a new build, run
a game with ps2mcp beside it, which is the last of these, and been started again from
there with nobody at its button. What's new in 2.0.0 has run on it alone, started from its
memory card as a release is ([testing.md](testing.md)'s list, 2026-12-26). Another model, or another BIOS, may yet have something to say.
[The wire protocol](protocol.md) is at version 1.0.

- **Programs.** An ELF for the EE or a module for the IOP is loaded from the host and started,
  a small one printing in a quarter of a second. Its `host:` files come from the host, and
  what it prints goes there, without what the console's own modules say of loading it.
- **How a program ended.** Its exit code, or the exception it died of with its registers. The
  console is ready for the next program 0.4 s after the last was asked for: 300 were run one
  after another.
- **Recovery.** `stop` takes the EE back from a program that's spinning or asleep in 0.1 s.
  `reset` starts the console's side afresh, IOP and all, in 6 s, wherever the loader is: a
  loader left waiting on the IOP between programs is brought back too.
- **Memory.** The EE's address space and the IOP's, the kernel's addresses and the hardware's
  registers included, in accesses of exactly the width asked for, while a program runs or
  none does. An access that faults is answered with FAULT.
- **Measuring.** `measure` runs a sequence of reads, writes, delays, waits and calls back to
  back on the EE, timed by its cycle counter at 61 cycles a step, or on the IOP, timed by its
  system clock. Interrupts are off if asked.
- **The picture.** `screenshot` reads back what's being shown, or any rectangle of the GS's
  memory, as it was at one moment: 640 by 448 in 2.4 s. `display` gives the GS's display
  registers, which can't be read from the GS: the loader follows each write to them.
- **Debugging.** A program is held at a `breakpoint`, at its first instruction, where it
  would have crashed, wherever it is when `halt` is called, or at the instruction about to
  touch an address a `watchpoint` is on, with everything of it kept: its `registers` read and changed, its
  memory too, `step` for an instruction at a time, `resume` to send it on.
- **The controller.** `controller` puts a DualShock 2 in a port and presses its buttons:
  a program reading it through the console's padman or PS2SDK's finds it there, sticks and
  pressures too, whatever is really plugged in.
- **Starting by itself.** From a memory card, with no ps2link and no host: `ps2mcp.elf` and
  an `IPCONFIG.DAT` beside it are all the console needs.
- **New builds.** `scripts/update-console` puts one on a running console over the link in
  about five seconds.
- **A game, with ps2mcp beside it.** `start_game` starts the disc's game and leaves a small
  part of ps2mcp under where programs load. Once the game has restarted the IOP and
  settled, that part has the game's own IOP load a smaller ps2mcp, and the host connects
  again at the same address, about half a minute after the asking. From there, while the
  game plays: the IOP's memory and the EE's, read and written; the controller; and the
  debugger, with the game held by `halt`, a `breakpoint`, a `watchpoint` or the exception
  it would have died of, its `registers` read and changed, stepped, and sent on. `reboot`
  starts the console again from there, with nobody at its button, and a watchdog does the
  same by itself when no host has come to a game in the time given. On the SCPH-70011 with
  one demo disc all of that worked, and in an emulator with ten games under both BIOSes
  ([docs/games.md](games.md) has each, and how it's done).

## What it can't do

- **A program that resets the IOP**, given to `run`, takes ps2mcp's module with it, as it
  takes ps2link. In 1.3.1 the console's reset button is needed after. Since 2.0.0,
  for a host that asks it to watch itself, which the MCP server does, the
  console notices within twenty seconds that its IOP gives no sign, starts
  the loader and the IOP afresh by itself, which ends the program, and says why in
  `status` afterwards; an IOP kept from running, or dead of an exception, is got back the
  same way ([supervision.md](supervision.md)). Games restart the IOP too, which is what
  `start_game` is for. The button is still needed after a program that keeps interrupts
  off and never ends.
- **A program that leaves nothing on the EE to ask** (it puts handlers of its own at the
  kernel's exception vectors, or writes over the loader at the top of memory, 0x01a00000
  and up) is got back from by `reset`, which then starts the console again from its ROM:
  ps2mcp's module on the IOP writes over the EE's vectors and restarts. That brings ps2mcp
  back only on a console that starts it by itself. It doesn't reach a program in a small
  loop that never leaves the EE's instruction cache, nor one with interrupts off: `reset`
  then says the console needs its button, within a few seconds, and the module goes on
  answering. Tried on an SCPH-70011, a program that took the vectors and one with
  interrupts off; writing over the loader isn't tried.
- **Beside a game there's less.** No `run`, `measure`, `transfer`, `screenshot` or
  `display`, and `reset` isn't taken: `reboot` is the way back, to whatever the console
  starts by itself. The EE's memory is reached at the addresses known to be there (main
  memory, the scratchpad, the hardware's registers, the ROM to read), 4 KB a request, each
  at a vertical blank: nothing there catches a fault, so anything else is refused. It takes
  the kernel's ExecPS2 and LoadExecPS2 and its breakpoint vector for as long as the game
  runs, which ps2mcp otherwise leaves alone.
- **Not every game will have it.** ps2mcp needs room in the game's IOP memory for six modules of its own, which each of the ten games tried had, and
  the expansion bay for its own driver. A game with its own driver for the bay is given
  ps2mcp's in its place and has no network of its own meanwhile; one that uses the hard
  disk hasn't been tried. A game that starts a program of its own is followed, in an
  emulator; no console has been asked to. If ps2mcp can't stay beside a game nothing is
  heard from it: the watchdog then starts the console again, which brings ps2mcp back only
  on a console that starts it by itself. On the SCPH-70011, something pinging the console
  as a game started left ps2mcp not there beside it about half the time; 1.3.1 does better
  and isn't shown to have cured it, and why isn't known. A game that asks the kernel for the
  exceptions itself keeps them until it's first held, and a crash before that goes to its
  own screen. One disc has been tried on one console.
- **A reset isn't the console switched on.** `reset` starts the loader afresh and resets the
  IOP. The EE's COP0 isn't reset, so Cause keeps bits from earlier exceptions. What a program
  finds when it starts is the same each time for the GIF, both VIFs, the DMA controller and
  the FPU's flags, and the GS is as the loader's screen left it:
  [contract.md](contract.md) says what's promised and what isn't, and
  `scripts/console-test` shows it.
- **A program that calls the kernel's LoadExecPS2 hangs the console.** On the SCPH-30001's
  BIOS, 1.10, the kernel's own loader resets the IOP before it loads anything, with a list of
  modules that has none for memory cards: ps2mcp's module and `host:` go with the reset, a file
  on `mc0:` can't be read after it, and the console falls back to its browser's start and
  doesn't get there. Only `rom0:` and a disc are left to that call. `hand_over` is the way to
  start another program in ps2mcp's place.
- **The IOP has no sound module loaded.** Its SPU2 registers can be reached, the bus being set
  up for them as a sound library would, but nothing has started the SPU2.
- **The debugger is the EE's.** There's none for the IOP, and VU1's registers aren't given. A
  breakpoint or a crash inside a program's own interrupt handler can't be held, and hangs
  the console. `halt` holds code below 16 MiB, when one of the program's threads next runs.
- **The controller** is found by a program that reads it through the IOP's sio2man, as the
  console's padman and PS2SDK's do. There's no multitap, and the later XSIO2MAN and XPADMAN
  haven't been tried.
- **Speed.** Memory, sequences and pictures on the EE are answered at a vertical blank: 17 ms
  a request, half a megabyte a second for a block.
- **Starting from a USB drive hasn't been tried.** From a memory card it works, the address
  read from the `IPCONFIG.DAT` beside the program.
- **Memory cards and discs aren't reached** by the tools: see [the plan](plan.md). `run` does take a path
  on the console's own devices, such as `mc0:`, but no program has been run from one yet.
