# Debugging a game with ps2mcp

How to start a disc's game on a console with ps2mcp beside it, look at it while it plays,
hold it, and get the console back. It's for a target whose capabilities, in `status`,
include `game`. An emulator target has its own means and doesn't need any of this.

## Before starting

1. Call `status`. The program's state must be idle (`stop` a program first), and the
   capabilities must include `game`.
2. The game's disc is in the drive. Nothing else is needed.
3. Know what you're giving up for the session: beside a game there's no `run`, `measure`,
   `transfer`, `screenshot`, `display` or `reset`. If you need a picture or a timing, get
   it before, or from an emulator.

## Starting

Call `start_game`, with no path for the program the disc itself names.

- ps2mcp as it was goes quiet a few seconds later. That's the game restarting the IOP, and
  it's expected.
- A smaller ps2mcp answers at the same address once the game has settled: about half a
  minute, more for a game that starts a second program after its logos. `start_game`
  waits for it, 180 seconds unless told otherwise.
- "beside the game": go on. Call `status`: its identity says `mode` is `game`, and its
  capabilities are the ones that are left.
- "restarted without the game": ps2mcp couldn't stay beside this game, nothing said hello
  to it in the time `start_game` waits, and the console started itself again. It answers
  as it ordinarily is. This is the watchdog, on unless `start_game` is told otherwise, and
  only a target that lists `watchdog` among its capabilities has it. If something else on
  the network was pinging the console while the game started, try once more without it:
  that alone has stopped ps2mcp from coming up beside a game. Otherwise this game isn't
  one to try again as it is.
- "started, not answering": nothing more can be learned from here. With the watchdog, the
  console started again and doesn't start ps2mcp by itself, or never started again; without
  it, the game may be playing with no ps2mcp beside it. Either way it needs someone at the
  console. Say so; don't keep trying.

The watchdog is over at the first hello from beside the game, which `start_game` itself
says, and never comes back: nothing starts the console again under a game that's being
looked at or played. Where it does act it ends the game as `reboot` does, without asking
the game anything, so a game that writes to a memory card in its first minutes could be
caught at it. Turn it off (`watchdog` false) for a game known to do that.

## Looking, while the game plays

- `read_memory`, `write_memory` and `dump_memory` work on the IOP's memory, and on the
  EE's at the addresses known to be there: main memory by any of its names, the
  scratchpad (0x70000000), the hardware's registers (0x10000000 and 0x12000000), and the
  ROM to read. Anything else is refused: nothing beside a game catches a fault.
- A request is answered at a vertical blank, 4 KB at most, so a large block takes a
  moment: about 60 requests a second.
- What's read while the game runs is a moment of it, and two reads are two moments. To
  read several things that belong together, hold the game first.
- `controller` presses buttons the game sees, whatever is plugged in.
- `output` is what's printed on the IOP's console. Most games print nothing there.

## Holding the game

`halt` holds it. Every thread of the game stops; its interrupt handlers go on, so the
picture freezes and sound may loop.

- **Where it lands isn't where the interesting thing is.** The game is held at the first
  instruction a thread does after the next vertical blank, and for most games that's the
  loop where the main thread waits for the frame. Expect the same `pc` every time.
- So use `halt` to get a foothold, then get to the place you care about with a
  `breakpoint` at an address, or a `watchpoint` on the memory you care about, and
  `resume`. `resume` returns when the game is held again, or after its timeout with the
  game still running.
- `registers` gives the held thread's: `general` by default, and `fpu`, `cop0`, `other`
  and `vu0`. `set_register` changes one.
- `step` does one instruction, a branch and its delay slot together. A call is stepped
  into and a syscall over.
- One watchpoint at a time. It catches the game's threads, not what its interrupt
  handlers or the kernel do.
- A breakpoint is a break instruction written over the game's code and put back while
  the game is held, so memory reads as the game's own. It lasts until removed: remove
  what you set.

Send the game on with `resume` when you've finished looking. A game left held looks hung
to anyone at the television.

## A crash

An exception the game would have died of holds it instead, where it happened. `status`
then says the game is held, and why: the exception and the address. Its registers and
memory are all there to read. Sending it on runs the same instruction again, which fails
again, unless you've changed a register or memory to make it pass.

Two cases it can't hold, where the console needs its button: an exception inside one of
the game's interrupt handlers, and, in a game that asks the kernel for the exceptions
itself, a crash that comes before the first time you held it. If a game's crash is what
you're after, `halt` and `resume` once early on.

## Getting the console back

`reboot` starts the console again from its ROM. Give it a `wait` of 90 seconds. On a
console set up to start ps2mcp by itself, ps2mcp answers again in about half a minute, as
it ordinarily is, and `start_game` can be asked again. On any other console the game is
gone and so is ps2mcp, until a person starts it.

There's no way from beside a game back to ps2mcp's loader but this.

## What will go wrong, and what it means

| What you see | What it is |
|---|---|
| `start_game` returns "restarted without the game" | ps2mcp couldn't stay beside this game, and the watchdog brought the console back. Once more with nothing else pinging the console, if something was; otherwise this game isn't one to try again as it is |
| `start_game` returns "started, not answering" | ps2mcp couldn't stay beside this game, and nothing brought the console back. The reset button |
| A connection is refused straight after another closed | A console beside a game takes a few seconds. It's tried again for you; if it still fails, wait and call `status` |
| `halt` returns "running" | No thread of the game ran in three seconds: they're all waiting. It's held when one runs; `status` will say |
| A request times out while the game is held | Shouldn't happen: the part that answers runs in the game's interrupts. If the game has interrupts off for good, nothing can be asked until `reboot`, and that may not get through either |
| The game's own network doesn't work | A game with its own driver for the network adapter is given ps2mcp's, and has none of its own while ps2mcp is there |
| BAD_ADDRESS for an address you know is real | It isn't one of the ranges above. Beside a game those are all there is |

## What's been tried

Ten games in an emulator, and one disc on one console. A game that isn't one of those
may be the first of its kind: say what you find, and don't take a failure as your own
mistake before reading [the account of each](https://github.com/ooPo/ps2mcp/blob/main/docs/games.md).
