#!/usr/bin/env python3
"""E2E test: volby oken Disassembly se ukládají do INI a čtou z něj.

Klíče hlavního okna Disassembly (``disasm_main_follow_pc``,
``disasm_main_show_tstates``, ``disasm_main_history_rows``) a oken
Disassembly #2 až #5 (``disasm_extra<N>_focus``, ``_follow_pc``,
``_show_tstates``) registruje ``ui_debugger_cfg_init()`` do sekce
``[DEBUGGER]`` jako prvky vlastníka UI. Dřív se neregistrovaly vůbec
(registrace byla jen v nepřekládaném kódu), INI je neobsahovalo a hodnoty
zapsané do INI se při uložení ztratily.

Test spouští emulátor ``--headless --exit-after-frames 1`` s vlastním
``--cfg-dir`` a ukládáním INI:

  1. INI bez těchto klíčů (starý INI): po běhu je INI obsahuje s výchozími
     hodnotami (hlavní okno Follow PC 1, T-states 0, 3 řádky historie;
     okna #N adresa 0, Follow PC 0, T-states 0);
  2. INI s nevýchozími hodnotami všech klíčů: po běhu jsou v INI stejné
     hodnoty (načtení do stavu oken a uložení zpět) a klíče jádra sekce
     ``[DEBUGGER]`` zůstaly;
  3. kontrolní záznam ``MZ800EMU_CFG_THREAD_AUDIT`` nese pro každý klíč
     háček ``prop`` i ``save`` vlastníka ``ui`` na hlavním vlákně a žádný
     na jiném vlákně.

Okno se nekreslí (běh bez okna); změnu hodnoty v okně a její návrat po
uložení a načtení hlídá test ``ui-d12d-disasm``.

Zabíjí se jen vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (binárka nenalezena).
"""

import os
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_cli_cmt import _REPO_ROOT  # noqa: E402
from test_media_insert_ini import _find_exe, _ini_value, _INI_HEAD  # noqa: E402

#: Proměnná prostředí kontrolního záznamu (CFGMAIN_THREAD_AUDIT_ENV).
AUDIT_ENV = "MZ800EMU_CFG_THREAD_AUDIT"

#: Klíč -> (výchozí hodnota, nevýchozí hodnota pro bod 2).
KEYS = {
    "disasm_main_follow_pc": (1, 0),
    "disasm_main_show_tstates": (0, 1),
    "disasm_main_history_rows": (3, 7),
}
for _n in range(2, 6):
    KEYS[f"disasm_extra{_n}_focus"] = (0, 0x1200 + _n)
    KEYS[f"disasm_extra{_n}_follow_pc"] = (0, 1)
    KEYS[f"disasm_extra{_n}_show_tstates"] = (0, 1)


def _run_emu(exe, cfg, ini, audit):
    """Spustí emulátor na jeden snímek bez okna; vrátí návratový kód (nebo 'killed')."""
    env = dict(os.environ)
    env[AUDIT_ENV] = str(audit)
    p = subprocess.Popen([str(exe), "--headless", "--no-version-check", "--exit-after-frames", "1",
                          f"--cfg-dir={cfg}", f"--work-dir={cfg}", f"--config={ini}"],
                         stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                         stderr=subprocess.DEVNULL, cwd=str(_REPO_ROOT), env=env)
    try:
        return p.wait(timeout=30)
    except subprocess.TimeoutExpired:
        p.kill()  # vlastní PID
        p.wait()
        return "killed"


def _ini_int(ini, key):
    """Číselná hodnota klíče v [DEBUGGER] uloženého INI, nebo None (klíč chybí nebo není číslo)."""
    v = _ini_value(ini, "DEBUGGER", key)
    if v is None:
        return None
    try:
        return int(v, 0)
    except ValueError:
        return None


