"""Sequences: short lists of steps a target runs in one go, with nothing of the link between
them, so what's measured is the hardware and not the conversation.

A step is a dict, as an MCP client writes it:

    {"op": "read",  "address": "0x10003020", "width": 4, "label": "GIF_STAT"}
    {"op": "write", "address": "0x10003000", "width": 4, "value": 1}
    {"op": "delay", "cycles": 1000}
    {"op": "time"}
    {"op": "wait",  "address": ..., "width": 4, "mask": ..., "value": ..., "timeout": 100000}
    {"op": "repeat", "count": 8, "steps": [...]}
    {"op": "call",  "address": "0x00100000"}

read, time, wait and call each give a result; encode returns the bytes to send and a plan that
decode reads the results back with.
"""

import struct
from dataclasses import dataclass

from . import protocol as p

MAX_DEPTH = 4
MAX_RESULTS = 1 << 20


def number(value):
    """A number as a client may write it: an int, or text such as "0x10003000"."""
    if isinstance(value, bool):
        # A ValueError as every other bad step gives, for those that catch one.
        raise ValueError(f"not a number: {value!r}")  # noqa: TRY004
    if isinstance(value, int):
        return value
    return int(str(value).replace("_", ""), 0)


def hexadecimal(value, width):
    return f"0x{value:0{2 * width}x}"


@dataclass
class Result:
    op: str
    width: int
    label: str | None
    address: int | None = None


def _width(step, most=16):
    width = number(step.get("width", 4))
    if width not in p.WIDTHS or width > most:
        raise ValueError(f"a {step['op']}'s width is one of {[w for w in p.WIDTHS if w <= most]}")
    return width


def _value(step, key, width):
    value = number(step[key]) & ((1 << (8 * width)) - 1)
    return value.to_bytes(p.padded(width), "little")


def encode(steps):
    """The bytes of a list of steps, and the results they'll give, in order."""
    plan = []
    return _encode(steps, plan, 1), plan


def _encode(steps, plan, depth):
    out = bytearray()
    for step in steps:
        op = str(step.get("op", "")).lower()
        label = step.get("label")
        if op == "read":
            width, address = _width(step), number(step["address"])
            out += p.OP_HEADER.pack(p.Op.READ, width, 0, address)
            plan.append(Result("read", width, label, address))
        elif op == "write":
            width = _width(step)
            out += p.OP_HEADER.pack(p.Op.WRITE, width, 0, number(step["address"]))
            out += _value(step, "value", width)
        elif op == "delay":
            out += p.OP_HEADER.pack(p.Op.DELAY, 0, 0, number(step["cycles"]))
        elif op == "time":
            out += p.OP_HEADER.pack(p.Op.TIME, 4, 0, 0)
            plan.append(Result("time", 4, label))
        elif op == "wait":
            width, address = _width(step, most=8), number(step["address"])
            out += p.OP_HEADER.pack(p.Op.WAIT, width, 0, address)
            out += struct.pack("<I", number(step.get("timeout", 1_000_000)))
            mask = dict(step, mask=step.get("mask", -1))
            out += _value(mask, "mask", width) + _value(step, "value", width)
            plan.append(Result("wait", 4, label, address))
        elif op == "call":
            address = number(step["address"])
            out += p.OP_HEADER.pack(p.Op.CALL, 4, 0, address)
            plan.append(Result("call", 4, label, address))
        elif op == "repeat":
            if depth >= MAX_DEPTH:
                raise ValueError(f"repeats nest {MAX_DEPTH - 1} deep at most")
            count = number(step["count"])
            inner = []
            body = _encode(step["steps"], inner, depth + 1)
            if count < 1 or len(plan) + count * len(inner) > MAX_RESULTS:
                raise ValueError("a repeat's count is at least 1, and not so many results")
            out += p.OP_HEADER.pack(p.Op.REPEAT, 0, 0, count) + body
            out += p.OP_HEADER.pack(p.Op.END, 0, 0, 0)
            plan.extend(inner * count)
        else:
            raise ValueError(f"no such step: {step.get('op')!r}")
    return bytes(out)


def decode(plan, data):
    """The results a target sent, as dicts in the order of the plan. A sequence that failed
    part way gives the results it got to."""
    results = []
    offset = 0
    for result in plan:
        if offset + result.width > len(data):
            break
        value = int.from_bytes(data[offset : offset + result.width], "little")
        offset += result.width
        entry = {"op": result.op}
        if result.label:
            entry["label"] = result.label
        if result.address is not None:
            entry["address"] = hexadecimal(result.address, 4)
        if result.op == "read":
            entry["value"] = hexadecimal(value, result.width)
        elif result.op == "time":
            entry["cycles"] = value
        elif result.op == "wait":
            entry["waited"] = value
        else:
            entry["returned"] = hexadecimal(value, 4)
        results.append(entry)
    return results
