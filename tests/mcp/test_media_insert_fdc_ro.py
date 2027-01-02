#!/usr/bin/env python3
"""E2E test: MCP ``media_insert`` s ``ro`` u diskety nastaví ochranu proti zápisu.

Do mz800new ``147e6b11b`` (i ve 2.0.8) větev FDC příkazu
``DBGAPI_CMD_MEDIA_INSERT`` parametr ``ro`` tiše ignorovala: disketa
vložená s ``"ro": true`` se emulovanému systému nabídla se zápisem a změny
se uložily do původního souboru obrazu. Quick Disk ``ro`` dodržoval.

V případech 1 a 2 zapíše program na Z80 celý sektor platného DSK obrazu.
Po vysunutí se ověří obsah původního sektoru na chráněném obrazu
a nového sektoru na zapisovatelném obrazu.

Emulátor běží v režimu MCP pipe **bez** ``--no-save-ini`` (vlastní
``--cfg-dir`` a ``--config`` pro každý případ), po ukončení se čte INI:

  1  ``path``, ``ro: true``: ``media_state`` ukáže ``ro``, po vysunutí je
     soubor bajtově beze změny, INI ``wd279x_fdd0_readonly = 1``;
  2  ``path``, ``ro: false`` nad INI s ochranou: bez ochrany, vysunutí
     uloží zapsaný sektor, INI ``wd279x_fdd0_readonly = 0``;
  3  ``path`` bez ``ro`` nad INI s ochranou: ochrana podle INI, INI se
     nemění (chování před opravou);
  4  ``bytes_b64``, ``ro: true``: ochrana jen pro vložený obraz, INI bez
     ochrany zůstane;
  5  ``bytes_b64``, ``ro: false`` nad INI s ochranou: vložený obraz bez
     ochrany, INI s ochranou zůstane;
  6  ``path``, ``ro: true``, prázdný soubor: vložení selže a volba
     ochrany v INI zůstane, jaká byla;
  7  ``ro`` jiného typu než true a false (text, číslo, null) u slotů
     ``fdc0_fd0``, ``qd`` a ``gide0``: příkaz se odmítne a vložený obraz
     zůstane chráněný, i v INI. Do verze 2.0.8 včetně taková hodnota
     platila jako false a ochranu sundala.

Zabíjí se jen vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (binárka nenalezena).
"""

import base64
import sys
import tempfile
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from gide_programs import make_image  # noqa: E402
from test_cli_cmt import PipeEmu  # noqa: E402
from test_media_discard_unsaved import slot  # noqa: E402
from test_media_insert_ini import _find_exe, _ini_value, _INI_HEAD  # noqa: E402
from test_replay_media import make_dsk  # noqa: E402
from test_sfd800 import output, run_code, wd, write_sector  # noqa: E402
from test_run_mzf_state import TestFailure  # noqa: E402

#: Slot a klíč ochrany v INI (fdc_readonly_keyname()).
_SLOT = "fdc0_fd0"
_KEY = ("FDC", "wd279x_fdd0_readonly")
_PAYLOAD = bytes([0x36]) * 256


def _ini(cfg, protected):
    """Zapíše INI případu; ``protected`` = ochrana mechaniky FD0 v INI (None = klíč chybí)."""
    ini = cfg / "emu.ini"
    text = _INI_HEAD
    if protected is not None:
        text += f"[FDC]\nwd279x_fdd0_readonly = {1 if protected else 0}\n"
    ini.write_text(text, encoding="utf-8")
    return ini


def _check(cond, msg, fails):
    """Vypíše výsledek kontroly a selhání zapíše do ``fails``."""
    print(f"  {msg}: {'ok' if cond else 'FAIL'}")
    if not cond:
        fails.append(msg)


def _run(exe, tmp, name, protected, insert_args, image, expect_ro, expect_saved, expect_ini, fails,
         expect_ok=True, write=False):
    """Jeden případ: vložení, ``media_state``, vysunutí, ukončení, INI a soubor.

    @param protected    Ochrana FD0 v INI před během (None = klíč chybí).
    @param insert_args  Argumenty ``media_insert`` kromě ``slot`` (funkce cesty
                        k obrazu -> dict).
    @param image        Funkce (složka případu) -> (cesta, obsah před vložením).
    @param expect_ro    Očekávané ``ro`` v ``media_state`` po vložení.
    @param expect_saved True = vysunutí zapíše změněný obraz, False = soubor
                        beze změny, None = nekontroluje se.
    @param expect_ini   Očekávaná hodnota klíče ochrany v INI po ukončení
                        (``None`` = klíč chybí nebo 0).
    @param expect_ok    Očekávaný výsledek ``media_insert``.
    """
    print(f"case {name}")
    cfg = tmp / name
    cfg.mkdir()
    ini = _ini(cfg, protected)
    path, before = image(cfg)
    emu = PipeEmu(exe, cfg, ini, save_ini=True)
    try:
        emu.call("pause")
        try:
            emu.call("media_insert", {"slot": _SLOT, **insert_args(path)})
            ok = True
        except TestFailure as e:
            ok = False
            print(f"  media_insert failed: {e}")
        _check(ok == expect_ok, f"{name}: media_insert {'succeeded' if ok else 'failed'}", fails)
        if ok:
            st = slot(emu, _SLOT)
            _check(bool(st and st.get("inserted")) and st.get("ro") is expect_ro,
                   f"{name}: media_state ro = {st and st.get('ro')!r}, expected {expect_ro!r}", fails)
            if write:
                emu.call("mem_write", {"addr": 0x4000, "data_hex": _PAYLOAD.hex()})
                code = output(0xdc, 0x84) + wd(0xd9, 0) + wd(0xda, 1) + wd(0xd8, 0xa0)
                run_code(emu, code + write_sector(), frames=12)
                status = emu.call("get_periph_wd1793")["reg_status"]
                _check(status == (0x40 if expect_ro else 0),
                       f"{name}: Write Sector status {status:02X}h", fails)
            emu.call("media_eject", {"slot": _SLOT})
    finally:
        emu.close()
    if expect_saved is not None:
        after = path.read_bytes()
        changed = after != before
        _check(changed == expect_saved,
               f"{name}: image file {'changed' if changed else 'unchanged'} after eject", fails)
        if expect_saved:
            _check(after[0x200:0x300] == _PAYLOAD,
                   f"{name}: sector 1 holds the bytes written by the Z80", fails)
    got = _ini_value(ini, *_KEY)
    if expect_ini is None:
        good = got in (None, "0")
    else:
        good = (got == expect_ini)
    _check(good, f"{name}: INI [{_KEY[0]}] {_KEY[1]} = {got!r}, expected {expect_ini or 'missing or 0'!r}",
           fails)


