# Disassembly - section of the main debugger window and secondary windows

The **Disassembled** section in the main debug window plus 4 independent
secondary windows (**Disassembly #2 - #5**) display disassembled emulator
memory. The main instance has the history and Follow PC on by default;
the secondary windows have no history and Follow PC off by default (it
can be switched on in each of them).

The main instance is officially **Disassembly #1** - the title of the
main debug window contains the suffix " - Disassembly #1" (e.g.
`MZ-800 Debugger - Disassembly #1`). The "Show in" submenu and the popup
of the clickable PC in I/O Ports History refer to it as
`Disassembly #1`.

## Section header

Instead of a simple `SeparatorText("Disassembled")` the section has a
**toolbar** as its header:

```
[(magnifier) Address or symbol              ] [(target)] [(stopwatch)]
```

- an entry field with a magnifier icon and the placeholder text
  "Address or symbol"; it takes the rest of the header width,
- the toggle button **Follow PC** (target icon, no text),
- the toggle button **T-states** (stopwatch icon, no text).

The toggle buttons show an icon only, like the window buttons of the icon
bar of the Debugger window. A toggle button that is on has the selection
background and a blue line at its bottom edge. Its tooltip says the name,
the state (`Follow PC: on` or `Follow PC: off`) and what the button does;
the two buttons have no keyboard shortcut. The entry field has a tooltip
too.

### Width and font

The header and the listing area stretch with the window width (a wider
window does not leave an empty strip on the right). The default window
width is 361 px at the 100 % interface scale in every language (the
header no longer contains translated texts that would widen the window).

The listing and the history use a monospaced font at 87.5 % of the user
interface font size (14 px at the 100 % interface scale); the ratio is
the same at every interface scale. Tooltips and menus of the listing use
the interface font at full size.

### Text entry (address or symbol)

The field is wide enough for the whole translated placeholder text and
for at least 16 digits. Enter triggers parsing:

1. The **hex parser** accepts the following formats:
   - `0x1234`, `0X1234`
   - `#1234`
   - `1234h`, `01234h`
   - bare hex `1234` (case-insensitive)

2. If hex parsing fails, a **symbol lookup** is performed in the symbol
   DB (case-sensitive). If a symbol with that name exists, its address
   is used.

3. On failure (= neither hex nor symbol): the field gets a **red
   border**, the text stays in the field (the user can correct it and
   try again).

The tooltip of the field lists the accepted formats: hex `1234`,
`0x1234`, `1234h`, `#1234` or a symbol name.

After a successful parse: focus_addr is set to the parsed address, the
buffer is cleared, focus remains on the entry for further input.

### "Follow PC" toggle button

Per-instance dynamic flag. If true and the emu is **running**, the
instance auto-jumps focus_addr to the current `PC` on every update.

Turning Follow PC on moves the listing to the current `PC` at once, also
in pause. While the emulation runs, a click on a row and the jump actions
turn it off again (see the section Auto-disable Follow PC on
interaction).

When the `PC` changes in pause (F7, F8, Run to Cursor reached its row),
the listing keeps its place while the `PC` is among the shown
rows and moves to the `PC` when it is not. The main window does this
always; Disassembly #2 to #5 only with Follow PC on (without it their
listing stays where it is).

| Instance | Default | Persist |
|----------|---------|---------|
| main     | ON      | yes (`disasm_main_follow_pc`) |
| #2-#5    | OFF     | yes (`disasm_extra<N>_follow_pc`) |

The button can be toggled in both the main and secondary instances.

### "T-states" toggle button

Per-instance dynamic flag. If true, the render adds a 5th column after
MNEM with the instruction T-state count.

| Instance | Default | Persist |
|----------|---------|---------|
| main     | OFF     | yes (`disasm_main_show_tstates`) |
| #2-#5    | OFF     | yes (`disasm_extra<N>_show_tstates`) |

## Upper table - HISTORY

Rendered **only in the main instance** (the secondary windows do not have
it).

