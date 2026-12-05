; UCTEST: self-test of the Unicard mk3b firmware 0.37 (UC API rev 2, docs/api.md) on the Sharp MZ-800.
; Copyright (C) 2026 Martin Lukasek. GPL-3.0-or-later, see LICENSE.
;
; An MZ-700 mode program at 1200h (run it from the Unicard Manager 3.0), the monitor ROM prints. Every test
; prints a line OK / FAIL, the same text goes to /UCTEST/RESULT.TXT at the end (docs/hw-otazky.md 12).
; It works in /UCTEST and removes its own files there. Outside it, it changes nothing for good:
;   - SETCONFIG adds a key UCTEST to [MZ800] of /unicard/unicard.cfg and removes it again (a copy of the file
;     goes to /UCTEST/UNICARD.BAK first);
;   - RTCSETD sets the date it has just read;
;   - eject only on a unit that MOUNTS shows empty;
;   - RESTART at the end (the repository as after power-on, network.cfg read again).
; Every command also gets its WAIT measured by the 8253 counter 1 (15.6 kHz, 64 us a step): a line "W ms name",
; the ones over 20 ms again at the end (docs/rozhodnuti.md, WAIT). Also the longest single byte while 32 KB are
; written and read (the cache pages go to and come from the SD card).
; Optional parts:
;   - with /UCTEST/BIG.BIN (any file up to 4 MB, put there by hand): COPY to BIG2.BIN, the time by the card's
;     clock and a RAM pattern checked after it (fw 0.27 holds the Z80 in WAIT for the whole copy, no DRAM
;     refresh); the copy must run in the background (status bit 6, a command meanwhile = 5, STORNO cancels a
;     copy to BIG3.BIN), the longest WAIT of a status read meanwhile; then WAIT of TRUNC of the copy to the half
;     and of its UNLINK;
;   - with /UCTEST/HUGE.BIN (any big file, 64 KB and more): WAIT of OPEN, of SEEK far forward (FatFs goes
;     along the cluster chain) and 1 MB back (an earlier cluster: FatFs goes from the start of the file);
;   - with LINK=1 and a DNSADDR in GETCONFIG STATUS: DNSREQ / DNSRES of github.com (up to 15 s);
;   - with the network (LISTVOL has cloud:): the volume cloud: of api.mzpico.com: the listing of cloud:/, the
;     download of cloud:/featured/Fatty.mzf (OPEN, the status reads meanwhile), a missing file = 7/3.
;     (Bomber_Man.mzf till 2026-11-25: the server no longer has it.)

        org 1200h

UC_CMD      equ 50h
UC_DATA     equ 51h

C_RESET     equ 00h
C_STSR      equ 03h
C_STORNO    equ 04h
C_REV       equ 05h
C_REVD      equ 06h
C_MOUNT     equ 10h
C_CHDIR     equ 21h
C_GETCWD    equ 22h
C_STAT      equ 30h
C_UNLINK    equ 31h
C_MKDIR     equ 40h
C_READDIR   equ 41h
C_FILELIST  equ 42h
C_OPEN      equ 50h
C_SEEK      equ 51h
C_TRUNC     equ 52h
C_CLOSE     equ 54h
C_TELL      equ 55h
C_SIZE      equ 56h
C_RTCSETD   equ 60h
C_RTCGETD   equ 62h
C_RTCGETT   equ 63h
C_TCPSEND   equ 85h
C_DNSREQ    equ 88h
C_DNSRES    equ 89h
C_GETCONFIG equ 92h
C_INFO      equ 95h
C_MOUNTS    equ 98h
C_SETCONFIG equ 99h
C_COPY      equ 9Ah
C_RESTART   equ 9Bh
C_LISTVOL   equ 90h

FA_R        equ 01h
FA_W        equ 02h
FA_CA       equ 08h             ; create always
FA_SHA      equ 20h             ; SharpASCII conversion of the data

S_DOUT      equ 02h
S_DIR       equ 04h
S_READ      equ 08h

LETNL       equ 0006h           ; monitor: new line
PRNT        equ 0012h           ; monitor: print the character A
GETKY       equ 001Bh           ; monitor: key in A, 0 = none

DNS_RESOLVING equ 1             ; DNSRES state (firmware emu_DNS.h)
DNS_RESOLVED  equ 2

PAT         equ 4000h           ; RAM pattern during the big COPY, 4000h-7DFFh (all DRAM rows)
PAT_END     equ 7Eh             ; high byte of the end (the stack is under 8000h)
LOGBUF      equ 8000h           ; the text of RESULT.TXT (up to 7 KB)
LOGEND      equ 9C00h
BUF         equ 0A000h          ; records (4 KB)
BUF2        equ 0B000h          ; second snapshot (4 KB)
FAILMAX     equ 24              ; failed tests listed again at the end
SLOWMAX     equ 24              ; WAITs over the limit listed again at the end
LIMIT10     equ 200             ; the WAIT limit in tenths of ms (20 ms, docs/rozhodnuti.md)
CT_1        equ 0E005h          ; 8253 counter 1 (MZ-700 mode, memory mapped)
CT_CTRL     equ 0E007h          ; 8253 control word

start:
        ld sp,8000h
        ld hl,LOGBUF
        ld (logp),hl
        ld hl,s_title
        call out_line
        ld a,74h                ; 8253 counter 1 (15.6 kHz, sm800 4-4): mode 2, count 65536 (4.2 s), 64 us a step
        ld (CT_CTRL),a
        xor a
        ld (CT_1),a
        ld (CT_1),a
        ld hl,s_wait
        call out_line
        ld a,C_CLOSE            ; no file open from before
        call cmd
        ld a,C_RESET
        call cmd
        call tm_start
        ld a,C_MKDIR            ; /UCTEST (may exist)
        call cmd
        ld hl,p_dir
        call str
        ld hl,t_mkdir
        call tm_end

; ---- identification ----
        ld a,C_REVD             ; REVD 0.37
        call cmd
        ld hl,vbuf
        ld b,4
        call getn
        ld hl,vbuf
        ld de,e_revd
        ld b,3
        call memcmp
        ld hl,n_revd
        call result
        ld hl,s_rev             ; REV text after an output (Q6)
        call out_str
        ld a,C_REV
        call cmd
        ld hl,vbuf
        ld b,30
rev_l:  call get
        ld (hl),a
        inc hl
        cp 0Dh
        jr z,rev_e
        call out_char
        djnz rev_l
rev_e:  call out_nl
        ld hl,vbuf
        ld de,e_rev
        ld b,12
        call memcmp
        ld hl,n_rev
        call result
        ld a,C_INFO             ; INFO revision 2, board 1, UC bits 007Fh
        call cmd
        call sts
        jr c,info_f
        and S_DOUT
        jr z,info_f
        ld a,(sts2)
        cp 16
        jr nz,info_f
        ld hl,vbuf
        ld b,16
        call getn
        ld a,(vbuf)
        cp 2
        jr nz,info_f
        ld a,(vbuf+1)
        cp 1
        jr nz,info_f
        ld a,(vbuf+8)           ; the flags of 0.29 (0.31 adds 80h, the cloud: tested below)
        and 7Fh
        cp 7Fh
        jr nz,info_f
        ld a,(vbuf+9)           ; high flags: only 01h the remote keys RKEY 9Ch (fw 0.37), 02h ftp: (fw 0.38)
        and 0FCh
        jr z,info_r
info_f: scf
info_r: ld hl,n_info
        call result
        ld hl,s_flags
        call out_str
        ld a,(vbuf+9)
        call out_hex
        ld a,(vbuf+8)
        call out_hex
        ld hl,s_mzpico
        call out_str
        ld a,(vbuf+3)
        call out_hex
        call out_nl

; ---- error codes (Q11) ----
        ld a,7Fh                ; unknown command = 1
        call cmd
        ld c,1
        call err_is
        ld hl,n_e_unk
        call result
        ld a,C_STORNO
        call cmd
        ld a,C_RESET            ; TELL without a file = 4
        call cmd
        ld a,C_TELL
        call cmd
        ld c,4
        call err_is
        ld hl,n_e_tell
        call result
        ld a,C_OPEN             ; OPEN of a missing file = 6, FRESULT 4
        call cmd
        ld a,FA_R
        call dat
        ld hl,p_nofile
        call str
        ld c,6
        call err_is
        jr c,eo_r
        ld a,(sts3)
        cp 4
        jr z,eo_r
        scf
eo_r:   ld hl,n_e_open
        call result
        ld a,C_CHDIR            ; parameter overflow = 3 (254 characters fill the 255 B buffer)
        call cmd
        ld b,254
eov_l:  ld a,'A'
        call dat
        djnz eov_l
        ld c,3
        call err_is
        ld hl,n_e_ovf
        call result
        ld a,C_RESET
        call cmd
        ld a,C_MOUNT            ; MOUNT unit 9 = 2
        call cmd
        ld a,9
        call dat
        ld hl,p_x
        call str
        ld c,2
        call err_is
        ld hl,n_e_unit
        call result

; ---- files ----
        call tm_start
        ld a,C_OPEN             ; 10000 bytes, write only (Q7: past 4 KB)
        call cmd
        ld a,FA_W+FA_CA
        call dat
        ld hl,p_t1
        call str
        ld hl,t_opennew
        call tm_end
        call sts
        jr c,w_r
        ld hl,0
