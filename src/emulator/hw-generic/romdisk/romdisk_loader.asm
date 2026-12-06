; romdisk_loader.asm - zavaděč MZF pro obraz ROM disku (plán R4)
;
; Sestavení: pasmo --bin romdisk_loader.asm romdisk_loader.bin (pasmo 0.5.5);
; bajty jsou přepsané do pole c_romdisk_loader v romdisk_image.c. Po změně
; tohoto zdroje je nutné pole přepsat a zkontrolovat offsety portu
; (ROMDISK_LOADER_PORT_OFS1, ROMDISK_LOADER_PORT_OFS2 v romdisk_image.h).
;
; IPL (@RDLOAD 0E6DAh) zavede tento kód z ROM disku na 1200h a ]GOPGM
; (0ECFCh) ho přesune na adresu z hlavičky SRAM a spustí (JP (IX)).
; Kód je přemístitelný (jen relativní skoky, žádná vlastní data), takže
; může ležet na 1200h nebo pod 0D000h podle toho, kam jde tělo programu.
;
; Ukazatel ROM disku stojí po @RDLOAD za daty zavaděče (hlavička SRAM 9 B
; a FSIZE zavaděče). Dál v obrazu leží hlavička MZF (128 B) a tělo MZF.
;
; Stav na konci jako po zavedení z kazety (IPL, ]GOCMT 0E99Dh -> ]GOPGM):
; DI (CMTEND 0554h bez EI, EIFLG 119Ch je po nulování 10F1h-11EFh 0),
; BC = 0100h, HL = 1200h, BC' = 0, DE' a HL' jako zbytek přesunu v ]GOPGM,
; IX = FEXEC, skok JP (IX). DE a AF se liší (zbytky, kazeta je nedefinuje).

        ORG     0

MZFHDR  EQU     10F0h           ; hlavička MZF jako po @RHEAD
FSIZE   EQU     1102h           ; délka těla
FSTRT   EQU     1104h           ; zaváděcí adresa
FEXEC   EQU     1106h           ; spouštěcí adresa
MGBASE  EQU     1200h
PORT    EQU     0F9h            ; datový port ROM disku (báze + 1), přepisuje se

LOADER:
        DI                      ; jako kazeta: program startuje se zakázaným přerušením
        LD      C,PORT          ; offset 1 = ROMDISK_LOADER_PORT_OFS1
        LD      HL,MZFHDR
        LD      B,128
        INIR                    ; hlavička MZF na 10F0h-116Fh
        LD      IX,(FEXEC)
        ; BC', DE', HL' jako po přesunu v ]GOPGM (0ED2Eh-0ED3Eh)
        LD      HL,(FSTRT)
        LD      DE,(FSIZE)
        LD      A,H
        CP      MGBASE/256
        JR      C,MVUP           ; FSTRT < 1200h: LDIR
        JR      NZ,MVDOWN         ; FSTRT >= 1300h: LDDR
        LD      A,L
        OR      A
        JR      NZ,MVDOWN         ; 1201h-12FFh: LDDR
MVUP:                            ; LDIR: HL' = 1200h + délka, DE' = FSTRT + délka
        ADD     HL,DE
        EX      DE,HL
        LD      HL,(FSIZE)
        LD      BC,MGBASE
        ADD     HL,BC
        JR      ALTSET
MVDOWN:                           ; LDDR: HL' = 11FFh, DE' = FSTRT - 1
        DEC     HL
        EX      DE,HL
        LD      HL,MGBASE-1
ALTSET:
        LD      BC,0
        EXX
        ; dolní RAM jen pro FSTRT = FEXEC = 0, jako ]GOPGM (0ED0Dh-0ED1Eh)
        LD      HL,(FSTRT)
        LD      DE,(FSIZE)
        LD      BC,(FEXEC)
        LD      A,B
        OR      C
        OR      H
        OR      L
        JR      NZ,BODY
        OUT     (0E0h),A
BODY:
        LD      C,PORT          ; offset ROMDISK_LOADER_PORT_OFS2
        LD      A,E
        OR      A
        JR      Z,BLOCKS
        LD      B,A
        INIR                    ; FSIZE mod 256 bajtů
BLOCKS:
        LD      A,D
        OR      A
        JR      Z,START
BLOCK:
        LD      B,0
        INIR                    ; po 256 bajtech
        DEC     D
        JR      NZ,BLOCK
START:
        LD      BC,0100h        ; kód zařízení kazety
        LD      HL,MGBASE
        JP      (IX)

        END
