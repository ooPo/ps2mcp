"""The wire protocol between the host and a target, as docs/protocol.md describes it.

A target is anything that answers this protocol: the resident stub on a console, an emulator's
debug server, or the mock in mock.py. Everything is little-endian, as the PS2 is.
"""

import asyncio
import enum
import struct
from dataclasses import dataclass

MAGIC = b"P2MC"
VERSION = (1, 0)
# What's answered as well: version 0.1 was this protocol while it was being written, and the
# console's sides of that time say which of it they have by their capabilities.
VERSIONS_UNDERSTOOD = (1, 0)
DEFAULT_PORT = 0x4D43  # "MC"
MAX_PAYLOAD = 16 << 20

HEADER = struct.Struct("<4sHHII")  # magic, type, flags, id, payload length
STATUS = struct.Struct("<i")

FLAG_REPLY = 1  # answers the request of the same id
FLAG_EVENT = 2  # wants no answer


class Type(enum.IntEnum):
    # The session.
    HELLO = 0x0001
    PING = 0x0002
    RESET = 0x0003
    QUIET = 0x0004
    # Memory.
    READ = 0x0101
    WRITE = 0x0102
    # Programs.
    RUN = 0x0201
    STOP = 0x0202
    # Measurement.
    SEQUENCE = 0x0301
    # The host's files, asked for by the target.
    FILE_OPEN = 0x0401
    FILE_CLOSE = 0x0402
    FILE_READ = 0x0403
    FILE_WRITE = 0x0404
    FILE_SEEK = 0x0405
    # Events, from the target.
    TTY = 0x0501
    EXIT = 0x0502
    EXCEPTION = 0x0503
    # Video.
    SCREENSHOT = 0x0601
    DISPLAY = 0x0602
    DEBUG = 0x0701
    HELD = 0x0702
    PAD = 0x0801


class Status(enum.IntEnum):
    OK = 0
    UNSUPPORTED = -1
    BAD_REQUEST = -2
    BAD_ADDRESS = -3
    BUSY = -4
    TIMEOUT = -5
    NOT_FOUND = -6
    IO = -7
    FAULT = -8


class Cap(enum.IntFlag):
    """What a target can do, as the bits of HELLO's capabilities."""

    MEMORY_EE = 1 << 0
    MEMORY_IOP = 1 << 1
    RUN_EE = 1 << 2
    RUN_IOP = 1 << 3
    SEQUENCE = 1 << 4
    CALL = 1 << 5
    SCREENSHOT = 1 << 6
    LIVE = 1 << 7  # memory can be reached while a program runs
    DEBUG = 1 << 8  # halting, stepping, breakpoints
    SAVESTATE = 1 << 9
    DETERMINISTIC = 1 << 10  # the same requests give the same answers and times
    HOST_FILES = 1 << 11
    RESET = 1 << 12
    SEQUENCE_IOP = 1 << 13  # SEQUENCE for the IOP too
    DISPLAY = 1 << 14  # DISPLAY: the GS's display registers as written
    PAD = 1 << 15  # PAD: a controller of the target's own making
    HAND_OVER = 1 << 16  # RUN's flag for a program that takes the target's place
    REBOOT = 1 << 17  # RESET's mode 1: the target started again from its ROM
    GAME = 1 << 18  # RUN's flag for a game started with ps2mcp beside it
    WATCHDOG = 1 << 19  # and its second argument: the seconds a host is given to say hello beside the game
    QUIET = 1 << 20  # QUIET: the target can watch itself, when a host asks it to


QUIET_OFF = 0xFFFFFFFF  # QUIET's seconds: the target isn't to watch itself
RESET_REBOOT = 1  # RESET's mode: the whole target from its ROM, ps2mcp gone with it
RESET_BY_IOP = 2  # in RESET's answer: the EE couldn't take it, and the IOP started the target again from its ROM
RUN_HAND_OVER = 1  # RUN's flag: the program has the target from here on, for good
RUN_GAME = 2  # RUN's flag: a game, with the target coming back beside it and able to do less
DISC_PROGRAM = "cdrom0:"  # the path, for a game, that means the program the disc itself names


class Debug(enum.IntEnum):
    """What a DEBUG request asks."""

    STATE = 0
    FLAGS = 1
    REGISTERS = 2
    CONTINUE = 3
    STEP = 4
    HALT = 5
    WATCH = 6
    EXTRA = 7
    EXTRA_SET = 8
    VU0 = 9
    VU0_SET = 10


