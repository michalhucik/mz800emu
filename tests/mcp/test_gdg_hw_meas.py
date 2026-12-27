#!/usr/bin/env python3
"""E2E test: chování GDG podle měření analyzátorem na skutečném MZ-800 (MCP pipe).

Zdroj: emu-experiments gdg-meas (pět měření z 2026-11-21), v bázi
mz800-knowledge hw-measurement/vysledky.md, oddíly 12 až 16.

Kroky:
  1  čtení 0E008h v režimu MZ-700 nese jen HBLN (bit 7) a TEMPO (bit 0);
     bit CKSW tam není ani s nastaveným bitem, na portu 0CEh je v bitu 2;
  2  TEMPO se překlápí po 228 řádcích: za 228 snímků (71 136 řádků) právě
     312krát;
  3  snapshot verze 1564848f (bez klíče tempo_rows) běží dál s tehdejší
     periodou 229 řádků, nově uložený snapshot periodu 228 zachová;
  4  zákaz oblasti 0E000h (OUT 0E5h): čtení vrací poslední bajt na datové
     sběrnici (E0h, 7Eh, 1Ah, 00h podle instrukce), OUT 0E4h zákaz ruší,
     zápis při zákazu se neprovede.
  5  zápis barvy borderu (06CFh) se na obraze projeví 13 nebo 14 sloupců
     před koncem M-cyklu zápisu, vždy na sudém sloupci (na stroji 1,5 nebo
     2,5 px po sestupné hraně /IORQ, jen sudé px);
  6  zápis palety (0F0h) se na obraze projeví 11 nebo 12 sloupců před koncem
     M-cyklu zápisu, na hranici bodu režimu 320x200 (na stroji 3,5 nebo
     4,5 px po sestupné hraně /IORQ), i když zápis končí těsně za canvasem;
  7  přepnutí 320x200 -> 640x200 (0CEh) se projeví až na hranici 16 sloupců
     canvasu, nejvýš 8 sloupců před koncem M-cyklu (na stroji převezme registr
     DMD v 334 + 16k px zápis se sestupnou hranou /IORQ nejpozději 1,5 px před
     hranou; první měření -2,5 až 12,5 px, měření 8 U19); přechod na rozhraní smí
     začít až 6 sloupců před hranicí (U19, viz test_gdg_hw_fixes krok 12);
  8  nový offset scrollu (01CFh) platí od hranice 16 sloupců canvasu, nejvýš
     3 sloupce před koncem M-cyklu (na stroji hranice 11,5 až 26,5 px po
     sestupné hraně /IORQ; v krajní poloze 11,5 px je buňka smíšená, krok 13);
  9  čtení Status registru (IN A,(0CEh)): bit HBLN je 1, když M-cyklus
     čtení končí ve sloupcích 154 až 793, bit HSYNC ve sloupcích 2 až 929
     (na stroji náběžná hrana /IORQ 337 až 976 px a 185 až 1112 px);
 10  režim MZ-700: OUT na porty 0CCh až 0CFh po zápisu do VRAM ve viditelné
     části řádku čeká do jejího konce (M-cyklus končí ve sloupcích 793 až
     797; na stroji /IORQ končí 976 až 980 px), OUT na 0F0h nečeká a po
     zápisu v zatemnění nečeká žádný;
 11  paleta po návratu z režimu MZ-700 (zápis DMD 00h): ve viditelné části
     řádku zůstane v lichých položkách barva popředí a v sudých barva pozadí
     atributu (25h -> A, A, D, D pro položky 3, 1, 2, 0), a to i na řádku
     mimo canvas. Mimo ni barvy čtvrtého čtení buňky 39 posledního řádku
     rastru: bajt CG-RAM na (vzor >> 5) * 100h + dolní bajt adresy vzoru
     (na stroji výplň CG-RAM 0Fh -> 0, 0, F, F; jiné vzory podle C modelu).
     Když se režim MZ-700 zapnul až za oknem, je zdrojem bajt roviny II:
     zápis s koncem M-cyklu 771 až 786 buňka 39 řádku, od 787 offset 1000h
     (měření 19 až 21);
 12  režim MZ-700: znak zapsaný do buňky 0 nebo 1 řádku s koncem M-cyklu
     ve sloupcích 129 až 153 se na tom řádku neukáže, na dalším ano (měření
     19 a 21); oba bajty jedné instrukce PUSH jsou odvozené, ne měřené;
 13  zápis offsetu scrollu (01CFh) uvnitř řádku 320x200: buňka, kterou
     zastihl při čtení, má bajty z adresy složené z dolních 8 bitů staré
     a horních 5 bitů nové adresy (měření 19 test 6);
 14  přepnutí 00h <-> 0Ch uvnitř řádku: první buňka 0Ch z bajtů, které ještě
     načetla grafika, konec buňky 0Ch po 2 bodech na bit (měření 19 test 2);
15  vstup do režimu MZ-700 uvnitř řádku: přechodové body z 00h do 0Ch až 0Fh
    (v 0Eh a 0Fh i rovina III) a z 04h do 08h bity 4 až 6 (měření 22).

Jen MZ-800. Binárka se hledá v kořeni repa nebo v adresáři z proměnné
``MZ_EMU_DIR``. Proces běží izolovaně (dočasný profil); zabíjí se jen vlastní
PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (žádná binárka).
"""

import base64
import gettext
import random
import sys
import tempfile
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
import test_gdg_cksw as h  # noqa: E402 - PipeEmu a příprava stroje
import test_gdg_hw_fixes as fx  # noqa: E402 - instrukce v přesném sloupci (_out_at, _pad_hex)

_ = gettext.gettext

#: Počet řádků snímku a perioda TEMPO v řádcích (mz800_gdg.h).
_ROWS = 312
_TEMPO_ROWS = 228
_TEMPO_ROWS_LEGACY = 229

#: Snapshot pořízený verzí 1564848f (bez klíče tempo_rows).
_LEGACY = Path(__file__).resolve().parent.parent / "data" / "replay" / "legacy-1564848f-row156.mzs"


def _gdg(emu):
    """Stav GDG (get_periph_gdg)."""
    return emu.call("get_periph_gdg")


def _peek(emu, addr):
    """Jeden bajt paměti tak, jak ho vidí debugger (mem_read)."""
    r = emu.call("mem_read", {"addr": addr, "len": 1})
    return base64.b64decode(r["data_b64"])[0]


def _frame_row(emu, line):
    """Řádek posledního dokončeného snímku jako seznam bodů RGB (get_frame_screenshot_raw)."""
    r = emu.call("get_frame_screenshot_raw")
    if not r.get("available"):
        raise h.TestFailure("framebuffer is not available")
    w, bpp = r["width"], r["bytes_per_pixel"]
    data = base64.b64decode(r["data_b64"])
    row = data[line * w * bpp:(line + 1) * w * bpp]
    return [row[x * bpp:x * bpp + 3] for x in range(w)]