w_loop: ld a,l
        xor h
        out (UC_DATA),a
        inc hl
        ld a,h
        cp 27h                  ; 10000 = 2710h
        jr nz,w_loop
        ld a,l
        cp 10h
        jr nz,w_loop
        call sts
        jr c,w_r
        call tm_start
        ld a,C_CLOSE
        call cmd
        ld hl,t_closew
        call tm_end
        call sts
w_r:    ld hl,n_write
        call result
        call tm_start
        ld a,C_OPEN             ; SIZE 10000
        call cmd
        ld a,FA_R
        call dat
        ld hl,p_t1
        call str
        ld hl,t_openr
        call tm_end
        in a,(UC_DATA)          ; byte 0 (the cache is loaded now)
        call sts                ; the status pointer is parked now (4 bytes read)
        in a,(UC_DATA)          ; byte 1 (fast path from the cache)
        in a,(UC_CMD)           ; without STSR: status byte 0 again (Q3)
        and S_READ
        sub S_READ
        add a,0FFh              ; CF = 1 when the READ bit is missing
        ld hl,n_q3ptr
        call result
        ld de,10000
        call size_is
        ld hl,n_size
        call result
        call tm_start
        ld a,0                  ; read back from 0
        ld hl,0
        call seek
        ld hl,t_seek0
        call tm_end
        ld hl,0
        ld de,0                 ; differing bytes
r_loop: in a,(UC_DATA)
        ld b,a
        ld a,l
        xor h
        cp b
        jr z,r_same
        inc de
r_same: inc hl
        ld a,h
        cp 27h
        jr nz,r_loop
        ld a,l
        cp 10h
        jr nz,r_loop
        ld a,d
        or e
        add a,0FFh
        ld hl,n_read
        call result
        ld a,0                  ; SEEK 0: 5000
        ld hl,5000
        ld de,5000
        call seek_check
        ld hl,n_seek0
        call result
        ld a,1                  ; SEEK 1: 10 from the end = 9990
        ld hl,10
        ld de,9990
        call seek_check
        ld hl,n_seek1
        call result
        ld a,3                  ; SEEK 3: back 991 from 9991 = 9000
        ld hl,991
        ld de,9000
        call seek_check
        ld hl,n_seek3
        call result
        ld a,2                  ; SEEK 2: forward 500 from 9001 = 9501
        ld hl,500
        ld de,9501
        call seek_check
        ld hl,n_seek2
        call result
        ld a,55h                ; writing to a file opened for reading = 4 (Q7)
        out (UC_DATA),a
        ld c,4
        call err_is
        ld hl,n_wro
        call result
        ld a,C_CLOSE
        call cmd
        ld a,C_OPEN             ; TRUNC at 3000 after SEEK (Q1b: FatFs stands at 4096)
        call cmd
        ld a,FA_R+FA_W
        call dat
        ld hl,p_t1
        call str
        ld a,0
        ld hl,3000
        call seek
        call tm_start
        ld a,C_TRUNC
        call cmd
        ld hl,t_trunc
        call tm_end
        call sts
        push af
        ld a,C_CLOSE
        call cmd
        pop af
        jr c,tr_r
        call open_r_t1
        ld de,3000
        call size_is
tr_r:   ld hl,n_trunc
        call result
        ld a,C_CLOSE
        call cmd
        ld a,C_OPEN             ; OPEN closes the previous file (Q5)
        call cmd
        ld a,FA_W+FA_CA
        call dat
        ld hl,p_t5
        call str
        ld b,100
q5_w:   ld a,55h
        out (UC_DATA),a
        djnz q5_w
        call open_r_t1          ; no CLOSE before
        ld a,C_CLOSE
        call cmd
        ld a,C_OPEN
        call cmd
        ld a,FA_R
        call dat
        ld hl,p_t5
        call str
        ld de,100
        call size_is
        jr c,q5_r
        in a,(UC_DATA)
        cp 55h
        jr z,q5_r
        scf
q5_r:   ld hl,n_q5
        call result
        ld a,C_CLOSE
        call cmd
        ld a,C_OPEN             ; SharpASCII on reading: 'a' -> A1h on every path (Q3)
        call cmd
        ld a,FA_W+FA_CA
        call dat
        ld hl,p_t6
        call str
        ld b,200
sa_w:   ld a,'a'
        out (UC_DATA),a
        djnz sa_w
        ld a,C_CLOSE
        call cmd
        ld a,C_OPEN
        call cmd
        ld a,FA_R+FA_SHA
        call dat
        ld hl,p_t6
        call str
        ld b,200
        ld c,0
sa_r:   in a,(UC_DATA)
        cp 0A1h
        jr z,sa_same
        inc c
sa_same: djnz sa_r
        ld a,C_CLOSE
        call cmd
        ld a,c
        or a
        add a,0FFh
        ld hl,n_sha
        call result

; ---- WAIT of single bytes while the cache pages go to and come from the SD card (32 KB) ----
        ld a,C_OPEN
        call cmd
        ld a,FA_W+FA_CA
        call dat
        ld hl,p_t7
        call str
        ld bc,8000h
        call maxwrite
        ld hl,(tm_max)
        ld bc,t_wrmax
        call tm_rep
        call tm_start
        ld a,C_CLOSE
        call cmd
        ld hl,t_close32
        call tm_end
        ld a,C_OPEN
        call cmd
        ld a,FA_R
        call dat
        ld hl,p_t7
        call str
        ld bc,8000h
        call maxread
        ld hl,(tm_max)
        ld bc,t_rdmax
        call tm_rep
        ld a,C_CLOSE
        call cmd
        call tm_start
        ld hl,p_t7
        call unlink
        ld hl,t_unlink32
        call tm_end

; ---- long names (Q2), FILELIST ----
        ld a,C_OPEN
        call cmd
        ld a,FA_W+FA_CA
        call dat
        ld hl,p_long
        call str
        ld a,C_CLOSE
        call cmd
        call tm_start
        ld a,C_READDIR          ; READDIR: the long name at 23, its length at 22
        call cmd
        ld hl,p_dir
        call str
        ld hl,t_readdir
        call tm_end
        ld c,0                  ; found
        ld e,30                 ; at most 30 records
rd_l:   call sts
        and S_DIR
        jr z,rd_e
        ld hl,BUF
        ld b,55
        call getn
        push de
        call lfn_is
        pop de
        jr c,rd_n
        ld c,1
rd_n:   dec e
        jr nz,rd_l
rd_e:   ld a,c
        sub 1                   ; CF = 1 when not found
        ld hl,n_readdir
        call result
        call tm_start
        ld a,C_STAT             ; STAT the same
        call cmd
        ld hl,p_long
        call str
        ld hl,t_stat
        call tm_end
        call sts
        jr c,st_r
        ld hl,BUF
        ld b,55
        call getn
        call lfn_is
st_r:   ld hl,n_stat
        call result
        call tm_start
        ld a,C_FILELIST         ; FILELIST: "T1.BIN" 0Dh "3000" 0Dh
        call cmd
        ld hl,p_dir
        call str
        ld hl,t_filelist
        call tm_end
        call read_dir_text
        ld de,e_fl
        ld c,12
        call find
        ld hl,n_filelist
        call result

; ---- COPY ----
        call tm_start
        ld a,C_COPY
        call cmd
        ld hl,p_t1
        call str
        ld hl,p_t2
        call str
        ld hl,t_copy
        call tm_end
        call wait_bg            ; (a copy may run in the background)
        jr c,cp_r
        ld a,C_OPEN
        call cmd
        ld a,FA_R
        call dat
        ld hl,p_t2
        call str
        ld de,3000
        call size_is
        jr c,cp_r
        ld a,0
        ld hl,2999
        ld de,2999
        call seek_check
cp_r:   ld hl,n_copy
        call result
        ld a,C_CLOSE
        call cmd
        call open_r_t1          ; COPY with an open file = 5
        ld a,C_COPY
        call cmd
        ld hl,p_t1
        call str
        ld hl,p_t3
        call str
        ld c,5
        call err_is
        ld hl,n_copy_busy
        call result
        ld a,C_CLOSE
        call cmd
        ld a,C_COPY             ; COPY to itself = 6, FR_DENIED (7)
        call cmd
        ld hl,p_t1
        call str
        ld hl,p_t1
        call str
        ld c,6
        call err_is
        jr c,cps_r
        ld a,(sts3)
        cp 7
        jr z,cps_r
        scf
cps_r:  ld hl,n_copy_self
        call result

; ---- COPY of a big file (only with /UCTEST/BIG.BIN): the time and the RAM after the long WAIT ----
        ld a,C_STAT
        call cmd
        ld hl,p_big
        call str
        call sts
        jp c,big_none
        ld hl,BUF
        ld b,55
        call getn
        ld hl,BUF               ; its size
        ld de,bigsz
        ld bc,4
        ldir
        ld a,(bigsz+3)          ; up to 4 MB: a longer WAIT is not taken
        or a
        jp nz,big_over
        ld a,(bigsz+2)
        cp 41h
        jp nc,big_over
        call pat_fill
        ld hl,t0
        call rtc_time
        call tm_start
        ld a,C_COPY             ; fw 0.27: the whole copy under WAIT (no DRAM refresh); later in the background
        call cmd
        ld hl,p_big
        call str
        ld hl,p_big2
        call str
        call tm_stop            ; the WAIT of the command itself
        ld hl,(tm_tk)
        ld (cmd_tk),hl
        ld hl,0
        ld (cmd_s),hl
        call sts                ; the first status: bit 6 = the copy runs in the background
        ld (bg_sts),a
        and 40h
        jr nz,bgb_busy
        ld hl,t1                ; fw 0.27: the copy is over, its seconds (the clock refuses meanwhile)
        call rtc_time
        call elapsed
        ld (cmd_s),hl
        scf
        jr bgb_r
