# Per-chip detail panels (CTC / PPI / Z80 PIO / PSG)

Four separate debug windows that show the current internal state of
the emulated machine's peripheral chips. They complement the generic
**I/O Ports Overview** window - that one shows a flat mapping of ports
and their current value, while these panels give a structured view of
a specific chip (counter states, keyboard matrix, PSG latch phase,
interrupt vectors, etc.).

The panels are strictly **observational** - they only read and display,
they never modify the running emulation. You can leave them open all
the time.

| Panel | Shortcut | Available on |
|-------|----------|--------------|
| CTC 8253 State | Alt+Shift+C | MZ-700, MZ-800, MZ-1500 |
| PPI 8255 State | Alt+Shift+I | MZ-700, MZ-800, MZ-1500 |
| Z80 PIO State | Alt+Shift+Z | MZ-800, MZ-1500 (MZ-700 has no such chip) |
| PSG SN76489 State | Alt+Shift+G | MZ-800 (mono), MZ-1500 (stereo) (MZ-700 has no such chip) |

The MZ-700 does not have Z80 PIO or PSG SN76489 chips - the
corresponding menu items, keyboard shortcuts and windows are not
present at all in the MZ-700 build.


## Activation and persistence

Open a panel via any of these:

- Menu **Debugger -> CTC State** (or PPI State / Z80 PIO State / PSG State).
- Keyboard shortcut **Alt+Shift+C / I / Z / G**.
- From DBG Workplace - the **Workplace -> CTC / PPI / Z80 PIO / PSG**
  submenu lets you enable the panel to open automatically together
  with the main debugger window. Off by default.

The window position is remembered between emulator runs. The windows
have a fixed width and their height follows the content, so there is
nothing to resize and nothing to scroll. **Esc** closes the window.
State polling only runs while the window is open - closed windows do
not load the emulator.


## Common UI elements

- **Register band** - a card with the register name, its hex value,
  one cell per bit (highest bit on the left), brackets with field
  names below the cells and the decoded meaning as lines of text on
  the right.
- **Register list** - one row per register: name, hex value, bit
  cells and a short note.
- **Bit cells** - a bit that is 1 is a filled cell, a bit that is 0 is
  an outline only. A greyed cell means the value is not tracked.
- **Comparison table** - row names on the left and one column per
  counter or channel, so the same value can be compared side by side.
- **Name / value table** and **strip** (a row of name / value pairs
  at the top of the window) for the remaining state values.
- 0/1 flags are drawn as an indicator next to the digit - a hollow
  ring for 0, a filled green circle for 1.
- **Change highlight** - a value that changed after at least 0.5 s
  of quiet is drawn amber for 0.5 s; a value that changes more often
  stays without highlighting after the first blink. After the window
  is opened or a tab is selected, the quiet counts from that moment
  (what happened before is unknown), so a value that changes all the
  time does not blink then either. In a register band and a register
  list the bit cells that changed are amber as well.
- Rows carry human-readable labels. Hover a row name with the mouse
  for a tooltip with the description of the value; the tooltip also
  shows the internal field name of the emulator.
- 16-bit counter values are shown in hex together with decimal.
- Enum values (modes, states) are decoded into text (e.g. `Mode 3
  Square wave`).
- A text that does not fit is shortened with an ellipsis; the tooltip
  shows it in full.


## CTC 8253 State

The Intel 8253 chip is a triple counter / timer. Three independent
channels (CTC0, CTC1, CTC2), each 16-bit, six operating modes and
optionally BCD counting. The CTC drives audio (CTC0), generates an
internal clock signal and serves as an interrupt source.

### Control word

A register band with the last Control Word that the CPU wrote to the
control port: the hex value, eight bit cells with the fields SC / RL /
MODE / BCD marked below them, and one decoded line per field.

| Field | Bits | Meaning |
|-------|------|---------|
| SC | D7-D6 | Select Counter - 0 = Counter 0, 1 = Counter 1, 2 = Counter 2, 3 = Illegal (Read-Back not supported) |
| RL | D5-D4 | Read/Load Format - Latch / LSB only / MSB only / LSB + MSB |
| MODE | D3-D1 | Operating mode 0 through 5. Values 6 and 7 are aliases of Mode 2 and 3; the line then shows for example `(6 -> 2)` |
| BCD | D0 | 0 = binary counting, 1 = BCD (4-decade) |

### Counter table

One comparison table with the columns **CTC0**, **CTC1** and **CTC2**.
All three counters are visible at once.

