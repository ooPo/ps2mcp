"""The host's side held to the mock target, over a real socket."""

import asyncio
import json
import struct

import pytest
from mcp.server.mcpserver.exceptions import ToolError

from ps2mcp import protocol as p
from ps2mcp import sequence, server
from ps2mcp.mock import MockTarget
from ps2mcp.session import Session


def elf(entry=0x00100000):
    return b"\x7fELF" + bytes(20) + struct.pack("<I", entry) + bytes(24)


@pytest.fixture
async def session(tmp_path):
    session = server.configure("mock", tmp_path, tmp_path / "journal.jsonl")
    yield session
    await session.close()


async def call(name, **arguments):
    result = await server.server.call_tool(name, arguments)
    assert not result.is_error, result.content
    return result


async def refused(name, **arguments):
    """The words a tool refuses a call with."""
    with pytest.raises(ToolError) as refusal:
        await server.server.call_tool(name, arguments)
    return str(refusal.value)


async def structured(name, **arguments):
    return (await call(name, **arguments)).structured_content


async def test_the_guides(session):
    listed = (await call("guide")).content[0].text
    assert listed.startswith("game: ")
    text = (await call("guide", topic="game")).content[0].text
    assert "start_game" in text and "reboot" in text
    # Every tool a guide names is one the server has
    names = {tool.name for tool in await server.server.list_tools()}
    import re

    for name in set(re.findall(r"`([a-z_]+)`", text)):
        assert name in names or name in (
            "game",
            "mode",
            "general",
            "fpu",
            "cop0",
            "other",
            "vu0",
            "wait",
            "pc",
            "watchdog",
        ), name
    prompts = await server.server.list_prompts()
    assert [prompt.name for prompt in prompts] == ["game"]
    assert "no topic" in await refused("guide", topic="nothing")


async def test_hello(session):
    status = await structured("status")
    assert status["kind"] == "mock"
    assert "sequence" in status["capabilities"]
    assert status["identity"]["model"] == "mock"


async def test_memory_keeps_what_is_written(session):
    await call("write_memory", address="0x00100000", values=["0x11223344", 0x55667788])
    read = await structured("read_memory", address=0x80100000, count=2)
    assert read["values"] == ["0x11223344", "0x55667788"]
    read = await structured("read_memory", address="0x00100000", count=4, width=1)
    assert read["values"] == ["0x44", "0x33", "0x22", "0x11"]
    await call("write_memory", address="0x1f801000", values=[7], space="iop")
    assert (await structured("read_memory", address="0x1f801000", space="iop"))["values"] == ["0x00000007"]


async def test_a_wide_register(session):
    value = "0x0123456789abcdeffedcba9876543210"
    await call("write_memory", address="0x10003000", values=[value], width=16)
    assert (await structured("read_memory", address="0x10003000", width=16))["values"] == [value]


async def test_bad_addresses_are_explained(session):
    for arguments in ({"address": "0x40000000"}, {"address": "0x00100001"}):
        assert "nothing answers" in await refused("read_memory", **arguments)


async def test_dump(session, tmp_path):
    await session.write(p.Space.EE, 0x00200000, 0, b"hello, world")
    text = (await call("dump_memory", address="0x00200000", length=16)).content[0].text
    assert text.startswith("00200000  68 65 6c 6c 6f") and "hello, world" in text
    await call("dump_memory", address="0x00200000", length=3 << 20, save_to="dump/ram.bin")
    saved = (tmp_path / "dump/ram.bin").read_bytes()
    assert len(saved) == 3 << 20 and saved.startswith(b"hello, world")


async def test_a_target_with_a_small_payload(tmp_path):
    """A console's stub takes 16 KiB a frame; memory is moved in as many requests as it takes."""
    from ps2mcp.mock import MockTarget

    target = MockTarget(max_payload=16384)
    session = server.configure(f"127.0.0.1:{await target.start()}", tmp_path)
    try:
        data = bytes(i * 7 & 0xFF for i in range(100_000))
        await session.write(p.Space.EE, 0x00300000, 0, data)
        assert await session.read(p.Space.EE, 0x00300000, 0, len(data)) == data
        assert await session.read(p.Space.EE, 0x00300000, 4, 25_000) == data
        with pytest.raises(p.TargetError):
            await session.request(p.Type.READ, p.MEMORY_HEADER.pack(0, 0, 0, 0x00300000, 16384))
    finally:
        await session.close()
        await target.close()