def _check_values(name, ini, column, failed):
    """Porovná hodnoty všech klíčů v INI se sloupcem tabulky KEYS (0 = výchozí, 1 = nevýchozí)."""
    bad = []
    for key, vals in KEYS.items():
        got = _ini_int(ini, key)
        if got != vals[column]:
            bad.append(f"{key} = {got} (expected {vals[column]})")
    print(f"  {name}: {len(KEYS) - len(bad)} of {len(KEYS)} keys in the saved INI as expected: "
          f"{'ok' if not bad else 'FAIL'}")
    for b in bad:
        print(f"    {b}")
    if bad:
        failed.append(f"{name}: {len(bad)} key(s) wrong or missing in the saved INI")


def _check_audit(name, audit, failed):
    """Každý klíč má háček prop i save vlastníka ui na hlavním vlákně, žádný jinde."""
    rows = set()
    if audit.is_file():
        for line in audit.read_text(encoding="utf-8", errors="replace").splitlines():
            parts = line.split()
            if len(parts) == 4:
                rows.add(tuple(parts))
    bad = []
    for key in KEYS:
        target = f"DEBUGGER/{key}"
        for kind in ("prop", "save"):
            if ("main", kind, "ui", target) not in rows:
                bad.append(f"no 'main {kind} ui {target}'")
        for r in rows:
            if r[3] == target and (r[0] != "main" or r[2] != "ui"):
                bad.append("unexpected '" + " ".join(r) + "'")
    print(f"  {name}: audit of {len(KEYS)} keys (prop and save, owner ui, main thread): "
          f"{'ok' if not bad else 'FAIL'}")
    for b in bad[:12]:
        print(f"    {b}")
    if len(bad) > 12:
        print(f"    ... and {len(bad) - 12} more")
    if bad:
        failed.append(f"{name}: {len(bad)} audit check(s) failed")


def run(exe, tmp):
    """Provede oba běhy; vrátí seznam selhání (prázdný = PASS)."""
    failed = []

    # 1. starý INI bez klíčů oken Disassembly
    cfg = Path(tmp) / "old-ini"
    cfg.mkdir()
    ini = cfg / "mz800emu.ini"
    ini.write_text(_INI_HEAD, encoding="utf-8")
    audit = cfg / "audit.log"
    rc = _run_emu(exe, cfg, ini, audit)
    if rc != 0:
        failed.append(f"old INI: exit code {rc}")
    _check_values("old INI (defaults)", ini, 0, failed)
    _check_audit("old INI (defaults)", audit, failed)

    # 2. INI s nevýchozími hodnotami
    cfg = Path(tmp) / "changed-ini"
    cfg.mkdir()
    ini = cfg / "mz800emu.ini"
    lines = ["[DEBUGGER]", "screen_refresh_on_edit = 1"]
    for key, vals in KEYS.items():
        lines.append(f"{key} = {vals[1]:#x}" if key.endswith(("_focus", "_rows")) else f"{key} = {vals[1]}")
    ini.write_text(_INI_HEAD + "\n" + "\n".join(lines) + "\n", encoding="utf-8")
    audit = cfg / "audit.log"
    rc = _run_emu(exe, cfg, ini, audit)
    if rc != 0:
        failed.append(f"changed INI: exit code {rc}")
    _check_values("changed INI (values kept)", ini, 1, failed)
    _check_audit("changed INI (values kept)", audit, failed)
    core = _ini_int(ini, "screen_refresh_on_edit")
    print(f"  changed INI: core key screen_refresh_on_edit = {core} (expected 1): {'ok' if core == 1 else 'FAIL'}")
    if core != 1:
        failed.append("changed INI: the core key of [DEBUGGER] was not kept")
    return failed


def main():
    emu_test_proc.install(deadline_s=100)
    exe = _find_exe("mz800emu")
    if exe is None:
        print("SKIP: mz800emu binary not found")
        return 77
    with tempfile.TemporaryDirectory(prefix="mz_disasm_cfg_persist_") as tmp:
        failed = run(exe, tmp)
    if failed:
        print(f"FAIL: {len(failed)} check(s) failed: {'; '.join(failed)}")
        return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
