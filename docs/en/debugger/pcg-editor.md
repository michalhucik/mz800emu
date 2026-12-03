# PCG Editor - PCG character viewer and editor (MZ-1500)

The **PCG Editor** window shows all **1024 user PCG characters**
(Programmable Character Generator) of the MZ-1500 at once, in the colors
they have on the screen, and can edit them. MZ-1500 games build most of their graphics from
PCG characters; the window shows which characters a program has defined,
which it uses right now and which are changing.

Each character has 8 x 8 dots in three planes: plane 1 is the blue
component, plane 2 red and plane 3 green. The three bits of a dot give the
**color index 0 to 7**, which the palette (port 0F1h) turns into one of 8
colors. **Index 0 is transparent**: the text under it shows on the screen.

The window has three tabs:

- **Characters** - the sheet of all characters and a canvas for editing
  them (the sections below up to **Character set**);
- **Screen** - a map of the 40 x 25 screen cells composed from a state
  snapshot, see the section **Screen tab**;
- **Sprites** - named rectangles of character codes (sprites), see the
  section **Sprites tab**.

Characters can be drawn on a **canvas**, flipped, rotated, shifted,
inverted, cleared, copied and swapped (section **Editing**). In the default
**Live** mode every change goes to the machine at once and the emulator
screen shows it (section **Writing to the machine**); every step can be
undone (section **Undo**). The character set can be saved to a file and
loaded from a file (section **Character set**). The window does not edit
the screen (VRAM) or the palette; only **Write to machine...** from a
project writes the palette.

Sprites, the sheet layout and the PCG data can be saved to a **project
file** and opened and edited later (section **Project**); the context menu
can create a **write breakpoint** on a character or a screen cell (section
**Breakpoints**).

The window is available **on the MZ-1500 only**.


## Opening

- Menu **Debugger -> Chips -> PCG Editor**.
- Keyboard shortcut **Alt+Shift+X**.
- From the Memory Browser: in the region **PCG bank 1**, **2** or **3**,
  right-click a byte -> **Show in PCG Editor**. The window opens and selects
  the character the byte belongs to.

The position and size of the window, the active tab and the toolbar
options (sheet layout including sections, zoom, view, palette, highlights,
the Sheet / Canvas view and the canvas options, options of the Screen and
Sprites tabs) are kept between runs of the emulator (configuration section
`[PCG_EDITOR_UI]`). Freeze, the undo history and the window clipboard are
not kept and sprites are not stored in the configuration (only in a project
file).


## Character sheet

The left part of the window is the **sheet**: all 1024 characters on a
black card. Transparent dots (index 0) are therefore black, as on a screen
with a black text background. Empty places at the end of the sheet (for
example with width 40) have the window background color, so they differ
from characters.

Above the sheet are the column increments (`+00`, `+04`, ...) and on the
left the code of the first character of each sheet row, all in hexadecimal
(the corner says **Hex**). The column increments are drawn only with a
single section of 1 x 1 blocks; with blocks and sections they are not the
same for all rows. An empty row has no code.

From zoom 2x a thin grid separates the characters and a stronger line the
blocks (see **Layout**). The boundary between sections is a horizontal line
in the accent color across the whole sheet; hovering it in the left column
with the row codes shows a tooltip with the start and the rule of the
section.

The tooltip over a character shows its code (hexadecimal and decimal), the
address in the 0D000h window and the number of screen cells that use the
character right now. The address is the same for all three planes; the PCG
mapping selects the plane.

The status line at the bottom shows on the left the counts **Defined**
(characters with at least one non-zero byte), **Used** (characters used by
at least one screen cell with PCG enabled) and **Changed** (characters
changed in the last frames), in the middle the character under the mouse
and its position in the sheet (in the Screen tab the screen cell, in the
Sprites tab the sprite cell), and on the right **Live**, **Frozen** or
**Project**. Messages (saving, copying to the clipboard, creating a
breakpoint) briefly replace the counts.

A right click on a character of the sheet opens a menu with the item
**Break on write to this character** (section **Breakpoints**).


## Toolbar

### Row 1

| Item | Function |
|---|---|
| **Characters**, **Screen**, **Sprites** | Tabs of the window |
| **Write to machine...** | Project mode only: writes the characters of the project that differ from the machine into the machine (optionally the palette too), see the section **Writing to the machine** |
| **Freeze** | Freezes the view (all tabs): the window stops updating and keeps the last state. A frozen view has an amber frame around the sheet and the map and the button says **Frozen**. Shortcut **F**. While frozen in Live mode, editing is off. In Project mode the button **Back to Live** is there instead |
| icon **Load characters...** | Loads a character set from a file (BIN or PNG), see the section **Character set** |
| icon **Save characters...** | Saves the character set to a file (BIN or PNG) |
| **Open project...** | Opens a project file and switches the window to Project mode, see the section **Project** |
| **Save project...** | Saves the data the window shows and the sprites to a project file |
| **Export PNG...** | Saves the sheet or the selection as a PNG image, see below |

### Row 2

