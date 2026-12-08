#!/usr/bin/env python3
"""GUI test: dialog "Disk images not saved" při zavření okna (rc-save E2c).

Skutečné okno, zavírané zprávou WM_CLOSE podle HWND vlastního PID (pomocník
``_Win32`` z ``test_gui_close_during_init.py``). Tlačítka dialogu se
nemačkají myší: dialog čte příkaz ze souboru v proměnné prostředí
``MZ800EMU_TEST_EXIT_DIALOG`` (``cancel``, ``retry``, ``quit``,
``saveas <položka> <cesta>``) a ohlašuje se řádky ``[EXIT]`` na stderr.
Stav emulace a médií po zrušení ukončení se čte přes MCP TCP (volný port,
nikdy výchozí 23800). Dvě diskety se změnou (``--fdd0``, ``--fdd1``, obrazy
s chybnou délkou stopy jako v ``test_media_discard_unsaved.py``), profil
a obrazy v dočasném adresáři; procesy se ukončují jen podle vlastního PID.

  1  Uložení selže vložením chyby ``orig_open`` (pokaždé). Zavření okna:
     dialog s oběma médii (jedna příprava); druhé zavření při otevřeném
     dialogu nic nového nezaloží. Cancel quit: proces běží, emulace se
     rozběhne, obě diskety vložené. Další zavření: nová příprava a dialog.
     Save as obou médií do nových souborů (= opravený obraz), Quit: kód 0,
     originály beze změny (žádný druhý pokus o uložení při úklidu).
  2  Skutečná chyba zápisu: originály zamčené jiným procesem (sdílení jen pro
     čtení, CreateFileW). Zavření: dialog; po uvolnění zámků Retry uloží oba
     originály, proces skončí kódem 0, obnovovací kopie zmizí.

Jen Windows a jen na vyžádání: proměnná ``MZ_GUI_TESTS=1`` (otevře okno),
jinak 77 (ctest SKIP). Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP.
"""

import ctypes
import json
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import time
from ctypes import wintypes
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_gui_close_during_init import _Win32, _find_exe, _INI_HEAD  # noqa: E402
from test_media_discard_unsaved import make_dirty_dsk, _TSIZE0  # noqa: E402

#: Proměnná prostředí testovacího vložení chyby (generic_driver_test_save_fault()).
_ENV_FAULT = "MZ800EMU_TEST_SAVE_FAULT"
#: Proměnná prostředí se souborem příkazu dialogu (MEDIA_EXIT_DIALOG_TEST_ENV).
_ENV_CMD = "MZ800EMU_TEST_EXIT_DIALOG"
#: Řádek stderr při ukázání dialogu.
_SHOWN = "[EXIT] the quit dialog shows 2 disk image(s) that could not be saved"
#: Řádek stderr po Cancel quit.
_CANCELLED = "[EXIT] quit cancelled; the media stay inserted"


def repaired(orig):
    """Obsah obrazu po opravě hlavičky emulátorem (to, co se ukládá)."""
    data = bytearray(orig)
    data[_TSIZE0] = (data[_TSIZE0] - 1) & 0xFF
    return bytes(data)


def expect(cond, msg, fails):
    """Zapíše selhání, když podmínka neplatí; vrátí podmínku."""
    print(f"  {'PASS' if cond else 'FAIL'}: {msg}")
    if not cond:
        fails.append(msg)
    return cond


