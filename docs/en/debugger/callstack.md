# Callstack window - shadow stack of called routines

## 1. What it is and what it is for

**Callstack** is a standalone dockable window that displays the
reconstruction of the hierarchy of currently in-progress calls (CALL /
RST / IRQ / NMI). It serves to visualize the depth of nested calls and
to diagnose atypical transitions (PUSH+RET trampolines, longjmp
patterns, IRQ accept interrupting a computation).

**It is not a view of the raw stack memory** - that is provided by the
sibling window **Stack Monitor** ([stack-window.md](stack-window.md)).
Stack Monitor shows **what actually lies on the CPU stack in RAM**;
Callstack shows **a reconstruction of who called whom**, built in
parallel with the CPU state. Both windows are used simultaneously -
Stack Monitor for RAM data (PUSH/POP values), Callstack for the call
hierarchy.

### Why a shadow buffer and not parsing SP?

The Z80 has no ABI - no frame pointer, no prologue/epilogue convention.
It is not possible to deterministically reconstruct the call hierarchy
from the CPU stack memory (a routine may POP its own return address as
data, manipulate SP, push arbitrary values, etc.). Therefore the
Callstack **maintains its own shadow buffer**, into which it pushes on
CALL/RST/IRQ accept and pops on RET/RETI/RETN. It is a heuristic, not
a perfect reconstruction - see the Limitations section.

### Covered events

It covers CALL/RET (Z80 `CALL nn`, `CALL cc,nn`, `RET`, `RET cc`),
RST 00h..38h, IRQ accept in IM 0/1/2 and RETI/RETN unwind. NMI accept
is provided in the API contract, but on MZ-800/700/1500 there is no
NMI signal source in the hot path.


## 2. Subsystem activation

The Callstack is **disabled** at emulator startup (zero hot-path
overhead - the Z80 CALL/RET hooks hold NULL). It can be enabled via:

| Path | What happens |
|---|---|
| **INI key** `[CALLSTACK] active=1` | The subsystem is activated at startup, persists |
| **CLI flag** `--callstack` | Force ON over the INI value at startup |
| **Record button** in the window toolbar | Hot-toggle at runtime |
| **Start Recording button** in the empty window | Same as switching Record on |

The `Record` toggle button (the on state has a blue line at the bottom):

- **when switched on**: registers the Z80 CALL/RET hooks and resets the
  shadow + stats (= clean start; it does not ask)
- **when switched off**: deregisters the hooks and keeps the shadow for
  the last view (= you can inspect the last state)

The race window during a toggle while the emu loop is running is
minimal (pointer assignment is atomic on x86_64). In the worst case
1 frame is lost during the transition; no crash.


## 3. Opening / closing

- **Menu:** Debugger -> Callstack (toggle visibility)
- **DBG Workplace:** flag `wp_callstack` (default OFF) - if enabled,
  the window opens together with the main debugger window
- **Default visibility:** closed at startup. The default size is
  860 x 440 px (minimum 600 x 260 px). After opening, the
  position/size is remembered via `imgui.ini`
- `Esc` does not close the window.

The subsystem **runs even when the window is closed** (= the shadow is
updated continuously); the window is a read-only view.


## 4. Window layout

