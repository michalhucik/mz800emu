#!/usr/bin/env python3
"""E2E test: poloha čtení v instrukci Z80 podle skutečného MZ-800 (MCP pipe).

Spustí měřicí program tests/data/z80_mcycle/zt_mcycle.mzf, stiskne 1 a tabulku na obrazovce
porovná s tím, co týž program ukázal na skutečném MZ-800 (2026-12-01). Program měří
vzdálenost d (px) mezi referenčním čtením HBLN (``LD A,(0E008h)``) a čtením měřenou
instrukcí; čtení leží podle délek M-cyklů Zilog UM0080:

  0 LD A,(nn) 85, 1 CP (HL) 90, 2 IN A,(n) 75, 3 IN A,(C) 80, 4 CPI 110 (kontroly)
  5 INI, 6 IND, 7 INIR 85 (druhý M1 5 T, vstup v T13)
  8 LD A,(IX+0), 9 BIT 7,(IX+0) 115 (čtení dat v T19)

Každý test běží dvakrát (sloupce R1 a R2), obě hodnoty se kontrolují.

Jen MZ-800. Binárka se hledá v kořeni repa nebo v adresáři z proměnné ``MZ_EMU_DIR``.
Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (žádná binárka).
"""

import base64
import gettext
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
import test_gdg_cksw as h  # noqa: E402 - PipeEmu

_ = gettext.gettext

_DATA = Path(__file__).resolve().parent.parent / "data" / "z80_mcycle"
#: d (px) naměřené na MZ-800 pro řádky 0 až 9.
_MACHINE = [85, 90, 75, 80, 110, 85, 85, 85, 115, 115]


def _screen(emu):
    """Vrátí 25 řádků textové VRAM 0D000h jako text (číslice, písmena, mezera, - a /)."""
    r = emu.call("mem_read", {"addr": 0xD000, "len": 1000})
    chars = base64.b64decode(r["data_b64"])

    def conv(c):
        if c == 0:
            return " "
        if 0x20 <= c <= 0x29:
            return chr(48 + c - 0x20)
        if 1 <= c <= 0x1A:
            return chr(65 + c - 1)
        return {0x2A: "-", 0x2F: "/"}.get(c, ".")

    return ["".join(conv(c) for c in chars[i * 40:(i + 1) * 40]).rstrip() for i in range(25)]


def run(exe):
    """Spustí program a porovná tabulku se strojem. Vrací True = PASS."""
    print(f"\n=== {exe.name} ===")
    tmp = Path(tempfile.mkdtemp(prefix="z80_mcycle_"))
    emu = None
    ok = False
    try:
        emu = h.PipeEmu(exe, tmp)
        emu.call("pause")
        emu.call("media_run_mzf", {"path": str(_DATA / "zt_mcycle.mzf")})
        emu.call("set_speed", {"mode": "max"})
        emu.call("run", {"frames": 30})
        emu.call("input_send_key", {"key": "1", "frames": 5})
        rows = []
        for _i in range(40):
            emu.call("run", {"frames": 20})
            rows = _screen(emu)
            if rows[20].startswith("DONE"):
                break
        h.check(rows[20].startswith("DONE"), "the program finished (DONE on row 20)")
        for k, want in enumerate(_MACHINE):
            line = rows[4 + k]
            print(f"  {line}")
            parts = line.split()
            h.check("/" not in line, f"row {k}: even number of differing passes")
            r1, r2 = int(parts[-2]), int(parts[-1])
            h.check(r1 == want and r2 == want, f"row {k}: d = {want} px as on a real MZ-800")
        ok = True
        return True
    except h.TestFailure as e:
        print(f"  FAILED: {e}")
        return False
    finally:
        if emu is not None:
            emu.close()
        # po úspěchu smazat, po selhání nechat k rozboru (cesta se vypíše)
        emu_test_proc.tmpdir_finish(tmp, ok)


def main():
    """Vstupní bod: najde binárku MZ-800 a spustí test."""
    emu_test_proc.install(deadline_s=120)
    exe = h._find_exe("mz800emu")
    if exe is None:
        print(_("SKIP: mz800emu binary not found"))
        return 77
    ok = run(exe)
    print("\nRESULT:", "PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
