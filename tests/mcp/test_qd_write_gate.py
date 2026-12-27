#!/usr/bin/env python3
"""E2E test: mechanika Quick Disku zapisuje jen se zapnutým RTS kanálu A (MCP pipe).

Write Gate mechaniky MZ-1F11 je výstup /RTSA obvodu SIO (WR5 kanálu A bit 1);
bez RTS stojí i takt vysílače (schéma MZ-1F11, manuál s. 10; mz800-knowledge
hw/15-quick-disk.md). Tx Enable (bit 3) sám na disk nic nezapíše.

Pro obraz MZQ i stopu QDF:

  1  motor, WR5 A = 18h (BREAK bez RTS), čekání, 08h (vysílač bez RTS),
     16x datový bajt A5h: obraz se nezmění
  2  totéž s RTS (1Ah a 0Ah): v obrazu jsou nuly z BREAK i bajty A5h

Karta Unicard je výjimka: její firmware RTS netestuje (emu_QD.c). Zápis na
kartě s hodnotou 08h hlídá test_unicard_026_qd1500.py, krok 1.

Proces izolovaný (dočasný --cfg-dir a --work-dir); zabíjí se jen vlastní PID.
Výstup anglicky. Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (chybí mz800emu).
"""

import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_gdg_cksw import TestFailure, check, _find_exe  # noqa: E402
from test_qd_virtual_rom import Pipe  # noqa: E402

#: Výplň obrazu: nesmí být 00h (BREAK) ani A5h (data).
_FILL = 0x3C
_CODE = 0x3000
_IMAGES = {
    "MZQ": ("disk.mzq", bytes([_FILL] * 82958)),
    "QDF": ("disk.qdf", b"-QD format-" + bytes([0xFF] * 5) + bytes([_FILL] * 81920)),
}


def program(wr5_break, wr5_data):
    """Strojový kód: motor, WR5 A = wr5_break, čekání, WR5 A = wr5_data, 16x A5h po znaku, čekání, motor vypnout."""
    wait = "010008" "0B78B120FB"                    # LD BC,0800h; DEC BC; LD A,B; OR C; JR NZ
    data = "1610" "3EA5D3F4" "060C" "10FE" "1520F5"  # LD D,16; { LD A,A5h; OUT (F4h),A; LD B,12; DJNZ $; DEC D; JR NZ }
    return bytes.fromhex(
        "F3" "3E05D3F6" "3E00D3F6"                  # DI; vysílač vypnout (zbytek z předchozího kroku)
        "3E05D3F7" "3E80D3F7"                       # motor (WR5 B = 80h)
        "3E05D3F6" "3E%02XD3F6" % wr5_break + wait
        + "3E05D3F6" "3E%02XD3F6" % wr5_data + data + wait
        + "3E05D3F7" "AFD3F7" "18FE")               # motor vypnout; JR $


def attempt(emu, path, wr5_break, wr5_data):
    """Vloží obraz, pustí program a vrátí obsah souboru po vysunutí."""
    emu.call("media_insert", {"slot": "qd", "path": str(path), "ro": False})
    emu.call("mem_write", {"addr": _CODE, "data_hex": program(wr5_break, wr5_data).hex()})
    emu.call("set_register", {"reg": "PC", "value": _CODE})
    emu.run(20)
    emu.call("media_eject", {"slot": "qd"})
    return path.read_bytes()


def main():
    """Spustí oba kroky pro MZQ i QDF. Vrací exit code."""
    emu_test_proc.install(deadline_s=300)
    exe = _find_exe("mz800emu")
    if exe is None:
        print("SKIP: mz800emu not found")
        return 77
    tmp = Path(tempfile.mkdtemp(prefix="mz_qd_gate_"))
    fails = 0
    try:
        emu = Pipe(exe, tmp, [])
        try:
            emu.call("pause")
            emu.call("set_speed", {"mode": "max"})
            emu.call("reset")
            emu.run(300)
            emu.call("input_send_key", {"key": "M"})
            emu.run(50)
            for name, (fname, blank) in _IMAGES.items():
                path = tmp / fname
                for step, brk, dat, rts in ((1, 0x18, 0x08, False), (2, 0x1A, 0x0A, True)):
                    path.write_bytes(blank)
                    got = attempt(emu, path, brk, dat)
                    changed = [i for i in range(len(blank)) if got[i] != blank[i]]
                    zeros = sum(got[i] == 0 for i in changed)
                    data = sum(got[i] == 0xA5 for i in changed)
                    info = f"{name} {step}: WR5 A {brk:02X}h, {dat:02X}h: {len(changed)} bytes changed, {zeros} zeros, {data} x A5h"
                    try:
                        check(len(got) == len(blank), f"{name} {step}: image length unchanged ({len(got)})")
                        if rts:
                            check(zeros > 0 and data == 16, info + " (written with RTS)")
                        else:
                            check(not changed, info + " (nothing without RTS)")
                    except TestFailure as e:
                        print(f"  FAIL: {e}")
                        fails += 1
        finally:
            emu.close()
    except TestFailure as e:
        print(f"FAIL: {e}")
        fails += 1
    finally:
        emu_test_proc.rmtree_retry(tmp)
    print("PASS" if not fails else "FAIL")
    return 0 if not fails else 1


if __name__ == "__main__":
    sys.exit(main())