async def test_measure(session, tmp_path):
    steps = [
        {"op": "time", "label": "before"},
        {"op": "write", "address": "0x10000000", "value": "0x1234"},
        {"op": "repeat", "count": 3, "steps": [
            {"op": "read", "address": "0x10000000", "label": "T0_COUNT"},
            {"op": "delay", "cycles": 100},
        ]},
        {"op": "wait", "address": "0x10000000", "mask": "0xff", "value": "0x34"},
        {"op": "time", "label": "after"},
    ]  # fmt: skip
    measured = await structured("measure", steps=steps, note="the mock's clock")
    results = measured["results"]
    assert [r["op"] for r in results] == ["time", "read", "read", "read", "wait", "time"]
    assert results[1] == {"op": "read", "label": "T0_COUNT", "address": "0x10000000",
                          "value": "0x00001234"}  # fmt: skip
    # The mock's costs: 1 a time, 4 a read or write, 8 a wait that's met, and the delays.
    assert results[5]["cycles"] - results[0]["cycles"] == 1 + 4 + 3 * (4 + 100) + 8
    # The same sequence again gives the same times, further on: the mock is deterministic.
    again = (await structured("measure", steps=steps))["results"]
    assert again[5]["cycles"] - again[0]["cycles"] == results[5]["cycles"] - results[0]["cycles"]

    entry = json.loads((tmp_path / "journal.jsonl").read_text().splitlines()[0])
    assert entry["kind"] == "measure" and entry["note"] == "the mock's clock"
    assert entry["target"]["model"] == "mock" and entry["result"]["results"] == results


async def test_a_sequence_that_fails_keeps_its_results(session):
    steps = [
        {"op": "read", "address": "0x00100000"},
        {"op": "wait", "address": "0x00100000", "value": 1, "timeout": 500},
        {"op": "read", "address": "0x00100000"},
    ]
    measured = await structured("measure", steps=steps)
    assert measured["failed"] == "TIMEOUT" and measured["steps_done"] == 1
    assert len(measured["results"]) == 1

    measured = await structured("measure", steps=[{"op": "time"}, {"op": "read", "address": "0x40000000"}])
    assert measured["failed"] == "BAD_ADDRESS" and len(measured["results"]) == 1


async def test_bad_steps_are_refused(session):
    for steps in ([{"op": "jump"}], [{"op": "read"}], [{"op": "read", "address": 0, "width": 3}]):
        assert "measure" in await refused("measure", steps=steps)


async def test_run(session, tmp_path):
    (tmp_path / "demo.elf").write_bytes(elf())
    outcome = await structured("run", path="demo.elf")
    assert outcome["state"] == "exited" and outcome["exit_code"] == 0
    assert outcome["output"] == f"mock: host:demo.elf is {len(elf())} bytes, entry 0x00100000\n"
    assert not session.files.open_files


async def test_a_program_in_a_folder_of_its_own(session, tmp_path):
    (tmp_path / "probe").mkdir()
    (tmp_path / "probe/demo.elf").write_bytes(elf())
    outcome = await structured("run", path="demo.elf", folder="probe")
    assert outcome["state"] == "exited" and "host:demo.elf" in outcome["output"]
    assert session.files.folder == tmp_path / "probe"
    assert "no file demo.elf" in await refused("run", path="demo.elf")
    assert "outside the server's root" in await refused("run", path="demo.elf", folder="..")
    entry = json.loads((tmp_path / "journal.jsonl").read_text().splitlines()[-1])
    assert entry["request"]["folder"] == "probe" and "host:demo.elf" in entry["result"]["output"]


async def test_a_program_run_several_times(session, tmp_path):
    (tmp_path / "demo.elf").write_bytes(elf())
    outcome = await structured("run", path="demo.elf", count=3)
    assert len(outcome["runs"]) == 3 and outcome["agreed"]
    assert all(run["state"] == "exited" for run in outcome["runs"])
    outcome = await structured("run", path="demo.elf", arguments=["--mock-hang"], timeout=0.2, count=3)
    assert len(outcome["runs"]) == 1 and not outcome["agreed"]
    await call("stop")
    assert "count is from 1" in await refused("run", path="demo.elf", count=0)


