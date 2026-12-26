"""The MCP server: a target's abilities as tools an AI agent can call.

usage: ps2mcp --target <address[:port] | mock> [--root <folder>] [--journal <file>]

--target is the console's or emulator's address, or `mock` for the built-in mock target, which
needs no hardware. There's no default, so nothing is sent to a console that wasn't named.
--root is the folder the target's host: files are served from, and where programs to run are
looked for (the current folder by default). --journal is where each request to the hardware
and its answer are appended, a line of JSON each (by default
~/.local/state/ps2mcp/journal.jsonl; `none` for no journal).
"""

import argparse
import asyncio
import contextlib
import functools
import os
import pathlib
import struct
import zlib
from typing import Any

from mcp.server.mcpserver import Image, MCPServer
from mcp.server.mcpserver.exceptions import ToolError

from . import __version__
from . import protocol as p
from .sequence import hexadecimal, number
from .session import Session

INSTRUCTIONS = """\
ps2mcp gives you a PlayStation 2 (or an emulator of one, or a mock) to work with: its memory
and hardware registers, programs run on it with their outcome returned, sequences of register
accesses run back to back for measuring what the hardware does, its picture, a debugger for
the programs it runs, and a controller whose buttons you press.

Call `status` first: it says what the target is and which abilities it has. Addresses and
values may be given as numbers or as text such as "0x10003000". Programs and host: files are
relative to the server's root folder. Every request that reaches the hardware is appended to a
journal with the target's identity, so a finding can be traced to the console it came from.

`guide` has how a piece of work is done from start to end, which the tools' own
descriptions don't say: read `guide("game")` before starting a game with `start_game`.
"""

# The guides: a piece of work from start to end, each a file of this package, given by the
# `guide` tool, which every client can call, and as a prompt, for the clients that show those.
GUIDES = {
    "game": "Starting a disc's game with ps2mcp beside it, looking at it while it plays, holding it, a crash, and getting the console back",
}


def guide_text(topic):
    return (pathlib.Path(__file__).parent / "guides" / f"{topic}.md").read_text()


server = MCPServer("ps2mcp", instructions=INSTRUCTIONS, version=__version__)
session: Session | None = None

SPACES = {"ee": p.Space.EE, "iop": p.Space.IOP}
MAX_VALUES = 4096
MAX_DUMP = 4096
MAX_COUNT = 1000


def configure(target, root=".", journal=None):
    global session
    session = Session(target, root, journal)
    session.watches = True  # an agent's console gets itself back; a script's is left still
    return session


@contextlib.contextmanager
def explained(what):
    """Turns a target's refusal into words an agent can act on."""
    try:
        yield
    except p.TargetError as error:
        reasons = {
            p.Status.UNSUPPORTED: "this target can't do that (see `status` for what it can)",
            p.Status.BAD_ADDRESS: "nothing answers at that address, or it's misaligned for the width",
            p.Status.BUSY: "a program is running; `stop` it first, or `reset` if the target can't stop one",
            p.Status.NOT_FOUND: "the target found no such file (a host: file is looked for under the server's root)",
            p.Status.TIMEOUT: "the target gave up waiting",
            p.Status.FAULT: "the access raised an exception on the target",
        }
        if error.status == p.Status.TIMEOUT and what in ("stop", "run"):
            reasons[error.status] = (
                "the target's EE isn't answering; `reset` starts it afresh, and if that doesn't "
                "bring it back (a program that took the kernel's exception vectors, or keeps "
                "interrupts off) the console's own reset button is needed"
            )
        if error.status == p.Status.TIMEOUT and what in ("reset", "reboot"):
            reasons[error.status] = (
                "the target's EE can't be asked, and what the IOP wrote over its exception vectors "
                "wasn't reached in two seconds (a program in a small loop, or with interrupts off): "
                "the console needs its reset button. ps2mcp's module on the IOP is still answering, "
                "and the console may yet start itself again if the EE comes to what was written"
            )
        if error.status == p.Status.NOT_FOUND and what == "start_game":
            reasons[error.status] = (
                "the target found no such program: a game's is on a device of the target's own, "
                'such as "cdrom0:\\SLUS_123.45;1", or left empty for the one the disc names'
            )
        if error.status == p.Status.BAD_REQUEST and what in ("resume", "step", "registers", "set_register", "halt"):
            reasons[error.status] = (
                "no program is held (or, for `halt`, running): `run` one with a breakpoint set, or with `hold`"
            )
        raise ValueError(f"{what}: {reasons.get(error.status, error)}") from None


def tool(function):
    """Registers a tool whose refusals reach the agent in words. The SDK keeps the text of
    any other exception to itself, as a crash."""

    @functools.wraps(function)
    async def told(*arguments, **named):
        try:
            return await function(*arguments, **named)
        except (ValueError, ConnectionError, TimeoutError, PermissionError) as error:
            if isinstance(error, PermissionError):
                error = f"{error} is outside the server's root"
            elif not isinstance(error, ValueError) and session.quiet:
                # A silence someone said to expect isn't a target that's gone
                error = f"quiet, as agreed, for {session.quiet:g} s more ({error})"
            raise ToolError(str(error)) from None
        except p.TargetError as error:
            raise ToolError(f"the target answered {error}") from None

    return server.tool()(told)


def space_of(name):
    try:
        return SPACES[name.lower()]
    except KeyError:
        raise ValueError('space is "ee" or "iop"') from None


def png(width, height, rgba):
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    rows = b"".join(b"\0" + rgba[y * width * 4 : (y + 1) * width * 4] for y in range(height))
    header = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(rows))
            + chunk(b"IEND", b""))  # fmt: skip


def hexdump(address, data):
    lines = []
    for offset in range(0, len(data), 16):
        row = data[offset : offset + 16]
        text = "".join(chr(b) if 32 <= b < 127 else "." for b in row)
        lines.append(f"{address + offset:08x}  {row.hex(' '):<47}  {text}")
    return "\n".join(lines)


