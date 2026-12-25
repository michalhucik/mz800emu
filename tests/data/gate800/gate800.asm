; gate800.asm - měřicí program pro MZ-800: co udělá zápis na 0E000h až 0E008h v režimu MZ-800
;
; Otázka (mutant mmio800-write): horní ROM je připojená a DMD je v režimu MZ-800 (bit 3 = 0).
;   HY (C model netlistu GDG): zápis se ztratí - GDG nevybere 8255 ani 8253 a bit GATE0
;     (zápis na 0E008h) se nezmění.
;   Emulátor mz800new 00556c004 zápis provede.
; Vedle toho: bit GATE0 se má přes režim MZ-800 zachovat a v režimu MZ-800 má být GATE0 = 1.
;
; GATE0 se pozná podle čítače 0 obvodu 8253 v režimu 0: s GATE0 = 0 stojí, s GATE0 = 1 čítá.
; Měření tedy nepotřebuje poslech ani analyzátor.
;
; Klávesa 1: tabulka 15 testů, každý 64krát; stálá hodnota "XX", nestálá "AND/OR".
; Klávesa 2: poslechová zkouška, čtyři fáze po zhruba 1,5 s, viz README.md.
;
; Překlad: pasmo --bin gate800.asm gate800.bin
;          python ../../gdg-meas/make_mzf.py gate800.bin gate800.mzf "MZ800 GATE800" 2000
;
; Paměť: program 2000h, zásobník 3FF0h. Program běží s DI. Testy začínají i končí v režimu
; MZ-700 s připojenou horní ROM.

        org 2000h

KEYPA   equ 0E000h              ; 8255 PA: sloupec klávesnice
KEYPB   equ 0E001h              ; 8255 PB: čtení sloupce (stisk = 0)
PPIPC   equ 0E002h              ; 8255 PC (bit 0 = PC0, povolení zvuku čítače 0)
PPICW   equ 0E003h              ; 8255 řídicí slovo (00h / 01h = nulování / nastavení PC0)
CTC0    equ 0E004h              ; 8253 čítač 0
CTCCW   equ 0E007h              ; 8253 řídicí slovo
GATE    equ 0E008h              ; zápis: bit 0 = GATE0
STACK   equ 3FF0h
NTEST   equ 15
NREP    equ 64                  ; počet opakování testu
TONE    equ 2520                ; dělič pro 440 Hz (CLK0 asi 1,1 MHz)

ROWT    equ 0D000h + 4 * 40     ; první řádek tabulky
ROWS    equ 0D000h + 21 * 40    ; stavový řádek

start:
        di
        ld      sp, STACK
        call    vinit
        ld      hl, VRAM
        ld      de, menu
mn1:    ld      a, (de)
        cp      0Dh
        jr      z, mn2
        call    puts
        inc     de
        call    newline
        jr      mn1
mn2:    ld      de, s_ready
        call    status
main:
        call    waitrel
        call    waitkey         ; A = 0 až 7 (klávesy 1 až 8)
        or      a
        jr      z, key1
        dec     a
        jr      nz, main
        call    listen
        jr      main
key1:   call    runtab
        jr      main

; status: vypíše řetězec DE na stavový řádek. Mění: AF, DE, HL.
status: ld      hl, ROWS
        jp      puts

; ---------------------------------------------------------------------------
; runtab: provede testy a vypíše tabulku. Mění: AF, BC, DE, HL, IX.
; ---------------------------------------------------------------------------
runtab:
        ld      de, s_run
        call    status
        ld      hl, ROWT
        ld      (cur), hl
        ld      ix, tests
        ld      a, 1
        ld      (tno), a
rt1:    ld      a, 0FFh
        ld      (vand), a
        xor     a
        ld      (vor), a
        ld      a, NREP
        ld      (cnt), a
