#!/usr/bin/env python3
"""E2E test: běh zpět k zásahu breakpointu (reverse_continue) nad osou historie (MCP pipe).

Osa historie běží (INI `[REPLAY] history = ALWAYS`). Stav se srovnává
číslem kroku, časem, PC a otiskem stroje bez části `periph` (ta nese
`instruction_addr` podle místa vzniku pauzy). Ověřuje:

  1  PC breakpoint v těle smyčky: běh vpřed zastaví šestkrát, pětkrát
     `reverse_continue` přistane na pěti předchozích zásazích (stejný
     stav jako při běhu vpřed, krok klesá),
  2  zrcadlo: stav po běhu zpět = stav zásahu při běhu vpřed (otisk),
  3  zásah ve výchozím bodě se nepočítá (běh zpět začíná na adrese
     breakpointu a pohne se),
  4  podmíněný breakpoint: přistání jen na zásazích, kde podmínka platila,
  5  MEM_W watchpoint: přistání před zapisující instrukcí, `hit` nese
     starou a novou hodnotu a PC instrukce; krok vpřed zápis provede
     a skončí ve stavu, kde zastavil běh vpřed,
  6  bez vedlejších efektů: `hits`, proměnná z akce `$cnt += 1` beze
     změny, žádná událost `breakpoint_hit`,
  7  zásah přesně na hranici checkpointu (interval 1, podmínka na
     `FrameCycle`) se neztratí,
  8  bez zásahu: s mezí `tt_timeout` (stroj zůstane, `complete` false),
     bez meze `history_begin` (stroj na začátku osy).

Proces běží izolovaně (dočasný `--cfg-dir`/`--work-dir`, vlastní INI,
`--no-save-ini`); zabíjí se jen vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL.
"""

import base64
import sys
import tempfile
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
import tt_programs  # noqa: E402
from test_cmt_snapshot import PipeEmu, TestFailure, _find_exe, check  # noqa: E402
from test_step_back_over import ini_file, pc, start, state  # noqa: E402


def bp_new(emu, **kw):
    """Založí breakpoint s položkami `kw` a vrátí jeho id."""
    data = {"fields": list(kw.keys())}
    data.update(kw)
    r = emu.call("bp_create_with_init", data)
    check(r.get("created") is True, f"breakpoint created ({kw})")
    return r["id"]


def peek(emu, addr):
    """Bajt paměti CPU (mem_read)."""
    return base64.b64decode(emu.call("mem_read", {"addr": addr, "len": 1})["data_b64"])[0]


def hits(emu, bp_id):
    for b in emu.call("bp_list").get("breakpoints") or []:
        if b.get("id") == bp_id:
            return b.get("hits")
    raise TestFailure(f"breakpoint {bp_id} not in bp_list")


def cont(emu):
    """Běh vpřed do zastavení breakpointem."""
    r = emu.call("run")
    data = {"timeout_ms": 20000}
    if r.get("run_seq"):
        data["run_seq"] = r["run_seq"]
    emu.call("wait_stop", data, timeout=40)


def rc(emu, **kw):
    data = {"timeout_ms": 20000}
    data.update(kw)
    r = emu.call("reverse_continue", data, timeout=40)
    check(r.get("done") is True, "reverse_continue finished")
    return r


def clear_bps(emu):
    for b in emu.call("bp_list").get("breakpoints") or []:
        emu.call("bp_remove", {"id": b["id"]})


def scenarios(emu):
    # 1, 2, 3: PC breakpoint ve smyčce loop (INC (HL) na 3006h)
    start(emu, tt_programs.LOOP)
    b = bp_new(emu, type="PC_EXEC", addr=0x3006)
    fwd = []
    for _ in range(6):
        cont(emu)
        check(pc(emu) == 0x3006, "1 forward run stops at the breakpoint")
        fwd.append(state(emu))
    for i in range(4, -1, -1):
        r = rc(emu)
        h = r.get("hit") or {}
        check(r.get("stop_reason") == "breakpoint" and r.get("reverse") is True and h.get("bp_id") == b,
              f"1 reverse_continue hits the breakpoint ({r.get('stop_reason')}, {h})")
        check(state(emu) == fwd[i], f"2 landing {i} equals the forward hit (step {state(emu)[0]} vs {fwd[i][0]})")
        check(h.get("step") == fwd[i][0] and h.get("t") == fwd[i][1], f"1 hit step and time ({h})")
    check(hits(emu, b) == 6, "6 hits unchanged by running backwards")
    clear_bps(emu)

    # 4: podmíněný breakpoint (každá čtvrtá hodnota A)
    start(emu, tt_programs.LOOP)
    b = bp_new(emu, type="PC_EXEC", addr=0x3006, expr="(A & 3) == 0")
    fwd = []
    for _ in range(3):
        cont(emu)
        fwd.append(state(emu))
    for i in (1, 0):
        rc(emu)
        a = int(emu.call("get_registers")["AF"]) >> 8
        check(state(emu) == fwd[i] and (a & 3) == 0, f"4 conditional breakpoint lands only where it held (A={a:#x})")
    clear_bps(emu)

    # 5: MEM_W watchpoint na 4005h
    start(emu, tt_programs.LOOP)
    b = bp_new(emu, type="MEM_W", addr=0x4005)
    cont(emu)
    cont(emu)
    w2 = state(emu)
    val = peek(emu, 0x4005)
    r = rc(emu)
    h = r.get("hit") or {}
    regs = emu.call("get_registers")
    before = peek(emu, 0x4005)
    check(pc(emu) == 0x3006 and int(regs["HL"]) == 0x4005,
          f"5 watchpoint lands before the writing instruction (PC {pc(emu):#06x})")
    check(h.get("type") == "MEM_W" and h.get("addr") == 0x4005 and h.get("pc") == 0x3006
          and h.get("value_before") == before and h.get("value_after") == val,
          f"5 hit carries old and new value and the writer ({h}, before {before:#x}, after {val:#x})")
    emu.call("step_into")
    after = peek(emu, 0x4005)
    check(after == val and state(emu) == w2, "5 a step forward performs the write and reaches the forward stop")
    clear_bps(emu)

    # 6: bez vedlejších efektů (akce s proměnnou, continue)
    start(emu, tt_programs.LOOP)
    act = bp_new(emu, type="PC_EXEC", addr=0x3007, action="$cnt += 1\ncontinue")
    stop = bp_new(emu, type="PC_EXEC", addr=0x300A)
    cont(emu)
    emu.call("event_subscribe", {"topics": ["breakpoint_hit"]})
    emu.call("event_poll", {"timeout_ms": 0, "max_events": 100})
    cnt0 = emu.call("get_vars").get("vars", {})
    h0 = (hits(emu, act), hits(emu, stop))
    r = rc(emu)
    check((r.get("hit") or {}).get("bp_id") == act and pc(emu) == 0x3007,
          f"6 reverse_continue lands on the last hit of the continuing breakpoint ({r.get('hit')})")
    time.sleep(0.3)
    ev = [e.get("topic") for e in emu.call("event_poll", {"timeout_ms": 0, "max_events": 100}).get("events") or []]
    check("breakpoint_hit" not in ev, f"6 no breakpoint_hit event ({ev})")
    check(emu.call("get_vars").get("vars", {}) == cnt0, "6 user variables unchanged (action not run)")
    check((hits(emu, act), hits(emu, stop)) == h0, f"6 hits unchanged ({h0})")
    clear_bps(emu)

    # 8: mez
    b = bp_new(emu, type="PC_EXEC", addr=0x7777)
    emu.call("run", {"frames": 5}, timeout=60)  # osa delší než mez
    emu.call("pause")
    here = state(emu)
    r = rc(emu, max_frames=2)
    check(r.get("stop_reason") in ("tt_timeout", "history_begin") and not r.get("moved") and state(emu) == here,
          f"8 no hit within max_frames: the machine stays ({r.get('stop_reason')})")
    if r.get("stop_reason") == "tt_timeout":
        check(r.get("complete") is False and "limit" in r.get("flags", []), "8 complete false and flag limit")
    r = rc(emu)
    check(r.get("stop_reason") == "history_begin" and r.get("found") is False and r.get("complete") is True,
          f"8 no hit without a limit: history_begin ({r.get('stop_reason')})")
    check(r.get("moved") is True and state(emu)[0] < here[0], "8 the machine is at the start of the history")
    clear_bps(emu)

    # 7: zásah na hranici checkpointu (interval 1)
    emu.call("history_config", {"interval": 1})
    start(emu, tt_programs.LOOP)
    emu.call("run", {"frames": 2}, timeout=60)
    emu.call("pause")
    cp = state(emu)
    t = emu.call("state_observe", {"windows": []})["time"]
    frame = int(t["frame"]) if "frame" in t else None
    check(frame is not None, f"7 state_observe gives the frame ({t})")
    emu.call("run", {"frames": 1}, timeout=60)
    emu.call("pause")
    b = bp_new(emu, type="PC_EXEC", addr=cp[2], expr=f"Frame == {frame} && FrameCycle < 120")
    r = rc(emu)
    check(r.get("stop_reason") == "breakpoint" and state(emu) == cp,
          f"7 a hit on the checkpoint boundary is found ({r.get('stop_reason')}, step {state(emu)[0]} vs {cp[0]})")
    clear_bps(emu)


def main():
    emu_test_proc.install(deadline_s=850)
    with tempfile.TemporaryDirectory() as d:
        tmp = Path(d)
        cfg, ini = ini_file(tmp)
        emu = PipeEmu(_find_exe(), cfg, ini)
        try:
            emu.call("set_speed", {"mode": "max"})
            scenarios(emu)
        except TestFailure as e:
            print(f"FAIL: {e}")
            return 1
        finally:
            emu.close()
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
