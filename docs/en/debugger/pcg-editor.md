# PCG Editor - PCG character viewer (MZ-1500)

The **PCG Editor** window shows all **1024 user PCG characters**
(Programmable Character Generator) of the MZ-1500 at once, in the colors
they have on the screen. MZ-1500 games build most of their graphics from
PCG characters; the window shows which characters a program has defined,
which it uses right now and which are changing.

Each character has 8 x 8 dots in three planes: plane 1 is the blue
component, plane 2 red and plane 3 green. The three bits of a dot give the
**color index 0 to 7**, which the palette (port 0F1h) turns into one of 8
colors. **Index 0 is transparent**: the text under it shows on the screen.

For now the window is **read-only** (tab **Characters**). The tabs
**Screen** and **Sprites** are prepared for later versions and are disabled
now.

The window is available **on the MZ-1500 only**.


## Opening

- Menu **Debugger -> Chips -> PCG Editor**.
- Keyboard shortcut **Alt+Shift+X**.
- From the Memory Browser: in the region **PCG bank 1**, **2** or **3**,
  right-click a byte -> **Show in PCG Editor**. The window opens and selects
  the character the byte belongs to.

The position and size of the window and the toolbar options (sheet layout
including sections, zoom, view, palette, highlights) are kept between runs
of the emulator
(configuration section `[PCG_EDITOR_UI]`). Freeze is not kept.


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
and its position in the sheet, and on the right **Live** or **Frozen**.


## Toolbar

### Row 1

| Item | Function |
|---|---|
| **Characters** | Tab of the character viewer |
| **Screen**, **Sprites** | Prepared tabs, disabled for now |
| **Freeze** | Freezes the view: the window stops updating and keeps the last state. A frozen view has an amber frame around the sheet and the button says **Frozen**. Shortcut **F** |
| **Export PNG...** | Saves the sheet or the selection as a PNG image, see below |

### Row 2

When the window is narrow, the groups of items wrap to the next line as a
whole.

| Item | Function |
|---|---|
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
computer.

| Key | Function |
|---|---|
| arrows | Move the selection by one position |
| Shift + arrows | Extend the selection to a rectangle |
| Home / End | Start / end of the sheet row |
| PgUp / PgDn | Move by the height of the visible part of the sheet |
| Ctrl+G | Focus the field **Character** |
| Ctrl+C | **Copy bytes** |
| F | **Freeze** (on / off) |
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


## Relation to other windows

| What you need | Where to find it |
|---|---|
| Overview of all PCG characters in color | **PCG Editor** (this window) |
| Raw bytes of the planes, editing bytes | **Memory Browser**, regions PCG bank 1 to 3 |
| Editing one character in one plane | Memory Browser -> right click -> **Edit glyph (single plane)...** |
| PCG mapping to CPU addresses, palette, PCG mode | **GDG State** |
