; pio_int2.asm - MZ-800: stavová logika přerušení Z80 PIO, doplněk k pio_int.asm
;
; Každý test je krátký scénář: zápisy na porty a kontrolní body. Kontrolní bod povolí na chvíli
; přerušení CPU a zapíše, co přišlo: A = vektor brány A, B = vektor brány B, X = jiný vektor
; (přerušení, na které PIO neodpovědělo), - = nic. Scénář se opakuje 256x.
;
; Překlad: sjasmplus --raw=pio_int2.bin pio_int2.asm, pak hlavička MZF (zavedení i start 2000h)
;
; Výpis: "nn VVVVVV oooo" = číslo testu, výsledky kontrolních bodů z prvního průchodu, počet
; průchodů s jiným výsledkem (hex, 0000 = vždy stejně). Dole první čtyři testy s odchylkou
; a poslední odlišný výsledek.
;
; Zdroje událostí: brána B je celá výstupní (na desce jen vstupy hradel) a sleduje vlastní
; výstupní registr; u brány A je výstupní jen PA6 a PA7, skutečný vstup PA4 řídí OUT0 čítače 0
; (řídicí slovo 32h: PA4 = 0, 30h: PA4 = 1). Celá na výstup jde brána A jen v testech 17 až 20
; (v testu 22 možná), vždy jen mezi dvěma zápisy, protože PIO tam budí proti hradlům na PA0, PA1,
; PA4 a PA5. Bez připojené tiskárny (PA6 reset, PA7 strobe).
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
; --- změna nastavení při čekající žádosti (sleduje se jen bit 0, není-li uvedeno jinak)
; 00 kontrola: žádost při zákazu, 83h
        db      BC_,37h, BC_,0FEh, BD,1, BC_,83h, CHK, CHK, FIN
; 01 úroveň HIGH -> LOW (07h, podmínka tím zanikne)
        db      BC_,37h, BC_,0FEh, BD,1, BC_,07h, BC_,83h, CHK, CHK, FIN
; 02 funkce OR -> AND (67h), čtyři sledované bity, podmínka tím zanikne
        db      BC_,37h, BC_,0F0h, BD,1, BC_,67h, BC_,83h, CHK, CHK, FIN
; 03 funkce i úroveň: OR HIGH -> AND LOW (47h)
        db      BC_,37h, BC_,0F0h, BD,1, BC_,47h, BC_,83h, CHK, CHK, FIN
; 04 funkce AND -> OR (27h), žádost vznikla při AND
        db      BC_,77h, BC_,0F0h, BD,0Fh, BC_,27h, BC_,83h, CHK, CHK, FIN
; 05 úroveň tam a zpět (07h, 27h): jediná žádost
        db      BC_,37h, BC_,0FEh, BD,1, BC_,07h, BC_,27h, BC_,83h, CHK, CHK, FIN
; 06 změna úrovně při povoleném přerušení (87h)
        db      BC_,0B7h, BC_,0FEh, BD,1, BC_,87h, CHK, CHK, FIN
; 07 po změně úrovně a přijetí: nová událost podle nové úrovně
        db      BC_,0B7h, BC_,0FEh, BD,1, BC_,87h, CHK, BD,0, CHK, BD,1, CHK, FIN
; 08 opakované nastavení režimu 3
        db      BC_,37h, BC_,0FEh, BD,1, BC_,0CFh, BC_,0, BC_,83h, CHK, CHK, FIN
; 09 brána A (PA4): úroveň HIGH -> LOW
        db      AC,37h, AC,0EFh, CT,30h, AC,07h, AC,83h, CHK, CHK, FIN
; 10 brána A (PA4, PA7): OR -> AND
        db      AC,37h, AC,6Fh, CT,30h, AC,67h, AC,83h, CHK, CHK, FIN
; --- RETI obsluhy B, brána A čeká a procesor ji ještě nepřijal
; 11 po RETI přijde A; pak nová událost B ukáže, zda obsluha B skončila
        db      AC,0B7h, AC,0EFh, BC_,0B7h, BC_,0F0h, BD,1, CHN, CT,30h, RTI, CHK, CHK, BD,0, BD,1, CHK, FIN
; 12 totéž, nová událost B už během obsluhy
        db      AC,0B7h, AC,0EFh, BC_,0B7h, BC_,0F0h, BD,1, CHN, CT,30h, BD,0, BD,2, RTI, CHK, CHK, CHK, FIN
; 13 totéž jako 11, ale A má zákaz
        db      AC,37h, AC,0EFh, BC_,0B7h, BC_,0F0h, BD,1, CHN, CT,30h, RTI, BD,0, BD,1, CHK, AC,83h, CHK, FIN
; 14 vnoření B, A: první RETI ukončí A, B zůstává v obsluze; druhé ukončí B
        db      AC,0B7h, AC,0EFh, BC_,0B7h, BC_,0F0h, BD,1, CHN, CT,30h, CHN, RTI, BD,0, BD,1, CHK, RTI, CHK, FIN
; 15 bez RETI: A v obsluze, B čeká
        db      AC,0B7h, AC,0EFh, BC_,0B7h, BC_,0F0h, CT,30h, CHN, BD,1, CHK, CHK, RTI, CHK, FIN
; --- opuštění režimu 3 na bráně A, OR, maska 0FFh. Na výstup jde brána jen mezi dvěma zápisy,
;     data 23h: PA2 a PA3 jsou uzemněné, PA4 je při OUT0 = 1 v nule.
; 16 kontrola: rovnou režim 1
        db      AD,23h, AC,0B7h, AC,0FFh, CHK, AC,4Fh, CHK, CHK, FIN
; 17 režim 0 a hned režim 1
        db      AD,23h, AC,0B7h, AC,0FFh, CHK, AC,0Fh, AC,4Fh, CHK, CHK, FIN
; 18 režim 0 a hned režim 1, funkce AND
        db      AD,23h, AC,0F7h, AC,0FFh, CHK, AC,0Fh, AC,4Fh, CHK, CHK, FIN
; 19 zákaz, režim 0, režim 1, povolit (#7021: 03h, 0Fh, 83h)
        db      AD,23h, AC,0B7h, AC,0FFh, AC,03h, AC,0Fh, AC,4Fh, CHK, AC,83h, CHK, CHK, FIN
; 20 kontrola: režim 1 -> 0 -> 1 bez režimu 3
        db      AD,23h, AC,4Fh, AC,0B7h, AC,0FFh, CHK, AC,0Fh, AC,4Fh, CHK, FIN
; 21 kontrola: režim 1 -> 1
        db      AC,4Fh, AC,0B7h, AC,0FFh, CHK, AC,4Fh, CHK, FIN
; 22 režim 2 a hned režim 1
        db      AD,23h, AC,0B7h, AC,0FFh, CHK, AC,8Fh, AC,4Fh, CHK, CHK, FIN
NTEST   equ 23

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

s_title: db     "MZ-800 Z80 PIO INT TEST 2", 0Dh
s_done: db      "DONE", 0Dh

        include "../im2_vector/vram_common.inc"
progend:
