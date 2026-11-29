#!/usr/bin/env python3
"""E2E test: Quick Disk po přepnutí ze zavaděče Unicard na MZ-1F11 (krok S36).

S připojeným Unicardem (výchozí INI) start přepne Quick Disk na zavaděč
Unicard; cesta obrazu MZ-1F11 (``[QDISK] mz1f11_std_filepath``) v nastavení
zůstane. Přepnutí na MZ-1F11 (``periph_attach`` qd ``mz1f11``, stejná
``qdisk_apply_connection()`` jako volba v menu) dřív cestu smazalo
a mechanika zůstala prázdná (i 2.0.7, ``qdisk_deactivate_unicard_boot_loader()``
volala ``qdisk_open_image("")``). Teď se obraz z nastavení vloží jako při
startu s MZ-1F11 bez Unicardu a cesta zůstane i v INI po ukončení.

Případy (MCP pipe bez ``--no-save-ini``, vlastní ``--cfg-dir`` a ``--config``):

  1. INI s cestou obrazu: ``media_state`` qd ukáže zavaděč; po přepnutí na
     MZ-1F11 obraz z INI (vložený, cesta); ``settings_get`` cestu drží;
     přepnutí zpět na zavaděč Unicard (``periph_attach`` qd ``unicard``)
     cestu nemění; po ukončení má INI cestu;
  2. INI bez cesty obrazu: po přepnutí na MZ-1F11 je mechanika prázdná
     (proti-cíl: nevkládat obraz, když v nastavení žádný není) a INI cestu
     nemá;
  3. start s odpojeným Unicardem (``[UNICARD] connected = 0``) a mechanikou
     uloženou na zavaděči (``mz1f11_type = UNICARD``): start ji přepne na
     MZ-1F11 a vloží obraz z INI (dřív prázdná mechanika a smazaná cesta);
     INI po ukončení má cestu a typ ``STANDARD``;
  4. vysunutí zavaděče Unicard (``media_eject`` qd, S37): cesta MZ-1F11
     zůstane (dřív ji ``qdisk_umount()`` smazalo, i 2.0.7) a přepnutí na
     MZ-1F11 pak obraz z INI vloží; INI po ukončení cestu drží;
  5. ``media_insert`` qd s ``bytes_b64`` se zavaděčem Unicard a cestou
     MZ-1F11 v INI, která ukazuje na neexistující soubor (S37): vloží se
     dočasný obraz a cesta v nastavení i v INI zůstane (dřív ji přepnutí
     na MZ-1F11 smazalo, když soubor z INI nešel otevřít); chybějící
     soubor nevznikne.

Zabíjí se jen vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (binárka nenalezena).
"""

import base64
import sys
import tempfile
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_cli_cmt import PipeEmu  # noqa: E402
from test_media_insert_ini import _find_exe, _ini_value, _same, _slot, _INI_HEAD  # noqa: E402
from test_media_qd import QD_IMAGE_SIZE  # noqa: E402
from test_run_mzf_state import TestFailure  # noqa: E402


def _qd(emu):
    """Stav slotu qd z ``media_state``: (vložený, cesta)."""
    s = _slot(emu, "qd") or {}
    return bool(s.get("inserted")), s.get("path") or ""


def _cfg_path(emu):
    """Hodnota ``QDISK/mz1f11_std_filepath`` z ``settings_get``."""
    return emu.call("settings_get", {"key": "QDISK/mz1f11_std_filepath"}).get("value") or ""


def _switch(emu, qtype):
    """Přepne Quick Disk jako volba v menu (``periph_attach`` qd)."""
    return emu.call("periph_attach", {"kind": "qd", "options": {"type": qtype}})


