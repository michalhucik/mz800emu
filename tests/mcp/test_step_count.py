#!/usr/bin/env python3
"""E2E test: číslo kroku (``time.step``, ``g_mzarch_main.step_count``) přes MCP pipe.

Číslo kroku je počet průchodů hlavní smyčkou s provedeným krokem CPU
a slouží jako adresa hranice pro krokování zpět. Ověřuje:

  1  ``state_observe`` vrací ``time.step`` a v pauze se nemění,
  2  Step Into zvedne číslo o 1 (i na instrukci HALT a v iteraci LDIR),
     záznam zastavení nese ``start_step`` a ``stop_step``,
  3  ``run(frames)`` číslo zvedne a záznam zastavení sedí se ``state_observe``,
  4  snapshot číslo obnoví (uložit, popojet, načíst),
  5  reset stroje číslo nenuluje,
  6  ``run_until_tstate`` na stejné hranici po načtení snapshotu dá stejné
     číslo kroku jako původní běh (číslo je deterministické).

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

#: Program na 3000h: DI; LD HL,4000h; LD DE,4100h; LD BC,0004h; LDIR; HALT
#: (s DI HALT stojí, každé 4 T jeden krok).
PROG = 0x3000
PROG_HEX = "F3" "210040" "110041" "010400" "EDB0" "76"


def obs(emu):
    t = emu.call("state_observe", {"windows": []})["time"]
    check("step" in t, "state_observe time has step")
    return int(t["step"]), int(t["ticks"])


def last_stop(emu):
    h = emu.call("get_stop_history", {})
    recs = h.get("records") or h.get("history") or []
    return recs[-1] if recs else {}


def run(tmp):
    cfg, ini = _ini(tmp, "proc")
    emu = PipeEmu(_find_exe(), cfg, ini)
    try:
        emu.call("pause")
        s0, _ = obs(emu)
        s0b, _ = obs(emu)
        check(s0 == s0b, f"1 step does not change in pause ({s0})")

        emu.call("mem_write", {"addr": PROG, "data_hex": PROG_HEX})
        emu.call("set_register", {"reg": "PC", "value": PROG})
        prev, _ = obs(emu)
        for i in range(12):  # DI, 3x LD, 4 iterace LDIR, HALT a 3 kroky v HALT
            emu.call("step_into")
            cur, _ = obs(emu)
            check(cur == prev + 1, f"2 Step Into #{i + 1} raises step by 1 ({prev} -> {cur})")
            prev = cur
        rec = last_stop(emu)
        check(rec.get("stop_step") == prev and rec.get("start_step") == prev - 1,
              f"2 stop record has start_step/stop_step ({rec.get('start_step')}, {rec.get('stop_step')})")

        emu.call("set_register", {"reg": "PC", "value": PROG})
        emu.call("run", {"frames": 3})
        cur, _ = obs(emu)
        check(cur > prev, f"3 run(frames) raises step ({prev} -> {cur})")
        rec = last_stop(emu)
        check(rec.get("stop_step") == cur, f"3 stop record stop_step equals state_observe ({rec.get('stop_step')})")

        snap = emu.call("snapshot_save_buffer")
        key = next(k for k in snap if k.endswith("b64"))
        saved, saved_t = obs(emu)
        emu.call("run", {"frames": 2})
        target_t = obs(emu)[1]
        later = obs(emu)[0]
        emu.call("snapshot_load_buffer", {key: snap[key]})
        back, back_t = obs(emu)
        check(back == saved and back_t == saved_t, f"4 snapshot restores step ({later} -> {back}, saved {saved})")

        emu.call("run_until_tstate", {"target_ticks": target_t, "timeout_ms": 10000}, timeout=30)
        again, again_t = obs(emu)
        check(again_t == target_t and again == later,
              f"6 same boundary after load has the same step ({again} vs {later})")

        emu.call("reset")
        emu.call("pause")
        after_reset, _ = obs(emu)
        check(after_reset >= again, f"5 reset does not zero step ({again} -> {after_reset})")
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
