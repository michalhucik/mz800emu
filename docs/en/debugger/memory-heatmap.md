# Memory Heatmap - user manual

Memory Heatmap (internal module name: **CDL** = Code/Data Logger) is a
debugger tool that during emulation aggregates access statistics for every
memory cell (and every I/O port) and visualizes them as a grid with a
color-coded scale. It serves to understand where a program reads data,
writes variables, executes code, and optionally to separate code from data
(classic CDL for disassembler workflow).

This window is standalone, dockable, and may be open simultaneously with
the running emulator and with the main debugger.

> Architectures: MZ-800, MZ-1500 and MZ-700; each machine has its own list
> of regions (see Region list below).

## Opening the window

- **Main emulator menu** -> `Debugger` -> `Memory Heatmap`
- **Debug window menu** -> `Debugger Settings` -> `CDL` -> `Show heatmap window`
- **Disassembler window** -> `View` -> `Heatmap...`

All paths open the same window. Visibility state is per-session (default
closed); position/size/dock state is remembered automatically by ImGui via
`imgui.ini`. **Esc** closes the window (not while a menu, a drop-down list
or a dialog is open; then Esc closes only that).

## Three recording modes (Off / With Window / Always)

CDL recording is expensive (per-access counter increment) and leaving it
on in the emulator hot path would make no sense. The three modes:

- **Off** (default) - no recording at all, no overhead. The hot path is
  bit-identical with the vanilla emulator (callback swap).
- **With Window** - recording happens only while the main debug window is
  open (not this Memory Heatmap window). Useful for short analysis runs.
- **Always** - recording runs continuously regardless of the debug window
  state. Useful for automated test runs with `--cdl-save-on-exit`.

Changing the mode triggers a CPU callback swap. The mode is chosen in the
toolbar; the light before it is green while the counters are being filled.
The status line at the bottom says the same in words: `Recording always`,
`Recording while the Debugger window is open`, `Not recording: the
Debugger window is closed` or `Not recording`.

## Four access types (R / W / X / S)

Each cell holds four 32-bit counters:

| Symbol | Meaning |
|--------|---------|
| **R** | data read - regular LOAD instructions outside the M1 fetch |
| **W** | write - any write (LD, PUSH, OUT) outside the stack regions |
| **X** | execute - byte fetched as part of an instruction (M1 or its operands) |
| **S** | stack write - a write into an active stack region (instead of W; stays 0 without stack regions) |

Classic FCEUX-style CDL flags can be derived from this: flag = (counter > 0).

## Window layout

```
+------------------------------------------------------------------------+
| File  View                                                             |
| (o) [Off|With Window|Always] [RGB][R][W][X][S] [Linear|Log]            |
|     Threshold [0 - +]                                      Zoom [2x v] |
+-------------+--------------------------------------+-------------------+
| REGION      |                                      | SELECTED CELL     |
| Bus    2140 |                                      | Address  0x1234   |
| RAM    1980 |         H E A T M A P   G R I D      | ...               |
| ROM lower 0 |                                      | REGION STATISTICS |
| ...         |                                      | SOURCE            |
|             |                                      | [Reset Region...] |
+-------------+--------------------------------------+-------------------+
| (o) Not recording                65536 cells   max R 0  W 0  X 0  S 0  |
+------------------------------------------------------------------------+
```

### Menu File

| Item | Effect |
|------|--------|
| **Export...** | opens a file dialog; writes the meta file and one `.cdl` file per region (see Export) |
| **Import...** | opens a file dialog; loads a CDL export for viewing (see Import) |
| **Export on Exit** | check item: export automatically when the emulator closes |
| **Add Imported to Live** | adds the imported counters to the live ones (each counter saturates at UINT32_MAX); only with imported data |
| **Subtract Imported from Live...** | subtracts the imported counters from the live ones (each counter stops at 0); asks first; only with imported data |
| **Drop Imported Data...** | frees the imported data and shows the live data again; asks first; only with imported data |
| **Reset All Counters...** | clears the live counters of all regions; asks first |

### Menu View

| Item | Effect |
|------|--------|
| **Side Panel** | check item: shows or hides the side panel on the right |
| **Regions** | submenu: `Show All`, `Hide All`, `Groups` (Only Bus and RAM, Only ROM, Only VRAM (all), Only VRAM 320 modes, Only VRAM 640 modes, Only PCG (MZ-1500), Only I/O, Only Memext; a group the machine does not have is disabled) and a check item for every region; checking a region keeps the menu open |
| **Channel Colors** | submenu: the colors of R, W, X and S in the RGB channel (a click on the color opens a color picker) and `Reset to Defaults`; the item names (`R - data read`, `W - write`, `X - execute`, `S - stack write`) are also the legend of the colors |
| **Show S** | check item: S counts in the RGB channel and in the threshold test, and the S channel can be chosen; switching it off while the S channel is chosen returns to RGB |

