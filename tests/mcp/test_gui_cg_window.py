#!/usr/bin/env python3
"""Test ovládání okna Character Generator přes MCP v emulátoru s oknem (MCP TCP, viditelné okno).

Spustí mz800emu(.exe) s oknem (otevře okno!) a MCP TCP serverem v izolovaném prostředí
(vlastní dočasný ``--cfg-dir``, INI, ``--no-save-ini``) a ověří, že příkazy cg_window_*
ovládají skutečné okno Character Generator:

  1. ``cg_window_get`` projde (okno emulátoru je) a okno Character Generator je zavřené;
  2. ``cg_window_set {open: true, view: "screen"}``, deset snímků, ``cg_window_get`` ukáže
     otevřené okno s pohledem Screen;
  3. ``cg_window_set {view: "canvas", select_set: 1, select_code: 2}`` vybere znak na plátně;
  4. ``flip_h`` změní znak ve stroji (``cg_chars_read``), ``undo`` ho vrátí;
  5. ``export`` archu do PNG v dočasném adresáři zapíše soubor o hlášené velikosti;
  6. ``cg_window_set {open: false}``, pět snímků, ``cg_window_get`` ukáže zavřené okno;
  7. zavření hlavního okna zprávou WM_CLOSE (jen Windows): proces skončí do 15 s kódem 0
     a INI zůstane beze změny (``--no-save-ini``).

Snímek celého okna s UI test nedělá: MCP umí jen snímek obrazu emulovaného stroje, ne oken UI.

Protože otevírá okno, běží jen na vyžádání: proměnná ``MZ_GUI_TESTS=1``, jinak skončí kódem
77 (ctest SKIP). Spouštění: ``MZ_GUI_TESTS=1 ctest --test-dir build -R "^mcp_gui_cg_window$"``
nebo ručně ``MZ_GUI_TESTS=1 python tests/mcp/test_gui_cg_window.py``. Port ``MZ_GUI_TEST_PORT``
(bez ní volný port od systému, nikdy 23800), binárka ``MZ_EMU`` (výchozí mz800emu.exe
v kořeni repozitáře). Procesy se ukončují jen podle vlastního PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP.
"""

import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid procesů, volné TCP porty
from test_gui_pcg_window import _INI_TEXT, TcpGuiEmu, TestFailure, _close_main_window, check  # noqa: E402

_REPO_ROOT = Path(__file__).resolve().parent.parent.parent
_EXE_CANDIDATES = [_REPO_ROOT / "mz800emu.exe", _REPO_ROOT / "mz800emu"]
#: Kód znaku sady 1 pro úpravu (zrcadlení ho změní).
_CODE = 0x02


def _find_exe():
    """Najde binárku mz800emu (přednost má proměnná MZ_EMU); None = není."""
    env = os.environ.get("MZ_EMU")
    if env and Path(env).is_file():
        return Path(env).resolve()
    for c in _EXE_CANDIDATES:
        if c.is_file():
            return c
    return None


def _char(emu):
    """Bajty znaku _CODE sady 1 ve zdroji, ze kterého stroj kreslí text."""
    return emu.call("cg_chars_read", {"codes": [_CODE], "want_cells": False, "want_dots": False})["chars"][0]["bytes"]


