---
title: Character generator (characters, character sheet, text screen map, Character Generator window)
description: All machines - emu_cg_chars_read (characters of the CG-RAM, CG-ROM, PCG-700 or any memory region as hex bytes and dots, where they are on the text screen, whether they differ from the CG-ROM), emu_cg_sheet_png (a source as a PNG sheet of characters with the code of every position), emu_cg_screen_map (40 x 25 text screen as display codes, attributes, approximate ASCII and an optional picture drawn from the generator the machine draws from), emu_cg_chars_write (write whole characters in one step); these work without the emulator window; the Character Generator window over MCP with emu_cg_window_get / _set / _action (source, view, selection, options, edits with undo, Restore from CG-ROM, Save and Load characters, export, CG-ROM actions; needs the emulator window); sources by machine, bit order, display codes, read moment, recipes.
---
# Character generator tools

The text screen of the MZ-800 (in the MZ-700 mode), the MZ-700 and the
MZ-1500 is drawn from a character generator: 512 characters of 8 x 8 dots
in two sets of 256. These tools give an MCP client what the Character
Generator window shows, from the same code. `emu_cg_chars_read`,
`emu_cg_sheet_png` and `emu_cg_screen_map` are read-only;
`emu_cg_chars_write` writes characters. These four work without the
window (with `--headless` and `--mcp-pipe` too). The window itself is
controlled with `emu_cg_window_get`, `emu_cg_window_set` and
`emu_cg_window_action`, which need the emulator window.

For the MZ-1500 PCG (the programmable characters over the text) see
`emulator://docs/pcg`. For the PCG-700 card itself (registers, options) see
`emulator://docs/devices`.

## Sources

| `source` | Machine | Content |
|----------|---------|---------|
| `auto` (default) | all | the generator the machine draws text from: MZ-800 `cgram`, MZ-700 `cgrom` (`pcg700_effective` while the PCG-700 card draws the screen), MZ-1500 `cgrom` |
| `cgram` | MZ-800 | CG-RAM, 4096 bytes, 2 sets of 256 characters |
| `cgrom` | all | CG-ROM, 4096 bytes, 2 sets of 256 characters |
| `pcg700_ram` | MZ-700 with the PCG-700 | RAM of the card, 2048 bytes, 2 sets of 128 characters with codes 80h to 0FFh (`first_code` 128) |
| `pcg700_effective` | MZ-700 with the PCG-700 | what the screen is drawn from: the CG-ROM with the characters of the card where the card replaces them |
| `region` | all | any memory region (`region`, `region_sub_id`, `region_offset` as in `emu_regions_list`), read as consecutive characters of 8 bytes, one set of 512 codes |

A source the machine does not have is an error naming the available ones
(`this machine has no source 'cgram' (available: ...)`); the PCG-700
sources without the card are an error `the source 'pcg700_ram' is not
available (the PCG-700 is not connected)`.

Every answer has a `source` object: `machine`, `name`, `sets`,
`chars_per_set`, `first_code`, `bytes`, `stored_bit_order`, `writable`,
`rom_comparable`, `screen_source` (the source the screen is drawn from),
`running`; with `region` also `region`, `region_sub_id`, `region_offset`
and, when the region has a bus address, `bus_base` / `bus_base_hex`; on
the MZ-800 `dmd` and `picture_mode` (MZ-800 picture mode, no text screen);
on the MZ-700 `pcg700_connected` and `pcg700_display`.

## Bytes, dots and codes

- A character is 8 bytes, the top dot row first. `bytes` are 16 hex digits.
- The machines store the left dot in bit 0 (`bit0_left`). `bytes_bit_order`
  `bit7_left` returns the bytes bit-reversed (handy for fonts of other
  systems); `dots` are always 8 strings of 8 `0` / `1`, left dot first.
- For `region`, `region_bit_order` says how the region stores the left dot
  (a font in RAM may use `bit7_left`); `dots` follow it.
- Codes are display codes, not ASCII (see `emulator://docs/sharp_display_code`).
  `ascii` is the approximate ASCII by the `eu` (default) or `jp` table, or
  null; `ascii_char` the character itself.