### Toolbar

| Element | Effect |
|---------|--------|
| light | green = the counters are being filled now, hollow = not recording |
| **Off / With Window / Always** | recording mode (see above) |
| **RGB / R / W / X / S** | color channel (exactly one is on; S is disabled while View > Show S is off) |
| **Linear / Log** | scale of the cell brightness |
| **Threshold** | cells whose largest counter is below the value stay black; `-` and `+` step by 1, with Ctrl by 10 |
| **Zoom** | cell size in pixels (1x to 32x) |

### Region list

The list on the left shows the regions chosen in View > Regions, with a
readable name and on the right the number of cells with at least one
access. The technical region name (the name used in the export files) is
in the tooltip of the row. A click on a row shows that region. The count of
the shown region is current every frame, the counts of the other regions
are refreshed four times a second.

If all regions are hidden, the window says `All regions are hidden` and
offers a `Show All Regions` button.

#### MZ-800 (23 regions)

| Name in the list | Technical name | Content |
|------------------|----------------|---------|
| Bus | `bus` | logical CPU address 0000-FFFF (64 KB) |
| RAM | `ram` | main DRAM 64 KB |
| ROM lower | `rom-lower` | monitor ROM 0000-0FFF (4 KB) |
| CG-ROM | `rom-cg` | CG-ROM 1000-1FFF (4 KB) |
| ROM upper | `rom-upper` | monitor ROM E000-FFFF (8 KB) |
| VRAM | `vram` | physical VRAM 32 KB (4 banks x 8 KB) |
| MZ-700 CG-RAM | `vram700-cg` | MZ-700 mode CG-RAM C000-CFFF (4 KB) |
| MZ-700 VRAM | `vram700` | MZ-700 mode text+attr D000-DFFF (4 KB) |
| 320x200x16 plane I to IV | `vram800-320x200_16-{I,II,III,IV}` | 320x200x16 hicolor, 4 planes (8 KB each) |
| 320x200x4 A plane I, II, 320x200x4 B plane I, II | `vram800-320x200_4{A,B}-{I,II}` | 320x200x4, bank A/B, 2 planes (8 KB each) |
| 640x200x4 plane I, II | `vram800-640x200_4-{I,II}` | 640x200x4, 2 planes (16 KB each) |
| 640x200x2 A, B | `vram800-640x200_2{A,B}` | 640x200x2, bank A/B (16 KB each) |
| I/O ports | `iorq-8bit` | 8-bit I/O ports 00-FF (256 cells) |
| GDG I/O | `iorq-gdg` | 16-bit GDG sub-functions (256 cells, placeholder) |
| Memext | `memext` | Memext RAM 512 KB |

VRAM has two views: **physical** (`VRAM`) reflects the state of the 4
hardware banks according to the WE bitmask during the write; **logical
mode-specific** (`320x200x16 plane I` etc.) tracks which logical plane in
the active graphics mode was written (driven by the GDG WF/RF registers).
The same write therefore typically increments a cell in both views.

#### MZ-1500 (10 regions)

Bus, RAM, ROM (16 KB), CG-ROM, VRAM (4 KB), PCG bank 1, PCG bank 2,
PCG bank 3, I/O ports, Memext (technical names `bus`, `ram`, `rom`,
`cgrom`, `vram`, `pcg-1`, `pcg-2`, `pcg-3`, `iorq-8bit`, `memext`).

#### MZ-700 (7 regions)

Bus, RAM, ROM, CG-ROM, VRAM, I/O ports, Memext (technical names `bus`,
`ram`, `rom`, `cgrom`, `vram`, `iorq-8bit`, `memext`).

### Heatmap grid

The grid adapts in size to the region:

| Region size | Layout |
|-------------|--------|
| 512 KB (Memext) | 512 x 1024 |
| 64 KB (Bus, RAM) | 256 x 256 |
| 32 KB (VRAM MZ-800) | 256 x 128 |
| 16 KB (640x200 plane, MZ-1500 ROM) | 256 x 64 |
| 8 KB (320x200 plane, PCG bank, ROM upper) | 128 x 64 |
| 4 KB (MZ-700 VRAM, CG-ROM, ROM lower, VRAM MZ-1500) | 64 x 64 |
| 256 cells (I/O) | 16 x 16 |

The on-screen size of a single cell is controlled by Zoom (1x = 1 px per
cell, 8x = 8 px). For large regions the grid scrolls
horizontally/vertically. **Ctrl + mouse wheel** over the grid changes the
zoom (the grid does not scroll then).

