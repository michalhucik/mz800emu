#!/usr/bin/env python3
"""E2E test: ``cdl_export`` řekne důvod chyby, ``history_get`` řekne, že se nenahrává.

``cdl_export``: dřív každá chyba zápisu skončila jen textem ``cdl_export
failed`` (důvod šel na stderr emulátoru). Chyba teď jmenuje soubor nebo
složku, kde export selhal. Případy: nadřazená složka je ve skutečnosti
soubor, místo meta JSON stojí složka, místo souboru regionu stojí složka;
nakonec export, který projde.

``history_get``: dřív bez nahrávání vrátil 32 řádků ze samých nul bez
upozornění (vypadaly jako program na adrese 0). Odpověď teď nese
``recording`` a každý řádek ``valid``. Případy: po startu bez debuggeru
a breakpointu nic nenahráno; se zapnutým breakpointem se nahrává a řádky
platí; po odebrání breakpointu se nenahrává, ale řádky zůstanou.

Zabíjí se jen vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (binárka nenalezena).
"""

import sys
import tempfile
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402,F401 - úklid spuštěných procesů
from test_cli_cmt import PipeEmu  # noqa: E402
from test_media_insert_ini import _find_exe  # noqa: E402
from test_run_mzf_state import TestFailure  # noqa: E402

_failures = []


def check(cond, what):
    """Vypíše výsledek kontroly a selhání si zapamatuje."""
    print(("  ok:   " if cond else "  FAIL: ") + what)
    if not cond:
        _failures.append(what)


def _cdl(emu, tmp):
    """Chyby exportu CDL jmenují místo, kde selhal; dobrý export projde."""
    blocker = tmp / "file.txt"
    blocker.write_text("x")
    (tmp / "meta.json").mkdir()
    (tmp / "snap_ram.cdl").mkdir()
    cases = (
        ("parent is a file", blocker / "sub" / "a.json", "cannot create directory", "file.txt"),
        ("meta JSON is a directory", tmp / "meta.json", "cannot open", "meta.json"),
        ("region file is a directory", tmp / "snap.json", "cannot open", "snap_ram.cdl"),
    )
    for what, path, reason, name in cases:
        try:
            emu.call("cdl_export", {"path": str(path)})
            err = "no error"
        except TestFailure as e:
            err = str(e)
        check("cdl_export failed: " + reason in err and name in err, f"cdl_export, {what}: {err!r}")
    good = tmp / "good.json"
    emu.call("cdl_export", {"path": str(good)})
    check(good.is_file() and (tmp / "good_ram.cdl").is_file(),
          "cdl_export to a writable folder")


def _history(emu):
    """Stav nahrávání a platnost řádků historie instrukcí."""
    hist = emu.call("history_get")
    check(hist.get("recording") is False, f"no debugger: recording = {hist.get('recording')}")
    check([e.get("valid") for e in hist["entries"]] == [False] * 32, "no debugger: no valid entry")

    bp_id = emu.call("bp_add", {"type": "exec", "addr": 0xFFFF})["id"]
    emu.call("run", {"frames": 3})
    hist = emu.call("history_get")
    check(hist.get("recording") is True, f"with a breakpoint: recording = {hist.get('recording')}")
    check([e.get("valid") for e in hist["entries"]] == [True] * 32, "with a breakpoint: all entries valid")

    emu.call("bp_remove", {"id": bp_id})
    kept = emu.call("history_get")
    check(kept.get("recording") is False, f"breakpoint removed: recording = {kept.get('recording')}")
    check(kept["entries"] == hist["entries"], "breakpoint removed: old entries stay and are valid")


def main():
    """Spustí emulátor v režimu MCP pipe a provede oba oddíly."""
    exe = _find_exe("mz800emu")
    if not exe:
        print("SKIP: emulator binary not found")
        return 77
    print(f"Using binary: {exe}")
    with tempfile.TemporaryDirectory(prefix="mz_cdl_history_") as d:
        tmp = Path(d)
        cfg = tmp / "cfg"
        cfg.mkdir()
        emu = PipeEmu(exe, cfg, cfg / "t.ini")
        try:
            emu.call("pause")
            _history(emu)
            _cdl(emu, tmp)
        finally:
            emu.close()
    print("FAIL" if _failures else "PASS")
    return 1 if _failures else 0


if __name__ == "__main__":
    sys.exit(main())