async def test_a_sequence_run_several_times(session):
    await call("write_memory", address=0x00200000, values=[7])
    steps = [{"op": "read", "address": 0x00200000}, {"op": "time"}]
    outcome = await structured("measure", steps=steps, count=4)
    assert len(outcome["runs"]) == 4
    assert all(run["results"][0]["value"] == outcome["runs"][0]["results"][0]["value"] for run in outcome["runs"])
    assert 0 not in outcome["varied"]
    assert outcome["agreed"] == (not outcome["varied"])


async def test_transfers(session, tmp_path):
    packets = [[0x01000101, 0x6C010000, n, n], [0, 0, 0, 0, 0, 0, 0, n]] if (n := 5) else []
    outcome = await structured(
        "transfer", channel="vif1", packets=packets, count=2, note="a try",
        fill=[{"address": 0x1100C000, "quadwords": 2, "words": [1, 2, 3, 4]}],
        read=[{"address": 0x1100C000, "quadwords": 2}, {"address": 0x00200000, "quadwords": 1}],
    )  # fmt: skip
    assert outcome["agreed"] and len(outcome["runs"]) == 2
    first, second = outcome["runs"][0]
    assert "failed" not in first and first["stat"] == "0x00000000"
    assert first["read"][0] == {"address": "0x1100c000", "values": ["0x00000004000000030000000200000001"] * 2}
    assert first["read"][1]["values"] == ["0x00000005000000056c01000001000101"]
    assert second["read"][1]["values"] == ["0x00000000000000000000000000000000"]
    entry = json.loads((tmp_path / "journal.jsonl").read_text().splitlines()[-1])
    assert entry["kind"] == "transfer" and entry["note"] == "a try"
    assert "whole quadwords" in await refused("transfer", channel="vif1", packets=[[1, 2, 3]])
    assert "channel is one of" in await refused("transfer", channel="spu", packets=[[0] * 4])


async def test_a_crash_comes_back_as_a_record(session, tmp_path):
    (tmp_path / "demo.elf").write_bytes(elf())
    outcome = await structured("run", path="host:demo.elf", arguments=["--mock-crash"])
    assert outcome["state"] == "crashed"
    crash = outcome["exception"]
    assert crash["what"] == "address error on a load" and crash["epc"] == "0x00100008"
    assert crash["bad_address"] == "0xdeadbeef"
    assert crash["registers"]["ra"] == "0x0000000000000000000000000000001f"


async def test_a_program_that_hangs(session, tmp_path):
    (tmp_path / "demo.elf").write_bytes(elf())
    outcome = await structured("run", path="demo.elf", arguments=["--mock-hang"], timeout=0.2)
    assert outcome["state"] == "running" and "entry" in outcome["output"]
    assert "`stop` it first" in await refused("run", path="demo.elf")
    # Memory can still be read while it runs: the mock is LIVE.
    await call("read_memory", address=0)
    await call("stop")
    assert (await structured("output"))["program"]["state"] == "stopped"
    assert (await structured("run", path="demo.elf"))["state"] == "exited"


async def test_run_until_a_marker(session, tmp_path):
    (tmp_path / "demo.elf").write_bytes(elf())
    outcome = await structured("run", path="demo.elf", arguments=["--mock-hang"], timeout=20, until="entry 0x")
    assert outcome["state"] == "running" and "entry 0x00100000" in outcome["output"]
    await call("stop")


async def test_what_cannot_be_run(session, tmp_path):
    (tmp_path / "notes.txt").write_text("not a program")
    # A path on the target's own devices is the target's to find, and the mock has none.
    assert "no such file" in await refused("run", path="mc0:/APPS/DEMO.ELF")
    # And the mock can't be left for another program.
    (tmp_path / "demo.elf").write_bytes(elf())
    assert "this target can't do that" in await refused("hand_over", path="demo.elf")
    assert "no file missing.elf" in await refused("hand_over", path="missing.elf")
    assert "no file missing.elf" in await refused("run", path="missing.elf")
    assert "BAD_REQUEST" in await refused("run", path="notes.txt")
    assert "outside the server's root" in await refused("run", path="../../etc/passwd")


