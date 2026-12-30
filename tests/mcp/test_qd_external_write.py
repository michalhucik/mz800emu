#!/usr/bin/env python3
"""Use the MZ-800 ROM to write external QD files and read them after restart."""

import base64
import shutil
import struct
import tempfile
from pathlib import Path

from test_qd_sio_mzq import Pipe, _find_exe, check


FIXTURES = Path(__file__).resolve().parents[1] / "QD"
PAYLOAD = bytes(range(1, 21))


def physical_payload(data):
    """Check the container and MFM cells independently from the emulator importer."""
    hxc = data[:8] == b"HXCQDDRV"
    descriptor = struct.unpack_from("<I", data, 36)[0] if hxc else 512
    track, length, start, end = struct.unpack_from("<IIII", data, descriptor)
    assert 0 < start < end <= length and track + length <= len(data)
    offset = track + (start - 32 if hxc else start)
    bits = int.from_bytes(data[offset:track + end], "little") >> (5 if hxc else 0)
    cells = bits.to_bytes(track + end - offset, "little")
    decoded = bytearray()
    for (word,) in struct.iter_unpack("<H", cells[:len(cells) & ~1]):
        decoded.append(sum(((word >> (2 * bit + 1)) & 1) << bit for bit in range(8)))

    sync_body = b"\x16\x16\xA5\x05"
    start = decoded.index(sync_body) + 2
    size = int.from_bytes(decoded[start + 2:start + 4], "little")
    frame = decoded[start:start + size + 6]
    crc = 0
    for value in frame:
        crc ^= value
        for _ in range(8):
            crc = (crc >> 1) ^ (0xA001 if crc & 1 else 0)
    assert crc == 0
    return bytes(frame[4:-2])


def monitor(emu, image):
    emu.call("pause")
    emu.call("set_speed", {"mode": "max"})
    emu.call("media_insert", {"slot": "qd", "path": str(image), "ro": False})
    check(not emu.call("get_periph_qd")["readonly"], f"{image.name}: mounted writable")
    emu.call("reset")
    emu.run(300)
    emu.call("input_send_key", {"key": "M"})
    emu.run(50)


def write_file(emu, name, size):
    emu.call("mem_write", {"addr": 0x2000, "data_hex": PAYLOAD[:size].hex()})
    for line in ("QS", name, "2000", f"{0x2000 + size - 1:04X}", "2000"):
        emu.type(line + "\r", 60)
    emu.run(1500)


def format_disk(emu):
    emu.type("QF\r", 100)
    emu.call("input_send_key", {"key": "Y", "frames": 10})
    emu.run(1500)
    check("OK!" in "\n".join(emu.screen()), "QF completed in the ROM")


def exercise(exe, work, image):
    initial = image.read_bytes()
    native_copy = work / "written.qd"
    emu = Pipe(exe, work, [])
    try:
        monitor(emu, image)
        if image.suffix.lower() == ".qd":
            copy = work / "unchanged.qd"
            emu.call("qd_save_as", {"path": str(copy), "format": "qd"})
            check(copy.read_bytes() == initial, f"{image.name}: unchanged copy is byte-for-byte identical")
        format_disk(emu)
        emu.call("media_eject", {"slot": "qd"})
        monitor(emu, image)
        write_file(emu, "AAA", len(PAYLOAD))
        emu.call("media_eject", {"slot": "qd"})
        monitor(emu, image)
        write_file(emu, "BBB", 7)
        if image.suffix.lower() == ".qd":
            emu.call("qd_save_as", {"path": str(native_copy), "format": "qd"})
        emu.call("media_eject", {"slot": "qd"})
    finally:
        emu.close()
    saved = image.read_bytes()
    check(saved != initial and len(saved) == len(initial), f"{image.name}: saved to original container")
    if native_copy.exists():
        check(native_copy.read_bytes() == saved, f"{image.name}: dirty native copy matches saved image")
    if saved[:8] == b"HXCQDDRV" or saved[3:5] == b"QD":
        check(physical_payload(saved) == PAYLOAD, f"{image.name}: independent MFM and CRC check")
    emu = Pipe(exe, work, [])
    try:
        monitor(emu, image)
        emu.type("QD\r", 1500)
        screen = "\n".join(emu.screen())
        check("AAA" in screen and "BBB" in screen, f"{image.name}: both files survive restart")
        emu.call("mem_write", {"addr": 0x2000, "data_hex": "00" * len(PAYLOAD)})
        emu.type("QL\r", 60)
        emu.type("AAA\r", 1500)
        data = emu.call("mem_read", {"addr": 0x2000, "len": len(PAYLOAD)})
        check(base64.b64decode(data["data_b64"]) == PAYLOAD, f"{image.name}: persisted payload")
        emu.call("media_eject", {"slot": "qd"})
        monitor(emu, image)
        format_disk(emu)
        emu.call("media_eject", {"slot": "qd"})
        monitor(emu, image)
        listing = emu.call("qd_dir")
        check(listing["formatted"] and listing["count"] == 0,
              f"{image.name}: second format survives remount ({listing})")
    finally:
        emu.close()


def main():
    exe = _find_exe("mz800emu")
    if exe is None:
        return 77
    with tempfile.TemporaryDirectory(prefix="mz_qd_external_write_") as name:
        root = Path(name)
        fixtures = ["Flappy.qd", "barbarian2.qd", "hxc_MarioMZ1500_MZ_Formatedandloaded.qd",
                    "barbarian2.qdf", "barbarian2-alias.qfd", "sharp-legacy.qd"]
        fixtures.extend(name for name in ("FF_Blank.qd", "FF_Blank_MZ_Formated_TC122.qd", "hxc_Blank.QD")
                        if (FIXTURES / name).is_file())
        for fixture in fixtures:
            work = root / (fixture + ".work")
            work.mkdir()
            image = work / fixture
            if fixture == "sharp-legacy.qd":
                image.write_bytes(bytes.fromhex("001616a500435243001616a5")
                                  + (b"\x55\xaa" * 30720)[:0xf00f - 16] + b"CRC\0")
            else:
                source = "barbarian2.qdf" if fixture.endswith(".qfd") else fixture
                shutil.copyfile(FIXTURES / source, image)
            exercise(exe, work, image)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
