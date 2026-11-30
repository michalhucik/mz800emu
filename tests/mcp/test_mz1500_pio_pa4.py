#!/usr/bin/env python3
"""E2E test vstupů PA4 a PA5 obvodu Z80 PIO a GATE0 čítače 0 na MZ-1500 (MCP pipe).

Zdroj: schéma MZ-1500 (servisní manuál, tištěné str. 216 a 218: OUT0 obvodu 8253 vede
na signál INTT0 bez invertoru a ten na PA4, OUT2 na PA5), měření na stroji 2026-11-30
(program mz1500_meas3, test 3) a chování BASICu MZ-5Z001: příkaz MUSIC nastaví bránu A jako níže a čeká na
přerušení, až PA4 po doběhnutí čítače 0 v režimu 0 přejde do HIGH. MZ-800 má
PA4 invertovaný (jiný test).

Vlastní strojový kód v RAM (2000h):

  1  DI, IM 2, I = 40h; tabulka vektorů 4000h až 4101h míří na obsluhu "cizího"
     přerušení (4444h, zapíše 55h na 3005h), vektor 10h na obsluhu PIO (4300h,
     zapíše 77h na 3000h); PC2 obvodu 8255 = 0 (CTC2 nepřeruší)
  2  brána A jako BASIC: 03h, vektor, 0FFh (režim 3), 3Fh (směr), 37h (OR,
     úroveň HIGH, maska následuje), 0EFh (sleduje jen bit 4)
  3  GATE0 = 0 (0E008h), čítač 0 v režimu 0 (0E007h = 30h), dělič 0100h,
     povolení přerušení (83h), EI
  4  3003h = data brány A (bit 4 = PA4), 3001h = značka; GATE0 = 1;
     hned 3002h = značka (před doběhnutím, asi 1000 T do konce)
  5  čekání asi 26000 T, 3004h = data brány A, 3006h = značka (po doběhnutí)

Očekávání: před doběhnutím PA4 = 0 a značka 0, po doběhnutí PA4 = 1 a značka
77h, žádné cizí přerušení. PA4 = OUT0 bez inverze je změřené na stroji 2026-11-30
(program mz1500_meas3, test 3, část A).

Další dva programy podle měření na stroji 2026-11-30 (mz1500_meas3, test 3):

  PA5  (části B a D) čítač 2 v režimu 0 po nastavení: PA5 = 0 ve všech 4096 vzorcích,
       po doběhnutí (čítač 1 režim 2, čítač 2 hodnota 4): PA5 = 1 ve všech; VBLN
       (8255 PC7) se při tom mění - PA5 je OUT2 čítače 2, ne VBLN
  GATE0 (část C) čítač 0 v režimu 0 s hodnotou 16 při GATE0 = 0 (0E008h): hodnota
       zůstane 0010h s 0F0h = 00h i s 0F0h = 01h - bit 0 portu 0F0h GATE0 neotevírá

Přerušení brány A od PA5 (cesta ctc8253_ctc2_output_event() -> pioz80): brána A
sleduje jen bit 5 (maska 0DFh, OR, úroveň HIGH), PC2 obvodu 8255 = 0; čítač 2
v režimu 0 (OUT2 LOW) - přerušení nepřijde; čítač 1 v režimu 2 s děličem 2 a čítač 2
s hodnotou 4 - po doběhnutí čítače 2 (OUT2 HIGH, PA5 = 1) přijde přerušení PIO
(značka 77h), žádné cizí. Že hrana PA5 vyvolá přerušení PIO, plyne z obvodu Z80 PIO
(PA5 je jeho vstup); na stroji měřena jen úroveň PA5, ne přerušení.

GATE0 ze snapshotu starší verze: verze před opravou GATE0 nechávala v režimu s PCG
(0F0h = 01h) GATE0 = 1 bez ohledu na 0E008h. Test uloží snapshot s GATE0 = 0
(0E008h = 0, čítač 0 v režimu 0 s hodnotou 1000h), v souboru přepíše GATE0 čítače 0
na 1 (stav, jaký by uložila stará verze) a snapshot načte: GATE0 musí být 0
(srovnání s 0E008h při načtení) a čítač 0 nesmí čítat.

Proces běží izolovaně (dočasný --cfg-dir a --work-dir, --no-save-ini); zabíjí se jen
vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (chybí binárka mz1500emu).
"""

