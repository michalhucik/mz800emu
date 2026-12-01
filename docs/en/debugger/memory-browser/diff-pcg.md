# Memory Browser - Memory Diff and PCG characters

**Memory Diff** is a standalone window built on top of the Memory Browser
core: it compares two sources (live memory or a snapshot) side-by-side and
highlights the differences. It is independent of the main Memory Browser
window (singleton) but shares its region and layer definitions (see
[layers-regions](layers-regions.md)). The PCG characters of the MZ-1500 are
edited in the **PCG Editor** window (section 2).


## 1. Memory Diff (V5)

Window for comparing two data sources (A and B) side by side. It
highlights the bytes that differ between A and B and shows a summary
statistic.

### 1.1 Opening

| Path | Action |
|---|---|
| **Menu** Debugger -> Memory Diff | Opens / closes the window (singleton) |

V5 has no dedicated keyboard shortcut - the window opens from the menu only.

### 1.2 Layout

From top to bottom:

1. Row **A** and row **B** - each source has a colored label (A blue,
   B amber), a region selection, a mode selection, a **Take Snapshot**
   button (before, Snapshot Now) and a status: `live`, the size of the
   taken snapshot (`65536 B`) or an amber `no snapshot`. On the right is
   the **Snapshot A at pause** / **Snapshot B at pause** checkbox (see
   1.5), row B also has the **Refresh** (before, Refresh A+B) and
   **Export...** buttons.
2. Summary strip: **Changed** with the count of differing bytes (see 1.7)
   and on the right the **Only changed rows** toggle (see 1.8).
3. Listing of 16 bytes per row: offset within the region (4, 6 or 8 hex
   digits by the size of the longer source; before, always 8), 16 bytes
   of A, a `|` separator, 16 bytes of B. Bytes that differ between A and
   B have an amber background in both halves (before, magenta); a byte
   past the end of the shorter source is `--`.
4. Status line: on the left the region and state of both sources
   (`A: Logical Z80, live    B: Logical Z80, snapshot`), after an export
   the result in green for 5 s; on the right the number of rows.

When opened, A = **Live** and B = **Snapshot**, both over the logical Z80
address space; B has no snapshot yet, so instead of the listing the window
shows **No snapshot of B yet** with a **Take Snapshot** button (before,
the whole memory marked as changed). The same for a source whose region
cannot be read (**Source A has no data**). The default window size is
1040 x 560. **Esc** closes the window (not under an open menu or dialog).

### 1.3 Source region and mode

- **Region** - dropdown over all registered regions (logical Z80 address
  space, physical RAM, VRAM, PCG bank, ...). A and B each have their own
  region; bytes at the same offset are compared.
- **Mode** - how the source gets its data:

| Mode | Meaning |
|---|---|
| **Live** | Current contents of the region, read every UI frame |
| **Snapshot** | Contents taken with **Take Snapshot** (or **Refresh**); kept until you take it again. With **Snapshot A/B at pause** on, it is also taken again at every emulator pause (see 1.5) |

The former third mode **Auto @ pause** is replaced by the **Snapshot A
at pause** / **Snapshot B at pause** checkbox of a source in the Snapshot
mode (before, it worked only together with the Auto-snapshot at pause
checkbox).

Changing the region or the mode discards the snapshot of that source.
A region larger than 4 MB is clamped to its first 4 MB.

Typical combinations:

- A = **Live**, B = **Snapshot** - "what changed since the last Take Snapshot"
- A = **Snapshot**, B = **Snapshot** - comparing two different moments
  (each source taken at a different time)
- A = **Snapshot** with **Snapshot A at pause**, B = **Live** - "what
  changed since the last pause" (after the emulation is resumed)

### 1.4 Take Snapshot and Refresh

- **Take Snapshot** (per source, enabled only in the Snapshot mode) takes
  the current contents of that source's region. The previous snapshot is
  overwritten without confirmation.
- **Refresh** takes a new snapshot for both sources that are not in
  Live mode.

### 1.5 Snapshot A at pause, Snapshot B at pause