def _clean(cfg):
    """Obraz bez změn."""
    p = cfg / "a.dsk"
    make_dsk(p)
    return p, p.read_bytes()


def _not_dsk(cfg):
    """Prázdný soubor: jde otevřít (fdc_drive_check_replace() projde), vložení selže."""
    p = cfg / "a.dsk"
    p.write_bytes(b"")
    return p, p.read_bytes()


#: Hodnoty, které nejsou true ani false.
_BAD_RO = ("true", "yes", 1, 0, None, [True])


def _run_bad_ro(exe, tmp, fails):
    """Případ 7: neplatné ``ro`` se odmítne dřív, než se médium nebo nastavení změní."""
    print("case 7-bad-ro")
    cfg = tmp / "7-bad-ro"
    cfg.mkdir()
    ini = _ini(cfg, None)
    images = {}
    for name in ("fdc0_fd0", "qd", "gide0"):
        images[name] = [cfg / f"{name}_{i}.img" for i in (0, 1)]
    for i in (0, 1):
        make_dsk(images["fdc0_fd0"][i])
        images["qd"][i].write_bytes(bytes(82958))
        make_image(images["gide0"][i], 0x21 + i)
    emu = PipeEmu(exe, cfg, ini, save_ini=True)
    try:
        emu.call("pause")
        emu.call("periph_attach", {"kind": "gide"})
        for name, (first, second) in images.items():
            emu.call("media_insert", {"slot": name, "path": str(first), "ro": True})
            before = slot(emu, name)
            _check(bool(before and before["inserted"] and before["ro"]), f"7 {name}: inserted write-protected", fails)
            for bad in _BAD_RO:
                try:
                    emu.call("media_insert", {"slot": name, "path": str(second), "ro": bad})
                    err = "accepted"
                except TestFailure as e:
                    err = str(e)
                _check("Invalid ro" in err and slot(emu, name) == before,
                       f"7 {name}: ro {bad!r} is refused and the medium stays ({err})", fails)
    finally:
        emu.close()
    for sec, key in (_KEY, ("QDISK", "mz1f11_write_protected"), ("GIDE", "hdd0_readonly")):
        got = _ini_value(ini, sec, key)
        _check(got == "1", f"7 INI [{sec}] {key} = {got!r}, expected '1'", fails)


def _b64(path):
    """Obsah souboru jako base64 pro ``bytes_b64``."""
    return base64.b64encode(path.read_bytes()).decode("ascii")


def main():
    exe = _find_exe("mz800emu")
    if exe is None:
        print("SKIP: mz800emu binary not found")
        return 77
    fails = []
    with tempfile.TemporaryDirectory(prefix="mz-fdc-ro-") as td:
        tmp = Path(td)
        _run(exe, tmp, "1-path-ro", None, lambda p: {"path": str(p), "ro": True}, _clean,
             True, False, "1", fails, write=True)
        _run(exe, tmp, "2-path-rw", True, lambda p: {"path": str(p), "ro": False}, _clean,
             False, True, "0", fails, write=True)
        _run(exe, tmp, "3-path-no-ro", True, lambda p: {"path": str(p)}, _clean,
             True, False, "1", fails)
        _run(exe, tmp, "4-b64-ro", None, lambda p: {"bytes_b64": _b64(p), "ro": True}, _clean,
             True, None, None, fails)
        _run(exe, tmp, "5-b64-rw", True, lambda p: {"bytes_b64": _b64(p), "ro": False}, _clean,
             False, None, "1", fails)
        _run(exe, tmp, "6-path-ro-fail", None, lambda p: {"path": str(p), "ro": True}, _not_dsk,
             None, None, None, fails, expect_ok=False)
        _run_bad_ro(exe, tmp, fails)
    if fails:
        print(f"FAIL: {len(fails)} check(s) failed")
        return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