import base64
import re
import sys
import tempfile
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_gdg_cksw import PipeEmu, TestFailure, check, _find_exe  # noqa: E402

#: Adresa programu, výsledků, obsluh a tabulky vektorů.
_CODE = 0x2000
_RES = 0x3000
_ISR_PIO = 0x4300
_ISR_OTHER = 0x4444
_VEC = 0x10
#: Značka obsluhy PIO a cizího přerušení.
_MARK = 0x77
_STRAY = 0x55


def _program():
    """Sestaví hlavní program; vrací (bajty, adresa konce)."""
    c = bytearray()

    def out(port, v):
        c.extend([0x3E, v, 0xD3, port])           # LD A,v; OUT (port),A

    def poke(addr, v):
        c.extend([0x3E, v, 0x32, addr & 0xFF, addr >> 8])

    def copy(src, dst):
        c.extend([0x3A, src & 0xFF, src >> 8, 0x32, dst & 0xFF, dst >> 8])

    c.extend([0xF3, 0x31, 0x00, 0x3F])            # DI; LD SP,3F00h
    c.extend([0xD3, 0xE6, 0xD3, 0xE3])            # OUT (0E6h); OUT (0E3h) - porty na 0E000h
    c.extend([0xED, 0x5E, 0x3E, 0x40, 0xED, 0x47])  # IM 2; LD A,40h; LD I,A
    for i in range(7):
        poke(_RES + i, 0x00)
    poke(0xE003, 0x04)                            # 8255 BSR: PC2 = 0
    for v in (0x03, _VEC, 0xFF, 0x3F, 0x37, 0xEF):
        out(0xFC, v)                              # brána A jako BASIC
    poke(0xE008, 0x00)                            # GATE0 = 0
    poke(0xE007, 0x30)                            # čítač 0, LSB/MSB, režim 0
    poke(0xE004, 0x00)
    poke(0xE004, 0x01)                            # dělič 0100h
    out(0xFC, 0x83)                               # povolení přerušení
    c.append(0xFB)                                # EI
    c.extend([0xDB, 0xFE, 0x32, (_RES + 3) & 0xFF, (_RES + 3) >> 8])  # IN A,(0FEh)
    copy(_RES, _RES + 1)
    poke(0xE008, 0x01)                            # GATE0 = 1
    copy(_RES, _RES + 2)
    c.extend([0x01, 0xE8, 0x03])                  # LD BC,1000
    loop = _CODE + len(c)
    c.extend([0x0B, 0x78, 0xB1])                  # DEC BC; LD A,B; OR C
    c.extend([0x20, (loop - (_CODE + len(c) + 2)) & 0xFF])  # JR NZ,loop
    c.append(0xF3)                                # DI
    c.extend([0xDB, 0xFE, 0x32, (_RES + 4) & 0xFF, (_RES + 4) >> 8])
    copy(_RES, _RES + 6)
    end = _CODE + len(c)
    c.extend([0x18, 0xFE])                        # JR $
    return bytes(c), end


#: Výsledky části PA5: počty jedniček PA5 a VBLN (8255 PC7) při OUT2 LOW a HIGH (slova LE).
_RES5 = 0x3100