async def test_a_breakpoint_holds_a_program(session, tmp_path):
    (tmp_path / "demo.elf").write_bytes(elf())
    assert (await structured("breakpoint", address="0x00100010"))["breakpoints"] == ["0x00100010"]
    outcome = await structured("run", path="demo.elf", timeout=5)
    assert outcome["state"] == "held"
    assert outcome["held"]["why"] == "a breakpoint" and outcome["held"]["pc"] == "0x00100010"
    # Held, its memory reads as the program's own: the break is out of it.
    assert (await structured("read_memory", address="0x00100010"))["values"] == ["0x00000000"]
    assert (await structured("registers"))["pc"] == "0x00100010"

    stepped = await structured("step", count=2)
    assert stepped["steps_done"] == 2 and stepped["held"] == {**stepped["held"], "why": "a step", "pc": "0x00100018"}
    await call("set_register", register="a0", value="0x1234")
    assert (await structured("registers"))["a0"] == "0x0000000000001234"

    # Sent on, it passes the breakpoint it was at and ends; the breakpoint is kept for the next run.
    await call("breakpoint", address="0x00100018")
    outcome = await structured("resume", timeout=5)
    assert outcome["state"] == "exited"
    outcome = await structured("run", path="demo.elf", timeout=5)
    assert outcome["held"]["pc"] == "0x00100010"
    outcome = await structured("resume", timeout=5)
    assert outcome["held"]["pc"] == "0x00100018"
    await call("stop")
    await call("breakpoint", address="0x00100010", remove=True)
    await call("breakpoint", address="0x00100018", remove=True)
    assert (await structured("run", path="demo.elf", timeout=5))["state"] == "exited"


async def test_a_program_held_at_its_entry_and_where_it_would_crash(session, tmp_path):
    (tmp_path / "demo.elf").write_bytes(elf())
    outcome = await structured("run", path="demo.elf", timeout=5, hold="entry")
    assert outcome["state"] == "held" and outcome["held"]["pc"] == "0x00100000"
    assert outcome["held"]["why"] == "the program's first instruction"
    assert (await structured("resume", timeout=5))["state"] == "exited"
    outcome = await structured("run", path="demo.elf", arguments=["--mock-crash"], timeout=5, hold="exception")
    assert outcome["state"] == "held" and outcome["held"]["why"] == "address error on a load"
    assert (await structured("status"))["program"]["state"] == "held"
    await call("stop")
    assert "no program is held" in await refused("registers")


async def test_a_running_program_is_halted(session, tmp_path):
    (tmp_path / "demo.elf").write_bytes(elf())
    assert (await structured("run", path="demo.elf", arguments=["--mock-hang"], timeout=0.2))["state"] == "running"
    outcome = await structured("halt")
    assert outcome["state"] == "held" and outcome["held"]["why"] == "a halt"
    assert (await structured("step"))["held"]["pc"] == "0x0010000c"
    assert (await structured("resume", timeout=5))["state"] == "exited"
    assert "no program is held" in await refused("halt")


async def test_a_watch_holds_a_program(session, tmp_path):
    (tmp_path / "demo.elf").write_bytes(elf())
    assert (await structured("watchpoint", address="0x00200006", length=4))["watch"] == {
        "address": "0x00200004", "length": 4, "access": "write"}  # fmt: skip
    outcome = await structured("run", path="demo.elf", timeout=5)
    assert outcome["state"] == "held"
    assert outcome["held"]["why"] == "the watch: a store to 0x00200004 or the 3 bytes after"
    assert outcome["held"]["pc"] == "0x00100010"
    # Sent on, it makes that access and is held at the next.
    outcome = await structured("resume", timeout=5)
    assert outcome["state"] == "held" and outcome["held"]["pc"] == "0x00100020"
    stepped = (await structured("step"))["held"]
    assert stepped["why"] == "a step" and stepped["pc"] == "0x00100024"
    assert (await structured("watchpoint", remove=True))["watch"] is None
    assert (await structured("resume", timeout=5))["state"] == "exited"
    assert (await structured("run", path="demo.elf", timeout=5))["state"] == "exited"
    assert "power of two" in await refused("watchpoint", address=0, length=3)
    watch = (await structured("watchpoint", address="0x00200004", value=2))["watch"]
    assert watch["value"] == "0x00000002" and watch["value_mask"] == "0xffffffff"
    outcome = await structured("run", path="demo.elf", timeout=5)
    assert outcome["held"]["why"] == "the watch: a store to 0x00200004 or the 3 bytes after, of 0x00000002"
    await call("watchpoint", remove=True)
    await call("stop")


