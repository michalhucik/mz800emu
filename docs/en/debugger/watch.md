# Watch - user-defined memory watches

The **Watch** window lets you observe an arbitrary number of addresses
in CPU memory (or dynamically evaluated expressions) in real time. The
values are re-computed every ImGui frame; when the emulator is paused
they stay constant. Entries persist across emulator restarts (per-arch
JSON file).

## Opening the window

- **Menu Debugger -> Watch**
- **Keyboard shortcut** Alt+Shift+W (toggle)

Alt+W without Shift is taken by "Fix window aspect ratio by Width";
the Watch toggle therefore requires the Shift modifier (same as
Alt+Shift+R for CPU Registers and Alt+Shift+S for Stack Regions).

## Window layout

Default size 760x440, minimum 480x240. From top to bottom the window
has:

| Part | Contents |
|------|----------|
| Menu bar | `File` (`Save`, `Save As...`, `Load...`, `Clear All...`) and `View` (`Highlight changes`, `Clear Snapshot`) |
| Toolbar | On the left `Add`, the filter field and `Snapshot`; on the right the text `N selected` and `Delete` |
| Table | The watch rows; with no watches the text `No watches yet` and an `Add Watch` button |
| Status line | On the left the snapshot state and the result of the last action, on the right the row count |

Table of rows:

| Column | Meaning |
|--------|---------|
| (selection) | Checkbox that selects the row; the header holds a tristate checkbox that selects all visible rows |
| (grip) | Drag the grip to move the row to another position |
| Name | Optional name (double-click = rename in the cell); a row without a name shows `(anon)` |
| Address | Address as `0x1234` (mode=Address) or the expression text (mode=Expr*) with a tooltip: mode, full expression and, for deref, the target address |
| Type | Type + meta (`bit.N`, `ascii[N]`, ...) |
| Value | Live value; the tooltip shows `Min:`, `Max:` and `Changes:` (right click = cell menu) |
| Delta | Only after `Snapshot`: change of the value since the snapshot |
| (cross) | Deletes the row immediately, without confirmation |

A selected row is highlighted by its background and a bar at the left
edge.

### Filter

The filter field has a magnifier on the left and the placeholder
`Filter by name, expression, address...`, and the count `shown / total`
on the right. It is a case-insensitive substring match against the
name, the expression text, the type label and, for address rows, the
address written as `0x1234` and `1234h`. While the filter is not empty
the field shows a cross that clears it. When no row matches, the table
is replaced by the text `No rows match the filter.` and a `Clear
Filter` button.

### Selection and deleting

- The checkbox in a row selects it; the checkbox in the header selects
  all visible rows or, when all of them are selected, deselects them.
  The selection of rows hidden by the filter does not change.