Data source: a ring buffer with 32 records of the most recently executed
instructions. Each record holds the address + up to 4 bytes from
execution time (= a snapshot at the moment of CPU fetch, not a live read
across a banking switch).

The columns are identical to the lower table: ICONS / ADDR / BYTES /
MNEM (+ TSTATES if the per-instance toggle is ON). The rows are colored
the same way as the listing.

A record also holds the CPU registers **before** the instruction (AF, BC,
DE, HL, IX, IY, SP, WZ, I, R, IM, IFF1, IFF2). A tooltip shows them when
the mouse is over the mnemonic of the row. With a breakpoint stop this
shows the values the last 32 instructions ran with, without cputrack.
The tooltip writes the values in hex with `0x`:

```
Registers before this instruction:
AF=0x1234 BC=0x1234 DE=0x1234 HL=0x1234
IX=0x1234 IY=0x1234 SP=0x1234 WZ=0x1234
I=0x12 R=0x12 IM 1 IFF1=1 IFF2=1
```

Over the empty part of the history (right of the columns, below the
rows) the tooltip `History of already executed instructions` appears
instead; over the rows it does not hide the register tooltip.

The right mouse button on a row opens the menu **Go to This
Instruction**: the machine goes back (or, in the past, forward) to the
boundary before that instruction, with its registers and time. Only in
pause with the step-back history (see [replay](../replay.md)).

The history always shows whole rows (the first row is not cut off, also
right after opening). The handle between the history and the lower table
(a strip with three dots) changes the number of visible history rows in
whole rows, from 1 to 32. The number is saved in the configuration (key
`disasm_main_history_rows`, default 3).

### Recording mode (CPU Instruction History)

When the history ring buffer is filled is controlled by the `CPU
Instruction History` choice (a radio-button submenu in the debug window
menu). It has four modes:

| Mode | When the history is recorded |
|------|------------------------------|
| `Off` | Never - the history is not recorded (no overhead). |
| `With Window` | Only while the debug window is open. |
| `With Debug Window or Breakpoints` (default) | While the debug window is open **or** at least one breakpoint is enabled. |
| `Always` | Continuously, regardless of window and breakpoint state. |

The `With Debug Window or Breakpoints` mode is **now the default**
(previously the default was `With Window`, then labelled Only With Debug Window). Rationale: the
history is then available even without an open window at the moment a
breakpoint stops execution - you can inspect the last 32 instructions
that preceded the hit. `Off` is respected even with enabled breakpoints
(= an explicit way to disable the history).

**Persistence:** ini module `DEBUGGER`, key `cpuhist_mode` (KEYWORD),
values `OFF` / `WITH_WINDOW` / `WITH_WINDOW_OR_BP` / `ALWAYS`, default
`WITH_WINDOW_OR_BP`.

Note: this is the informational instruction history (the last 32
instructions). For full tracking logs with timestamps and a memory dump
see the cputrack subsystem (Settings -> Trace Suite in the Debugger window),
described in [formats/CPU-track_format.md](formats/CPU-track_format.md).

## Lower table - DISASSEMBLY

The main work area. Renders disassembled instructions from `focus_addr`,
the number of rows depending on the section height.

The selected row has the selection background and a blue bar at its left
edge. The rows have no alternating background.

### ICONS column (gutter)

Holds branch arrows (left) and BPT + PC icons (right).

#### Branch arrows (only if `disasm_show_branch_arrows` is ON)

For each JR / JP / CALL / DJNZ / RST instruction with a **fixed target**
a vertical arrow is drawn from source to target (if the target is
visible). Max 4 parallel arrows at once.

Target state:

- **Target visible in window** -> full arrow connecting rows
- **Target outside window (higher address)** -> stub arrow downwards
- **Target outside window (lower address)** -> stub arrow upwards
- **Target == source** (`JR -2` / `JR $`) -> mini-loop glyph (tight
  loop)

Colors:

- **CALL** -> blue
- **JP / JR / DJNZ / RST** -> gray
- **Hover** (mouse over source or target row) -> amber

