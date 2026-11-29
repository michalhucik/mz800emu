#!/usr/bin/env python3
"""E2E test: plotter MZ-1P16 v režimu --headless zůstane připojený bez okna (MCP pipe, S12 Z2).

V GUI je okno plotteru jeho připojením (otevření připojí, zavření odpojí,
start se zapnutým plotterem okno otevře). V režimu --headless se okno
nekreslí, a tak o připojení nesmí rozhodovat: platí start (volba --mz1p16
nebo INI ``[MZ1P16] active``).

  1  start s INI ``[MZ1P16] active = 1``: po řadě snímků emulace a ukončení
     s ukládáním INI zůstane ``active = 1`` (hodnotu při ukládání píše jádro
     ze skutečného stavu plotteru, mz1p16_cfg_save_active()); kdyby zavřené
     okno plotter odpojilo, uložila by se 0,
  2  start s ``active = 0`` uloží 0 (kontrola, že krok 1 neměří jen opsanou
     hodnotu).

Klíč ``MZ1P16/active`` je pro MCP jen startovní (settings_set ho za běhu
odmítne, stejně jako před S12); připojení za běhu MCP nenabízí.

Proces běží izolovaně (dočasný ``--cfg-dir`` a ``--config``); zabíjí se
jen vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL.
"""

import configparser
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_cmt_snapshot import PipeEmu, TestFailure, _find_exe, check  # noqa: E402

#: Klíč nastavení připojení plotteru (sekce a prvek INI).
KEY = "MZ1P16/active"


def run_once(exe, tmp, name, active):
    """Spustí emulátor s [MZ1P16] active = @p active, nechá běžet 50 snímků a vrátí hodnotu z uloženého INI."""
    ini = tmp / f"{name}.ini"
    ini.write_text(f"[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n\n[MZ1P16]\nactive = {active}\n", encoding="utf-8")
    cfg = tmp / f"cfg-{name}"
    cfg.mkdir()
    emu = PipeEmu(exe, cfg, ini, save_ini=True)
    try:
        got = emu.call("settings_get", {"key": KEY})
        check(got.get("type") == "bool", f"{name}: settings_get knows the key ({got})")
        emu.call("run", {"frames": 50})
    finally:
        emu.close()
    cp = configparser.ConfigParser(strict=False, interpolation=None)
    cp.read(ini, encoding="utf-8")
    return (cp.get("MZ1P16", "active", fallback="") or "").strip().lower()


def main():
    emu_test_proc.install(deadline_s=100)
    exe = _find_exe()
    print(f"Using binary: {exe}")
    tmp = Path(tempfile.mkdtemp(prefix="mz_plotter_headless_"))
    ok = False
    try:
        print("Scenario 1: the plotter enabled in the INI file stays connected without a window")
        got = run_once(exe, tmp, "on", 1)
        check(got in ("1", "true"), f"1: [MZ1P16] active after 50 frames and exit ({got!r})")
        print("Scenario 2: a plotter that was not enabled stays disconnected")
        got = run_once(exe, tmp, "off", 0)
        check(got in ("0", "false"), f"2: [MZ1P16] active after 50 frames and exit ({got!r})")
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
