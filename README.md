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

The console's side has begun, and its first part has run on a PlayStation 2 (a
SCPH-30001, over its network adapter):

- `ps2mcp.irx`, a module resident on the IOP that answers the protocol over TCP: so far HELLO,
  PING, and memory in the IOP's address space, a megabyte a second. An access that faults (a
  bus error, an address error) is caught and answered with FAULT in 3 ms, and the console
  carries on. All run on the console.
- `ps2mcp.elf`, the loader: it restarts the IOP, loads the network's modules and `ps2mcp.irx`
  from inside itself, and shows the address it's listening on. The address is its arguments,
  or `IPCONFIG.DAT`'s, looked for beside the loader and then in `mc0:/SYS-CONF` as ps2link
  does (reading the file isn't yet run).
- `scripts/start-from-ps2link <address>` sends the loader to a console running ps2link and
  starts it at the address the console already has.

The loader also watches a heartbeat the module keeps, to start the IOP again if it stops. That
doesn't work for an IOP that has died of an exception: restarting the IOP is a message to the
IOP, and the one time it was needed the loader got as far as saying it was starting the IOP
again and no further. What saves a walk to the console is not dying, which is what catching
faults is for.

Running programs, the EE's side, sequences and the picture are to come. See
[the plan](#the-plan).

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
`ps2dev/ps2dev` Docker image (`scripts/ps2dev` runs a command in it).

## The tools

| Tool | What it does |
|---|---|
| `status` | What the target is, what it can do, and what the program on it is doing |
| `read_memory`, `write_memory` | Values of 1, 2, 4, 8 or 16 bytes, each with one access of exactly that width: for hardware registers, in the EE's address space or the IOP's |
| `dump_memory` | A block of memory as a hex dump, or saved to a file |
| `measure` | A sequence of reads, writes, delays, waits and readings of the cycle counter, run back to back on the target with no traffic to the host between them |
| `run` | Runs an ELF and waits for it: exited, crashed (with the exception) or still running |
| `output` | What's been printed since last asked |
| `stop`, `reset` | Ends the program; puts the target back as it starts |
| `screenshot` | The picture being shown |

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