From top to bottom the window has a **View** menu bar, a toolbar, the
frame table and a status line. Illustration (the Line and Px columns
are left out for clarity, `/!\` stands for the warning icon):

```
+--------------------------------------------------------------------------------------------------+
| Callstack (experimental)                                                                     [X] |
| View                                                                                             |
+--------------------------------------------------------------------------------------------------+
| (o) Record  [Interrupts] [Synthetic] (?)                                 [Divergences 1] [Reset] |
+--------------------------------------------------------------------------------------------------+
| #  | Return | Call   | Target | Symbol          | Kind    | Cycles In                            |
| 0  | 0x1234 | 0x1231 | 0x4000 | sound_play      | CALL    | 245                                  |
| 1  | 0x2345 | 0x2342 | 0x5000 | render_sprite   | CALL    | 1248                                 |
| 2  | 0x9000 | 0x4321 | 0x9000 | ISR_VBL         | IRQ2    | 8194                                 |
| 3  | 0x0028 | 0x1003 | 0x0028 | KEY_HANDLER     | RST     | 12388                                |
| 4  | 0x0000 | 0x0000 | 0x0000 | (no symbol)     | /!\SYNT | 25102                                |
+--------------------------------------------------------------------------------------------------+
| Recording is on         Depth 5 (max 12)   Divergences 1   SP swaps 0   Overflow 0   Discarded 0 |
+--------------------------------------------------------------------------------------------------+
```

Addresses in the table, the status line and the tooltips are shown with
the `0x` prefix.

### 4.1 View menu

| Item | Meaning |
|---|---|
| **Frame Column** | Check item; shows or hides the Frame column (hidden by default). |
| **Pxclk Column** | Check item; shows or hides the Pxclk column (hidden by default). |

Columns can also be shown and hidden by right-clicking the table header.

### 4.2 Toolbar

| Element | Meaning |
|---|---|
| **Record** | Recording toggle button (see section 2). Switching it on registers the hooks, empties the shadow and zeroes the counters (without asking). Switching it off deregisters the hooks and keeps the last state. The on state has a blue line at the bottom. |
| **Interrupts** | Toggle chip. On = frames of IRQ in IM 0, 1, 2 and NMI are visible in the table; off hides them (= UI filter; the subsystem keeps tracking them). |
| **Synthetic** | Toggle chip. On = synthetic frames (added when a RET did not match the stack) are visible; off hides them. The `Divergences` counter stays visible. |
| help icon (question mark in a circle) | Tooltip with an overview of the row and column controls. |
| **Divergences N** | Right-aligned; N = number of divergences. Opens the **Divergence Events** dialog (see 4.5). |
| **Reset** | Right-aligned. Empties the shadow and zeroes all counters (= like emu reset, but for the callstack only). When the stack is not empty or any counter is non-zero, it asks first (see below); with no data it clears at once. |

Calls (CALL and RST) are always visible in the table; the window has no
chip for them.

The chip choice persists across emu restarts (cfg section
`[CALLSTACK_PANEL]`, keys `hide_irq`, `hide_synth`; the keys have the
opposite meaning to the chips - `hide_irq` on = the Interrupts chip off).

**Reset confirmation**: the **Reset Callstack?** dialog with the text
"Clear the recorded call stack and all counters (depth maximum,
divergences, overflows, discards)?" and the buttons **Cancel** and
**Reset**.

### 4.3 Table

**Row order = GDB / Visual Studio convention**:

- **#0 (top row) = TOP** = **youngest** frame = **the function the CPU
  is currently in**
- higher `#` = **older** = caller toward the root entry (typically the
  ROM monitor / IRQ vector)
- "Path down the table" = "path up back to the caller"

Columns:

| Column | Meaning |
|---|---|
| **#** | Depth index. #0 = TOP (current), #N = deepest (oldest) frame. |
| **Return** | Return address - **where RET returns from** this frame. For CALL = `call_site + 3`, for RST = `call_site + 1`, for IRQ/NMI = the address the CPU pushed on the stack when accepting it (= address after the interrupted instruction; when woken from HALT the address after HALT). |
| **Call** | Address of the CALL/RST opcode - **where** in memory the instruction that created this frame was. For an IRQ frame the address where the accept caught the program: the same value as Return (= the IRQ accept happened **between** instructions), when woken from HALT the address of the HALT instruction (1 less than Return). |
| **Target** | Target call address = **entry of the routine** that was jumped into. For RST `(opcode - 0xC7) / 8 * 8` (= 0x00, 0x08, 0x10, ... 0x38), for NMI always `0x0066`. For IM 2 IRQ = address loaded from `(I<<8) | vector`. |
| **Symbol** | Symbol resolved against `target`. If no symbol, `(no symbol)`. |
| **Kind** | Frame type (see table below). IRQ and NMI are blue, a synthetic frame grey; a frame marked as divergent is amber with a warning sign (triangle) before the kind. |
| **Frame** | The emulator frame counter at the moment the frame was entered. Hidden by default (View -> Frame Column). |
| **Line** | Raster line at the moment the frame was entered. |
| **Px** | Position within the raster line at the moment the frame was entered (column in the whole line, in pixel clocks). |
| **Pxclk** | Total pixel clock count at the moment the frame was entered. Hidden by default (View -> Pxclk Column). |
| **Cycles In** | Real T-states inside the frame = `cycles_now - cycles_at_entry`. The youngest frame (#0) has the smallest value, the oldest (#N) the largest (= it contains the cycles of the entire calling path below it). |

**Resizable + Reorderable + Hideable** - drag the border between
columns to change the width, drag the header to change the order,
right-click on the header to show or hide a column.

**Row selection**: clicking a row selects it (highlight and a blue bar
on the left). The selection stays on the frame even while the stack
changes at runtime; when the frame disappears, the selection is
cleared.

#### Empty states

When the table has nothing to show, the window shows a text instead:

| Situation | Text | Button |
|---|---|---|
| Recording off and the stack empty | "Recording is off" | **Start Recording** - switches recording on (like Record) |
| Recording on and the stack empty | "The call stack is empty" | - |
| The Interrupts and Synthetic chips hide all frames | "No rows match the filter." | **Show All** - switches both chips on |

#### Kind values

| Kind | Meaning |
|---|---|
| **CALL** | Z80 `CALL nn` or `CALL cc,nn` - taken. |
| **RST** | Z80 `RST n` opcode, Target is `n*8` (0x00..0x38). |
| **IRQ0** | IM 0 IRQ accept - the CPU executes the instruction whose opcode is the byte on the bus; a frame is created only for RST or an executed CALL (instructions that push a return address). |
| **IRQ1** | IM 1 IRQ accept - hardware fixed call to 0x0038. Default MZ-800 ROM ISR. |
| **IRQ2** | IM 2 IRQ accept - call to the address loaded from `(I<<8) | vector`. Tooltip shows the IM2 vector. |
| **NMI** | NMI accept - call to 0x0066. The MZ HW has no NMI signal source. |
| **SYNT** | Synthetic frame - emitted on RET over an empty shadow (= divergence). It is created with the divergence flag, so the table shows it in amber with a warning sign. |

### 4.4 Status line (statistics)

On the left the recording state: **Recording is on** or **Recording is
off**. On the right the counters in the form:

```
Depth N (max M)   Divergences N   SP swaps N   Overflow N   Discarded N
```

| Counter | Meaning |
|---|---|
| **Depth N (max M)** | Current shadow depth / historical maximum since the last reset. |
| **Divergences** | Sum of `Trampoline + Longjmp + Mismatch`. The tooltip over the right part of the status line shows the breakdown. |
| **SP swaps** | Count of manual SP manipulations (`LD SP,nn`, `EX (SP),HL`, ...). |
| **Overflow** | Count of rejected push attempts when the maximum shadow depth was exceeded. The emu is not affected, only the shadow stops growing. |
| **Discarded** | Heuristic signal of stack reset events (= RET where SP flew above the deepest tracked frame, typically warm boot / ROM reset / exception). The shadow is NOT auto-cleared. On sporadic growth (e.g. after ^C) press Reset for a clean start. |

#### Divergences breakdown (hover)

The tooltip over the right part of the status line shows the breakdown
of divergences (Trampoline, Longjmp, Mismatch with an explanation) and
an explanation of the Discarded counter:

| Sub-counter | Meaning |
|---|---|
| **Trampoline** | RET over an empty shadow or an SP-nested trampoline (= PUSH+RET dispatch in the style of a CP/M BDOS jump table). The shadow stays intact if SP-nested. |
| **Longjmp** | RET pop across multiple frames at once (= match deep in the shadow via SP or return_addr). Also covers the ISR-via-RET pattern (= an ISR returning with RET instead of RETI). |
| **Mismatch** | Top mismatch + no deep match (= self-modifying RET address or unknown pattern). Conservative top pop. |

Resetting all counters: the `Reset` button in the toolbar (= also
empties the shadow; with data it asks first) or switching `Record` on.
The counters are also reset on emu reset (F5 / snapshot load).

### 4.5 Divergence Events dialog

Opened by the **Divergences N** button; it is a window centred over the
Callstack window. At the top the sentence "Recent divergence events
(ring buffer, oldest first)", below it a table of the recent events:

| Column | Content |
|---|---|
| **#** | Event order (oldest first). |
| **Kind** | Kind: Trampoline, Longjmp, Mismatch, Discard. |
| **RET Address** | Address of the RET where the divergence occurred. For RETI/RETN, where the hook does not know the addresses, `RETI/N` is shown instead. |
| **Popped Target** | Address the RET popped from the stack. |
| **SP Before** | SP before the RET. |
| **Top Return** | Return address of the shadow top; `-` when the shadow was empty. |
| **Top SP** | SP of the shadow top; `-` when the shadow was empty. |
| **Top Kind** | Kind of the shadow top; `empty` when the shadow was empty. |
| **Depth** | Shadow depth. |

Addresses have the `0x` prefix. With no events the dialog shows "No
divergence events recorded yet.". At the bottom there is the tip "Tip:
RET pc shows where divergence occurred. Open it in disasm to
investigate the calling pattern." and the **Close** button; `Enter` and
`Esc` both close the dialog. The dialog reads the core divergence ring
directly from the UI thread.


## 5. Row actions

### Left click / Shift+click / Double-click

| Action | What it does |
|---|---|
| **LMB click** | Select the row and focus the main Disassembly (#1) at the `Call` address (= **where the function was called from**). |
| **Shift+LMB** | Focus the main Disassembly at the `Target` address (= **entry** of the function). |
| **Double-click** | Open/focus the secondary Disassembly (#2) at `Call`. |
| **Hover** | Tooltip with the click hints and entry details (Return/Call/Target/SP/Kind, IM2 vector, DIVERGENT warning); addresses with the `0x` prefix. |

### Right-click context menu

Full menu shared across the debugger; it belongs to the frame that was
clicked (even if the stack changes under the open menu in the
meantime):

- Focus disasm at Call / Target (slot #1)
- Open Disasm #2 at Call / Target (slot #2)
- Add bookmark at Call / Target (with automatic symbol resolution into
  the name)
- Set BP at Call / Target
- Copy Call address / Copy Target address / Copy Return address (to the
  clipboard in the form `1234h`)


## 6. Worked example - how to read the table

Example from the layout in section 4:

```
#  | Return | Call   | Target | Symbol          | Kind    | Cycles In
0  | 0x1234 | 0x1231 | 0x4000 | sound_play      | CALL    | 245
1  | 0x2345 | 0x2342 | 0x5000 | render_sprite   | CALL    | 1248
2  | 0x9000 | 0x4321 | 0x9000 | ISR_VBL         | IRQ2    | 8194
3  | 0x0028 | 0x1003 | 0x0028 | KEY_HANDLER     | RST     | 12388
4  | 0x0000 | 0x0000 | 0x0000 | (no symbol)     | /!\SYNT | 25102
```

We read **top to bottom = from the current state to the oldest caller**:

- **Row #0**: the CPU is currently inside the function `sound_play`
  (entry 0x4000). The function was called by a CALL instruction at
  address 0x1231; after RET it returns to 0x1234. It has spent 245
  T-states there.
- **Row #1**: the caller of `sound_play` was the routine
  `render_sprite` (entry 0x5000). It itself was called by a CALL at
  0x2342; after its RET the CPU returns to 0x2345. In `render_sprite`
  we have so far spent 1248 T-states (= the difference 1248 - 245 =
  1003 T-states is the time in `render_sprite` **outside** of
  `sound_play`).
- **Row #2**: `render_sprite` was called from the IRQ2 ISR `ISR_VBL`
  (entry 0x9000). The IM 2 IRQ accept happened between instructions -
  PC was 0x4321 and the ISR entry is at 0x9000. When the ISR does a
  RETI, it returns to 0x9000... wait, **Return and Target are the
  same** - this means that at the moment of IRQ accept PC = 0x9000 (=
  the IRQ interrupted normal computation right before the instruction
  at 0x9000). Cycles In = 8194 = total time in the IRQ handler + its
  calls.
- **Row #3**: RST 28h called from 0x1003 - the `KEY_HANDLER` routine
  (entry 0x28). I.e. before IRQ_VBL the program was in the RST 28h
  handler. Cycles In = 12388 T-states.
- **Row #4**: a SYNTHETIC frame (amber Kind with a warning sign) - it
  arose from a divergence. Most likely the shadow was empty (= the
  callstack was activated mid-computation) and the first RET created
  this marker. Cycles In = 25102 = since the push of this frame, 25102
  T-states have elapsed.

**Note on IRQ entry nesting**: RETI from #2 pops that frame and the CPU
returns to 0x9000... but `render_sprite` (row #1) is deeper than
ISR_VBL. This is the **correct** nesting: `KEY_HANDLER` (#3) was called
by RST 28 -> does its work -> IRQ2 interrupts it -> IRQ_VBL calls
`render_sprite` -> `render_sprite` calls `sound_play` -> the CPU is in
`sound_play`. RETI ends only the IRQ frame (= #2), then the CPU
continues in `KEY_HANDLER` from its RET to 0x0028. Meanwhile
`render_sprite` and `sound_play` were "guests" inside the ISR and will
finish with their RETs **before** the RETI.

### Nesting depth vs Cycles In display

Cycles In grows with distance from the TOP (#0 is the youngest = the
fewest cycles). It is not "exclusive time inside that function" - it
is the **total elapsed since the frame push until now**.


## 7. SYNTHETIC frame - when and why

A SYNTHETIC frame arises on a **divergence** - i.e. when RET (or
RETI/RETN) cannot find a matching CALL/IRQ entry in the shadow stack.

### Typical causes

1. **PUSH+RET trampoline** (jump trick):
   ```
       LD HL, target
       PUSH HL
       RET             ; effectively a JP target
   ```
   The shadow stack does not see this sequence as a CALL (PUSH is not
   captured). When the RET arrives, the shadow top contains no match
   -> emit a SYNTHETIC frame, Divergences counter +1.

2. **Manual call frame**:
   ```
       PUSH return_to
       PUSH func_ptr
       RET             ; indirect CALL via RET
   ```
   The same principle.

3. **POP+JP HL** (the routine takes its own return address as data):
   ```
   sub:
       POP HL          ; HL = return address
       INC HL          ; skip 1 byte after the CALL (= immediate data inline)
       JP HL
   ```
   The shadow stack stays consistent (the CALL registered it), but
   subsequent "RET-like" behavior is not captured.

4. **Longjmp pattern** - RET to an entry found deep in the shadow: pop
   N frames at once, Divergences++ (once). Without SYNTHETIC.

5. **Activation mid-execution**: if you switch Record on while
   the CPU is inside a call, the shadow is empty and the first RET
   emits a SYNTHETIC. This is **expected** behavior and after a few
   seconds the shadow re-stabilizes (the Divergences counter will
   however show these initial events).

### What to do with SYNTHETIC

- You see it as an amber `SYNT` Kind with a warning sign in the table
- Hover shows "DIVERGENT (push+ret trampoline or longjmp)"
- It can be hidden by switching the Synthetic chip off (but the
  Divergences counter remains)
- The recent divergence events are listed in the **Divergence Events**
  dialog (the Divergences N button)
- It is not an emulator bug, it is a marker of the imperfect callstack
  heuristic


## 8. Limitations and suitable use

| Limitation | Detail |
|---|---|
| `LD SP, ...` detection | Requires opcode classification; the SP swaps counter is currently always 0. |
| NMI accept push | The API contract is in place, but MZ-800/700/1500 has no NMI source in the hot path. If an NMI were to occur, the push would be missing; the unwind via RETN is auto-balanced by divergence handling. |
| Multi-listener | There is only a single listener slot. Multiple consumers = fan-out in the layer above. |
| `total_cycles` wraparound | After a 32-bit cycle counter wraparound (~1224 s at 3.5 MHz) Cycles In returns a nonsensical value. |
| Pre-activation IRQ frames | If you switch Record on in the middle of an IRQ handler, the shadow is empty; RETI/RETN will emit SYNTHETIC + Divergences. After stabilization press Reset. |

### Suitable use and limitations for OS-like programs

The single-shadow approach tracks **one global** call stack. For a
typical single-stack program (= game, demo, monolithic utility, ROM
analysis, custom Z80 code with consistent stack discipline including
common ISRs) the heuristic works excellently:

- **CALL/RET pairs** match cleanly (= Depth oscillates reasonably,
  Divergences ~ 0)
- **IRQ accept + RETI/RETN** unwinds correctly (= ISR frame push/pop
  without divergence)
- **ISR-via-RET** (= an ISR returning with `RET` instead of `RETI`) is
  captured via the longjmp branch (= return_addr match on the IRQ
  frame). No false discard.
- **PUSH+RET trampoline** (e.g. a tabular dispatch) is classified as
  the Trampoline counter, the shadow stays intact.

### Where the heuristic hits its limits

| Pattern | Consequence | Recommendation |
|---|---|---|
| **CP/M BDOS/BIOS** - each service has its own stack discipline, switching SP between user-stack and BDOS/BIOS stacks. | Divergences + Discarded grow continuously (typically 1-2 / BDOS call). The shadow is recently accurate for the user program scope. | Use **Stack Monitor** (raw SP view) for CP/M analysis. |
| **Multitasking systems** (NIPOS, P-CP/M80, custom RTOS) - per-task stack switching. | The shadow falls apart on a task switch. | Not usable. |
| **HW exception handlers** with stack reset (= warm boot, vector restart) | The Discarded counter grows, the shadow stays intact (= no auto-clear). | After detection click Reset for a clean start. |

### What the counters mean during analysis

| Counter growth rate | Interpretation |
|---|---|
| **Divergences = 0** while the program runs | The heuristic is perfectly in sync with the program. Single-stack discipline. |
| **Trampoline > 0**, the rest ~ 0 | The program uses PUSH+RET dispatch tables. OK, the heuristic understands it. |
| **Longjmp > 0**, sporadically | The program uses a longjmp/setjmp pattern or ISR-via-RET. OK. |
| **Mismatch grows regularly** | The heuristic does not understand the program pattern. Either self-modifying RET addresses, or OS-like multi-stack. Recommendation: compare with Stack Monitor. |
| **Discarded > 0** sporadically (e.g. after ^C) | A stack reset event (warm boot, exception). After detection press Reset. |
| **Discarded grows continuously** | Probably an OS with multi-stack discipline (CP/M). Use Stack Monitor. |


## 9. Coupling to other subsystems

| Subsystem | Coupling |
|---|---|
| **Symbols** | The Symbol column shows the symbol of `target`; names are looked up again after every data refresh of the window and after a change of the symbol database. Fully dependent on loaded `.lbl` / `.map` / `.sym` files. |
| **Stack Monitor** | A sibling raw SP view ([stack-window.md](stack-window.md)). The Callstack and Stack Monitor do not complement each other via API; the user reads them in parallel. |
| **Eventlog** | The Callstack does not emit to the eventlog. The IRQ accept / RST paths go separately through the eventlog. |
| **Breakpoints** | No direct coupling. |
| **Disassembly** | Click/Shift/Double-click on a Callstack row opens Disasm at `Call`/`Target`. |
| **Bookmarks** | Right-click -> "Add bookmark at Call" / "Add bookmark at Target" - automatic symbol resolution into the bookmark name. |
| **Profiler** | A consumer of the listener API. From the `on_enter`/`on_exit` pair it computes inclusive/exclusive cycles per function. |
