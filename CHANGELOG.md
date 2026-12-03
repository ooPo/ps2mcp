# Changelog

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
