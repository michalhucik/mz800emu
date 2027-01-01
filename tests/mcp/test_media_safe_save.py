#!/usr/bin/env python3
"""E2E test: uložení obrazu diskety přes obnovovací kopii v režimu MCP pipe (rc-save E2a).

Změna bez programu jako v ``test_media_discard_unsaved.py``: DSK s chybnou
délkou stopy v hlavičce, emulátor ji při vložení opraví v kopii v paměti
(režim cached) a tu pak ukládá. Uložení selže vloženou chybou
(proměnná prostředí ``MZ800EMU_TEST_SAVE_FAULT``, generic_driver), čte se
jednou na proces, proto má každý případ vlastní emulátor.

Případy:

  1  ``orig_write:1`` (zápis originálu selže uprostřed, jednou):
     ``media_eject`` se odmítne chybou ``Unsaved changes:`` s cestou
     k obnovovací kopii ``a.rescue-YYYYMMDD-HHMMSS.dsk``; kopie má obsah
     opraveného obrazu; originál má původní délku (bez počátečního
     zkrácení); druhé ``media_eject`` uloží, originál má opravenou
     hlavičku a kopie zmizí;
  2  ``rescue_write:2`` (zápis kopie vedle obrazu i náhradní kopie v profilu
     selže): ``media_eject`` se odmítne, žádná kopie nezůstane, originál je
     bajtově beze změny; druhé ``media_eject`` uloží;
  3  bez vložené chyby: ``media_eject`` uloží, žádná kopie nevznikne;
  4  ``rescue_write:1`` a obraz jen pro čtení (opravy po revizi): kopie vedle
     obrazu selže, náhradní vznikne v ``<cfg>/rescue``, zápis obrazu selže;
     odmítnutí nese cestu ke kopii v profilu, kopie = opravený obraz;
     po zpřístupnění druhé ``media_eject`` uloží a kopii smaže.

Zabíjí se jen vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (binárka nenalezena nebo build bez testovacích háčků).
"""

import os
import sys
import tempfile
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_media_discard_unsaved import call_raw, make_dirty_dsk, set_ro, slot, start, expect, _TSIZE0, _REFUSED  # noqa: E402
from test_media_insert_ini import _find_exe  # noqa: E402
from test_run_mzf_state import TestFailure  # noqa: E402

#: Proměnná prostředí testovacího vložení chyby (generic_driver_test_save_fault()).
_ENV = "MZ800EMU_TEST_SAVE_FAULT"


def repaired(orig):
    """Obsah obrazu po opravě hlavičky emulátorem (to, co se ukládá)."""
    data = bytearray(orig)
    data[_TSIZE0] = (data[_TSIZE0] - 1) & 0xFF
    return bytes(data)


def rescues(cfg):
    """Obnovovací kopie obrazu a.dsk vedle obrazu i v náhradním adresáři profilu (cfg/rescue)."""
    return sorted(cfg.glob("a.rescue-*.dsk")) + sorted((cfg / "rescue").glob("a.rescue-*.dsk"))


def run_case(exe, tmp, name, fault):
    """Spustí emulátor s vložením chyby @p fault (None = bez) a vrátí (cfg, emu, orig)."""
    if fault:
        os.environ[_ENV] = fault
    else:
        os.environ.pop(_ENV, None)
    try:
        cfg, emu = start(exe, tmp, name)
    finally:
        os.environ.pop(_ENV, None)
    a = cfg / "a.dsk"
    orig = make_dirty_dsk(a)
    return cfg, emu, orig


def case_orig_fault(exe, tmp, fails):
    print("Case 1: the image file write fails in the middle, the rescue copy is kept")
    cfg, emu, orig = run_case(exe, tmp, "1-orig", "orig_write:1")
    a = cfg / "a.dsk"
    try:
        emu.call("media_insert", {"slot": "fdc0_fd0", "path": str(a)})
        r = call_raw(emu, "media_eject", {"slot": "fdc0_fd0"})
        err = r.get("error") or ""
        expect(not r.get("success") and err.startswith(_REFUSED), f"eject is refused: {err!r}", fails)
        found = rescues(cfg)
        expect(len(found) == 1, f"one rescue copy: {found}", fails)
        if found:
            rc = found[0]
            expect(str(rc.name) in err, f"the error names the rescue copy: {err!r}", fails)
            expect(rc.read_bytes() == repaired(orig), "the rescue copy equals the memory image", fails)
        expect(len(a.read_bytes()) == len(orig), "the image file keeps its length (no truncation first)", fails)
        s = slot(emu, "fdc0_fd0")
        expect(s and s.get("inserted"), f"the image stays inserted: {s}", fails)
        emu.call("media_eject", {"slot": "fdc0_fd0"})
        s = slot(emu, "fdc0_fd0")
        expect(s is not None and not s.get("inserted"), f"ejected on retry: {s}", fails)
    finally:
        emu.close()
    expect(a.read_bytes() == repaired(orig), "after retry the file has the repaired header", fails)
    expect(rescues(cfg) == [], "the rescue copy is removed after success", fails)


