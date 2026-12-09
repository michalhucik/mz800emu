# Disassembler - standalone range-based window with export

Independent dockable window for disassembling an arbitrary address
range with automatically generated labels (S/L/D/W convention),
optional integration with the symbol database and CDL/mhmap data,
and export to `.asm` / `.s` with three assembler dialects (pasmo,
sjasmplus, sdcc-asz80).

**Difference from the Disassembled section**
([disassembly.md](disassembly.md)): the Disassembled section in the
main debug window plus secondary windows #2-#5 are **live debug views**
with Follow PC and history of last executed instructions. The
Disassembler in contrast is a **static range view** focused on
generating a readable listing / assembler-ready source file for
reverse engineering.

## Opening the window

Three equivalent paths:

- **Keyboard shortcut**: `Alt+Shift+D` (pattern matching `Alt+D` for
  the main debug window)
- **Top menu**: Debugger → Disassembler
- **Status line of the debug window**: the toggle with a document with
  code (on the right, the last one)

The tooltip over the toggle shows "Disassembler window (Alt+Shift+D)";
the toggle has a background and a blue line while the window is open.

The default size on first open is 900x540 px (minimum 640x300 px);
subsequent openings preserve the last size/position stored in the
ImGui ini. `Esc` does not close the window.

## Window layout