@server.tool()
async def guide(topic: str = "") -> str:
    """How a piece of work is done with ps2mcp from start to end: the order to do things
    in, what to look for between them, what goes wrong and what it means. The tools'
    descriptions say what each does; a guide says how they go together. With no topic it
    lists them. Read the one for what you're about to do before you begin it."""
    if not topic:
        return "\n".join(f"{name}: {about}" for name, about in GUIDES.items())
    if topic not in GUIDES:
        raise ToolError(f"guide: no topic {topic!r}; the topics are {', '.join(GUIDES)}")
    return guide_text(topic)


@server.prompt(name="game", title="Debug a game", description=GUIDES["game"])
def game_prompt() -> str:
    return guide_text("game")


@tool
async def status() -> dict[str, Any]:
    """What the target is (a console, an emulator or the mock, with its identity), what it can
    do, and what the program on it is doing. Connects if the link is down. Call this first.

    `last` is what the target last did by itself, if it says: a console that started itself
    again gives why and how, until it's next reset. `quiet` is the seconds left of a silence
    agreed with `run`."""
    await session.ensure()
    if session.program.get("state") == "held" and "held" not in session.program:
        # Held while nobody was asking (a game's crash, say): where and why is asked for now
        with contextlib.suppress(p.TargetError, TimeoutError):
            session.program = dict(session.program, held=await session.held())
    return {
        "target": session.target,
        "kind": session.kind,
        "protocol": "%d.%d" % session.version,
        "identity": session.identity,
        "capabilities": [c.name.lower() for c in p.Cap if c in session.capabilities],
        "program": session.program,
        "last": session.identity.get("last"),
        "quiet": session.quiet,
        "root": str(session.files.root),
        "journal": str(session.journal) if session.journal else None,
    }


@tool
async def read_memory(address: int | str, count: int = 1, width: int = 4, space: str = "ee") -> dict[str, Any]:
    """Reads `count` values of `width` bytes (1, 2, 4, 8 or 16) starting at `address`, each
    with one access of exactly that width, in ascending order. This is the way to read a
    hardware register, where the width of the access matters. `space` is "ee" or "iop".
    For a block of plain memory use `dump_memory`."""
    start, where = number(address), space_of(space)
    if not 1 <= count <= MAX_VALUES:
        raise ValueError(f"count is 1 to {MAX_VALUES}")
    with explained("read_memory"):
        data = await session.read(where, start, width, count)
    values = [hexadecimal(int.from_bytes(data[i : i + width], "little"), width)
              for i in range(0, len(data), width)]  # fmt: skip
    result = {"address": hexadecimal(start, 4), "width": width, "space": space, "values": values}
    session.record("read_memory", {k: result[k] for k in ("address", "width", "space")}
                   | {"count": count}, values)  # fmt: skip
    return result


@tool
async def write_memory(address: int | str, values: list[int | str], width: int = 4, space: str = "ee") -> str:
    """Writes values of `width` bytes (1, 2, 4, 8 or 16) starting at `address`, each with one
    access of exactly that width, in ascending order: the way to write a hardware register.
    `space` is "ee" or "iop"."""
    start, where = number(address), space_of(space)
    if width not in p.WIDTHS or not 1 <= len(values) <= MAX_VALUES:
        raise ValueError(f"width is one of {p.WIDTHS}, and there are 1 to {MAX_VALUES} values")
    mask = (1 << (8 * width)) - 1
    written = [number(v) & mask for v in values]
    with explained("write_memory"):
        await session.write(where, start, width, b"".join(v.to_bytes(width, "little") for v in written))
    session.record(
        "write_memory",
        {"address": hexadecimal(start, 4), "width": width, "space": space,
         "values": [hexadecimal(v, width) for v in written]},
        "ok",
    )  # fmt: skip
    return f"wrote {len(written)} value(s) of {width} byte(s) at {hexadecimal(start, 4)}"


@tool
async def dump_memory(address: int | str, length: int = 256, space: str = "ee", save_to: str | None = None) -> str:
    """Reads a block of plain memory as bytes. Returns a hex dump of up to 4096 bytes; with
    `save_to`, a file name under the server's root, any length is written there as raw bytes
    instead and only a summary is returned. Not for hardware registers: use `read_memory`."""
    start, where = number(address), space_of(space)
    if length < 1 or (save_to is None and length > MAX_DUMP):
        raise ValueError(f"length is 1 to {MAX_DUMP}, or any length with save_to")
    with explained("dump_memory"):
        data = await session.read(where, start, 0, length)
    if save_to is None:
        return hexdump(start, data)
    path = session.files.path(save_to)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)
    return f"{len(data)} bytes from {hexadecimal(start, 4)} written to {path}"


@tool
async def measure(
    steps: list[dict[str, Any]], interrupts_off: bool = False, note: str = "", processor: str = "ee",
    count: int = 1,
) -> dict[str, Any]:  # fmt: skip
    """Runs a sequence of steps on the target back to back, with no traffic to the host
    between them, and returns each step's result in order. Use it when the order and timing
    of register accesses matter, as when finding out what the hardware does.

    Steps (addresses and values as numbers or "0x..." text; width 1, 2, 4, 8 or 16, default 4;
    any step that gives a result may carry a "label"):
      {"op": "read", "address": A, "width": W}                  the value read
      {"op": "write", "address": A, "width": W, "value": V}
      {"op": "delay", "cycles": N}                              waits at least N CPU cycles
      {"op": "time"}                                            the CPU's cycle counter, 32 bits
      {"op": "wait", "address": A, "width": W, "mask": M, "value": V, "timeout": N}
           reads until (value read & M) == V; the cycles waited, or the sequence ends in TIMEOUT
      {"op": "repeat", "count": N, "steps": [...]}              up to three deep
      {"op": "call", "address": A}                              calls code at A; what it returned

    `processor` is "ee" or "iop": which runs the steps, and in whose address space. On the
    IOP widths go up to 4, and the clock that `time`, `delay` and a wait's timeout count in
    is a console's 36.864 MHz system clock, which is the IOP's own.

    `interrupts_off` runs it with interrupts disabled. `note` says what the measurement is
    for, and is kept with it in the journal. If a step fails, the results up to it are still
    returned, with `failed` saying why.

    Hardware doesn't always answer the same way twice where timing comes into it. `count`
    runs the whole sequence that many times, one request each, and returns every answer as
    `runs`, with `agreed` saying whether they were all the same and `varied` which results,
    counted from 0, weren't. A `time` step's result varies as a matter of course."""
    if not 1 <= count <= MAX_COUNT:
        raise ValueError(f"measure: count is from 1 to {MAX_COUNT}")
    runs = []
    for _ in range(count):
        try:
            with explained("measure"):
                results, done, failure = await session.measure(steps, interrupts_off, processor=space_of(processor))
        except (KeyError, TypeError) as error:
            raise ValueError(f"measure: a step is missing or has a bad {error}") from None
        result: dict[str, Any] = {"steps_done": done, "results": results}
        if failure is not None:
            result["failed"] = str(failure)
        runs.append(result)
    asked = {"steps": steps, "interrupts_off": interrupts_off, "processor": processor.lower()}
    if count > 1:
        asked["count"] = count
        longest = max(len(run["results"]) for run in runs)
        varied = [
            i for i in range(longest)
            if any(run["results"][i : i + 1] != runs[0]["results"][i : i + 1] for run in runs)
        ]  # fmt: skip
        result = {"runs": runs, "agreed": all(run == runs[0] for run in runs), "varied": varied}
    session.record("measure", asked, result, note)
    return result


