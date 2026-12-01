#!/usr/bin/env python3
"""E2E test: bity 6 a 7 portů joysticku 0F0h a 0F1h podle skutečného MZ-800 (MCP pipe).

Spustí měřicí program tests/data/joy_bus/joy_bus.mzf, stiskne 1 a tabulku na obrazovce
porovná s tím, co týž program ukázal na skutečném MZ-800 bez joysticku (2026-12-01).
Budič 74LS365 budí jen DT0 až DT5; bity 6 a 7 jsou bity posledního bajtu instrukce,
který šel po sběrnici před vstupním cyklem:

  1, 2    IN A,(n)              operand F0h / F1h          -> FFh
  3 až 5  IN A,(C), IN L,(C)    ED 78h / 68h (01xxxxxx)    -> 7Fh
  6 až 8  INI, IND, INIR        ED A2h / AAh / B2h         -> BFh

Každý řádek má čtyři buňky (0F0h a 0F1h, strobe vypnutý a zapnutý), každá 256 čtení;
na stroji byla všechna čtení buňky shodná. Kontrola na volném portu 0A0h:
IN A,(n) A0h, IN L,(C) 68h, INI A2h.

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

_DATA = Path(__file__).resolve().parent.parent / "data" / "joy_bus"
#: Řádky 1 až 8 tabulky naměřené na MZ-800 (všechny čtyři buňky stejné).
_MACHINE = [0xFF, 0xFF, 0x7F, 0x7F, 0x7F, 0xBF, 0xBF, 0xBF]
#: Volný port 0A0h naměřený na MZ-800: IN A,(n), IN L,(C), INI.
_FREE = [0xA0, 0x68, 0xA2]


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
    tmp = Path(tempfile.mkdtemp(prefix="joy_bus_"))
    emu = None
    ok = False
    try:
        emu = h.PipeEmu(exe, tmp)
        emu.call("pause")
        emu.call("media_run_mzf", {"path": str(_DATA / "joy_bus.mzf")})
        emu.call("set_speed", {"mode": "max"})
        emu.call("run", {"frames": 50})
        emu.call("input_send_key", {"key": "1", "frames": 5})
        rows = []
        for _i in range(40):
            emu.call("run", {"frames": 20})
            rows = _screen(emu)
            if rows[16].startswith("DONE"):
                break
        h.check(rows[16].startswith("DONE"), "the program finished (DONE on row 16)")
        for k, want in enumerate(_MACHINE):
            cells = rows[4 + k][15:].split()
            print(f"  {rows[4 + k]}")
            h.check(cells == [f"{want:02X}"] * 4,
                    f"row {k + 1}: all four cells {want:02X}h as on a real MZ-800")
        ctl = rows[14].split()
        got = [int(ctl[i], 16) for i in (1, 3, 5)]
        print(f"  {rows[14]}")
        h.check(got == _FREE, "free port 0A0h: A0h 68h A2h as on a real MZ-800")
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
