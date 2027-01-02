; sjasmplus --raw=rrd11-test.bin rrd11-test.asm
; MZF header: type 01h, load and execute at 3000h.
; RRD 1.1 preset: JP3=Y7, normal latch, IC10..IC13 on Y0..Y3.

        ORG 3000h

PAGE    EQU 0E8h
BANK    EQU 0E9h
DATA    EQU 0EAh
ADDR    EQU 0EBh
PRINT   EQU 0012h
NEWLINE EQU 0006h
KEY     EQU 001Bh
RESULT  EQU 2FE0h               ; Result for automated verification.

start:
        ld      sp,2FD0h
        xor     a
        ld      (RESULT),a
menu:
        ld      hl,menu_text
        call    puts
        call    getkey
        cp      '0'
        jp      z,0
        sub     '1'
        cp      3
        jr      nc,menu
        inc     a
        ld      (selection),a
        ld      hl,warning
        call    puts
        call    getkey
        cp      '9'
        jr      nz,menu
        xor     a
        ld      (RESULT),a
        call    flash_id
        jr      nz,wrong_board
        ld      a,(selection)
        bit     0,a
        call    nz,ram_test
        ld      a,(selection)
        bit     1,a
        call    nz,flash_test
        ld      a,0A5h
        ld      (RESULT),a
        ld      hl,passed
        call    puts
        jr      menu

wrong_board:
        ld      a,0E0h
        ld      (RESULT),a
        ld      hl,wrong_board_text
        call    puts
        jr      menu

; D is the logical bank (00h..1Fh). Selecting each bank explicitly
; works with JP10 configured for 16-bit wrapping or full cascade.
seek:
        ld      a,d
        rrca
        rrca
        rrca
        rrca
        and     1
        out     (PAGE),a
        ld      a,d
        and     0Fh
        out     (BANK),a
        ld      b,h
        ld      c,ADDR
        out     (c),l
        ret

ram_test:
        ld      hl,ram_text
        call    puts
        ld      e,0
ram_pass:
        ld      d,0
ram_write_bank:
        ld      hl,0
        call    seek
ram_write_byte:
        call    ram_pattern
        out     (DATA),a
        inc     hl
        ld      a,h
        or      l
        jr      nz,ram_write_byte
        inc     d
        ld      a,d
        cp      18h
        jr      nz,ram_write_bank
        ld      d,0
ram_read_bank:
        ld      hl,0
        call    seek
ram_read_byte:
        call    ram_pattern
        ld      b,a
        in      a,(DATA)
        cp      b
        jp      nz,bad_byte
        inc     hl
        ld      a,h
        or      l
        jr      nz,ram_read_byte
        inc     d
        ld      a,d
        cp      18h
        jr      nz,ram_read_bank
        ld      a,e
        cpl
        ld      e,a
        or      a
        jr      nz,ram_pass
        ld      hl,ram_ok
        jp      puts

ram_pattern:
        ld      a,h
        xor     l
        xor     d
        xor     e
        ret

flash_test:
        ld      hl,flash_text
        call    puts
        ld      e,0
flash_pass:
        ld      hl,erase_text
        call    puts
        ld      a,80h
        call    command
        ld      a,10h
        call    command
        call    wait_erase
        ld      d,18h
erase_check_bank:
        ld      hl,0
        call    seek
erase_check_byte:
        in      a,(DATA)
        ld      b,0FFh
        cp      b
        jp      nz,bad_byte
        inc     hl
        ld      a,h
        or      l
        jr      nz,erase_check_byte
        inc     d
        ld      a,d
        cp      20h
        jr      nz,erase_check_bank
        ld      hl,program_text
        call    puts
        ld      d,18h
flash_write_bank:
        push    de
        ld      a,d
        call    hex
        ld      a,' '
        call    PRINT
        pop     de
        ld      hl,0
flash_write_byte:
        ld      a,0A0h
        call    command
        call    seek
        call    flash_pattern
        out     (DATA),a
        ld      (expected),a
        ld      ix,256
flash_poll:
        call    seek
        in      a,(DATA)
        ld      c,a
        ld      a,(expected)
        cp      c
        jr      nz,flash_retry
        ; A matching value must also be stable across two reads.
        call    seek
        in      a,(DATA)
        ld      c,a
        ld      a,(expected)
        cp      c
        jr      z,flash_next
flash_retry:
        dec     ix
        ld      a,ixh
        or      ixl
        jr      nz,flash_poll
        ld      a,(expected)
        ld      b,a
        ld      a,c
        jp      bad_byte
flash_next:
        inc     hl
        ld      a,h
        or      l
        jr      nz,flash_write_byte
        inc     d
        ld      a,d
        cp      20h
        jr      nz,flash_write_bank
        ld      hl,verify_text
        call    puts
        ld      d,18h
flash_read_bank:
        ld      hl,0
        call    seek
