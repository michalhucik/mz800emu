#!/usr/bin/env python3
"""E2E test: MCP irq_inject a nmi_inject se přijmou i bez HW linky INT (pipe).

Přerušení z ``irq_inject`` / ``nmi_inject`` jen nastaví čekající IRQ / NMI
v jádře Z80. Kontrola přerušení v hlavní smyčce ale končila, když žádný
čip netáhl linku INT, a jádro volala jen při IFF1 = 1. Přerušení z MCP se
tak bez HW zdroje nepřijalo vůbec a NMI navíc záviselo na IFF1, přestože
dokumentace slibuje přijetí IRQ při IFF1 a NMI vždy. Ověřuje:

  - ``irq_inject`` s vektorem při EI (IM 2) skočí do obsluhy z tabulky,
  - ``nmi_inject`` po přijetí IRQ (IFF1 = 0) skočí na 0066h,
  - ``irq_inject`` při DI se nepřijme, dokud program neprovede EI,
  - ``irq_inject`` s vektorem 00h použije záznam tabulky I:00h, nečte
    vektor ze sběrnice (dřív jádro bralo vektor 00h jako "číst sběrnici"),
  - ``irq_inject`` s vektorem při čekajícím přerušení Z80 PIO (VBLN na PA5
    při DI) PIO nepotvrdí: injekce je samostatné virtuální zařízení, PIO
    dál čeká a jeho obsluha se spustí po EI v obsluze injekce (dřív
    hostitel po přijetí injekce PIO potvrdil a jeho přerušení se ztratilo,
    emu-experiments z80-redcode3, nález 2b),
  - IRQ čekající během obsluhy NMI se po ``RETN`` (IFF1 0 -> 1) přijme až
    po instrukci za ``RETN``, ne hned po návratu (IFF1 se na čipu zapíše
    až v M1 následující instrukce; floooh, simulace netlistu, báze
    floooh_z80_timing.html). Prochází celou cestou hlavní smyčky (mzarch).
  - ``nmi_inject`` při IFF1 = 1 a aktivní lince INT od CTC2 (IM 1): obsluha
    NMI linku zruší (PC2 = 0) a provede ``RETN``; CPU pak nesmí vstoupit do
    0038h. Hostitel dřív linku při přednostním NMI uložil do jádra
    (``z80_int``) a INT se po ``RETN`` přijalo, i když už linka neplatila
    (i ve 2.0.8; emu-experiments z80-redcode4, nález 1a). Když linka
    zůstane, INT se po ``RETN`` přijme (nález 1c).

Program (MZ-800, RAM 3000h): odmapuje dolní ROM, na 0066h zapíše ``JR $``,
nastaví IM 2 s tabulkou na 3100h, EI a čeká v ``JR $``. Obsluha IRQ na
3200h je ``JR $`` (IFF1 zůstane 0).

Proces běží izolovaně (dočasný ``--cfg-dir``/``--work-dir``, vlastní INI,
``--no-save-ini``); zabíjí se jen vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL.
"""

import base64
import shutil
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
# Sdílená infrastruktura pipe testu (spuštění emulátoru, request/response).
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_cmt_snapshot import PipeEmu, TestFailure, _find_exe, check  # noqa: E402

#: Začátek programu.
PROG = 0x3000
#: Program (viz docstring modulu); smyčka JR $ je na WAIT_EI.
PROG_HEX = ("D3E0"        # OUT (0E0h),A   dolní ROM -> RAM
            "216600"      # LD HL,0066h
            "3618"        # LD (HL),18h
            "23"          # INC HL
            "36FE"        # LD (HL),0FEh   0066h: JR $
            "ED5E"        # IM 2
            "3E31"        # LD A,31h
            "ED47"        # LD I,A
            "FB"          # EI
            "18FE")       # JR $
#: Adresa čekací smyčky po EI.
WAIT_EI = 0x3011
#: Vektor IM 2 a položka tabulky (I = 31h).
VECTOR = 0x5A
TABLE_ENTRY = 0x3100 + VECTOR
#: Obsluha IRQ (JR $).
ISR = 0x3200
#: Program 2 (3300h): DI, čekání, EI, čekání.
PROG_DI = 0x3300
PROG_DI_HEX = ("F3"       # 3300h DI
               "18FE")    # 3301h JR $
#: Smyčka při DI.
WAIT_DI = 0x3301
#: Program 3 (3400h): EI, pak 64 x NOP a JP 3401h. NMI přeruší některou
#: instrukci bloku, obsluha NMI na 0066h si návratovou adresu uloží do HL
#: (POP HL; PUSH HL) a vrátí se RETN.
PROG_NOPS = 0x3400
NOPS_FIRST = 0x3401
NOPS_JP = NOPS_FIRST + 64
PROG_NOPS_HEX = "FB" + "00" * 64 + f"C3{NOPS_FIRST & 0xFF:02X}{NOPS_FIRST >> 8:02X}"
#: Zásobník programu 3 (RAM).
STACK = 0x3F00
#: Obsluha NMI: POP HL; PUSH HL; RETN.
NMI_RETN_HEX = "E1E5ED45"