class Gui:
    """Emulátor s oknem, MCP TCP a souborem příkazu dialogu."""

    def __init__(self, exe, d, fault):
        self.d = d
        cfg = d / "cfg"
        cfg.mkdir(parents=True)
        ini = cfg / "mz800emu.ini"
        ini.write_text(_INI_HEAD, encoding="utf-8")
        self.cmd = d / "exit-dialog.cmd"
        env = dict(os.environ)
        env.pop(_ENV_FAULT, None)
        if fault:
            env[_ENV_FAULT] = fault
        env[_ENV_CMD] = str(self.cmd)
        port = emu_test_proc.free_tcp_port()
        self.logp = d / "emu.log"
        self.log = open(self.logp, "w", encoding="utf-8", errors="replace")
        self.proc = subprocess.Popen(
            [str(exe), f"--cfg-dir={cfg}", f"--work-dir={d}", f"--config={ini}",
             "--no-version-check", "--no-save-ini", "--no-first-run-windows", f"--mcp-tcp-port={port}",
             "--fdd0", str(d / "a.dsk"), "--fdd1", str(d / "b.dsk")],
            stdin=subprocess.DEVNULL, stdout=self.log, stderr=subprocess.STDOUT,
            cwd=os.environ.get("MZ_EMU_CWD") or str(exe.parent), env=env)
        self.sock = None
        self.f = None
        self.rid = 0
        deadline = time.monotonic() + 40.0
        while time.monotonic() < deadline and self.proc.poll() is None:
            try:
                self.sock = socket.create_connection(("127.0.0.1", port), timeout=2.0)
                break
            except OSError:
                time.sleep(0.2)
        if self.sock is None:
            raise RuntimeError(f"cannot connect to MCP TCP port {port} (exit code {self.proc.poll()})")
        self.sock.settimeout(30.0)
        self.f = self.sock.makefile("rw", buffering=1, encoding="utf-8", newline="\n")
        self._read(lambda m: m.get("type") == "hello")

    def _read(self, pred):
        while True:
            line = self.f.readline()
            if not line:
                return None
            try:
                msg = json.loads(line)
            except ValueError:
                continue
            if pred(msg):
                return msg

    def call(self, cmd, data=None):
        """MCP request; vrátí data úspěšné odpovědi, jinak RuntimeError."""
        self.rid += 1
        rid = self.rid
        self.f.write(json.dumps({"type": "request", "req_id": rid, "cmd": cmd, "data": data or {}}) + "\n")
        self.f.flush()
        resp = self._read(lambda m: m.get("type") == "response" and m.get("req_id") == rid)
        if not resp or not resp.get("success"):
            raise RuntimeError(f"{cmd} failed: {resp}")
        return resp.get("data") or {}

    def text(self):
        """Dosavadní výpis procesu."""
        self.log.flush()
        return self.logp.read_text(encoding="utf-8", errors="replace")

    def wait_text(self, needle, count=1, timeout=20.0):
        """Čeká, až výpis obsahuje @p needle aspoň @p count krát; vrátí True při úspěchu."""
        t0 = time.monotonic()
        while time.monotonic() - t0 < timeout:
            if self.text().count(needle) >= count:
                return True
            if self.proc.poll() is not None:
                return self.text().count(needle) >= count
            time.sleep(0.05)
        return False

    def close_window(self, w32):
        """Pošle hlavnímu oknu WM_CLOSE (čeká, až je okno vidět); vrátí True při úspěchu."""
        t0 = time.monotonic()
        while time.monotonic() - t0 < 30.0 and self.proc.poll() is None:
            w = w32.main_window(self.proc.pid)
            if w is not None:
                return bool(w32.close(w[0]))
            time.sleep(0.05)
        return False

    def command(self, text):
        """Zapíše příkaz dialogu a počká, až ho dialog přečte (soubor zmizí)."""
        tmp = self.cmd.with_suffix(".tmp")
        tmp.write_text(text + "\n", encoding="utf-8")
        os.replace(tmp, self.cmd)
        t0 = time.monotonic()
        while self.cmd.exists() and time.monotonic() - t0 < 20.0 and self.proc.poll() is None:
            time.sleep(0.05)
        return not self.cmd.exists()

    def wait_exit(self, timeout=30.0):
        """Kód procesu, nebo None (proces běží dál)."""
        try:
            return self.proc.wait(timeout=timeout)
        except subprocess.TimeoutExpired:
            return None

    def finish(self):
        """Zavře MCP, ukončí vlastní PID, pokud běží, zavře log."""
        try:
            if self.f is not None:
                self.f.close()
            if self.sock is not None:
                self.sock.close()
        except OSError:
            pass
        emu_test_proc.kill_proc(self.proc)
        self.log.close()


