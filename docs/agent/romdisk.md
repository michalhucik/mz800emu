---
title: ROM Disk over MCP
description: The ROM Disk of the MZ-800 (SRAM / ROM cartridge on ports 0F8h-0FAh or 0A8h-0AAh) over MCP - states DISCONNECTED / CONNECTED / UNICARD (`ROMDISK/state`), port base (`ROMDISK/base`), image file (`ROMDISK/filepath`, an MZF is converted to a bootable image; `ROMDISK/mzf_loader` adds the emulator's loader so the MZF boots as from tape), CONNECTED only with a usable file, `romdisk` in `emu_media_state` with the IPL analysis `ipl` and `mzf`, priority over the MZ-1R18 on 0F8h, when the IPL boots the image by itself (byte 0 = 0A5h, base 0F8h, no floppy controller found), MZF limits (length 80A5h, load address, end 0D000h), conversion of older INI files and snapshots (MZ-1R18 type ROM, `UNICARD/boot_srom`).
---
# ROM Disk over MCP

The ROM Disk is a cartridge with SRAM or ROM and sequential access, MZ-800
only. User documentation: `docs/en/devices/romdisk.md`.

| Port (base 0F8h / 0A8h) | Direction | Function |
|-------------------------|-----------|----------|
| 0F8h / 0A8h | IN | rewind (no data driven, the read returns the bus value) |
| 0F9h / 0A9h | IN | byte at the pointer, pointer + 1 |
| 0FAh / 0AAh | OUT | write without effect, pointer + 1 |

## Settings

| Key (`emu_settings_set` / `_get`) | Values | Effect |
|-----------------------------------|--------|--------|
| `ROMDISK/state` | `DISCONNECTED` (default), `CONNECTED`, `UNICARD` | CONNECTED = the image from `ROMDISK/filepath`, read only, on `ROMDISK/base`; refused without a usable file (set `ROMDISK/filepath` first; the state stays); UNICARD = the Unicard 0.37 serves its loader (needs a connected card with that firmware, otherwise refused; loading applies at the next reset) |
| `ROMDISK/base` | `F8` (default), `A8` | port base of a CONNECTED ROM Disk; an image with the emulator's loader (`mzf.loader`) is rebuilt from the file for the new base first - when that fails (file gone, MZF not usable) in the CONNECTED state the change returns an error and nothing changes (image, `image_size`, `mzf`, `pointer`, base, INI); in the other states the base changes anyway and the image is rebuilt on connecting; otherwise the pointer is 0. A raw image or an MZF without the loader only moves the ports (no file read, pointer kept). The same base keeps the image and pointer and only stores the base to the INI (a snapshot may have set the base without the INI) |
| `ROMDISK/filepath` | path | image file, at most 64 KB used, FFh after its end; an MZF (`.mzf`, `.mzt`, `.m12`, or by its header) is converted to a bootable image; a missing, empty or unreadable file or a refused MZF returns an error (the path is kept, the image is empty, a CONNECTED ROM Disk becomes DISCONNECTED) |
| `ROMDISK/mzf_loader` | bool (default false) | an MZF is converted with the emulator's loader (see below); the image is rebuilt from the file, a file not usable with the new value returns an error and a CONNECTED ROM Disk becomes DISCONNECTED |
| `UNICARD/boot_srom` | bool | older alias: true = `UNICARD`, false = `DISCONNECTED` when the state is `UNICARD` |

All are refused while an input replay is recorded or played. An input
recording stores the image of a CONNECTED ROM Disk as media item `romdisk`
(always embedded, counted first against the media limit; when it does not
fit, `emu_replay_record_start` fails with "ROM disk image (N bytes) is too
large ..."); such a `.mzr` has format version 2 (older builds refuse it).
Playback uses that image (`emu_media_state` `romdisk.path` = path at
recording time, `mzf` null) and never reads the host file, also after a
checkpoint seek or a restart; after the playback the host ROM Disk (image,
path, state, base, pointer, `mzf_loader`, `UNICARD/boot_srom`) is back and
the INI is untouched. On 0F8h a
CONNECTED ROM Disk hides the MZ-1R18 (it stays on 0E9h-0EBh); in the
UNICARD state the card comes first and the MZ-1R18 after it. Without the
UNICARD state the Unicard does not touch 0A8h, 0A9h or 0F8h-0FAh.

`emu_media_state` has `romdisk`: `{"state", "base", "path", "image_size",
"pointer", "ipl", "mzf"}`. `ipl` = `{"boots", "reason", "image_reason",
"fdc", "fsize", "fstrt", "fexec"}`, reason `boots`, `no_image`, `base_a8`,
`byte0` (the IPL goes on with the Quick Disk), `header_sum` / `data_sum`
(the IPL stops with "SRAM:Check sum err"), `too_long` (FSIZE above 80FFh),
`fdc_first` (the IPL finds a floppy controller first and never tries the
ROM Disk). `fdc` = what the IPL floppy check sees after a reset: `none`
(FDC0 disconnected), `hidden` (Unicard 0.37 with `UNICARD/fdc_hide_empty`
hides it), `seen`, `unknown` (drive A holds a disk; the card hides the
controller only with `unicard/fd0disabled.cfg` on the SD, which it has not
read yet); `seen` and `unknown` give `fdc_first`. `image_reason` = the
reason from the image alone (never `fdc_first`). `mzf` = `{"name",
"type", "size", "fstrt", "fexec", "fsize", "padding", "loader",
"loader_addr"}` for a converted MZF, otherwise null (`loader` true = image
with the emulator's loader; then `fsize` and `ipl.fsize` are the loader's
0A5h and `ipl.fstrt` / `ipl.fexec` = `loader_addr`). An INI with `[ROMDISK] state = CONNECTED` without a usable
file starts as DISCONNECTED. Only a snapshot can leave CONNECTED with an
empty image (`ipl.reason` = `no_image`).

Without a usable image a CONNECTED ROM Disk would read FFh and the IPL
would go on with the Quick Disk; with a Unicard card that is the card's
loader, so it would boot the manager like the UNICARD state.

## Booting from the ROM Disk

The IPL after a reset tries the floppy first. It boots the ROM Disk by
itself only on base 0F8h, only when byte 0 of the image is 0A5h (it writes
0A5h and reads it back) and only when it finds no floppy controller: set
`[FDC] connected = 0`, or with the Unicard 0.37 `UNICARD/fdc_hide_empty` =
true and drive A empty (applies at the next reset). With a controller it
finds, the IPL boots the disk in drive A or stops in its menu ("Make ready
FD" without a disk); `ipl.reason` is then `fdc_first`. Image layout: 9-byte header (FSIZE with low byte 0A5h,
load address, start address, 16-bit count of one bits in the data, count of
one bits in header bytes 0-7), then FSIZE bytes of data. Wait with a
breakpoint on the load address (`emu_bp_add`, `emu_run`), not with a fixed
number of frames.

The IPL loads the data to 1200h, moves them to the load address and jumps
to the start address. An MZF file is converted to this layout with zero
padding up to a low byte of 0A5h. An MZF is refused when the padded length
is above 80A5h (`@RDLOAD` loads whole blocks only while the high byte is at
most 80h), the load address is below 1000h (except load and start address
both 0000h, when `]GOPGM` maps RAM at 0000h), or load address + padded
length is above 0D000h. Another file type than 01h is converted; the IPL
runs it as machine code. An MZF with code in its header (start address in
10F0h-116Fh, e.g. a loader in the header comment) does not run from a ROM
Disk: the IPL does not write the MZF header to memory (only the 9-byte ROM
disk header to 1102h). Use `ROMDISK/mzf_loader` for those.

## MZF with the emulator's loader (`ROMDISK/mzf_loader`)

Not something a plain ROM disk does: the image becomes ROM disk header +
loader (FSIZE 0A5h, 99 bytes of Z80 code, source
`src/emulator/hw-generic/romdisk/romdisk_loader.asm`) + the whole 128-byte
MZF header + the program. The IPL boots only the loader; the loader reads on
from base + 1, puts the MZF header to 10F0h-116Fh and the program straight to
its load address and jumps to the start address with the state of an IPL
tape load: interrupts disabled, IM 1, SP 10F0h, BC = 0100h, HL = 1200h,
IX = start, BC' = 0, load address above 1200h: HL' = 11FFh,
DE' = load - 1, otherwise HL' = 1200h + length, DE' = load + length; DE and
AF differ. Mode (DMD, MZ-700 / MZ-800 switch) and memory map are as for tape.
The loader sits at 1200h (`loader_addr`), or at 0CF5Bh when the program
covers 1200h-12A4h. Limits: load address from 1000h (or load = start =
0000h; the loader maps RAM at 0000h), load + length at most 0D000h, the
program must not cover both loader places. No 80A5h limit for the program.
Verify: breakpoint on the start address, `emu_get_registers`,
`emu_get_cpu_flags` (`iff1` false).

## Older settings and snapshots

- INI `[RAMDISK] mr1r18_type = ROM` (connected MZ-1R18, MZ-800 only):
  converted at start to `STANDARD`, the file goes to the ROM Disk CONNECTED
  on F8. The MZ-700 and MZ-1500 keep the type ROM of the MZ-1R18.
- INI `[UNICARD] boot_srom = 1`: converted to `ROMDISK/state` = UNICARD and
  `UNICARD/fdc_hide_empty` = true. `boot_srom` is still saved with the same
  value as the UNICARD state for older versions.
- Conversion only without `[ROMDISK] state` in the INI.
- A snapshot carries state, base, pointer, path and `mzf_loader` (the image
  itself is a host medium and is not loaded from the snapshot; a different
  `mzf_loader` rebuilds the image from the file, the INI keeps its value). An older snapshot
  without the ROM Disk gets UNICARD when the card had the SROM loader and
  `boot_srom` was on (missing element = on), otherwise DISCONNECTED; an
  older snapshot with an MZ-1R18 of type ROM keeps that type.
