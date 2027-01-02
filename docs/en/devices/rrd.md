# RRD 1.1

On the MZ-800, choose **Devices → Memory Disk → RRD 1.1** in the same list
as MZ-1R18 and Pezik. The RRD settings appear below the choices. **New Image…**
creates and mounts a four-chip image. **Mount Image…** and **Re-Mount…**
open existing images. In Cached mode, **Save now**, replacement and exit
save changes. A failed save keeps the changed data in memory.
**Discard changes** keeps writes in memory only, and **Write-protected**
blocks guest writes. **Save Copy As…** writes a RAW copy. A complete export
from an unbacked RRD also attaches that file as its backing image.
RRD uses cached persistence for host files.

| RAW image | Bytes | Physical order |
|---|---:|---|
| One chip | 524,288 | Selected IC10, IC11, IC12 or IC13 |
| All SRAM | 1,572,864 | IC10, IC11, IC12 |
| Entire board | 2,097,152 | IC10, IC11, IC12, IC13 |

This RAW layout is an emulator convention independent of the jumpers.
Mount accepts complete images. **Import RAW…** replaces the selected
memory only if the input has the exact size. Fresh SRAM and Flash start at
`FFh`. Importing IC13 replaces its physical contents. Z80 writes use the
Flash command state machine.

## Address decoding and jumpers

IC8 pins 1–3 receive A5–A7. JP3 picks its output when A2=0, A3=1 and
A4U=0. On IC6, pins 1–3 receive A0, A1 and WR/. N$3, IORQ/ and M1/ on
pins 4–6 qualify ordinary I/O cycles. With JP3 on Yx, the low byte of
the base port is `20h × x + 08h`. Grounding A4U adds the alias with A4 set.

| Offset | OUT, IC6 Y0–Y3 | IN, IC6 Y4–Y7 |
|---:|---|---|
| 0 | D0 into the IC9.2 page latch if unforced | Clears all five counters, leaves the latch alone |
| 1 | D0–D3 into counter bits 16–19 | Reads data and increments |
| 2 | Writes data and increments | Reads data and increments |
| 3 | D0–D7 and A8–A15 into counter bits 0–15 | No effect, bus undriven |

IC7 combines IC6 Y2, Y5 and Y6 into N$6 for IC9.1 and enables IC14
via N$38. IC9.1 samples N$6 on BUS0. Its Q/ returns high after the data
cycle, incrementing IC2–IC5 and, with the carry jumper, IC1.
A19 (N$9) and the selected page-latch polarity (EEE) select
`IC14.Y[(EEE << 1) | A19]`. All four chips receive AA0–AA18.
The data cycle increments even when the chip is absent or write-protected.

| Jumper | Function and positions |
|---|---|
| JP1 | 1–2 checks A4=0. 2–3 grounds A4U and enables both ranges. |
| JP2 | Open allows D0 to set the latch. Closed pulls PRE/ low and forces Q=1 after reset is released. |
| JP3 | IC8 Y0–Y7. Pairs 15–16 through 1–2 select Y0 through Y7 respectively. |
| JP4–JP7 | IC14 chip select for IC10–IC13. Pairs 7–8, 5–6, 3–4, 1–2 select Y0, Y1, Y2, Y3. Open leaves the chip unselected. |
| JP8 | 1–2 selects latch Q. 2–3 selects Q/. |
| JP9 | Grounds VBATT for non-backed operation. The emulator's backup setting controls SRAM retention on RRD power cycling. |
| JP10 | 1–2 passes carry from IC5 to IC1. 2–3 holds it high, wrapping within the low 16 bits. |
| JP11 | Closed grounds CLR/ on the latch. Open uses ADM691 RESET/. Simultaneous forced preset and clear are rejected. |
| JP12 | Battery path via R3 and the diodes. It has no separate digital setting. |

Floating logic inputs have no modeled position. Two chips on one IC14
output are rejected. The **provisional profile** follows the illustrated
shunts. It uses JP3=Y7, E8–EB and F8–FB, normal latch polarity, JP10 on
HIGH and Y0–Y3 in physical chip order. Actual board settings remain unverified.
RRD takes priority over overlapping MZ-1R18 and Pezik ports. Other
active devices take priority and the RRD menu reports the overlap.
Switching disk types from the menu saves changes to the current user disk
first. Image paths, sizes and settings remain available when switching back.

## Flash, reset and diagnostics

ADM691 gates WR/ through CEIN/CEOUT to WEC/ and gates chip selection
through LOW LINE. CPU reset has no connection to the counters or the
Flash command state. **Power cycle RRD** reinitializes board logic and
abandons any pending operation. Flash is retained and SRAM is retained
when the backup setting is enabled. The model omits analog voltage
behavior, charging and partial physical failure during a power loss.