bgb_busy:
        ld a,C_INFO             ; a command meanwhile = 5, the copy goes on
        call cmd
        ld c,5
        call err_is
bgb_r:  ld hl,n_bgbusy
        call result
        call wait_bg            ; to the end of the copy
        push af
        ld hl,t1
        call rtc_time
        pop af
        jr c,bg_r
        ld a,C_STAT             ; the copy has the same size
        call cmd
        ld hl,p_big2
        call str
        call sts
        jr c,bg_r
        ld hl,BUF
        ld b,55
        call getn
        ld hl,BUF
        ld de,bigsz
        ld b,4
        call memcmp
bg_r:   ld hl,n_big
        call result
        ld a,(bg_sts)           ; it ran in the background
        and 40h
        sub 40h
        add a,0FFh              ; CF = 1 without bit 6
        ld hl,n_bgcopy
        call result
        call pat_check
        ld hl,n_bigram
        call result
        ld hl,s_big
        call out_str
        ld hl,bigsz
        call out_dec32
        ld hl,s_bytes
        call out_str
        call elapsed
        call out_dec16
        ld hl,s_secs
        call out_line
        ld hl,(cmd_s)           ; the command: under 4 s the counter has it exactly, else the clock's seconds
        ld a,h
        or a
        jr nz,bg_long
        ld a,l
        cp 4
        jr nc,bg_long
        ld hl,(cmd_tk)
        ld bc,t_copybig
        call tm_rep
        jr bg_times
bg_long:
        ld b,l                  ; ms = seconds * 1000 (65535 at most)
        ld hl,0
        ld de,1000
bg_ms:  add hl,de
        jr c,bg_max
        djnz bg_ms
        jr bg_add
bg_max: ld hl,0FFFFh
bg_add: ld bc,t_copybig
        call slow_add
bg_times:
        ld hl,(tm_max)          ; the longest status read during the copy
        ld bc,t_bgpoll
        call tm_rep
        ld hl,s_bk0
        call bk_print           ; how the status reads during the copy were spread
        call big_cut
        call big_storno
        jp big_done
big_over:
        ld hl,s_bigover
        call out_line
        jp big_done
big_none:
        ld hl,s_nobig
        call out_line
big_done:
        ld a,C_STAT             ; WAIT of SEEK in a huge file (only with /UCTEST/HUGE.BIN)
        call cmd
        ld hl,p_huge
        call str
        call sts
        jr c,huge_none
        ld hl,BUF
        ld b,55
        call getn
        ld hl,BUF
        ld de,hugesz
        ld bc,4
        ldir
        ld hl,s_huge
        call out_str
        ld hl,hugesz
        call out_dec32
        ld hl,s_bytes0
        call out_line
        call huge_times
        jr huge_done
huge_none:
        ld hl,s_nohuge
        call out_line
huge_done:

; ---- MOUNTS, eject ----
        call tm_start
        ld a,C_MOUNTS
        call cmd
        ld hl,t_mounts
        call tm_end
        ld hl,BUF
        ld de,0
mo_l:   call sts
        and S_DOUT
        jr z,mo_e
        in a,(UC_DATA)
        ld (hl),a
        inc hl
        inc de
        ld a,d
        cp 0Ch                  ; at most 3 KB
        jr c,mo_l
mo_e:   ld (hl),0
        ld (dlen),de
        call mounts_check
        ld hl,n_mounts
        call result
        call mounts_print
        ld a,(empty_unit)       ; eject of an empty unit = OK
        cp 0FFh
        jr z,ej_skip
        push af
        ld hl,s_eject
        call out_str
        pop af
        push af
        add a,'0'
        call out_char
        call out_nl
        call tm_start
        ld a,C_MOUNT
        call cmd
        pop af
        call dat
        ld hl,p_empty
        call str
        ld hl,t_eject
        call tm_end
        call sts
        ld hl,n_eject
        call result
        jr ej_done
ej_skip:
        ld hl,s_noeject
        call out_line
ej_done:

; ---- configuration ----
        call tm_start
        ld a,C_GETCONFIG        ; STATUS
        call cmd
        ld hl,p_status
        call str
        ld hl,t_getst
        call tm_end
        call read_records
        push af
        call recs_print
        pop af
        jr c,gs_r
        ld a,(nrec)
        cp 12                   ; with NTP (fw 0.28), CLOUD (fw 0.32) and OPENCPU (fw 0.36, the MZ-800 build)
        jr nz,gs_f
        ld hl,k_cloud           ; CLOUD: OFF, WAIT, OK or FAIL
        call rec_find
        jr c,gs_r
        ld de,v_cloud
gs_v:   push hl
        push de
        call strcmp0
        pop de
        pop hl
        jr nc,gs_r              ; one of them
gs_n:   ld a,(de)               ; the next value
        inc de
        or a
        jr nz,gs_n
        ld a,(de)
        or a
        jr nz,gs_v
gs_f:   scf
gs_r:   ld hl,n_status
        call result
        ld hl,k_link            ; DNS (only with LINK=1 and a DNS server in STATUS)
        call rec_find
        jp c,dns_skip
        ld a,(hl)
        cp '1'
        jr nz,dns_skip
        ld hl,k_dns
        call rec_find
        jr c,dns_skip
        ex de,hl
        ld hl,v_zero
        call strcmp0
        jr nc,dns_skip          ; 0.0.0.0: no server
        call tm_start
        ld a,C_DNSREQ
        call cmd
        ld hl,p_dnsname
        call str
        ld hl,t_dns
        call tm_end
        call sts
        jr c,dns_r
        ld bc,1500              ; at most 15 s
dns_l:  push bc
        ld a,C_DNSRES
        call cmd
        ld hl,vbuf
        ld b,5
        call getn
        pop bc
        ld a,(vbuf)
        cp DNS_RESOLVING
        jr nz,dns_e
        call delay10
        dec bc
        ld a,b
        or c
        jr nz,dns_l
dns_e:  ld hl,s_dns
        call out_str
        ld a,(vbuf)
        cp DNS_RESOLVED
        jr nz,dns_bad
        ld hl,vbuf+1
        call out_ip
        call out_nl
        or a
        jr dns_r
dns_bad:
        ld hl,s_dnsstate
        call out_str
        ld a,(vbuf)
        call out_dec
        call out_nl
        scf
dns_r:  ld hl,n_dns
        call result
        jr dns_done
dns_skip:
        ld hl,s_nodns
        call out_line
dns_done:
        ld a,C_GETCONFIG        ; NETWORK
        call cmd
        ld hl,p_network
        call str
        call read_records
        push af
        ld hl,s_netkeys
        call out_str
        ld a,(nrec)
        call out_dec
        call out_nl
        pop af
        ld hl,n_network
        call result
        call tm_start
        ld a,C_COPY             ; a copy of unicard.cfg first
        call cmd
        ld hl,p_ucfg
        call str
        ld hl,p_bak
        call str
        ld hl,t_copycfg
        call tm_end
        call wait_bg
        call tm_start
        ld a,C_GETCONFIG        ; the section MZ800 now
        call cmd
        ld hl,p_mz800
        call str
        ld hl,t_getmz
        call tm_end
        call read_records
        ld hl,BUF               ; snapshot to BUF2
        ld de,BUF2
        ld bc,1000h
        ldir
        ld a,(nrec)
        ld (nrec0),a
        call tm_start
        ld a,C_SETCONFIG        ; add UCTEST=1
        call cmd
        ld hl,p_mz800
        call str
        ld hl,p_key
        call str
        ld hl,p_one
        call str
        ld hl,t_setadd
        call tm_end
        call sts
        jr c,sa1_r
        ld a,C_GETCONFIG
        call cmd
        ld hl,p_mz800
        call str
        call read_records
        jr c,sa1_r
        call key_is_there
sa1_r:  ld hl,n_set_add
        call result
        call tm_start
        ld a,C_SETCONFIG        ; and remove it
        call cmd
        ld hl,p_mz800
        call str
        ld hl,p_key
        call str
        ld hl,p_empty
        call str
        ld hl,t_setdel
        call tm_end
        call sts
        jr c,sd_r
        ld a,C_GETCONFIG
        call cmd
        ld hl,p_mz800
        call str
        call read_records
        jr c,sd_r
        ld a,(nrec)             ; the section as before
        ld hl,nrec0
        cp (hl)
        jr nz,sd_f
        or a
        jr z,sd_r               ; both empty
        ld b,a                  ; B records x 80 bytes
        ld hl,BUF
        ld de,BUF2
sd_c:   push bc
        ld b,80
        call memcmp
        pop bc
        jr c,sd_r
        djnz sd_c
        or a
        jr sd_r
sd_f:   scf
sd_r:   ld hl,n_set_del
        call result
        ld a,C_SETCONFIG        ; STATUS is read-only = 2
        call cmd
        ld hl,p_status
        call str
        ld hl,p_key
        call str
        ld hl,p_one
        call str
        ld c,2
        call err_is
        ld hl,n_set_status
        call result
        ld a,C_TCPSEND          ; fw 0.33: over 252 B = 3 at the first data byte (Q9: the memory after the
        call cmd                ; buffer was sent)
        ld a,253
        call dat
        xor a
        call dat
        ld a,'X'
        call dat
        ld c,3
        call err_is
        ld hl,n_tcpsend
        call result
        call open_r_t1          ; GETCONFIG with an open file = 5
        ld a,C_GETCONFIG
        call cmd
        ld hl,p_network
        call str
        ld c,5
        call err_is
        ld hl,n_get_busy
        call result
        ld a,C_CLOSE
        call cmd