def _pc(emu):
    """Vrátí PC."""
    return emu.call("get_registers")["PC"]


def _setup(emu):
    """Zapíše program, tabulku a obsluhu, rozběhne program do smyčky po EI."""
    emu.call("pause")
    emu.call("mem_write", {"addr": PROG, "data_hex": PROG_HEX})
    emu.call("mem_write", {"addr": TABLE_ENTRY, "data_hex": f"{ISR & 0xFF:02X}{ISR >> 8:02X}"})
    emu.call("mem_write", {"addr": ISR, "data_hex": "18FE"})
    emu.call("mem_write", {"addr": PROG_DI, "data_hex": PROG_DI_HEX})
    emu.call("set_register", {"reg": "PC", "value": PROG})
    emu.call("run", {"frames": 2})
    check(_pc(emu) == WAIT_EI, f"program waits in JR $ after EI (PC {_pc(emu):04X}h)")


def case_irq_then_nmi(emu):
    """IRQ při EI skočí do obsluhy, NMI při IFF1 = 0 na 0066h."""
    _setup(emu)
    emu.call("irq_inject", {"vector": VECTOR})
    emu.call("run", {"frames": 1})
    check(_pc(emu) == ISR, f"injected IRQ accepted, PC in the IM 2 handler ({_pc(emu):04X}h)")

    emu.call("nmi_inject")
    emu.call("run", {"frames": 1})
    check(_pc(emu) == 0x0066, f"injected NMI accepted with IFF1 = 0, PC 0066h ({_pc(emu):04X}h)")


def case_irq_waits_for_ei(emu):
    """IRQ při DI čeká; po EI se přijme."""
    _setup(emu)
    emu.call("set_register", {"reg": "PC", "value": PROG_DI})
    emu.call("run", {"frames": 1})
    check(_pc(emu) == WAIT_DI, f"program waits with DI ({_pc(emu):04X}h)")
    emu.call("irq_inject", {"vector": VECTOR})
    emu.call("run", {"frames": 2})
    check(_pc(emu) == WAIT_DI, f"IRQ with DI is not accepted ({_pc(emu):04X}h)")
    # EI na místo JR $ (EI; JR $): IRQ čeká a přijme se po instrukci za EI.
    emu.call("mem_write", {"addr": WAIT_DI, "data_hex": "FB18FE"})
    emu.call("run", {"frames": 1})
    check(_pc(emu) == ISR, f"pending IRQ accepted after EI ({_pc(emu):04X}h)")


#: Obsluha pro všechny ostatní záznamy tabulky (JR $).
WRONG_ISR = 0x3500


def case_irq_vector_00(emu):
    """irq_inject s vektorem 00h skočí podle záznamu na 3100h (I = 31h)."""
    _setup(emu)
    # Všechny záznamy tabulky na WRONG_ISR, jen záznam 00h na ISR.
    table = f"{WRONG_ISR & 0xFF:02X}{WRONG_ISR >> 8:02X}" * 129
    emu.call("mem_write", {"addr": 0x3100, "data_hex": table})
    emu.call("mem_write", {"addr": 0x3100, "data_hex": f"{ISR & 0xFF:02X}{ISR >> 8:02X}"})
    emu.call("mem_write", {"addr": WRONG_ISR, "data_hex": "18FE"})
    # Tabulka (258 B) sahá do 3201h a přepsala obsluhu na 3200h: zpět.
    emu.call("mem_write", {"addr": ISR, "data_hex": "18FE"})
    emu.call("irq_inject", {"vector": 0})
    emu.call("run", {"frames": 1})
    check(_pc(emu) == ISR, f"IRQ with explicit vector 00h uses table entry 3100h, PC {_pc(emu):04X}h")


