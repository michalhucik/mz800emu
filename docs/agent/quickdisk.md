---
title: Quick Disk over MCP
description: The Quick Disk drive MZ-1F11 (SIO ports 0F4h-0F7h) over MCP - insert an MZQ or QDF image (`emu_media_insert` slot "qd", `ro`), MZQ is a block stream, QDF is a whole track read and written as it is (gaps, sync, checksums, head moving in emulated time, copy-protected disks), list the files on the disk (`emu_qd_dir`), a new formatted or blank image (`emu_qd_new_image`), a copy in MZQ or QDF with a conversion report (`emu_qd_save_as`), drive state `emulator://periph/qd`, QDF in the Unicard `qd.cfg` as an emulator extension, snapshots.
---
# Quick Disk over MCP

The Quick Disk drive MZ-1F11 sits on the Z80 SIO ports 0F4h-0F7h on the
MZ-800, MZ-1500 and (with the Unicard card) MZ-700. User documentation:
`docs/en/devices/qdisk.md`.

## Tools

| Tool | What it does |
|------|--------------|
| `emu_media_insert(slot="qd", path=...)` | inserts an existing `.mzq` or `.qdf` image (a file starting with `-QD format-` is a QDF, any other an MZQ; the extension does not matter); switches the drive to MZ-1F11 when it was on the Unicard loader (`switched_to_mz1f11`); `ro=True` write-protects it |
| `emu_media_eject(slot="qd")` | ejects the image; unsaved changes are saved first (`discard_unsaved=True` drops them) |
| `emu_qd_dir()` | lists the files on the disk in the drive, unsaved changes included; a read, nothing changes |
| `emu_qd_new_image(path=..., format=..., formatted=...)` | writes a new image file (`"mzq"` / `"qdf"`, formatted by QF or blank); does not insert it |
| `emu_qd_save_as(path=..., format=...)` | saves a copy of the disk in the drive as MZQ or QDF; the drive keeps its own file |
| `emu_periph_attach(kind="qd", options={"type": "mz1f11"})` | drive type `mz1f11`, `virtual` (a directory of MZF files) or `unicard` (the Unicard loader) |
| `emulator://periph/qd` | drive state: type, status bits, write protection, storage mode, `image_position` (head position in bytes) |

## MZQ and QDF

| Format | File | Emulation |
|--------|------|-----------|
| MZQ | no file header; the blocks one after another, each after one byte 00h and the sync, ending with the text `CRC` instead of a checksum | the program reads the blocks in order; there is no checksum to fail, a read never gives a CRC error |
| QDF | the header (16 bytes) and the whole track as a drive read it: gaps, sync 16h, blocks, CRC-16; usually 81 920 bytes | a track: the head moves along it in emulated time at 6.5 MHz / 512 (about 12 695 bytes/s, not measured on a real drive); reads and writes hit exactly the bytes under the head |

A QDF track is written like an MZQ (write protection, storage mode,
recovery copy); nothing is converted on insert. What follows for a client:

- **Copy-protected disks** (a block with the mark 01h, blocks past the
  block count) work from a QDF; a conversion to MZQ may lose them.
- **Checksums** come from the track. A block with a bad CRC gives the
  monitor's Hard error, as on a real drive.
- **Gaps** written by a program follow the time of the program. A disk
  formatted (QF) and written in the emulator has the gaps the ROM makes
  (about 4 807 bytes before the first block, 2 779 before the second,
  252-253 later), not the gaps of a disk read from a real drive.
- **Writing needs RTS** of SIO channel A (WR5 bit 1 = Write Gate of the
  drive), for MZQ, QDF and the directory Quick Disk. Tx Enable alone (WR5 =
  08h, 18h) writes nothing; the ROM uses 0FFh (BREAK) and 0EFh (data). The
  Quick Disk of the Unicard does not check RTS, like its firmware.
- **End of the track** = end of the file: reads return 0FFh with a CRC
  error, writes are dropped.
- **Time matters.** The head keeps moving in emulated time while the
  motor runs; a program that does not read for a while misses the bytes
  that passed under the head (with the receiver on, the SIO holds the last 3 characters), like on the
  machine. Emulated time stands while the emulator is paused or stopped
  at a breakpoint, so the head stands too.
- MZQ images written by version 2.0.8 or older may miss the text `CRC`
  after a file body whose bytes XOR to 0 (`body_tail` in `emu_qd_dir`),
  although the ROM reported OK; loading the file and saving it to a new
  disk repairs it.
- A QDF file larger than 331 848 bytes, or with the header alone, is
  refused. An all-zero track is accepted: an unformatted disk.

`emu_qd_new_image` sizes: MZQ 82 958 bytes (formatted = 61 454 bytes of
format padded with zeros), QDF 16 + 81 920 bytes. A blank QDF can be
inserted and formatted with QF.

## Listing and copies

`emu_qd_dir` reads the medium in its own format: `from_qdf` is true for a
QDF track, `size` is then the whole file. `count` is the block count the
ROM reads (two blocks per file); `count_invalid` marks protected disks;
`protected_blocks` counts blocks past the counted range. Each file has
`problems` (`header_tail` / `body_tail` = bad CRC, `body_missing`,
`size_mismatch`, ...).

`emu_qd_save_as`:

| Inserted | `format` | Result |
|----------|----------|--------|
| MZQ | `"mzq"` | the drive's bytes unchanged, `report` null |
| QDF | `"qdf"` | the drive's bytes unchanged, `report` null |
| QDF | `"mzq"` | the track converted; `report` lists blocks with a bad CRC that got a valid end (`bad_tails`), blocks past the end of the track (`dropped`), bytes outside blocks (`stray_bytes`); `lossy` = a program would read something else |
| MZQ | `"qdf"` | blocks written with canonical gaps and a real CRC-16; fails when they do not fit |

Both tools refuse the file of the inserted image and a file another
medium writes to (floppy, RAM disk, the second Quick Disk drive of the
Unicard).

## Unicard

The card's own Quick Disk image from `unicard/qd.cfg` (firmware 0.37 and
0.26 on the MZ-700; on the MZ-1500 with 0.26 the second drive at ports
74h-77h) may be a QDF too. **The real firmware does not know QDF; this is
an emulator extension.** The card writes it like an MZQ, straight into
the image file. The second drive has no MCP tools of its own.

## Snapshots

A snapshot carries the SIO and drive state; for a QDF also the track
state (head time, what the transmitter is writing, receive FIFO). A
snapshot taken in the middle of a read or write of a QDF continues byte
for byte the same after loading. The disk content itself is not in the
snapshot: loading keeps the inserted image (see the user documentation).