Branch arrows are not implemented for `JP (HL)`, `JP (IX)`, `JP (IY)`,
`RET`, `RETI`, `RETN` (= no fixed target).

#### BPT and PC icons

**BPT (left slot):**

| State | Symbol |
|-------|--------|
| Active BPT on the starting address | red filled circle |
| Disabled BPT on the starting address | light empty circle |
| Active BPT inside the instruction (= addr+1..addr+len-1) | amber filled circle |
| Disabled BPT inside the instruction | amber empty circle |

**PC indicator (right slot):**

| State | Symbol |
|-------|--------|
| `PC == addr` | green triangle |
| `PC` inside the instruction (mid-instruction) | amber arrow |

#### Code coverage mark

While code coverage data exist, a colored mark to the right of the PC
slot shows the coverage of the address: green = executed (or a
conditional instruction with both results), yellow = condition always
met, orange = condition never met, no mark = not executed. The gutter is
3 px wider (at the interface scale 100 %) while the marks are shown. The row tooltip gets a Coverage
section. Turned off in `Settings` -> `Disassembled` -> `Show code
coverage` (cfg key `disasm_show_coverage`). See
[code-coverage.md](code-coverage.md).

### ADDR column (5 characters)

Instruction address. Two variants:

- If a symbol exists for this address: the **symbol name** is shown.
- Otherwise: hex `XXXX:`.

The address or the symbol name is drawn in the secondary text color
(gray).

**PC highlighting** is applied **only to this column**:

- `PC == addr` -> **green text**
- `PC` inside the instruction -> **amber text**

The other columns of the row (BYTES, MNEM, TSTATES) keep their own
colors.

### BYTES column (12 characters = `XX XX XX XX`)

**2-tone coloring:**

- **Opcode bytes** (= prefix CB/DD/ED/FD + main opcode) -> gray
  (secondary text color)
- **Operand bytes** (= immediate values, displacement) -> **cyan**

The number of operand bytes is computed from the operand types:

| Operand type | Operand bytes |
|--------------|---------------|
| 8-bit immediate, 8-bit relative offset, IX/IY displacement | 1 |
| 16-bit immediate, 16-bit MEM | 2 |
| 8/16-bit register, condition, bit index, RST vector | 0 |

Edge case: the `DD CB d op` / `FD CB d op` instructions (4 bytes) have
the displacement in the middle of the sequence, not at the end. For
simplicity all 4 bytes are drawn in the opcode byte color in this case.

### MNEM column (15 characters)

**Categorical coloring of the mnemonic** (= the first word) by
instruction type:

| Category | Mnemonics | Color |
|----------|-----------|-------|
| **Flow** | jp, jr, call, ret, reti, retn, rst, djnz, halt | **orange** |
| **Stack** | push, pop | light blue |
| **Block** | ldi, ldd, ldir, lddr, cpi, cpd, cpir, cpdr | pink |
| **I/O** | in, out, ini, ind, inir, indr, outi, outd, otir, otdr | purple |
| **Arith** | add, adc, sub, sbc, inc, dec, neg, cp, daa, and, or, xor, cpl, scf, ccf | yellow |
| **Bit** | bit, set, res, rlc, rl, rrc, rr, sla, sra, sll, srl, rld, rrd, rlca, rla, rrca, rra | mint green |
| **CPU control** | nop, di, ei, im | gray (secondary text color) |
| **Default** | ld, ex, exx, others | text color |

**Operands** (= the rest of the mnemonic after the first space) are
tokenized by separators (`,`, `(`, `)`, ` `, `+`, `-`) and each token is
classified:

| Token | Classification | Color |
|-------|----------------|-------|
| `#1234`, `$FF`, `0x12`, `1234h` | hex literal | **cyan** |
| Pure decimal (`123`) | number | **cyan** |
| Register (a, b, ..., bc, hl, sp, ix, iy, ixh/l, iyh/l, af', bc', de', hl') | register | default |
| Condition (nz, z, nc, c, po, pe, p, m) | condition | default |
| Anything else (= identifier) | symbol | **cyan** |

