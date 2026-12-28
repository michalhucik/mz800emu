#!/usr/bin/env python3
"""E2E test: logika přerušení Z80 PIO odpovídá skutečnému MZ-800 (MCP pipe).

Spustí tests/data/pio_int/pio_int.mzf a výsledky 40 scénářů (3000h + k * 16) i počty
odchylek mezi průchody (3400h + k * 2) porovná s tím, co týž program dal na skutečném
MZ-800 (2026-12-28, dvě spuštění): každý scénář 256x stejně.

Hlídá hlavně falešné přerušení při opuštění režimu 3 jen na bráně A (29 až 33)
a přednost brány A i před rozběhnutou obsluhou brány B (34 až 36).

Druhá část ověří, že breakpoint IRQ_SIG rozliší, která brána PIO linku INT stáhla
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

_MZF = Path(__file__).resolve().parent.parent / "data" / "pio_int" / "pio_int.mzf"
#: Naměřeno na MZ-800, pořadí podle čísla scénáře (popis v pio_int.asm).
_EXPECT = """
    -B- -B- B-  -B  B-  -B  B   -   -B  -
    B   B--B ---B B-B- B-B B-- B-B B-- --BB B-
    B-  -B  -B  -A- -A- A   -A  A--A A- -A-
    --- -A- --- --- AB- A-B BA- X-  XA- AX-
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


def run(exe):
    """Spustí program, porovná výsledky scénářů a ověří IRQ_SIG. Vrací True = PASS."""
    print(f"\n=== {exe.name} ===")
    tmp = Path(tempfile.mkdtemp(prefix="pio_int_"))
    emu = None
    ok = False
    try:
        emu = h.PipeEmu(exe, tmp)
        emu.call("pause")
        emu.call("media_run_mzf", {"path": str(_MZF)})
        emu.call("set_speed", {"mode": "max"})
        done = False
        for _i in range(40):
            emu.call("run", {"frames": 50})
            if _mem(emu, 0xD000 + 24 * 40, 4) == bytes([0x04, 0x0F, 0x0E, 0x05]):
                done = True
                break
        h.check(done, "the program finished (DONE on row 24)")
        res = _mem(emu, 0x3000, len(_EXPECT) * 16)
        mism = _mem(emu, 0x3400, len(_EXPECT) * 2)
        bad = 0
        for k, exp in enumerate(_EXPECT):
            got = res[k * 16:k * 16 + 6].decode("latin-1").rstrip()
            diff = mism[k * 2] | mism[k * 2 + 1] << 8
            if got != exp or diff:
                bad += 1
                print(f"  {k:02d} {got:6s} real MZ-800 {exp:6s} passes with another result: {diff}  <-- differs")
        h.check(bad == 0, f"all {len(_EXPECT)} scenarios give the same interrupts as on a real MZ-800")
        emu.close()
        emu = None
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
