; pio_int.asm - MZ-800: stavová logika přerušení Z80 PIO (konference #7021, #7022, #7028)
;
; Každý test je krátký scénář: zápisy na porty a kontrolní body. Kontrolní bod povolí na chvíli
; přerušení CPU a zapíše, co přišlo: A = vektor brány A, B = vektor brány B, X = jiný vektor
; (přerušení, na které PIO neodpovědělo), - = nic. Scénář se opakuje 256x.
;
; Překlad: sjasmplus --raw=pio_int.bin pio_int.asm, pak hlavička MZF (zavedení i start 2000h)
;
; Výpis: "nn VVVVVV oooo" = číslo testu, výsledky kontrolních bodů z prvního průchodu, počet
; průchodů s jiným výsledkem (hex, 0000 = vždy stejně). Dole první čtyři testy s odchylkou
; a poslední odlišný výsledek.
;
; Zdroje událostí: brána B je celá výstupní (na desce jen vstupy hradel) a sleduje vlastní
; výstupní registr; u brány A je výstupní jen PA6 a PA7, skutečný vstup PA4 řídí OUT0 čítače 0
; (řídicí slovo 32h: PA4 = 0, 30h: PA4 = 1). Brána A se nikdy nepřepíná celá na výstup, PIO by
; budilo proti hradlům a zemi na PA0 až PA5. Bez připojené tiskárny (PA6 reset, PA7 strobe).
;
; Měří se v režimu MZ-800, výpis je v režimu MZ-700.

        org 2000h

IM2T    equ 5000h
ISRX    equ 5252h               ; oba bajty stejné: tabulka IM 2 vyplněná 52h
RESULT  equ 3000h               ; 16 bajtů na test: první výsledek, +8 poslední odlišný
MISM    equ 3400h               ; slovo na test: počet odchylek
STACK   equ 4FF0h
CT      equ 0D7h                ; 8253 řídicí slovo
PPICTL  equ 0D3h
AC      equ 0FCh
BC_     equ 0FDh
AD      equ 0FEh
BD      equ 0FFh
; zvláštní operace scénáře
FIN     equ 0                   ; konec
CHK     equ 1                   ; kontrolní bod, obsluha končí RETI
CHN     equ 2                   ; kontrolní bod, obsluha končí RET (PIO zůstane v obsluze)
RTI     equ 3                   ; samotné RETI

start:
        di
        ld      sp, STACK
        xor     a
        out     (0CEh), a       ; režim MZ-800, 320x200
        out     (0E0h), a       ; RAM od 0000h, bez ROM a VRAM
        ld      a, 03h          ; klid; dvakrát, kdyby automat PIO čekal druhý bajt
        out     (AC), a
        out     (AC), a
        out     (BC_), a
        out     (BC_), a
        ld      a, 0B0h         ; OUT2 = 0
        out     (CT), a
        ld      a, 05h          ; PC2 = 1: INT z CTC2 povolené
        out     (PPICTL), a
        ld      hl, IM2T
        ld      de, IM2T + 1
        ld      bc, 256
        ld      (hl), low ISRX
        ldir
        ld      hl, isra
        ld      (IM2T + 50h), hl
        ld      hl, isrb
        ld      (IM2T + 60h), hl
        ld      a, 0C3h
        ld      (ISRX), a
        ld      hl, isrx
        ld      (ISRX + 1), hl
        ld      hl, RESULT
        ld      de, RESULT + 1
        ld      bc, 7FFh
        ld      (hl), 0
        ldir
        ld      a, high IM2T
        ld      i, a
        im      2

        ld      hl, tests
        xor     a
        ld      (tno), a
rt1:    ld      (tptr), hl
        xor     a
        ld      (iter), a
rt2:    call    pinit
        ld      hl, 2020h
        ld      (cur), hl
        ld      (cur + 2), hl
        ld      (cur + 4), hl
        ld      hl, cur
        ld      (cptr), hl
        ld      hl, phase       ; posun proti snímku
        inc     (hl)
        ld      b, (hl)
rt3:    djnz    rt3
        ld      hl, (tptr)
        call    script
        ld      (tend), hl
        call    store
        ld      hl, iter
        inc     (hl)
        jr      nz, rt2
        ld      a, (tno)
        inc     a
        ld      (tno), a
        ld      hl, (tend)
        cp      NTEST
        jr      nz, rt1
        call    pinit

        call    vinit
        ld      de, s_title
        call    puts
        xor     a
        ld      (tno), a
pr1:    call    pentry
        ld      a, (tno)
        inc     a
        ld      (tno), a
        cp      NTEST
        jr      nz, pr1
        call    palt
        ld      a, 24
        call    rowaddr
        ld      de, s_done
        call    puts
stop:   jr      stop

; pinit: PIO do známého stavu: nic v obsluze, nic nečeká, zákaz, obě brány režim 3, data 0,
;   OR, HIGH, maska 0FFh, vektory 50h a 60h; OUT2 = 0, PA4 = 0. Čekající žádosti navíc
;   odebere procesorem, aby výsledek nezávisel na tom, zda je smaže bit 4. Mění vše.
pinit:  call    doreti
        call    doreti
        ld      hl, s_init
        call    script
        ld      hl, junk
        ld      (cptr), hl
        ld      hl, s_drain
        call    script
        ld      hl, s_init
        ; propadá do script

; script: provede scénář z HL až po FIN. Vrací HL za FIN. Mění vše.
script: ld      a, (hl)
        inc     hl
        cp      10h
        jr      c, sc1
        ld      c, a            ; zápis na port
        ld      a, (hl)
        inc     hl
        out     (c), a
        jr      script
sc1:    or      a
        ret     z
        cp      RTI
        jr      nz, sc2
        call    doreti
        jr      script
sc2:    ld      (chkmode), a
        ld      a, '-'
        ld      (got), a
        ei
        nop
        nop
        nop
        nop
        di
        ld      a, (got)
        ld      de, (cptr)
        ld      (de), a
        inc     de
        ld      (cptr), de
        jr      script

; doreti: provede RETI (PIO ho pozná na sběrnici). IFF1 = IFF2 = 0 se nemění.
doreti: reti

; obsluhy: zapíší značku a skončí RETI, nebo RET podle chkmode. Přerušení CPU zůstane zakázané.
isra:   push    af
        ld      a, 'A'
        jr      isrc
isrb:   push    af
        ld      a, 'B'
        jr      isrc
isrx:   push    af
        ld      a, 0B0h         ; OUT2 = 0: konec žádosti CTC2
        out     (CT), a
        ld      a, 'X'
isrc:   ld      (got), a
        ld      a, (chkmode)
        cp      CHN
        jr      z, isrn
        pop     af
        reti
isrn:   pop     af
        ret

; store: porovná výsledek průchodu s prvním. Mění vše.
store:  ld      a, (tno)
        call    resaddr         ; HL = první výsledek
        ld      a, (iter)
        or      a
        jr      nz, st1
        ex      de, hl
        ld      hl, cur
        ld      bc, 6
        ldir
        ret
st1:    push    hl
        ld      de, cur
        ld      b, 6
st2:    ld      a, (de)
        cp      (hl)
        jr      nz, st3
        inc     hl
        inc     de
        djnz    st2
        pop     hl
        ret
st3:    pop     hl
        ld      de, 8
        add     hl, de
        ex      de, hl
        ld      hl, cur
        ld      bc, 6
        ldir
        call    misaddr
        inc     (hl)
        ret     nz
        inc     hl
        inc     (hl)
        ret

; resaddr: HL = RESULT + A * 16. misaddr: HL = MISM + tno * 2. Mění AF, DE, HL.
resaddr: ld     l, a
        ld      h, 0
        add     hl, hl
        add     hl, hl
        add     hl, hl
        add     hl, hl
        ld      de, RESULT
        add     hl, de
        ret
misaddr: ld     a, (tno)
        add     a, a
        ld      l, a
        ld      h, high MISM
        ret

; pentry: položka testu tno, dva sloupce po 20 řádcích od řádku 2. Mění vše.
pentry: ld      a, (tno)
        ld      c, 0
        cp      20
        jr      c, pe1
        sub     20
        ld      c, 20
pe1:    add     a, 2
        call    rowaddr
        ld      b, 0
        add     hl, bc
        ld      a, (tno)
        call    dec2
        ld      a, (tno)
        ld      c, 0
        call    pres
        push    hl
        call    misaddr
        ld      e, (hl)
        inc     hl
        ld      d, (hl)
        pop     hl
        ld      a, d
        call    hex2n
        ld      a, e
        jp      hex2n

; pres: 6 znaků výsledku testu A od posunu C (0 první, 8 odlišný) a mezera. HL = kurzor.
pres:   push    hl
        call    resaddr
        ld      b, 0
        add     hl, bc
        ex      de, hl
        pop     hl
        ld      b, 6
ps1:    ld      a, (de)
        inc     de
        push    bc
        push    de
        call    putc
        pop     de
        pop     bc
        djnz    ps1
        ld      a, ' '
        jp      putc

; palt: řádek 23, první čtyři testy s odchylkou a jejich poslední odlišný výsledek.
palt:   ld      a, 23
        call    rowaddr
        xor     a
        ld      (tno), a
        ld      b, 4
pa1:    push    hl
        call    misaddr
        ld      a, (hl)
        inc     hl
        or      (hl)
        pop     hl
        jr      z, pa2
        push    bc
        ld      a, (tno)
        call    dec2
        ld      a, (tno)
        ld      c, 8
        call    pres
        pop     bc
        dec     b
        ret     z
pa2:    ld      a, (tno)
        inc     a
        ld      (tno), a
        cp      NTEST
        jr      nz, pa1
        ret

; dec2: A desítkově na dvě místa a mezera. HL = kurzor. Mění AF, C.
dec2:   ld      c, '0' - 1
de1:    inc     c
        sub     10
        jr      nc, de1
        add     a, 10 + '0'
        push    af
        ld      a, c
        call    putc
        pop     af
        call    putc
        ld      a, ' '
        jp      putc

; hex2n: A jako dvě hex číslice bez mezery. Mění: AF.
hex2n:  push    af
        rrca
        rrca
        rrca
        rrca
        call    nib
        pop     af
        jp      nib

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

s_init: db      CT,0B0h, CT,32h
        db      AC,03h, BC_,03h, AD,0, BD,0
        db      AC,0CFh, AC,3Fh, AC,37h, AC,0FFh, AC,50h
        db      BC_,0CFh, BC_,0, BC_,37h, BC_,0FFh, BC_,60h, FIN
s_drain: db     AC,83h, BC_,83h, CHK, CHK, CHK, CHK, RTI, AC,03h, BC_,03h, FIN

; Scénáře. Výchozí stav viz pinit. 0B7h = povolit, OR, HIGH, maska; 37h = totéž se zákazem.
tests:
; --- brána B, základ a čekající žádost
; 00 kontrola: 0 -> 1 vyvolá jedno přerušení, trvající úroveň druhé ne
        db      BC_,0B7h, BC_,0F0h, CHK, BD,1, CHK, CHK, FIN
; 01 událost při zákazu 03h, pak 83h
        db      BC_,37h, BC_,0F0h, BD,1, CHK, BC_,83h, CHK, CHK, FIN
; 02 totéž, ale podmínka před 83h zanikne
        db      BC_,37h, BC_,0F0h, BD,1, BD,0, BC_,83h, CHK, CHK, FIN
; 03 žádost při povolení, zákaz 03h, pak 83h
        db      BC_,0B7h, BC_,0F0h, BD,1, BC_,03h, CHK, BC_,83h, CHK, FIN
; 04 žádost při povolení, podmínka zanikne před přijetím
        db      BC_,0B7h, BC_,0F0h, BD,1, BD,0, CHK, CHK, FIN
; --- smazání bitem 4
; 05 čekající žádost, ICW s bitem 4 a maska, povolit; pak nová událost
        db      BC_,37h, BC_,0F0h, BD,1, BC_,37h, BC_,0F0h, BC_,83h, CHK, BD,0, BD,1, CHK, FIN
; 06 čekající žádost, ICW 0A7h bez bitu 4
        db      BC_,37h, BC_,0F0h, BD,1, BC_,0A7h, CHK, FIN
; 07 čekající žádost, podmínka zanikne, ICW s bitem 4
        db      BC_,37h, BC_,0F0h, BD,1, BD,0, BC_,0B7h, BC_,0F0h, CHK, FIN
; 08 událost mezi ICW s bitem 4 a maskou; pak nová událost
        db      BC_,0B7h, BD,1, BC_,0F0h, CHK, BD,0, BD,1, CHK, FIN
; 09 pulz 0 -> 1 -> 0 mezi ICW s bitem 4 a maskou
        db      BC_,0B7h, BC_,0F0h, BC_,0B7h, BD,1, BD,0, BC_,0F0h, CHK, FIN
; 10 čekající žádost a přechod do režimu 1, funkce AND (jeden bit)
        db      BC_,77h, BC_,0FEh, BD,1, BC_,4Fh, BC_,83h, CHK, FIN
; --- OR a klid na všech sledovaných bitech
; 11 1, 3, 2 bez klidu; po klidu 2
        db      BC_,0B7h, BC_,0F0h, BD,1, CHK, BD,3, CHK, BD,2, CHK, BD,0, BD,2, CHK, FIN
; 12 maska zapsaná při aktivním bitu
        db      BD,1, BC_,0B7h, BC_,0F0h, CHK, BD,3, CHK, BD,2, CHK, BD,0, BD,2, CHK, FIN
; 13 v obsluze klid a nová událost
        db      BC_,0B7h, BC_,0F0h, BD,1, CHN, BD,0, BD,2, CHK, RTI, CHK, CHK, FIN
; 14 v obsluze změny bez klidu; po RETI klid a událost
        db      BC_,0B7h, BC_,0F0h, BD,1, CHN, BD,3, BD,0Ah, RTI, CHK, BD,0, BD,2, CHK, FIN
; 15 v obsluze celý pulz 0 -> 2 -> 0
        db      BC_,0B7h, BC_,0F0h, BD,1, CHN, BD,0, BD,2, BD,0, RTI, CHK, CHK, FIN
; 16 klid v obsluze, událost až po RETI
        db      BC_,0B7h, BC_,0F0h, BD,1, CHN, BD,0, RTI, CHK, BD,2, CHK, FIN
; 17 1 -> 2 jediným zápisem (bez mezistavu 0)
        db      BC_,0B7h, BC_,0F0h, BD,1, CHK, BD,2, CHK, BD,4, CHK, FIN
; 18 AND: všechny čtyři bity
        db      BC_,0F7h, BC_,0F0h, BD,1, CHK, BD,7, CHK, BD,0Fh, CHK, BD,7, BD,0Fh, CHK, FIN
; --- změny nastavení
; 19 změna úrovně HIGH -> LOW bez bitu 4 podmínku splní
        db      BC_,0B7h, BC_,0F0h, BC_,87h, CHK, CHK, FIN
; 20 opakovaný režim 3 při trvající, už obsloužené podmínce
        db      BC_,0B7h, BC_,0F0h, BD,1, CHK, BC_,0CFh, BC_,0, CHK, FIN
; 21 změna směru vstup -> výstup s daty 0, LOW (#7022: PIO vyvolá přerušení samo sobě)
        db      BC_,0CFh, BC_,0FFh, BC_,97h, BC_,0FEh, CHK, BC_,0CFh, BC_,0, CHK, FIN
; 22 zpět výstup -> vstup, HIGH
        db      BC_,0B7h, BC_,0FEh, CHK, BC_,0CFh, BC_,0FFh, CHK, FIN
; --- brána A, vstup PA4
; 23 kontrola: PA4 0 -> 1
        db      AC,0B7h, AC,0EFh, CHK, CT,30h, CHK, CHK, FIN
; 24 událost při zákazu, pak 83h
        db      AC,37h, AC,0EFh, CT,30h, CHK, AC,83h, CHK, CHK, FIN
; 25 událost při zákazu, podmínka zanikne, pak 83h
        db      AC,37h, AC,0EFh, CT,30h, CT,32h, AC,83h, CHK, FIN
; 26 smazání bitem 4
        db      AC,37h, AC,0EFh, CT,30h, AC,37h, AC,0EFh, AC,83h, CHK, CT,32h, CT,30h, CHK, FIN
; 27 OR přes PA4 a PA7 bez klidu, pak klid
        db      AC,0B7h, AC,6Fh, CT,30h, CHK, AD,80h, CHK, CT,32h, CHK, AD,0, CT,30h, CHK, FIN
; 28 v obsluze celý pulz na PA4
        db      AC,0B7h, AC,0EFh, CT,30h, CHN, CT,32h, CT,30h, CT,32h, RTI, CHK, FIN
; --- opuštění režimu 3 (#7021)
; 29 brána A, OR, maska 0FFh, povoleno, režim 1
        db      AC,0B7h, AC,0FFh, CHK, AC,4Fh, CHK, CHK, FIN
; 30 totéž s AND
        db      AC,0F7h, AC,0FFh, CHK, AC,4Fh, CHK, CHK, FIN
; 31 brána A, OR, zákaz, režim 1, povolit
        db      AC,37h, AC,0FFh, AC,4Fh, CHK, AC,83h, CHK, CHK, FIN
; 32 brána B, OR, režim 1
        db      BC_,0B7h, BC_,0FFh, CHK, BC_,4Fh, CHK, CHK, FIN
; 33 brána B, OR, režim 0
        db      BC_,0B7h, BC_,0FFh, CHK, BC_,0Fh, CHK, CHK, FIN
; --- priorita a přerušení z CTC2
; 34 obě brány čekají
        db      AC,0B7h, AC,0EFh, BC_,0B7h, BC_,0F0h, BD,1, CT,30h, CHK, CHK, CHK, FIN
; 35 A v obsluze, čeká B; po RETI
        db      AC,0B7h, AC,0EFh, BC_,0B7h, BC_,0F0h, CT,30h, CHN, BD,1, CHK, RTI, CHK, FIN
; 36 B v obsluze, přijde A (vnoření); po RETI obsluhy A ještě RETI
        db      AC,0B7h, AC,0EFh, BC_,0B7h, BC_,0F0h, BD,1, CHN, CT,30h, CHK, RTI, CHK, FIN
; 37 přerušení z CTC2, PIO v klidu
        db      CT,0B2h, CHK, CHK, FIN
; 38 přerušení z CTC2, brána A čeká, ale má zákaz; pak 83h
        db      AC,37h, AC,0EFh, CT,30h, CT,0B2h, CHK, AC,83h, CHK, CHK, FIN
; 39 přerušení z CTC2 i z brány A zároveň
        db      AC,0B7h, AC,0EFh, CT,30h, CT,0B2h, CHK, CHK, CHK, FIN
NTEST   equ 40

tno:    db      0
iter:   db      0
phase:  db      0
chkmode: db     CHK
got:    db      0
tptr:   dw      0
tend:   dw      0
cptr:   dw      junk
cur:    ds      8, 20h
junk:   ds      8, 0

s_title: db     "MZ-800 Z80 PIO INT TEST", 0Dh
s_done: db      "DONE", 0Dh

        include "../im2_vector/vram_common.inc"
progend:
