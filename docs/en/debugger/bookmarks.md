# Bookmarks - named address bookmarks

The **Bookmarks** window lets you save an arbitrary number of named
bookmarks to addresses (entered as a hex literal or as a symbol name).
Bookmarks persist across emulator restarts (per-arch JSON file) and
clickably redirect focus to any disasm instance (#1 main, #2-5
secondary).

## Data model

A bookmark has three properties:

- **id** - monotonic counter, persistent across sessions
- **user_input** - hex string (`0xE6CA`, `#1234`, `1234h`) or symbol
  name (`MAIN_LOOP`); resolution happens dynamically
- **comment** - optional comment

**The address is dynamic.** Storage keeps only the `user_input` as a
raw string; on UI render each frame the resolve is performed:

1. Try parsing as hex: `0x1234`, `0X1234`, `#1234`, `$1234`,
   `1234h`/`1234H`, bare hex `1234` (max 4 chars, hex digits only)
2. Fallback: lookup in the symbol DB (case-sensitive)
3. If even the symbol fails, resolve `false` and the row in the UI is
   greyed disabled

**Consequence:** a symbol bookmark follows the current symbol DB - an
import of a new `.map` file is immediately reflected in the Address
column and the label.

## File format - JSON

```json
{
  "version": 1,
  "bookmarks": [
    {"id": 1, "input": "MAIN_LOOP", "comment": "main computation loop"},
    {"id": 2, "input": "0xE6CA", "comment": ""},
    {"id": 3, "input": "$1234", "comment": "screen RAM"}
  ]
}
```

Auto-load happens at emulator startup, auto-save at shutdown, both
according to the cfg keys listed below.

Cfg section `[BOOKMARKS]`:

| Key | Type | Default |
|-----|------|---------|
| `bookmarks_file` | string | per-arch (`mz800.bookmarks`, `mz1500.bookmarks`, `mz700.bookmarks`) |
| `bookmarks_auto_save` | bool | true |
| `bookmarks_auto_load` | bool | true |

## UI window

Activation: top menu **Debugger -> Bookmarks** or the shortcut
Alt+Shift+B. Default closed. Default size 700x420, minimum 480x240.

### Layout

```
+----------------------------------------------------------------------+
| Bookmarks                                                        [X] |
+----------------------------------------------------------------------+
| File                                                                 |
+----------------------------------------------------------------------+
| [+ Add] [Filter by label, comment...  3 / 3]   0 selected  [Delete]  |
+----------------------------------------------------------------------+
| Bookmark [________] [Insert PC] Comment [________] [Cancel] [Add]    |
+----------------------------------------------------------------------+
| [ ] | OWN | LABEL          | ADDRESS | COMMENT          |            |
| [ ] | [U] | [>] MAIN_LOOP  | 0xE6CA  | main loop        | [x]        |
| [ ] | [U] | [>] 0x1234     | 0x1234  | (no comment)     | [x]        |
| [ ] | [U] | [>] NO_SUCH    | ----    | invalid sym      | [x]        |
+----------------------------------------------------------------------+
| Saved to <file>                                                      |
+----------------------------------------------------------------------+
```

From top to bottom: a menu bar with the `File` menu, a toolbar (on the
left `Add` and the filter field, on the right the text `N selected`
and the `Delete` button), the add form (only after pressing `Add`),
the table and a status line with the result of the last file action
(an error is shown in red).

With no bookmarks the table is replaced by the text `No bookmarks yet`
and an `Add Bookmark` button that opens the add form.

### Add form

The add form is a single row below the toolbar; the `Add` button in
the toolbar opens and closes it:

- **Bookmark** - text field (placeholder "address or symbol") +
  **`Insert PC`** (inserts the current `PC` as `#XXXX` into the field)
- **Comment** - text field
- **`Cancel`** and **`Add`**

Enter in any field, or the `Add` button, creates the bookmark and
closes the form. The `Add` button is disabled while the Bookmark field
is empty; Enter with an empty field prints "Address or symbol
required" in red below the row. Esc, `Cancel` or pressing `Add` in the
toolbar again closes the form and discards what was typed.

### Table

6 columns:

| # | Column | Contents | Width |
|---|--------|----------|-------|
| 0 | (selection) | per-row checkbox + tristate checkbox in the header | fixed |
| 1 | Own | badge showing who created the record | fixed |
| 2 | Label | arrow button + label text | flex |
| 3 | Address | dynamic hex `0xXXXX` or `----` | fixed |
| 4 | Comment | comment (double-click = edit) | flex |
| 5 | (cross) | deletes the row without confirmation | fixed |