def case_retn_defers_irq(emu):
    """IRQ čekající v obsluze NMI se po RETN přijme až po další instrukci."""
    _setup(emu)
    emu.call("mem_write", {"addr": PROG_NOPS, "data_hex": PROG_NOPS_HEX})
    emu.call("mem_write", {"addr": 0x0066, "data_hex": NMI_RETN_HEX})
    emu.call("set_register", {"reg": "PC", "value": PROG_NOPS})
    # Po resetu je SP = FFFFh a nahoře ROM: zásobník do RAM.
    emu.call("set_register", {"reg": "SP", "value": STACK})
    emu.call("run", {"frames": 1})
    pc = _pc(emu)
    check(NOPS_FIRST <= pc <= NOPS_JP, f"program runs in the NOP block ({pc:04X}h)")
    # NMI má v jádře přednost; IRQ čeká, dokud RETN nevrátí IFF1 = 1.
    emu.call("nmi_inject")
    emu.call("irq_inject", {"vector": VECTOR})
    emu.call("run", {"frames": 1})
    regs = emu.call("get_registers")
    check(regs["PC"] == ISR, f"IRQ accepted after NMI and RETN, PC in the handler ({regs['PC']:04X}h)")
    nmi_ret = regs["HL"]
    check(NOPS_FIRST <= nmi_ret <= NOPS_JP, f"NMI interrupted the NOP block ({nmi_ret:04X}h)")
    sp = regs["SP"]
    check(sp == STACK - 2, f"one return address on the stack (SP {sp:04X}h)")
    raw = base64.b64decode(emu.call("mem_read", {"addr": sp, "len": 2})["data_b64"])
    irq_ret = raw[0] | raw[1] << 8
    want = NOPS_FIRST if nmi_ret == NOPS_JP else nmi_ret + 1
    check(irq_ret == want,
          f"IRQ return address {irq_ret:04X}h is one instruction after the NMI return "
          f"address {nmi_ret:04X}h (expected {want:04X}h)")


#: Program 4 (3600h): DI, Z80 PIO brána A na přerušení od VBLN (PA5),
#: vektor 60h, pak čekání při DI. Posloupnost řídicích slov jako ve hrách
#: (báze hw/07-pio-z80.md: 0CFh režim 3, 3Fh vstupy, 97h ICW s maskou,
#: 0DFh maska jen PA5).
PROG_PIO = 0x3600
PIO_VECTOR = 0x60
PROG_PIO_HEX = ("F3"                       # DI
                f"3E{PIO_VECTOR:02X}D3FC"  # vektor brány A
                "3ECFD3FC"                 # režim 3
                "3E3FD3FC"                 # PA0 až PA5 vstupy
                "3E97D3FC"                 # ICW: povoleno, OR, úroveň 0, maska následuje
                "3EDFD3FC"                 # maska: jen PA5
                "18FE")                    # JR $
WAIT_PIO = PROG_PIO + 1 + 4 * 5
#: EI; JR $ (spuštění čekajících přerušení).
EI_STUB = 0x3640
#: Obsluha přerušení PIO (JR $).
PIO_ISR = 0x3700


def case_irq_vector_keeps_pio_pending(emu):
    """Injekce s vektorem nepotvrdí čekající PIO; PIO se přijme po ní."""
    _setup(emu)
    emu.call("mem_write", {"addr": PROG_PIO, "data_hex": PROG_PIO_HEX})
    emu.call("mem_write", {"addr": EI_STUB, "data_hex": "FB18FE"})
    emu.call("mem_write", {"addr": 0x3100 + PIO_VECTOR,
                           "data_hex": f"{PIO_ISR & 0xFF:02X}{PIO_ISR >> 8:02X}"})
    emu.call("mem_write", {"addr": PIO_ISR, "data_hex": "18FE"})
    # Obsluha injekce: EI; JR $ (po EI se smí přijmout čekající PIO).
    emu.call("mem_write", {"addr": ISR, "data_hex": "FB18FE"})
    emu.call("set_register", {"reg": "SP", "value": STACK})
    emu.call("set_register", {"reg": "PC", "value": PROG_PIO})
    # Snímky s VBLN: přerušení PIO čeká, CPU má DI.
    emu.call("run", {"frames": 3})
    check(_pc(emu) == WAIT_PIO, f"PIO set up, program waits with DI ({_pc(emu):04X}h)")
    emu.call("irq_inject", {"vector": VECTOR})
    emu.call("set_register", {"reg": "PC", "value": EI_STUB})
    emu.call("run", {"frames": 2})
    pc = _pc(emu)
    check(pc == PIO_ISR,
          f"pending PIO interrupt accepted after the injected one, PC {pc:04X}h "
          f"(expected {PIO_ISR:04X}h; {ISR + 1:04X}h means the injection acknowledged the PIO)")
    sp = emu.call("get_registers")["SP"]
    raw = base64.b64decode(emu.call("mem_read", {"addr": sp, "len": 4})["data_b64"])
    check(raw[2] | raw[3] << 8 == EI_STUB + 1,
          f"injected IRQ interrupted the EI stub ({raw[2] | raw[3] << 8:04X}h)")


