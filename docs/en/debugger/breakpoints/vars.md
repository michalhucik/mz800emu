# Breakpoint - $vars (user variables)

User-defined scalar variables `$name` allow smart breakpoints to hold
state between hits (counter, state machine, manual flag for
overriding the condition). This document describes the storage,
persistence, action and expression API and the UI panel `Variables`.

Cross-references:
- Action `set $name op= expr` and `clear_vars`: `action-dsl.md`.
- Expression resolve `$name`: `expression-syntax.md`.
- Persist in `.bpt`: `persistence.md`.

## Purpose

`$vars` are global (per emulator session) signed 32-bit integer
variables. Typical use cases:

- **State machine** - BP1 sets `$stateA = 1`, BP2 tests
  `if $stateA == 1 then ...`.
- **Counter** - a BP with the action `set $count += 1` (= tracking
  the number of hits).
- **Manual override** - the user sets `$dbg_pause = 1` in the UI; a
  BP condition tests `$dbg_pause` (= dynamically toggleable BP).
- **Cross-BP coordination** - BP1 records context into `$last_addr`,
  BP2 uses it in its condition.

The value of a non-existent variable in an expression is `0` (= no-op
default).

## Identifier syntax

A valid identifier (after the `$` prefix):

```
^[a-zA-Z_][a-zA-Z0-9_]*$
```

- First character: a letter (a-z, A-Z) or underscore.
- Continuation: letters, digits, underscore.
- Case-sensitive (`$count` != `$Count`).
- Maximum length: 31 characters.
- **No reserved keywords** - the `$` prefix is itself distinctive in
  the action / expression language, so `$if`, `$set`, `$log` are
  valid user names.

Validation happens:
- In the storage layer - a defensive check.
- In the action parser - an early error with a description of the
  regex rule.
- In the UI Add Var form - feedback in the inline error text.

Examples:

| Name           | Valid? |
|----------------|--------|
| `count`        | yes    |
| `count1`       | yes    |
| `_internal`    | yes    |
| `myStateA`     | yes    |
| `1count`       | NO (digit at start) |
| `count-down`   | NO (dash) |
| `count.x`      | NO (dot)  |
| `if`           | yes (no keywords) |
| (empty)        | NO     |

## Value type

- Signed 32-bit integer.
- Default 0 for a non-existent name (= no "undefined" state).
- Overflow on `+=` / `-=` / `*=` behaves per the expression evaluator
  (= overflow inside signed 32-bit, see `expression-syntax.md`).

## Comment field

An optional comment (max 256 chars) - a note for the user. Displayed
in the Variables UI panel, persisted into the `.bpt` / `.vars` file.
Not used in the parser or in the expression evaluator.

## Persist value flag

A per-var boolean `persist_value`. Default `true`.

| Value   | Persist save                              | Load behavior         |
|---------|--------------------------------------------|-----------------------|
| `true`  | name + value + comment + flag              | restores the last value |
| `false` | name + comment + flag (without value)      | value reset to 0      |

Use case difference:

- `$frameCount` (= counter, changes on every hit) -
  `persist_value=false`; at emu start it makes no sense to have the
  old value loaded.
- `$gameStateConfig` (= user-set config option) -
  `persist_value=true`; keep the user choice across sessions.

Toggle from the UI: a checkbox in the Persist column of the table.
In the add form `Persist` is checked by default (= safe default, value
is saved).

## Lifecycle

1. **Per-session storage** - lives from the initialization of the
   breakpoint subsystem until its shutdown.
2. **Persists in `.bpt`** - section `"vars"` in the JSON, shared with
   the BPs.
3. **Per-arch `.vars` separate file** - `mz800.vars` / `mz1500.vars`
   / `mz700.vars` in the cfg dir. Auto-load on start (cfg
   `auto_load=1`), auto-save on exit (cfg `auto_save=1`).

Initialization order:

1. Storage initialization (empty).
2. Load the vars section from `.bpt` (if it exists).
3. Load the `.vars` file per architecture (overrides vars from
   `.bpt`).

