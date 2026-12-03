# ps2mcp

**A PlayStation 2 that an AI agent can work with.** ps2mcp is to an agent what ps2link is to a
developer at a terminal: the way to run programs on a console, and to see and change what the
hardware is doing. It speaks the [Model Context Protocol](https://modelcontextprotocol.io), so
any MCP client can use it.

ps2link assumes a person: eyes on the television, output scrolling by, a finger on the reset
button. An agent has none of those, so ps2mcp gives it what they stood for:

| A developer has | An agent gets |
|---|---|
| Eyes on the television | `screenshot`: the picture, as an image |
| Output scrolling by | `run`: a program's outcome as data: what it printed, how it exited, or the exception and registers it died with |
| A feel for when it's hung | A bound on every wait, and `stop` and `reset` to recover |
| A program written for each question | `read_memory`, `write_memory` and `measure`: the hardware asked directly |
| A notebook | A journal of every request to the hardware and its answer, with the console it came from |

It's meant for two kinds of work: **developing** software for the PS2, and **finding out what
the hardware does** so that it can be written down.

## Status

Early. What exists is the host's side and the protocol:

- [The wire protocol](docs/protocol.md) between the host and a target, version 0.1, a draft.
- The MCP server, with the tools below.
- A mock target, which answers the protocol with no console behind it.

The console's side replaces ps2link for the part that's written, and that part has run on a
PlayStation 2 (a SCPH-30001, over its network adapter):

- `ps2mcp.irx`, a module resident on the IOP, answers the protocol over TCP:
  - memory in the IOP's address space, a megabyte a second, with an access that faults (a bus
    error, an address error) caught and answered with FAULT in 3 ms;
  - `host:` files for any program on the console, fetched from the host over the link;
  - everything printed to the console, sent to the host;
  - modules for the IOP loaded from the host and started: 20 ms for a small one;
  - programs for the EE: a small ELF loaded from the host and printing in a quarter of a second;
  - a program's end: its exit code, or the exception it died of with its registers, and the
    console ready for the next program 0.4 s after the last was asked for. 300 were run one
    after another;
  - memory in the EE's address space, the kernel's addresses and the hardware's registers
    included, in accesses of 1 to 16 bytes exactly, while a program runs or none does: 17 ms
    an access, half a megabyte a second, and an access that faults answered with FAULT;
  - `measure`: a sequence of reads, writes, delays, waits and calls run on the EE back to
    back, timed by its cycle counter, with interrupts off if asked, beside a running program
    or none, at a cost of 61 cycles a step; or on the IOP, timed by its system clock;
  - `screenshot`: what's being shown, or any rectangle of the GS's memory, read back as a
    picture of one moment: 640 by 448 in 2.4 s;
  - `display`: what the program has written to the GS's display registers, which can't be
    read from the GS. The loader makes their page of memory trap and follows each write;
  - `stop`, which takes the EE back from a program that's spinning or asleep in 0.1 s, and
    `reset`, which starts the console's side afresh, IOP and all, in 6 s.
- `ps2mcp.elf`, the loader, restarts the IOP, loads the network's modules and `ps2mcp.irx` from
  inside itself, shows the address it's listening on, and then stays, high in memory, to load
  the programs the module passes it and to take the EE back when one ends, crashes or is
  stopped (`console/ee/loader.c` says how). The address is its arguments, or `IPCONFIG.DAT`'s, looked
  for beside the loader and then in `mc0:/SYS-CONF` as ps2link does (reading the file isn't
  yet run on a console).
- `scripts/start-from-ps2link <address>` sends the loader to a console running ps2link and
  starts it at the address the console already has.
- `scripts/update-console <address>` puts a newly built loader and module on a console that's
  already running ps2mcp, over the link, in about five seconds.

What still needs the console's reset button: a program that resets the IOP, which takes
`ps2mcp.irx` with it (as it takes ps2link); one that keeps interrupts off and never ends, or
writes over the loader at the top of memory (0x01a00000 and up); and an IOP that dies of an
exception outside a caught access, which the EE can't restart.

What's next is in [the plan](#the-plan).

## Trying it

```sh
python3 -m venv .venv
.venv/bin/pip install -e '.[dev]'
.venv/bin/pytest
```

