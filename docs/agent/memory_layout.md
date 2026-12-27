# Memory layout - Z80 64 KB address space

The Sharp MZ-700 / MZ-800 / MZ-1500 each use the full Z80 64 KB address
space (`0x0000..0xFFFF`), but with very different banking. This document
summarises the static layout per platform and the dynamic banking
toggles.

For the **live** banking snapshot at the current moment, read
`emulator://memory/map`. It returns 16 slots of 4 KB, each with `kind`
(the page kind by the current banking: `ram`, `rom_low`, `rom_high`,
`cgrom`, `vram_i`, `vram_ii`, `vram_text`, `cgram`, `pcg_1`..`pcg_3`,
`mapped_ports`, `prohibited`, `unmapped`) and `source` (`rom`, `cgrom`,
`ram`, `vram`, `memext_ram`, `memext_flash`, `unknown`; with a memory
expansion connected, `memext_*` only where RAM is mapped). The same
`kind` decides whether `emu_mem_write` accepts a byte (see "Reading /
writing memory via MCP" below). `emu_state_observe` with
`include: ["memory_map"]` returns the same map from the same moment as
registers and memory windows.

## Overview - banking ports

All banking is performed via Z80 I/O ports `0xE0..0xE6`. **The value
written/read is irrelevant** - the port number alone selects the
mapping.

| Port | OUT effect (MZ-700 mode) | OUT effect (MZ-800 native) | IN effect (MZ-800, both modes) |
|------|---------------------------|-----------------------------|----------------------------|
| `0xE0` | low ROM off (= RAM at `0000..0FFF`); MZ-800 in MZ-700 mode: CG-ROM off too | low ROM off + CG-ROM off (`0000..1FFF` = RAM); VRAM stays | CG-ROM mapped (`1000..1FFF`) together with VRAM (`8000..BFFF`, MZ-800 native) or CG-RAM (`C000..CFFF`, MZ-700 mode) |
| `0xE1` | upper region RAM (= VRAM/ROM off at `D000..FFFF`) | upper ROM off (= RAM at `E000..FFFF`) | CG-ROM + VRAM / CG-RAM **unmapped** |
| `0xE2` | low ROM on | low ROM on (CG-ROM stays as it is) | - |
| `0xE3` | VRAM + upper ROM at `D000..FFFF` | upper ROM on | - |
| `0xE4` | low ROM on + VRAM + upper ROM; MZ-800 in MZ-700 mode: CG-ROM + CG-RAM off | low ROM + CG-ROM + VRAM + upper ROM | - |
| `0xE5` | enter **Prohibited** state (see below) | (= same) | - |
| `0xE6` | leave Prohibited state | (= same) | - |

The emulated MZ-700 has no IN banking: `IN` on `0xE0` / `0xE1` does
not change the mapping and the CG-ROM / CG-RAM are never mapped into
the CPU address space. The CG-ROM / CG-RAM entries above and in the
MZ-700 layout below apply to the MZ-800 in MZ-700 mode. The CG-ROM can
still be read on every machine as the debugger region `cgrom`
(`regions_list`, `region_read`); on the MZ-700 the region has no bus
address (`logical_base` is null).

The region `cgrom` is `writable` on every machine. `emu_region_write`
to it changes the CG-ROM of the running machine between instructions:
both the bytes the CPU reads at `0x1000..0x1FFF` (MZ-1500: in the
`0xE5` window) and the array the display draws from. On the MZ-700 and
the MZ-1500 the text is redrawn at the next frame; on the MZ-800 the
picture does not change (text is drawn from the CG-RAM; the ROM copies
the CG-ROM to the CG-RAM at a cold start). The built-in ROM data stay
untouched, so the original CG-ROM of the installed ROM can be restored.
The edit survives a reset, is stored in a snapshot (entry
`memory/cgrom_edit.bin`, present only when the CG-ROM differs; loading a
snapshot without it returns the original CG-ROM) and is lost when a ROM
is installed again (ROM menu, user-defined ROM settings, CMT hack switch
with a user-defined CMT hack ROM) or the emulator ends. A CPU write to
the CG-ROM addresses is still ignored (`emu_mem_write` refuses kind
`cgrom`). `emu_machine_hash` part `rom` sees the edit. The RAM write log
does not log writes to the CG-ROM. Freeze does not support the CG-ROM:
`emu_freeze_add` refuses kind `cgrom`.

Key MZ-800 specific rules:
- **IN and OUT both change the CG-ROM mapping; the last operation
  wins.** `IN` on `0xE0` / `0xE1` maps / unmaps the CG-ROM together with
  the VRAM (MZ-800 native) or the CG-RAM (MZ-700 mode). `OUT (0xE0)`
  unmaps the low ROM **and** the CG-ROM but leaves the VRAM / CG-RAM
  mapped; `OUT (0xE4)` maps the CG-ROM again (MZ-800 native, together
  with the VRAM) or unmaps it with the CG-RAM (MZ-700 mode).
- Consequence: `IN A, (0xE0)` followed by `OUT (0xE0), A` gives RAM at
  `0000..1FFF` **and** the VRAM at `8000..BFFF` at the same time (run the
  pair from outside `1000..1FFF` with interrupts disabled).
- After ROM monitor exit on MZ-800, VRAM may be unmapped - a program
  that writes to VRAM must call `IN A, (0xE0)` first.
- `0xE5` / `0xE6` are leftovers from the predecessor HW. `OUT (0xE5)`
  enters the **Prohibited** state: nothing drives the data bus for reads
  of the *whole* `0xE000..0xFFFF` area, so the CPU reads the last byte
  that was on the bus - for a data read that is the last byte of the
  instruction itself (`LD A,(0xE010)` reads `0xE0`, `LD A,(HL)` reads
  `0x7E`, `LD A,(DE)` reads `0x1A`, `LD A,(IX+0)` reads `0x00`). Writes
  to the area are dropped. `OUT (0xE6)`, `OUT (0xE4)` or a reset clear
  the state; it survives `OUT` on `0xE0..0xE3` and a 700 <-> 800 mode
  switch. Measured on a real MZ-800. (The older "constant shadow byte
  `0x1A`" was the opcode of `LD A,(DE)` used by the earlier test.)
  The debugger shows the last byte the CPU read through the bus there.
  Avoid in new code.

For the authoritative banking reference see
`mz800-knowledge/public/reference/agent/hw/03-banking.md`.

## MZ-700 layout

| Range | Default | Alternative |
|-------|---------|-------------|
| `0x0000..0x0FFF` | low MONITOR ROM (4 KB) | RAM |
| `0x1000..0x1FFF` | RAM | CG-ROM (4 KB) |
| `0x2000..0xBFFF` | RAM | - |
| `0xC000..0xCFFF` | RAM | CG-RAM (PCG, 4 KB) |
| `0xD000..0xD7FF` | RAM | Text VRAM (chars, 2 KB; the picture shows 1000 bytes at `D000..D3E7`, region `vram_700_char` covers all 2 KB) |
| `0xD800..0xDFFF` | RAM | Attribute VRAM (2 KB; the picture uses 1000 bytes at `D800..DBE7`, region `vram_700_attr` covers all 2 KB) |
| `0xE000..0xFFFF` | upper MONITOR ROM (8 KB) + MMIO at `0xE000..0xE008` | RAM |

Memory-mapped I/O in MZ-700 mode (only when upper ROM is active):

| Address | Function |
|---------|----------|
| `0xE000..0xE003` | 8255 PIO (PA, PB, PC, control word) |
| `0xE004..0xE007` | 8253 CTC (counter 0, 1, 2, control) |
| `0xE008` | OUT bit 0 = GATE0 (audio); IN = status register. MZ-800: only in MZ-700 mode; in MZ-800 mode a write to `0xE000..0xE008` is ignored, reads give `0xFF` and GATE0 is always 1 (the bit keeps its value for the return to MZ-700 mode) |

## MZ-800 native layout

| Range | Default | Alternative |
|-------|---------|-------------|
| `0x0000..0x0FFF` | low MONITOR ROM | RAM |
| `0x1000..0x1FFF` | RAM | CG-ROM |
| `0x2000..0x7FFF` | RAM | - |
| `0x8000..0xBFFF` | VRAM (16 KB in 640x200 mode, 8 KB at `8000..9FFF` in 320x200 mode with RAM at `A000..BFFF`) | RAM |
| `0xC000..0xDFFF` | RAM | - |
| `0xE000..0xFFFF` | upper MONITOR ROM (8 KB) | RAM |

No memory-mapped I/O in MZ-800 native mode - everything is controlled
via IORQ ports. The VRAM at `0x8000..0xBFFF` has a 4-plane organisation
in the 16-colour mode (see `mz800-knowledge/public/.../hw/10-vram-organization.md`).

## MZ-800 in 700-compat mode

The MZ-800 has a runtime flag (GDG `regDMD` MZ700 bit) that switches
between native 800 layout and 700-compat layout. In 700-compat the
text VRAM at `0xD000..0xD7FF` and attribute VRAM at `0xD800..0xDFFF`
are accessible and `emulator://video/text_dump` returns data. The
mode flip is detectable via `emulator://platform/info` (`mode` field
= `native` / `compat700`).

- Reads of `0xE009..0xE00F` in 700-compat mode: nothing drives the bus,
  the CPU reads the last byte that was on it (as in the Prohibited state
  above: `LD A,(0xE009)` reads `0xE0`, `LD A,(HL)` reads `0x7E`).
  Measured on a real MZ-800.
- DMD `0x0C..0x0F` (undocumented, the 700-compat bit together with the
  640 bit): the picture is not the MZ-700 text screen, and `0xD000..0xDFFF`
  does not reach the text and attribute bytes at their usual places: the
  CPU address is shifted right by one bit (`0xD000` and `0xD001` hit the
  same byte, offset = (address >> 1) & `0x1FFF`), and with the CG-RAM
  mapped the VRAM window is `0xA000..0xDFFF` (not only `0xC000..0xDFFF`). Follows the simulation of the GDG
  netlist; the picture was checked point by point against recordings
  of a real MZ-800, where the writes go is not measured.
- INI `[MZ800] exvram = 0` (menu HW & Devices > VRAM Extension MZ-1R25)
  removes the VRAM extension: reads of planes III and IV return `0xFF`
  and writes to them are dropped. Default 1 (installed).

## Memory expansion (Memext) replaces the RAM

When a memory expansion is connected (INI `[MEMEXT] connected = 1`,
`type` = PEHU or LUFTNER), the Z80 sees the expansion RAM instead of the
built-in DRAM: each 4 KB slot of the address space that is mapped to RAM
points into a 4 KB bank of the expansion. ROM, VRAM and I/O mapping are
unchanged. The built-in DRAM stays in the emulator but the CPU does not
see it.

Where to read the memory the program actually uses:

| Source | With Memext connected |
|--------|-----------------------|
| `emulator://memory/...`, `emu_mem_read` | CPU view (current banking) - the expansion RAM where RAM is mapped |
| `emu_region_read` region `ram` ("User RAM (64 KB)") | The 64 KB the CPU would see if RAM were mapped everywhere - i.e. the expansion banks currently mapped, not the built-in DRAM. With a LUFTNER FLASH bank mapped, that slot shows the write-only scratch, not FLASH. |
| `emu_region_read` regions `memext_ram` (`sub_id` = bank) | One 4 KB bank of the expansion RAM |
| Snapshot `.mzs`: `memory/ram.bin` | The built-in DRAM (64 KB), bypassed by Memext - for example still the power-on fill pattern |
| Snapshot `.mzs`: `memory/memext_ram.bin` | The whole expansion RAM (512 KB) - see below |

Snapshot (`.mzs` is a ZIP archive) memory files:

| File | Content |
|------|---------|
| `memory/ram.bin` | Built-in DRAM, 64 KB, linear 0x0000..0xFFFF. Not the CPU view when Memext is connected. |
| `memory/vram.bin` | VRAM (MZ-800 planes I+II / MZ-700 and MZ-1500 text and attribute VRAM) |
| `memory/exvram.bin` | MZ-800 only: extended VRAM (planes III+IV) |
| `memory/pcg.bin` | MZ-1500 only: PCG banks |
| `memory/memory_state.xml` | Banking state (`map`) |
| `memory/memext_ram.bin` | Expansion RAM, 512 KB, as 4 KB banks: bank `n` at offset `n * 0x1000` |
| `memory/memext_flash.bin` | LUFTNER FLASH, 512 KB |
| `devices/memext.xml` | Connection, type and the 16-entry `map`: `entry_i` = bank seen in the 4 KB slot `i` (slot 0 = 0x0000..0x0FFF); bit 7 set = FLASH bank `entry_i & 0x7F` |

`memext_ram.bin` and `memext_flash.bin` are only written when Memext is
connected and INI `[SNAPSHOT] include_memext = 1` (default). To get the
CPU's RAM byte at address `A` from a snapshot with Memext: read
`entry_(A >> 12)` from `devices/memext.xml`, then the byte at offset
`entry * 0x1000 + (A & 0x0FFF)` of `memext_ram.bin` (or of
`memext_flash.bin` with `entry & 0x7F` when bit 7 is set). With the
identity map (`entry_i = i`) the first 64 KB of `memext_ram.bin` are the
CPU's 64 KB in order.

## MZ-1500 layout

MZ-1500 is a Japanese-market MZ-700 successor with PCG / palette
enhancements. It does **not** have the MZ-800 bitmap graphics mode.
Memory layout is essentially the MZ-700 layout with the same text
VRAM + attribute regions, identical banking ports, and the same
0xE000..0xE008 MMIO region.

Key MZ-1500 deltas (from `devdoc/mz1500.md`):
- Z80A at 3.58 MHz (vs 3.5 MHz on MZ-800).
- PCG planes and the CG-ROM are seen through the window
  `0xD000..0xEFFF` after `OUT (0xE5)` (not the MZ-700 `0xC000..0xCFFF`
  window), see the table below.
- DMD register on port `0xF0` (not `0xCE` like MZ-800) with different
  bit semantics: bit 0 = mode (0 = MZ-700, 1 = MZ-1500), bit 1 = draw
  priority.
- Screen colour of a dot (measured on a real MZ-1500, 2026-11-30): with
  t = attribute foreground if the CG-ROM dot is lit, else background, and
  p = PCG colour index (0 when bit 0 of `0xF0` or bit 3 of the byte at
  `0xDC00 + cell` is 0): bit 1 of `0xF0` = 0 gives foreground if the dot
  is lit, else (p if p != 0, else background); bit 1 = 1 gives p if
  p != 0, else t. The palette on port `0xF1` (bits 6-4 entry, bits 2-0
  colour) maps that index for every dot of the picture (text and PCG,
  also with bit 0 of `0xF0` = 0); the border stays black. PCG index 0 is
  always transparent. After reset the emulator sets the palette to the
  identity (entry i = colour i; not measured on the machine), and the
  IPL writes the identity too, so screenshots of software that never
  writes `0xF1` show the attribute colours as they are.
- PCG characters, the screen map and a picture of the character sheet are
  available through the `emu_pcg_*` tools, see `emulator://docs/pcg`.

MZ-1500 banking ports. "Upper area" = text VRAM at `0xD000`, MMIO
`0xE000..0xE008`, upper ROM `0xE800..0xFFFF`; without it the range
`0xD000..0xFFFF` is RAM. The overlay of `OUT (0xE5)` is independent of
the upper area:

| Port | Effect |
|------|--------|
| `0xE0` / `0xE2` | lower ROM `0x0000..0x0FFF` off / on; the overlay is kept |
| `0xE1` | upper area off (RAM); the overlay is kept, the RAM shows after `OUT (0xE6)` |
| `0xE3` | upper area on; the overlay is kept, the upper area shows after `OUT (0xE6)` |
| `0xE4` | lower ROM and upper area on, no overlay |
| `0xE5`, value v | overlay of `0xD000..0xEFFF`: v & 3 = 0 CG-ROM, 1..3 PCG plane 1..3; the upper area flag does not change |
| `0xE6` | overlay off; the upper area flag does not change, so the map before `OUT (0xE5)` is back |

What the CPU sees:

| Range | Overlay active | No overlay |
|-------|----------------|------------|
| `0xD000..0xDFFF` | plane bytes `0x0000..0x0FFF` or CG-ROM | upper area: text VRAM; else RAM |
| `0xE000..0xEFFF` | plane bytes `0x1000..0x1FFF` or CG-ROM again | upper area: MMIO and upper ROM; else RAM |
| `0xF000..0xFFFF` | nothing, with or without the upper area: a read returns the last byte on the data bus (after the operand of `LD A,(nn)` the high byte of the address, inside `LDIR` `0xB0`), a write is lost | upper area: upper ROM; else RAM |

The CPU reads a CG-ROM byte in the window with bit 7 = left dot, like the
PCG planes. The region `cgrom` (`emu_region_read`) holds the array the
display uses, with bit 0 = left dot, so a byte read through the window is
the bit-reversed region byte.

All of the above is **measured on the machine 2026-11-30** (a real
MZ-1500): the overlay is independent of the upper
area, only `0xE4` and `0xE6` cancel it, `0xE5` uses bits 1 and 0 only,
`0xF000..0xFFFF` is empty during an overlay, the CG-ROM repeats at
`0xE000` and has bit 7 = left dot. The extra wait of a PCG plane access
(5 T longer than text VRAM) is measured too. The emulator takes the "last
byte on the data bus" from the last memory read of the CPU; memory writes
and I/O cycles do not change it (on the machine they might - not measured).
`emulator://memory/map` and the regions list (`mapped`) follow the same
model.

For details see `devdoc/mz1500.md` in the repo.

## Key ROM entry points (MZ-800)

The low MONITOR ROM at `0x0000..0x0FFF` exposes a JP table at
`0x0000..0x004A`. The most useful entries:

| Address | Symbol | Category | What |
|---------|--------|----------|------|
| `0x0000` | `@COLD` | start | Cold start (jumps to IPL) |
| `0x0003` | `@GETL` | KBD | Read line from keyboard (blocking) |
| `0x0006` | `@LETNL` | CRT | CR + LF |
| `0x0012` | `@PRNTC` | CRT | Print char in A |
| `0x0015` | `@MSG` | CRT | Print string at DE (control codes executed) |
| `0x0018` | `@RST18` | CRT | Print string at DE (control codes shown) |
| `0x001B` | `@GETKY` | KBD | Current key (non-blocking) |
| `0x0021..0x002D` | `@WHEAD` / `@WDATA` / `@RHEAD` / `@RDATA` / `@VERIF` | CMT | Tape header / data I/O |
| `0x0030` | `@MELDY` | SND | Play melody from BASIC string |
| `0x0033` | `@TIMST` | RTC | Set time |
| `0x0038` | `@RST38` | INT | ISR entry (jumps to `0x1038`) |
| `0x003B` | `@TIMRD` | RTC | Read time |
| `0x003E` | `@BEEP` | SND | Short beep |

Internal CRT helpers (= not in the JP table, but stable across ROM
revisions):

| Address | Symbol | What |
|---------|--------|------|
| `0x0DDC` | `@?DPCT` | Dispatch DPCT control glyphs `0xC0..0xCD` (CLS, cursor, etc.) |
| `0x0DB5` | `@AVRAM` | Write A to VRAM at cursor + advance |
| `0x0BB9` | `@?ADCN` | Sharp MZ ASCII -> display code |
| `0x0BCE` | `@?DACN` | Display code -> Sharp MZ ASCII |
| `0x096C` | `@PRNTA` | Write through AVRAM + CSRH |

Full catalogue:
`mz800-knowledge/public/reference/agent/firmware/rom-deep/03-rom-api.md`.

## Interrupt vectors

The MZ-800 IRQ system has two **independent** paths wired-OR to the Z80
`/INT` pin:

1. **CTC2 OUT2** ANDed with PPI 8255 `PC2` (= software-maskable). The
   stock ROM uses CTC1 (HSYNC / 15600 reload) feeding CTC2 to produce
   a slow real-time-clock IRQ.
2. **Z80 PIO** in Mode 3 monitoring PA / PB input bits. The popular
   bits on PA:
   - PA4 = inverted CTC0 OUT0 (PCM timing). On the MZ-1500 PA4 is
     CTC0 OUT0 **without** the inversion (schematic of the MZ-1500,
     measured 2026-11-30): after counter 0 in mode 0 runs out, PA4 goes
     to 1 (BASIC MZ-5Z001 waits for this in `MUSIC`).
   - On the MZ-1500 PA5 is **CTC2 OUT2** without the inversion, not VBLN
     (measured 2026-11-30); VBLN is read at 8255 PC7 there. The
     MZ-1500 bit 0 of port `0xF0` does not open GATE0 of counter 0 (only
     bit 0 of a write to `0xE008` does; measured).
   - **PA5 = VBLN** (50 Hz vertical blanking) - the most-used IRQ
     source for games / demos.
   - PA0 = printer BUSY, PA1 = printer STA.

Standard ROM uses IM 1 with `RST38` -> `0x0038` -> `0x1038`. Advanced
apps may set IM 2 with a 256-byte vector table in RAM (the I register
holds the high byte) and use Z80 PIO IRQs.

NMI is not used by the stock platform.

For full IRQ pathway documentation see
`mz800-knowledge/public/reference/agent/firmware/interrupts.md`.

## Reading / writing memory via MCP

`emu_mem_read` and `emu_mem_write` use the **current** Z80 memory map.
This means:

- Reading `0x0000` returns ROM byte if low ROM is mapped, RAM otherwise.
- Reading `0xD000` returns text VRAM in MZ-700 / 700-compat with proper
  banking; in MZ-800 native mode it returns RAM (text VRAM is at
  `0x8000..0xBFFF` and has different layout).
- `emu_mem_write` checks every byte against the current map before it
  writes anything. Writable page kinds are `ram`, `vram_text`, `cgram`
  and `pcg_1`..`pcg_3`. If any byte falls on another kind (ROM, CG-ROM,
  MZ-800 graphic VRAM `vram_i` / `vram_ii`, mapped ports, prohibited or
  unmapped page), nothing is written and the call fails with
  `MEM_WRITE region check failed at 0xADDR (kind=N)`. `N` is the page
  kind as a number: `ram` 0, `rom_low` 1, `rom_high` 2, `cgrom` 3,
  `vram_i` 4, `vram_ii` 5, `vram_text` 6, `cgram` 7, `pcg_1`..`pcg_3`
  8..10, `mapped_ports` 11, `prohibited` 12, `unmapped` 13.
- The map can change between your read and your write: the program
  switches banking while it runs. Paused right after a reset (before
  the first instruction) the MZ-800 is in MZ-800 mode with the same map
  as after `OUT (0xE4)`: ROM `0x0000`, CG-ROM `0x1000`, VRAM
  `0x8000..0x9FFF`, ROM `0xE000`, RAM elsewhere; the ROM switches to
  MZ-700 mode and remaps memory in its first instructions. Shortly
  after start the MZ-800 ROM
  maps CG-ROM at `0x1000..0x1FFF` for a while to copy the character set
  to CG-RAM, so a write of a program to that range shortly after start
  can be refused. Pause, check `emulator://memory/map` (or read it with
  `emu_state_observe`), and retry after the mapping changed.

To read or write a specific physical memory irrespective of the current
banking, use `emu_regions_list` and `emu_region_read` /
`emu_region_write` (RAM, ROM, VRAM planes, MemExt banks, RAM disk, ...;
each region in the list says whether it is `writable`).
`emu_mem_write_force` skips the region check but still writes through
the current mapping.

To see the MZ-800 graphics memory as a picture, also in another display
mode than the machine uses, use `emu_vram_view_png`
(`emulator://docs/vram`).

## Related

- `emulator://memory/map` - live 16 x 4 KB banking snapshot.
- `emulator://memory/{addr_hex}/{length}` - template URI for a memory
  read.
- `emulator://memext/info` - memory expansion adapter (Luftner / PEHU).
- `emulator://platform/info` - architecture + mode (`native` /
  `compat700`) + clocks.
- `mz800-knowledge/public/reference/agent/hw/02-memory-map.md` and
  `03-banking.md` for authoritative HW reference.
