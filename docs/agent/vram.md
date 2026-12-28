---
title: MZ-800 graphics memory as a picture (VRAM view)
description: MZ-800 only - emu_vram_view_png draws the VRAM planes as a PNG without the emulator window - the screen as the machine shows it or in another display mode (DMD 0 to 15), without the HW scroll, with a custom / identity / BASIC / gray palette, only chosen planes, both frames A and B, the four planes as 1-bit pictures, or the raw bytes of one plane; how a PNG dot maps to a plane, offset, bit and CPU address in every mode; when to use the screenshot tools instead; recipes (hidden frame, double buffering, wrong palette, reading and writing the planes).
---
# MZ-800 graphics memory as a picture

`emu_vram_view_png` draws the contents of the MZ-800 graphics memory. It
is read-only, works without the emulator window (`--headless`,
`--mcp-pipe`) and does not depend on the VRAM Viewer window of the
debugger, which shows the same views (drawing and the `.mzvram` picture
files of that window have no MCP tool). On the MZ-700 and MZ-1500 it fails
with `VRAM view tools are not available on this platform (MZ-800 only)`
before any check of the arguments.

## This tool or a screenshot?

| You want | Use |
|----------|-----|
| what the user sees, with the border, raster effects and changes in the middle of a frame | the screenshot tools (`emulator://docs/screenshot_workflow`) |
| the frame the program is drawing but not showing | `mode` = the other frame, or `view="frames"` |
| the memory as another display mode, before the program switches to it | `mode` |
| what is in one plane | `view="planes"`, `plane_mask`, `view="raw"` |
| a picture that the palette hides (all entries black) | `palette="identity"` or `"gray"` |

The picture is a **steady state** of one moment: the whole picture is
drawn with the registers of that moment. A program that changes the
palette, mode or scroll during the frame looks different on the screen.
Planes and registers are read together: at a frame boundary while the
emulator runs, at once while it is paused. A frame boundary is not the
end of drawing: a running program can be caught half way.

## Arguments

| Argument | Values | Meaning |
|----------|--------|---------|
| `view` | `screen` (default), `frames`, `planes`, `raw` | see Views |
| `mode` | 0 to 15 | DMD instead of the register of the machine (`screen`, `frames`) |
| `scroll` | `machine` (default), `off` | HW scroll registers (`screen`, `frames`) |
| `plane_mask` | 0 to 15 (default 15) | drawn planes, bit 0 = I to bit 3 = IV; the others count as 0 bits (`screen`, `frames`, modes 0 to 7) |
| `palette` | `machine` (default), `custom`, `identity`, `basic`, `gray` | see Palette (`screen`, `frames`, modes 0 to 7) |
| `plt` | 4 numbers 0 to 15 | PLT0 to PLT3 of the custom palette; without it the registers of the machine |
| `palgrp` | 0 to 3 | palette group of the custom palette; without it as the machine |
| `raw_plane` | 0 to 3 (default 0) | plane of `raw`: 0 = I, 1 = II, 2 = III, 3 = IV (the `sub_id` of the region) |
| `raw_width` | 8 to 128 (default 40) | bytes per row of `raw` |
| `scale` | 1 to 4 (default 1) | zoom of the PNG |
| `path` | file on the server host | writes the PNG there instead of returning `data_b64` |
| `want_data` | `false` | no `data_b64`: only the size and `image_sha256` |

`plt` or `palgrp` without `palette="custom"` is an error. An argument
that the view does not use is ignored; an ignored `palette` adds a
`warning`.

## Views

- **`screen`** - the picture of the display mode, 640 x 400 at `scale` 1:
  a dot of a 320 x 200 mode takes 2 x 2 PNG pixels, a dot of a 640 x 200
  mode 1 x 2.
- **`frames`** - for modes 0, 1, 4 and 5 frame A at the top and frame B
  below (from PNG line 408), 640 x 808; other modes have one picture (`warning`).
- **`planes`** - the four planes in a 2 x 2 table (I, II / III, IV), each
  as 320 x 200 with 40 bytes per row, a set bit white; 648 x 408. No HW
  scroll.
- **`raw`** - all 8192 bytes of one plane, `raw_width` bytes per row,
  including the 192 bytes behind the picture. No HW scroll. Pixels behind
  the last byte are transparent, as are the gaps between tiles.

## Display modes

| DMD | Mode | Planes and pixel code |
|-----|------|-----------------------|
| 0 | 320 x 200, 4 colours, frame A | I = bit 0, II = bit 1 |
| 1 | 320 x 200, 4 colours, frame B | III = bit 0, IV = bit 1 |
| 2 | 320 x 200, 16 colours | I, II, III, IV = bits 0 to 3 |
| 3 | undocumented variant of 2 | as 2, codes of the palette group collapse to one entry |
| 4 | 640 x 200, 2 colours, frame A | even bytes I, odd bytes II |
| 5 | 640 x 200, 2 colours, frame B | even bytes III, odd bytes IV |
| 6 | 640 x 200, 4 colours | even bytes I = bit 0 and III = bit 1, odd bytes II and IV |
| 7 | undocumented variant of 6 | even bytes III, odd bytes IV, codes 0 and 3 only |
| 8 to 15 | MZ-700 text 40 x 25 | characters and attributes in plane I |