| Row | Meaning |
|-----|---------|
| OUT | Current counter output level |
| GATE | Last GATE input level |
| Mode | Current mode (Mode 0 Interrupt on Terminal Count, Mode 3 Square wave, etc.) |
| BCD | Binary / BCD counting |
| Read/Load format | How many bytes and in what order the CPU reads/writes |
| State | Internal state machine (LOAD / COUNTDOWN / WAIT_GATE1 ...) |
| Load done | Preset was fully written and is now active |
| R/L sequence byte | Index of the current byte in the ongoing Read/Load sequence |
| Latch pending | 1 = a latched value is waiting to be read |
| Counter | Current counter value (live countdown) |
| Preset (active) | Preset that the counter is loaded with |
| Preset (queued) | A newly written preset that waits to be applied |
| Read latch | The latched value for the pending read sequence |
| Mode 3 target | Mode 3 only: target value of the current half-period |
| Mode 3 half period | Mode 3 only: half period (50 % duty square wave) |
| Last event (ticks) | Emulator time of the last processed event of the counter |
| Scheduled event (ticks) | Emulator time of the next scheduled event, or `(inactive)` |
| Output callback | `registered` when something in the emulator listens to OUT changes (audio, interrupt line), otherwise `(none)` |

The two Mode 3 rows are always shown. A counter that is not in Mode 3
shows `-` in them.

### Tip - tracking mid-frame palette effects

If you are debugging a program that switches the palette or border
colour in the middle of the frame (classic raster trick), watch the
**Counter** row in the CTC2 column. As soon as it reaches zero,
an interrupt fires in which the game writes the new colours. If
Counter freezes or never moves, no interrupt is generated - usually
a wrongly written preset or the INT mask disabled in PPI Port C.

### Tip - silent audio

If channel CTC0 runs correctly (Counter ticks down from Preset
(active) to zero in Mode 3) but you hear silence, check PPI State for
PC0 (audio mask) - value 0 means muted, 1 means passing through.


## PPI 8255 State

The Intel 8255 chip has three 8-bit ports (A, B, C). On
MZ-800 / MZ-700 / MZ-1500 it handles the central I/O - keyboard
column sampling, CMT data input, tape motor control, beeper mask,
VBLN signal.

The window has three tabs: **Ports**, **Keyboard matrix** and
**Autotype**. The window keeps the same size when you switch tabs.

### Ports tab - Control word

A register band with the last byte written to the PPI control port.
The PPI uses two interpretations depending on bit D7:

- **Mode Set (D7 = 1)** - mode and direction configuration for each
  port. The bits set the directions of ports A, B, the upper and
  lower halves of C and the mode groups.
- **Bit Set/Reset (D7 = 0)** - one-shot set or reset of a specific
  Port C bit.

The band shows only the interpretation that is valid for the current
value of D7 - both the field names below the bit cells and the
decoded lines change with it.

### Ports tab - Port A (keyboard column)

Port A is an output port. The CPU writes here which keyboard matrix
column it wants to sample. Bit decoding:

| Bits | Meaning |
|------|---------|
| D3-D0 | Keyboard column (0-9) |
| D4 | JOY1 enable (active LOW, MZ-800 / MZ-1500 only) |
| D5 | JOY2 enable (active LOW, MZ-800 / MZ-1500 only) |

On the MZ-700 the JOY1/JOY2 lines display a "not present on this arch"
note.

### Ports tab - Port C

Port C has some output bits (D0-D3) and some input bits (D4-D7). The
output bits are shown directly from the PPI (idle state), PC4 shows
the value the program would read. Input bits D5-D7 are computed by
the real hardware only at the moment of read - their bit cells are
greyed, their lines carry no value and the band says "PC5-PC7 are
computed when the port is read". The panel does not track them
because reading them would have side effects (CMT sample shift, GDG
raster evaluation).

| Bit | Dir | Meaning |
|-----|-----|---------|
| D0 | OUT | CTC0 audio mask (0 = mute, 1 = pass through). Not present on MZ-700. |
| D1 | OUT | CMT data out (bit going to the tape) |
| D2 | OUT | CTC2 INT mask (0 = blocked, 1 = enabled) |
| D3 | OUT | CMT motor control (rising edge toggles the motor) |
| D4 | IN  | CMT motor state (current motor state) |
| D5 | IN  | CMT data in (computed on read) |
| D6 | IN  | Cursor blink generator (computed on read) |
| D7 | IN  | VBLN - vertical blanking flag (computed on read) |

