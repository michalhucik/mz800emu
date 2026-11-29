# Breakpoints - documentation

This directory contains the user documentation for the breakpoint
subsystem of the mz800emu emulator. The goal of the subsystem is to
provide "smart" breakpoints that are more than a classic PC stop - they
have a type system (memory access, I/O, IRQ, HW event, ...), match
modes (single / range / mask), an optional condition expression and an
action mini-DSL.

## What breakpoints can do

- 9 BP types (PC_EXEC, MEM_R, MEM_W, IORQ_R, IORQ_W, IRQ, HW_EVENT,
  SP_THRESHOLD, GLOBAL, IRQ_SIG) - see `types.md`
- Match modes SINGLE / RANGE / MASK for address, port and bank fields -
  see `match-modes.md`
- IORQ port mode 8BIT / 16BIT - see `match-modes.md`
- IRQ post-dispatch filter with IM mode discriminator + IM 2 vector /
  ISR filter + IM 0 RST opcode mask - see `irq-filter.md`
- IRQ_SIG pre-dispatch peripheral source filter - see `irq-sig.md`
- HW_EVENT vocabulary of 28 events in 4 categories + trigger conditions -
  see `hw-events.md`
- Condition expression evaluator with signed 32-bit arithmetic, CPU
  registers, flags, shadow regs, memory deref, I/O port read, $vars -
  see `expression-syntax.md`
- Action mini-DSL with 11 commands (log, set, poke, $var, if, enable,
  disable, mark, ...) - see `action-dsl.md`
- Persistence in a JSON `.bpt` format with tolerance for older files -
  see `persistence.md`
- Live test - an expression test with real CPU context - see
  `test-eval.md`

## Document map

| File | Description | Open when |
|------|-------------|-----------|
| `README.md` | this file (orientation) | first time |
| `types.md` | catalogue of 9 BP types, feature matrix, decision tree | choosing a type for a new BP |
| `match-modes.md` | SINGLE / RANGE / MASK + IORQ port_mode + SP WINDOW | setting an address range / mask |
| `expression-syntax.md` | condition expression grammar | writing a `condition` |
| `action-dsl.md` | commands of the action mini-DSL | writing a script into `action` |
| `hw-events.md` | 28 HW events vocabulary + trigger conditions | type HW_EVENT |
| `irq-filter.md` | post-dispatch IRQ filter (IM mode + vector + ISR + RST) | type IRQ |
| `irq-sig.md` | pre-dispatch peripheral source filter | type IRQ_SIG |
| `persistence.md` | `.bpt` JSON schema + BC table | editing `.bpt` manually / migrating |
| `groups.md` | BP groups (hierarchy + cascade enable + drag-drop) | organizing BPs into groups |
| `test-eval.md` | Live test (real ctx) | testing expressions before saving |
| `vars.md` | `$vars` user variables (storage, action, expression, file ops, UI panel) | using `$name` in conditions / actions |

## Quick-start - creating your first BP

1. Open the Breakpoints window (hotkey Alt+B or via menu).
2. The fastest way to a classic PC breakpoint: type a hex address into
   the address field in the toolbar and press Enter or `Add`. This
   creates a `PC_EXEC` breakpoint with an automatic name.
3. For any other breakpoint press `New...` in the toolbar (or
   right-click "Add Breakpoint Event..."). The `New Breakpoint` editor
   opens. On the `Trigger` tab set:
   - **Type** - pick a type from the list (default `PC_EXEC` =
     classic PC breakpoint). See `types.md` for other types.
   - **Address** (or Port / Event / SP threshold) - depends on the type.
     A new breakpoint has the address `0x0000`.
   - **Match mode** - Single (default) / Range / Mask. For Range fill
     in the `End address` row, for Mask the `Mask` row.
4. Optionally on the other tabs:
   - `Condition`: **Condition (expression)** - optional expression; the
     BP fires only if it returns non-zero - see `expression-syntax.md`.
     **Hit count** - trigger only on the Nth hit (0 = every hit).
     **Skip count** - skip the first N hits.
   - `Action`: **Mode** - a Stop / Log only / Custom switch.
     - Stop = classic breakpoint, halts the emulator.
     - Log only = just prints to TTY and continues (equivalent to the
       action string `log "BP <name>"`).
     - Custom = enables the field for the script - see `action-dsl.md`.
   - `Name and group`: **Name** - optional; with the `Auto-generated
     name` option on, the name is created automatically from the
     address (e.g. `Addr: 0x1234`).