rt2:    ld      l, (ix + 0)
        ld      h, (ix + 1)
        call    jphl            ; A = výsledek testu
        ld      hl, vand
        ld      b, a
        and     (hl)
        ld      (hl), a
        inc     hl              ; vor
        ld      a, b
        or      (hl)
        ld      (hl), a
        ld      hl, cnt
        dec     (hl)
        jr      nz, rt2

        ld      hl, (cur)
        ld      a, (tno)
        call    hex2            ; číslo řádku (hex) a mezera
        push    ix
        pop     de
        inc     de
        inc     de
        inc     de
        call    puts            ; popis, 20 znaků
        ld      a, ' '
        call    putc
        ld      a, (ix + 2)
        call    hex2            ; HY a mezera
        ld      a, (vor)
        ld      b, a
        ld      a, (vand)
        cp      b
        jr      nz, rt3
        call    hex2n
        ld      de, s_4sp
        call    puts
        jr      rt4
rt3:    call    hex2n
        ld      a, '/'
        call    putc
        ld      a, b
        call    hex2n
        ld      a, ' '
        call    putc
rt4:    ; shoda: všechna čtení rovna HY
        ld      de, s_ok
        ld      a, (vand)
        cp      (ix + 2)
        jr      nz, rt5
        ld      a, (vor)
        cp      (ix + 2)
        jr      z, rt6
rt5:    ld      de, s_diff
rt6:    call    puts
        ld      hl, (cur)
        ld      de, 40
        add     hl, de
        ld      (cur), hl
        ld      de, TSTLEN
        add     ix, de
        ld      hl, tno
        inc     (hl)
        ld      a, (hl)
        cp      NTEST + 1
        jp      nz, rt1
        call    quiet
        ld      de, s_done
        jp      status

jphl:   jp      (hl)

; ---------------------------------------------------------------------------
; Pomocné rutiny testů
; ---------------------------------------------------------------------------

; to800 / to700: přepnutí režimu a krátká pauza. Mění: AF.
to800:  xor     a
        jr      todmd
to700:  ld      a, 08h
todmd:  out     (0CEh), a
        jr      pause

; pause: krátká pauza (přes 10 us), aby se zápis nepotkal s přepnutím. Mění: AF.
pause:  ld      a, 8
pa1:    dec     a
        jr      nz, pa1
        ret

; g0 / g1: zápis 0 / 1 na 0E008h v právě platném režimu. Mění: AF.
g0:     xor     a
        jr      gw
g1:     ld      a, 1
gw:     ld      (GATE), a
        jr      pause

; gate7: běží čítač 0? Měří v režimu MZ-700 přes 0E004h a 0E007h.
;   Výstup: A = 1 běží (GATE0 = 1), A = 0 stojí (GATE0 = 0). Mění: AF, BC, DE, HL.
gate7:
        ld      a, 30h          ; čítač 0, LSB a MSB, režim 0
        ld      (CTCCW), a
        ld      a, 0FFh
        ld      (CTC0), a
        ld      (CTC0), a
        call    pause
        call    rdcnt7
        push    de
        call    pause
        call    pause
        call    rdcnt7
        pop     hl
cmpcnt: or      a
        sbc     hl, de
        ld      a, 0
        ret     z
        inc     a
        ret

; rdcnt7: zachytí a přečte čítač 0 v režimu MZ-700. Výstup: DE. Mění: AF.
rdcnt7: xor     a
        ld      (CTCCW), a
        ld      a, (CTC0)
        ld      e, a
        ld      a, (CTC0)
        ld      d, a
        ret

; gate8: totéž v režimu MZ-800 přes porty 0D4h a 0D7h.
gate8:
        ld      a, 30h
        out     (0D7h), a
        ld      a, 0FFh
        out     (0D4h), a
        out     (0D4h), a
        call    pause
        call    rdcnt8
        push    de
        call    pause
        call    pause
        call    rdcnt8
        pop     hl
        jr      cmpcnt

rdcnt8: xor     a
        out     (0D7h), a
        in      a, (0D4h)
        ld      e, a
        in      a, (0D4h)
        ld      d, a
        ret

; ---------------------------------------------------------------------------
; Testy. Vstup: režim MZ-700, horní ROM připojená. Výstup: A = výsledek, stejný stav mapy.
; ---------------------------------------------------------------------------

; 1, 2: kontrola metody v režimu MZ-700
t1:     call    g0
        jr      gate7
t2:     call    g1
        jr      gate7

; 3, 4: zachová se bit GATE0 přes režim MZ-800?
t3:     call    g0
        jr      t34
t4:     call    g1
t34:    call    to800
        call    to700
        jp      gate7