Row 2 depends on the tab; this is the Characters tab in the **Sheet** view
(the Canvas view is in the section **Editing**, Screen and Sprites have
their own sections).

When the window is narrow, the groups of items wrap to the next line as a
whole.

| Item | Function |
|---|---|
| **Sheet**, **Canvas** | Switches the view of the tab: the sheet of all characters, or the canvas with the selection to edit (section **Editing**). The view is kept |
| **Layout** | Sheet width in characters (**16**, **32**, **40** or **Custom** 2 to 128) and sections with a block rule, see the section **Sheet layout** below. The button shows a summary, for example `Layout: 32 wide, 2 x 2 rows` or `Layout: 32 wide, 3 sections` |
| **Zoom** | **Fit** (the largest whole zoom at which the sheet fits), **Fit width** (the largest whole zoom at which the sheet fits in width; it scrolls vertically; the default) or 1x to 8x. The zoom is in screen pixels per character dot, independent of the UI scale; a larger sheet scrolls in the window. **Ctrl + mouse wheel** over the sheet zooms in or out by 1 (1x to 8x; from Fit and Fit width it starts at the zoom actually used, and when that is above 8x, the wheel up changes nothing and the wheel down goes to 8x) and the point of the sheet under the cursor stays in place; the wheel without Ctrl scrolls the sheet |
| **View** | **Color** (composed color), or a single plane: **Blue**, **Red**, **Green** (a dot of the plane is drawn in the color of that plane, the palette does not apply) |
| **Palette** | **Machine** = the colors the character has on the screen (machine palette, port 0F1h). **Identity** = index i in color i; useful when a program has reprogrammed the palette and characters blend together in the machine colors |
| **Highlight: Used** | Dims characters that no screen cell uses. When the screen uses no character, nothing is dimmed |
| **Highlight: Changed** | An amber triangle in the top right corner of a character that changed in the last frames |

When all eight entries of the machine palette have the same color and the
**Machine** palette is selected, the characters would blend together; a
notice with the button **Use Identity** appears above the sheet. When the
PCG layer is off (bit 0 of port 0F0h = 0, MZ-700 mode), a notice above the
sheet says so; the sheet is still drawn. When the PCG data cannot be read,
the window shows a notice instead of the sheet.


## Sheet layout

Games arrange characters into larger objects in different ways, and
differently in different parts of the set: for example a font of single
characters in codes 000h to 0FFh and figures made of 2 x 2 blocks from code
100h. The sheet can therefore put characters together into **blocks** and
split the set into **sections** with their own rule.

### Block rule

A block has a size of **W x H** characters (W 1 to 64, H 1 to 32; W at most
the sheet width) and two code
increments: one cell to the right (**Step right**) and one cell down
(**Step down**), each 1 to 1023. The block cell in column dx and row dy
holds the code `base + dx * Step right + dy * Step down`. Examples:

| Block | W x H | Step right | Step down | Codes in the block |
|---|---|---|---|---|
| **1 x 1** | 1 x 1 | 1 | 1 | n (characters along the sheet rows) |
| **2 x 2 rows** | 2 x 2 | 1 | 2 | n, n+1 / n+2, n+3 |
| **2 x 2 columns** | 2 x 2 | 2 | 1 | n, n+2 / n+1, n+3 |
| Custom | 2 x 2 | 16 | 1 | n, n+16 / n+1, n+17 |
| Custom | 3 x 1 | 1 | 1 | n, n+1, n+2 |

Blocks are placed from left to right, as many as fit into the sheet width
(the remaining columns on the right stay empty); a row of blocks is H rows
high. The codes are taken in ascending order: the first code that is not
in the sheet yet is the base of the next block. A block cell gets its code
only when the code belongs to the same section and is not in the sheet yet;
otherwise the cell stays **empty** (it has the window background color like
the empty places at the end of the sheet). Every character is thus in the
sheet exactly once.

### Sections

The set of 1024 characters can be split into up to **16 sections**. A
section starts with the code **From** and ends before the start of the next
section (the last section with code 3FFh); the first section always starts
with code 000h. Each section has its own block rule and starts on a new
row of the sheet.

The **Layout** panel (click the Layout button):

- **Width** - the sheet width.
- The table **Sections** - one row per section: **From** (start of the
  section in hexadecimal), **Block** (**1 x 1**, **2 x 2 rows**,
  **2 x 2 columns**, **Custom**), with **Custom** the fields **W**, **H**,
  **Step right**, **Step down**, a bin that removes the section (its
  characters go to the previous section) and at the end of the row a button
  with a wand that suggests the rule from the screen (see below). A start that is not
  greater than the start of the previous section and smaller than the start
  of the next one is not accepted; the panel says why below the table.
- **Add section** - adds a section at the **first selected character** in
  the sheet when it lies in a section after its start (select the first
  character of the future section in the sheet and press Add section);
  otherwise it adds a section in the middle of the last section. The new
  section takes the rule of the section it splits.
- **Reset** - one section with 1 x 1 blocks.