- `index` (position of the character in the source) = (set - 1) *
  `chars_per_set` + code - `first_code`: (set - 1) * 256 + code for
  `cgram`, `cgrom` and `pcg700_effective`, (set - 1) * 128 + code - 80h
  for `pcg700_ram`, the code itself for `region`. `code_hex` has 2 digits
  for sources with two sets, 3 digits for `region`.

## Read moment

The tools read the state on the user interface thread, the emulator keeps
running. While it runs, the bytes and the VRAM may come from different
moments of a frame; the answer then has `warning` and `source.running`
true. Pause (`emu_pause`) for an exact result. Right after the start the
first call can return `the emulator is still starting; try again`; while
the emulator quits, `the emulator is shutting down; nothing was done`.
When no source could be read from the machine, the tools return
`character data could not be read from the machine`; when the picture of
`emu_cg_sheet_png` or `emu_cg_screen_map` cannot be allocated, `not
enough memory for the image`.

The general checks of the server come before the checks of these tools:
for example `expected_state_rev` given to a reading tool is the error
`expected_state_rev is accepted only by commands that change the machine
state`, and nothing is read.

## `emu_cg_chars_read`

Args: source selection (above), `set` (1 or 2), `codes` (1 to 256
different codes) or `first` and `last` (default: the whole set), `filter`
(`all`, `nonblank`, `used` = shown on the text screen, `differs` = differs
from the CG-ROM; `used` and `differs` are an error where they are not
known, e.g. in the MZ-800 picture mode), `bytes_bit_order`, `ascii`,
`want_bytes`, `want_dots`, `want_cells`.

A character: `index`, `set`, `code`, `code_hex`, `ascii`, `ascii_char`,
`blank`, `differs_from_cgrom` (null when not comparable), `use_count`
(cells of the text screen showing it; null when there is no text screen),
`cells` (cell = row * 40 + column), `bytes`, `dots`.

## `emu_cg_sheet_png`

The source as a PNG sheet like the export of the window: `set` (0 = both
sets, default; 1; 2), `sheet_width` (4 to 64, 32), `sets_place`
(`stacked`, `side`), `scale` (1 to 8, 2), `grid`, `ink` and `paper`
(machine colours 0 to 7, 7 and 0, must differ), `want_codes`, `path` (PNG
to a file instead of `data_b64`), `want_data`. Output: `format`, `width`,
`height`, `byte_size`, `image_sha256` (SHA-256 of the RGBA picture),
`data_b64` or `path`, the options, `sheet_cols`, `sheet_rows`, `chars` and
`code_rows` (`1:41` = set 1 code 41h; 3 digits for `region`; an empty
place of the sheet is `----`, or `---` for `region`). The character in
column c and row r of `code_rows` starts in the picture at x = c * (8 *
`scale` + g), y = r * (8 * `scale` + g), where g is 1 with `grid` (a line
of 1 dot between characters) and 0 without it; `width` = `sheet_cols` *
8 * `scale` + g * (`sheet_cols` - 1).

## `emu_cg_screen_map`

The text screen 40 x 25 with the row start addresses of the machine:
`col`, `row`, `cols`, `rows` (rectangle within 40 x 25), `format` (`text`:
`code_rows`, `attr_rows`, `text_rows`; `cells`: one object per cell with
`vram_offset`, `addr`, `attr_addr`, `code`, `attr`, `set`, `fg`, `bg`,
`fg_screen`, `bg_screen`, `ascii`), `ascii`, `image` (PNG of the
rectangle drawn from the generator the machine draws from, `scale` 1 to
8), `path`, `want_data`.

`fg` and `bg` are the colours of the attribute byte. `fg_screen` and
`bg_screen` are the colours on the screen: the same on the MZ-800 and the
MZ-700; on the MZ-1500 the palette of port 0F1h turns attribute colour i
into `palette[i]`, and the answer has that `palette` (8 machine colours).
The picture uses the screen colours.

