#!/usr/bin/env python3
"""Obsah RAM disku karty Unicard ve snapshotu (E19 R03).

Karta uc3-0.37 připojí obraz `ramdisc.cfg` jako MZ-1R18 (SRAM s obrazem na
SD). Změněné bloky jdou na SD až po 50 snímcích klidu (rdc_timeout), takže
paměť obrazu nese data, která na SD ještě nejsou. Snapshot s
`[SNAPSHOT] include_ramdisk = 1` je musí obnovit.

  1  zápis 5Ah, snapshot před vypršením odpočtu (na SD ještě 00h), zápis A5h,
     načtení snapshotu: v paměti 5Ah;
  2  po obnově a 60 snímcích je na SD 5Ah (obnovený změněný blok se zapíše);
  3  zápis A5h, počkat, až je A5h na SD, pak načíst snapshot: v paměti 5Ah
     a po 60 snímcích i na SD 5Ah (blok s jiným obsahem se dorovná);
  4  nový proces se stejnou SD: načtení uloženého snapshotu dá 5Ah;
  5  snapshot bez obrazu karty (karta odpojená) obsah obrazu nenese.

Na kódu před R03 selže bod 1 (zůstane A5h). Výstup anglicky.
Exit code: 0 = PASS, 1 = FAIL.
"""

import base64
import io
import sys
import zipfile
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402,F401 - úklid spuštěných procesů
from test_cmt_snapshot import PipeEmu, TestFailure, _find_exe, check  # noqa: E402
from test_unicard_units import ramdisk_head  # noqa: E402


def write_byte(emu, value):
    """Zapíše bajt na adresu 0 MZ-1R18 přes porty 0EBh a 0EAh (program v RAM)."""
    code = f"F3AFD3EB3E{value:02X}D3EA18FE"
    emu.call("mem_write", {"addr": 0x3000, "data_hex": code})
    emu.call("set_register", {"reg": "PC", "value": 0x3000})
    emu.call("run", {"frames": 2})


def make_ini(tmp, card_root):
    """INI s kartou uc3-0.37 a obsahem RAM disku ve snapshotu."""
    ini = tmp / "test.ini"
    ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n"
                   "[SNAPSHOT]\ninclude_ramdisk = 1\n"
                   "[UNICARD]\nconnected = 1\nfirmware = uc3-0.37\n"
                   f"sd_root = {card_root.as_posix()}\nruntime_check_on_connect = 0\n"
                   "net_cable = 0\n", encoding="utf-8")
    return ini


def snapshot_key(snap):
    """Klíč s daty snapshotu v odpovědi snapshot_save_buffer."""
    return next(k for k in snap if k.endswith("b64"))


def members(snap):
    """Jména položek v archivu snapshotu z odpovědi snapshot_save_buffer."""
    with zipfile.ZipFile(io.BytesIO(base64.b64decode(snap[snapshot_key(snap)]))) as z:
        return z.namelist()


def run(exe, tmp):
    card = tmp / "sd" / "unicard"
    card.mkdir(parents=True)
    (card / "ramdisc.cfg").write_bytes(b"/RD.MZR")
    (card / "mzfloader.cfg").write_bytes(b"/unicard/x.mzf\r")
    disk = card.parent / "RD.MZR"
    disk.write_bytes(bytes(128 * 1024))
    ini = make_ini(tmp, card.parent)

    emu = PipeEmu(exe, tmp, ini)
    try:
        emu.call("pause")
        write_byte(emu, 0x5A)
        snap = emu.call("snapshot_save_buffer")
        key = snapshot_key(snap)
        check(disk.read_bytes()[0] == 0, "0 fixture: 5Ah is not on the SD yet")
        names = members(snap)
        check("devices/ramdisk_ext.bin" in names, f"0 snapshot carries the card image ({names})")
        write_byte(emu, 0xA5)
        emu.call("snapshot_load_buffer", {key: snap[key]})
        got = ramdisk_head(emu, 1)
        check(got == b"\x5a", f"1 restored RAM disk byte is 5Ah (got {got.hex()})")

        emu.call("run", {"frames": 60})
        check(disk.read_bytes()[0] == 0x5A, f"2 restored block reaches the SD ({disk.read_bytes()[0]:02X}h)")

        write_byte(emu, 0xA5)
        emu.call("run", {"frames": 60})
        check(disk.read_bytes()[0] == 0xA5, "3 fixture: A5h is on the SD")
        emu.call("snapshot_load_buffer", {key: snap[key]})
        got = ramdisk_head(emu, 1)
        check(got == b"\x5a", f"3 restored RAM disk byte is 5Ah (got {got.hex()})")
        emu.call("run", {"frames": 60})
        check(disk.read_bytes()[0] == 0x5A, f"3 SD follows the restored memory ({disk.read_bytes()[0]:02X}h)")

        write_byte(emu, 0xA5)
        emu.call("run", {"frames": 60})
    finally:
        emu.close()

    check(disk.read_bytes()[0] == 0xA5, "4 fixture: A5h on the SD before the new process")
    emu = PipeEmu(exe, tmp, ini)
    try:
        emu.call("pause")
        emu.call("snapshot_load_buffer", {key: snap[key]})
        got = ramdisk_head(emu, 1)
        check(got == b"\x5a", f"4 new process restores 5Ah (got {got.hex()})")
        emu.call("periph_detach", {"kind": "unicard"})
        snap2 = emu.call("snapshot_save_buffer")
        names = members(snap2)
        check("devices/ramdisk_ext.bin" not in names, "5 snapshot without the card has no card image")
    finally:
        emu.close()


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    try:
        with tempfile.TemporaryDirectory(prefix="mz-uc-rdsnap-") as td:
            run(_find_exe(), Path(td))
    except TestFailure as e:
        print(f"FAIL: {e}")
        return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
