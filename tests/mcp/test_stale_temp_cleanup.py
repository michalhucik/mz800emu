#!/usr/bin/env python3
"""E2E test: start emulátoru uklidí staré dočasné soubory po pádu, a nic jiného.

Emulátor po sobě při pádu nebo násilném ukončení nechává dva druhy
dočasných souborů:

  - ``mcp-media-XXXXXX`` v dočasném adresáři systému (obraz z MCP
    ``media_insert`` s ``bytes_b64``; běžně ho smaže dispatch nebo IDE8);
  - ``<INI>.tmp-XXXXXX`` vedle souboru nastavení (rozepsané uložení INI).

Při startu je maže, jen když jméno přesně odpovídá vzoru (předpona a právě
šest znaků A-Z, a-z, 0-9), jde o běžný soubor a je starší než 1 den
(``MCP_DISPATCH_STALE_TEMP_AGE_S``, ``CFGROOT_STALE_TEMP_AGE_S``): mladší
soubor může patřit jiné běžící instanci.

Test nic nevytváří mimo vlastní dočasný adresář: dočasný adresář systému
emulátoru podstrčí proměnnými ``TMP`` / ``TEMP`` / ``TMPDIR``.

  1. MCP pipe (``pause``, ``shutdown``): ze souborů ``mcp-media-*``
     i ``<INI>.tmp-*`` zmizí jen starý soubor přesného jména; čerstvý,
     12 hodin starý, soubory podobných jmen a adresář zůstanou;
  2. ``--headless --exit-after-frames 1``: ze souborů ``<INI>.tmp-*``
     zmizí jen starý soubor přesného jména;
  3. totéž s ``--no-save-ini``: vedle INI se nemaže nic (běh, který do
     adresáře nastavení nemá zapisovat).

Zabíjí se jen vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (binárka nenalezena).
"""

import os
import subprocess
import sys
import tempfile
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_cli_cmt import PipeEmu, _REPO_ROOT  # noqa: E402
from test_media_insert_ini import _find_exe, _INI_HEAD  # noqa: E402
from test_run_mzf_state import TestFailure  # noqa: E402

#: Stáří "starého" souboru (3 dny) a souboru pod mezí (12 hodin), v sekundách.
OLD_S = 3 * 24 * 3600
HALF_DAY_S = 12 * 3600
#: Proměnné prostředí, ze kterých GLib bere dočasný adresář (Windows TMP a TEMP, jinde TMPDIR).
TMP_VARS = ("TMP", "TEMP", "TMPDIR")


def _make(path, age_s, is_dir=False):
    """Založí soubor (nebo adresář) a nastaví mu čas změny o age_s sekund zpět."""
    if is_dir:
        path.mkdir()
    else:
        path.write_bytes(b"stale temporary file of the test\n")
    t = time.time() - age_s
    os.utime(path, (t, t))


def _populate(directory, prefix):
    """Založí zkušební soubory s předponou; vrátí (jméno, které má zmizet; jména, která mají zůstat)."""
    gone = prefix + "OLD001"
    keep = [
        prefix + "NEW001",        # čerstvý
        prefix + "HALF01",        # 12 hodin, pod mezí
        prefix + "OLD01",         # jen 5 znaků
        prefix + "OLD0001",       # 7 znaků
        prefix + "OLD001.img",    # přípona navíc
        "x" + prefix + "OLD001",  # jiná předpona
        prefix + "OL-001",        # znak mimo vzor
        prefix + "DIR001",        # adresář
        "other-file.bin",
    ]
    _make(directory / gone, OLD_S)
    _make(directory / keep[0], 0)
    _make(directory / keep[1], HALF_DAY_S)
    for name in keep[2:7]:
        _make(directory / name, OLD_S)
    _make(directory / keep[7], OLD_S, is_dir=True)
    _make(directory / keep[8], OLD_S)
    return gone, keep


def _check(name, directory, gone, keep, expect_gone, failed):
    """Ověří, že starý soubor zmizel (nebo zůstal) a ostatní zůstaly."""
    bad = []
    if (directory / gone).exists() == expect_gone:
        bad.append(f"{gone} {'was not removed' if expect_gone else 'was removed'}")
    for k in keep:
        if not (directory / k).exists():
            bad.append(f"{k} was removed")
    what = "removed" if expect_gone else "kept"
    print(f"  {name}: old file {what}, {len(keep)} other entries kept: {'ok' if not bad else 'FAIL'}")
    for b in bad:
        print(f"    {b}")
    if bad:
        failed.append(f"{name}: {'; '.join(bad)}")