def _lock(path):
    """Otevře soubor s povoleným sdílením jen pro čtení (zápis jiným procesům selže); vrátí handle."""
    k32 = ctypes.WinDLL("kernel32", use_last_error=True)
    k32.CreateFileW.restype = wintypes.HANDLE
    k32.CreateFileW.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD, ctypes.c_void_p,
                                wintypes.DWORD, wintypes.DWORD, wintypes.HANDLE]
    generic_read, file_share_read, open_existing = 0x80000000, 0x00000001, 3
    h = k32.CreateFileW(str(path), generic_read, file_share_read, None, open_existing, 0, None)
    if h in (None, wintypes.HANDLE(-1).value):
        raise OSError(ctypes.get_last_error(), f"CreateFileW {path}")
    return h


def _unlock(h):
    """Zavře handle z _lock()."""
    ctypes.WinDLL("kernel32").CloseHandle(wintypes.HANDLE(h))


def _drives(gui):
    """Mechaniky FDD 0 a 1 z media_state: {slot: (vloženo, jméno souboru)}."""
    slots = {s["slot"]: s for s in gui.call("media_state")["slots"]}
    return {k: (slots[k]["inserted"], Path(slots[k]["path"]).name if slots[k]["inserted"] else None)
            for k in ("fdc0_fd0", "fdc0_fd1")}


def case_cancel_save_as_quit(w32, exe, tmp, fails):
    print("Case 1: two images fail to save; close, close again, Cancel quit, close, Save as both, Quit")
    d = tmp / "1-saveas"
    d.mkdir()
    a = make_dirty_dsk(d / "a.dsk")
    b = make_dirty_dsk(d / "b.dsk")
    gui = Gui(exe, d, "orig_open")
    try:
        expect(_drives(gui) == {"fdc0_fd0": (True, "a.dsk"), "fdc0_fd1": (True, "b.dsk")},
               "both images inserted", fails)
        expect(gui.close_window(w32), "WM_CLOSE sent", fails)
        expect(gui.wait_text(_SHOWN), "the dialog shows both images", fails)
        st = gui.call("get_state")
        expect(st.get("paused") is True, f"the emulation stands while the dialog is open ({st})", fails)
        expect(gui.close_window(w32), "second WM_CLOSE sent while the dialog is open", fails)
        time.sleep(1.0)
        expect(gui.proc.poll() is None, "the process keeps running", fails)
        expect(gui.text().count(_SHOWN) == 1, "the second close starts no new request", fails)

        expect(gui.command("cancel"), "cancel command read", fails)
        expect(gui.wait_text(_CANCELLED), "Cancel quit reported", fails)
        time.sleep(0.5)
        expect(gui.proc.poll() is None, "the process is alive after Cancel quit", fails)
        st = gui.call("get_state")
        expect(st.get("running") is True and st.get("paused") is False,
               f"the emulation runs again ({st})", fails)
        expect(_drives(gui) == {"fdc0_fd0": (True, "a.dsk"), "fdc0_fd1": (True, "b.dsk")},
               "both images stay inserted", fails)

        expect(gui.close_window(w32), "WM_CLOSE sent again", fails)
        expect(gui.wait_text(_SHOWN, 2), "a new preparation shows the dialog again", fails)
        sa, sb = d / "a-saved.dsk", d / "b-saved.dsk"
        expect(gui.command(f"saveas 0 {sa}"), "saveas 0 read", fails)
        expect(gui.wait_text(f"[EXIT] FDD 0: the complete current image was saved as '{sa}'"),
               "FDD 0 saved as another file", fails)
        expect(gui.command(f"saveas 1 {sb}"), "saveas 1 read", fails)
        expect(gui.wait_text(f"[EXIT] FDD 1: the complete current image was saved as '{sb}'"),
               "FDD 1 saved as another file", fails)
        expect(gui.proc.poll() is None, "Save as does not quit", fails)
        expect(gui.command("quit"), "quit read", fails)
        rc = gui.wait_exit()
        expect(rc == 0, f"exit code 0 after Quit ({rc})", fails)
        expect(sa.is_file() and sa.read_bytes() == repaired(a), "a-saved.dsk = current image", fails)
        expect(sb.is_file() and sb.read_bytes() == repaired(b), "b-saved.dsk = current image", fails)
        expect((d / "a.dsk").read_bytes() == a and (d / "b.dsk").read_bytes() == b,
               "originals not written at exit (no second attempt)", fails)
        log = gui.text()
        expect("[EXIT] quit without saving chosen for 2 disk image(s) (2 saved in other files)" in log,
               "final choice reported", fails)
    finally:
        gui.finish()
    if fails:
        print(gui.text()[-3000:])


