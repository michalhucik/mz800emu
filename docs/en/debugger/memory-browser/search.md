# Memory Browser - Search engine + Pattern Builder + Char Inserter

The search engine in Memory Browser allows searching for byte
sequences, text, word values, regular expressions or expression
results across a single region or all regions of the current
architecture. For convenient pattern construction there is the
**Pattern Builder** (linked HEX and text fields) and the
**Char Inserter** (special character palette).

The search is one-shot. To find a variable whose value you do not know
(lives, score, a timer) by watching how it changes, use
[Memory Search](../memory-search.md).

## 1. Opening the search panel

| Path | What happens |
|---|---|
| **Key** `Ctrl+F` | Opens the search panel and puts the keyboard focus into the pattern field |
| **Search toggle** (magnifier icon) in the toolbar | The same |
| **View > Search** | The same |
| **Key** `Esc` | Cancels a running search; when no search runs, closes the panel |
| **Close button** (x) on the right of the panel | Closes the panel |

The search panel is a part of the Memory Browser window, not a separate
window: two rows under the toolbar, and under them the results table
after **Find All**. After closing, the settings are preserved in cfgmain
(= per instance).

```
[Bytes (HEX + ASCII) v] [56 C1 DA 65 6E C9 ] [Vazeni   ] [+] [clock]  [Find Next] [Previous] [Find All]   [x]
[Current region v] [ ] Match Case   Match at 0xC105                                 Hits: 3 [Clear Results]
```

## 2. Search types

The pattern type drop-down at the start of the first row has 8 variants.
The recommended type for most use is the first one
(`Bytes (HEX + ASCII)`), which is also the default in a clean
configuration; the others are either specialized or kept for backward
compatibility.

| # | Type | Description |
|---|-----|-------|
| 1 | **Bytes (HEX + ASCII)** | Pattern Builder, two linked editable fields (HEX + text). Recommended default. |
| 2 | **Byte sequence (hex)** | Single hex field `AA BB CC`. Kept for compatibility. |
| 3 | **ASCII (current encoding)** | Single text field, compiled via the current encoding. |
| 4 | **Word LE (16-bit)** | A literal like `0x1234` is encoded as little-endian bytes `34 12`. |
| 5 | **Word BE (16-bit)** | A literal `0x1234` is encoded as big-endian bytes `12 34`. |
| 6 | **Masked (AA ?? BB)** | Hex sequence with `??` as wildcard for any byte. |
| 7 | **Regex (POSIX ERE)** | POSIX extended regular expression over raw region bytes. |
| 8 | **Expression (per byte)** | For each byte the expression is evaluated (`Value = byte`, `Address = offset`). Match occurs when the result is non-zero. |

For the types other than Bytes the first row has one pattern field.

In a pattern field the **Up** / **Down** arrows stay in the field (they do
not move the focus elsewhere); **Enter** runs Find Next.

## 3. Pattern Builder (Bytes type)

Two linked editable fields:

- **HEX field** (left): free-form hex `56 C1 DA 65 6E C9`. Spaces and
  commas are optional. Tooltip: `HEX bytes: AA BB CC (spaces optional)`.
- **Text field** (right): rendered from the byte buffer in the encoding
  of the ASCII column (e.g. KOI8-CS -> `Vazeni`, Raw -> dots for
  non-ASCII). The field is editable - each typed character is converted
  to a byte in the current encoding and overwrites the byte buffer, the
  HEX field follows.
- **+** button opens the Char Inserter window for the pattern (= clicking
  a cell in the palette appends a byte to the pattern, not to memory).
- **History** button (clock icon, tooltip `Recent patterns`) opens a
  list of the last 8 patterns; disabled while the history is empty.

### HEX <-> text synchronization

- Edit in the HEX field -> the text field is regenerated (only when the
  text field is **not** being edited).
- Edit in the text field -> re-parse via encoding, update both the
  byte buffer and the HEX field.