async def test_other_registers(session, tmp_path):
    (tmp_path / "demo.elf").write_bytes(elf())
    assert "no program is held" in await refused("registers", group="fpu")
    assert (await structured("run", path="demo.elf", timeout=5, hold="entry"))["state"] == "held"
    await call("set_register", register="f2", value=1.5)
    await call("set_register", register="f3", value="0x40100000")
    await call("set_register", register="hi1", value=0x1234)
    await call("set_register", register="sa", value=5)
    fpu = await structured("registers", group="fpu")
    assert fpu["f2"] == {"bits": "0x3fc00000", "value": "1.5"} and fpu["f3"]["value"] == "2.25"
    assert await structured("registers", group="other") == {
        "hi1": "0x0000000000001234",
        "lo1": "0x0000000000000000",
        "sa": 5,
    }
    assert "status" in await structured("registers", group="cop0")
    await call("set_register", register="vf3", value="1.0, 2.0, 3.0, 4.0")
    await call("set_register", register="vi5", value=0x123)
    vu0 = await structured("registers", group="vu0")
    assert vu0["vf3"]["xyzw"] == ["1.0", "2.0", "3.0", "4.0"] and vu0["vi5"] == "0x0123" and "vpu_stat" in vu0
    assert "no register vf0" in await refused("set_register", register="vf0", value=1)


async def test_controller(session):
    held = await structured("controller", buttons=["cross", "Up"], left_stick=[1, -1])
    assert held["held"] == ["up", "cross"] and held["plugged"]
    assert session.mock.pads[0] == (1 << 4 | 1 << 14, (0x80, 0x80, 0xFF, 0x00))
    pressed = await structured("controller", buttons=["start"], seconds=0.01, port=2)
    assert pressed["held"] == [] and pressed["polls_meanwhile"] == 1
    assert session.mock.pads[1] == (0, (0x80, 0x80, 0x80, 0x80))
    assert (await structured("controller", unplug=True))["plugged"] is False
    assert session.mock.pads[0] is None
    assert "no button called" in await refused("controller", buttons=["x"])


async def test_reset_reconnects(session):
    await call("write_memory", address="0x00100000", values=[1])
    text = (await call("reset")).content[0].text
    assert "ps2mcp-mock" in text
    assert (await structured("read_memory", address="0x00100000"))["values"] == ["0x00000000"]


async def test_a_program_left_running_is_known_to_the_next_session(tmp_path):
    (tmp_path / "demo.elf").write_bytes(elf())
    mock = MockTarget()
    port = await mock.start()
    first = server.configure(f"127.0.0.1:{port}", tmp_path)
    await structured("run", path="demo.elf", arguments=["--mock-hang"], timeout=0.2)
    await first.close()
    second = server.configure(f"127.0.0.1:{port}", tmp_path)
    status = await structured("status")
    assert status["program"]["state"] == "running" and "program" not in status["identity"]
    assert "`stop` it first" in await refused("run", path="demo.elf")
    await call("stop")
    assert (await structured("run", path="demo.elf"))["state"] == "exited"
    await second.close()
    await mock.close()


async def test_a_second_connection_is_refused(tmp_path):
    mock = MockTarget()
    port = await mock.start()
    first = server.configure(f"127.0.0.1:{port}", tmp_path)
    await call("status")
    second = server.configure(f"127.0.0.1:{port}", tmp_path)
    assert "serving another connection" in await refused("status")
    await second.close()
    await first.close()
    third = server.configure(f"127.0.0.1:{port}", tmp_path)
    await call("status")
    await third.close()
    await mock.close()


