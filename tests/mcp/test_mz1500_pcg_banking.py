#!/usr/bin/env python3
"""E2E test mapování roviny PCG a CG-ROM do okna 0D000h až 0EFFFh na MZ-1500 (MCP pipe).

Chování podle měření na stroji 2026-11-30 (program mz1500_meas3, testy 1 a 2):

  OUT (0E5h), v      překryv = (v & 3) + 1 (0 = CG-ROM, 1 až 3 = rovina 1 až 3),
                     příznak horní ROM se nemění
  OUT (0E6h)         překryv žádný, příznak horní ROM se nemění
  OUT (0E4h)         dolní ROM a horní oblast a navíc zruší překryv
  OUT (0E0h až 0E3h) jen ROM pod překryvem, překryv zůstává
  překryv aktivní    0D000h až 0EFFFh = rovina / CG-ROM bez ohledu na horní ROM;
                     0F000h až 0FFFFh = nic: čte se poslední bajt datové sběrnice,
                     zápis se zahodí, s horní ROM i bez ní (případy A, C a G)

Každý případ je vlastní strojový kód zapsaný do RAM (2000h) a spuštěný
v emulátoru; výsledky zapíše do RAM na 3000h. Obsah rovin a ROM pro srovnání
se bere z fyzických regionů (roviny se předem naplní pseudonáhodnými bajty).

  A  OUT 0E1h, značky v RAM, 0E5h = 1: okno = rovina 1, 0F000h = bajt sběrnice;
     po 0E6h všechny čtyři adresy = značky z RAM
  B  totéž pro roviny 2 a 3; zápis při překryvu jde do roviny, RAM pod ním beze změny
  C  výchozí stav OUT 0E3h: při překryvu 0F000h = bajt sběrnice; po 0E6h 0D000h = VRAM
     a 0F000h = horní ROM
  D  řádky 7 až 14 tabulky testu 2 měření mz1500_meas3 (změřeno na stroji 2026-11-30):
     0E0h až 0E3h překryv neruší, ruší ho jen 0E6h a 0E4h; po 0E6h platí poslední stav
     horní oblasti (0E1h RAM, 0E3h VRAM)
  E  podprogram s OUT 0E5h, OUT 0E6h, RET při SP = 0FDD0h (zásobník v RAM pod
     horní oblastí) se vrátí na správnou adresu (případ BASICu MZ-5Z001)
  F  OUT 0E5h = 0: 0D000h + 0780h a + 0008h = CG-ROM (16 B), ne dolní (monitorová) ROM;
     procesor vidí bajt CG-ROM s bitem 7 = levý bod (jako roviny PCG), tedy s obráceným
     pořadím bitů proti regionu "cgrom", který drží pole emulátoru (bit 0 = levý bod).
     Změřeno na stroji 2026-11-30 (mz1500_meas3, test 1)
  G  0F000h až 0FFFFh při překryvu (rovina i CG-ROM, s horní ROM i bez ní): čte se
     poslední bajt datové sběrnice (po LD A,(nn) vyšší bajt adresy, v LDIR 0B0h),
     zápis se zahodí (mz1500_meas3: test 2 řádky 2, 5 a 17, test 1)
  H  zápis do okna s CG-ROM (OUT 0E5h = 0) se zahodí: okno dál čte CG-ROM, region
     "cgrom" i roviny PCG beze změny, RAM pod oknem po 0E6h beze změny (model
     emulátoru: CG-ROM je ROM; zápis do okna s CG-ROM na stroji měřen nebyl)
  I  snapshot uložený s aktivním překryvem (OUT 0E1h, 0E5h = 2) a načtený po změně
     mapy (0E6h, 0E3h): okno znovu čte rovinu 2, 0F000h bajt sběrnice, po 0E6h je
     nahoře RAM se značkami (příznak horní oblasti 0 se obnovil)

Proces běží izolovaně (dočasný --cfg-dir a --work-dir, --no-save-ini); zabíjí se jen
vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (chybí binárka mz1500emu).
"""

import base64
import random
import zipfile
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_gdg_cksw import PipeEmu, TestFailure, check, _find_exe  # noqa: E402