; ---- RTC (Q14) ----
        ld a,C_RTCGETD
        call cmd
        ld hl,rtc
        ld b,3
        call getn
        ld hl,s_date
        call out_str
        ld a,(rtc)
        call out_dec
        ld a,'.'
        call out_char
        ld a,(rtc+1)
        call out_dec
        ld a,'.'
        call out_char
        ld hl,1980
        ld a,(rtc+2)
        ld e,a
        ld d,0
        add hl,de
        call out_dec16
        call out_nl
        call tm_start
        ld a,C_RTCSETD          ; the same date = OK
        call cmd
        ld hl,rtc
        ld b,3
rs_l:   ld a,(hl)
        call dat
        inc hl
        djnz rs_l
        ld hl,t_rtc
        call tm_end
        call sts
        ld hl,n_rtc_same
        call result
        ld a,C_RTCSETD          ; 31. 2. = 2, the date stays
        call cmd
        ld a,31
        call dat
        ld a,2
        call dat
        ld a,(rtc+2)
        call dat
        ld c,2
        call err_is
        jr c,ri_r
        ld a,C_RTCGETD
        call cmd
        ld hl,vbuf
        ld b,3
        call getn
        ld hl,vbuf
        ld de,rtc
        ld b,3
        call memcmp
ri_r:   ld hl,n_rtc_bad
        call result

; ---- the volume cloud: (fw 0.31): the flag, LISTVOL; with the network a listing, a download, a missing file, then
;      STATUS CLOUD = OK (fw 0.32: the server answered) ----
        ld a,C_INFO
        call cmd
        ld hl,vbuf
        ld b,16
        call getn
        ld a,(vbuf+8)           ; UC flag 80h
        and 80h
        sub 80h
        add a,0FFh              ; CF = 1 without it
        ld hl,n_cl_flag
        call result
        call tm_start
        ld a,C_LISTVOL          ; "sd:" 0Dh, with the network also "cloud:" 0Dh
        call cmd
        ld hl,t_listvol
        call tm_end
        ld hl,vbuf
        ld b,0
lv_l:   call sts
        and S_DOUT
        jr z,lv_e
        call get
        ld (hl),a
        inc hl
        inc b
        ld a,b
        cp 20
        jr c,lv_l
lv_e:   ld (hl),0
        ld hl,vbuf
        ld de,e_sd
        ld b,4
        call memcmp
        ld hl,n_listvol
        call result
        ld hl,vbuf+4
        ld de,e_cloud
        ld b,7
        call memcmp
        jp c,cl_none
        call tm_start
        ld a,C_FILELIST         ; cloud:/ in the background, then "featured/" among the records
        call cmd
        ld hl,p_cloud
        call str
        ld hl,t_cl_list
        call tm_end
        call wait_bg
        jr c,cll_r
        call read_dir_text
        ld de,e_feat
        ld c,10
        call find
cll_r:  ld hl,n_cl_list
        call result
        call cl_times
        call tm_start
        ld a,C_OPEN             ; a download: OPEN in the background, then the MZF header (type 01h)
        call cmd
        ld a,FA_R
        call dat
        ld hl,p_cl_file
        call str
        ld hl,t_cl_open
        call tm_end
        call wait_bg
        jr c,clo_r
        ld a,(sts0)
        and S_READ
        jr z,clo_f
        ld hl,BUF
        ld b,128
        call getn
        ld a,(BUF)
        cp 1
        jr nz,clo_f
        ld a,(BUF+12h)          ; a body (Fatty.mzf: 8577 B)
        ld hl,BUF+13h
        or (hl)
        jr nz,clo_r             ; CF = 0 (OR)
clo_f:  scf
clo_r:  ld hl,n_cl_open
        call result
        call cl_times
        ld hl,s_bkcl
        call bk_print
        ld a,C_CLOSE
        call cmd
        ld hl,p_cl_cache        ; nothing left outside /UCTEST
        call unlink
        ld a,C_OPEN             ; a file the server does not have: 7, CLOUD_ERR_FAILED 3
        call cmd
        ld a,FA_R
        call dat
        ld hl,p_cl_none
        call str
        call wait_bg
        ccf
        jr c,clm_r
        ld a,(sts2)
        cp 7
        jr nz,clm_f
        ld a,(sts3)
        cp 3
        jr z,clm_r              ; CF = 0 (CP equal)
clm_f:  scf
clm_r:  ld hl,n_cl_none
        call result
        ld a,C_GETCONFIG        ; the server answered (404 too): STATUS CLOUD = OK
        call cmd
        ld hl,p_status
        call str
        call read_records
        jr c,clk_r
        ld hl,k_cloud
        call rec_find
        jr c,clk_r
        ld de,v_ok
        call strcmp0
clk_r:  ld hl,n_cl_ok
        call result
        jr cl_done
cl_none:
        ld hl,s_nocloud
        call out_line
cl_done:

; ---- RESTART ----
        ld a,C_CHDIR
        call cmd
        ld hl,p_dir
        call str
        call tm_start
        ld a,C_RESTART
        call cmd
        ld hl,t_restart
        call tm_end
        call sts
        jr c,rr_r
        ld a,C_GETCWD           ; CWD / again ("0:/" also taken)
        call cmd
        ld hl,vbuf
        ld b,4
        call getn
        ld hl,vbuf
        ld de,e_cwd
        ld b,2
        call memcmp
        jr nc,rr_r
        ld hl,vbuf
        ld de,e_cwd0
        ld b,4
        call memcmp
rr_r:   ld hl,n_restart
        call result

; ---- the end: remove the test files, write the result ----
        call tm_start
        ld hl,p_t1
        call unlink
        ld hl,t_unlink
        call tm_end
        ld hl,p_t2
        call unlink
        ld hl,p_t3
        call unlink
        ld hl,p_big2
        call unlink
        ld hl,p_t5
        call unlink
        ld hl,p_t6
        call unlink
        ld hl,p_long
        call unlink
        call out_nl
        call slow_print         ; the WAITs over 20 ms again
        ld a,(nfail)            ; the failed ones again (the screen scrolls)
        or a
        jr z,fl_e
        cp FAILMAX+1
        jr c,fl_n
        ld a,FAILMAX
fl_n:   ld b,a
        ld hl,s_faillist
        call out_line
        ld hl,fails
fl_l:   ld e,(hl)
        inc hl
        ld d,(hl)
        inc hl
        push hl
        ld hl,s_ind
        call out_str
        ex de,hl
        call out_line
        pop hl
        djnz fl_l
fl_e:   ld hl,s_tests
        call out_str
        ld a,(ntest)
        call out_dec
        ld hl,s_failed
        call out_str
        ld a,(nfail)
        call out_dec
        call out_nl
        ld hl,s_manual
        call out_line
        ld a,C_OPEN             ; RESULT.TXT
        call cmd
        ld a,FA_W+FA_CA
        call dat
        ld hl,p_result
        call str
        call sts
        jr c,wl_f
        ld hl,LOGBUF
        ld de,(logp)
wl_l:   ld a,l
        cp e
        jr nz,wl_b
        ld a,h
        cp d
        jr z,wl_e
wl_b:   ld a,(hl)
        out (UC_DATA),a
        inc hl
        jr wl_l
wl_e:   ld a,C_CLOSE
        call cmd
        call sts
        jr c,wl_f
        ld hl,s_saved
        jr wl_m
wl_f:   ld hl,s_notsaved
wl_m:   call out_line
        ld hl,s_key
        call out_line
key_l:  call GETKY
        or a
        jr z,key_l
        jp 0000h

; ===== card access =====

cmd:    out (UC_CMD),a
        ret

dat:    out (UC_DATA),a
        ret

get:    in a,(UC_DATA)
        ret

; str: HL (ended by 0) and 0Dh to the data port
str:    ld a,(hl)
        or a
        jr z,str_e
        out (UC_DATA),a
        inc hl
        jr str
str_e:  ld a,0Dh
        out (UC_DATA),a
        ret

; sts: STSR, the 4 status bytes to sts0..sts3. Out: A = sts0, CF = ERROR. Keeps BC, DE, HL
sts:    push bc
        push hl
        ld a,C_STSR
        out (UC_CMD),a
        ld hl,sts0
        ld bc,4*256+UC_CMD
        inir
        pop hl
        pop bc
        ld a,(sts0)
        cp 80h
        ccf
        ret

; err_is: CF = 0 when the status says ERROR with the code C
err_is: call sts
        jr nc,ei_f
        ld a,(sts2)
        cp c
        jr nz,ei_f
        or a
        ret
ei_f:   scf
        ret

; getn: B bytes from the data port to HL
getn:   in a,(UC_DATA)
        ld (hl),a
        inc hl
        djnz getn
        ret

; memcmp: B bytes at HL and DE. CF = 1 when they differ (HL, DE behind the compared part)
memcmp: ld a,(de)
        cp (hl)
        jr nz,mc_ne
        inc hl
        inc de
        djnz memcmp
        or a
        ret
mc_ne:  scf
        ret

; seek: A = mode, HL = offset (< 65536)
seek:   push af
        ld a,C_SEEK
        out (UC_CMD),a
        pop af
        out (UC_DATA),a
        ld a,l
        out (UC_DATA),a
        ld a,h
        out (UC_DATA),a
        xor a
        out (UC_DATA),a
        out (UC_DATA),a
        ret