; 5: v režimu MZ-800 je GATE0 = 1 i s bitem 0
t5:     call    g0
        call    to800
        call    gate8
back:   ld      b, a            ; návrat do režimu MZ-700, výsledek v A zachová
        call    to700
        ld      a, b
        ret

; 6, 7: změní zápis na 0E008h v režimu MZ-800 bit GATE0?
t6:     call    g0
        call    to800
        call    g1
        call    to700
        jp      gate7
t7:     call    g1
        call    to800
        call    g0
        call    to700
        jp      gate7

; 8: zavře zápis 0 na 0E008h hradlo ještě v režimu MZ-800?
t8:     call    g1
        call    to800
        call    g0
        call    gate8
        jr      back

; 9: dostane se zápis na 0E004h v režimu MZ-800 do čítače 0? Čítač je nahraný na 0FFFFh,
;   zapisuje se 1800h. Výsledek = horní 4 bity čítače: F0 zápis neprošel, 10 prošel.
t9:     call    g0
        call    ldffff
        call    to800
        call    wr1800
        call    to700
        jr      rdhi
; 10: kontrola, týž zápis v režimu MZ-700
t10:    call    g0
        call    ldffff
        call    wr1800
rdhi:   call    pause
        call    rdcnt7
        ld      a, d
        and     0F0h
        ret
ldffff: ld      a, 30h
        ld      (CTCCW), a
        ld      a, 0FFh
        ld      (CTC0), a
        ld      (CTC0), a
        jp      pause
wr1800: xor     a
        ld      (CTC0), a
        ld      a, 18h
        ld      (CTC0), a
        jp      pause

; 11: dostane se zápis na 0E003h v režimu MZ-800 do 8255? PC0 se v režimu MZ-700 vynuluje,
;   v režimu MZ-800 se zapíše příkaz k jeho nastavení. Výsledek = PC0.
t11:    xor     a
        ld      (PPICW), a
        call    to800
        ld      a, 1
        ld      (PPICW), a
        call    to700
rdpc0:  ld      a, (PPIPC)
        and     1
        ret
; 12: kontrola, týž zápis v režimu MZ-700
t12:    xor     a
        ld      (PPICW), a
        inc     a
        ld      (PPICW), a
        jr      rdpc0

; 13: je horní ROM v režimu MZ-800 opravdu připojená? Pod bajt ROM na 0E010h se do RAM dá
;   jeho doplněk. Výsledek 1 = v režimu MZ-800 se čte bajt ROM.
t13:    ld      a, (0E010h)
        ld      c, a
        cpl
        out     (0E1h), a       ; RAM na 0D000h až 0FFFFh
        ld      (0E010h), a
        out     (0E3h), a       ; zpět ROM
        call    to800
        ld      a, (0E010h)
        ld      b, a
        call    to700
        ld      a, b
        cp      c
        ld      a, 1
        ret     z
        dec     a
        ret

; 14: čtení 0E008h v režimu MZ-800 (už změřeno: 0FFh)
t14:    call    to800
        ld      a, (GATE)
        jp      back

; 15: propadne zápis na 0E008h v režimu MZ-800 do RAM pod ROM? V RAM je 55h, zapisuje se 01h.
t15:    out     (0E1h), a
        ld      a, 55h
        ld      (GATE), a
        out     (0E3h), a
        call    to800
        call    g1
        call    to700
        out     (0E1h), a
        ld      a, (GATE)
        out     (0E3h), a
        ret

; tests: rutina, HY podle C modelu, popis 20 znaků
tests:  dw      t1
        db      00h,  "700 W0 M700         ", 0Dh
TSTLEN  equ     $ - tests
        dw      t2
        db      01h,  "700 W1 M700         ", 0Dh
        dw      t3
        db      00h,  "700 W0 800 700 M700 ", 0Dh
        dw      t4
        db      01h,  "700 W1 800 700 M700 ", 0Dh
        dw      t5
        db      01h,  "700 W0 800 M800     ", 0Dh
        dw      t6
        db      00h,  "W0 800 W1 700 M700  ", 0Dh
        dw      t7
        db      01h,  "W1 800 W0 700 M700  ", 0Dh
        dw      t8
        db      01h,  "W1 800 W0 M800      ", 0Dh
        dw      t9
        db      0F0h, "E004 WRITE IN 800   ", 0Dh
        dw      t10
        db      10h,  "E004 WRITE IN 700   ", 0Dh
        dw      t11
        db      00h,  "E003 WRITE IN 800   ", 0Dh
        dw      t12
        db      01h,  "E003 WRITE IN 700   ", 0Dh
        dw      t13
        db      01h,  "ROM E010 SEEN IN 800", 0Dh
        dw      t14
        db      0FFh, "E008 READ IN 800    ", 0Dh
        dw      t15
        db      55h,  "RAM UNDER E008      ", 0Dh

