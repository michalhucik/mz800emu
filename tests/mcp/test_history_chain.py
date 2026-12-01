#!/usr/bin/env python3
"""E2E test: řetěz os historie - krok zpět přes zásah v pauze (MCP pipe, E3b).

Zápis do paměti nebo registru v pauze mimo hranici snímku je měkký řez:
osa se zmrazí a nová začne hned za ní. Čísla kroků jsou spojitá, krok S
(zásah) patří novější ose. Program loop (tt_programs.LOOP), zápis na
5000h, kam program nesahá. Ověřuje:

  1  50 kroků vpřed po zápisu, 50 zpět = stav po zápisu; 51. krok zpět
     přejde hranici (`crossed_boundary`) na krok S - 1 starší osy (stav
     před zápisem, 5000h má starou hodnotu); 9 dalších pokračuje ve starší
     ose; 60 kroků vpřed skončí ve výchozím stavu (krok na S přejde na
     novější osu, zápis se zopakuje); `step_back(count=60)` naráz totéž,
  3  zásah v minulosti (zápis registru po 20 krocích zpět) zkrátí osu,
     minulost před ním zůstane: 20 kroků vpřed, 40 zpět přistane na stavu
     z první cesty,
  5  invariant napříč třemi měkkými hranicemi (krok zpět až před první
     zápis a zpět vpřed na konec),
  7  run_until_addr ze starší osy přejde hranici a zastaví na adrese,
     Continue (run(frames=1)) přejde zbylé dvě hranice bez zastavení:
     zápisy platí, novější osy zůstaly,
  4  tvrdý řez (reset) zahodí řetěz: zůstane jedna osa,
  6  rozpočet 4 MB a deset měkkých řezů: nejstarší osy mizí celé.

Proces běží izolovaně (dočasný `--cfg-dir`/`--work-dir`, vlastní INI,
`--no-save-ini`); zabíjí se jen vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL.
"""

import base64
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
import tt_programs  # noqa: E402
from test_cmt_snapshot import PipeEmu, TestFailure, _find_exe, check  # noqa: E402
from test_step_back_over import ini_file, pc, start, state  # noqa: E402

CELL = 0x5000


def peek(emu, addr=CELL):
    return base64.b64decode(emu.call("mem_read", {"addr": addr, "len": 1})["data_b64"])[0]


def poke(emu, value, addr=CELL):
    emu.call("mem_write", {"addr": addr, "data_hex": f"{value:02X}", "on_history_change": "truncate"})


def back(emu, count=1):
    r = emu.call("step_back", {"count": count, "timeout_ms": 20000}, timeout=40)
    check(r.get("done") is True and r.get("stop_reason") == "step_back", f"step_back {count} ({r.get('stop_reason')})")
    return r


def fwd(emu, n):
    for _ in range(n):
        emu.call("step_into")


def hist(emu):
    return emu.call("history_info")["history"]