# The EE's DMA channels that take a packet from memory, and what's at the far end of each.
CHANNELS = {
    "vif0": {"dma": 0x10008000, "stat": 0x10003800, "reset": (0x10003810, 1), "busy": 0x3},
    "vif1": {"dma": 0x10009000, "stat": 0x10003C00, "reset": (0x10003C10, 1), "busy": 0x3},
    "gif": {"dma": 0x1000A000, "stat": 0x10003020, "reset": (0x10003000, 1), "busy": 0xC00},
}
MAX_PACKETS = 4096


def quadwords(words, what):
    """32-bit words, four to a quadword, as the 128-bit values a sequence writes."""
    words = [number(word) & 0xFFFFFFFF for word in words]
    if not words or len(words) % 4:
        raise ValueError(f"transfer: {what} is whole quadwords, four 32-bit words each")
    return [sum(word << (32 * i) for i, word in enumerate(words[at : at + 4])) for at in range(0, len(words), 4)]


@tool
async def transfer(
    channel: str, packets: list[list[int | str]], read: list[dict[str, Any]] = [],
    fill: list[dict[str, Any]] = [], before: list[dict[str, Any]] = [], reset: bool = True,
    buffer: int | str = 0x00200000, timeout: int | str = 10_000_000, count: int = 1,
    note: str = "",
) -> dict[str, Any]:  # fmt: skip
    """Sends packets by DMA to VIF0, VIF1 or the GIF, one at a time, and returns memory read
    back after each: for finding out what a packet does, across hundreds that differ in one
    number. It's built of `measure`'s steps, one sequence a packet, so nothing of the link
    comes between a packet's start and its results.

    `channel` is "vif0", "vif1" or "gif". Each of `packets` is a list of 32-bit words, four to
    a quadword, sent from memory in the channel's normal mode (no chain). For each packet,
    in this order:
      1. `fill`: blocks of memory set to a known pattern, each {"address": A, "quadwords": N,
         "words": [w0, w1, w2, w3]}, so that a write that didn't happen doesn't look like one
         that did. A VU's data memory is 0x11004000 (VU0) or 0x1100c000 (VU1).
      2. the far end is reset (VIF's FBRST or the GIF's CTRL, bit 0), unless `reset` is false.
         A VIF's CYCLE, MODE, MASK, ROW and COL survive that: set them in the packet.
      3. `before`: writes, each {"address": A, "width": W, "value": V}, as `measure`'s.
      4. the packet is put at `buffer`, the channel started, and the channel and then the
         far end waited for, up to `timeout` cycles each.
      5. `read`: blocks to return, each {"address": A, "quadwords": N}.

    Returns `packets`, one entry for each: `channel_waited` and `idle_waited` in cycles,
    `stat` (the VIF's or GIF's STAT after), and `read`, the blocks as 128-bit values. A packet
    the far end never finished has `failed`, and its `stat` and `read` all the same. A VU's
    code memory isn't touched between packets: one upload serves many.

    `buffer` is where packets are put, in the EE's memory: with a program running, somewhere
    it doesn't use. `count` does the whole list that many times and returns each as `runs`,
    with `agreed` saying whether every `stat` and `read` was the same each time; the waits,
    being times, aren't compared."""
    end = CHANNELS.get(channel.lower())
    if end is None:
        raise ValueError(f"transfer: channel is one of {list(CHANNELS)}")
    if not 1 <= count <= MAX_COUNT or not 1 <= len(packets) <= MAX_PACKETS:
        raise ValueError(f"transfer: 1 to {MAX_PACKETS} packets, and a count from 1 to {MAX_COUNT}")
    at = number(buffer) & 0x1FFFFFF0
    try:
        first = []
        for block in fill:
            (pattern,) = quadwords(block["words"], "a fill's words")
            first += [
                {"op": "write", "address": number(block["address"]) + 16 * i, "width": 16, "value": pattern}
                for i in range(number(block["quadwords"]))
            ]  # fmt: skip
        if reset:
            first.append({"op": "write", "address": end["reset"][0], "value": end["reset"][1]})
        first += [dict(step, op="write") for step in before]
        after = [{"op": "read", "address": end["stat"], "label": "stat"}]
        for block in read:
            after += [
                {"op": "read", "address": number(block["address"]) + 16 * i, "width": 16}
                for i in range(number(block["quadwords"]))
            ]
    except (KeyError, TypeError) as error:
        raise ValueError(f"transfer: a block or a write is missing or has a bad {error}") from None
    sequences = []
    for packet in packets:
        data = quadwords(packet, "a packet")
        sequences.append(
            [{"op": "write", "address": end["dma"], "value": 0}]
            + first
            + [{"op": "write", "address": (at | 0x20000000) + 16 * i, "width": 16, "value": q}
               for i, q in enumerate(data)]
            + [
                {"op": "write", "address": end["dma"] + 0x10, "value": at},
                {"op": "write", "address": end["dma"] + 0x20, "value": len(data)},
                {"op": "write", "address": end["dma"], "value": 0x101},
                {"op": "wait", "address": end["dma"], "mask": 0x100, "value": 0, "timeout": timeout},
                {"op": "wait", "address": end["stat"], "mask": end["busy"], "value": 0, "timeout": timeout},
            ]
            + after
        )  # fmt: skip

    def blocks(values):
        out = []
        for block in read:
            size = number(block["quadwords"])
            out.append({"address": hexadecimal(number(block["address"]), 4), "values": values[:size]})
            values = values[size:]
        return out

    runs = []
    for _ in range(count):
        answers = []
        for steps in sequences:
            with explained("transfer"):
                results, _, failure = await session.measure(steps)
                waits = [r["waited"] for r in results if r["op"] == "wait"]
                answer: dict[str, Any] = dict(zip(("channel_waited", "idle_waited"), waits))
                if failure is not None:  # what's there is still wanted: ask again, for that alone
                    answer["failed"] = str(failure)
                    results, _, _ = await session.measure(after)
            values = [r["value"] for r in results if r["op"] == "read"]
            answer["stat"] = values[0] if values else None
            answer["read"] = blocks(values[1:])
            answers.append(answer)
        runs.append(answers)
    asked = {"channel": channel.lower(), "packets": packets, "read": read, "fill": fill,
             "before": before, "reset": reset, "buffer": hexadecimal(at, 4)}  # fmt: skip
    result: dict[str, Any] = {"packets": runs[0]}
    if count > 1:
        asked["count"] = count
        seen = [[(a["stat"], a["read"], a.get("failed")) for a in run] for run in runs]
        result = {"runs": runs, "agreed": all(run == seen[0] for run in seen)}
    session.record("transfer", asked, result, note)
    return result