Separators keep the default color.

Examples:

- `ld bc,#0000` -> `ld` default, `bc,` default, `#0000` cyan
- `call MAIN_LOOP` -> `call` orange, `MAIN_LOOP` cyan (= symbol)
- `jp z,#1234` -> `jp` orange, `z,` default, `#1234` cyan
- `ld (ix+5),#7` -> `ld` default, `(ix+5),` default, `#7` cyan

### TSTATES column (optional, ~5 characters)

Activated by the per-instance "T-states" toggle button in the header,
drawn in gray (secondary text color). Format:

- Unconditional instructions -> single number, e.g. `4`
- Conditional branches -> `taken/not`, e.g. `17/10` (CALL cc), `12/7`
  (JR cc), `13/8` (DJNZ), `21/16` (LDIR)

## Right-click context menu

Invoked by right-clicking a row in the lower table. Item order:

1. **Breakpoint items** - depend on how many breakpoints of the types PC
   execution, Memory read and Memory write are at the row address:
   - none: **Set Breakpoint**
   - one: **Remove Breakpoint**, **Disable Breakpoint** / **Enable
     Breakpoint** (the one that does not apply is disabled), **Edit
     Breakpoint...**
   - several: **Show N Breakpoints at 0xXXXX in BP List**, **Quick action
     on...** (see below), **Disable all at this address**, **Enable all at
     this address**, **Add another Execution Breakpoint**
2. **Set as PC** - jump the emulator to this row (= write `PC = addr`)
   and move the listing to that row
3. **Focus to <target>** - only for a branch with a fixed target; the
   label contains the target address + symbol if it exists, e.g.
   `Focus to 0xE6DA (CALC_LOOP)`
4. **Focus To...** - opens a dialog to enter a hex address
5. **Focus to PC** - jump the lower table to the current `PC`
6. **Focus to register** - submenu with 11 items:
   - Primary pairs: AF, BC, DE, HL
   - Shadow pairs: AF', BC', DE', HL' (separated by a separator)
   - Index + SP: IX, IY, SP
   - Label: `BC = 0x1234 (SYMBOL)` (if a symbol exists for the value)
7. **Show in** - submenu with 5 items "Disassembly #1..#5":
   - #1 = main, #2-5 = secondary
   - Click ensures the window is open + sets focus to the row address
   - The current instance is disabled in the menu
8. **Add to bookmarks** - adds a bookmark for the row address:
   - User input = symbol name if it exists, otherwise `0xXXXX` hex
   - Comment empty (user fills it in the Bookmarks window)
   - Opens the Bookmarks window if it was closed
9. **Edit row** - opens the Inline Assembler (modal dialog) to edit the
   instruction on the row

With several breakpoints at the row address, the submenu **Quick action
on...** has one submenu per breakpoint, labelled `#id Type - name` with
the same readable type names as the row tooltip (PC execution, Memory
read, ...); each offers Disable, Enable, Edit... and Remove.

The right-click is available **even while the emu is running**.

## Auto-disable Follow PC on interaction

So that the user can manually drive focus while the emu runs, there are
defined situations in which the per-instance `follow_pc` flag is
automatically turned off (= permanently, persists):

| Action | Behavior |
|--------|----------|
| **LMB click on a row** | If `follow_pc && !is_paused` -> turn follow_pc off |
| **RMB click on a row** (before popup) | Same |
| **Focus To...** in context menu | Same (auto-disable) |
| **Focus to PC** | Same |
| **Focus to register** (11 items) | Same |
| **Focus to <target>** | Same |
| **Add form Enter** (text entry) | Same |
| **Focus To dialog Apply** | Same |
| **Bookmarks LMB / Show in** | Same |

**Show in > Disassembly #N** while the emulation runs turns off Follow PC
of the target window, also when that window was closed and had Follow PC
saved, so the window shows the requested address.

Only in the paused state is `follow_pc` preserved (= the click is benign,
focus is not affected).

