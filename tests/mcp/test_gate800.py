#!/usr/bin/env python3
"""E2E test: zápis na 0E000h až 0E008h v režimu MZ-800 podle skutečného MZ-800 (MCP pipe).

Spustí měřicí program tests/data/gate800/gate800.mzf, stiskne 1 a tabulku na obrazovce
porovná s tím, co týž program ukázal na skutečném MZ-800 (2026-12-25). S připojenou horní
ROM stroj v režimu MZ-800 (DMD bit 3 = 0) zápis na mapované porty ignoruje: nezmění se bit
GATE0 (0E008h), čítač 8253 (0E004h) ani 8255 (0E003h). Bit GATE0 přepnutí režimů přežije.

Jen MZ-800. Binárka se hledá v kořeni repa nebo v adresáři z proměnné ``MZ_EMU_DIR``.
Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (žádná binárka).
"""

import gettext
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
import test_gdg_cksw as h  # noqa: E402 - PipeEmu
from test_joy_bus import _screen  # noqa: E402 - čtení obrazovky

_ = gettext.gettext

_DATA = Path(__file__).resolve().parent.parent / "data" / "gate800"
#: Sloupec READ, řádky 01 až 0F, naměřený na MZ-800 (všech 64 opakování shodných).
_MACHINE = ["00", "01", "00", "01", "01", "00", "01", "01", "F0", "10", "00", "01", "01", "FF", "55"]
#: Sloupec, ve kterém v řádku tabulky začíná READ.
_READ_COL = 27


def _table(emu):
    """Spustí měřicí program a porovná celou tabulku se strojem (neshody vypíše najednou)."""
    emu.call("media_run_mzf", {"path": str(_DATA / "gate800.mzf")})
    emu.call("set_speed", {"mode": "max"})
    emu.call("run", {"frames": 50})
    emu.call("input_send_key", {"key": "1", "frames": 5})
    rows = []
    for _i in range(40):
        emu.call("run", {"frames": 20})
        rows = _screen(emu)
        if rows[21].startswith("DONE"):
            break
    h.check(rows[21].startswith("DONE"), "the program finished (DONE on row 21)")
    bad = []
    for k, want in enumerate(_MACHINE):
        got = rows[4 + k][_READ_COL:].split()[0]
        print(f"  {rows[4 + k]}")
        if got != want:
            bad.append(f"{k + 1:02X}")
    h.check(not bad, f"all rows as on a real MZ-800 (different: {bad})")


def run(exe):
    """Spustí program a porovná tabulku. Vrací True = PASS."""
    print(f"\n=== {exe.name} ===")
    tmp = Path(tempfile.mkdtemp(prefix="gate800_"))
    emu = None
    ok = False
    try:
        emu = h.PipeEmu(exe, tmp)
        emu.call("pause")
        _table(emu)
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
