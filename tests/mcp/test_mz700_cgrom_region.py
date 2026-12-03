#!/usr/bin/env python3
"""E2E test: region CG-ROM na MZ-700 (výčet regionů debuggeru, čtení, zápis).

Procesor MZ-700 CG-ROM nevidí (čte ji jen video obvod), debugger ji přesto
nabízí jako region ``cgrom`` bez adresy na sběrnici. Na mz700emu-pal
(pipe mód, bez TCP portu):

  - ``regions_list``: právě jeden region ``cgrom``, ``size`` 4096,
    ``writable`` true, ``logical_base`` null;
  - ``region_read`` celého regionu vrátí 4096 bajtů, které nejsou samé
    00h ani samé 0FFh;
  - ``region_write`` do něj projde a ``region_read`` vrátí zapsaný bajt;
    zápis původního bajtu obsah vrátí;
  - karta PCG-700 připojená s volbou ``poweron_ram = cgrom`` (RAM karty se
    po zapnutí plní kopií znaků 80h až 0FFh obou sad z CG-ROM, ze stejného
    pole, ze kterého kreslí vykreslovač): region RAM karty se rovná úsekům
    400h až 7FFh a 0C00h až 0FFFh regionu ``cgrom``.

Emulátor běží s izolovaným --cfg-dir a --work-dir; zabíjí se jen vlastní
PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP.
"""

import base64
import shutil
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_snapshot_gdg_event import (  # noqa: E402
    PipeEmu, TestFailure, _find_exe, check)
from test_devbus_e2e import call_raw  # noqa: E402


def regions_of(emu, kind):
    """Regiony daného druhu."""
    return [r for r in emu.call("regions_list")["regions"] if r["kind"] == kind]


def rd(emu, reg, offset, length):
    """Bajty regionu."""
    return base64.b64decode(emu.call("region_read", {
        "region_id": reg["id"], "offset": offset, "length": length})["data_b64"])


def check_exe(exe, tmp):
    """Kontroly na jedné binárce."""
    name = exe.stem
    d = tmp / name
    d.mkdir()
    emu = PipeEmu(exe, d)
    try:
        emu.call("run", {"frames": 5})
        emu.call("pause")
        found = regions_of(emu, "cgrom")
        check(len(found) == 1, f"{name}: exactly one cgrom region ({found})")
        cg = found[0]
        check(cg["size"] == 4096 and cg["writable"] is True and cg.get("logical_base") is None,
              f"{name}: cgrom is 4 KB, writable, without a bus address ({cg})")

        data = rd(emu, cg, 0, 4096)
        check(len(data) == 4096, f"{name}: region_read returns 4096 bytes ({len(data)})")
        check(data != bytes(4096) and data != b"\xff" * 4096,
              f"{name}: cgrom is neither all 00h nor all 0FFh")

        new = bytes([data[0x10] ^ 0xFF])
        r = call_raw(emu, "region_write", {"region_id": cg["id"], "offset": 0x10,
                                           "data_b64": base64.b64encode(new).decode()})
        check(r.get("success"), f"{name}: region_write to cgrom succeeds ({r})")
        check(rd(emu, cg, 0x10, 1) == new, f"{name}: region_read returns the written byte")
        r = call_raw(emu, "region_write", {"region_id": cg["id"], "offset": 0x10,
                                           "data_b64": base64.b64encode(data[0x10:0x11]).decode()})
        check(r.get("success"), f"{name}: writing the original byte back succeeds ({r})")
        check(rd(emu, cg, 0, 4096) == data, f"{name}: cgrom is back to the original")

        # RAM karty PCG-700 po zapnutí = kopie znaků 80h až 0FFh obou sad z CG-ROM
        emu.call("settings_set", {"key": "PCG700/poweron_ram", "value": "cgrom"})
        emu.call("periph_attach", {"kind": "pcg700"})
        dev = regions_of(emu, "device")
        check(len(dev) == 1 and dev[0]["size"] == 2048, f"{name}: PCG-700 RAM region ({dev})")
        ram = rd(emu, dev[0], 0, 2048)
        check(ram == data[0x400:0x800] + data[0xC00:0x1000],
              f"{name}: PCG-700 RAM after power on equals cgrom 400h-7FFh and 0C00h-0FFFh")
        emu.call("periph_detach", {"kind": "pcg700"})
    finally:
        emu.close()


def main():
    emu_test_proc.install(deadline_s=120)
    exe = _find_exe("mz700emu-pal")
    if not exe:
        print("SKIP: mz700emu-pal binary not found")
        return 77
    tmp = Path(tempfile.mkdtemp(prefix="mz_cgrom700_"))
    ok = False
    try:
        check_exe(Path(exe), tmp)
        ok = True
    except TestFailure as e:
        print(f"FAIL: {e}")
    if ok:
        shutil.rmtree(tmp, ignore_errors=True)
        print("PASS")
        return 0
    print(f"  (work dir kept: {tmp})")
    return 1


if __name__ == "__main__":
    sys.exit(main())
