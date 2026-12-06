---
title: ROM Disk over MCP
description: The ROM Disk of the MZ-800 (SRAM / ROM cartridge on ports 0F8h-0FAh or 0A8h-0AAh) over MCP - states DISCONNECTED / CONNECTED / UNICARD (`ROMDISK/state`), port base (`ROMDISK/base`), image file (`ROMDISK/filepath`), `romdisk` in `emu_media_state`, priority over the MZ-1R18 on 0F8h, when the IPL boots the image by itself (byte 0 = 0A5h, base 0F8h, no floppy controller found), conversion of older INI files and snapshots (MZ-1R18 type ROM, `UNICARD/boot_srom`).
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
| `ROMDISK/state` | `DISCONNECTED` (default), `CONNECTED`, `UNICARD` | CONNECTED = the image from `ROMDISK/filepath`, read only, on `ROMDISK/base`; UNICARD = the Unicard 0.37 serves its loader (needs a connected card with that firmware, otherwise refused; loading applies at the next reset) |
| `ROMDISK/base` | `F8` (default), `A8` | port base of a CONNECTED ROM Disk |
| `ROMDISK/filepath` | path | image file, at most 64 KB used, FFh after its end; an unreadable file is refused with an error (the path is kept, the image is empty) |
| `UNICARD/boot_srom` | bool | older alias: true = `UNICARD`, false = `DISCONNECTED` when the state is `UNICARD` |

All are refused while an input replay is recorded or played. On 0F8h a
CONNECTED ROM Disk hides the MZ-1R18 (it stays on 0E9h-0EBh); in the
UNICARD state the card comes first and the MZ-1R18 after it. Without the
UNICARD state the Unicard does not touch 0A8h, 0A9h or 0F8h-0FAh.

`emu_media_state` has `romdisk`: `{"state", "base", "path", "image_size",
"pointer"}`.

## Booting from the ROM Disk

The IPL after a reset tries the floppy first. It boots the ROM Disk by
itself only on base 0F8h, only when byte 0 of the image is 0A5h (it writes
0A5h and reads it back) and only when it finds no floppy controller: set
`[FDC] connected = 0`, or with the Unicard `UNICARD/fdc_hide_empty` = true
and drive A empty. Image layout: 9-byte header (FSIZE with low byte 0A5h,
load address, start address, 16-bit count of one bits in the data, count of
one bits in header bytes 0-7), then FSIZE bytes of data. Wait with a
breakpoint on the load address (`emu_bp_add`, `emu_run`), not with a fixed
number of frames.

## Older settings and snapshots

- INI `[RAMDISK] mr1r18_type = ROM` (connected MZ-1R18, MZ-800 only):
  converted at start to `STANDARD`, the file goes to the ROM Disk CONNECTED
  on F8. The MZ-700 and MZ-1500 keep the type ROM of the MZ-1R18.
- INI `[UNICARD] boot_srom = 1`: converted to `ROMDISK/state` = UNICARD and
  `UNICARD/fdc_hide_empty` = true. `boot_srom` is still saved with the same
  value as the UNICARD state for older versions.
- Conversion only without `[ROMDISK] state` in the INI.
- A snapshot carries state, base, pointer and path (the image itself is a
  host medium and is not loaded from the snapshot). An older snapshot
  without the ROM Disk gets UNICARD when the card had the SROM loader and
  `boot_srom` was on (missing element = on), otherwise DISCONNECTED; an
  older snapshot with an MZ-1R18 of type ROM keeps that type.