; seek_check: SEEK A, HL; then TELL must be DE and the next byte the pattern of DE. CF = 1 on a difference
seek_check:
        call seek
        call sts
        ret c
        ld a,C_TELL
        call cmd
        ld hl,vbuf
        ld b,4
        call getn
        ld a,(vbuf)
        cp e
        jr nz,sk_f
        ld a,(vbuf+1)
        cp d
        jr nz,sk_f
        ld a,(vbuf+2)
        ld hl,vbuf+3
        or (hl)
        jr nz,sk_f
        in a,(UC_DATA)
        ld b,a
        ld a,e
        xor d
        cp b
        ret z
sk_f:   scf
        ret

; size_is: SIZE must be DE. CF = 1 otherwise
size_is:
        ld a,C_SIZE
        call cmd
        ld hl,vbuf
        ld b,4
        call getn
        ld a,(vbuf)
        cp e
        jr nz,si_f
        ld a,(vbuf+1)
        cp d
        jr nz,si_f
        ld a,(vbuf+2)
        ld hl,vbuf+3
        or (hl)
        ret z
si_f:   scf
        ret

; open_r_t1: OPEN /UCTEST/T1.BIN for reading
open_r_t1:
        ld a,C_OPEN
        call cmd
        ld a,FA_R
        call dat
        ld hl,p_t1
        jp str

; unlink: UNLINK HL (the result does not matter)
unlink: ld a,C_UNLINK
        call cmd
        jp str

; lfn_is: the FILINFO record in BUF has the long name e_long (length 23). CF = 1 otherwise
lfn_is: ld a,(BUF+22)
        cp 23
        jr nz,li_f
        ld hl,BUF+23
        ld de,e_long
        ld b,24                 ; with its 00h
        jp memcmp
li_f:   scf
        ret

; read_dir_text: the text of FILELIST (while status bit 2) to BUF, its length to dlen
read_dir_text:
        ld hl,BUF
        ld de,0
rt_l:   call sts
        and S_DIR
        jr z,rt_e
        in a,(UC_DATA)
        ld (hl),a
        inc hl
        inc de
        ld a,d
        cp 0Fh                  ; at most 3.75 KB
        jr c,rt_l
rt_e:   ld (dlen),de
        ret

; find: C bytes at DE somewhere in BUF (dlen bytes). CF = 1 when not there
find:   ld (fpat),de
        ld a,c
        ld (flen),a
        ld hl,BUF
        ld bc,(dlen)
fd_l:   ld a,b
        or c
        jr z,fd_f
        push bc
        push hl
        ld de,(fpat)
        ld a,(flen)
        ld b,a
        call memcmp
        pop hl
        pop bc
        ret nc
        inc hl
        dec bc
        jr fd_l
fd_f:   scf
        ret

; read_records: GETCONFIG records (80 B, while status bit 2) to BUF, the count to nrec (at most 50). CF = ERROR
read_records:
        xor a
        ld (nrec),a
        call sts
        ret c
        ld hl,BUF
rr_l:   call sts
        and S_DIR
        jr z,rr_e
        ld b,80
        call getn
        ld a,(nrec)
        inc a
        ld (nrec),a
        cp 50
        jr c,rr_l
rr_e:   or a
        ret

; recs_print: "  KEY=VALUE" for the records in BUF (the value cut to 24 characters)
recs_print:
        ld a,(nrec)
        or a
        ret z
        ld b,a
        ld hl,BUF
rp_l:   push bc
        push hl
        ld a,' '
        call out_char
        call out_char
        call out_str            ; key (ended by 00h)
        ld a,'='
        call out_char
        pop hl
        push hl
        ld de,16
        add hl,de
        ld b,24
rp_v:   ld a,(hl)
        or a
        jr z,rp_ve
        call out_char
        inc hl
        djnz rp_v
rp_ve:  call out_nl
        pop hl
        ld de,80
        add hl,de
        pop bc
        djnz rp_l
        ret

; key_is_there: a record "UCTEST" = "1" in BUF. CF = 1 otherwise
key_is_there:
        ld a,(nrec)
        or a
        jr z,kt_f
        ld b,a
        ld hl,BUF
kt_l:   push bc
        push hl
        call key_cmp
        pop hl
        pop bc
        ret nc
        ld de,80
        add hl,de
        djnz kt_l
kt_f:   scf
        ret

; key_cmp: the record HL is UCTEST=1
key_cmp:
        push hl
        ld de,p_key
        ld b,7
        call memcmp
        pop hl
        ret c
        ld de,16
        add hl,de
        ld de,p_one
        ld b,2
        jp memcmp

; mounts_check: BUF holds 8 lines starting with 1 2 3 4 R Q E S. CF = 1 otherwise. empty_unit = the first
; empty of S, E, R (unit 7, 6, 4) or FFh
mounts_check:
        ld a,0FFh
        ld (empty_unit),a
        ld hl,BUF
        ld de,e_units
        ld b,8
mc_l:   ld a,(de)
        cp (hl)
        jr nz,mc_f
        inc hl
        ld a,(hl)               ; ':'
        cp ':'
        jr nz,mc_f
        inc hl
        ld a,(hl)
        cp 0Dh                  ; empty unit?
        jr nz,mc_skip
        push hl
        ld a,(de)               ; remember R, E or S (QD is not ejected)
        ld hl,e_eject
        ld c,3
mc_e:   cp (hl)
        jr z,mc_e1
        inc hl
        inc hl
        dec c
        jr nz,mc_e
        jr mc_e2
mc_e1:  inc hl
        ld a,(hl)
        ld (empty_unit),a       ; the last one found wins: S before E before R
mc_e2:  pop hl
mc_skip:
        ld a,(hl)
        inc hl
        cp 0Dh
        jr z,mc_n
        or a
        jr z,mc_f
        jr mc_skip
mc_n:   inc de
        djnz mc_l
        or a
        ret
mc_f:   scf
        ret

; mounts_print: the lines of BUF, at most 36 characters each
mounts_print:
        ld hl,BUF
        ld c,8
mp_l:   ld a,(hl)
        or a
        ret z
        ld a,' '
        call out_char
        call out_char
        ld b,36
mp_c:   ld a,(hl)
        or a
        jr z,mp_n               ; the end of the text
        inc hl
        cp 0Dh
        jr z,mp_n
        ld e,a
        ld a,b
        or a
        jr z,mp_c               ; past 36 characters: skip the rest of the line
        dec b
        ld a,e
        call out_char
        jr mp_c
mp_n:   call out_nl
        dec c
        jr nz,mp_l
        ret

; rec_find: the record with the key HL (ended by 00h) among the nrec records in BUF. Out: HL = its value,
; CF = 1 when not there
rec_find:
        ex de,hl
        ld a,(nrec)
        or a
        jr z,rf_f
        ld b,a
        ld hl,BUF
rf_l:   push bc
        push de
        push hl
        call strcmp0
        pop hl
        pop de
        pop bc
        jr nc,rf_ok
        push de
        ld de,80
        add hl,de
        pop de
        djnz rf_l
rf_f:   scf
        ret
rf_ok:  ld de,16
        add hl,de
        or a
        ret

; strcmp0: the strings at HL and DE (ended by 00h) are the same: CF = 0
strcmp0:
        ld a,(de)
        cp (hl)
        jr nz,sc_ne
        or a
        ret z
        inc hl
        inc de
        jr strcmp0
sc_ne:  scf
        ret

; delay10: about 10 ms (3.546 MHz). Keeps BC, DE, HL
delay10:
        push bc
        ld bc,1360              ; 26 T each
dl_l:   dec bc
        ld a,b
        or c
        jr nz,dl_l
        pop bc
        ret

; rtc_time: RTCGETT (hour, minute, second) to HL
rtc_time:
        push hl
        ld a,C_RTCGETT
        call cmd
        pop hl
        ld b,3
        jp getn

; tmin: the time at HL. Out: DE = hour * 60 + minute, A = second
tmin:   ld a,(hl)
        inc hl
        push hl
        call mul60
        ex de,hl
        pop hl
        ld a,(hl)
        inc hl
        push hl
        ld l,a
        ld h,0
        add hl,de
        ex de,hl
        pop hl
        ld a,(hl)
        ret

; mul60: HL = A * 60
mul60:  ld l,a
        ld h,0
        ; fall through
; mul60hl: HL = HL * 60. Uses DE
mul60hl:
        add hl,hl
        add hl,hl
        ld d,h
        ld e,l
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl
        or a
        sbc hl,de
        ret

; elapsed: HL = seconds from t0 to t1 (over midnight too)
elapsed:
        ld hl,t0
        call tmin
        ld (tm0),de
        ld (ts0),a
        ld hl,t1
        call tmin
        push af
        ex de,hl
        ld de,(tm0)
        or a
        sbc hl,de
        jr nc,el_p
        ld de,1440
        add hl,de
el_p:   call mul60hl
        pop af
        ld e,a
        ld d,0
        add hl,de
        ld a,(ts0)
        ld e,a
        or a
        sbc hl,de
        ret

; pat_fill, pat_check: a pattern in PAT..PAT_END*256-1; check: CF = 1 on a difference
pat_fill:
        ld hl,PAT
pf_l:   ld a,l
        xor h
        xor 5Ah
        ld (hl),a
        inc hl
        ld a,h
        cp PAT_END
        jr nz,pf_l
        ret