### Slider drag bypass (temporary, does not change the flag)

Special behavior for the vertical slider 0x0000..0xFFFF:

- If the user **holds LMB** on the slider and `follow_pc=ON` and the emu
  is running:
  - **Bypass** the Follow PC update **for the duration of the hold** (=
    focus_addr is not overwritten with PC)
  - The user can "peek" elsewhere without the window immediately
    snapping back to PC
- On **button release**:
  - The bypass ends, follow_pc again actively drives focus_addr
  - On the next frame focus_addr returns to the current PC

Unlike the other actions (click, menu), the slider drag **does not
change** the flag - after release Follow PC returns to normal.

## Per-row tooltip

Hovering on a row for ~500 ms shows a unified tooltip with these sections
(sections without data are left out):

### 1. Instruction info

```
0xE6CA: CD DA E6  call #e6da   <- header (accent text color, blue)
CALL nn: push PC, PC = nn      <- description from instruction metadata
T-states: 17                    <- t_states / t_states2
Flags: S Z F5 H F3 P/V N C     <- labels, affected ones green
```

The header shows the address with `0x`, the bytes and the mnemonic as
in the listing.

If no description is available for the instruction, it is omitted.

T-states: a single number for unconditional instructions, otherwise
both counts, e.g. `T-states: 17/10 (taken/not taken)`.

Flags: 8 labels `S Z F5 H F3 P/V N C`. Each label is **green** if the
flag is affected by the instruction, gray otherwise.

### 2. Symbol info for the row address

Only if a symbol exists for the row address:

```
Symbol: CALC_LOOP
Address: 0xE6CA
Comment: main computation loop  <- if present
Module: main.asm                 <- if present (from a .map import)
```

### 3. Symbol info for the operands

Only if there is a fixed target (CALL/JP/JR/...) or a direct MEM access:

```
Target: 0xE6DA -> CALC_HELPER
Mem: (0x1234) -> SCREEN_BUFFER
```

### Breakpoints at the address

Only if there are breakpoints at the row address. Each breakpoint
starts with its number, its type with a readable name and its state,
for example `[#3] PC execution  enabled`. Type names: PC execution,
Memory read, Memory write, I/O read, I/O write, IRQ, IRQ signal, HW
event, SP threshold, Global condition.

### Code coverage

Only while the coverage marks are shown: the state of the address and, at
the detail level, the code versions at the address (cell, key bytes,
executions, condition met / not met). See [code-coverage.md](code-coverage.md).

### 4. Edit hints

Dimmed gray text:

```
Double-click a row or start typing to open the inline assembler.
Right-click for context menu.
```

### Snapshot strategy

On the first hover of a row, the row data is copied into a per-instance
snapshot buffer. The tooltip stays stable for the entire hover until the
user changes the hovered index.

The reason: while the emu is running, the cached disasm rows are
rewritten roughly every ~100 ms. Without a snapshot the tooltip would
flicker with updated data (mnemonic / T-states / flags would change at
the refresh tick rate). The snapshot captures the row
deterministically.

## Main debugger window

From top to bottom the window has a menu bar (File, Windows, Emulation,
Settings), a toolbar with icons, the listing (header, history, listing,
address slider) and a status line. The window title is translated
(`MZ-800 Debugger - Disassembly #1` in English); a position and size
saved earlier stay valid. The default size at the 100 % interface scale
is 361 by 538 px; the window cannot be made smaller
than the listing header.

### Toolbar

One row of icon buttons right below the menu bar; the tooltip of each
button names the action and its key:

| Button | Action | Key |
|--------|--------|-----|
| Play | Continue (only in pause) | `F5` |
| Pause | Pause (only while running) | `Ctrl + F5` |
| Arrow over a dot | Step Over (only in pause) | `F8` |
| Arrow down to a dot | Step Into (only in pause) | `F7` |
| Arrow up to the left | Step Out = run until the routine returns (only in pause; needs Record on in the Callstack window) | `F6` |
| Arrow to a bar | Run to Cursor = to the selected row (only in pause, not when the selected row is at `PC`) | `F4` |
| Arrow up from a dot | Step Back = undo the last step (only in pause, with the step-back history or while a replay plays; see [replay](../replay.md)) | `Shift + F7` |
| Arrow down (menu) | the other backward commands: Reverse Continue, Step Back Over, Step Back Out, Run Back to Cursor | `Shift + F5`, `F8`, `F6`, `F4` |

A disabled button still shows its tooltip. The toggles of the
Breakpoints, Memory Browser and Disassembler windows are in the status
line.

### Status line

On the left a light and the state of the emulation: `Paused` (amber),
`Running` or `Running at max speed` (green). After a File > Load MZF into
RAM... it also shows the result, for example
`Paused  |  Loaded GAME.mzf: 0x1200-0x2FFF, 7680 B, exec 0x1200`, or
`Not loaded: GAME.mzf` (the reason is in the error dialog). After a load
the tooltip of the left part shows the whole result (for example
`GAME.mzf was loaded into RAM: 0x1200 to 0x2FFF (7680 bytes), start
address 0x1200. The program was not started.`); otherwise a text that
does not fit is shortened and its tooltip shows it whole.

On the right, after a vertical line, there are three small window
toggles; the tooltip of each names the window and its key:

| Toggle | Window (opens / closes) | Key |
|--------|-------------------------|-----|
| Circle with a dot | Breakpoints | `Alt + B` |
| Grid | Memory Browser | `Alt + E` |
| Document with code | Disassembler | `Alt + Shift + D` |

The toggle of an open window has a background and a blue line at the
bottom edge.

### File menu

- **Load MZF into RAM...** - opens a file dialog for an MZF file
  (`.mzf`, `.m12`, or all files) and loads the program into memory at the load address
  from its header, without starting it: the CPU registers (PC included),
  the memory mapping, the devices and the pause stay as they were. It
  works while the emulation runs and in pause. A successful load is
  reported only in the status line: the file, the address range, the size
  and the start address (`Loaded GAME.mzf: 0x1200-0x2FFF, 7680 B, exec
  0x1200`, the whole sentence in its tooltip); no dialog opens. A dialog
  opens only when the file was not loaded and says why (no file was selected, the file cannot be opened
  or its header is not valid, the body could not be loaded, the emulator
  refused the request while inputs are being recorded, the emulator did
  not take the request). The same load is available to MCP
  clients as `media_load_mzf`.
- **Hide** (`Alt + D`) - closes the debugger window.

### Windows menu

The same items as the Debugger menu of the main window without its first
item (the Debugger window is open already): DBG Workplace (which windows
open and close together with the Debugger window) and the items that open
the debugger windows (CPU Registers, the stack windows, Callstack
(experimental), CPU Profiler, Breakpoints,
Variables, Watch, the memory windows, Disassembler, Disassembly #2 to #5,
Symbols, Bookmarks, I/O Ports, Bus Map, Events, the chip and storage
state windows). Formerly the menu was called DbgTool.

### Emulation menu

Reset (`F12`), Max Speed (`Alt + M`), Pause Emulation (`Alt + P`) and
Forced Full Screen Refresh (`Ctrl + R`).

### Settings menu

CPU Instruction History, CDL, Trace Suite, Disassembled (branch arrows,
code coverage) and Screen (automatic refresh of the emulator screen). The
number fields in Trace Suite (`Max size [MB]`, `Chunk [MB]`, and the
`lo (hex)` / `hi (hex)` PC range of CPU Track) take the value while you
type; Enter is not needed and closing the menu keeps the value (formerly
a value without Enter was lost). `Esc` in a field returns the value from
before the edit. In All channels a field is empty with the placeholder
`mixed` when the five channels have different values; a number typed
there is set for all of them. The Set directory... dialogs open in the
middle of the Debugger window and close when the window closes.

### Inline Assembler dialog

