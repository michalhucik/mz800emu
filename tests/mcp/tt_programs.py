"""Sdílené testovací programy pro krokování zpět (série step-back).

Každý program je slovník ``{"name", "blocks": [(adresa, hex), ...],
"pc": start}`` pro MZ-800; testy ho nahrají ``mem_write`` a nastaví PC.
Programy pokrývají to, na čem se krok zpět nejčastěji splete:

  loop      čítač v registrech a paměti, DJNZ, skoky
  block     LDIR přes desítky bajtů (iterace jsou kroky), DJNZ
  halt_im2  HALT, přerušení IM 2 z CTC2, obsluha s RETI, EI těsně před HALT
  calls     vnořené CALL a RET, PUSH a POP, podmíněný CALL a RET
  midframe  zápisy palety (port 0F0h) během snímku: obraz rozpracovaného
            snímku závisí na tom, kdy se který řádek vykreslil; instrukce OUT
            na rozdíl od zápisu do PSG nedorovnává čas uvnitř instrukce
  psgout    zápisy do PSG (port 0F2h)
  vramrw    čtení a zápis v oblasti D000h (na MZ-700 VRAM s čekáním)
  border    zápisy na port 0CFh (OUT (C),r): dorovnání času uvnitř
            instrukce, krok zpět musí zastavit hned za ní

Žádný test sám o sobě. Výstup anglicky.
"""

#: Smyčka: LD HL,4000h; LD B,20h; INC A; INC (HL); INC HL; DJNZ -5; JR na začátek.
LOOP = {
    "name": "loop",
    "blocks": [(0x3000, "210040" "0620" "3C" "34" "23" "10FB" "18F4")],
    "pc": 0x3000,
}

#: LD HL,4000h; LD DE,4200h; LD BC,0040h; LDIR; LD B,10h; DJNZ $; JR na začátek.
BLOCK = {
    "name": "block",
    "blocks": [(0x3000, "210040" "110042" "014000" "EDB0" "0610" "10FE" "18EF")],
    "pc": 0x3000,
}

#: Trvalé INT z CTC2 v IM 2 (vzor test_replay_goto.py): DI; IM 2; I = 32h;
#: CT1 režim 2, CT2 režim 0; smyčka LD HL,4000h; LD DE,4100h; LD BC,10h;
#: LDIR; EI; HALT; JR. Obsluha na 3434h: INC D; RETI. Tabulka 3200h..3300h.
HALT_IM2 = {
    "name": "halt_im2",
    "blocks": [
        (0x3200, "34" * 257),
        (0x3434, "14" "ED4D"),
        (0x3000, "F3" "ED5E" "3E32" "ED47"
                 "3E04" "3203E0"
                 "3E74" "3207E0" "3E02" "3205E0" "AF" "3205E0"
                 "3EB0" "3207E0" "3E01" "3206E0" "AF" "3206E0"
                 "3E05" "3203E0"
                 "0600" "10FE"
                 "210040" "110041" "011000" "EDB0" "FB" "76" "18F1"),
    ],
    "pc": 0x3000,
}

#: 3000h: LD SP,5000h; CALL 3100h; CALL NZ,3100h; JR 3003h (RST se nepoužívá,
#: vede do ROM).
#: 3100h: PUSH AF; CALL 3200h; POP AF; RET.  3200h: INC A; RET Z; INC A; RET.
CALLS = {
    "name": "calls",
    "blocks": [
        (0x3000, "310050" "CD0031" "C40031" "18F8"),
        (0x3100, "F5" "CD0032" "F1" "C9"),
        (0x3200, "3C" "C8" "3C" "C9"),
    ],
    "pc": 0x3000,
}

#: 3000h: LD A,0; OUT (0F0h),A; INC A; AND 0Fh; LD B,28h; DJNZ $; JR 3002h.
#: Paletu po resetu (DMD 0) mění několikrát za řádek rastru.
MIDFRAME = {
    "name": "midframe",
    "blocks": [(0x3000, "3E00" "D3F0" "3C" "E60F" "0628" "10FE" "18F5")],
    "pc": 0x3000,
}

#: 3000h: LD A,9Fh; OUT (0F2h),A; LD B,3; DJNZ $; JR 3002h. Zápis do PSG
#: (kanál 0 ztlumený) dorovnává čas uvnitř instrukce (insideop s čekacími
#: stavy PSG); krok zpět na hranici hned za OUT ověřuje pauzu "za instrukcí".
PSGOUT = {
    "name": "psgout",
    "blocks": [(0x3000, "3E9F" "D3F2" "0603" "10FE" "18F8")],
    "pc": 0x3000,
}

#: 3000h: LD HL,0D000h; LD A,(HL); INC L; LD (HL),A; JR 3003h. Čtení a zápis
#: v oblasti D000h: na MZ-700 je tam VRAM (čekání u VRAM, dorovnání času
#: uvnitř instrukce), na MZ-800 po resetu RAM.
VRAMRW = {
    "name": "vramrw",
    "blocks": [(0x3000, "2100D0" "7E" "2C" "77" "18FB")],
    "pc": 0x3000,
}

#: 3000h: DI; LD A,04h; LD (0E003h),A (PC2 = 0, linka INT maskovaná, jako
#: v halt_im2); LD BC,06CFh; OUT (C),L; OUT (C),H; INC L; JR 3009h. Zápisy
#: na port 0CFh (border na MZ-800) těsně za sebou, jako barevné pruhy
#: borderu, bez žádosti o přerušení. Zápis dorovnává čas uvnitř instrukce
#: (insideop) a událost přeplánuje; krok zpět na hranici hned za OUT tím
#: ověřuje pauzu "za instrukcí" (s aktivní linkou INT by ji vynutilo
#: přerušení a chyba by se neukázala).
BORDER = {
    "name": "border",
    "blocks": [(0x3000, "F3" "3E04" "3203E0" "01CF06" "ED69" "ED61" "2C" "18F9")],
    "pc": 0x3000,
}

ALL = [LOOP, BLOCK, HALT_IM2, CALLS, MIDFRAME, PSGOUT, VRAMRW, BORDER]


def load(emu, prog):
    """Nahraje program do RAM a nastaví PC (emulace v pauze)."""
    for addr, hexdata in prog["blocks"]:
        emu.call("mem_write", {"addr": addr, "data_hex": hexdata})
    emu.call("set_register", {"reg": "PC", "value": prog["pc"]})
