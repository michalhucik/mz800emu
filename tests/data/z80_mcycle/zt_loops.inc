; zt_loops.inc - generováno gen_zt.py, neupravovat ručně

NTEST   equ 10

; test 0: LDA NN - L = 103 T, d Zilog 85 px, emulátor 85 px
zt0:
        ld iy,0
        exx
        ld bc,1136
        exx
zt0l:
        ld a,(0E008h)
        ld e,a
        ld a,(0E008h)
        xor e
        rlca
        and 1
        ld e,a
        ld d,0
        add iy,de
        exx
        dec bc
        ld a,b
        or c
        exx
        jp nz,zt0l
        ret

; test 1: CP HL - L = 139 T, d Zilog 90 px, emulátor 90 px
zt1:
        ld iy,0
        exx
        ld bc,1136
        exx
zt1l:
        ld hl,0E008h
        ld a,(0E008h)
        ld e,a
        ld a,7Fh
        cp (hl)
        push af
        pop bc
        ld a,c
        xor e
        rlca
        and 1
        ld e,a
        ld d,0
        add iy,de
        exx
        dec bc
        ld a,b
        or c
        exx
        jp nz,zt1l
        ret

; test 2: IN A N - L = 101 T, d Zilog 75 px, emulátor 75 px
zt2:
        ld iy,0
        exx
        ld bc,1136
        exx
zt2l:
        ld a,(0E008h)
        ld e,a
        in a,(0CEh)
        xor e
        rlca
        and 1
        ld e,a
        ld d,0
        add iy,de
        exx
        dec bc
        ld a,b
        or c
        exx
        jp nz,zt2l
        ret

; test 3: IN A C - L = 119 T, d Zilog 80 px, emulátor 80 px
zt3:
        ld iy,0
        exx
        ld bc,1136
        exx
zt3l:
        ld bc,00CEh
        ld a,(0E008h)
        ld e,a
        in a,(c)
        xor e
        rlca
        and 1
        ld e,a
        ld d,0
        add iy,de
        cp 0
        exx
        dec bc
        ld a,b
        or c
        exx
        jp nz,zt3l
        ret

; test 4: CPI - L = 155 T, d Zilog 110 px, emulátor 110 px
zt4:
        ld iy,0
        exx
        ld bc,1136
        exx
zt4l:
        ld hl,0E008h
        ld a,(0E008h)
        ld e,a
        ld a,7Fh
        cpi
        push af
        pop bc
        ld a,c
        xor e
        rlca
        and 1
        ld e,a
        ld d,0
        add iy,de
        cp 0
        exx
        dec bc
        ld a,b
        or c
        exx
        jp nz,zt4l
        ret

; test 5: INI - L = 139 T, d Zilog 85 px, emulátor 80 px
zt5:
        ld iy,0
        exx
        ld bc,1136
        exx
zt5l:
        ld bc,01CEh
        ld hl,SCRATCH
        ld a,(0E008h)
        ld e,a
        ini
        ld a,(SCRATCH)
        xor e
        rlca
        and 1
        ld e,a
        ld d,0
        add iy,de
        exx
        dec bc
        ld a,b
        or c
        exx
        jp nz,zt5l
        ret

; test 6: IND - L = 139 T, d Zilog 85 px, emulátor 80 px
zt6:
        ld iy,0
        exx
        ld bc,1136
        exx
zt6l:
        ld bc,01CEh
        ld hl,SCRATCH
        ld a,(0E008h)
        ld e,a
        ind
        ld a,(SCRATCH)
        xor e
        rlca
        and 1
        ld e,a
        ld d,0
        add iy,de
        exx
        dec bc
        ld a,b
        or c
        exx
        jp nz,zt6l
        ret

; test 7: INIR B1 - L = 139 T, d Zilog 85 px, emulátor 80 px
zt7:
        ld iy,0
        exx
        ld bc,1136
        exx
zt7l:
        ld bc,01CEh
        ld hl,SCRATCH
        ld a,(0E008h)
        ld e,a
        inir
        ld a,(SCRATCH)
        xor e
        rlca
        and 1
        ld e,a
        ld d,0
        add iy,de
        exx
        dec bc
        ld a,b
        or c
        exx
        jp nz,zt7l
        ret

; test 8: LDA IX - L = 123 T, d Zilog 115 px, emulátor 90 px
zt8:
        ld iy,0
        exx
        ld bc,1136
        exx
zt8l:
        ld ix,0E008h
        ld a,(0E008h)
        ld e,a
        ld a,(ix+0)
        xor e
        rlca
        and 1
        ld e,a
        ld d,0
        add iy,de
        exx
        dec bc
        ld a,b
        or c
        exx
        jp nz,zt8l
        ret

; test 9: BIT7 IX - L = 157 T, d Zilog 115 px, emulátor 105 px
zt9:
        ld iy,0
        exx
        ld bc,1136
        exx
zt9l:
        ld ix,0E008h
        ld a,(0E008h)
        ld e,a
        bit 7,(ix+0)
        push af
        pop bc
        ld a,c
        rlca
        cpl
        xor e
        rlca
        and 1
        ld e,a
        ld d,0
        add iy,de
        exx
        dec bc
        ld a,b
        or c
        exx
        jp nz,zt9l
        ret

; tabulka: adresa testu, d Zilog (px), d emulátor (px), název 9 znaků
zttab:
        dw zt0
        db 85, 85, "LDA NN   "
        dw zt1
        db 90, 90, "CP HL    "
        dw zt2
        db 75, 75, "IN A N   "
        dw zt3
        db 80, 80, "IN A C   "
        dw zt4
        db 110, 110, "CPI      "
        dw zt5
        db 85, 80, "INI      "
        dw zt6
        db 85, 80, "IND      "
        dw zt7
        db 85, 80, "INIR B1  "
        dw zt8
        db 115, 90, "LDA IX   "
        dw zt9
        db 115, 105, "BIT7 IX  "
