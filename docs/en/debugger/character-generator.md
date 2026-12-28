# Character Generator - character generator viewer and editor

The **Character Generator** window shows the characters of the
**character generator** the computer draws text from: all 512 characters
(two sets of 256) at once, in the chosen colors, compared with the CG-ROM
(or with the original CG-ROM of the installed ROM, or with a built-in
set) and with a mark on the characters that are changing right now. It
can also show **any memory as 8 x 8 characters**: fonts of programs that
are not in the character generator but in RAM.

The window also **edits the characters**: the CG-RAM (MZ-800), the RAM of
the PCG-700 card (MZ-700 with the card) and the **CG-ROM** on all
machines. It offers a canvas with big dots and drawing tools, flipping,
rotating and shifting, a clipboard of the window, undo and restoring
characters from the CG-ROM. Every edit goes to the machine at once and
the emulator screen shows it (for the CG-ROM depending on the machine,
section **CG-ROM**). The character set can be saved to a file and loaded
from a file (binary data, MZF body, PNG sheet) and exported as assembler
source or hex text; an edited CG-ROM can be saved as a ROM file or used
right away as the user-defined ROM of the emulator.

A character has 8 x 8 dots and 8 bytes (byte 0 is the top row). The byte
of row y of character c in set s lies at the offset `s * 800h + c * 8 + y`.
The order of the characters is the **display code** (the code a program
writes to the text VRAM), not ASCII: the letter `A` has the display code
01h. Bit 7 of the attribute of a screen cell selects the set. In the
emulator's memory the left dot of a character is **bit 0** of the byte.


## Opening

- Menu **Debugger -> Chips -> Character Generator**.
- Keyboard shortcut **Alt+X**.

The window is available on all machines (MZ-800, MZ-700, MZ-1500); the
sources of characters it offers depend on the machine.

The position and size of the window and the options (source, sheet width,
placement of the sets, zoom, grid, colors, highlights, ASCII table, memory
region, offset and bit order, the Sheet, Canvas or Screen view, the zoom,
grid and tool of the canvas, the zoom, grid and highlight of the screen
map, the last bit order of files) are remembered between
runs of the emulator (section
`[CG_EDITOR_UI]` of the configuration). Freeze, the clipboard of the window
and the undo history are not remembered; closing the window cancels
Freeze.


## Character sources

The source is chosen in the **Source** menu at the top left. The menu
shows only the sources the machine has; a source that has no data right
now (e.g. the PCG-700 card is not connected) is disabled and its tooltip
says why.

| Source | Machine | What it shows | Editing |
|--------|---------|---------------|---------|
| **CG-RAM** | MZ-800 | The first 4 KB of plane I of the VRAM. The MZ-800 always draws text from them; at start-up the ROM copies the CG-ROM into them. | yes |
| **CG-ROM** | all | The fixed character generator. On the MZ-800 it is only the pattern copied to the CG-RAM; the MZ-700 and the MZ-1500 draw text from it. | yes (section **CG-ROM**) |
| **PCG-700 RAM** | MZ-700 with the PCG-700 card | The 2 KB RAM of the card: codes 80h to 0FFh of both sets (2 x 128 characters). | yes |
| **PCG-700 effective generator** | MZ-700 with the PCG-700 card | The generator the screen is drawn from with the card: the CG-ROM in which the RAM of the card replaces the codes 80h to 0FFh of both sets. | read only |
| **Memory region** | all | Any memory region of the debugger from a chosen offset (section **Memory region as characters**). | read only |

On the MZ-800 the CG-RAM is the same bytes as the start of graphics
plane I. In the MZ-800 modes (bit 3 of the DMD register = 0) it therefore
holds picture data, not a font; the window says so with a bar above the
sheet (section **MZ-800 mode**).

On the MZ-1500 the window shows the CG-ROM text is drawn from. The PCG
characters of the MZ-1500 are shown and edited in the **PCG Editor**
window.

In the emulator, after a return from the MZ-700 mode the colors outside
the horizontal window of the picture are taken from the bytes of the
pattern of character 0 of set 1 in the CG-RAM; that it is character 0
follows only from the model of the GDG chip and has not been measured on
the machine.


## Character sheet

The left part of the window in the **Sheet** view is the **sheet**: all
characters of the source in the colors **Ink** (dot) and **Paper**
(background). Empty places at the end of a row have the background color
of the window. A stronger line always separates the sets.

Sheet headers: `Hex` in the corner, the position of the character in the
row above the columns (`+00`, `+04`, ...), on the left the code of the
first character of the row with its set (`1:00`, `1:20`, ..., `2:E0`); for
a source with one set a three-digit position, for a memory region the
offset in the region. The tooltip over a character shows the set and the
code, ASCII (when the display code has one), the offset, the address
on the processor bus (when the source has one) and the number of screen
cells with the character (**On screen**, when the character is on the
screen; section **Screen view**).