`available` false with `reason` `mz800_graphics_mode` (MZ-800 in the
MZ-800 picture mode) or `no_data`; no picture is made then, and with
`path` the answer has a `warning` that no file was written. `mode` `mz800_dmd0c` (display mode 0Ch
to 0Fh) comes with a `warning`: the machine draws cells there differently.
On the MZ-1500 the picture is the text layer only (`pcg_layer_on` says
whether the PCG layer is on; see `emu_pcg_screen_map`). On the MZ-700,
`device_draws_screen` true means a connected expansion device draws the
screen rows itself, so the picture of the machine differs from the map.

## `emu_cg_chars_write`

Writes whole characters into a writable source in one step of the
emulator (all or nothing; a running program never sees a half written
set). Args: `source` (required: `cgram`, `cgrom`, `pcg700_ram`; the
`writable` flag of the source says whether it can be written), `chars` (1
to 512 items with distinct set and code: `{"set": 1 or 2, default 1,
"code": 0..255, "dots": [8 strings]}` or `{"set", "code", "bytes": "16 hex
digits"}`), `bytes_bit_order` (`bit0_left` or `bit7_left`; required when
an item uses `bytes`; the emulator converts to the order of the source),
`refresh` (default true: redraw the picture at once, so the change shows
even while paused), `expected_state_rev`, `on_history_change` (see
`emulator://docs/state_revision` and `emulator://docs/time_travel`).

Output: `written`, `bytes`, `items` (one per run of consecutive
characters), `refresh`, `source`, `chars` (`set`, `code`, `code_hex`),
`state_rev`. A source whose `writable` flag is false is the error `the
source '...' is read-only`; nothing is written.
A character outside the source (for example code 10h in
`pcg700_ram`) is an error naming the codes of the source; nothing is
written. The write does not go to the undo of the Character Generator
window and does not wait for a drawing in progress on its canvas: a
pencil or eraser stroke the user is drawing works on a copy taken when it
started, so the characters it touches after the write are written from
that copy over the ones from MCP.

## The Character Generator window

`emu_cg_window_get`, `emu_cg_window_set` and `emu_cg_window_action` work
with the window as a user would: the same source, view, selection and
undo. They need the emulator window; with `--headless` or `--mcp-pipe`
they fail with `the Character Generator window needs the emulator window;
it is not available with --headless or --mcp-pipe`. The window may be
closed: `get` and `set` work, a successful action opens it (`opened`
true).

`emu_cg_window_get` returns the state: `open`, `machine`, `source`,
`source_available`, `source_writable`, `view` (`sheet`, `canvas`,
`screen`), `sheet` (`width`, `sets_place`, `cols`, `rows`), `selection`
(`col`, `row`, `cols`, `rows`, `chars`, `first`: `index`, `set`, `code`,
`code_hex`, or null), `screen_cell` (`col`, `row`), `zoom`, `canvas_zoom`,
`screen_zoom`, `grid`, `canvas_grid`, `screen_grid`, `ink`, `paper`,
`hl_differs`, `hl_changed`, `hl_used`, `hl_screen_selected`, `ascii`,
`region` (`region`, `region_sub_id`, `region_offset`, `region_bit_order`),
`frozen`, `tool`, `edit_blocked` (`""`, `no_data`, `read_only`,
`frozen`), `undo`, `redo`, `undo_label`, `redo_label`, `clipboard`,
`dialog` (`""` or the name of a dialog open in the window).