def scenarios(emu):
    start(emu, tt_programs.LOOP)
    poke(emu, 0x11)
    emu.call("run", {"frames": 1}, timeout=60)  # hranice snímku, osa bez zásahu
    emu.call("pause")
    fwd(emu, 7)                                 # mimo hranici snímku
    pre = []
    for _ in range(30):
        pre.append(state(emu))
        emu.call("step_into")
    s_step = state(emu)[0]

    # 1: zápis v pauze, 50 vpřed, zpět přes hranici a znovu vpřed
    poke(emu, 0x55)
    after = state(emu)
    check(after[0] == s_step, "1 a write in pause keeps the step number")
    h = hist(emu)
    check(len(h.get("axes") or []) == 2 and h["axes"][0].get("boundary_after") == "state_changed",
          f"1 the write made a soft boundary ({h.get('axes')})")
    path = []
    for _ in range(50):
        emu.call("step_into")
        path.append(state(emu))
    end = path[-1]
    back(emu, 50)
    check(state(emu) == after, "1 50 steps back land right after the write")
    r = back(emu)
    check("crossed_boundary" in r.get("flags", []) and state(emu) == pre[-1] and peek(emu) == 0x11,
          f"1 the 51st step back crosses to the step before the write ({r.get('flags')}, cell {peek(emu):#x})")
    back(emu, 9)
    check(state(emu) == pre[-10], "1 nine more steps continue in the older axis")
    fwd(emu, 9)
    check(state(emu) == pre[-1], "1 forward to the step before the write")
    emu.call("step_into")
    check(state(emu) == after and peek(emu) == 0x55, "1 the step onto the boundary crosses: the write is back")
    fwd(emu, 50)
    check(state(emu) == end, "1 60 steps forward end in the starting state")
    r = back(emu, 60)
    check(state(emu) == pre[-10] and "crossed_boundary" in r.get("flags", []), "1 step_back(count=60) at once")
    fwd(emu, 60)
    check(state(emu) == end, "1 forward again after the 60-step jump")

    # 3: zásah v minulosti
    back(emu, 20)
    s30 = state(emu)
    check(s30 == path[29], "3 20 steps back")
    regs = emu.call("get_registers")
    emu.call("set_register", {"reg": "BC", "value": (int(regs["BC"]) ^ 0x0100) & 0xFFFF,
                                 "on_history_change": "truncate"})
    h = hist(emu)
    check(len(h.get("axes") or []) == 3 and not h.get("past"),
          f"3 the register write in the past cut the future, kept the past ({len(h.get('axes') or [])} axes)")
    fwd(emu, 20)
    r = back(emu, 40)
    check(state(emu) == path[9] and "crossed_boundary" in r.get("flags", []),
          "3 40 steps back land on the state of the first walk (before the register write)")

    # 5: tři měkké hranice
    fwd(emu, 40)
    top = state(emu)
    poke(emu, 0x77)
    fwd(emu, 15)
    top2 = state(emu)
    h = hist(emu)
    n_axes = len(h.get("axes") or [])
    check(n_axes == 4, f"5 four axes, three soft boundaries ({n_axes})")
    steps = top2[0] - pre[0][0]
    back(emu, steps)
    check(state(emu) == pre[0], "5 back across three boundaries to the first recorded state")
    fwd(emu, steps)
    check(state(emu) == top2 and peek(emu) == 0x77, "5 forward across three boundaries to the end")
    del top

    # 7: Continue ze starší osy přes hranici
    back(emu, top2[0] - pre[0][0])
    check(peek(emu) == 0x11, "7 on the oldest axis the cell has the old value")
    fwd(emu, 29)
    check(state(emu) == pre[-1], "7 at the step before the first write")
    c0 = hist(emu).get("crossings", 0)
    r = emu.call("run_until_addr", {"addr": 0x300A, "timeout_ms": 20000}, timeout=40)
    if r.get("running") or r.get("completed") is False:
        emu.call("wait_stop", {"run_seq": r["run_seq"], "timeout_ms": 20000}, timeout=40)
    h = hist(emu)
    check(pc(emu) == 0x300A and state(emu)[0] > s_step and peek(emu) in (0x55, 0x77) and h.get("crossings") > c0,
          f"7 run_until_addr from the older axis crosses the boundary and stops at the address "
          f"(PC {pc(emu):#06x}, cell {peek(emu):#x}, crossings {c0} -> {h.get('crossings')})")
    emu.call("run", {"frames": 1}, timeout=60)  # Continue přes zbylé dvě hranice
    emu.call("pause")
    h = hist(emu)
    check(state(emu)[0] > top2[0] and peek(emu) == 0x77 and h.get("crossings", 0) >= c0 + 3,
          f"7 a run crosses the other boundaries: the writes apply (cell {peek(emu):#x}, "
          f"crossings {c0} -> {h.get('crossings')})")
    check(len(h.get("axes") or []) == n_axes, f"7 the newer axes stay ({len(h.get('axes') or [])})")

    # 4: tvrdý řez
    if hist(emu).get("past"):
        emu.call("history_config", {"truncate_here": True})
    emu.call("reset")
    h = hist(emu)
    check(len(h.get("axes") or []) == 1, f"4 a reset (hard cut) drops the chain ({len(h.get('axes') or [])} axes)")

    # 6: rozpočet
    emu.call("history_config", {"budget_mb": 4, "interval": 1})
    start(emu, tt_programs.LOOP)
    for i in range(10):
        emu.call("run", {"frames": 3}, timeout=60)
        emu.call("pause")
        fwd(emu, 3)
        poke(emu, i)
    h = hist(emu)
    axes = h.get("axes") or []
    check(1 < len(axes) < 11 and h.get("bytes", 0) <= 4 * 1024 * 1024,
          f"6 budget 4 MB: oldest axes dropped whole ({len(axes)} axes, current {h.get('bytes')} B)")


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
