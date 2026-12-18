#!/usr/bin/env python3
"""E2E test: příkaz MCP poslaný hned za předchozím vidí jeho dokončené následky.

Emu vlákno vybírá příkazy běžící emulace jednou za snímek (drain na hranici
snímku), jejich následky se ale dokončují až za ním: ``pause`` vstupem do
paused smyčky, krok a rozběh jejím opuštěním. Příkaz synchronního klienta,
který dorazí ještě během téhož drainu, se dřív vykonal před nimi. Stávalo se
to pod zátěží, když emu vlákno po dokončení příkazu přišlo o procesor:

  - ``step_into`` za ``pause`` se ztratil (``run_seq`` se nezvýšil),
  - ``mem_write`` za ``pause`` při záznamu vstupů skončil chybou, protože
    emulace ještě nestála na hranici snímku,
  - dvě čtení za běhu četla tentýž okamžik a emulace mezitím stála.

Test souběh vyvolá háčkem ``MZ800EMU_TEST_DRAIN_LINGER_MS`` (build
s ``MZ_TEST_HOOKS``): emu vlákno po každém příkazu drainu počká, další příkaz
tak vždy dorazí během něj. Totéž pro pauzu ověřuje jednotkový test
``dbgapi_drain_paused``.

Průběh (mz800emu v pipe módu, izolovaný ``--cfg-dir``), opakovaně:
  1  za běhu ``pause`` a hned ``step_into``, pak druhý: každý krok je nový
     běh (``run_seq`` o 1 vyšší) a provede jednu instrukci,
  2  za běhu dvě ``state_observe`` po sobě leží v různých snímcích,
  3  při záznamu vstupů za běhu ``pause`` a hned ``mem_write``: zápis projde.

Zabíjí se jen vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (binárka nenalezena nebo build bez
testovacích háčků).
"""

import os
import shutil
import sys
import tempfile
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_gdg_cksw import PipeEmu, TestFailure, check, _find_exe  # noqa: E402
from test_run_after_reset import _no_test_hooks  # noqa: E402

#: Čekání emu vlákna po každém příkazu drainu [ms]; delší než cesta odpovědi ke klientovi a zpět.
_LINGER_MS = 40
#: Počet opakování každého případu.
_ROUNDS = 5
#: Program v RAM: DI; NOP; JR na NOP. Volný bajt pro zápis.
_PROG, _PROG_HEX, _FREE = 0x3000, "F30018FD", 0x3100


def _observe(emu):
    """(run_seq, číslo kroku, snímek) z jednoho okamžiku."""
    o = emu.call("state_observe", {"windows": []})
    return o["run_seq"], int(o["time"]["step"]), int(o["time"]["frame"])


def run(exe):
    tmp = Path(tempfile.mkdtemp(prefix="mztest-cmd-after-pause-"))
    os.environ["MZ800EMU_TEST_DRAIN_LINGER_MS"] = str(_LINGER_MS)
    emu = None
    ok = True
    try:
        emu = PipeEmu(exe, tmp)
        emu.call("pause")
        emu.call("mem_write", {"addr": _PROG, "data_hex": _PROG_HEX})
        emu.call("set_register", {"reg": "PC", "value": _PROG})

        print("1 pause while running, then step_into")
        for i in range(_ROUNDS):
            emu.call("run")
            seq = _observe(emu)[0]
            emu.call("pause")
            emu.call("step_into")
            seq1, step1, _ = _observe(emu)
            emu.call("step_into")
            seq2, step2, _ = _observe(emu)
            check((seq1, seq2, step2) == (seq + 1, seq + 2, step1 + 1),
                  f"1 round {i + 1}: both steps were executed (run_seq {seq} -> {seq1} -> {seq2}, step {step1} -> {step2})")

        print("2 two reads while running")
        emu.call("run")
        for i in range(_ROUNDS):
            f1, f2 = _observe(emu)[2], _observe(emu)[2]
            check(f2 > f1, f"2 round {i + 1}: the second read is in a later frame ({f1} -> {f2})")
        emu.call("pause")

        print("3 pause while recording, then mem_write")
        emu.call("run", {"frames": 2})
        emu.call("replay_record_start", {"path": str(tmp / "rec.mzr")})
        for i in range(_ROUNDS):
            emu.call("run")
            emu.call("pause")
            emu.call("mem_write", {"addr": _FREE, "data_hex": f"{i:02X}"})
            check(True, f"3 round {i + 1}: the write after pause was accepted")
        emu.call("replay_record_stop")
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
    emu_test_proc.install(deadline_s=110)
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
