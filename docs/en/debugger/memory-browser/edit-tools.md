# Memory Browser - Edit tools

Summary of Memory Browser editing tools: edit mode, undo/redo, Pattern
fill, Annotations, Freeze bytes, Load / Save BIN and visualization of
recently edited bytes. All work through the hex view, the menu bar and
the toolbar of the Memory Browser window. The items of the **Edit** menu
and of the context menu act on the byte under the cursor.

All dialogs of this page open centred over the Memory Browser window
that opened them; **Enter** confirms, **Esc** cancels.


## 1. Edit mode

Memory Browser has two basic states - **browsing** (default) and
**editing**. In edit mode the hex view accepts keyboard input and
changes are written immediately to memory.

### Turning on / off

| Path | What happens |
|---|---|
| **Key F2** | Toggle Edit mode for the active Memory Browser instance |
| **Edit toggle** (pencil icon) in the toolbar | Toggle (= equivalent to F2) |
| **Edit > Edit Mode** | Check item, the same toggle |
| **Key Esc** | Turns Edit mode off, unless a search is running or the search panel is open (Esc first cancels the search, then closes the panel) |

When Edit mode is on, the Edit toggle is highlighted with a line at its
bottom and the cursor in the hex view is red, as a visual warning that
keyboard input now alters memory contents.

For **read-only regions** (ROM, FLASH) editing is disabled - the Edit
toggle and **Edit > Edit Mode** are greyed out and F2 does not respond.
The same applies for **disconnected regions** (= region currently
unmapped in the banking scheme).

The **CG-ROM** region is not read-only: editing, fill, Load BIN and undo
change the CG-ROM of the running machine (on the MZ-700 and the MZ-1500
the text on the screen changes, the MZ-800 draws text from the CG-RAM).
When such an edit stays and when it is lost is described in the
**CG-ROM** section of the [Character Generator](../character-generator.md)
window.

The **Logical Z80** region is writable as a whole, but it shows memory
as the CPU sees it, including the ROM mapped at that moment. Typing into
a byte that the memory does not take (ROM) shows
`Edit error: 0x0000 is read-only memory, the byte did not change`; the
cursor stays and no undo level is added. The same holds for a character
inserted from the Char Inserter.

In the **Edit** menu the items **Fill at Cursor...**, **Undo**, **Redo** and **Insert
Character...** are available only with Edit mode on; while it is off,
the Edit menu items show the tooltip `Turn on Edit Mode (F2) to write
into the region.`

### Two editing sub-modes

In Edit mode there are two sub-modes depending on which column of the
hex view is active:

- **HEX sub-mode** - editing by nibbles in the hex column. Each byte
  is edited as a pair of hex digits; after the second digit the cursor
  moves to the next byte and the write is committed.
- **ASCII sub-mode** - raw 7-bit ASCII input in the ASCII column
  (0x20-0x7E), each key press = 1 byte written at the current cursor
  position. For special characters (Czech diacritics, Kanji, MZ CG-ROM
  glyphs) see the Char Inserter in [search](search.md).

Switching between sub-modes: the **Tab** key. The status line shows
`Mode: HEX (Tab to switch)` or `Mode: ASCII (Tab to switch)`.


## 2. Recently edited badge (amber underline)

Each successful byte edit adds a record into the "recently edited"
storage **per Memory Browser instance**. Edited bytes are shown in the
hex view with an **amber underline** under the hex digits and the
corresponding ASCII glyph.

### Storage parameters

- Max **1024 records per instance** (`MB_EDITED_MAX_PER_INSTANCE`),
  FIFO - the oldest is evicted on overflow
- Each record also holds `original_byte` = the byte value **before
  the first edit in the current session**

### Auto-unmark after returning to original

If a subsequent edit (typing, fill, undo, redo, Char Inserter) returns
the byte to its stored `original_byte` value, the record is removed
automatically and the underline disappears.

For multi-level undo this works correctly: a sequence A -> B -> C ->
undo to B -> undo to A returns the byte to A (= original), the badge
disappears.