In modes 0x0C to 0x0F the machine draws the cells differently; the picture
shows the characters as in mode 8 and adds a `warning`. MZ-700 text does
not use the HW scroll here.

Bit 0 of a byte is the **leftmost** dot. Without the HW scroll:

- 320 x 200: `offset = y * 40 + x // 8`, `bit = x % 8`, CPU address
  `0x8000 + offset`.
- 640 x 200: `column = x // 8`, `offset = y * 40 + column // 2`,
  `bit = x % 8`, the plane by `column % 2`, CPU address
  `0x8000 + y * 80 + column`.

Without the VRAM extension MZ-1R25 (`machine.vram_extension` false) planes
III and IV do not exist and read as 0xFF; a view that needs them adds a
`warning`.

## Palette

- `machine` - PLT0 to PLT3 and PALGRP as set now. While the machine is in
  the MZ-700 mode they are not what a graphics program would set
  (`warning`).
- `custom` - your `plt` and `palgrp`; nothing is written to the machine.
  To set the machine write port 0xF0: `entry << 4 | colour`, and
  `0x40 | group` for PALGRP.
- `identity` - the colour is the pixel code itself; the best choice for
  reading codes from the picture.
- `basic` - the default palette of BASIC 1Z-016: 0, 1, 2, 15 with four
  colours, 0 and 15 with two colours, colour = code with 16 colours.
- `gray` - shades of gray from code 0 (black) to the highest code (white).

In the 16-colour mode only codes `palgrp * 4` to `palgrp * 4 + 3` go
through PLT0 to PLT3; the other codes are colours directly. The RGB values
(except `gray`) are those of the colour scheme of the display, the same as
in a screenshot, so `image_sha256` changes with the colour scheme too. A
PNG saved from the VRAM Viewer window always has the Normal scheme.

## Answer

| Field | Meaning |
|-------|---------|
| `format`, `width`, `height`, `byte_size`, `image_sha256`, `data_b64` or `path` | the picture; the hash is of the RGBA pixels, not of the PNG file |
| `view`, `scale` | as used |
| `dmd`, `mode_name`, `mode_from_machine`, `scroll` | `screen` and `frames` |
| `palette` | `source`, `plt`, `palgrp` used (`screen`, `frames`, modes 0 to 7) |
| `raw_plane`, `raw_width` | `raw` |
| `planes_used` | mask of the planes the picture was drawn from |
| `tiles` | parts of the picture: `x`, `y` (PNG pixels), `dots_w`, `dots_h` (size in dots of the mode), `dot_w`, `dot_h` (PNG pixels per dot), and `dmd` + `mode_name` or `plane` + `plane_name` |
| `machine` | registers of the machine: `dmd`, `mode_name`, `plt`, `palgrp`, `border`, `scroll_enabled`, `vram_extension` |
| `running`, `frame` | the moment of the reading |
| `warning` | texts separated by `; ` |

A PNG pixel to a dot: `dot_x = (px - tile.x) // tile.dot_w`,
`dot_y = (py - tile.y) // tile.dot_h`.

## Recipes

**Is the program drawing into the hidden frame?**

```
emu_pause()
emu_vram_view_png(view="frames", path="C:/tmp/frames.png")
```

**The screen is black - data or palette?** Compare `machine.plt` with the
picture of `emu_vram_view_png(palette="identity")`. A visible picture means
that the data are there and the palette hides them.

**Did a routine change the picture?** Call with `want_data=false` before
and after and compare `image_sha256`; use `scroll="off"` and
`palette="identity"` so that a change of the scroll or palette does not
count.

**Try a palette, then set it**

```
emu_vram_view_png(palette="custom", plt=[0, 4, 6, 15])
emu_io_write(port=0xF0, value=0x14)    # PLT1 = 4
```

**Bytes of a plane** - `emu_regions_list` has the regions
`vram_phys_plane` with `sub_id` 0 to 3; `emu_region_read` and
`emu_region_write` work with them directly, regardless of the banking and
of the WF and RF registers. A picture of a paused machine shows such a
write at once; the screen of the emulator and screenshots may keep the old
picture, even after more frames, until something redraws it (a write by the
program, or a change of the mode or palette). A CPU write to 0x8000 goes through WF (`emulator://periph/gdg`,
object `vramctrl`).

## What it does not do

- Border, raster effects, changes in the middle of a frame.
- Writing (use `emu_region_write` and `emu_io_write`).
- Control of the VRAM Viewer window.
- The MZ-1500 PCG (`emulator://docs/pcg`) and character generators
  (`emulator://docs/cg`).