@tool
async def run(
    path: str, arguments: list[str] = [], timeout: float = 30, until: str | None = None,
    hold: str = "never", folder: str = "", count: int = 1, quiet: float = 0,
) -> dict[str, Any]:  # fmt: skip
    """Runs a program under the server's root, served to the target as host:<path>: an ELF on
    the EE, or, if its name ends in .irx, a module on the IOP. Waits up to `timeout` seconds
    for it to end, or returns as soon as it has printed the text `until`, if that's given.

    Returns its `state` and everything it printed as `output`. For an ELF the state is
    "exited" with an `exit_code`, "crashed" with the `exception` (what, where and the
    registers), or "running" if it hasn't ended, in which case `output` and `stop` carry on
    from there. A program that's still running, as one that sleeps at its end is, has to be
    stopped with `stop` before the next `run`. Not every target can tell that a program has ended: one that can't leaves it
    "running", and `until` is the way to know it's done. For a module the state is "loaded",
    with its number and what its start returned.

    On a target with the debug capability an ELF can be held instead of lost. `hold` is
    "exception", for a program that's kept where it would have crashed, or "entry", for one
    kept at its first instruction too; any `breakpoint` set does the first by itself. The
    state is then "held", with `held` saying why and where, and the program waits, whole,
    for `registers`, `read_memory`, `step` and `resume`, or for `stop` to end it.

    `folder` is a folder under the server's root to run the program in: `path` is looked for
    there, and so is every host: file the program opens, until the next `run`. It keeps one
    program's files apart from another's.

    A `path` that names one of the target's own devices, such as "mc0:/APPS/DEMO.ELF" on a
    console's memory card or "rom0:OSDSYS", is run from there, with nothing asked of the
    host.

    A `path` that names one of the target's own devices, such as "mc0:/APPS/DEMO.ELF" on a
    console's memory card, is run from there, with nothing asked of the host. It runs as any
    program does, under ps2mcp; to start another loader in ps2mcp's place there's `hand_over`.

    `count` runs the program that many times and returns every outcome as `runs`, with
    `agreed` saying whether they ended the same way having printed the same. It stops early
    at a run that doesn't end, which is left as it is.

    `quiet` is for a program known to leave the target not answering for a while (interrupts
    off, or a module that takes all the IOP's time): the seconds that's expected to last.
    Until they're up, or the program is stopped, a request that gets no reply says "quiet,
    as agreed" and not that the target has gone, and `status` gives what's left of them."""
    if not 0 <= quiet <= 3600:
        raise ValueError("run: quiet is from 0 to 3600 seconds")
    if hold not in ("never", "exception", "entry"):
        raise ValueError('run: hold is "never", "exception" or "entry"')
    if not 1 <= count <= MAX_COUNT:
        raise ValueError(f"run: count is from 1 to {MAX_COUNT}")
    device, _, name = path.rpartition(":")
    on_host = device.lower() in ("", "host")
    if on_host:
        inside = session.files.path(folder) if folder else session.files.root
        if not (inside.is_dir() and session.files.path(name, inside).is_file()):
            raise ValueError(f"run: no file {name} under {inside}")
        path = f"host:{name}"
    processor = p.Space.IOP if name.lower().endswith(".irx") else p.Space.EE
    asked = {"path": name if on_host else path, "arguments": arguments}
    if folder:
        asked["folder"] = folder
    session.files.enter(folder)
    with explained("run"):
        await session.quiet_for(quiet)
    runs = []
    for _ in range(count):
        with explained("run"):
            outcome = await session.run(path, arguments, timeout, processor, until,
                                        None if hold == "never" else hold)  # fmt: skip
        runs.append(outcome)
        if outcome.get("state") not in ("exited", "crashed", "loaded"):
            break
    if count > 1:
        asked["count"] = count
        outcome = {"runs": runs, "agreed": len(runs) == count and all(r == runs[0] for r in runs)}
    session.record("run", asked, outcome)
    return outcome