5. Press OK (or Enter). The BP is active immediately.
6. The BP persists into the `.bpt` file on exit (if `auto_save = 1` in
   the configuration) or manually via `File` -> `Save`.

## The Breakpoints window

It opens from the menu or with the Alt+B hotkey. The default size is
1080x520. The Esc key closes the window.

### Layout

From top to bottom the window has:

1. **A menu bar** with the `File` and `Settings` menus.
2. **A toolbar**: the address field with the `Add` button, the `New...`
   button, the filter and the `Enabled only` option.
3. **A left panel** with the `Type` and `Groups` lists and, to its
   right, **the view** (a tree or a table, depending on the selected
   row of the left panel).
4. **A status line**: on the left the result of the last save or load
   (e.g. `Saved to <file>`, `Loaded N breakpoints from <file>`; an
   error is red), on the right `N breakpoints, M groups`.

### Menus

| Item                           | Action |
|--------------------------------|--------|
| `File` -> `Load Default`       | Replaces all breakpoints with the content of the default file |
| `File` -> `Save`               | Saves to the default file (an empty state overwrites the file too) |
| `File` -> `Load...`            | File dialog, replaces all breakpoints with the content of the chosen file |
| `File` -> `Save As...`         | File dialog (extension `.bpt`) |
| `File` -> `Hide` (Alt+B)       | Hides the window |
| `Settings` -> `Auto Load`      | Load the default file on start |
| `Settings` -> `Auto Save`      | Save to the default file on exit |
| `Settings` -> `Default BPT file...` | Choice of the default file |
| `Settings` -> `Groups First`   | In the `All` tree groups come before breakpoints |

`Load Default` and `Load...` ask ("Replace All Breakpoints?",
confirmed with `Replace`) when at least one breakpoint or group
exists. Loading replaces breakpoints, groups and variables.

### Toolbar

- **The address field** has the `0x` prefix inside and the placeholder
  `address`; it accepts hex digits only. The `Add` button or Enter in
  the field adds a `PC_EXEC` breakpoint at the given address with an
  automatic name. Without a valid address `Add` is disabled.
- **`New...`** opens the editor of a new breakpoint (any type,
  condition, action).
- **The filter** with the placeholder `Filter by label, condition or
  target` searches for a substring in the name, in the condition and in
  the target, case-insensitively. On the right inside the field is the
  count `shown / total`; a non-empty filter has a cross that clears the
  text.
- **`Enabled only`** shows only enabled breakpoints.

The filter and `Enabled only` work in the type views and in a group
view. In the `All` tree and in the `Groups` table they are disabled
(everything is shown).

### Left panel

The **`Type`** list has the rows `All`, `EXEC`, `Memory`, `I/O`, `IRQ`,
`Events`, `Misc` and `Groups`, each with the number of items. Clicking
a row switches the view on the right.

Below it is the **`Groups`** list: the `(root)` row and the user
groups, each with the number of direct members and an enable checkbox.
Nested groups are indented. Clicking a group shows a table of the
breakpoints that are directly in it (`(root)` = breakpoints outside
groups).

### Views

| Left panel row | View |
|----------------|------|
| `All` | Tree of groups and breakpoints (see `groups.md`): drag an item onto a group, onto the empty area = to the root; a breakpoint under a disabled parent group is struck through |
| `EXEC`, `Memory`, `I/O`, `IRQ`, `Events`, `Misc` | Table of breakpoints of that type |
| `Groups` (in the `Type` list) | Table of groups |
| a group or `(root)` | Table of the breakpoints that are directly in the group |

The breakpoint table has the columns: (enabled), `ID`, `Own`, `Type`,
`Group`, `Label`, `Target`, `Condition`, `Hits`. The group table has
the columns: (enabled), `ID`, `Name`, `Parent`, `Breakpoints`.