A standalone `.vars` overrides vars loaded from `.bpt` (= explicit
per-arch separation takes precedence). If the user wants only the
`.bpt` section, set `auto_load=0` in the section `[BP_VARS]`.

## API

### Action mini-DSL

```
set $name = expr
set $name += expr   (compact form, same as `set $name = $name + expr`)
set $name -= expr
set $name *= expr
set $name /= expr
set $name <<= expr
set $name >>= expr
set $name &= expr
set $name |= expr
set $name ^= expr

clear_vars
```

Rules:
- `set` on a non-existent name creates a new entry with `comment =
  NULL`, `persist_value = true`.
- `set` on an existing name changes **only the value** (= comment and
  flag stay unchanged).
- `clear_vars` zeroes the values of all existing entries; the
  entries remain in storage (= state-machine reset).

Compound operator details: `action-dsl.md`.

### Expression resolve

```
$name
```

Returns the value or 0 if `name` does not exist. No typed system -
`$x` is always a signed 32-bit integer. Detail:
`expression-syntax.md`.

### Load mode

When loading a `.vars` file you can choose a mode:

- **REPLACE** - clears the storage and loads from the file.
- **MERGE OVERWRITE** - merges; on a name conflict the file wins.
- **MERGE SKIP** - merges; on a name conflict the existing entry wins.

## File format `.vars`

A top-level JSON object with the key `"vars"` (= a subset of the
`.bpt` schema).

```json
{
  "vars": [
    {
      "name": "frame_count",
      "value": 1234,
      "comment": "frames since reset",
      "persist_value": true
    },
    {
      "name": "runtime_counter",
      "comment": "reset on each load",
      "persist_value": false
    }
  ]
}
```

Per-entry rules:

- `name` - mandatory, valid per the regex above.
- `value` - emitted only if `persist_value=true`. On load +
  `persist_value=false` the "value" key in the file is ignored
  (warning to stderr).
- `comment` - emitted only if non-NULL and non-empty.
- `persist_value` - always emitted (explicit flag).

Backward compatibility with a minimalist schema:

- Missing `comment` -> `NULL`.
- Missing `persist_value` -> `true`.

## File ops (UI panel)

File actions are in the `File` menu, resetting values is in the `Edit`
menu:

| Item                     | Action                                                  |
|--------------------------|---------------------------------------------------------|
| `File` -> `Save`         | Save to the default per-arch file (`mz800.vars` etc.)   |
| `File` -> `Save As...`   | File dialog (extension `.vars`, confirm overwrite)      |
| `File` -> `Load...`      | File dialog -> confirmation -> REPLACE                  |
| `File` -> `Merge...`     | File dialog -> choice `Skip all` / `Overwrite all` / `Cancel` |
| `File` -> `Clear All...` | Delete all entries - asks first                         |
| `Edit` -> `Clear Values...` | Reset values (keep entries) - asks first             |

`Clear All...` and `Clear Values...` are enabled only when at least
one variable exists. The result of a save, load or merge is written to
the status line.

Confirmation dialogs (Esc and `Cancel` cancel, Enter does not press a red
button):

| Action                  | Dialog title                 | Confirm button       |
|-------------------------|------------------------------|----------------------|
| `Clear All...`          | "Clear All Variables?"       | `Delete All`         |
| `Clear Values...`       | "Clear All Values?"          | `Reset Values`       |
| `Delete` (more than one row selected) | "Delete Selected Variables?" | `Delete` |
| `Load...`               | "Replace All Variables?"     | `Replace`            |
| `Merge...`              | "Merge Variables?"           | `Skip all` or `Overwrite all` (Enter = `Overwrite all`) |

`Delete` with a single selected row and the cross at the end of a row
delete without asking.

Per-arch default path:

| Build      | Filename       |
|------------|----------------|
| MZ-800     | `mz800.vars`   |
| MZ-1500    | `mz1500.vars`  |
| MZ-700     | `mz700.vars`   |

Cfg section `[BP_VARS]`:

| Key          | Default            | Meaning                      |
|--------------|--------------------|------------------------------|
| `vars_file`  | `mz<N>.vars`       | Default path (rel. cfg dir)  |
| `auto_save`  | `1`                | Save on emu exit             |
| `auto_load`  | `1`                | Load on emu start            |

## UI panel `Variables`

Opened from the menu Debugger -> Variables or with Alt+V.
Default size 760x440, minimum 480x240.

### Layout

From top to bottom the window has:

1. A **menu bar** with the `File` menu (files, see "File ops") and
   the `Edit` menu (bulk actions on the selected rows and
   `Clear Values...`).
2. A **toolbar.** On the left the `Add` button and the filter field,
   on the right the text `N selected` and the bulk actions `Set 0`,
   `+1`, `-1`, `Set...` and `Delete`. The bulk actions are enabled
   only while at least one row is selected. In a narrow window the
   `Delete` button shrinks to its icon.
3. The **add form** - only after pressing `Add`.
4. The **table** of variables.
5. A **status line** with the result of the last file action (e.g.
   `Saved to <file>`); an error is shown in red.

The **add form** is a single row below the toolbar:

```
Name [__________]  Value [0____]  [x] Persist  Comment [______________]  [Cancel] [Add]
```

- An empty `Value` field means 0.
- Enter in any field, or the `Add` button, creates the variable and
  closes the form.
- Esc, `Cancel` or pressing `Add` in the toolbar again closes the form
  and discards what was typed.
- An invalid name, a name that already exists or an invalid value is
  reported in red below the row and the form stays open.

The **filter** has a magnifier on the left and the placeholder
`Filter by name or comment`, and the count `shown / total` on the
right. It is a case-insensitive substring match against the **name or
comment**. While the filter is not empty the field shows a cross that
clears it.

**Empty state.** With no variables the table is replaced by the text
`No variables yet` and an `Add Variable` button that opens the add
form. When no row matches the filter, the text is `No rows match the
filter.` with a `Clear Filter` button.

### Table (7 columns)

| Column      | Edit                                | Meaning                       |
|-------------|-------------------------------------|-------------------------------|
| (selection) | click checkbox                      | Selects the row for bulk actions |
| Name        | double-click = **rename** in the cell | `$<name>`                   |
| Value       | double-click = edit in the cell     | Value in decimal              |
| Hex         | double-click = edit in the cell     | Value in hex without a prefix |
| Persist     | click checkbox                      | Toggle persist_value flag     |
| Comment     | double-click = edit in the cell     | User comment (max 256); an empty one shows as `(none)` |
| (cross)     | click = delete (no confirm)         | Deletes the row               |

A selected row is highlighted by its background and a bar at the left
edge. A value that has just changed is briefly shown in amber in the
Value and Hex columns.

Buttons and editable cells have tooltips. Tooltip for Name:
"Double-click to rename. Existing BPs with $oldname references stay
unchanged (no refactor)."

### Tristate select-all checkbox

The header of the selection column holds a **tristate** select-all
checkbox:

| State            | Visual                              | Click action                                     |
|------------------|-------------------------------------|--------------------------------------------------|
| **none** (= 0 selected) | empty square                  | Selects all visible                              |
| **all** (= all visible selected) | checked square        | Deselects all visible                            |
| **some** (= subset)    | square with a dash             | Selects all visible (= upgrades to "all")        |

It works only on rows that pass the filter; the selection of rows
hidden by the filter does not change.

### Rename behavior (Name column)

Double-clicking `$<name>` opens the name for editing in the cell.
Rules:

- Validation: the name must follow the rule in "Identifier syntax";
  an error is shown in red below the field.
- Duplicate check: if the new name already exists, error "Name
  already exists".
- **No refactor of BPs**: existing BPs with `$oldname` in the
  condition / action stay with the old name (= broken reference,
  lookup returns 0). The user must fix the BPs manually, or
  `set $oldname = ...` in the action creates a new entry.
- The value, comment and Persist flag carry over to the new name.
- Selection: if the row was selected, it stays selected under the new
  name.

### Inline edit Hex column

The Hex column shows the value as hex digits **without a prefix**
(`2A`); a negative value is shown as a sign and the absolute value
(`-1`). Double-click opens the edit with the same text the cell
shows. Text without a prefix is read as hex digits, optionally with a
sign (`2A`, `-2A`). Input with a prefix (`0x2A`, `#2A`, `%101010`) is
read the same way as in the Value column.

### Bulk Set... popup

The `Set...` button in the toolbar (or `Edit` -> `Set...`) opens a
small popup "Set value for all selected:" with a text input:

- The value is written as in the Value column (42 / 0x2A / #2A /
  %101010).
- Enter or `OK` = apply to all selected.
- `Cancel` = close without changes.
- On invalid input "Invalid format" appears below the field.

### Inline edit - keys

| Key        | Action                                |
|------------|---------------------------------------|
| Enter      | Apply (parse + save)                  |
| Esc        | Cancel the edit (no changes)          |
| Click out  | Apply (same as Enter)                 |
| Delete     | Delete the selected rows (same as the `Delete` button) |

If Value / Hex / Name parsing or validation fails, the edit stays
active with a red error text below the field.

The Delete key works only while no text field is being typed into.
Both the button and the key delete a single selected row immediately;
with more rows selected they ask first (see "File ops").

### IASM value parser

Input for the Value column, the add form and the `Set...` popup:

| Input        | Value | Note |
|--------------|-------|------|
| `42`         | 42    | decimal |
| `-1`         | -1    | negative decimal |
| `0x2A`       | 42    | hex C-style |
| `#2A`        | 42    | hex Sharp/IASM |
| `%101010`    | 42    | binary |
| `-0x2A`      | -42   | sign before the prefix |
| `abc`        | error | non-numeric |
| (empty)      | 0     | (add form only; an error elsewhere) |

Leading and trailing spaces and tabs are ignored. A value outside the
signed 32-bit range is an error.

## Validation rules summary

| Rule                              | Where checked                        |
|-----------------------------------|--------------------------------------|
| Name regex                        | parser + storage + UI Add form       |
| Name unique                       | UI Add form (storage accepts upsert) |
| Value IASM format                 | UI inline edit + Add form            |
| Value range int32                 | IASM parser (overflow = error)       |
| Comment max 256 chars             | UI InputText limit (storage tolerant) |

## Use case examples

### State machine - pair of events

BP1 (PC=0x1000): `set $stateA = 1`
BP2 (PC=0x2000): `if $stateA == 1 then ; set $stateA = 0`

That is, BP2 triggers only if BP1 just passed, and it resets the
state.

### Counter pattern

BP (PC=0x1234): `set $hitCount += 1; if $hitCount > 100 then mark "hot"`

Counter `$hitCount` (= persist_value=false for a reset on every
start), the mark action runs after crossing the threshold.

### Manual override from the UI

A permanent BP with the condition `if $dbg_pause == 1`. The user sets
`$dbg_pause = 1` in the Variables UI panel to activate it, `0` to
deactivate. No emu restart, no editing of the BP definition.

### Cross-BP context

BP1 (PC=0x1000): `set $last_a = a` (= snapshot of register A at hit time)
BP2 (PC=0x2000): `if a != $last_a then log "A changed: %d -> %d", $last_a, a`

## Limits

- **No nested structures** - scalar signed 32-bit integer only. For
  arrays / structs use the Memory Browser or `mem[addr]` in an
  expression.
- **No typed system** - int32 for everything. A bool is represented
  as 0/1.
- **No expression in the default value** - a newly created var (via
  the Add form without Value) has the value 0. A custom default is
  set in an action BP with an expression.
- **No scope** - everything is global per session.
- **No race protection vs the emulator thread** - the UI sees the
  storage as-is, the BP action executor mutates the storage from the
  emulator thread. Worst case: one frame displays a stale value (=
  acceptable for a debug UI).

## Related documents

- `expression-syntax.md` - condition expression grammar including
  `$vars`
- `action-dsl.md` - action DSL with `set` and `clear_vars`
- `persistence.md` - JSON schema for the `vars` section
