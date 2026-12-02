#!/usr/bin/env python3
"""Blokující MCP ``run(frames)`` doběhne i při rychlosti emulace pod 50 %.

Pojistný limit čekání na konec běhu byl pevně ``frames * 40 + 100`` ms, tedy
dvojnásobek doby při 100 %. Při nastavené nižší rychlosti emulace nebo na
přetíženém počítači (souběžný ``make test``) proto ``run(frames)`` skončil
před cílem s ``stopped_by: "timeout"`` (při 30 % ``run(60)`` po 38 snímcích,
při 45 % po 57). Limit se teď počítá z nastavené rychlosti a za ním se čeká,
dokud přibývají snímky emulace.

Kontroluje pro rychlost 30 % a 15 % (``set_speed`` custom):

  1. ``stopped_by`` je ``"frames"``, ``complete`` true, ``actual_frames`` = 60,
  2. běh trval aspoň 80 % doby při nastavené rychlosti (rychlost se opravdu
     uplatnila; 60 snímků při 30 % = 4 s, při 15 % = 8 s).

Binárka: kořen repa nebo proměnná ``MZ_EMU``. Výstup anglicky.
Exit code: 0 = PASS, 1 = FAIL.
"""

import json
import os
import subprocess
import sys
import tempfile
import time
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid procesů

_TESTS_DIR = Path(__file__).resolve().parent
_REPO_ROOT = _TESTS_DIR.parent.parent
_EXE_CANDIDATES = [_REPO_ROOT / "mz800emu.exe", _REPO_ROOT / "mz800emu"]

#: Počet snímků jednoho běhu.
FRAMES = 60
#: Zkoušené rychlosti emulace [%].
SPEEDS = (30, 15)


class TestFailure(Exception):
    """Selhání kontroly testu (zpráva je pro uživatele, anglicky)."""


def _find_exe():
    """Najde binárku mz800emu (přednost má proměnná MZ_EMU)."""
    env = os.environ.get("MZ_EMU")
    if env and Path(env).is_file():
        return Path(env)
    for c in _EXE_CANDIDATES:
        if c.is_file():
            return c
    print("ERROR: mz800emu binary not found", file=sys.stderr)
    sys.exit(1)


class Pipe:
    """Emulátor v režimu --mcp-pipe a synchronní volání JSONL příkazů."""

    @emu_test_proc.kill_on_init_failure
    def __init__(self, exe, work):
        self.rid = 0
        self.proc = subprocess.Popen(
            [str(exe), "--mcp-pipe", f"--cfg-dir={work}", f"--work-dir={work}",
             "--no-save-ini", "--no-version-check"],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
            text=True, encoding="utf-8", errors="replace", cwd=str(work))

    def call(self, cmd, data=None):
        """Pošle příkaz a vrátí jeho odpověď (ostatní řádky přeskočí)."""
        self.rid += 1
        msg = {"type": "request", "req_id": self.rid, "cmd": cmd, "data": data or {}}
        self.proc.stdin.write(json.dumps(msg) + "\n")
        self.proc.stdin.flush()
        while True:
            line = self.proc.stdout.readline()
            if not line:
                raise TestFailure(f"emulator closed the pipe during '{cmd}'")
            line = line.strip()
            if line.startswith("{"):
                m = json.loads(line)
                if m.get("req_id") == self.rid:
                    if not m.get("success"):
                        raise TestFailure(f"'{cmd}' failed: {m}")
                    return m.get("data") or {}


def check(cond, what):
    """Vyhodnotí jednu kontrolu a vypíše PASS/FAIL."""
    print(f"  {'PASS' if cond else 'FAIL'}: {what}")
    if not cond:
        raise TestFailure(what)


def main():
    """Spustí běhy při nižší rychlosti; 0 = PASS, 1 = FAIL."""
    emu_test_proc.install(deadline_s=100)
    exe = _find_exe()
    work = Path(tempfile.mkdtemp(prefix="mztest-runslow-"))
    pipe = None
    try:
        pipe = Pipe(exe, work)
        pipe.call("pause")
        for speed in SPEEDS:
            pipe.call("set_speed", {"mode": "custom", "percent": speed})
            t = time.monotonic()
            r = pipe.call("run", {"frames": FRAMES})
            dt = time.monotonic() - t
            nominal = FRAMES * 0.020 * 100.0 / speed
            print(f"  speed {speed} %: stopped_by {r.get('stopped_by')!r}, "
                  f"{r.get('actual_frames')} of {FRAMES} frames, {dt:.2f} s (nominal {nominal:.2f} s)")
            check(r.get("stopped_by") == "frames" and r.get("complete") is True
                  and r.get("actual_frames") == FRAMES,
                  f"run(frames={FRAMES}) at {speed} % completed (stopped_by {r.get('stopped_by')!r}, "
                  f"actual_frames {r.get('actual_frames')!r})")
            check(dt >= 0.8 * nominal,
                  f"the run at {speed} % took {dt:.2f} s, at least 80 % of {nominal:.2f} s")
        pipe.call("shutdown")
        pipe.proc.wait(timeout=20)
    except TestFailure as e:
        print(f"FAIL: {e}")
        return 1
    finally:
        if pipe:
            emu_test_proc.kill_proc(pipe.proc)
        emu_test_proc.rmtree_retry(work)
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
