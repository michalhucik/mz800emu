#!/usr/bin/env python3
"""E2E regresní test: ``run`` s ``frames`` poslaný hned po ``reset`` za běhu doběhne.

Reset vyžádaný za běhu emulace se provede až za drainem fronty dbgapi (na
začátku další iterace hlavní smyčky). Drain přitom vybíral i příkazy, které
klient poslal až po odpovědi na ``reset``, pokud stihly tentýž drain. Reset
provedený až po nich pak zrušil běh ``run`` s ``frames`` (``mzarch_main_reset()``
nuluje ``run_frames_active``): emulace běžela dál bez cíle a klient čekal na
odpověď do limitu 120 s. Stávalo se pod zátěží (souběžné testy v Linuxu, test
``mcp_audio_phase_sidebands``): emu vlákno po dokončení příkazu přišlo
o procesor a další příkaz synchronního klienta dorazil do fronty dřív, než
drain zkontroloval, jestli je prázdná.

Souběh vyvolá testovací háček ``MZ800EMU_TEST_DRAIN_LINGER_MS`` (mzarch.c,
``mzarch_main_test_drain_linger()``): emu vlákno po každém příkazu drainu
běžící emulace počká, takže další příkaz dorazí ještě během téhož drainu.
Teď drain při čekajícím resetu skončí a zbylé příkazy vybere až drain
příštího snímku, po resetu.

Průběh (mz800emu v pipe módu, izolovaný ``--cfg-dir``):
  1  za běhu ``reset`` a hned ``run`` s ``frames``: odpověď do _RUN_TIMEOUT_S,
     ``stopped_by`` je ``frames`` a ``actual_frames`` sedí (opakovaně),
  2  za běhu ``reset``, ``pause``, ``run`` s ``frames`` (pořadí z testů zvuku):
     totéž.

Zabíjí se jen vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (binárka nenalezena nebo build bez
testovacích háčků).
"""

import os
import shutil
import sys
import tempfile
import time
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_gdg_cksw import PipeEmu, TestFailure, check, _find_exe  # noqa: E402

#: Čekání emu vlákna po každém příkazu drainu [ms]; delší než cesta odpovědi ke klientovi a zpět.
_LINGER_MS = 80
#: Limit odpovědi na run [s]; bez opravy přijde až po 120 s (RUN_FRAMES_MAX_WAIT_MS).
_RUN_TIMEOUT_S = 20.0
#: Počet opakování případu 1.
_ROUNDS = 5


def _no_test_hooks():
    """True = binárka je bez testovacích háčků (MZ800EMU_TEST_HOOKS_BUILT=0 z CMake)."""
    return os.environ.get("MZ800EMU_TEST_HOOKS_BUILT", "1") == "0"


def _run_frames(emu, frames, label):
    """``run`` s ``frames``; odpověď musí přijít včas a běh skončit na cílovém snímku."""
    t0 = time.time()
    d = emu.call("run", {"frames": frames}, timeout=_RUN_TIMEOUT_S)
    dt = time.time() - t0
    check(d.get("stopped_by") == "frames" and d.get("actual_frames") == frames,
          f"{label}: run stopped by frames after {frames} frames "
          f"(stopped_by {d.get('stopped_by')!r}, actual_frames {d.get('actual_frames')}, {dt:.2f} s)")


def run(exe):
    tmp = Path(tempfile.mkdtemp(prefix="mztest-run-after-reset-"))
    os.environ["MZ800EMU_TEST_DRAIN_LINGER_MS"] = str(_LINGER_MS)
    emu = None
    ok = True
    try:
        emu = PipeEmu(exe, tmp)
        emu.call("set_speed", {"mode": "max"})
        print("1 reset while running, then run with frames")
        for i in range(_ROUNDS):
            emu.call("run")
            emu.call("reset")
            _run_frames(emu, 5, f"1 round {i + 1}")
        print("2 reset while running, pause, run with frames")
        emu.call("run")
        emu.call("reset")
        emu.call("pause")
        _run_frames(emu, 10, "2")
    except TestFailure as e:
        print(f"FAIL: {e}")
        ok = False
    finally:
        if emu is not None:
            emu.close()
        os.environ.pop("MZ800EMU_TEST_DRAIN_LINGER_MS", None)
        shutil.rmtree(tmp, ignore_errors=True)
    return ok


def main():
    emu_test_proc.install(deadline_s=170)
    if _no_test_hooks():
        print("SKIP: the build has no test hooks (MZ_TEST_HOOKS=OFF)")
        return 77
    exe = _find_exe("mz800emu")
    if exe is None:
        print("SKIP: no emulator binary found")
        return 77
    ok = run(exe)
    print("\nRESULT:", "PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