def _program_pa5():
    """PA5 proti OUT2 čítače 2 a proti VBLN (postup z mz1500_meas3, test 3, části B a D).

    Brána A v režimu 3 bez přerušení; čítač 2 v režimu 0 (OUT2 LOW), 4096 vzorků PA5
    a VBLN; čítač 1 v režimu 2 s děličem 2, čítač 2 s hodnotou 4 (OUT2 HIGH po
    několika pulzech OUT1), čekání asi 50 ms, znovu 4096 vzorků. Vrací (bajty, konec).
    """
    c = bytearray()

    def poke(addr, v):
        c.extend([0x3E, v, 0x32, addr & 0xFF, addr >> 8])

    def sample(res):
        c.extend([0x11, 0x00, 0x00, 0x21, 0x00, 0x00, 0x01, 0x00, 0x10])  # DE = PA5, HL = VBLN, BC = 4096
        loop = _CODE + len(c)
        c.extend([0xDB, 0xFE, 0xE6, 0x20, 0x28, 0x01, 0x13])  # IN A,(0FEh); AND 20h; JR Z,+1; INC DE
        c.extend([0x3A, 0x02, 0xE0, 0xE6, 0x80, 0x28, 0x01, 0x23])  # LD A,(0E002h); AND 80h; JR Z,+1; INC HL
        c.extend([0x0B, 0x78, 0xB1])                       # DEC BC; LD A,B; OR C
        c.extend([0x20, (loop - (_CODE + len(c) + 2)) & 0xFF])  # JR NZ,loop
        c.extend([0xED, 0x53, res & 0xFF, res >> 8])       # LD (res),DE
        c.extend([0x22, (res + 2) & 0xFF, (res + 2) >> 8])  # LD (res+2),HL

    c.extend([0xF3, 0x31, 0x00, 0x3F, 0xD3, 0xE6, 0xD3, 0xE3])  # DI; SP; OUT 0E6h; OUT 0E3h
    poke(0xE003, 0x04)                                    # 8255 PC2 = 0
    for v in (0xCF, 0x3F, 0x07):
        c.extend([0x3E, v, 0xD3, 0xFC])                   # brána A: režim 3, směr 3Fh, bez přerušení
    poke(0xE007, 0xB0)                                    # čítač 2 režim 0: OUT2 LOW
    sample(_RES5)
    poke(0xE007, 0x74)                                    # čítač 1 režim 2
    poke(0xE005, 0x02)
    poke(0xE005, 0x00)                                    # dělič 2
    poke(0xE006, 0x04)
    poke(0xE006, 0x00)                                    # čítač 2 hodnota 4
    c.extend([0x01, 0x00, 0x1C])                          # LD BC,1C00h (asi 50 ms)
    loop = _CODE + len(c)
    c.extend([0x0B, 0x78, 0xB1, 0x20, (loop - (_CODE + len(c) + 5)) & 0xFF])
    sample(_RES5 + 4)
    end = _CODE + len(c)
    c.extend([0x18, 0xFE])
    return bytes(c), end


#: Výsledky části GATE0: hodnota čítače 0 při GATE0 = 0 s 0F0h = 00h a 01h (slova LE).
_RESG = 0x3200


def _program_gate0():
    """Bit 0 portu 0F0h a GATE0 (postup z mz1500_meas3, test 3, část C).

    GATE0 = 0 (0E008h), čítač 0 v režimu 0 s hodnotou 16, asi 10 ms, zachycení
    a čtení čítače; pak 0F0h = 01h, asi 10 ms, znovu zachycení a čtení; 0F0h = 00h.
    Vrací (bajty, konec).
    """
    c = bytearray()

    def poke(addr, v):
        c.extend([0x3E, v, 0x32, addr & 0xFF, addr >> 8])

    def delay():
        c.extend([0x01, 0x00, 0x06])                      # LD BC,0600h (asi 10 ms)
        loop = _CODE + len(c)
        c.extend([0x0B, 0x78, 0xB1, 0x20, (loop - (_CODE + len(c) + 5)) & 0xFF])

    def latch(res):
        poke(0xE007, 0x00)                                # zachytit čítač 0
        c.extend([0x3A, 0x04, 0xE0, 0x32, res & 0xFF, res >> 8])
        c.extend([0x3A, 0x04, 0xE0, 0x32, (res + 1) & 0xFF, (res + 1) >> 8])

    c.extend([0xF3, 0x31, 0x00, 0x3F, 0xD3, 0xE6, 0xD3, 0xE3])  # DI; SP; OUT 0E6h; OUT 0E3h
    c.extend([0xAF, 0xD3, 0xF0])                          # 0F0h = 00h
    poke(0xE008, 0x00)                                    # GATE0 = 0
    poke(0xE007, 0x30)                                    # čítač 0 režim 0
    poke(0xE004, 0x10)
    poke(0xE004, 0x00)                                    # hodnota 16
    delay()
    latch(_RESG)
    c.extend([0x3E, 0x01, 0xD3, 0xF0])                    # 0F0h = 01h (režim s PCG)
    delay()
    latch(_RESG + 2)
    c.extend([0xAF, 0xD3, 0xF0])                          # 0F0h = 00h
    end = _CODE + len(c)
    c.extend([0x18, 0xFE])
    return bytes(c), end