**Selection:** a click selects a character, dragging a rectangle of sheet
positions. Shift + click extends the selection. A double click on a
character or Enter switches to the **Canvas** view.

**Zoom** is in whole screen pixels per character dot, independent of the
UI scale: **Fit width** (default, the sheet fits the width), **Fit** (the
whole sheet fits) or 1x to 8x. Ctrl + mouse wheel over the sheet changes
the zoom by one step and keeps the character under the cursor in place.


## Toolbar

Row 1: **Source** (source of characters), on the right the **Load
characters** and **Save characters** icons (sections **Loading characters**
and **Saving characters**), **Restore from CG-ROM** (section **Restore from
CG-ROM**), the **CG-ROM** menu (section **CG-ROM**), **Freeze** (freezes
the view, also the F key in both views; a frozen sheet or canvas has an
amber frame) and **Export...** (section **Export**).

Row 2 starts with the **Sheet | Canvas | Screen** switch; the groups wrap as a
whole when the window is narrow. In the Sheet view:

| Control | Meaning |
|---------|---------|
| **Width** | characters per row of one set: 16, 32 (default) or **Custom** 4 to 64 |
| **Sets** | for a source with two sets: **Stacked** (default) or **Side by side** |
| **Zoom** | Fit width, Fit, 1x to 8x |
| **Grid** | thin lines between characters (from zoom 2x) |
| **Ink**, **Paper** | color of the dot and of the background, one of the eight machine colors (default white on black) |
| **Highlight: Differs from reference** | dims the characters that are the same as in the reference chosen on the COMPARE card (default: the CG-ROM), so the characters a program changed stand out. Disabled for a source without a CG-ROM counterpart. |
| **Highlight: Changed** | an amber triangle in the corner of a character a program changed in the last frames (default on); characters written by the window itself are not marked |
| **Highlight: Used on screen** | dims the characters that are not on the text screen (default off). It counts by the code and set of the screen cells (section **Screen view**). Disabled without text on the screen (MZ-800 mode, data not available) and for the **Memory region** source. With **Differs from reference** on, only a character that meets both conditions stays undimmed; a condition with nothing to show (no differing or no used character) does not count. |
| edit buttons | flip, rotate, shift, invert, clear, swap (section **Editing**) |
| **Copy**, **Paste** | clipboard of the window |
| **Undo**, **Redo** | the tooltip says which step |

In the Canvas view row 2 has the tools of the canvas, the edit buttons,
Copy and Paste, Undo and Redo, and **Zoom** of the canvas (Fit or 4 to 48
pixels per dot), **Grid** (lines between dots, from 6 pixels per dot),
**Ink** and **Paper**.

With the **Memory region** source, the Sheet view has a group for the
region after the switch (section **Memory region as characters**).

A bar above the sheet warns when no data is available, when the source
has no data (the PCG-700 card is not connected, the region is not in the
setup), when the MZ-800 is in a mode in which the CG-RAM holds picture
data, and when the screen is not drawn from the effective generator of
the PCG-700 (the card is switched off). With the CG-ROM source it reminds
that the MZ-800 never draws from the CG-ROM, and on the MZ-700 with the
PCG-700 display on that the codes 80h to 0FFh are drawn from the RAM of
the card (section **CG-ROM**).

The status bar shows the counts **Blank** (empty characters), **Differs**
(characters different from the reference of the COMPARE card), **Changed**
and **Used** (characters of the source that are on the screen; only when
the screen text is available) on the left (or a message, e.g. why an edit
is not possible), the character under the mouse (otherwise the selected
one) and its position on the sheet in the middle (in the Canvas view the
dot under the mouse and its character, `x 12  y 5  1:41`, in the Screen
view the cell and its character), and **Live** or **Frozen**
on the right. When the CG-ROM differs from the installed ROM, an amber
light **CG-ROM modified** shows on the right with every source; its
tooltip names the ROM and says when the edit is lost.


## Right column

**SELECTION** (Sheet view): an enlarged preview of the selection (at most
8 x 8 characters) and the buttons:

- **Copy bytes** (also Ctrl+C on the sheet) - text to the clipboard, a
  line per selected character `1:41: 18 24 42 7E 42 42 42 00` (for a
  source with one set `041: ...`); the bytes as they are in the source;
- **Show in Memory Browser** - opens the Memory Browser at the first byte
  of the first selected character (disabled for the effective generator
  of the PCG-700: it is not a memory region).

**CHARACTERS** (Canvas view): a small sheet of the whole source. A click
selects a character, dragging a rectangle, Shift + click extends the
selection.

**CHARACTER** (the first selected character):

