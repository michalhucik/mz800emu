#!/usr/bin/env python3
"""E2E test: checkpointy kroku zpět - rozpočet paměti, ředění, callstack (MCP pipe).

Doplňuje ``test_step_back.py`` (invariant krok vpřed / krok zpět) o to, co
přinesly surové checkpointy:

  1  rozpočet: záznam 20 000 snímků s checkpointy po 50 snímcích, strop
     1000 kusů a 4 MB; paměť checkpointů (``checkpoints.bytes``) nikdy
     nepřekročí ``budget_bytes``, první checkpoint (snímek 0) zůstane,
     nejnovější jsou husté a do minulosti řídnou,
  2  totéž při přehrávání; krok zpět z konce záznamu funguje,
  3  seek do zředěné oblasti a invariant 30 kroků vpřed a zpět tam,
  4  krok zpět přes začátek osy: ``history_begin``, číslo kroku = začátek,
  5  krátký checkpoint: první krok zpět daleko od checkpointu ho pořídí
     (``cost.short_checkpoint``, ``checkpoints.short``), další krok zpět
     dojíždí nejvýš asi 2000 kroků,
  6  callstack: se zapnutým callstackem (INI ``[CALLSTACK] active``) je
     zásobník volání po každém kroku zpět stejný jako při kroku vpřed na
     tutéž hranici a není ``partial`` (program calls).

Proces běží izolovaně (dočasný ``--cfg-dir``/``--work-dir``, vlastní INI,
``--no-save-ini``); zabíjí se jen vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL.
"""

import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
import tt_programs  # noqa: E402
from test_cmt_snapshot import PipeEmu, TestFailure, _find_exe, check  # noqa: E402
from test_step_back import point, step_back  # noqa: E402

#: Délka dlouhého záznamu (snímky) a jeho úseky pro kontrolu paměti.
LONG_FRAMES = 20000
CHUNK = 1000
#: Interval checkpointů, strop kusů a rozpočet (MB).
INTERVAL = 50
COUNT = 1000
BUDGET_MB = 4
#: Hustých checkpointů u polohy (REPLAY_CKPT_DENSE).
DENSE = 16
#: Okno krátkého checkpointu (TIMETRAVEL_SHORT_WINDOW_STEPS).
SHORT_WINDOW = 2000


def ini_file(tmp, name, extra=""):
    """Vlastní INI a cfg adresář pro jeden proces."""
    cfg = tmp / name
    cfg.mkdir()
    ini = cfg / "test.ini"
    # checkpointy .mzr: osa historie (výchozí s debuggerem) vypnutá
    ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n[REPLAY]\nhistory = OFF\n" + extra,
                   encoding="utf-8")
    return cfg, ini


def ckpts(emu):
    """Stav checkpointů z replay_status."""
    return emu.call("replay_status")["checkpoints"]


def check_budget(ck, what):
    check(0 < ck["bytes"] <= ck["budget_bytes"],
          f"{what}: checkpoint memory {ck['bytes']} <= budget {ck['budget_bytes']} ({ck['count']} checkpoints)")