When a block of some section is wider than the sheet, or the sheet would
have more than 512 rows, the panel reports it in red and the sheet keeps
the last valid layout.

### Suggest from the screen

The right block rule is hard to guess from the sheet, but the screen gives
it away. In an object made of characters, the code of the cell to the right
usually differs by one increment and the code of the cell below by another.
The wand button at the end of a section row (tooltip **Suggest the block
rule from the screen**) goes through the screen cells that show PCG
characters with codes of that section and compares the codes of
neighbouring cells:

- Cells whose code appears on the screen more than once (repeating
  background tiles) are not counted.
- **Step right** is the most frequent positive difference between the code
  of a cell and of its right neighbour, **Step down** the same with the
  neighbour below. Negative differences (borders between objects) are not
  counted.
- **W x H** is the size of the most frequent object: the most frequent
  length of a run of cells in which the code grows exactly by the increment
  found, horizontally and vertically. A run may skip single cells (for
  example text written over a bitmap), but never more than one cell in a row.

The suggestion applies only to the **structure**: the codes from the
lowest to the highest code of the cells the increments came from. When the
section starts earlier, the part before the structure is split off as a
separate section with the previous rule; when it ends later, the part after
it is split off the same way. The structure thus gets its own section (for
example a 1 x 1 font at the top and the playfield as a picture below it).
When there would be more than 16 sections, the section is not split, the
suggestion applies to the whole section and the message says so.

When the suggestion equals a preset (**1 x 1**, **2 x 2 rows**, **2 x 2
columns**), the section with the structure gets the preset, otherwise
**Custom** with the suggested values. A green message below the table says
what was set, for which range of codes and from how many cell pairs the
suggestion came. When the suggested block is
wider than the sheet, the sheet width also changes to the smallest of 16,
32, 40 that holds the block, and the message says so. The suggestion uses the current screen snapshot (the frozen one
when the view is frozen).

To find anything, the objects of the section must be visible on the screen:
run the program to a place where it draws them (freeze the view if needed)
and then press the button. When there are no such cells on the screen (or
only tiles with the same code), the panel says **Nothing on the screen to
learn from in this section.** and leaves the rule unchanged. The result is
only a suggestion: the values can still be edited by hand, and one object on
the screen does not have to match all characters of the section.

Because only codes that appear on the screen exactly once are counted, two
identical objects (with the same codes) are not counted at all. The panel
may then say **Nothing on the screen to learn from in this section.** even
though the objects are visible; a screen where such an object appears only
once helps.

Example: a game that draws its playfield as a bitmap of mutually different
characters stored by columns (the code of the cell below is 1 higher, the
code of the cell to the right higher by the number of characters per
column) gets one large block with the width and height of the playfield,
with an increment of 1 down and the number of characters per column to the
right. The playfield gets its own section starting with its first character,
so the sheet shows it as it is on the screen.

The **CHARACTER** card shows the section of the character, for example
`2 of 3, 2 x 2 columns`.

In the configuration the layout is in the section `[PCG_EDITOR_UI]`: the
width in `layout_width` and the sections in `layout_sections` as text, for
example `000:1x1;100:2x2c;200:c2,2,16,1` (section start in hexadecimal,
`1x1`, `2x2r`, `2x2c` or `c<W>,<H>,<Step right>,<Step down>`). A
configuration from an older version without `layout_sections` uses the
previous grouping option (`layout_group`) as a single section.


## Selection

- A click on a character selects one character.
- Dragging the mouse selects a rectangle of sheet **positions** (not a
  continuous range of codes).
- A double click on a character switches to the **Canvas** view (the
  selection on the canvas).
- The selection has an outline in the accent color with a black line on
  both sides.

### SELECTION card

A magnified preview of the selection (at most 8 x 8 characters; a larger
selection is not drawn). Characters large enough show their code in the
corner. Below the preview:

- **Copy bytes** - copies the bytes of all selected characters to the
  clipboard, one line per character in the form
  `04C: B 00 00 18 ... | R ... | G ...` (B, R, G = planes 1, 2, 3).
- **Show in Memory Browser** - opens the Memory Browser on the row of the
  selected character: with the view **Color** and **Blue** in plane 1 (PCG
  bank 1), with **Red** in plane 2 and with **Green** in plane 3.
- **New sprite from selection** - creates a sprite from the rectangle of
  selected positions (empty places of the sheet = empty cells) and switches
  to the Sprites tab. A selection larger than 40 x 25 has the button
  disabled.
- **Export...** - exports the selected characters (along the rows of
  positions, without empty places) as assembler source or hex, see the
  section **Exporting sprites and characters**. A selection of empty places
  only has the button disabled.

### PALETTE card

Eight palette swatches (with **Identity**, color i for index i). The
tooltip of a swatch shows the value of the entry and the RGB. Swatch 0
shows the color of palette entry 0, which the machine uses for text with
color 0; PCG dots with index 0 are transparent all the same. The card is
read-only.

### CHARACTER card

