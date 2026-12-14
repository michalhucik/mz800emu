#!/usr/bin/env python3
"""E2E test: rámec přerušení ve stínovém zásobníku má skutečnou návratovou adresu (pipe).

Při probuzení z ``HALT`` uloží CPU na zásobník adresu za ``HALT``, rámec
přerušení v debuggeru ale dostával adresu instrukce ``HALT``. RETI pak
nesedělo na vrchol stínového zásobníku a ``step_out`` z obsluhy nastavil
dočasný breakpoint na ``HALT`` místo za něj. V IM 0 navíc vznikal rámec
i u instrukce z vektoru, která nic nevolá (``PUSH BC`` s BC rovným PC
uloží stejné slovo jako volání). Ověřuje:

  - IM 2 z ``HALT``: rámec má ``return_addr`` = adresa za HALT a
    ``call_site_addr`` = adresa HALT, shodně se slovem na zásobníku;
    ``step_out`` z obsluhy zastaví za HALT,
  - NMI z ``HALT``: totéž pro rámec NMI,
  - IM 0 s ``RST 38h`` z ``HALT``: totéž,
  - IM 0 s ``PUSH BC`` (BC = PC) rámec nevytvoří.

Program (MZ-800, RAM 3000h): odmapuje dolní ROM, nastaví zásobník,
IM 2 (u případů IM 0 ``IM 0``) a čeká v ``HALT``; obsluhy jsou
``NOP; RETI`` (IM 2) a ``JR $``.
Stínový zásobník zapíná ``profiler_start``; rámce z ROM před resetem
v něm mohou zůstat, test proto porovnává počet rámců před a po.

Proces běží izolovaně (dočasný ``--cfg-dir``/``--work-dir``, vlastní INI,
``--no-save-ini``); zabíjí se jen vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL.
"""

import base64
import shutil
import sys
import tempfile
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
# Sdílená infrastruktura pipe testu (spuštění emulátoru, request/response).
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_cmt_snapshot import PipeEmu, TestFailure, _find_exe, check  # noqa: E402

#: Začátek programu.
PROG = 0x3000
#: Zásobník programu (RAM).
STACK = 0x3F00
#: Program: OUT (0E0h),A; LD SP,STACK; IM 2; LD A,31h; LD I,A; EI; HALT; JR $.
PROG_HEX = ("D3E0"                                   # 3000 OUT (0E0h),A
            f"31{STACK & 0xFF:02X}{STACK >> 8:02X}"  # 3002 LD SP,STACK
            "ED5E"                                   # 3005 IM 2
            "3E31"                                   # 3007 LD A,31h
            "ED47"                                   # 3009 LD I,A
            "FB"                                     # 300B EI
            "76"                                     # 300C HALT
            "18FE")                                  # 300D JR $
#: Adresa HALT a adresa za ním.
HALT_ADDR = 0x300C
AFTER_HALT = 0x300D
#: Vektor IM 2, záznam tabulky (I = 31h) a obsluha NOP; RETI.
VECTOR = 0x5A
TABLE_ENTRY = 0x3100 + VECTOR
ISR = 0x3200
ISR_HEX = "00ED4D"
#: Nejdelší čekání na událost [s].
WAIT_S = 5.0


def _regs(emu):
    """Vrátí registry."""
    return emu.call("get_registers")


def _stack_word(emu, sp):
    """Slovo na adrese sp."""
    raw = base64.b64decode(emu.call("mem_read", {"addr": sp, "len": 2})["data_b64"])
    return raw[0] | raw[1] << 8


def _top_frame(emu):
    """Vrchní rámec stínového zásobníku (depth 0), nebo None."""
    cs = emu.call("callstack_get", {"max_depth": 8})
    for f in cs.get("frames") or []:
        if f.get("depth") == 0:
            return f
    return None


def _frame_count(emu):
    """Počet rámců stínového zásobníku."""
    return emu.call("callstack_get", {"max_depth": 8}).get("count", -1)


def _wait_paused(emu, timeout_s=WAIT_S):
    """Čeká na první událost ``paused``; vrátí její data, nebo None."""
    deadline = time.time() + timeout_s
    while time.time() < deadline:
        d = emu.call("event_poll", {"timeout_ms": 500, "max_events": 100})
        for ev in d.get("events") or []:
            if ev.get("topic") == "paused":
                return ev.get("data") or {}
    return None


def _setup(emu, halt=True, im0=False):
    """Zapíše program, rozběhne ho do HALT (nebo NOP a JR $ při halt=False);
    při im0=True je místo IM 2 instrukce IM 0 (ED 46)."""
    emu.call("reset")
    emu.call("pause")
    hex_prog = PROG_HEX if halt else PROG_HEX.replace("FB7618FE", "FB0018FE")
    if im0:
        hex_prog = hex_prog.replace("ED5E", "ED46")
    emu.call("mem_write", {"addr": PROG, "data_hex": hex_prog})
    emu.call("mem_write", {"addr": TABLE_ENTRY, "data_hex": f"{ISR & 0xFF:02X}{ISR >> 8:02X}"})
    emu.call("mem_write", {"addr": ISR, "data_hex": ISR_HEX})
    emu.call("set_register", {"reg": "PC", "value": PROG})
    emu.call("run", {"frames": 2})
    pc = _regs(emu)["PC"]
    want = HALT_ADDR if halt else AFTER_HALT
    check(pc == want, f"program waits at {want:04X}h (PC {pc:04X}h)")
    emu.call("event_poll", {"timeout_ms": 0, "max_events": 100})