def case_retry(w32, exe, tmp, fails):
    print("Case 2: originals locked by another process; close, unlock, Retry saves both, exit code 0")
    d = tmp / "2-retry"
    d.mkdir()
    a = make_dirty_dsk(d / "a.dsk")
    b = make_dirty_dsk(d / "b.dsk")
    locks = [_lock(d / "a.dsk"), _lock(d / "b.dsk")]
    gui = None
    try:
        gui = Gui(exe, d, None)
        expect(gui.close_window(w32), "WM_CLOSE sent", fails)
        expect(gui.wait_text(_SHOWN), "the dialog shows both images", fails)
        for h in locks:
            _unlock(h)
        locks = []
        expect(gui.command("retry"), "retry read", fails)
        rc = gui.wait_exit()
        expect(rc == 0, f"exit code 0 after a successful Retry ({rc})", fails)
        expect((d / "a.dsk").read_bytes() == repaired(a) and (d / "b.dsk").read_bytes() == repaired(b),
               "both originals saved by Retry", fails)
        expect(sorted(d.glob("*.rescue-*.dsk")) == [], "rescue copies removed", fails)
        expect(gui.text().count(_SHOWN) == 1, "no second dialog", fails)
    finally:
        for h in locks:
            _unlock(h)
        if gui is not None:
            gui.finish()
    if fails and gui is not None:
        print(gui.text()[-3000:])



def _hooks_missing():
    """True = binárka je bez testovacích háčků (MZ800EMU_TEST_HOOKS_BUILT=0 z CMake, volba MZ_TEST_HOOKS OFF)."""
    return os.environ.get("MZ800EMU_TEST_HOOKS_BUILT", "1") == "0"

def main():
    if _hooks_missing():
        print("SKIP: built without test hooks (MZ_TEST_HOOKS=OFF)")
        return 77
    emu_test_proc.install(deadline_s=170)
    if os.environ.get("MZ_GUI_TESTS") != "1":
        print("SKIP: GUI test (opens a window); set MZ_GUI_TESTS=1 to run")
        return 77
    if os.name != "nt":
        print("SKIP: the test closes the window by WM_CLOSE (Windows only)")
        return 77
    exe = _find_exe()
    w32 = _Win32()
    tmp = Path(tempfile.mkdtemp(prefix="mz_gui_exit_dialog_"))
    fails = []
    for fn in (case_cancel_save_as_quit, case_retry):
        try:
            fn(w32, exe, tmp, fails)
        except (RuntimeError, OSError) as e:
            fails.append(str(e))
            print(f"  FAIL: {e}")
    if fails:
        print(f"FAIL: {len(fails)} check(s); artifacts kept in {tmp}")
        return 1
    shutil.rmtree(tmp, ignore_errors=True)
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