def run(exe, tmp):
    """Všechny případy; selhání sbírá a ohlásí najednou."""
    failed = []

    def check(name, good, what):
        print(f"  {name}: {what}: {'ok' if good else 'FAIL'}")
        if not good:
            failed.append(f"{name}: {what}")

    # 1. INI s cestou obrazu
    name = "1-path"
    cfg = tmp / name
    cfg.mkdir()
    img = cfg / "qd-image.mzq"
    img.write_bytes(bytes(QD_IMAGE_SIZE))
    ini = cfg / "emu.ini"
    ini.write_text(_INI_HEAD + f"[QDISK]\nmz1f11_std_filepath = {img}\n", encoding="utf-8")
    emu = PipeEmu(exe, cfg, ini, save_ini=True)
    try:
        emu.call("pause")
        ins, path = _qd(emu)
        print(f"  {name}: after start media_state qd inserted {ins}, path {path!r}")
        check(name, "mzfloader" in path, "the start switched the drive to the Unicard boot loader")
        r = _switch(emu, "mz1f11")
        ins, path = _qd(emu)
        check(name, ins and _same(path, img),
              f"after periph_attach mz1f11 ({r}) media_state qd inserted {ins}, path {path!r}")
        got = _cfg_path(emu)
        check(name, _same(got, img), f"settings_get mz1f11_std_filepath = {got!r}")
        r = _switch(emu, "unicard")
        ins, path = _qd(emu)
        got = _cfg_path(emu)
        print(f"  {name}: after periph_attach unicard ({r}) media_state qd inserted {ins}, path {path!r}")
        check(name, "mzfloader" in path and _same(got, img),
              f"back on the Unicard boot loader, settings_get mz1f11_std_filepath = {got!r}")
        r = _switch(emu, "mz1f11")
        ins, path = _qd(emu)
        check(name, ins and _same(path, img),
              f"second periph_attach mz1f11 ({r}) media_state qd inserted {ins}, path {path!r}")
    finally:
        emu.close()
    got = _ini_value(ini, "QDISK", "mz1f11_std_filepath")
    check(name, _same(got, img), f"INI after exit [QDISK] mz1f11_std_filepath = {got!r}")

    # 2. INI bez cesty obrazu (proti-cíl)
    name = "2-no-path"
    cfg = tmp / name
    cfg.mkdir()
    ini = cfg / "emu.ini"
    ini.write_text(_INI_HEAD, encoding="utf-8")
    emu = PipeEmu(exe, cfg, ini, save_ini=True)
    try:
        emu.call("pause")
        r = _switch(emu, "mz1f11")
        ins, path = _qd(emu)
        check(name, not ins, f"after periph_attach mz1f11 ({r}) media_state qd inserted {ins}, path {path!r}")
    finally:
        emu.close()
    got = _ini_value(ini, "QDISK", "mz1f11_std_filepath")
    check(name, not got, f"INI after exit [QDISK] mz1f11_std_filepath = {got!r}")

    # 3. start s odpojeným Unicardem, mechanika uložená na zavaděči
    name = "3-start-unicard-off"
    cfg = tmp / name
    cfg.mkdir()
    img = cfg / "qd-image.mzq"
    img.write_bytes(bytes(QD_IMAGE_SIZE))
    ini = cfg / "emu.ini"
    ini.write_text(_INI_HEAD + "[UNICARD]\nconnected = 0\n"
                   f"[QDISK]\nmz1f11_type = UNICARD\nmz1f11_std_filepath = {img}\n", encoding="utf-8")
    emu = PipeEmu(exe, cfg, ini, save_ini=True)
    try:
        emu.call("pause")
        ins, path = _qd(emu)
        check(name, ins and _same(path, img), f"after start media_state qd inserted {ins}, path {path!r}")
    finally:
        emu.close()
    got = _ini_value(ini, "QDISK", "mz1f11_std_filepath")
    check(name, _same(got, img), f"INI after exit [QDISK] mz1f11_std_filepath = {got!r}")
    got = _ini_value(ini, "QDISK", "mz1f11_type")
    check(name, got == "STANDARD", f"INI after exit [QDISK] mz1f11_type = {got!r}")

    # 4. vysunutí obrazu zavaděče Unicard (S37 J4)
    name = "4-eject-loader"
    cfg = tmp / name
    cfg.mkdir()
    img = cfg / "qd-image.mzq"
    img.write_bytes(bytes(QD_IMAGE_SIZE))
    ini = cfg / "emu.ini"
    ini.write_text(_INI_HEAD + f"[QDISK]\nmz1f11_std_filepath = {img}\n", encoding="utf-8")
    emu = PipeEmu(exe, cfg, ini, save_ini=True)
    try:
        emu.call("pause")
        ins, path = _qd(emu)
        check(name, ins and "mzfloader" in path,
              f"after start media_state qd inserted {ins}, path {path!r} (the Unicard boot loader)")
        emu.call("media_eject", {"slot": "qd"})
        ins, path = _qd(emu)
        got = _cfg_path(emu)
        print(f"  {name}: after media_eject media_state qd inserted {ins}, path {path!r}")
        check(name, not ins, f"after media_eject the boot loader is ejected (inserted {ins})")
        check(name, _same(got, img), f"after media_eject settings_get mz1f11_std_filepath = {got!r}")
        r = _switch(emu, "mz1f11")
        ins, path = _qd(emu)
        check(name, ins and _same(path, img),
              f"after periph_attach mz1f11 ({r}) media_state qd inserted {ins}, path {path!r}")
    finally:
        emu.close()
    got = _ini_value(ini, "QDISK", "mz1f11_std_filepath")
    check(name, _same(got, img), f"INI after exit [QDISK] mz1f11_std_filepath = {got!r}")

    # 5. bytes_b64 s Unicardem a neexistující cestou MZ-1F11 v INI (S37 J5)
    name = "5-b64-missing-cfg-image"
    cfg = tmp / name
    cfg.mkdir()
    missing = cfg / "missing.mzq"
    ini = cfg / "emu.ini"
    ini.write_text(_INI_HEAD + f"[QDISK]\nmz1f11_std_filepath = {missing}\n", encoding="utf-8")
    payload = base64.b64encode(bytes(QD_IMAGE_SIZE)).decode("ascii")
    emu = PipeEmu(exe, cfg, ini, save_ini=True)
    try:
        emu.call("pause")
        got = _cfg_path(emu)
        print(f"  {name}: after start settings_get mz1f11_std_filepath = {got!r}")
        r = emu.call("media_insert", {"slot": "qd", "bytes_b64": payload})
        ins, path = _qd(emu)
        print(f"  {name}: media_insert bytes_b64 -> {r}")
        check(name, ins and "mcp-media-" in path,
              f"after media_insert bytes_b64 media_state qd inserted {ins}, path {path!r}")
        got = _cfg_path(emu)
        check(name, _same(got, missing), f"after media_insert bytes_b64 settings_get mz1f11_std_filepath = {got!r}")
    finally:
        emu.close()
    got = _ini_value(ini, "QDISK", "mz1f11_std_filepath")
    check(name, _same(got, missing), f"INI after exit [QDISK] mz1f11_std_filepath = {got!r}")
    check(name, not missing.exists(), "the missing image file was not created")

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
    tmp = Path(tempfile.mkdtemp(prefix="mz_qd_unicard_switch_"))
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
