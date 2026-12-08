#!/usr/bin/env python3
"""GUI test: zavření okna s neuloženým obrazem diskety a ``result.json`` (rc-save E2b, E2c).

Ověřuje se na skutečném okně, zavřeném zprávou WM_CLOSE podle HWND (pomocník
``_Win32`` z ``test_gui_close_during_init.py``; myš ani klávesnice se
nepoužívá, procesy se ukončují jen podle vlastního PID). Od E2c zavření
s neuložitelným obrazem otevře dialog "Disk images not saved"; volbu
v něm test zadá souborem příkazu (proměnná ``MZ800EMU_TEST_EXIT_DIALOG``,
media_exit_dialog.h). Celý tok dialogu ověřuje
``test_gui_exit_media_dialog.py``.

  1  ``--timeout-frames`` v GUI: konec běhu zapíše ``result.json`` s kódem 2,
     ale proces běží dál (GUI se neukončuje). Zavření okna s vloženou chybou
     ``orig_write``: dialog, "Quit anyway"; proces skončí kódem 0
     a ``exit_code`` v ``result.json`` je skutečný kód procesu (0), ne dříve
     zapsaných 2; kopie obrazu vedle originálu, ``unsaved_media`` s
     ``rescued`` a ``discarded`` (konečné rozhodnutí v dialogu);
  2  zavření bez chyby: bez dialogu, kód 0 a obraz uložený (jako před E2b).

Obraz se změnou bez programu jako v ``test_media_discard_unsaved.py`` (DSK
s chybnou délkou stopy, emulátor ji při vložení opraví). Profil
(``--cfg-dir``) a obraz v dočasném adresáři.

Jen Windows a jen na vyžádání: proměnná ``MZ_GUI_TESTS=1`` (otevře okno),
jinak 77 (ctest SKIP). Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP.
"""

import json
import os
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_gui_close_during_init import _Win32, _find_exe, _INI_HEAD  # noqa: E402
from test_media_discard_unsaved import make_dirty_dsk, _TSIZE0  # noqa: E402

#: Proměnná prostředí testovacího vložení chyby (generic_driver_test_save_fault()).
_ENV = "MZ800EMU_TEST_SAVE_FAULT"
#: Proměnná prostředí se souborem příkazu dialogu (MEDIA_EXIT_DIALOG_TEST_ENV).
_ENV_CMD = "MZ800EMU_TEST_EXIT_DIALOG"
#: Řádek stderr při ukázání dialogu "Disk images not saved".
_SHOWN = "[EXIT] the quit dialog shows"


def repaired(orig):
    """Obsah obrazu po opravě hlavičky emulátorem (to, co se ukládá)."""
    data = bytearray(orig)
    data[_TSIZE0] = (data[_TSIZE0] - 1) & 0xFF
    return bytes(data)


def expect(cond, msg, fails):
    """Zapíše selhání, když podmínka neplatí."""
    if not cond:
        fails.append(msg)
        print(f"  FAIL: {msg}")


