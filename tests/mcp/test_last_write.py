#!/usr/bin/env python3
"""E2E test: dotaz last_write (kdo a kdy naposledy zapsal) nad osou historie (MCP pipe).

Program `writers` píše na 4005h třemi instrukcemi:

    3000 3E 01     LD A,1
    3002 32 05 40  LD (4005h),A   ; W1, hodnota 1
    3005 3C        INC A
    3006 32 05 40  LD (4005h),A   ; W2, hodnota 2
    3009 32 05 40  LD (4005h),A   ; W3, tatáž hodnota 2
    300C 06 20     LD B,20h
    300E 10 FE     DJNZ $
    3010 18 EE     JR 3000h

Ověřuje:

  9  odpověď z ramlogu (`source` ramlog) a průchodem (`source` scan) je
     stejná (zapisovatel, hodnoty, čas), i s `only_changes` (W3 zapisuje
     tutéž hodnotu, odpovědí je W2),
 10  dotaz průchodem stroj nezmění (krok, čas, PC, otisk), ramlog po
     dotazu drží tytéž záznamy,
 11  adresa, na kterou se nepsalo: `found` false s prohledaným rozsahem,
     `seek` přistane před zapisující instrukcí a krok vpřed zápis provede,
 12  `lastwriter(4005h)` po kroku zpět před W2 vrací W1, ne zapisovatele
     z budoucnosti (ramlog se při kroku zpět ořízne, nemaže).

Proces běží izolovaně (dočasný `--cfg-dir`/`--work-dir`, vlastní INI,
`--no-save-ini`); zabíjí se jen vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL.
"""

import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_cmt_snapshot import PipeEmu, TestFailure, _find_exe, check  # noqa: E402
from test_step_back_over import ini_file, pc, start, state, step_to  # noqa: E402

WRITERS = {
    "name": "writers",
    "blocks": [(0x3000, "3E01" "320540" "3C" "320540" "320540" "0620" "10FE" "18EE")],
    "pc": 0x3000,
}


def lw(emu, **kw):
    data = {"addr": 0x4005, "timeout_ms": 20000}
    data.update(kw)
    r = emu.call("last_write", data, timeout=40)
    check(r.get("done") is True, "last_write finished")
    return r


def core(r):
    """Zapisovatel, hodnoty a čas nálezu."""
    h = r.get("hit") or {}
    return (r.get("found"), h.get("addr"), h.get("pc"), h.get("value_before"), h.get("value_after"), h.get("t"))


def who(emu):
    """Odpověď ramlog_who_wrote na 4005h (všechny zápisy, nejvýš 50)."""
    return emu.call("ramlog_who_wrote", {"addr": 0x4005, "limit": 50, "all": True})


def scenarios(emu):
    start(emu, WRITERS)
    emu.call("ramlog_start", {})
    step_to(emu, 0x3000)
    emu.call("step_into")                       # mimo začátek smyčky
    step_to(emu, 0x3000)                        # druhý průchod
    step_to(emu, 0x300C)                        # za W3

    # 9: ramlog proti průchodu
    a = lw(emu)
    b = lw(emu, source="scan")
    check(a.get("source") == "ramlog" and b.get("source") == "scan", f"9 sources ({a.get('source')}, {b.get('source')})")
    check(core(a) == core(b) and core(a)[2] == 0x3009 and core(a)[3:5] == (2, 2),
          f"9 ramlog and scan give the same last write ({core(a)} vs {core(b)})")
    a = lw(emu, only_changes=True)
    b = lw(emu, source="scan", only_changes=True)
    check(core(a) == core(b) and core(a)[2] == 0x3006 and core(a)[3:5] == (1, 2),
          f"9 only_changes skips the write of the same value ({core(a)} vs {core(b)})")

    # 10: dotaz průchodem stroj nemění
    s0 = state(emu)
    w0 = who(emu)
    st0 = emu.call("ramlog_status")
    r = lw(emu, source="scan")
    check(state(emu) == s0 and not r.get("moved"), "10 last_write by scan leaves the machine unchanged")
    st1 = emu.call("ramlog_status")
    check(who(emu) == w0 and st1.get("next_seq") == st0.get("next_seq"),
          f"10 the RAM write log holds the same records ({st0.get('next_seq')} vs {st1.get('next_seq')})")

    # 11: nenalezeno, seek
    r = lw(emu, addr=0x4100, source="scan")
    check(r.get("found") is False and r.get("complete") is True and "from_step" in (r.get("searched") or {}),
          f"11 never written: found false with the range searched ({r.get('searched')})")
    r = lw(emu, seek=True)
    check(r.get("source") == "scan" and pc(emu) == 0x3009 and state(emu)[0] == (r.get("hit") or {}).get("step"),
          f"11 seek lands before the writing instruction (PC {pc(emu):#06x})")
    emu.call("step_into")
    check(pc(emu) == 0x300C, "11 a step forward performs the write")

    # 12: lastwriter po kroku zpět
    step_to(emu, 0x3006)                        # před W2 dalšího průchodu
    emu.call("step_into")                       # W2
    emu.call("step_into")                       # W3
    v = emu.call("watch_eval", {"expr": "lastwriter(0x4005)"})
    check(int(v["value_int"]) == 0x3009, f"12 lastwriter after W3 is W3 ({v.get('value_int')})")
    emu.call("step_back", {"count": 2, "timeout_ms": 20000}, timeout=40)
    check(pc(emu) == 0x3006, "12 stepped back before W2")
    v = emu.call("watch_eval", {"expr": "lastwriter(0x4005)"})
    check(int(v["value_int"]) == 0x3002, f"12 lastwriter after a step back is W1, not a future writer "
                                         f"({v.get('value_int')})")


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
