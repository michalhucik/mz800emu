#!/usr/bin/env python3
"""E2E test: logika přerušení Z80 PIO odpovídá skutečnému MZ-800 (MCP pipe).

Spustí programy pio_int.mzf (40 scénářů) a pio_int2.mzf (23) z tests/data/pio_int
a výsledky scénářů (3000h + k * 16) i počty odchylek mezi průchody (3400h + k * 2)
porovná s tím, co tytéž programy daly na skutečném MZ-800 (2026-12-28, dvě spuštění
každého): každý scénář 256x stejně.

Hlídá hlavně falešné přerušení při opuštění režimu 3 jen na bráně A (29 až 33, druhý
program 16 až 22), přednost brány A i před rozběhnutou obsluhou brány B (34 až 36)
a konec obsluhy B při čekající žádosti A (druhý program 11 až 14).

Poslední část ověří, že breakpoint IRQ_SIG rozliší, která brána PIO linku INT stáhla
(dřív se žádost PIO hlásila jako jiný zdroj a filtr na bránu nikdy nezastavil).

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

_DATA = Path(__file__).resolve().parent.parent / "data" / "pio_int"
_MZF = _DATA / "pio_int.mzf"
_MZF2 = _DATA / "pio_int2.mzf"
#: Naměřeno na MZ-800, pořadí podle čísla scénáře (popis v pio_int.asm).
_EXPECT = """
    -B- -B- B-  -B  B-  -B  B   -   -B  -
    B   B--B ---B B-B- B-B B-- B-B B-- --BB B-
    B-  -B  -B  -A- -A- A   -A  A--A A- -A-
    --- -A- --- --- AB- A-B BA- X-  XA- AX-
""".split()
#: Totéž pro doplněk (popis v pio_int2.asm).
_EXPECT2 = """
    B-   B-   B-  B-   B-   B-   B-  BB- B-  A-
    A-   BA-B BAB- BBA BA-B A--B -A- -A- --- -A-
    --   --   -A-
""".split()


def _check_irq_sig(exe, tmp, port, mask):
    """Program musí zastavit na breakpointu IRQ_SIG s filtrem jen na danou bránu PIO."""
    emu = h.PipeEmu(exe, tmp)
    try:
        emu.call("pause")
        emu.call("media_run_mzf", {"path": str(_MZF)})
        emu.call("set_speed", {"mode": "max"})
        emu.call("bp_create_with_init", {
            "fields": ["type", "irq_sig_source_mask", "action", "enabled"],
            "type": "IRQ_SIG", "irq_sig_source_mask": mask, "action": "pause", "enabled": True})
        why = None
        for _i in range(24):
            why = emu.call("run", {"frames": 50}).get("stopped_by")
            if why != "frames":
                break
        h.check(why == "breakpoint", f"IRQ_SIG breakpoint for PIO port {port} stops ({why})")
    finally:
        emu.close()


def _check_scenarios(exe, tmp, mzf, expect):
    """Spustí měřicí program a porovná výsledky všech scénářů s naměřenými na MZ-800."""
    print(f"  {mzf.name}:")
    emu = h.PipeEmu(exe, tmp)
    try:
        emu.call("pause")
        emu.call("media_run_mzf", {"path": str(mzf)})
        emu.call("set_speed", {"mode": "max"})
        done = False
        for _i in range(40):
            emu.call("run", {"frames": 50})
            if _mem(emu, 0xD000 + 24 * 40, 4) == bytes([0x04, 0x0F, 0x0E, 0x05]):
                done = True
                break
        h.check(done, "the program finished (DONE on row 24)")
        res = _mem(emu, 0x3000, len(expect) * 16)
        mism = _mem(emu, 0x3400, len(expect) * 2)
        bad = 0
        for k, exp in enumerate(expect):
            got = res[k * 16:k * 16 + 6].decode("latin-1").rstrip()
            diff = mism[k * 2] | mism[k * 2 + 1] << 8
            if got != exp or diff:
                bad += 1
                print(f"  {k:02d} {got:6s} real MZ-800 {exp:6s} passes with another result: {diff}  <-- differs")
        h.check(bad == 0, f"all {len(expect)} scenarios give the same interrupts as on a real MZ-800")
    finally:
        emu.close()


def run(exe):
    """Porovná scénáře obou programů a ověří IRQ_SIG. Vrací True = PASS."""
    print(f"\n=== {exe.name} ===")
    tmp = Path(tempfile.mkdtemp(prefix="pio_int_"))
    ok = False
    try:
        for mzf, expect in ((_MZF, _EXPECT), (_MZF2, _EXPECT2)):
            sub = tmp / mzf.stem
            sub.mkdir()
            _check_scenarios(exe, sub, mzf, expect)
        for port, mask in (("A", 1), ("B", 2)):
            sub = tmp / f"irq_sig_{port}"
            sub.mkdir()
            _check_irq_sig(exe, sub, port, mask)
        ok = True
        return True
    except h.TestFailure as e:
        print(f"  FAILED: {e}")
        return False
    finally:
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
