---
title: GIDE card over MCP
description: The experimental GIDE card (two ATA hard disks and an RTC-72421 clock, all machines, disconnected by default, not verified on a real board) over MCP - connect with `emu_periph_attach` kind `gide`, port base `GIDE/base` (10h, 20h, 30h, 40h, 80h, 90h, B0h, on the MZ-700 also A0h), disks as media slots `gide0` / `gide1` (`path` or `bytes_b64`, `ro` against `ro_requested`), a tested Z80 example for reading and writing a sector and for the clock, the byte phase of the data port, detached disks after a replay or a snapshot, recording limits, snapshot and step-back behaviour, pitfalls.
---
# GIDE card over MCP

GIDE (Tilmann Reh, 1995) is a Z80 card with an IDE interface for two disks
and a real-time clock. The emulated card is **experimental**: built from the
documentation and the equations of the card, not verified on a real board;
no source documents a GIDE in a Sharp computer. Nothing boots from it. User
documentation: `docs/en/devices/gide.md`.

It is not one of the MZ-700 expansion devices of `emu_get_devices`: it is
built into all machines, like the IDE8 or the floppy controller.

## Connect and insert a disk

```
emu_media_insert(slot="gide0", path="/disks/work.img")   # master; gide1 = slave
emu_periph_attach(kind="gide")
emu_media_state()                                        # inserted, ro, ro_requested
```

The order does not matter: a `path` can be inserted while the card is
disconnected (it is checked and stored, the disk opens with the card).
Attaching opens the configured images; one that cannot be used does not stop
the card, check `inserted` in `emu_media_state`.

| Setting | Values | Note |
|---------|--------|------|
| `GIDE/connected` | bool, default false | same as `emu_periph_attach` / `_detach` |
| `GIDE/base` | `10h`, `20h`, `30h`, `40h`, `80h` (default), `90h`, `B0h`, MZ-700 also `A0h` | always read as hexadecimal (`80`, `0x80`, `80h`); reads back as `0x80` |
| `GIDE/hdd0_filepath`, `GIDE/hdd1_filepath` | path | `""` ejects |
| `GIDE/hdd0_readonly`, `GIDE/hdd1_readonly` | bool | wanted protection; an image inserted with `bytes_b64` keeps its own |

All apply at once. Connecting the card, a change of the base, a disk change
and a change of the protection power the disks off and on: a transfer in
progress is dropped, the registers go back to the reset values.

An image is a raw file of 512-byte sectors, 504 KiB (516 096 bytes) to
128 GiB, length a multiple of 512. There is no tool for a new image: create
the file yourself (zeros) or use `bytes_b64`.

- `bytes_b64` needs the connected card and makes a **temporary** image: it is
  not saved to the INI file. It is deleted, with everything written to it, on
  eject, on another insertion, when the card is disconnected, when loading a
  snapshot detaches it, at the start of a replay playback and at exit. Read the
  result from the machine before that, or use `path`. A request over TCP may
  have 8 MiB, that is an image of a little less than 6 MiB; use `path` for
  larger ones. The path of a temporary image is refused as `path`.
- Writes go straight to the file. Work on a copy of an image you want to
  keep.
- `ro` is the real protection, `ro_requested` the option. `ro` true with
  `ro_requested` false means that another medium writes to the file or that
  the file cannot be written. This is found out when the image is opened:
  insert it again after the other medium has released it.
- The IDE8 follows the same rule in both directions: the disk that opens a
  file second gets it read-only.

## Ports (base 80h)

| Port | Read | Write | Byte phase |
|------|------|-------|------------|
| 80h-83h | card does not react | card does not react | no change |
| 84h | nothing drives the bus | no effect | no change |
| 85h | clock register A8-A11, bits 0-3 (mask the rest) | same | no change |
| 86h | Alternate Status | Device Control: 04h = hold the disks in reset | no change |
| 87h | 0FFh | no effect | no change |
| 88h | data, low byte first | data, low byte first | toggles |
| 89h | Error | Features | cleared |
| 8Ah-8Eh | Sector Count, Sector Number, Cylinder Low, Cylinder High, Device/Head | same | cleared |
| 8Fh | Status | Command | cleared |

The low byte of the address selects the port. A read of 88h with phase 0
takes a word from the disk and returns its low byte, the next read returns
the high byte. A write stores the low byte first and hands the word to the
disk with the high byte. A sector is 512 bytes, so two `INIR` or `OTIR` with
C = 88h transfer it in the order of the file.

## Example: one sector

Tested in the emulator (MZ-800, stack not used). It reads sector LBA 0
of the master to 4000h:

```
3000  F3         DI
3001  3E E0      LD   A,0E0h      ; LBA, master, LBA bits 24-27 = 0 (slave: 0F0h)
3003  D3 8E      OUT  (8Eh),A
3005  3E 01      LD   A,1
3007  D3 8A      OUT  (8Ah),A     ; one sector
3009  AF         XOR  A
300A  D3 8B      OUT  (8Bh),A     ; LBA bits 0-7
300C  D3 8C      OUT  (8Ch),A     ; LBA bits 8-15
300E  D3 8D      OUT  (8Dh),A     ; LBA bits 16-23
3010  3E 20      LD   A,20h       ; READ SECTORS
3012  D3 8F      OUT  (8Fh),A     ; also clears the byte phase
3014  DB 86      IN   A,(86h)     ; wait for BSY = 0
3016  CB 7F      BIT  7,A
3018  20 FA      JR   NZ,3014h
301A  E6 09      AND  09h         ; DRQ and ERR
301C  FE 08      CP   08h
301E  20 0A      JR   NZ,302Ah    ; error or no data
3020  21 00 40   LD   HL,4000h
3023  01 88 00   LD   BC,0088h    ; B = 0 = 256 bytes, C = data port
3026  ED B2      INIR
3028  ED B2      INIR
302A  32 00 42   LD   (4200h),A   ; 08h = read
302D  18 FE      JR   302Dh
```

```
emu_mem_write(addr="0x3000", data_hex="F33EE0D38E3E01D38AAFD38BD38CD38D3E20D38FDB86CB7F20FAE609FE08200A210040018800EDB2EDB232004218FE")
emu_set_register(reg="PC", value="0x3000")
emu_run(frames=3)
emu_mem_read(addr="0x4000", length=512)
```

For a write put 30h in the command and `OTIR` (`ED B3`) in place of `INIR`,
then wait for BSY = 0 again and test the error bits: `AND 21h` must give 0.
The error register is at 89h: 10h = address beyond the disk, 04h = command
refused (also a write to a protected disk), 40h = the image file could not
be read or written.

With CHS use 0A0h (slave 0B0h) plus the head in 8Eh, the sector from 1 in
8Bh and the cylinder in 8Ch and 8Dh. The default geometry is 16 heads and
63 sectors, command 91h changes it. IDENTIFY is 0ECh. Supported are also
10h-1Fh, 20h, 21h, 30h, 31h, 70h-7Fh, 90h, 0E7h and 0EFh (only features
03h with count 00h); other commands end with the error 04h.

## Example: the clock

Register numbers go to A8-A11, so only `IN A,(C)` and `OUT (C),A` work, with
the register in B. Registers 0 to 5 are seconds, minutes and hours (units,
then tens), 6 to 11 day, month and year, 12 the day of the week (0 =
Sunday). Set HOLD while reading, otherwise a carry may fall between two
digits:

```
        LD   BC,0D85h    ; register 13, port 85h
HOLD:   LD   A,1
        OUT  (C),A       ; HOLD = 1
        IN   A,(C)
        BIT  1,A         ; BUSY
        JR   Z,READ
        XOR  A
        OUT  (C),A
        JR   HOLD
READ:   LD   HL,4300h
        LD   B,6
NEXT:   DEC  B           ; registers 5 to 0: hours, minutes, seconds
        IN   A,(C)
        AND  0Fh         ; the upper bits are not driven
        LD   (HL),A
        INC  HL
        LD   A,B
        OR   A
        JR   NZ,NEXT
        LD   B,0Dh       ; A = 0 here
        OUT  (C),A       ; HOLD = 0
```

