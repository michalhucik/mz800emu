; joy_bus.asm - měřicí program pro MZ-800: co CPU přečte na bitech 6 a 7 portů 0F0h a 0F1h
;
; Otázka (podnět mz-sw-atlas-cc 2026-12-01_193257, báze hw/17-joystick.md a hw/30):
;   Budič 74LS365 joysticku budí jen DT0 až DT5 (SM str. 35 a 44). Bity 6 a 7 nebudí nikdo.
;   Hypotéza HY: CPU na nich čte bity posledního bajtu, který šel po sběrnici (změřeno pro
;   IN A,(0A0h) a vektor IM 2, pro 0F0h ne). Před vstupním cyklem IN je to poslední bajt
;   instrukce:
;     IN A,(n)    DB nn   n = F0h/F1h -> bity 7 a 6 = 1 1 -> FFh
;     IN r,(C)    ED 40h až 78h (01rrr000) -> bity 7 a 6 = 0 1 -> 7Fh
;     INI/IND/INIR  ED A2h/AAh/B2h (10xxxxxx) -> bity 7 a 6 = 1 0 -> BFh
;   Emulátor mz800new a10f317d vrací vždy 0FFh (mz800_iorq.c, joy_read_byte()).
;   One Man Comando (IN L,(C), porovná celý bajt se 7Fh) počítá s 7Fh.
;
; Bez joysticku (nebo s joystickem v klidu) mají být bity 0 až 5 = 1. Strobe = PA4 (JOY0)
; a PA5 (JOY1) obvodu 8255, aktivní 0; podle SM str. 35 budí strobe jen společný vodič
; ovladače (COM, vývod 8), budič povolují AD0 a /JOY. Proto se měří se strobe i bez něj.
;
; Klávesa 1: tabulka. Každá buňka = 256 čtení; stálá hodnota "XX", nestálá "AND/OR".
;   Řádky 1 až 8 instrukce, sloupce F0OFF, F0ON, F1OFF, F1ON (port a strobe).
;   Kontrola na volném portu 0A0h (celý bajt nebuzený): HY A0h, 68h, A2h.
; Klávesa 2: živé čtení se strobe (pro zkoušku s připojeným joystickem), konec klávesou 1 až 8.
;
; Překlad: pasmo --bin joy_bus.asm joy_bus.bin
;          MZF s hlavičkou "MZ800 JOY BUS", zavedení i start 2000h
;
; Paměť (režim MZ-700, OUT 0E4h: RAM 1000h až 0CFFFh): program 2000h, zásobník 3FF0h.
; Port 0A0h musí být volný (použily ho už mz800_romwait a im2_vector).

        org 2000h

KEYPA   equ 0E000h              ; 8255 PA: sloupec klávesnice (bity 0 až 3), strobe PA4 a PA5
KEYPB   equ 0E001h              ; 8255 PB: čtení sloupce (stisk = 0)
PAOFF   equ 0F5h                ; PA4 = PA5 = 1: strobe neaktivní, sloupec 5 (klávesy 1 až 8)
PAON    equ 0C5h                ; PA4 = PA5 = 0: strobe JOY0 i JOY1
STACK   equ 3FF0h
FREEP   equ 0A0h                ; volný port pro kontrolu
NTEST   equ 8
TSTLEN  equ 13                  ; délka položky tabulky tests

ROWT    equ 0D000h + 4 * 40     ; první řádek tabulky
ROWC    equ 0D000h + 13 * 40    ; kontrola na volném portu
ROWS    equ 0D000h + 16 * 40    ; stavový řádek
ROWL    equ 0D000h + 18 * 40    ; živé čtení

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
        jr      z, key1
        dec     a
        jr      nz, main
        call    live
        jr      main
key1:   call    runtab
        jr      main