A region without any access shows a sentence instead of a black grid:
`Recording is off` (with a hint to choose With Window or Always), `Not
recording` (With Window while the Debugger window is closed), `No accesses
recorded yet` (recording runs, the region was not touched yet) or `No
accesses in the imported data`.

#### Color channel (RGB / R / W / X / S)

- **RGB** (default) - all counters mixed additively in their colors:
  R blue, W red, X green, S cyan (View > Channel Colors changes them).
  Mixed colors indicate the combination of access types (e.g. yellow =
  W + X with the default colors).
- **R / W / X / S** - a single counter in grayscale (the higher the
  counter, the lighter the gray).

Each counter is normalized against its own maximum within the region
(independently), so a weak W counter can be just as visible as a strong R
counter.

#### Scale

- **Linear** - `intensity = count / max_in_region`
- **Log** - `intensity = log(count+1) / log(max+1)` (default).
  Logarithmic scaling helps to see detail in areas with a wide spread
  (rarely accessed cells next to frequently accessed ones).

#### Threshold

Cells where `max(R, W, X, S) < threshold` are not displayed (stay black);
S counts only with View > Show S on. Useful for filtering out noise (e.g.
threshold = 5 hides cells with fewer than 5 accesses of each kind across
the whole run).

#### Hover and click

- **Hover over a cell** - tooltip shows region, offset (hex + dec) and
  R, W, X, S
- **Left click** - selects the cell (white and amber frame); details
  appear in the side panel

### Side panel (right side)

The panel width can be changed by dragging its left edge; the width is
remembered.

#### Selected cell

Detail of the selected cell:
- **Address** - CPU address (only for the Bus region; other regions show
  `-`, their offset is the place in their own memory)
- **Region**, **Offset** (hex + dec)
- **R / W / X / S** - counter values + percentage of the region maximum

#### Region statistics

- **Active cells** - how many cells have at least one access, out of the
  total
- **R / W / X / S** - the sum of the counter across the entire region and
  its largest value in one cell

#### Source: Live / Imported

- **Live** (default) - displays current data from the running recording
- **Imported** (disabled until an import was performed) - displays the
  data loaded from disk; the description of the import (number of regions,
  machine, date) is under the switch

The switch does not modify recording - it only switches what is rendered.

#### Reset Region...

Clears the live counters of the shown region only (asks first). Disabled
while the imported data is shown (imported data is a snapshot, it is not
modified).

### Status line

On the left the recording state (with the same light as in the toolbar);
for a few seconds after an export or import its result instead. On the
right the number of cells of the region and the largest R, W, X and S
counters (with `Imported data` before them while the imported data is
shown).

## Export

File > `Export...` opens a file dialog with the name of the meta file
(default `cdl-export.json` in the folder `cdl-export`). The chosen name
without `.json` becomes the prefix of the region files:

```
<dir>/
    cdl-export.json                 # format_version, mzarch, region list
    cdl-export_bus.cdl              # raw 16-byte cells (R, W, X, S uint32 LE)
    cdl-export_ram.cdl
    cdl-export_rom-lower.cdl
    ...
    cdl-export_iorq-8bit.cdl
    cdl-export_iorq-gdg.cdl
    cdl-export_memext.cdl
```

Each per-region file is raw binary: `size_cells * 16 bytes`, where the 16
bytes per cell = `r:uint32 LE, w:uint32 LE, x:uint32 LE, s:uint32 LE`.

Existing files are overwritten (the dialog asks before overwriting the
meta file). If the folder does not exist, it is created. A successful
export is reported in the status line (`Exported to ...`), an error in the
`Export Failed` dialog.

The meta file looks like this:

```json
{
  "format_version": 2,
  "format": "memory-heatmap",
  "mzarch": 800,
  "file_prefix": "cdl-export",
  "cell_size_bytes": 16,
  "cell_layout": "r:uint32_le, w:uint32_le, x:uint32_le, s:uint32_le",
  "regions": [
    { "name": "bus", "file": "cdl-export_bus.cdl", "size_cells": 65536, "size_bytes": 1048576 },
    ...
  ]
}
```

The folder and the name chosen last are used by the next export and by
Export on Exit. Details: [cdl_format.md](formats/cdl_format.md).

### Export on Exit

If the item is checked, on emulator shutdown (graceful, via window-close)
export is automatically invoked with the folder and name chosen last
(defaults: folder `cdl-export`, name `cdl-export`).

## Import

File > `Import...` opens a file dialog. Pick the meta file (`.json`) of a
previously exported CDL dump; the region files are looked for in the same
folder.

Loading:
1. Validates the meta file - it must contain `"format_version": 2`,
   `"mzarch": <current machine>` and `"cell_size_bytes": 16`