`emu_cg_window_set` changes only the given arguments (at least one):
`open`, `focus` (opens the window too), `source`, `view`, a selection
(`select_set` + `select_code`, or `select_index`, or `sel_col` + `sel_row`
with `sel_cols`, `sel_rows` default 1; one way only), `screen_col` +
`screen_row`, `sheet_width` (4 to 64), `sets_place` (`stacked`, `side`),
`zoom` and `screen_zoom` (`fit`, `fit_width`, `1` to `8`), `canvas_zoom`
(`fit`, `4`, `8`, `12`, `16`, `24`, `32`, `48`), `grid`, `canvas_grid`,
`screen_grid`, `ink` and `paper` (0 to 7, must differ), `hl_differs`,
`hl_changed`, `hl_used`, `hl_screen_selected`, `ascii` (`eu`, `jp`),
`region`, `region_sub_id`, `region_offset`, `region_bit_order`, `freeze`,
`tool` (`pencil`, `eraser`, `line`, `rect`, `fill`). Everything is set or
nothing: a selection outside the sheet (as laid out after the call, from
the new source or region given in the same call) sets no other option
either and keeps a frozen view as it was; a `source` the machine does not
have is the same error as in the reading tools. `freeze: true` freezes
the view after the other options of the call (a new source or region is
frozen with its own data); with `freeze: false` the selection is checked
against the current data. `open: false` closes the window like its close
button: a frozen view and a pending confirmation of a CG-ROM action end.
While the user draws on the canvas, every `set` (also `open: false`) is
refused with the canvas error below and changes nothing. The answer is
the state after the change.

`emu_cg_window_action` runs one action of the window on the window
source; a selection given with it (the same arguments as in `set`) is
used first and restored when the action fails. A failed action changes
nothing.

| `action` | Arguments | Output | Writes to the machine |
|----------|-----------|--------|-----------------------|
| `flip_h`, `flip_v`, `invert`, `clear` | - | `changed` | yes |
| `rotate` | - (square selection) | `changed` | yes |
| `swap` | - (two characters selected) | `changed` | yes |
| `shift` | `dir` (`left`, `right`, `up`, `down`) | `changed` | yes |
| `undo`, `redo` | - | `changed`, `conflicts`, `label` | yes |
| `restore_from_cgrom` | `scope` (`character`, `selection`, `set`, `everything`) | `changed` | yes |
| `revert_cgrom`, `copy_to_cgram` | `scope` (`selection`, `everything`); source `cgrom` (`copy_to_cgram` with `everything` from any source) | `changed` | yes |
| `export` | `path`, `force`, `what` (`sheet`, `selection`), `format` (`png`), `scale` (1 to 8, default 2), `grid` | `path`, `bytes`, `width`, `height` | no |
| `save_as_rom` | `path`, `force` | `path`, `bytes` | no |
| `save_characters` | `path`, `force`, `format` (`binary` default, `png`); binary only: `from_set` + `from_code`, `count`, `file_bit_order` | `path`, `bytes`, `chars`, `format`, binary `file_bit_order` | no |
| `load_characters` | `path`; binary only: `read_as` (`raw` default, `mzf_body`), `offset` or `address` (`mzf_body` only), `file_bit_order`, `take` (`file_order` default, `by_code`), `count`; `to_set` + `to_code` (not with `by_code`) | `changed`, `chars`, `format`, binary `file_bit_order` | yes |

`save_characters` and `load_characters` are the Save characters and Load
characters of the window without the dialog:

- `save_characters` with `format: "binary"` writes `count` characters
  (default: to the end of the source) from `from_set` + `from_code`
  (default: the first character of the source), 8 bytes each, in
  `file_bit_order`. `png` writes the sheet of the whole source the window
  can load back (256 dots wide, 32 characters per row); it takes none of
  the binary options.
- `load_characters` reads the file (at most 4 MB) into the window source
  in one write and one undo step. A PNG file is recognized by its
  signature and takes only `to_set` + `to_code`; an option for binary data
  with a PNG is an error. Binary data: `read_as: "mzf_body"` reads the body
  of an MZF file, `address` is a Z80 address in that body; `take:
  "file_order"` puts `count` characters (default: as many as the file and
  the target allow) from `to_set` + `to_code` on, `by_code` puts each
  character of a whole generator at its display code. `chars` = characters
  taken from the file, `changed` = characters that changed (0 = they
  already matched; nothing is written then).
- Without `file_bit_order` both use the option of the window: the bit
  order last used by Save characters, Load characters or the text export
  of the window or by these actions (`bit0_left` after the first start).

Edits work on a selection of at most 8 x 8 characters. Every answer has
`action`, `opened` and `state` (as `emu_cg_window_get`). Writes from these
actions go to the undo of the window like the buttons. An argument the
action does not take is an error (`'dir' is not used by action
'flip_h'`).

