# Live test

Live test is a UI helper in the breakpoint editor that lets you
evaluate any condition expression against the **current emu state**
**without having to create and save a BP**. It is used to debug
expressions before they are finally written into `condition` or
`action`.

## UI

The `Live test` section is the last block of the `Trigger` tab in the
breakpoint editor (`New Breakpoint` / `Edit Breakpoint #N`), below the
rows of the chosen type.

Components:

- **Expression field** - with the placeholder `expression`, across the
  width of the form. Enter in the field evaluates the expression.
- **The `Test` button** - to the right of the field, on the same row.
- **Result** - the row below the field. Format `= <dec>  (0x<hex>)` in
  green for success, the error text in red for a syntax/eval error.

The field is not tied to the condition or action field - it is an
independent scratch buffer per editor session. The value is not
stored anywhere (not into the BP, not into persistence).

## Context population

After pressing `Test` the expression context is filled from the
live emu state:

- **CPU registers** - the current contents of the Z80 CPU.
- **Cycle** = cumulative GDG pixel ticks (not the Z80 T-state counter).
- **Frame** = number of complete frames.
- **Scanline** = current raster row of the beam.
- **BankPC**, **BankAddr** = current banking zone for the PC address.

Fields that depend on the BP hit context (Address / Value / IsRead /
IsWrite / IsExec / IsPort) stay at 0 / false (= the caller usually
fills them per-type via the enforcement layer, but Live test has no
hook context).

### What Live test fills = works

- **CPU registers** - `A`, `B`, `C`, `D`, `E`, `H`, `L`, `BC`, `DE`,
  `HL`, `SP`, `PC`, `IX`, `IY`.
- **Z80 flags** `Cf`, `Zf`, `Sf`, `Pf`, `Hf`, `Nf` - bit decomposition
  from F.
- **Shadow registers** `AF'`, `BC'`, `DE'`, `HL'`.
- **`I`, `R`, `IM`, `IFF1`, `IFF2`**.
- **`PC`, `SP`** - the main special registers.
- **`BankPC`, `BankAddr`** - banking zone for the current PC.
- **Memory deref** `[addr]`, `{addr}` - reads through live emu memory
  (through the current banking).
- **`$vars`** - global storage (persistent, shared across all BPs).
- **Built-in functions** `min`, `max`, `abs`, `if`, `bit`, `s8`, `s16`,
  `s32`.
- **`Cycle`, `Frame`, `Scanline`** - from GDG state.

### What Live test does NOT fill = always 0 / false

- **`Address`, `Value`** - without a BP hit context both are 0.
  Expressions `Address` / `Value` always return 0 in Live test.
- **`IsRead`, `IsWrite`, `IsExec`, `IsPort`** - all false. Expressions
  like `IsWrite && Value == 0x42` are always false in Live test.
- **`self_id`** - explicitly -1, not the ID of any BP (not even the
  one being edited).

The I/O port read `port[N]` works as everywhere else: a probe without
side effects (see `expression-syntax.md`: for most chips it returns a
cached chip state or the bus latch instead of the value an `IN` would
read).

## When the expression is evaluated

The emulator itself evaluates the expression, not the window. All
identifiers of one expression come from the same moment:

- **Paused emulation** - evaluated right away (within about 20 ms), the
  result is the state the debugger shows.
- **Running emulation** - evaluated at the end of the current frame. The
  result is the state at that moment, which keeps changing; it is fine
  for "right now A is 0x42", not for precise debugging.

If the emulator does not answer within one second, the result is
`The emulator did not respond in time.`

Recommendation: use Live test **while the debugger is paused** (=
classic workflow before pressing Run).

## Debugging examples

### Test a CPU register

```
A == 0x42
```

Returns 1 if the current A register of the emu is 0x42, otherwise 0.

```
HL & 0xFF00 == 0x4000
```

Tests the upper byte of HL.

### Memory probe

```
[0xE000]
```

Reads a byte from memory at address 0xE000 (through the current
banking) and returns the value.

```
{0xC000}
```

16-bit read from 0xC000 (low byte at 0xC000, high byte at 0xC001 -
little endian).

### Banking-aware

```
BankPC == 1
```

Tests whether the current PC is in zone ROM_LOWER (= zone value 1).
Useful to detect "code in the ROM monitor".

### Built-in functions

```
if(A < 10, 1, 0)
```

Returns 1 if A < 10, otherwise 0.

```
bit(F, 6)
```

Extracts the Z flag bit (= flag bit position 6 in the F register,
equivalent to `Zf`).

### $vars

```
$myCounter
```

Reads a user var (= it must have been previously set by an action
`set $myCounter = ...` in some BP, manually via the UI panel
`Variables` (Debugger -> Variables), or via the programmatic API).

```
$myCounter > 100
```

Tests a threshold. A non-existent name -> 0 (= no error). Detail in
`vars.md`.

## What CANNOT be tested

These expressions are **syntactically valid** in Live test but do not
give a meaningful result:

- **`Address`, `Value`** - always 0 (= no BP hit ctx).
- **`IsRead`, `IsWrite`, `IsExec`, `IsPort`** - always false.
- **`Cycle`** - returns GDG pixel ticks (= not pure Z80 T-state).
  For per-frame relative timing it is OK.
- **Side-effect memory read** `[addr]!` - parsed, but the `!` flag is
  ignored in Live test (= always a regular memory read without
  side-effect: MEM_R breakpoints on the address do not fire, see
  `expression-syntax.md`).
- **Side-effect port read** `port[N]!` - ditto: read as the probe
  `port[N]`, the chip state does not change.
- **Hit count / skip count semantics** - per-BP runtime state, the
  expression has no access to it.

To test conditions that depend on the hit ctx (= "what happens on
MEM_W 0xE000 with value 0x42") you must actually create the BP and
observe its fire (= action `log "%X", Value`).

## Related documents

- `expression-syntax.md` - complete grammar of condition expressions
  (= what can be tested in Live test)
- `action-dsl.md` - action DSL syntax (= Live test evaluates **only**
  the expression, not the action; there is no analog for the action)
- `types.md` - per-type context (= what BP enforce fills, in contrast
  to Live test)
- `README.md` - subsystem overview