def run_gui(w32, exe, d, fault, extra, wait_result):
    """Spustí GUI, případně počká na result.json, zavře okno; vrátí (kód, první result.json, log).

    Ukáže-li se po zavření dialog "Disk images not saved", zvolí v něm
    "Quit anyway" (soubor příkazu ``quit``).

    @param wait_result True = zavřít až po zápisu result.json (konec běhu
           automatizace), jinak 2 s po zviditelnění okna.
    """
    cfg = d / "cfg"
    cfg.mkdir(parents=True)
    ini = cfg / "mz800emu.ini"
    ini.write_text(_INI_HEAD, encoding="utf-8")
    env = dict(os.environ)
    env.pop(_ENV, None)
    if fault:
        env[_ENV] = fault
    cmd = d / "exit-dialog.cmd"
    env[_ENV_CMD] = str(cmd)
    logp = d / "emu.log"
    res = d / "result.json"
    with open(logp, "w", encoding="utf-8", errors="replace") as log:
        p = subprocess.Popen([str(exe), f"--cfg-dir={cfg}", f"--work-dir={d}", f"--config={ini}",
                              "--no-version-check", "--no-save-ini", "--no-first-run-windows",
                              "--fdd0", str(d / "a.dsk")] + list(extra),
                             stdin=subprocess.DEVNULL, stdout=log, stderr=subprocess.STDOUT,
                             cwd=os.environ.get("MZ_EMU_CWD") or str(exe.parent), env=env)
        first = None
        try:
            t0 = time.time()
            visible_at = None
            hwnd = None
            while p.poll() is None and time.time() - t0 < 40.0:
                w = w32.main_window(p.pid)
                if w is not None and visible_at is None:
                    visible_at = time.time()
                    hwnd = w[0]
                if visible_at is not None:
                    ready = res.is_file() if wait_result else (time.time() - visible_at >= 2.0)
                    if ready:
                        if wait_result:
                            time.sleep(0.3)
                            first = json.loads(res.read_text(encoding="utf-8"))
                        w32.close(hwnd)
                        break
                time.sleep(0.02)
            # dialog při neuložitelném obrazu: Quit anyway
            t1 = time.time()
            while p.poll() is None and time.time() - t1 < 20.0:
                log.flush()
                if _SHOWN in logp.read_text(encoding="utf-8", errors="replace"):
                    tmpc = cmd.with_suffix(".tmp")  # celý příkaz najednou (dialog nečte půlku)
                    tmpc.write_text("quit\n", encoding="utf-8")
                    os.replace(tmpc, cmd)
                    break
                time.sleep(0.05)
            try:
                rc = p.wait(timeout=20)
            except subprocess.TimeoutExpired:
                rc = None
        finally:
            emu_test_proc.kill_proc(p)
    return rc, first, logp.read_text(encoding="utf-8", errors="replace")


def case_timeout_then_close(w32, exe, tmp, fails):
    print("Case 1: GUI --timeout-frames (result.json with code 2, keeps running), close with a failing save, "
          "Quit anyway")
    d = tmp / "1-timeout"
    d.mkdir()
    orig = make_dirty_dsk(d / "a.dsk")
    rc, first, log = run_gui(w32, exe, d, "orig_write",
                             ["--result-json", str(d / "result.json"), "--timeout-frames", "5"], True)
    expect(first is not None and first["exit_code"] == 2,
           f"the timeout writes exit code 2 without ending the GUI ({first and first['exit_code']})", fails)
    expect(_SHOWN in log, "the quit dialog is shown", fails)
    expect(rc == 0, f"exit code 0 after Quit anyway ({rc})", fails)
    res = json.loads((d / "result.json").read_text(encoding="utf-8"))
    expect(res["exit_code"] == rc, f"result.json exit_code equals the process exit code ({res['exit_code']} vs {rc})",
           fails)
    um = res.get("unsaved_media") or []
    expect(len(um) == 1 and um[0]["data"] == "rescued" and um[0]["discarded"] is True,
           f"result.json unsaved_media ({um})", fails)
    copies = sorted(d.glob("a.rescue-*.dsk"))
    expect(len(copies) == 1 and copies[0].read_bytes() == repaired(orig), f"one rescue copy = memory ({copies})",
           fails)
    expect("[EXIT] FDD 0: the complete current image was saved to" in log, "stderr names the copy", fails)
    if fails:
        print(log[-1500:])


def case_close_ok(w32, exe, tmp, fails):
    print("Case 2: GUI closed without a fault saves the image and keeps exit code 0")
    d = tmp / "2-ok"
    d.mkdir()
    orig = make_dirty_dsk(d / "a.dsk")
    rc, _, log = run_gui(w32, exe, d, None, [], False)
    expect(rc == 0, f"exit code 0 ({rc})", fails)
    expect((d / "a.dsk").read_bytes() == repaired(orig), "the image file is saved", fails)
    expect(sorted(d.glob("a.rescue-*.dsk")) == [], "no rescue copy", fails)
    expect("with unsaved changes" not in log, "no unsaved media report", fails)
    expect(_SHOWN not in log, "no quit dialog", fails)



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
    tmp = Path(tempfile.mkdtemp(prefix="mz_gui_exit_unsaved_"))
    fails = []
    for fn in (case_timeout_then_close, case_close_ok):
        fn(w32, exe, tmp, fails)
    if fails:
        print(f"FAIL: {len(fails)} check(s); artifacts kept in {tmp}")
        return 1
    shutil.rmtree(tmp, ignore_errors=True)
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
