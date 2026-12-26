#!/usr/bin/env python3
"""E2E test: obraz a čekací takty GDG ve scénářích shodných s C modelem netlistu (MCP pipe).

Každý případ z ``gdg_netlist_golden.json`` je jeden snímek s desítkami až stovkami přístupů
(zápisy do registrů GDG nebo do VRAM, čtení) v daných polohách řádku: přepnutí DMD mezi všemi
režimy, paleta, border, scroll, VRAM pod paprskem, řádky u svislých hranic canvasu, CKSW.
Test scénář odehraje v emulátoru a srovná

- otisk obrazu snímku (288 x 928 bodů),
- délku každého přístupového cyklu (čekací takty u VRAM a u portů GDG),
- přečtené bajty

s hodnotami, které se při vzniku dat shodovaly s C modelem netlistu GDG (projekt gdg-mz800,
commit je v datech) po odečtení rozdílů, kde emulátor vědomě drží měření na stroji proti modelu
(latence palety o 1 px, přechodové body 640 -> 320 podle měření U19). Selhání znamená, že změna
emulátoru pohnula bodem obrazu nebo čekacím taktem v místě ověřeném proti netlistu.

Data vyrábí emu-experiments gdg-fuzz (regress/mkgolden.py) z běhu srovnání s modelem; ručně se
neupravují. Po záměrné změně chování GDG je potřeba srovnání s modelem pustit znovu.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (žádná binárka). Výpisy anglicky.
"""
import hashlib
import json
import sys
from pathlib import Path

_HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(_HERE))
import emu_test_proc  # noqa: E402
import gdg_scenario as gs  # noqa: E402
import test_gdg_cksw as h  # noqa: E402


def image_hash(img):
    """Otisk celého obrazu snímku (seznam řádků po bajtech IGRB)."""
    hs = hashlib.sha256()
    for line in img:
        hs.update(line)
    return hs.hexdigest()


def tup(sc):
    """Scénář z JSON zpět do tvaru pro gdg_scenario (n-tice místo seznamů)."""
    sc = dict(sc)
    sc["setup"] = [tuple(x) for x in sc["setup"]]
    for key in ("events", "pre"):
        if key in sc:
            sc[key] = [(r, c, [tuple(i) for i in ins]) for r, c, ins in sc[key]]
    return sc


def run(exe):
    """Odehraje všechny případy; vrací True, když žádný neselhal."""
    data = json.loads((_HERE / "gdg_netlist_golden.json").read_text(encoding="utf-8"))
    emu = gs.Emu(exe)
    failed = 0
    try:
        for case in data["cases"]:
            sc = tup(case["scenario"])
            _ph, res, img, _pre = gs.run_emu(emu, sc, case["phase"])
            _times, lens, rd = gs.flatten(sc, res)
            bad = []
            if image_hash(img) != case["image"]:
                bad.append("image")
            if lens != case["lens"]:
                bad.append("cycle lengths (wait states)")
            if rd != case["read"]:
                bad.append("read data")
            failed += bool(bad)
            print("%s %s%s" % ("FAIL" if bad else "ok  ", case["name"], ": " + ", ".join(bad) if bad else ""),
                  flush=True)
    finally:
        emu.close()
    print("%d cases, %d failed (model commit %s)" % (len(data["cases"]), failed, data["model_commit"][:12]))
    return failed == 0


def main():
    emu_test_proc.install(deadline_s=560)
    exe = h._find_exe("mz800emu")
    if exe is None:
        print("SKIP: no emulator binary found")
        return 77
    ok = run(exe)
    print("\nRESULT:", "PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