; ---------------------------------------------------------------------------
; listen: poslechová zkouška, tón 440 Hz z čítače 0. Fáze mají barvu borderu:
;   modrá   režim MZ-800, bit GATE0 = 0                       -> tón
;   červená režim MZ-800, zápis 1 na 0E008h                   -> tón
;   zelená  návrat do režimu MZ-700 bez dalšího zápisu        -> HY ticho, emulátor tón
;   bílá    režim MZ-700, zápis 1 na 0E008h                   -> tón
;   Mění: AF, BC, DE, HL.
; ---------------------------------------------------------------------------
listen:
        ld      de, s_lis
        call    status
        call    g0
        ld      a, 01h
        ld      (PPICW), a      ; PC0 = 1
        ld      a, 36h          ; čítač 0, LSB a MSB, režim 3
        ld      (CTCCW), a
        ld      a, low TONE
        ld      (CTC0), a
        ld      a, high TONE
        ld      (CTC0), a
        call    to800
        ld      a, 1
        call    border
        call    dly1s5
        call    g1
        ld      a, 2
        call    border
        call    dly1s5
        call    to700
        ld      a, 4
        call    border
        call    dly1s5
        call    g1
        ld      a, 7
        call    border
        call    dly1s5
        xor     a
        call    border
        call    quiet
        ld      de, s_done
        jp      status

; quiet: bit GATE0 = 0 (v režimu MZ-700 ticho) a PC0 = 1 jako po IPL. Mění: AF.
quiet:  call    g0
        ld      a, 01h
        ld      (PPICW), a
        ret

; border: barva okraje A (port 06CFh). Mění: BC.
border: ld      bc, 06CFh
        out     (c), a
        ret

; dly1s5: asi 1,5 s. Mění: AF, B.
dly1s5: ld      b, 150
dl1:    call    dly10ms
        djnz    dl1
        ret

; dly10ms: asi 10 ms při 3,55 MHz. Mění: AF.
dly10ms:
        push    de
        ld      de, 1364
d10a:   dec     de
        ld      a, d
        or      e
        jr      nz, d10a
        pop     de
        ret

; hex2n: A jako dvě hex číslice bez mezery na (HL), HL += 2. Mění: AF.
hex2n:  push    af
        rrca
        rrca
        rrca
        rrca
        call    nib
        pop     af
        jp      nib

; waitkey: čeká na stisk klávesy 1 až 8, vrací A = 0 až 7. Mění: AF, B.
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

; waitrel: čeká na uvolnění kláves 1 až 8 a pak 20 ms. Mění: AF.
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
cur:    dw      0               ; kurzor výpisu
vand:   db      0               ; AND všech výsledků testu
vor:    db      0               ; OR všech výsledků testu (musí následovat za vand)
cnt:    db      0               ; čítač opakování
tno:    db      0               ; číslo řádku tabulky

menu:   db      "MZ-800 WRITE TO E000-E008 IN 800 MODE", 0Dh
        db      "1 TABLE  2 LISTEN", 0Dh
        db      "HY - GDG MODEL   W - WRITE E008", 0Dh
        db      "NO TEST                 HY READ", 0Dh
        db      0Dh
s_4sp:  db      "    ", 0Dh
s_ok:   db      "OK  ", 0Dh
s_diff: db      "DIFF", 0Dh
s_ready: db     "PRESS 1 OR 2                        ", 0Dh
s_run:  db      "RUNNING                             ", 0Dh
s_done: db      "DONE - PRESS 1 OR 2                 ", 0Dh
s_lis:  db      "BLUE RED GREEN WHITE - LISTEN       ", 0Dh

        include "vram_common.inc"
progend:
