# Memory Search - find a variable

Memory Search finds where a program keeps a value - lives, score, a
timer, a position - by narrowing a set of candidate addresses: take a
sample of memory, let the value change in the program, keep only the
positions that changed the same way, repeat. What is left can be
watched, frozen, guarded by a write breakpoint or opened in the Memory
Browser.

Available on MZ-800, MZ-700 and MZ-1500, in the GUI and over MCP (see
[MCP tools](../mcp-server/tools-overview.md), section Memory search).

## Opening the window

- Main menu `Debugger` -> `Memory Search`, or **Alt+Shift+E**.

Whether the window is open is not saved; its settings (space, type,
byte order, ...) are saved in the `[MEMSEARCH_WINDOW]` section of the
configuration. Candidates are not saved.

## Window layout

- **Left panel** - a form with two sections. **Search in** holds what
  to search (**Space**, **Type**, **Bytes**, **Byte order**,
  **Aligned**, **Digits**, **Leading spaces as zeros**, **Allow large
  space**) and the **New Search** button. **Filter** holds the
  condition of one step (**Keep values**, **Compared with**, **Value**
  / **Difference**, **and**, **Mask**, **Not**, **Take new sample**,
  **Preview**) and the **Apply Filter** button. Rows that do not apply
  to the chosen type or operation are hidden.
- **Right panel** - a toolbar with **Sample**, **Undo** and **Redo**
  and, on the right, the number of candidates and `step N, frame M`
  (the step and the frame of the last sample); below it the table of
  candidates.
- **Status line** at the bottom - the message of the last step (for
  example `Removed 1234 candidates.`), an error in red.

The settings of the **Search in** section apply to the next **New
Search**. A running search keeps the settings it was started with; when
the form shows other settings, it says so under them.

## Where to search

**Space** chooses the memory:

| Space | Contents |
|-------|----------|
| User RAM (default) | 64 KB of RAM as the CPU reads it, regardless of what is mapped over it (ROM, VRAM). With a MemExt it is the banks mapped at the moment of the sample |
| Logical Z80 | What the CPU sees now, including ROM, VRAM and the memory-mapped ports at 0xE000 (their values come from the last update of the emulation) |
| VRAM | Text and attribute VRAM of the MZ-700 mode and the four VRAM planes of the MZ-800 |
| MemExt banks | All RAM banks of the memory expansion |
| RAM disks | Banks of the RAM disk and of the PEZIK RAM disks |
| All writable | RAM, VRAM, CG-RAM, PCG, MemExt RAM and RAM disks together |

ROM, CG-ROM and FLASH are never searched. Only connected devices are
included.

If a program switches MemExt banks, User RAM shows different memory at
different samples and the search can lose the variable. Search the
**MemExt banks** instead.

A space over 4 MiB (a 16 MB RAM disk) needs **Allow large space** (up to
32 MiB): the search keeps three samples of the space plus the undo
history in memory.

## What to search for

**Type**:

- `u8`, `s8`, `u16`, `s16`, `u24`, `s24`, `u32`, `s32` - integers without
  / with sign. **Byte order** is a switch: **LE (Z80)** (low byte
  first) or **BE**.
- `bcd` - packed BCD, two digits per byte, 1-4 bytes (**Bytes**). A byte
  with a nibble above 9 is not BCD and the position drops out.
- `digits` - one decimal digit per byte, 1-8 bytes (**Bytes**).
  **Digits** chooses the code: **Raw 0x00-0x09**, **ASCII 0x30-0x39** or
  **Display code 0x20-0x29** (the Sharp MZ display code, what is written
  into the text VRAM). With **Leading spaces as zeros** a space before
  the first digit counts as 0 (ASCII 0x20, display code 0x00). BE = the
  highest digit first, as it is printed.

The rows **Bytes**, **Digits** and **Leading spaces as zeros** are shown
only for the types they belong to.

**Aligned** keeps only positions divisible by the width. A value never
crosses the end of a region.

A score printed on the screen is often easier to find as `digits` in the
VRAM (display code) than in the RAM; a write breakpoint on that screen
position then finds the routine that prints it, and the routine leads to
the variable.

## Searching

