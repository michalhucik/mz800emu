# GDG State - video subsystem panel

A separate debug window that shows the current internal state of the
GDG chip (Sharp's custom video LSI). The GDG is the video signal
generator, it drives raster timing, the palette, the border, hardware
scrolling, and on the MZ-1500 also the PCG (Programmable Character
Generator).

The panel is strictly **observational** - it only reads and displays,
it never modifies the running emulation. You can leave it open all
the time.

| Panel | Shortcut | Available on |
|-------|----------|--------------|
| GDG State | Alt+Shift+V | MZ-700, MZ-800, MZ-1500 |

The window's contents differ by architecture - each platform has its
own set of specifics. The **Raster** section is shared and looks the
same on all three platforms.


## Activation and persistence

Open the panel via any of these:

- Menu **Debugger -> GDG State**.
- Keyboard shortcut **Alt+Shift+V** (V = Video).
- From DBG Workplace - the **Workplace -> GDG** submenu lets you
  enable the panel to open automatically together with the main
  debugger window. Off by default.

The window position is remembered between emulator runs. The window
has a fixed width and its height follows the content, so there is
nothing to resize and nothing to scroll. **Esc** closes the window.
State polling only runs while the window is open - a closed window
does not load the emulator.


## Common UI elements

- The **DMD band** at the top (MZ-800 and MZ-1500) is a card with the
  register value, one cell per bit with the bit name above it, and
  the decoded meaning on the right. A bit that is 1 is a filled cell,
  a bit that is 0 is an outline only.
- The remaining values are in sections with a caption. On the MZ-800
  and the MZ-1500 the sections are arranged in two columns.
- Values are shown in decimal or hex depending on what makes sense
  (registers in hex, counters in decimal).
- A value that changed after at least 0.5 s of quiet is drawn amber
  for 0.5 s (in the DMD band also the bit cells that changed); a value
  that changes more often stays without highlighting after the first
  blink. After the window is opened the quiet counts from that moment
  (what happened before is unknown), so a value that changes all the
  time does not blink then either. The values of the Raster section
  change all the time and are not highlighted.
- Hover a row name with the mouse for a tooltip; it shows the
  internal field name of the emulator and, for some rows,
  a description or the register abbreviation.
- Clicking a colour swatch in the palette opens a popup with the
  index and the RGB value.
- A click never modifies any value - the window is read-only.


## Sections on the MZ-800

The DMD band spans the whole width of the window. Below it there are
two columns: **RF / WF** and **HW scroll** on the left, **Palette**
and **Raster** on the right.

### DMD band

The DMD register as four bit cells named MZ700, SCRW640, HICOLOR and
VBANK. The **Mode** line on the right is the current graphics mode
decoded from the DMD register (bits D2-D0) and the MZ-700 compat flag
(bit D3).

| Value | Meaning |
|-------|---------|
| 320x200 4-color VBANK A | 320x200 graphics, 4 colours, VRAM bank A |
| 320x200 4-color VBANK B | 320x200 graphics, 4 colours, VRAM bank B |
| 320x200 16-color | 16-colour graphics (4-plane VRAM) |
| 320x200 16-color undoc | Undocumented combination HICOLOR + VBANK |
| 640x200 2-color VBANK A | 640x200 monochrome, VRAM bank A |
| 640x200 2-color VBANK B | 640x200 monochrome, VRAM bank B |
| 640x200 4-color | 640x200, 4 colours |
| 640x200 4-color undoc | Undocumented combination SCRW640 + HICOLOR + VBANK |
| MZ-700 compat (text 40x25) | MZ-700 compatibility text mode |

Below the Mode line the band carries the **CG-RAM** sentences.
CG-RAM (user-defined characters for MZ-700 text mode) lives in the
first 4 KB of VRAM plane I. The data itself is not shown here - that
belongs in the **Memory Map** window. The sentences only tell you
whether the MZ-700 compatibility mode is currently active.

### RF / WF

The state of the VRAM controller for Read Format (RF) and Write
Format (WF). It controls how the CPU accesses the 4-plane VRAM
organization in the 16-colour mode.

| Row | Meaning |
|-----|---------|
| WF plane | Mask of planes to write to, as four cells I / II / III / IV (filled = selected) |
| WF mode | Write operation (SINGLE / EXOR / OR / RESET / REPLACE / PSET) with its number |
| RF plane | Mask of planes to read from, as four cells |
| RF search | Mask used for the bit-pattern search, as four cells |
| VBANK (WF/RF) | The VRAM bank currently active for CPU access (A / B) |
| Write pending (WAIT) | `set` until the GDG has written the last CPU write from its buffer into the VRAM; until then the next CPU access to the VRAM waits (MZ-800 and MZ-700 mode). Otherwise `clear`. |

### HW scroll

Hardware vertical scrolling of the displayed area. The four values
are shown in hex; the tooltip of each row gives the register
abbreviation (SSA, SEA, SW, SOF).

| Row | Meaning |
|-----|---------|
| Enabled | Whether HW scroll is currently active (yes / no) |
| Scroll start | Scroll Start Address (SSA) |
| Scroll end | Scroll End Address (SEA) |
| Scroll width | Scroll Width (SW) |
| Scroll offset | Scroll Offset (SOF) |

### Palette

16 IGRB colour swatches in one row. They represent all 16
physical colours of the MZ-800 as you see them on screen with the
current colour scheme (Normal / Grayscale / Green).

The colours that are currently held in the registers PAL0 to PAL3
are framed and have the register number below the swatch (several
numbers when the same colour is in more registers). Hovering a swatch
shows its IGRB index; clicking a swatch opens a popup with the index
(0-15) and the RGB value.

| Row | Meaning |
|-----|---------|
| PAL0-3 | Values of the palette registers PAL0 to PAL3 - the IGRB colours used for palette codes 0 to 3 |
| PALGRP | Palette group - which four codes of the 16-colour mode go through PAL0 to PAL3 |
| Border | The colour of the border (the frame around the active area) according to the BOR register: the index 0-15 in decimal and hex and a small colour preview |

The Border row shows the current value of the register.


## Sections on the MZ-700

The MZ-700 GDG has no platform-specific registers worth showing
here - no palette (only 8 fixed IGRB colours per cell through the
attribute RAM), no HW scroll, no border port. The attribute RAM and
the character generator are not part of the GDG.

For the MZ-700, the window is narrower and shows only a short note
saying so and the shared **Raster** section.


## Sections on the MZ-1500

The DMD band spans the whole width of the window. Below it there are
two columns: **PCG bank mapping** and **PCG usage** on the left,
**Palette** and **Raster** on the right.

### DMD band

The DMD (Display Mode Descriptor) register as two bit cells named
PRIORITY and MODE. The lines on the right decode them:

| Line | Meaning |
|------|---------|
| Mode | MZ-700 compat (no PCG overlay) or MZ-1500 PCG overlay active |
| Layer priority | BPF (background -> PCG -> foreground) or BFP (background -> foreground -> PCG) |

In both cases PCG colour index 0 is transparent: the text underneath
(foreground or background of the attribute) stays visible.

### PCG bank mapping

The mapping of PCG banks into the CPU address space (D000-EFFF).
The PCG has three 8 KB banks; at any given moment only one of them
is visible to the CPU (through SPEC mapping). The GDG itself always
reads all three banks for rendering - the mapping only affects CPU
access.

| Row | Meaning |
|-----|---------|
| CPU view of D000-EFFF | What is currently mapped (PCG bank 1/2/3, CGROM, or VRAM/RAM) |
| SPEC id | Raw value of the SPEC field |
| PCG bank size | Size of one PCG bank (bytes, in hex) |
| PCG bank count | Number of PCG banks |

### PCG usage

The row **Cells with PCG overlay** is the number of character cells
that have the PCG overlay bit set in the attribute RAM. A useful
indicator of whether the application uses PCG at all. A note below
the row comments on the first and the last case.

- `0 / 1024` = the application uses only CGROM characters.
- `> 0 / 1024` with the PCG mode active = the PCG overlay is
  actually being used.
- `> 0 / 1024` in MZ-700 compat mode = the PCG bits in attributes
  are set, but the GDG ignores them (overlay turned off by the DMD
  bit).

### Palette

Eight colour swatches in a single row: the palette on port 0xF1,
entries 0 to 7. The palette maps the colour of every dot in the
picture - the foreground and the background of the text as well as
the PCG dots, also in the MZ-700 compat mode. The border is not
affected and stays black. Palette entry 0 still colours text with
colour 0; only PCG colour index 0 is transparent. After a reset the
emulator sets the palette to the identity (entry i = colour i); which
palette a real MZ-1500 has after a reset is not measured.

A swatch has the colour a dot with that palette entry has on the
screen. Hovering a swatch shows the entry, its colour (0 to 7) and the
IGRB code of the colour (colour 0 is black, colours 1 to 7 are the
bright IGRB colours 9 to 15). Clicking a swatch opens a popup with the
entry, the colour, the IGRB code and the RGB value. The
row **Palette entries** below the swatches lists the eight entries
as numbers (colours 0 to 7).


## Shared section - Raster

This section is the same on all three architectures (except for the
CKSW row, which only the MZ-800 has). It shows the
current raster state and the GDG tempo generator in one table. The
values are not highlighted when they change.

### Beam position and frame counter

| Row | Meaning |
|-----|---------|
| Scanline | Current beam row (0 to the full frame line count) |
| Tick in frame | Pixel clock ticks since the start of the current frame |
| Frames | Frames since the emulator started / snapshot load (frame counter; a machine reset does not restart it) |
| Line length | Length of the current line in pixel clock ticks (pxCLK) |
| CKSW | MZ-800 only: state of the CKSW (Superimpose) bit |

The **Line length** row is present on all three architectures. On
the MZ-800 it shows 16 ticks less when the CKSW bit has shortened
the line; this holds from the moment the chip samples the bit
(column 790) until the end of the line. The **CKSW** bit is written
by bit 7 of port 0xCF07 (MZ notation) and can be read in bit 2 of
the status register; the chip samples it once per line. The MZ-700
and the MZ-1500 have no CKSW row.

### Blanking and sync flags

| Row | Meaning |
|-----|---------|
| HBLN | Horizontal blanking - 1 = outside the visible part of the line |
| VBLN | Vertical blanking - 1 = outside the visible part of the frame |
| HSYNC | Current state of the horizontal sync signal |
| VSYNC | Current state of the vertical sync signal |

### Tempo signal

The GDG generates a slow "tempo" signal derived from the master
clock through a divider of 229. It is used as the source of the
periodic interrupt (typically 50 / 60 Hz depending on PAL / NTSC).

| Row | Meaning |
|-----|---------|
| Tempo | Current state of the tempo bit (0 / 1) |
| Tempo divider | Live counter of the divider, 0..228 |
| CTC0 divider | How many master GDG clock ticks equal one CTC0 tick (depends on the platform and PAL/NTSC) |


## Tips

### Tracking raster effects

If you are debugging a program that switches the palette or border
colour in the middle of a frame, watch the **Scanline** value in the
Raster section. Together with the **CTC State** panel (column CTC2)
it lets you quickly determine on which line the interrupt fires.

### Silent screen

If the emulator draws nothing at all, look at **Frames** and
**Scanline** in the GDG State window. If Frames does not grow,
the GDG is not running (typically a problem in the emulator thread).
If Scanline stays frozen at the same value, raster timing has
failed somewhere.

### MZ-1500 and PCG

If you see a black screen on the MZ-1500 where you expected PCG
graphics, check in the **PCG usage** section how many cells have the
PCG bit set. If it is `0 / 1024`, the application never produced any
PCG cells. If it is > 0 and you still see nothing, look in the **DMD
band** whether the MODE bit for PCG mode is enabled - without it
the GDG ignores the PCG overlay.


## Relation to other windows

| What you need | Where to find it |
|---------------|------------------|
| GDG internal state, palette, border, PCG | **GDG State** (this window) |
| Mapping of VRAM / ROM / RAM into the CPU address space | **Memory Map** |
| Raw data of VRAM, CGROM, PCG banks | **Memory Map** (regions) |
| All PCG characters in screen colors (MZ-1500) | **PCG Editor**, see [pcg-editor.md](pcg-editor.md) |
| Characters of the CG-RAM, CG-ROM and PCG-700, comparison with the CG-ROM | **Character Generator**, see [character-generator.md](character-generator.md) |
| Picture of the MZ-800 VRAM, modes, frames and planes, bytes of a pixel | **VRAM Viewer**, see [vram-viewer.md](vram-viewer.md) |
| Per-line timing measurement (frame analysis) | **Measuring GDG** (different window, different purpose) |
| Periodic interrupt derived from the GDG tempo signal | **CTC State** (channel CTC2) |
