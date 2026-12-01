#!/usr/bin/env python3
"""Generátor měřicích smyček zt_loops.inc pro zt_mcycle.asm (poloha čtení v instrukci Z80).

Každý test je smyčka 1136 průchodů. V průchodu se přečte referenční HBLN instrukcí
``LD A,(0E008h)`` (režim MZ-700, bit 7 = HBLN, čtení je poslední M-cyklus instrukce)
a po pevném úseku měřená instrukce, která HBLN čte znovu (0E008h nebo port 0CEh). Délka
průchodu L je lichá a není násobkem 71, takže 5 * L je nesoudělné s 1136 a fáze vůči
řádku (1136 px) projde během 1136 průchodů každý pixel právě jednou. Počet průchodů,
ve kterých se oba bity liší, je pak přesně 2 * d (dvě hrany HBLN na řádek), kde d je
vzdálenost obou čtení v px.

Předpověď d = 5 * (T instrukcí mezi oběma instrukcemi + T, ve kterém měřená instrukce
dokončí čtecí M-cyklus). Sloupec ZI podle délek M-cyklů v Zilog UM0080 (čtení na konci
svého M-cyklu, vnitřní takty M-cyklu až za ním), sloupec EM podle jádra cpu-z80
v mz800new b540e521 (vnitřní takty před čtením se nepočítají).

Výstup: zt_loops.inc (pasmo). Spuštění: python gen_zt.py zt_loops.inc
"""

import sys

SCR = "SCRATCH"      # pomocný bajt v RAM (cíl INI/IND/INIR)
LOOPS = 1136

#: Společný konec průchodu: rozdíl bitů do IY, počitadlo průchodů v alternativním BC.
#: Vstup: bit 7 A = HBLN z měřené instrukce, E = reference.
TAIL = [("xor e", 4), ("rlca", 4), ("and 1", 7), ("ld e,a", 4), ("ld d,0", 7),
        ("add iy,de", 15)]
LOOPEND = [("exx", 4), ("dec bc", 6), ("ld a,b", 4), ("or c", 4), ("exx", 4)]
JP_T = 10
REF = [("ld a,(0E008h)", 13), ("ld e,a", 4)]
#: Výsledek z příznaků: bit 7 F (S) do bitu 7 A.
FLAGS_S = [("push af", 11), ("pop bc", 10), ("ld a,c", 4)]
#: Výsledek z příznaku Z instrukce BIT 7: Z = not HBLN, bit 6 F -> bit 7 A, negace.
FLAGS_NZ = [("push af", 11), ("pop bc", 10), ("ld a,c", 4), ("rlca", 4), ("cpl", 4)]

# (název 9 znaků, příprava před referencí, mezi referencí a testem, test, T testu,
#  T konce čtení podle Zilogu, podle emulátoru, zpracování výsledku)
TESTS = [
    ("LDA NN   ", [], [], "ld a,(0E008h)", 13, 13, 13, []),
    ("CP HL    ", [("ld hl,0E008h", 10)], [("ld a,7Fh", 7)], "cp (hl)", 7, 7, 7, FLAGS_S),
    ("IN A N   ", [], [], "in a,(0CEh)", 11, 11, 11, []),
    ("IN A C   ", [("ld bc,00CEh", 10)], [], "in a,(c)", 12, 12, 12, []),
    ("CPI      ", [("ld hl,0E008h", 10)], [("ld a,7Fh", 7)], "cpi", 16, 11, 11, FLAGS_S),
    ("INI      ", [("ld bc,01CEh", 10), ("ld hl," + SCR, 10)], [], "ini", 16, 13, 12,
     [("ld a,(" + SCR + ")", 13)]),
    ("IND      ", [("ld bc,01CEh", 10), ("ld hl," + SCR, 10)], [], "ind", 16, 13, 12,
     [("ld a,(" + SCR + ")", 13)]),
    ("INIR B1  ", [("ld bc,01CEh", 10), ("ld hl," + SCR, 10)], [], "inir", 16, 13, 12,
     [("ld a,(" + SCR + ")", 13)]),
    ("LDA IX   ", [("ld ix,0E008h", 14)], [], "ld a,(ix+0)", 19, 19, 14, []),
    ("BIT7 IX  ", [("ld ix,0E008h", 14)], [], "bit 7,(ix+0)", 20, 19, 17, FLAGS_NZ),
]


def tsum(lst):
    return sum(t for _, t in lst)


def main():
    out = open(sys.argv[1], "w", encoding="utf-8", newline="\n")
    w = out.write
    w("; zt_loops.inc - generováno gen_zt.py, neupravovat ručně\n\n")
    w(f"NTEST   equ {len(TESTS)}\n\n")
    table = []
    for k, (name, setup, mid, instr, t_ins, t_zi, t_em, post) in enumerate(TESTS):
        base = (tsum(setup) + tsum(REF) + tsum(mid) + t_ins + tsum(post) + tsum(TAIL)
                + tsum(LOOPEND) + JP_T)
        # výplň: NOP (4) a CP 0 (7), aby L bylo liché a ne násobek 71
        pad = []
        L = base
        while L % 2 == 0 or L % 71 == 0:
            if L % 2 == 0:
                pad.append(("cp 0", 7))
                L += 7
            else:
                pad.append(("nop", 4))
                L += 4
        d_zi = 5 * (tsum(REF[1:]) + tsum(mid) + t_zi)
        d_em = 5 * (tsum(REF[1:]) + tsum(mid) + t_em)
        lbl = f"zt{k}"
        w(f"; test {k}: {name.strip()} - L = {L} T, d Zilog {d_zi} px, emulátor {d_em} px\n")
        w(f"{lbl}:\n")
        w("        ld iy,0\n")
        w("        exx\n")
        w(f"        ld bc,{LOOPS}\n")
        w("        exx\n")
        w(f"{lbl}l:\n")
        for a, _ in setup + REF + mid:
            w(f"        {a}\n")
        w(f"        {instr}\n")
        for a, _ in post + TAIL + pad + LOOPEND:
            w(f"        {a}\n")
        w(f"        jp nz,{lbl}l\n")
        w("        ret\n\n")
        table.append((lbl, name, d_zi, d_em))
    w("; tabulka: adresa testu, d Zilog (px), d emulátor (px), název 9 znaků\n")
    w("zttab:\n")
    for lbl, name, d_zi, d_em in table:
        w(f"        dw {lbl}\n        db {d_zi}, {d_em}, \"{name}\"\n")
    out.close()


if __name__ == "__main__":
    main()
