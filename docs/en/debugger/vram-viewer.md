# VRAM Viewer - viewer of the MZ-800 graphics memory

The **VRAM Viewer** window shows the contents of the graphics memory
(VRAM) of the **MZ-800** as a picture: the way the machine shows it, in
another display mode, both frames at once, the individual planes, or the
raw bytes of a plane. For every pixel it tells which bytes and bits it
comes from and at which address the CPU finds them.

Viewing **does not change** the machine. A change of the mode, palette,
scroll or planes in the window applies to the view. Only three things
write to the machine: the **Write** button of the palette strip (palette
and border), **Load** in the toolbar (planes from a file) and **Write to
machine...** of an open picture.

The window can also **draw**, but only into a picture: a copy of what the
machine shows, or a picture from a `.mzvram` or PNG file, see
[Picture and drawing](#picture-and-drawing).

The window is in the MZ-800 emulator. Characters and the PCG are shown by
the [Character Generator](character-generator.md) and the
[PCG Editor](pcg-editor.md).

## Opening

- Menu **Debugger -> Chips -> VRAM Viewer**.
- Keyboard shortcut **Alt+Shift+K**.

## Views

| View | What it shows |
|------|---------------|
| **Screen** | The whole 320x200 or 640x200 area in palette colors, with the HW scroll |
| **Frames A, B** | Frame A at the top and frame B at the bottom (DMD modes 00h, 01h, 04h and 05h) |
| **Planes** | Planes I and II at the top, III and IV at the bottom, black and white; bit 1 is white |
| **Raw** | One whole plane (8 KB) with a selectable row width, including the bytes past the end of the picture |

Screen and Frames draw the whole VRAM at once according to the
**current** registers. Effects a program creates by changing registers in
the middle of the picture (more colors, a split screen, the border) are
not in the window; the emulator picture shows them.

In MZ-700 mode (DMD 08h) Screen draws the text from the characters and
attributes in the VRAM. In the undocumented modes 0Ch to 0Fh the machine
draws the cells differently; the window shows the characters only and
says so.

## Toolbar

| Control | Meaning |
|---------|---------|
| **Follow machine** | Screen and Frames only. On = the mode, palette, scroll and planes of the machine. Switching it off keeps the current mode even when the program changes it; switching it on cancels all your own settings |
| **Load**, **Save** (icons) | Open a picture or load planes into the machine; save the picture or the planes, see [Files](#files) |
| **Edit** (pencil icon) | Opens a copy of the picture shown and starts drawing, see [Picture and drawing](#picture-and-drawing). Graphics modes only |
| **Events** (list icon) | Opens the [Events](event-viewer.md) window: at which raster line the program wrote the palette, mode, border and scroll |
| **Freeze** (`F`) | Freezes the view, the emulation keeps running. The picture has an amber frame |
| **Mode** | The mode of the machine, or one of the DMD modes 0x00 to 0x08 |
| **Palette** | The palette of the view, see [Palette](#palette) |
| **Scroll** | The HW scroll of the machine, or off (VRAM from offset 0) |
| **Planes** | The planes the picture is composed of; a plane that is off reads as 0. Planes the mode does not use are dimmed |
| **Plane**, **Bytes per row** | Raw only: the plane and the row width, 8 to 128 bytes |
| **Zoom** | Fit = the largest whole zoom that shows the whole picture (also 1.5x, 2.5x... for a picture 320 pixels wide), or 1x to 8x. When the picture does not fit even at 1x, Fit shows it at half size (0.5x) or smaller |
| **Grid** | A grid of 8 x 8 pixels, or single pixels too (from a pixel size of 4 screen pixels) |

The mode, the choice of the palette, the scroll and the planes are not
saved, the window always opens following the machine. The view, zoom,
grid, the Raw options and the colors of the custom palette are
remembered.

Amber lines across the picture are the limits of the HW scroll window
(SSA and SEA).

While the emulation is paused, a **green line** with a dot in the Screen
view shows where the machine is drawing. The **Beam** row of the Machine
state card gives the same place in numbers: row 0 to 199 and dot 0 to 639
of the 640x200 picture. When the beam is in the border or in the blanking,
there is no line and the row says **outside the picture**.

## Palette

**Palette** in the toolbar chooses the colors of the Screen and Frames
views:

| Choice | Colors |
|--------|--------|
| **as the machine** | The registers PLT0 to PLT3 and PALGRP of the machine |
| **Custom** | The window's own palette |
| **Identity** | IGRB color = code of the pixel; shows the VRAM contents regardless of the palette |
| **BASIC** | The default palette of BASIC 1Z-016: 0, 1, 2, 15 with four colors, 0 and 15 with two colors, color = code with 16 colors |
| **Gray by code** | Shades of gray from black (code 0) to white (the highest code) |

The strip below the picture shows the palette entries. Next to each
swatch there is the code of the pixel the entry gives the color to (top)
and the IGRB color (bottom). Entries the mode does not use are dimmed:
two-color modes use PLT0 and PLT1 (mode 07h uses PLT0 and PLT3).

- **Click a swatch** to choose from 16 colors. Only choosing a color
  switches to the Custom palette; it starts from the colors that were
  shown and replaces the previous custom palette. `Esc` closes the choice
  without a change.
- **PALGRP** - the four codes of the 320x200 16-color mode that go through
  PLT0 to PLT3. The color of the other codes is their number.
- **Border** - the color around the picture. The view does not draw it,
  the chosen color takes effect with the Write button.
- **Read** - copies the palette of the machine to Custom.
- **Write** - writes the values marked with an **amber dot** to the
  machine, that is those that differ from it. They go to the ports 0F0h
  and 06CFh as if the program wrote them: the event log and the
  breakpoints on a palette or border change see them, and a running
  program may overwrite them at once. There is no undo. The Identity and
  BASIC palettes can be written too, shades of gray cannot.

The differences, Read and Write use the current state of the machine even
when the view is frozen.

When the machine is in MZ-700 mode, the palette cannot be written:
leaving that mode overwrites the palette registers. The border can be
written. A machine in the past of the step-back history
refuses the write, and so does a replay recording paused in the middle of
a frame; the status line tells the reason.

## Pixel

The **Pixel** card describes the pixel under the mouse, otherwise the
selected one. Without a pixel it shows dashes.

- **Position** - coordinates in the view (within the plane in Planes and
  Raw).
- **Code** - the color number made of the plane bits, and the palette
  entry PLT0 to PLT3 when the palette gives the color.
- **Color** - the resulting IGRB color (0x0 to 0xF).
- Table of bytes: plane, offset in the plane, CPU address, value and bit.
  Bit 0 is the leftmost pixel of the byte.

The **CPU** column is the address where the byte is accessible in the mode
the window shows, with the VRAM mapped in and with the selected scroll.
Which of the planes the CPU really reads or writes at that address is
given by the RF and WF formats, see the **CPU write** and **CPU read** rows
of the Machine state card (the letter in parentheses is the frame, a dash
means no plane). In the
Planes and Raw views the address depends on the mode, so there is a dash.

In MZ-700 text a pixel has a cell (column, row) instead of the code, and
the table shows the character and the attribute.

A right click in the picture selects the pixel and opens a menu:

- **Show plane ... in Memory Browser** - shows the byte of the pixel in
  the [Memory Browser](memory-browser/README.md) window, in the region of its
  plane. There is one item for every plane the pixel comes from; in
  MZ-700 text one for the character and one for the attribute.
- **Copy CPU address** and **Copy plane offset** - copy the address of
  the byte for the CPU, or its offset in the plane, to the clipboard.

## Picture and drawing

An open **picture** is in the window instead of the machine. It has an
amber frame, the status line says **Picture**, and the Machine state card
is replaced by the **Picture** card with the name, the mode and whether it
is saved. The machine keeps running and the picture does not touch it until
you write it.

There are three ways to open a picture:

- **Edit** in the toolbar - a copy of what the view shows (mode, palette,
  border; a visible HW scroll is carried over to the copy).
- **Load -> Picture** with a `.mzvram` file - planes, mode, palette and
  border.
- **Load -> Picture** with a PNG file - the picture is converted, see below.

The toolbar then has these buttons instead of Edit, Events, Follow machine
and Freeze:

- **Write to machine...** - asks and writes the picture to the machine.
  **Planes only** writes just the planes, **Write all** also the mode (port
  0CEh), the palette (0F0h) and the border (06CFh). There is no undo, and it
  is refused under the same conditions as writing the palette.
- **Back to Live** - returns the window to the machine. It asks before
  discarding unsaved changes. Closing the window does not discard the
  picture.

**Mode** changes the mode of the picture; the bytes of the planes stay. The
palette strip edits the palette and the border of the picture and **Read**
copies the palette of the machine to it. There is no **Write** button here,
only **Write to machine...** writes the picture. The palette chosen in the toolbar
(Identity, BASIC...) is for viewing only; it gets into the picture when you
change a color in it.

### PNG conversion

A picture of 320 or 640 by 200 or 400 pixels fills the whole area. Another
one is reduced or enlarged with its aspect ratio kept and the rest is
black. The largest size is 4096 x 4096 pixels. Every pixel gets the nearest
color, without dithering.

- **Mode** - the mode to convert to. Another choice converts the PNG again.
- **Colors: best for the picture** - the 2 or 4 colors are chosen by the
  picture. **palette below** - the colors of the palette strip are used;
  the PNG is converted again when you change them.

The Picture card tells whether the colors match exactly (**exact**) or are
the **nearest** ones. After the first drawing stroke the PNG is not
converted again, so that the drawing does not get lost.

### Tools

Drawing works in the Screen view in the graphics modes.

| Tool | Key | Function |
|------|-----|----------|
| Point | `P` | Selects a pixel for the Pixel card and the pixel menu |
| Select | `M` | Selects a rectangle; a click cancels it |
| Pencil | `B` | Pencil |
| Eraser | `E` | Eraser, writes code 0 |
| Fill | `G` | Fills the connected area of the same code |
| Rectangle | `U` | Rectangle, filled with `Shift` |
| Line | `L` | Line |
| Pick | `I` | Color picker; `Ctrl` + click with another tool does the same |

- **Colors** - the swatches are the pixel codes of the mode in the colors of
  the palette. A left click selects color **A** for the left mouse button, a
  right click color **B** for the right one.
- **Draw** - how the color is written, as in the write modes of the
  machine: PSET sets the code, EXOR and OR combine it with the dot, RESET
  clears its bits.
- **Planes** - only the planes that are on are drawn into.
- **Copy**, **Paste** - the clipboard of the window. It is pasted at the top
  left corner of the selection, without a selection at the corner of the
  picture.
- **Fill**, **Clear** (icons) - fill the selection with color A or clear it,
  without a selection the whole picture.
- **Undo**, **Redo** - 256 steps; they also cover changes of the mode,
  palette and border.

## Files

The **Save** icon offers:

- **Picture as PNG** - the whole picture of the view regardless of the
  zoom, in the aspect ratio of the machine (Screen has 640x400 pixels).
  The colors are those of the view, always in the Normal schema, even when
  the emulator display uses gray or green. The grid, the selection and the
  scroll lines are not in the file.
- **Picture with mode and palette (.mzvram)** - the planes with the mode,
  palette and border. The window can open the file again. The format is
  described in [vram_picture.md](formats/vram_picture.md).
- **ASM source (DB)** - a source for an assembler: the values for the ports
  0CEh, 0F0h and 06CFh and the bytes of the picture from the address 8000h
  as `DB` lines. Graphics modes only.
- **Hex text** - the same bytes as a hex dump with offsets.
- **All planes** - the raw bytes of the planes one after another: I to IV
  (32768 bytes), without the VRAM extension only I and II (16384 bytes).
- **Plane I** to **Plane IV** - one plane (8192 bytes).

The file holds what the window showed at the moment of the choice, so for
a frozen view the frozen contents.

The **Load** icon opens a picture in the window (**Picture**, see
[Picture and drawing](#picture-and-drawing)), or loads all planes or one
plane from a file into the machine. A file with planes must have exactly
the size given above. The window asks before writing, because
loading cannot be undone. The bytes go directly to the planes regardless
of the WF register, and they are written even when the view is frozen; a
frozen view shows the change only after it is released. Loading is refused
under the same conditions as writing the palette (the past of the
step-back history, a replay recording paused in the middle of a frame).

The Memory Browser saves and loads other ranges of the VRAM.

## Mouse and keys

| Control | Action |
|---------|--------|
| Click in the picture | Selects a pixel |
| Right click, `Menu` or `Shift+F10` | Menu of the pixel (the keys use the selected pixel) |
| Arrows | Move the selection by 1 pixel, with `Shift` by 8; the picture follows the selection (click in the picture first) |
| `Ctrl` + wheel | Zoom; the pixel under the mouse stays in place |
| `Tab`, arrows, `Enter` | Go to the swatches and buttons of the palette strip; choose a color |
| `F` | Freeze / unfreeze (anywhere in the window, not while typing in a field) |
| `Esc` | Cancel a drawing stroke in progress, otherwise close the window |

With a picture open there are also `Ctrl+Z` and `Ctrl+Y` or `Ctrl+Shift+Z`
(undo, redo), and while drawing:

| Control | Action |
|---------|--------|
| Left / right button | Draws with color A / B |
| `P` `M` `B` `E` `G` `U` `L` `I` | Choose a tool |
| `0` to `9` | Color A with this code, with `Shift` color B |
| `X` | Swaps colors A and B |
| `Ctrl+C`, `Ctrl+V` | Copy the selection and paste |
| `Delete` | Clears the selection in the planes that are on |

## Notices

- **Showing the picture, not the machine** - in the Frames, Planes and Raw
  views of an open picture.
- **The VRAM extension is not installed** - the view uses planes III and
  IV, which a machine without the extension does not have; they read
  as 0FFh.
- **The display mode has no frames A and B** - the Frames view shows a
  single picture.
- **The machine is in the MZ-700 mode** - a view in a graphics mode uses
  the palette the program set last; leaving the MZ-700 mode overwrites it.
  **Use Identity** switches to colors by code.
- **Display mode 07h of the machine** - writing PLT0 also changes PLT1,
  writing PLT3 also changes PLT2, which the view does not use.
- **The palette entries have the same color** - the picture is a single
  color; the notice comes after a second so that it does not flash when a
  program fades the picture.

While the emulation is running, the planes and registers are read one
after another, so a snapshot can catch unfinished drawing. It is exact
when paused.

## MCP

The `emu_vram_view_png` tool gives an MCP client the same views as a PNG.
It does not need the emulator window and neither reads nor changes the
settings of the VRAM Viewer window. See the
[tools overview](../mcp-server/tools-overview.md#emu_vram_view_png).
