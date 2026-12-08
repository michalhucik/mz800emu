#!/usr/bin/env python3
"""E2E test: běh bez okna nastartuje i na stroji bez zobrazovacího serveru.

V Linuxu a BSD bez ``DISPLAY``, ``WAYLAND_DISPLAY`` a ``XDG_RUNTIME_DIR`` (CI, server)
SDL žádný skutečný ovladač videa nenajde ("No available video device") a náhradní
ovladač ``dummy`` samo nezkusí. Do 2.0.8 včetně proto ``--headless`` i ``--mcp-pipe``
skončily chybou; teď backend (``sdl3_backend_video_init()``) v běhu bez okna zkusí
``dummy`` (``sdl3_backend_video_driver_fallback()``).

Kontroly (proces s prázdným prostředím, jen ``PATH`` a dočasný ``HOME``):

  1. ``--headless --exit-after-frames 5`` skončí kódem 0 a ``result.json`` má
     ``reason`` ``frames``; výstup hlásí ovladač ``dummy``;
  2. ``--mcp-pipe`` odpoví na ``ping`` a po zavření vstupu skončí kódem 0;
  3. výslovná volba ``--video-driver x11`` se nenahrazuje: start skončí chybou (kód 3).

Jiná platforma než Linux a BSD: SKIP (Windows a macOS zobrazovací server nepotřebují).

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (binárka nenalezena nebo jiná platforma).
"""

import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402,F401 - úklid spuštěných procesů
from test_media_insert_ini import _find_exe  # noqa: E402


def _env(home):
    """Prostředí stroje bez zobrazovacího serveru: jen PATH a dočasný HOME."""
    return {"PATH": os.environ.get("PATH", "/usr/bin:/bin"), "HOME": str(home)}


def _args(exe, d):
    """Izolované spuštění: vlastní adresáře, prázdné INI, bez ukládání."""
    ini = d / "test.ini"
    ini.write_text("", encoding="utf-8")
    return [str(exe), "--headless", "--no-version-check", "--no-save-ini",
            f"--cfg-dir={d}", f"--work-dir={d}", f"--config={ini}"]


def _run(cmd, env, cwd, stdin_text=None):
    """Spustí proces; vrátí (návratový kód nebo 'killed', stdout, stderr)."""
    p = subprocess.Popen(cmd, env=env, cwd=str(cwd), text=True,
                         stdin=subprocess.PIPE if stdin_text is not None else subprocess.DEVNULL,
                         stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    try:
        out, err = p.communicate(input=stdin_text, timeout=60)
        rc = p.returncode
    except subprocess.TimeoutExpired:
        p.kill()  # vlastní PID
        out, err = p.communicate()
        rc = "killed"
    return rc, out, err


def run(exe, tmp):
    """Provede kontroly; vrátí seznam selhání (prázdný = PASS)."""
    failed = []
    env = _env(tmp / "home")
    (tmp / "home").mkdir()

    # 1. --headless s podmínkou ukončení
    d = tmp / "headless"
    d.mkdir()
    res = d / "result.json"
    rc, out, err = _run(_args(exe, d) + ["--exit-after-frames", "5", f"--result-json={res}"], env, d)
    reason = None
    if res.is_file():
        reason = json.loads(res.read_text(encoding="utf-8")).get("reason")
    dummy = "SDL video driver: dummy" in (out + err)
    ok = rc == 0 and reason == "frames" and dummy
    print(f"  --headless: exit code {rc}, reason {reason}, driver dummy {dummy}: {'ok' if ok else 'FAIL'}")
    if not ok:
        print(err[-2000:])
        failed.append("--headless without a display")

    # 2. --mcp-pipe: ping a konec po zavření vstupu
    d = tmp / "pipe"
    d.mkdir()
    req = json.dumps({"type": "request", "req_id": 1, "cmd": "ping", "data": {}}) + "\n"
    rc, out, err = _run(_args(exe, d) + ["--mcp-pipe"], env, d, stdin_text=req)
    msgs = []
    for ln in out.splitlines():
        try:
            msgs.append(json.loads(ln))
        except ValueError:
            pass
    hello = bool(msgs) and msgs[0].get("type") == "hello"
    pong = any(m.get("type") == "response" and m.get("req_id") == 1 and m.get("success") for m in msgs)
    ok = rc == 0 and hello and pong
    print(f"  --mcp-pipe: exit code {rc}, hello {hello}, ping answered {pong}: {'ok' if ok else 'FAIL'}")
    if not ok:
        print(out[-2000:])
        print(err[-2000:])
        failed.append("--mcp-pipe without a display")

    # 3. výslovně zadaný ovladač se nenahrazuje
    d = tmp / "explicit"
    d.mkdir()
    rc, out, err = _run(_args(exe, d) + ["--video-driver", "x11", "--exit-after-frames", "5"], env, d)
    msg = "Can't initialize SDL VIDEO with --video-driver x11" in err
    ok = rc not in (0, "killed") and msg
    print(f"  --video-driver x11: exit code {rc}, error message {msg}: {'ok' if ok else 'FAIL'}")
    if not ok:
        print(err[-2000:])
        failed.append("explicit --video-driver replaced")

    return failed


def main():
    if not (sys.platform.startswith("linux") or "bsd" in sys.platform):
        print("SKIP: only Linux and BSD need a display server")
        return 77
    exe = _find_exe("mz800emu")
    if exe is None:
        print("SKIP: mz800emu not found")
        return 77
    with tempfile.TemporaryDirectory(prefix="mz_headless_nodisp_") as t:
        failed = run(exe, Path(t))
    if failed:
        print("FAIL: " + ", ".join(failed))
        return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