Data of the first selected character: the field **Character**
(hexadecimal, with the decimal value next to it; typing a number and Enter
selects that character and scrolls the sheet to it), **Address** (address
in the 0D000h window), **On screen** (number of screen cells), **Section**
(the number of the section and its block rule) and a table of the bytes of
the three planes (column **Hex**).


## Keys

They work when the sheet has the focus (after a click into the sheet). While
the PCG Editor window has the focus, keys are not sent to the emulated
computer. The editing keys are in the section **Editing**, the keys of the
map and of the sprite preview in the sections of their tabs.

| Key | Function |
|---|---|
| arrows | Move the selection by one position |
| Shift + arrows | Extend the selection to a rectangle |
| Home / End | Start / end of the sheet row |
| PgUp / PgDn | Move by the height of the visible part of the sheet |
| Ctrl+G | Focus the field **Character** |
| Ctrl+C | **Copy bytes** and also copy the selected characters to the window clipboard (paste with Ctrl+V, section **Editing**) |
| Enter | Switch to the **Canvas** view (the selection on the canvas) |
| F | **Freeze** (on / off; nothing in Project mode) |
| Esc | Closes the window (an open menu or dialog closes first) |
| Ctrl + mouse wheel | Zooms the sheet in or out by 1 (works with the cursor over the sheet, even without focus) |


## Export PNG

The button **Export PNG...** opens a dialog:

| Option | Meaning |
|---|---|
| **What** | **Whole sheet** or **Selection** (the selection rectangle) |
| **Scale** | Zoom 1x to 8x (image pixels per character dot) |
| **Grid** | A 1 pixel line between characters |
| **Transparent background** | Off (default): transparent dots and empty places are black in the image. On: they stay transparent |

The image has the same layout, view and palette as the sheet in the window;
highlights and the selection are not drawn into it. The button **Save...**
opens the file chooser. A write error is reported by the dialog **Export
Failed**, success by the status line.

Export PNG is an image for viewing; to save a set that can be loaded back,
use **Save characters...** (section **Character set**).


## Editing

Characters are edited in the sheet selection. There are two kinds of
edits:

- **geometric** edits (drawing, flips, rotation, shift) treat the
  selection as one area of dots and work for a selection of **at most
  8 x 8 characters**; with a larger selection the status line says
  `Select at most 8 x 8 characters to edit them.`;
- **per character** edits (clear, invert, copy, paste, swap) work for any
  selection.

Each edit is one undo step (section **Undo**). Empty places of the sheet
are not edited.

### Canvas view

The switch **Sheet | Canvas** at the start of row 2, a double click on a
sheet character or **Enter** in the sheet turns the left part of the
window into the **canvas**: the sheet selection drawn with big dots on a
black background, the characters placed as in the sheet. Dots with index 0
are transparent (black), empty places of the sheet have the card color. A
thin grid separates the dots (from 6 screen pixels per dot, option
**Grid**), a stronger line the characters; large enough characters show
their code in the top left corner. An outline marks the dot under the
mouse and the middle of the status line shows its coordinates, the
character code and the index (`x 12  y 5  0x04D  index 6`). The canvas
draws the indexes in the colors given by the **Palette** option, like the
sheet in the **Color** view; it always edits the index (all three planes
at once).

In the Canvas view the right column shows the cards **COLORS** (colors A
and B), **CHARACTERS** (the small sheet; a click selects a character,
Shift + click extends the selection) and **CHARACTER**.

Row 2 in the Canvas view:

| Item | Function |
|---|---|
| **Sheet**, **Canvas** | View switch |
| tools | **Pencil** (B), **eraser** (E), **fill** (G), **rectangle** (U), **line** (L), **color picker** (I) |
| flips, rotation | **Flip horizontally** (H), **Flip vertically** (V), **Rotate clockwise** (R; square selection only) |
| shift | Shifts the content of the canvas by one dot left, right, up, down (Ctrl + arrows); the dot that falls out comes back on the other side |
| invert | A menu with three planes (**Blue**, **Red**, **Green**) and the button **Invert**: flips the bits of the chosen planes of all selected characters. The choice of planes is kept for Ctrl+I |
| clear | Sets all three planes of the selected characters to zero (Delete) |
| swap | Swaps the bytes of the two selected characters (only a selection with two characters); references to the characters in VRAM do not change |
| copy, paste | Copies the selected characters to the window clipboard (Ctrl+C) and pastes them (Ctrl+V), see below |
| **Undo**, **Redo** | Step back and again; the tooltip tells what will be undone |
| **Zoom** | **Fit** (the largest whole number of screen pixels per dot at which the canvas fits, at most 64) or a fixed 4 to 48 px per dot (at UI scale 100 %; it is multiplied by the scale); **Ctrl + wheel** over the canvas changes the option by 1 |
| **Grid** | Grid between dots |
| **Palette** | The same option as in the Sheet view |

When the selection has no character or is larger than 8 x 8, the left part
shows an explanation instead of the canvas and the canvas tools are
disabled.

### Mouse on the canvas

- The **left button** draws with **color A**, the **right** one with
  **color B**; the eraser always uses index 0.