pat_check:
        ld hl,PAT
pc_l:   ld a,l
        xor h
        xor 5Ah
        cp (hl)
        scf
        ret nz
        inc hl
        ld a,h
        cp PAT_END
        jr nz,pc_l
        or a
        ret

; out_ip: the 4 bytes at HL as a.b.c.d
out_ip: ld b,4
oi_l:   push hl
        ld a,(hl)
        call out_dec
        pop hl
        inc hl
        dec b
        ret z
        ld a,'.'
        call out_char
        jr oi_l

; out_dec32: the DWORD at HL in decimal
out_dec32:
        ld de,num
        ld bc,4
        ldir
        ld b,0                  ; digits on the stack
o32_l:  push bc
        call div10
        pop bc
        push af
        inc b
        ld a,(num)
        ld hl,num+1
        or (hl)
        inc hl
        or (hl)
        inc hl
        or (hl)
        jr nz,o32_l
o32_p:  pop af
        add a,'0'
        call out_char
        djnz o32_p
        ret

; div10: num = num / 10, A = the remainder; divd: num = num / D (D < 128)
div10:  ld d,10
divd:   ld hl,num+3
        ld c,4
        xor a
dv_y:   ld e,(hl)
        ld b,8
dv_b:   sla e
        rla
        cp d
        jr c,dv_0
        sub d
        inc e
dv_0:   djnz dv_b
        ld (hl),e
        dec hl
        dec c
        jr nz,dv_y
        ret

; ===== WAIT measuring (8253 counter 1, 15.6 kHz: 64 us a step, counts down from 65536) =====

; ct1_read: HL = counter 1
ct1_read:
        ld a,40h                ; latch counter 1
        ld (CT_CTRL),a
        ld a,(CT_1)
        ld l,a
        ld a,(CT_1)
        ld h,a
        ret

; tm_start: remember the counter. Keeps BC, DE, HL
tm_start:
        push hl
        call ct1_read
        ld (tm_a),hl
        pop hl
        ret

; tm_stop: tm_tk = the steps since tm_start. Keeps BC, HL
tm_stop:
        push hl
        call ct1_read
        ex de,hl
        ld hl,(tm_a)
        or a
        sbc hl,de
        ld (tm_tk),hl
        pop hl
        ret

; tm_end: "  W  nnnn.n MS name HL" for the time since tm_start; over 20 ms also to the list slow
tm_end:
        ld b,h
        ld c,l
        call tm_stop
        ld hl,(tm_tk)
        ; fall through
; tm_rep: the same for HL steps of 64 us, BC = name
tm_rep:
        push bc
        ld (num),hl             ; tenths of ms = steps * 16 / 25
        ld hl,0
        ld (num+2),hl
        ld b,4
tr_sh:  ld hl,num
        sla (hl)
        inc hl
        rl (hl)
        inc hl
        rl (hl)
        inc hl
        rl (hl)
        djnz tr_sh
        ld d,25
        call divd
        ld hl,s_w
        call out_str
        ld hl,(num)
        push hl
        call out_ms
        ld hl,s_ms
        call out_str
        pop de                  ; tenths
        pop hl                  ; name
        push hl
        push de
        call out_line
        pop hl
        pop bc
        ld de,LIMIT10+1
        or a
        sbc hl,de
        ret c
        add hl,de
        ld (num),hl             ; ms
        ld hl,0
        ld (num+2),hl
        push bc
        call div10              ; (uses BC)
        pop bc
        ld hl,(num)
        ; fall through
; slow_add: BC = name, HL = ms to the list slow
slow_add:
        ld a,(nslow)
        cp SLOWMAX
        ret nc
        push hl
        ld l,a
        ld h,0
        add hl,hl
        add hl,hl
        ld de,slow
        add hl,de
        ld (hl),c
        inc hl
        ld (hl),b
        inc hl
        pop de
        ld (hl),e
        inc hl
        ld (hl),d
        ld hl,nslow
        inc (hl)
        ret

; slow_print: "OVER 20 MS:" and the list
slow_print:
        ld a,(nslow)
        or a
        ret z
        ld b,a
        ld hl,s_slow
        call out_line
        ld hl,slow
sp_l:   push bc
        ld c,(hl)
        inc hl
        ld b,(hl)
        inc hl
        ld e,(hl)
        inc hl
        ld d,(hl)
        inc hl
        push hl
        push bc
        ld hl,s_w
        call out_str
        ex de,hl
        call pad4
        ld hl,s_ms2
        call out_str
        pop hl
        call out_line
        pop hl
        pop bc
        djnz sp_l
        ret

; out_ms: HL tenths of ms as "nnnn.n"
out_ms: ld (num),hl
        ld hl,0
        ld (num+2),hl
        call div10
        push af
        ld hl,(num)
        call pad4
        ld a,'.'
        call out_char
        pop af
        add a,'0'
        jp out_char

; pad4: HL in decimal, at least 4 characters (spaces before)
pad4:   ld de,1000
        call pad1
        ld de,100
        call pad1
        ld de,10
        call pad1
        jp out_dec16
pad1:   push hl
        or a
        sbc hl,de
        pop hl
        ret nc
        ld a,' '
        jp out_char

; maxread / maxwrite: read / write BC bytes, the longest single access in 64 us steps to tm_max
maxread:
        xor a
        jr mx_go
maxwrite:
        ld a,1
mx_go:  ld (mx_wr),a
        ld hl,0
        ld (tm_max),hl
mx_l:   push bc
        call ct1_read
        ld (tm_a),hl
        ld a,(mx_wr)
        or a
        jr nz,mx_w
        in a,(UC_DATA)
        jr mx_t
mx_w:   ld a,c
        out (UC_DATA),a
mx_t:   call tm_stop
        ld hl,(tm_tk)
        ld de,(tm_max)
        or a
        sbc hl,de
        jr c,mx_n
        add hl,de
        ld (tm_max),hl
mx_n:   pop bc
        dec bc
        ld a,b
        or c
        jr nz,mx_l
        ret

; seek32: SEEK mode A to the DWORD at HL
seek32: push af
        ld a,C_SEEK
        out (UC_CMD),a
        pop af
        out (UC_DATA),a
        ld bc,4*256+UC_DATA
        otir
        ret

; off_end: off = hugesz - DE
off_end:
        ld hl,(hugesz)
        or a
        sbc hl,de
        ld (off),hl
        ld hl,(hugesz+2)
        ld de,0
        sbc hl,de
        ld (off+2),hl
        ret

; huge_times: WAIT of OPEN and SEEK in HUGE.BIN (64 KB and more)
huge_times:
        ld a,(hugesz+2)
        ld hl,hugesz+3
        or (hl)
        ret z
        call tm_start
        ld a,C_OPEN
        call cmd
        ld a,FA_R
        call dat
        ld hl,p_huge
        call str
        ld hl,t_openbig
        call tm_end
        ld de,8192              ; to the end: FatFs goes along the cluster chain
        call off_end
        call tm_start
        xor a
        ld hl,off
        call seek32
        ld hl,t_seekfwd
        call tm_end
        ld a,(hugesz+3)         ; back 1 MB: an earlier cluster, FatFs goes from the start of the file
        or a                    ; (only with 1 MB + 64 KB and more)
        jr nz,ht_back
        ld a,(hugesz+2)
        cp 11h
        jr c,ht_near
ht_back:
        ld hl,hugesz
        ld de,off
        ld bc,4
        ldir
        ld a,(off+2)
        sub 10h
        ld (off+2),a
        ld a,(off+3)
        sbc a,0
        ld (off+3),a
        call tm_start
        xor a
        ld hl,off
        call seek32
        ld hl,t_seekback
        call tm_end
ht_near:
        call tm_start
        xor a
        ld hl,8192
        call seek
        ld hl,t_seeknear
        call tm_end
        ld a,C_CLOSE
        jp cmd

; wait_bg: read the status until bit 6 (a command in the background) is off, 10 ms apart; the longest status
; read in 64 us steps to tm_max. Out: CF = ERROR of the last status
wait_bg:
        ld hl,0
        ld (tm_max),hl
        ld (bgcnt),hl
        ld (bk0),hl
        ld (bk1),hl
        ld (bk2),hl
        ld (bk3),hl
wb_l:   call ct1_read
        ld (tm_a),hl
        call sts
        push af
        call tm_stop
        ld hl,(tm_tk)
        call bucket
        ld de,(tm_max)
        or a
        sbc hl,de
        jr c,wb_n
        add hl,de
        ld (tm_max),hl
wb_n:   pop af
        bit 6,a                 ; (keeps CF)
        ret z
        ld hl,(bgcnt)           ; 65535 reads at most (11 min)
        inc hl
        ld (bgcnt),hl
        ld a,h
        and l
        inc a
        scf
        ret z
        call delay10
        jr wb_l

; cl_times: the status reads of the last wait_bg (10 ms apart) and the longest of them
cl_times:
        ld hl,s_cl_reads
        call out_str
        ld hl,(bgcnt)
        call out_dec16
        ld hl,s_cl_x10
        call out_line
        ld hl,(tm_max)
        ld bc,t_cl_poll
        jp tm_rep

; bucket: the status read of HL steps (64 us) counted in bk0 (< 10 ms), bk1 (< 20), bk2 (< 40) or bk3. Keeps HL
bucket: push hl
        ld bc,bk0
        ld de,157               ; 10 ms
        or a
        sbc hl,de
        jr c,bu_inc
        add hl,de
        ld bc,bk1
        ld de,313               ; 20 ms
        or a
        sbc hl,de
        jr c,bu_inc
        add hl,de
        ld bc,bk2
        ld de,625               ; 40 ms
        or a
        sbc hl,de
        jr c,bu_inc
        ld bc,bk3