def budget_scenario(emu, tmp):
    rec = tmp / "long.mzr"
    emu.call("pause")
    tt_programs.load(emu, tt_programs.LOOP)
    emu.call("replay_record_start", {"path": str(rec), "hash_interval": 500,
                                     "checkpoint_interval": INTERVAL, "checkpoint_count": COUNT,
                                     "checkpoint_budget_mb": BUDGET_MB})
    ck = ckpts(emu)
    check(ck.get("budget_bytes") == BUDGET_MB * 1024 * 1024, f"1 budget taken from the request ({ck})")
    for done in range(CHUNK, LONG_FRAMES + 1, CHUNK):
        emu.call("run", {"frames": CHUNK}, timeout=300)
        check_budget(ckpts(emu), f"1 recording frame {done}")
    ck = ckpts(emu)
    check(ck["count"] < LONG_FRAMES // INTERVAL, f"1 thinned out ({ck['count']} of {LONG_FRAMES // INTERVAL})")
    check(ck["first_frame"] == 0, "1 the first checkpoint (frame 0) stays")
    st = emu.call("replay_record_stop", timeout=120)
    check(st.get("outcome") == "recorded", "1 recording saved")

    st = emu.call("replay_play", {"path": str(rec), "pause_after_load": True,
                                  "checkpoint_interval": INTERVAL, "checkpoint_count": COUNT,
                                  "checkpoint_budget_mb": BUDGET_MB})
    check(st.get("mode") == "playing", "2 playback loaded")
    begin = int(emu.call("history_info")["history"]["begin_step"])
    for done in range(CHUNK, LONG_FRAMES - CHUNK + 1, CHUNK):
        emu.call("run", {"frames": CHUNK}, timeout=300)
        check_budget(ckpts(emu), f"2 playback frame {done}")
    emu.call("run", {"frames": CHUNK - 100}, timeout=300)
    ck = ckpts(emu)
    check_budget(ck, "2 playback near the end")
    check(ck["first_frame"] == 0, "2 the first checkpoint stays")

    # 2: krok zpět u konce
    before = point(emu)
    emu.call("step_into")
    r = step_back(emu)
    check(r.get("stop_reason") == "step_back" and point(emu) == before, "2 step back near the end of the replay")

    # 3: seek do zředěné oblasti a invariant
    frame = LONG_FRAMES // 4
    st = emu.call("replay_seek", {"frame": frame})
    if "run_seq" in st:
        emu.call("wait_stop", {"timeout_ms": 25000, "run_seq": st["run_seq"]}, timeout=60)
    fwd = []
    for _ in range(30):
        fwd.append(point(emu))
        emu.call("step_into")
    bad = 0
    for i in range(29, -1, -1):
        r = step_back(emu)
        if point(emu) != fwd[i] or r.get("stop_reason") != "step_back":
            bad += 1
    check(bad == 0, f"3 seek to frame {frame} (thinned region): 30 steps back retrace 30 steps forward")

    # 5: krátký checkpoint
    st = emu.call("replay_seek", {"frame": LONG_FRAMES // 2 + INTERVAL // 2})
    if "run_seq" in st:
        emu.call("wait_stop", {"timeout_ms": 25000, "run_seq": st["run_seq"]}, timeout=60)
    emu.call("run", {"frames": 10}, timeout=60)
    r = step_back(emu)
    cost = r.get("cost") or {}
    check(cost.get("short_checkpoint") is True and cost.get("replayed_steps", 0) > SHORT_WINDOW,
          f"5 first step back far from a checkpoint keeps a short one (replayed {cost.get('replayed_steps')})")
    check(ckpts(emu).get("short", 0) >= 1, "5 replay_status counts the short checkpoint")
    r = step_back(emu)
    cost = r.get("cost") or {}
    check(r.get("stop_reason") == "step_back" and 0 < cost.get("replayed_steps", 0) <= SHORT_WINDOW,
          f"5 next step back replays from the short checkpoint ({cost.get('replayed_steps')} steps)")

    # 4: začátek osy
    st = emu.call("replay_seek", {"frame": 0})
    if "run_seq" in st:
        emu.call("wait_stop", {"timeout_ms": 25000, "run_seq": st["run_seq"]}, timeout=60)
    for _ in range(3):
        emu.call("step_into")
    r = step_back(emu, 10)
    check(r.get("stop_reason") == "history_begin" and point(emu)[0] == begin,
          f"4 step back past the start: history_begin at step {begin}")
    emu.call("replay_play_stop")


def frames_of(emu):
    """Rámce zásobníku volání a příznak neúplnosti."""
    cs = emu.call("callstack_get", {"max_depth": 256})
    return cs.get("frames") or [], bool(cs.get("partial"))


def callstack_scenario(emu, tmp):
    rec = tmp / "calls.mzr"
    emu.call("pause")
    tt_programs.load(emu, tt_programs.CALLS)
    emu.call("replay_record_start", {"path": str(rec), "hash_interval": 10,
                                     "checkpoint_interval": 10, "checkpoint_count": 100})
    emu.call("run", {"frames": 40}, timeout=120)
    emu.call("replay_record_stop", timeout=60)
    st = emu.call("replay_play", {"path": str(rec), "pause_after_load": True,
                                  "checkpoint_interval": 10, "checkpoint_count": 100})
    check(st.get("mode") == "playing", "6 playback loaded")
    emu.call("run", {"frames": 25}, timeout=60)
    fwd = []
    for _ in range(60):
        fwd.append(frames_of(emu)[0])
        emu.call("step_into")
    check(any(len(f) >= 2 for f in fwd), "6 the program has nested calls on the shadow stack")
    bad = 0
    for i in range(59, -1, -1):
        step_back(emu)
        got, partial = frames_of(emu)
        if got != fwd[i] or partial:
            bad += 1
            if bad <= 2:
                print(f"    callstack mismatch at step {i}: partial={partial}, got {len(got)} frames, "
                      f"expected {len(fwd[i])}")
    check(bad == 0, "6 call stack after each step back equals the forward one, not partial")
    emu.call("replay_play_stop")


def main():
    emu_test_proc.install(deadline_s=850)
    with tempfile.TemporaryDirectory() as d:
        tmp = Path(d)
        exe = _find_exe()
        try:
            cfg, ini = ini_file(tmp, "budget")
            emu = PipeEmu(exe, cfg, ini)
            try:
                emu.call("set_speed", {"mode": "max"})
                budget_scenario(emu, tmp)
            finally:
                emu.close()
            cfg, ini = ini_file(tmp, "calls", "[CALLSTACK]\nactive = 1\n")
            emu = PipeEmu(exe, cfg, ini)
            try:
                emu.call("set_speed", {"mode": "max"})
                callstack_scenario(emu, tmp)
            finally:
                emu.close()
        except TestFailure as e:
            print(f"FAIL: {e}")
            return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
