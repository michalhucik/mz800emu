# Stack windows - Stack Monitor, Stack Regions, Stack History

**Stack Monitor** is a standalone floating window that shows the raw
contents of stack memory around the current Z80 SP. It is augmented
with named stack regions that track the lowest SP (watermark), SP
history and a heuristic return-address decoder.

**It is NOT a callstack** (= reconstruction of CALL/RET history); it is
a view of what the Z80 SW actually uses as a stack in memory.

Two standalone windows belong to the Stack Monitor:

- **Stack Regions** - a table of stack regions (add, edit, reset and
  delete a region, statistics).
- **Stack History** - the SP history chart over the whole window
  (= detailed history of SP over time).

## Opening / closing

| Window | Menu | Shortcut |
|--------|------|----------|
| Stack Monitor | Debugger -> Stack Monitor | Alt+S |
| Stack Regions | Debugger -> Stack Regions | Alt+Shift+S |
| Stack History | Debugger -> Stack History | Alt+Shift+H |

- The shortcut toggles the window visibility.
- The Stack Monitor has a **View** menu with the items **Stack
  Regions** (Alt+Shift+S) and **Stack History** (Alt+Shift+H). The
  Stack History window has a **View** menu with the item **Stack
  Monitor** (Alt+S). The item opens the window and brings it to the
  front.
- **Default visibility:** the Stack Monitor is closed at emulator
  startup. The user opens it explicitly via the menu or shortcut. The
  window positions and sizes are persisted via `imgui.ini`.
- All three windows share the same data: the selected region, SP
  history recording, the selected history sample and the display of
  change marks.

## Stack Monitor

### Layout

```
+--- Stack Monitor ---------------------------------------------+
| View                                                          |
| +-----------------------------------------------------------+ |
| | SP      | Depth | Region          |        /!\ stack creep | |
| | 0x10E4  | 12 B  | [main        v] |                        | |
| +-----------------------------------------------------------+ |
| [History] [Center SP] [Breakpoint at SP-256]  [Reset Watermark]|
| | ADDRESS  BYTES  WORD  DECODE                        |        |
| | 10EE     34 12  1234  ret CALL 0x1231               |        |
| | 10EC     08 1E  1E08  ret CALL 0x1E05               |        |
| | 10E8     43 1F  1F43  ret CALL cc 0x1F40            |        |
| |>10E4     21 0E  0E21  ret RST 0x38                  | SP     |
| | 10E2     2E 35  352E  -                             |        |
| | 10D8     E8 EF  EFE8  -                             | min    |
| | ...                                                 |        |
| v SP history                                                  |
| [strip of change marks]                                       |
| [SP chart over the full width]                                |
| Samples: 512   First SP 0x10EC at cycle 0   Last SP 0x10E6 ...|
| Slope: <slope> SP/cycle                                       |
| [x] Show events                                               |
+---------------------------------------------------------------+
```

From top to bottom the window has: the View menu, the summary card,
the toolbar, the memory table around SP with a vertical slider on the
left and, at the bottom, the SP history section (only when history is
on).

Until the first data arrives (the first moment after opening), the
window shows the empty state **No stack data yet** instead of the
table.

### Summary card