bu_inc: ld h,b
        ld l,c
        inc (hl)
        jr nz,bu_e
        inc hl
        inc (hl)
bu_e:   pop hl
        ret

; bk_print: "  STATUS READS IN COPY: <10 MS n" and "  10-20 MS n, 20-40 MS n, >40 MS n"
bk_print:                       ; HL = the title (s_bk0 for COPY)
        call out_str
        ld hl,(bk0)
        call out_dec16
        call out_nl
        ld hl,s_bk1
        call out_str
        ld hl,(bk1)
        call out_dec16
        ld hl,s_bk2
        call out_str
        ld hl,(bk2)
        call out_dec16
        ld hl,s_bk3
        call out_str
        ld hl,(bk3)
        call out_dec16
        jp out_nl

; big_storno: COPY of BIG.BIN to BIG3.BIN and STORNO at once: the copy stops, BIG3.BIN is not left
big_storno:
        ld a,C_COPY
        call cmd
        ld hl,p_big
        call str
        ld hl,p_big3
        call str
        call sts
        and 40h
        jr z,bs_f               ; not in the background
        ld a,C_STORNO
        call cmd
        call sts
        jr c,bs_f
        and 40h
        jr nz,bs_f
        ld a,C_STAT
        call cmd
        ld hl,p_big3
        call str
        call sts
        ccf                     ; CF = 1 when BIG3.BIN is there
        jr bs_r
bs_f:   scf
bs_r:   ld hl,n_storno
        call result
        ld hl,p_big3
        jp unlink

; big_cut: WAIT of SEEK, TRUNC to the half, CLOSE and UNLINK of BIG2.BIN
big_cut:
        ld a,C_OPEN             ; BIG2.BIN to the half
        call cmd
        ld a,FA_R+FA_W
        call dat
        ld hl,p_big2
        call str
        call sts
        ret c
        ld hl,bigsz
        ld de,off
        ld bc,4
        ldir
        ld hl,off+3
        srl (hl)
        dec hl
        rr (hl)
        dec hl
        rr (hl)
        dec hl
        rr (hl)
        call tm_start
        xor a
        ld hl,off
        call seek32
        ld hl,t_seekhalf
        call tm_end
        call tm_start
        ld a,C_TRUNC
        call cmd
        ld hl,t_trunchalf
        call tm_end
        call tm_start
        ld a,C_CLOSE
        call cmd
        ld hl,t_closetr
        call tm_end
        call tm_start
        ld hl,p_big2
        call unlink
        ld hl,t_unlinkbig
        jp tm_end

; ===== output: the screen (monitor) and the log =====

; result: HL = name, CF = 1 fail. "OK   name" or "FAIL name"
result: push af
        ld a,(ntest)
        inc a
        ld (ntest),a
        pop af
        ld de,s_ok
        jr nc,res_p
        ld a,(nfail)            ; the name to the list of the failed ones
        cp FAILMAX
        jr nc,res_nf
        push hl
        ex de,hl
        ld l,a
        ld h,0
        add hl,hl
        ld bc,fails
        add hl,bc
        ld (hl),e
        inc hl
        ld (hl),d
        pop hl
res_nf: ld a,(nfail)
        inc a
        ld (nfail),a
        ld de,s_fail
res_p:  push hl
        ex de,hl
        call out_str
        pop hl
        ; fall through
out_line:
        call out_str
        jp out_nl

; out_str: HL ended by 00h. Out: HL behind the 00h
out_str:
        ld a,(hl)
        inc hl
        or a
        ret z
        call out_char
        jr out_str

; out_char: A to the screen and the log. The screen gets a-z as A-Z and '.' for codes that are not plain
; text in Sharp ASCII; the log keeps the byte. Keeps all registers
out_char:
        push hl
        push de
        push bc
        push af
        cp 'a'
        jr c,oc_u
        cp 'z'+1
        jr nc,oc_u
        sub 20h
oc_u:   cp 20h
        jr c,oc_dot
        cp 60h
        jr c,oc_p
oc_dot: ld a,'.'
oc_p:   call PRNT
        pop af
        push af
        ld hl,(logp)
        ld de,LOGEND
        or a
        sbc hl,de
        add hl,de
        jr nc,oc_full
        ld (hl),a
        inc hl
        ld (logp),hl
oc_full:
        pop af
        pop bc
        pop de
        pop hl
        ret

out_nl: push hl
        push de
        push bc
        push af
        call LETNL
        ld hl,(logp)
        ld de,LOGEND
        or a
        sbc hl,de
        add hl,de
        jr nc,on_full
        ld (hl),0Dh
        inc hl
        ld (hl),0Ah
        inc hl
        ld (logp),hl
on_full:
        pop af
        pop bc
        pop de
        pop hl
        ret

out_hex:
        push af
        rrca
        rrca
        rrca
        rrca
        call oh_d
        pop af
oh_d:   and 0Fh
        add a,'0'
        cp '9'+1
        jr c,oh_p
        add a,7
oh_p:   jp out_char

; out_dec: A in decimal
out_dec:
        ld l,a
        ld h,0
        ; fall through
; out_dec16: HL in decimal
out_dec16:
        push hl
        push de
        push bc
        ld b,0                  ; digits printed
        ld de,10000
        call od_d
        ld de,1000
        call od_d
        ld de,100
        call od_d
        ld de,10
        call od_d
        ld a,l
        add a,'0'
        call out_char
        pop bc
        pop de
        pop hl
        ret
od_d:   ld a,'0'-1
od_l:   inc a
        or a
        sbc hl,de
        jr nc,od_l
        add hl,de
        cp '0'
        jr nz,od_p
        bit 0,b
        ret z                   ; leading zero
od_p:   ld b,1
        jp out_char

; ===== data =====

logp:       defw 0
dlen:       defw 0
ntest:      defb 0
nfail:      defb 0
nrec:       defb 0
nrec0:      defb 0
empty_unit: defb 0FFh
sts0:       defb 0
sts1:       defb 0
sts2:       defb 0
sts3:       defb 0
rtc:        defs 3
fpat:       defw 0
flen:       defb 0
tm_a:       defw 0
tm_tk:      defw 0
tm_max:     defw 0
mx_wr:      defb 0
nslow:      defb 0
slow:       defs 4*SLOWMAX      ; name, ms
off:        defs 4
bigsz:      defs 4
hugesz:     defs 4
bg_sts:     defb 0
cmd_s:      defw 0
cmd_tk:     defw 0
bgcnt:      defw 0
bk0:        defw 0              ; status reads during a background command: < 10 ms
bk1:        defw 0              ; < 20 ms
bk2:        defw 0              ; < 40 ms
bk3:        defw 0              ; more
num:        defs 4
t0:         defs 3
t1:         defs 3
tm0:        defw 0
ts0:        defb 0
vbuf:       defs 40
fails:      defs 2*FAILMAX      ; the names of the failed tests

e_revd:     defb 0, 37, 3
e_rev:      defb 'MZ800 v0.37', 0Dh
e_cwd:      defb '/', 0Dh
e_cwd0:     defb '0:/', 0Dh
e_fl:       defb 'T1.BIN', 0Dh, '3000', 0Dh
e_long:     defb 'Long name of a test.txt', 0
e_units:    defb '1234RQES'
e_eject:    defb 'R', 4, 'E', 6, 'S', 7

p_dir:      defb '/UCTEST', 0
p_nofile:   defb '/UCTEST/NOFILE.BIN', 0
p_t1:       defb '/UCTEST/T1.BIN', 0
p_t2:       defb '/UCTEST/T2.BIN', 0
p_t3:       defb '/UCTEST/T3.BIN', 0
p_t5:       defb '/UCTEST/T5.BIN', 0
p_t6:       defb '/UCTEST/T6.TXT', 0
p_t7:       defb '/UCTEST/T7.BIN', 0
p_long:     defb '/UCTEST/'
p_long_n:   defb 'Long name of a test.txt', 0
p_result:   defb '/UCTEST/RESULT.TXT', 0
p_bak:      defb '/UCTEST/UNICARD.BAK', 0
p_ucfg:     defb '/unicard/unicard.cfg', 0
p_x:        defb 'X', 0
p_empty:    defb 0
p_status:   defb 'STATUS', 0
p_network:  defb 'NETWORK', 0
p_mz800:    defb 'MZ800', 0
p_key:      defb 'UCTEST', 0
p_one:      defb '1', 0
p_big:      defb '/UCTEST/BIG.BIN', 0
p_big2:     defb '/UCTEST/BIG2.BIN', 0
p_huge:     defb '/UCTEST/HUGE.BIN', 0
p_big3:     defb '/UCTEST/BIG3.BIN', 0
p_dnsname:  defb 'github.com', 0
k_link:     defb 'LINK', 0
k_dns:      defb 'DNSADDR', 0
v_zero:     defb '0.0.0.0', 0
k_cloud:    defb 'CLOUD', 0
v_cloud:    defb 'OFF', 0, 'WAIT', 0    ; the values of CLOUD (the list ends with 00h)
v_ok:       defb 'OK', 0, 'FAIL', 0, 0