A selected row is highlighted by its background and a bar at the left
edge.

**Label column** contains:

- **Arrow button:**
  - LMB click -> focus in the primary disasm instance (Disassembly #1)
  - RMB click -> menu "Show in Disassembly (main)", "Show in
    Disassembly #2" to "#5"
  - Disabled if the address is not resolvable
  - Tooltip: "Focus in primary disassembly. Right-click for additional
    actions."
- **Label text** (= `user_input`, or the symbol name):
  - Double-click -> edit in the cell (tooltip "Double-click to edit
    the address or symbol.")
  - Greyed out if the address is not resolvable

**Comment column:**

- Double-click -> edit in the cell
- Shows `(no comment)` if the comment is empty

### Inline edit

A double-click on Label or Comment opens the edit right in the cell:

- Label column -> text field with the current `user_input`
- Comment column -> text field with the current comment

**Keys:**

- **Enter** or a click outside the field -> saves the change
- **Escape** -> cancels the edit

An empty Label is not saved: "Address or symbol required" appears in
red below the field and the edit continues.

### Filter

The filter field in the toolbar has a magnifier on the left and the
placeholder `Filter by label, comment or address`, and the count
`shown / total` on the right. While the filter is not empty the field
shows a cross that clears it. It is a case-insensitive substring match
over:

- `user_input` (raw input)
- the resolved label (symbol name if `user_input` is hex)
- `comment`
- the address written as four hex digits (e.g. `E6CA`)

An empty filter shows all bookmarks. When no row matches, the table is
replaced by the text `No rows match the filter.` and a `Clear Filter`
button.

### 3-state checkbox in the selection column header

Visualizes the selection state across visible rows (= after the filter
is applied):

| State | Symbol | Click action |
|-------|--------|--------------|
| **none** | empty square | select all visible |
| **some** | square with a dash | select all visible |
| **all** | checked square | deselect all visible |

### Deleting

- The cross at the end of a row deletes the bookmark immediately.
- The `Delete` button in the toolbar and the Delete key delete the
  selected bookmarks. A single selected one is deleted immediately;
  with more selected the window asks first ("Delete Selected
  Bookmarks?", button `Delete`). The Delete key works only while no
  text field is being typed into.

### File ops

File actions are in the `File` menu:

- **Save** - quick save into the default file
- **Save As...** - file dialog, save to the chosen path
- **Load...** - file dialog, replace mode (replaces the current list);
  the window asks before replacing ("Replace All Bookmarks?", button
  `Replace`)
- **Merge...** - file dialog, append mode (adds bookmarks,
  deduplication by ID and identical contents); no confirmation

In the confirmation dialogs Esc and `Cancel` cancel. Enter does not press
a red button (deleting, replacing), it has to be clicked.
The result of an action (e.g. "Saved to ..." or "Load failed
(parse/I/O error)") is written to the status line.

## Click behavior of the arrow button

**LMB click**: focus in the primary disasm instance (Disassembly #1):

1. If the main debug window is closed, it opens
2. If `follow_pc=true` and the emu is running, follow_pc is
   permanently turned off
3. The disasm is pointed at the bookmark address

**RMB click** opens a menu with 5 items: "Show in Disassembly (main)"
and "Show in Disassembly #2" to "#5".
For a secondary window the window is opened, focus is set and (if the
emu is running) Follow PC is permanently turned off.

## Adding a bookmark from Disassembly

The right-click context menu in the Disassembled section contains the
item **"Add to bookmarks"**:

1. If a symbol exists at the address, the symbol name is used as
   `user_input`. Otherwise the hex literal `#XXXX` is used.
2. The bookmark is inserted with an empty comment.
3. The Bookmarks window is opened so the user can see the added
   bookmark and optionally fill in the comment.

The same item is available in the RMB popup of the PC button in the
event detail panel on the History tab of the I/O Ports window.

## Coupling to other panels

- **Disassembly** ([disassembly.md](disassembly.md)) - the target of
  LMB/RMB from the arrow button and from the "Add to bookmarks"
  item in the context menu.
- **Symbols** - the resolution of a symbol name to an address goes
  through the symbol DB; importing `.lbl`/`.map` is immediately
  reflected in the bookmarks table.
- **I/O Ports History** - the RMB popup over a clickable PC offers
  "Add to bookmarks".

## Known limitations

1. **Multi-select**: per-row checkbox + bulk `Delete` in the toolbar.
   There is no Ctrl/Shift range select nor Click-and-Drag for a
   range.
2. **Comment max length** is a soft 256 characters (UI buffer);
   storage accepts longer texts.