- The **pencil** and the **eraser** draw by dragging: the dots between two
  mouse positions are joined by a line, so a fast stroke has no gaps. The
  whole stroke is one undo step.
- The **fill** fills a connected area of dots with the same index
  (neighbours left, right, up, down); it does not cross empty places of the
  sheet.
- The **rectangle** and the **line** are dragged from the point where the
  button was pressed; while dragging the canvas shows a semi-transparent
  preview, and the characters change only when the button is released. A
  rectangle with **Shift** held at release is filled. **Esc** while
  dragging cancels the preview (the window does not close).
- The **color picker** takes the index of a dot into color A (left button)
  or B (right). **Ctrl + click** with another tool works as the color
  picker.

### Colors A and B

The **COLORS** card shows eight swatches of the indexes 0 to 7 in the
colors given by the palette option; index 0 (transparent) is a
checkerboard. A left click on a swatch sets color A (outline in the accent
color), a right click color B; the labels under the swatches and the card
title (`A 7  B 0`) show which index is A and which is B. The tooltip of a
swatch tells which machine color the index gets.

### Window clipboard

**Ctrl+C** (or the copy icon) stores the rectangle of the sheet selection
with its characters in the window clipboard and also puts the **Copy
bytes** text on the system clipboard. **Ctrl+V** (or the paste icon) pastes
the characters from the window clipboard from the top left corner of the
selection in the same shape and selects the pasted rectangle. Clipboard
positions that were empty places of the sheet and target empty places are
skipped. When the shape would go past the edge of the sheet, nothing is
pasted and the status line says so. There is one window clipboard for Live
and Project mode (so characters can be moved from a project to the machine
and back), at most 1024 positions, and it is not saved.

### Editing keys

They work when the PCG Editor window has the focus, no field is being
edited, no menu is open and no stroke is in progress on the canvas. While
editing is off (section **Writing to the machine**) only the arrows and
Ctrl+C work.

| Key | Function | View |
|---|---|---|
| Ctrl+Z | Undo | both |
| Ctrl+Y, Ctrl+Shift+Z | Redo | both |
| Ctrl+C | Copy bytes and copy the characters to the window clipboard (in the Sheet view with the sheet focused) | both |
| Ctrl+V | Paste the characters from the top left corner of the selection | both |
| Delete | Clear the selected characters | both |
| Ctrl+I | Invert the planes chosen last in the invert menu (all three by default) | both |
| H, V, R | Flip horizontally, vertically, rotate (selection up to 8 x 8) | both |
| Enter | Switch to Canvas | Sheet |
| B, E, G, U, L, I | Tool | Canvas |
| X | Swap colors A and B | Canvas |
| 0 to 7 (also on the numeric keypad) | Color A; with Shift color B | Canvas |
| arrows, Shift + arrows | Move and extend the selection as in the sheet | Canvas |
| Ctrl + arrows | Shift the canvas content by one dot | Canvas |
| Esc | While dragging a rectangle or a line, cancels the preview; otherwise closes the window | both |

The digits on the top row of the keyboard may not give digits without
Shift on every keyboard layout (for example the Czech one); then use the
numeric keypad.


## Writing to the machine

In **Live** mode every edit goes to the machine at once: all changed
characters (all three planes) in one debugger action between two
instructions, so the program never sees a half-written character. In a
pause it is written immediately, while the emulation runs at the end of
the frame; a pencil stroke is written as it goes, once per window frame.
After the write the emulator screen is redrawn, so the change shows at
once even when the program draws nothing. The write is a debugger write
(as in the Memory Browser): it does not trigger write breakpoints and it
goes to the RAM Write Log.

The program in the machine can overwrite an edited character at any time;
the window does not guard against that (the **Changed** mark shows it).

Editing is **off** when the window has no valid PCG data and in Live mode
while **Freeze** is on: a frozen view does not show the machine that would
be written. The tools are then disabled with the tooltip `Unfreeze the view
to edit.` and the editing keys do nothing. When writing to the machine
fails, the status line shows `Writing to the machine failed.` and no undo
step is made. When the write fails in the middle of a pencil stroke, the
stroke ends and its undo step holds only what had been written to the
machine.

In **Project** mode (section **Project**) the project is edited, not the
machine. The button **Write to machine...** in row 1 (left of **Back to
Live**) writes it to the machine: the dialog says how many characters of
the project differ from the machine and offers the option **Also write
the palette (port 0xF1)** (off by default). **Write** writes the differing
characters and, if chosen, the eight palette entries of the project. The
write is one undo step in the Live history (with the palette when it was
written), so Ctrl+Z undoes it after **Back to Live**. Write to machine does
not write the screen (VRAM) or port 0F0h.


## Undo

Live mode and Project mode each have their own history of steps. A step is
one edit (a whole pencil stroke, one fill, one paste, one loaded set, one
Write to machine). The history keeps only the changed characters, at most
about 8 MB per mode; the oldest steps drop out then.

- **Ctrl+Z** / the **Undo** icon undoes a step, **Ctrl+Y**,
  **Ctrl+Shift+Z** / the **Redo** icon redoes it. A new edit drops the
  steps that could be redone.
- In Live mode a step is undone by writing to the machine. When the program
  has changed some character of the step in the meantime, the step is done
  anyway and the status line warns how many characters it was. When undoing
  a Write to machine with the palette writes the characters but not the
  palette, the step counts as done (the characters in the machine are
  restored) and the status line shows an error.
- The Live history survives closing the window; the project history is
  cleared by Open project... and Back to Live. The history is not saved to
  files.


## Character set

The buttons **Load characters...** and **Save characters...** (icons in
row 1 left of **Open project...**) load or save characters in one of three
formats described in [pcg_charset.md](formats/pcg_charset.md):

| Format | Content |
|---|---|
| **Binary by planes** | Three blocks: the blue, red and green plane of the chosen characters (the whole set is 3 x 2000h bytes) |
| **Binary by characters (24 bytes each)** | For each character 8 bytes of the blue, 8 of the red and 8 of the green plane |
| **PNG sheet (32 x 32 characters)** | An image 256 pixels wide, character c at position (c mod 32, c div 32), index 0 transparent |

**Save characters...** opens the dialog **Save Characters**: **Format**,
for BIN **From** (the first character, in hex) and **Count** (the number
of characters), for PNG **Palette** (Machine or Identity; the window option
by default). The data the window shows is saved (the project in Project
mode). When the image would not tell which index a dot has (two indexes
have the same color, or an index is black), the dialog warns and suggests
the Identity palette. **Save...** opens the file chooser.

**Load characters...** opens the file chooser (at most 4 MB) and then the
dialog **Load Characters** with the name and size of the file. A PNG is
recognised by the file content; for BIN you choose the **Format** (Binary
by planes by default; the window does not guess it from the extension) and
**From** (where the first character of the file goes), the number of
characters is the length / 24. For PNG you choose the **Palette** used to
turn the dot colors back into indexes. **Load** loads the characters into
the active mode (Live = machine, Project = project) as one undo step; only
characters that changed are written. While editing is off (Freeze), loading
does not work.

A file that cannot be loaded is refused by the dialog **Load Failed** with
the reason: the BIN length is not a multiple of 24 or is larger than the
whole set, the characters would go past code 3FFh, the image is not 256
pixels wide and 8 to 256 high in multiples of 8, a dot is partly
transparent, the color of a dot belongs to no index, or to two of them
(the dialog gives the coordinates of the dot, its color and the indexes).
The characters do not change then.


## Screen tab

The map shows the 40 x 25 screen cells the way the machine composes them:
text from the character generator (CG-ROM) with the colors of the
attribute, PCG characters over or under it according to the priority (bit 1
of port 0F0h) and the final dot color through the palette (port 0F1h). Only
the first 1000 cells of the VRAM count.

The map is composed from a **state snapshot at one moment**, not from the
picture on the monitor. Raster effects (a change of the palette or of port
0F0h in the middle of a frame) do not show in the map; the emulator picture
may differ.

### Row 2

| Item | Function |
|---|---|
| **Zoom** | **Fit** (the default), **Fit width** or 1x to 8x; the dots are square (whole multiples). **Ctrl + mouse wheel** over the map zooms in or out by 1 as with the sheet; the zoom of the sheet does not change |
| **Layers** | **All** = the picture of the machine; **PCG** = only PCG characters in cells with PCG enabled (index 0 and cells without PCG are black), regardless of bit 0 of port 0F0h; **Text** = only the text (foreground and background from the attribute) |
| **Palette** | The same option as in the Characters tab (**Machine** / **Identity**) |
| **Show: Grid** | Thin lines between the cells (from zoom 2x) |
| **Show: PCG cells** | Dims the cells without PCG enabled |
| **Grab from screen** | Creates a sprite from the rectangle of selected cells (section **Sprites tab**) |

Above the map are the cell column numbers by 5 (0, 5, ..., 35), on the left
the row numbers by 5 (0 to 20). Cells with PCG enabled whose character is
selected in the sheet have an amber outline (the occurrences of the
character on the screen).

The notices are as with the sheet: the PCG layer is off, and the palette
has a single color (in all layers, because the palette colors the text too).
In Project mode without a screen the notice **The project has no screen.**
appears and the map is empty.

### Cell selection and keys

A click selects a cell, dragging a rectangle of cells. A click on a cell
with PCG enabled also selects its character in the sheet (and the
CHARACTER card shows it); a click on a cell without PCG does not change the
sheet selection. The tooltip over a cell shows the coordinates and the
index, the text code and the attribute and the PCG code (or **PCG off**). A
right click on a cell opens a menu with breakpoints (section
**Breakpoints**).

With the map focused: the arrows move the active cell, Shift + arrows
extend the rectangle, **F** freezes the view, Esc closes the window.

### Right column

