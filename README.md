<p align="center"><img src="docs/icon.svg" width="128" height="128" alt="ps2mcp's icon: a console with a spark above it"></p>

# ps2mcp

**A PlayStation 2 that an AI agent can work with: ps2mcp is to an agent what ps2link is to a
developer.** It runs programs on a console and reports how they ended, reads and writes the
hardware's memory and registers, times what the hardware does, and takes pictures of what's on
the screen. It speaks the [Model Context Protocol](https://modelcontextprotocol.io), so any MCP
client can use it.

ps2link assumes a person: eyes on the television, output scrolling by, a finger on the reset
button. An agent has none of those, so ps2mcp gives it what they stood for:

| A developer has | An agent gets |
|---|---|
| Eyes on the television | `screenshot`: the picture, as an image |
| Output scrolling by | `run`: a program's outcome as data: what it printed, how it exited, or the exception and registers it died with |
| A feel for when it's hung | A bound on every wait, and `stop` and `reset` to recover |
| A controller in their hands | `controller`: buttons pressed and sticks moved, on a controller the program finds plugged in |
| A program written for each question | `read_memory`, `write_memory` and `measure`: the hardware asked directly |
| A game in the drive | `start_game`: the game started with ps2mcp beside it, its memory read and written, and the game held, stepped and sent on |
| A notebook | A journal of every request to the hardware and its answer, with the console it came from |

It's meant for two kinds of work: **developing** software for the PS2, and **finding out what
the hardware does** so that it can be written down.

<p align="center"><img src="docs/screen.png" width="640" height="448" alt="A console running ps2mcp: what console it is, its address, the network's modules, how the last program ended, and that it's waiting for the next"></p>
<p align="center"><em>What a console running ps2mcp shows, as its own <code>screenshot</code> tool took it.</em></p>

## What it does

This is version 1.3.1. It has run on two consoles, an SCPH-30001 (BIOS 1.10) and an
unmodified SCPH-70011 (BIOS 2.00), over their network adapters.

- **Runs programs** for the EE or the IOP from the host, with their `host:` files and what
  they print, and says how each ended: its exit code, or the exception and registers.
- **Reads and writes memory and hardware registers** on both processors, in accesses of
  exactly the width asked for, while a program runs or none does.
- **Measures:** a sequence of reads, writes, waits and calls run back to back on the
  console and timed there, with interrupts off if asked.
- **Shows the picture** being displayed, or any rectangle of the GS's memory.
- **Debugs** a program on the EE: breakpoints, watchpoints, steps, registers, a crash held
  to be looked at.
- **Presses a controller's buttons** from the host.
- **Stays beside a game:** the disc's game started with a smaller ps2mcp on its IOP, its
  memory, the controller and the debugger reached while it plays.
- **Gets the console back** from a program that hangs, with `stop` and `reset`; and
  `reboot` starts it again from its ROM, with nobody at its button.

[What works, and what doesn't](docs/status.md) has each of these with its numbers, and the
limits: what still needs the reset button, what a game leaves out, what hasn't been tried.

## Running it

The host's side needs Python 3.11 or later. For the server alone:

```sh
pip install git+https://github.com/ooPo/ps2mcp@v1.3.1
```

**With no console,** the mock target answers the protocol by itself. Give it to an MCP
client by having the client start `ps2mcp --target mock`; for Claude Code:

```sh
claude mcp add ps2mcp -- ps2mcp --target mock
```

**With a console** (a PlayStation 2 with a network adapter, and some way of starting
homebrew on it): put `ps2mcp.elf` and an `IPCONFIG.DAT` holding the console's address
where its programs are kept, start `ps2mcp.elf` there, and name the console to the server:

```sh
claude mcp add ps2mcp -- ps2mcp --target 192.168.0.10 --root /path/to/your/programs
```

Both files are in [a release](https://github.com/ooPo/ps2mcp/releases), or built from this
repository by `scripts/build-console`. [Setting up](docs/setup.md) has the rest: working
from a clone, the mock's games, a memory card's folder, a console that's running ps2link,
and putting a new build on a running console.

## More

| | |
|---|---|
| [What works, and what doesn't](docs/status.md) | Each thing ps2mcp does, as measured on a console, and its limits |
| [Setting up](docs/setup.md) | The host, the mock and a console, step by step |
| [The tools](docs/tools.md) | Every tool an agent is given, and the server's arguments |
| [What a program is handed](docs/contract.md) | The state a program starts from, the same each time, and what's beside it as it runs |
| [The wire protocol](docs/protocol.md) | What the host and a target say to each other: anything that answers it is a target |
| [Beside a game](docs/game-mode.md) | How `start_game` works now, in a page |
| [Games](docs/games.md), [their IOP memory](docs/game-iop.md) | The record of how a game came to be stayed beside, game by game, and what ten games leave free |
| [Failures](docs/failures.md), [supervision](docs/supervision.md) | The ways a console has stopped answering, and how it gets itself back |
| [How it's put together](docs/internals.md) | The parts on the host and on the console, file by file, and the scripts |
| [Testing](docs/testing.md) | The checks, the cases run in an emulator, and what's run on a console before a release |
| [The plan](docs/plan.md) | What was built in which version, and what isn't yet |
| [The changelog](CHANGELOG.md) | Each version's changes |

## Licence

[BSD 3-Clause](LICENSE).