@tool
async def start_game(path: str = "", wait: float = 180.0, watchdog: bool = True) -> dict[str, Any]:
    """Starts the game in the target's drive with ps2mcp beside it, and waits for ps2mcp to
    answer again from there. A game restarts the IOP and takes the EE for itself, which ends
    ps2mcp as it is; what comes back, some twenty seconds after the game's own modules are
    up, is a smaller ps2mcp on the game's IOP with a small part on the EE, at the same
    address.

    Beside a game the target does less, and `status` says what: the IOP's memory, the EE's
    memory and registers at the addresses known to be there (main memory, the scratchpad,
    0x10000000-0x1000FFFF, 0x12000000-0x12001FFF, and the ROM to read; anything else is
    refused, since nothing there catches a fault), each request made at a vertical blank
    and 4 KB at most, the controller, and the debugger: `halt` holds the game where the
    vertical blank found it, and `registers`, `set_register`, `step`, `breakpoint`, `watchpoint`
    and `resume` follow as for a program `run` started. An exception the game would have
    died of holds it too, and `status` then says where and why. What's printed on the
    console's IOP once ps2mcp is there comes as output. Not `run`, sequences or
    screenshots. `reboot` starts the console again from its ROM, which is the way back to
    the full ps2mcp on a console that starts it by itself; `reset` isn't taken.

    `path` is the game's program on a device of the target's, such as
    "cdrom0:\\SLUS_123.45;1"; left empty, it's the one the disc's SYSTEM.CNF names. Returns
    `guide("game")` has the whole of it, from this call to getting the console back. Returns
    the state "beside the game" once the target answers from there, or "started, not
    answering" if it hasn't within `wait` seconds, with what was seen of the target in that
    time: nothing can be heard from a game ps2mcp couldn't stay beside, so it's told from
    whether and when the ps2mcp that was there went quiet.

    With `watchdog`, as it is unless turned off, a target that can is told to give up too:
    if no host has said hello to ps2mcp beside the game `wait` seconds into it, the target
    starts itself again from its ROM, as `reboot` does, and a console that starts ps2mcp by
    itself is back with nobody having pressed its button. This call then waits up to two
    minutes more and returns the state "restarted without the game". The watch is over at
    the first hello from beside the game and never comes back, so a game that's being
    played is left alone whoever is or isn't connected. A reboot ends the game where it
    is, as `reboot` does: a game that writes to a memory card in its first minutes with no
    host yet come could be caught mid-write. `watchdog` in what's returned is the seconds
    the target took, or 0.

    If a program is running, `stop` it first. Only a target with the game ability can do
    this."""
    with explained("start_game"):
        seen = await session.start_game(path or p.DISC_PROGRAM, wait, wait if watchdog else 0)
    outcome = {"state": "beside the game" if seen["answering"] else "started, not answering"}
    outcome["watchdog"] = seen["watchdog"]
    if seen["answering"]:
        outcome["target"] = session.identity.get("stub")
    elif seen["restarted"]:
        outcome["state"] = "restarted without the game"
        outcome["target"] = session.identity.get("stub")
        outcome["seen"] = (
            f"ps2mcp as it was stopped answering {seen['gone']:.0f} s after the asking, as it does when a "
            f"game restarts the IOP, nothing said hello from beside the game in the {seen['watchdog']} s "
            "it was given, and the target started itself again: ps2mcp answers as it ordinarily is. The "
            "game's IOP may not have taken ps2mcp's modules: too little memory free there, or drivers of "
            "the game's own that ps2mcp's can't load beside"
        )
    elif seen["gone"] is None:
        outcome["seen"] = (
            "ps2mcp as it was before the game still answers: the game hasn't restarted the IOP, "
            "so it may not have started"
        )
    else:
        outcome["seen"] = (
            f"ps2mcp as it was stopped answering {seen['gone']:.0f} s after the asking, as it does when "
            "a game restarts the IOP, and nothing has answered since. The game may still be starting; "
            "or its IOP may not have taken ps2mcp's modules: too little memory free there, "
            "or drivers of the game's own that ps2mcp's can't load beside. Nothing can be heard from a "
            "game ps2mcp isn't beside"
        )
        if seen["watchdog"]:
            outcome["seen"] += (
                f". It was given {seen['watchdog']} s to be said hello to before starting itself again, and "
                "nothing has answered since that either: it doesn't start ps2mcp by itself, or it didn't "
                "start again, and it needs someone at it"
            )
        else:
            outcome["seen"] += ", and the console then needs its reset button"
    session.record("start_game", {"path": path}, outcome)
    return outcome


@tool
async def hand_over(path: str, arguments: list[str] = []) -> dict[str, Any]:
    """Gives the target to another program for good, and ends ps2mcp on it: the way back to
    another loader such as ps2link, or to start a program that can't live under ps2mcp (one
    that resets the IOP, or loads where ps2mcp is). It is not a way to run a program: for
    that use `run`, which keeps ps2mcp there to return the program's output and outcome and
    to debug it. After a hand-over nothing comes back, and every other tool fails until
    something starts ps2mcp on the target again.

    `path` is under the server's root, or on one of the target's own devices, such as
    "mc0:/APPS/PS2LINK/PS2LINK.ELF". The program is loaded wherever it goes in memory and
    started with `arguments`. Returns once the target has found the file and is about to
    load it; whether the program then runs can only be seen from outside, as by its own
    port answering. If a program is running, `stop` it first. Only a target with the
    hand_over ability can do this."""
    device, _, name = path.rpartition(":")
    if device.lower() in ("", "host"):
        if not session.files.path(name).is_file():
            raise ValueError(f"hand_over: no file {name} under {session.files.root}")
        path = f"host:{name}"
        session.files.enter("")
    with explained("hand_over"):
        await session.hand_over(path, arguments)
    outcome = {"state": "handed over", "path": path}
    session.record("hand_over", {"path": path, "arguments": arguments}, outcome)
    return outcome


@tool
async def breakpoint(address: int | str, remove: bool = False) -> dict[str, Any]:
    """Sets a breakpoint at an instruction of the EE's program, or removes one. A program
    that reaches it is held there, before the instruction is done: `run` and `resume` return
    with the state "held". Breakpoints are kept from one run to the next, and can be set
    before the program is run or while it runs. Returns all that are set.

    While a program is held its breakpoints are out of its memory, which reads as the
    program's own. One in a branch's delay slot is reported at the branch."""
    with explained("breakpoint"):
        await session.set_breakpoint(number(address), remove)
    return {"breakpoints": [hexadecimal(a, 4) for a in sorted(session.breakpoints)]}