From top to bottom the window has the **File** and **View** menus, a
toolbar, a notice bar (only when the fields do not match the listing),
the listing table and a status line. Illustration (`/!\` stands for the
warning icon):

```
+--------------------------------------------------------------------------------------------------+
| Disassembler                                                                                 [X] |
| File  View                                                                                       |
+--------------------------------------------------------------------------------------------------+
| From [0x0000] To [0x01FF] [Disassemble] [Symbols] [Heatmap data]                [Copy] [Save...] |
| /!\ The range changed. The listing below still shows 0x0000-0x00FF.                    [Refresh] |
+--------------------------------------------------------------------------------------------------+
| Address | Bytes      | Label   | Instruction                                                     |
| 0000    | C3 00 E8   | L0000:  | JP #E800                                                        |
| 0003    | C3 E6 07   | S0003:  | JP #07E6                                                        |
| 0006    | C3 0E 09   |         | JP #090E                                                        |
| ...                                                                                              |
+--------------------------------------------------------------------------------------------------+
| Instructions: 107  Automatic labels: 13  Warnings: 0 Bank: CPU  0x0000-0x00FF  Export: sjasmplus |
+--------------------------------------------------------------------------------------------------+
```

## Menus

| Menu | Item | Action |
|------|------|--------|
| File | `Save...` (`Ctrl+S`) | Opens the Save Disassembly modal (see Save dialog) |
| File | `Copy to Clipboard` | Copies the listing to the clipboard (see Copy to clipboard) |
| View | `Heatmap...` | Opens the Memory Heatmap window - quick access to mhmap recording configuration (OFF / WITH_WINDOW / ALWAYS) and counter visualization |
| View | `Browse Symbols...` | Opens the Symbols window ([symbols.md](symbols.md)) for symbol management (load / save / edit) |

`Save...` and `Copy to Clipboard` are disabled until something has been
disassembled.

## Toolbar

### From / To (hex inputs)

Address range to disassemble (To is included). The `From` and `To`
labels stand before the fields; each field holds 4 hex digits
(0000-FFFF) with the `0x` prefix inside the field.

Changing a field does **not** regenerate the listing (= no
auto-update). The listing is regenerated only by `Disassemble`, `F5`
or `Refresh` in the notice bar; until then the window shows the notice
bar (see below).

When From is greater than To, `Disassemble` leaves the listing as it is
and the status line reports "The range is invalid: From 0x0100 is
greater than To 0x0010." (with the values from the fields).

### Disassemble button

The main (blue) button with an icon; `F5` does the same. Runs a
two-pass auto-label scanner over the given range:
- **Pass 1**: map all instruction start addresses
- **Pass 2**: detect targets of jumps / calls / data references
- **Pass 3** (only if the `Heatmap data` chip is on): detect data zones

The result appears in the table below. The memory content of the
range is captured at the moment of the listing; the table, `Save...`
and `Copy` then work with these bytes. Memory is read directly from
the UI thread (without stopping the emulation).

### Symbols and Heatmap data chips

**Key UX rule**: both sources (sym_db and CDL/mhmap) are **off by
default** and must be explicitly enabled by the user as needed. The
reason: implicit use would cause false hits when:

- disassembling a snapshot from a different run (CDL counters from
  another session)
- ROM monitor + game symbols in sym_db (name collisions)
- raw memory dump without context for the current session

Both chips apply to the next `Disassemble`.

#### `Symbols` chip

When on, existing symbols in the Symbol Browser
([symbols.md](symbols.md)) **override** auto-generated labels. Symbols
from `.lbl` / `.noi` / `.map` / `.sym` files with priority order
(LBL > MAP > NOI > SJASMPLUS).

The number of symbols within the current From-To range is shown in the
tooltip over the chips.

#### `Heatmap data` chip

When on, data from the Memory Heatmap
([memory-heatmap.md](memory-heatmap.md)) is used to detect data zones
in the range. A byte is considered "data" if `exec counter == 0 &&
read counter > 0` (it was read but never executed).

Contiguous data zones are rendered as `DB ...` (per-dialect:
`DB`/`DB`/`.byte`) instead of being disassembled as code, both in the
listing and the export.

The mhmap recording state is shown in the status line (see Status
bar):
- amber `Heatmap data: off (no data)` on the left - mhmap is off, no
  data
- `Heatmap: with window` / `Heatmap: always` on the right - active mode

### Copy and Save... (right-aligned)

`Copy` copies the listing to the clipboard (same as File > Copy to
Clipboard), `Save...` opens the Save Disassembly modal (same as
File > Save... and `Ctrl+S`). Both buttons are disabled until something
has been disassembled.

### Bank: CPU

Only an indicator in the status line - export always operates on the
**CPU view** 0000-FFFF (= the current banking configuration). Per-bank
export is planned for a future version.

## Notice bar

An amber bar below the toolbar appears when the From or To field or
one of the chips changes after the listing was made:

- range changed: "The range changed. The listing below still shows
  0x0000-0x00FF." (with the range of the listing shown)
- only the chips changed: "The Symbols or Heatmap data choice changed.
  The listing below was made with the previous choice."

The `Refresh` button in the bar disassembles the range from the fields
(same as `Disassemble`). The listing does not refresh by itself.

## Listing table

| Column | Content |
|--------|---------|
| Address | Hex address of instruction / data zone (no prefix) |
| Bytes | Up to 4 opcode bytes (max Z80 instruction width), no prefix |
| Label | Auto-label or sym_db name (see Auto-labels) |
| Instruction | Z80 mnemonic with substituted labels (in the disassembler library format, independent of the chosen export dialect) |

For large ranges (up to the full 64 KB) the table uses
ImGuiListClipper for high performance (only visible rows are
rendered).

Clicking a row selects it.

Until something has been disassembled, the window shows the text
"Nothing disassembled yet" with a `Disassemble` button instead of the
table.

### Auto-labels

Convention: prefix + lowercase hex address (e.g. `Sc020`):

| Prefix | Type | Source |
|--------|------|--------|
| `S` | Subroutine | `CALL nn`, `CALL cc,nn`, `RST n` |
| `L` | Label | `JP nn`, `JP cc,nn`, `JR d`, `JR cc,d`, `DJNZ d` |
| `D` | Data ref | Memory references (in/out target) |
| `W` | Warn | Jump target falls in the middle of another instr |

**Conflict priority** (higher wins on the same address):
`WARN (4) > JUMP (3) > SUBROUTINE (2) > DATA (1)`.

A **WARN** label marks likely self-modifying code or an incorrect
range (= jump target does not align with instruction boundaries).

**sym_db override**: if the `Symbols` chip is on and sym_db contains a
name for the target address, the auto-label is overridden.

**Label colors** in the listing by type: subroutine (`S`) blue, jump
(`L`) green, data (`D`) amber, warning (`W`) red, name from the symbol
database white.

A listing uses at most 2048 labels; when the limit is reached, the
status line reports "Only the first 2048 labels are used; narrow the
range.".

### Right-click on a row - context menu

| Item | Action |
|------|--------|
| Set as PC | Set the PC register to the row's address |
| Set Breakpoint | Add an execution breakpoint at the address |
| Copy address | Copy `%04X` hex string of address to clipboard |
| Copy mnemonic | Copy full instruction text to clipboard |
| Focus to target 0x1234 | If the row has a statically known target (JP/JR/CALL), move the range to that target (range_from = target, range_to = target+0xFF, at most 0xFFFF) and re-disassemble; the item shows the target address |

## Save dialog

The **Save Disassembly** modal. Triggered by the `Save...` button in
the toolbar, by File > Save... or by the `Ctrl+S` shortcut (when the
window is focused). It cannot be opened until something has been
disassembled.

At the top the sentence "Saves the listing shown: 0x0000-0x00FF
(instructions: N)." - the modal saves **the listing shown**: its range, its
labels and the same bytes the table shows (the memory content as of
the moment of the listing), not the range currently typed in the From
and To fields.

### Assembler (dialect selection)

The **Assembler** switch with the choices pasmo / sjasmplus /
sdcc-asz80. The dialect applies to the saved file and to `Copy`.

| Choice | Hex | ORG | DB/DW | Label | IX/IY | Suffix |
|--------|-----|-----|-------|-------|-------|--------|
| pasmo | `0CEh` | `ORG` | `DB`/`DW` | `Sc020:` | `(IX+d)` | `.asm` |
| sjasmplus (default) | `$CE` | `ORG` | `DB`/`DW` | `Sc020:` | `(IX+d)` | `.asm` |
| sdcc-asz80 | `0xCE` | `.org` | `.byte`/`.word` | `Sc020::` | `(d,IX)` (Motorola) | `.s` |

The suffix is the extension added to a file name without an extension
(see File). Changing the dialect does not change the path in the File
field.

### Options

- **Include ORG directive** - emit `ORG 0XXXXh` / `ORG $XXXX` /
  `.org 0xXXXX` at the start of the file (default ON)
- **Include bytes as comments** - after each instruction list the
  hex bytes as a comment (default ON, helps verifying round-trip)
- **Uppercase mnemonics** - `LD A,$00` instead of `ld a,$00` (default
  OFF)

### File (path + Browse...)

Path to the target file. Editable manually, or via the `Browse...`
button which opens a file dialog (filter by dialect: `.asm,.txt,.*`
for pasmo/sjasmplus, `.s,.txt,.*` for sdcc).

Below the field there is the hint "A name without an extension gets
.asm." (or `.s` for sdcc-asz80):

- **the extension chosen by the user is kept** - e.g. `listing.txt` is
  saved as `listing.txt`
- `.asm` or `.s` (by dialect) is only added to a name without an
  extension

**Existing file**: when a hand-typed path leads to an existing file,
`Save` asks first - the **Replace File?** dialog with the text "The
file ... already exists. Replace it?" and the buttons **Cancel** and
**Replace**. A path chosen in the file dialog (which asks about
overwriting itself) is not asked about again.

### Save / Cancel

`Save` (or `Enter`) writes the file; the result ("Disassembly saved to
...") is shown in the window status line. `Save` is disabled while the
File field is empty. `Cancel` (or `Esc`, unless the file dialog is
open) closes the dialog without writing.

On a write error the modal stays open and the error message is shown
in red in its footer (and in the window status line).

Error messages:
- "Cannot open file - check path and permissions: <path>" (open fail)
- "Write failed - disk full or I/O error: <path>"
- "Invalid range (From > To)"
- "Selected dialect not supported"
- "Out of memory during export"
- "Unknown error during export (rc=N)"

## Copy to clipboard

The `Copy` button in the toolbar or File > Copy to Clipboard. Same
output as Save (the listing shown, its range, labels and bytes as of
the moment of the listing), but to the system clipboard. The dialect
and options are those set in the Save Disassembly modal. Use this for a
quick paste into an editor without saving a file. The result
("Disassembly copied to clipboard" or an error) is shown in the status
line.

## Status bar (bottom)

**On the left** the result of the last action (save, copy, range
error, label limit; success in green, error in red), otherwise the
counts of the listing shown:

```
Instructions: N   Automatic labels: N   Symbols: N   Warnings: N   Heatmap data: off (no data)
```

- **Instructions: N** - count of disassembled instructions in the range
- **Automatic labels: N** - count of auto-generated labels (S/L/D
  without sym_db override)
- **Symbols: N** - count of labels from sym_db (only if the listing was
  made with the `Symbols` chip on)
- **Warnings: N** - count of WARN labels
- **Heatmap data: off (no data)** - only when the `Heatmap data` chip
  is on and the Memory Heatmap is not collecting data

The counts are **amber** when there are warnings or when the
`Heatmap data` chip is on and the Memory Heatmap is not collecting
data.

**On the right**:

```
Bank: CPU   0x0000-0x00FF   Heatmap: with window   Export: sjasmplus
```

- **Bank: CPU** - see Bank: CPU above
- **range** - range of the listing **shown** (not the range from the
  fields); missing when nothing is listed
- **Heatmap: with window** / **Heatmap: always** - active mhmap mode;
  only when the `Heatmap data` chip is on and mhmap is on
- **Export: name** - export dialect; it applies only to saving and the
  clipboard, the table is always in the disassembler library format

## Keyboard shortcuts

| Shortcut | Action |
|----------|--------|
| `Alt+Shift+D` | Toggle the window (open / close) |
| `Ctrl+S` | Open Save dialog (window must be focused, something must be listed) |
| `F5` | Disassemble - list the range from the fields (window must be focused) |
| `Enter` | Inside Save dialog: save |
| `Esc` | Inside Save dialog: close dialog without saving (not while the file dialog is open) |

## Persistence

The window remembers its configuration across emulator restarts.
Persistence via the `[DASM_WINDOW]` section in `mz<N>.cfg`:

| Key | Type | Default |
|-----|------|---------|
| `range_from` | uint16 | 0x0000 |
| `range_to` | uint16 | 0x00FF |
| `use_symdb` | bool | false |
| `use_cdl` | bool | false |
| `save_dialect` | int (0/1/2) | 1 (sjasmplus) |
| `save_include_org` | bool | true |
| `save_include_bytes` | bool | true |
| `save_uppercase` | bool | false |
| `save_path` | string | `disasm.asm` |

The `use_symdb` key corresponds to the `Symbols` chip, `use_cdl` to the
`Heatmap data` chip. The ImGui ini stores window position and size
separately.

## References

- [disassembly.md](disassembly.md) - Disassembled section in the
  main debug window (Follow PC, history, secondary windows #2-#5)
- [symbols.md](symbols.md) - Symbol Browser, formats .noi / .map /
  .sym (sjasmplus and pasmo) / .lbl
- [memory-heatmap.md](memory-heatmap.md) - Memory Heatmap (mhmap)
  R/W/X counters for CDL detection
- [breakpoints/](breakpoints/) - smart breakpoints (context menu
  "Set Breakpoint" target)

## External assembler references

- [pasmo](https://pasmo.speccy.org/) - Julián Albo, classic Z80
  assembler
- [sjasmplus](https://github.com/z00m128/sjasmplus) - active sjasm
  fork, Spectrum/MSX/Next community standard
- [sdcc / sdasz80](https://sdcc.sourceforge.net/) - SDCC toolchain
  for Z80, ASxxxx syntax (Motorola-style IX/IY)
