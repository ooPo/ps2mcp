# Supervision: how a console gets itself back, and says so

**State, 2026-12-25:** a design, agreed, and all five stages built. Stage 1 (the saying: the word,
`last`, the host's side of the allowance), stage 2 (a `reset` the EE doesn't take) and
stage 3 (the beat), tried in an emulator, and on a console in ordinary work and in all
five of `beat-test`'s cases; and stage 4 (the start from the ROM when that isn't enough),
tried in an emulator and on a console; and stage 5 (the network), the same. It follows
[failures.md](failures.md), whose classes (A to J) and promise it uses, and whose five
decisions were taken as that page suggested: the promise as written, with the saying
first; no hardware and no power cycle yet; 20 seconds of silence before anything acts,
each time a number the host can set; on always at the loader and as now beside a game; and
each fault made to happen in an emulator, by a test that fails, before its cure is written.

## The idea in one paragraph

Today everything flows down one chain, host to IOP to EE, and nothing flows up it. The
design adds the three things that were missing. **Each processor watches the other:** the
IOP's module gives the EE a beat, and the EE's part answers the IOP's asking. **Each can
act for the other:** the EE starts a silent IOP afresh, which it can already do and is
never told to; the IOP restarts an EE that doesn't take a host's `reset`, by the write
shown on 2026-12-24. **And whatever is done leaves a word** that the next `status` gives.
Nothing new is loaded on a console: no module, no thread on the EE, and one thread more
on the IOP.

## Who watches what

| Watcher | Watches | By | Acts when |
|---|---|---|---|
| The EE's resident (its vertical-blank handler) | That ps2mcp's module on the IOP is being run | A **beat**: one more bit of the SIF's flag register, set by the module once a second, put down by the handler | No beat for the allowance: by itself |
| ps2mcp's module on the IOP | That the EE's resident is being run | The asking it already has (`ee_ask`), of nothing, when a host wants something of the EE | The EE doesn't answer: **only when a host asks** for `reset` or `reboot` |
| The loader, as it starts | The adapter and its drivers | What it does now: the bay's state before and after its driver | As now (class B's three cures) |
| ps2mcp's module on the IOP | That the adapter still passes frames | The Ethernet driver's own account of its link, and the adapter's registers reading as an adapter's | Last stage, below: the weakest part |

Why the two directions differ. **A silent IOP means nobody can reach the console,** so
nobody can be asked, and waiting helps no one: the EE acts by itself. **A silent EE with
the IOP well means a host can still get in,** see that, and choose; and a program may
have its reasons. So the IOP never ends a program by itself. It says the EE isn't
answering, and makes the host's `reset` and `reboot` work anyway.

### The beat

- The module's new thread, at the listener's own priority, sets `FLAG_BEAT` once a
  second. At that priority it's run when the listener would be, and isn't when something
  above them is taking the IOP's time, which is the thing to be known.
- The resident's handler already reads that register sixty times a second. It puts the
  bit down when it's up and counts vertical blanks since it last was. No thread, no
  kernel call, a few instructions more a frame.