@tool
async def watchpoint(
    address: int | str = 0,
    length: int = 4,
    access: str = "write",
    remove: bool = False,
    value: int | str | None = None,
    value_mask: int | str = 0xFFFFFFFF,
) -> dict[str, Any]:
    """Sets the watch: the EE's program is held when it stores to an address (`access`
    "write"), loads from it ("read"), or either ("any"). `run` and `resume` then return with
    the state "held", and `held` says what was caught. It's for finding what touches a
    variable or a hardware register. There is one watch, kept until it's removed or set
    elsewhere; `remove` takes it away.

    `length` is how many bytes from `address` are watched, a power of two, and the address
    is rounded down to a multiple of it. The program is held at the instruction that's about
    to make the access, with the access not yet made: a store's value is in the register
    it's stored from, and `step` does it.

    With `value` only an access of that value is caught: the 32 bits stored or loaded, or
    those of them set in `value_mask`. A store of the value is held before it's made, as
    any store is. A load can only be known by what it loaded: the program is held a few
    instructions after it, with the load made.

    On a console it catches the program's own accesses, in its threads: not the kernel's,
    not an interrupt handler's, and not the GS's display registers at 0x12000000 to
    0x12000fff, whose writes `display` gives instead."""
    kinds = {"read": p.WATCH_READ, "write": p.WATCH_WRITE, "any": p.WATCH_READ | p.WATCH_WRITE}
    if access not in kinds:
        raise ValueError('watchpoint: access is "read", "write" or "any"')
    with explained("watchpoint"):
        if remove:
            await session.set_watch()
        else:
            await session.set_watch(number(address), length, kinds[access],
                                    None if value is None else number(value), number(value_mask) & 0xFFFFFFFF)  # fmt: skip
    if session.watch is None:
        return {"watch": None}
    where, size, kind, value, value_mask = session.watch
    watch = {"address": hexadecimal(where, 4), "length": size,
             "access": next(name for name, bits in kinds.items() if bits == kind)}  # fmt: skip
    if value is not None:
        watch |= {"value": hexadecimal(value & 0xFFFFFFFF, 4), "value_mask": hexadecimal(value_mask, 4)}
    return {"watch": watch}


@tool
async def halt() -> dict[str, Any]:
    """Holds the program that's running, wherever it is, as a breakpoint there would: the
    state is "held", and `registers`, `step` and `resume` follow. A console holds it at the
    next instruction one of its threads does. A program whose threads are all waiting (for
    a semaphore, the next frame) is still "running" when this returns, and is held when one
    next runs; one that's waiting for good is ended with `stop`."""
    with explained("halt"):
        outcome = await session.halt()
    if outcome["state"] == "running":
        outcome["note"] = "none of its threads ran: it'll be held when one does"
    return outcome


@tool
async def resume(timeout: float = 30, until: str | None = None) -> dict[str, Any]:
    """Sends a held program on from where it is, and waits as `run` does: for it to end, to
    be held again, to print `until`, or for the timeout. Returns what `run` returns, with
    what the program printed since."""
    with explained("resume"):
        outcome = await session.resume(timeout, until)
    session.record("resume", {}, {k: v for k, v in outcome.items() if k != "output"})
    return outcome


@tool
async def step(count: int = 1) -> dict[str, Any]:
    """Steps a held program by `count` instructions, and says where that leaves it. A branch
    and the instruction in its delay slot are one step. A call is stepped into; a syscall is
    stepped over, and one that waits leaves the program "running" until it returns."""
    if not 1 <= count <= 1000:
        raise ValueError("step: count is from 1 to 1000")
    with explained("step"):
        return await session.step(count)


@tool
async def registers(wide: bool = False, group: str = "general") -> dict[str, Any]:
    """A held program's registers. `group` chooses which:

    - "general", the default: the 32 general ones, pc, hi and lo, and the exception's
      status, cause and bad_address. The general registers are given as their low 64 bits,
      or as all 128 with `wide`.
    - "fpu": f0 to f31, each as its bits and the single-precision number they are; the
      accumulator, acc; fcr31, the control and status register; and fcr0.
    - "cop0": the system control registers by name. status, cause, epc and badvaddr are the
      held program's; the rest are as they are now, count running on.
    - "other": hi1 and lo1, the halves of HI and LO the R5900 added, and sa, the shift
      amount.
    - "vu0": VU0's, which the EE has as its second coprocessor: vf0 to vf31, each as its
      four numbers x, y, z and w and as their bits, w's highest; vi0 to vi15; and its
      control registers. They're read as they are: changing, if VU0 is running a program
      of its own, which vpu_stat's lowest bit says."""
    if group not in ("general", "fpu", "cop0", "other", "vu0"):
        raise ValueError('registers: group is "general", "fpu", "cop0", "other" or "vu0"')
    if group == "vu0":
        with explained("registers"):
            vu0, control = await session.vu0()
        result = {}
        for i in range(32):
            bits = vu0[f"vf{i}"]
            numbers = struct.unpack("<4f", bits.to_bytes(16, "little"))
            result[f"vf{i}"] = {"xyzw": [repr(n) for n in numbers], "bits": hexadecimal(bits, 16)}
        result |= {f"vi{i}": hexadecimal(vu0[f"vi{i}"], 2) for i in range(16)}
        return result | {name: hexadecimal(value, 4) for name, value in control.items()}
    if group != "general":
        with explained("registers"):
            extra, cop0 = await session.extra()
        if group == "cop0":
            return {name: hexadecimal(value, 4) for name, value in cop0.items()}
        if group == "other":
            return {"hi1": hexadecimal(extra["hi1"], 8), "lo1": hexadecimal(extra["lo1"], 8), "sa": extra["sa"]}
        result = {}
        for name in [f"f{i}" for i in range(32)] + ["acc"]:
            (value,) = struct.unpack("<f", struct.pack("<I", extra[name]))
            result[name] = {"bits": hexadecimal(extra[name], 4), "value": repr(value)}
        return result | {"fcr31": hexadecimal(extra["fcr31"], 4), "fcr0": hexadecimal(extra["fcr0"], 4)}
    with explained("registers"):
        frame = await session.frame()
    size = 16 if wide else 8
    result = {}
    for name, value in frame.items():
        if name in ("pc", "status", "cause", "bad_address"):
            result[name] = hexadecimal(value, 4)
        elif name in ("hi", "lo"):
            result[name] = hexadecimal(value, 8)
        else:
            result[name] = hexadecimal(value & (1 << size * 8) - 1, size)
    return result