s_title:    defb 'UCTEST - UNICARD FW 0.37 / UC API REV 2', 0
s_ok:       defb 'OK   ', 0
s_fail:     defb 'FAIL ', 0
s_rev:      defb '     REV: ', 0
s_flags:    defb '     UC FLAGS ', 0
s_mzpico:   defb ' MZPICO ', 0
s_eject:    defb '     EJECT UNIT ', 0
s_noeject:  defb '     NO EMPTY UNIT R/E/S, NO EJECT TEST', 0
s_netkeys:  defb '     NETWORK KEYS: ', 0
s_date:     defb '     CARD DATE ', 0
s_faillist: defb 'FAILED:', 0
s_wait:     defb '  W = WAIT OF A COMMAND, MS (64 US)', 0
s_w:        defb '  W ', 0
s_ms:       defb ' MS ', 0
s_ms2:      defb '   MS ', 0
s_slow:     defb 'WAIT OVER 20 MS:', 0
t_mkdir:    defb 'MKDIR', 0
t_opennew:  defb 'OPEN NEW FILE', 0
t_closew:   defb 'CLOSE AFTER 10000 B', 0
t_openr:    defb 'OPEN FOR READ', 0
t_seek0:    defb 'SEEK BACK TO 0', 0
t_trunc:    defb 'TRUNC 10000 -> 3000 B', 0
t_wrmax:    defb 'WRITE 1 B, MAX IN 32 KB', 0
t_close32:  defb 'CLOSE AFTER 32 KB', 0
t_rdmax:    defb 'READ 1 B, MAX IN 32 KB', 0
t_unlink32: defb 'UNLINK 32 KB FILE', 0
t_readdir:  defb 'READDIR', 0
t_stat:     defb 'STAT', 0
t_filelist: defb 'FILELIST', 0
t_copy:     defb 'COPY 3000 B', 0
t_copybig:  defb 'COPY BIG.BIN (COMMAND)', 0
t_bgpoll:   defb 'STATUS IN COPY, MAX', 0
s_bk0:      defb '  STATUS READS IN COPY: <10 MS ', 0
s_bkcl:     defb '  STATUS READS IN DOWNLOAD: <10 MS ', 0
s_bk1:      defb '  10-20 MS ', 0
s_bk2:      defb ', 20-40 MS ', 0
s_bk3:      defb ', >40 MS ', 0
t_openbig:  defb 'OPEN HUGE.BIN', 0
t_seekfwd:  defb 'SEEK FAR FORWARD', 0
t_seekback: defb 'SEEK BACK TO END - 1 MB', 0
t_seeknear: defb 'SEEK BACK NEAR START', 0
t_seekhalf: defb 'SEEK HALF (READ+WRITE)', 0
t_trunchalf: defb 'TRUNC BIG TO HALF', 0
t_closetr:  defb 'CLOSE AFTER TRUNC', 0
t_unlinkbig: defb 'UNLINK HALF BIG FILE', 0
t_mounts:   defb 'MOUNTS', 0
t_eject:    defb 'MOUNT EJECT', 0
t_getst:    defb 'GETCONFIG STATUS', 0
t_dns:      defb 'DNSREQ', 0
t_copycfg:  defb 'COPY UNICARD.CFG', 0
t_getmz:    defb 'GETCONFIG MZ800', 0
t_setadd:   defb 'SETCONFIG ADD KEY', 0
t_setdel:   defb 'SETCONFIG DEL KEY', 0
t_rtc:      defb 'RTCSETD', 0
t_restart:  defb 'RESTART', 0
t_unlink:   defb 'UNLINK 3000 B FILE', 0
s_ind:      defb '  ', 0
s_tests:    defb 'TESTS ', 0
s_failed:   defb ', FAILED ', 0
s_manual:   defb 'BY HAND: QD, FTP, TELNET, DHCP', 0
s_big:      defb '     BIG.BIN ', 0
s_bytes:    defb ' B IN ', 0
s_secs:     defb ' S', 0
s_nobig:    defb '     NO /UCTEST/BIG.BIN, NO BIG COPY', 0
s_bigover:  defb '     BIG.BIN OVER 4 MB, NO COPY', 0
s_huge:     defb '     HUGE.BIN ', 0
s_bytes0:   defb ' B', 0
s_nohuge:   defb '     NO /UCTEST/HUGE.BIN, NO SEEK TIMES', 0
s_dns:      defb '     GITHUB.COM ', 0
s_dnsstate: defb 'DNS STATE ', 0
s_nodns:    defb '     NO LINK OR DNS SERVER, NO DNS', 0
s_saved:    defb 'RESULT: /UCTEST/RESULT.TXT', 0
s_notsaved: defb 'RESULT.TXT NOT WRITTEN', 0
s_key:      defb 'PRESS A KEY FOR THE MONITOR', 0

n_revd:     defb 'REVD 0.37', 0
n_rev:      defb 'REV TEXT AFTER AN OUTPUT (Q6)', 0
n_info:     defb 'INFO REV 2, BOARD 1, FLAGS 7F', 0
n_e_unk:    defb 'ERR UNKNOWN COMMAND = 1', 0
n_e_tell:   defb 'ERR TELL WITHOUT FILE = 4', 0
n_e_open:   defb 'ERR OPEN MISSING = 6, FR 4', 0
n_e_ovf:    defb 'ERR PARAMETER OVERFLOW = 3', 0
n_e_unit:   defb 'ERR MOUNT UNIT 9 = 2', 0
n_write:    defb 'WRITE 10000 B, WRITE ONLY (Q7)', 0
n_q3ptr:    defb 'STATUS AFTER FAST READ (Q3)', 0
n_size:     defb 'SIZE 10000', 0
n_read:     defb 'READ BACK 10000 B', 0
n_seek0:    defb 'SEEK FROM START + TELL', 0
n_seek1:    defb 'SEEK FROM END + TELL', 0
n_seek3:    defb 'SEEK BACK + TELL', 0
n_seek2:    defb 'SEEK FORWARD + TELL', 0
n_wro:      defb 'WRITE TO READ-ONLY = 4 (Q7)', 0
n_trunc:    defb 'TRUNC AFTER SEEK (Q1B)', 0
n_q5:       defb 'OPEN CLOSES PREVIOUS (Q5)', 0
n_sha:      defb 'SHARPASCII READ (Q3)', 0
n_readdir:  defb 'READDIR LONG NAME (Q2)', 0
n_stat:     defb 'STAT LONG NAME (Q2)', 0
n_filelist: defb 'FILELIST', 0
n_copy:     defb 'COPY', 0
n_copy_busy: defb 'COPY WITH OPEN FILE = 5', 0
n_copy_self: defb 'COPY TO ITSELF = 6, FR 7', 0
n_mounts:   defb 'MOUNTS 8 UNITS', 0
n_eject:    defb 'EJECT EMPTY UNIT = OK', 0
n_status:   defb 'GETCONFIG STATUS (12 KEYS, CLOUD)', 0
n_network:  defb 'GETCONFIG NETWORK', 0
n_set_add:  defb 'SETCONFIG MZ800 ADD KEY', 0
n_set_del:  defb 'SETCONFIG DEL KEY, AS BEFORE', 0
n_set_status: defb 'SETCONFIG STATUS = 2', 0
n_tcpsend:  defb 'TCPSEND 253 B = 3 (Q9)', 0
n_get_busy: defb 'GETCONFIG WITH OPEN FILE = 5', 0
n_rtc_same: defb 'RTCSETD SAME DATE = OK', 0
n_rtc_bad:  defb 'RTCSETD 31.2. = 2 (Q14)', 0
n_restart:  defb 'RESTART, CWD / AGAIN', 0
n_cl_flag:  defb 'INFO FLAG 80 (CLOUD:)', 0
n_listvol:  defb 'LISTVOL SD:', 0
n_cl_list:  defb 'CLOUD:/ LISTED (FEATURED/)', 0
n_cl_open:  defb 'CLOUD: OPEN FATTY.MZF', 0
n_cl_none:  defb 'CLOUD: MISSING FILE = 7, 3', 0
n_cl_ok:    defb 'CLOUD: STATUS CLOUD = OK', 0
t_listvol:  defb 'LISTVOL', 0
t_cl_list:  defb 'FILELIST CLOUD:/ (COMMAND)', 0
t_cl_open:  defb 'OPEN CLOUD: FILE (COMMAND)', 0
t_cl_poll:  defb 'STATUS IN CLOUD WAIT, MAX', 0
s_cl_reads: defb '     STATUS READS ', 0
s_cl_x10:   defb ' (10 MS APART)', 0
s_nocloud:  defb '     NO NETWORK (LISTVOL WITHOUT CLOUD:), NO CLOUD TESTS', 0
e_sd:       defb 'sd:', 0Dh
e_cloud:    defb 'cloud:', 0Dh
e_feat:     defb 'featured/', 0Dh
p_cloud:    defb 'cloud:/', 0
p_cl_file:  defb 'cloud:/featured/Fatty.mzf', 0
p_cl_none:  defb 'cloud:/featured/No_such_file.mzf', 0
p_cl_cache: defb '/unicard/cloud.tmp', 0
n_big:      defb 'COPY BIG.BIN, SAME SIZE', 0
n_bigram:   defb 'RAM KEPT DURING BIG COPY', 0
n_bgcopy:   defb 'COPY IN BACKGROUND (BIT 6)', 0
n_bgbusy:   defb 'COMMAND DURING COPY = 5', 0
n_storno:   defb 'STORNO CANCELS COPY', 0
n_dns:      defb 'DNS (DNSADDR IN SLOT 0)', 0

end_prog:
