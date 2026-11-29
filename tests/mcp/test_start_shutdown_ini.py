#!/usr/bin/env python3
"""E2E test: start bez prodlevy a ukončení hned po startu uloží INI celé (krok S36).

Emulátorové vlákno při startu čeká, až hlavní vlákno rozběhne smyčku
``sdlapp_run()``. Dřív na to čekalo s časovým limitem 1 s a signál nikdo
neposlal, takže v režimu MCP pipe (hlavní vlákno před ``sdlapp_run()``
ještě posílá ``hello`` a spouští čtení stdin) odpověděl emulátor na první
příkaz přes emu vlákno až asi 1 s po ``hello`` (2.0.7 i větev ui-redesign
do S35: ``pause`` 1,03 s). ``shutdown`` v té sekundě ukončil vlákno bez
inicializace emulátoru a INI zůstalo, jaké bylo (jen předem zapsaná sekce
``[BREAKPOINTS]``, ostatní moduly nezaregistrované).

Teď ``sdlapp_run()`` rozběh ohlásí callbackem a ``shutdown`` před
inicializací ji nechá dokončit a emulátor skončí normálně. Kontroly
(MCP pipe, každý běh vlastní ``--cfg-dir`` a ``--config``, INI se ukládá):

  1. ``pause`` hned po ``hello``: nejkratší ze tří odezev pod 0,5 s.
     Mez: změřeno 0,028 až 0,030 s po opravě, 1,029 až 1,034 s před ní
     (``ui-redesign/s36-i1-*.log``); polovina starého limitu odliší
     callback od vypršení limitu i na zatíženém stroji.
  2. referenční běh (``pause``, ``shutdown``): množina sekcí INI;
  3. ``shutdown`` hned po ``hello``, ``ping`` + ``shutdown``, ``shutdown``
     300 ms po ``hello``: kód 0 a INI se stejnými sekcemi jako v bodě 2;
  4. hlídač: ``--headless --exit-after-frames 1`` (bez MCP) - kód 0
     a stejné sekce.

Zabíjí se jen vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (binárka nenalezena).
"""

import subprocess
import sys
import tempfile
import time
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_cli_cmt import PipeEmu, _REPO_ROOT  # noqa: E402
from test_media_insert_ini import _find_exe, _INI_HEAD  # noqa: E402
from test_run_mzf_state import TestFailure  # noqa: E402

#: Mez odezvy prvního ``pause`` po ``hello`` [s] (zdůvodnění v popisu souboru).
PAUSE_LIMIT_S = 0.5


def _sections(ini):
    """Množina jmen sekcí uloženého INI."""
    out = set()
    for line in ini.read_text(encoding="utf-8", errors="replace").splitlines():
        s = line.strip()
        if s.startswith("[") and s.endswith("]"):
            out.add(s[1:-1])
    return out


def _prepare(tmp, name):
    """Složka běhu s malým INI (jen [BREAKPOINTS]); vrací (složka, INI)."""
    cfg = tmp / name
    cfg.mkdir()
    ini = cfg / "emu.ini"
    ini.write_text(_INI_HEAD, encoding="utf-8")
    return cfg, ini


def _pipe_run(exe, tmp, name, before_shutdown):
    """Běh MCP pipe s ukládáním INI.

    @param before_shutdown Funkce (emu) volaná po hello a před shutdown;
                           vrací text do výpisu (nebo None).
    @return (kód procesu, množina sekcí INI, text).
    """
    cfg, ini = _prepare(tmp, name)
    emu = PipeEmu(exe, cfg, ini, save_ini=True)
    note = None
    try:
        note = before_shutdown(emu)
    finally:
        emu.close()
    return emu.proc.returncode, _sections(ini), note


def run(exe, tmp):
    """Všechny kontroly; selhání sbírá a ohlásí najednou."""
    failed = []

    # 1. odezva prvního pause po hello
    lat = []
    for i in range(3):
        def pause(emu):
            t = time.monotonic()
            emu.call("pause")
            return time.monotonic() - t
        rc, secs, dt = _pipe_run(exe, tmp, f"latency-{i}", pause)
        lat.append(dt)
        print(f"  latency-{i}: pause answered {dt:.3f} s after hello, exit code {rc}")
    good = min(lat) < PAUSE_LIMIT_S
    print(f"  first pause after hello: shortest {min(lat):.3f} s, limit {PAUSE_LIMIT_S} s: "
          f"{'ok' if good else 'FAIL'}")
    if not good:
        failed.append(f"pause after hello took {min(lat):.3f} s at best (limit {PAUSE_LIMIT_S} s)")

    # 2. reference: sekce po pause + shutdown
    rc, ref, _ = _pipe_run(exe, tmp, "reference", lambda emu: emu.call("pause") and None)
    print(f"  reference (pause, shutdown): exit code {rc}, {len(ref)} INI sections")
    if rc != 0 or len(ref) < 10:
        raise TestFailure(f"reference run: exit code {rc}, {len(ref)} INI sections")

    def check(name, rc, secs):
        same = (secs == ref)
        print(f"  {name}: exit code {rc}, {len(secs)} INI sections, "
              f"{'same as reference' if same else 'missing ' + repr(sorted(ref - secs))}: "
              f"{'ok' if same and rc == 0 else 'FAIL'}")
        if not same or rc != 0:
            failed.append(f"{name}: exit code {rc}, missing sections {sorted(ref - secs)!r}")

    # 3. shutdown hned po hello, po ping, po 300 ms
    for name, fn in (("shutdown-now", lambda emu: None),
                     ("ping-shutdown", lambda emu: emu.call("ping") and None),
                     ("wait300-shutdown", lambda emu: time.sleep(0.3))):
        rc, secs, _ = _pipe_run(exe, tmp, name, fn)
        check(name, rc, secs)

    # 4. hlídač: headless, nejdřívější konec automatizace
    cfg, ini = _prepare(tmp, "headless")
    p = subprocess.Popen([str(exe), "--headless", "--no-version-check", "--exit-after-frames", "1",
                          f"--cfg-dir={cfg}", f"--work-dir={cfg}", f"--config={ini}"],
                         stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                         stderr=subprocess.DEVNULL, cwd=str(_REPO_ROOT))
    try:
        rc = p.wait(timeout=30)
    except subprocess.TimeoutExpired:
        p.kill()  # vlastní PID
        p.wait()
        rc = "killed"
    check("headless --exit-after-frames 1", rc, _sections(ini))

    if failed:
        raise TestFailure(f"{len(failed)} check(s) failed: {'; '.join(failed)}")


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    emu_test_proc.install(deadline_s=150)
    exe = _find_exe("mz800emu")
    if exe is None:
        print("SKIP: mz800emu binary not found")
        return 77
    print(f"Using binary: {exe}")
    tmp = Path(tempfile.mkdtemp(prefix="mz_start_shutdown_ini_"))
    ok = False
    try:
        run(exe, tmp)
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