@tool
# The value is int and float both, so a client's schema keeps an integer exact.
async def set_register(register: str, value: int | float | str) -> str:  # noqa: PYI041
    """Gives a register of a held program a value: a general register by its name (v0, a0,
    sp, ra...), pc, hi, lo or status; f0 to f31 or acc of the FPU, fcr31; hi1, lo1 or sa.
    Setting pc is how a program is sent on from somewhere else, past a break instruction of
    its own, say. A general register takes up to 128 bits; a negative value is
    sign-extended. An FPU register takes a number with a point in it, 1.5 or "1.5", as that
    number in single precision, and anything else as its bits. VU0's vf1 to vf31 take four
    numbers, x, y, z and w, as "1.0, 2.0, 3.0, 4.0", or 128 bits; vi1 to vi15 take 16
    bits."""
    name = register.lower()
    floating = name in ("acc", *(f"f{i}" for i in range(32)))
    if name.startswith("vf") and isinstance(value, str) and "," in value:
        parts = [float(part) for part in value.split(",")]
        if len(parts) != 4:
            raise ValueError(f"set_register: {name} takes four numbers, x, y, z and w")
        bits = int.from_bytes(struct.pack("<4f", *parts), "little")
    elif floating and (isinstance(value, float) or isinstance(value, str) and "." in value):
        (bits,) = struct.unpack("<I", struct.pack("<f", float(value)))
    elif isinstance(value, float):
        raise ValueError(f"set_register: {name} takes a whole number")
    else:
        bits = number(value)
    with explained("set_register"):
        await session.set_register(name, bits)
    session.record("set_register", {"register": name, "value": hexadecimal(bits & (1 << 128) - 1, 8)}, "ok")
    return f"{name} set"


@tool
async def output() -> dict[str, Any]:
    """What the target has printed to its console since `output` or `run` last returned, and
    what the program is doing now."""
    await session.ensure()
    result = {"program": session.program, "output": session.take_output()}
    if result["output"]:
        session.record("output", {}, result)
    return result


@tool
async def stop() -> str:
    """Stops the program that's running, or held, and returns the target to idle."""
    with explained("stop"):
        await session.stop()
    return "stopped"


@tool
async def reset() -> str:
    """Resets the target to the state it starts in, and connects to it again. Use it to
    recover a target that's stuck, or to start a measurement from a known state.

    A console whose EE can't be asked (a program took the kernel's exception vectors, say) is
    started again from its ROM by its IOP instead, where that can be done, and the answer
    says so: it's then back only if it starts ps2mcp by itself. Where it can't be done the
    answer says the console needs its button.

    On a console that state is ps2mcp's loader started afresh, not the console switched on:
    the IOP is reset, but the EE's COP0 isn't (Cause keeps bits from earlier exceptions).
    VIF0's ROW and COL are as the last program left them, and the GS as the loader's screen
    did."""
    with explained("reset"):
        how = await session.reset()
    session.record("reset", {}, how)
    if how == "rebooted":
        back = f"{session.identity.get('stub', 'the target')} is back" if session.connected else "it isn't back yet"
        return f"the EE couldn't take a reset, so the IOP started the target again from its ROM; {back}"
    return f"reset; {session.identity.get('stub', 'the target')} is back"


@tool
async def reboot(wait: float = 0) -> dict[str, Any]:
    """Starts the target again from its ROM, as a console's reset button nearly does, and ends
    ps2mcp on it. It's for getting a console's own start back with nobody at the console:
    after a program that replaced the kernel, say. To get ps2mcp's loader back use `reset`,
    which is quicker and stays connected.

    After it every other tool fails until something starts ps2mcp on the target again. A
    console set up to start ps2mcp by itself comes back: `wait` is how many seconds to
    keep trying to connect, and `back` says whether it did. With no `wait` it returns at once.
    It needs something on the EE to answer: ps2mcp's own resident, or a kernel that watches
    for it. A program that keeps interrupts off still needs the button. Only a target with
    the reboot ability can do this."""
    with explained("reboot"):
        back = await session.reboot(wait)
    outcome = {"state": "rebooted", "back": back}
    if back:
        outcome["stub"] = session.identity.get("stub")
    session.record("reboot", {"wait": wait}, outcome)
    return outcome


@tool
async def screenshot(
    base: int | str | None = None, buffer_width: int | None = None, format: str | None = None,
    x: int | None = None, y: int | None = None, width: int | None = None, height: int | None = None,
) -> Image:  # fmt: skip
    """A picture from the target, as an image. With no arguments, what's being shown.

    An emulator or the mock knows what that is. A console can't ask the GS (its display
    registers are write-only), so it watches what the program writes to them, and reads back
    the frame buffer they describe: see `display`. A program that has written none of them
    gets the 640 by 448 at the start of the GS's memory.

    Any argument given makes it a rectangle of the GS's memory instead, the others taking
    these defaults: `base` 0, the buffer's address in the GS's units of 64 words (a frame
    buffer's FBP times 32, or a texture's TBP as it is); `buffer_width` 640, in pixels, a
    multiple of 64; `format` ct32, or ct24, ct16, ct16s, z32, z24, z16, z16s; `x` and `y` 0;
    `width` 640 and `height` 448. That's for textures, the buffer not being shown, the depth
    buffer. The most at once is 1.3 MB of pixels: 640 by 512 at ct32. All of the GS's memory
    is 1024 by 1024 at ct32 from base 0, in pieces.

    The picture is of one moment, read with the console's interrupts off: a program drawing
    at that moment may show a frame half drawn."""
    formats = {"ct32": 0x00, "ct24": 0x01, "ct16": 0x02, "ct16s": 0x0A,
               "z32": 0x30, "z24": 0x31, "z16": 0x32, "z16s": 0x3A}  # fmt: skip
    rectangle = None
    if any(value is not None for value in (base, buffer_width, format, x, y, width, height)):
        form = (format or "ct32").lower()
        across = 640 if buffer_width is None else buffer_width
        if form not in formats:
            raise ValueError(f"screenshot: format is one of {', '.join(formats)}")
        if across % 64 or not 64 <= across <= 2048:
            raise ValueError("screenshot: buffer_width is a multiple of 64, up to 2048")
        rectangle = (number(base or 0), across // 64, formats[form], x or 0, y or 0,
                     640 if width is None else width, 448 if height is None else height)  # fmt: skip
    with explained("screenshot"):
        width, height, pixels = await session.screenshot(rectangle)
    return Image(data=png(width, height, pixels), format="png")