A checkbox on the right of the source row (enabled only in the Snapshot
mode). When on, **every** transition of the emulator into pause (manual
stop, breakpoint hit, step) takes a new snapshot of the source. The
snapshot therefore captures the state **at the moment of the pause**. The
status line shows on the right how many pauses took a snapshot
(`Snapshots at pause: N`) while the checkbox of any source is on.
Workflow:

1. Set A = **Snapshot**, turn on **Snapshot A at pause** and set B = **Live**.
2. Stop the emulator (A now holds the state at the moment of the pause).
3. Resume the emulation and perform an in-game action (e.g. pick up an item).
4. B shows the current state - the amber background highlights what
   changed since the pause.

### 1.6 Export

The **Export...** button (in row B) opens a dialog for saving a text
report (extensions `.txt`, `.diff`). The status line reports success
(`Exported N lines to file.txt`), the **Export Error** dialog an error.
**Export...** is disabled while a source has no data (typically B
before its first snapshot); its tooltip says why. The `Changed` line of
the header counts the same way as the summary strip (out of the size of
the longer source, with the percentage); the difference lines keep
their format:

```
# Memory Diff export
# Source A size: 65536, Source B size: 65536
# Changed: 3 of 65536 bytes (0.00 %)
#
0000C010: 50 -> AA
0000C012: 13 -> 99
0000C014: 00 -> 01
```

One `offset: A -> B` line per differing byte (at most 1,000,000 lines).
If the sources differ in size, a `tail mismatch` note is appended.

Useful as an attachment to a bug report or for an audit log.

### 1.7 Statistic

Summary strip above the listing (before, the bottom line of the window):

- **Changed** `X of Y bytes (Z %)` - count of differing bytes X out of
  the Y positions of the listing (Y is the size of the longer source).
  Bytes that only the longer source has count as differing, so the
  percentage never exceeds 100. When a source has no data, `-` is shown
  instead of the counts.
- If A and B differ in size, an amber **sizes differ: A ..., B ... bytes**
  is added (before, [size mismatch A=... B=...]).

### 1.8 Only changed rows

A toggle on the right of the summary strip (a new option, off by default,
kept in the configuration, section `[MEMORY_DIFF_WINDOW]`, key
`only_changed_rows`). When on, it hides the listing rows in which A and B
do not differ; each continuous block of hidden rows (also at the start and
at the end) is replaced by a **N unchanged rows hidden** line across the
listing. The status line then shows `X of Y rows` (rows with a change out
of all rows). When A and B do not differ at all, the window shows **No
changed bytes** instead of the listing, with a **Show All Rows** button
that turns the toggle off. The list of shown rows is built only when the
data changes, not in every frame.

### 1.9 Use cases

| Scenario | Steps |
|---|---|
| Find where the game holds state (HP, score, position) | A = Snapshot, Take Snapshot, perform an in-game action, B = Live -> the highlighted bytes are candidates (Only changed rows shows just them) |
| Verify that a cheat / freeze holds | The same over the HP byte, let the player take damage -> value unchanged = freeze works |
| Compare two save states | Load `.mzs` A, A = Snapshot + Take Snapshot, load `.mzs` B, B = Live -> differences between save points |


## 2. PCG characters (MZ-1500 only)

The PCG (Programmable Character Generator) characters of the MZ-1500 are
viewed and edited in the **PCG Editor** window: all 1024 characters in
screen colors, a canvas with drawing tools, transformations, undo, writing
to the machine and a character set in a file. From the Memory Browser the
item **Show in PCG Editor** in the context menu of the region **PCG bank
1**, **2** or **3** (right click on a byte) leads there: the window opens
and selects the character the byte belongs to (address / 8). See
[PCG Editor](../pcg-editor.md).

The former small editor of one character in one plane (the item **Edit
glyph (single plane)...**) has been removed; the PCG Editor window does the
same and more. The raw bytes of the planes can still be edited directly in
the Memory Browser.


## 3. Related

- [memory-browser](README.md) - main Memory Browser window
- [layers-regions](layers-regions.md) - region and layer definitions
  (required for region selection in Diff and navigation in PCG)
- [search](search.md) - searching for byte patterns (useful together
  with Diff to locate state variables)