If you need to track D5-D7 live including the side effects, open the
**I/O Ports Overview** window, which reads the port the same way the
CPU does.

### Keyboard matrix tab

When the CPU reads Port B, the PPI returns the bits of the keyboard
row that corresponds to the column currently set on Port A. The tab
shows the entire matrix - 10 columns x 8 bits - as a grid. The
**View** switch above the grid selects one of three views:

| View | Shows |
|------|-------|
| **Combined** | What the CPU really gets on IN (physical keyboard AND virtual) |
| **Physical** | Physical SDL keyboard only |
| **Virtual** | Virtual keyboard only (VKBD / autotyping) |

The polarity is **active LOW** - a filled cell means the key is
pressed (bit 0), an empty cell means released (bit 1). The column
headers 0 to 9 are the PA value, the b0 through b7 rows correspond
to the bits of Port B.

### Autotype tab

A table with the state of the virtual keyboard autotype. Useful for
debugging VKBD macro scripts or when a program does not react to
virtual keyboard input.

| Row | Meaning |
|-----|---------|
| Remaining text | Text that is still to be typed, or `(none)` |
| Text position | Index of the current character in the text |
| Matrix code | Last decoded key code (column and bit), in hex and binary |
| Shift required | The current character needs Shift |
| Key-down phase | The key is currently held down (as opposed to the gap between keys) |
| Key-down time (ms) / (ticks) | How long a key is held |
| Key-up gap (ms) / (ticks) | Gap between two keys |
| Phase start (ticks) | Time stamp of the start of the current phase |

The tick values are shown as full 64-bit numbers.


## Z80 PIO State

The Z80 PIO is Zilog's dual-port programmable I/O chip, fully
integrated into the Z80 daisy-chain interrupt system. It is used
mainly for joystick and parallel interfacing.

Available **only on MZ-800 and MZ-1500**. The MZ-700 does not have
this chip; in the MZ-700 build the panel is not available (the menu
item, keyboard shortcut and window are compiled out).

### Strip at the top - INT / IEO and deferred enable

| Item | Meaning |
|------|---------|
| INT | The INT bit of the daisy-chain interrupt register |
| IEO | The IEO bit of the daisy-chain interrupt register |
| Interrupting port | Port currently holding INT (Port A / Port B / `(none)`) |
| Deferred enable | Deferred interrupt enable (ICENA) event - `idle`, or `scheduled` with the time when the enable is applied |
| Deferred enable port | Port the event is scheduled for |

When the INT bit is lit, the PIO is driving the bus `/INT` signal
active. The IEO bit (Interrupt Enable Out) is the output to the next
device in the daisy chain - when it is 0, it blocks interrupts from
lower-priority devices.

### Tabs Port A / Port B

Each port has its own tab. A tab contains a register list of six
registers with bit cells and a table of seven state values.

#### Register list

| Row | Meaning |
|-----|---------|
| Control byte (last written) | Last byte written to the control port; the note is its decoded meaning |
| I/O select (Mode 3) | Mode 3 direction mask (bit 0 = output, 1 = input) - shown greyed out outside Mode 3 |
| Data output | Last byte the CPU wrote to the Data port |
| Data input (masked) | Masked snapshot returned by IN |
| Interrupt vector | IM2 vector (bit 0 is always 0) |
| Interrupt mask | Mask of bits watched for the interrupt condition (0 = monitored) |

The Z80 PIO control port is a sequential state machine - the meaning
of a written byte depends on the previous operation. The note next to
**Control byte (last written)** is therefore decoded according to
what the control port expected BEFORE the byte was written: Interrupt
Vector Word, Mode Control Word, Interrupt Control Word, Interrupt
Disable Word, IO Select follow-up or Interrupt Mask follow-up. A Mode
Control Word for Mode 3 and an Interrupt Control Word that announces
a mask stay decoded as such, they are not shown as the follow-up
byte.

#### State table

| Row | Meaning |
|-----|---------|
| Mode | Output (0) / Input (1) / Bidirectional (2) / Control (3) |
| Next control byte | What byte the PIO expects next (Command / IO Mask Control Word / Interrupt Mask Control Word) |
| Interrupt enable | Enabled / Disabled |
| Interrupt function | OR (any bit) / AND (all bits) |
| Interrupt level | LOW (active 0) / HIGH (active 1) |
| Interrupt pipeline | Port INT pipeline state (None / Pending / Received / Re-Pending) |
| Last condition result | Result of the last evaluation of the interrupt condition (TRUE / FALSE) |