def stick(where, name):
    """A stick's two bytes from x and y of -1 to 1: right and down are the positive ways."""
    if where is None:
        return 0x80, 0x80
    if len(where) != 2 or not all(-1 <= value <= 1 for value in where):
        raise ValueError(f"controller: {name} is x and y, each from -1 to 1")
    return tuple(min(255, max(0, round(0x80 + value * 127.5))) for value in where)


@tool
async def controller(
    buttons: list[str] | None = None,
    seconds: float | None = None,
    left_stick: list[float] | None = None,
    right_stick: list[float] | None = None,
    port: int = 1,
    unplug: bool = False,
) -> dict[str, Any]:
    """Presses buttons on a controller of the target's own making, a DualShock 2 in `port`
    1 or 2, which the program finds there whatever is really plugged in. `buttons` are those
    held down, all the others up: select, start, up, right, down, left, triangle, circle,
    cross, square, l1, l2, l3, r1, r2, r3. The sticks are x and y from -1 to 1, right and
    down positive, and are centred if not given.

    With `seconds` the buttons are held that long and then let go, the call returning after:
    a press. Without, they stay as set until the next call; an empty call lets everything
    go. A program usually wants a button down for a few frames to notice it: 0.1 is a
    press. `unplug` takes the controller out, and the port is as it really is again.

    `polls` counts the times the port was asked what's pressed: one that isn't growing
    means no program is reading it. A console reaches a program that reads the controller
    through the IOP's sio2man, as the console's own padman and PS2SDK's do."""
    names = [name.lower() for name in buttons or []]
    unknown = [name for name in names if name not in p.BUTTONS]
    if unknown:
        raise ValueError(f"controller: no button called {unknown[0]}; they are {', '.join(p.BUTTONS)}")
    if port not in (1, 2):
        raise ValueError("controller: port is 1 or 2")
    if seconds is not None and not 0 < seconds <= 30:
        raise ValueError("controller: seconds is more than 0 and at most 30")
    held = sum(1 << p.BUTTONS.index(name) for name in set(names))
    sticks = stick(right_stick, "right_stick") + stick(left_stick, "left_stick")
    with explained("controller"):
        if unplug:
            read, polls = await session.pad(port - 1, 0)
            return {"port": port, "plugged": False, "polls": polls}
        read, before = await session.pad(port - 1, 1, held, sticks)
        result = {"port": port, "plugged": True, "held": [name for name in p.BUTTONS if name in names]}
        if seconds is not None:
            await asyncio.sleep(seconds)
            read, polls = await session.pad(port - 1, 1)
            result |= {"held": [], "held_for": seconds, "polls_meanwhile": polls - before}
        else:
            polls = before
    result["polls"] = polls
    if not read:
        result["note"] = "nothing on the target is reading controllers yet: a program that does will find this one"
    return result


@tool
async def display() -> dict[str, Any]:
    """What a console's program has written to the GS's display registers, which can't be
    read from the GS itself: PMODE, SMODE2, DISPFB1 and 2, DISPLAY1 and 2, BGCOLOR and their
    neighbours, each as it was last written, with `writes`, how many there have been since
    the program started. DISPFB and DISPLAY are taken apart too, as `circuits`: where the
    frame buffer is and what of it is shown. Only writes since the program started are
    known; the kernel's own, made when it sets the video mode, are among them."""
    with explained("display"):
        registers, count = await session.display()
    result: dict[str, Any] = {"writes": count, "registers": {k: hexadecimal(v, 8) for k, v in registers.items()}}
    circuits = {}
    for circuit in (1, 2):
        buffer, area = registers.get(f"DISPFB{circuit}"), registers.get(f"DISPLAY{circuit}")
        if buffer is None or area is None:
            continue
        circuits[str(circuit)] = {
            "enabled": bool(registers["PMODE"] >> (circuit - 1) & 1) if "PMODE" in registers else None,
            "base": (buffer & 0x1FF) * 32, "buffer_width": (buffer >> 9 & 63) * 64,
            "format": buffer >> 15 & 31, "x": buffer >> 32 & 0x7FF, "y": buffer >> 43 & 0x7FF,
            "width": ((area >> 32 & 0xFFF) + 1) // ((area >> 23 & 15) + 1),
            "height": ((area >> 44 & 0x7FF) + 1) // ((area >> 27 & 3) + 1),
        }  # fmt: skip
    result["circuits"] = circuits
    return result


def main():
    parser = argparse.ArgumentParser(
        prog="ps2mcp", description="An MCP server for a PlayStation 2.", epilog=__doc__,
        formatter_class=argparse.RawDescriptionHelpFormatter,
    )  # fmt: skip
    parser.add_argument("--target", required=True)
    parser.add_argument("--root", default=".")
    state = pathlib.Path(os.environ.get("XDG_STATE_HOME", "~/.local/state")).expanduser()
    parser.add_argument("--journal", default=str(state / "ps2mcp/journal.jsonl"))
    options = parser.parse_args()
    configure(options.target, options.root, None if options.journal == "none" else options.journal)
    server.run("stdio")


if __name__ == "__main__":
    main()