- The **CELL** card (`x 17  y 12` in the title) for the active cell:
  **Index**, **Address** (0D000h + index), **Text** (code and CG-ROM set),
  **Colors** (foreground and background), **PCG** (code or **Off**) and
  **Priority** (**Text over PCG**, **PCG over text** or **PCG layer off**
  according to port 0F0h).
- The **CHARACTERS** card: a small sheet (zoom 1x). A click selects a
  character, dragging a character drops it onto a cell of the sprite
  preview, a right click opens a menu with a breakpoint.
- The **CHARACTER** card as in the Characters tab.


## Sprites tab

A **sprite** is a named rectangle of W x H cells (1 to 40 x 1 to 25); each
cell holds the code of a PCG character or is empty. A sprite holds only
**codes**: the drawing comes from the data the window shows right now (the
live machine, a frozen view or a project). Sprites live only in the window:
without saving a project they are lost when the emulator exits. There can
be at most 256 sprites; a name has 1 to 31 bytes and is unique in the list
(on a clash `_2`, `_3`, ... is added).

A sprite is created in three ways (it is always added to the end of the
list, becomes active and the window switches to Sprites):

1. **Grab from screen** in the Screen tab: from the selected cells of the
   map; a cell with PCG enabled gives its code, a cell without PCG is empty.
2. **New sprite from selection** in the SELECTION card of the Characters
   tab: from the rectangle of selected sheet positions; empty places of the
   sheet are empty cells.
3. The button **+** below the list: the dialog **New Sprite** with a name
   and a size (**Width**, **Height**); the sprite is empty.

### List

On the left is the list of sprites with a preview, the name and the size.
A click selects the active sprite, a double click renames it in the row. A
right click on a row offers **Rename**, **Duplicate** (a copy named
`<name>_copy` right after the original), **Delete** (with confirmation),
**Move up** and **Move down**. The icon buttons below the list do the same.

### Preview and composing by hand

In the middle are the fields **Name** and **Size** (W x H; shrinking removes
cells on the right and at the bottom) and the preview of the active sprite.
**Zoom** (Fit, Fit width, 1x to 8x, Ctrl + wheel), a grid between the cells
from 2x, empty cells have the window background color, and cells at least
48 pixels wide show the character code in the corner. Row 2 of the toolbar
has **Zoom**, **View** and **Palette** (the view and the palette are shared
with the sheet).

- A click on a cell makes it active (cell cursor); a cell with a code also
  selects its character in the sheet.
- **Put character** (Enter with the preview focused) puts the active
  character of the sheet into the active cell.
- **Clear cell** (the Delete key) empties the cell.
- A character can be **dragged** into a cell with the mouse from the
  CHARACTERS card on the right.
- The arrows move the active cell.

On the right are the cards **SPRITE** (name, size, number of different
characters, button **Export...**), **CHARACTERS** and **CHARACTER**.


## Exporting sprites and characters

The button **Export...** in the SPRITE card (the active sprite) or in the
SELECTION card (the selected characters of the sheet) opens the dialog
**Export**:

| Option | Meaning |
|---|---|
| **Source** | What is exported (the sprite and its size, or the number of selected characters) |
| **Format** | **ASM by character**, **ASM by plane**, **Hex (24 bytes per character)**, for a sprite also **PNG image** |
| **Label** | The ASM label (default: the sprite name, for a selection `pcg_selection`). Characters other than `A-Z a-z 0-9 _` become `_`, a name not starting with a letter gets the prefix `pcg_`, at most 31 characters; the hint below the field shows the resulting label |
| **Include cell map** | ASM of a sprite only: the cell map before the data (on by default) |
| **Scale**, **Grid**, **Transparent background** | PNG only: as with the sheet export |

Buttons: **Cancel**, **Copy** (text to the clipboard; disabled for PNG) and
**Save...** (file chooser; extension `.asm`, `.txt` or `.png` by format).
The data come from what the window shows right now. For a sprite its
different characters are exported in the order of their first occurrence
along the rows, for a selection the characters along the rows of positions
without empty places.

Numbers are hexadecimal with the suffix `h` and a leading zero when the
number would start with a letter (`9Fh`, `0A0h`, `0FFFFh`). The bytes of
each plane go from the top row of the character, bit 7 is the left dot; the
planes in the order 1 (blue), 2 (red), 3 (green). The ASM output
(directives `DB` and `DW`) is intended for pasmo and similar assemblers;
assembling with a particular assembler has not been verified.

**ASM by character** (sprite `hero` with one character, without the map):

```
; PCG characters for Sharp MZ-1500, exported by PCG Editor
; 1 character, 24 bytes each: plane 1 (blue), plane 2 (red), plane 3 (green),
; 8 bytes per plane from the top row, bit 7 = left dot

hero_chars:
; 04Ch
        DB      00h,00h,18h,18h,00h,00h,00h,00h ; blue
        DB      3Ch,7Eh,0FFh,0FFh,0FFh,0FFh,0DBh,91h ; red
        DB      00h,00h,24h,24h,00h,00h,00h,00h ; green
```

