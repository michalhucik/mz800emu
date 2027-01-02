#!/usr/bin/env python3
"""Exercise the SFD800 from Z80 code through its real I/O ports."""

import binascii
import tempfile
from pathlib import Path

import emu_test_proc
from test_rrd11 import BUFFER, CODE, memory, output, run_code
from test_cmt_snapshot import PipeEmu, TestFailure, _find_exe, check
from test_replay_media import make_dsk


def wd(port, byte):
    return output(port, byte ^ 0xff)


def read_bytes(count=256, addr=BUFFER):
    # HL = buffer, B = transfer count (0 for 256). DRQ is active low on the bus.
    return bytes((0x21, addr & 255, addr >> 8, 0x06, count & 255)) + bytes.fromhex("dbd8cb4f20fa dbdb2f772310f3")


def write_sector():
    return bytes.fromhex("2100400600 dbd8cb4f20fa 7e2fd3db2310f3")


def check_double_sided_720(emu, directory):
    image = directory / "mixed-720.dsk"
    header = bytearray(256)
    header[:34] = b"EXTENDED CPC DSK File\r\nDisk-Info\r\n"
    header[0x30:0x32] = bytes((80, 2))
    blocks = []
    for slot in range(160):
        cylinder, side = divmod(slot, 2)
        count, code = (16, 1) if slot == 0 else (9, 2)
        size = 128 << code
        track = bytearray(256)
        track[:12] = b"Track-Info\r\n"
        track[0x10:0x16] = bytes((cylinder, side, 1, 2, code, count))
        data = bytearray()
        for sector in range(1, count + 1):
            desc = 0x18 + (sector - 1) * 8
            track[desc:desc + 8] = bytes((cylinder, side, sector, code, 0, 0)) + size.to_bytes(2, "little")
            data.extend(bytes((cylinder, side, sector, 0x5a)) * (size // 4))
        header[0x34 + slot] = (len(track) + len(data)) // 256
        blocks.extend((track, data))
    image.write_bytes(header + b"".join(blocks))
    emu.call("media_insert", {"slot": "fdc0_fd0", "path": str(image), "ro": True})
    for cylinder in (0, 39, 40, 79):
        run_code(emu, output(0xdc, 0x84) + output(0xde, 0) + wd(0xdb, cylinder)
                 + wd(0xd8, 0x10), frames=25)
        for side in (0, 1):
            for sector in (1, 16 if (cylinder, side) == (0, 0) else 9):
                run_code(emu, output(0xdd, side) + wd(0xda, sector)
                         + wd(0xd8, 0x82 | (side << 3)) + read_bytes(), frames=12)
                check(memory(emu, 256) == bytes((cylinder, side, sector, 0x5a)) * 64,
                      f"720 kB C={cylinder} H={side} R={sector} matches image")
                run_code(emu, wd(0xd8, 0xd0))


def check_descriptors(exe, directory):
    source = directory / "missing-length.dsk"
    make_dsk(source, tracks=1, sectors=1)
    invalid = bytearray(source.read_bytes())
    invalid[0x11e:0x120] = b"\0\0"
    source.write_bytes(invalid)
    standard = directory / "standard.dsk"
    image = bytearray(256)
    image[:34] = b"MV - CPCEMU Disk-File\r\nDisk-Info\r\n"
    image[0x30:0x34] = bytes((1, 1, 0x80, 1))
    track = bytearray(256)
    track[:12] = b"Track-Info\r\n"
    track[0x15] = 1
    track[0x1a] = 1
    track[0x1e:0x20] = b"\xa5\x5a"  # Reserved in standard DSK.
    standard.write_bytes(image + track + b"\x31" * 128)
    for tolerate in (0, 1):
        folder = directory / f"validation-{tolerate}"
        folder.mkdir()
        ini = folder / "test.ini"
        ini.write_text(f"[FDC]\ncontroller=SFD800\ntolerate_invalid_dsk_descriptors={tolerate}\n")
        emu = PipeEmu(exe, folder, ini)
        try:
            emu.call("pause")
            emu.call("media_insert", {"slot": "fdc0_fd0", "path": str(standard)})
            run_code(emu, output(0xdc, 0x84) + wd(0xda, 1) + wd(0xd8, 0x80) + read_bytes(128), frames=13)
            check(memory(emu, 128) == b"\x31" * 128, "standard DSK ignores reserved lengths; N=0 reads 128 B")
            try:
                emu.call("media_insert", {"slot": "fdc0_fd0", "path": str(source)})
            except TestFailure:
                if tolerate:
                    raise
                check(emu.call("get_periph_wd1793")["drives"][0]["image_basename"] == standard.name,
                      "strict rejection retains the mounted disk")
            else:
                check(tolerate == 1, "only tolerance accepts zero lengths with identifiable payload")
                run_code(emu, wd(0xda, 1) + wd(0xd8, 0x80) + read_bytes(), frames=12)
                check(memory(emu, 256) == b"\xe5" * 256, "recovered payload is readable")
                emu.call("media_eject", {"slot": "fdc0_fd0"})
                check(source.read_bytes() == invalid, "recovery leaves the source file byte-identical")
        finally:
            emu.close()


def check_multisector_crc(emu, directory):
    image = directory / "multisector.dsk"
    make_dsk(image, sectors=4)
    data = bytearray(image.read_bytes())
    second_sector = b"\x5a" * 256
    data[0x300:0x400] = second_sector
    image.write_bytes(data)
    emu.call("media_insert", {"slot": "fdc0_fd0", "path": str(image), "ro": True})
    run_code(emu, output(0xdc, 0x84) + output(0xdd, 0) + output(0xde, 0) + wd(0xd8, 0), frames=30)
    first = wd(0xda, 1) + wd(0xd8, 0x90) + read_bytes()
    bp = emu.call("bp_create_with_init", {
        "fields": ["type", "addr", "action", "enabled"], "type": "PC_EXEC",
        "addr": CODE + 1 + len(first), "action": 'stop "SFD800 sector CRC"', "enabled": True,
    })["id"]
    run_code(emu, first + read_bytes(addr=BUFFER + 256) + wd(0xd8, 0xd0), frames=60)
    state = emu.call("get_periph_wd1793")
    check(state["reg_status"] & 1 and not state["drq"] and state["reg_sector"] == 2,
          "multi-sector read keeps BUSY during CRC before the next DRQ")
    emu.call("bp_remove", {"id": bp})
    snapshot = directory / "multisector.zip"
    emu.call("snapshot_save", {"path": str(snapshot)})
    for label in ("original", "restored"):
        if label == "restored":
            emu.call("snapshot_load", {"path": str(snapshot)})
        emu.call("run", {"frames": 45})
        check(memory(emu, 512) == b"\xe5" * 256 + second_sector,
              f"{label} transfer reads both sectors with distinct data")
        status = emu.call("get_periph_wd1793")["reg_status"]
        check(not status & 1, f"Force Interrupt completes {label} multi-sector transfer")


def main():
    emu_test_proc.install(deadline_s=180)
    exe = _find_exe()
    if exe is None:
        return 77
    with tempfile.TemporaryDirectory(prefix="mz_sfd800_") as name:
        root = Path(name)
        ini = root / "sfd800.ini"
        ini.write_text("[FDC]\ncontroller = SFD800\nconnected = 1\n"
                       "[UNICARD]\nconnected = 0\n", encoding="utf-8")
        image = root / "test.dsk"
        make_dsk(image, sectors=4)
        emu = PipeEmu(exe, root, ini)
        state = lambda: emu.call("get_periph_wd1793")
        try:
            emu.call("pause")
            emu.call("set_speed", {"mode": "max"})
            config = emu.call("settings_set", {"key": "FDC/controller", "value": "wd279x"})
            check(config["applies"] == "on_restart" and state()["chip"] == "WD1773",
                  "controller change is staged and leaves the active WD1773 alone")
            emu.call("settings_set", {"key": "FDC/controller", "value": "sfd800"})
            emu.call("settings_set", {"key": "RRD11/enabled", "value": "1"})
            check(emu.call("media_state")["rrd11"]["connected"], "RRD and SFD800 are both connected")
            emu.call("media_insert", {"slot": "fdc0_fd0", "path": str(image)})
            run_code(emu, output(0x12dc, 0x84) + output(0x34dd, 0) + output(0x56de, 0)
                     + wd(0xaad9, 0x5a) + wd(0xbbda, 1) + output(0xccdf, 1))
            st = state()
            check(st["controller"] == "sfd800" and st["selected_drive"] == 0
                  and st["motor_running"] and st["reg_track"] == 0x5a
                  and st["z80_bus"]["track"] == 0xa5 and not st["hd_patch"],
                  "SFD800 address aliases, independent latch and inverted WD registers")
            run_code(emu, wd(0xd8, 0x00))
            check(state()["reg_track"] == 0 and state()["reg_status"] & 4, "RESTORE sets Track 0")
            run_code(emu, wd(0xdb, 1) + wd(0xd8, 0x10))
            check(state()["head_tracks"][0] == 1 and state()["reg_track"] == 1, "SEEK steps selected drive")
            run_code(emu, wd(0xd8, 0x70))
            check(state()["head_tracks"][0] == 0 and state()["reg_track"] == 0, "STEP OUT updates track")
            run_code(emu, wd(0xd8, 0x58) + wd(0xd8, 0xd0))
            check(state()["head_tracks"][0] == 1 and state()["reg_track"] == 1,
                  "Force Interrupt during BUSY retains the STEP pulse already issued")
            run_code(emu, wd(0xd8, 0x70))
            run_code(emu, wd(0xda, 1) + wd(0xd8, 0x80) + read_bytes(), frames=12)
            check(memory(emu, 256) == b"\xe5" * 256, "READ SECTOR through Z80 ports")
            sample_status = bytes.fromhex("dbd82f320041")  # IN, CPL, LD (4100h),A
            run_code(emu, wd(0xd8, 0x80) + read_bytes() + sample_status + wd(0xd8, 0xd8)
                     + bytes.fromhex("dbd82f320141"), frames=12)
            check(memory(emu, 258)[256:] == b"\x01\x00",
                  "Force Interrupt after last DRQ still sees a busy Type II command")
            pattern = bytes(range(256))
            emu.call("mem_write", {"addr": BUFFER, "data_hex": pattern.hex()})
            run_code(emu, wd(0xd8, 0xa0) + write_sector(), frames=12)
            check(state()["reg_status"] == 0, "WRITE SECTOR through Z80 ports")
            emu.call("media_eject", {"slot": "fdc0_fd0"})
            check(image.read_bytes()[512:768] == pattern, "cached sector write survives eject")
            format_prefix = bytes.fromhex("f5f5f5fe00000301f7") + b"\x4e" * 22 + bytes.fromhex("f5f5f5fb")
            format_prefix += b"\xa7" * 256 + b"\xf7"
            emu.call("media_insert", {"slot": "fdc0_fd0", "path": str(image)})
            emu.call("mem_write", {"addr": BUFFER, "data_hex": format_prefix.hex()})
            # Stream the ID, data field and CRC tokens, then fill to index.
            count = len(format_prefix)
            formatter = bytes((0x21, 0, 0x40, 0x01, count & 255, count >> 8))
            formatter += bytes.fromhex("dbd8cb4f20fa7e2fd3db230b78b120f0")
            formatter += bytes.fromhex("dbd8cb47200acb4f20f63eb1d3db18f0")
            run_code(emu, wd(0xd8, 0xf0) + formatter, frames=22)
            check(state()["reg_status"] == 0, "WRITE TRACK accepts an index-to-index MFM stream")
            run_code(emu, wd(0xda, 3) + wd(0xd8, 0x80) + read_bytes(), frames=12)
            check(memory(emu, 256) == b"\xa7" * 256, "read the new sector after formatting")
            run_code(emu, wd(0xd8, 0xc0) + read_bytes(6), frames=12)
            sector_id = bytes((0, 0, 3, 1))
            crc = binascii.crc_hqx(b"\xa1\xa1\xa1\xfe" + sector_id, 0xffff).to_bytes(2, "big")
            check(memory(emu, 6) == sector_id + crc, "READ ADDRESS returns CHRN and MFM ID CRC")
            run_code(emu, wd(0xd8, 0xe0) + read_bytes(96) + wd(0xd8, 0xd0), frames=12)
            track_bytes = memory(emu, 96)
            check(b"\xa1\xa1\xa1\xfe" + sector_id + crc in track_bytes
                  and b"\xa1\xa1\xa1\xfb" + b"\xa7" * 16 in track_bytes,
                  "READ TRACK returns address and data fields through DB")
            run_code(emu, wd(0xda, 3))
            emu.call("mem_write", {"addr": BUFFER, "data_hex": pattern.hex()})
            run_code(emu, wd(0xd8, 0xa0) + write_sector(), frames=12)
            emu.call("media_eject", {"slot": "fdc0_fd0"})
            raw = image.read_bytes()
            check(raw[0x115] == 1 and raw[0x11a] == 3 and raw[512:768] == pattern,
                  "format and subsequent sector write survive eject")
            emu.call("media_insert", {"slot": "fdc0_fd0", "path": str(image), "ro": True})
            run_code(emu, wd(0xd8, 0xa0))
            check(state()["reg_status"] & 0x40, "write-protected drive rejects WRITE SECTOR")
            run_code(emu, wd(0xda, 3))
            read_command = wd(0xd8, 0x80)
            bp = emu.call("bp_create_with_init", {
                "fields": ["type", "addr", "action", "enabled"], "type": "PC_EXEC",
                "addr": CODE + 1 + len(read_command) + 11,
                "action": 'stop "SFD800 data ready"', "enabled": True,
            })["id"]
            run_code(emu, read_command + read_bytes(), frames=12)
            check(state()["drq"] and state()["data_counter"] == 256, "paused at the first sector DRQ")
            transfer = root / "transfer.zip"
            emu.call("snapshot_save", {"path": str(transfer)})
            emu.call("bp_remove", {"id": bp})
            emu.call("run", {"frames": 2})
            check(memory(emu, 256) == pattern, "first transfer completes after the breakpoint")
            emu.call("snapshot_load", {"path": str(transfer)})
            check(state()["drq"], "snapshot restores a pending data byte")
            emu.call("run", {"frames": 2})
            check(memory(emu, 256) == pattern, "restored transfer completes with the same bytes")
            run_code(emu, wd(0xd8, 0x80), frames=12)
            check(state()["reg_status"] & 4 and state()["intrq_active"], "unserviced DRQ reports Lost Data")
            run_code(emu, wd(0xda, 99) + wd(0xd8, 0x80))
            check(state()["busy"] and state()["remaining_us"] > 0, "missing ID starts a timed search")
            check(state() == state(), "repeated WD1773 diagnostics preserve the pending command")
            snap = root / "search.zip"
            emu.call("snapshot_save", {"path": str(snap)})
            recording = root / "search.mzr"
            emu.call("replay_record_start", {"path": str(recording), "hash_interval": 1})
            emu.call("run", {"frames": 60})
            check(state()["reg_status"] & 0x10, "recorded sector search expires with RNF")
            check(emu.call("replay_record_stop")["outcome"] == "recorded", "SFD800 search recorded")
            emu.call("snapshot_load", {"path": str(snap)})
            run_code(emu, wd(0xd8, 0xd8))
            check(not state()["reg_status"] & 1 and state()["intrq_active"], "Force Interrupt cancels search")
            emu.call("snapshot_load", {"path": str(snap)})
            check(state()["controller"] == "sfd800" and state()["reg_status"] & 1,
                  "snapshot restores SFD800 and in-flight command")
            emu.call("run", {"frames": 60})
            check(state()["reg_status"] & 0x10, "missing ID expires with RNF after restore")
            run_code(emu, output(0xdc, 0x80) + wd(0xd8, 0x80))
            check(state()["selected_drive"] == -1 and state()["reg_status"] & 0x80,
                  "unselected drive reports Not Ready")
            emu.call("replay_play", {"path": str(recording), "pause_after_load": True})
            check(state()["controller"] == "sfd800" and state()["reg_status"] & 1,
                  "replay restores the initial SFD800 search")
            emu.call("run", {"frames": 58})
            check(state()["reg_status"] & 0x10, "SFD800 search expires at the same point during replay")
            emu.call("run", {"frames": 4})
            fm_image = root / "single-density.dsk"
            make_dsk(fm_image, sectors=4)
            fm_data = bytearray(fm_image.read_bytes())
            fm_data[0x113] = 1
            fm_data[512:768] = pattern
            fm_image.write_bytes(fm_data)
            emu.call("media_insert", {"slot": "fdc0_fd0", "path": str(fm_image), "ro": True})
            run_code(emu, output(0xdc, 0x84) + output(0xde, 1)
                     + wd(0xda, 1) + wd(0xd8, 0x90) + read_bytes() + read_bytes()
                     + wd(0xd8, 0xd0), frames=13)
            check(memory(emu, 256) == b"\xe5" * 256 and state()["reg_sector"] >= 2,
                  "FM multi-sector transfer advances to the next sector")
            check_double_sided_720(emu, root)
            check_multisector_crc(emu, root)
            crc_image = root / "sector-crc.dsk"
            make_dsk(crc_image, tracks=1, sectors=1)
            crc_sample = bytearray(crc_image.read_bytes())
            crc_sample[0x11c:0x11e] = b"\x20\x20"
            crc_image.write_bytes(crc_sample)
            emu.call("media_insert", {"slot": "fdc0_fd0", "path": str(crc_image), "ro": True})
            run_code(emu, wd(0xd8, 0x00), frames=30)
            run_code(emu, output(0xdd, 0) + wd(0xda, 1) + wd(0xd8, 0x80)
                     + read_bytes() + sample_status, frames=12)
            check(memory(emu, 257) == b"\xe5" * 256 + b"\x01"
                  and state()["reg_status"] == 8 and state()["intrq_active"],
                  "CRC error appears at completion after the last data byte")
            check(crc_image.read_bytes() == crc_sample, "CRC descriptors remain unchanged")
        finally:
            emu.close()
        check_descriptors(exe, root)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
