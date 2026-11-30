#!/usr/bin/env python3
"""E2E test: uložení a načtení snapshotu nezmění stav stroje (MCP pipe).

Načtení snapshotu musí vrátit přesně stav z okamžiku uložení, i když je to
první načtení v procesu. Ověřuje se otiskem stroje (``machine_hash``, po
částech) před uložením a hned po načtení, a to:

  1  hned po startu (stav po resetu),
  2  po krátkém běhu programu v RAM,
  3  uprostřed snímku (pauza po ``run_until_tstate``),
  4  po druhém načtení téhož snapshotu.

Regrese (krokování zpět, série step-back E0, nález N-PSG): uložení zapisuje
posuvný registr šumu u všech kanálů PSG, za běhu měly tónové kanály 0
a načtení ho přepsalo na výchozí stav šumu, takže se po prvním načtení
změnila část ``periph`` otisku.

Proces běží izolovaně (dočasný ``--cfg-dir``/``--work-dir``, vlastní INI,
``--no-save-ini``); zabíjí se jen vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL.
"""

import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_cmt_snapshot import PipeEmu, TestFailure, _find_exe, check  # noqa: E402
from test_replay import _ini  # noqa: E402

#: Program: DI; INC A; JR -3 (smyčka).
PROG = 0x3000
PROG_HEX = "F3" "3C" "18FD"


def parts(emu):
    """Části otisku stroje v pauze."""
    d = emu.call("machine_hash", {})
    check(d.get("stable") is True, "machine_hash in pause is stable")
    return d["parts"]


def roundtrip(emu, label):
    """Uloží snapshot, načte ho a porovná otisk před uložením a po načtení."""
    before = parts(emu)
    snap = emu.call("snapshot_save_buffer")
    key = next(k for k in snap if k.endswith("b64"))
    emu.call("snapshot_load_buffer", {key: snap[key]})
    after = parts(emu)
    diff = sorted(k for k in before if before[k] != after.get(k))
    check(not diff, f"{label}: state after load equals state at save (differing parts: {diff or '-'})")
    return snap[key], key


def run(tmp):
    cfg, ini = _ini(tmp, "proc")
    emu = PipeEmu(_find_exe(), cfg, ini)
    try:
        emu.call("pause")
        roundtrip(emu, "1 after start")
        emu.call("mem_write", {"addr": PROG, "data_hex": PROG_HEX})
        emu.call("set_register", {"reg": "PC", "value": PROG})
        emu.call("run", {"frames": 5})
        roundtrip(emu, "2 after a short run")
        t = int(emu.call("state_observe", {"windows": []})["time"]["ticks"])
        emu.call("run_until_tstate", {"target_ticks": t + 123457, "timeout_ms": 10000}, timeout=30)
        data, key = roundtrip(emu, "3 in the middle of a frame")
        before = parts(emu)
        emu.call("snapshot_load_buffer", {key: data})
        after = parts(emu)
        check(before == after, "4 second load of the same snapshot gives the same state")
    finally:
        emu.close()


def main():
    emu_test_proc.install(deadline_s=150)
    with tempfile.TemporaryDirectory() as d:
        try:
            run(Path(d))
        except TestFailure as e:
            print(f"FAIL: {e}")
            return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
