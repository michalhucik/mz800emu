#!/usr/bin/env python3
"""Test zámku poměru stran hlavního okna (skutečné okno X11, MCP TCP).

Poměr stran při tahu za hranu okna drží správce oken podle WM_NORMAL_HINTS; emulátor velikost sám
neopravuje (dřív se s ním v Linuxu během tahu přetahoval a okno skákalo). Test ověří:

  1. po startu se zapnutým zámkem má okno startovní velikost 1392 x 864 (Normal) a hint poměru
     stran, který se od 928 : 576 liší nejvýš o 0,1 % i po vydělení a zaokrouhlení měřítkem 2, 3 a 4
     (tak ho v GNOME přepočítá Mutter);
  2. ``settings_set DISPLAY/locked_window_aspect_ratio`` false hint zruší, true ho vrátí;
  3. zapnutí zámku srovná okno, které mělo jiný poměr stran (potřebuje xdotool, jinak se krok vynechá).

Okno se zkouší s celým obrazem (``partial_border_rows = 1``, 928 x 576); pro okno bez neúplných řádků
(928 x 572) zlomek odolný proti dělení měřítkem není a krok 1 by neprošel.

Samotný tah myší test nedělá. Jen Linux a BSD s X11 nebo XWaylandem (xwininfo, xprop); jinde SKIP.

Protože otevírá okno, běží jen na vyžádání: proměnná ``MZ_GUI_TESTS=1``, jinak skončí kódem 77
(ctest SKIP). Port ``MZ_GUI_TEST_PORT`` (bez ní volný port), binárka ``MZ_EMU`` (výchozí mz800emu
v kořeni repozitáře). Výstup anglicky. Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP.
"""

import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid procesů, volné TCP porty
from test_gui_cg_window import _find_exe  # noqa: E402
from test_gui_pcg_window import _INI_TEXT, TcpGuiEmu, TestFailure, check  # noqa: E402

_KEY = "DISPLAY/locked_window_aspect_ratio"
_RATIO = 928 / 576
_WAIT_S = 10.0


def _x(*args):
    """Výstup nástroje X11 (prázdný text při chybě)."""
    return subprocess.run(args, capture_output=True, text=True, timeout=10).stdout


def _main_window(pid):
    """Id hlavního okna procesu (největší okno s _NET_WM_PID), nebo None."""
    best = None
    for line in _x("xwininfo", "-root", "-tree").splitlines():
        m = re.match(r"\s+(0x[0-9a-f]+) .*?(\d+)x(\d+)\+", line)
        if not m or int(m.group(2)) < 100:
            continue
        if not re.search(rf"= {pid}$", _x("xprop", "-id", m.group(1), "_NET_WM_PID").strip()):
            continue
        area = int(m.group(2)) * int(m.group(3))
        if best is None or area > best[0]:
            best = (area, m.group(1))
    return best[1] if best else None


def _size(wid):
    """Velikost okna (šířka, výška)."""
    s = _x("xwininfo", "-id", wid)
    w, h = re.search(r"Width: (\d+)", s), re.search(r"Height: (\d+)", s)
    return (int(w.group(1)), int(h.group(1))) if w and h else (0, 0)


def _hint(wid):
    """Hint poměru stran ((n, d) minima, (n, d) maxima), nebo None."""
    m = re.findall(r"(?:minimum|maximum) aspect ratio: (\d+)/(\d+)", _x("xprop", "-id", wid, "WM_NORMAL_HINTS"))
    return tuple((int(n), int(d)) for n, d in m) if len(m) == 2 else None


def _wait(fn):
    """Čeká, až fn() vrátí pravdivou hodnotu; vrátí poslední hodnotu."""
    end = time.monotonic() + _WAIT_S
    while True:
        v = fn()
        if v or time.monotonic() > end:
            return v
        time.sleep(0.1)


def run(emu):
    """Kroky 1 až 3."""
    wid = _wait(lambda: _main_window(emu.proc.pid))
    check(wid is not None, "the main window is an X11 window")

    # 1 startovní velikost a hint
    check(_wait(lambda: _size(wid) == (1392, 864)), f"1 the startup size is kept with the lock on ({_size(wid)})")
    hint = _wait(lambda: _hint(wid))
    check(hint is not None and hint[0] == hint[1], f"1 the window manager gets a fixed aspect ratio ({hint})")
    n, d = hint[0]
    worst = max(abs(round(n / s) / round(d / s) / _RATIO - 1) for s in (1, 2, 3, 4))
    check(worst < 0.001, f"1 the ratio {n}/{d} survives scaling by 2, 3 and 4 (worst error {worst * 100:.3f} %)")

    # 2 přepnutí přes MCP
    emu.call("settings_set", {"key": _KEY, "value": "false"})
    check(_wait(lambda: _hint(wid) is None), "2 settings_set false removes the aspect ratio")
    resized = False
    if shutil.which("xdotool"):
        _x("xdotool", "windowsize", wid, "1500", "700")
        resized = _wait(lambda: _size(wid) == (1500, 700))
    emu.call("settings_set", {"key": _KEY, "value": "true"})
    check(_wait(lambda: _hint(wid) == hint), "2 settings_set true sets the aspect ratio again")

    # 3 srovnání okna s jiným poměrem stran
    if not resized:
        print("  SKIP: 3 needs xdotool and a window manager that allows the resize")
        return
    check(_wait(lambda: abs(_size(wid)[0] / max(_size(wid)[1], 1) / _RATIO - 1) < 0.01),
          f"3 locking corrects a window with a different ratio (1500x700 -> {_size(wid)})")


def main():
    # úklid spuštěných procesů i při selhání nebo zabití ctestem; limit kratší než TIMEOUT testu
    emu_test_proc.install(deadline_s=100)
    if os.environ.get("MZ_GUI_TESTS") != "1":
        print("SKIP: GUI test (opens a window); set MZ_GUI_TESTS=1 to run")
        return 77
    if os.name == "nt" or sys.platform == "darwin" or not os.environ.get("DISPLAY"):
        print("SKIP: needs X11 or XWayland")
        return 77
    if not (shutil.which("xwininfo") and shutil.which("xprop")):
        print("SKIP: needs xwininfo and xprop")
        return 77
    exe = _find_exe()
    if exe is None:
        print("SKIP: no mz800emu binary found")
        return 77
    port = emu_test_proc.mcp_test_port("MZ_GUI_TEST_PORT")
    tmp = Path(tempfile.mkdtemp(prefix="mz_gui_window_aspect_"))
    ini = tmp / "mz800emu.ini"
    ini.write_text(_INI_TEXT + "[DISPLAY]\nlocked_window_aspect_ratio = 1\nstartup_size = NORMAL\npartial_border_rows = 1\n", encoding="utf-8")
    log_path = tmp / "emu.log"
    print(f"Main window aspect ratio lock ({exe}, port {port or 'auto'})")
    emu = None
    rc = 0
    try:
        emu = TcpGuiEmu(exe, tmp, ini, port, log_path)
        run(emu)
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