Errors of the window tools (besides parameter errors):

| Error | Meaning |
|-------|---------|
| `a dialog is open in the Character Generator window (...); close it first` | a dialog of the window waits for the user |
| `a drawing operation is in progress on the canvas; try again` | the user is drawing |
| `editing is blocked: ...` | no data, a read-only source, or a frozen view (`freeze` false) |
| `the selection must lie within the sheet (C x R positions)` | selection outside the sheet |
| `the characters must lie within the source (...)` | a code the source does not have |
| `rotation needs a square selection`, `select exactly two characters to swap them`, `select at most 8 x 8 characters to edit them` | selection does not fit the action |
| `nothing to undo`, `nothing to redo`, `the last change belongs to another source (...)` | undo |
| `this action works on the CG-ROM shown in the window ...: set source 'cgrom' first` | `revert_cgrom`, or `copy_to_cgram` with `scope: "selection"`, on another source |
| `the selection has no characters` | an edit on a selection of empty places of the sheet |
| `the CG-ROM is not available or this source has no CG-ROM counterpart` | `restore_from_cgrom`, `copy_to_cgram` without a CG-ROM, or `restore_from_cgrom` on a source without CG-ROM counterparts (`region`) |
| `the original CG-ROM (of the installed ROM) is not known; there is nothing to revert to` | `revert_cgrom` |
| `the machine is in the past of the step-back history: ...` | a writing action in the past of the history (`emu_history_config` with `truncate_here` first) |
| `while recording a replay, writes are refused in a pause between frame boundaries; ...` | a writing action while a replay is recorded and the emulation stands between frame boundaries (after a step or on a breakpoint); run and pause again |
| `the file '...' exists; pass force: true to overwrite it` | `export`, `save_as_rom`, `save_characters` |
| `cannot write the file '...' (...): ...` | `export`, `save_as_rom`, `save_characters` |
| `cannot read the file '...': ...`, `the file '...' is too large` | `load_characters` (the limit is 4 MB) |
| `the characters could not be loaded: ...` | `load_characters`: the reason of the window (empty file, no whole character at the position, not enough characters, the characters do not fit into the target, an MZF header or address problem, a PNG of a wrong size or with other colours than black and white) |
| `the file is a PNG image; '...' applies only to binary data ...` | `load_characters` with a binary option and a PNG file |
| `'count' must be at most N from the first character to the end of the source` | `save_characters` |
| `there is nothing to export` | `export`, `save_characters` on a source without characters |
| `the PNG image could not be created`, `the file contents could not be created` | `export`, `save_characters` |
| `writing to the machine failed; nothing was written` | the machine refused the write |

## Recipes

- Which characters make the title on the screen: `emu_cg_screen_map`
  (`format: "text"`), then `emu_cg_chars_read` with those `codes`.
- Change a character and check the picture: pause, `emu_cg_chars_write`
  with `dots`, then `emu_cg_screen_map` with `image: true` (the write
  redraws the picture even while paused).
- Restore the characters of a program from the CG-ROM (MZ-800): in the
  window `emu_cg_window_action` with `action: "restore_from_cgrom"` and
  `scope: "everything"` (goes to the undo of the window), or `emu_cg_chars_write` with the
  bytes read from `cgrom`.
- Has a program redefined characters (MZ-800): `emu_cg_chars_read` with
  `filter: "differs"` for each set.
- A font of a program in RAM: `emu_cg_sheet_png` with `source: "region"`,
  move `region_offset` by bytes until the sheet looks right; try
  `region_bit_order: "bit7_left"` when the characters are mirrored.
- Picture of the text screen without the border and raster effects:
  `emu_cg_screen_map` with `image: true, scale: 1` (320 x 200).

## What these tools do not do

- Draw single dots over MCP: write whole characters.
- Use the clipboard of the window over MCP.
- Write into the `region` and `pcg700_effective` sources, or the text
  screen itself (write the VRAM with `emu_region_write`).
- Read the state atomically while the emulator runs: pause first.
- Change the user ROM setting of the emulator.
