# What a program is handed

**State, 2026-12-26, not released yet.** What ps2mcp promises a program it starts with
`run`: the state it begins from, what is beside it while it runs, and what isn't promised.
`scripts/console-test`'s case `repeat` is the test of the first part. Shown in Project Emotion's emulator
and on an SCPH-70011.

This is for a program whose answers are kept and compared: a probe. It doesn't cover a
game (`start_game`), which is started the way the console's own browser would start it.

## The same start, whatever ran before

A program is started by the kernel's ExecPS2, which starts the GS, the GIF, VIF1 and the
DMA controller afresh. Just before the program's first instruction ps2mcp puts right what
that leaves as the program before had it:

| What | Given as |
|---|---|
| VIF0's rows and columns (R0 to R3, C0 to C3) | 0. VIF0's own reset doesn't touch them, and a console switched on has noise there |
| The counts of DMA channels 0, 1, 3, 4, 8 and 9 (Dn_QWC) | 0. They too are noise at first, and are kept from program to program |
| The FPU's control register (FCR31) | As a reset leaves it: no flags, no sticky flags |

With those, 91 registers read as a program starts are the same after a reset, after a
program that left marks in all it could, after a reset again, and after the reading
program itself: the GIF's, both VIFs', the DMA controller's and six channels', timers 0
to 3's modes, the interrupt mask, IPU_CTRL and FCR31. `scripts/console-test <address> repeat` runs
those four and says what differs; `state_test.elf` is the reading program and
`dirt_test.elf` the one that leaves marks.

Two of Project Emotion's probes for the GIF and VIF1, each run twice on the console with
`dirt_test.elf` between, printed the same both times.

## What moves by itself, and isn't promised

- **GIF_CNT** reads differently at every start, on the console and in the emulator.
- **Which field the picture is in** (GS_CSR's FIELD): a program starts when it's loaded.
- **The timers' counts, and COP0's Count.**
- **COP0's Cause** keeps bits from earlier exceptions: a `reset` isn't the console
  switched on.
- **The EE's memory outside the program** is whatever was there. The program's own
  sections are loaded, and its `.bss` is its own start-up's to clear.
- **The GS's memory and drawing registers** are as the loader's screen left them: the
  screen is drawn the same way each time, and its words differ.
- **The IOP's memory** has ps2mcp's modules in it, and whatever earlier programs loaded
  and left. `reset` starts the IOP afresh.
- **The IOP's hardware** is as the last program left it: nothing of it is cleared before
  a program. Seen with SPU2 on an SCPH-70011, whose status flags at rest read differently
  after one probe than after another. A probe of the IOP's hardware sets what it depends
  on itself.

## What is beside a program

- **On the EE, at 0x01a00000 and up:** the loader's code and data. A program that reaches
  there (a heap past about 25 MB) writes over it.
- **A handler on the vertical blank's interrupt** (INTC 2, start of blank), and a thread
  of the highest priority that sleeps until the handler wakes it. The handler looks at one
  register, and answers what a host asks of the EE's memory. A program that turns that
  interrupt off (`DisableIntc`) isn't heard until it turns it on again: `stop` times out,
  and `reset` gets the console back by way of its ROM. One that needs it off for a
  measurement leaves it as it was found.
- **The kernel's exception handlers** for the exceptions a program dies of, pointing at
  the loader. A program that installs its own has them, and the loader takes them back
  when the program is stopped.
- **One page of the TLB marked invalid**, the GS's registers at 0x12000000: the loader
  takes the miss, does the access itself, and notes what was written of the display. A
  program that takes the TLB misses itself gets those too.
- **The program's Exit**, replaced by a jump to the loader, so that a program that ends
  comes back.
- **What's printed** goes to the host through 4 KB held on the IOP. A thread that prints
  faster than it's sent waits for room, up to a second; printed from an interrupt, or with
  interrupts off, what doesn't fit is lost and the host is told how much.
- **On the IOP:** the network's modules, ps2mcp's own, and the ROM's two for the memory
  card. ps2mcp's has a thread that serves the host, and one that wakes once a second
  and does nothing unless a host has asked the console to watch itself
  ([supervision.md](supervision.md)), which the MCP server does and a script's session
  says not to.
- **In the SIF's flags** (SMFLG, 0x1000F230 from the EE): the bits ps2mcp's module uses to
  ask the EE for something. None is set while nothing is asked (a program watching the
  register for three seconds saw the SIF's own bits and no others). With the watching
  asked for, one more bit goes on and off once a second.
- **The DMA controller's stall address** (D_STADR) is cleared by the loader as it starts,
  and written by it only as it restarts the console.

## What ps2mcp doesn't do to a program

It doesn't change a register the program is using, move its memory, or take time from it
other than at the vertical blank and when a host asks for something. A host that asks for
nothing while a program runs leaves it the blank's handler and nothing else.