def _run_headless(exe, cfg, ini, extra):
    """Spustí emulátor na jeden snímek bez okna; vrátí návratový kód (nebo 'killed')."""
    p = subprocess.Popen([str(exe), "--headless", "--no-version-check", "--exit-after-frames", "1",
                          f"--cfg-dir={cfg}", f"--work-dir={cfg}", f"--config={ini}", *extra],
                         stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                         stderr=subprocess.DEVNULL, cwd=str(_REPO_ROOT))
    try:
        return p.wait(timeout=30)
    except subprocess.TimeoutExpired:
        p.kill()  # vlastní PID
        p.wait()
        return "killed"


def run(exe, tmp):
    """Provede tři běhy; vrátí seznam selhání (prázdný = PASS)."""
    failed = []
    saved = {v: os.environ.get(v) for v in TMP_VARS}
    try:
        # 1. MCP pipe: mcp-media-* v dočasném adresáři
        cfg = Path(tmp) / "pipe"
        cfg.mkdir()
        systmp = cfg / "systmp"
        systmp.mkdir()
        ini = cfg / "mz800emu.ini"
        ini.write_text(_INI_HEAD, encoding="utf-8")
        gone, keep = _populate(systmp, "mcp-media-")
        ini_gone, ini_keep = _populate(cfg, "mz800emu.ini.tmp-")
        for v in TMP_VARS:
            os.environ[v] = str(systmp)
        emu = PipeEmu(exe, cfg, ini, save_ini=True)
        try:
            emu.call("pause")
        except TestFailure as e:
            failed.append(f"pipe: {e}")
        finally:
            emu.close()
        if emu.proc.returncode != 0:
            failed.append(f"pipe: exit code {emu.proc.returncode}")
        _check("pipe, mcp-media-*", systmp, gone, keep, True, failed)
        _check("pipe, <INI>.tmp-*", cfg, ini_gone, ini_keep, True, failed)

        # 2. headless: <INI>.tmp-* vedle INI
        cfg = Path(tmp) / "headless"
        cfg.mkdir()
        systmp = cfg / "systmp"
        systmp.mkdir()
        ini = cfg / "mz800emu.ini"
        ini.write_text(_INI_HEAD, encoding="utf-8")
        gone, keep = _populate(cfg, "mz800emu.ini.tmp-")
        _make(cfg / "other.ini.tmp-OLD001", OLD_S)
        keep.append("other.ini.tmp-OLD001")
        for v in TMP_VARS:
            os.environ[v] = str(systmp)
        rc = _run_headless(exe, cfg, ini, [])
        if rc != 0:
            failed.append(f"headless: exit code {rc}")
        _check("headless, <INI>.tmp-*", cfg, gone, keep, True, failed)
        if not ini.is_file() or ini.stat().st_size < 1000:
            failed.append("headless: the settings file was not saved")

        # 3. headless --no-save-ini: vedle INI se nemaže
        cfg = Path(tmp) / "no-save"
        cfg.mkdir()
        systmp = cfg / "systmp"
        systmp.mkdir()
        ini = cfg / "mz800emu.ini"
        ini.write_text(_INI_HEAD, encoding="utf-8")
        gone, keep = _populate(cfg, "mz800emu.ini.tmp-")
        for v in TMP_VARS:
            os.environ[v] = str(systmp)
        rc = _run_headless(exe, cfg, ini, ["--no-save-ini"])
        if rc != 0:
            failed.append(f"headless --no-save-ini: exit code {rc}")
        _check("headless --no-save-ini, <INI>.tmp-*", cfg, gone, keep, False, failed)
    finally:
        for v, val in saved.items():
            if val is None:
                os.environ.pop(v, None)
            else:
                os.environ[v] = val
    return failed


def main():
    emu_test_proc.install(deadline_s=100)
    exe = _find_exe("mz800emu")
    if exe is None:
        print("SKIP: mz800emu binary not found")
        return 77
    with tempfile.TemporaryDirectory(prefix="mz_stale_temp_cleanup_") as tmp:
        failed = run(exe, tmp)
    if failed:
        print(f"FAIL: {len(failed)} check(s) failed: {'; '.join(failed)}")
        return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