- The `Delete` button in the toolbar and the Delete key delete the
  selected rows. A single selected row is deleted immediately; with
  more rows selected the window asks first ("Delete Selected
  Watches?"). The Delete key works only while no text field is being
  typed into.
- The cross at the end of a row and `Delete` in the row menu delete
  immediately.

### Row menu and renaming

A right click on the grip, Name, Address, Type or Delta opens the row
menu:

- `Rename` - starts renaming in the Name cell (same as a double-click).
- `Delete` - deletes the row.
- `Copy expression` - copies the address (`0x1234`) or the expression
  text to the clipboard.

While renaming, Enter or a click outside the field saves the name and
Esc cancels the edit.

### Snapshot and the Delta column

The `Snapshot` button stores the current values of all rows (including
those hidden by the filter) as a baseline. The table then shows the
Delta column:

| Text | Meaning |
|------|---------|
| `=` | The value equals the snapshot |
| `+N` / `-N` | Difference from the snapshot in the row's format (increase in green, decrease in red) |
| `changed` | The string or bytes differ from the snapshot |
| `(new)` | The row was added after the snapshot |
| `(type changed)` | The row has a different type than at snapshot time |

The status line shows `Snapshot @ frame N` and the number of rendered
UI frames elapsed since then; without a snapshot it shows `No snapshot`.
`View` -> `Clear Snapshot` discards the snapshot and the Delta column
disappears.

### Change highlighting

With `View` -> `Highlight changes` enabled, a value is briefly colored
after it changes and the color fades back: green when it grows, red
when it drops, amber when a string changes. The setting is remembered
in the configuration.

## Add dialog (Mode + Type + parameters)

The `Add` button in the toolbar (or `Add Watch` in an empty window)
opens the "Add watch entry" popup with the fields `Mode`, `Address` or
`Expression` (depending on the mode), `Name`, `Type` and, depending on
the type, `Length` or `Bit`. Enter in the address, expression or name
field, or the `Add` button, adds the row and closes the popup;
`Cancel` or Esc closes it without adding. The popup is modal and opens
in the middle of the Watch window. An address that cannot be parsed
and an empty expression are reported as an error in the popup and no
row is added.

### Mode dropdown

| Mode | Description | Value cell behavior |
|------|-------------|---------------------|
| **Address** | Literal address + type | A byte is read from memory without side-effect according to the type |
| **Expression (scalar)** | The expression is evaluated as int32 | Value = expression result, the type determines display width/format |
| **Expression (pointer deref)** | The expression is evaluated as a uint16 address | Address = expression result, then a value is read from it according to the type (analogous to Address) |

### Address input (mode=Address)

The field reads a number without a prefix as hexadecimal, the same as
the quick add in the Breakpoints window: `1300` is 0x1300. It accepts:

- C-style hex: `0x1300` / `0xC080` / `0xc080`
- IASM hex: `1300h` / `0C080h` / `C080h` (suffix `h`/`H`)
- Hex with a prefix: `$1300`, `#1300`
- Hex without a prefix: `1300`, `c080`
- Symbol name (resolve via the symbol DB, case-sensitive)

A name that is also a hex number (for example `beef`, `ADD`) means the
symbol when such a symbol exists; otherwise it is read as a number. The
field does not take decimal numbers. The field hint: "Hex, e.g. C080,
0xC080, $C080, 0C080h, or a symbol name".

### Expression input (mode=Expr*)

Expression input - the syntax is identical to the engine used for
smart breakpoint conditions. Cheat sheet below.

### Type dropdown

| Type | Description | Size | Display |
|------|-------------|------|---------|
| `u8` | Unsigned 8-bit | 1 B | dec / hex / bin / char |
| `i8` | Signed 8-bit | 1 B | dec / hex / bin |
| `u16le` / `u16be` | Unsigned 16-bit LE / BE | 2 B | dec / hex / bin |
| `i16le` / `i16be` | Signed 16-bit LE / BE | 2 B | dec / hex / bin |
| `u32le` / `u32be` | Unsigned 32-bit LE / BE | 4 B | dec / hex |
| `i32le` / `i32be` | Signed 32-bit LE / BE | 4 B | dec / hex |
| `bit` | A single bit at address.bit | 1 B | `0` / `1` |
| `ascii N` | ASCII string, N bytes | N B | string with `\xNN` escapes |
| `mzascii N` | Sharp MZ ASCII (EU), N bytes | N B | string via Sharp -> UTF-8 conversion |
| `bytes N` | Hex dump, N bytes (max 16 inline + tooltip) | N B | `12 34 56 ...` |

### Length spinner

The `Length` field is shown only for variable-length types (`ascii`,
`mzascii`, `bytes`). Range: 1 .. 64 for string types, 1 .. 256 for
`bytes`; the default is 8.

### Bit index spinner

The `Bit` field is shown only for the `bit` type. Range 0-7.

### Name (optional)

An optional text label, truncated to 63 characters. Empty = anonymous
row (shown as `(anon)`).

## Display format menu (context)

A right click on the Value cell opens the cell menu. For int types
(u8/i8/u16/i16/u32/i32) it contains a "Display format" section with 4
options:

- `dec` - decimal (signed for `i*`, unsigned for `u*`)
- `hex` - `0xNN` / `0xNNNN` / `0xNNNNNNNN`
- `bin` - `0b10101010` (exact width by type)
- `char` - `'A'` (u8/i8 only; non-printable or multibyte = hex
  fallback)

Default format:

- Unsigned int -> `hex`
- Signed int -> `dec`

For every type the cell menu also offers `Reset min/max`, which clears
the tracked minimum, maximum and change count of the row.

## Expression syntax (cheat sheet)

A subset most commonly used in Watch:

| Construct | Meaning |
|-----------|---------|
| `0xNN` / `#NN` | Hex literal |
| `%1010` | Binary literal |
| `NN` | Decimal literal |
| `[addr]` | Byte from memory (no side-effect) |
| `{addr}` | Word LE from memory (no side-effect) |
| `[addr]!` | In Watch the same as `[addr]` (`!` is ignored) |
| `port[N]` | I/O port byte (no side-effect) |
| `port[N]!` | In Watch the same as `port[N]` (`!` is ignored) |
| `A` `B` `C` `D` `E` `H` `L` `F` | Z80 8-bit registers |
| `BC` `DE` `HL` `AF` `IX` `IY` `SP` `PC` | 16-bit registers |
| `I` `R` `IM` `IFF1` `IFF2` | Special registers |
| `AF'` `BC'` `DE'` `HL'` | Shadow registers |
| `Cf` `Zf` `Sf` `Pf` `Hf` `Nf` | Z80 flags (0/1) |
| `Cycle` `Frame` `Scanline` | Global emu counters |
| `$name` | User var from the `$vars` panel (missing = 0) |
| `+ - * / %` | Arithmetic |
| `<< >>` | Shift |
| `< <= > >= == !=` | Relational |
| `& \| ^` | Bitwise |
| `&& \|\|` | Logical (short-circuit) |
| `~ !` | Unary |
| `min max abs if bit s8 s16 s32` | Built-in functions |

**No side effects:** Watch never changes the machine state. `[addr]`,
`{addr}` and `port[N]` are read without side effects, so Watch **does
not trigger MEM R or IORQ breakpoints** and does not read a port with a
real IN. The `!` suffix (a read with a side effect in breakpoint
conditions and actions) is ignored in Watch, as in the Live test of the
breakpoint editor and in the expression search of the Memory Browser. Read a port
with its side effect through a breakpoint action or MCP `emu_io_read`.

## Parse error display

If an expression fails to parse, the row is still inserted, but the
Value cell shows red text `!parse: <error>` instead of a value.

## Persistence

Per-arch JSON file (`mz800.watch` / `mz1500.watch` / `mz700.watch`),
auto-save on exit and auto-load at startup.

Cfg section `[WATCH_PANEL]`:

- `watch_file` (TEXT) - name of the per-arch file (default
  `mz<N>.watch`)
- `auto_save` (BOOL, default 1)
- `auto_load` (BOOL, default 1)

JSON schema:

```json
{
  "watch": [
    {
      "name": "score",
      "addr": 49280,
      "bank": -1,
      "type": "u8",
      "fmt": "hex"
    },
    {
      "name": "deref_HL",
      "addr": 0,
      "bank": -1,
      "type": "u8",
      "fmt": "hex",
      "mode": "expr_deref",
      "expr": "[HL]"
    }
  ]
}
```

Missing fields (`fmt` / `length` / `bit_index` / `mode` / `expr`) are
replaced with defaults on load.

## Save / Load (File menu)

| Item | Action |
|------|--------|
| **Save** | Saves into the default per-arch file without a dialog |
| **Save As...** | Opens a file dialog to choose the target path |
| **Load...** | Opens a file dialog, then asks ("Replace Watches?", button `Replace`) and replaces the current rows with the file contents |
| **Clear All...** | Asks ("Clear All Watches?", button `Clear`) and deletes all rows; enabled only when there are rows |

In the confirmation dialogs Esc and `Cancel` cancel. Enter does not press
a red button (deleting, replacing), it has to be clicked.

The result of an action (e.g. "Saved to ..." or "Load failed
(parse/I/O error)") is shown in the status line and stays until the
next action; an error is shown in red.

## Usage examples

### 1. Watch a game's scratch byte

Mode `Address`, addr `0xC080`, type `u8`, fmt `hex`. The value changes
at runtime as the game writes to it. Right click on Value -> switch to
`dec` for a more human-readable score display.

### 2. Watch a 16-bit score with little-endian storage

Mode `Address`, addr `0x4080`, type `u16le`, fmt `dec`. Watch reads 2
bytes at the address and interprets them as an LE word.

### 3. Watch the byte at the address pointed to by HL

Mode `Expression (pointer deref)`, expr `HL`, type `u8`. Caveat:
`[HL]` in deref mode means a double-indirect (= from the memory at
the address `*HL` another address is taken). For a single-indirect
("byte at position HL") use a plain `HL` in deref mode.

### 4. Watch the user var `$framecnt`

Mode `Expression (scalar)`, expr `$framecnt`, type `i32le` (or `u8` /
`u16le` based on range). The value = the current contents of the user
var from the `$vars` panel, useful for counters set by smart BP
actions.

### 5. Watch I/O port `0xCE` (Border/BCOL)

Mode `Expression (scalar)`, expr `port[0xCE]`, type `u8`, fmt `bin`.
We see the port's bit field without a side-effect (it does not
simulate an IORQ read).

## Coupling to other panels

- **Symbols** - resolution of symbol names in the Address input goes
  through the symbol DB.
- **Breakpoints / smart BP conditions** - they share the expression
  engine, identical constructs are used in smart BP conditions.
- **`$vars` panel** - the identifier `$name` in the expression reads a
  user var set by smart BP actions.
- **Memory Search** - right-click a candidate -> **Add to Watch** adds the
  found variable here (see [Memory Search](memory-search.md)).