A double-click on a row opens the editor of the item. The breakpoint
hit last has a highlighted background until emulation continues.

**Empty states.** Without breakpoints the view is replaced by the text
`No breakpoints yet` with a `New Breakpoint` button. When no row passes
the filter, there is the text `No breakpoints match the filter.` with a
`Clear Filter` button. An empty group table offers a `New Group`
button.

### Context menus and deleting

The right mouse button in the view opens a context menu (`Add
Breakpoint Event...`, `Add Group...`, `Edit row...`, `Unparent`,
`Delete ...`, `Delete All`; the tree adds `Expand All` and `Collapse
All`). `Unparent` is in the menu of the group table too. The items are
listed in `groups.md`.

| Action | Question |
|--------|----------|
| Deleting one breakpoint | none |
| Deleting an empty group | none |
| Deleting a group with content | "Delete Group?" |
| `Delete All` | "Delete All Breakpoints?" (deletes variables too) |

The Delete key deletes the selected row the same way as the menu item.

### Link to Disassembly

The disassembler context menu item `Show N Breakpoints at 0x.... in BP
List` (on an address with several breakpoints) opens the Breakpoints
window in the `EXEC` view with the address in the filter.

## The breakpoint and group editor

The editor is a separate window. It opens from the Breakpoints window
(`New...`, a double-click, the context menu) and from elsewhere
(Disassembly, I/O Ports, Bus Map, ...) and does not depend on the
Breakpoints window: it is shown even when the Breakpoints window is
closed, and closing that window does not hide the editor.

The title is `New Breakpoint`, `Edit Breakpoint #N`, `New Group` or
`Edit Group <name>`; with unsaved changes it is followed by an
asterisk.

### Header and tabs (breakpoint)

The header has the `Enabled` checkbox. For an existing breakpoint there
is `Hits` with the hit count on the right and a `Reset` button that
zeroes the counter.

| Tab | Content |
|-----|---------|
| `Trigger` | `Type`, rows by type (see `types.md`), the `Live test` section (see `test-eval.md`) |
| `Condition` | `Condition (expression)`, `Edge-triggered`, `Hit count`, `Skip count` |
| `Action` | `Mode` (Stop / Log only / Custom) and the action text |
| `Name and group` | `Group`, `Auto-generated name`, `Name`, `Text color`, `Background color` |

A tab with an invalid field has a red dot next to its name.

Rows of the `Trigger` tab by type:

| Type | Rows |
|------|------|
| PC_EXEC, MEM_R, MEM_W | `Zone`, `Address`, `Match mode`, `End address` / `Mask`; in the MMEXT_BANK zone also `Bank ID`, `Bank match mode`, `End bank` / `Bank mask`, `Address as` (with `Bank offset` the `Address` row is named `Offset`) |
| IORQ_R, IORQ_W | `Port mode`, `Port`, `Match mode`, `End port` / `Mask` |
| HW_EVENT | `Event`, `Trigger`, `Parameter` |
| SP_THRESHOLD | `SP threshold` (`Lower bound` in Window mode), `Mode`, `Upper bound` |
| IRQ | `IM modes`, `IM 0 RST filter`, `IM2 vector`, `Vector match mode`, `Vector end` / `Vector mask`, `IM2 ISR`, `ISR match mode`, `ISR end` / `ISR mask` |
| IRQ_SIG | `Sources` |

- Hex fields have the `0x` prefix inside the field (`Bank ID` and `End
  bank` too).
- `Match mode` is a `Single` / `Range` / `Mask` switch. The row below
  it is always visible: in Mask mode it is the mask, otherwise the end
  of the range, which is disabled in Single mode. So the window does
  not change its height with the mode.
- A row that does not apply to the chosen setting (`Trigger` and
  `Parameter` for events, `Upper bound` in Single mode) is disabled.
- `IM 0 RST filter` is a row of toggle buttons `0x00` to `0x38`.

**Automatic name.** With the `Auto-generated name` option on, the
`Name` field is greyed out and shows the name in the form the
breakpoint will get (`Addr: 0x1234`). A name you typed earlier is not
discarded - it is back in the field after the option is turned off.

### Group editor

The `Enabled (cascade)` checkbox, `Name`, `Text color` and `Background
color`. For an existing group the number of direct members is at the
bottom.

