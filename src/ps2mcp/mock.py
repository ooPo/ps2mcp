"""A mock target: something that answers the protocol with no PlayStation 2 behind it.

It's the protocol's second implementation, there so the host's side can be built and tested
without hardware, and so a client can be tried against it. It has memory that keeps what's
written, registers that do the same, a clock that advances by a fixed cost a step (so it's
deterministic), and it "runs" a program by fetching it through the host's files and saying so.

Two arguments to a program change what running it does, to exercise the paths a real program
would: --mock-crash raises an exception, and --mock-hang never exits.

For the debugger a program is sixteen instructions from its entry, each of which does
nothing but be passed, and a break written over one holds the program there if it's been
asked to.

It can be beside a game too, as a console can (docs/protocol.md, RUN's game flag). A game
started takes the mock away for a second, and what comes back says `mode=game` and does what
a console does there: the IOP's memory, the EE's at the addresses a console knows, four
kilobytes a request, the controller, the debugger, and a reboot as the way back. The game is
sixteen instructions gone round for ever from 0x00100000, so a halt, a breakpoint and a
watch all find it. Three words in the game's path, in any case, change what happens:
`missing` is a program that isn't there, `never` a game ps2mcp can't stay beside, which
nothing answers from until the watchdog it was started with has run, and `crash` a game that dies as it
starts, and is held where it did.

usage: ps2mcp-mock [--port <port>]
"""

import argparse
import asyncio
import struct
import typing

from . import __version__
from . import protocol as p

EE_RAM = 32 << 20
IOP_RAM = 2 << 20
SCRATCHPAD = 16 << 10
MAX_STEPS = 10_000_000

CAPABILITIES = (
    p.Cap.MEMORY_EE | p.Cap.MEMORY_IOP | p.Cap.RUN_EE | p.Cap.SEQUENCE | p.Cap.SCREENSHOT
    | p.Cap.LIVE | p.Cap.DETERMINISTIC | p.Cap.HOST_FILES | p.Cap.RESET | p.Cap.DEBUG | p.Cap.PAD
    | p.Cap.REBOOT | p.Cap.GAME | p.Cap.WATCHDOG | p.Cap.QUIET
)  # fmt: skip
# Beside a game: what a console's smaller module says there.
GAME_CAPABILITIES = (
    p.Cap.MEMORY_EE | p.Cap.MEMORY_IOP | p.Cap.LIVE | p.Cap.DEBUG | p.Cap.PAD | p.Cap.RESET | p.Cap.REBOOT
)  # fmt: skip
GAME_MAX_PAYLOAD = 4096
GAME_AT, GAME_SIZE = 0x00100000, 64  # the game: sixteen instructions, gone round for ever
GAME_PASS = 0.01  # the seconds between one time round and the next
# What a console beside a game has nothing to answer with.
GAME_REFUSES = (p.Type.RUN, p.Type.SEQUENCE, p.Type.SCREENSHOT, p.Type.DISPLAY)

IDENTITY = {
    "stub": f"ps2mcp-mock {__version__}",
    "model": "mock",
    "ee_ram": EE_RAM,
    "iop_ram": IOP_RAM,
}


class Fail(Exception):
    def __init__(self, status, body=b""):
        self.status, self.body = status, body


