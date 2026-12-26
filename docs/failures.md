# How a console stops answering, and what's promised

**State, 2026-12-26:** written on 2026-12-24 as a proposal, and left as it was written:
what can go wrong, from the record, and what ps2mcp should promise about it. The five
decisions at its end were taken as suggested on 2026-12-25, and the design that followed
is [supervision.md](supervision.md), which says what of it is built: the saying, a
`reset` the EE doesn't take, and the EE's watch on the IOP. Read "today" below as the day
it was written.

**What's kept of the promise is less than it proposes.** By itself a console goes as far
as its IOP started afresh, twenty seconds into a silence and three times at most, and says
why after: that covers an IOP starved or dead that still takes interrupts, and a program
that starts the IOP again. A start from the ROM is taken only when a host asks. The
network isn't watched, a console is never started from its ROM with nobody asking, and a
processor with its interrupts off still needs the button.

**Why it's written.** Each time a console stopped answering, the cause was looked for and a
cure was added for that cause: the bay shut down before a restart, a start-over when the
adapter reads ones, a watch for a host beside a game, a network piece that's quiet for its
first three seconds, a probe that gives up after one read. Each was right for what it met,
and none came from an account of the ways a console can stop answering. So the next way
was always a surprise, looked the same from the host as the last (nothing answers), and
ended the same way, with someone at the reset button. This page is that account.

## What has to work for a console to answer

One chain, in this order, and nothing beside it:

1. **The host and the wire.** A connection to the console's address, one host at a time.
2. **The adapter and its drivers** on the IOP: the bay's driver, the Ethernet driver, the
   network stack. PS2SDK's own, loaded as they are; beside a game, ps2mcp's smaller piece.
3. **ps2mcp's module on the IOP,** `ps2mcp.irx`: ordinary threads, scheduled with every
   other thread there. It answers for the IOP itself and passes on what's for the EE.
4. **ps2mcp's part on the EE.** Which part depends on what the console is doing:

| The console is | What of ps2mcp is on the EE | How it's reached |
|---|---|---|
| Idle, at the loader | The loader, and its resident: a handler on the vertical blank's interrupt and a thread of the highest priority | The module sets a bit of the SIF's flag register, which the handler looks at sixty times a second |
| Running a program given to `run` | The resident alone, left with the program | The same |
| Running a module given to `run` on the IOP | The loader, idle, as above | The same |
| Beside a game (`start_game`) | The part that stays, called from the game's own interrupts | The same register, looked at when the game's interrupts call the part |
| Handed over (`hand_over`), or restarted into something else | Nothing | Not at all, by design |

**Everything flows down that chain and nothing flows up it.** The host asks the module, and
the module tells the EE. The EE's resident can already put the whole IOP back (`reset`:
the IOP started afresh and every module loaded again) and start the console again from its
ROM (`reboot`), but only when the module tells it to. Nothing on the EE asks whether the
IOP is still there, nothing on the IOP asks whether the EE's part is, and neither asks
whether a host can still get in. The one exception is the watch for a host beside a game,
which is the EE's part counting time until a first hello.

## The ways it breaks

Sorted by which link of the chain is gone. For each: what it is, what's still running,
what the host sees, what gets the console back today, and where the record has it. "The
button" is the console's reset button, pressed by a person.

### A. The host can't get in, and the console is well

- **What:** a connection refused straight after another closed; a second host while one is
  connected; the wire.
- **Still running:** everything.
- **The host sees:** a refusal, or a hello that times out.
- **Today:** a refusal is tried again by the host's side (three times). Otherwise wait.
- **In the record:** beside a game a console refuses for a few seconds after a close (the
  game guide); on 2026-12-24 a first `status` of the day got no answer and the second did.

### B. The adapter doesn't come up at a start

- **What:** the drivers load and the adapter isn't usable, so there's no network to answer
  on. The EE and the IOP are both well.
- **Still running:** both processors; the loader; the screen.
- **The host sees:** nothing. The screen says which module failed, and `bay` in the
  identity says what the loader found, once something does answer.
- **Today:** three cures, each for a start the one before doesn't reach: the adapter shut
  down before any restart ps2mcp makes; a bay found on shut down before its driver loads;
  and, if the adapter still reads all ones or zeros after, the IOP started afresh and
  everything loaded again, once. After those: the button.
- **In the record:** every restart through the ROM on an SCPH-70011 before 1.3.1
  (2026-12-22): the bay left on, the adapter reading ones, `smap` in red. Cured; thirty-odd
  restarts since came back.

### C. The network is up and stops, or never answers, with both processors well

