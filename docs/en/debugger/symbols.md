# Symbols - address <-> name mapping

The symbol database assigns user-defined names to specific addresses in
emulator memory and exposes them in the debugger UI (disassembler,
breakpoint targets, memory browser). This document describes storage,
source priority, supported file formats and the `Symbols` UI panel.

## Purpose

Typical use cases:

- **Disassembler labels** - `CALL 0xD8A2` is shown as `CALL wboot` if a
  symbol is registered for that address.
- **Breakpoint targets** - a smart BP displays the name instead of an
  address in the BP list (= "BP at print_char (0x4042)").
- **Memory browser tooltips** - hovering an address in a memory dump
  reveals the symbol name and comment.
- **User labels (LBL)** - the user adds their own names and comments for
  functions / constants reused across the session.
- **Import from assembler** - load symbol exports in `.noi`/`.map`/`.sym`
  format to follow execution of a source-level project (sdldz80,
  sjasmplus, ...).

## Source priority

A symbol may have multiple sources. Lookup by address picks the one with
the highest priority:

| Priority | Source | Description | File |
|----------|--------|-------------|------|
| 3 (max)  | LBL    | User write-back (= manually added labels + comments) | `.lbl` |
| 2        | MAP    | sdldz80 linker map (incl. module name as a hint) | `.map` |
| 1        | NOI    | SDCC NoICE export | `.noi` |
| 0 (min)  | SYM    | sjasmplus symbol export | `.sym` |

The higher priority "wins" on lookup by address. Lookup by name is
case-sensitive and returns a single record with that name (= the name is
unique within the storage).

**Auto-promote to LBL:**
- Setting a comment for a symbol overrides its source to LBL (=
  write-back preserves the user comment into the `.lbl` file).
- Manually adding a user label for an existing name overwrites the record
  to LBL priority.

## Per-bank filtering

A symbol has a `bank_id` field. On lookup by address:

- `bank_id == 0` = "CPU view", returns only records with `bank_id == 0`
  (= global symbols visible regardless of MMEXT bank).
- `bank_id != 0` = returns the record with the matching bank_id, falls
  back to `bank_id == 0` if no explicit bank-specific symbol exists.

Most imported symbols (`.noi`/`.map`/`.sym`) have `bank_id = 0`; the
MMEXT bank scope is used mainly for user-defined LBL (= manually
distinguished per banking config).

## File formats

### `.noi` (SDCC NoICE export)

Per line:
```
DEF <name> 0x<hex>
```

Example:
```
DEF wboot 0xD8A2
DEF print_char 0x4042
```

Comments are not supported.

### `.map` (sdldz80 linker map)

The parser reads `Global Defined In Module` sections. The module name is
extracted as an optional comment hint (= "from module utils.rel"). The
format is the standard sdldz80 output.

### `.sym` (sjasmplus symbol export)

Per line:
```
<NAME> EQU <value>
```

The value may be:
- `EQU $ABCD` (= sjasmplus hex prefix `$`)
- `EQU 0xABCD` (C-style hex)
- `EQU 12345` (decimal)

### `.lbl` (user write-back)

Line-based format:

```
# comment (skip)
<addr_hex>  <name>  <bank>  ; per-symbol comment
```

Example:
```
4042  print_char  0  ; print one character to display
D8A2  wboot       0  ; warm boot entry from BIOS
```

Per-symbol comment follows the `;` character.

Saving `.lbl` serializes **ONLY** LBL records (not import-driven NOI /
MAP / SYM). The user write-back persists user labels + comments between
sessions without duplicating import sources.

### Auto-detect

On load, the parser is picked by suffix:
- `.noi` -> NOI parser
- `.map` -> MAP parser
- `.sym` -> SYM parser
- `.lbl` -> LBL parser

Unknown suffixes are not loaded.

## `Symbols` UI panel

Opened from the menu Debugger -> Symbols or with Alt+Y. Default size
860x500, minimum 520x260.

### Layout

From top to bottom the window has:

1. A **menu bar** with the `File` menu (see "File ops" and
   "Persistence").
2. A **toolbar.** On the left the `Add` button and the filter field,
   on the right the text `N selected` and the `Delete` button.
3. The **add form** - only after pressing `Add`.
4. The **body:** the `Source` list on the left, the symbol table on
   the right.
5. A **status line** with the result of the last file action or with
   a cell edit error (in red).