**ASM by plane** with the same character has, instead of the block
`hero_chars`, three blocks `hero_blue`, `hero_red`, `hero_green` with one
`DB` line per character. The cell map of a 2 x 2 sprite (empty cell
`0FFFFh`):

```
hero_map:                       ; 2 x 2 cells, row by row, 0FFFFh = empty cell
        DW      004Ch,004Dh
        DW      006Ch,0FFFFh
```

**Hex (24 bytes per character)**: one line per character, the code and 48
hex digits in the order blue, red, green:

```
04C: 00001818000000003C7EFFFFFFFFDB910000242400000000
```

The export offers no lines for the `FONT$` command of the MZ-1500 BASIC:
the order of the planes in the `FONT$` string has not been verified yet.


## Project

**Save project...** saves to a project file (extension `.mzpcg`, JSON
content) the data the window shows right now: the three PCG planes, the
palette (port 0F1h), port 0F0h and the VRAM 0D000h to 0DFFFh (the screen),
then the sheet layout (width and sections) and all sprites. The format is
described in [pcg_project.md](formats/pcg_project.md).

**Open project...** opens a project file. When the window has sprites with
unsaved changes or edited project characters, it asks first whether to
replace them. After opening:

- the sprites and the sheet layout come from the project (the first sprite
  is active);
- the window is in **Project mode**: the sheet, the map, the sprites and
  the export draw the data of the project instead of the machine (the
  display color table and the CG-ROM come from the machine); above the
  content is the notice **Showing the project ..., not the machine.** with
  the button **Back to Live** and the status line shows **Project** on the
  right;
- freezing does not work in Project mode;
- editing (section **Editing**) and loading a character set change the
  characters of the project, not the machine; **Write to machine...**
  writes them to the machine (section **Writing to the machine**); Save
  project... saves the edited characters too;
- in Project mode the configuration (.ini) keeps the sheet layout the
  window had before the project was opened, not the layout of the project.

**Back to Live** (in the notice or in the toolbar instead of Freeze) returns
the window to the machine; the sprites stay and the sheet gets back the
layout it had before the project was opened (layout changes made in
Project mode are dropped; save the project to keep them). When the project
has unsaved edited characters, the window asks first whether to discard
them (**Discard**). Switching the mode does not mark characters as changed
(the Changed count starts from zero).

A file that is not a project, is damaged or comes from a newer version of
the emulator is refused with an explanation in a dialog and nothing
changes; a file larger than 4 MB is not read. An invalid sheet layout in an
otherwise good project is skipped and the status line says so.


## Breakpoints

A right click offers a breakpoint on CPU writes:

| Where | Item | What the breakpoint catches |
|---|---|---|
| sheet, CHARACTERS card | **Break on write to this character** | a write to any of the 24 bytes of the character (8 addresses 0D000h + 8 * code to + 7) while any PCG plane is mapped in the 0D000h to 0EFFFh window |
| map | **Break on write to this cell** | a write to the PCG code of the cell (0D400h + index) and to the byte with bits 9 and 8 of the code and the PCG enable (0DC00h + index) while VRAM is at 0D000h |
| map, cell with PCG | **Break on write to its character** | as for a character, for the character of the cell |

The three PCG planes share the same addresses and port 0E5h selects the
plane; the breakpoint therefore catches a write to any plane and a single
plane cannot be chosen. The breakpoint is created in the debugger as an
ordinary memory write breakpoint (it shows in the Breakpoints window, which
does not open by itself); the status line reports its number. When the
same write breakpoint (same address, range end or mask and zone) already
exists, no second one is created and the status line gives the number of
the existing one, even if it is disabled. Like any
write breakpoint it slows the emulation down while it exists. Writes by the
debugger (Memory Browser, MCP, editing in this window) do not trigger it. The breakpoint concerns
the machine even when the window shows a project.


## MCP tools

The character sheet as PNG, bytes and dots of characters, the screen map
and the block rule suggestion are also available to AI clients through the
MCP tools `emu_pcg_*`; they compose pictures by the same rule as this window
and the window does not have to be open. `emu_pcg_chars_write` writes
characters into the machine. The window itself can be controlled with the
tools `emu_pcg_window_get`, `emu_pcg_window_set` and `emu_pcg_window_action`
(tabs, selection, layout, sprites, project, export to a file, undo); the
actions go the same way as the buttons of the window and work only in the
emulator with its window. See the
[MCP tools overview](../mcp-server/tools-overview.md), section
**MZ-1500 PCG tools**.

## Relation to other windows

| What you need | Where to find it |
|---|---|
| Overview of all PCG characters in color | **PCG Editor** (this window) |
| Drawing and editing characters | **PCG Editor**, **Canvas** view |
| Raw bytes of the planes, editing bytes | **Memory Browser**, regions PCG bank 1 to 3 (right click -> **Show in PCG Editor** jumps to the character) |
| PCG mapping to CPU addresses, palette, PCG mode | **GDG State** |
| Characters of the CG-ROM the text is drawn from | **Character Generator**, see [character-generator.md](character-generator.md) |
