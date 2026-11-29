#!/usr/bin/env python3
"""E2E test: MCP ``media_insert`` zapíše cestu obrazu do INI jako GUI (krok S34).

Emulátor běží v režimu MCP pipe **bez** ``--no-save-ini`` (dočasný
``--cfg-dir`` a ``--config``); INI předem nastaví obraz mechaniky. Po
``media_insert`` jiného obrazu a ``shutdown`` se čte uložené INI, pak
druhý start nad tímtéž INI (už s ``--no-save-ini``) a ``media_state``:

  1  ``fdc0_fd0``: ``[FDC] wd279x_fdd0_dskpath`` = vložený obraz, po
     dalším startu je vložený (tak to bylo vždy - kontrola, že platí dál);
  2  ``ide8``: ``[IDE8] hdd0_filepath`` = vložený obraz, po dalším startu
     je vložený; dřív (2.0.7 i větev ui-redesign do S34) ``media_insert``
     cestu do INI nezapsal a po restartu se vrátil obraz z INI, výběr
     obrazu v GUI ji zapisoval (ide8_request_set_image());
  3  ``ide8`` z odpojeného disku (``hdd0_connected = 0``): po vložení
     ``hdd0_connected = 1`` a nová cesta;
  4  ``ide8``, obraz nejde otevřít (složka neexistuje): ``media_insert``
     selže a ``hdd0_filepath`` zůstane z INI;
  5  ``qd`` (MZ-1F11): ``[QDISK] mz1f11_std_filepath`` = vložený obraz.
     Po dalším startu se nekontroluje: s připojeným Unicardem (výchozí
     nastavení) se Quick Disk při startu přepne na zavaděč Unicard.

Zabíjí se jen vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (binárka nenalezena).
"""

import sys
import tempfile
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_cli_cmt import PipeEmu  # noqa: E402
from test_media_qd import QD_IMAGE_SIZE  # noqa: E402
from test_replay_media import make_dsk  # noqa: E402
from test_run_mzf_state import TestFailure  # noqa: E402

_REPO_ROOT = Path(__file__).resolve().parent.parent.parent

#: Velikost obrazu IDE8 v testu (prázdný obraz bez geometrie NIPOS).
_HDD_SIZE = 1024 * 1024
#: Začátek INI každého případu (bez automatického načtení breakpointů).
_INI_HEAD = "[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n"
#: Značka očekávané hodnoty v _case(): cesta vloženého obrazu.
_NEW = "NEW"


def _find_exe(name):
    """Najde binárku v kořeni repa (s příponou .exe i bez), jinak None."""
    for c in (_REPO_ROOT / (name + ".exe"), _REPO_ROOT / name):
        if c.is_file():
            return c
    return None


def _ini_value(ini, section, key):
    """Hodnota klíče ``key`` v sekci ``section`` uloženého INI, nebo None."""
    sec = None
    for line in ini.read_text(encoding="utf-8", errors="replace").splitlines():
        s = line.strip()
        if s.startswith("[") and s.endswith("]"):
            sec = s[1:-1]
        elif sec == section and "=" in s and s.split("=", 1)[0].strip() == key:
            return s.split("=", 1)[1].strip()
    return None


def _slot(emu, name):
    """Položka slotu z ``media_state`` (dict), nebo None."""
    st = emu.call("media_state")
    return next((s for s in st.get("slots") or [] if s.get("slot") == name), None)


def _same(a, b):
    """Stejná cesta (lomítka i velikost písmen jako ve Windows)."""
    return bool(a) and bool(b) and Path(a) == Path(b)