def _check_frame(emu, what, target):
    """Rámec nahoře: návrat za HALT, místo přerušení HALT, slovo na zásobníku."""
    f = _top_frame(emu)
    check(f is not None, f"{what}: frame pushed")
    regs = _regs(emu)
    word = _stack_word(emu, regs["SP"])
    check(word == AFTER_HALT, f"{what}: CPU stacked {AFTER_HALT:04X}h (got {word:04X}h)")
    check(f.get("return_addr") == AFTER_HALT,
          f"{what}: frame return_addr {AFTER_HALT:04X}h (got {f.get('return_addr', -1):04X}h)")
    check(f.get("call_site_addr") == HALT_ADDR,
          f"{what}: frame call_site_addr {HALT_ADDR:04X}h (got {f.get('call_site_addr', -1):04X}h)")
    check(f.get("target_addr") == target,
          f"{what}: frame target_addr {target:04X}h (got {f.get('target_addr', -1):04X}h)")


def case_im2_from_halt(emu):
    """IM 2 z HALT: rámec a step_out za HALT."""
    print("Case: IM 2 from HALT")
    _setup(emu)
    base = _frame_count(emu)
    emu.call("irq_inject", {"vector": VECTOR})
    emu.call("step_into")
    check(_regs(emu)["PC"] in (ISR, ISR + 1), f"IRQ accepted, PC in the handler ({_regs(emu)['PC']:04X}h)")
    _check_frame(emu, "IM 2", ISR)
    # Událost paused od step_into pryč, čeká se jen na step_out.
    emu.call("event_poll", {"timeout_ms": 0, "max_events": 100})
    emu.call("step_out")
    ev = _wait_paused(emu)
    check(ev is not None, "step_out: 'paused' event received")
    check(ev.get("pc") == AFTER_HALT, f"step_out stops after HALT at {AFTER_HALT:04X}h ({ev})")
    check(_frame_count(emu) == base, f"RETI popped the interrupt frame (count {_frame_count(emu)}, before {base})")


def case_nmi_from_halt(emu):
    """NMI z HALT: rámec NMI s návratem za HALT."""
    print("Case: NMI from HALT")
    _setup(emu)
    emu.call("mem_write", {"addr": 0x0066, "data_hex": "18FE"})
    emu.call("nmi_inject")
    emu.call("step_into")
    check(_regs(emu)["PC"] == 0x0066, f"NMI accepted, PC 0066h ({_regs(emu)['PC']:04X}h)")
    _check_frame(emu, "NMI", 0x0066)


def case_im0_rst_from_halt(emu):
    """IM 0 s RST 38h z HALT: rámec s návratem za HALT."""
    print("Case: IM 0 RST 38h from HALT")
    _setup(emu, im0=True)
    emu.call("mem_write", {"addr": 0x0038, "data_hex": "18FE"})
    emu.call("irq_inject", {"vector": 0xFF})
    emu.call("step_into")
    check(_regs(emu)["PC"] == 0x0038, f"RST 38h accepted, PC 0038h ({_regs(emu)['PC']:04X}h)")
    _check_frame(emu, "IM 0 RST", 0x0038)


def case_im0_push_no_frame(emu):
    """IM 0 s PUSH BC (BC = PC) nevytvoří rámec."""
    print("Case: IM 0 PUSH BC is not a call")
    _setup(emu, halt=False, im0=True)
    emu.call("set_register", {"reg": "BC", "value": AFTER_HALT})
    before = _regs(emu)
    check(before["PC"] == AFTER_HALT, f"PC equals BC ({before['PC']:04X}h)")
    base = _frame_count(emu)
    emu.call("irq_inject", {"vector": 0xC5})
    emu.call("step_into")
    regs = _regs(emu)
    check(regs["SP"] == STACK - 2, f"PUSH BC stored one word (SP {regs['SP']:04X}h)")
    check(_stack_word(emu, regs["SP"]) == AFTER_HALT, "stacked word equals PC")
    check(_frame_count(emu) == base, f"no call frame for PUSH BC (count {_frame_count(emu)}, before {base})")


def main():
    # Úklid spuštěných procesů i při selhání, přerušení nebo zabití
    # ctestem; vnitřní limit je kratší než TIMEOUT testu v ctestu.
    emu_test_proc.install(deadline_s=105)
    exe = _find_exe()
    print(f"Using binary: {exe}")
    tmp = Path(tempfile.mkdtemp(prefix="mz_callstack_irq_"))
    ok = False
    try:
        ini = tmp / "test.ini"
        ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n",
                       encoding="utf-8")
        cfg = tmp / "cfg"
        cfg.mkdir()
        emu = PipeEmu(exe, cfg, ini)
        try:
            emu.call("event_subscribe", {"topics": ["paused"]})
            emu.call("profiler_start")
            case_im2_from_halt(emu)
            case_nmi_from_halt(emu)
            case_im0_rst_from_halt(emu)
            case_im0_push_no_frame(emu)
            ok = True
        finally:
            emu.close()
    except TestFailure as e:
        print(f"FAIL: {e}")
    if ok:
        shutil.rmtree(tmp, ignore_errors=True)
        print("PASS")
        return 0
    print(f"Artifacts kept in {tmp}")
    return 1


if __name__ == "__main__":
    sys.exit(main())
