# What a game does to the IOP, and whether ps2mcp's modules can follow it

**State, 2026-12-15:** watched in the emulator under Sony's BIOS, for ten games; nothing
built from it yet, nothing on a console. It's the ground for [games.md](games.md):
ps2mcp staying through a game on a console, under Sony's BIOS and under Project Tabula's
kernel.

What ps2mcp doesn't survive today is the game's own restart of the IOP, which clears
every module there, the monitor's six with the rest. Whatever is to put them back lives on
the EE. Two things had to be known before designing that: whether a game's IOP has room
for them, and whether it takes them the way ps2mcp loads them, from the EE's memory.

## The restarts, and what's left free (`scripts/game-iop`)

Each game was run by its steps under BIOS 1.60 with the link's transfers logged. The BIOS
itself restarts the IOP three times before a disc's program runs; those are left out.

| Game | Its own restarts | The image | Modules at the end | At most free, of 2,048 KB | The adapter's or a disk's modules it loads |
|---|---|---|---|---|---|
| Final Fantasy X | 1 | IOPRP234 | 30, 1,701 KB | 347 KB | none |
| Gran Turismo 4 | 2 | IOPRP300 | 45, 922 KB | 1,126 KB | **its own DEV9 and network stack** |
| Okami | 1 | IOPRP300 | 33, 685 KB | 1,362 KB | none |
| Shadow of the Colossus | 1 | IOPRP300 | 32, 518 KB | 1,529 KB | USB |
| Jak: The Lost Frontier | 1 | IOPRP310 | 32, 739 KB | 1,309 KB | none |
| Tekken 5 (demo) | 1 | IOPRP300 | 31, 600 KB | 1,447 KB | none |
| Tekken Tag Tournament (demo) | 1 | IOPRP165 | 30, 1,621 KB | 427 KB | none |
| Katamari Damacy | 1 | IOPRP300 | 34, 647 KB | 1,401 KB | none |
| Disgaea | 1 | IOPRP270 | 30, 525 KB | 1,523 KB | none |
| Sega Genesis Collection | 1, and again at each program it starts | 0APRP310 | 31, 577 KB | 1,470 KB | none |

- **Every game restarts the IOP with an image from its disc, once, early,** before its own
  modules are loaded. One does it twice, and one does it again each time it starts another
  of its programs, after the restart that starting a program makes by itself.
- **"At most free" is memory outside the listed modules:** what a module asks for as it
  runs isn't in the list, so the true figure is lower. Two games' sound drivers take over
  1,100 KB each and leave under 430 KB.
- **ps2mcp's six modules take about 250 KB** of code, data and zeroed memory (ps2ip 149,
  ps2mcp's own 70, the rest 32), and more once started ("What the six take once started",
  below): 276 KB in the emulator with two of them not staying, so about 300 KB or more on
  a console. They fit beside eight of the ten with a great deal to spare. Beside the two
  with big sound drivers, 347 and 427 KB at most, it's too close to call from here.
- **One game of ten brings the adapter's driver and a network stack of its own.** There
  ps2mcp's and the game's can't both have the adapter.

## Does a game's IOP take a module from the EE's memory (`scripts/game-iop-load`)

A program restarts the IOP with the game's own image from the game's disc, and then loads a
small module and ps2mcp's six from its own memory, by the loading service's call 6, first
with nothing patched and then after PS2SDK's patch, which ps2mcp's loader makes. Under BIOS 1.10.

| The image | Unpatched | After the patch | ps2mcp's six |
|---|---|---|---|
| IOPRP165 (one game, the oldest) | refused | taken | loaded; ps2mcp says it listens |
| IOPRP234, 270, 300, 310 (nine games) | **taken** | taken | loaded |

`smap` returns −200 on all of them, as it does under the ROM's own modules: the emulator
has no adapter. Everything else loads and stays.

- **So the route ps2mcp already uses works on every game's IOP seen,** and on nine of ten
  needs no patch at all: the ROM's refusal of call 6 is the ROM's, and newer images don't
  share it.
- **The game's own modules weren't there in this test:** it shows the image's loader takes
  them, not that they fit beside a running game. That's the table above.
- **Found on the way:** after a game's image, PS2SDK's `printf` on the EE waited for ever,
  where after the ROM's own restart it prints. The test prints by the EE's own port.

## What the six take once started

*Watched, 2026-12-15, BIOS 1.10's own modules, `scripts/game-iop-load <game> ''`.* A small
module that asks SYSMEM how much is free was loaded before the six and after each, and
again some seconds later.

| | Free in all after it | Taken | Its code, data and zeroed memory | Beyond that |
|---|---|---|---|---|
| before any | 1,762,816 | | | |
| ps2dev9 | 1,762,816 | 0: it didn't stay | 8,389 | |
| netman | 1,751,040 | 11,776 | 10,058 | 1,718 |
| smap | 1,751,040 | 0: it didn't stay | 11,265 | |
| ps2ip | 1,596,928 | 154,112 | 152,501 | 1,611 |
| ioptrap | 1,593,600 | 3,328 | 3,207 | 121 |
| ps2mcp | 1,480,704 | 112,896 | 71,425 | 41,471 |
| some seconds later | 1,480,704 | 0 more | | |

- **282,112 bytes, 276 KB, for the four that stayed.** Only ps2mcp's own module asks for
  much beyond its size, 41 KB as it starts, and nothing more came in the seconds after.
- **The largest free piece fell by more, 318 KB:** what they ask for is spread about.
- **Not seen here, and only a console can say:** the emulator has no network adapter, so
  ps2dev9 and smap left again, about 20 KB of size between them, and nothing was asked for
  that an adapter in use or a connection asks for. On a console the six take at least
  about 296 KB.
- After a game's image the same module's lines never reached the emulator's console, so
  this is under the ROM's own modules only; the six are the same files either way.

## What it says for the design

1. A resident on the EE that sees the restart, waits for the new IOP and loads the six
   again has a route that works, on Sony's IOP and on every game's.
2. Room is the question for games with large sound drivers: the six want about 300 KB,
   and those two games leave 347 and 427 KB at most. Two numbers would settle it: what the
   six take on a console with the adapter in use, and what such a game truly leaves free
   as it runs. A smaller monitor for a game, without all of ps2ip, is the other way out.
3. A game with its own network stack needs something else, or goes without.
4. Under Tabula's kernel the resident's place on the EE is the kernel's to keep. Under
   Sony's kernel it's lost when a program starts another; how to keep it there is its own
   question, not looked at yet.
