#!/usr/bin/env python3
"""Test ovládání okna PCG Editor přes MCP v emulátoru s oknem (MCP TCP, viditelné okno).

Spustí mz1500emu(.exe) s oknem (otevře okno!) a MCP TCP serverem v izolovaném prostředí
(vlastní dočasný ``--cfg-dir``, INI, ``--no-save-ini``) a ověří, že příkazy pcg_window_*
ovládají skutečné okno PCG Editor:

  1. ``pcg_window_get`` projde (okno emulátoru je) a okno PCG Editor je zavřené;
  2. ``pcg_window_set {open: true, tab: "screen"}``, deset snímků, ``pcg_window_get`` ukáže
     otevřené okno na záložce Screen;
  3. ``pcg_window_action grab_from_screen`` nad obdélníkem buněk s PCG (obrazovka a znaky
     z testu skládání barvy bodu) vytvoří sprite 2 x 2 a okno přepne na záložku Sprites;
  4. ``pcg_window_set {open: false}``, pět snímků, ``pcg_window_get`` ukáže zavřené okno;
  5. zavření hlavního okna zprávou WM_CLOSE (jen Windows): proces skončí do 15 s kódem 0
     a INI zůstane beze změny (``--no-save-ini``).

Snímek celého okna s UI test nedělá: MCP umí jen snímek obrazu emulovaného stroje
(``screenshot_save_to_file``, ``area`` ``full`` nebo ``canvas``), ne oken UI.

Protože otevírá okno, běží jen na vyžádání: proměnná ``MZ_GUI_TESTS=1``, jinak skončí kódem
77 (ctest SKIP). Spouštění: ``MZ_GUI_TESTS=1 ctest --test-dir build -R "^mcp_gui_pcg_window$"``
nebo ručně ``MZ_GUI_TESTS=1 python tests/mcp/test_gui_pcg_window.py``. Port ``MZ_GUI_TEST_PORT``
(bez ní volný port od systému, nikdy 23800), binárka ``MZ_EMU`` (výchozí mz1500emu.exe
v kořeni repozitáře). Procesy se ukončují jen podle vlastního PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP.
"""

import json
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import time
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid procesů, volné TCP porty

_TESTS_DIR = Path(__file__).resolve().parent
_REPO_ROOT = _TESTS_DIR.parent.parent
_EXE_CANDIDATES = [_REPO_ROOT / "mz1500emu.exe", _REPO_ROOT / "mz1500emu"]
#: Počáteční INI: bez automatického načítání a ukládání breakpointů.
_INI_TEXT = "[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n"


class TestFailure(Exception):
    """Selhání kontroly testu (zpráva je pro uživatele, anglicky)."""


def _find_exe():
    """Najde binárku mz1500emu (přednost má proměnná MZ_EMU); None = není."""
    env = os.environ.get("MZ_EMU")
    if env and Path(env).is_file():
        return Path(env).resolve()
    for c in _EXE_CANDIDATES:
        if c.is_file():
            return c
    return None


class TcpGuiEmu:
    """Emulátor s oknem a MCP TCP serverem: JSONL request/response přes socket."""

    @emu_test_proc.kill_on_init_failure
    def __init__(self, exe, cfg_dir, ini, port, log_path):
        # port None = volný port přidělený systémem (souběžné běhy testů)
        port = port or emu_test_proc.free_tcp_port()
        args = [str(exe), "--no-save-ini", "--no-version-check",
                f"--cfg-dir={cfg_dir}", f"--work-dir={cfg_dir}", f"--config={ini}",
                f"--mcp-tcp-port={port}"]
        self.log = open(log_path, "w", encoding="utf-8", errors="replace")
        self.proc = subprocess.Popen(args, stdin=subprocess.DEVNULL, stdout=self.log,
                                     stderr=subprocess.STDOUT, cwd=str(_REPO_ROOT))
        self.sock = None
        deadline = time.monotonic() + 30.0
        while time.monotonic() < deadline:
            if self.proc.poll() is not None:
                raise TestFailure(f"emulator exited during startup (exit code {self.proc.returncode})")
            try:
                self.sock = socket.create_connection(("127.0.0.1", port), timeout=2.0)
                break
            except OSError:
                time.sleep(0.2)
        if self.sock is None:
            raise TestFailure(f"cannot connect to MCP TCP port {port}")
        self.sock.settimeout(60.0)
        self.f = self.sock.makefile("rw", buffering=1, encoding="utf-8", newline="\n")
        if self._read(lambda m: m.get("type") == "hello") is None:
            raise TestFailure("no hello from emulator")
        self.rid = 0

    def _read(self, pred):
        while True:
            line = self.f.readline()
            if not line:
                return None
            line = line.strip()
            if not line:
                continue
            try:
                msg = json.loads(line)
            except ValueError:
                continue
            if pred(msg):
                return msg

    def call(self, cmd, data=None):
        """Pošle request a vrátí data úspěšné response (jinak TestFailure)."""
        self.rid += 1
        rid = self.rid
        self.f.write(json.dumps({"type": "request", "req_id": rid, "cmd": cmd, "data": data or {}}) + "\n")
        self.f.flush()
        try:
            resp = self._read(lambda m: m.get("type") == "response" and m.get("req_id") == rid)
        except socket.timeout:
            resp = None
        if resp is None:
            raise TestFailure(f"no response to {cmd}")
        if not resp.get("success"):
            raise TestFailure(f"{cmd} failed: {resp.get('error')}")
        return resp.get("data") or {}

    def disconnect(self):
        """Zavře spojení MCP (proces běží dál)."""
        if self.sock is not None:
            try:
                self.f.close()
            except OSError:
                pass
            self.sock.close()
            self.sock = None

    def kill(self):
        """Ukončí vlastní PID, pokud ještě běží, a zavře log."""
        self.disconnect()
        if self.proc.poll() is None:
            self.proc.kill()  # vlastní PID
            self.proc.wait()
        self.log.close()