- **Character** - the code of the character in its set (hex and
  decimal); typing and Enter jumps to the character and scrolls the sheet
  to it (Ctrl+G on the sheet focuses the field); with two sets a **Set 1 |
  Set 2** switch next to it;
- **Display code** and **ASCII** - ASCII by the **EU** or **JP** table
  (conversion of the display code to ASCII as the monitor does it); a
  character without ASCII shows `-`. Not shown for a memory region;
- **Character set**, **Offset** (offset of the first byte of the character in the
  region of the source), **Address** (address on the processor bus when
  the source has one: for the CG-RAM when it is mapped in the MZ-700 mode,
  for the CG-ROM of the MZ-1500 while its window is on, when the processor
  reads the bytes bit-reversed);
- **On screen** - in how many cells of the text screen the character is
  (**Not used** when in none; `-` when the screen text is not available).
  It counts by the code and set of the cells, not by the picture of the
  character: for a source the machine does not draw from (e.g. the CG-ROM
  on the MZ-800) the tooltip says so;
- table **Row / Hex / Bits 7-0** - the bytes as they are stored. With the
  left dot in bit 0 the picture in the bits is mirrored.

**COMPARE:** the character of the source next to the same character of
the reference and the number of differing dots (they are outlined in the
right preview, the name of the reference is above it). **Compare with**
chooses the reference:

- **CG-ROM** - the current CG-ROM of the machine (default; missing for
  the CG-ROM source);
- **Installed ROM** - the CG-ROM as the installed ROM brought it, without
  edits (default for the CG-ROM source);
- the built-in ROM sets of this emulator build (the same as in the ROM
  menu; development ROMs only in development mode).

The reference also applies to the **Differs from reference** highlight
and the **Differs** count. It is not remembered between runs; after a
change to a source it does not fit, it returns to **CG-ROM**. CG-ROM
images of other machines are not in the build; compare with them through
**Load characters** into the CG-RAM or through the **Memory region**
source. For a memory region the card says the source has no
counterpart. The counterpart of the character with code k in the RAM of
the PCG-700 card is character k of the same set of the reference.


## Screen view

The **Screen** view (the third value of the switch in row 2) shows the
**40 x 25 text screen** of the machine as a map: every cell is a character
in the colors of its attribute, drawn from the generator the machine draws
from. It helps to find which characters a program uses on the screen, to
pick a character by clicking into the picture and to edit it right away.

Where the text comes from and what it is drawn from:

| Machine | Text | Map generator (**Drawn from**) |
|---------|------|--------------------------------|
| MZ-800 in the MZ-700 mode | character and attribute VRAM | CG-RAM |
| MZ-700 | character VRAM (0D000h) and attribute VRAM (0D800h) | CG-ROM; with the PCG-700 card switched on the effective generator (codes 80h to 0FFh from the RAM of the card) |
| MZ-1500 | the text layer (character and attribute VRAM) | CG-ROM |

A cell is drawn as on the machine: bit 7 of the attribute selects the set,
the dot color is bits 6 to 4 of the attribute, the background color bits
2 to 0. On the MZ-1500 the palette of port 0F1h then converts both colors
(also with the PCG layer off): the map shows the converted colors and the
**CELL** card shows the attribute colors in the **Colors** row and the
colors on the screen in the **Palette** row.

- **MZ-800 modes** (bit 3 of the DMD register = 0) have no text: instead
  of the map there is the text **Screen is in MZ-800 mode: there is no
  text on the screen.** and the **Used on screen** highlight is disabled.
- **Modes 0Ch to 0Fh** of the DMD register: the map shows the characters
  of the cells with a notice bar. The codes and attributes of the cells
  are valid, but the machine draws a different picture from them.
- The map shows the state at one moment (once per frame of the window),
  not changes during the frame (another generator or other text in
  different rows).
- On the MZ-800 the map follows the shift of the text row starts that
  comes from switching the mode during the frame (for example graphics at
  the top, text at the bottom), with a resolution of one text row; a bar
  above the map says so.
- On the MZ-1500 the map shows the text layer only; when the PCG layer is
  on, a bar says so. The **PCG Editor** window shows the PCG characters.
- When a connected expansion device draws the picture itself, a bar says
  that the map shows the 40 x 25 text of the machine, not the picture of
  the device.

**Toolbar** of the Screen view (row 2): **Zoom** (Fit width, **Fit**
default, 1x to 8x screen pixels per character dot; Ctrl + mouse wheel
over the map changes the zoom by one step and the cell under the cursor
stays in place), **Grid** (lines between cells, from zoom 2x, default on),
**Highlight: Selected characters** (an amber outline of the cells whose
character is in the sheet selection, default on). Column numbers are
above the map, row numbers on the left. A frozen map has an amber frame.