DEBUG_HOLD = 1  # an exception holds the program, and doesn't end it
DEBUG_ENTRY = 2  # the next program is held at its first instruction
WATCH_READ, WATCH_WRITE = 1, 2  # what a watch catches
WATCH_VALUE = 4  # and only when what's loaded or stored is a value

# PAD: the port, whether a controller's there, its buttons and its sticks; the reply.
PAD = struct.Struct("<BBH4B")
PAD_REPLY = struct.Struct("<II")
# A controller's buttons, in the order of PAD's bits.
BUTTONS = ("select", "l3", "r3", "start", "up", "right", "down", "left",
           "l2", "r2", "l1", "r1", "triangle", "circle", "cross", "square")  # fmt: skip
DEBUG_HEADER = struct.Struct("<II")  # what to do, an argument
DEBUG_REPLY = struct.Struct("<IIII")  # held, holds so far, flags, a program is running
# The registers a frame hasn't: 32 of the FPU's, FCR31, its accumulator, FCR0, the shift
# amount, HI1, LO1, and COP0's 32.
DEBUG_EXTRA = struct.Struct("<32IIIIIQQ32I")
# VU0's registers: vf0 to vf31 of 16 bytes, x first; vi0 to vi15; the control registers 16 to 31.
DEBUG_VU0 = struct.Struct("<512s16I16I")
DEBUG_FRAME = struct.Struct("<512sIIIIQQ")  # 32 registers of 16 bytes, Status, Cause, EPC, BadVAddr, HI, LO
BREAK = 0x0000000D  # the instruction a breakpoint is


class Kind(enum.IntEnum):
    CONSOLE = 1
    EMULATOR = 2
    MOCK = 3


class Space(enum.IntEnum):
    EE = 0
    IOP = 1


class Op(enum.IntEnum):
    """A step of a SEQUENCE."""

    READ = 1
    WRITE = 2
    DELAY = 3
    TIME = 4
    WAIT = 5
    REPEAT = 6
    END = 7
    CALL = 8


OP_HEADER = struct.Struct("<BBHI")  # op, width, reserved, operand
SEQUENCE_HEADER = struct.Struct("<BBHI")  # cpu, flags, reserved, result limit
SEQUENCE_REPLY = struct.Struct("<II")  # steps done, result bytes
SEQUENCE_IRQ_OFF = 1
WIDTHS = (1, 2, 4, 8, 16)

# FILE_OPEN's flags.
FILE_READ, FILE_WRITE, FILE_APPEND, FILE_CREATE, FILE_TRUNCATE = 1, 2, 4, 8, 16

HELLO_REPLY = struct.Struct("<HHIQ")  # version, kind, capabilities; identity text follows
MEMORY_HEADER = struct.Struct("<BBHII")  # space, width, reserved, address, count
EXCEPTION_HEADER = struct.Struct("<B3xIIII")  # cpu, cause, epc, bad address, status


class TargetError(Exception):
    """A target answered a request with a status other than OK."""

    def __init__(self, status, body=b""):
        try:
            self.status = Status(status)
            name = self.status.name
        except ValueError:
            self.status = status
            name = str(status)
        self.body = body
        super().__init__(name)


@dataclass
class Frame:
    type: int
    flags: int
    id: int
    payload: bytes

    def pack(self):
        return HEADER.pack(MAGIC, self.type, self.flags, self.id, len(self.payload)) + self.payload


async def read_frame(reader: asyncio.StreamReader) -> Frame:
    magic, type_, flags, id_, length = HEADER.unpack(await reader.readexactly(HEADER.size))
    if magic != MAGIC or length > MAX_PAYLOAD:
        raise ConnectionError("not a ps2mcp frame")
    return Frame(type_, flags, id_, await reader.readexactly(length))


def padded(width):
    """The bytes a value of a width takes in a sequence: whole words."""
    return (width + 3) & ~3


def identity_text(identity: dict) -> bytes:
    return "".join(f"{key}={value}\n" for key, value in identity.items()).encode()


def parse_identity(text: bytes) -> dict:
    lines = text.decode("utf-8", "replace").splitlines()
    return dict(line.split("=", 1) for line in lines if "=" in line)
