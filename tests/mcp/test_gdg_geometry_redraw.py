#!/usr/bin/env python3
"""E2E test: překreslení řádků po změně geometrie obrazu (MCP pipe).

Geometrie řádku (kde končí levý border, kde začíná pravý border a kde končí
viditelná část řádku) závisí na bitu 2 registru DMD (režim 640: canvas ve
sloupcích 152 až 791, jinak 154 až 793; v režimu 640 je sloupec 927
zatemnění) a na bitu CKSW (kratší řádek). Sloupce 152, 153, 792, 793
a 911 až 927 tak patří podle režimu jednou canvasu, jednou borderu nebo
zatemnění. Řádek nakreslený s jinou geometrií, než jakou má teď, se musí
nakreslit znovu, ať geometrii změnilo cokoliv. Jinak v těch sloupcích
zůstane obsah z dřívějších snímků (chyba: po tlačítku RESET z 640x200 zůstal
ve sloupcích 152 a 153 obsah canvasu, dokud něco jiného neoznačilo border
k překreslení, v CP/M asi 85 snímků).

Změna i kontrola probíhají za volného běhu: každé zastavení emulace
(konec run(frames), run_until_raster, pauza) border k překreslení označí
samo a chybu by zakrylo. Mezi změnou a zastavením proto musí uběhnout
aspoň dva celé snímky bez zastavení.

Kroky:
  1  RESET za běhu z 640x200 při černém borderu (reset nastaví DMD 00h
     přímo, mimo zápis registru, a ROM pak zapne režim MZ-700 08h, který
     geometrii nemění): v posledním dokončeném snímku jsou sloupce 152 a 153
     ve všech řádcích canvasu barvy borderu;
  2  zápis DMD 04h -> 08h (640x200 -> MZ-700) za běhu bez změny barvy
     borderu: totéž (cesta zápisem registru);
  3  zápis CKSW 1 a pak 0 za běhu v 320x200 s modrým borderem: sloupce 912
     až 927 jsou s CKSW 1 zatemněné (jiné barvy než border), po CKSW 0 znovu
     barvy borderu, v každém řádku canvasu.

Kroky 2 a 3 hlídají, že zápis registru nepotřebuje vlastní označení borderu
ke kreslení: stačí kontrola geometrie řádku ve framebufferu.

Jen MZ-800. Binárka se hledá v kořeni repa nebo v adresáři z proměnné
``MZ_EMU_DIR``. Proces běží izolovaně (dočasný profil); zabíjí se jen vlastní
PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (žádná binárka).
"""

import gettext
import sys
import tempfile
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
import test_gdg_cksw as h  # noqa: E402 - PipeEmu a příprava stroje
import test_gdg_hw_fixes as f  # noqa: E402 - snímek a spuštění kódu

_ = gettext.gettext

#: Řádky canvasu (mz800_video.h).
_CANVAS_FIRST_ROW = 46
_CANVAS_LAST_ROW = 245

#: Sloupce, které v režimu 640 patří canvasu a jinak borderu.
_COLS_640_ONLY = (152, 153)

#: Sloupce, které na krátkém řádku (CKSW 1, 320x200) patří zatemnění a jinak borderu.
_COLS_CKSW = tuple(range(912, 928))

#: Port CKSW (bit 7 hodnoty).
_PORT_CKSW = 0x07CF


def _fill_640(emu):
    """Režim 640x200, celé roviny I a II FFh, položky palety 1 až 3 = barva 4, border černý.

    Doběhne 3 snímky, aby se příznaky změn obrazu a borderu po zápisech
    ustálily (platí pro tento a příští snímek).
    """
    f._run_code(emu, "dbe0" "3e03d3cc" "210080" "36ff" "110180" "013f1f" "edb0" "dbe1", 8)
    for value in (0x00, 0x14, 0x24, 0x34):
        emu.call("io_write", {"port": 0xF0, "value": value})
    emu.call("io_write", {"port": 0x06CF, "value": 0x00})
    emu.call("io_write", {"port": 0xCE, "value": 0x04})
    emu.call("run", {"frames": 3})
    _w, px = f._frame(emu)
    line = 100
    fill, border = px(400, line), px(100, line)
    h.check(fill != border and all(px(x, line) == fill for x in _COLS_640_ONLY),
            "precondition: 640x200 canvas covers columns 152 and 153 and differs from the border")
    return fill


