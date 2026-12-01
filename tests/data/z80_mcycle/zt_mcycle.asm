; zt_mcycle.asm - měřicí program pro MZ-800: ve kterém T-stavu instrukce Z80 čte
;
; Otázka: jádro cpu-z80 v mz800new (do b540e521) počítá u přístupu na sběrnici jen
; délky předchozích přístupů (M1 4 T, paměť 3 T, I/O 4 T), vnitřní takty instrukce
; přičte až na jejím konci. Zilog UM0080 uvádí u některých instrukcí delší M-cykly
; (INI/IND/INIR 16 = 4, 5, 3, 4; LD r,(IX+d) 19 = 4, 4, 3, 5, 3; BIT b,(IX+d) 20 =
; 4, 4, 3, 5, 4). Je-li to tak, čte skutečný procesor později, než emulátor předpokládá.
;
; Princip (gen_zt.py): referenční čtení HBLN (bit 7 0E008h v režimu MZ-700) a po pevném
; úseku měřená instrukce, která HBLN čte znovu. Smyčka 1136 průchodů s délkou nesoudělnou
; s řádkem projde každou fázi řádku právě jednou; počet průchodů, kdy se bity liší, je
; 2 * d, d = vzdálenost obou čtení v px (1 T = 5 px). Program vypíše d.
;
; Sloupce: ZI = d podle délek M-cyklů Zilog UM0080, EM = d podle jádra emulátoru
; b540e521, R1 a R2 = naměřené d ve dvou bězích (musí být shodné). Liché číslo průchodů
; (nemělo by nastat) je označeno '/' za číslem.
;
; Kontrolní řádky (ZI = EM): LDA NN, CP HL, IN A N, IN A C, CPI. Rozhodující: INI, IND,
; INIR B1, LDA IX, BIT7 IX.
;
; Překlad: python gen_zt.py zt_loops.inc
;          pasmo --bin zt_mcycle.asm zt_mcycle.bin
;          MZF s hlavičkou "MZ800 Z80 MCYCLE", zavedení i start 2000h
;
; Paměť: program 2000h, zásobník 3FF0h. Přerušení zakázaná, režim MZ-700 (vinit).
; Čte jen 0E008h (stav GDG) a port 0CEh (stav GDG), zapisuje jen do RAM.

        org 2000h

KEYPA   equ 0E000h              ; 8255 PA: sloupec klávesnice
KEYPB   equ 0E001h              ; 8255 PB: čtení sloupce (stisk = 0)
STACK   equ 3FF0h
ROWT    equ 0D000h + 4 * 40     ; první řádek tabulky
ROWS    equ 0D000h + 20 * 40    ; stavový řádek

start:
        di
        ld      sp, STACK
        call    vinit
        call    showmenu
        ld      hl, ROWS
        ld      de, s_ready
        call    puts
main:
        call    waitrel
        call    waitkey         ; A = 0 až 7 (klávesy 1 až 8)
        or      a
        jr      nz, main
        call    runall
        jr      main

; ---------------------------------------------------------------------------
; runall: všechny testy dvakrát, výsledky do RES1/RES2 a na obrazovku.
;   Mění: AF, BC, DE, HL, IX, IY, alternativní BC.
; ---------------------------------------------------------------------------
runall:
        ld      hl, ROWS
        ld      de, s_run
        call    puts
        ld      hl, RES1
        ld      (resptr), hl
        call    pass
        ld      hl, RES2
        ld      (resptr), hl
        call    pass
        call    showres
        ld      hl, ROWS
        ld      de, s_done
        jp      puts

; pass: jeden běh všech testů; počty průchodů s rozdílem (IY) jako slova na (resptr).
pass:
        ld      hl, zttab
        ld      b, NTEST
ps1:    push    bc
        push    hl
        ld      e, (hl)
        inc     hl
        ld      d, (hl)
        ex      de, hl
        call    callhl          ; test: vrací IY = počet průchodů s rozdílem
        push    iy
        pop     de
        ld      hl, (resptr)
        ld      (hl), e
        inc     hl
        ld      (hl), d
        inc     hl
        ld      (resptr), hl
        pop     hl
        ld      bc, 13          ; délka položky zttab
        add     hl, bc
        pop     bc
        djnz    ps1
        ret

callhl: jp      (hl)

; showres: vypíše tabulku od řádku 4.
showres:
        ld      hl, ROWT
        ld      (cur), hl
        ld      ix, zttab
        ld      a, 0
        ld      (tno), a
