"""The host's end of a link to a target: requests and their replies, the target's events, its
requests for the host's files, and a journal of what was asked and answered."""

import asyncio
import datetime
import json
import math
import pathlib
import struct
import time

from . import protocol as p
from . import sequence
from .hostfiles import HostFiles

OUTPUT_KEPT = 1 << 20
REGISTERS = ("zero at v0 v1 a0 a1 a2 a3 t0 t1 t2 t3 t4 t5 t6 t7 "
             "s0 s1 s2 s3 s4 s5 s6 s7 t8 t9 k0 k1 gp sp fp ra").split()  # fmt: skip
CAUSES = {
    0: "interrupt", 1: "TLB modification", 2: "TLB miss on a load", 3: "TLB miss on a store",
    4: "address error on a load", 5: "address error on a store", 6: "bus error on a fetch",
    7: "bus error on data", 8: "syscall", 9: "breakpoint", 10: "reserved instruction",
    11: "coprocessor unusable", 12: "overflow", 13: "trap",
}  # fmt: skip


class Session:
    def __init__(self, target, root=".", journal=None):
        self.target = target
        self.files = HostFiles(root)
        self.journal = pathlib.Path(journal) if journal else None
        self.mock = None
        self.reader = self.writer = self.task = None
        self.pending = {}
        self.next_id = 1
        self.identity = {}
        self.capabilities = p.Cap(0)
        self.kind = None
        self.version = None
        self.max_payload = p.MAX_PAYLOAD
        self.output = ""
        self.output_read = 0
        self.run_start = 0
        self.program = {"state": "idle"}
        self.finished = asyncio.Event()  # the program ended, or was held
        self.breakpoints = {}  # address: the instruction a break is in the place of, or None
        self.stepped = False  # the hold that comes next is the end of a step
        self.watch_hit = 0
        self.watch_pc = None  # where the program is held by the watch, its access not yet made
        self.at_entry = False  # or the one asked for at the program's first instruction
        self.watch = None  # (address, length, what's caught, a value or None, its mask), if a watch is set
        self.game_grace = 120.0  # the seconds more a target is given to start itself again in, its watch over
        self.quiet_until = 0.0  # till when a silence has been agreed with whoever asked, by the clock
        self.watches = False  # the target is asked to watch itself as each link begins, or told not to
        self.patience = None  # the longest any reply is waited for, where that's to be cut short
        self.game_poll = 2.0  # the seconds between one try and the next at a target that's starting a game

    @property
    def quiet(self):
        """The seconds left of a silence that was agreed, or None."""
        left = self.quiet_until - time.monotonic()
        return round(left, 1) if left > 0 else None

    @property
    def connected(self):
        return self.writer is not None and not self.writer.is_closing()

    async def address(self):
        if self.target == "mock":
            if self.mock is None:
                from .mock import MockTarget

                self.mock = MockTarget()
                self.mock_port = await self.mock.start()
            return "127.0.0.1", self.mock_port
        host, _, port = self.target.partition(":")
        return host, int(port, 0) if port else p.DEFAULT_PORT

    async def ensure(self):
        """Connects and says hello, if that isn't done or the link has dropped since."""
        if self.connected:
            return
        host, port = await self.address()
        # A target serves one host at a time, and one that has just closed a connection may
        # refuse the next for a moment (a console beside a game did, for a few seconds): a
        # refusal is tried again, where no answer at all isn't.
        for wait in (1, 2, 3, None):
            try:
                self.reader, self.writer = await asyncio.wait_for(asyncio.open_connection(host, port), 5)
                break
            except ConnectionRefusedError as error:
                if wait is None:
                    raise ConnectionError(
                        f"no target answers at {host}:{port}: the connection was refused four times in six seconds ({error})"
                    ) from None
                await asyncio.sleep(wait)
            except (TimeoutError, OSError) as error:
                raise ConnectionError(f"no target answers at {host}:{port} ({error})") from None
        self.task = asyncio.create_task(self.receive(self.reader, self.writer))
        reply = await self.request(p.Type.HELLO, struct.pack("<HH", *p.VERSION), connect=False)
        major, minor, kind, capabilities = p.HELLO_REPLY.unpack_from(reply)
        if major not in p.VERSIONS_UNDERSTOOD:
            await self.close()
            raise ConnectionError(f"the target speaks version {major}.{minor} of the protocol")
        self.version = (major, minor)
        self.kind = p.Kind(kind).name.lower() if kind in list(p.Kind) else str(kind)
        self.capabilities = p.Cap(capabilities)
        self.identity = p.parse_identity(reply[p.HELLO_REPLY.size :])
        # What has the target's EE, which a session that has just begun can't know otherwise:
        # a program an earlier session left running is still there.
        if self.identity.pop("program", None) == "running" and self.program["state"] not in ("running", "held"):
            self.program = {"state": "running"}
        self.max_payload = min(p.MAX_PAYLOAD, int(str(self.identity.get("max_payload", p.MAX_PAYLOAD)), 0))
        # Beside a game, the game may be held already: by an exception it would have died
        # of, which holds it whether or not a host was there to be told
        # Each link says as it begins whether the target is to watch itself: one that started
        # afresh has forgotten, and one a session before this asked is told not to. A target
        # that can't be told (its EE has gone deaf) is still one to be connected to.
        if self.supports(p.Cap.QUIET):
            seconds = math.ceil(self.quiet or 0) if self.watches else p.QUIET_OFF
            try:
                await self.request(p.Type.QUIET, struct.pack("<I", seconds), connect=False)
            except (p.TargetError, TimeoutError):
                pass
        if self.identity.get("mode") == "game" and self.supports(p.Cap.DEBUG) and self.program["state"] != "held":
            try:
                if (await self.debug(p.Debug.STATE))[0]:
                    self.program = {"state": "held"}
            except (p.TargetError, TimeoutError):
                pass

    async def hang_up(self):
        """Drops the link, with the target left as it is."""
        if self.writer:
            self.writer.close()
        if self.task:
            self.task.cancel()
        self.reader = self.writer = self.task = None
        self.files.close_all()

    async def close(self):
        await self.hang_up()
        if self.mock:
            await self.mock.close()
            self.mock = None

    async def request(self, type_, payload=b"", timeout=10.0, connect=True):
        """Sends a request and returns its reply's body. Raises TargetError for a status other
        than OK, and ConnectionError or TimeoutError when no reply comes."""
        if connect:
            await self.ensure()
        if self.patience:
            timeout = min(timeout, self.patience)
        id_ = self.next_id
        self.next_id += 1
        future = self.pending[id_] = asyncio.get_running_loop().create_future()
        self.writer.write(p.Frame(type_, 0, id_, payload).pack())
        try:
            reply = await asyncio.wait_for(future, timeout)
        except TimeoutError:
            raise TimeoutError(f"no reply to {p.Type(type_).name} in {timeout:g} s") from None
        finally:
            self.pending.pop(id_, None)
        (status,) = p.STATUS.unpack_from(reply)
        if status != p.Status.OK:
            raise p.TargetError(status, reply[p.STATUS.size :])
        return reply[p.STATUS.size :]

    async def receive(self, reader, writer):
        try:
            while True:
                frame = await p.read_frame(reader)
                if frame.flags & p.FLAG_REPLY:
                    future = self.pending.get(frame.id)
                    if future and not future.done():
                        future.set_result(frame.payload)
                elif frame.flags & p.FLAG_EVENT:
                    self.event(frame)
                else:
                    reply = self.files.serve(frame.type, frame.payload)
                    writer.write(p.Frame(frame.type, p.FLAG_REPLY, frame.id, reply).pack())
        except (asyncio.IncompleteReadError, ConnectionError, OSError):
            pass
        finally:
            writer.close()
            for future in self.pending.values():
                if not future.done():
                    future.set_exception(ConnectionError("the target closed the link"))
            self.files.close_all()
            if self.program["state"] in ("running", "held"):
                self.program = {"state": "lost"}
                self.finished.set()

    def event(self, frame):
        if frame.type == p.Type.HELLO:
            # The target has a host already, and closes this link.
            for future in self.pending.values():
                if not future.done():
                    future.set_exception(
                        ConnectionError(
                            "the target is serving another connection, and takes one at a time: close that one first"
                        )
                    )
        elif frame.type == p.Type.TTY:
            self.output += frame.payload[4:].decode("utf-8", "replace")
            if len(self.output) > OUTPUT_KEPT:
                dropped = len(self.output) - OUTPUT_KEPT
                self.output = self.output[dropped:]
                self.output_read = max(0, self.output_read - dropped)
                self.run_start = max(0, self.run_start - dropped)
        elif frame.type == p.Type.EXIT:
            self.program = {"state": "exited", "exit_code": struct.unpack("<i", frame.payload)[0]}
            self.ended()
        elif frame.type == p.Type.EXCEPTION:
            self.program = {"state": "crashed", "exception": exception(frame.payload)}
            self.ended()
        elif frame.type == p.Type.HELD:
            self.program = dict(self.program, state="held")
            self.finished.set()

    def ended(self):
        """The program is gone, and the breaks that were in it with it."""
        self.breakpoints = dict.fromkeys(self.breakpoints)
        self.finished.set()

    def take_output(self):
        """The console output that's come since this was last called."""
        text = self.output[self.output_read :]
        self.output_read = len(self.output)
        return text

    def supports(self, capability):
        return bool(self.capabilities & capability)

    # What the tools are made of.

    async def read(self, space, address, width, count):
        """Reads values of a width, or bytes at a width of 0, in as many requests as the
        target's largest payload makes it."""
        await self.ensure()
        size = width or 1
        most = max(1, (self.max_payload - p.STATUS.size) // size)
        data = bytearray()
        for done in range(0, count, most):
            some = min(most, count - done)
            header = p.MEMORY_HEADER.pack(space, width, 0, address + done * size, some)
            data += await self.request(p.Type.READ, header)
        return bytes(data)

    async def write(self, space, address, width, data):
        await self.ensure()
        size = width or 1
        most = max(1, (self.max_payload - p.MEMORY_HEADER.size) // size) * size
        for done in range(0, len(data), most):
            piece = data[done : done + most]
            header = p.MEMORY_HEADER.pack(space, width, 0, address + done, len(piece) // size)
            await self.request(p.Type.WRITE, header + piece)

    async def measure(self, steps, interrupts_off=False, timeout=30.0, processor=p.Space.EE):
        """Runs a sequence. Returns its results, how many steps were done, and the status it
        ended with if that wasn't OK."""
        ops, plan = sequence.encode(steps)
        limit = sum(result.width for result in plan)
        flags = p.SEQUENCE_IRQ_OFF if interrupts_off else 0
        payload = p.SEQUENCE_HEADER.pack(processor, flags, 0, limit) + ops
        failed = None
        try:
            reply = await self.request(p.Type.SEQUENCE, payload, timeout)
        except p.TargetError as error:
            if len(error.body) < p.SEQUENCE_REPLY.size:
                raise
            failed, reply = error, error.body
        done, length = p.SEQUENCE_REPLY.unpack_from(reply)
        data = reply[p.SEQUENCE_REPLY.size : p.SEQUENCE_REPLY.size + length]
        return sequence.decode(plan, data), done, failed

    async def run(self, path, arguments=(), timeout=30.0, processor=p.Space.EE, until=None, hold=None):
        """Starts a program and waits for it to end, or to be held, or to print `until`, or
        for the timeout. Returns how things stand then, with what it printed. A module for
        the IOP is over once its start returns, and what it gives is the module's number and
        what the start returned. `hold` is "exception", for a program that's held where it
        would have crashed, or "entry", for one held at its first instruction as well."""
        await self.ensure()
        debugging = processor == p.Space.EE and self.supports(p.Cap.DEBUG)
        if (hold or self.breakpoints or self.watch) and not debugging:
            raise p.TargetError(p.Status.UNSUPPORTED)
        if debugging:
            # Breakpoints go in once the program is loaded: it's held at its entry for that.
            if self.watch:  # again, in case the target has been started afresh since
                await self.send_watch()
            flags = p.DEBUG_HOLD if hold or self.breakpoints else 0
            flags |= p.DEBUG_ENTRY if hold == "entry" or self.breakpoints else 0
            await self.debug(p.Debug.FLAGS, flags)
        self.breakpoints = dict.fromkeys(self.breakpoints)
        self.stepped = False
        self.watch_pc = None
        self.at_entry = debugging and bool(flags & p.DEBUG_ENTRY)  # the first hold is that one
        self.finished.clear()
        self.run_start = len(self.output)
        payload = struct.pack("<BBH", processor, 0, 1 + len(arguments))
        payload += b"".join(a.encode() + b"\0" for a in (path, *arguments))
        reply = await self.request(p.Type.RUN, payload, timeout=60)
        if processor == p.Space.IOP:
            module, result = struct.unpack_from("<ii", reply) if len(reply) >= 8 else (None, None)
            state = {"state": "loaded", "module": module, "start_returned": result}
            timeout = min(timeout, 0.5) if until is None else timeout
        else:
            self.program = {"state": "running", "path": path}
            state = None
        deadline = asyncio.get_running_loop().time() + timeout
        if state is None and self.breakpoints and hold != "entry":
            await self.wait(deadline, None)
            if self.program["state"] == "held":
                frame = await self.frame()
                self.at_entry = False
                if frame["pc"] not in self.breakpoints:  # one at the entry itself is a hold to keep
                    return await self.resume(deadline - asyncio.get_running_loop().time(), until, state, False)
        return await self.outcome(deadline, until, state)

    async def hand_over(self, path, arguments=()):
        """Has the target start a program in its own place. Once that's answered there's no
        target here, and the link is closed."""
        await self.ensure()
        if not self.supports(p.Cap.HAND_OVER):
            raise p.TargetError(p.Status.UNSUPPORTED)
        payload = struct.pack("<BBH", p.Space.EE, p.RUN_HAND_OVER, 1 + len(arguments))
        payload += b"".join(a.encode() + b"\0" for a in (path, *arguments))
        opened = self.files.next_fd
        await self.request(p.Type.RUN, payload, timeout=60)
        if path.lower().startswith("host:"):
            # The file is this side's to give: the link stays until the target has had it, or
            # has gone, or half a minute is up.
            deadline = asyncio.get_running_loop().time() + 30
            while self.task and not self.task.done() and asyncio.get_running_loop().time() < deadline:
                if self.files.next_fd != opened and not self.files.open_files:
                    await asyncio.sleep(1)
                    break
                await asyncio.sleep(0.05)
        await self.close()

    async def wait(self, deadline, until):
        while not self.finished.is_set() and asyncio.get_running_loop().time() < deadline:
            if until is not None and until in self.output[self.run_start :]:
                break
            await asyncio.sleep(0.02)

    async def outcome(self, deadline, until, state=None):
        """Waits as `run` does, and says how things stand: for a program that's held, where
        and why, with its breakpoints taken out of its memory while it waits."""
        await self.wait(deadline, until)
        outcome = dict(state or self.program, output=self.output[self.run_start :])
        self.output_read = len(self.output)
        if state is None and self.program["state"] == "held":
            await self.take_breakpoints()
            outcome["held"] = self.program["held"] = await self.held()
        return outcome

    async def stop(self):
        await self.request(p.Type.STOP)
        self.quiet_until = 0.0
        if self.program["state"] in ("running", "held"):
            self.program = {"state": "stopped"}
            self.ended()

    # The debugger. The target holds a program and sends it on; breakpoints are the host's
    # to keep: a break written over an instruction, which is put back while the program is
    # held, so that its memory reads as it is, and for the step that passes it.

    async def debug(self, what, argument=0, data=b""):
        """A DEBUG request. Returns whether a program is held, how many holds there have
        been, the flags, whether a program is running, and the frame of registers."""
        reply = await self.request(p.Type.DEBUG, p.DEBUG_HEADER.pack(what, argument) + data)
        return (*p.DEBUG_REPLY.unpack_from(reply), reply[p.DEBUG_REPLY.size :])

    async def send_watch(self):
        address, length, access, value, value_mask = self.watch or (0, 1, 0, None, 0)
        if value is not None:
            access |= p.WATCH_VALUE
        await self.debug(p.Debug.WATCH, access, struct.pack(
            "<IIII", address, -length & 0xFFFFFFFF, (value or 0) & 0xFFFFFFFF, value_mask))  # fmt: skip

    async def set_watch(self, address=0, length=4, access=0, value=None, value_mask=0xFFFFFFFF):
        """Sets the watch, or with nothing to catch takes it away. The target catches whole
        blocks of a power of two bytes: the address is rounded down to one."""
        await self.ensure()
        if not self.supports(p.Cap.DEBUG):
            raise p.TargetError(p.Status.UNSUPPORTED)
        if length < 1 or length & (length - 1):
            raise ValueError("a watch's length is a power of two")
        self.watch = (address & -length & 0xFFFFFFFF, length, access, value, value_mask) if access else None
        await self.send_watch()

    async def frame(self):
        """The held program's registers: a dict of name to value, with pc, hi, lo, status,
        cause and bad_address. Raises if none is held."""
        held, _, _, running, data = await self.debug(p.Debug.STATE)
        if not held:
            raise p.TargetError(p.Status.BAD_REQUEST, b"no program is held")
        self.watch_hit = running >> 8 & 3
        registers, status, cause, epc, bad_address, hi, lo = p.DEBUG_FRAME.unpack_from(data)
        frame = {name: int.from_bytes(registers[i * 16 : i * 16 + 16], "little") for i, name in enumerate(REGISTERS)}
        frame.update(pc=epc, hi=hi, lo=lo, status=status, cause=cause, bad_address=bad_address)
        return frame

    async def extra(self):
        """The held program's other registers: f0 to f31, fcr31, acc, fcr0, sa, hi1, lo1 as a
        dict, and COP0's as another, by name. Raises if none is held."""
        *_, data = await self.debug(p.Debug.EXTRA)
        values = p.DEBUG_EXTRA.unpack_from(data)
        extra = {f"f{i}": values[i] for i in range(32)}
        extra.update(zip(("fcr31", "acc", "fcr0", "sa", "hi1", "lo1"), values[32:38]))
        return extra, {name: values[38 + number] for number, name in COP0.items()}

    async def vu0(self):
        """VU0's registers while a program is held: vf0 to vf31 as 128 bits each, x lowest,
        and vi0 to vi15 in one dict; the control registers by name in another."""
        *_, data = await self.debug(p.Debug.VU0)
        vf, *rest = p.DEBUG_VU0.unpack_from(data)
        registers = {f"vf{i}": int.from_bytes(vf[i * 16 : i * 16 + 16], "little") for i in range(32)}
        registers.update({f"vi{i}": rest[i] & 0xFFFF for i in range(16)})
        return registers, {name: rest[number] for number, name in VU0_CONTROL.items()}

    async def set_register(self, name, value):
        if name in VU0_SET:
            registers, control = await self.vu0()
            registers[name] = value
            by_number = {number: control[name] for number, name in VU0_CONTROL.items()}
            await self.debug(p.Debug.VU0_SET, 0, p.DEBUG_VU0.pack(
                b"".join((registers[f"vf{i}"] & (1 << 128) - 1).to_bytes(16, "little") for i in range(32)),
                *(registers[f"vi{i}"] & 0xFFFF for i in range(16)), *(by_number.get(i, 0) for i in range(16, 32))))  # fmt: skip
            return
        if name in EXTRA_SET:
            extra, cop0 = await self.extra()
            extra[name] = value & ((1 << 64) - 1 if name in ("hi1", "lo1") else 0xFFFFFFFF)
            by_number = {number: cop0[name] for number, name in COP0.items()}
            await self.debug(p.Debug.EXTRA_SET, 0, p.DEBUG_EXTRA.pack(
                *(extra[f"f{i}"] for i in range(32)), extra["fcr31"], extra["acc"], extra["fcr0"], extra["sa"],
                extra["hi1"], extra["lo1"], *(by_number.get(i, 0) for i in range(32))))  # fmt: skip
            return
        frame = await self.frame()
        if name not in frame or name in ("zero", "cause", "bad_address"):
            raise ValueError(f"no register {name} to set")
        frame[name] = value
        registers = b"".join((frame[r] & (1 << 128) - 1).to_bytes(16, "little") for r in REGISTERS)
        data = p.DEBUG_FRAME.pack(registers, frame["status"], frame["cause"], frame["pc"] & 0xFFFFFFFF,
                                  frame["bad_address"], frame["hi"] & (1 << 64) - 1, frame["lo"] & (1 << 64) - 1)  # fmt: skip
        await self.debug(p.Debug.REGISTERS, 0, data)

    async def held(self):
        """Where a held program is, and why."""
        frame = await self.frame()
        pc, code = frame["pc"], frame["cause"] >> 2 & 31
        delay_slot = bool(frame["cause"] >> 31)
        try:
            (instruction,) = struct.unpack("<I", await self.read(p.Space.EE, pc, 4, 1))
        except p.TargetError:
            instruction = None
        entry, self.at_entry = self.at_entry, False
        if code == 23:
            caught = {1: "a load from", 2: "a store to", 3: "a load from and a store to"}.get(
                self.watch_hit, "an access to"
            )
            why = f"the watch: {caught} {sequence.hexadecimal(frame['bad_address'], 4)}"
            if self.watch and self.watch[1] > 1:
                why += f" or the {self.watch[1] - 1} bytes after"
            if self.watch and self.watch[3] is not None:
                why += f", of {sequence.hexadecimal(self.watch[3] & 0xFFFFFFFF, 4)}"
                if self.watch[4] != 0xFFFFFFFF:
                    why += f" in the bits {sequence.hexadecimal(self.watch[4], 4)}"
        elif code == 0:
            why = "a halt"
        elif entry and code == 9 and pc not in self.breakpoints:
            why = "the program's first instruction"
        elif self.stepped and code == 9:
            why = "a step"
        elif code == 9 and pc in self.breakpoints:
            why = "a breakpoint"
        elif code == 9:
            why = "a break instruction of the program's own"
        else:
            why = CAUSES.get(code, f"exception {code}")
        result = {"why": why, "pc": sequence.hexadecimal(pc, 4)}
        if instruction is not None:
            result["instruction"] = sequence.hexadecimal(instruction, 4)
        self.watch_pc = pc if code == 23 else None
        if code == 23 and self.watch and self.watch[3] is not None and self.watch_hit & 1:
            # A value is only known of a load once it's made: the hold comes after.
            result["note"] = "the load has been made: pc is a few instructions past the one that made it"
        elif code == 23:
            result["note"] = "pc is the instruction about to make the access, which hasn't been made"
        elif delay_slot:
            result["note"] = "the exception was in the delay slot after the branch at pc"
        if code not in (0, 9, 23):
            result["bad_address"] = sequence.hexadecimal(frame["bad_address"], 4)
        result["ra"] = sequence.hexadecimal(frame["ra"] & 0xFFFFFFFF, 4)
        result["sp"] = sequence.hexadecimal(frame["sp"] & 0xFFFFFFFF, 4)
        return result

    async def put_breakpoints(self):
        for address, original in self.breakpoints.items():
            if original is None:
                (word,) = struct.unpack("<I", await self.read(p.Space.EE, address, 4, 1))
                await self.write(p.Space.EE, address, 4, struct.pack("<I", p.BREAK))
                self.breakpoints[address] = word

    async def take_breakpoints(self):
        for address, original in self.breakpoints.items():
            if original is not None:
                await self.write(p.Space.EE, address, 4, struct.pack("<I", original))
                self.breakpoints[address] = None

    async def set_breakpoint(self, address, remove=False):
        if address % 4:
            raise ValueError("a breakpoint is at an instruction, a multiple of 4")
        await self.ensure()
        if not self.supports(p.Cap.DEBUG):
            raise p.TargetError(p.Status.UNSUPPORTED)
        running = self.program["state"] == "running"
        if remove:
            original = self.breakpoints.pop(address, None)
            if original is not None:
                await self.write(p.Space.EE, address, 4, struct.pack("<I", original))
        else:
            self.breakpoints.setdefault(address, None)
            if running:  # it's put in under the program as it runs
                await self.debug(p.Debug.FLAGS, p.DEBUG_HOLD)
                await self.put_breakpoints()

    async def one_step(self):
        """Steps the held program an instruction. Returns whether it came back held."""
        # Held by the watch, it's at the access that was caught, which the watch would catch
        # again: the watch is off for that one instruction.
        passing = self.watch_pc is not None and self.watch and (await self.frame())["pc"] == self.watch_pc
        self.watch_pc = None
        if passing:
            await self.debug(p.Debug.WATCH, 0, struct.pack("<II", 0, 0))
        self.finished.clear()
        self.program = dict(self.program, state="running")
        self.program.pop("held", None)
        self.stepped = True
        await self.debug(p.Debug.STEP)
        await self.wait(asyncio.get_running_loop().time() + 5, None)
        if passing and self.watch:
            await self.send_watch()
        return self.program["state"] == "held"

    async def step(self, count=1):
        """Steps the held program `count` instructions, or as many as leave it held."""
        done = 0
        while done < count and await self.one_step():
            done += 1
        outcome = dict(self.program, steps_done=done)
        if self.program["state"] == "held":
            outcome["held"] = self.program["held"] = await self.held()
        return outcome

    async def halt(self, timeout=3.0):
        """Holds the program that's running, where it is. Returns as `run` does: held, or
        still running if no thread of it ran in the time."""
        if self.program["state"] != "held":
            self.finished.clear()
            self.stepped = False
            await self.debug(p.Debug.HALT)
        self.run_start = self.output_read
        return await self.outcome(asyncio.get_running_loop().time() + timeout, None)

    async def resume(self, timeout=30.0, until=None, state=None, fresh=True):
        """Sends the held program on, and waits as `run` does."""
        deadline = asyncio.get_running_loop().time() + timeout
        if fresh:
            self.run_start = len(self.output)
        frame = await self.frame()
        if (frame["pc"] in self.breakpoints or frame["pc"] == self.watch_pc) and not await self.one_step():
            return await self.outcome(deadline, until, state)  # it ended in that step, or is in it yet
        await self.put_breakpoints()
        self.finished.clear()
        self.program = dict(self.program, state="running")
        self.program.pop("held", None)
        self.stepped = False
        await self.debug(p.Debug.CONTINUE)
        return await self.outcome(deadline, until, state)

    async def quiet_for(self, seconds):
        """Tells a target that this session has asked to watch itself how long a silence is
        to be let be, from now: 0 for its own time. Any other target is told nothing. The
        host's own note of it is kept either way."""
        was = self.quiet
        self.quiet_until = time.monotonic() + seconds if seconds else 0.0
        if self.watches and self.supports(p.Cap.QUIET) and (seconds or was):
            await self.request(p.Type.QUIET, struct.pack("<I", int(seconds)))

    async def reset(self, wait=120.0):
        """Resets the target, which drops the link, and connects again. Returns "afresh", or
        "rebooted" where the target's EE couldn't take a reset and the target started itself
        again from its ROM instead (its answer then says so): that's waited for `wait`
        seconds, and it's "rebooted" whether or not the target came back in them."""
        reply = await self.request(p.Type.RESET, struct.pack("<I", 0))
        self.quiet_until = 0.0
        self.program = {"state": "idle"}
        if len(reply) >= 4 and struct.unpack_from("<I", reply)[0] == p.RESET_BY_IOP:
            await self.hang_up()
            deadline = asyncio.get_running_loop().time() + wait
            while asyncio.get_running_loop().time() < deadline:
                try:
                    await self.ensure()
                    break
                except (ConnectionError, TimeoutError):
                    await asyncio.sleep(1)
            return "rebooted"
        if self.task:
            try:
                await asyncio.wait_for(asyncio.shield(self.task), 5)
            except (TimeoutError, asyncio.CancelledError):
                pass
        if self.writer:
            self.writer.close()
        self.writer = None
        delay = 0.05
        for _ in range(12):  # a console needs a few seconds to come back
            try:
                await self.ensure()
                return "afresh"
            except ConnectionError:
                await asyncio.sleep(delay)
                delay = min(delay * 2, 2)
        await self.ensure()
        return "afresh"

    async def reboot(self, wait=0.0):
        """Starts the target again from its ROM, which ends ps2mcp on it. Returns whether it
        answered again within `wait` seconds, as it does if it starts ps2mcp by itself."""
        if not self.supports(p.Cap.REBOOT):
            raise p.TargetError(p.Status.UNSUPPORTED, b"")
        await self.request(p.Type.RESET, struct.pack("<I", p.RESET_REBOOT))
        self.program = {"state": "idle"}
        if self.task:
            try:
                await asyncio.wait_for(asyncio.shield(self.task), 5)
            except (TimeoutError, asyncio.CancelledError):
                pass
        if self.writer:
            self.writer.close()
        self.writer = None
        deadline = asyncio.get_running_loop().time() + wait
        while asyncio.get_running_loop().time() < deadline:
            try:
                await self.ensure()
                return True
            except (ConnectionError, TimeoutError):
                await asyncio.sleep(1)
        return False

    async def start_game(self, path=p.DISC_PROGRAM, wait=180.0, watchdog=0):
        """Has the target start a game with ps2mcp beside it. The target that answered goes,
        and one that says it's beside a game comes at the same address once the game has
        settled. `watchdog` is the seconds the target gives a host to say hello there before
        it starts itself again from its ROM, for a target that can; 0 is for ever. Returns
        what was seen in `wait` seconds: whether the one beside the game answered
        ("answering"), how long after the asking the target that was there last answered
        ("before_last") and first didn't ("gone"), each None if it never did, the seconds
        the target was given ("watchdog", 0 if it took none), and whether what answered
        after the quiet was the target as it starts ("restarted")."""
        await self.ensure()
        if not self.supports(p.Cap.GAME):
            raise p.TargetError(p.Status.UNSUPPORTED)
        watchdog = int(watchdog) if self.supports(p.Cap.WATCHDOG) else 0
        arguments = [path] + ([str(watchdog)] if watchdog else [])
        payload = struct.pack("<BBH", p.Space.EE, p.RUN_GAME, len(arguments))
        payload += b"".join(argument.encode() + b"\0" for argument in arguments)
        await self.request(p.Type.RUN, payload, timeout=60)
        await self.hang_up()
        self.program = {"state": "idle"}
        self.breakpoints = {}
        self.watch = None
        clock = asyncio.get_running_loop().time
        asked = clock()
        seen = {"answering": False, "before_last": None, "gone": None, "watchdog": watchdog, "restarted": False}
        # With a watch set the target has a while more, to start itself again and say so
        while clock() < asked + wait + (self.game_grace if watchdog else 0):
            await asyncio.sleep(self.game_poll)
            try:
                await self.ensure()
            except (ConnectionError, TimeoutError):
                if seen["gone"] is None:
                    seen["gone"] = clock() - asked
                continue
            if self.identity.get("mode") == "game":
                seen["answering"] = True
                break
            if seen["gone"] is not None:
                # Quiet, and now as it starts: it started itself again, with no host come
                seen["restarted"] = True
                break
            # What answered is what was there before, until the game restarts the IOP
            seen["before_last"] = clock() - asked
            await self.hang_up()
        return seen

    async def screenshot(self, rectangle=None):
        """The picture as (width, height, RGBA bytes). `rectangle`, for a target that can't
        tell what's being shown, says where in the GS's memory to look: (base, buffer width in
        units of 64 pixels, the GS's pixel format, x, y, width, height)."""
        payload = struct.pack("<I", 0)
        if rectangle:
            payload += struct.pack("<IHHHHHH", *rectangle)
        reply = await self.request(p.Type.SCREENSHOT, payload, timeout=30)
        width, height, form = struct.unpack_from("<HHI", reply)
        return width, height, rgba(form, reply[8:], width * height)

    async def pad(self, port, plugged, buttons=0, sticks=(0x80, 0x80, 0x80, 0x80)):
        """Puts a controller in a port, 0 or 1, with these buttons down, or takes it out.
        Returns whether anything on the target is there to read it, and how many times the
        port has been asked what's pressed."""
        await self.ensure()
        if not self.supports(p.Cap.PAD):
            raise p.TargetError(p.Status.UNSUPPORTED)
        reply = await self.request(p.Type.PAD, p.PAD.pack(port, plugged, buttons, *sticks))
        read, polls = p.PAD_REPLY.unpack_from(reply)
        return bool(read), polls

    async def display(self):
        """The GS's display registers as the program has written them: a dict of name to
        value for those written, and how many writes there have been."""
        reply = await self.request(p.Type.DISPLAY, timeout=10)
        written, count = struct.unpack_from("<II", reply)
        values = struct.unpack_from("<16Q", reply, 8)
        return {name: values[i] for i, name in enumerate(GS_DISPLAY) if written >> i & 1}, count

    def record(self, kind, request, result, note=""):
        """Adds what was asked and answered to the journal, with what it was asked of."""
        if self.journal is None:
            return
        entry = {
            "time": datetime.datetime.now(datetime.UTC).isoformat(timespec="seconds"),
            "target": {"kind": self.kind, "address": self.target, **self.identity},
            "kind": kind,
            "request": request,
            "result": result,
        }
        if note:
            entry["note"] = note
        self.journal.parent.mkdir(parents=True, exist_ok=True)
        with self.journal.open("a") as file:
            file.write(json.dumps(entry) + "\n")


def exception(payload):
    """An EXCEPTION event as a dict: what happened, where, and the registers."""
    cpu, cause, epc, bad_address, status = p.EXCEPTION_HEADER.unpack_from(payload)
    size = 16 if cpu == p.Space.EE else 4
    data = payload[p.EXCEPTION_HEADER.size :]
    registers = {
        name: sequence.hexadecimal(int.from_bytes(data[i * size : (i + 1) * size], "little"), size)
        for i, name in enumerate(REGISTERS)
        if (i + 1) * size <= len(data)
    }
    code = (cause >> 2) & 31
    return {
        "cpu": "ee" if cpu == p.Space.EE else "iop",
        "what": CAUSES.get(code, f"exception {code}"),
        "cause": sequence.hexadecimal(cause, 4),
        "epc": sequence.hexadecimal(epc, 4),
        "bad_address": sequence.hexadecimal(bad_address, 4),
        "status": sequence.hexadecimal(status, 4),
        "registers": registers,
    }


# The GS's privileged registers from 0x12000000, 16 bytes apart: the ones that can't be read.
# The COP0 registers a console gives, by number.
COP0 = {0: "index", 1: "random", 2: "entrylo0", 3: "entrylo1", 4: "context", 5: "pagemask", 6: "wired",
        8: "badvaddr", 9: "count", 10: "entryhi", 11: "compare", 12: "status", 13: "cause", 14: "epc",
        15: "prid", 16: "config", 23: "badpaddr", 24: "bpc", 25: "perf", 28: "taglo", 29: "taghi",
        30: "errorepc"}  # fmt: skip
# The registers beyond a frame's that can be set.
EXTRA_SET = {f"f{i}" for i in range(32)} | {"fcr31", "acc", "sa", "hi1", "lo1"}

# VU0's control registers as the EE numbers them.
VU0_CONTROL = {16: "status", 17: "mac", 18: "clipping", 20: "r", 21: "i", 22: "q", 26: "tpc", 27: "cmsar0",
               28: "fbrst", 29: "vpu_stat", 31: "cmsar1"}  # fmt: skip
VU0_SET = {f"vf{i}" for i in range(1, 32)} | {f"vi{i}" for i in range(1, 16)}

GS_DISPLAY = ("PMODE", "SMODE1", "SMODE2", "SRFSH", "SYNCH1", "SYNCH2", "SYNCV", "DISPFB1",
              "DISPLAY1", "DISPFB2", "DISPLAY2", "EXTBUF", "EXTDATA", "EXTWRITE", "BGCOLOR", "0x120000f0")  # fmt: skip

# The GS's pixel formats as a target sends them, 0x100 and the PSM: bytes a pixel.
GS_FORMATS = {0x00: 4, 0x30: 4, 0x01: 3, 0x31: 3, 0x02: 2, 0x0A: 2, 0x32: 2, 0x3A: 2}


def rgba(form, pixels, count):
    """A picture's pixels as four bytes each, opaque, from the form a target sent them in."""
    size = 4 if form == 0 else GS_FORMATS.get(form & 0xFF) if form & 0x100 else None
    if size is None or len(pixels) < count * size:
        raise ConnectionError("the target sent a picture in a form this doesn't know")
    out = bytearray(count * 4)
    if size == 4:
        out[:] = pixels[: count * 4]
    elif size == 3:
        for channel in range(3):
            out[channel::4] = pixels[channel : count * 3 : 3]
    else:
        for i, (value,) in enumerate(struct.iter_unpack("<H", pixels[: count * 2])):
            out[4 * i] = (value & 31) * 255 // 31
            out[4 * i + 1] = (value >> 5 & 31) * 255 // 31
            out[4 * i + 2] = (value >> 10 & 31) * 255 // 31
    out[3::4] = b"\xff" * count  # the GS's alpha is its own business: 0x80 is opaque there
    return bytes(out)
