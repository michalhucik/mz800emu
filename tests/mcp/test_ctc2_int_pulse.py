#!/usr/bin/env python3
"""E2E test: krátký pulz INT z CTC2 vyvolaný zápisem na port se přijme jako na stroji (MCP pipe).

Spustí tests/data/ctc2_int_pulse/ctc2_pulse.mzf a histogramy vektorů IM 2 a návratových
adres (3000h + k * 400h) porovná s tím, co týž program dal na skutečném MZ-800
(2026-12-28): všech 1024 pulzů každé varianty přijatých, vždy na témže místě.

Hlídá, že se žádost z OUT zkontroluje hned na konci další instrukce (ne až s nejbližší
událostí snímku) a že se přijme i žádost, kterou zruší OUT právě končící instrukce.

Jen MZ-800. Binárka se hledá v kořeni repa nebo v adresáři z proměnné ``MZ_EMU_DIR``.
Výstup anglicky. Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (žádná binárka).
"""

import gettext
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
import test_gdg_cksw as h  # noqa: E402 - PipeEmu
from test_im2_vector import _mem  # noqa: E402 - čtení bloku paměti

_ = gettext.gettext

_MZF = Path(__file__).resolve().parent.parent / "data" / "ctc2_int_pulse" / "ctc2_pulse.mzf"
#: Výsledky testu 0; test k je o k * 400h dál (vektory, od +200h dolní bajty návratové adresy).
_RES = 0x3000
_NSAMP = 1024
#: Název varianty, vektor a dolní bajt návratové adresy naměřené na MZ-800 (vždy 1024x).
_EXPECT = [("CALL OFF", 0x70, 0x88), ("CALL ON", 0x70, 0x88), ("OUT NOP", 0x00, 0x87),
           ("OUT OUT", 0xB0, 0x88), ("OUT LD", 0xB0, 0x88), ("PC2 NOP", 0x00, 0x87)]


def _hist(raw):
    """Převede 256 slov LE na slovník hodnota -> počet (jen nenulové)."""
    words = [raw[2 * i] | raw[2 * i + 1] << 8 for i in range(256)]
    return {i: n for i, n in enumerate(words) if n}


def _fmt(hist):
    """Histogram jako text."""
    return " ".join(f"{v:02X}h x{n}" for v, n in sorted(hist.items())) or "none"


def run(exe):
    """Spustí program a porovná histogramy. Vrací True = PASS."""
    print(f"\n=== {exe.name} ===")
    tmp = Path(tempfile.mkdtemp(prefix="ctc2_pulse_"))
    emu = None
    ok = False
    try:
        emu = h.PipeEmu(exe, tmp)
        emu.call("pause")
        emu.call("media_run_mzf", {"path": str(_MZF)})
        emu.call("set_speed", {"mode": "max"})
        done = False
        for _i in range(20):
            emu.call("run", {"frames": 50})
            if _mem(emu, 0xD000 + 17 * 40, 4) == bytes([0x04, 0x0F, 0x0E, 0x05]):
                done = True
                break
        h.check(done, "the program finished (DONE on row 17)")
        bad = 0
        for k, (name, vec, ret) in enumerate(_EXPECT):
            raw = _mem(emu, _RES + k * 0x400, 0x400)
            v, r = _hist(raw[:0x200]), _hist(raw[0x200:])
            good = v == {vec: _NSAMP} and r == {ret: _NSAMP}
            bad += not good
            print(f"  {k} {name:8s} vector {_fmt(v)}, return address {_fmt(r)}, "
                  f"accepted {sum(v.values())} of {_NSAMP} "
                  f"(real MZ-800 {vec:02X}h, {ret:02X}h, all){'' if good else '  <-- differs'}")
        h.check(bad == 0, "all pulses accepted at the same place as on a real MZ-800")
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