async def test_reboot(session):
    await call("write_memory", address="0x00100000", values=[1])
    assert "reboot" in (await structured("status"))["capabilities"]
    outcome = await structured("reboot", wait=5)
    assert outcome["state"] == "rebooted" and outcome["back"] and "ps2mcp-mock" in outcome["stub"]
    assert (await structured("read_memory", address="0x00100000"))["values"] == ["0x00000000"]


@pytest.fixture
async def quick(tmp_path):
    """A mock of its own that's beside a game a fifth of a second after it's asked, and a
    session that looks for it ten times a second."""
    mock = MockTarget(game_delay=0.2)
    port = await mock.start()
    session = server.configure(f"127.0.0.1:{port}", tmp_path)
    session.game_poll = 0.1
    yield mock
    await session.close()
    await mock.close()


async def test_a_game_is_stayed_beside(session, tmp_path):
    # The server's own mock, at the pace a server keeps: it has to outlast the link's going.
    await call("write_memory", address="0x00100000", values=[1])
    assert "game" in (await structured("status"))["capabilities"]
    outcome = await structured("start_game")
    assert outcome == {"state": "beside the game", "watchdog": 180, "target": "ps2mcp-mock " + server.__version__}
    status = await structured("status")
    assert status["identity"]["mode"] == "game" and status["program"] == {"state": "running"}
    assert status["capabilities"] == ["memory_ee", "memory_iop", "live", "debug", "reset", "pad", "reboot"]
    # The game's memory, not what was there before it, and no more than a console would touch.
    assert (await structured("read_memory", address="0x00100000"))["values"] == ["0x00000000"]
    await call("write_memory", address="0x20200000", values=[0x1234])
    assert (await structured("read_memory", address="0x00200000"))["values"] == ["0x00001234"]
    await call("read_memory", address="0x70000000")
    await call("read_memory", address="0x10003000")
    await call("read_memory", address="0x12001000", width=8)
    assert "nothing answers at that address" in await refused("read_memory", address="0x14000000")
    assert "nothing answers at that address" in await refused("read_memory", address="0x30003000")
    await call("write_memory", address="0x1f801000", values=[7], space="iop")
    # Four kilobytes a request, so more comes in pieces.
    await call("write_memory", address="0x00300000", values=list(range(3000)))
    await call("dump_memory", address="0x00300000", length=12000, save_to="game.bin")
    assert (tmp_path / "game.bin").read_bytes() == b"".join(struct.pack("<I", n) for n in range(3000))
    # What there's nothing beside a game to do.
    (tmp_path / "demo.elf").write_bytes(elf())
    for name, arguments in (("run", {"path": "demo.elf"}), ("screenshot", {}), ("reset", {}),
                            ("measure", {"steps": [{"op": "time"}]}), ("start_game", {})):  # fmt: skip
        assert "this target can't do that" in await refused(name, **arguments), name
    assert (await structured("controller", buttons=["cross"]))["plugged"]
    # And the way back.
    outcome = await structured("reboot", wait=5)
    assert outcome["back"]
    status = await structured("status")
    assert "mode" not in status["identity"] and "game" in status["capabilities"]
    assert status["program"] == {"state": "idle"}
    assert (await structured("run", path="demo.elf"))["state"] == "exited"


async def test_a_game_is_held_and_sent_on(quick):
    assert (await structured("start_game"))["state"] == "beside the game"
    assert "no program is held" in await refused("registers")
    outcome = await structured("halt")
    assert outcome["state"] == "held" and outcome["held"]["why"] == "a halt"
    at = int(outcome["held"]["pc"], 16)
    assert 0x00100000 <= at < 0x00100040
    assert (await structured("registers"))["sp"] == "0x000000000000001d"
    await call("set_register", register="v0", value="0x55")
    assert (await structured("registers"))["v0"].endswith("55")
    stepped = (await structured("step"))["held"]
    assert stepped["why"] == "a step" and int(stepped["pc"], 16) == 0x00100000 + (at - 0x00100000 + 4) % 64
    # A breakpoint is met however long the game has been going round.
    await call("breakpoint", address="0x00100030")
    outcome = await structured("resume", timeout=5)
    assert outcome["state"] == "held" and outcome["held"] | {"ra": 0, "sp": 0} == {
        "why": "a breakpoint", "pc": "0x00100030", "instruction": "0x00000000", "ra": 0, "sp": 0}  # fmt: skip
    outcome = await structured("resume", timeout=5)  # and again, the next time round
    assert outcome["held"]["why"] == "a breakpoint" and outcome["held"]["pc"] == "0x00100030"
    await call("breakpoint", address="0x00100030", remove=True)
    await call("watchpoint", address="0x00200004")
    outcome = await structured("resume", timeout=5)
    assert outcome["held"]["why"].startswith("the watch: a store to 0x00200004")
    assert (await structured("watchpoint", remove=True))["watch"] is None
    # Sent on with nothing to stop it, a game is still running when the wait is over.
    assert (await structured("resume", timeout=0.3))["state"] == "running"
    assert (await structured("status"))["program"]["state"] == "running"
    assert (await structured("halt"))["state"] == "held"
    assert (await structured("reboot", wait=5))["back"]