#: Adresa programu a výsledků v RAM (vždy RAM, mimo banking).
_CODE = 0x2000
_RES = 0x3000
#: Značky zapsané do RAM pod horní oblastí.
_MARKS = {0xD000: 0x5A, 0xE000: 0x6B, 0xF000: 0xA5, 0xFF00: 0xC3, 0xD123: 0x11, 0xE456: 0x22}
#: Značka zapsaná do VRAM (OUT 0E3h, 0D000h).
_VRAM_MARK = 0x3C


class Asm:
    """Minimální sestavovač strojového kódu Z80 pro testovací programy."""

    def __init__(self, org):
        self.org = org
        self.c = bytearray()

    def here(self):
        """Adresa příští instrukce."""
        return self.org + len(self.c)

    def raw(self, *b):
        self.c.extend(b)

    def out(self, port, value=None):
        """[LD A,value]; OUT (port),A."""
        if value is not None:
            self.raw(0x3E, value & 0xFF)
        self.raw(0xD3, port)

    def ld_a_mem(self, addr):
        self.raw(0x3A, addr & 0xFF, addr >> 8)

    def ld_mem_a(self, addr):
        self.raw(0x32, addr & 0xFF, addr >> 8)

    def poke(self, addr, value):
        """LD A,value; LD (addr),A."""
        self.raw(0x3E, value & 0xFF)
        self.ld_mem_a(addr)

    def copy(self, src, dst):
        """LD A,(src); LD (dst),A."""
        self.ld_a_mem(src)
        self.ld_mem_a(dst)


def _bitrev(data):
    """Každý bajt s obráceným pořadím bitů (bit 0 <-> bit 7)."""
    return bytes(int(f"{b:08b}"[::-1], 2) for b in data)


def _regions(emu):
    """Slovník (kind, sub_id) -> id regionu."""
    d = emu.call("regions_list")
    return {(r["kind"], r.get("sub_id", 0)): r["id"] for r in d.get("regions", d)}


def _region_read(emu, rid, offset, length):
    out = bytearray()
    while length > 0:
        n = min(length, 4096)
        d = emu.call("region_read", {"region_id": rid, "offset": offset, "length": n})
        out += base64.b64decode(d["data_b64"])
        offset += n
        length -= n
    return bytes(out)


def _region_write(emu, rid, offset, data):
    for i in range(0, len(data), 4096):
        emu.call("region_write", {"region_id": rid, "offset": offset + i,
                                  "data_b64": base64.b64encode(data[i:i + 4096]).decode()})


def _mem_read(emu, addr, length):
    d = emu.call("mem_read", {"addr": addr, "len": length})
    return base64.b64decode(d["data_b64"])


def _run(emu, asm, what):
    """Spustí program (končí JR $) a vrátí True, když doběhl na svůj konec."""
    end = asm.here()
    asm.raw(0x18, 0xFE)  # JR $
    emu.call("mem_write", {"addr": asm.org, "data_hex": bytes(asm.c).hex()})
    emu.call("set_register", {"reg": "PC", "value": asm.org})
    r = emu.call("run_until_addr", {"addr": end, "deadline": {"frames": 25}})
    emu.call("wait_stop", {"run_seq": r["run_seq"], "timeout_ms": 20000})
    pc = emu.call("get_registers")["PC"]
    print(f"  {what}: PC {pc:04X} (end {end:04X})")
    return pc == end


def _prologue(asm, upper_port=0xE1):
    """DI, zásobník v RAM, výchozí mapa a značky v RAM pod horní oblastí."""
    asm.raw(0xF3, 0x31, 0x00, 0x3F)       # DI; LD SP,3F00h
    asm.out(0xE6)                         # žádný překryv
    asm.out(0xE1)                         # RAM na 0D000h až 0FFFFh
    for addr, val in _MARKS.items():
        asm.poke(addr, val)
    asm.out(upper_port)