**Mouse:** a click on a cell makes it the cursor (the outlined cell) and
selects its character in the sheet of the displayed source (visible in
the CHARACTERS and CHARACTER cards and after switching to Sheet). When the
displayed source does not hold the character (e.g. the **PCG-700 RAM**
source and a code below 80h, or **Memory region**), the selection does not
change and the status bar says so. A double click on a cell selects the
character and switches to the **Canvas** view. The tooltip over a cell
shows the cell, the character with its set and the attribute.

**CELL card** (above the other cards of the right column) describes the
cursor cell: **Cell** (cell number 0 to 999), **Address** (bus address of
the code of the cell; on the MZ-800 when the VRAM is mapped in the MZ-700
mode), **Attribute address**, **Character** (code), **Character set**,
**Attribute**, **Colors** (foreground and background from the attribute),
on the MZ-1500 **Palette** (the same two colors on the screen, after the
palette of port 0F1h), **Drawn from** (the generator the machine draws from) and the **Show in
Memory Browser** button (opens the Memory Browser at the code byte of the
cell in the VRAM). Without a map the values are `-`. Below it are the
cards of the Canvas view (CHARACTERS, CHARACTER, COMPARE).

**Keys** of the Screen view (with the map focused): arrows move the cell
cursor, Home and End to the start and end of the row (all of them also
select the character of the cell), Enter switches to the Canvas view, F
freezes. Undo and Redo (Ctrl+Z, Ctrl+Y) work; the edit keys (Delete,
Ctrl+I, H, V, R, Ctrl+V) are not handled in the Screen view, because the
sheet selection is not visible there. While editing the text (below) the
keys type.

### Editing the text and colors

The **Edit text** button (the T icon in the toolbar) turns on editing of
the text screen. It writes **directly into the VRAM of the machine**, also
while it is running; the program may overwrite the cells at once. Only the
bytes that differ are written. The characters of the generator do not
change.

The status bar shows **Editing the machine** meanwhile. The **Selected
characters** highlight is not drawn while editing, it would cover the
character being written.

A row of tools appears:

- **Pencil** draws the character cell by cell, **Rectangle** a rectangle
  (filled with Shift), **Fill** fills the connected area of cells with the
  same character and colors.
- The **preview** shows what will be written. The character is the one
  selected in the sheet or on the CHARACTERS card. A **right click** on a
  cell takes the character and the colors from it.
- **Character** and **Colors** choose what is written: the character with
  its set, the colors, or both.
- **Ink** and **Paper** are the dot color and the background color. Bit 3
  of the attribute, which does not give a color, is left as it is.
- **Undo**, **Redo** - their own 256 steps, separate from the edits of
  characters. When the program changed some of the cells meanwhile, Undo
  still restores them and the status bar says so.

**Typing on the keyboard** (with the map focused) writes characters from
the cursor in the colors of the toolbar; with **Colors** off the cells keep
their colors. Backspace clears the previous cell, Delete the cell at the
cursor, Enter goes to the start of the next row. Arrows, Home and End only
move the cursor. A character that the set of the machine does not have is
not written and the status bar says so.

Writing is not possible with the view frozen, in the MZ-800 modes, in the
past of the step-back history and while a replay recording is paused in the
middle of a frame.


## Editing

The CG-RAM (MZ-800), the PCG-700 RAM (MZ-700 with the card) and the
CG-ROM (all machines, section **CG-ROM**) can be edited. The PCG-700
effective generator and a memory region are read only: the edit tools are disabled and
their tooltip says why. Editing is also disabled while the view is
frozen (**Unfreeze the view to edit.**); copying to the clipboard of the
window works then.

**Canvas view.** The selection of up to 8 x 8 characters is drawn as one
surface of big dots: a dot grid, a stronger line between characters,
empty places of the sheet in the color of the card, the code of a
character in its corner when the character is big enough, the dot under
the mouse outlined. A bigger selection or a selection without characters
shows a message instead of the canvas. The canvas can be opened also over
a read-only source (as a big preview, the tools are disabled).

Tools (one of them is active):

| Tool | Key | Left button | Right button |
|------|-----|-------------|--------------|
| Pencil | B | draws dots | draws background |
| Eraser | E | background | background |
| Line | L | drag: a line of dots | a line of background |
| Rectangle | U | drag: an outline of dots (Shift on release: filled) | the same with background |
| Fill | G | fills the area of the same dots (4 neighbours) with dots | with background |

A pencil or eraser stroke is written to the machine during the stroke
(once per frame of the window) and is one undo step after the button is
released. A line and a rectangle show a preview while dragging and are
written when the button is released; Esc while dragging cancels the
preview and does not close the window. A fill does not cross empty
places of the sheet.

**Edit buttons and keys** (Sheet and Canvas view):

- **Flip horizontally** (H), **Flip vertically** (V), **Rotate** (R,
  clockwise, only a square selection), **Shift** left, right, up, down by
  one dot (in the Canvas view also Ctrl + arrows; the dot that falls out
  comes back on the other side) - the selection of up to 8 x 8 characters
  is one surface;