To give an MCP client the mock target, have it start `.venv/bin/ps2mcp --target mock`. For
Claude Code:

```sh
claude mcp add ps2mcp -- "$PWD/.venv/bin/ps2mcp" --target mock --root "$PWD"
```

`--target` is a target's address, `address[:port]`, or `mock`. It has no default: nothing is
sent to a console that wasn't named. `--root` is the folder programs are run from and the
target's `host:` files are served from. `--journal` is the journal's file
(`~/.local/state/ps2mcp/journal.jsonl` by default, `none` for none).

## Building the console's side

```sh
scripts/build-console
```

builds `build/console/ps2mcp.elf` and `ps2mcp.irx` with PS2SDK, in the pinned
`ps2dev/ps2dev` Docker image (`scripts/ps2dev` runs a command in it), and the test programs
into `build/console/tests`.

The loader can be tried in an emulator before a console: it found a write through a null
pointer that a PS2 showed only as a TLB exception on its screen.

## The tools

| Tool | What it does |
|---|---|
| `status` | What the target is, what it can do, and what the program on it is doing |
| `read_memory`, `write_memory` | Values of 1, 2, 4, 8 or 16 bytes, each with one access of exactly that width: for hardware registers, in the EE's address space or the IOP's |
| `dump_memory` | A block of memory as a hex dump, or saved to a file |
| `measure` | A sequence of reads, writes, delays, waits and readings of the cycle counter, run back to back on the target with no traffic to the host between them |
| `run` | Runs an ELF on the EE or a module on the IOP, and waits for it to end or to print a given text: exited, crashed (with the exception), loaded, or still running |
| `output` | What's been printed since last asked |
| `stop`, `reset` | Ends the program; puts the target back as it starts |
| `screenshot` | The picture being shown, or a rectangle of the GS's memory |
| `display` | The GS's display registers as the program has written them |

A target says which of these it can do. A console can't save its state, and an emulator can; the
mock can't call code. `status` lists them.

## How it's put together

```
  MCP client  <--MCP, stdio-->  ps2mcp (Python, on the host)  <--the wire protocol, TCP-->  a target
  (an agent)                    tools, files, journal                                     console, emulator or mock
```

Anything that answers the wire protocol is a target, so the host has one way of talking to all
of them:

- **A console**, running the resident stubs (begun, in `console/`).
- **An emulator** with the protocol built in as a debug server, or running the console's stubs
  as a guest.
- **The mock** (`src/ps2mcp/mock.py`), for building the host's side and trying clients.

| File | What it is |
|---|---|
| `src/ps2mcp/protocol.py` | The protocol's numbers and framing |
| `src/ps2mcp/session.py` | The host's end of a link: requests, events, the journal |
| `src/ps2mcp/hostfiles.py` | The target's `host:` files, kept inside one folder |
| `src/ps2mcp/sequence.py` | `measure`'s steps, to bytes and back |
| `src/ps2mcp/server.py` | The MCP server and its tools |
| `src/ps2mcp/mock.py` | The mock target |
| `console/protocol.h` | The protocol's numbers, for C |
| `console/iop/ps2mcp.c` | The module resident on the IOP |
| `console/ee/loader.c` | The loader |
| `console/tests/` | Two small programs to try `run` with |
| `scripts/build-console`, `scripts/ps2dev` | Build the console's side in the pinned toolchain image |
| `scripts/start-from-ps2link` | Starts ps2mcp on a console running ps2link |
| `scripts/update-console` | Puts a new build on a console already running ps2mcp |

## The plan

1. **The protocol and the host's side, against a mock.** Here.
2. **An emulator as a target**, so the tools work end to end on real PS2 code with no hardware.
3. **The console's side**: a loader started from a memory card or USB, and a module resident on
   the IOP with the network: programs run with their outcomes and crashes reported, `host:`
   files and console output as programs written for ps2link expect them.
4. **A stub resident on the EE**: memory and registers reached while a program runs, sequences,
   code called, the picture read back from the GS.
5. **A debugger** (halting, stepping, breakpoints), **the controller** pressed from the host,
   memory cards and discs behind a switch that's off by default, and hardware notes served
   beside the tools.

## Licence

[BSD 3-Clause](LICENSE).