def check(cond, what):
    """Vyhodnotí jednu kontrolu a vypíše PASS/FAIL."""
    print(f"  {'PASS' if cond else 'FAIL'}: {what}")
    if not cond:
        raise TestFailure(what)


def _close_main_window(pid):
    """Pošle hlavnímu oknu procesu WM_CLOSE; vrátí True při úspěchu, None mimo Windows."""
    if os.name != "nt":
        return None
    from test_gui_close_during_init import _Win32  # noqa: E402 - jen Windows (user32)
    w32 = _Win32()
    w = w32.main_window(pid)
    return bool(w is not None and w32.close(w[0]))


def run(emu, ini):
    """Kroky 1 až 5."""
    from test_mz1500_pcg_colors import PAL_ROT, _cells, _load_screen, _park_cpu, _regions, _set_ports

    # 1 okno emulátoru je, PCG Editor zavřený
    st = emu.call("pcg_window_get")
    check(st["open"] is False and st["dialog"] == "", f"1 get works with the emulator window, PCG Editor closed ({st['open']})")

    # 2 otevření na záložce Screen
    emu.call("pause")
    reg = _regions(emu)
    _park_cpu(emu)
    _load_screen(emu, reg, _cells())
    _set_ports(emu, 0x03, PAL_ROT)
    st = emu.call("pcg_window_set", {"open": True, "tab": "screen"})
    check(st["open"] is True and st["tab"] == "screen", "2 set opens the window on the Screen tab")
    emu.call("run", {"frames": 10})
    emu.call("pause")
    st = emu.call("pcg_window_get")
    check(st["open"] is True and st["tab"] == "screen" and st["dialog"] == "",
          f"2 after 10 frames the window is open on Screen ({st['open']}, {st['tab']})")

    # 3 sprite z obrazovky (buňky (4, 2) až (5, 3) z testu skládání barvy bodu)
    d = emu.call("pcg_window_action", {"action": "grab_from_screen", "scr_col": 4, "scr_row": 2, "scr_cols": 2,
                                       "scr_rows": 2})
    check(d["opened"] is False and (d["sprite"]["w"], d["sprite"]["h"]) == (2, 2), f"3 grab_from_screen ({d['sprite']})")
    emu.call("run", {"frames": 5})
    emu.call("pause")
    st = emu.call("pcg_window_get")
    check(st["tab"] == "sprites" and len(st["sprites"]) == 1, f"3 the window shows the Sprites tab ({st['tab']})")

    # 4 zavření
    st = emu.call("pcg_window_set", {"open": False})
    check(st["open"] is False, "4 set closes the window")
    emu.call("run", {"frames": 5})
    emu.call("pause")
    check(emu.call("pcg_window_get")["open"] is False, "4 after 5 frames the window stays closed")

    # 5 zavření hlavního okna: kód 0, INI beze změny
    emu.disconnect()
    posted = _close_main_window(emu.proc.pid)
    if posted is None:
        print("  SKIP: 5 closing the main window needs Windows (WM_CLOSE)")
        return
    check(posted, "5 WM_CLOSE posted to the main window")
    try:
        rc = emu.proc.wait(timeout=15.0)
    except subprocess.TimeoutExpired:
        rc = None
    check(rc == 0, f"5 the emulator exits with code 0 ({rc})")
    check(ini.read_text(encoding="utf-8") == _INI_TEXT, "5 the INI was not written (--no-save-ini)")


def main():
    # úklid spuštěných procesů i při selhání nebo zabití ctestem; limit kratší než TIMEOUT testu
    emu_test_proc.install(deadline_s=165)
    if os.environ.get("MZ_GUI_TESTS") != "1":
        print("SKIP: GUI test (opens a window); set MZ_GUI_TESTS=1 to run")
        return 77
    exe = _find_exe()
    if exe is None:
        print("SKIP: no mz1500emu binary found")
        return 77
    port = emu_test_proc.mcp_test_port("MZ_GUI_TEST_PORT")
    tmp = Path(tempfile.mkdtemp(prefix="mz_gui_pcg_window_"))
    ini = tmp / "mz1500emu.ini"
    ini.write_text(_INI_TEXT, encoding="utf-8")
    log_path = tmp / "emu.log"
    print(f"PCG Editor window over MCP with the emulator window ({exe}, port {port or 'auto'})")
    emu = None
    rc = 0
    try:
        emu = TcpGuiEmu(exe, tmp, ini, port, log_path)
        run(emu, ini)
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