The canonical pattern storage = hex string in `search_pattern`. Only
that is persisted in cfgmain.

## 4. Encoding-aware case fold

The **Match Case** checkbox (second row) enables case-sensitive
comparison. When unchecked, search uses an encoding-aware tolower table -
working for **all encodings** where a case pair exists:

| Encoding | Case fold coverage |
|----------|---------------------|
| **Raw** | Latin `A-Z` (0x41-0x5A -> 0x61-0x7A) |
| **SharpMZ EU** | Latin + EU national chars (per SharpMZ EU charset table) |
| **SharpMZ JP** | Latin + JP national chars |
| **KOI8-CS** | Latin + full Czech/Slovak diacritics (A->a 0xE1->0xC1, Z->z 0xFA->0xDA, C->c, R->r, S->s, U->u, T->t etc.) |
| **CG variants** (CG1/CG2/UTF8) | Aliased to canonical `_ASCII` counterpart (identical byte layout, only different render) |

Per byte the fold goes `byte -> character in the encoding -> lowercase ->
byte`.

**Case fold example**: SAPO-P scroll text contains `Vazeni` in KOI8-CS
as bytes `56 C1 DA 65 6E C9`. Pattern `VAZENI` (all uppercase) in
encoding KOI8-CS with **Match Case** off also finds lowercase `Vazeni`
(KOI8-CS uppercase bytes `0xE1/0xFA/0xE9` fold to lowercase
`0xC1/0xDA/0xC9`).

## 5. Char Inserter window

Singleton window with a palette of special characters. From top
to bottom:

1. **Target card** - where a click writes: **Target** (the Memory Browser
   window, Memory Browser #2 to #5, or the name of the target, e.g. the
   search pattern), **Cursor** and **Region** of the target window and on
   the right a state label: **Read only** with a lock (read-only region
   or Edit off, a click writes nothing) or **Edit is on**. Without a
   target the card holds only a sentence saying why.
2. **Tabs** of the code tables (the selected tab is kept until the
   program ends):

| Tab | Encoding | Glyphs |
|-----|----------|-------|
| **ASCII EU** | SharpMZ EU CG1 | MZ CG-ROM bitmaps from `mzglyphs.ttf`, PUA `U+E100-E1FF` |
| **ASCII JP** | SharpMZ JP CG1 | MZ CG-ROM bitmaps from `mzglyphs.ttf`, PUA `U+E300-E3FF` |
| **KOI8-CS** | KOI8-CS | Standard UTF-8 via default font (Czech diacritics) |

3. **Grid** 16x16 (= 256 codes `0x00..0xFF`) with column headers `0` to
   `F` and row headers `0_` to `F_`. The cells grow with the window.
4. **Status line** - on the left the code of the character under the
   mouse (`0x41  'A'  65`: hex, glyph, decimal; before, a cell tooltip),
   on the right what a click does (`Click to write at the cursor`,
   `Click to add the character to the target`, `Nothing is written`).

The character codes can be browsed even without a writable target
(before, the whole grid was disabled). **Esc** closes the window (not
under an open menu). The default window size is 520 x 640.

### Opening and targets