; ---------------------------------------------------------------------------
; runtab: změří a vypíše tabulku (řádky 4 až 11) a kontrolu na volném portu (13, 14).
;   Mění: AF, BC, DE, HL, IX.
; ---------------------------------------------------------------------------
runtab:
        ld      hl, ROWS
        ld      de, s_run
        call    puts
        ld      hl, ROWT
        ld      (cur), hl
        ld      ix, tests
        ld      a, 1
        ld      (tno), a
rt1:    ld      hl, (cur)
        ld      a, (tno)
        call    nib
        ld      a, ' '
        call    putc
        ld      e, (ix + 0)
        ld      d, (ix + 1)
        ld      (rdptr), de
        push    ix
        pop     de
        inc     de
        inc     de
        inc     de
        call    puts            ; jméno (9 znaků)
        ld      a, ' '
        call    putc
        ld      a, (ix + 2)
        call    hex2            ; hypotéza HY a mezera
        ld      (cur), hl
        ld      a, PAOFF
        ld      c, 0F0h
        call    cell
        ld      a, PAON
        ld      c, 0F0h
        call    cell
        ld      a, PAOFF
        ld      c, 0F1h
        call    cell
        ld      a, PAON
        ld      c, 0F1h
        call    cell
        ld      hl, (cur)
        call    newline
        ld      (cur), hl
        ld      de, TSTLEN
        add     ix, de
        ld      a, (tno)
        inc     a
        ld      (tno), a
        cp      NTEST + 1
        jr      nz, rt1
        ; kontrola: volný port 0A0h, celý bajt nebuzený
        ld      hl, ROWC
        ld      de, s_ctl
        call    puts
        ld      hl, ROWC + 40
        ld      de, s_inan
        call    puts
        ld      (cur), hl
        ld      hl, rd_ina0
        ld      (rdptr), hl
        ld      a, PAOFF
        ld      c, FREEP
        call    cell
        ld      hl, (cur)
        ld      de, s_inlc
        call    puts
        ld      (cur), hl
        ld      hl, rd_inlc
        ld      (rdptr), hl
        ld      a, PAOFF
        ld      c, FREEP
        call    cell
        ld      hl, (cur)
        ld      de, s_ini
        call    puts
        ld      (cur), hl
        ld      hl, rd_ini
        ld      (rdptr), hl
        ld      a, PAOFF
        ld      c, FREEP
        call    cell
        ld      hl, ROWS
        ld      de, s_done
        jp      puts

; ---------------------------------------------------------------------------
; cell: nastaví PA (A), 256krát zavolá čtecí rutinu (rdptr) s C = port, vypíše na (cur)
;   6 znaků: "XX    " (všechna čtení stejná) nebo "AA/OO " (AND a OR všech čtení).
;   Vstup: A = hodnota PA, C = port, (rdptr) = rutina. Po měření PA = PAOFF.
;   Mění: AF, BC, DE, HL, (cur). IX zachová.
; ---------------------------------------------------------------------------
cell:
        ld      (KEYPA), a
        ld      a, c
        ld      (port), a
        ld      a, 0FFh
        ld      (vand), a
        xor     a
        ld      (vor), a
        ld      (cnt), a        ; 0 = 256 opakování
ce1:    ld      a, (port)
        ld      c, a
        call    callrd
        call    acc
        ld      a, (cnt)
        dec     a
        ld      (cnt), a
        jr      nz, ce1
        ld      a, PAOFF
        ld      (KEYPA), a
        ld      hl, (cur)
        ld      a, (vor)
        ld      b, a
        ld      a, (vand)
        cp      b
        jr      nz, ce2
        call    hex2n
        ld      de, s_4sp
        call    puts
        jr      ce3
ce2:    call    hex2n
        ld      a, '/'
        call    putc
        ld      a, b
        call    hex2n
        ld      a, ' '
        call    putc
ce3:    ld      (cur), hl
        ret

; callrd: skok na čtecí rutinu (rdptr). Mění: HL a co mění rutina.
callrd: ld      hl, (rdptr)
        jp      (hl)