Opened by a double-click on a row, by Enter or typing in the listing, or
by Edit row in the context menu. Rows: `Address (hex)` and `Instruction`;
Enter in the address moves to the instruction, Enter in the instruction
writes it to memory and moves the address after it (the dialog stays
open for the next instruction). Symbol names in the instruction are
replaced by their address. The write is checked by reading the memory
back: when the memory does not take the bytes (ROM, an unmapped
address), the dialog says so next to the buttons (for example
`0x0000 is read-only memory, nothing written`) and the address and the
instruction stay. Buttons: Help, Cancel, Apply. `Esc` closes the
dialog, not the Debugger window under it.

**Help** opens the Z80 Inline Assembler Help over the dialog: the number
formats (`0x...`, `#...`, `%...`, decimal), the marks of the operands
(`#`, `@`, `$`, `%`) and the list of the supported instructions. The
texts are translated (the number formats and the instructions are not).
`Esc`, the Close button or the cross close only the help; the dialog
stays open.

### Focus To dialog

Opened by Focus To... in the context menu of a row. The `Address (hex)`
field (4 hex digits, the last value preselected) with a drop-down list of
recently used addresses (shown once an address has been used); Enter or Apply moves the listing to the address,
Cancel or `Esc` closes the dialog without a change.

## Secondary Disassembly windows #2 - #5

Activated through the top menu **Debugger -> Other disassembly ->
Disassembly #N**. Default closed. Position and size are remembered via
`imgui.ini`, visibility is not serialized. The window title is
translated; a position and size saved earlier stay valid.

Each window hosts a separate view instance created without the upper
history table. Lazy create on first open, lazy destroy on close.

Default size: 361 by 343 px at the 100 % interface scale, the same in
every language. The smallest window width fits the header.

### Keys in the window

The secondary windows are tool windows like the others:

- `Esc` closes the window (not while typing into the address field and
  not when `Esc` closes a menu).
- The global keyboard shortcuts of the emulator work while the window
  has the focus.
- `F5` Continue, `Ctrl + F5` Pause; in pause `F8` Step Over, `F7` Step
  Into and `F4` Run to Cursor to the selected row of **this** window
  (not when the selected row is at `PC`). The same rules apply as in the
  Debugger window: not with `Alt` held and not under an open menu.

### Per-instance state

| State | Persistence | Cfg key |
|-------|-------------|---------|
| focus_addr | yes | `disasm_extra<N>_focus` |
| follow_pc | yes | `disasm_extra<N>_follow_pc` |
| show_tstates | yes | `disasm_extra<N>_show_tstates` |
| selected_row | no | - |
| visible_rows | no (= per current window height) | - |
| Window position/size | yes | imgui.ini |

### Shared global state

- Memory snapshot (cache rebuild reads the current banking)
- Symbol DB
- Breakpoints (a BPT in any window shows up in all)
- Global toggle for branch arrows
- Refresh tick

## Keyboard navigation

The listing keys work while the listing window has the focus anywhere
(the listing, the history, the header, the slider; so also after a
click into the header). They do not work while typing into the address
field, under an open menu or dialog, or with `Alt` held. The Enter that
chooses a menu item (for example Show in > Disassembly #3 or Windows >
Bus Map) does not reach the listing.

| Key | Action |
|-----|--------|
| Down / Up arrow | move the selection by one row; at the edge the content scrolls (down by the length of the first instruction, up by 1 byte) |
| PgDown | the address of the last visible row comes to the top |
| PgUp | back exactly where the listing was before PgDown (remembers up to 32 steps); otherwise up by as many bytes as the visible page takes |
| Home, Ctrl + PgUp | focus_addr = 0x0000 |
| End, Ctrl + PgDown | focus_addr = 0xFFF0 |
| Enter | open the Inline Assembler with the row (same as double-click) |
| A B C D E H I J L N O P R S X (without Ctrl or Win) | open the Inline Assembler with this first character |

The mouse wheel over the listing and over the slider works like the
arrows.

### Address slider