- **Invert** (Ctrl+I) and **Clear** (Delete) - each selected character,
  any size of the selection;
- **Swap** - swaps the two selected characters (the selection must have
  exactly two characters).

**Clipboard of the window:** **Copy** (Ctrl+C) copies the selected
characters (and, as in the Sheet view, their bytes as text to the
clipboard); **Paste** (Ctrl+V) pastes them from the top left corner of
the selection and selects the pasted rectangle. The clipboard holds the
picture of the characters, not the bytes: characters copied from a source
with the left dot in bit 7 (a memory region) look the same after pasting
to the CG-RAM. Copying works from any source, also a read-only one, so
characters can be copied from the CG-ROM or from a font of a program in
RAM to the CG-RAM. A shape that does not fit into the sheet from the
selection is not pasted.

Every edit is one undo step.


## Writing to the machine

An edit goes to the machine at once, one command of the debugger for all
changed characters of the edit; while paused right away, while running at
the end of the emulated frame. The emulator screen is redrawn even while
paused, so the change is visible at once. A program can overwrite the
characters again at any time (e.g. by copying its own font); the
**Changed** highlight then marks them.

The CG-RAM is written directly, not through the write format register
(WF) of the GDG: the window writes exactly the bytes on the canvas.

If the write fails (e.g. the emulator is shutting down), the status bar
says so, nothing changes and no undo step is made. If a write fails in
the middle of a stroke, the stroke ends; its undo step holds only the
dots that were written.

While an input recording (replay) is being made, an edit is recorded as
an event of the recording when the emulation runs or is paused at a frame
boundary (the pause button pauses at the end of the frame). In a pause
between frame boundaries (after a step or at a breakpoint) the recording
cannot repeat the edit: the edit is refused, nothing changes, no undo step
is made and the status bar says so. Run the emulation, pause it again and
repeat the edit.

While the machine is in the past of the step-back history (after a step
back), the window does not write: a change there would drop the history
after that point. The edit is refused, nothing changes and the status bar
says what to do: **Go to end** returns to the end of the history,
**Resume live here** drops the history after this point and goes on live
from here (both in the bar of the Debugger window and in the
**Step-Back History** section of the **Replay Control** window, see
[replay.md](../replay.md)); then edit again.


## MZ-800 mode

In the MZ-800 modes (bit 3 of the DMD register = 0) the CG-RAM holds
picture data of plane I. Editing is allowed: the window writes the bytes
it shows and every step can be undone, but an edit then changes the
picture. The bar above the sheet says so. A program can switch the mode
in the middle of a frame; the window reads the mode once per frame of the
window.


## Undo

**Undo** (Ctrl+Z) and **Redo** (Ctrl+Y or Ctrl+Shift+Z) return or repeat
the last edit. The tooltip of the button names the step. The history
keeps up to about 1 MB of changes (thousands of steps), survives closing
the window and is not saved. A step belongs to the source it changed:
over another source undo is disabled (**The last change belongs to
another source.**).

When a program changed some characters of the step in the meantime, the
step is done anyway and the status bar warns how many characters had been
changed by the machine.


## Restore from CG-ROM

**Restore from CG-ROM** (row 1) copies the patterns of the characters
back from the CG-ROM in the range:

- **Character** - the first selected character;
- **Selection** - all selected characters;
- **This set** - the set of the first selected character (asks first);
- **Everything** - all characters of the source (asks first).

The counterpart of a character of the PCG-700 RAM with code k is
character k of the same set in the CG-ROM. Each restore is one undo step;
when the characters already match the CG-ROM, the status bar says so and
nothing is written. The button is disabled for a read-only source. It is
also disabled for the CG-ROM source: **CG-ROM -> Revert** returns the
CG-ROM to the installed ROM (section **CG-ROM**).


## CG-ROM

The CG-ROM can be edited in the running machine, on all machines, with
the same tools as the CG-RAM (canvas, edits, clipboard, **Load
characters**, undo). What an edit changes on which machine:

| Machine | Changes at once | Does not change |
|---------|-----------------|-----------------|
| MZ-700 | the text on the screen (drawn from the CG-ROM); with the PCG-700 card the effective generator | the codes 80h to 0FFh while the PCG-700 display is on (drawn from the RAM of the card) |
| MZ-1500 | the text on the screen; the bytes a program reads in the CG-ROM window | PCG graphics |
| MZ-800 | the bytes a program reads at 1000h to 1FFFh | the picture: the MZ-800 always draws text from the CG-RAM |

