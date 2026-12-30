#!/usr/bin/env python3
"""Use real Z80 I/O to exercise the optional RRD 1.1."""

import base64
import tempfile
from pathlib import Path

import emu_test_proc
from test_gdg_cksw import _find_exe, check
from test_cmt_snapshot import PipeEmu

CHIP = 0x80000
CODE = 0x3000
BUFFER = 0x4000


def start(exe, directory, image=None, discard=False):
    directory.mkdir()
    ini = directory / "rrd.ini"
    ini.write_text(
        "[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n"
        "[RRD11]\n"
        f"enabled = {int(image is not None)}\ndiscard = {int(discard)}\n"
        + (f"filepath = {image.as_posix()}\n" if image is not None else ""),
        encoding="utf-8",
    )
    emu = PipeEmu(exe, directory, ini, stderr_path=directory / "stderr.log")
    emu.call("pause")
    emu.call("set_speed", {"mode": "max"})
    return emu


def output(port, value):
    # LD BC,port / LD A,value / OUT (C),A
    return bytes((0x01, port & 255, port >> 8, 0x3E, value, 0xED, 0x79))


def seek(address, page):
    # The high byte of BC is wired to A8–A15 on OUT (C),A.
    return (output(0xE8, page) + output(0xE9, address >> 16)
            + output((address & 0xFF00) | 0xEB, address & 255))


def flash(address, value):
    return seek(CHIP + address, 1) + output(0xEA, value)


def command(value):
    return flash(0x5555, 0xAA) + flash(0x2AAA, 0x55) + flash(0x5555, value)


def run_code(emu, code, frames=1):
    emu.call("mem_write", {"addr": CODE, "data_hex": (b"\xF3" + code + b"\x18\xFE").hex()})
    emu.call("set_register", {"reg": "PC", "value": CODE})
    emu.call("run", {"frames": frames})


def input_to_memory(address):
    # IN A,(FAh), using A as the high address byte, and LD (address),A.
    return bytes((0xDB, 0xFA, 0x32, address & 255, address >> 8))


def memory(emu, size):
    result = emu.call("mem_read", {"addr": BUFFER, "len": size})
    return base64.b64decode(result["data_b64"])


def state(emu):
    return emu.call("media_state")["rrd11"]


def check_debugger(emu):
    chips = [region for region in emu.call("regions_list")["regions"]
             if region["kind"] == "rrd_chip"]
    check([(region["sub_id"], region["writable"]) for region in chips] ==
          [(chip, False) for chip in range(4)], "debugger lists four read-only RRD chips")
    for region, offset, expected in zip(chips, (0x12FF, 0x101, 0x204, 0x23),
                                         (0x11, 0x55, 0x66, 0x42)):
        result = emu.call("region_read", {"region_id": region["id"], "offset": offset, "length": 1})
        check(base64.b64decode(result["data_b64"]) == bytes([expected]),
              f"debugger reads IC{10 + region['sub_id']}")
    run_code(emu, seek(0x12FF, 0))
    result = emu.call("watch_eval", {"expr": "port[0xE9]"})
    check(result["value_int"] == 0x11 and state(emu)["counter"] == 0x12FF,
          "debugger port probe does not increment the RRD counter")