#: Výsledky části přerušení od PA5: 3300h = data brány A před, 3301h = značka před,
#: 3302h = data brány A po, 3303h = značka po.
_RESI = 0x3300


def _program_pa5_irq():
    """Přerušení brány A Z80 PIO od náběžné hrany PA5 (OUT2 čítače 2).

    Předpokládá tabulku vektorů na 4000h a obsluhy z hlavní části (_ISR_PIO zapíše
    značku na _RES, _ISR_OTHER na _RES + 5). Vrací (bajty, konec).
    """
    c = bytearray()

    def out(port, v):
        c.extend([0x3E, v, 0xD3, port])

    def poke(addr, v):
        c.extend([0x3E, v, 0x32, addr & 0xFF, addr >> 8])

    def copy(src, dst):
        c.extend([0x3A, src & 0xFF, src >> 8, 0x32, dst & 0xFF, dst >> 8])

    def port_a(dst):
        c.extend([0xDB, 0xFE, 0x32, dst & 0xFF, dst >> 8])  # IN A,(0FEh); LD (dst),A

    c.extend([0xF3, 0x31, 0x00, 0x3F, 0xD3, 0xE6, 0xD3, 0xE3])  # DI; SP; OUT 0E6h; OUT 0E3h
    c.extend([0xED, 0x5E, 0x3E, 0x40, 0xED, 0x47])        # IM 2; I = 40h
    poke(_RES, 0x00)
    poke(_RES + 5, 0x00)
    for i in range(4):
        poke(_RESI + i, 0x00)
    poke(0xE003, 0x04)                                    # 8255 PC2 = 0
    poke(0xE007, 0xB0)                                    # čítač 2 režim 0: OUT2 LOW
    for v in (0x03, _VEC, 0xFF, 0x3F, 0x37, 0xDF):
        out(0xFC, v)                                      # brána A: sleduje jen bit 5, HIGH
    out(0xFC, 0x83)                                       # povolení přerušení
    c.append(0xFB)                                        # EI
    port_a(_RESI)
    copy(_RES, _RESI + 1)
    poke(0xE007, 0x74)                                    # čítač 1 režim 2
    poke(0xE005, 0x02)
    poke(0xE005, 0x00)                                    # dělič 2
    poke(0xE006, 0x04)
    poke(0xE006, 0x00)                                    # čítač 2 hodnota 4
    c.extend([0x01, 0x00, 0x1C])                          # LD BC,1C00h (asi 50 ms)
    loop = _CODE + len(c)
    c.extend([0x0B, 0x78, 0xB1, 0x20, (loop - (_CODE + len(c) + 5)) & 0xFF])
    c.append(0xF3)                                        # DI
    port_a(_RESI + 2)
    copy(_RES, _RESI + 3)
    out(0xFC, 0x03)                                       # zákaz přerušení brány A
    end = _CODE + len(c)
    c.extend([0x18, 0xFE])
    return bytes(c), end


#: Výsledek části GATE0 ze snapshotu: hodnota čítače 0 (slovo LE).
_RESS = 0x3400