Select **Flash device** in the RRD menu. It keeps the physical data and
resets the command state after a successful change. A pending operation or
failed save prevents the change. Every profile programs one byte at a time
with 1→0 transitions and supports sector and chip erase.

| INI `flash_type` | IC13, 5 V | JEDEC | Erase sectors | Unlock address bits | Status and suspend |
|---|---|---|---|---|---|
| `am29f040` (default) | AMD Am29F040 | 01/A4 | 8 × 64 KiB | A0–A14: 5555/2AAA | DQ7/6/5/3, erase selection window, suspend/resume |
| `mx29f040` | Macronix MX29F040, PM0538 rev. 2.3 | C2/A4 | 8 × 64 KiB | A0–A10: 555/2AA | DQ7/6/5/3, erase selection window, suspend/resume |
| `sst39sf040` | SST39SF040, DS20005022C | BF/B7 | 128 × 4 KiB | A0–A14: 5555/2AAA | DQ7/6, one sector per command |

Timers run on emulated time. AMD retains the original model timings.
Macronix uses 7 µs / 1.3 s / 4 s for programming, sector erase and chip
erase. SST uses 14 µs / 18 ms / 70 ms. Sector suspend takes effect in the
emulator at the write cycle. The model omits analog transition latency,
factory protection flags and high-voltage programming modes.
[Macronix command table](https://mm.digikey.com/Volume0/opasdata/d220001/medias/docus/8602/MX29F040-Datasheet.PDF#page=5)
· [SST DS20005022C](https://ww1.microchip.com/downloads/en/DeviceDoc/20005022C.pdf#page=10).

Use the `[RRD11]` INI section. The command line can load a custom INI
with `--config` and entries `enabled=1` and `filepath=C:/path/disk.rrd`.
`jp3` is 0–7. `chip_map` holds four 3-bit output numbers in IC10 to IC13
order (4 means disconnected). `options` bits 0–5 select the A4 alias,
preset, latch inversion, cascade, latch clear and SRAM retention.
Existing INI files keep RRD disabled by default.

Debugger and MCP expose four read-only physical `rrd_chip` regions.
**Memory Disk State** shows RRD below the other disks. Open
**Memory Browser → RRD 1.1** to inspect IC10–IC13.
`media_state.rrd11` shows the map, counter, latch, SRAM capacity and
the `flash` object with the device type, IDs, geometry, operation and
remaining ticks. MCP uses `settings_get` / `settings_set` with
`RRD11/flash_type`, and `media_insert` / `media_eject` with slot
`rrd11` and a host path to the RAW image.
Debugger port reads leave the counter alone. Snapshots include all four
chips, the profile and pending Flash operations. RRD snapshot state v1
loads as AMD. Restored data is detached from the previously attached host
file. The RAW image size and physical IC10–IC13 ordering are unchanged.

UNIUTIL documents logical 64 KiB banks and pages. Importing that dump
requires the original board map. Hardware and CP/M 4.2 driver
compatibility should be checked with copies of the original media.

References include `zal_ramdisk_v33.pdf`, `netlist.txt` and `pinlist.txt`
from the supplied board archive, [AMD Am29F040, Table 5](https://robotics.ee.uwa.edu.au/eyebot5/doc/DataSheets/29F040.pdf#page=8),
[Analog Devices ADM691](https://www.analog.com/static/imported-files/Data_Sheets/ADM690_691_692_693_694_695.pdf)
and [UNIUTIL](https://www.sharpwiki.cz/doku.php?id=en%3Aunicard%3Auniutil).

## MCP configuration

Pause the MZ-800 with `emu_pause`. Enable RRD with
`emu_settings_set(key="RRD11/enabled", value="1")` or mount a RAW image
with `emu_media_insert(slot="rrd11", path=..., ro=True)`.
`RRD11/jumpers=default` restores jumper defaults and keeps the selected
Flash type. To set all jumpers atomically, pass decimal
`jp3,options,chip_map`, as in the INI. The map has four 3-bit fields, from
the least significant bits, for IC10 through IC13. Values 0–3 select
Y0–Y3 and 4 disconnects a chip. Individual keys `RRD11/jp4` through
`jp7` accept the same values. JP3 accepts 0–7. A value of 1 enables the
A4 alias (JP1), forced preset (JP2), latch inversion (JP8), SRAM
retention (JP9), counter cascade (JP10), or forced clear (JP11).
JP12 reads as `unmodeled` because it has no separate digital effect.

Jumper changes reset RRD address and command state and preserve memory.
The operation rejects invalid maps, simultaneous preset and clear, and
busy Flash. Port conflicts are allowed. `emu_media_state` reports the
conflict, decoded and effective port directions, current logical bank,
chip offset and Flash command sequence.