- It tells classes D (starved), E (dead) and F (a program's own restart of the IOP) apart
  from nothing, and doesn't tell them from each other. The cure is the same for all
  three, and the word left says "no beat".
- The beat isn't looked for while the loader itself is starting the IOP or loading
  modules, nor before the first one has been seen.

### The allowance

How long a silence is let be. **20 seconds, unless a host has agreed another.**

- A host that's about to ask for something quiet says for how long: one more request,
  `QUIET <seconds>`, which the module passes to the resident before answering. It lasts
  until the next request of any kind arrives or the seconds are up. `run` gets an argument
  for it, so that a probe known to poll for a minute is given its minute.
- ps2mcp gives itself the allowance for what it knows is long: loading a program, a
  sequence with interrupts off.
- The host's side keeps the time it gave. A request that times out inside it is reported
  as "quiet, as agreed, until …" and not as a console that's gone: that's the promise's
  fifth part, and it's all on the host.
- A host can turn the watching off (`QUIET 0` meaning for good, until a `reset`), as the
  watch beside a game can be given no seconds.

## What's done, least first

| Step | What | Who can do it | When |
|---|---|---|---|
| 1 | **The IOP afresh,** every module loaded again: the IOP made to start by a write over its exception vector, then the loader started as it first started | The EE's resident, by itself | No beat for the allowance |
| 2 | **The console from its ROM,** the bay shut down first: what `reboot` does | The EE's resident, by itself | Step 1 was taken and no beat came within 20 s of it; and only on a console known to start ps2mcp by itself (below) |
| 3 | **The EE's vectors written over** by the IOP, then the IOP started again | The IOP's module | A host's `reset` or `reboot` that the EE hasn't taken in two seconds |

**Step 1 ends whatever program was running.** That's the price of class F for a program
that isn't a game: it restarted the IOP, ps2mcp went with it, and twenty seconds later the
console is the loader again and says why. Today it's the button.

**Step 3, as the trial showed it has to be.** The module writes the vectors, and the
instructions written do one thing more than the trial's: they raise a bit of the flag
register the EE sets, before waiting for the new IOP. The module looks for that bit for
two seconds. Seen: the EE is in the ROM's hands, and the module shuts the bay down and
starts the IOP again. Not seen: the EE never ran what was written (a small loop, or
interrupts off), the module **stays as it is and answers the host "the EE didn't take it:
the console needs its button"**, and the console is still reachable for whatever else a
host wants of the IOP. The trial started the IOP again regardless and threw away the only
part of ps2mcp that was answering.

A `reset` taken this way is a `reboot`: with the EE's part gone there's no loader to
start again. The answer says so.

### Knowing that a console starts ps2mcp by itself

Step 2 on a console that doesn't is class I: a console at its browser, for good. Nothing
on a console says how it was started, so it's **learned**: a loader that finds the word
left by a restart ps2mcp made (below) knows that this console, restarted, came back to
ps2mcp. It keeps that as a bit of the word it leaves from then on. Until then step 2 isn't
taken by itself, and a console whose step 1 has failed stops there and says so on its
screen.

So the first proof is a `reboot` a host asked for, once after power on. It's forgotten at
power off, since the word is in a register. That's deliberate: nothing is written to a
memory card for this.

### Not for ever

Each step taken by itself is counted in the word. **Three in a row with no host's hello
between, and the watching stops:** the console stays as it is, its screen saying what was
tried. A fault that outlasts a restart then costs three restarts and not a console
restarting all night.

## The word

One 32-bit word, as the watch beside a game leaves now, and for the same reason: on an
SCPH-70011 the DMA controller's stall address is the one place found that a restart
through the ROM doesn't clear. A step that doesn't go through the ROM leaves it there
too: one place for the loader to look.

| Bits | What |
|---|---|
| A mark | That it's ps2mcp's word and not what was there |
| Who noticed | The resident (no beat), the module at a host's asking (the EE silent), the loader (the adapter), the part beside a game (its watch, as now) |
| What was done | Step 1, 2 or 3; or nothing, with the watching stopped |
| What was running | The loader idle, a program, a module's start, a game |
| Seconds | How long the silence had lasted, to 255. Not in the register's low four bits, which an SCPH-70011 didn't keep |
| Count | Steps taken in a row with no hello between |
| Self-starting | This console has come back to ps2mcp from a restart before |

The loader started next takes the word, clears the register and gives it in the
identity until it's next reset, as `watch` is given, in words: `last: no beat from the IOP for 21 s while host:probe.irx was
starting; the IOP was started afresh (1)`. The watch's word beside a game keeps its own mark
and its details, as `watch`, and gives a `last` as well: a ps2mcp on a memory card that's
older or newer than the one that started the game still reads it. Adding to the identity changes nothing else of the
protocol, as `bay` and `watch` didn't.

For step 3 the word is written by the instructions the IOP puts on the EE, on their way
to the ROM: the IOP can't reach the register itself.

**Whether an SCPH-30001's ROM leaves that register alone isn't known.** Where it doesn't,
steps 2 and 3 still happen and nothing says so afterwards, and that console never learns
that it starts itself. To be asked when that console next runs ps2mcp.

## What a host sees

- `status` says, beside what the program is doing: whether the EE is answering, and for
  how long it hasn't; the allowance in force; and `last`, once.
- `stop`, `reset` and `reboot` answer with what happened, not only that they were taken:
  done; done through the IOP, as a reboot; or not taken, the console needing its button.
- A time-out inside an agreed quiet says so.

## The classes, under this design

| Class | Today | With this |
|---|---|---|
| A, the host can't get in | A retry | The same |
| B, the adapter at a start | Three cures, then the button | The same cures; after a step taken for want of a beat, step 2 where the console is known to start itself. **At an ordinary start: the button still** (as built) |
| C, the network stops | The button | The module sees the link gone or the adapter not reading as one, gives another sign in the beat's place, and the IOP is started afresh, once. A network that's wrong in a way the module can't see stays outside |
| D, the IOP starved | The button, or a long wait | Waited out, if agreed; else the IOP made to start afresh at 20 s. **With its interrupts off: the button still** |
| E, the IOP dead | The button | As D: made to start if it still takes interrupts, and the button if not |
| F, a program restarts the IOP | The button, but for a game | Step 1 after 20 s; a game as now |
| G, the EE's part lost, the program busy | The button | Step 3, at the host's asking |
| G, a small loop or interrupts off | The button | The button, and the host is told so in two seconds, with the IOP still answering |
| H, beside a game, the part never called | The button | Unchanged here |
| I, J | A person | A person |

**Beside a game nothing changes in this design** beyond the word's new form: the watch
until the first hello, and after it only what the host asks. Step 3 would work for a
game's `reboot` too, since ps2mcp's smaller module is the one answering there; it's left
until the loader's side is proven.

## The times, and one change to what was promised

- Silence acted on: the allowance, 20 s.
- Step 1 to a console that answers: to be measured; a `reset` today is a few seconds and
  the modules' loading most of it.
- Step 2 after a failed step 1: 20 s more, then 13 to 18 s to the ROM's start and about 30
  from a memory card.

So the common case, step 1 alone, is back well inside a minute of the silence being
noticed. The worst, a step 1 that fails and a step 2 from a card, comes to about 70, and
the promise says 90 (it said 60 at first): a step 1 that's slow on a bad day shouldn't be
cut short by a restart.

## What it costs a console

- The IOP: one thread and its stack (about 1 KB), a few hundred bytes of code, and the
  instructions for step 3, under 100 bytes. The module for a game's IOP gets none of it
  yet.
- The EE: a counter and a comparison in a handler that's already run every frame, and
  the two steps' code, which is there already.
- The protocol: one request (`QUIET`), fuller answers to three, two more things in the
  identity. A host that knows none of it sees a console that behaves as 1.3.1 does until
  something goes quiet for 20 seconds.
- **A program's own view of the console changes by one flag bit a second** in a register
  programs don't use. Project Emotion's probes read registers nothing set, and the
  record of what differs under ps2mcp gets a line.

## How it's built: five stages, each tried before it's written

Every stage begins with a test in an emulator that makes its fault happen and fails, and
ends with that test passing and one approved run on a console. `vector_test` and
`restart_iop` are the first two such pieces.

| Stage | What's built | The fault, made on purpose |
|---|---|---|
| 1. **The saying** | The word in its new form; `last` in the identity; the fuller `status`; the host's side of the allowance | The watch beside a game, which leaves a word already: the same test, the new words |
| 2. **A `reset` the EE doesn't take** | Step 3, with its sign from the EE and its honest refusal | `vector_test busy` (comes back); a program with interrupts off for good (told "the button" in two seconds, the IOP still answering) |
| 3. **The beat and step 1** | The beat, the count, `QUIET`, the allowance | A module whose thread spins above ps2mcp's for N seconds (waited out when agreed, step 1 when not); a module that reads a bus error; a program that restarts the IOP |
| 4. **Step 2** | The learning that a console starts itself; the count of three | A build whose step 1 is made to fail: the Ethernet driver refused, as the game's is |
| 5. **The network** | The module's look at its own link and adapter | The emulator's cable pulled, if it can be: to be found out |

Stage 2's second test can't be `vector_test` spinning: Project Emotion's caches hold no
bytes, so there the spinning program restarts too, and the refusal would never be seen.
Interrupts off for good shows the same refusal honestly.

On a console, stage 3 is the one to be careful of: a step 1 taken wrongly ends a program
someone was running. Its first console runs are with the allowance long and the count
printed, nothing acted on, to see what silences ordinary work has.

## As built

**Stage 1, 2026-12-25.**

- **The word.** The loader leaves one, mark `0xA6`, before the restart a host's `reboot`
  asks for, and takes one at its start: who, what was done, what was running, the count
  and the seconds, as the table above, with the bit that says the console has come back
  from its ROM to ps2mcp before. Nothing but `reboot` leaves one yet. ps2mcp's module puts
  it into words as `last`; the module for a game's IOP doesn't carry the words.
- **The host.** `status` gives `last` and `quiet`. `run` takes `quiet`, the seconds a
  silence is expected to last: until they're up or the program is stopped, a request that
  gets no reply says "quiet, as agreed, for N s more" and not that the target has gone.
  Nothing is told to the console yet, which does nothing by itself yet either.
- **Tried.** The host's side by two tests against the mock, written first. The word's
  taking by `scripts/last-test` in Project Emotion under BIOS 2.00: five words written
  where a restart leaves one, a `reset` after each, and `last` as wanted every time, the
  game's old word with its `watch` beside it, and none after a `reset` with no word. That
  test was written after the code it tries, not before. The leaving, by a `reboot`, on
  an SCPH-70011 the same day: the build sent with `update-console`, a `reboot`, and the
  console back from its memory card in 17 s with the register reading `0x53700000`, which
  is "a host asked for it while the loader was idle; the console was started again from
  its ROM". The card's ps2mcp is 1.3.1, which doesn't know the word, so it read the
  register and not `last`, and left the word there: a later loader that does know it
  will say it once, stale.

**Stage 2, 2026-12-25.**

- **The module asks before it answers.** A `reset` or `reboot` first has the resident read
  a word of its own buffer, two seconds given. Answered: everything as it was. Not: the
  instructions go over the EE's five vectors, 104 bytes each, and two seconds are given for
  the EE's sign, a bit of the flag register it sets (0x4000). With the sign the answer is
  OK with a body that says the target is starting from its ROM, and then the bay is shut
  down and the IOP started again; without it the answer is TIMEOUT and nothing more is
  done. `stop` is left as it was: it says the EE isn't answering, and the heavier thing
  is the host's to ask for.
- **The word** is left by the instructions themselves, on the EE, before the sign:
  `the EE didn't take what a host asked for 2 s while a program was running; the console
  was started again from its ROM, by the IOP`.
- **The host** says which happened: `reset` answers that the IOP started the target again
  and whether it's back, or that the console needs its button with ps2mcp's module still
  answering. `reboot` says the second the same way.
- **One thing the refusal can't promise.** What was written stays written. If the EE comes
  to it later (its vector's line leaves the cache after all) the console starts itself
  again then, with the bay not shut down first, which the loader started next deals with.
- **Tried, tests first.** `scripts/rescue-test` in Project Emotion under BIOS 2.00, each
  way failing on the module as it was (`reset` answered as if done, both times) and
  passing after: `taken`, against `vector_test busy`, answered "rebooted" 1.4 s after the
  asking and the console went to its ROM; `refused`, against `hang_test deaf` (interrupts
  off), answered TIMEOUT after 8.4 s of the emulator's running, the module answering a
  hello and a read after. A reset at idle and one beside a program that spins went as
  before. One test against the mock for the host's words.
- **On an SCPH-70011, the same day:** the build sent with `update-console`, and
  `rescue-test taken`. `reset` answered "rebooted" 2.3 s after the asking, and the console
  was back from its memory card 16 s later, idle, nobody at its button. The register
  then read `0x533A0000`: the word as left, but for its seconds, a 2 in the lowest bits,
  which came back 0. So the seconds were moved up four bits. (The watch's word beside a
  game keeps its seconds in the low eight, and by this reads them 16 at a time on a
  console: 32 where it was 32 to 47. Whether the register drops those bits when written
  or over the restart isn't asked yet.) Then `rescue-test refused`, the build sent again:
  `reset` answered TIMEOUT 4.3 s after the asking, and the module answered a hello and a
  read of the IOP's memory after. The console needed its button, as it had to.
- The two waits are counted in sleeps: a refusal took 4.3 s on the console, and 8.7 s of
  the emulator's running.

**Stage 3, 2026-12-25.**

- **The beat.** ps2mcp's module has one more thread, at 0x41, a step under its listener's
  0x40, that raises bit 0x8000 of the flag register once a second and keeps how late the
  latest has been (`beat_late` in the identity, milliseconds). The resident's handler puts
  the bit down and counts vertical blanks since. Twenty seconds with none, once one has
  been seen: the word is left and the loader is started as a `reset` starts it. The
  module's hello raises another bit, which sets the count of such restarts back to none;
  at three the resident stops.
- **`QUIET`**, a request: the seconds from now a silence is let be, 0 for the resident's
  own twenty, all ones for no watching until the next reset. `run`'s `quiet` sends it.
- **No beat is looked for** from the start of the IOP until the module's first, nor beside
  a game, whose module gives none. The EE counts in vertical blanks, so a time with its
  own interrupts off isn't counted at all.
- **The IOP is made to start, not asked.** A start that's asked for is carried out by a
  thread of the IOP's, and an IOP whose time is being taken never gets to it. Worse, the
  loader's own start (PS2SDK's, before `main`) asks the IOP for a piece of its memory and
  waits for ever. So the resident, before it starts the loader, writes four instructions
  over the IOP's exception vector at 0x80 with the SIF's DMA (interrupts off, a jump to
  the ROM), clears what the kernel keeps of the old IOP as an asked-for start does, and
  gives the new IOP's flag five seconds. The IOP runs them at its next interrupt and starts
  as at power on. It's stage 2's write the other way round, and has the same limit: **an
  IOP with interrupts off never comes to them,** and whether an IOP's own instruction
  cache holds its vector as the EE's does isn't known. The first isn't cured; the second
  is for a console to say.
- **How that was found.** Asking was tried first and passed only where the starving
  ended by itself. Writing over the vector failed three times in the loader before it
  worked, each for a reason of the loader's and none of the write's: a wait counted in
  vertical blanks before the resident that counts them was there; a line printed first,
  which goes by the IOP; and the loader's start waiting on the IOP before its first line.
  `iopforce_test.elf` is the write by itself, which worked the first time, and marks left
  in memory and read from the emulator's dump said where the loader stood.
- **Tried, tests first.** `scripts/beat-test` in Project Emotion under BIOS 2.00. On the
  build before: `starve` came back only when the module was done and said nothing;
  `die` and `iopreset` never came back in 150 s. After: all five cases pass: `starve` (45 s
  taken, nothing agreed), `forever` (an hour) and `die` give `no beat from the IOP for 20 s
  while the loader was idle; the IOP was started afresh (1)`; `iopreset` the same with
  `while a program was running`; `quiet` (60 s agreed, 30 taken) the same module after, no
  `last`, `beat_late` 29,771. (`die` isn't a dead IOP: ps2mcp's own handler for the IOP's
  exceptions steps an uncaught one past its instruction, the module's thread goes on with
  a wrong number, and spins for good.) `rescue-test`, both ways, and `last-test` as
  before. **Not on a console.**
- **For a console's first runs** the watching can be turned off (`QUIET`, all ones) and
  `beat_late` read after ordinary work, to see what silences that has before anything
  acts on one.
- **The first of them, on an SCPH-70011 (2026-12-25).** The build was put in memory by
  `update-console`, the watching turned off at once, and nothing acted. `beat_late`, the
  most so far in milliseconds, read after each piece of work: 0 after a program and a
  minute idle; 6 after 4 MiB of the EE's memory read (5.3 s); 35 after the IOP's 2 MiB
  (1.4 s); 473 after five programs run from `host:` one after another; 473 still after a
  screenshot. So ordinary work keeps the beat within half a second of its time, against
  an allowance of 20 s. (A 0 is a beat never a whole millisecond past its second.) The
  watching wasn't on, and nothing was starved.
- **With the watching on, the same console and day.** A `reset` (afresh, 6.1 s) turned
  it on. The same work again, then three minutes idle, looked at every 30 s: nothing
  acted, `last` stayed empty, and `beat_late` went 0, 11 after the reads, 359 after the
  five programs, and stayed 359 to the end, which is the same module all along. Nothing
  has been starved on a console yet, so the write over the IOP's vector hasn't run there.
- **A first `beat-test starve` there starved nothing.** The test's module told its 45 s
  with the IOP's clock's high word left in, and on an IOP seven minutes up was done at
  once: both its lines came back together, the beat was never late and nothing acted,
  rightly. The emulator's runs had all been in an IOP's first 116 s. Run there on an IOP
  some minutes up it did the same, and with the module put right the test passes there
  again.
- **And the second passed: the write over the vector reaches a real IOP.** The same
  console, the module put right, 45 s taken. Silent when first asked; answering again
  29 s after the module was started, which is 16 s before its starving would have ended
  by itself; `last`: `no beat from the IOP for 20 s while the loader was idle; the IOP
  was started afresh (1)`; `beat_late` back at 0, a new module. No button. So an IOP
  that's busy in a thread comes to its exception vector as written under it, whatever
  its instruction cache holds.
- **`quiet` there: the silence agreed was let be.** 60 s agreed, 30 taken: answering 31 s
  after, the same module (`beat_late` 29,980), nothing acted. The test called it a
  failure, wrongly: the module, itself started by the run before, still said why, as it
  does for as long as it's there, and the test took any `last` for a new start. The test
  now goes by what's said before and after, and by the beat's lateness, and passes in an
  emulator run after another test in the same session, as it was on the console.
- **`iopreset` there: back from a program that started the IOP again.** The module went
  with the IOP's others and the program spun. Answering 25 s after, a new module, `last`:
  `no beat from the IOP for 20 s while a program was running; the IOP was started afresh
  (1)`. No button. That's class F, which before today needed one.
- **`forever` there: back from an IOP taken for an hour.** Answering 25 s after, a new
  module, the same `last` as `starve`'s, no button. Class D's worst, which nothing ended
  by itself.
- **`die` there: back from an exception nothing catches.** Answering 26 s after, a new
  module, the same `last`, no button. So all five of `beat-test`'s cases have passed on
  an SCPH-70011 as in the emulator. Not tried anywhere: an IOP with its interrupts off,
  which this doesn't reach.

**Stage 4, step 2** (2026-12-25):

- **What's watched for.** A step leaves a mark the loader started next keeps: a beat is
  owed. From where that loader has its resident again, 20 s without one and the resident
  acts once more. A beat in time and the mark is put away. The same after a start from
  the ROM, whose mark and count the word carries (a start from the ROM keeps nothing
  else).
- **What's done.** On a console known to start ps2mcp by itself, and with fewer than
  three steps counted: the word is left (`no beat … the console was started again from
  its ROM (2)`), the IOP is made to start as in step 1, and the EE goes to the ROM's
  start, as `reboot` does. **The bay isn't shut down first,** as `reboot` has it: that's
  asked of the IOP, which is the thing not answering. Otherwise the console is left as it
  is, the watching over, and its screen says which: `Not known to start by itself` or
  `after three restarts`.
- **Known to start by itself** is, as designed, a word found at a start that says the
  console came from its ROM, or that says a loader before knew it. So a `reboot` a host
  asks for, once after power on, is the proof. No card is written.
- **The count** came with stage 3 and is now tried: three steps with no host's hello, and
  a fourth silence is waited out; a hello and it counts from none.
- **What isn't covered.** A loader that never gets as far as its resident, waiting on an
  IOP that doesn't come up, is waited on for ever. And the ps2mcp a console's card
  starts has to be one that reads the word for the count to go on from where it was: an
  older one starts from none.
- **Tried, tests first.** `scripts/step-test` in Project Emotion under BIOS 2.00.
  `thrice`, on the ordinary build: four starvings of 45 s with no hello between give three
  starts afresh and the fourth waited out (`last` ending `(3)`, `beat_late` 44,485), and
  a fifth after a hello a start afresh `(1)`. `stays` and `rom` run
  `tests/ps2mcp_step1.elf`, a build whose modules don't load once a step has been taken:
  the first leaves the console saying it isn't known to start by itself, the second,
  after a word and a `reset` that have it know, goes to the ROM's start, both read from
  the IOP's console in the emulator's log. The first try of them failed for a reason
  worth keeping: the 20 s were counted from the last beat, long past, so the resident
  gave up the frame after it had stepped. `last-test` has the second step's word. The
  emulator's console doesn't start ps2mcp from a card, so **coming back from the ROM by
  itself, and the count going on after it, are for a console to show.**
- **`thrice` on an SCPH-70011, the same day:** passed. The first three starvings answered
  26 s after each, the fourth 45 s after, waited out (`last` ending `(3)`, `beat_late`
  44,400); the fifth, after a hello, a start afresh `(1)`.
- **And the start from the ROM, taken by that console itself.** A host's `reboot`, back
  on the card's 1.3.1; the test build put in memory, which found the reboot's word (the
  card's ps2mcp leaves the register alone) and so knew the console starts itself; a module
  that took the IOP for an hour. **Answering 54 s after, on the card's ps2mcp, nobody at
  its button.** The register then read `0x53118140`: no beat, started from its ROM, the
  loader idle, known to start itself, the second step, 20 s. So both steps ran there, the
  ROM's start was reached with the bay not shut down, and the adapter came up after it.
  What a console hasn't shown: the count going on after the ROM, which needs a card's
  ps2mcp that reads the word; and a console left as it is, which is the emulator's only.

**Stage 5, the network** (2026-12-25):

- **What the module looks at,** once a second, where it would give its beat: the bay's
  power and the adapter's revision reading as they did when the module started, and the
  Ethernet driver's own account of its link (netman's, asked as any module may). All
  well, the beat. Not, **another bit in its place** (`0x4000` of the same register): the
  module's threads are run, and its network isn't there.
- **What the resident does with it.** No beat is no beat: at 20 s, or what a host agreed,
  the IOP is made to start afresh, which loads the Ethernet driver again. The word says
  it was the network: `last: the network adapter had no link for 20 s while the loader
  was idle; the IOP was started afresh (1)`.
- **Once, and no further.** An IOP that gives the other bit after a step is one the step
  reached, so the beat owed is let go and nothing more is done: a cable that's out costs
  one start afresh, never a start from the ROM, and the console is as it was when the
  cable comes back. The design had the EE "do the rest"; this is less, on purpose.
- **What it costs.** A program that was running when a cable was out for 20 s is ended,
  where before it would have gone on and been reachable again when the cable came back:
  in the emulator a link that returns is taken up again by the driver with nothing
  done. What's gained is an adapter or a driver that has stopped for good, which only
  the button cured. A host that expects its network to go can agree a silence first.
- **What isn't seen:** a network that's wrong beyond the socket (a switch, an address
  taken by another machine), and a link that's up with nothing passing.
- **The watching begins a little later than it did:** at the first beat, as before, but
  the first beat now waits for the link, which the driver agrees a moment after it's
  loaded. A program that starts the IOP again in that moment isn't noticed; `beat-test`
  now gives the module three seconds, and failed its `iopreset` in an emulator until it
  did.
- **A game's module** has none of it.
- **Tried, tests first.** Project Emotion got `--network-cut <file>`: its adapter's wire
  is out while the file is there. `scripts/link-test pulled`: on the build before, the
  same module answered when the cable was back and said nothing; after, a new one, with
  the `last` above. `brief`, a cable out for a moment: the same module, nothing done,
  before and after.
- **On an SCPH-70011 (2026-12-26), the cable pulled by hand** at the console for about
  40 s and put back: answering after, a new module, `last: the network adapter had no
  link for 20 s while the loader was idle; the IOP was started afresh (1)`. One start
  afresh, no start from the ROM, no button. `beat-test starve` on the same build had
  passed first (back at 27 s), which is the beat getting through with the look at the
  network in it. Then pulled for about 5 s: answering after and saying the same, **which
  doesn't tell the same module from one started again**, since a second start would say
  those words too. So it was done again with something of the module's own to go by: the
  test's module loaded for one second, which left `beat_late` at 388 and the IOP's free
  memory 5,120 bytes less, and the cable pulled for about 5 s once more. Both numbers
  were the same after: **the module was let be.**

## Not in this design

- **A power cycle through the drive's controller,** and **anything outside the console
  that presses its button:** decided against for now. What they'd add is the small loop
  and interrupts off for good.
- **Class H,** a game that never calls the part.
- **A console's memory card mid-write** at a step taken by itself. Step 1 doesn't cut a
  card's power; step 2 goes through the ROM as `reboot` does. Said, and not solved: a host
  that's writing a card should ask for quiet first.
- **The game's side** beyond the word.
