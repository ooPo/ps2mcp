# Staying through a game

**State, 2026-12-15:** a goal and what's known toward it. Nothing built.

ps2mcp today serves programs it starts itself. The goal is for it to go on answering while
a game runs, for probing and debugging, under Sony's BIOS and under
[Project Tabula](https://github.com/ooPo/project-tabula)'s kernel alike. This is
ps2mcp's own work: a kernel can make it easier, and none can do it for it.

## What a game does that ps2mcp doesn't survive

1. **It restarts the IOP with its own image of modules.** Every module there goes, ps2mcp's
   six with the rest. All ten games looked at do it once, early; one does it twice, and
   one again at each program it starts.
2. **It starts another program on the EE.** What ps2mcp leaves on the EE beside a program
   is lost then under Sony's kernel.

## What's known

Watched in Project Emotion's emulator under Sony's BIOS, with ten games; the tables and
the scripts that made them are in Project Tabula, `docs/game-iop.md`.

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

## The work it means here

| | What | Open |
|---|---|---|
| 1 | **Something of ps2mcp's on the EE that outlasts the game's own programs**, sees the IOP restarted and loads the six again | Where it lives. Under Sony's kernel it means code in memory the kernel doesn't clear and changes to the running kernel; under Tabula's the kernel can keep it. Its own design, and Naomi's say before anything of Sony's kernel is changed on a console |
| 2 | **The EE's side of the protocol without the loader**, which isn't there under a game | How much of the protocol a game's session needs: memory, the console's lines, a stop, a crash's report |
| 3 | **Less of the IOP's memory.** | What the six take on a console with the adapter in use (not measured). Whether a smaller stack than all of ps2ip will do for a game, and ps2mcp's own module's 113 KB |
| 4 | **A game that wants the adapter itself** | Go without, or another way to the host |

Until then, the size as it is fits most games seen, so 1 and 2 can be tried before 3.
