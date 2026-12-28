; ctc2_pulse.asm - MZ-800: kde a s jakým vektorem se přijme krátký pulz INT z CTC2 (IM 2)
;
; Doplňuje im2test.mzf (M. Hučík, 2017, konference #7028). Ten vyvolá jeden pulz a výsledek ukáže
; barvou okraje; tento program tentýž pulz opakuje 1024x v různých polohách proti snímku a vypíše
; vektory, návratové adresy (dolní bajt) a počet nepřijatých pulzů.
;
; Překlad: sjasmplus --raw=ctc2_pulse.bin ctc2_pulse.asm; hlavička MZF: typ 01h, zavedení a start 2000h
;
; Rozpoznání vektoru: jako im2_vector.asm (tabulka 5000h = de Bruijnova posloupnost, skluzavky
; na 6060h + h * 100h), ale skluzavka je INC B, protože C drží port 0D7h.
;
; Měří se v režimu MZ-800 (8253 a 8255 na portech 0D0h až 0D7h, jako im2test), výpis je v režimu
; MZ-700. Během měření (několik sekund) obrazovka nic užitečného neukazuje.
;
; Testy (kód na 7084h, podprogramy na 70DBh a 70DFh jako v im2test na 2084h, 20DBh a 20DFh):
;   0  CALL OFF  im2test: CALL "OUT2 = 1", CALL "OUT2 = 0"; přerušení PIO zakázané
;   1  CALL ON   totéž, PIO nastavené a povolené jako v im2test (vektory 50h a 60h)
;   2  OUT NOP   OUT (0D7h),A (OUT2 = 1) a 16x NOP
;   3  OUT OUT   OUT (C),D (OUT2 = 1), hned OUT (C),E (OUT2 = 0), 16x NOP; pulz 12 T
;   4  OUT LD    OUT (0D7h),A, LD A,0B0h, OUT (0D7h),A, 16x NOP; pulz 18 T
;   5  PC2 NOP   OUT2 = 1 předem, INT pustí až PC2: OUT (0D3h),A, 16x NOP
;
; Výpis: "n NÁZEV V vv cccc ..." = vektory, "  M mmmm R rr cccc ..." = nepřijaté pulzy a dolní
; bajty návratové adresy; tři nejčastější hodnoty, počty hex (0400 = 1024).
;
; Paměť: 2000h program, 3000h až 47FFh výsledky (test k na 3000h + k * 400h: vektory 256 slov,
; od +200h návratové adresy 256 slov), 4FF0h zásobník, 5000h tabulka IM 2, 5200h inverzní tabulka,
; 5300h značky výpisu, 6060h až 6F75h skluzavky, 7084h měřený kód.

        org 2000h

IM2T    equ 5000h
INVT    equ 5200h
MARK    equ 5300h
SLEDS   equ 6060h
CODE    equ 7084h
SUB0    equ 70DBh               ; LD A,0B0h / JR SUBW (OUT2 = 0)
SUB1    equ 70DFh               ; LD A,0B2h / OUT (0D7h),A / RET (OUT2 = 1)
RESULT  equ 3000h
STACK   equ 4FF0h
NTEST   equ 6
NSAMP   equ 1024
CTCCTL  equ 0D7h
PPICTL  equ 0D3h
PIOCA   equ 0FCh
PIOCB   equ 0FDh
PIODA   equ 0FEh
PIODB   equ 0FFh

start:
        di
        ld      sp, STACK
        xor     a
        out     (0CEh), a       ; režim MZ-800, 320x200
        out     (0E0h), a       ; RAM od 0000h, bez ROM a VRAM
        call    setup
        ld      ix, tests
        xor     a
        ld      (tno), a
ra1:    call    runtest
        ld      de, TSTLEN
        add     ix, de
        ld      a, (tno)
        inc     a
        ld      (tno), a
        cp      NTEST
        jr      nz, ra1
        call    vinit
        ld      de, s_title
        call    puts
        ld      ix, tests
        xor     a
        ld      (tno), a
pr1:    call    pline
        ld      de, TSTLEN
        add     ix, de
        ld      a, (tno)
        inc     a
        ld      (tno), a
        cp      NTEST
        jr      nz, pr1
        ld      a, 17
        call    rowaddr
        ld      de, s_done
        call    puts
stop:   jr      stop

; setup: PIO bez přerušení, PC2 = 0, OUT2 = 0, tabulky, skluzavky, I = 50h, IM 2. Mění vše.
setup:  call    piooff
        ld      a, 04h
        out     (PPICTL), a
        ld      a, 0B0h
        out     (CTCCTL), a
        ld      hl, im2tab
        ld      de, IM2T
        ld      bc, 257
        ldir
        ld      hl, invtab
        ld      de, INVT
        ld      bc, 256
        ldir
        ld      hl, RESULT
        ld      de, RESULT + 1
        ld      bc, NTEST * 400h - 1
        ld      (hl), 0
        ldir
        ld      b, 0            ; h = index stránky
        ld      hl, SLEDS
sl1:    push    hl
        ld      c, 16
sl2:    ld      (hl), 04h       ; INC B
        inc     hl
        dec     c
        jr      nz, sl2
        ld      (hl), 0F5h      ; PUSH AF
        inc     hl
        ld      (hl), 3Eh       ; LD A,h
        inc     hl
        ld      (hl), b
        inc     hl
        ld      (hl), 0C3h      ; JP isrcom
        inc     hl
        ld      (hl), low isrcom
        inc     hl
        ld      (hl), high isrcom
        pop     hl
        inc     h
        inc     b
        ld      a, b
        cp      16
        jr      nz, sl1
        ld      a, high IM2T
        ld      i, a
        im      2
        ret

; piooff: zákaz přerušení obou bran; dvakrát, kdyby automat PIO čekal druhý bajt. Mění: AF.
piooff: ld      a, 03h
        out     (PIOCA), a
        out     (PIOCA), a
        out     (PIOCB), a
        out     (PIOCB), a
        ret

; pioon: PIO jako v im2test: data 0, Mode 3 (vše výstup), 0B7h, maska 0, vektory 50h a 60h,
;   přerušení povolené. Mění: AF, BC.
pioon:  xor     a
        out     (PIODA), a
        ld      c, PIOCA
        call    pion1
        xor     a
        out     (PIODB), a
        ld      c, PIOCB
        call    pion1
        ld      a, 50h
        out     (PIOCA), a
        ld      a, 60h
        out     (PIOCB), a
        ld      a, 83h
        out     (PIOCA), a
        out     (PIOCB), a
        ret
pion1:  ld      a, 0CFh
        out     (c), a
        xor     a
        out     (c), a
        ld      a, 0B7h
        out     (c), a
        xor     a
        out     (c), a
        ret

; runtest: test tno (IX = položka tests): zkopíruje kód, pustí NSAMP pulzů, sečte výsledky.
runtest:
        ld      hl, CODE        ; oblast kódu vyplnit NOP
        ld      de, CODE + 1
        ld      bc, 0FFh - low CODE
        ld      (hl), 0
        ldir
        ld      l, (ix + 0)
        ld      h, (ix + 1)
        ld      c, (ix + 2)
        ld      b, 0
        ld      de, CODE
        ldir
        ld      hl, subs
        ld      de, SUB0
        ld      bc, subsend - subs
        ldir
        ld      a, (tno)
        add     a, a
        add     a, a
        add     a, high RESULT
        ld      h, a
        ld      l, 0
        ld      (curhist), hl
        ld      hl, 0
        ld      (miss), hl
        ld      hl, NSAMP
        ld      (count), hl
        ld      a, (ix + 3)
        and     1
        call    nz, pioon
        ld      (drvsp), sp
smp:    ld      a, 04h          ; klid: PC2 = 0, OUT2 = 0
        out     (PPICTL), a
        ld      a, 0B0h
        out     (CTCCTL), a
        ld      a, (ix + 3)
        and     2
        jr      nz, smp2
        ld      a, 05h          ; testy 0 až 4: PC2 = 1, čeká se na OUT2
        out     (PPICTL), a
        ld      a, 0B2h
        jr      smp3
smp2:   ld      a, 0B2h         ; test 5: OUT2 = 1, čeká se na PC2
        out     (CTCCTL), a
        ld      a, 05h
smp3:   ld      e, a
        ld      hl, phase       ; posun proti snímku, 13 T na krok
        inc     (hl)
        ld      b, (hl)
smp4:   djnz    smp4
        ld      a, e            ; bajt prvního OUT
        ld      c, CTCCTL
        ld      d, 0B2h
        ld      e, 0B0h
        ei
        jp      CODE            ; B = 0

; missed: měřený kód doběhl bez přerušení (konec za 16 NOP).
missed: di
        ld      hl, (miss)
        inc     hl
        ld      (miss), hl
        jr      next

; isrcom: ze skluzavky; na zásobníku AF, pod ním návratová adresa. A = h, B = 16 - j.
isrcom: rlca
        rlca
        rlca
        rlca
        ld      e, a
        ld      a, 16
        sub     b
        and     0Fh
        or      e
        ld      l, a
        ld      h, high INVT
        ld      a, (hl)
        ld      hl, (curhist)
        call    hinc
        pop     af
        pop     hl              ; návratová adresa
        ld      a, l
        ld      hl, (curhist)
        inc     h
        inc     h
        call    hinc
next:   ld      sp, (drvsp)
        ld      hl, (count)
        dec     hl
        ld      (count), hl
        ld      a, h
        or      l
        jr      nz, smp
        ld      a, 04h
        out     (PPICTL), a
        ld      a, 0B0h
        out     (CTCCTL), a
        call    piooff
        ld      hl, (miss)
        ld      (ix + 4), l
        ld      (ix + 5), h
        ret

; hinc: zvýší 16bitový čítač HL + 2 * A. Mění: AF, DE, HL.
hinc:   ld      e, a
        ld      d, 0
        ex      de, hl
        add     hl, hl
        add     hl, de
        inc     (hl)
        ret     nz
        inc     hl
        inc     (hl)
        ret


; pline: dva řádky výsledku testu tno (IX = položka tests).
pline:  ld      a, (tno)
        add     a, a
        add     a, 3
        call    rowaddr
        ld      a, (tno)
        add     a, '0'
        call    putc
        ld      a, ' '
        call    putc
        push    ix
        pop     de
        ld      bc, 6
        ex      de, hl
        add     hl, bc
        ex      de, hl
        call    puts
        ld      de, s_v
        call    puts
        ld      a, (tno)
        add     a, a
        add     a, a
        add     a, high RESULT
        ld      d, a
        ld      e, 0
        push    de
        call    top3
        ld      a, (tno)
        add     a, a
        add     a, 4
        call    rowaddr
        ld      de, s_m
        call    puts
        ld      a, (ix + 5)
        call    hex2n
        ld      a, (ix + 4)
        call    hex2n
        ld      de, s_r
        call    puts
        pop     de
        inc     d
        inc     d
        jp      top3

; rowaddr: HL = VRAM + A * 40. Mění: AF, B, DE, HL.
rowaddr:
        ld      hl, VRAM
        ld      de, 40
        or      a
        ret     z
        ld      b, a
rw1:    add     hl, de
        djnz    rw1
        ret


; top3: vypíše tři nejčetnější položky histogramu DE (256 slov) jako "VV CCCC ".
;   HL = kurzor. Mění: AF, BC, DE.
top3:   ld      (tbase), de
        push    hl
        ld      hl, MARK
        ld      de, MARK + 1
        ld      bc, 255
        ld      (hl), 0
        ldir
        pop     hl
        ld      b, 3
t3a:    push    bc
        push    hl
        call    findmax         ; A = index, DE = počet
        pop     hl
        ld      c, a
        ld      a, d
        or      e
        jr      z, t3none
        ld      a, c
        call    hex2
        ld      a, d
        call    hex2n
        ld      a, e
        call    hex2
        push    hl
        ld      h, high MARK
        ld      l, c
        ld      (hl), 1
        pop     hl
        jr      t3n
t3none: ld      de, s_none
        call    puts
t3n:    pop     bc
        djnz    t3a
        ret

; findmax: nejvyšší neoznačený čítač histogramu tbase. Vrací A = index, DE = počet
;   (při shodě první index). Mění: AF, C, DE, HL.
findmax:
        ld      hl, (tbase)
        ld      de, 0
        xor     a
        ld      (bidx), a
        ld      c, 0
fm1:    push    de              ; nejlepší počet
        ld      e, (hl)
        inc     hl
        ld      d, (hl)
        inc     hl              ; DE = čítač c
        push    hl
        ld      h, high MARK
        ld      l, c
        ld      a, (hl)
        pop     hl
        or      a
        jr      nz, fmskip
        ex      (sp), hl        ; HL = nejlepší, na zásobníku ukazatel
        push    hl
        or      a
        sbc     hl, de
        pop     hl
        jr      nc, fmkeep      ; nejlepší >= čítač
        ld      h, d
        ld      l, e
        ld      a, c
        ld      (bidx), a
fmkeep: ex      (sp), hl
        pop     de
        jr      fmnext
fmskip: pop     de
fmnext: inc     c
        jr      nz, fm1
        ld      a, (bidx)
        ret

; hex2n: A jako dvě hex číslice bez mezery. Mění: AF.
hex2n:  push    af
        rrca
        rrca
        rrca
        rrca
        call    nib
        pop     af
        jp      nib


; subs: kopie ctc2_out0 a ctc2_out1 z im2test (LD A,0B0h / JR / LD A,0B2h / OUT / RET)
subs:   db      3Eh, 0B0h, 18h, 02h, 3Eh, 0B2h, 0D3h, 0D7h, 0C9h
subsend:

c_call: nop                     ; 84h
        call    SUB1            ; 85h
        call    SUB0            ; 88h
        ds      16, 0
        jp      missed
c_calle:
c_nop:  out     (CTCCTL), a     ; 84h
        ds      16, 0
        jp      missed
c_nope:
c_oo:   out     (c), d          ; 84h
        out     (c), e          ; 86h
        ds      16, 0
        jp      missed
c_ooe:
c_old:  out     (CTCCTL), a     ; 84h
        ld      a, 0B0h         ; 86h
        out     (CTCCTL), a     ; 88h
        ds      16, 0
        jp      missed
c_olde:
c_pc2:  out     (PPICTL), a     ; 84h
        ds      16, 0
        jp      missed
c_pc2e:

; tests: kód, délka, příznaky (1 = PIO jako im2test, 2 = INT pouští PC2), nepřijaté, název
TSTLEN  equ 15
tests:  dw      c_call
        db      c_calle - c_call, 0, 0, 0, "CALL OFF", 0Dh
        dw      c_call
        db      c_calle - c_call, 1, 0, 0, "CALL ON ", 0Dh
        dw      c_nop
        db      c_nope - c_nop, 0, 0, 0, "OUT NOP ", 0Dh
        dw      c_oo
        db      c_ooe - c_oo, 0, 0, 0, "OUT OUT ", 0Dh
        dw      c_old
        db      c_olde - c_old, 0, 0, 0, "OUT LD  ", 0Dh
        dw      c_pc2
        db      c_pc2e - c_pc2, 2, 0, 0, "PC2 NOP ", 0Dh

tno:    db      0
phase:  db      0
curhist: dw     0
count:  dw      0
miss:   dw      0
drvsp:  dw      0
tbase:  dw      0
bidx:   db      0

s_title: db     "MZ-800 CTC2 INT PULSE TEST", 0Dh
s_v:    db      " V ", 0Dh
s_m:    db      "  M ", 0Dh
s_r:    db      "    R ", 0Dh
s_none: db      "-- ---- ", 0Dh
s_done: db      "DONE", 0Dh

        include "../im2_vector/im2_tables.inc"
        include "../im2_vector/vram_common.inc"
progend:
