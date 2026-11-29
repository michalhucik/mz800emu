#!/usr/bin/env python3
"""E2E test: INI a soubory v adresáři s diakritikou (krok S30).

Konfigurační adresář ``nastavení-ř`` (``--cfg-dir``, ``--work-dir``,
``--config``) a INI s ``[CMT] dir_order = time``. Emulátor běží s ukládáním
INI (bez ``--no-save-ini``):

  1  ``settings_get CMT/dir_order`` vrátí ``time`` (hodnota z INI se použila);
  2  ``settings_set CMT/dir_order name``, ``shutdown``: INI po ukončení nese
     ``dir_order = name`` (INI se uložilo);
  3  ``cdl_export`` (Memory Heatmap: meta.json a soubory regionů) do
     adresáře ``mapa-č`` v konfiguračním adresáři.

Vše dvakrát: v prostředí bez ``LANG`` / ``LC_*`` (jako z Průzkumníka; CRT
je po ``i18n_init()`` v kódové stránce ANSI, ne v UTF-8 - změřeno v krocích
S31 a S32) a s ``LC_ALL=C`` (CRT také bere úzké cesty v kódové stránce ANSI).
Dřív (2.0.7, změřeno binárkou v kroku S32) se INI v adresáři s diakritikou
nečetlo ani neukládalo: hodnoty voleb ``--cfg-dir`` a ``--config``
přicházely z argv v kódové stránce ANSI (ne v UTF-8;
``sdlapp_options_init()`` je nyní na Windows bere v UTF-8) a zkouška
existence ``access()`` dostávala UTF-8; kořen ``baseui_tools_file_open()``
převáděl cestu do kódové stránky ANSI, což selhává jen s locale CRT
v UTF-8 nebo se znaky mimo kódovou stránku. Soubory regionů Memory Heatmap
otevíralo ``fopen()`` s UTF-8, selhalo bez locale v UTF-8 (v obou
prostředích testu). Znaky mimo kódovou stránku ANSI test nepoužívá:
``--cfg-dir`` / ``--config`` s nimi hlídá ``test_utf8_cli_args.py`` (krok S33).

Proces běží izolovaně (dočasný adresář); zabíjí se jen vlastní PID. Výstup
anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (binárka nenalezena).
"""

import os
import sys
import tempfile
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_cli_cmt import PipeEmu, check  # noqa: E402
from test_run_mzf_state import TestFailure  # noqa: E402

_REPO_ROOT = Path(__file__).resolve().parent.parent.parent

#: Proměnné locale, které se pro běh odstraní nebo nastaví.
_LOCALE_VARS = ("LANG", "LC_ALL", "LC_CTYPE", "LC_MESSAGES", "LANGUAGE")

#: Prostředí běhů: jméno a proměnné navíc.
_ENVS = [("default locale (no LANG, no LC_ALL)", {}), ("LC_ALL=C", {"LC_ALL": "C"})]


def _find_exe(name):
    """Najde binárku v kořeni repa (s příponou .exe i bez), jinak None."""
    for c in (_REPO_ROOT / (name + ".exe"), _REPO_ROOT / name):
        if c.is_file():
            return c
    return None


def _ini_dir_order(ini):
    """Hodnoty [CMT] dir_order v INI (seznam výskytů)."""
    text = ini.read_text(encoding="utf-8", errors="replace")
    section = text.split("[CMT]", 1)[1].split("\n[", 1)[0] if "[CMT]" in text else ""
    return [ln.split("=", 1)[1].strip() for ln in section.splitlines()
            if ln.split("=", 1)[0].strip() == "dir_order"]


def _run_env(exe, tmp, title, extra_env, failed):
    """Jeden běh v daném prostředí; selhání připíše do ``failed``."""
    cfg = tmp / "nastavení-ř"
    cfg.mkdir()
    ini = cfg / "emu.ini"
    ini.write_text("[CMT]\ndir_order = time\n[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n", encoding="utf-8")
    saved = {k: os.environ.get(k) for k in _LOCALE_VARS}
    for k in _LOCALE_VARS:
        os.environ.pop(k, None)
    os.environ.update(extra_env)
    print(title)
    try:
        emu = PipeEmu(exe, cfg, ini, save_ini=True)
    finally:
        for k, v in saved.items():
            if v is None:
                os.environ.pop(k, None)
            else:
                os.environ[k] = v
    try:
        emu.call("pause")
        got = emu.call("settings_get", {"key": "CMT/dir_order"})
        ok = got.get("value") == "time"
        print(f"  1 settings_get CMT/dir_order = {got.get('value')!r}: {'ok' if ok else 'FAIL'}")
        if not ok:
            failed.append(f"{title}: the value from the INI was not used (dir_order {got.get('value')!r})")
        emu.call("settings_set", {"key": "CMT/dir_order", "value": "name"})
        meta = cfg / "mapa-č" / "cdl.json"
        emu.call("cdl_export", {"path": str(meta)})
        regions = sorted(p.name for p in meta.parent.glob("cdl_*.cdl")) if meta.parent.is_dir() else []
        ok = meta.is_file() and len(regions) > 0
        print(f"  3 cdl_export: meta {meta.is_file()}, regions {len(regions)}: {'ok' if ok else 'FAIL'}")
        if not ok:
            failed.append(f"{title}: cdl_export to mapa-č (meta {meta.is_file()}, region files {len(regions)})")
    except TestFailure as e:
        failed.append(f"{title}: {e}")
    finally:
        emu.close()
    order = _ini_dir_order(ini)
    ok = order == ["name"]
    print(f"  2 INI after exit: dir_order {order}: {'ok' if ok else 'FAIL'}")
    if not ok:
        failed.append(f"{title}: the INI was not saved on exit (dir_order {order})")


def run(exe, tmp):
    """Oba běhy; selhání sbírá, aby byl vidět každý."""
    failed = []
    for i, (title, env) in enumerate(_ENVS):
        sub = tmp / f"run{i}"
        sub.mkdir()
        _run_env(exe, sub, title, env, failed)
    check(not failed, f"{len(failed)} check(s) failed: {'; '.join(failed)}")


def main():
    emu_test_proc.install(deadline_s=150)
    exe = _find_exe("mz800emu")
    if exe is None:
        print("SKIP: mz800emu binary not found")
        return 77
    print(f"Using binary: {exe}")
    tmp = Path(tempfile.mkdtemp(prefix="mz_utf8_ini_"))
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