; acc: vand = vand AND A, vor = vor OR A. Zachová: A, BC, DE, HL.
acc:    push    hl
        push    af
        ld      hl, vand
        and     (hl)
        ld      (hl), a
        pop     af
        push    af
        inc     hl              ; vor následuje za vand
        or      (hl)
        ld      (hl), a
        pop     af
        pop     hl
        ret

; ---------------------------------------------------------------------------
; Čtecí rutiny. Vstup: C = port. Výstup: A = přečtený bajt. Mění: AF, B, HL.
; Měřená je vždy poslední instrukce IN; co jde po sběrnici před ní, je jen její kód.
; ---------------------------------------------------------------------------

; IN A,(n) s A = 00h (A8 až A15 = 00h)
rd_ina0:
        ld      a, c
        ld      (ri0 + 1), a
        xor     a
ri0:    in      a, (0)          ; operand se přepisuje
        ret

; IN A,(n) s A = 3Fh (A8 až A15 = 3Fh; kdyby šly bity 6 a 7 z horní adresy, vyjde 3Fh)
rd_ina3f:
        ld      a, c
        ld      (ri1 + 1), a
        ld      a, 3Fh
ri1:    in      a, (0)          ; operand se přepisuje
        ret

; IN A,(C) s B = 00h (ED 78h)
rd_inac0:
        ld      b, 00h
        in      a, (c)
        ret

; IN A,(C) s B = 0FFh (ED 78h)
rd_inacf:
        ld      b, 0FFh
        in      a, (c)
        ret

; IN L,(C) s B = 00h (ED 68h, jako One Man Comando)
rd_inlc:
        ld      b, 00h
        in      l, (c)
        ld      a, l
        ret

; INI s B = 01h (ED A2h)
rd_ini:
        ld      hl, buf
        ld      b, 01h
        ini
        ld      a, (buf)
        ret

; IND s B = 01h (ED AAh)
rd_ind:
        ld      hl, buf
        ld      b, 01h
        ind
        ld      a, (buf)
        ret

; INIR s B = 08h (ED B2h); prvních 7 bajtů započte do vand/vor přímo, vrátí osmý
rd_inir:
        ld      hl, buf
        ld      b, 08h
        inir
        ld      hl, buf
        ld      b, 7
rir1:   ld      a, (hl)
        call    acc
        inc     hl
        djnz    rir1
        ld      a, (hl)
        ret

; tests: rutina, hypotéza HY (bity 0 až 5 = 1, bity 7 a 6 z kódu instrukce), jméno 9 znaků
tests:  dw      rd_ina0
        db      0FFh, "INA-N A00", 0Dh
        dw      rd_ina3f
        db      0FFh, "INA-N A3F", 0Dh
        dw      rd_inac0
        db      7Fh,  "INA-C B00", 0Dh
        dw      rd_inacf
        db      7Fh,  "INA-C BFF", 0Dh
        dw      rd_inlc
        db      7Fh,  "INL-C B00", 0Dh
        dw      rd_ini
        db      0BFh, "INI   B01", 0Dh
        dw      rd_ind
        db      0BFh, "IND   B01", 0Dh
        dw      rd_inir
        db      0BFh, "INIR  B08", 0Dh

; ---------------------------------------------------------------------------
; live: dokud není stisknuta klávesa 1 až 8, čte se strobe porty 0F0h a 0F1h třemi
;   instrukcemi (IN A,(n), IN L,(C), INI) a vypisuje je na řádky 19 a 20.
;   Mění: AF, BC, DE, HL.
; ---------------------------------------------------------------------------
live:
        ld      hl, ROWS
        ld      de, s_live
        call    puts
        ld      hl, ROWL
        ld      de, s_lhdr
        call    puts
        call    waitrel
