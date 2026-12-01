#!/usr/bin/env python3
"""E2E test: zpětný Step Over, Step Out a Run to Cursor nad osou historie (MCP pipe).

Osa historie běží (INI `[REPLAY] history = ALWAYS`). Stav se srovnává
číslem kroku, časem, PC a otiskem stroje bez části `periph` (ta nese
`instruction_addr` podle místa vzniku pauzy). Ověřuje:

  1  zrcadlo Step Over: z hranice na CALL, CALL cc, LDIR a DJNZ dopředný
     `step_over` a pak `step_back(mode="over")` skončí na výchozí hranici
     (programy calls a block),
  2  `over` z hranice, která není za voláním ani řadou: totéž co krok zpět
     (příznak `plain_step`),
  3  rekurze: `over` za návratem z hloubky 3 skončí na volání v hloubce 2,
  4  přerušení: `over` hned za RETI skončí na instrukci, po které se
     přerušení přijalo (příznak `skipped_interrupt`),
  5  `out` z hloubky 2 dvakrát po sobě (vždy volání o úroveň výš); `out`
     nad nejvyšší úrovní nic nenajde a stroj zůstane (`tt_timeout` nebo
     `history_begin`); `out` z obsluhy přerušení skončí na přerušené
     instrukci,
  6  stack_tricks (PUSH + RET jako skok, POP návratové adresy + JP,
     přepnutí SP): příkazy skončí bez chyby s očekávaným výsledkem,
  7  `run_back_to`: poslední průchod adresou; adresa, kudy program nešel:
     stroj zůstane (`tt_timeout` nebo `history_begin`),
  8  mez: `over` za voláním vzdáleným asi 24 snímků s `max_frames` = 2
     spadne na krok zpět (`fallback_step`); `out` uvnitř té rutiny
     s `max_frames` = 2 vrátí `tt_timeout` a stroj zůstane.

Proces běží izolovaně (dočasný `--cfg-dir`/`--work-dir`, vlastní INI,
`--no-save-ini`); zabíjí se jen vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL.
"""

import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
import tt_programs  # noqa: E402
from test_cmt_snapshot import PipeEmu, TestFailure, _find_exe, check  # noqa: E402

#: 3000h: LD SP,5000h; LD B,3; CALL 3100h; JR $.
#: 3100h: DEC B; JR Z,3106h; CALL 3100h; RET (rekurze do hloubky 3).
RECUR = {
    "name": "recur",
    "blocks": [(0x3000, "310050" "0603" "CD0031" "18FE"),
               (0x3100, "05" "2803" "CD0031" "C9")],
    "pc": 0x3000,
}

#: 3000h: LD SP,5000h; LD HL,3010h; PUSH HL; RET (skok na 3010h).
#: 3010h: CALL 3100h; NOP; LD SP,6000h; CALL 3200h; JR $.
#: 3100h: POP HL; JP (HL) (návrat bez RET).  3200h: NOP; RET.
STACK_TRICKS = {
    "name": "stack_tricks",
    "blocks": [(0x3000, "310050" "211030" "E5" "C9"),
               (0x3010, "CD0031" "00" "310060" "CD0032" "18FE"),
               (0x3100, "E1" "E9"),
               (0x3200, "00" "C9")],
    "pc": 0x3000,
}

#: 3000h: LD SP,5000h; CALL 3100h; NOP; JR $.
#: 3100h: LD BC,0; DEC BC; LD A,B; OR C; JR NZ,3103h; RET (65536 průchodů, asi 24 snímků).
LONG = {
    "name": "long",
    "blocks": [(0x3000, "310050" "CD0031" "00" "18FE"),
               (0x3100, "010000" "0B" "78" "B1" "20FB" "C9")],
    "pc": 0x3000,
}


def ini_file(tmp):
    cfg = tmp / "cfg"
    cfg.mkdir()
    ini = cfg / "test.ini"
    ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n[REPLAY]\nhistory = ALWAYS\n", encoding="utf-8")
    return cfg, ini


def state(emu):
    """(krok, čas, PC, otisk bez periph)."""
    t = emu.call("state_observe", {"windows": []})["time"]
    pc = int(emu.call("get_registers")["PC"])
    parts = emu.call("machine_hash", {})["parts"]
    return int(t["step"]), int(t["ticks"]), pc, tuple(sorted((k, v) for k, v in parts.items() if k != "periph"))


def pc(emu):
    return int(emu.call("get_registers")["PC"])


def step_to(emu, addr, limit=2000):
    """Step Into, dokud PC != addr (nejvýš limit kroků)."""
    for _ in range(limit):
        if pc(emu) == addr:
            return
        emu.call("step_into")
    raise TestFailure(f"PC {addr:#06x} not reached")


def run_until(emu, addr):
    """Běh na adresu (run_until_addr) a počkat na zastavení."""
    r = emu.call("run_until_addr", {"addr": addr, "timeout_ms": 20000}, timeout=40)
    if r.get("running") or r.get("completed") is False:
        emu.call("wait_stop", {"run_seq": r["run_seq"], "timeout_ms": 20000}, timeout=40)
    check(pc(emu) == addr, f"run until {addr:#06x}")


def over_fwd(emu):
    """Dopředný Step Over a počkat na zastavení."""
    r = emu.call("step_over")
    if r.get("running"):
        emu.call("wait_stop", {"run_seq": r["run_seq"], "timeout_ms": 20000}, timeout=40)


def back(emu, mode, **kw):
    data = {"mode": mode, "timeout_ms": 20000}
    data.update(kw)
    r = emu.call("step_back", data, timeout=40)
    check(r.get("done") is True, f"step_back {mode} finished")
    return r


def start(emu, prog):
    emu.call("pause")
    if emu.call("history_info")["history"].get("past"):
        emu.call("history_config", {"truncate_here": True})   # převzít řízení v minulosti
    tt_programs.load(emu, prog)
    emu.call("run", {"frames": 1}, timeout=60)   # hranice snímku: osa začíná živě
    emu.call("pause")
    tt_programs.load(emu, prog)                   # znovu od začátku (řez, nová osa)


def mirror(emu, at, what):
    """Bod 1: z hranice na instrukci `at` over vpřed a zpět."""
    step_to(emu, at)
    a = state(emu)
    over_fwd(emu)
    check(state(emu)[0] > a[0], f"1 {what}: forward step over moved")
    r = back(emu, "over")
    b = state(emu)
    check(b == a and r.get("stop_reason") == "step_back",
          f"1 {what}: step back over returns to the instruction ({r.get('flags')}, {r.get('cost')})")


def scenarios(emu):
    # 1: CALL, CALL NZ (calls), LDIR, DJNZ (block)
    start(emu, tt_programs.CALLS)
    mirror(emu, 0x3003, "CALL")
    mirror(emu, 0x3101, "nested CALL")
    mirror(emu, 0x3006, "CALL NZ")
    start(emu, tt_programs.BLOCK)
    mirror(emu, 0x3009, "LDIR")
    mirror(emu, 0x300D, "DJNZ $")

    # 2: over bez volání = krok zpět
    start(emu, tt_programs.LOOP)
    for _ in range(5):
        emu.call("step_into")
    emu.call("step_into")
    after = state(emu)
    r = back(emu, "over")
    emu.call("step_into")
    check(state(emu) == after and "plain_step" in r.get("flags", []),
          f"2 over without a call is one step back ({r.get('flags')})")

    # 3: rekurze
    start(emu, RECUR)
    calls = []
    for _ in range(200):
        if pc(emu) == 0x3103:
            calls.append(state(emu))
        if pc(emu) == 0x3106:
            break
        emu.call("step_into")
    emu.call("step_into")                       # RET z hloubky 3
    check(pc(emu) == 0x3106 and len(calls) == 2, f"3 recursion reached the return ({len(calls)} calls)")
    r = back(emu, "over")
    check(state(emu) == calls[1] and "over_call" in r.get("flags", []),
          "3 over after a return from depth 3 lands on the call in depth 2")

    # 4 a 5 (přerušení): halt_im2
    start(emu, tt_programs.HALT_IM2)
    run_until(emu, 0x3434)                      # první instrukce obsluhy
    back(emu, "into")
    before_int = state(emu)                     # instrukce, po které se přerušení přijalo
    emu.call("step_into")
    check(pc(emu) == 0x3434, "4 the interrupt routine was entered")
    emu.call("step_into")                       # INC D -> RETI
    r = back(emu, "out")
    check(state(emu) == before_int and "skipped_interrupt" in r.get("flags", []),
          f"5 out of an interrupt routine lands on the interrupted instruction ({r.get('flags')})")
    step_to(emu, 0x3435)
    emu.call("step_into")                       # RETI
    r = back(emu, "over")
    check(state(emu) == before_int and "skipped_interrupt" in r.get("flags", []),
          f"4 over after RETI lands on the interrupted instruction ({r.get('flags')})")

    # 5: out po úrovních (calls: 3000 -> 3100 -> 3200)
    start(emu, tt_programs.CALLS)
    step_to(emu, 0x3003)
    c1 = state(emu)
    step_to(emu, 0x3101)
    c2 = state(emu)
    step_to(emu, 0x3201)
    r = back(emu, "out")
    check(state(emu) == c2, f"5 out from depth 2 lands on the call in depth 1 ({r.get('stop_reason')})")
    r = back(emu, "out")
    check(state(emu) == c1, f"5 out again lands on the call at the top ({r.get('stop_reason')})")
    r = back(emu, "out", max_frames=5)
    check(state(emu) == c1 and r.get("stop_reason") in ("tt_timeout", "history_begin") and not r.get("moved"),
          f"5 out above the top level stays ({r.get('stop_reason')})")

    # 6: stack_tricks
    start(emu, STACK_TRICKS)
    step_to(emu, 0x3010)                        # po PUSH + RET
    s0 = state(emu)
    r = back(emu, "over")
    check(r.get("stop_reason") == "step_back" and "plain_step" in r.get("flags", []),
          f"6 over after PUSH + RET is one step back ({r.get('flags')})")
    step_to(emu, 0x3013)                        # NOP po návratu přes POP + JP
    r = back(emu, "over")
    check(r.get("stop_reason") == "step_back" and "plain_step" in r.get("flags", []),
          f"6 over after POP + JP (HL) is one step back ({r.get('flags')})")
    step_to(emu, 0x3200)                        # po přepnutí SP a CALL
    call_at = None
    r = back(emu, "out")
    call_at = state(emu)
    check(call_at[2] == 0x3017 and r.get("stop_reason") == "step_back",
          f"6 out after switching SP lands on the call ({call_at[2]:#06x})")
    del s0

    # 7: run_back_to
    start(emu, tt_programs.LOOP)
    last = None
    for _ in range(40):
        if pc(emu) == 0x3006:
            last = state(emu)
        emu.call("step_into")
    r = emu.call("run_back_to", {"addr": 0x3006, "timeout_ms": 20000}, timeout=40)
    check(r.get("done") and state(emu) == last, "7 run_back_to lands on the last pass of the address")
    here = state(emu)
    r = emu.call("run_back_to", {"addr": 0x7777, "timeout_ms": 20000, "max_frames": 5}, timeout=40)
    check(r.get("stop_reason") in ("tt_timeout", "history_begin") and not r.get("moved") and state(emu) == here,
          f"7 run_back_to an address never passed stays ({r.get('stop_reason')})")

    # 8: mez
    emu.call("history_config", {"interval": 1})  # checkpoint každý snímek: úseky po snímku
    start(emu, LONG)
    step_to(emu, 0x3003)
    call_long = state(emu)
    run_until(emu, 0x3108)
    inside = state(emu)
    check(inside[2] == 0x3108, "8 inside the long routine (RET)")
    r = back(emu, "out", max_frames=2)
    check(r.get("stop_reason") == "tt_timeout" and state(emu) == inside,
          f"8 out with max_frames 2 times out and stays ({r.get('stop_reason')}, {r.get('cost')})")
    emu.call("step_into")                       # RET
    ret_done = state(emu)
    r = back(emu, "over", max_frames=2)
    check("fallback_step" in r.get("flags", []) and state(emu)[0] == ret_done[0] - 1,
          f"8 over with max_frames 2 falls back to one step ({r.get('flags')})")
    emu.call("step_into")                       # znovu přes RET
    r = back(emu, "over")
    check(state(emu) == call_long and "over_call" in r.get("flags", []) and r["cost"]["passes"] > 2,
          f"8 over without the limit finds the call over many segments ({r.get('cost')})")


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