def run(exe):
    """Všechny případy. Vrací True = PASS."""
    print(f"\n=== {exe.name} ===")
    tmp = Path(tempfile.mkdtemp(prefix="mz1500_pcg_banking_"))
    emu = None
    ok = False
    fails = []

    def chk(cond, what):
        print(f"  {'PASS' if cond else 'FAIL'}: {what}")
        if not cond:
            fails.append(what)

    try:
        emu = PipeEmu(exe, tmp)
        emu.call("pause")
        emu.call("set_cpu_flags", {"iff1": False, "iff2": False})
        emu.call("set_speed", {"mode": "max"})
        reg = _regions(emu)
        check(all(("pcg_1500", i) in reg for i in range(3)), "three PCG plane regions exist")
        rnd = random.Random(1500)
        planes = []
        for i in range(3):
            data = bytes(rnd.randrange(256) for _ in range(8192))
            _region_write(emu, reg[("pcg_1500", i)], 0, data)
            planes.append(_region_read(emu, reg[("pcg_1500", i)], 0, 8192))
        check(planes[0] != planes[1], "PCG planes filled with distinct data")
        cgrom = _region_read(emu, reg[("cgrom", 0)], 0, 4096)
        rom_low = _region_read(emu, reg[("rom_lower", 0)], 0, 4096)
        rom_up = _region_read(emu, reg[("rom_upper", 0)], 0, 8192)

        # A a B (čtení) - roviny 1 až 3, výchozí stav OUT 0E1h
        print("case A/B: prior OUT 0E1h, planes 1 to 3")
        for plane in (1, 2, 3):
            a = Asm(_CODE)
            _prologue(a)
            a.out(0xE5, plane)
            for i, addr in enumerate((0xD000, 0xE000, 0xF000, 0xFF00)):
                a.copy(addr, _RES + i)
            a.out(0xE6)
            for i, addr in enumerate((0xD000, 0xE000, 0xF000, 0xFF00)):
                a.copy(addr, _RES + 4 + i)
            a.out(0xE1)
            chk(_run(emu, a, f"plane {plane} program"), f"plane {plane}: program ran to its end")
            res = _mem_read(emu, _RES, 8)
            pl = planes[plane - 1]
            chk((res[0], res[1]) == (pl[0], pl[0x1000]),
                f"plane {plane} overlay: (0D000h), (0E000h) = plane bytes 0000h, 1000h "
                f"({res[0]:02X} {res[1]:02X}, expected {pl[0]:02X} {pl[0x1000]:02X})")
            chk((res[2], res[3]) == (0xF0, 0xFF),
                f"plane {plane} overlay, upper ROM off: (0F000h), (0FF00h) = last bus byte "
                f"(high byte of the LD A,(nn) operand: F0 FF; got {res[2]:02X} {res[3]:02X})")
            want = tuple(_MARKS[x] for x in (0xD000, 0xE000, 0xF000, 0xFF00))
            chk(tuple(res[4:8]) == want,
                f"plane {plane}: after OUT 0E6h all four addresses read RAM "
                f"({res[4:8].hex(' ')}, expected {bytes(want).hex(' ')})")

        # B (zápis) - rovina 2 na 0D123h, rovina 3 na 0E456h
        print("case B: writes with the overlay active")
        a = Asm(_CODE)
        _prologue(a)
        a.out(0xE5, 2)
        a.poke(0xD123, 0x77)
        a.out(0xE5, 3)
        a.poke(0xE456, 0x88)
        a.out(0xE6)
        a.copy(0xD123, _RES)
        a.copy(0xE456, _RES + 1)
        a.out(0xE1)
        chk(_run(emu, a, "write program"), "write program ran to its end")
        res = _mem_read(emu, _RES, 2)
        p2 = _region_read(emu, reg[("pcg_1500", 1)], 0x0123, 1)[0]
        p3 = _region_read(emu, reg[("pcg_1500", 2)], 0x1456, 1)[0]
        chk(p2 == 0x77, f"write to 0D123h with plane 2 lands in plane 2 offset 0123h ({p2:02X})")
        chk(p3 == 0x88, f"write to 0E456h with plane 3 lands in plane 3 offset 1456h ({p3:02X})")
        chk((res[0], res[1]) == (_MARKS[0xD123], _MARKS[0xE456]),
            f"RAM under the overlay is unchanged ({res[0]:02X} {res[1]:02X})")

        # C - výchozí stav OUT 0E3h
        print("case C: prior OUT 0E3h")
        a = Asm(_CODE)
        _prologue(a, upper_port=0xE3)
        a.poke(0xD000, _VRAM_MARK)            # VRAM
        a.out(0xE5, 1)
        a.copy(0xD000, _RES)
        a.copy(0xF000, _RES + 1)
        a.out(0xE6)
        a.copy(0xD000, _RES + 2)
        a.copy(0xF000, _RES + 3)
        a.out(0xE1)
        chk(_run(emu, a, "E3 program"), "E3 program ran to its end")
        res = _mem_read(emu, _RES, 4)
        chk(res[0] == planes[0][0], f"overlay: (0D000h) = plane 1 ({res[0]:02X})")
        chk(res[1] == 0xF0, f"overlay, upper ROM on: (0F000h) = last bus byte F0 ({res[1]:02X})")
        chk(res[2] == _VRAM_MARK, f"after OUT 0E6h: (0D000h) = VRAM ({res[2]:02X})")
        chk(res[3] == rom_up[0x1000],
            f"after OUT 0E6h: (0F000h) = upper ROM ({res[3]:02X}, ROM {rom_up[0x1000]:02X})")

        # D - řádky 7 až 14 tabulky testu 2 měření mz1500_meas3: jen 0E6h a 0E4h
        # překryv ruší; 0E0h až 0E3h mění stav pod ním, po 0E6h platí poslední z nich
        print("case D: which ports cancel the overlay (measurement mz1500_meas3, test 2, rows 7-14)")
        rows = (
            (7, (0xE1, 0xE5, 0xE1), "plane"),
            (8, (0xE1, 0xE5, 0xE1, 0xE6), "ram"),
            (9, (0xE1, 0xE5, 0xE3), "plane"),
            (10, (0xE1, 0xE5, 0xE3, 0xE6), "vram"),
            (11, (0xE3, 0xE5, 0xE1), "plane"),
            (12, (0xE3, 0xE5, 0xE1, 0xE3), "plane"),
            (13, (0xE1, 0xE5, 0xE4), "vram"),
            (14, (0xE1, 0xE5, 0xE0), "plane"),
            (14, (0xE1, 0xE5, 0xE2), "plane"),
        )
        for row, seq, kind in rows:
            a = Asm(_CODE)
            _prologue(a, upper_port=0xE3)
            a.poke(0xD000, _VRAM_MARK)            # VRAM
            for port in seq:
                a.out(port, 1 if port == 0xE5 else None)
            a.copy(0xD000, _RES)
            a.copy(0xE000, _RES + 1)
            a.out(0xE6)
            a.out(0xE4)                           # stav po IPL: dolní ROM a horní oblast
            a.out(0xE0)                           # program běží v RAM, dolní ROM pryč
            name = " ".join(f"{p:02X}" for p in seq)
            chk(_run(emu, a, f"row {row} ({name})"), f"row {row} ({name}): program ran to its end")
            res = _mem_read(emu, _RES, 2)
            if kind == "plane":
                want = (planes[0][0], planes[0][0x1000])
                ok_row = (res[0], res[1]) == want
            elif kind == "ram":
                want = (_MARKS[0xD000], _MARKS[0xE000])
                ok_row = (res[0], res[1]) == want
            else:
                want = (_VRAM_MARK,)
                ok_row = res[0] == _VRAM_MARK
            chk(ok_row, f"row {row} ({name}): (0D000h), (0E000h) = {kind} "
                        f"({res[0]:02X} {res[1]:02X}, expected {' '.join(f'{x:02X}' for x in want)})")

        # E - zásobník nad 0D000h přežije 0E5h / 0E6h
        print("case E: stack in RAM above 0D000h")
        a = Asm(_CODE)
        _prologue(a)
        a.poke(_RES, 0x00)
        a.raw(0x31, 0xD0, 0xFD)               # LD SP,0FDD0h
        call_at = a.here()
        a.raw(0xCD, 0, 0)                     # CALL sub (adresa doplněna níž)
        a.poke(_RES, 0x99)
        a.raw(0x31, 0x00, 0x3F)               # LD SP,3F00h
        a.out(0xE1)
        a.raw(0x18, 0x09)                     # JR přes podprogram (9 B) na konec
        sub = a.here()
        a.out(0xE5, 1)                        # 4 B
        a.out(0xE6)                           # 2 B
        a.raw(0xC9)                           # RET; s JR výše celkem 9 B
        a.raw(0x00, 0x00)                     # výplň do 9 B
        a.c[call_at - _CODE + 1] = sub & 0xFF
        a.c[call_at - _CODE + 2] = sub >> 8
        chk(_run(emu, a, "stack program"), "stack program ran to its end")
        res = _mem_read(emu, _RES, 1)
        chk(res[0] == 0x99, f"RET after OUT 0E5h / 0E6h returned to the caller ({res[0]:02X})")

        # F - CG-ROM v okně
        print("case F: OUT 0E5h = 0 maps CG-ROM")
        a = Asm(_CODE)
        _prologue(a, upper_port=0xE3)
        a.out(0xE5, 0)
        for i, off in enumerate((0x0780, 0x0008)):
            a.raw(0x21, off & 0xFF, 0xD0 | (off >> 8), 0x11, (_RES + 16 * i) & 0xFF,
                  (_RES + 16 * i) >> 8, 0x01, 16, 0x00, 0xED, 0xB0)  # LDIR 16 B
        a.out(0xE6)
        a.out(0xE1)
        chk(_run(emu, a, "CG-ROM program"), "CG-ROM program ran to its end")
        res = _mem_read(emu, _RES, 32)
        for i, off in enumerate((0x0780, 0x0008)):
            got = res[16 * i:16 * i + 16]
            want = _bitrev(cgrom[off:off + 16])
            chk(got == want,
                f"(0D000h + {off:04X}h) = CG-ROM with bit 7 = left dot ({got.hex()}, expected {want.hex()})")
            chk(want != cgrom[off:off + 16] and want != rom_low[off:off + 16],
                f"bit-reversed CG-ROM differs from the region and from the lower ROM at {off:04X}h "
                f"(the check is meaningful)")

        # G - 0F000h až 0FFFFh při překryvu: poslední bajt sběrnice, zápis se zahodí
        # (měření mz1500_meas3: test 2 řádky 2, 5 a 17, test 1 0F000h při CG-ROM)
        print("case G: 0F000h-0FFFFh with the overlay (measurement mz1500_meas3)")
        for row, upper, val in ((2, 0xE1, 1), (5, 0xE3, 1), ("1", 0xE3, 0), ("1", 0xE1, 0)):
            a = Asm(_CODE)
            _prologue(a, upper_port=upper)
            a.out(0xE5, val)
            a.copy(0xF000, _RES)                       # LD A,(0F000h): po operandu je na sběrnici F0
            a.copy(0xFE00, _RES + 1)                   # FE
            a.raw(0x21, 0xF8, 0xFF, 0x11, (_RES + 2) & 0xFF, (_RES + 2) >> 8,
                  0x01, 0x04, 0x00, 0xED, 0xB0)        # LDIR 4 B z 0FFF8h: před čtením byl na sběrnici 0B0h
            a.out(0xE6)
            a.out(0xE1)
            what = f"row {row} (OUT {upper:02X}h, E5 = {val})"
            chk(_run(emu, a, what), f"{what}: program ran to its end")
            res = _mem_read(emu, _RES, 6)
            chk(tuple(res) == (0xF0, 0xFE, 0xB0, 0xB0, 0xB0, 0xB0),
                f"{what}: (0F000h) F0, (0FE00h) FE, LDIR from 0FFF8h B0 B0 B0 B0 ({res.hex(' ')})")
        a = Asm(_CODE)
        _prologue(a)                                   # RAM nahoře, značky A5 na 0F000h, C3 na 0FF00h
        a.out(0xE5, 1)
        a.poke(0xF000, 0x55)
        a.poke(0xFF00, 0x66)
        a.out(0xE6)
        a.out(0xE1)
        a.copy(0xF000, _RES)
        a.copy(0xFF00, _RES + 1)
        chk(_run(emu, a, "row 17 (write)"), "row 17: program ran to its end")
        res = _mem_read(emu, _RES, 2)
        chk((res[0], res[1]) == (_MARKS[0xF000], _MARKS[0xFF00]),
            f"row 17: writes to 0F000h / 0FF00h with the overlay are dropped, RAM keeps "
            f"{_MARKS[0xF000]:02X} {_MARKS[0xFF00]:02X} ({res[0]:02X} {res[1]:02X})")

        # H - zápis do okna s CG-ROM se zahodí
        print("case H: writes to the window with CG-ROM are dropped")
        # roviny teď (případ B do nich zapisoval)
        planes = [_region_read(emu, reg[("pcg_1500", i)], 0, 8192) for i in range(3)]
        want_win = (_bitrev(cgrom[0:1])[0], _bitrev(cgrom[0x0456:0x0457])[0])
        val = next(v for v in range(1, 256) if v not in want_win and v not in _MARKS.values())
        a = Asm(_CODE)
        _prologue(a)                                   # RAM nahoře se značkami
        a.out(0xE5, 0)
        a.poke(0xD000, val)
        a.poke(0xE456, val)
        a.copy(0xD000, _RES)
        a.copy(0xE456, _RES + 1)
        a.out(0xE6)
        a.copy(0xD000, _RES + 2)
        a.copy(0xE456, _RES + 3)
        a.out(0xE1)
        chk(_run(emu, a, "CG-ROM write program"), "CG-ROM write program ran to its end")
        res = _mem_read(emu, _RES, 4)
        chk((res[0], res[1]) == want_win,
            f"after writing {val:02X}h the window still reads CG-ROM "
            f"({res[0]:02X} {res[1]:02X}, expected {want_win[0]:02X} {want_win[1]:02X})")
        chk((res[2], res[3]) == (_MARKS[0xD000], _MARKS[0xE456]),
            f"RAM under the window is unchanged after 0E6h ({res[2]:02X} {res[3]:02X})")
        chk(_region_read(emu, reg[("cgrom", 0)], 0, 4096) == cgrom, "region cgrom is unchanged")
        chk(all(_region_read(emu, reg[("pcg_1500", i)], 0, 8192) == planes[i] for i in range(3)),
            "PCG planes are unchanged")

        # I - snapshot s aktivním překryvem
        print("case I: snapshot saved with the overlay active")
        a = Asm(_CODE)
        _prologue(a)                                   # OUT 0E1h: RAM nahoře se značkami
        a.out(0xE5, 2)
        chk(_run(emu, a, "overlay program"), "overlay program ran to its end")
        snap = tmp / "overlay.mzs"
        emu.call("snapshot_save", {"path": str(snap), "description": "overlay"})
        with zipfile.ZipFile(snap) as z:
            chk("memory/pcg.bin" in z.namelist(), "the snapshot holds the PCG planes")
        a = Asm(_CODE)
        a.raw(0xF3)
        a.out(0xE6)
        a.out(0xE3)                                    # jiná mapa před načtením
        chk(_run(emu, a, "map change program"), "map change program ran to its end")
        emu.call("snapshot_load", {"path": str(snap)})
        a = Asm(_CODE)
        a.raw(0xF3, 0x31, 0x00, 0x3F)
        a.copy(0xD000, _RES)
        a.copy(0xE000, _RES + 1)
        a.copy(0xF000, _RES + 2)                       # bajt sběrnice F0
        a.out(0xE6)
        a.copy(0xD000, _RES + 3)
        a.copy(0xF000, _RES + 4)
        a.out(0xE1)
        chk(_run(emu, a, "after-load program"), "after-load program ran to its end")
        res = _mem_read(emu, _RES, 5)
        pl = planes[1]
        chk((res[0], res[1]) == (pl[0], pl[0x1000]),
            f"after the load the window reads plane 2 ({res[0]:02X} {res[1]:02X}, "
            f"expected {pl[0]:02X} {pl[0x1000]:02X})")
        chk(res[2] == 0xF0, f"after the load 0F000h returns the bus byte F0 ({res[2]:02X})")
        chk((res[3], res[4]) == (_MARKS[0xD000], _MARKS[0xF000]),
            f"after 0E6h the upper area is RAM again ({res[3]:02X} {res[4]:02X}, "
            f"expected {_MARKS[0xD000]:02X} {_MARKS[0xF000]:02X})")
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
    emu_test_proc.install(deadline_s=170)
    exe = _find_exe("mz1500emu")
    if exe is None:
        print("SKIP: no mz1500emu binary found")
        return 77
    ok = run(exe)
    print("\nRESULT:", "PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