async def test_a_game_that_crashes_is_held(quick):
    # While a host is there to be told: `status` says where and why without being asked twice.
    await call("start_game")
    quick.crash_game()
    await asyncio.sleep(0.05)  # the word of it is on its way
    held = (await structured("status"))["program"]
    assert held["state"] == "held" and held["held"]["why"] == "address error on a load"
    assert held["held"]["bad_address"] == "0xdeadbeef"
    assert (await structured("registers"))["ra"].endswith("1f")
    await call("reboot", wait=5)
    # And before any host is: the one that comes finds it held.
    assert (await structured("start_game", path="cdrom0:\\CRASH.ELF;1"))["state"] == "beside the game"
    held = (await structured("status"))["program"]
    assert held["state"] == "held" and held["held"]["why"] == "address error on a load"
    assert held["held"]["pc"] == "0x00100000"
    await call("reboot", wait=5)
    assert (await structured("status"))["program"] == {"state": "idle"}


async def test_a_game_that_cannot_be_stayed_beside(quick):
    assert "found no such program" in await refused("start_game", path="cdrom0:\\MISSING.ELF;1")
    assert "game" in (await structured("status"))["capabilities"]  # and the mock is still there
    # A game nothing comes back from, with the watch for a host that's set unless it's
    # turned off: the mock starts itself again when the time is up, and is as it was.
    outcome = await structured("start_game", path="cdrom0:\\NEVER.ELF;1", wait=1)
    assert outcome["state"] == "restarted without the game" and outcome["watchdog"] == 1
    assert "stopped answering" in outcome["seen"] and "started itself again" in outcome["seen"]
    status = await structured("status")
    assert "mode" not in status["identity"] and status["program"] == {"state": "idle"}
    # The same when it's there beside the game and no host comes: this one never says hello.
    await quick.connection.run(struct.pack("<BBH", p.Space.EE, p.RUN_GAME, 2) + b"cdrom0:\0" + b"1\0")
    await asyncio.sleep(0.5)
    assert quick.mode == "game"
    await asyncio.sleep(0.8)
    assert quick.mode == "normal"
    # Without the watch there's nothing to be done from here.
    server.session.game_grace = 0.5
    outcome = await structured("start_game", path="cdrom0:\\NEVER.ELF;1", wait=1, watchdog=False)
    assert outcome["state"] == "started, not answering" and outcome["watchdog"] == 0
    assert "stopped answering" in outcome["seen"] and "reset button" in outcome["seen"]
    assert "closed the link" in await refused("status")


async def test_a_hello_beside_a_game_ends_the_watch(quick):
    outcome = await structured("start_game", wait=1)
    assert outcome["state"] == "beside the game" and outcome["watchdog"] == 1
    await server.session.hang_up()
    await asyncio.sleep(1.5)  # past the time given, with no host there
    assert quick.mode == "game"
    assert (await structured("status"))["identity"]["mode"] == "game"
    assert (await structured("reboot", wait=5))["back"]


async def test_screenshot(session):
    image = (await call("screenshot")).content[0]
    assert image.type == "image" and image.mime_type == "image/png"


async def test_no_target(tmp_path):
    session = server.configure("127.0.0.1:1", tmp_path)
    assert "no target answers" in await refused("status")
    await session.close()


