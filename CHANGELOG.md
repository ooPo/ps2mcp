# Changelog

## 1.1.0

From the first reports of ps2mcp in use. The wire protocol is as in 1.0.0, and either side
works with a 1.0.0 of the other.

- **`run` and `measure` take a `count`**, to repeat a program or a sequence and return every
  answer, with whether they agreed. Where timing comes into it a console doesn't always
  answer the same way twice.
- **`transfer`**, a new tool: a list of packets sent by DMA to VIF0, VIF1 or the GIF, each
  with memory filled before and read back after, and a packet that's never finished reported
  with what was there all the same. It's made of `measure`'s steps, so it needs nothing new
  of a target. 350 packets take six seconds on a console.
- **`run` takes a `folder`** under the server's root, where the program and its `host:` files
  are looked for, so one program's files are kept apart from another's.
- **What a program printed is kept in the journal**, with the `run` or `output` it came from.
- **The SPU2's registers can be reached.** The module on the IOP sets the bus up for them when
  it starts, as a sound library does first. Before, an access to 0x1f900000 was a bus error,
  and a module that made one took the console with it.
- **`run` takes a path on the target's own devices**, such as `mc0:`, and the loader loads
  the memory card's modules for one. A path that isn't there is refused; no program has been
  run from a card yet.
- **`state_test.elf`**, a test program that prints the GIF's, VIFs' and DMA controller's
  registers as a program finds them.
- **Said plainly**: a program left running needs `stop` before the next `run`; what `reset`
  does and doesn't reset; that the server's root is best a folder a project doesn't track; and
  that the console can't yet be handed to another loader.

## 1.0.0

The first release: a PlayStation 2 that an AI agent can develop on and find things out from.
Everything here has run on a SCPH-30001 with a network adapter.

- **The MCP server** (`ps2mcp`), with a mock target for trying it with no console, and a
  journal of every request to the hardware and its answer.
- **The console's side**: `ps2mcp.elf`, started from a memory card with an `IPCONFIG.DAT`
  beside it, or over the network from ps2link. It shows what console it is and what it's
  doing on the television, and `scripts/update-console` puts a new build on it over the link.
- **Programs**: `run` an ELF on the EE or a module on the IOP from the host, with its `host:`
  files and what it prints, and how it ended: its exit code, or the exception and registers
  it died with. `stop` and `reset` take the console back.
- **Memory and measurement**: `read_memory`, `write_memory` and `dump_memory` in the EE's
  address space and the IOP's, hardware registers included, while a program runs or none
  does; `measure` for sequences of accesses timed on the console.
- **The picture**: `screenshot` of what's shown or of any of the GS's memory, and `display`
  for the GS's display registers as a program wrote them.
- **A debugger for the EE**: `breakpoint`, `halt`, `step`, `resume`, a `watchpoint` on an
  address or a value, a crash held where it happened, and `registers` and `set_register` for
  the general registers, the FPU's, COP0's and VU0's.
- **The controller**: `controller` puts a DualShock 2 in a port and presses its buttons.
- **The wire protocol**, version 1.0, in `docs/protocol.md`: what a console, an emulator or
  anything else answers to be a target.

Known limits are in the README, under "What it can't do".
