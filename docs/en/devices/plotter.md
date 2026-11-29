# Plotter MZ-1P16 - user documentation

The MZ-800 and MZ-1500 emulators emulate the Sharp MZ-1P16 four-color pen
plotter on the printer interface (Z80 PIO). The plotter has its own
microcontroller, which the emulator runs together with the machine; a
program prints to it the same way as on the real computer. The MZ-700
emulator does not have the plotter.

## Connecting the plotter

The plotter is disconnected by default. In the emulator window the plotter
window is the connection: the plotter is connected while its window is
open and disconnected while it is closed.

- **HW & Devices > Printer > Plotter MZ-1P16 connected** opens the window
  (and so connects the plotter); the same item closes it again. **Open
  plotter window** in the same menu opens it too.
- Closing the window (the close button or Esc) disconnects the plotter.
  The drawing stays on the paper and is there again when the window is
  opened the next time.
- The command-line option `--mz1p16` and the setting `active = 1` in the
  section `[MZ1P16]` of the INI file connect the plotter at start and open
  its window right away. The setting is saved at exit, so a plotter window
  that was open is open again after the next start.

When the plotter is connected, the printer standard switches to MZ and
stays locked while the plotter is connected (**Printer Standard:** in the
Printer menu). Capturing the printer output to a file works at the same
time.

While inputs are recorded or replayed, the emulator refuses to connect or
disconnect the plotter (the message window says so); the window then stays
as it is and its status line shows the real state.

In the `--headless` mode there are no windows: the plotter is connected
when the option or the INI setting says so at start, and stays connected.

## Window

### Toolbar

| Control | What it does |
|---------|--------------|
| **Save...** | Saves the drawing as a PNG image (see below). Disabled while nothing is drawn. |
| **Clear paper** | Clears the drawing and resets the plotter (the carriage returns home). With a drawing on the paper it asks first (**Clear Paper?**); Esc or Cancel keep the drawing. |
| **Reset** | The RESET button of the plotter: resets the plotter; the drawing stays on the paper. |
| **Paper feed** | The PAPER FEED button of the plotter: feeds the paper while the button is held. The preview scrolls with the paper. |
| **Self-test** | The drawing self-test of the plotter (a reset with PAPER FEED held): draws the character set in four colors. The self-test deletes the drawing first, so with a drawing on the paper it asks first (**Run Self-test?**); Esc or Cancel keep the drawing. |
| **Zoom** | The scale of the preview in pixels per motor step at the UI scale 100 % (0.10 to 3.00, default 1.50; a double click on the slider returns 1.50). The preview grows with the UI scale, like the rest of the window. |
| **Show carriage** | Shows the position of the carriage on the paper while the plotter is connected: a filled red mark with the pen down, an empty blue one with the pen up. |

Clear paper, Reset, Paper feed and Self-test are refused while inputs
are recorded or played back (Replay).

### Paper

The paper has the fixed width of the carriage travel (554 motor steps)
and grows down like a roll as the plotter draws or feeds the paper. When
the window is wider than the paper, the paper is in the middle. An empty
paper shows only the start of the roll and below it what to do. The
preview draws only the part of the paper that is visible in the window.

The plotter keeps at most 131072 strokes; further strokes are dropped and
the status line shows how many (dropped N).

### Status line

On the left a light and **Connected** (green while the plotter is idle,
amber while it is busy); for 5 seconds after a save the result is shown
there instead. **Not connected** with an empty ring shows only for a moment
after the window opens, or when the emulator refused the connection (inputs
are recorded or replayed). On the right: the carriage position **X** and **Y** in motor
steps, the pen color with a swatch, **Pen up** or **Pen down**, **Busy** or
**Idle** (the BUSY signal the plotter reports to the computer) and the
number of **Strokes**.

### Keys

| Key | What it does |
|-----|--------------|
| `Esc` | Closes the window (not while a dialog is open or while a value is typed into the Zoom field). Closing the window disconnects the plotter. |

The global shortcuts of the emulator work in the window as in the other
tool windows.

## Saving the drawing as PNG

**Save...** opens a file dialog (default name `plotter.png`, the folder
used last for plotter output). When the file exists, the dialog asks
before overwriting it. The image contains the drawn area only (not the
whole width of the paper), 3 pixels per motor step, with a 12 pixel margin
on a light grey background.

The result is reported: **Saved to <file>** in the status line, or the
**Save Failed** dialog with the cause (nothing is drawn, the PNG image
could not be created, the file cannot be opened, writing or closing the
file failed), the file and the system error.

## Settings

| INI section | Key | Meaning |
|-------------|-----|---------|
| `[MZ1P16]` | `active` | The plotter is connected (1) or disconnected (0) at start. |
| `[PLOTTER_UI]` | `zoom` | Zoom of the preview, 0.1 to 3.0 (default 1.5). |
| `[PLOTTER_UI]` | `show_carriage` | Show carriage, 1 = on (default), 0 = off. |