lv1:    ld      hl, ROWL + 40
        ld      (cur), hl
        ld      c, 0F0h
        call    lrow
        ld      hl, ROWL + 80
        ld      (cur), hl
        ld      c, 0F1h
        call    lrow
        ld      a, PAOFF
        ld      (KEYPA), a
        ld      a, (KEYPB)
        cpl
        or      a
        jr      z, lv1
        ld      hl, ROWS
        ld      de, s_ready
        jp      puts

; lrow: C = port; vypíše "PP " a tři hodnoty se strobe. Mění: AF, BC, DE, HL.
lrow:   ld      a, c
        ld      (port), a
        ld      hl, (cur)
        call    hex2
        ld      (cur), hl
        ld      a, PAON
        ld      (KEYPA), a
        ld      a, (port)
        ld      c, a
        call    rd_ina0
        call    lhex
        ld      a, (port)
        ld      c, a
        call    rd_inlc
        call    lhex
        ld      a, (port)
        ld      c, a
        call    rd_ini
        call    lhex
        ld      a, PAOFF
        ld      (KEYPA), a
        ret

; lhex: A na (cur) jako "XX    ". Mění: AF, DE, HL.
lhex:   ld      hl, (cur)
        call    hex2n
        ld      de, s_4sp
        call    puts
        ld      (cur), hl
        ret

; ---------------------------------------------------------------------------
; Pomocné rutiny (jako im2_vector.asm)
; ---------------------------------------------------------------------------

; hex2n: A jako dvě hex číslice bez mezery na (HL), HL += 2. Mění: AF.
hex2n:  push    af
        rrca
        rrca
        rrca
        rrca
        call    nib
        pop     af
        jp      nib

; showmenu: vypíše nabídku od začátku obrazovky. Mění: AF, DE, HL.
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

; dly10ms: zpoždění asi 10 ms při 3,55 MHz. Mění: AF.
dly10ms:
        push    de
        ld      de, 1364
d10a:   dec     de
        ld      a, d
        or      e
        jr      nz, d10a
        pop     de
        ret

; waitkey: čeká na stisk klávesy 1 až 8, vrací A = 0 až 7. Mění: AF, BC.
waitkey:
        ld      a, PAOFF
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

; waitrel: čeká na uvolnění kláves 1 až 8 a pak 20 ms. Mění: AF.
waitrel:
        ld      a, PAOFF
        ld      (KEYPA), a
        ld      a, (KEYPB)
        cpl
        or      a
        jr      nz, waitrel
        call    dly10ms
        jp      dly10ms

; Proměnné
cur:    dw      0               ; kurzor výpisu
rdptr:  dw      0               ; čtecí rutina pro cell
port:   db      0               ; měřený port
vand:   db      0               ; AND všech čtení buňky
vor:    db      0               ; OR všech čtení buňky (musí následovat za vand)
cnt:    db      0               ; čítač opakování
tno:    db      0               ; číslo řádku tabulky
buf:    ds      8               ; cíl INI, IND, INIR

menu:   db      "MZ-800 JOYSTICK PORT F0 F1 BUS TEST", 0Dh
        db      "1 TABLE  2 LIVE  NO JOYSTICK NEEDED", 0Dh
        db      "HY - BITS 6 7 FROM LAST BUS BYTE", 0Dh
        db      "N INSTR     HY F0OFF F0ON  F1OFF F1ON", 0Dh
        db      0Dh
s_ctl:  db      "FREE PORT A0  HY A0 68 A2", 0Dh
s_inan: db      "INA-N ", 0Dh
s_inlc: db      "INL-C ", 0Dh
s_ini:  db      "INI   ", 0Dh
s_4sp:  db      "    ", 0Dh
s_ready: db     "PRESS 1 OR 2                        ", 0Dh
s_run:  db      "RUNNING                             ", 0Dh
s_done: db      "DONE - PRESS 1 OR 2                 ", 0Dh
s_live: db      "LIVE WITH STROBE - PRESS 1-8 TO STOP", 0Dh
s_lhdr: db      "PT INA-N INL-C INI", 0Dh

        include "vram_common.inc"
progend:
