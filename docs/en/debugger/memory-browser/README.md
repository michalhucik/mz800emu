# Memory Browser

Memory Browser is a hex viewer + editor + memory search engine for the
Sharp MZ-800 / MZ-700 / MZ-1500 emulator. It exposes the **full palette
of memory regions** (Logical Z80, RAM, ROM, CG-ROM, VRAM planes, MZ-700
char/attr, CG-RAM, PCG, Memext, Ramdisk, expansion devices), allows
editing in HEX and ASCII, tracks CDL / heatmap / annotations, searches
for byte and text patterns, performs fill, freeze, compares snapshots,
jumps from a PCG character to the PCG Editor window and inserts special
characters from a palette (Char Inserter).

5 independent instances (Memory Browser main + #2..#5) - each with its
own state (region, encoding, cursor, layers, ...) persisting across
restart. All five windows look and behave the same.

## Opening

- **Alt+E** - global shortcut for the main window (toggle).
- **Menu Debugger -> Memory Browser** - main window.
- **Menu Debugger -> Other memory browsers -> Memory Browser #N** -
  secondary instance.
- **Toggle with a grid in the status line** of the main debugger window (on the right; it has a background and a blue line while the window is open).

The default window size is 640 x 620 (logical pixels, they follow the UI
scale). The smallest width is the one at which a whole row of the hex
view (16 bytes, the ASCII column and the scroll bar), the toolbar and the
menu bar still fit - 625 px at 100 % UI scale in English; the smallest
height is 360. Opening the Regions or Layers panel or the search panel
widens a window that is too narrow for them, so that the row of the hex
view and the search buttons are not cut off. The window grows to the
left: its right edge stays in place, so the Regions and Layers toggles
stay under the mouse; a window near the left edge of the monitor moves
only as much as needed to stay whole on the monitor. Closing the panel
or the search returns the window to its width from before it grew,
unless the width was changed by hand in the meantime. A newly opened window whose
cursor is far from the start of the region scrolls to the cursor at once.

## Layout

```
+-- Memory Browser ----------------------------------------------------+
| File  Edit  View            [^][v] Page N of M  [R Regions][L Layers] | <- menu bar
| [Region v] Go to [0x____][_____][->] [pen] [mag]                     | <- toolbar
| (search panel when open: 2 rows + results table)                     |
+-----------+------------------------------------------+---------------+
| REGIONS   | C000: C3 11 00 C9 ...   ...              | LAYERS        |
| Logical   | C010: 21 50 12 11 ...   !P...            | o Recording   |
| User RAM  | ...                                      | [ ] Code (X)  |
| Monitor   |                                          | [ ] Data read |
| ...       |                                          | SNAPSHOT      |
|           |                                          | FROZEN BYTES  |
+-----------+------------------------------------------+---------------+
| 65536 B  R/W  mapped  Z80 base 0x0000  Cursor 0xC000 = 0xC3 'C'  [VBANK] MZ-800 DMD 0x02 |
| (second row only when needed: message, annotation, KOI8-CS warning)  |
+----------------------------------------------------------------------+
```

- **Menu bar** - **File**, **Edit** and **View** (see below); at its
  right end paging and the **Regions** and **Layers** panel toggles (see
  [hex-view](hex-view.md)).
- **Toolbar** - one row: region selection, **Go to** address and the
  **Edit** and **Search** toggles (see [hex-view](hex-view.md)).
- **Search panel** - under the toolbar while it is open (see
  [search](search.md)).
- **Body** - **Regions panel** on the left, **hex view** in the middle
  (always), **Layers panel** on the right. The side panels can be hidden;
  their width is changed by dragging the handle between the panels. The
  widths are kept in logical units, so they stay right after a change of
  the UI scale.
- **Status line** - at the bottom of the window (see
  [hex-view](hex-view.md)).

## Menu bar

All items of the **Edit** menu act on the byte under the cursor.

| Menu | Item | Note |
|------|------|------|
| **File** | **Load BIN...** | Disabled in a read-only region (tooltip `Region is read-only`) |
| | **Save BIN...** | |
| **Edit** | **Edit Mode** (F2) | Check item; disabled in a read-only region |
| | **Clear Edited Marks** | Clears the amber underline of recently edited bytes; disabled when there are none |
| | **Fill at Cursor...** | Only with Edit Mode on |
| | **Undo (N levels)** Ctrl+Z | Only with Edit Mode on |
| | **Redo (N levels)** Ctrl+Y | Only with Edit Mode on |
| | **Freeze Byte (= 0xNN)** / **Unfreeze Byte** | |
| | **Add Annotation...** / **Edit Annotation...** | |
| | **Delete Annotation** | Only when the byte has an annotation |
| | **Insert Character...** | Opens the Char Inserter for this window; only with Edit Mode on |
| **View** | **Encoding** > | The 10 encodings of the ASCII column |
| | **Bytes per Row** > 8 / 16 / 32 | |
| | **ASCII Column** | |
| | **PC Row**, **SP Row**, **Origin Labels** | Only in the Logical Z80 region, elsewhere disabled |
| | **Regions Panel**, **Layers Panel** | Show / hide the side panels |
| | **Search** (Ctrl+F) | Opens the search panel |

The items that need Edit Mode show the tooltip `Turn on Edit Mode (F2)
to write into the region.` while Edit Mode is off.

## Features

| Feature | Detail | Sub-page |
|--------|--------|-------------|
| Hex view core | 8/16/32 B/row, 10 encodings, edit HEX+ASCII, Go to, PC/SP row | [hex-view](hex-view.md) |
| Region palette | Region kinds per architecture, banking-aware | [layers-regions](layers-regions.md) |
| Layers panel | CDL X/R/W, Heatmap, Snapshot changes, Symbols, frozen bytes | [layers-regions](layers-regions.md) |
| Bookmarks | Marker in the hex view, shared bookmark store | [layers-regions](layers-regions.md) |
| Freeze bytes | "Lock byte" | [edit-tools](edit-tools.md) |
| Regions panel | Per-arch hierarchical tree + cross-window "Show in Memory Map" | [layers-regions](layers-regions.md) |
| Multi-instance | 5 windows (main + #2..#5) with per-instance persist | [layers-regions](layers-regions.md) |
| Search engine | 8 types: bytes/ASCII/word LE/BE/masked/regex/expression | [search](search.md) |
| Pattern Builder | Bytes type with linked HEX + text fields + Char Inserter | [search](search.md) |
| Encoding-aware fold | KOI8-CS/SharpMZ Czech case insensitive search | [search](search.md) |
| Memory Diff | Standalone side-by-side hex comparison window | [diff-pcg](diff-pcg.md) |
| Pattern fill | 6 modes + undo/redo stack 10 levels | [edit-tools](edit-tools.md) |
| Annotations | Text + color tag, hover tooltip, persist | [edit-tools](edit-tools.md) |
| Show in PCG Editor | Jump from a character in an MZ-1500 PCG bank to the PCG Editor window (character editing) | [diff-pcg](diff-pcg.md) |
| ASCII edit | Raw 7-bit + Char Inserter for special chars | [hex-view](hex-view.md) |
| Char Inserter | 3-tab palette (SharpMZ EU/JP, KOI8-CS), 16x16 grid | [search](search.md) |
| Load / Save BIN | Range dialogs, result in the status line | [edit-tools](edit-tools.md) |

## Hotkeys

| Key | Action |
|---------|------|
| **Alt+E** | Toggle main Memory Browser window |
| **F2** | Edit Mode toggle (per instance) |
| **Tab** | HEX <-> ASCII edit mode (inside Edit) |
| **Esc** | One step per press: cancels a running search, else closes the search panel, else turns Edit off, else closes the window |
| **Ctrl+F** | Open the search panel (focus in the pattern field) |
| **F3** / **Shift+F3** | Find Next / Previous |
| **Enter** (in a Go to field) | Move the cursor to the entered address |
| **Ctrl+Z** / **Ctrl+Y** | Undo / Redo (per region) |
| **Arrows** | Move cursor by bytes / row |
| **PgUp** / **PgDn** | Move by 16 rows (one page) |
| **Home** / **End** | Start / end of region |
| **Ctrl+Home** / **Ctrl+End** | Same as Home/End |

An Esc that closes a menu, a drop-down or a dialog does nothing else.

## Sub-pages

Detailed description of features in dedicated sub-pages:

- **[hex-view.md](hex-view.md)** - Menu bar and toolbar, core hex
  viewer, encoding, HEX and ASCII editing, navigation, Go to, status line
- **[layers-regions.md](layers-regions.md)** - Layers
  panel (CDL/Heatmap/Snapshot/Symbols/frozen bytes), Regions panel
  per-arch, banking status, Bookmarks, Multi-instance
- **[search.md](search.md)** - Search panel with 8
  types, Pattern Builder (Bytes HEX + text), encoding-aware case fold,
  results table, Char Inserter palette
- **[edit-tools.md](edit-tools.md)** - Edit tools:
  undo/redo stack, Pattern fill (6 modes), Annotations with color tag
  + hover tooltip, Freeze bytes, Load / Save BIN
- **[diff-pcg.md](diff-pcg.md)** - Memory Diff window
  (side-by-side snapshot comparison), PCG characters (MZ-1500) in the PCG Editor window

## Persistence

State is stored in cfgmain sections per instance:
- `[MEMBROWSER_WINDOW_MAIN]` - main window (instance 0)
- `[MEMBROWSER_WINDOW_2]` to `[MEMBROWSER_WINDOW_5]` - secondary windows

Per-instance keys:
- `encoding` - active encoding (default Sharp MZ ASCII EU)
- `region_kind` + `region_sub_id` - last selected region (stable key,
  not raw region_id)
- `cursor_addr` - last cursor position
- `bytes_per_row` - 8 / 16 / 32 (default 16)
- `ascii_column_visible`, `show_pc_marker`, `show_sp_marker` - bool flags
- `layer_*` - 6 layer toggles
- `regions_panel_open`, `regions_panel_width` - sidebar state (width in
  logical units)
- `layers_panel_open`, `layers_panel_width`
- `search_type`, `search_pattern`, `search_scope`, `search_case_sensitive`
- `search_history` (8 last patterns)
- `show_origin_labels` - per-row physical origin in Logical view

Annotations + Freeze bytes have their own file persistence:
- `membrowser_annotations.txt` in the working directory
- Freeze bytes in cfgmain `[MB_FREEZE]`

## CLI flag

- `--memory-browser` - force open the main window at startup
  (= bypass the persisted show flag from imgui.ini)

## Related panels

- [Memory Map](../memory-map.md) - banking + memext per 4 KB page
- [Memory Heatmap](../memory-heatmap.md) - access heatmap (= more general
  than MB Layers heatmap)
- [Watch](../watch.md) - user-defined memory watches
- [Bookmarks](../bookmarks.md) - bookmark editor (= shared store)
- [Symbols](../symbols.md) - symbol browser (= shared sym_db)
- [RAM Write Log](../ram-write-log.md) - who wrote a byte (also "Who wrote this byte?" in the context menu)
- [Memory Search](../memory-search.md) - find a variable (lives, score, timer) by narrowing candidates