def case_rescue_fault(exe, tmp, fails):
    print("Case 2: both rescue copies fail, the image file is untouched")
    cfg, emu, orig = run_case(exe, tmp, "2-rescue", "rescue_write:2")
    a = cfg / "a.dsk"
    try:
        emu.call("media_insert", {"slot": "fdc0_fd0", "path": str(a)})
        r = call_raw(emu, "media_eject", {"slot": "fdc0_fd0"})
        err = r.get("error") or ""
        expect(not r.get("success") and err.startswith(_REFUSED), f"eject is refused: {err!r}", fails)
        expect(".rescue-" not in err, f"no rescue copy is named: {err!r}", fails)
        expect(rescues(cfg) == [], "no rescue copy is left", fails)
        expect(a.read_bytes() == orig, "the image file is unchanged", fails)
        emu.call("media_eject", {"slot": "fdc0_fd0"})
    finally:
        emu.close()
    expect(a.read_bytes() == repaired(orig), "after retry the file has the repaired header", fails)
    expect(rescues(cfg) == [], "no rescue copy after success", fails)


def case_no_fault(exe, tmp, fails):
    print("Case 3: without a fault the eject saves and no rescue copy is left")
    cfg, emu, orig = run_case(exe, tmp, "3-ok", None)
    a = cfg / "a.dsk"
    try:
        emu.call("media_insert", {"slot": "fdc0_fd0", "path": str(a)})
        emu.call("media_eject", {"slot": "fdc0_fd0"})
    finally:
        emu.close()
    expect(a.read_bytes() == repaired(orig), "the file has the repaired header", fails)
    expect(rescues(cfg) == [], "no rescue copy", fails)


def case_fallback_kept(exe, tmp, fails):
    print("Case 4: the copy next to the image fails, the profile copy is kept when the image is read-only")
    cfg, emu, orig = run_case(exe, tmp, "4-fallback", "rescue_write:1")
    a = cfg / "a.dsk"
    try:
        emu.call("media_insert", {"slot": "fdc0_fd0", "path": str(a)})
        set_ro(a, True)
        try:
            r = call_raw(emu, "media_eject", {"slot": "fdc0_fd0"})
        finally:
            set_ro(a, False)
        err = r.get("error") or ""
        expect(not r.get("success") and err.startswith(_REFUSED), f"eject is refused: {err!r}", fails)
        side = sorted(cfg.glob("a.rescue-*.dsk"))
        prof = sorted((cfg / "rescue").glob("a.rescue-*.dsk"))
        expect(side == [], f"no copy next to the image: {side}", fails)
        expect(len(prof) == 1, f"one copy in the profile: {prof}", fails)
        if prof:
            # Oddělovače se nesrovnávají: emulátor skládá cestu se zpětnými lomítky, Python z MSYS2
            # s nastaveným MSYSTEM píše cesty s lomítky dopřednými.
            expect(str(prof[0]).replace("\\", "/") in err.replace("\\", "/"), f"the error names the profile copy: {err!r}", fails)
            expect(prof[0].read_bytes() == repaired(orig), "the profile copy equals the memory image", fails)
        expect(a.read_bytes() == orig, "the read-only image is unchanged", fails)
        emu.call("media_eject", {"slot": "fdc0_fd0"})
        s = slot(emu, "fdc0_fd0")
        expect(s is not None and not s.get("inserted"), f"ejected on retry: {s}", fails)
    finally:
        emu.close()
    expect(a.read_bytes() == repaired(orig), "after retry the file has the repaired header", fails)
    expect(rescues(cfg) == [], "the profile copy is removed after success", fails)



def _hooks_missing():
    """True = binárka je bez testovacích háčků (MZ800EMU_TEST_HOOKS_BUILT=0 z CMake, volba MZ_TEST_HOOKS OFF)."""
    return os.environ.get("MZ800EMU_TEST_HOOKS_BUILT", "1") == "0"

def main():
    if _hooks_missing():
        print("SKIP: built without test hooks (MZ_TEST_HOOKS=OFF)")
        return 77
    emu_test_proc.install(deadline_s=150)
    exe = _find_exe("mz800emu")
    if exe is None:
        print("SKIP: mz800emu binary not found")
        return 77
    fails = []
    with tempfile.TemporaryDirectory(prefix="mz-safesave-") as td:
        tmp = Path(td)
        for fn in (case_orig_fault, case_rescue_fault, case_no_fault, case_fallback_kept):
            try:
                fn(exe, tmp, fails)
            except TestFailure as e:
                fails.append(f"{fn.__name__}: {e}")
                print(f"  FAIL: {e}")
    if fails:
        print(f"FAIL: {len(fails)} check(s)")
        return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