The clock starts with the local time of the host when the card is connected
(24-hour mode) and keeps a time set by the program until the next
connection. While a replay is recorded or played and while the step-back
history runs it follows the emulated time, so it can jump when such a period
starts or ends. For a repeatable run do not depend on the host time: set the
clock from the program or use a replay.

## Detached disks

After an input replay ends (also when stopped, after a deviation or when its
start snapshot fails to load) both disks are **detached**: the machine is in
the state of the replayed program and its next write could damage the
image. The same happens after loading a snapshot that was saved with another
disk. `emu_media_state` then shows `inserted: false` with the configured
`path`. After a `bytes_b64` image this is the path configured earlier, or
empty: the temporary image is gone. Insert the same path again:

```
emu_media_insert(slot="gide0", path=<path from emu_media_state>)
```

Loading a snapshot without the card disconnects the card, and so does
playing a recording made without it: use `emu_periph_attach(kind="gide")`,
which opens the configured disks too. When the playback disconnected a
connected card, `outcome_message` of `emu_replay_status` ends with "the replay
disconnected the GIDE card, ..."; after detached disks it ends with "the GIDE
disks were detached ...".
The other way round, after a snapshot or a recording with the card the card
stays connected at their base, even when the INI file says otherwise; the INI
file does not change.

## Snapshots, replay, step back

- A snapshot holds the state of the card, not the contents of the disks. A
  program continued from it may hold an old directory in memory; let it read
  the disk again before it writes (CP/M: Ctrl+C). An unfinished sector write
  ends with an error.
- A snapshot may put the card on another base. The setting `GIDE/base` in the
  INI file stays the user's; `live` in `emu_settings_get` is the base in use.
- An older emulator loads a snapshot with the card without it and without a
  warning.
- A recording with the card has format version 3 and holds the images
  (`media/gide.0.bin`, `media/gide.1.bin`) up to the common 64 MB. A larger
  writable image: `emu_replay_record_start` fails ("... is too large for an
  input recording while it is writable ..."). A larger read-only image is
  stored as SHA-256 only and the playback needs the same image inserted; as
  the disks are detached after the playback, insert it again before playing
  the recording a second time.
- One file in both slots is recorded only when both disks are read-only,
  otherwise `emu_replay_record_start` fails ("GIDE disks 0 and 1 use the same
  image file ..."): the playback has a copy per disk and one would not see
  the writes of the other. Set `GIDE/hdd0_readonly` and `GIDE/hdd1_readonly`
  to 1, eject one disk or insert a copy of the file.
- A write of the program to a disk and a disk change start a new step-back
  history; checkpoints before them cannot be reached.
- The card and its disks cannot be changed while a replay is recorded or
  played.
- `emu_machine_hash` covers the card in the part `periph`, the contents of
  the images only with `include_media` (part `media`, slow with a big image).

## Looking at the card

- `emu_get_bus_map`: owner `gide` with the ports in use (the first four
  offsets are not decoded).
- `emu_bus_peek` and the debugger read the ports without changing the byte
  phase or a transfer. `emu_io_read` is a real read.
- The user can open the window **GIDE State** (Debugger > Storage): byte
  phase, latches, Status and Error by bits, registers, last command and the
  transfer of both disks, clock. No tool returns these values together; to
  compare them with the program read the ports with `emu_bus_peek`. The last
  command is unknown (a dash) after a snapshot load, after a change of a disk
  or of the base and can be after a step back.

## Pitfalls

- Reading the status at 8Fh between the two bytes of a word clears the phase
  and shifts the data. Use 86h.
- A machine reset resets the disks but not the byte phase. Any access to
  89h-8Fh clears it.
- With no disk inserted the status reads 0FFh, so a loop waiting for BSY = 0
  never ends. With a master only, the status of the slave reads 00h. Use a limit.
- After an error the disk offers no data: a loop that waits only for DRQ
  never ends either. Test bit 0 (ERR) as well.
- `IN A,(85h)` selects the clock register from A, not from B.
- Commands finish at once, BSY is set only while the program holds the disks
  in reset. Timing of a real disk cannot be measured here.
- Values marked as a model in the user documentation (power-on contents of
  the latches, reads with missing disks, the century of the clock) prove
  nothing about the real card.
