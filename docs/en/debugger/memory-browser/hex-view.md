# Memory Browser - Hex view

Core hex viewer + editor with 10 encodings, navigation, edit modes and
per-byte metadata (recently edited badge, PC/SP row, symbol overlay,
annotation indicator, bookmark marker).

## Menu bar

The window has the menus **File** (Load BIN..., Save BIN...), **Edit**
(Edit Mode, Clear Edited Marks, Fill at Cursor..., Undo, Redo, Freeze
Byte, annotations, Insert Character...) and **View** (Encoding, Bytes per
Row, ASCII Column, PC Row, SP Row, Origin Labels, Regions Panel, Layers
Panel, Search). The full list is in the [overview](README.md#menu-bar).

At the right end of the menu bar there are flat buttons:

```
File  Edit  View                 [^][v] Page N of M  [R Regions][L Layers]
```

- **previous / next page** (chevron up / down; a page is 16 rows, the
  same as PgUp / PgDn) and the text **Page N of M**
- the **Regions** and **Layers** panel toggles - a toggle that is on has
  a tinted background and a blue line at its bottom

In a narrow window the text **Page N of M** is hidden first (it is then
the second line of the tooltip of the page arrows), then the labels of
**Regions** and **Layers** (the icons stay and the name is the first line
of their tooltip).

View options:

- **View > Encoding >** - 10 encodings for the ASCII column (see below)
- **View > Bytes per Row >** - 8 / 16 / 32 (default 16)
- **View > ASCII Column** - toggle the ASCII column to the right of hex
- **View > PC Row** / **SP Row** - highlight rows containing Z80 PC / SP
- **View > Origin Labels** - toggle per-row physical origin label (see
  [layers-regions](layers-regions.md))

PC Row, SP Row and Origin Labels make sense only in the Logical Z80
region; in the other regions the items are disabled.

## Toolbar

One row under the menu bar:

```
[Region v] Go to [0x____][_____][->] [pen] [mag]
```

- **Region drop-down** - regions in groups with their names (e.g.
  `Logical Z80`, `User RAM`, `Prohibited shadow`, `Ramdisk PEZIK 0x68`).
  Next to it, depending on the region: for Memext a **RAM / FLASH**
  drop-down and a **Bank** drop-down, for Ramdisk STD and PEZIK a
  **Bank** drop-down, for an expansion device a drop-down of the device
  regions. See [layers-regions](layers-regions.md) for details.
- **Go to** - two linked fields for one address: hex on the left (the
  `0x` prefix is inside the field) and decimal on the right. Typing does
  not move the cursor; **Enter** in either field or the **Go** button
  (arrow icon) moves the cursor to the address. The value always stays
  inside the region - an address beyond its end cannot be entered.
- **Edit** toggle (pencil icon) - when on, the button is highlighted with
  a line at its bottom. Disabled in a read-only region. F2 does the same.
- **Search** toggle (magnifier icon) - opens the search panel and puts
  the keyboard focus into the pattern field (see [search](search.md)).
  Ctrl+F does the same. It is the last item of the toolbar; paging and
  the panel toggles are in the menu bar (see above).

The cursor address is shown in the status line.

## Hex table

Per-row layout (default 16 B/row):

```
| AAAA: | XX XX XX XX | XX XX XX XX | XX XX XX XX | XX XX XX XX  | ASCII... |
```

- **Address column** - adaptive hex width (4 digits for < 64 KB, 6 for
  < 16 MB, 8 for larger). Address = offset within the region.
- **Mark column** (1 char) - indicator character: '\*' = bookmark, 'P'
  = Z80 PC, 'S' = Z80 SP, '!' = freeze (= see Layers panel for details)
- **HEX column** - bytes split into groups of 4 by a `|` separator for
  readability. Per-byte custom BG color from the Layers panel (CDL X/R/W,
  Heatmap, etc.).
- **ASCII column** - per byte UTF-8 glyph according to the active
  encoding. Non-printable = `.`.

Colours: the address and the cursor are amber, the cursor while editing
is red, the ASCII column is grey, the PC row has a blue tint, the SP row
a green tint, recently edited bytes have an amber underline and symbol
labels are amber.

Render: virtualized - smooth scrolling even for the 16 MB Ramdisk.

## Encodings (10)

| ID | Encoding | Description |
|----|----------|-------|
| 0 | **Raw** | Printable ASCII 0x20-0x7E, otherwise `.` |
| 1 | Sharp MZ ASCII (EU) | Sharp MZ EU charset -> ASCII (1B per glyph) |
| 2 | Sharp MZ ASCII (JP) | Sharp MZ JP charset -> ASCII |
| 3 | Sharp MZ UTF-8 (EU) | Sharp MZ EU -> UTF-8 (multi-byte glyphs with diacritics) |
| 4 | Sharp MZ UTF-8 (JP) | Sharp MZ JP -> UTF-8 (incl. katakana) |
| 5 | Sharp MZ EU CG1 | MZ ASCII -> video code -> mzglyphs EU bank 1 (= live emu display look) |
| 6 | Sharp MZ EU CG2 | MZ ASCII -> video code -> mzglyphs EU bank 2 (= graphics chars) |
| 7 | Sharp MZ JP CG1 | ditto JP bank 1 |
| 8 | Sharp MZ JP CG2 | ditto JP bank 2 (= katakana / hiragana glyphs) |
| 9 | **KOI8-CS (Czech/Slovak)** | 8-bit encoding in the Sharp MZ CP/M ecosystem, full Czech diacritics |

The encoding is chosen in **View > Encoding >**.

CG variants (5-8) render **actual MZ CG-ROM bitmaps** via the
`mzglyphs.ttf` font in the PUA range U+E100-E4FF - i.e. you see what
would be displayed on the MZ screen in text mode.

KOI8-CS (9) - uses the full Cousine font (= contains Latin Extended-A
for c, d, e, z, s, r, u, n, ...). The SAPO-P scroll text is in KOI8-CS.

Changing the encoding **does not recompute the input across encodings**
(= silently aborts an active edit).

## HEX editing

In Edit mode + HEX sub-mode (default after F2):

- Cursor position in the hex column, half-byte nibble position
- Keys **0-9** / **A-F** write a nibble (high -> low -> next byte)
- Keypad **0-9** keys too
- Amber underline (= "recently edited" badge) appears per edited byte
- No modifiers (Ctrl/Alt/Super = skip, collides with shortcuts)

The write goes straight into memory - for VRAM regions it immediately
reflects in the video output. Per-byte undo push (max 10 levels per
region).

## ASCII editing

Tab switches to ASCII sub-mode (= label "Mode: ASCII (Tab to switch)"
in the status line, red caret under the glyph).

- Accepts **raw printable 7-bit ASCII 0x20..0x7E** directly from the
  keyboard (= letters, digits, punctuation, space)
- Non-ASCII chars (Czech diacritics, Kanji, MZ CG glyphs) **silent skip**
- For special characters use the **Char Inserter** window (**Edit >
  Insert Character...**, see [search](search.md))

## Click in hex / ASCII column

- **LMB in the HEX column** -> cursor jumps to the clicked byte +
  edit_mode = HEX
- **LMB in the ASCII column** -> cursor jump + edit_mode = ASCII
- **RMB in either** -> context menu of the byte:

| Item | Note |
|------|------|
| **Add Bookmark** | Only in the Logical Z80 region, see [layers-regions](layers-regions.md) |
| **Show in Memory Map** | Only in the Logical Z80 region, see [layers-regions](layers-regions.md) |
| **Freeze Byte (= 0xNN)** / **Unfreeze Byte** | See [edit-tools](edit-tools.md) |
| **Insert Character...** | Shown only with Edit on |
| **Show in PCG Editor** | Only in the MZ-1500 PCG region: opens the PCG Editor window on the character under the cursor, see [PCG Editor](../pcg-editor.md) |
| **Edit glyph (single plane)...** | Only in the MZ-1500 PCG region, see [diff-pcg](diff-pcg.md) |
| **Who wrote this byte?** | Only in the regions the RAM Write Log covers, see [RAM Write Log](../ram-write-log.md) |
| **Find Last Write in History** | Only in the Logical region, in pause with the step-back history: tells which instruction wrote to the address last and what (the machine state does not change), see [replay](../../replay.md) |
| **Go to Last Write** | The same, and the machine goes back before the writing instruction (a step forward performs the write) |
| **Add Annotation...** / **Edit Annotation...** | See [edit-tools](edit-tools.md) |
| **Delete Annotation** | Only when the byte has an annotation |
| **Fill at Cursor...** | Disabled when the region cannot be written; unlike the Edit menu it does not need Edit on |
| **Undo (N levels)** / **Redo (N levels)** | Ctrl+Z / Ctrl+Y shown on the right; disabled when the region cannot be written or there is nothing to undo / redo |

## Keyboard navigation

| Key | Action |
|---------|------|
| **Arrows L/R** | cursor one byte left / right |
| **Arrows U/D** | cursor one row (= bytes_per_row) |
| **PgUp / PgDn** | scroll 16 rows + move cursor |
| **Home / End** | start / end of region |
| **Ctrl+Home/End** | ditto |
| **F2** | Edit toggle |
| **Tab** | HEX <-> ASCII sub-mode (in Edit) |
| **Esc** | One step per press: cancels a running search, else closes the search panel, else turns Edit off, else closes the window |

## PC / SP rows

Only for the **Logical Z80 region** (= the 16-bit Z80 addr only makes
sense there). When enabled (**View > PC Row**, **View > SP Row**):
- **'P' marker** in the mark column on the Z80 PC row, the row has a
  blue tint
- **'S' marker** on the Z80 SP row, the row has a green tint
- The tint does not overwrite the BG layers

For non-Logical regions (RAM, ROM, VRAM, ...) the rows are not
highlighted and the menu items are disabled (= cursor.addr is an offset
in the region, not a Z80 addr).

## Status line

The bottom of the window. The first row:

- on the left the region size (`65536 B`), `R/W` or `R/O`, `mapped` /
  `not mapped`, `Z80 base 0x....`; for PEZIK additionally
  `PEZIK port 0x68, bank N, byte order native`
- the cursor: `Cursor 0x1234 = 0xC3 'C'` - the address has as many
  digits as the address column of the hex view (4, 6 or 8), then the byte
  value and its glyph in the active encoding; the encoding name is in
  the tooltip
- with Edit on: `Mode: HEX (Tab to switch)` (or `Mode: ASCII ...`)
- on the right the banking state: MZ-800 `[PROHIBITED]`, `[SCRW640]`,
  `[HICOLOR]`, `[VBANK]` when active, `MZ-700` / `MZ-800` (the mode) and
  `DMD 0x..`; MZ-700 `[PROHIBITED]` (see
  [layers-regions](layers-regions.md))

A second row appears only when needed:

- the last message - fill, Undo/Redo, write error, result of loading or
  saving a file (e.g. `Saved N bytes to file.bin`, `Loaded N bytes from
  file.bin`). Green = success, amber = warning, red = error; the message
  disappears after 5 seconds. Messages belong to the window in which the
  action happened.
- the annotation of the byte under the cursor with its colour (see
  [edit-tools](edit-tools.md))
- the KOI8-CS warning

## Recently edited badge

Amber underline beneath the HEX byte and ASCII glyph for bytes edited
in the current session. Storage per instance, max 1024 entries FIFO.
Auto-cleared on region switch (= new session). Manual clear via
**Edit > Clear Edited Marks** (disabled when there are no marks).

**Auto-unmark after undo to original**: every record holds
`original_byte` (= value BEFORE the first edit in the session). After
undo (or manual edit back to the original value) the entry is removed
and the underline disappears.

## Symbol overlay

In the ASCII column, only for the Logical Z80 region + Symbols layer
ON. If the row contains a sym_db symbol, its name is prepended as an
amber label with truncation. Hover tooltip with full name + kind +
comment.

## Annotation indicator

If the byte under the cursor has an annotation, the second row of the
status line shows its text with its colour (see
[edit-tools](edit-tools.md) for annotation details).

Additionally a **hover tooltip** above the annotated byte (HEX and ASCII
columns) shows a color swatch + addr + text.

## Bookmark marker

`'*'` in the mark column if the byte has a sym_db entry with
`kind=BOOKMARK`. LMB click behaves the same as another hex cell. The
context menu item **Add Bookmark** adds a bookmark at the cursor.

## Related

- [layers-regions](layers-regions.md) - Layers panel (CDL/Heatmap/Snapshot/Symbols/frozen bytes), Regions panel, Multi-instance
- [search](search.md) - Search engine + Pattern Builder + Char Inserter
- [edit-tools](edit-tools.md) - Edit features (undo/redo, fill, annotations, freeze, Load / Save BIN)
- [diff-pcg](diff-pcg.md) - Memory Diff window + PCG glyph editor