def _program_gate0_snap():
    """Stav před uložením snapshotu: 0F0h = 01h, GATE0 = 0, čítač 0 v režimu 0, 1000h."""
    c = bytearray()

    def poke(addr, v):
        c.extend([0x3E, v, 0x32, addr & 0xFF, addr >> 8])

    c.extend([0xF3, 0x31, 0x00, 0x3F, 0xD3, 0xE6, 0xD3, 0xE3])  # DI; SP; OUT 0E6h; OUT 0E3h
    c.extend([0x3E, 0x01, 0xD3, 0xF0])                    # 0F0h = 01h (režim s PCG)
    poke(0xE008, 0x00)                                    # GATE0 = 0
    poke(0xE007, 0x30)                                    # čítač 0 režim 0
    poke(0xE004, 0x00)
    poke(0xE004, 0x10)                                    # hodnota 1000h
    end = _CODE + len(c)
    c.extend([0x18, 0xFE])
    return bytes(c), end


def _program_latch0():
    """Asi 10 ms čekání, pak zachycení a čtení čítače 0 na _RESS. Vrací (bajty, konec)."""
    c = bytearray()

    def poke(addr, v):
        c.extend([0x3E, v, 0x32, addr & 0xFF, addr >> 8])

    c.extend([0x01, 0x00, 0x06])                          # LD BC,0600h (asi 10 ms)
    loop = _CODE + len(c)
    c.extend([0x0B, 0x78, 0xB1, 0x20, (loop - (_CODE + len(c) + 5)) & 0xFF])
    poke(0xE007, 0x00)                                    # zachytit čítač 0
    c.extend([0x3A, 0x04, 0xE0, 0x32, _RESS & 0xFF, _RESS >> 8])
    c.extend([0x3A, 0x04, 0xE0, 0x32, (_RESS + 1) & 0xFF, (_RESS + 1) >> 8])
    end = _CODE + len(c)
    c.extend([0x18, 0xFE])
    return bytes(c), end


def _patch_old_gate0(src, dst):
    """Kopie snapshotu s GATE0 čítače 0 = 1 (stav, jaký ukládala starší verze).

    Manifest přijde o kontrolní součty (jinak by změněný soubor neprošel), jako
    v test_cmt_snapshot_legacy.py. Vrací původní hodnotu GATE0 v souboru.
    """
    old = None
    with zipfile.ZipFile(src) as zin, zipfile.ZipFile(dst, "w", zipfile.ZIP_DEFLATED) as zout:
        for item in zin.infolist():
            data = zin.read(item.filename)
            if item.filename == "hw/ctc8253.xml":
                text = data.decode("utf-8")
                m = re.search(r"(<counter_0>.*?<gate[^>]*>)(\d+)(</gate>)", text, flags=re.S)
                if m is None:
                    raise TestFailure("counter_0 gate not found in hw/ctc8253.xml")
                old = int(m.group(2))
                text = text[:m.start(2)] + "1" + text[m.end(2):]
                data = text.encode("utf-8")
            elif item.filename == "manifest.xml":
                data = re.sub(r"\s*<checksum[^>]*>.*?</checksum>", "", data.decode("utf-8"),
                              flags=re.S).encode("utf-8")
            zout.writestr(item.filename, data)
    if old is None:
        raise TestFailure("hw/ctc8253.xml not found in the snapshot")
    return old


def _run_code(emu, code, end):
    """Zapíše program na _CODE, spustí ho do adresy end; vrací PC po zastavení."""
    emu.call("mem_write", {"addr": _CODE, "data_hex": code.hex()})
    emu.call("set_register", {"reg": "PC", "value": _CODE})
    r = emu.call("run_until_addr", {"addr": end, "deadline": {"frames": 25}})
    emu.call("wait_stop", {"run_seq": r["run_seq"], "timeout_ms": 20000})
    return emu.call("get_registers")["PC"]


def _isr(mark_addr, mark):
    """Obsluha přerušení: zapíše značku, RETI (přerušení zůstane zakázané)."""
    return bytes([0xF5, 0x3E, mark, 0x32, mark_addr & 0xFF, mark_addr >> 8,
                  0xF1, 0xED, 0x4D])              # PUSH AF; LD A,m; LD (a),A; POP AF; RETI