def test_sequence_round_trip():
    ops, plan = sequence.encode([
        {"op": "write", "address": 16, "width": 1, "value": 0x1FF},
        {"op": "repeat", "count": 2, "steps": [{"op": "read", "address": 16, "width": 8}]},
    ])  # fmt: skip
    assert ops[:12] == p.OP_HEADER.pack(p.Op.WRITE, 1, 0, 16) + b"\xff\0\0\0"
    assert [r.width for r in plan] == [8, 8]
    assert sequence.decode(plan, bytes(range(12))) == [
        {"op": "read", "address": "0x00000010", "value": "0x0706050403020100"}
    ]


def test_host_files_stay_inside_the_root(tmp_path):
    from ps2mcp.hostfiles import HostFiles

    files = HostFiles(tmp_path)
    assert files.path("host:a/b.bin") == tmp_path / "a/b.bin"
    with pytest.raises(PermissionError):
        files.path("host:../outside")
    reply = files.serve(p.Type.FILE_OPEN, struct.pack("<I", p.FILE_READ) + b"host:missing\0")
    assert p.STATUS.unpack(reply)[0] == p.Status.NOT_FOUND


async def test_status_says_what_a_target_last_did_by_itself(session):
    status = await structured("status")
    assert status["last"] is None and status["quiet"] is None
    session.mock.last = "a host asked for it while the loader was idle; the console was started again from its ROM"
    await session.hang_up()
    status = await structured("status")
    assert status["last"] == session.mock.last == status["identity"]["last"]


async def test_a_silence_that_was_agreed_is_told_as_one(session, tmp_path):
    (tmp_path / "demo.elf").write_bytes(elf())
    await structured("status")
    session.patience = 0.2
    session.mock.silent = True
    # Not agreed: the target has gone, as far as anyone can say
    words = await refused("read_memory", address="0x00100000")
    assert "no reply" in words and "agreed" not in words
    session.mock.silent = False
    outcome = await structured("run", path="demo.elf", arguments=["--mock-hang"], timeout=0.2, quiet=30)
    assert outcome["state"] == "running"
    assert 25 < (await structured("status"))["quiet"] <= 30 and session.mock.quiet == 30
    session.mock.silent = True
    words = await refused("read_memory", address="0x00100000")
    assert "quiet, as agreed" in words and "no reply" in words
    session.mock.silent = False
    await call("stop")
    assert (await structured("status"))["quiet"] is None
    assert "from 0" in await refused("run", path="demo.elf", quiet=-1)


async def test_a_target_watches_itself_only_once_asked(session, tmp_path):
    # The server's own session asks as it connects, and again after a reset
    await structured("status")
    assert session.mock.watching
    await call("reset")
    await structured("status")
    assert session.mock.watching
    # A target whose EE can't be told is connected to all the same
    session.mock.ee_lost = "deaf"
    await session.hang_up()
    assert (await structured("status"))["kind"] == "mock"
    session.mock.ee_lost = None
    # A session that only runs programs asks for none, and says so as its link begins: the
    # target is still for it, whoever had it before
    await session.hang_up()
    plain = Session("mock", tmp_path, None)
    plain.mock, plain.mock_port = session.mock, session.mock_port
    await plain.ensure()
    assert not plain.mock.watching
    await plain.quiet_for(30)
    assert not plain.mock.watching and plain.mock.quiet is None
    await plain.hang_up()


async def test_a_reset_the_ee_cannot_take(session, tmp_path):
    (tmp_path / "demo.elf").write_bytes(elf())
    await structured("run", path="demo.elf", arguments=["--mock-hang"], timeout=0.2)
    # A program that left nothing on the EE to ask, and that the IOP's write reaches
    session.mock.ee_lost = "reached"
    words = (await call("reset")).content[0].text
    assert "couldn't take" in words and "from its ROM" in words and "is back" in words
    assert (await structured("status"))["program"] == {"state": "idle"}
    # And one it doesn't: nothing is done, and the target still answers
    await structured("run", path="demo.elf", arguments=["--mock-hang"], timeout=0.2)
    session.mock.ee_lost = "deaf"
    for name in ("reset", "reboot"):
        words = await refused(name)
        assert "reset button" in words and "still answering" in words
    assert (await structured("read_memory", address="0x00010000", space="iop"))["values"]