def _case(exe, tmp, name, slot, ini_extra, new, keys, expect_ok=True, check_restart=True):
    """Jeden případ: vložení, ukončení, INI, další start; vrací seznam selhání.

    @param keys Seznam (sekce, klíč, očekávaná hodnota): ``_NEW`` = vložený
           obraz, ``"INI:<jméno>"`` = obraz ``<jméno>`` ve složce případu
           (porovnání jako cesta), jiný text se porovná doslova. První klíč
           určuje obraz, který má být vložený po dalším startu při neúspěšném
           vložení.
    """
    cfg = tmp / name
    cfg.mkdir()
    ini = cfg / "emu.ini"
    ini.write_text(_INI_HEAD + ini_extra(cfg), encoding="utf-8")
    new_path = new(cfg)
    failed = []
    emu = PipeEmu(exe, cfg, ini, save_ini=True)
    try:
        emu.call("pause")
        try:
            emu.call("media_insert", {"slot": slot, "path": str(new_path), "ro": False})
            inserted = True
        except TestFailure as e:
            inserted = False
            print(f"  {name}: media_insert failed: {e}")
        if inserted != expect_ok:
            failed.append(f"{name}: media_insert {'succeeded' if inserted else 'failed'}")
    finally:
        emu.close()
    print(f"  {name}: emulator exit code {emu.proc.returncode}")
    def expected(want):
        if want == _NEW:
            return new_path
        if want.startswith("INI:"):
            return cfg / want[4:]
        return want

    for section, key, want in keys:
        got = _ini_value(ini, section, key)
        want = expected(want)
        ok = _same(got, want) if isinstance(want, Path) else (got == want)
        print(f"  {name}: INI after exit [{section}] {key} = {got!r}: {'ok' if ok else 'FAIL'}")
        if not ok:
            failed.append(f"{name}: INI [{section}] {key} = {got!r}, expected {str(want)!r}")
    if check_restart:
        emu2 = PipeEmu(exe, cfg, ini)
        try:
            emu2.call("pause")
            s = _slot(emu2, slot)
        finally:
            emu2.close()
        want = new_path if expect_ok else expected(keys[0][2])
        ok = bool(s and s.get("inserted") and _same(s.get("path"), want))
        print(f"  {name}: next start media_state inserted {s and s.get('inserted')}, "
              f"path {s and s.get('path')!r}: {'ok' if ok else 'FAIL'}")
        if not ok:
            failed.append(f"{name}: after the next start {slot} has {s and s.get('path')!r}, expected {str(want)!r}")
    return failed


def _hdd(cfg, name):
    p = cfg / name
    p.write_bytes(bytes(_HDD_SIZE))
    return p


def run(exe, tmp):
    """Všechny případy; selhání sbírá a ohlásí najednou."""
    def dsk(cfg, name):
        p = cfg / name
        make_dsk(p)
        return p

    def mzq(cfg, name):
        p = cfg / name
        p.write_bytes(bytes(QD_IMAGE_SIZE))
        return p

    failed = []
    failed += _case(exe, tmp, "1-fdc", "fdc0_fd0",
                    lambda c: f"[FDC]\nwd279x_fdd0_dskpath = {dsk(c, 'disk-ini.dsk').as_posix()}\n",
                    lambda c: dsk(c, "disk-new.dsk"),
                    [("FDC", "wd279x_fdd0_dskpath", _NEW)])
    failed += _case(exe, tmp, "2-ide8", "ide8",
                    lambda c: f"[IDE8]\nhdd0_connected = 1\nhdd0_filepath = {_hdd(c, 'hdd-ini.img').as_posix()}\n",
                    lambda c: _hdd(c, "hdd-new.img"),
                    [("IDE8", "hdd0_filepath", _NEW), ("IDE8", "hdd0_connected", "1")])
    failed += _case(exe, tmp, "3-ide8-disconnected", "ide8",
                    lambda c: f"[IDE8]\nhdd0_connected = 0\nhdd0_filepath = {_hdd(c, 'hdd-ini.img').as_posix()}\n",
                    lambda c: _hdd(c, "hdd-new.img"),
                    [("IDE8", "hdd0_filepath", _NEW), ("IDE8", "hdd0_connected", "1")])
    failed += _case(exe, tmp, "4-ide8-bad-path", "ide8",
                    lambda c: f"[IDE8]\nhdd0_connected = 1\nhdd0_filepath = {_hdd(c, 'hdd-ini.img').as_posix()}\n",
                    lambda c: c / "missing-dir" / "hdd-new.img",
                    [("IDE8", "hdd0_filepath", "INI:hdd-ini.img")], expect_ok=False, check_restart=False)
    failed += _case(exe, tmp, "5-qd", "qd",
                    lambda c: (f"[QDISK]\nmz1f11_connected = 1\nmz1f11_type = STANDARD\n"
                               f"mz1f11_std_filepath = {mzq(c, 'qd-ini.mzq').as_posix()}\n"),
                    lambda c: mzq(c, "qd-new.mzq"),
                    [("QDISK", "mz1f11_std_filepath", _NEW)], check_restart=False)
    if failed:
        raise TestFailure(f"{len(failed)} check(s) failed: {'; '.join(failed)}")


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    emu_test_proc.install(deadline_s=150)
    exe = _find_exe("mz800emu")
    if exe is None:
        print("SKIP: mz800emu binary not found")
        return 77
    print(f"Using binary: {exe}")
    tmp = Path(tempfile.mkdtemp(prefix="mz_media_insert_ini_"))
    ok = False
    try:
        run(exe, tmp)
        ok = True
    except TestFailure as e:
        print(f"FAIL: {e}")
    if ok:
        emu_test_proc.rmtree_retry(tmp)
        print("PASS")
        return 0
    print(f"Artifacts kept in {tmp}")
    return 1


if __name__ == "__main__":
    sys.exit(main())