The **add form** is a single row below the toolbar:

```
Address [______]  Name [____________]  Comment [__________________]  [Cancel] [Add]
```

- `Address` is a hex address written as `4042`, `0x4042` or `#4042`.
- Enter in any field, or the `Add` button, creates the symbol (with
  the LBL source) and closes the form.
- Esc, `Cancel` or pressing `Add` in the toolbar again closes the form
  and discards what was typed.
- An invalid address, an invalid name or a name that already exists is
  reported in red below the row and the form stays open.

The **`Source` list** on the left has the rows `All`, `LBL`, `MAP`,
`NOI` and `SYM`, each with the number of symbols from that source.
Clicking a row limits the table to symbols from that source; `All`
shows everything. The counts do not change with the text filter.

The **filter** has a magnifier on the left and the placeholder
`Filter by name, comment or address`, and the count `shown / total` on
the right. It is a case-insensitive substring match against the
**name**, the **comment** and the **address written in hex** (e.g.
`40` finds `0x40FF`). While the filter is not empty the field shows a
cross that clears it. The filter and the `Source` list apply together.

**Empty state.** With no symbols the body is replaced by the text
`No symbols yet` and an `Add Symbol` button that opens the add form.
A source in the `Source` list that has no symbols (for example `MAP`
before a `.map` file is loaded) shows `No symbols from this source.`
and a `Show All` button, which switches the list back to `All`.
When no row passes the filter and the chosen source, the table is
replaced by the text `No rows match the filter.` and a `Clear Filter`
button, which clears the filter and switches the `Source` list back to
`All`.

### Table (8 columns)

| Column      | Edit | Meaning |
|-------------|------|---------|
| (selection) | click checkbox | Selects the row for bulk delete |
| Own         | (read-only) | Badge showing who created the record |
| Name        | double-click = rename in the cell | Identifier |
| Address     | double-click = change the address in the cell | `0x4042` |
| Bank        | (read-only) | `bank_id` decimal |
| Source      | (read-only) | `LBL` / `MAP` / `NOI` / `SYM` |
| Comment     | double-click = edit in the cell | User comment, auto-promote LBL |
| (cross)     | click = delete (no confirm) | Deletes the row |

A selected row is highlighted by its background and a bar at the left
edge. Buttons and editable cells have tooltips.

### Tristate select-all checkbox

The header of the selection column holds a **tristate** select-all
checkbox:

| State | Visual | Click action |
|-------|--------|--------------|
| **none** (0 selected) | empty square | Select all visible |
| **all** (all visible) | checked square | Deselect all visible |
| **some** (subset) | square with a dash | Select all visible |

It works only on the visible rows; the selection of rows hidden by the
filter or by the `Source` list does not change.

### Inline edit Name (rename)

Double-clicking a Name cell opens the name for editing. Rules:

- Validation: letters/digits/`_`/`.`/`'`, no leading digit, max 63.
- Duplicate check: the new name must not collide with an existing one.
- For **non-LBL source** (NOI/MAP/SYM): the old symbol stays (= rename
  cannot delete an import-driven symbol). The new LBL alias points to the
  same addr; the user may delete the old one manually or restart the emu
  (= NOI data is not persisted without an explicit re-import).
- Apply: Enter / click outside. Esc = cancel.

### Inline edit Addr (relocate)

Double-clicking an Address cell opens the address for editing; the
field is prefilled with the current address (`0x4042`) and accepts
only hex digits and the prefix characters. Rules:

- Parse hex (`4042` / `0x4042` / `#4042`).
- Overwrite the symbol with the new addr (same name -> LBL promote).
- Apply: Enter / click outside. Esc = cancel.

### Inline edit Comment

Double-clicking a Comment cell opens the comment for editing. On
Enter / click outside the comment is set and the symbol is
**auto-promoted** to LBL source (= the next `.lbl` save will serialize
it).

### Bulk Delete

The `Delete` button in the toolbar and the Delete key delete the
selected symbols, whatever their source. A single selected row is
deleted immediately; with more rows selected the window asks first
("Delete Selected?", text "Delete N selected symbols?", button
`Delete`). The Delete key works only while no text field is being
typed into.

### File ops

File actions are in the `File` menu:

| Item | Action |
|------|--------|
| `Load...` | File dialog for `.noi/.map/.sym/.lbl` (auto-detect by suffix); the symbols are added to the existing ones, without a confirmation |
| `Save .lbl As...` | File dialog with `.lbl` filter + confirm overwrite |
| `Clear All...` | Confirm dialog "Clear All Symbols?" with the text "Wipe all N symbols (LBL + imported)?" and the button `Clear All` |

The other items of the `File` menu (`Auto Load on Start`, `Auto Save
on Exit`, `Default File...`, `Load Default Now`, `Save Default Now`)
are described in "Persistence".

In the confirmation dialogs Esc and `Cancel` cancel. Enter does not press
a red button (deleting, replacing), it has to be clicked.

The status line at the bottom shows the result of the last operation
(`Loaded N symbols from path` / `Saved N LBL symbols to path` /
error).

### Inline edit keyboard shortcuts

| Key | Action |
|-----|--------|
| Enter | Apply (= parse + save) |
| Esc | Cancel (= no changes) |
| Click outside | Apply |
| Delete | Delete the selected rows (same as the `Delete` button) |

If Name / Addr parsing fails, the edit stays active and the error is
written in red to the status line.

## Persistence

The symbol database has auto-load and auto-save of the default `.lbl`
file, symmetric to the breakpoints lifecycle.

### Cfg section `[SYMBOLS]`

| Key | Type | Default | Meaning |
|-----|------|---------|---------|
| `lbl_file` | TEXT | per-arch `mz800.lbl` / `mz1500.lbl` / `mz700.lbl` (relative to home cfg dir) | Path to the default `.lbl` file for auto-load and auto-save |
| `auto_load` | BOOL | 1 | At startup, try to load the default `.lbl` (silently tolerant to a missing file = first start) |
| `auto_save` | BOOL | 1 | On exit, save LBL records into the default `.lbl` |

### Persistence in the File menu

The `File` menu contains:

- **Auto Load on Start** - a checkable item (modifies the `auto_load`
  cfg)
- **Auto Save on Exit** - a checkable item (modifies the `auto_save`
  cfg)
- **Default File...** - picks a different default file; the current
  path, or `(unset)`, is shown below the item. Picking a file only
  sets the path; the file is written on emulator exit or with `Save
  Default Now`.
- **Load Default Now** / **Save Default Now** for a manual trigger
  independent of the auto-* flags

The default behavior is fully automatic two-way persist. The user can
disable it in the `File` menu or directly by editing the INI.

### What is persisted

The `.lbl` file holds **only LBL records** (= user-driven labels +
comments). Import-driven (NOI/MAP/SYM) symbols must be reloaded from
their original source files.

## Use case examples

### Importing SDCC build artifacts + user labels

```
1. Get sdcc compilation output: my_program.noi + my_program.map
2. In the Symbols panel File -> Load... -> my_program.noi (= NOI source)
3. File -> Load... -> my_program.map (= MAP overwrites NOI per priority)
4. The disassembler now shows MAP-priority symbols.
5. The user double-clicks Comment on "main_loop" -> enters "tick handler,
   called every 50Hz" -> auto-promote to LBL.
6. File -> Save .lbl As... -> my_program.lbl (= user comments only, no MAP/NOI).
```

### Custom labels for ROM routines

```
1. The Add button in the toolbar.
2. Address: 0xD8A2, Name: wboot, Comment: BIOS warm boot
3. Add (or Enter) -> LBL record.
4. The disassembler shows "CALL wboot" instead of "CALL 0xD8A2".
5. On emu restart - the default `.lbl` is auto-loaded and labels are
   restored.
```

### Reorganizing LBL after refactoring

```
1. The memory map has changed - move a function from 0x4042 to 0x4500.
2. Double-click Addr on "print_char" -> change to 0x4500.
3. The symbol now maps 0x4500 -> print_char (= overwrite with the same
   name to a new addr).
```

## Limitations

- **No multi-bank labels in imports** - `.noi`/`.map`/`.sym` parsers
  ignore bank info; user-driven `.lbl` may have an explicit `bank_id`.
- **No sub-symbol structures** - only a flat name -> addr mapping.
- **Renaming a non-LBL source cannot delete the original** (= the
  import-driven symbol remains).
- **No diff/merge between loaded files** - a second `File` ->
  `Load...` simply overwrites by priority. For a merge workflow an
  explicit `Clear All...` is required first.
