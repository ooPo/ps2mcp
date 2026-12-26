# Beside a game: how it works now

A short account of `start_game` as it stands. How it came to be so, game by game and
measurement by measurement, is [games.md](games.md), which is a dated record; what each of
ten games leaves free on the IOP is [game-iop.md](game-iop.md); and how to use it is the
`guide` tool's page, [a game](../src/ps2mcp/guides/game.md).

## Why it's a different thing

ps2mcp as it ordinarily is serves programs it starts itself: a loader on the EE, six
modules on the IOP. A game undoes both. It restarts the IOP with its own modules, which
takes ps2mcp's with the rest, and it may start another program, which takes what the
loader left on the EE. So beside a game ps2mcp is three other pieces, all smaller:

| Piece | Where | What it does |
|---|---|---|
| The part that stays (`console/game/stay.c`, 36 KB) | The EE, at 0x000D0000, under where programs load | Called at every vertical blank. Sees the game's IOP come up, has it load ps2mcp's modules from the EE's memory, and answers for the EE's side: memory, the debugger, a crash, `reboot` |
| `ps2mcp-game.irx` (16 KB) | The game's IOP | The same module, built smaller: a 4 KB payload, no `run`, no `host:` files, no sequences |
| `mcpnet.irx` (14 KB) | The game's IOP | The network, in the place of PS2SDK's stack: one TCP connection listened for, and no more |

With PS2SDK's drivers for the bay and the adapter that's about 117 KB of the IOP's memory,
where ps2mcp ordinarily takes about 300.

## What happens

1. A host asks for the game (`start_game`, RUN's flag 2 on the wire). The loader loads the
   disc's program, puts the part and the modules' bytes in the EE's memory, shuts the
   expansion bay down, and goes. This is `console/game/start.c`, the one piece of a game's
   that the loader includes.
2. The game starts, and restarts the IOP. The part waits for it to settle and loads the
   modules. The host, which has been trying the same address, finds a target whose HELLO
   says `mode=game` and that it can do less.
3. From there: the IOP's memory and the EE's, the controller, and the debugger (a halt, a
   breakpoint, a watch, steps, the registers, a crash held to look at).
4. `reboot` is the way back: the console starts again from its ROM. One that starts ps2mcp
   by itself comes back to it.

## What it's given, and what it isn't

- **A watchdog,** if asked for: the seconds a host has to say hello beside the game. None
  comes, and the part starts the console again by itself, leaving one word to say what it
  was doing, which `status` gives as `watch` afterwards.
- **A game that starts a program of its own** is followed: the part takes the kernel's
  ExecPS2 and LoadExecPS2 for as long as the game runs. Shown in an emulator.
- **A game with its own driver for the bay** is given ps2mcp's in its place, and its
  Ethernet driver is refused: it has no network of its own meanwhile.
- **No `run`, `measure`, `transfer`, `screenshot` or `display`,** and no `reset`: there's
  no loader to go back to.
- **Nothing watches the IOP** beside a game ([supervision.md](supervision.md) is for the
  loader). The watchdog is for a host that never comes, and that's all.

## Where it stands

All ten games looked at answer in [Project Emotion](https://github.com/ooPo/project-emotion)'s
emulator. On a console it has been tried with one disc on an SCPH-70011, where it works.
One thing is open there: something asking for the console's address as the game starts
has left ps2mcp not there beside it, some days half the time and some not at all, and why
isn't known. [status.md](status.md) has the limits in full, and [games.md](games.md)'s
last table what's left.

## Trying it

`scripts/game-net <game> --launch` is the whole of it in an emulator, from the asking to
the debugger, with the game's disc image. On a console: `start_game` with a watchdog, a
hello beside the game, `reboot`; and `scripts/watchdog-test` for the host that never
comes ([testing.md](testing.md)).
