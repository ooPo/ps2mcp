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

Not yet:

- **An emulator as a target in public.** The protocol has carried one since 1.0 and an emulator
  now answers it, so what a console does is set beside what the emulator does with the same
  tools. What's to come is saying in the protocol how such a target keeps time.
- **A state for the GS and VIF0** that's the same before every run.
- **Memory cards and discs** behind a switch that's off by default, and hardware notes
  served beside the tools.
- **More of a game.** The picture and a sequence beside one; a game's own network kept
  beside ps2mcp's, by one Ethernet driver for both; and more discs on more consoles.
- **More consoles.** Reports of other models are welcome: `status` says what a console is.