On the MZ-800 an edit shows on the screen after the CG-ROM is copied to
the CG-RAM: after a cold start (reset), or with **CG-ROM -> Copy to
CG-RAM**. The bar above the sheet reminds of this with the CG-ROM source
and has a **Copy to CG-RAM** action (the same as **Copy to CG-RAM ->
Everything**, with a confirmation). On the MZ-700 with the PCG-700
display on, the bar says that the codes 80h to 0FFh are drawn from the
RAM of the card.

Programs also read the CG-ROM as data (e.g. a font for a graphics mode).
An edit of the CG-ROM can therefore change how a program behaves, not
only how the text looks.

**CG-ROM modified.** When the CG-ROM differs from the installed ROM, the
status bar shows an amber light **CG-ROM modified** with every source.

**When an edit stays and when it is lost:**

- reset of the machine: it stays (a reset does not rewrite the ROM);
- snapshot: it is saved with it; loading a snapshot with the edit
  restores it, loading a snapshot without an edit (also one from an older
  version of the emulator) returns the CG-ROM of the installed ROM. Undo
  of the window brings the edit back, the status bar warns that the
  machine changed the characters meanwhile;
- a new installation of a ROM drops it without asking: choosing a ROM in
  the **HW & Devices -> ROM** menu, changing the user-defined ROM
  settings, switching the CMT hack on or off with a user-defined ROM that
  has its own CMT hack ROM;
- ending the emulator drops it. **Save as ROM...** or **Use as
  user-defined ROM...** keeps it for good.

An edit is written the same way as for the other sources (section
**Writing to the machine**): input recording (replay) stores it like the
other debugger writes and step back undoes it. The **RAM Write Log**
window does not log writes to the CG-ROM. Writes of the processor to the
CG-ROM addresses are still ignored by the machine. The CG-ROM can also be
edited in the **Memory Browser** window (the CG-ROM region) and over MCP
(`emu_region_write` to the `cgrom` region); both behave the same.

**The CG-ROM menu** (row 1 of the toolbar):

| Item | What it does |
|------|--------------|
| **Revert selection** | returns the characters of the selection to the CG-ROM of the installed ROM; one undo step |
| **Revert everything** | returns the whole CG-ROM to the installed ROM (asks first); one undo step |
| **Copy to CG-RAM -> Selection** | copies the characters of the selection from the CG-ROM to the same characters of the CG-RAM (MZ-800 only, only with the CG-ROM source) |
| **Copy to CG-RAM -> Everything** | replaces the whole CG-RAM with the CG-ROM patterns (MZ-800 only, asks first) |
| **Save as ROM...** | saves the CG-ROM to a 4096-byte file (two sets, left dot in bit 0, like the CG-ROM file of a user-defined ROM) |
| **Use as user-defined ROM...** | saves a 16 KB ROM and selects it as the user-defined ROM (below) |

**Revert** works only with the CG-ROM source shown and only when the
CG-ROM is edited; otherwise the items are disabled and the tooltip says
why. When the characters already match the installed ROM, the status bar
says so and nothing is written. **Copy to CG-RAM** is an undo step of the
CG-RAM source: it can be undone after switching the source to the
CG-RAM. **Revert**, **Copy to CG-RAM** and **Use as user-defined
ROM...** are disabled when frozen (the user-defined ROM would combine
the frozen CG-ROM with the current monitor ROM); **Save as ROM...** saves
the CG-ROM as the window shows it (the frozen state when frozen).

**Use as user-defined ROM...** asks first, then you choose a file
(`.rom`) in the file dialog. It saves one 16 KB ROM file into it: the
lower ROM (monitor) of the installed ROM, the edited CG-ROM and the upper
ROM (the MZ-700 has no upper ROM, bytes 0FFh are there instead), in the
order the "All-in-one file" choice of the user-defined ROM reads them.
Then it sets the user-defined ROM to this file (the other user-defined
ROM settings stay) and selects it. The emulator installs the ROM at
once, without a reset; the ROM memory does not change, the edited set is
now the CG-ROM of the installed ROM and the **CG-ROM modified** light
goes off. The CMT hack choice of the new user-defined ROM: when a
user-defined ROM was already selected, its choice stays; otherwise
**Default**, or **Disabled** when the selected ROM does not support the
CMT hack. When this changes a saved **Custom** choice, the question says
so. When the installed ROM is the custom ROM of the CMT hack (a
user-defined ROM with the **Custom** choice and the CMT hack on), the
item is disabled: the monitor would come from the CMT hack ROM and the
switch would install that ROM again with its old CG-ROM. Turn the CMT
hack off first, or use **Save as ROM...**. The settings are saved to the configuration when the emulator
ends, so the ROM also applies after a restart. To return to a built-in
ROM, choose it in the **HW & Devices -> ROM** menu. While input recording
is played back or recorded the emulator refuses the ROM change and says
so; the file stays saved.


## Memory region as characters