| Path | Target | What clicking a cell does |
|---|---|---|
| **Edit > Insert Character...** or **hex view context menu** -> `Insert Character...` (only with Edit on) | `MB_CURSOR` mode - cursor pos of the source MB instance | Writes the byte to memory, moves cursor, pushes undo |
| **Search panel** -> `+` next to the text field | `CALLBACK` mode - search pattern buffer | Appends the byte to the `search_pattern` hex string |
| **Menu Debugger -> Char Inserter** | Default MB instance (#0 main) | Same as context menu (`MB_CURSOR` mode) |

The target card by mode:

- `MB_CURSOR` mode: Target `Memory Browser`, Cursor `0xC100`, Region and
  the label `Read only` / `Edit is on`
- `CALLBACK` mode: only Target (e.g. `Search pattern`)
- target window closed: `Target window closed: Memory Browser #2`
  (red). Closing the Memory Browser window the Char Inserter was opened
  from detaches the Char Inserter from it and a click in the table
  writes nothing; `Insert Character...` or `+` sets a new target.

## 6. Search scope

The **Scope** drop-down at the start of the second row:

| Value | Meaning |
|---------|--------|
| **Current region** | Searches only in the active MB instance region |
| **All regions (current arch)** | Iterates over all regions of the current architecture |

## 7. Find modes

| Button / key | Action |
|---|---|
| **Find Next** / `Enter` in a pattern field / `F3` | Jump to next match from `cursor + 1`, no wraparound |
| **Previous** / `Shift+F3` | Jump to previous match |
| **Find All** | Collects results into the results table under the panel (max 256 hits) |
| **Cancel** | Shown while a search runs; aborts it |

The second row shows the state of the search: `Searching: N %`,
`Error: ...`, `Canceled` or `Match at 0x....`. On the right of the
second row are `Hits: N` and **Clear Results** when there are results.

### Results table

After **Find All** the table under the panel lists the matches in the
columns **Address**, **Region** and **Preview** (hex). It shows at most
four rows, the rest scrolls. A click on a row selects it, switches the
region if needed and moves the cursor to the match.

## 8. Progress + Cancel

For large regions (= 16 MB Ramdisk) the search runs **chunked** -
256 KB / frame = approx. 15 MB/s at 60 FPS = the 16 MB Ramdisk takes
roughly 1 s. The UI stays responsive (= no stutter).

During progress the second row shows `Searching: N %`. The **Cancel**
button (or `Esc`) aborts the search, the state changes to `Canceled`.

## 9. Search history

The **History** button (clock icon, tooltip `Recent patterns`) next to
the pattern field opens a list of the last 8 patterns (most recent
first). Clicking a history item sets it into the pattern field and also
restores the corresponding search type. The button is disabled while
the history is empty.

## 10. Persistence

Search settings per MB instance in `cfgmain`:

| Key | Meaning |
|------|--------|
| `search_type` | Active type (default Bytes (HEX + ASCII)) |
| `search_pattern` | Last pattern string |
| `search_scope` | `Current region` / `All regions (current arch)` |
| `search_case_sensitive` | bool (Match Case) |
| `search_history` | 8 last patterns |

## 11. Examples

### Find a byte sequence

1. Pattern type: **Bytes (HEX + ASCII)**
2. HEX field: `C3 00 01` (= `JP 0x0100`, Z80 jump instruction)
3. **Find Next** -> jumps to the first occurrence

### Find the text `napsat` in the SAPO-P scroll

1. Encoding: **View > Encoding > KOI8-CS**
2. Pattern type: **Bytes (HEX + ASCII)**
3. Text field: `napsat` -> HEX automatically updates to
   `6E 61 70 73 61 74`
4. **Find Next** -> cursor jumps to the occurrence in SAPO-P scroll RAM

### Case insensitive Czech search

1. Encoding: **KOI8-CS**
2. Type: **Bytes (HEX + ASCII)**, **Match Case** off
3. Pattern: `VAZENI` -> also finds `Vazeni`, `vazeni`, `VAZENI` etc.

### Insert a Kanji from the palette into the search pattern

1. Encoding: **SharpMZ JP CG1**
2. Pattern type: **Bytes (HEX + ASCII)**, cursor in the HEX or text field
3. Click **+** -> opens Char Inserter, automatically switches to the
   `ASCII JP` tab
4. Click on a Kanji glyph -> byte appended to the pattern
5. **Find Next** -> finds the occurrence in memory

## Related

- [hex-view](hex-view.md) - core hex viewer + cursor + edit
- [edit-tools](edit-tools.md) - edit features (undo, fill, annotations)
- [Memory Map](../memory-map.md), [Watch](../watch.md)