2. For every region listed in the meta file that the current machine has,
   loads the region file into memory
3. Missing region files are tolerated (left zeroed); the result then says
   how many files are missing (amber in the status line)
4. On success the Source switch in the side panel is switched to
   **Imported**

An import that loads nothing ends with the `Import Failed` dialog and the
reason.

Import allocates a parallel buffer (~13.5 MB for MZ-800, ~11 MB for MZ-1500
and MZ-700). The buffer lives until File > `Drop Imported Data...` or until
the emulator exits.

Import does not change the live recording, which keeps running. To compare
live vs imported data, toggle the Source switch; File > `Add Imported to
Live` and `Subtract Imported from Live...` combine them.

## CLI options

CDL can be controlled from the command line for automated runs:

```
mz800emu --cdl-mode <off|window|always>     # start with the given mode
         --cdl-dir <dirpath>                # target export directory
         --cdl-name <basename>              # export basename (without .json)
         --cdl-save-on-exit <on|off>        # export on shutdown
```

Example: run an MZF program and, when finished (window closed), write CDL:

```
mz800emu --run-mzf game.mzf \
         --cdl-mode always \
         --cdl-dir ./game-cdl/ \
         --cdl-save-on-exit on
```

The export on exit is written only when the counters hold at least one
access. A run that recorded nothing therefore does not overwrite the export
of an earlier run with zeros; it prints that the export was skipped. The
manual `Export...` always writes the counters.

CLI overrides take precedence over values in `mz800emu.ini` (they are
applied after `cfgmodule_propagate`).

## Persistence (mz800emu.ini)

Section `[DEBUGGER]` in `mz800emu.ini`:

| Key | Type | Default | Description |
|-----|------|---------|-------------|
| `cdl_mode` | KEYWORD | `OFF` | OFF / WITH_WINDOW / ALWAYS |
| `cdl_export_on_exit` | BOOL | 1 | Auto-export on shutdown (only when something was recorded) |
| `cdl_export_dir` | TEXT | `cdl-export` | Export target directory |
| `cdl_export_name` | TEXT | `cdl-export` | Export basename |
| `mhwindow_color_mode` | KEYWORD | `RGB` | RGB / R / W / X / S |
| `mhwindow_log_scale` | BOOL | 1 | Log normalization |
| `mhwindow_threshold` | UNSIGNED | 0 | Hide cells below threshold |
| `mhwindow_zoom` | UNSIGNED | 2 | 1, 2, 4, 8, 16, 32 |
| `mhwindow_side_panel_visible` | BOOL | 1 | Side panel shown |
| `mhwindow_selected_region_idx` | UNSIGNED | 0 | Shown region (index) |
| `mhwindow_region_visibility_mask` | UNSIGNED | all | Regions in the list (bit per region) |
| `mhwindow_color_r_rgba` ... `mhwindow_color_s_rgba` | UNSIGNED | blue, red, green, cyan | Channel colors |
| `mhwindow_show_s_category` | BOOL | 1 | View > Show S |

The window's visibility itself is **not persisted** - after startup it is
always closed and the user opens it from the menu. Position / size / dock
state and the side panel width are managed automatically by ImGui via
`imgui.ini` (its own file).

## Tips and typical workflows

### Disassembly: separate code from data

1. Mode `Always`, channel `RGB`, scale `Log`
2. Run the program, play it long enough, visit all screens / menus
3. File > `Export...` -> CDL directory
4. An external disassembler renders instructions only where X > 0; the
   remaining bytes are data

### Find frequently read data (= constants, tables)

1. Channel `R`, scale `Log`, Threshold `100`
2. Filtering hides cells with fewer than 100 R; the remaining ones are
   hot data

### Find self-modifying code

1. Channel `RGB` with the default colors
2. Look for cells that are both red (W > 0) **and** green (X > 0):
   yellow cells = byte that was written and later executed = self-mod

### Track the write pattern into VRAM

1. Select the `VRAM` region (physical 32 KB)
2. Channel `W`
3. You can see where the program writes pixels. For per-mode detail
   switch to `320x200x16 plane I` etc.

## Performance

The grid draws only the cells in the visible part of the window, so a
large region (Memext, 524 288 cells) costs about as much as the part that
is visible. The statistics of the shown region (maximum, sums, active
cells) still go through all its cells every frame. If the UI feels laggy:

- Lower the zoom (1x shows the most cells at once)
- Apply a threshold (hidden cells = no render calls)
- Close the window when you are not using it (with Mode = With Window this
  does not stop recording; the Debugger window decides)

## Related documents

- [cdl_format.md](formats/cdl_format.md) - detailed description of the CDL format
- [stack-window.md](stack-window.md) - stack regions and the S counter