class Memory:
    """The mock's two address spaces: RAM in bytearrays, registers as the bytes last written."""

    def __init__(self):
        self.ee = bytearray(EE_RAM)
        self.iop = bytearray(IOP_RAM)
        self.scratchpad = bytearray(SCRATCHPAD)
        self.registers = {}

    def place(self, space, address, length):
        """Where a run of bytes lives: a bytearray and an offset, or None and a key for the
        registers."""
        address &= 0xFFFFFFFF
        if space == p.Space.EE and 0x70000000 <= address and address + length <= 0x70004000:
            return self.scratchpad, address - 0x70000000
        if space == p.Space.EE and 0x20000000 <= address < 0x40000000:
            address &= 0x1FFFFFFF  # the EE's uncached views of its memory
        if not (address < 0x20000000 or 0x80000000 <= address < 0xC0000000):
            raise Fail(p.Status.BAD_ADDRESS)
        physical = address & 0x1FFFFFFF
        if space == p.Space.EE:
            ram, low, high = self.ee, 0x10000000, 0x14000000
        elif space == p.Space.IOP:
            ram, low, high = self.iop, 0x1F800000, 0x1FA00000
        else:
            raise Fail(p.Status.BAD_REQUEST)
        if physical + length <= len(ram):
            return ram, physical
        if low <= physical and physical + length <= high:
            return None, (space, physical)
        raise Fail(p.Status.BAD_ADDRESS)

    @staticmethod
    def known_beside_a_game(address, length):
        """Whether a run of the EE's bytes is one a console beside a game will touch: main
        memory by any of its names, the scratchpad, and the EE's and the GS's registers.
        Nothing there catches a bad address, so nothing else is tried."""
        address &= 0xFFFFFFFF
        names_it, place = address >> 28, address & 0x1FFFFFFF
        end = place + length
        if 0x70000000 <= address and address + length <= 0x70004000:
            return True
        if names_it not in (0x0, 0x1, 0x2, 0x3, 0x8, 0x9, 0xA, 0xB):
            return False
        if end <= EE_RAM:
            return True
        if names_it in (0x2, 0x3):
            return False
        return (0x10000000 <= place and end <= 0x10010000) or (0x12000000 <= place and end <= 0x12002000)

    def read(self, space, address, length):
        store, at = self.place(space, address, length)
        if store is not None:
            return bytes(store[at : at + length])
        space, physical = at
        return bytes(self.registers.get((space, physical + i), 0) for i in range(length))

    def write(self, space, address, data):
        store, at = self.place(space, address, len(data))
        if store is not None:
            store[at : at + len(data)] = data
            return
        space, physical = at
        if space == p.Space.EE and physical in (0x10008000, 0x10009000, 0x1000A000) and len(data) >= 2:
            data = bytes([data[0], data[1] & ~1]) + data[2:]  # a DMA transfer is over at once
        for i, byte in enumerate(data):
            self.registers[(space, physical + i)] = byte