### Tip - joystick does not respond

If the joystick does not respond, watch **Data output** or
**Data input (masked)** of the corresponding port in the Z80 PIO State
window - the value must change as you move the stick. If it does not,
the problem is higher up the stack (SDL joystick mapping in iface),
not in the PIO emulation itself.


## PSG SN76489 State

A programmable sound generator - three tone channels plus one noise
channel. The MZ-800 has one chip (mono), the MZ-1500 has two chips
(stereo Left + Right). The MZ-800 can be configured for stereo
depending on the ROM preset.

Available **only on MZ-800 and MZ-1500**. The MZ-700 does not have
this chip; in the MZ-700 build the panel is not available (the menu
item, keyboard shortcut and window are compiled out).

### Latch strip

The PSG uses a two-byte protocol. First the LATCH byte (bit 7 = 1)
selects the target channel and the kind of the following data byte
(tone / attenuation), then the DATA byte (bit 7 = 0) writes the value.

| Item | Meaning |
|------|---------|
| Latched channel (CS) | Index of the channel (0-3) the next DATA byte will go to |
| Next DATA byte targets | `tone / noise cfg` or `attenuation` |

### Channel table

One comparison table with the four channels as columns - **CH 0
TONE**, **CH 1 TONE**, **CH 2 TONE** and **CH 3 NOISE**. A row that
does not apply to a channel shows `-`.

| Row | Meaning |
|-----|---------|
| Attenuation | 0-15. 0 = max volume (0 dB), step -2 dB, 15 = muted (channel off) |
| Level | The same value in dB, for example `0 dB (max)`, `-10 dB`, `silent (off)` |
| Divider | Tone channels: 10-bit value 0-1023, in hex and decimal |
| Frequency | Tone channels: computed output frequency in Hz / kHz |
| Note | Tone channels: nearest note plus offset in cents and the MIDI number (e.g. `A4 +5c (69.05)`) |
| Noise divider | CH 3: 0, 1, 2 = fixed PSG dividers 16 / 32 / 64; 3 = driven by channel 2 tone divider |
| Noise feedback | CH 3: PERIODIC (simple LFSR) / WHITE (XOR feedback, broader spectrum) |
| Waveform | A sketch of the output waveform, see below |

Divider 0 behaves as 1024. Divider 1 gives a constant level (no
oscillation) - the Frequency row then shows "DC (no oscillation)".

### Waveform row

The last row of the table draws a sketch of the output of every
channel according to the current settings of the chip. It is not
a recording of the sound.

Limitations worth knowing:

- A tone channel always draws **4 periods** of a square wave
  regardless of frequency. The purpose is to let you see that the
  channel is actually oscillating and how loud it is, not precise
  timing measurement.
- The noise channel shows a **fixed pattern** - it is the same on
  every redraw and it does not differ between PERIODIC and WHITE
  (see the Noise feedback row for that).
- The height of the waveform follows the attenuation.
- With divider 1 the sketch is a flat line labelled "DC".
- When muted (Attenuation = 15) the output is a flat line in the
  middle labelled "silent".

### Stereo (MZ-1500, optionally MZ-800)

In stereo mode the panel shows two sets below each other under the
captions **Left (chip 0)** and **Right (chip 1)**. Each chip has its
own latch strip and its own table of 4 channels. In mono mode only
one chip is shown, without a caption.

### Tip - silent channel

If a channel sounds wrong:

1. Check Attenuation - 15 = fully muted.
2. Check Divider - value 1 means a constant level, no audible tone.
   Value 0 behaves as 1024.
3. Column CH 3 is the noise channel - it produces noise, not a tone.
4. If the PSG looks fine, check PPI State for PC0 (CTC0 audio mask) -
   it must be 1, otherwise the entire audio path is muted.


## Relation to I/O Ports Overview

I/O Ports Overview and the per-chip panels complement each other:

| Window | Shows |
|--------|-------|
| **I/O Ports Overview** | List of all ports by device and their last value |
| **Per-chip State panel** | Internal structure of a specific chip - sequencers, state machines, partial registers |

A typical workflow: keep I/O Ports Overview open all the time as a
general overview, and open per-chip panels as needed depending on
what you are debugging (CTC State for a raster glitch, PSG State for
an audio problem, PPI State for a keyboard or CMT problem).
