# The tools, and the server's arguments

| Tool | What it does |
|---|---|
| `status` | What the target is, what it can do, what the program on it is doing, and what the console last did by itself (`last`) |
| `guide` | How a piece of work is done from start to end, which a tool's own description doesn't say. One so far: [a game](../src/ps2mcp/guides/game.md) |
| `read_memory`, `write_memory` | Values of 1, 2, 4, 8 or 16 bytes, each with one access of exactly that width: for hardware registers, in the EE's address space or the IOP's |
| `dump_memory` | A block of memory as a hex dump, or saved to a file |
| `measure` | A sequence of reads, writes, delays, waits and readings of the cycle counter, run back to back on the target with no traffic to the host between them. `count` repeats it and says which answers varied |
| `transfer` | Sends a list of packets by DMA to VIF0, VIF1 or the GIF, each with memory set before and read back after: 350 of them in six seconds on a console |
| `run` | Runs an ELF on the EE or a module on the IOP, and waits for it to end or to print a given text: exited, crashed (with the exception), loaded, or still running. `folder` runs it in a folder of its own under the root, with its `host:` files there; `count` repeats it; `quiet` is the seconds it's expected to leave the target not answering, which the target then lets be |
| `output` | What's been printed since last asked |
| `stop`, `reset` | Ends the program; puts the target back as it starts |
| `start_game` | Starts the disc's game with a smaller ps2mcp beside it, and waits for that to answer. From there the memory tools, `controller`, the debugger's tools and `reboot` work while the game plays. If nothing answers from beside the game in the time it waits, the console starts itself again, unless that's turned off ([docs/games.md](games.md)) |
| `hand_over` | Gives the console to another program for good, ps2link on a memory card say, and ends ps2mcp on it. Not a way to run a program: nothing comes back |
| `reboot` | Starts the console again from its ROM, as its reset button nearly does, and ends ps2mcp on it. It comes back only on a console set up to start ps2mcp by itself. Beside a game it's the way back from the game |
| `breakpoint`, `halt`, `resume`, `step` | Holds a program, or a game, at an instruction, or wherever it is; sends it on; steps it an instruction at a time |
| `watchpoint` | Holds a program when it loads from or stores to an address, or only when it's a given value: what touches a variable, or a hardware register |
| `registers`, `set_register` | A held program's registers, read and changed: the general ones, the FPU's, COP0's, VU0's |
| `controller` | Presses buttons and moves sticks on a controller the program finds in a port, whatever is plugged in |
| `screenshot` | The picture being shown, or a rectangle of the GS's memory |
| `display` | The GS's display registers as the program has written them |

The guides are plain text in `src/ps2mcp/guides`, given by the `guide` tool so that every
MCP client has them, and as MCP prompts for the clients that show those. They're not
written for any one agent.

A target says which of these it can do. A console can't save its state, and an emulator can; the
mock can't call code. `status` lists them.

## The server's arguments

| Argument | |
|---|---|
| `--target` | A target's address, `address[:port]`, or `mock`. It has no default: nothing is sent to a console that wasn't named |
| `--root` | The folder programs are run from and the target's `host:` files are served from. Best a folder the project doesn't track, such as its build folder: whatever a program writes to `host:` lands there |
| `--journal` | The journal's file: `~/.local/state/ps2mcp/journal.jsonl` by default, `none` for none |
