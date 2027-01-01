#!/usr/bin/env python3
"""E2E test: perioda signálu blikání kurzoru na PC6 obvodu 8255 (MCP pipe).

Program v emulovaném stroji čte v krátké smyčce port C (0E002h) a ukládá ho
do RAM; test po každém snímku přečte bit 6 a změří délku půlperiod.

Oscilátor 556 je na všech strojích stejný a na obrazu nezávisí (model
cursor556): 352 ms v nule, 364 ms v jedničce, průměr 358 ms. Ve snímcích to
není celé číslo, půlperiody se proto střídají:

  PAL  (mz800emu, mz700emu-pal)     průměr 17,9 snímku
  NTSC (mz700emu-ntsc, mz1500emu)   průměr 21,5 snímku

Na šesti MZ-800 změřeno 330 až 368 ms (mz800-knowledge hw/00-clock-domain.md).

Proces izolovaný (dočasný --cfg-dir a --work-dir); zabíjí se jen vlastní PID.
Výstup anglicky. Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (chybí binárky).
"""

import base64
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_gdg_cksw import TestFailure, check, _find_exe  # noqa: E402
from test_qd_virtual_rom import Pipe  # noqa: E402

#: Binárka a nominální počet snímků za sekundu.
_CASES = (("mz800emu", 50), ("mz700emu-pal", 50), ("mz700emu-ntsc", 60), ("mz1500emu", 60))
#: Průměrná půlperioda modelu v sekundách.
_HALF_S = 0.358
_CODE, _OUT = 0x3000, 0x3100
#: DI; LD A,8Fh; LD (0E000h),A (PA7 = 1, časovač běží); smyčka: LD A,(0E002h); LD (3100h),A; JR smyčka
_PROG = bytes.fromhex("F3" "3E8F" "3200E0" "3A02E0" "320031" "18F8")


def half_periods(emu, frames):
    """Délky celých půlperiod PC6 ve snímcích během daného počtu snímků."""
    emu.call("mem_write", {"addr": _CODE, "data_hex": _PROG.hex()})
    emu.call("set_register", {"reg": "PC", "value": _CODE})
    emu.run(2)
    levels = []
    for _ in range(frames):
        emu.run(1)
        v = base64.b64decode(emu.call("mem_read", {"addr": _OUT, "len": 1})["data_b64"])[0]
        levels.append((v >> 6) & 1)
    edges = [i for i in range(1, frames) if levels[i] != levels[i - 1]]
    return [b - a for a, b in zip(edges, edges[1:])]


def main():
    """Změří půlperiodu na všech strojích. Vrací exit code."""
    emu_test_proc.install(deadline_s=100)
    found = [(name, _find_exe(name), fps) for name, fps in _CASES]
    if not any(exe for _, exe, _ in found):
        print("SKIP: no emulator found")
        return 77
    ok = True
    for name, exe, fps in found:
        if exe is None:
            print(f"  SKIP: {name} not found")
            continue
        tmp = Path(tempfile.mkdtemp(prefix="mz_cursor_"))
        try:
            emu = Pipe(exe, tmp, [])
            try:
                emu.call("pause")
                emu.call("set_speed", {"mode": "max"})
                emu.call("reset")
                emu.run(200)
                want = _HALF_S * fps
                got = half_periods(emu, int(12 * want) + 5)
                mean = sum(got) / len(got) if got else 0.0
                check(len(got) >= 10 and all(abs(g - want) <= 1.5 for g in got) and abs(mean - want) <= 0.6,
                      f"{name}: PC6 half-period is about {want:.1f} frames {got}")
            finally:
                emu.close()
        except TestFailure as e:
            print(f"FAIL: {e}")
            ok = False
        finally:
            emu_test_proc.rmtree_retry(tmp)
    print("PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