### Footer, keys and errors

- The `Cancel` and `OK` buttons. Enter confirms like `OK` (in the
  multi-line condition and action fields it inserts a line), Esc closes
  like `Cancel`.
- Esc, `Cancel` and the window cross ask when there are unsaved changes
  ("Discard and close?").
- When `OK` is disabled, the reason is on the left in the footer, e.g.
  `End address must not be lower than Address.`, `Select at least one
  source.`, `Select an event.` or `Name must not be empty.`
- An error in the condition or action text does not block saving (the
  breakpoint behaves as if it had no condition, or no action), but the
  editor stays open on the tab with the error; the message is below the
  field.
- When the emulator does not answer the save in time, the editor stays
  open, the changes are not lost and the footer shows the message `Not
  saved: ...`.

## Architecture - high level

### Data model

The central breakpoint structure contains all fields for all 9 types.
Fields not used for a given type are ignored (typically they stay at
default). The main container holds an array of breakpoints and an
array of groups (hierarchy).

### Per-type enforcement

Each BP type has its own enforcement hook in the emu layer:

| Type | Called from |
|------|-------------|
| PC_EXEC | hot loop pre-instruction |
| MEM_R | CPU read in debugger active mode (only data reads - see M1 fetch filtering below) + `[addr]!` deref in an expression; reads by the debugger itself do not fire |
| MEM_W | CPU write in debugger active mode + STMT_POKE; writes by the debugger itself do not fire |
| IORQ_R | CPU port read |
| IORQ_W | CPU port write |
| IRQ | after Z80 INT dispatch (POST-dispatch) |
| IRQ_SIG | PRE-dispatch (edge detection on the INT bus) |
| HW_EVENT | hook sites in emu (vsync, ctc, palette, ...) |
| SP_THRESHOLD | hot loop after SP change |
| GLOBAL | per-instruction (default OFF) |

Hot path optimization: before calling enforce functions the caller
tests a per-type active flag (default false = zero overhead in the
default OFF state). HW_EVENT additionally has a per-event flag.

### MEM_R / MEM_W hook semantics (important)

The MEM_R and MEM_W hooks are called **BEFORE** the actual memory
access (read / write). The condition can read the "old" value via
`[addr]` no-side-effect deref.

This means:

- **The action cannot substitute the value being written.** For MEM_W:
  `value` is input (= what WILL be written), it cannot be overridden
  via a feedback.
- **The original write always happens** after returning from the
  enforce hook, regardless of the action.
- If the action `poke <addr> <value>` writes to the **same address**, it
  is a **separate memory write call** - it runs during the action, then
  control returns and the CPU completes the original write (= it
  effectively overwrites the `poke` value back with the CPU value).
- For real "intercept and modify" semantics a write-back through a
  pointer would be needed; the current breakpoints version does not
  support this.

### MEM_R fires only on data reads (M1 fetch filtering)

CPU read distinguishes 2 access types (reused from the CDL recording
classification):

- **X (eXecute)** - byte belonging to the instruction currently being
  decoded: M1 opcode fetch, M1 prefix opcode (DD/FD/ED/CB) inside the
  same instruction, sequential immediate operand byte.
- **R (data Read)** - any other read (e.g. `LD A,(HL)`, `LD A,(nn)`,
  `POP`, `IN A,(C)` data fetch, ...).

**MEM_R BP fires only for `access_kind == R`.** Without filtering every
instruction would trigger a MEM_R fire for each opcode/operand byte (=
spam, typically 2-4x per instruction), which devalues this BP type for
the "I want to know when the program reads data from X" use case.

The filtering applies **only on the CPU read path**. The `[addr]!`
expression deref has no M1 concept and fires always (= manual reads
should not be filtered); `[addr]` without `!` does not fire.

Note: an instruction fetch from a mid-instruction address (= e.g.
self-modifying code, ROM banking during decoding) is theoretically
still X as long as byte_position has not exceeded the limit and addr
is contiguous. For regular code this is not a problem.

### `poke` self-write recursion (caution)

`poke` in an action handler triggers a memory write, which can re-enter
the enforce layer. If a BP MEM_W on address X has the action `poke X,
Y`:

1. CPU starts the write to X -> hook fires -> action eval
2. Action `poke X, Y` -> memory write -> hook AGAIN
3. Second hook call with `value = Y` -> condition still matches ->
   action AGAIN

The **re-entry guard** uses a global depth counter with a limit of 4
levels. Once exceeded, a warning is printed to stderr and the action
is skipped. The emulator continues without a stack overflow, but the
user is informed that a run-away recursion is happening.

**Mitigation patterns** (= preferred, beyond the guard):

- `poke` to a **different address** (= write side-effect outside of
  the trigger addr): safe, no recursion.
- `disable_self` in the action **BEFORE** `poke X, Y`: after the first
  fire the BP disables itself and the recursive trigger does not fire.
- A condition expression that catches the self-write: e.g.
  `Value != 42` in the condition + the action `poke Address, 42` ->
  after the first poke the value is 42, the condition no longer
  matches, recurse exits.

For MEM_R the analogy is symmetric (= an action `poke` to the address
tracked by MEM_R fires the MEM_W hook, not MEM_R, but beware of MEM_R
recursive reads via a condition with `[addr]`).

### Match modes

For 16-bit fields (PC, MEM addr, IO port) and 8-bit fields (bank ID),
match modes SINGLE / RANGE / MASK are used. Semantics in
`match-modes.md`.

### Condition expression + Action DSL

The shared expression evaluator supports signed 32-bit arithmetic, Z80
CPU registers (main + shadow), flags via the `f` postfix, memory deref
`[addr]` / `{addr:w}`, I/O port read `port[N]`, $vars, 8 built-in
functions. Full grammar in `expression-syntax.md`.

The action mini-DSL has 11 commands: `log`, `continue`, `disable_self`,
`enable <name>`, `disable <name>`, `poke`, `set <reg>`, `mark`,
`$var = expr` (+ compound `+=` `-=` ... `>>=`), `clear_vars`,
`if <expr> then <stmt>`. Detail in `action-dsl.md`.

### HW events vs IRQ vs IRQ_SIG

Three different views on the interrupt subsystem:

- **HW_EVENT** with an event of type `irq:fdc` / `irq:pioz80_a` /
  `irq:ctc2` - an observer at the IRQ signal source, **before** any
  dispatch logic. The trigger condition (rising / falling / level) is
  in `event_trigger`.
- **IRQ_SIG** (pre-dispatch) - a per-source filter on the INT line
  raise edge. Called just **before** the Z80 INT acknowledge. Bitmask
  sources (PIOZ80_A, PIOZ80_B, CTC2, FDC, OTHER) - see `irq-sig.md`.
- **IRQ** (post-dispatch) - after the Z80 INT dispatch completes (=
  jump to the ISR address). Filters on IM mode, IM 0 RST opcode, IM 2
  vector address (`(I << 8) | vec`) and ISR target address -
  see `irq-filter.md`.

### Groups + vars

A hierarchy of groups (parent / child) with cascade enable - if a
parent is disabled, children are not evaluated. Color inheritance.
Persistence in the `.bpt` JSON `groups` section. Detail in `groups.md`.

`$vars` (per-session storage) shared across all BPs. Lifetime =
emulator session, persists into the `.bpt` JSON `vars` section plus a
per-arch standalone `.vars` file (`mz800.vars` / `mz1500.vars` /
`mz700.vars`). Read in an expression as `$name`, written in an action
as `$name op= expr` (= 10 compound operators). Plus a comment field
per-var + `persist_value` flag (= true stores the value, false stores
only name + comment and resets the value to 0 on load - the counter
pattern).

The UI panel `Variables` (= Debugger menu) allows Add / Edit / Delete /
Rename interactively + bulk ops + file ops (Save / Save As / Load /
Merge / Clear Values / Clear All). Detail in `vars.md`.

### Persistence

The `.bpt` file is a human-readable JSON (pretty print indent 2). The
path comes from the INI section `[BREAKPOINTS]` `default_file`.
Auto-save / auto-load are optional. Per-key BC fallback on loading of
older files (missing keys = defaults). Schema detail in
`persistence.md`.