- **What:** frames stop being answered while everything else goes on.
- **Still running:** both processors, ps2mcp's module, the EE's part.
- **The host sees:** nothing, not a ping.
- **Today:** beside a game, the watch restarts the console if no host has said hello yet.
  Anywhere else, and beside a game after the first hello: the button.
- **In the record:** nothing is known to be this, and one thing may be: the starts of a
  game on the SCPH-70011 that left nothing answering beside it (2026-12-22 and 23), about
  half of those pinged as they started on some days and none on others. Whether ps2mcp's
  module was there at all in those isn't known; the word the watch now leaves is to say.

### D. The IOP is alive and ps2mcp's threads aren't run

- **What:** something on the IOP takes all its time: a thread of higher priority that
  polls without sleeping, or an interrupt handler that never returns.
- **Still running:** the EE, with its resident or part, unaware. The IOP, on the wrong
  thing.
- **The host sees:** nothing, not a ping, for as long as it lasts. A starved IOP and a
  dead one can't be told apart.
- **Today:** it ends when the thing ends. If it doesn't: the button.
- **In the record:**
  - 2026-12-24, an SCPH-70011: a probe's module made 114 reads the drive refused, each
    waiting out ten to twenty seconds without sleeping. Over half an hour of silence, taken
    for a hang, and the button pressed. (The drive refused because another probe had sent
    it a command that turns those reads off; that part is Project Emotion's record.)
  - 2026-12-22: a start that stopped at "Starting" with no module named, most likely the
    bay's driver's interrupt handler looping on an adapter that reads all ones. Inferred,
    not measured.
  - Under ps2link, not ps2mcp, and the same kind: `sceCdInit` waiting without limit for a
    drive that never said it was ready.

### E. The IOP dies

- **What:** an exception on the IOP outside an access ps2mcp caught. Nothing on the IOP
  runs again.
- **Still running:** the EE, unaware.
- **The host sees:** nothing.
- **Today:** the button. A `reset` would cure it, and can't be asked for: the asking goes
  through the IOP.
- **In the record:**
  - Before 1.1.0: the SPU2 wasn't on the bus after ps2mcp's reset of the IOP, and a
    probe's read of its registers was a bus error (2026-12-03, an SCPH-30001).
  - 2026-12-22: a build that read the adapter before the bay's driver had loaded stopped
    at "Starting", three times of three. Most likely a bus error.

### F. A program restarts the IOP, and ps2mcp's modules go with the rest

- **What:** a program given to `run` resets the IOP with an image of its own. Games do, at
  least once each.
- **Still running:** the EE's part. A new IOP, without ps2mcp.
- **The host sees:** the connection drop and nothing after.
- **Today:** for a game, `start_game`: the part that stays loads a smaller ps2mcp into the
  game's own IOP, and the host connects again. For any other program: the button.
- **In the record:** the reason `start_game` exists (docs/games.md). Ten games in an
  emulator, one disc on a console.

### G. The EE's part is lost, and the IOP is well

- **What:** the program takes away what the resident needs. It keeps interrupts off and
  never ends; it puts handlers of its own at the kernel's exception vectors; it writes over
  the loader at the top of memory; it starts another program through the kernel, which
  ends every thread; its exit isn't found to be caught and goes to the console's browser.
- **Still running:** the IOP, and ps2mcp's module on it, which still answers a hello and
  reads the IOP's memory.
- **The host sees:** a console that answers and does nothing: `stop`, `reset` and `reboot`
  are taken and nothing comes of them, since all three are the EE's to carry out.
- **Today:** the button. Beside a game the part keeps the kernel's two calls that start
  another program, and its breakpoint vector, so a game's own programs don't lose it.
- **In the record:**
  - A probe that takes the kernel's exception handlers: ps2mcp couldn't get the EE back,
    `reset` included (2026-12-03, an SCPH-30001).
  - A program that calls the kernel's LoadExecPS2 hangs a console under ps2mcp ([status.md](status.md)).
  - A crash inside a game's own interrupt handler, and one before a game's first hold in a
    game that asks for the exceptions itself, go past the part (the game guide).

### H. Beside a game, the part never gets going

- **What:** the game fails before it first calls the part, or its IOP has no memory for
  the modules, or a driver of its own is in the way.
- **Still running:** the game, perhaps. Nothing of ps2mcp that answers.
- **The host sees:** `start_game` returning "started, not answering".
- **Today:** the watch, if the part was ever called: the console restarts and
  `start_game` says "restarted without the game". If the part was never called there's
  nothing to count the time, and it's the button. Not tried.
- **In the record:** the reason the watch exists (2026-12-22).

### I. The console restarts into something that isn't ps2mcp

- **What:** a `reboot`, or the watch's restart, on a console that doesn't start ps2mcp by
  itself; or a program's exit to the browser.
- **Still running:** the console, as it is from its button.
- **The host sees:** nothing, for good.
- **Today:** a person starts ps2mcp again. No software on the console can do better, and
  `reboot` says so.

### J. Both processors are gone

- **What:** the kernel itself has stopped, or the power.
- **Today:** the button, and nothing in software can change that.

### Not placed

Three from the record that can't be sorted, because nothing said what had happened:

- An older build sent with `update-console`, its first game start: nothing answered in
  240 s, not a ping, until the button (2026-12-23). The screen wasn't noted.
- One run with a record written into the EE's memory before the watch's restart ended at
  a black screen (2026-12-22).
- The starts of a game that leave nothing beside it, under C above, which may be D or H.

## What the record says, taken together

- **The host sees one thing for seven of the ten.** B, C, D, E, F, H and J are all
  "nothing answers", and so far every one has been told apart afterwards, from a screen
  someone read or from reasoning. The identity's `bay`, and the word the watch leaves, are
  the only two things a console says for itself, and each was added for one cause.
- **The cure exists and can't be reached, in three.** In D and E the EE could start the
  IOP afresh and doesn't know to. In G the IOP's module is answering the host and has no
  way to act on the EE.
- **The watch is the only thing that acts by itself,** and it covers one mode before one
  event: beside a game, until the first hello.
- **Three incidents left nothing to go by.** Each cost a trip to the console and taught
  nothing.
- **Not every silence is a fault.** A sequence with interrupts off, a probe that polls so
  that its times are exact, a game busy starting: all are meant. Anything that acts on
  silence has to be told which silences are expected.

## What's proposed as the promise

In one sentence: **after anything short of both processors stopping, a console that
starts ps2mcp by itself answers again within a stated time with nobody at its button, and
says what happened.**

In full, as five things to hold ps2mcp to.

**1. Back by itself.** For classes B to H, on a console set up to start ps2mcp by itself,
ps2mcp answers a hello again without a person. The way back is the least that works: the
network started again, then the IOP started afresh with its modules, then the console
started again from its ROM. On a console that doesn't start ps2mcp by itself the last of
those isn't a way back (class I), and the promise stops at the second.

**2. Within a stated time.** A number, the same for every class, that a host can wait out
and then know. Proposed: silence is acted on after 20 seconds unless a longer one was
agreed, and ps2mcp answers within 90 seconds of that at the worst, the worst being a
restart from the ROM. The record's own times: a `reboot` has the console back in 13 to 18
seconds, a start from a memory card in about 30.

**3. It says what happened.** After any return that the host didn't ask for, the next
`status` says so, once: which link was found gone, by which side, what was done about it,
and how long the console had been as it was. Kept where it outlasts the way back it took,
as the watch's word is. An incident that leaves nothing to go by counts as a failure of
this promise even when the console came back.

**4. Never by surprise.** Three limits on what may be done without the host asking:

- **A silence that was agreed isn't a fault.** A host that asks for something it knows
  will be quiet (a sequence with interrupts off, a module that polls) says how long, and
  that long is waited.
- **Nothing is restarted under a game someone has reached.** As the watch is now: once a
  host has said hello beside a game, only the host's own `reboot` ends it. A person
  playing, or a host half way through looking at something, isn't started over.
- **A restart may catch a memory card mid-write.** It can now, by `reboot` and by the
  watch. Whatever is built has to say when it will restart a console by itself, and a
  host has to be able to turn it off, as the watch can be.

**5. Told apart from the host.** Before anything is restarted, a host can tell "busy, as
agreed" from "not answering": the first is a state `status` reports, or a time it was
given, and the second is everything else.

### What stays outside it, said plainly

| | Why |
|---|---|
| **J: both processors stopped** | No software is left to act |
| **G, when the program keeps interrupts off and never ends** | The EE's part can't run, and the IOP can't make it. Only a power cycle asked of the drive's controller would reach it, on a console that can wake itself ([below](#whether-the-iop-can-act-alone)) |
| **G, when the program has written over ps2mcp's part** | Most likely not outside after all: the IOP can put it back ([below](#whether-the-iop-can-act-alone)). Outside until that's shown |
| **I: a console that doesn't start ps2mcp by itself** | The promise is for one that does |
| **H, a game that never calls the part** | Nothing of ps2mcp ever ran beside it. The loader could start the count before it hands over; whether anything can act on it after is the same question as G's |
| **A program that breaks the console in a way that outlasts a restart** | Not known to exist, and not ruled out |

Everything in this table is a case for hardware if it matters enough: something outside
the console that can press its button. That's a decision of its own, below.

### What the promise would have changed, in the record

| Incident | Class | As it went | Under the promise |
|---|---|---|---|
| The probe's 114 reads (2026-12-24) | D | Half an hour, then the button | The IOP started afresh after 20 s, the next `status` saying the IOP had stopped answering the EE; or the probe's silence agreed beforehand and waited out |
| The SPU2 read, the adapter read early | E | The button | The same way back as D |
| "Starting", the handler that loops | D | The button | The same, though a start-over meets the same adapter: the design has to say what's different the second time |
| The probe that takes the exception handlers | G | The button | Outside, unless the IOP can act alone |
| The game starts that leave nothing | C, D or H | The watch, since 1.3.1 | The same way back, and a `status` after that says which it was |
| The three not placed | ? | The button, and nothing learned | Whatever they were, a word after |

## Whether the IOP can act alone

*Looked into, 2026-12-24.* The question the table above turns on: with the EE's part gone
(class G) and ps2mcp's module on the IOP still answering, can the IOP get the console back
by itself? From public sources and one read of an idle SCPH-70011; nothing here has been
tried.

**There's no reset to ask for.** The console's restart, as ps2mcp does it, is all
software on the EE: the IOP told to start again, and a jump to the ROM. PS2SDK's public
source for the drive's module (`iop/cdvd/cdvdman`) sends no command that restarts the
console. Its header says a console can be "reset using the front panel button, the remote,
or the SCMD", so the drive's controller can do it and some command asks it to, but which
isn't in that source or in ps2tek, and guessing at the controller's commands isn't
something to do on a console.

**It can turn the console off, and on a later console have it turn itself on again.**
Two commands the same source does send: power off (S command 0x0F), and, on a drive
controller of version 5.0 or later, a time to wake at (0x21, read back by 0x22). The
SCPH-70011's controller gives its version as `01 06 00` and the SCPH-30001's as
`01 02 04`. If that source's test of 5.0 reads the second byte as the major version, which
it wasn't read far enough to say, the first has the wake commands and the second hasn't.
Neither console has been sent either command. Power off with a wake a few seconds on
would be a true power cycle, which needs nothing of the EE at all, so it would reach even
a program with interrupts off for good, and class E from the other side if the EE could
ask it. Against it: it writes a time into the drive's controller that outlasts the power,
so a console could turn itself on later if it's left set; whether the wake comes within
seconds, or only to the minute, isn't known; a power cut is rougher on a memory card
mid-write than a restart; and it's one model's. Not tried.

**It can write the EE's memory with no code of the EE's running.** The IOP's transfers to
the EE say where on the EE they go, and the EE's channel for them is left armed: on the
idle SCPH-70011 its control register read 0x10000184, started, in chain mode. ps2mcp
already uses this to hand the EE a request. The transfer is the hardware's, addresses are
physical, and the kernel's own memory is as reachable as a program's. So the IOP can put
code on the EE and can write over the kernel's exception and interrupt vectors, and the
next interrupt the EE takes from memory then runs what the IOP put there: a restart. That
reaches a program that has taken the vectors, one that has written over the loader, and one
that started another program, for as long as the EE takes any interrupt at all and hasn't
turned the channel off. More than one transfer can follow: ps2mcp's own requests to the EE
go this way one after another, none asking the EE for an interrupt.

**It can't reach a program with interrupts off for good,** that way. Nothing makes the EE
leave the loop it's in, and writing over the loop's own instructions does nothing while
they're in the EE's cache. Only the power cycle reaches that.

**It can raise an interrupt on the EE,** the SBUS's, which PS2SDK has calls for on both
sides. It adds nothing to the above: the vertical blank comes sixty times a second anyway.

### Shown in an emulator, 2026-12-24

Two test pieces, built with the rest into `build/console/tests`:

- `vector_test.elf`, for the EE: puts a few instructions of its own at the common and
  interrupt vectors, which put down whatever interrupt is asking and return, and never
  ends, interrupts on. With `busy` it runs through 64 KB of code between interrupts; without,
  it spins in a few instructions.
- `restart_iop.irx`, for the IOP: stays, waits the seconds it's given, shuts the bay down,
  writes 76 bytes over each of the EE's five vectors in one transfer of 0x280 bytes to
  address 0 (the IOP's flags put down, a wait for the new IOP's, a jump to the ROM: what the
  loader's own reboot does), and a tenth of a second later starts the IOP again with
  modload's ReBootStart.

In Project Emotion under BIOS 2.00, ps2mcp 1.3.1 with its network, four runs:

| Run | What happened |
|---|---|
| `vector_test` alone | `stop` timed out, `reset` was taken and did nothing, `status` went on saying "running": class G, as on a console |
| `restart_iop 25`, then `vector_test` | The same until the 25 s were up; then the IOP started again, the EE's ROM started and asked the IOP to start once more, and the console came to its browser |
| The same with `vector_test busy` | The same |
| ps2mcp's own `reboot`, from idle | The IOP's same two starts, and the same browser, by the same last files opened |

So the route's mechanics hold: the transfer lands with none of the kernel's handlers
running, an interrupt runs what was written, and what follows is a restart no different
from `reboot`'s. The emulator has no memory card to start ps2mcp from, so both end at the
browser; on a console that starts ps2mcp by itself, that's where ps2mcp would come from.

**What the emulator can't show, and a console has to: the EE's caches.** The transfer
writes memory. The EE runs its interrupt vector from its instruction cache, where the line
was put when the vector was last fetched, and nothing tells the cache that memory changed
under it. A vector that runs sixty times a second stays cached until two other lines that
share its place push it out (the cache is 16 KB, two-way: code 8 KB apart shares a place).
A program that runs through more code than that between interrupts pushes it out all the
time; one that spins in a few instructions never does, and for that one the write would
change nothing, the same as interrupts off for good. Project Emotion's caches keep which
lines are held, for timing, and not their bytes, so there the new vector ran at once in
both runs. `vector_test`'s two ways of spending its time are for asking a console exactly
this.

That trial on a console is a hang by design: `vector_test` leaves it needing its button
unless the restart works, and the spinning one is expected not to.

### On an SCPH-70011, the busy program, 2026-12-24

One run, ps2mcp 1.3.1 started from the memory card: `restart_iop 25`, then
`vector_test busy`. Four seconds in, `status` said the program was running. **The console
restarted by itself and ps2mcp came back from the card, idle,** with nobody at the button.
How long it took wasn't measured: the test's first look was at the 25 s themselves, a
moment before the module acted, and the next was 45 s after, by when it was back. So for a
program that runs through more code than the cache holds, the write reaches a real EE.

### The same console, the spinning program

One run the same day, `restart_iop 25` and then `vector_test` with no argument. The module
acted on time (the console stopped answering 29 s after it was loaded, its IOP started
again and ps2mcp's module gone with it) and **the console didn't come back**, not in 150 s:
it needed its button. That's what the cache predicts, a vector that never leaves the
instruction cache and so never sees what was written under it, though the run says only
that it failed, not why. The busy program's time is still not measured.

What it means for a design: the write is worth having and isn't enough alone. And the
module shouldn't start the IOP again until it knows the EE went to the ROM, since doing so
here threw away the one piece of ps2mcp that was still answering.

So, for the table of what stays outside:

| | The IOP alone |
|---|---|
| G, the vectors taken, the loader written over, another program started | **Can**, by writing the EE's memory: shown in an emulator, and once on an SCPH-70011 against a program that's busy. Against one in a small loop it failed there, once, as a vector that never leaves the EE's cache would |
| G, interrupts off for good | **Only by a power cycle**, on a console whose controller can wake it, at the costs above |
| H, a game that never calls the part | As the first row, if the loader has left the IOP something that counts |
| E, the IOP dead | Not the IOP's to do. The EE's, and it can |

## To be decided before the design

1. **How strong.** The promise as written, or a weaker one that's cheaper: say what
   happened (3) and tell busy from gone (5), and leave the ways back as they are.
   *Suggested:* as written; the saying is the cheaper half and the more useful one, so it
   goes first.
2. **Hardware, and the power cycle.** What software can't reach is one thing now: a
   program with interrupts off for good (and both processors stopped, which nothing
   reaches). Two ways to it: something outside the console that presses its button, or the
   drive's controller turning the console off and on, which writes a wake time into it.
   *Suggested:* neither yet. Build what the two processors can do for each other first,
   and see how often what's left comes up.
3. **The times.** 20 seconds of silence, 60 to be back. *Suggested:* as given, and each a
   number the host can set.
4. **On by default, or asked for.** Whether a console watches itself always, or only when
   a host says so, as the watch beside a game is asked for now. *Suggested:* always at the
   loader, where a restart of the IOP costs nothing anyone was doing; as now beside a game.
5. **Where it's tried.** Each class made to happen on purpose in an emulator before a
   console: an IOP thread that never sleeps, an adapter that stops, an exception on the
   IOP, a program that takes the vectors. *Suggested:* that those tests are written
   before the cure for each, and fail first.
