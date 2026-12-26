# The plan

In 1.0, and in [the changelog](../CHANGELOG.md):

1. **The protocol and the host's side**, against a mock.
2. **The console's side**: a loader and a module resident on the IOP with the network, programs
   run with their outcomes and crashes reported, `host:` files and console output as programs
   written for ps2link expect them.
3. **A resident on the EE**: memory and registers reached while a program runs, sequences, code
   called, the picture read back from the GS.
4. **A debugger**: breakpoints, steps, registers, a running program halted, a watch on an
   address or a value, and a crash held to be looked at.
5. **The controller** pressed from the host.

Since 1.0:

6. **Starting by itself**, from a memory card, and a console given to another program or
   started again from its ROM (1.1, 1.2).
7. **A game, with ps2mcp beside it** (1.3): its memory, the controller and the debugger
   while it plays. And the console back from one with nobody at its button, by `reboot` or
   by a watchdog when no host comes (1.3.1).

8. **A console that gets itself back** (not yet released): what it last did by itself is
   said in `status`; a `reset` the EE can't take is made by the IOP; and an IOP that gives
   no sign for twenty seconds is started afresh by the EE, three times at most
   ([supervision.md](supervision.md)).

## Toward 2.0: smaller, still, and shown to repeat

**The outcome meant.** ps2mcp is a small, still utility that puts a real PlayStation 2 at
the other end of a function call. A program handed to it starts from a stated state that's
the same each time and gives the same answers each time, and nothing on the console moves
unless a host asked for it. Its code reads as a handful of pieces, each with one job. A
game stayed beside, and a console getting itself back, remain as things a host may ask
for, which the core neither depends on nor mentions. It does nothing more than it does
now: the work is in making it smaller, clearer, and repeatable where that can be shown.

**Why.** Since 1.0 the work went into breadth: games, then recovery. What the tool is
most used for, a probe run on a console whose answers are recorded, rests on a state that
was never written down or tested, and the loader and the module each grew to hold several
jobs at once.

| | Milestone | Done when |
|---|---|---|
| 1 | **Done.** **The contract, and a test of it.** What state a program is handed, and what ps2mcp doesn't touch, written down. One probe suite run twice from a reset and the records compared, in an emulator and on an SCPH-70011. What differs is put right, beginning with a state for the GS and VIF0 that's the same before every run, which has been owed since 1.0 | A page has the contract, and a script shows two runs' records the same on both |
| 2 | **Done.** **Still unless asked.** The EE's watch on the IOP is off on a console until a host turns it on, which the MCP server does as it connects. A program that only runs probes turns nothing on | A console idle under ps2mcp changes no register by itself, by milestone 1's test |
| 3 | **Done.** **One account of the link between the EE and the IOP.** Every flag bit and kind of request in one header, for the loader, the module and the part beside a game | None is defined in two places |
| 4 | **Done.** **The core in pieces, each with one job.** `loader.c` into its start, its resident, sequences, the debugger, the screen and the getting back; `ps2mcp.c` into the link, the requests, the host's files and the controller. Nothing it does changes | What's built is the same to the byte as before |
| 5 | **Done, as far as it's worth.** **A game fenced off.** The core builds and reads with nothing of a game in it; what stays beside a game is in its own folder and joins the core at a few named places | The core's sources have no `#ifdef GAME`, and `start_game` passes its tests in an emulator |
| 6 | **Done.** **One runner for the tests.** The four scripts that try the getting back become cases of one, with a list of what's run on a console before a release | One command runs every case in an emulator; the console's list is a page |
| 7 | **Done.** **The pages to match.** `internals.md` for the new pieces; `status.md` and this page current; the account of games left as the record it is, with a short page beside it of how it works now | Where a thing is done can be found from the pages alone |
| 8 | **Done.** **Shown on a console.** A project's own probe suites run through it on an SCPH-70011, and the console's list passes | The records are there, named by console, and the list is done |

**The order, and what holds throughout.**

- The first comes first: it's what says the later ones broke nothing.
- Each of 2 to 6 leaves ps2mcp working and is committed by itself, so the work can stop
  after any of them.
- Nothing new until the eighth. What comes up meanwhile is listed below.
- The wire protocol stays at 1.0, unless the second's change to `QUIET`, which hasn't
  been released, turns out to want more than a new meaning.
- 1 and 2 are what make a run repeat; 4 and 5 are what make the code smaller and plainer
  to read. Stopped after 3, most of what's meant would be had.

**How far the fifth went.** The loader now has one line of a game's: it includes
`console/game/start.c`. The module on the IOP is one source built twice, and stays so: it
asks which it's being built as in one place, at its top, and where the two differ a piece
says `if (BESIDE_GAME)` in C, twelve times, in place of twenty-two conditional blocks. So
the core has no `#ifdef GAME` in its pieces, and still speaks of a game where the two
builds differ. Taking those twelve out as well would mean a second copy of the request
switch or a hook for each, and either is more to read than what's there.

Done already on the way: the loader's self-test build, which nothing ran, is out (300
lines and fourteen conditional blocks).

**What the eighth showed (2026-12-26, an SCPH-70011).** A project's EE-side probe suites
run through this build, some 270 of them: the FPU, the scratchpad, the exceptions and
breakpoints, VU, IPU, VIF and the GS. Their records are the ones an SCPH-30001 gave under
ps2link, byte for byte, but for where a probe reads a revision number, timing samples, and
one read back in one GS suite, which repeats on this console and isn't ps2mcp's. One suite
run twice gave the same record twice. The console's list ([testing.md](testing.md)) passed,
all eight items, and the console never needed its button for any of them.

It needed it once, for a probe: one that takes the kernel's exception handlers and sleeps
left the loader unable to start again. That's fixed, and is the case `handlers`. A probe
that turned the vertical blank's interrupt off was found the same way, in an emulator, and
is the probe's to put right; [contract.md](contract.md) says both.

The IOP-side suites followed the same day, but for the memory card's and the drive's:
SIF, the IOP's timing, the pad and SPU2. They found two things. What a module prints
faster than it's sent was dropped without a word, a probe's last line with it; a printing
thread now waits for room (the case `flood`). And the IOP's hardware is handed on as the
last program left it, which the contract now says.

The case `last` passed there too, with its owner's leave for the register it writes: each
word left where a restart leaves one was said in words by the loader started next.

So did `refused`, with someone there for the button after: a `reset` the EE couldn't take
was refused in so many words 4 s after the asking, and the IOP went on answering. That's
all twelve cases on a console.

The memory card's suite followed, rehearsed first with a card in the emulator's slot. The
drive's and the disc's weren't asked again: the console had answered them two days before.

## After that

- **An emulator as a target in public.** The protocol has carried one since 1.0 and an emulator
  now answers it, so what a console does is set beside what the emulator does with the same
  tools. What's to come is saying in the protocol how such a target keeps time.
- **Memory cards and discs** behind a switch that's off by default, and hardware notes
  served beside the tools.
- **More of a game.** The picture and a sequence beside one; a game's own network kept
  beside ps2mcp's, by one Ethernet driver for both; and more discs on more consoles.
- **More consoles.** Reports of other models are welcome: `status` says what a console is.