def run(exe):
    """Všechny kroky testu. Vrací True = PASS."""
    print(f"\n=== {exe.name} ===")
    tmp = Path(tempfile.mkdtemp(prefix="mz1500_pio_pa4_"))
    emu = None
    ok = False
    try:
        emu = PipeEmu(exe, tmp)
        emu.call("pause")
        emu.call("set_cpu_flags", {"iff1": False, "iff2": False})
        emu.call("set_speed", {"mode": "max"})
        table = bytearray([_ISR_OTHER & 0xFF] * 0x102)  # 4444h: oba bajty 44h
        table[_VEC] = _ISR_PIO & 0xFF
        table[_VEC + 1] = _ISR_PIO >> 8
        emu.call("mem_write", {"addr": 0x4000, "data_hex": table.hex()})
        emu.call("mem_write", {"addr": _ISR_PIO, "data_hex": _isr(_RES, _MARK).hex()})
        emu.call("mem_write", {"addr": _ISR_OTHER, "data_hex": _isr(_RES + 5, _STRAY).hex()})
        code, end = _program()
        emu.call("mem_write", {"addr": _CODE, "data_hex": code.hex()})
        emu.call("set_register", {"reg": "PC", "value": _CODE})
        r = emu.call("run_until_addr", {"addr": end, "deadline": {"frames": 25}})
        emu.call("wait_stop", {"run_seq": r["run_seq"], "timeout_ms": 20000})
        pc = emu.call("get_registers")["PC"]
        check(pc == end, f"program ran to its end (PC {pc:04X}, end {end:04X})")
        res = base64.b64decode(emu.call("mem_read", {"addr": _RES, "len": 7})["data_b64"])
        print(f"  results: {res.hex(' ')}")
        fails = []
        for cond, what in (
                (res[5] == 0, f"no interrupt from another source ({res[5]:02X})"),
                ((res[3] >> 4) & 1 == 0, f"PA4 = 0 while counter 0 counts (port A {res[3]:02X})"),
                (res[1] == 0 and res[2] == 0,
                 f"no PIO interrupt before the count ends ({res[1]:02X} {res[2]:02X})"),
                ((res[4] >> 4) & 1 == 1, f"PA4 = 1 after counter 0 ended (port A {res[4]:02X})"),
                (res[6] == _MARK, f"PIO interrupt came after the count ended ({res[6]:02X})")):
            print(f"  {'PASS' if cond else 'FAIL'}: {what}")
            if not cond:
                fails.append(what)
        pio = emu.call("get_periph_z80_pio")
        print(f"  get_periph_z80_pio: {pio}")

        # PA5 = OUT2 čítače 2, ne VBLN (změřeno na stroji 2026-11-30, mz1500_meas3, test 3 B a D)
        code, end = _program_pa5()
        pc = _run_code(emu, code, end)
        check(pc == end, f"PA5 program ran to its end (PC {pc:04X}, end {end:04X})")
        r5 = base64.b64decode(emu.call("mem_read", {"addr": _RES5, "len": 8})["data_b64"])
        pa5_lo, vb_lo, pa5_hi, vb_hi = (int.from_bytes(r5[i:i + 2], "little") for i in (0, 2, 4, 6))
        print(f"  PA5 ones / VBLN ones of 4096: OUT2 LOW {pa5_lo} / {vb_lo}, OUT2 HIGH {pa5_hi} / {vb_hi}")
        for cond, what in (
                (0 < vb_lo < 4096 and 0 < vb_hi < 4096, "VBLN (8255 PC7) changes during the sampling"),
                (pa5_lo == 0, f"PA5 = 0 while OUT2 is LOW (counter 2 mode 0 set), VBLN ignored ({pa5_lo})"),
                (pa5_hi == 4096, f"PA5 = 1 after counter 2 ran out (OUT2 HIGH), VBLN ignored ({pa5_hi})")):
            print(f"  {'PASS' if cond else 'FAIL'}: {what}")
            if not cond:
                fails.append(what)

        # bit 0 portu 0F0h GATE0 neotevírá (změřeno na stroji 2026-11-30, mz1500_meas3, test 3 C)
        code, end = _program_gate0()
        pc = _run_code(emu, code, end)
        check(pc == end, f"GATE0 program ran to its end (PC {pc:04X}, end {end:04X})")
        rg = base64.b64decode(emu.call("mem_read", {"addr": _RESG, "len": 4})["data_b64"])
        g0, g1 = int.from_bytes(rg[0:2], "little"), int.from_bytes(rg[2:4], "little")
        cond = (g0, g1) == (0x0010, 0x0010)
        what = (f"counter 0 with GATE0 = 0 stays 0010h with 0F0h = 00h and 01h "
                f"(real machine 0010 / 0010; got {g0:04X} / {g1:04X})")
        print(f"  {'PASS' if cond else 'FAIL'}: {what}")
        if not cond:
            fails.append(what)

        # přerušení brány A od hrany PA5 (OUT2 čítače 2)
        code, end = _program_pa5_irq()
        pc = _run_code(emu, code, end)
        check(pc == end, f"PA5 interrupt program ran to its end (PC {pc:04X}, end {end:04X})")
        ri = base64.b64decode(emu.call("mem_read", {"addr": _RESI, "len": 4})["data_b64"])
        stray = base64.b64decode(emu.call("mem_read", {"addr": _RES + 5, "len": 1})["data_b64"])[0]
        print(f"  PA5 interrupt: port A {ri[0]:02X} / {ri[2]:02X}, mark {ri[1]:02X} / {ri[3]:02X}, "
              f"stray {stray:02X}")
        for cond, what in (
                ((ri[0] >> 5) & 1 == 0 and ri[1] == 0,
                 f"PA5 = 0 and no PIO interrupt while OUT2 is LOW (port A {ri[0]:02X}, mark {ri[1]:02X})"),
                ((ri[2] >> 5) & 1 == 1, f"PA5 = 1 after counter 2 ran out (port A {ri[2]:02X})"),
                (ri[3] == _MARK, f"PIO interrupt came from the PA5 rising edge (mark {ri[3]:02X})"),
                (stray == 0, f"no interrupt from another source ({stray:02X})")):
            print(f"  {'PASS' if cond else 'FAIL'}: {what}")
            if not cond:
                fails.append(what)

        # GATE0 ze snapshotu starší verze (GATE0 = 1 při 0E008h = 0)
        code, end = _program_gate0_snap()
        pc = _run_code(emu, code, end)
        check(pc == end, f"GATE0 snapshot program ran to its end (PC {pc:04X}, end {end:04X})")
        snap = tmp / "gate0.mzs"
        old_snap = tmp / "gate0-old.mzs"
        emu.call("snapshot_save", {"path": str(snap), "description": "gate0"})
        saved_gate = _patch_old_gate0(snap, old_snap)
        emu.call("snapshot_load", {"path": str(old_snap)})
        gate = emu.call("get_periph_i8253")["channels"][0]["gate"]
        code, end = _program_latch0()
        pc = _run_code(emu, code, end)
        check(pc == end, f"latch program ran to its end (PC {pc:04X}, end {end:04X})")
        rs = base64.b64decode(emu.call("mem_read", {"addr": _RESS, "len": 2})["data_b64"])
        val = int.from_bytes(rs, "little")
        print(f"  GATE0 in the saved snapshot {saved_gate}, patched to 1; after load GATE0 {gate}, "
              f"counter 0 {val:04X}")
        for cond, what in (
                (saved_gate == 0, f"snapshot saved with GATE0 = 0 ({saved_gate})"),
                (gate == 0, f"GATE0 follows 0E008h bit 0 after loading an older snapshot ({gate})"),
                (val == 0x1000, f"counter 0 does not count after the load (1000h, got {val:04X})")):
            print(f"  {'PASS' if cond else 'FAIL'}: {what}")
            if not cond:
                fails.append(what)
        ok = not fails
        return ok
    except TestFailure as e:
        print(f"  FAIL: {e}")
        return False
    finally:
        if emu is not None:
            emu.close()
        emu_test_proc.tmpdir_finish(tmp, ok)


def main():
    emu_test_proc.install(deadline_s=120)
    exe = _find_exe("mz1500emu")
    if exe is None:
        print("SKIP: no mz1500emu binary found")
        return 77
    ok = run(exe)
    print("\nRESULT:", "PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
