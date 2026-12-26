# Setting up: the host, the mock, and a console

## With no console

```sh
git clone https://github.com/ooPo/ps2mcp
cd ps2mcp
python3 -m venv .venv
.venv/bin/pip install -e '.[dev]'
.venv/bin/pytest
```

That's the repository, to build the console's side from and to change. Before a change is
committed, `scripts/check` runs what it should pass: ruff's rules and layout for the Python,
clang-format's for the C, the tests, the network piece against Linux's own TCP, and the
console's build. `scripts/check --quick` is the part that takes seconds. None of it needs a
console, and a stage whose tools aren't installed is skipped and said to be. For the server alone,
`pip install git+https://github.com/ooPo/ps2mcp@v1.3.1` puts `ps2mcp` in whatever
environment it's run in (Python 3.11 or later).

The mock target answers the protocol with no console behind it. It can be beside a game
too: `start_game` takes it away for a second and brings back what a console is there, with
less it can do, a game that goes round to halt and set breakpoints in, and `reboot` as the
way back. A path with `crash` in it is a game that dies as it starts and is held, one with
`never` a game nothing comes back from, and one with `missing` a program that isn't there. To give it to an MCP client,
have the client start `.venv/bin/ps2mcp --target mock`. For Claude Code:

```sh
claude mcp add ps2mcp -- "$PWD/.venv/bin/ps2mcp" --target mock --root "$PWD"
```

## With a console

A PlayStation 2 with a network adapter, and some way of starting homebrew on it.

```sh
scripts/build-console        # needs Docker
```

builds these into `build/console`; [a release](https://github.com/ooPo/ps2mcp/releases) has
them already built, in one archive. The
first two are all the console needs:

| File | |
|---|---|
| `ps2mcp.elf` | ps2mcp, with the network's modules inside it |
| `IPCONFIG.DAT` | The console's address, netmask and gateway, as one line of text: `192.168.0.10 255.255.255.0 192.168.0.1`. Change it to the console's own |
| `icon.sys`, `ps2mcp.icn` | Only for a folder of ps2mcp's own at the top of a memory card: with these beside the other two, the console's browser shows the folder as ps2mcp, with its icon, where it would say the data is corrupted |

Put the two together where the console's programs are kept (a folder on a memory card, a USB
drive) and start `ps2mcp.elf` as any other program is started there. The television shows
[ps2mcp's screen](screen.png), with the address the console is listening on and where it had it from. An
`IPCONFIG.DAT` that ps2link already uses, in `mc0:/SYS-CONF`, is found too if there's none
beside the program, and it's the same format.

Then give the console to an MCP client:

```sh
claude mcp add ps2mcp -- "$PWD/.venv/bin/ps2mcp" --target 192.168.0.10 --root "$PWD/build/console/tests"
```

and the agent can be asked to run `hello_ee.elf`, one of the test programs built into
`build/console/tests`.

A console that's running ps2link can be given ps2mcp over the network instead, with nothing
copied to it: `scripts/start-from-ps2link <address>` sends `ps2mcp.elf` to ps2link, which it
takes the place of, at the address the console already has. And `scripts/update-console
<address>` puts a new build on a console that's already running ps2mcp, without a reset; that
one lasts until the console is next switched off.

The build uses PS2SDK in the pinned `ps2dev/ps2dev` Docker image (`scripts/ps2dev` runs a
command in it).

The server's arguments are in [tools.md](tools.md).