def _write_change_col(emu, port, before, after, line, col, pad_hex, pad_ticks, first=0):
    """Zapíše na port instrukcí OUT (C),A a vrátí (sloupec konce M-cyklu, sloupec změny barvy).

    Před zápisem platí celý snímek hodnota ``before``, zapisuje se ``after``.
    ``pad_hex`` jsou instrukce před OUT (mění paritu sloupce), ``pad_ticks``
    jejich délka. OUT (C),A trvá 12 T = 60 tiků a jeho M-cyklus končí
    s instrukcí. Změna je první sloupec řádku ``line`` (od sloupce ``first``),
    který se liší od téhož řádku snímku se starou hodnotou.
    """
    emu.call("io_write", {"port": port, "value": before})
    emu.call("run", {"frames": 2})
    ref = _frame_row(emu, line)         # řádek celý se starou hodnotou
    pos = h._goto(emu, line, col)
    code = 0x3100
    jp = "c3%02x%02x" % (h._LOOP & 0xFF, h._LOOP >> 8)
    emu.call("mem_write", {"addr": code, "data_hex": pad_hex + "ed79" + jp})
    emu.call("set_register", {"reg": "BC", "value": port})
    emu.call("set_register", {"reg": "AF", "value": after << 8})
    emu.call("set_register", {"reg": "PC", "value": code})
    emu.call("run", {"frames": 1})      # obraz se čte z posledního dokončeného snímku
    px = _frame_row(emu, line)
    end = pos["col"] + pad_ticks + 60
    change = next((x for x in range(first, len(px)) if px[x] != ref[x]), None)
    return end, change


def _mode700_variant_switch(emu, before, after, line, col):
    """Přepnutí mezi DMD 08h a 0Ch uvnitř řádku: (konec M-cyklu, řádek, řádek celý starý, řádek celý nový).

    Řádky jsou seznamy bodů RGB řádku ``line``; index = sloupec rastru.
    """
    emu.call("io_write", {"port": 0x00CE, "value": after})
    emu.call("run", {"frames": 2})
    new = _frame_row(emu, line)
    emu.call("io_write", {"port": 0x00CE, "value": before})
    emu.call("run", {"frames": 2})
    old = _frame_row(emu, line)
    pos = h._goto(emu, line, col)
    code = 0x3100
    jp = "c3%02x%02x" % (h._LOOP & 0xFF, h._LOOP >> 8)
    emu.call("mem_write", {"addr": code, "data_hex": "ed79" + jp})
    emu.call("set_register", {"reg": "BC", "value": 0x00CE})
    emu.call("set_register", {"reg": "AF", "value": after << 8})
    emu.call("set_register", {"reg": "PC", "value": code})
    emu.call("run", {"frames": 1})
    return pos["col"] + 60, _frame_row(emu, line), old, new


def _text_write(emu, line, e_min, e_max, code_hex, ticks, regs):
    """Režim MZ-700: instrukce ``code_hex`` na řádku ``line`` se zápisem do textu končícím v e_min až e_max.

    ``ticks`` je vzdálenost konce (prvního) zápisového M-cyklu od začátku instrukce v pxCLK bez čekání.
    Text je předem vyplněný znakem 0. Vrací (sloupec konce M-cyklu, řádek ``line``, řádek ``line`` + 1) snímku.
    """
    emu.call("mem_write", {"addr": 0xD000, "data_hex": "00" * 1000})
    emu.call("run", {"frames": 2})
    e0 = h._goto(emu, line, 0)["col"] + ticks
    delta = next(d for d in range(0, 200, 5) if e_min <= e0 + d <= e_max and d not in (5, 10, 15, 25, 45))
    code = 0x3100
    jp = "c3%02x%02x" % (h._LOOP & 0xFF, h._LOOP >> 8)
    emu.call("mem_write", {"addr": code, "data_hex": fx._pad_hex(delta)[0] + code_hex + jp})
    for reg, value in regs.items():
        emu.call("set_register", {"reg": reg, "value": value})
    emu.call("set_register", {"reg": "PC", "value": code})
    emu.call("run", {"frames": 1})
    return e0 + delta, _frame_row(emu, line), _frame_row(emu, line + 1)


def _border_change_col(emu, line, col, pad_hex, pad_ticks):
    """Zápis barvy borderu 01h -> 0Fh: (sloupec konce M-cyklu, sloupec změny)."""
    return _write_change_col(emu, 0x06CF, 0x01, 0x0F, line, col, pad_hex, pad_ticks)


def _fill_vram(emu, body_hex):
    """Spustí program, který naplní VRAM (rovina I, WF = SINGLE), a vrátí PC do smyčky.

    ``body_hex`` je tělo programu mezi namapováním VRAM a jejím odpojením.
    """
    emu.call("mem_write", {"addr": 0x3100, "data_hex":
                           "dbe0" "3e01d3cc" + body_hex + "dbe1" "18fe"})
    emu.call("set_register", {"reg": "PC", "value": 0x3100})
    emu.call("run", {"frames": 12})
    emu.call("set_register", {"reg": "PC", "value": h._LOOP})