#: Program 5 (3800h): RAM na 0000h, DI, IM 1, trvalé INT z CTC2 (CT1 režim 2
#: N = 2, CT2 režim 0 N = 1, PC2 = 1; porty 8255 a 8253 na 0E000h, vzor
#: test_pause_int_timing.py), čekání při DI.
PROG_LINE = 0x3800
PROG_LINE_HEX = ("D3E0"                                       # OUT (0E0h),A
                 "F3" "ED56"                                  # DI; IM 1
                 "3E04" "3203E0"                              # PC2 = 0
                 "3E74" "3207E0" "3E02" "3205E0" "AF" "3205E0"  # CT1
                 "3EB0" "3207E0" "3E01" "3206E0" "AF" "3206E0"  # CT2
                 "3E05" "3203E0"                              # PC2 = 1
                 "18FE")                                      # JR $
WAIT_LINE = PROG_LINE + len(PROG_LINE_HEX) // 2 - 2
#: Obsluha NMI, která zruší linku INT: PC2 = 0; RETN.
NMI_DROP_HEX = "3E04" "3203E0" "ED45"
#: Obsluha NMI, která linku nechá: RETN.
NMI_KEEP_HEX = "ED45"


def _nmi_with_line(emu, nmi_hex):
    """Rozběhne program 5, při aktivní lince CTC2 nastaví IFF1 = 1 a vloží NMI.

    Vrací registry po jednom snímku běhu.
    """
    emu.call("pause")
    # Režim MZ-700 (po resetu ho jinak zapne až ROM), jen v něm jsou
    # 8255 a 8253 na 0E000h.
    emu.call("io_write", {"port": 0xCE, "value": 0x08})
    emu.call("mem_write", {"addr": PROG_LINE, "data_hex": PROG_LINE_HEX})
    emu.call("set_register", {"reg": "SP", "value": STACK})
    emu.call("set_register", {"reg": "PC", "value": PROG_LINE})
    emu.call("run", {"frames": 3})
    check(_pc(emu) == WAIT_LINE, f"CTC2 set up, program waits with DI ({_pc(emu):04X}h)")
    # Obsluhy až po OUT (0E0h),A programu (RAM na 0000h).
    emu.call("mem_write", {"addr": 0x0038, "data_hex": "18FE"})
    emu.call("mem_write", {"addr": 0x0066, "data_hex": nmi_hex})
    # NMI a linka INT čekají na téže hranici, NMI má přednost.
    emu.call("set_cpu_flags", {"iff1": 1, "iff2": 1})
    emu.call("nmi_inject")
    emu.call("run", {"frames": 1})
    return emu.call("get_registers")


def case_nmi_line_drops(emu):
    """Linka INT zrušená v obsluze NMI se po RETN nepřijme."""
    regs = _nmi_with_line(emu, NMI_DROP_HEX)
    check(regs["PC"] == WAIT_LINE and regs["SP"] == STACK,
          f"no INT after RETN once the NMI handler dropped the CTC2 line: PC {regs['PC']:04X}h, "
          f"SP {regs['SP']:04X}h (expected {WAIT_LINE:04X}h, {STACK:04X}h; 0038h means the line "
          f"was latched while the NMI had priority)")


def case_nmi_line_kept(emu):
    """Linka INT, která trvá, se po RETN přijme."""
    regs = _nmi_with_line(emu, NMI_KEEP_HEX)
    check(regs["PC"] == 0x0038, f"INT from the held CTC2 line accepted after RETN, PC {regs['PC']:04X}h")
    raw = base64.b64decode(emu.call("mem_read", {"addr": regs["SP"], "len": 2})["data_b64"])
    check(regs["SP"] == STACK - 2 and raw[0] | raw[1] << 8 == WAIT_LINE,
          f"one return address {raw[0] | raw[1] << 8:04X}h on the stack (SP {regs['SP']:04X}h)")


def main():
    # Úklid spuštěných procesů i při selhání, přerušení nebo zabití
    # ctestem; vnitřní limit je kratší než TIMEOUT testu v ctestu.
    emu_test_proc.install(deadline_s=105)
    exe = _find_exe()
    print(f"Using binary: {exe}")
    tmp = Path(tempfile.mkdtemp(prefix="mz_irq_nmi_inject_"))
    ok = False
    try:
        ini = tmp / "test.ini"
        ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n",
                       encoding="utf-8")
        cfg = tmp / "cfg"
        cfg.mkdir()
        emu = PipeEmu(exe, cfg, ini)
        try:
            case_irq_then_nmi(emu)
            emu.call("reset")
            case_irq_waits_for_ei(emu)
            emu.call("reset")
            case_retn_defers_irq(emu)
            emu.call("reset")
            case_irq_vector_00(emu)
            emu.call("reset")
            case_irq_vector_keeps_pio_pending(emu)
            emu.call("reset")
            case_nmi_line_drops(emu)
            emu.call("reset")
            case_nmi_line_kept(emu)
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