class MockTarget:
    def __init__(self, max_payload=None, game_delay=1.0):
        """max_payload, if given, is the most payload the mock takes or sends for memory, as
        a console's stub has a most. game_delay is how many seconds nothing answers for
        after a game is started, before the mock is there beside it."""
        self.max_payload = max_payload
        self.game_delay = game_delay
        self.mode = "normal"  # or "away", with a game starting and nothing to answer, or "game"
        self.connection = None
        self.game_task = None
        self.watch_task = None
        self.met = False  # a host has said hello beside the game
        self.last = None  # what the identity gives as the last thing the target did by itself
        self.silent = False  # requests are taken and nothing is answered
        self.quiet = None  # the seconds of silence last agreed
        self.watching = False  # a host has asked for the target to watch itself
        self.ee_lost = None  # the EE can't be asked: "reached" by what the IOP writes, or "deaf" to it
        self.memory = Memory()
        self.cycles = 0
        self.running = False
        self.held = False
        self.debug_flags = 0
        self.watch = None
        self.accesses = []
        self.pads = [None, None]
        self.extra = bytearray(p.DEBUG_EXTRA.size)
        self.vu0 = bytearray(p.DEBUG_VU0.size)
        self.polls = 0
        self.pc = self.end = self.cause = 0
        self.registers = {}
        self.server = None
        self.serving = False

    async def start(self, host="127.0.0.1", port=0):
        self.server = await asyncio.start_server(self._connected, host, port)
        return self.server.sockets[0].getsockname()[1]

    async def close(self):
        for task in (self.game_task, self.watch_task):
            if task:
                task.cancel()
        if self.server:
            self.server.close()
            await self.server.wait_closed()

    async def _connected(self, reader, writer):
        if self.serving:  # one host at a time, as a console
            writer.write(p.Frame(p.Type.HELLO, p.FLAG_EVENT, 0, p.STATUS.pack(p.Status.BUSY)).pack())
            writer.close()
            return
        if self.mode == "away":  # a game is starting, or has the console to itself
            writer.close()
            return
        self.serving = True
        self.connection = Connection(self, reader, writer)
        try:
            await self.connection.serve()
        finally:
            self.serving = False
            self.connection = None

    def event(self, type_, payload):
        """An event for the host, if one is there to be told."""
        if self.connection:
            self.connection.event(type_, payload)

    def hold(self, cause):
        self.cause, self.held = cause, True
        self.event(p.Type.HELD, b"")

    def go_on(self, steps, hold_after=True):
        """The program's instructions passed, one after another, until one is a break, the
        steps asked for are done, or the program is over. A game is never over: it goes
        round, and with hold_after off it's left running when the steps are done."""
        game = self.mode == "game"
        self.held = False
        while self.pc < self.end:
            word = int.from_bytes(self.memory.read(p.Space.EE, self.pc, 4), "little")
            if self.watch and self.pc in self.accesses:
                return self.hold(23 << 2)
            # A game's exceptions always hold it: there's nothing to end it into.
            if word == p.BREAK and (game or self.debug_flags & p.DEBUG_HOLD):
                return self.hold(9 << 2)
            if not steps:
                return self.hold(9 << 2) if hold_after else None
            self.pc += 4
            steps -= 1
            if game and self.pc >= self.end:
                self.pc = GAME_AT
        self.running = False
        self.event(p.Type.EXIT, struct.pack("<i", 0))

    def start_game(self, path, watchdog=0):
        """A game is started: the mock goes, and is beside the game after a while, or never.
        With a watchdog it's as it starts again that many seconds on, unless a host has said
        hello beside the game by then."""
        self.mode = "away"
        self.met = False
        self.game_task = asyncio.create_task(self.game(path.lower()))
        if watchdog:
            self.watch_task = asyncio.create_task(self.watch_for_a_host(watchdog))

    async def watch_for_a_host(self, seconds):
        await asyncio.sleep(seconds)
        if not self.met:
            self.leave_game()
            if self.connection:  # one that hasn't said hello
                self.connection.writer.close()

    async def game(self, path):
        await asyncio.sleep(self.game_delay)
        if "never" in path:
            return
        self.memory = Memory()
        self.running, self.held, self.debug_flags, self.watch = True, False, 0, None
        self.pc, self.end = GAME_AT, GAME_AT + GAME_SIZE
        self.registers = {n: n for n in range(32)}
        self.accesses = [GAME_AT + 16, GAME_AT + 32]
        self.mode = "game"
        if "crash" in path:
            self.crash_game()
        while True:
            await asyncio.sleep(GAME_PASS)
            if not self.held:
                self.go_on(GAME_SIZE // 4, hold_after=False)

    def crash_game(self):
        """The game does what it would have died of, and is held there: an address error."""
        self.hold(4 << 2)

    def leave_game(self):
        """A reboot: the game is gone, and the mock is as it starts."""
        for task in (self.game_task, self.watch_task):
            if task and task is not asyncio.current_task():
                task.cancel()
        self.game_task = self.watch_task = None
        self.mode = "normal"
        self.memory = Memory()
        self.cycles = 0
        self.running = self.held = False
        self.debug_flags, self.watch = 0, None


class Connection:
    def __init__(self, target, reader, writer):
        self.target, self.reader, self.writer = target, reader, writer
        self.replies = {}
        self.next_id = 1
        self.tasks = set()

    def send(self, type_, flags, id_, payload=b""):
        if not self.writer.is_closing():
            self.writer.write(p.Frame(type_, flags, id_, payload).pack())

    def event(self, type_, payload):
        self.send(type_, p.FLAG_EVENT, 0, payload)

    def tty(self, text):
        self.event(p.Type.TTY, struct.pack("<B3x", p.Space.EE) + text.encode())

    async def ask_host(self, type_, payload):
        """A request to the host, for its files. Returns the body, or raises Fail."""
        id_ = self.next_id
        self.next_id += 1
        self.replies[id_] = asyncio.get_running_loop().create_future()
        self.send(type_, 0, id_, payload)
        reply = await self.replies[id_]
        (status,) = p.STATUS.unpack_from(reply)
        if status != p.Status.OK:
            raise Fail(status)
        return reply[p.STATUS.size :]

    async def serve(self):
        try:
            while True:
                frame = await p.read_frame(self.reader)
                if frame.flags & p.FLAG_REPLY:
                    future = self.replies.pop(frame.id, None)
                    if future and not future.done():
                        future.set_result(frame.payload)
                elif not frame.flags & p.FLAG_EVENT:
                    # Each request has a task of its own, since RUN asks the host for the
                    # program's file while it's being answered.
                    task = asyncio.create_task(self.answer(frame))
                    self.tasks.add(task)
                    task.add_done_callback(self.tasks.discard)
        except (asyncio.IncompleteReadError, ConnectionError):
            pass
        finally:
            for task in self.tasks:
                task.cancel()
            self.writer.close()

    async def answer(self, frame):
        if self.target.silent:
            return
        try:
            handler = self.HANDLERS.get(frame.type)
            if handler is None or (self.target.mode == "game" and frame.type in GAME_REFUSES):
                raise Fail(p.Status.UNSUPPORTED)
            body = await handler(self, frame.payload) or b""
            status = p.Status.OK
        except Fail as failure:
            status, body = failure.status, failure.body
        except (struct.error, IndexError, UnicodeDecodeError):
            status, body = p.Status.BAD_REQUEST, b""
        self.send(frame.type, p.FLAG_REPLY, frame.id, p.STATUS.pack(status) + body)
        if status == p.Status.OK and (frame.type == p.Type.RESET or self.target.mode == "away"):
            # A console's reset takes the network down with it, so the mock hangs up too. A
            # game that's started does the same.
            await self.writer.drain()
            self.writer.close()

    async def hello(self, payload):
        struct.unpack_from("<HH", payload)
        identity = dict(IDENTITY)
        if self.target.max_payload:
            identity["max_payload"] = self.target.max_payload
        capabilities = CAPABILITIES
        if self.target.mode == "game":
            capabilities = GAME_CAPABILITIES
            self.target.met = True
            identity |= {"max_payload": GAME_MAX_PAYLOAD, "mode": "game"}
        if self.target.running:
            identity["program"] = "running"
        if self.target.last:
            identity["last"] = self.target.last
        return p.HELLO_REPLY.pack(*p.VERSION, p.Kind.MOCK, capabilities) + p.identity_text(identity)

    async def ping(self, payload):
        return payload

    async def quiet(self, payload):
        if self.target.ee_lost:
            raise Fail(p.Status.TIMEOUT)  # the EE does the watching, and can't be told
        (seconds,) = struct.unpack_from("<I", payload)
        self.target.watching = seconds != p.QUIET_OFF
        self.target.quiet = seconds if seconds and self.target.watching else None

    async def reset(self, payload):
        (mode,) = struct.unpack_from("<I", payload) if len(payload) >= 4 else (0,)
        if self.target.mode == "game":
            # Beside a game there's no loader to start again: a reboot is the way back.
            if mode != p.RESET_REBOOT:
                raise Fail(p.Status.UNSUPPORTED)
            return self.target.leave_game()
        if self.target.ee_lost == "deaf":
            raise Fail(p.Status.TIMEOUT)
        by_iop = self.target.ee_lost == "reached"
        self.target.ee_lost = None
        self.target.memory = Memory()
        self.target.cycles = 0
        self.target.running = False
        self.target.watching = False  # a target that starts afresh watches nothing until asked
        self.target.quiet = None
        if by_iop:
            return struct.pack("<I", p.RESET_BY_IOP)

    def most(self):
        """The most payload a frame carries, either way."""
        if self.target.mode == "game":
            return GAME_MAX_PAYLOAD
        return self.target.max_payload or p.MAX_PAYLOAD

    def reached(self, space, address, length):
        """Refuses what a console beside a game wouldn't touch."""
        beside_a_game = self.target.mode == "game" and space == p.Space.EE
        if beside_a_game and not Memory.known_beside_a_game(address, length):
            raise Fail(p.Status.BAD_ADDRESS)

    async def read(self, payload):
        space, width, _, address, count = p.MEMORY_HEADER.unpack_from(payload)
        length = self.checked(width, address, count)
        if p.STATUS.size + length > self.most():
            raise Fail(p.Status.BAD_REQUEST)
        self.reached(space, address, length)
        return self.target.memory.read(space, address, length)

    async def write(self, payload):
        space, width, _, address, count = p.MEMORY_HEADER.unpack_from(payload)
        data = payload[p.MEMORY_HEADER.size :]
        if len(payload) > self.most():
            raise Fail(p.Status.BAD_REQUEST)
        if self.checked(width, address, count) != len(data):
            raise Fail(p.Status.BAD_REQUEST)
        self.reached(space, address, len(data))
        self.target.memory.write(space, address, data)

    @staticmethod
    def checked(width, address, count):
        """The length in bytes of an access to memory, if it's one the mock allows."""
        if width == 0:
            length = count
        elif width in p.WIDTHS and address % width == 0:
            length = width * count
        else:
            raise Fail(p.Status.BAD_REQUEST if width not in p.WIDTHS else p.Status.BAD_ADDRESS)
        if length > p.MAX_PAYLOAD - 64:
            raise Fail(p.Status.BAD_REQUEST)
        return length

    async def run(self, payload):
        cpu, flags, argc = struct.unpack_from("<BBH", payload)
        arguments = [a.decode() for a in payload[4:].split(b"\0")[:argc]]
        if cpu != p.Space.EE:
            raise Fail(p.Status.UNSUPPORTED)
        if argc < 1 or len(arguments) != argc:
            raise Fail(p.Status.BAD_REQUEST)
        if self.target.running:
            raise Fail(p.Status.BUSY)
        if flags & p.RUN_GAME:
            # A game's program is on a device of the target's own, not among the host's files.
            if "missing" in arguments[0].lower():
                raise Fail(p.Status.NOT_FOUND)
            return self.target.start_game(arguments[0], int(arguments[1]) if argc > 1 else 0)
        fd = struct.unpack("<i", await self.ask_host(
            p.Type.FILE_OPEN, struct.pack("<I", p.FILE_READ) + arguments[0].encode() + b"\0"))[0]  # fmt: skip
        image = bytearray()
        while chunk := await self.ask_host(p.Type.FILE_READ, struct.pack("<iI", fd, 65536)):
            image += chunk
        await self.ask_host(p.Type.FILE_CLOSE, struct.pack("<i", fd))
        if image[:4] != b"\x7fELF" or len(image) < 52:
            raise Fail(p.Status.BAD_REQUEST)
        (entry,) = struct.unpack_from("<I", image, 24)
        self.target.running = True
        task = asyncio.create_task(self.program(arguments, entry, len(image)))
        self.tasks.add(task)
        task.add_done_callback(self.tasks.discard)

    async def program(self, arguments, entry, size):
        """What the mock does in place of running a program: says it has it, then exits,
        crashes or hangs."""
        await asyncio.sleep(0)  # after RUN's reply
        self.tty(f"mock: {arguments[0]} is {size} bytes, entry 0x{entry:08x}\n")
        if "--mock-hang" in arguments:
            self.target.pc, self.target.end = entry + 8, entry + 64
            return
        target = self.target
        if "--mock-crash" in arguments:
            if target.debug_flags & p.DEBUG_HOLD:
                target.pc, target.cause, target.held = entry + 8, 4 << 2, True
                return self.event(p.Type.HELD, b"")
            target.running = False
            registers = b"".join(struct.pack("<QQ", n, 0) for n in range(32))
            return self.event(p.Type.EXCEPTION,
                              p.EXCEPTION_HEADER.pack(p.Space.EE, 4 << 2, entry + 8, 0xDEADBEEF, 0x70030C13)
                              + registers)  # fmt: skip
        target.pc, target.end = entry, entry + 64
        target.memory.write(p.Space.EE, entry, bytes(64))  # the program, loaded afresh
        target.registers = {n: n for n in range(32)}
        target.accesses = [entry + 16, entry + 32]  # as if these instructions stored to what's watched
        if target.debug_flags & p.DEBUG_ENTRY:
            target.debug_flags &= ~p.DEBUG_ENTRY
            target.cause, target.held = 9 << 2, True
            return self.event(p.Type.HELD, b"")
        self.go_on(1 << 30)

    def go_on(self, steps):
        self.target.go_on(steps)

    async def debug(self, payload):
        target = self.target
        what, argument = p.DEBUG_HEADER.unpack_from(payload)
        if what == p.Debug.FLAGS:
            target.debug_flags = argument & (p.DEBUG_HOLD | p.DEBUG_ENTRY)
        elif what in (p.Debug.VU0, p.Debug.VU0_SET):
            if not target.held:
                raise Fail(p.Status.BAD_REQUEST)
            if what == p.Debug.VU0_SET:  # vf and vi
                target.vu0[:576] = payload[p.DEBUG_HEADER.size :][:576]
            return p.DEBUG_REPLY.pack(1, 0, target.debug_flags, target.running) + bytes(target.vu0)
        elif what in (p.Debug.EXTRA, p.Debug.EXTRA_SET):
            if not target.held:
                raise Fail(p.Status.BAD_REQUEST)
            if what == p.Debug.EXTRA_SET:  # all of it but COP0
                target.extra[:160] = payload[p.DEBUG_HEADER.size :][:160]
            return p.DEBUG_REPLY.pack(1, 0, target.debug_flags, target.running) + bytes(target.extra)
        elif what == p.Debug.WATCH:
            address, mask = struct.unpack_from("<II", payload, p.DEBUG_HEADER.size)
            target.watch = (address & mask, argument & 3) if argument & 3 else None
        elif what == p.Debug.HALT:
            if not target.running:
                raise Fail(p.Status.BAD_REQUEST)
            if not target.held:
                target.cause, target.held = 0, True
                self.event(p.Type.HELD, b"")
        elif what != p.Debug.STATE and not target.held:
            raise Fail(p.Status.BAD_REQUEST)
        elif what == p.Debug.REGISTERS:
            registers, _, _, target.pc, _, _, _ = p.DEBUG_FRAME.unpack_from(payload, p.DEBUG_HEADER.size)
            target.registers = {n: int.from_bytes(registers[n * 16 : n * 16 + 16], "little") for n in range(32)}
        elif what in (p.Debug.CONTINUE, p.Debug.STEP):
            target.held = False
            if what == p.Debug.STEP:
                asyncio.get_running_loop().call_soon(target.go_on, 1)
            elif target.mode != "game":  # a game goes on by itself once it isn't held
                asyncio.get_running_loop().call_soon(target.go_on, 1 << 30)
        elif what != p.Debug.STATE:
            raise Fail(p.Status.BAD_REQUEST)
        registers = b"".join(target.registers.get(n, 0).to_bytes(16, "little") for n in range(32))
        watched = target.cause == 23 << 2 and target.watch
        frame = p.DEBUG_FRAME.pack(registers, 0x70030C13, target.cause, target.pc,
                                   target.watch[0] if watched else 0xDEADBEEF, 0, 0)  # fmt: skip
        running = target.running | (target.watch[1] << 8 if watched else 0)
        return p.DEBUG_REPLY.pack(target.held, 0, target.debug_flags, running) + frame

    async def stop(self, payload):
        if self.target.mode == "game":
            # A console asks the loader to come back, and beside a game there's none to answer.
            raise Fail(p.Status.TIMEOUT)
        self.target.running = self.target.held = False

    async def pad(self, payload):
        if len(payload) < p.PAD.size:
            raise Fail(p.Status.BAD_REQUEST)
        port, plugged, buttons, *sticks = p.PAD.unpack_from(payload)
        if port > 1:
            raise Fail(p.Status.BAD_REQUEST)
        self.target.pads[port] = (buttons, tuple(sticks)) if plugged else None
        self.target.polls += 1  # as if something asked once between requests
        return p.PAD_REPLY.pack(1, self.target.polls)

    async def screenshot(self, payload):
        width, height = 64, 48
        bars = [(255, 255, 255), (255, 255, 0), (0, 255, 255), (0, 255, 0),
                (255, 0, 255), (255, 0, 0), (0, 0, 255), (0, 0, 0)]  # fmt: skip
        row = b"".join(bytes(bars[x * 8 // width]) + b"\xff" for x in range(width))
        return struct.pack("<HHI", width, height, 0) + row * height

    async def sequence(self, payload):
        cpu, _, _, limit = p.SEQUENCE_HEADER.unpack_from(payload)
        if cpu != p.Space.EE:
            raise Fail(p.Status.UNSUPPORTED)
        steps = self.parse(payload[p.SEQUENCE_HEADER.size :])
        memory, results = self.target.memory, bytearray()
        status, done, at, loops = p.Status.OK, 0, 0, []
        try:
            while at < len(steps):
                op, width, operand, extra = steps[at]
                if done >= MAX_STEPS:
                    raise Fail(p.Status.TIMEOUT)
                if op in (p.Op.READ, p.Op.WRITE, p.Op.WAIT) and operand % width:
                    raise Fail(p.Status.BAD_ADDRESS)
                if op == p.Op.READ:
                    results += memory.read(cpu, operand, width)
                    self.target.cycles += 4
                elif op == p.Op.WRITE:
                    memory.write(cpu, operand, extra)
                    self.target.cycles += 4
                elif op == p.Op.DELAY:
                    self.target.cycles += operand
                elif op == p.Op.TIME:
                    results += struct.pack("<I", self.target.cycles & 0xFFFFFFFF)
                    self.target.cycles += 1
                elif op == p.Op.WAIT:
                    # Nothing changes a mock register but a write, so a wait is met at once
                    # or never.
                    timeout, mask, value = extra
                    held = int.from_bytes(memory.read(cpu, operand, width), "little")
                    if held & mask != value & mask:
                        self.target.cycles += timeout
                        raise Fail(p.Status.TIMEOUT)
                    results += struct.pack("<I", 0)
                    self.target.cycles += 8
                elif op == p.Op.REPEAT:
                    loops.append([at, operand])
                elif op == p.Op.END:
                    loops[-1][1] -= 1
                    if loops[-1][1] > 0:
                        at = loops[-1][0]
                    else:
                        loops.pop()
                else:
                    raise Fail(p.Status.UNSUPPORTED)
                if len(results) > limit:
                    raise Fail(p.Status.BAD_REQUEST)
                done += 1
                at += 1
        except Fail as failure:
            status = failure.status
        body = p.SEQUENCE_REPLY.pack(done, len(results)) + results
        if status != p.Status.OK:
            raise Fail(status, body)
        return body

    @staticmethod
    def parse(data):
        """A sequence's bytes as a list of steps, with its repeats checked to pair up."""
        steps, offset, depth = [], 0, 0
        while offset < len(data):
            op, width, _, operand = p.OP_HEADER.unpack_from(data, offset)
            offset += p.OP_HEADER.size
            extra = None
            if op in (p.Op.READ, p.Op.WRITE, p.Op.WAIT) and width not in p.WIDTHS:
                raise Fail(p.Status.BAD_REQUEST)
            if op == p.Op.WRITE:
                extra = data[offset : offset + width]
                offset += p.padded(width)
            elif op == p.Op.WAIT:
                if width > 8:
                    raise Fail(p.Status.BAD_REQUEST)
                (timeout,) = struct.unpack_from("<I", data, offset)
                size = p.padded(width)
                mask = int.from_bytes(data[offset + 4 : offset + 4 + width], "little")
                value = int.from_bytes(data[offset + 4 + size : offset + 4 + size + width], "little")
                extra = (timeout, mask, value)
                offset += 4 + 2 * size
            elif op == p.Op.REPEAT:
                depth += 1
                if operand < 1:
                    raise Fail(p.Status.BAD_REQUEST)
            elif op == p.Op.END:
                depth -= 1
            if depth < 0 or offset > len(data):
                raise Fail(p.Status.BAD_REQUEST)
            steps.append((op, width, operand, extra))
        if depth:
            raise Fail(p.Status.BAD_REQUEST)
        return steps

    HANDLERS: typing.ClassVar[dict] = {
        p.Type.HELLO: hello,
        p.Type.PING: ping,
        p.Type.RESET: reset,
        p.Type.QUIET: quiet,
        p.Type.READ: read,
        p.Type.WRITE: write,
        p.Type.RUN: run,
        p.Type.STOP: stop,
        p.Type.SEQUENCE: sequence,
        p.Type.SCREENSHOT: screenshot,
        p.Type.DEBUG: debug,
        p.Type.PAD: pad,
    }


def main():
    parser = argparse.ArgumentParser(description="A mock ps2mcp target.")
    parser.add_argument("--port", type=int, default=p.DEFAULT_PORT)
    options = parser.parse_args()

    async def serve():
        target = MockTarget()
        port = await target.start(port=options.port)
        print(f"ps2mcp-mock: listening on 127.0.0.1:{port}", flush=True)
        await target.server.serve_forever()

    try:
        asyncio.run(serve())
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