### Manual / automatic clear

- **Edit > Clear Edited Marks** - manual clear for the active instance
  (disabled when there are no marks)
- **Region switch** - on switching to another region the badges are
  cleared automatically (= new session)
- **mzarch switch / shutdown** - clear across all instances

### Visual style

A thin amber underline under the hex byte and the ASCII glyph.
Deliberately thin so it does not obscure hex digit readability.


## 3. Per-byte undo / redo

Every memory change through Memory Browser pushes a pre-write snapshot
onto the **undo stack**. Stacks are per region (key = `region_kind +
sub_id`).

### Keys and menus

| Key | Action |
|---|---|
| **Ctrl+Z** | Undo - restore the previous state (per active region) |
| **Ctrl+Y** | Redo - reapply the just-undone change |

The same actions are in the **Edit** menu (only with Edit mode on) and
in the right-click context menu of the hex view, with the shortcut
shown on the right:
- **Undo (N levels)** - N = number of available levels for the region
- **Redo (N levels)** - N = number of available redo levels

After an operation the second row of the status line shows "Undo:
applied" or "Undo: nothing to undo".

### Stack limits

- **Max 10 levels per region** (`MB_UNDO_MAX_LEVELS`) - ring buffer,
  the oldest record falls off on overflow
- **Max 1 MB per snapshot** (`MB_UNDO_MAX_BYTES`) - for fill operations
  larger than 1 MB no undo record is created and the status reports
  "(undo unavailable - too large)"

### Which operations push to undo

- HEX typing (per byte = 1 push)
- ASCII typing (per byte = 1 push)
- Pattern fill (= 1 push for the whole range as a single snapshot)
- Char Inserter direct write

Load BIN does not push to undo (see 7).

Standard browser/editor behavior: **a new edit after a series of
undos discards the redo stack**.


## 4. Pattern fill

A modal dialog for bulk filling a byte range using one of 6 generators.

### Opening

**Edit > Fill at Cursor...** or right-click in the hex view -> **Fill at
Cursor...**. The Edit menu item needs Edit mode on, the context menu item only a writable region. The dialog
always fills the region of the window it was opened from (also for
Memory Browser #2 to #5).

### Fill Memory dialog

```
+-- Fill Memory -------------------------------+
| Region:  User RAM                            |
| Start:   0x1000                              |
| Mode:    [Pattern (hex)            v]        |
| Length:  [256      ]                         |
| Pattern (hex): [AA BB CC        ]            |
|   (example of the pattern)                   |
|                                              |
|                       [Cancel]  [Apply]      |
+----------------------------------------------+
```

- **Region** - name of the region that is filled
- **Start** - address of the first byte (the cursor)
- **Mode** - one of the 6 modes below
- **Length** - from 1 up to the end of the region, at most 16 MB. A
  length beyond the end of the region cannot be entered.
- by the mode: **Start value** (Increment from value), **Random seed**
  (Random) or **Pattern (hex)** with an example (Pattern)

### 6 fill modes

| Mode | Meaning |
|---|---|
| **Zeros (0x00)** | Fills with all 0x00 |
| **Ones (0xFF)** | Fills with all 0xFF |
| **Ramp (00 01 02 ...)** | i-th byte = `i mod 256` (0, 1, 2, ..., 255, 0, 1, ...) |
| **Random** | Pseudo-random (seeded xorshift32; seed = 0 means "derive from time") |
| **Pattern (hex)** | Repeated hex pattern from user string (max 64 bytes per pattern, `MB_FILL_PATTERN_MAX_BYTES`) |
| **Increment from value** | i-th byte = `(start value + i) mod 256` |

### Pattern parser

The **Pattern (hex)** mode accepts a hex string in the form `"AA BB CC
dd"` - 2 hex digits per byte, separators `space` / comma / none (= pairs
like `"AABBCC"`). Whitespace is ignored. On a syntax error (odd number
of hex digits, invalid char) the error is shown in the dialog and the
dialog stays open.

### Apply workflow

On **Apply**:

1. The current range contents are read into a temporary buffer
   (pre-fill snapshot)
2. The generated data are written and read back
3. The snapshot is pushed onto the undo stack for the region (only when
   something was written)
4. The range is marked "recently edited", **originals = pre-fill bytes**
   (so auto-unmark works correctly after undo); bytes that kept their
   value are not marked

The result (bytes written, whether an undo level is available) is shown
in the second row of the status line. In the **Logical Z80** region the
fill goes over the bus like a CPU write, so the ROM mapped at that moment
(for example at 0x0000) drops it. When no byte changed, the status line
says `Fill failed: 0x0000 is read-only memory, nothing written` and no
undo level is added; a fill only partly in ROM ends with a warning such
as `Fill: 8 of 16 bytes written, 8 bytes are read-only memory`.


## 5. Annotations with color tag

Per-byte text comment + RGBA color tag. Storage in an in-memory array
(max **1024 records**, `MB_ANNOT_MAX_ENTRIES`). Persistence into the
file `membrowser_annotations.txt` in the working directory - loaded at
startup; **Save** and **Delete** in the dialog (and **Delete
Annotation** in the menus) write the file at once.

### Add / edit / delete

**Edit** menu or right-click in the hex view:
- **Add Annotation...** - if there is no annotation at the position
- **Edit Annotation...** - if one already exists
- **Delete Annotation** - only when the byte has an annotation

### Dialog

```
+-- Edit Annotation ---------------------------+
| Address:   0xC100                            |
| Text:                                        |
| [__________________________________________] |
| [__________________________________________] |
| Color tag: [#]                               |
|                                              |
|            [Delete]   [Cancel]   [Save]      |
+----------------------------------------------+
```

The dialog is called **Add Annotation** or **Edit Annotation**. Fields
**Address**, **Text** (multi-line) and **Color tag**. **Delete** is
enabled only for an existing annotation.

### Text limits

- Max **256 chars** UTF-8 (`MB_ANNOT_TEXT_MAX`) per annotation
- For longer notes use CDL Notes or external documentation

### Color tag

Value `0` (= fully transparent) means "neutral default" - no color
highlighting.

### Hover tooltip

Hovering with the mouse over a byte with an annotation in HEX or ASCII
column shows a tooltip with a color swatch, address and annotation text.

### Indicator in the status line

If the byte under the cursor has an annotation, the second row of the
status line shows the annotation text with its colour.

### Persistence format

The file `membrowser_annotations.txt`, 1 annotation per line, fields
separated by tab:

```
kind\tsub_id\taddr\tcolor_rgba8\ttext\n
```

Escape sequences in text:
- `\\n` -> newline
- `\\t` -> tab
- `\\\\` -> literal backslash

On a syntax error the line is silently skipped; the valid rest of the
file is loaded.


## 6. Freeze bytes (cheat lock)

Per (region, offset) record + stored **value**. Every frame the
emulator overwrites these bytes back to the stored value (= "lock byte"
against overwrite by the running program).

### Limits

- **Max 256 simultaneously frozen bytes**
- If no byte is frozen, freeze has no runtime overhead

### Freeze byte

**Edit > Freeze Byte (= 0xNN)** or right-click in the hex view ->
**Freeze Byte (= 0xNN)**, where `NN` is the current byte value that will
be frozen.

Freeze does not support the **CG-ROM** region: there the item is
disabled. Change the CG-ROM in the Character Generator window or by
editing the region.

**Show frozen bytes** under **FROZEN BYTES** in the Layers panel draws
a **purple** background on frozen bytes; the count is shown next to it
(`Frozen: N`).

### Unfreeze

On a frozen byte the same item reads **Unfreeze Byte**.

### Banking-aware apply

The region is resolved dynamically on every apply. If a region becomes
**disconnected** mid-session (e.g. Memext/Ramdisk unplugged), the
entry is skipped for that frame (= soft tolerance). After reconnecting
the region, freeze works again.

### Persistence

Freeze records are runtime only - they are lost after emulator restart.

### Example usage: cheat HP lock

1. Find the HP byte in game RAM (search or manual scroll)
2. Right-click -> **Freeze Byte (= 0x64)** (= 100 HP)
3. The game continues taking damage internally, but the visible HP
   stays at 100
4. Enable the visual badge via Layers panel -> **Show frozen bytes**


## 7. Save / Load BIN

The items **File > Save BIN...** and **File > Load BIN...**. The result (`Saved N
bytes to file.bin`, `Loaded N bytes from file.bin`) and errors are shown
in the second row of the status line of the window.

### Save BIN

**Save BIN...** first opens the **Save BIN Range** dialog:

```
+-- Save BIN Range ----------------------------+
| Region: (name, range and size)               |
| [x] Whole region                             |
| From: [0x____  ]                             |
| Size: [0x____  ]                             |
|       N bytes                                |
|                                              |
| Range 0x.... - 0x....  [Cancel]  [Save...]   |
+----------------------------------------------+
```

- **Region** - name, range and size of the region
- **Whole region** - saves the whole region
- **From** and **Size** - hex fields with the `0x` prefix
- left of the buttons the range that will be saved (`Range 0x... - 0x...`),
  or `Invalid range` in red

**Save...** then opens the file dialog. An invalid range disables
**Save...**. **Save BIN...** is disabled if the window has no region.

### Load BIN

**Load BIN...** is disabled in a read-only region (ROM, FLASH; tooltip
`Region is read-only`). After choosing the file the **Load BIN Range**
dialog opens:

```
+-- Load BIN Range ------------------------------------------------+
| File:      game.bin                                              |
| File size: 4096 B                                                |
| Region:    User RAM                                              |
| [x] Whole file                                                   |
| To:            [0x1200  ]                                        |
| Size:          [0x1000  ]                                        |
| Source offset: [0x0000  ]                                        |
|                                                                  |
| File 0x0000 - 0x0FFF to region 0x1200 - 0x21FF  [Cancel]  [Load] |
+------------------------------------------------------------------+
```

- **File**, **File size**, **Region** - what is loaded and where
- **Whole file** - loads the whole file
- **To** - address in the region, **Size** - number of bytes, **Source
  offset** - offset in the file
- left of the buttons the plan `File 0x... - 0x... to region 0x... - 0x...`

The **Load** button is red: loading overwrites memory and cannot be
undone.


## 8. Char Inserter for special characters

For inserting characters that cannot be typed directly from the
keyboard (Czech diacritics in Raw encoding, Kanji, MZ CG-ROM glyphs),
use the **Char Inserter** window - **Edit > Insert Character...** or the
**Insert Character...** item in the hex view context menu (both only with
Edit mode on; they open the Char Inserter for this window), or via Menu
Debugger.

Detailed description: [search](search.md).


## 9. ASCII edit

In Edit mode + ASCII sub-mode the hex view accepts raw printable 7-bit
ASCII (0x20..0x7E) directly from the keyboard, including characters
typed with AltGr (on a Czech keyboard for example `@`, `#`, `{`, `}`).
Keys with Ctrl or the left Alt are not written to memory. For Czech
diacritics and extended characters the input is silent skip - for those characters
use the Char Inserter.


## 10. Edit tools key summary

| Key | Action |
|---------|------|
| **F2** | Toggle Edit mode |
| **Tab** | Switch HEX <-> ASCII sub-mode |
| **Esc** | One step per press: cancels a running search, else closes the search panel, else turns Edit off, else closes the window; in a dialog it cancels the dialog |
| **Enter** | Confirms a dialog; it does not press the red **Load** of the Load BIN dialog |
| **Ctrl+Z** | Undo (per region) |
| **Ctrl+Y** | Redo (per region) |


## 11. Related

- [hex-view](hex-view.md) - core hex viewer, edit dispatch, cursor, status line
- [search](search.md) - search engine and Char Inserter
- [layers-regions](layers-regions.md) - frozen bytes and region switching
- [diff-pcg](diff-pcg.md) - Memory Diff and PCG characters (PCG Editor window)