1. **New Search** takes a sample; every position is a candidate. When a
   search is already running, it asks first: the new search discards
   the candidates and the undo history.
2. Let the value change in the program (lose a life, wait for the timer).
3. Choose the filter in **Keep values** and press **Apply Filter**. With
   **Take new sample** on (default) a new sample is taken and compared;
   the candidates that do not match are removed.
4. Repeat steps 2-3 until a few candidates remain.

While the emulation runs, a sample is taken at the next frame; when it
is paused, at once. The right side of the toolbar shows the number of
candidates, the step and the frame of the last sample; the status line
at the bottom shows the result of the last step.

**Filters** (list **Keep values**; **Compared with** value, previous or
first):

| Filter | The candidate stays when its value |
|--------|------------------------------------|
| equal to / not equal to / less than / less or equal / greater than / greater or equal | compares so with the reference |
| between | lies between **Value** and **and** (inclusive) |
| increased / decreased | grew / dropped against the previous or the first sample |
| increased by / decreased by / changed by | changed by exactly **Difference** |
| changed / unchanged | changed / did not change |
| bits under mask equal | has the bits under **Mask** equal to the reference (integer types); the mask is entered in hex, the field shows the `0x` prefix |

- **previous** = the sample before the compared one, **first** = the
  sample of New Search.
- **Not** inverts the filter. An invalid BCD or digit value is removed
  anyway.
- Arithmetic has no wrap-around: an u8 going 0x00 -> 0xFF is not
  "decreased by 1".
- **Sample** takes a new sample without filtering. Then filter with
  **Take new sample** off: the last sample is compared with the one
  before it.
- **Preview** marks red the candidates the current filter would remove,
  using the last sample (no new sample).
- **Undo** / **Redo** return the candidates together with the reference
  samples: a filter after Undo compares with the right previous value.

A counter in a game does not have to change between every two samples
(a timer may stand still for a moment). Strict **decreased** then
removes it. More robust: **less or equal** than **previous** in every
step and **less than** than **first** (Take new sample off) to remove
the values that never changed.

Candidates in a region that was disconnected at the sample (MemExt or a
RAM disk removed during the search) stay unchanged and are shown as
disconnected.

## Candidates

The table is shown when fewer than 10000 candidates remain. Columns:
**Region**, **Offset (hex)** (offset in the region), **Z80** (CPU
address with the `0x` prefix, where the cell is visible to the CPU now;
`-` otherwise), **Bytes (hex)** and the values **Current**, **Previous**
and **First**. Without a search, with no candidate left and with 10000
or more candidates the panel shows a hint instead of the table.

Right-click a candidate:

- **Show in Memory Browser** - opens the Memory Browser on that byte.
- **Add to Watch** - adds the CPU address to the Watch window (BCD,
  digits and 24-bit values as bytes). Needs a CPU address. The status
  line says whether the watch was added.
- **Add write breakpoint** - a MEM_W breakpoint on the value: zone RAM
  for User RAM (it does not catch writes into ROM or VRAM at the same
  address), VRAM framebuffer for the MZ-700 text VRAM, the PEHU bank and
  the offset inside the bank for a PEHU MemExt bank (it fires whichever
  CPU window the bank is mapped into), the CPU address for a Luftner bank
  mapped now. Not available for a VRAM plane, CG-RAM, PCG and RAM disks.
- **Freeze at current value** - freezes the bytes of the value (Freeze
  Bytes, see the [Memory Browser](memory-browser/README.md)). The value
  is written back once per frame: the program sees its own change until
  the end of the frame, so a game that decrements lives and tests them in
  the same frame still notices. When the bytes cannot all be frozen (the
  freeze table holds at most 256 bytes), the bytes this action froze are
  released again and the status line reports the failure.
- **Who wrote this byte?** - opens the [RAM Write Log](ram-write-log.md)
  for the cell.
- **Copy address**, **Eliminate** (remove the candidate by hand).

## Related

- [Memory Browser](memory-browser/README.md) - hex view of all regions,
  one-shot pattern search, Freeze Bytes.
- [Watch](watch.md) - live values of variables.
- [RAM Write Log](ram-write-log.md) - who wrote a byte.