def _boundary_leads(emu, port, before, after, canvas, what, max_lead, restore=None, pre=0):
    """Zápisy na port v různých polohách; vrátí množinu (konec M-cyklu - hranice změny).

    Změna obrazu musí ležet vždy ve stejné vzdálenosti ``k`` za hranicí
    16 sloupců canvasu (podle obsahu VRAM se první odlišný bod nemusí krýt
    s hranicí) a hranice musí být první hranice 16 sloupců, která leží
    nejvýš ``max_lead`` sloupců před koncem M-cyklu. ``pre`` sloupců přechodu
    smí ležet ještě před hranicí (přepnutí 320 -> 640: podle měření U19
    a C modelu netlistu začíná přechod 3 sloupce před hranicí bajtu 320).
    """
    cases = []
    for pad_hex, pad_ticks in (("", 0), ("3e%02x" % after, 35)):
        for col in range(380, 460, 9):
            end, change = _write_change_col(emu, port, before, after, 100, col, pad_hex, pad_ticks, first=canvas)
            if restore:
                restore()
            h.check(change is not None, f"{what}: write ending at column {end} changes its line")
            cases.append((end, change))
    ks = {(c - canvas) % 16 for _, c in cases}
    h.check(len(ks) == 1, f"{what}: the change always lies at the same offset in a 16-column cell (offsets {sorted(ks)})")
    k = ks.pop()
    leads = set()
    for end, change in cases:
        bound = change - k if k < 16 - pre else change - k + 16
        want = canvas + -(-(end - max_lead - canvas) // 16) * 16
        h.check(bound == want, f"{what}: takes effect at the first 16-column boundary at most {max_lead} columns "
                               f"before the M-cycle end (end {end}, boundary {bound}, expected {want})")
        leads.add(end - bound)
    return leads


#: Výplně před čtením Status registru: (kód, tiky, počet instrukcí). NOP 20,
#: INC HL 30 a LD A,n 35 tiků a jejich součty dají všechny zbytky sloupce.
_STATUS_PADS = (("", 0, 0), ("00", 20, 1), ("23", 30, 1), ("3e00", 35, 1), ("003e00", 55, 2), ("233e00", 65, 2))


def _status_reads(emu, around, lines):
    """Čte Status registr instrukcí IN A,(0CEh) kolem sloupce ``around``.

    Vrací slovník {sloupec konce M-cyklu čtení: přečtený bajt}. Instrukce
    má 11 T = 55 tiků a její M-cyklus čtení končí s instrukcí. Fáze procesoru
    vůči řádku se mění s řádkem, výplně (_STATUS_PADS) doplní zbylé sloupce.
    """
    code = 0x3100
    jp = "c3%02x%02x" % (h._LOOP & 0xFF, h._LOOP >> 8)
    out = {}
    for line in lines:
        for pad_hex, pad_ticks, pad_steps in _STATUS_PADS:
            start = (around - 55 - pad_ticks - 25) % 1136
            row = line if start <= around else line - 1
            h._goto(emu, row, start)
            emu.call("mem_write", {"addr": code, "data_hex": pad_hex + "dbce" + jp})
            emu.call("set_register", {"reg": "PC", "value": code})
            for _ in range(pad_steps + 1):
                emu.call("step_into")
            pos = h._pos(emu)
            value = emu.call("get_registers")["AF"] >> 8
            if pos["col"] in out and out[pos["col"]] & 0xA0 != value & 0xA0:
                raise h.TestFailure(f"status read ending at column {pos['col']} gives two different values")
            out[pos["col"]] = value
    return out


def _out_after_vram_write(emu, port, line, col):
    """Režim MZ-700: LD (HL),A na 0D000h a hned OUT (C),A na ``port``.

    Vrací (sloupec konce OUT bez čekání, skutečný řádek a sloupec konce OUT).
    LD (HL),A má 7 T, OUT (C),A 12 T: bez čekání 95 tiků od začátku.
    """
    code = 0x3100
    jp = "c3%02x%02x" % (h._LOOP & 0xFF, h._LOOP >> 8)
    pos = h._goto(emu, line, col)
    emu.call("mem_write", {"addr": code, "data_hex": "77" "ed79" + jp})
    emu.call("set_register", {"reg": "HL", "value": 0xD000})
    emu.call("set_register", {"reg": "BC", "value": port})
    emu.call("set_register", {"reg": "AF", "value": 0x2000 if port != 0x00CE else 0x0800})
    emu.call("set_register", {"reg": "PC", "value": code})
    emu.call("step_into")
    emu.call("step_into")
    end = h._pos(emu)
    return pos["col"] + 95, end["line"], end["col"]


def _palette_after_mode700(emu, attr, line, col, cg0=None, enter=None):
    """Paleta 0, 1, 2, 4, režim MZ-700 s atributem ``attr`` všude, návrat OUT (C),A na DMD 00h.

    Bez ``enter`` trvá režim MZ-700 před návratem aspoň celý snímek. S ``enter`` = (řádek, sloupec) se
    režim MZ-700 zapne až v tomto místě rastru nebo do 60 sloupců za ním (krátký pobyt; text a CG-RAM
    se plní předem); s ``enter`` = (řádek, od, do) instrukcí OUT, jejíž M-cyklus skončí v těch sloupcích.

    ``cg0`` (8 bajtů hex) je vzor znaku 0 v CG-RAM (0C000h až 0C007h); s ním se celý text vyplní znakem 0
    a stránky CG-RAM p = 1 až 7 (0Cp00h až 0CpFFh, odtud jde čtvrté čtení) bajtem p * 11h. Bez něj obojí zůstane.
    Vrací (sloupec konce M-cyklu zápisu DMD, [položka 3, 1, 2, 0]).
    """
    emu.call("io_write", {"port": 0x00CE, "value": 0x00})
    for value in (0x00, 0x11, 0x22, 0x34):
        emu.call("io_write", {"port": 0x00F0, "value": value})
    emu.call("io_write", {"port": 0x00CE, "value": 0x08})
    emu.call("mem_write", {"addr": 0xD800, "data_hex": ("%02x" % attr) * 1000})
    if cg0 is None:
        emu.call("run", {"frames": 1})
    else:
        emu.call("mem_write", {"addr": 0xD000, "data_hex": "00" * 1000})
        emu.call("mem_write", {"addr": 0xC000, "data_hex": cg0})
        for p in range(1, 8):
            emu.call("mem_write", {"addr": 0xC000 + p * 0x100, "data_hex": ("%02x" % (p * 0x11)) * 0x100})
        emu.call("run", {"frames": 1})
    if enter is not None:
        emu.call("io_write", {"port": 0x00CE, "value": 0x00})
        for value in (0x00, 0x11, 0x22, 0x34):
            emu.call("io_write", {"port": 0x00F0, "value": value})
        if len(enter) == 3:
            fx._out_at(emu, 0x00CE, 0x08, *enter)
        else:
            h._goto(emu, enter[0], enter[1])
            emu.call("io_write", {"port": 0x00CE, "value": 0x08})
    pos = h._goto(emu, line, col)
    code = 0x3100
    jp = "c3%02x%02x" % (h._LOOP & 0xFF, h._LOOP >> 8)
    emu.call("mem_write", {"addr": code, "data_hex": "ed79" + jp})
    emu.call("set_register", {"reg": "BC", "value": 0x00CE})
    emu.call("set_register", {"reg": "AF", "value": 0x0000})
    emu.call("set_register", {"reg": "PC", "value": code})
    emu.call("step_into")
    pal = _gdg(emu)["palette"]
    return pos["col"] + 60, [pal[3], pal[1], pal[2], pal[0]]


def _igrb(v):
    """Barva režimu MZ-700 (bity 0 až 2) jako IGRB."""
    return (v & 7) | 8 if v & 7 else 0


def _graphics_bytes(emu):
    """Naplní roviny I, II a III náhodnými bajty a vrátí je (třikrát 8192 bajtů).

    Poslední přístup CPU do VRAM je čtení offsetu 1000h (klidová adresa).
    """
    rnd = random.Random(19)
    planes = [rnd.randbytes(8192) for _i in range(3)]
    for n, plane in enumerate(planes):
        emu.call("mem_write", {"addr": 0x4000, "data_hex": plane.hex()})
        # WF = SINGLE, rovina n; LDIR 4000h -> 8000h; LD A,(9000h)
        _fill_vram(emu, "3e%02xd3cc" % (1 << n) + "210040" "110080" "010020" "edb0" "3a0090")
    return planes


def _colors(emu, line):
    """RGB všech 16 barev IGRB podle borderu na řádku ``line``."""
    out = []
    for c in range(16):
        emu.call("io_write", {"port": 0x06CF, "value": c})
        emu.call("run", {"frames": 2})
        out.append(_frame_row(emu, line)[100])
    emu.call("io_write", {"port": 0x06CF, "value": 0})
    emu.call("run", {"frames": 1})
    return out


def _scroll_mixed_cell(emu, planes, colors, line):
    """Krok 13: bajty buňky, ve které začne platit nový offset scrollu (SOF 0 -> 05h).

    Řádek canvasu musí být takový, aby posun o 40 bajtů změnil horní bity adresy ve všech buňkách
    (jinak je složená adresa rovná staré); poloha 0 až 4 = konec M-cyklu od 3 sloupců za začátkem buňky.
    """
    row = line - 46
    seen = set()
    for cell in range(6, 26):
        if seen >= set(range(5)):
            break
        for value, port in ((0x7D, 0x03CF), (0x00, 0x04CF), (0x7D, 0x05CF), (0x00, 0x01CF)):
            emu.call("io_write", {"port": port, "value": value})
        # každý snímek posune fázi hodin CPU vůči řádku o 2 sloupce, tím se poloha zápisu mění
        emu.call("run", {"frames": 1 + cell % 3})
        first = 157 + 16 * cell
        end = fx._out_at(emu, 0x01CF, 0x05, line, first, first + 4)
        emu.call("run", {"frames": 1})
        px = _frame_row(emu, line)
        old = 40 * row + cell
        new = old + 40
        mixed = (old & 0xFF) | (new & 0x1F00)
        h.check(mixed not in (old, new), f"scroll offset: the composed address {mixed:04X}h differs from both others")
        phase = end - first
        seen.add(phase)
        a1, a2 = (new, new) if phase == 0 else (mixed, mixed) if phase == 1 else (old, mixed)

        def cell_px(c, addr1, addr2):
            """16 bodů buňky ``c`` z bajtu roviny I na ``addr1`` a roviny II na ``addr2``."""
            codes = [((planes[0][addr1] >> i) & 1) | (((planes[1][addr2] >> i) & 1) << 1) for i in range(8)]
            return px[154 + 16 * c:170 + 16 * c] == [colors[(0, 1, 2, 4)[v]] for v in codes for _j in range(2)]

        h.check(cell_px(cell - 1, old - 1, old - 1) and cell_px(cell, a1, a2) and cell_px(cell + 1, new + 1, new + 1),
                f"scroll offset written inside a line (M-cycle end {end}): cell {cell} reads plane I at {a1:04X}h and "
                f"plane II at {a2:04X}h (old {old:04X}h, new {new:04X}h)")
    h.check(seen == set(range(5)), f"scroll offset: all five positions in the cell were tested ({sorted(seen)})")
    emu.call("io_write", {"port": 0x01CF, "value": 0x00})


def _mode0c_switch(emu, planes, colors, line):
    """Krok 14: přepnutí 00h -> 0Ch a 0Ch -> 00h uvnitř řádku, měřená pravidla."""
    row = line - 46
    p1, p2 = planes[:2]
    for col in (300, 311, 402):
        # do 0Ch: čítač řádku VRAM běží po řádcích grafiky
        emu.call("io_write", {"port": 0x00CE, "value": 0x00})
        for v in (0x00, 0x11, 0x22, 0x34):
            emu.call("io_write", {"port": 0xF0, "value": v})
        emu.call("run", {"frames": 2})
        old = _frame_row(emu, line)
        end = fx._out_at(emu, 0x00CE, 0x0C, line, col, col + 4)
        emu.call("run", {"frames": 1})
        px = _frame_row(emu, line)
        edge = 148 + -(-(end - 14 - 148) // 16) * 16
        k = (edge + 6 - 154) // 16
        g = 40 * row + k
        idle, fourth, nxt = p2[0x1000], p2[g], p1[0x1800 + ((g + 1) & 0x3FF)]
        want = [colors[(p1[g - 1] >> 6) & 1], colors[(p1[g - 1] >> 7) & 1], colors[1]]
        want += [colors[_igrb(idle >> 4 if (p1[g] >> i) & 1 else idle)] for i in range(8)]
        want += [colors[_igrb(fourth >> 4 if (nxt >> i) & 1 else fourth)] for i in range(8)]
        h.check(px[154:edge + 1] == old[154:edge + 1] and px[edge + 1:edge + 20] == want,
                f"DMD 00h -> 0Ch inside a line (M-cycle end {end}): graphics up to column {edge}, then cell {k} of "
                f"mode 0Ch made of the graphics bytes")
        # zpět do 00h: čítač řádku VRAM běží po osmi řádcích textu
        emu.call("io_write", {"port": 0x00CE, "value": 0x0C})
        emu.call("run", {"frames": 2})
        old = _frame_row(emu, line)
        end = fx._out_at(emu, 0x00CE, 0x00, line, col, col + 4)
        emu.call("run", {"frames": 1})
        px = _frame_row(emu, line)
        edge = 148 + -(-(end - 14 - 148) // 16) * 16
        k = (edge + 6 - 154) // 16
        h.check(px[152:edge] == old[152:edge] and px[edge:edge + 6] == [old[edge + i // 2] for i in range(6)],
                f"DMD 0Ch -> 00h inside a line (M-cycle end {end}): columns {edge} to {edge + 5} carry three bits of "
                f"mode 0Ch, 2 px each")

        def read(c):
            """(vzor, čtvrtý bajt) buňky textu ``c``."""
            off = (40 * (row // 8) + c) & 0x3FF
            base = (p1[0x1800 + off] >> 7) * 0x800
            low = p1[0x1000 + off] * 8 + row % 8
            pat = p1[base + low]
            return pat, p1[base + ((pat >> 5) << 8) + (low & 0xFF)]

        pat, f = read(k)[0], read(k - 1)[1]
        want = [colors[_igrb(f >> 4 if (pat >> (i // 2)) & 1 else f)] for i in range(16)]
        h.check(px[edge + 6:edge + 22] == want,
                f"DMD 0Ch -> 00h inside a line (M-cycle end {end}): cell {k} has its character pattern in the colours "
                f"of cell {k - 1}")
    emu.call("io_write", {"port": 0x00CE, "value": 0x00})


def _mode700_entry_points(emu, planes, colors, line):
    """Krok 15: přechodové body na hraně registru DMD při vstupu do režimu MZ-700 (měření 22).

    00h -> 0Ch až 0Fh: bity 6 a 7 buňky před hranou, pak jedničky; v 0Eh a 0Fh (bit 1 DMD) tvoří
    položku palety rovina I a III, v 0Ch a 0Dh jen rovina I. 04h -> 08h: bity 4, 5 a 6 lichého bajtu
    po dvou sloupcích, i na konci canvasu (měřená poloha).
    """
    row = line - 46
    p1, p2, p3 = planes
    entry = (0, 1, 2, 4)            # barvy položek palety 0 až 3
    for before, after, cols in ((0x00, 0x0C, (300, 402)), (0x00, 0x0D, (300, 402)), (0x00, 0x0E, (300, 402, 500)),
                                (0x00, 0x0F, (300, 402, 500)), (0x04, 0x08, (300, 402, 500, 790))):
        for col in cols:
            emu.call("io_write", {"port": 0x00CE, "value": before})
            for v in (0x00, 0x11, 0x22, 0x34):
                emu.call("io_write", {"port": 0xF0, "value": v})
            emu.call("run", {"frames": 2})
            end = fx._out_at(emu, 0x00CE, after, line, col, col + 4)
            emu.call("run", {"frames": 1})
            px = _frame_row(emu, line)
            edge = 148 + -(-(end - 14 - 148) // 16) * 16
            g = 40 * row + (edge + 6 - 154) // 16 - 1
            if before == 0x00:
                hi = p3[g] if after & 0x02 else 0
                want = [entry[(p1[g] >> i & 1) | (hi >> i & 1) << 1] for i in (6, 7)] + [entry[3 if after & 0x02 else 1]]
                got = px[edge + 1:edge + 4]
            else:
                want = [entry[p2[g] >> i & 1] for i in (4, 4, 5, 5, 6, 6)]
                got = px[edge:edge + 6]
            h.check(got == [colors[c] for c in want],
                    f"DMD {before:02X}h -> {after:02X}h inside a line (M-cycle end {end}): the points at the register "
                    f"edge {edge} have colours {want} (got {[colors.index(c) for c in got]})")
    emu.call("io_write", {"port": 0x00CE, "value": 0x00})


def _tempo_count(emu, frames):
    """Počet překlopení TEMPO za daný počet celých snímků (čítač g_gdg.tempo).

    Nejdřív doběhne na hranici snímku: po načtení snapshotu stojí stroj
    uprostřed snímku a první ``run`` by byl kratší.
    """
    emu.call("run", {"frames": 1})
    a = _gdg(emu)["tempo"]
    done = 0
    while done < frames:
        n = min(200, frames - done)
        emu.call("run", {"frames": n})
        done += n
    return _gdg(emu)["tempo"] - a


def run(exe):
    """Všechny kroky testu na jedné binárce. Vrací True = PASS."""
    print(f"\n=== {exe.name} ===")
    tmp = Path(tempfile.mkdtemp(prefix="gdg_hw_meas_"))
    emu = None
    ok = False
    try:
        emu = h.PipeEmu(exe, tmp)
        h._setup(emu)

        # 1 - 0E008h bez CKSW
        emu.call("io_write", {"port": 0xE4, "value": 0})      # mapování po resetu
        emu.call("io_write", {"port": 0xCE, "value": 0x08})   # režim MZ-700
        h._cksw(emu, True)
        code = 0x3100
        # LD A,(0E008h); LD (3200h),A; JR $
        emu.call("mem_write", {"addr": code, "data_hex": "3a08e0" + "320032" + "18fe"})
        emu.call("set_register", {"reg": "PC", "value": code})
        emu.call("run", {"frames": 1})
        v = _peek(emu, 0x3200)
        h.check((v & 0x7E) == 0, f"E008h read by the program carries only HBLN and TEMPO with CKSW = 1 (got {v:02X}h)")
        v = _peek(emu, 0xE008)
        h.check((v & 0x7E) == 0, f"E008h read by the debugger carries only HBLN and TEMPO with CKSW = 1 (got {v:02X}h)")
        v = emu.call("io_read", {"port": 0xCE})["value"]
        h.check((v & 0x04) != 0, f"port CEh has CKSW in bit 2 (got {v:02X}h)")
        h._cksw(emu, False)
        emu.call("io_write", {"port": 0xCE, "value": 0x00})
        emu.call("io_write", {"port": 0xE0, "value": 0})
        emu.call("io_write", {"port": 0xE1, "value": 0})
        emu.call("set_register", {"reg": "PC", "value": h._LOOP})

        # 2 - TEMPO po 228 řádcích
        n = _tempo_count(emu, _TEMPO_ROWS)
        h.check(n == _ROWS, f"TEMPO toggles {_ROWS} times in {_TEMPO_ROWS} frames (got {n})")

        # 3 - snapshot starší verze drží periodu 229 řádků
        snap = tmp / "new.mzs"
        emu.call("snapshot_save", {"path": str(snap)})
        with zipfile.ZipFile(snap) as z:
            h.check("<tempo_rows " in z.read("hw/gdg.xml").decode("utf-8"), "snapshot stores the tempo_rows key")
        emu.call("snapshot_load", {"path": str(_LEGACY)})
        emu.call("set_speed", {"mode": "max"})
        n = _tempo_count(emu, _TEMPO_ROWS_LEGACY)
        h.check(n == _ROWS, f"snapshot made by 1564848f keeps {_TEMPO_ROWS_LEGACY} rows: {_ROWS} toggles in {_TEMPO_ROWS_LEGACY} frames (got {n})")
        emu.call("snapshot_load", {"path": str(snap)})
        n = _tempo_count(emu, _TEMPO_ROWS)
        h.check(n == _ROWS, f"new snapshot keeps {_TEMPO_ROWS} rows (got {n} toggles)")

        # 4 - zákaz oblasti 0E000h
        emu.call("io_write", {"port": 0xE4, "value": 0})
        emu.call("io_write", {"port": 0xCE, "value": 0x00})
        rom = _peek(emu, 0xE010)
        prog = (
            "d3e5"                      # OUT (0E5h),A
            "3a10e0" "320032"           # LD A,(0E010h); LD (3200h),A
            "2110e0" "7e" "320132"      # LD HL,0E010h; LD A,(HL); LD (3201h),A
            "1110e0" "1a" "320232"      # LD DE,0E010h; LD A,(DE); LD (3202h),A
            "dd2110e0" "dd7e00" "320332"  # LD IX,0E010h; LD A,(IX+0); LD (3203h),A
            "d3e4"                      # OUT (0E4h),A
            "3a10e0" "320432"           # LD A,(0E010h); LD (3204h),A
            "d3e1"                      # OUT (0E1h),A - DRAM na 0E000h
            "3e55" "3210e0"             # LD A,55h; LD (0E010h),A
            "d3e5"                      # OUT (0E5h),A
            "3eaa" "3210e0"             # LD A,0AAh; LD (0E010h),A
            "d3e6" "d3e1"               # OUT (0E6h),A; OUT (0E1h),A
            "3a10e0" "320532"           # LD A,(0E010h); LD (3205h),A
            "18fe"                      # JR $
        )
        emu.call("mem_write", {"addr": code, "data_hex": prog})
        emu.call("set_register", {"reg": "PC", "value": code})
        emu.call("run", {"frames": 1})
        got = [_peek(emu, 0x3200 + i) for i in range(6)]
        want = [0xE0, 0x7E, 0x1A, 0x00, rom, 0x55]
        names = ["LD A,(nn) reads the high address byte", "LD A,(HL) reads its opcode",
                 "LD A,(DE) reads its opcode", "LD A,(IX+0) reads the displacement",
                 "OUT E4h cancels the prohibition (ROM byte)", "write while prohibited is dropped"]
        for g, w, name in zip(got, want, names):
            h.check(g == w, f"prohibited area: {name} (want {w:02X}h, got {g:02X}h)")

        # 5 - místo změny barvy borderu
        emu.call("io_write", {"port": 0xE0, "value": 0})
        emu.call("io_write", {"port": 0xE1, "value": 0})
        emu.call("set_register", {"reg": "PC", "value": h._LOOP})
        seen = set()
        for pad_hex, pad_ticks in (("", 0), ("3e0f", 35)):      # LD A,0Fh = 7 T mění paritu
            for col in (300, 301, 500):
                end, change = _border_change_col(emu, 10, col, pad_hex, pad_ticks)
                h.check(change is not None, f"border write ending at column {end} changes the colour in its line")
                lead = end - change
                seen.add(lead)
                h.check(lead in (13, 14) and change % 2 == 0,
                        f"border changes 13 or 14 columns before the M-cycle end, on an even column "
                        f"(end {end}, change {change})")
        h.check(seen == {13, 14}, f"both leads occur (got {sorted(seen)})")
        # zápis končící těsně za viditelnou částí řádku (řádek je už uzavřený)
        tail = None
        for col in range(850, 900, 3):
            end, change = _border_change_col(emu, 10, col, "", 0)
            if 929 <= end <= 940:
                tail = (end, change)
                break
        h.check(tail is not None, "a border write ending just after the visible part was found")
        h.check(tail[1] is not None and tail[0] - tail[1] in (13, 14) and tail[1] % 2 == 0,
                f"border write ending after the visible part still recolours its tail (end {tail[0]}, change {tail[1]})")

        # 6 - místo změny palety (položka 0; mění se body s kódem 0)
        canvas = 154      # první sloupec canvasu (VIDEO_BEAM_CANVAS_FIRST_COLUMN)
        # canvas vyplnit kódem 0: program maže roviny I a II (WF = SINGLE, 03h)
        emu.call("mem_write", {"addr": 0x3100, "data_hex":
                               "dbe0"          # IN A,(0E0h) - VRAM na 8000h
                               "3e03d3cc"      # LD A,03h; OUT (0CCh),A
                               "210080" "11018001" "3f1f" "3600" "edb0"   # LD HL,8000h; LD DE,8001h; LD BC,1F3Fh; LD (HL),0; LDIR
                               "dbe1"          # IN A,(0E1h)
                               "18fe"})
        emu.call("set_register", {"reg": "PC", "value": 0x3100})
        emu.call("run", {"frames": 12})
        emu.call("set_register", {"reg": "PC", "value": h._LOOP})
        seen = set()
        for pad_hex, pad_ticks in (("", 0), ("3e0f", 35)):
            for col in (400, 401, 600):
                end, change = _write_change_col(emu, 0x00F0, 0x01, 0x0F, 100, col, pad_hex, pad_ticks, first=canvas)
                lead = None if change is None else end - change
                seen.add(lead)
                h.check(lead in (11, 12) and (change - canvas) % 2 == 0,
                        f"palette changes 11 or 12 columns before the M-cycle end, on a pixel boundary "
                        f"(end {end}, change {change})")
        h.check(seen == {11, 12}, f"both palette leads occur (got {sorted(seen)})")
        tail = None
        for col in range(715, 760, 3):
            end, change = _write_change_col(emu, 0x00F0, 0x01, 0x0F, 100, col, "", 0, first=canvas)
            if 795 <= end <= 803:
                tail = (end, change)
                break
        h.check(tail is not None, "a palette write ending just after the canvas was found")
        h.check(tail[1] is not None and tail[0] - tail[1] in (11, 12) and tail[1] < canvas + 640,
                f"palette write ending after the canvas still recolours the end of its line "
                f"(end {tail[0]}, change {tail[1]})")

        # 7 - přepnutí 320x200 -> 640x200 na hranici 16 sloupců (VRAM: bajty 0Fh)
        _fill_vram(emu, "210080" "11018001" "3f1f" "360f" "edb0")
        emu.call("io_write", {"port": 0x00F0, "value": 0x00})
        emu.call("io_write", {"port": 0x00F0, "value": 0x1F})
        leads = _boundary_leads(emu, 0x00CE, 0x00, 0x04, canvas, "resolution switch", 8, pre=6)
        h.check(len(leads) >= 6 and min(leads) >= -7 and max(leads) <= 8,
                f"resolution switch: boundary lies 8 columns before to 7 after the M-cycle end (leads {sorted(leads)})")
        emu.call("io_write", {"port": 0x00CE, "value": 0x00})

        # 8 - offset scrollu od hranice 16 sloupců (VRAM: liché řádky FFh, sudé 00h; posun o řádek).
        # Zápis 4 až 7 sloupců za hranicí buňky zastihne její čtení (krok 13); složená adresa tu má
        # horní bity stejné, takže buňka vypadá jako stará a celá nová je až pro nejvýš 3 sloupce.
        _fill_vram(emu, "210080" "0ec8" "af" "0628" "772310fc" "2f" "0d" "20f6")
        for port, value in ((0x03CF, 0x7D), (0x04CF, 0x00), (0x05CF, 0x7D), (0x02CF, 0x00)):
            emu.call("io_write", {"port": port, "value": value})
        leads = _boundary_leads(emu, 0x01CF, 0x00, 0x05, canvas, "scroll offset", 3)
        h.check(len(leads) >= 6 and min(leads) >= -12 and max(leads) <= 3,
                f"scroll offset: boundary lies 3 columns before to 12 after the M-cycle end (leads {sorted(leads)})")
        emu.call("io_write", {"port": 0x01CF, "value": 0x00})

        # 9 - okamžik vzorkování Status registru
        emu.call("io_write", {"port": 0x00CE, "value": 0x00})
        lines = range(100, 150)
        for bit, name, first, last in ((7, "HBLN", 154, 793), (5, "HSYNC", 2, 929)):
            for edge in (first, last + 1):
                reads = _status_reads(emu, edge, lines)
                near = {c: v >> bit & 1 for c, v in reads.items() if abs(c - edge) <= 6}
                h.check(edge - 1 in near and edge in near,
                        f"status {name}: reads ending in columns {edge - 1} and {edge} were taken ({sorted(near)})")
                bad = {c: v for c, v in near.items() if v != (1 if first <= c <= last else 0)}
                h.check(not bad, f"status {name} is 1 for reads ending in columns {first} to {last} "
                                 f"(checked {sorted(near)}, wrong {bad})")

        # 10 - OUT na porty GDG po zápisu do VRAM v režimu MZ-700
        emu.call("io_write", {"port": 0xE4, "value": 0})
        emu.call("io_write", {"port": 0x00CE, "value": 0x08})
        for port in (0x06CF, 0x00CC, 0x00CD, 0x00CE):
            free, line, col = _out_after_vram_write(emu, port, 100, 300)
            h.check(line == 100 and 793 <= col <= 797 and (col - free) % 5 == 0,
                    f"OUT to {port:04X}h after a VRAM write in the visible part waits to its end "
                    f"(would end at column {free}, ended at {line}/{col})")
        free, line, col = _out_after_vram_write(emu, 0x00F0, 100, 300)
        h.check(line == 100 and col == free, f"OUT to 00F0h after a VRAM write does not wait (ended at {line}/{col}, expected {free})")
        free, line, col = _out_after_vram_write(emu, 0x06CF, 100, 830)
        h.check(line == 100 and col == free, f"OUT to 06CFh after a VRAM write in the blanking does not wait (ended at {line}/{col}, expected {free})")
        free, line, col = _out_after_vram_write(emu, 0x06CF, 100, 20)
        h.check(line == 100 and col == free, f"OUT to 06CFh after a VRAM write served before the visible part does not wait (ended at {line}/{col}, expected {free})")
        emu.call("io_write", {"port": 0x00CE, "value": 0x00})
        # Zkouška výše zapsala na porty WF a RF 20h; v režimu MZ-700 jde zápis do VRAM přes WF
        # a čtení přes RF, další kroky proto potřebují zpět hodnotu po resetu (01h).
        emu.call("io_write", {"port": 0x00CC, "value": 0x01})
        emu.call("io_write", {"port": 0x00CD, "value": 0x01})

        # 11 - paleta po návratu z režimu MZ-700
        emu.call("io_write", {"port": 0xE4, "value": 0})
        for attr, want in ((0x25, [0xA, 0xA, 0xD, 0xD]), (0x17, [0x9, 0x9, 0xF, 0xF]), (0x70, [0xF, 0xF, 0x0, 0x0])):
            end, pal = _palette_after_mode700(emu, attr, 100, 400)
            h.check(pal == want, f"palette after mode 700, attribute {attr:02X}h, return in the visible part "
                                 f"(M-cycle end {end}): entries 3, 1, 2, 0 = {pal}, expected {want}")
        # mimo okno: čtvrté čtení buňky 39 (znak 0), řádek vzoru posledního řádku rastru, jehož okno proběhlo
        # (canvas začíná řádkem 46; řádek 102 = řádek vzoru 0, před oknem tedy vzor 7 řádku 101)
        for line, col, where in ((100, 40, "left border"), (100, 880, "line blanking"), (100, 1000, "line blanking")):
            end, pal = _palette_after_mode700(emu, 0x25, line, col, "0f" * 8)
            h.check(pal == [0x0, 0x0, 0xF, 0xF], f"palette after mode 700, CG-RAM of character 0 = 0Fh, return in the {where} "
                                                f"(M-cycle end {end}): entries 3, 1, 2, 0 = {pal}, expected 0, 0, F, F")
        cg0 = "0112233445566770"
        for line, col, where, want in ((102, 40, "left border (pattern row 7 of the previous line, 70h -> page 3)", [0xB, 0xB, 0xB, 0xB]),
                                       (103, 40, "left border (pattern row 0 of the previous line)", [0x0, 0x0, 0x9, 0x9]),
                                       (102, 880, "line blanking (pattern row 0 of this line)", [0x0, 0x0, 0x9, 0x9]),
                                       (105, 1000, "line blanking (pattern row 3 of this line, 34h -> page 1)", [0x9, 0x9, 0x9, 0x9])):
            end, pal = _palette_after_mode700(emu, 0x25, line, col, cg0)
            h.check(pal == want, f"palette after mode 700, return in the {where} "
                                 f"(M-cycle end {end}): entries 3, 1, 2, 0 = {pal}, expected {want}")
        end, pal = _palette_after_mode700(emu, 0x25, 100, 40, "00" * 8)
        h.check(pal == [0x0, 0x0, 0x0, 0x0], f"palette after mode 700, CG-RAM of character 0 = 00h, return in the left border "
                                            f"(M-cycle end {end}): entries 3, 1, 2, 0 = {pal}, expected 0, 0, 0, 0")
        # krátký pobyt v režimu MZ-700 mimo okno (měření 19 a 20): bajt roviny II na offsetu 1000h
        for byte, want in ((0x61, [0xE, 0xE, 0x9, 0x9]), (0x13, [0x9, 0x9, 0xB, 0xB])):
            emu.call("io_write", {"port": 0x00CE, "value": 0x00})
            emu.call("mem_write", {"addr": 0x3100, "data_hex": "dbe0" "3e02d3cc" "3e%02x" "320090" "3e01d3cc" "dbe1" "18fe" % byte})
            emu.call("set_register", {"reg": "PC", "value": 0x3100})
            emu.call("run", {"frames": 1})
            for enter, line, col, where in (((100, 800), 100, 880, "the same line blanking"),
                                            ((100, 1000), 101, 40, "the left border of the next line")):
                end, pal = _palette_after_mode700(emu, 0x25, line, col, "0f" * 8, enter=enter)
                h.check(pal == want, f"palette after a short mode 700 stay entered at {enter[0]}/{enter[1]}, return in {where} "
                                     f"(M-cycle end {end}), plane II byte at 1000h = {byte:02X}h: entries 3, 1, 2, 0 = {pal}, expected {want}")
        end, pal = _palette_after_mode700(emu, 0x25, 100, 880, "0f" * 8, enter=(100, 400))
        h.check(pal != [0x9, 0x9, 0xB, 0xB], f"palette after mode 700 entered inside the window, return in the line blanking "
                                            f"(M-cycle end {end}): entries 3, 1, 2, 0 = {pal}, not the plane II byte (9, 9, B, B)")
        # meze zapnutí za oknem (měření 21): rovina II celá A5h & 77h = 25h, jen offset 1000h = 61h;
        # buňka 39 (25h) od E 771, klidové čtení (61h) od E 787, předtím čtvrté čtení režimu MZ-700
        # (CG-RAM na 0C000h zůstane namapovaná, vzory znaků se do ní pak píšou z MCP)
        emu.call("io_write", {"port": 0x00CE, "value": 0x00})
        emu.call("mem_write", {"addr": 0x3100, "data_hex": "dbe0" "3e02d3cc" "3e02d3cd" "210080" "3625" "110180" "013f1f" "edb0"
                                                           "3e61" "320090" "3e01d3cc" "3e01d3cd" "18fe"})
        emu.call("set_register", {"reg": "PC", "value": 0x3100})
        emu.call("run", {"frames": 8})
        for enter, want, what in (((755, 770), [0x0, 0x0, 0xF, 0xF], "the fourth read of mode 700"),
                                  ((771, 786), [0xA, 0xA, 0xD, 0xD], "the plane II byte of cell 39"),
                                  ((787, 802), [0xE, 0xE, 0x9, 0x9], "the plane II byte at 1000h")):
            for line, col in ((100, 880), (101, 40)):
                end, pal = _palette_after_mode700(emu, 0x25, line, col, "0f" * 8, enter=(100, *enter))
                h.check(pal == want, f"palette after mode 700 entered at 100/{enter[0]}-{enter[1]}, return at {line}/{end}: "
                                     f"entries 3, 1, 2, 0 = {pal}, expected {want} ({what})")
        # 12 - zápis znaku těsně před canvasem (řádek 100 = řádek textu 6, řádek vzoru 6)
        emu.call("io_write", {"port": 0x00CE, "value": 0x08})
        emu.call("mem_write", {"addr": 0xD800, "data_hex": "70" * 1000})
        emu.call("mem_write", {"addr": 0xC000, "data_hex": "00" * 8 + "ff" * 8})
        for cell in (0, 1):
            x = 154 + 16 * cell
            for e_min, e_max, shown in ((119, 128, True), (129, 138, False), (144, 153, False)):
                end, row, after = _text_write(emu, 100, e_min, e_max, "77", 35, {"HL": 0xD0F0 + cell, "AF": 0x0100})
                h.check((row[x:x + 16] == after[x:x + 16]) == shown and after[x] != after[x + 40],
                        f"character written to cell {cell} with M-cycle end {end} shows "
                        f"{'on the same line' if shown else 'only from the next line'}")
                h.check(row[x + 40:792] == after[x + 40:792], f"the rest of the line is not affected (M-cycle end {end})")
        end, row, after = _text_write(emu, 100, 129, 138, "e5", 40, {"HL": 0x0101, "SP": 0xD0F2})
        h.check(row[154:186] == [row[200]] * 32 and after[154:186] == [after[154]] * 32 and after[154] != after[200],
                f"PUSH to cells 0 and 1 (M-cycle ends {end} and {end + 15}) shows only from the next line in both cells")
        emu.call("set_register", {"reg": "SP", "value": 0x10F0})
        # přepnutí mezi DMD 08h a 0Ch uvnitř řádku (měření 19, test 2): nový režim od hrany registru,
        # mezi hranou a novým režimem přechodové body ze staré buňky
        emu.call("io_write", {"port": 0x00CE, "value": 0x08})
        emu.call("mem_write", {"addr": 0xD000, "data_hex": "".join("%02x" % ((i * 7 + 3) & 0xFF) for i in range(1000))})
        emu.call("mem_write", {"addr": 0xD800, "data_hex": "".join("%02x" % ((i * 37 + 0x15) & 0x77) for i in range(1000))})
        emu.call("mem_write", {"addr": 0xC000, "data_hex": "".join("%02x" % ((i * 73 + (i >> 3)) & 0xFF) for i in range(0x800))})
        for col in (380, 389, 398, 407):
            end, px, old, new = _mode700_variant_switch(emu, 0x08, 0x0C, 100, col)
            edge = 148 + -(-(end - 14 - 148) // 16) * 16
            h.check(px[154:edge] == old[154:edge] and px[edge + 4:792] == new[edge + 4:792],
                    f"DMD 08h -> 0Ch inside a line (M-cycle end {end}): mode 08h up to column {edge - 1}, mode 0Ch from {edge + 4}")
            h.check([px[edge], px[edge + 1], px[edge + 2]] == [old[edge], old[edge + 2], old[edge + 4]],
                    f"DMD 08h -> 0Ch inside a line (M-cycle end {end}): columns {edge} to {edge + 2} carry the next three pattern bits")
            end, px, old, new = _mode700_variant_switch(emu, 0x0C, 0x08, 100, col)
            edge = 148 + -(-(end - 14 - 148) // 16) * 16
            h.check(px[154:edge] == old[154:edge] and px[edge + 6:794] == new[edge + 6:794],
                    f"DMD 0Ch -> 08h inside a line (M-cycle end {end}): mode 0Ch up to column {edge - 1}, mode 08h from {edge + 6}")
            h.check(px[edge:edge + 6] == [old[edge], old[edge], old[edge + 1], old[edge + 1], old[edge + 2], old[edge + 2]],
                    f"DMD 0Ch -> 08h inside a line (M-cycle end {end}): columns {edge} to {edge + 5} carry three bits of mode 0Ch, 2 px each")
        emu.call("io_write", {"port": 0x00CE, "value": 0x08})
        end, pal = _palette_after_mode700(emu, 0x25, 270, 400)
        h.check(pal == [0xA, 0xA, 0xD, 0xD], f"palette after mode 700, return below the canvas in the visible "
                                            f"width (M-cycle end {end}): entries 3, 1, 2, 0 = {pal}")
        emu.call("io_write", {"port": 0x00CE, "value": 0x00})
        emu.call("io_write", {"port": 0xE0, "value": 0})
        emu.call("io_write", {"port": 0xE1, "value": 0})
        # 13 až 15 - zápis scrollu, přepnutí 00h <-> 0Ch a vstup do režimu MZ-700 uvnitř řádku (řádek 109 = řádek canvasu 63)
        for v in (0x00, 0x11, 0x22, 0x34, 0x40):
            emu.call("io_write", {"port": 0xF0, "value": v})
        planes = _graphics_bytes(emu)
        colors = _colors(emu, 109)
        _scroll_mixed_cell(emu, planes, colors, 109)
        _mode0c_switch(emu, planes, colors, 109)
        _mode700_entry_points(emu, planes, colors, 109)
        ok = True
        return True
    except h.TestFailure as e:
        print(f"  FAILED: {e}")
        return False
    finally:
        if emu is not None:
            emu.close()
        # po úspěchu smazat, po selhání nechat k rozboru (cesta se vypíše)
        emu_test_proc.tmpdir_finish(tmp, ok)


def main():
    """Vstupní bod: najde binárku MZ-800 a spustí test."""
    emu_test_proc.install(deadline_s=280)
    exe = h._find_exe("mz800emu")
    if exe is None:
        print(_("SKIP: mz800emu binary not found"))
        return 77
    ok = run(exe)
    print("\nRESULT:", "PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