| Field | Meaning |
|-------|---------|
| SP | Z80 SP value at the last refresh, e.g. 0x10E4. `-` until data arrives. |
| Depth | Base of the selected region minus SP in bytes, e.g. `12 B`. `-` when no region is selected or SP does not lie in it. |
| Region | Drop-down: `(none)` and the names of the defined regions. The selected region determines Depth, the `min` mark and the row tint of the table. Regions are defined in the Stack Regions window. |
| stack creep | Amber warning with a triangle on the right of the card. Visible only when history is on and SP decreases over time faster than the threshold (see [Stack creep](#stack-creep)). The tooltip shows the slope. |

### Toolbar

| Control | Meaning |
|---------|---------|
| History | Toggle for SP history recording (on = blue line at the bottom). Switching it off discards the recorded samples; the tooltip says so. The same option is in the Stack History window. |
| Center SP | Moves the SP row to the middle of the table (20 rows above the SP row) and the table scrolls to it. |
| Breakpoint at SP-256 | Adds a breakpoint that stops the emulation when SP falls below SP - 256 (see [Breakpoint at SP-256](#breakpoint-at-sp-256)). The tooltip shows the threshold. |
| Reset Watermark | On the right of the toolbar. Resets Min and the Push and Pop counters of the selected region. Without a selected region it is disabled and the tooltip says "Select a region first". |

### Memory table around SP

The table has 40 rows. Hex values in the table have no prefix, as in
a memory view.

| Column | Meaning |
|--------|---------|
| Address | Row address, 4 hex digits |
| Bytes | The byte at the address and the byte after it (low byte first). With an odd SP only one byte. |
| Word | The word at the address (little endian) as a return-address candidate. `-` with an odd SP. Double-click = edit. |
| Decode | Heuristic return-address guess (CALL/RST), otherwise `-`. Clickable. |
| (no header) | The `SP` mark (blue) on the stack pointer row, `min` on the row of the lowest SP of the selected region. When SP == Min, `SP` takes precedence. |

The column headers have tooltips with explanations.

**SP row and slider.** To the left of the table is a vertical slider
with an arrow that points at the SP row. Dragging the arrow moves the
SP row in the table (more rows above SP, or more below it). The arrow
is blue; it is red when the SP row lies outside the visible part of
the table. The slider tooltip shows the SP row position (e.g.
`SP row: 32 / 39`). The highest position of the SP row is the second
row of the table. The default position is 32 rows above the SP row and 7
below it (SP in the lower part of the table, suitable for observing the
already-used stack). The **Center SP** button puts the SP row in the
middle. After the window opens, the table scrolls to the SP row.

**Odd SP.** With an odd SP the rows step by one byte, Word and Decode
show `-`.

**Editing a word.** Double-clicking Word pauses the emulation and opens
an edit field (4 hex digits). Enter writes the word (low byte at the
address, high byte after it), Esc cancels the edit; the window does not
close. The emulation stays paused.

**Change highlight.** A word that changed is highlighted in amber for
0.5 s. This applies only after a quiet period: a word that changes more
often than once per 0.5 s is not highlighted after the first flash.
Scrolling the table or moving SP does not trigger the highlight. A word
you write with the edit is highlighted too, if it had not changed for
0.5 s before.

**Row tint by region.** Rows that fall into the selected region have a
blue background. Rows of other regions have a fainter background. Rows
outside regions have no background. With `(none)` selected, all
regions have the fainter background, so it is still visible where they
lie.

### Decode column (return-address heuristic)

For each row of the table:

1. Take the word `W = mem[addr] | (mem[addr+1] << 8)` (LE).
2. Test the opcode at address `W-3`:
   - `0xCD` = `CALL nn` (3 bytes); target = `mem[W-2] | (mem[W-1] << 8)`
   - `0xC4 / 0xCC / 0xD4 / 0xDC / 0xE4 / 0xEC / 0xF4 / 0xFC` =
     `CALL cc,nn` (3 bytes, conditional)
3. If none of the above: test the opcode at address `W-1`:
   - `0xC7 / 0xCF / 0xD7 / 0xDF / 0xE7 / 0xEF / 0xF7 / 0xFF` =
     `RST n` (1 byte); target = `opcode & 0x38`
4. Otherwise nothing - the column shows `-`.

Display (blue):

- `ret CALL 0x1231` - unconditional CALL
- `ret CALL cc 0x1F40` - conditional CALL (the specific condition is
  not stated)
- `ret RST 0x38` - RST n
- `-` - no guess or odd SP

#### Clickable Decode

- **Click** = jump to the target address in the main Disassembly
  window, **without pausing**. If the main debugger window is closed,
  it opens.
- **Right-click** = menu:
  - Focus in Disassembly (main) / Focus in Disassembly #2 to #5
  - Copy target hex (0x1234) - the target goes to the clipboard without
    a prefix, e.g. `1234`
  - Save as bookmark (0x1234) - adds a bookmark at the target address
    with an empty comment and opens the Bookmarks window
  - Create BP (0x1234) - creates an execution breakpoint at the target
    address
- **Tooltip** shows the opcode, the target address and the note
  "Possible return address (heuristic). Click: focus primary
  Disassembly. Right-click: choose slot or copy."

Rows without a guess (`-`) are not clickable.

#### Heuristic limitations

- **False positives** - any data on the stack that happens to have a
  CALL/RST opcode 3 / 1 bytes before the target produces a guess.
  Without a callstack it is impossible to 100% distinguish a real
  return address from coincidence. The tooltip therefore marks the
  guess as a heuristic.
- **3-byte CALL ambiguity** - `CALL nn` (0xCD) and `CALL cc,nn` (0xC4
  to 0xFC) are both 3 bytes with the same target offset. The window
  shows the type (CALL vs CALL cc) but not the specific condition
  (NZ/Z/NC/...).
- **IM 2 vectored interrupt** - in IM 2 the CPU stores the return
  address without an explicit CALL instruction in memory. Such slots
  remain without a guess.
- **Odd SP** - the word is not defined, Decode is always `-`.

### SP history section

At the bottom of the Stack Monitor, only when history is on.
Collapsible header **SP history**; switching history on expands the
section. Contents:

- the SP history chart with a strip of change marks above the SP line
  (see [Chart](#chart)),
- info lines in small text:
  - `Samples: N   First SP 0x.... at cycle ...   Last SP 0x.... at cycle ...`
  - `Slope: <slope> SP/cycle` (the stack creep warning is in the summary card)
  - with a selected sample, in amber `Selected: sample N   SP 0x....   cycle ...`
    with a **Clear** button that removes the selection
- the **Show events** checkbox (change marks above the chart).

With recording on but no samples, the section shows
`No samples yet - recording.`, while the emulation is paused
`No samples yet - the emulation is paused.`

## Stack regions

Named records `<base, limit>` with running statistics (Min, Push and
Pop counters). At most 8 regions. They serve to delineate areas of
memory that the program uses as stack(s) - CP/M BIOS typically has 3
stacks (STCK0/STCK1/STCK3 + application), various sub-systems may have
their own stacks, etc.

### Min (watermark) and counters

For each region the following is tracked:

- **Min** (watermark) - the lowest SP the region reached since it was
  added, edited or reset (= how deep the stack went inside the region).
  After adding, editing and resetting, Min equals Base.
- **Push** - the number of events where SP went down by 2 inside the
  region. Includes PUSH, CALL, RST and interrupt acknowledge (=
  implicit PUSH PC).
- **Pop** - the number of events where SP went up by 2 inside the
  region: POP, RET.
- SP changes that are not by 2 (`LD SP,nn`, `EX (SP),HL`, `INC SP`,
  `DEC SP`) do not change the counters, but Min is always updated.

The default state (no region) = zero overhead in the emulator's main
loop. The active state = one SP change check + a lookup in at most 8
slots.

### Stack Regions window

```
+--- Stack Regions --------------------------------------------------------+
| [+ Add Region...]                                                        |
| NAME   BASE    LIMIT   SP %  MIN     PUSH   POP   TREND                  |
| main   0x10F0  0x0FF0   4 %  0x10D8  1284   1271  [~~~~~~]   [E] [R] [D] |
| irq    0xCFFF  0xCF80    -   0xCFF2    96     96  -          [E] [R] [D] |
| game   0xE000  0xD800    -   0xDF10     0      0  -          [E] [R] [D] |
+--------------------------------------------------------------------------+
```

(`[E] [R] [D]` in the sketch stands for the three icon buttons - pencil,
arrow and trash can.)

**Toolbar:** the **Add Region...** button with a plus icon opens the
Add Region modal. When all 8 regions are in use, it is disabled.

**Table:**

| Column | Meaning |
|--------|---------|
| Name | Region name |
| Base | Region top (highest address); the stack grows down from it |
| Limit | Region bottom (lowest address) |
| SP % | Fill level `(Base - SP) * 100 / (Base - Limit)`, only when SP lies in the region, otherwise `-` |
| Min | Lowest SP since the region was added, edited or reset (watermark) |
| Push | How many times SP went down by 2 inside the region |
| Pop | How many times SP went up by 2 inside the region |
| Trend | A small chart of the last 256 SP history samples that fall into the region. The tooltip shows how many history samples fall into the region. `-` without history on or without samples in the region. |
| (no header) | Icon buttons: pencil = Edit, arrow = Reset Watermark, trash can = Delete |

The column headers have tooltips with explanations.

**Selecting a region:** clicking a row selects the region for the
Stack Monitor (Depth, the `min` mark, the row tint) and opens the
Stack Monitor if it is closed. The selected row is highlighted with a
blue bar on the left. The selection is the same as the Region choice
in the Stack Monitor summary card. The selection is remembered by the
region name: deleting the selected region clears the selection,
renaming it keeps it.

**Empty state:** without regions the window shows **No stack regions
yet** with a sentence about what a region is and an **Add Region...**
button.

### Add Region / Edit Region modal

**Add Region...** (toolbar or empty state) opens the **Add Region**
modal, the pencil in a row opens the **Edit Region** modal. The modal
is centered on the Stack Regions window.

- **Name** - text field, has focus after opening. Hint: "Letters,
  digits and _ only." Add presets `region_N` (the lowest N that no
  region has). Allowed characters A-Z, a-z, 0-9 and `_`, at most 31
  characters.
- **Base** - field for 4 hex digits with the 0x prefix inside. Add
  presets the current SP.
- **Limit** - field for 4 hex digits with the 0x prefix inside. Add
  presets Base - 256.

When SP is 0xFFFF (the Z80 reset value) or not known yet, Add presets
Base = 0x10F0 (the stack of the ROM monitor, NEWSP) and the modal says
so in a sentence.

When that range overlaps an existing region, Add presets a free range:
below the lowest region (Base = the nearest even address below its
Limit, Limit = Base - 256), and when there is no room there, above the
highest region. The modal says so in a sentence. When there is no free
range there either, the overlap error is in the footer right after the
modal opens.

Edit Region contains the sentence "Saving resets Min and the Push and
Pop counters of the region." Saving an edit resets Min and the counters
of the region.

Footer: **Cancel** and **Add** / **Save** (blue). Enter confirms, Esc
closes the modal. On an error the modal stays open and the error is in
the footer:

| Error | When |
|-------|------|
| Enter a name. | empty name |
| The name may contain only letters A-Z, digits and _. | a disallowed character in the name |
| The name is too long (at most 31 characters). | name longer than 31 characters |
| A region with this name already exists. | another region has this name |
| Base must be higher than Limit. | Base is not greater than Limit |
| The range overlaps the region irq. | the range overlaps another region (here `irq`); Add and Edit, the edited region is not compared with itself |
| All 8 regions are in use. Delete one first. | Add only: all 8 regions are in use |

After a successful add, the new region is selected (Stack Monitor
summary card and the row in the Stack Regions window).

### Reset and delete

- **Emulator reset** - the region definitions are preserved, Min and
  the counters of all regions are zeroed (= "start over from the
  beginning").
- **Reset Watermark** on the Stack Monitor toolbar - resets Min and the
  counters of the selected region only.
- **Arrow icon (Reset Watermark)** in a row of the Stack Regions
  window - the same for the given region. Reset does not ask.
- **Trash can icon (Delete)** in a row of the Stack Regions window -
  removes the region entirely. It asks first with **Delete Region?**
  ("Delete the stack region irq? Its Min and the Push and Pop counters
  are lost.") with the buttons **Cancel** and **Delete** (red). Esc
  deletes nothing and neither does Enter, **Delete** has to be clicked.

## Breakpoint at SP-256

A button on the Stack Monitor toolbar for a quick safety net "if the
stack drops more than 256 B below the current value, stop":

1. Threshold = current SP - 256 (a 16-bit wrap at SP < 256 is kept;
   the value is visible and can be edited in the breakpoint editor).
2. Creates an execution breakpoint of type **SP_THRESHOLD** with this
   threshold in SINGLE mode (stops when SP crosses the threshold
   downwards).

In the breakpoint editor you can switch to WINDOW mode, change values,
etc. The button is disabled until the first data arrives.

## SP history

A ring buffer of 4096 `{cycles, sp}` samples. A sample is recorded **on
every SP change**. Recording is switched on with the **History** toggle
on the toolbar of the Stack Monitor or of the Stack History window, or
with the **Turn History On** button in the empty state of the Stack
History window.

- Default off = zero overhead.
- The recording state is saved into `.ini`, so it is preserved across
  runs.
- Switching recording off discards the recorded samples.
- Samples are added only while the emulation runs; none is added while
  it is paused.
- The windows take the recording state from the emulator at every data
  refresh, so they also show recording switched on or off elsewhere
  (MCP `emu_stack_history_enable`).

### Chart

The chart is in the SP history section of the Stack Monitor and over
the whole Stack History window. It draws:

- the SP line over time (X = sample index, Y = SP value),
- optionally a strip of change marks above the line (Show events in the
  Stack Monitor, Events in the Stack History window): red = PUSH,
  green = POP, amber = another change (LD SP, interrupt acknowledge).
  With dense data (more samples than twice the width) only the amber
  marks,
- a vertical line under the mouse pointer with a tooltip (sample index,
  SP, cycle and the change from the previous sample),
- the selected sample as an amber vertical line. A click selects the
  sample under the pointer, a second click on the same sample removes
  the selection; the **Clear** button next to the `Selected: ...` line
  removes it too.

### Stack creep

The slope is a linear regression of SP over cycles across the last 256
samples. When there are at least 256 samples and the slope drops below
-0.0001 SP per cycle (SP decreases over time), the amber **stack
creep** warning lights up - it indicates a slowly decreasing SP
(asymmetric PUSH/POP, stack leak). The warning is shown only when
history is on:

- in the Stack Monitor in the summary card (triangle and text, the
  tooltip shows the slope),
- in the Stack History window in the status line.

### Emulator reset

On emulator reset, the ring buffer is emptied and the chart returns to
the empty state. The recording state is preserved.

## Stack History window

A standalone floating window (Alt+Shift+H or Debugger -> Stack History)
shows the SP history chart over the whole window (the chart resizes
with the window in both directions). Default size 760 x 420 px.

```
+--- Stack History ---------------------------------------------+
| View                                                          |
| [History] [Events]                                            |
| First SP 0x.... at cycle ...   Last SP 0x.... at cycle ...    |
| Selected: sample N   SP 0x....   cycle ...  [Clear]           |
| [strip of change marks]                                       |
| [SP chart over the rest of the window]                        |
| o Recording is on        Samples: 512   Slope: <slope> SP/cycle|
+---------------------------------------------------------------+
```

- **View menu:** Stack Monitor (Alt+S).
- **Toolbar:** the **History** toggle (the same option as in the Stack
  Monitor) and the **Events** toggle (change marks above the chart; the
  same option as Show events in the Stack Monitor).
- **Body:** the `First SP ... Last SP ...` line in small text, with a
  selected sample the `Selected: ...` line with a **Clear** button, and
  the chart over the rest of the window.
- **Status line:** on the left an indicator and `Recording is on` /
  `Recording is off` (and `stack creep` in amber), on the right
  `Samples: N   Slope: <slope> SP/cycle`. The tooltip over the right
  part explains how the slope is computed.
- **Empty state** with recording off: **SP history is off** with a
  **Turn History On** button that switches recording on. With recording
  on but no samples: **No samples yet**, while the emulation is paused
  **The emulation is paused** with a sentence that samples are added
  only while it runs (Alt+P).
- The window shares the selected sample, the change marks and the
  recording state with the Stack Monitor.
- The window visibility is saved into `.ini`.

## Command failure message

When the emulator does not accept or does not answer a command of the
window (Breakpoint at SP-256, Create BP, Save as bookmark, writing a
word, switching history, resetting and deleting a region), the window
shows a **Stack Command Failed** box with the message and an **OK**
button.

## CDL "S" classification in Memory Heatmap

The Memory Heatmap (standalone window) has, in addition to categories
`R/W/X`, a category `S` (Stack write). The classification is
region-based:

- If at least one stack region is defined and a write targets the range
  `<region.limit..region.base>`, the heatmap records the event as **S**
  instead of W.
- `S` and `W` are mutually exclusive for a single write event.

In the Memory Heatmap window:

- Toolbar - 5th channel `S` (S-only monochrome mode)
- View > `Show S` - visibility of the S category in RGB blending and
  in the threshold test (the `S` channel is disabled while it is off)
- View > Channel Colors - color of the S counter (default cyan)
- Per-cell tooltip + Selected cell in the side panel: `S`, the counter
  and its percentage of the region maximum
- Region statistics: row `S` with the sum and the maximum

The default state (no region) = the `S` counter stays 0 across all of
memory, the behavior is the same as without the S category.

## Constants

| Constant | Value | Meaning |
|----------|-------|---------|
| Table rows | 40 | Total number of rows of the memory table |
| Default SP row position | 32 | Rows above the SP row in the default state (7 below it) |
| SP row position after Center SP | 20 | Rows above the SP row (SP in the middle of the table) |
| SP row position range | 1 to 39 | Rows above the SP row; the SP row cannot go to the very top row |
| Stack regions max | 8 | Maximum number of regions |
| Region name length | 31 | Maximum number of name characters |
| SP history ring buffer | 4096 | Number of samples |
| Slope window | 256 | Samples for the slope and for Trend |
| Stack creep threshold | -0.0001 SP/cycle | Slope below which the warning appears |
| Word change highlight | 0.5 s | Amber highlight after a change (only after a quiet period) |
| Refresh interval | 100 ms | Window data refresh frequency |

## Persistence

Configuration file `cfgmain.ini`:

### Section `[STACK_REGIONS]`

| Key | Type | Description |
|-----|------|-------------|
| `count` | unsigned | Count of defined regions (0..8) |
| `region_<i>_name` | text | Name of region i (i=0..7) |
| `region_<i>_base` | unsigned | Base address of region i |
| `region_<i>_limit` | unsigned | Limit address of region i |

Min, the Push and Pop counters and the SP history ring buffer are NOT
saved (running state, zeroed at emulator startup).

### Section `[STACK_HISTORY]`

| Key | Type | Default | Description |
|-----|------|---------|-------------|
| `enabled` | bool | 0 | SP history recording state |

### Section `[STACK_PANEL]`

| Key | Type | Default | Description |
|-----|------|---------|-------------|
| `sp_lines_above` | unsigned | 32 | SP row position in the table (number of rows above SP). Read clamped to 1 to 39; the value 0 from an older version is read as 1. |
| `lock_sp_center` | bool | 0 | Key of an older version. The value 1 on read puts the SP row in the middle (20); when the INI also contains `sp_lines_above`, `sp_lines_above` applies. Always saved as 0. |
| `show_regions_window` | bool | 0 | Visibility of the Stack Regions window |
| `show_history_window` | bool | 0 | Visibility of the Stack History window |

### Memory heatmap - section `[DEBUGGER]` (S classification)

| Key | Type | Default | Description |
|-----|------|---------|-------------|
| `mhwindow_color_s_rgba` | unsigned | cyan | RGBA color of the S category |
| `mhwindow_show_s_category` | bool | 1 | Show S toggle in the heatmap window |
| `mhwindow_color_mode` | keyword | RGB | Extended with the value `S` |

### Load and save

- **Load** at emulator startup: regions are loaded with full validation
  (an invalid record is silently skipped, the others are loaded).
- **Save** at emulator shutdown. Adding, removing or resetting a region
  is not saved immediately - the loss risk between exit and the real
  disk write is acceptable (regions are not a user document).

### Backward compatibility

An old INI file without the `[STACK_*]` sections: the emulator starts
with default values (count=0, enabled=0, sp_lines_above=32). The
sections are created on the next exit. No crash, no error message.

## Keyboard shortcuts (summary)

| Shortcut | Action |
|----------|--------|
| Alt+S | Toggle Stack Monitor window visibility |
| Alt+Shift+S | Toggle Stack Regions window visibility |
| Alt+Shift+H | Toggle Stack History window visibility |

In the Add Region / Edit Region modal: Enter confirms, Esc closes. When
editing a word: Enter writes, Esc cancels. In the Delete Region?
question: Esc deletes nothing, Enter does not press the red **Delete**.

## Typical workflows

Recommended program types:

- **A short MZ-700 text program** (default SP 0x10F0) - quick test:
  add a region (Base = 0x10F0, Limit = 0x1000), watch Min drop during
  execution.
- **A demo with an IM 2 interrupt handler** - visible PUSH/POP pattern
  in the Push and Pop counters, the interrupt handler frame in the
  table around SP.
- **A program with a mid-frame palette change and a heavy interrupt
  handler** - deep stack, verify a deep Min and the SP % column in the
  Stack Regions window.
- **A CP/M application** - several stacks (BIOS with 3 stacks
  STCK0/STCK1/STCK3 and the application stack).

Verifying functionality:

1. Open the debugger (Alt+D), open the Stack Monitor (Alt+S).
2. The summary card shows the current SP (e.g. 0x10E4), Region
   `(none)`, Depth `-`.
3. View -> Stack Regions (Alt+Shift+S), **Add Region...** -> modal ->
   **Add**.
4. The region appears in the table of the Stack Regions window and in
   the Region choice of the Stack Monitor and is selected.
5. Summary card: Depth shows Base - SP.
6. Step Into / Step Over - the values update, the `SP` mark moves.
7. After a few PUSHes: Min in the Stack Regions window drops below
   Base, the `min` mark appears in the table on the Min row.
8. **Reset Watermark**: Min returns to Base, the `min` mark moves to
   the Base row (if Base is visible in the table; when SP == Base, `SP`
   takes precedence).
9. **Breakpoint at SP-256** - the Breakpoints window (Alt+B) shows a
   new breakpoint of type SP_THRESHOLD with the threshold SP - 0x100.
10. Trash can icon in the Stack Regions window -> **Delete** - the
    region disappears, the Region choice returns to `(none)`.
11. Emulator reset - the regions remain defined, Min and the counters
    are zeroed.

## Related documentation

- [cpu-window.md](cpu-window.md) - CPU Registers window
- [breakpoints/README.md](breakpoints/README.md) - Breakpoints
  including SP_THRESHOLD
- [callstack.md](callstack.md) - Callstack window
- [memory-heatmap.md](memory-heatmap.md) - Memory Heatmap window