sr1:    ld      hl, (cur)
        ld      a, (tno)
        call    nib
        ld      a, ' '
        call    putc
        push    ix
        pop     de
        inc     de
        inc     de
        inc     de
        inc     de
        ld      b, 9
sr2:    ld      a, (de)
        call    putc
        inc     de
        djnz    sr2
        ld      a, ' '
        call    putc
        ld      a, (ix + 2)
        ld      e, a
        ld      d, 0
        call    dec3            ; ZI
        ld      a, (ix + 3)
        ld      e, a
        ld      d, 0
        call    dec3            ; EM
        ld      a, (tno)
        add     a, a
        ld      e, a
        ld      d, 0
        push    de
        ld      iy, RES1
        add     iy, de
        call    resd            ; R1
        pop     de
        ld      iy, RES2
        add     iy, de
        call    resd            ; R2
        ld      (cur), hl
        ld      hl, (cur)
        call    newline
        ld      (cur), hl
        ld      de, 13
        add     ix, de
        ld      a, (tno)
        inc     a
        ld      (tno), a
        cp      NTEST
        jr      nz, sr1
        ret

; resd: slovo na (IY) = počet průchodů; vypíše počet / 2 a '/' při lichém počtu.
;   Vstup: HL = kurzor. Mění: AF, DE, HL (kurzor).
resd:   ld      e, (iy + 0)
        ld      d, (iy + 1)
        ld      a, e
        and     1
        push    af
        srl     d
        rr      e
        call    dec3n
        pop     af
        ld      a, ' '
        jr      z, rd1
        ld      a, '/'
rd1:    call    putc
        ld      a, ' '
        jp      putc

; dec3: DE (0 až 999) jako tři desítkové číslice a mezera. Mění: AF, DE, HL (kurzor).
dec3:   call    dec3n
        ld      a, ' '
        jp      putc

; dec3n: DE (0 až 999) jako tři desítkové číslice; od 1000 vypíše "---".
;   Vstup: HL = kurzor. Mění: AF, DE, HL (kurzor).
dec3n:  push    bc
        push    hl
        ld      h, d
        ld      l, e
        ld      bc, 1000
        or      a
        sbc     hl, bc
        pop     hl
        jr      nc, dnov
        ld      bc, 100
        call    digit
        ld      bc, 10
        call    digit
        ld      a, e
        call    nib
        pop     bc
        ret
dnov:   ld      a, '-'
        call    putc
        call    putc
        call    putc
        pop     bc
        ret

; digit: vypíše číslici DE / BC (0 až 9), DE = zbytek. Mění: AF, DE.
digit:  ld      a, 0
dg1:    ex      de, hl
        or      a
        sbc     hl, bc
        ex      de, hl
        jr      c, dg2
        inc     a
        jr      dg1
dg2:    ex      de, hl
        add     hl, bc
        ex      de, hl
        jp      nib

; ---------------------------------------------------------------------------
; Pomocné rutiny (jako joy_bus.asm)
; ---------------------------------------------------------------------------

showmenu:
        ld      hl, VRAM
        ld      de, menu
mn1:    ld      a, (de)
        cp      0Dh
        ret     z
        call    puts
        inc     de
        call    newline
        jr      mn1

dly10ms:
        push    de
        ld      de, 1364
d10a:   dec     de
        ld      a, d
        or      e
        jr      nz, d10a
        pop     de
        ret

waitkey:
        ld      a, 0F5h
        ld      (KEYPA), a
        ld      a, (KEYPB)
        cpl
        or      a
        jr      z, waitkey
        ld      b, 0
wk1:    rlca
        jr      c, wk2
        inc     b
        jr      wk1
wk2:    ld      a, b
        ret

waitrel:
        ld      a, 0F5h
        ld      (KEYPA), a
        ld      a, (KEYPB)
        cpl
        or      a
        jr      nz, waitrel
        call    dly10ms
        jp      dly10ms

; Proměnné
cur:    dw      0
resptr: dw      0
tno:    db      0
SCRATCH: db     0
RES1:   ds      32
RES2:   ds      32

menu:   db      "MZ-800 Z80 M-CYCLE READ POSITION", 0Dh
        db      "1 RUN - D IN PX BETWEEN TWO HBLN READS", 0Dh
        db      "ZI ZILOG UM0080  EM EMULATOR  R1 R2 HW", 0Dh
        db      "N INSTR     ZI  EM  R1   R2", 0Dh
        db      0Dh
s_ready: db     "PRESS 1                ", 0Dh
s_run:  db      "RUNNING                ", 0Dh
s_done: db      "DONE - PRESS 1         ", 0Dh

        include "zt_loops.inc"
        include "vram_common.inc"
progend:
