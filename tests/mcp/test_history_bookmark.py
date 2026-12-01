#!/usr/bin/env python3
"""E2E test: poloha řádku historie instrukcí, záložky a history_back (MCP pipe, E6).

Osa historie běží (INI `[REPLAY] history = ALWAYS`), historie instrukcí
vždy (`[DEBUGGER] cpuhist_mode = ALWAYS`). Ověřuje:

  1  řádek `history_get` nese `step` a `t`: krok zpět o (aktuální krok -
     `step`) přistane na téže instrukci (PC = `addr`, čas = `t`, registry
     = `regs` řádku),
  3  záložka: `set`, odjet vpřed, `goto` zpět (otisk shodný); druhá
     záložka později, `goto` na první a pak dopředu na druhou; `list` hlásí
     obě platné; po tvrdém řezu (reset) jsou neplatné a `goto` se odmítne,
  4  `history_back` po dvou `reverse_continue` vrátí postupně obě výchozí
     polohy, pak `no_previous`.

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
from test_step_back_over import pc, start, state  # noqa: E402


def bm(emu, action, name=None):
    data = {"action": action, "timeout_ms": 20000}
    if name:
        data["name"] = name
    return emu.call("history_bookmark", data, timeout=40)


def scenarios(emu):
    start(emu, tt_programs.LOOP)
    emu.call("run", {"frames": 1}, timeout=60)
    emu.call("pause")
    for _ in range(20):
        emu.call("step_into")

    # 1: řádek historie instrukcí
    now = state(emu)[0]
    h = emu.call("history_get")
    rows = [e for e in h["entries"] if e.get("step") and now - 10 <= e["step"] < now - 3]
    check(len(rows) >= 3, f"1 history rows carry steps near now ({len(rows)})")
    row = min(rows, key=lambda e: e["step"])
    r = emu.call("step_back", {"count": now - row["step"], "timeout_ms": 20000}, timeout=40)
    t = emu.call("state_observe", {"windows": []})["time"]
    regs = emu.call("get_registers")
    check(r.get("stop_reason") == "step_back" and int(t["step"]) == row["step"] and int(t["ticks"]) == row["t"]
          and pc(emu) == row["addr"],
          f"1 a step back to the row lands on its instruction (step {t['step']} vs {row['step']}, "
          f"t {t['ticks']} vs {row['t']}, PC {pc(emu):#06x} vs {row['addr']:#06x})")
    check(f"{int(regs['AF']):04X}" == row["regs"]["af"] and f"{int(regs['HL']):04X}" == row["regs"]["hl"]
          and f"{int(regs['SP']):04X}" == row["regs"]["sp"],
          f"1 registers equal the row ({row['regs']})")

    # 3: záložky
    a = state(emu)
    r = bm(emu, "set", "first")
    check(any(b["name"] == "first" and b["valid"] for b in r["bookmarks"]), f"3 bookmark set ({r})")
    for _ in range(30):
        emu.call("step_into")
    b_state = state(emu)
    bm(emu, "set", "second")
    r = bm(emu, "goto", "first")
    check(r.get("done") and r.get("mode") == "goto" and state(emu) == a, "3 goto lands on the first bookmark")
    r = bm(emu, "goto", "second")
    check(r.get("done") and state(emu) == b_state, "3 goto forward lands on the second bookmark")
    r = bm(emu, "list")
    check(len(r["bookmarks"]) == 2 and all(b["valid"] for b in r["bookmarks"]), f"3 list ({r})")

    # 4: history_back
    bp = emu.call("bp_create_with_init", {"fields": ["type", "addr"], "type": "PC_EXEC", "addr": 0x3006})["id"]
    x = state(emu)
    emu.call("reverse_continue", {"timeout_ms": 20000}, timeout=40)
    y = state(emu)
    emu.call("reverse_continue", {"timeout_ms": 20000}, timeout=40)
    check(state(emu)[0] < y[0] < x[0], "4 two reverse_continue moved back")
    r = emu.call("history_back", {"timeout_ms": 20000}, timeout=40)
    check(r.get("mode") == "back" and state(emu) == y, f"4 history_back returns to the position before ({r.get('stop_reason')})")
    r = emu.call("history_back", {"timeout_ms": 20000}, timeout=40)
    check(state(emu) == x, "4 history_back again returns to the starting position")
    emu.call("bp_remove", {"id": bp})
    depth = bm(emu, "list").get("back_depth")
    for _ in range(depth or 0):
        emu.call("history_back", {"timeout_ms": 20000}, timeout=40)
    r = emu.call("history_back", {"timeout_ms": 20000}, timeout=40)
    check(r.get("stop_reason") == "no_previous" and r.get("moved") is False, f"4 empty stack: no_previous ({r.get('stop_reason')})")

    # 3: tvrdý řez zneplatní záložky
    if emu.call("history_info")["history"].get("past"):
        emu.call("history_config", {"truncate_here": True})
    emu.call("reset")
    r = bm(emu, "list")
    check(r["bookmarks"] and not any(b["valid"] for b in r["bookmarks"]), f"3 after a reset the bookmarks are invalid ({r})")
    try:
        bm(emu, "goto", "first")
        raise TestFailure("3 goto on an invalid bookmark was accepted")
    except TestFailure as e:
        check("no longer in the history" in str(e), f"3 goto on an invalid bookmark is refused ({e})")


def main():
    emu_test_proc.install(deadline_s=850)
    with tempfile.TemporaryDirectory() as d:
        tmp = Path(d)
        cfg = tmp / "cfg"
        cfg.mkdir()
        ini = cfg / "test.ini"
        ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n[REPLAY]\nhistory = ALWAYS\n"
                       "[DEBUGGER]\ncpuhist_mode = ALWAYS\n", encoding="utf-8")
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