flash_read_byte:
        call    flash_pattern
        ld      b,a
        in      a,(DATA)
        cp      b
        jp      nz,bad_byte
        inc     hl
        ld      a,h
        or      l
        jr      nz,flash_read_byte
        inc     d
        ld      a,d
        cp      20h
        jr      nz,flash_read_bank
        ld      a,e
        cpl
        ld      e,a
        or      a
        jp      nz,flash_pass
        ld      hl,flash_ok
        jp      puts

flash_pattern:
        ld      a,h
        xor     l
        xor     d
        jr      nz,flash_ff
        inc     a
flash_ff:
        cp      0FFh
        jr      nz,flash_pattern_ready
        dec     a               ; Neither pass supplies an erased FF byte.
flash_pattern_ready:
        xor     e
        ret

; The second unlock cycle uses physical 2AAAh on IC13. The upper
; address nibble is still 8 after the first cycle at physical 5555h.
command:
        push    af
        ld      a,0AAh
        call    write_5555
        ld      bc,2AEBh
        ld      a,0AAh
        out     (c),a
        ld      a,55h
        out     (DATA),a
        pop     af
write_5555:
        push    af
        ld      a,1
        out     (PAGE),a
        ld      a,8
        out     (BANK),a
        ld      bc,55EBh
        ld      a,55h
        out     (c),a
        pop     af
        out     (DATA),a
        ret

flash_id:
        ld      a,90h
        call    command
        ld      d,18h
        ld      hl,0
        call    seek
        in      a,(DATA)
        cp      1
        jr      nz,id_exit
        in      a,(DATA)
        cp      0A4h
id_exit:
        push    af
        ld      a,0F0h
        call    write_5555
        pop     af
        ret

wait_erase:
        ld      ix,0
        ld      iy,0
        ld      d,18h
        ld      hl,0
erase_poll:
        call    seek
        in      a,(DATA)
        cp      0FFh
        jr      nz,erase_retry
        call    seek
        in      a,(DATA)
        cp      0FFh
        ret     z
erase_retry:
        dec     ix
        ld      a,ixh
        or      ixl
        jr      nz,erase_poll
        dec     iy
        ld      a,iyl
        cp      0C0h             ; 64 blocks of 65536 bounded polls.
        jr      nz,erase_poll
        ld      a,0E2h
        ld      (RESULT),a
        ld      hl,erase_timeout
        call    puts
        jp      start_menu

bad_byte:
        ld      (actual),a
        ld      a,b
        ld      (expected),a
        ld      a,d
        ld      (bad_bank),a
        ld      (bad_addr),hl
        ld      a,0E1h
        ld      (RESULT),a
        ld      hl,fail_text
        call    puts
        ld      a,(bad_bank)
        call    hex
        ld      a,':'
        call    PRINT
        ld      a,(bad_addr+1)
        call    hex
        ld      a,(bad_addr)
        call    hex
        ld      hl,exp_text
        call    puts
        ld      a,(expected)
        call    hex
        ld      hl,got_text
        call    puts
        ld      a,(actual)
        call    hex
        call    NEWLINE
start_menu:
        ld      sp,2FD0h
        jp      menu

getkey:
        call    KEY
        or      a
        jr      nz,getkey
key_press:
        call    KEY
        or      a
        jr      z,key_press
        ret

puts:
        ld      a,(hl)
        inc     hl
        or      a
        ret     z
        push    hl
        cp      13
        jr      z,puts_newline
        call    PRINT
        jr      puts_continue
puts_newline:
        call    NEWLINE
puts_continue:
        pop     hl
        jr      puts

hex:
        push    af
        rrca
        rrca
        rrca
        rrca
        call    digit
        pop     af
digit:
        and     0Fh
        add     a,'0'
        cp      '9'+1
        jr      c,print_digit
        add     a,7
print_digit:
        jp      PRINT

selection: db 0
actual:    db 0
expected:  db 0
bad_bank:  db 0
bad_addr:  dw 0

menu_text: db 13,"RRD 1.1 FULL MEMORY TEST",13
           db "1 RAM  2 FLASH  3 BOTH  0 EXIT",13,0
warning:   db "SELECTED MEMORY WILL BE ERASED.",13
           db "USE A TEST IMAGE OR BACK UP FIRST.",13
           db "9 CONFIRMS; OTHER KEY CANCELS.",13,0
wrong_board_text: db "FLASH ID FAILED. CHECK RRD SETUP AND WP.",13,0
ram_text:      db "RAM: 24 BANKS, TWO PATTERNS...",13,0
ram_ok:        db "RAM OK",13,0
flash_text:    db "FLASH: 8 BANKS, TWO ERASE/WRITE PASSES",13,0
erase_text:    db "ERASE AND VERIFY FF...",13,0
program_text:  db "PROGRAM BANKS: ",0
verify_text:   db 13,"VERIFY FLASH...",13,0
flash_ok:      db "FLASH OK",13,0
passed:        db "PASS",13,0
erase_timeout: db "FAIL: FLASH ERASE TIMEOUT",13,0
fail_text:     db "FAIL BANK:ADDR ",0
exp_text:      db " EXP ",0
got_text:      db " GOT ",0