The **Memory region** source shows any debugger region (e.g. **Logical
Z80** - the banked view of the processor, **User RAM**, VRAM planes) from
a chosen offset as 8 x 8 characters, at most 512 characters. It is useful
for fonts of programs that lie in RAM (games in the MZ-800 mode, CP/M).
The source is read only; its characters can be copied to the CG-RAM
through the clipboard of the window.

- **Region** - menu of the regions the setup has;
- **Offset** - offset in the region (hex); the buttons **-8**, **-1**,
  **+1**, **+8** move it by a character or by a byte. A program font does
  not have to start at a multiple of 8, so it can be moved byte by byte;
- **Bit order** - **Bit 0 left** (as the emulator's character generator)
  or **Bit 7 left** (common for fonts in RAM); changes the picture, not
  the bytes.

Keys on the sheet: Ctrl+Left / Ctrl+Right move by a byte, Ctrl+Up /
Ctrl+Down by a sheet row, Ctrl+PgUp / Ctrl+PgDn by the whole sheet. The
offset is clipped to the region; near the end of the region the sheet
shows fewer characters. A region that is not in the setup (a disconnected
device) is reported by the bar; the option stays and the source returns
once the device is connected.


## Saving characters

**Save characters** (icon in row 1) saves the characters of the shown
source to a file; it works for every source that has data, also for a
read-only source (CG-ROM, memory region) and also when frozen (what the
window shows is saved). The **Save Characters** dialog offers the format:

- **Binary** - plain character bytes; the **From** and **Count** options
  with the quick choices **Everything**, **Set 1**, **Set 2** and
  **Selection** (only when the selected characters follow each other) and
  **Bit order** (**Bit 0 left** or **Bit 7 left**). The file size is shown
  below the options.
- **PNG sheet (32 characters per row)** - a black and white image 256 dots
  wide that can be loaded back.

**Save...** opens the file dialog. The formats are described in
[cg_charset.md](formats/cg_charset.md).


## Loading characters

**Load characters** (icon in row 1) loads characters from a file into the
shown source: the CG-RAM (MZ-800), the RAM of the PCG-700 card (MZ-700)
or the CG-ROM (all machines; this is how a font or a 4096-byte CG-ROM
file gets into the CG-ROM). The button is disabled when the source cannot
be edited (PCG-700 effective generator, memory region, a source without
data) and when frozen; the tooltip says why.

After a file is chosen, the **Load Characters** dialog shows the file name
and size and the options. If the file starts with the PNG signature, it is
read as a PNG sheet (option **To**, the first target character); otherwise
as binary data:

- **Read as** - **Raw file** (the whole file) or **MZF body** (the body of
  an MZF tape image, only with a valid header; the default for the
  extensions `.mzf`, `.m12` and `.mzt`);
- **Position** - the offset of the first character (for MZF in the body,
  or the **Address** in memory) with the **-8**, **-1**, **+1**, **+8**
  buttons;
- **Bit order** - **Bit 0 left** or **Bit 7 left**;
- **Take** - **In file order** (the characters of the file one after
  another from **To**, with the **Count** option) or **By display code**
  (a character by the set and code of the target; a 4096 byte font into
  the PCG-700 card RAM).

The **preview** below the options shows the characters that will be loaded
in the chosen bit order: if they look mirrored, switch **Bit order**. The
line below the preview says how many characters will be loaded and where,
and warns about bytes after the last whole character. Options that do not
fit (an offset past the end of the data, too many characters, a target
outside the source, an address outside the MZF body, an image of another
size or with a color other than black and white) are reported by red text
and **Load** is disabled.

**Load** writes the changed characters to the machine with one write and
one undo step; if the characters already match the file, the status line
says so and nothing is written. A stroke in progress on the canvas is
finished as its own undo step before loading. Loading into the CG-RAM in
MZ-800 mode is allowed like other edits (it changes the picture). A file
larger than 4 MB, an empty file or a file that cannot be read is reported
by the **Load Failed** dialog.


## Export

**Export...** (row 1) offers the format:

- **PNG image** - the whole sheet (**Whole sheet**) or the selected
  rectangle (**Selection**) as an image with a scale of 1x to 8x (default
  2x), optionally with a grid. The image has the layout, the bit order and
  the Ink and Paper colors of the sheet; highlights and the selection are
  not drawn. Such an image cannot be loaded back (the PNG sheet of **Save
  characters** is for that).
- **ASM source** - source for a Z80 assembler: a `DB` line with eight
  bytes per character, the label from the **Label** field (default
  `cg_chars`).
- **Hex text** - one line per character with the set, the code and eight
  bytes.

For text you choose **What** (**Selection** - the selected characters
without empty places, **This set** - the set of the first selected
character, only with two sets, **Everything**) and **Bit order**. **Copy**
puts the text on the system clipboard, **Save...** saves it to a file
(`.asm`, `.txt`). A selection of empty places only has nothing to export;
**Copy** and **Save...** are then disabled. The text form is described in
[cg_charset.md](formats/cg_charset.md).


## Keys

While the window has the focus (no text field being edited):

| Key | Action | View |
|-----|--------|------|
| Ctrl+Z | Undo | all |
| Ctrl+Y, Ctrl+Shift+Z | Redo | all |
| Ctrl+C | Copy bytes and copy the characters to the clipboard of the window (Sheet: with the sheet focused) | Sheet, Canvas |
| Ctrl+V | paste from the top left corner of the selection | Sheet, Canvas |
| Delete | clear the selected characters | Sheet, Canvas |
| Ctrl+I | invert the selected characters | Sheet, Canvas |
| H, V, R | flip horizontally, vertically, rotate (selection up to 8 x 8) | Sheet, Canvas |
| B, E, L, U, G | tool: pencil, eraser, line, rectangle, fill | Canvas |
| arrows | move the selection | Sheet, Canvas |
| arrows | move the cell cursor and select its character | Screen |
| Shift + arrows | extend the selection | Sheet, Canvas |
| Shift + arrows | move the cell cursor, the same as the arrows | Screen |
| Ctrl + arrows | shift the dots of the canvas by one dot | Canvas |
| Enter | switch to the Canvas view | Sheet, Screen |
| letters, digits, Backspace, Delete, Enter | typing on the screen, only with **Edit text** on; F then does not freeze the view | Screen |
| Home / End | start / end of the row | Sheet, Screen |
| PgUp / PgDn | by the height of the visible part | Sheet |
| F | Freeze | all |
| Ctrl+G | focus the Character field | Sheet |
| Ctrl + arrows, Ctrl+PgUp / PgDn | move the memory region (Memory region source only) | Sheet |
| Esc | while dragging a line or a rectangle (also with Edit text) cancels the preview, otherwise closes the window | all |

The keys of the Sheet view work with the sheet focused (click into the
sheet), the keys of the Screen view with the map focused (click into the
map). Keys with Alt are left to the global shortcuts of the emulator.
While the window has the focus, the emulated machine gets no keys.


## MCP

What the window shows is also available to an MCP client through three
read-only tools that do not need the window (they work with `--headless`
and `--mcp-pipe` too): `emu_cg_chars_read` (bytes and dots of the
characters of a chosen source, where they are on the screen, whether they
differ from the CG-ROM), `emu_cg_sheet_png` (a PNG sheet of characters
with the codes of the positions) and `emu_cg_screen_map` (the text screen
as display codes, attributes and ASCII, optionally a picture like the
Screen view). The sources are the same as in the window (`cgram`,
`cgrom`, `pcg700_ram`, `pcg700_effective`, `region`); the tools do not
change the options of the window.

`emu_cg_chars_write` writes whole characters in one step (also without
the window; the write does not go to the undo of the window). The window
itself is controlled by `emu_cg_window_get` (state of the window),
`emu_cg_window_set` (opening, source, view, selection and options) and
`emu_cg_window_action` (edits of the selection, Undo and Redo, Restore
from CG-ROM, Export to PNG, Revert and Copy to CG-RAM from the CG-ROM
menu, Save as ROM, Save characters and Load characters with the options
of their dialogs, without the dialog); these three tools need the emulator
window. Actions from MCP go the same way as the buttons: edits are in the
undo of the window, a dialog open in the window blocks actions and changes
of the options, in the past of the step-back history an action that
writes to the machine is refused, and while an input recording is being
made in a pause between frame boundaries MCP gives the same reason as the
window. Closing the window over MCP is the same as closing it with the
close button (it cancels Freeze and a pending confirmation of a CG-ROM
action); while you draw on the canvas, MCP refuses changes of the window,
closing included. The user-defined ROM setting is not
available over MCP. See
[mcp-server/tools-overview.md](../mcp-server/tools-overview.md), section
Character generator tools.

## Relation to other windows

| What you need | Where to find it |
|---|---|
| Characters of the CG-RAM, CG-ROM and PCG-700, comparison with the CG-ROM and built-in sets, editing the CG-RAM, the CG-ROM and the PCG-700 RAM | **Character Generator** (this window) |
| Choosing a ROM, user-defined ROM settings | the **HW & Devices -> ROM** menu, the **User Defined ROM Settings** window |
| MZ-1500 PCG characters in color, editing them | **PCG Editor**, see [pcg-editor.md](pcg-editor.md) |
| RAM of the PCG-700 card by sets (MZ-700) | the **PCG-700 Characters** window, or the **PCG-700 RAM** source here |
| Raw bytes, editing bytes | **Memory Browser** (button **Show in Memory Browser**) |
| Display mode (DMD), mapping of the CG-ROM and the CG-RAM | **GDG State**, **Memory Map** |
