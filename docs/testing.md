# Testing

For those who change ps2mcp. There are three layers, and each catches what the one before
can't.

## On this computer: `scripts/check`

Lint and format, the versions agreeing, the host's side against the mock target
(`tests/`), the network piece for a game's IOP against Linux's TCP, and the console's side
built. No console and no emulator. It's what a change is held to before it's committed.

## In an emulator: `scripts/console-test --emulator`

The console's side itself, in [Project Emotion](https://github.com/ooPo/project-emotion)'s
emulator beside this repository, with its network adapter: each case in an emulator
started afresh, in a network of its own. Twelve cases, a few minutes in all:

| Case | What it shows |
|---|---|
| `repeat` | A program finds the same registers whatever ran before ([contract.md](contract.md)) |
| `still` | Asked for nothing, the target has nothing moving, and lets a silent IOP be |
| `starve`, `forever`, `die`, `iopreset` | Asked to watch itself, it gives its beat, and starts its IOP afresh when it goes silent four ways ([supervision.md](supervision.md)) |
| `quiet` | A silence that was agreed is let be |
| `handlers` | A program that has the kernel send it the exceptions is stopped, and another exits: the next program runs each time |
| `taken`, `refused` | A `reset` the EE can't take: made by the IOP, or refused in so many words |
| `flood` | A module that prints more than the target holds at once: all of it comes, or the host is told how much didn't |
| `last` | What the target last did by itself is said by the one started next |

A game with ps2mcp beside it is `scripts/game-net <game> --launch`, which wants the
game's disc image: the whole of `start_game` as a host uses it, then memory both ways,
the debugger and what's printed.

An emulator's clock isn't a console's, its seconds run quicker than the wall's when
little is happening, and it has no cache to leave stale. What passes here is ready to be
tried on a console, and not yet shown there.

## On a console, before a release

With `scripts/update-console <address>` the build goes into a console's memory in place
of the one running, and nothing on its memory card changes: a reset or the power brings
the card's own back. Then, at the console's address:

| | Run | It passes when | What it risks |
|---|---|---|---|
| 1 | `scripts/console-test <address> repeat` | The same each time | Nothing: two resets |
| 2 | `scripts/console-test <address> still` | The flags don't move; the same ps2mcp answers after 30 s | Nothing |
| 3 | `scripts/console-test <address> starve quiet` | Back in under a minute with `last` saying why; then left be | `starve` ends what the console was doing. If the restart fails, the button |
| 4 | `scripts/console-test <address> iopreset die forever` | As `starve` | The same |
| 5 | `scripts/console-test <address> taken` | `reset` says the console was started from its ROM | The console goes through its ROM: only one that starts ps2mcp by itself comes back, and with its card's build |
| 6 | An ordinary program: `hello_ee.elf` through `run`, a `screenshot`, a `measure` | Each answers | Nothing |
| 7 | A game: `start_game` with a watchdog, a hello beside it, `reboot` | It answers beside the game, and the console comes back | A game that ps2mcp doesn't come up beside is ended by the watchdog. Wants a disc, and a console that starts ps2mcp by itself |
| 8 | `scripts/watchdog-test <address>` | The console comes back by itself, and `watch` says what from | As 7 |

Not for a console with nobody at it: `refused`, which leaves it needing its button
whatever ps2mcp does, and `last`, which writes a hardware register to make its case.
After 5, 7 and 8 the console is running its card's build again, and `update-console` puts
the new one back.

**A probe of one's own, before a console:** run it in the emulator through ps2mcp, and
then run another program after it. That the probe prints its last line shows nothing of
what it left: one that took the kernel's handlers, and one that left an interrupt off,
both finished, and neither let the next program start
([contract.md](contract.md#what-is-beside-a-program)).

What was run on which console, and when, is in the changelog's entry for each thing and
in the dated pages ([supervision.md](supervision.md), [games.md](games.md)).