def run(emu, ini, tmp):
    """Kroky 1 až 7."""
    # 1 okno emulátoru je, Character Generator zavřený
    st = emu.call("cg_window_get")
    check(st["open"] is False and st["dialog"] == "",
          f"1 get works with the emulator window, Character Generator closed ({st['open']})")

    # 2 otevření s pohledem Screen
    emu.call("run", {"frames": 50})
    emu.call("pause")
    st = emu.call("cg_window_set", {"open": True, "view": "screen"})
    check(st["open"] is True and st["view"] == "screen", "2 set opens the window with the Screen view")
    emu.call("run", {"frames": 10})
    emu.call("pause")
    st = emu.call("cg_window_get")
    check(st["open"] is True and st["view"] == "screen" and st["dialog"] == "",
          f"2 after 10 frames the window is open with Screen ({st['open']}, {st['view']})")

    # 3 výběr znaku na plátně
    st = emu.call("cg_window_set", {"view": "canvas", "select_set": 1, "select_code": _CODE})
    first = st["selection"]["first"] or {}
    check(st["view"] == "canvas" and first.get("set") == 1 and first.get("code") == _CODE,
          f"3 the canvas shows the selected character ({st['view']}, {first})")
    emu.call("run", {"frames": 5})
    emu.call("pause")

    # 4 flip_h a undo
    before = _char(emu)
    d = emu.call("cg_window_action", {"action": "flip_h"})
    after = _char(emu)
    check(d["changed"] == 1 and after != before, f"4 flip_h changes the character ({before} -> {after})")
    emu.call("run", {"frames": 5})
    emu.call("pause")
    d = emu.call("cg_window_action", {"action": "undo"})
    check(d["changed"] == 1 and _char(emu) == before, "4 undo restores the character")

    # 5 export archu
    png = tmp / "sheet.png"
    d = emu.call("cg_window_action", {"action": "export", "path": str(png), "scale": 1})
    check(png.is_file() and png.stat().st_size == d["bytes"], f"5 export writes the PNG ({d['bytes']} B)")

    # 6 zavření
    st = emu.call("cg_window_set", {"open": False})
    check(st["open"] is False, "6 set closes the window")
    emu.call("run", {"frames": 5})
    emu.call("pause")
    check(emu.call("cg_window_get")["open"] is False, "6 after 5 frames the window stays closed")

    # 7 zavření hlavního okna: kód 0, INI beze změny
    emu.disconnect()
    posted = _close_main_window(emu.proc.pid)
    if posted is None:
        print("  SKIP: 7 closing the main window needs Windows (WM_CLOSE)")
        return
    check(posted, "7 WM_CLOSE posted to the main window")
    try:
        rc = emu.proc.wait(timeout=15.0)
    except subprocess.TimeoutExpired:
        rc = None
    check(rc == 0, f"7 the emulator exits with code 0 ({rc})")
    check(ini.read_text(encoding="utf-8") == _INI_TEXT, "7 the INI was not written (--no-save-ini)")


def main():
    # úklid spuštěných procesů i při selhání nebo zabití ctestem; limit kratší než TIMEOUT testu
    emu_test_proc.install(deadline_s=165)
    if os.environ.get("MZ_GUI_TESTS") != "1":
        print("SKIP: GUI test (opens a window); set MZ_GUI_TESTS=1 to run")
        return 77
    exe = _find_exe()
    if exe is None:
        print("SKIP: no mz800emu binary found")
        return 77
    port = emu_test_proc.mcp_test_port("MZ_GUI_TEST_PORT")
    tmp = Path(tempfile.mkdtemp(prefix="mz_gui_cg_window_"))
    ini = tmp / "mz800emu.ini"
    ini.write_text(_INI_TEXT, encoding="utf-8")
    log_path = tmp / "emu.log"
    print(f"Character Generator window over MCP with the emulator window ({exe}, port {port or 'auto'})")
    emu = None
    rc = 0
    try:
        emu = TcpGuiEmu(exe, tmp, ini, port, log_path)
        run(emu, ini, tmp)
        print("RESULT: PASS")
    except TestFailure as e:
        print(f"RESULT: FAIL - {e}")
        rc = 1
    finally:
        if emu is not None:
            emu.kill()
        if rc != 0 and log_path.is_file():
            print("--- emulator log (tail) ---")
            print("\n".join(log_path.read_text(encoding="utf-8", errors="replace").splitlines()[-30:]))
        shutil.rmtree(tmp, ignore_errors=True)
    return rc


if __name__ == "__main__":
    sys.exit(main())
