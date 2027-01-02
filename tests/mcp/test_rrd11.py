#!/usr/bin/env python3
"""Use real Z80 I/O to exercise the optional RRD 1.1."""

import base64
import hashlib
import re
import struct
import tempfile
import zipfile
from pathlib import Path

import emu_test_proc
from test_gdg_cksw import _find_exe, check
from test_cmt_snapshot import PipeEmu, TestFailure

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


def check_profiles(exe, root):
    image = root / "profiles.rrd"
    original = b"\0" * (4 * CHIP)
    image.write_bytes(original)
    emu = start(exe, root / "profiles")
    key = "RRD11/flash_type"
    try:
        emu.call("media_insert", {"slot": "rrd11", "path": str(image), "ro": True})
        check(state(emu)["readonly"], "MCP mounts RAW RRD read-only")
        emu.call("media_eject", {"slot": "rrd11"})
        emu.call("media_insert", {"slot": "rrd11", "path": str(image), "ro": False})
        for profile, expected, size in (("am29f040", b"\x01\xa4", 65536),
                                         ("mx29f040", b"\xc2\xa4", 65536),
                                         ("sst39sf040", b"\xbf\xb7", 4096)):
            emu.call("settings_set", {"key": key, "value": profile})
            run_code(emu, command(0x90) + seek(CHIP, 1)
                     + input_to_memory(BUFFER) + input_to_memory(BUFFER + 1))
            st = state(emu)["flash"]
            check(memory(emu, 2) == expected and st["type"] == profile
                  and st["erase_sector_bytes"] == size and st["erase_sector_count"] == CHIP // size,
                  f"{profile}: matching Z80 ID and MCP sector geometry")
            run_code(emu, flash(0, 0xf0))
        target = 127 * 4096
        code = command(0x80) + flash(0x5555, 0xaa) + flash(0x2aaa, 0x55) + flash(target + 255, 0x30)
        bp = emu.call("bp_create_with_init", {"fields": ["type", "addr", "action", "enabled"],
                     "type": "PC_EXEC", "addr": CODE + 1 + len(code),
                     "action": 'stop "SST erase"', "enabled": True})["id"]
        run_code(emu, code)
        check(state(emu)["flash"]["operation"] == "erase", "SST sector 127 is erasing")
        try:
            emu.call("settings_set", {"key": key, "value": "mx29f040"})
        except TestFailure:
            check(state(emu)["flash"]["type"] == "sst39sf040", "busy change leaves the Flash profile")
        else:
            raise TestFailure("profile change was accepted during erase")
        snap = root / "sst-erase.zip"
        emu.call("snapshot_save", {"path": str(snap)})
        emu.call("bp_remove", {"id": bp})
        emu.call("run", {"frames": 2})
        emu.call("media_eject", {"slot": "rrd11"})
        check(image.read_bytes() == original[:-4096] + b"\xff" * 4096, "only sector 127 persisted")
        emu.call("snapshot_load", {"path": str(snap)})
        check(state(emu)["busy"] and state(emu)["path"] == "", "SST snapshot restores erase without file binding")
        emu.call("run", {"frames": 2})
        run_code(emu, seek(CHIP + target - 1, 1) + input_to_memory(BUFFER) + input_to_memory(BUFFER + 1))
        check(memory(emu, 2) == b"\x00\xff", "restored bitmap erases only sector 127")
    finally:
        emu.close()


def make_legacy_snapshot(source, destination):
    with zipfile.ZipFile(source) as src:
        entries = {name: src.read(name) for name in src.namelist()}
    fields = entries.pop("devices/rrd11-state-v2.bin")
    entries["devices/rrd11-state.bin"] = struct.pack("<I", 1) + fields[4:19 * 4]
    checksum = hashlib.sha256(b"".join(entries[n] for n in sorted(entries) if n != "manifest.xml")).hexdigest()
    entries["manifest.xml"], count = re.subn(rb"[0-9a-f]{64}", checksum.encode(), entries["manifest.xml"])
    check(count == 1, "v1 fixture has a recomputed snapshot checksum")
    with zipfile.ZipFile(destination, "w", zipfile.ZIP_DEFLATED) as dst:
        for entry, contents in entries.items():
            dst.writestr(entry, contents)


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
        legacy = root / "amd-v1.zip"
        make_legacy_snapshot(snapshot, legacy)
        emu = start(exe, root / "restore", discard=True)
        try:
            emu.call("snapshot_load", {"path": str(legacy)})
            check(state(emu)["busy"] and state(emu)["flash"]["type"] == "am29f040",
                  "v1 snapshot restored a busy Flash operation as AMD")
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
        check_profiles(exe, root)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