def main():
    emu_test_proc.install(deadline_s=180)
    exe = _find_exe("mz800emu")
    if exe is None:
        return 77
    with tempfile.TemporaryDirectory(prefix="mz_rrd11_") as name:
        root = Path(name)
        image = root / "payload.rrd"
        image.write_bytes(b"\xff" * (4 * CHIP))
        invalid = root / "bad.rrd"
        invalid.write_bytes(b"\x00" * (4 * CHIP - 1))
        emu = start(exe, root / "invalid", invalid)
        try:
            check(not state(emu)["connected"], "invalid image size rejected")
        finally:
            emu.close()
        snapshot = root / "erase.zip"
        recording = root / "erase.mzr"
        emu = start(exe, root / "first", image)
        try:
            check(state(emu)["connected"], "valid 2 MiB image mounted")
            # OTIR writes three bytes. The B register changes on each I/O
            # cycle. Only the address-load port consumes those high bits.
            emu.call("mem_write", {"addr": BUFFER, "data_hex": "112233"})
            block_out = bytes.fromhex("21004001ea03edb3")
            block_in = bytes.fromhex("21034001f903edb2")
            run_code(emu, seek(0x12FF, 0) + block_out + seek(0x12FF, 0) + block_in)
            check(memory(emu, 6) == bytes.fromhex("112233112233"), "OTIR and INIR use the correct address")
            check(state(emu)["counter"] == 0x1302, "carry through the low byte")
            run_code(emu, seek(CHIP + 0x101, 0) + output(0xEA, 0x55)
                     + seek(0x204, 1) + output(0xEA, 0x66))
            run_code(emu, command(0x90) + seek(CHIP, 1)
                     + input_to_memory(BUFFER) + input_to_memory(BUFFER + 1))
            check(memory(emu, 2) == b"\x01\xa4", "original Am29F040 ID")
            emu.call("reset")
            emu.call("run", {"frames": 1})
            run_code(emu, seek(CHIP, 1) + input_to_memory(BUFFER))
            check(memory(emu, 1) == b"\x01", "CPU reset preserves the Flash ID mode")
            run_code(emu, flash(0, 0xF0) + command(0xA0) + flash(0x23, 0x42))
            run_code(emu, seek(CHIP + 0x23, 1) + input_to_memory(BUFFER))
            check(memory(emu, 1) == b"\x42", "programmed Flash byte")
            check_debugger(emu)
            run_code(emu, command(0x80) + command(0x30))
            check(state(emu)["busy"], "sector erase remains busy")
            emu.call("snapshot_save", {"path": str(snapshot)})
            emu.call("replay_record_start", {"path": str(recording), "hash_interval": 1})
            emu.call("run", {"frames": 75})
            check(not state(emu)["busy"], "erase completes in emulated time")
            check(emu.call("replay_record_stop")["outcome"] == "recorded", "busy erase was recorded")
        finally:
            emu.close()
        contents = image.read_bytes()
        check(contents[0x12FF:0x1302] == b"\x11\x22\x33",
              f"IC10 persisted (process exit {emu.proc.returncode}, "
              f"{(root / 'first' / 'stderr.log').read_text(encoding='utf-8', errors='replace')[-700:]})")
        check(contents[CHIP + 0x101] == 0x55, "IC11 persisted")
        check(contents[2 * CHIP + 0x204] == 0x66, "IC12 persisted")
        check(contents[3 * CHIP + 0x23] == 0xFF, "erase persisted")
        emu = start(exe, root / "restore", discard=True)
        try:
            emu.call("snapshot_load", {"path": str(snapshot)})
            check(state(emu)["busy"], "snapshot restored a busy Flash operation")
            emu.call("run", {"frames": 75})
            run_code(emu, seek(CHIP + 0x23, 1) + input_to_memory(BUFFER))
            check(memory(emu, 1) == b"\xff" and not state(emu)["busy"], "restored erase completes")
        finally:
            emu.close()
        emu = start(exe, root / "replay", discard=True)
        try:
            emu.call("replay_play", {"path": str(recording), "pause_after_load": True})
            check(state(emu)["busy"], "replay restores the initial Flash operation")
            emu.call("run", {"frames": 70})
            check(not state(emu)["busy"], "Flash erase completes during playback")
        finally:
            emu.close()
        emu = start(exe, root / "restart", image)
        try:
            run_code(emu, seek(0x12FF, 0) + input_to_memory(BUFFER))
            check(memory(emu, 1) == b"\x11", "restarted emulator reads saved SRAM")
        finally:
            emu.close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