def _check_cols_are_border(emu, what):
    """Ve všech řádcích canvasu mají sloupce 152 a 153 barvu borderu (sloupec 100)."""
    _w, px = f._frame(emu)
    bad = [(row, x) for row in range(_CANVAS_FIRST_ROW, _CANVAS_LAST_ROW + 1)
           for x in _COLS_640_ONLY if px(x, row) != px(100, row)]
    h.check(not bad, f"{what}: columns 152 and 153 show the border in every canvas row "
                     f"({len(bad)} stale points, first {bad[:4]})")


def _wait_frames(emu, count, timeout=20.0):
    """Za volného běhu počká, až uběhne ``count`` snímků (čítač snímků GDG)."""
    start = f._gdg(emu)["total_screens"]
    deadline = time.time() + timeout
    while time.time() < deadline:
        if f._gdg(emu)["total_screens"] - start >= count:
            return
        time.sleep(0.02)
    raise h.TestFailure(f"{count} frames did not pass within {timeout:.0f} s of free run")


def _change_while_running(emu, call, data=None):
    """Volný běh: 3 snímky, změna (příkaz MCP), 4 snímky, zastavení.

    Před změnou se příznaky změn z poslední pauzy ustálí (platí pro tento
    a příští snímek), po změně uběhnou aspoň dva celé snímky.
    """
    emu.call("run")
    _wait_frames(emu, 3)
    emu.call(call, data)
    _wait_frames(emu, 4)
    emu.call("pause")


def _step_reset_from_640(emu):
    """Krok 1: RESET za běhu z 640x200."""
    _fill_640(emu)
    _change_while_running(emu, "reset")
    dmd = f._gdg(emu).get("regDMD")
    h.check(dmd is not None and (dmd & 0x04) == 0,
            f"after RESET the ROM leaves a mode without bit 2 of DMD (got {dmd})")
    _check_cols_are_border(emu, "RESET in 640x200")


def _step_write_640_to_700(emu):
    """Krok 2: zápis DMD 04h -> 08h za běhu bez změny barvy borderu."""
    h._setup(emu)
    _fill_640(emu)
    _change_while_running(emu, "io_write", {"port": 0xCE, "value": 0x08})
    _check_cols_are_border(emu, "DMD 04h -> 08h")


def _cksw_cols_bad(emu, want_border):
    """Body sloupců 912 až 927 v řádcích canvasu, které nemají očekávanou barvu.

    ``want_border`` True: barva borderu (sloupec 100); False: jiná barva
    (zatemnění krátkého řádku).
    """
    _w, px = f._frame(emu)
    return [(row, x) for row in range(_CANVAS_FIRST_ROW, _CANVAS_LAST_ROW + 1)
            for x in _COLS_CKSW if (px(x, row) == px(100, row)) != want_border]


def _step_cksw(emu):
    """Krok 3: CKSW 1 a pak 0 za běhu, 320x200, modrý border."""
    h._setup(emu)
    emu.call("io_write", {"port": 0x06CF, "value": 0x01})
    emu.call("run", {"frames": 3})
    bad = _cksw_cols_bad(emu, True)
    h.check(not bad, f"precondition: columns 912-927 show the blue border with CKSW 0 ({len(bad)} points)")
    _change_while_running(emu, "io_write", {"port": _PORT_CKSW, "value": 0x80})
    bad = _cksw_cols_bad(emu, False)
    h.check(not bad, f"CKSW 0 -> 1: columns 912-927 are blanked in every canvas row "
                     f"({len(bad)} stale points, first {bad[:4]})")
    _change_while_running(emu, "io_write", {"port": _PORT_CKSW, "value": 0x00})
    bad = _cksw_cols_bad(emu, True)
    h.check(not bad, f"CKSW 1 -> 0: columns 912-927 show the border in every canvas row "
                     f"({len(bad)} stale points, first {bad[:4]})")


def run(exe):
    """Všechny kroky testu na jedné binárce. Vrací True = PASS."""
    print(f"\n=== {exe.name} ===")
    tmp = Path(tempfile.mkdtemp(prefix="gdg_geometry_redraw_"))
    emu = None
    ok = False
    try:
        emu = h.PipeEmu(exe, tmp)
        h._setup(emu)
        _step_reset_from_640(emu)
        _step_write_640_to_700(emu)
        _step_cksw(emu)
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