The slider on the right is a vertical slider over the height of the
history and the listing: 0x0000 at the top, 0xFFFF at the bottom.
Dragging sets the address of the first row directly (`focus_addr`).
While it is held during a run, Follow PC is not applied; after release
the listing follows `PC` again (see the section Slider drag bypass).

The slider uses the interface colors (a dark groove, a gray grab, blue
while dragging); its width grows with the interface scale.

## Persistence (summary of cfg keys)

Module `DEBUGGER`:

| Key | Type | Default | Description |
|-----|------|---------|-------------|
| `disasm_show_branch_arrows` | bool | true | Global toggle for branch arrows |
| `disasm_show_coverage` | bool | true | Global toggle for code coverage marks |
| `disasm_main_follow_pc` | bool | true | Main window Follow PC |
| `disasm_main_show_tstates` | bool | false | Main window T-states column |
| `disasm_main_history_rows` | unsigned | 3 | Main window number of visible history rows (1..32) |
| `disasm_extra<N>_focus` | uint16 | 0 | Secondary window N (2..5) focus |
| `disasm_extra<N>_follow_pc` | bool | false | Secondary window N Follow PC |
| `disasm_extra<N>_show_tstates` | bool | false | Secondary window N T-states |
| `cpuhist_mode` | KEYWORD | `WITH_WINDOW_OR_BP` | When to fill the history ring buffer (see Upper table - HISTORY) |

Layout (position / size) is handled by ImGui itself via `imgui.ini`.
The number of visible history rows is saved in the cfg key
`disasm_main_history_rows`.

The keys are written to the settings file (section `[DEBUGGER]`) when the
emulator ends and read at the next start. The main window takes its
values when it is drawn for the first time; Disassembly #2 to #5 take
theirs when the window is opened (a window opened by **Show in** shows
the requested address instead of the saved one). A settings file without
these keys gives the defaults from the table. Versions up to 2.0.7 did
not write or read the `disasm_main_*` and `disasm_extra<N>_*` keys, so
every start began with the defaults.

## Known limitations

1. **DDCB/FDCB byte coloring** - 4-byte instructions with displacement
   in the middle have all bytes in the opcode byte color (= rare
   instructions, not covered).

2. **Race UI <-> emu thread on banking switch** - the cache rebuild
   reads 100 bytes in a loop. Between bytes the emu thread may switch
   the mapping (e.g. ROM_E000 <-> PROHIBITED) -> the buffer contains
   mixed bytes from different bank states. Disassembly from the buffer
   then returns a consistent result within a single rebuild tick, but
   **between rebuilds** (= ~100 ms apart) the result can differ.

3. **Mapped ports at 0xE000-0xE008 in MZ-700 mode** - PIO 8255 and GDG
   memop for DMD status do not honor the debug flag, so a debug read at
   these addresses modifies the chip state. CTC8253 does honor the flag.
   For a disasm scan at 0xE6D0+ (= rom_e000_efff, addr_low > 0x0F) the
   side effect is not triggered.

4. **The Inline Assembler is modal** - while it is open, the listing and
   the other windows do not take input; its Help opens over it.

5. **Disassembly #1 = main** - in the "Show in" submenu item #1 targets
   the main debug window. If the main window is closed, a click opens
   it.

## Links to other panels

- **Breakpoints** - BPT icons in the ICONS gutter, context menu for
  set/remove/enable/disable. Details in
  [breakpoints/README.md](breakpoints/README.md).
- **Symbols** - resolves symbol names in the header text entry, ADDR
  column, MNEM operand tokenization, "Add to bookmarks" context menu.
  Details in [symbols.md](symbols.md).
- **Bookmarks** - context menu "Add to bookmarks" + Bookmarks LMB
  returns focus back to the main instance. Details in
  [bookmarks.md](bookmarks.md).
- **I/O Ports History** - the PC button in the event detail panel
  opens disasm in the chosen slot. Details in
  [io-ports.md](io-ports.md).
- **Callstack** - clicking a Callstack row opens disasm at the `Call`
  or `Target` address.
