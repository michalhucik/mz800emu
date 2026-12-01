---
title: MZ-1500 PCG (character sheet, characters, screen map, layout suggestion, character write, PCG Editor window)
description: MZ-1500 only - emu_pcg_sheet_png (the 1024 PCG characters as a PNG sheet arranged like the PCG Editor window, with the code of every position), emu_pcg_chars_read (plane bytes and dot indexes of characters, where they are on the screen), emu_pcg_screen_map (40 x 25 map of PCG code, enable, text character and attribute, optional picture), emu_pcg_suggest_layout (block rule of a code range read from the screen, ready sheet sections), emu_pcg_chars_write (write characters into all three planes at once); the PCG Editor window over MCP with emu_pcg_window_get, emu_pcg_window_set and emu_pcg_window_action (tabs, selection, layout, sprites, project, undo, export to a file; needs the emulator window); data model, read moment, sections format, recipes.
---
# MZ-1500 PCG tools

The MZ-1500 has a programmable character generator (PCG): 1024 characters
of 8 x 8 dots in three planes, shown over or under the text screen. These
tools give an MCP client what the PCG Editor window shows to a person, from
the same code, without opening the window (they work in `--headless` too).
The tools `emu_pcg_window_get`, `emu_pcg_window_set` and
`emu_pcg_window_action` control the PCG Editor window itself and need the
emulator window (section "The PCG Editor window" below):

| Tool | What |
|------|------|
| `emu_pcg_sheet_png` | the characters as a PNG sheet, arranged by sections with block rules like the window, and the code of every position |
| `emu_pcg_chars_read` | plane bytes (hex) and dot colour indexes of chosen characters, `defined` / `used`, the screen cells showing them |
| `emu_pcg_screen_map` | 40 x 25 map: PCG code, PCG enable, text character, attribute, colours; optionally a picture of the map |
| `emu_pcg_suggest_layout` | block rule of a code range read from the objects on the screen, and ready `sections` for the sheet |
| `emu_pcg_chars_write` | write characters into all three planes in one step (changes the machine) |
| `emu_pcg_window_get` | state of the PCG Editor window: tab, selection, layout, options, Live / Project mode, sprites, undo depth |
| `emu_pcg_window_set` | open, close or set up the window (all or nothing) |
| `emu_pcg_window_action` | actions of the window: sprites, export to a file, project, undo / redo, edits of the selection, charset files, layout suggestion, breakpoint |

On the MZ-800 and MZ-700 the tools do nothing and return the error `PCG
tools are not available on this platform (MZ-1500 only)`, before any check
of their own arguments. The general checks of every command come first,
though: a read tool given `expected_state_rev` or `on_history_change` gets
the error that only commands changing the machine accept them, and
`emu_pcg_chars_write` (a command that changes the machine) gets the error
of an invalid `expected_state_rev` or `on_history_change`, or the refusal in
the past of the step-back history (`emulator://docs/time_travel`), before the
platform error. The Python wrapper also refuses a `code` it cannot read as a
number before anything is sent.

## Data model

- Planes: plane 1 blue, plane 2 red, plane 3 green, 2000h bytes each
  (regions `pcg_1500` with `sub_id` 0, 1, 2 in `emu_regions_list`). Row y of
  character c is the byte at offset `c * 8 + y` of each plane; bit 7 is the
  left dot.
- Dot colour index 0 to 7 = blue bit + 2 * red bit + 4 * green bit. Index 0
  of a PCG dot is always transparent on the screen.
- Text VRAM (regions `vram_700_char`, `vram_700_attr`): `0xD000 + i` text
  character, `0xD400 + i` low 8 bits of the PCG code, `0xD800 + i` attribute
  (bits 6-4 foreground, bits 2-0 background), `0xDC00 + i` bits 7 and 6 =
  bits 9 and 8 of the PCG code, bit 3 = PCG enabled in this cell. Cell
  `i = row * 40 + column`; the first 1000 cells are the 40 x 25 screen.
- Port `0xF0` (`port_f0`): bit 0 PCG layer on, bit 1 PCG over text. Port
  `0xF1`: palette of 8 entries (`palette[i]` = machine colour 0 to 7 shown
  for index i). The exact rule of a dot colour is in
  `emulator://docs/memory_layout` (section MZ-1500).

A character is `defined` when some byte of its 24 is not 0, and `used` when
a cell of the first 1000 has PCG enabled and shows it.

## Read moment

The read tools copy the planes, VRAM and the CG-ROM in one pass of the
command queue: while the emulator runs at a frame boundary, while paused at
once. The palette and port `0xF0` are read once before and once after that
copy. When both reads agree, `palette_stable` is true; otherwise the second
read is used, `palette_stable` is false and `warning` says `palette or port
0F0h changed during the read; pause the emulator for a consistent result`.
One call while running costs about four emulated frames (each of its four
reads waits for the end of a frame). Every read result
has these common fields:

| Field | Meaning |
|-------|---------|
| `running` | the emulator was running |
| `frame` | frame number of the copy |
| `port_f0` | port `0xF0` |
| `palette` | 8 palette entries |
| `palette_stable` | see above |
| `warning` | only when `palette_stable` is false |

Codes in results come as a decimal number and as `<key>_hex` with three hex
digits (`"code": 76, "code_hex": "0x04C"`), for `code`, `pcg_code`,
`first`, `last`, `code_min`, `code_max`.

## Sheet sections

The sheet has `sheet_width` positions per row (2 to 128) and up to 512 rows.
`sections` is the same text as in the PCG Editor window and in a `.mzpcg`
project (`sheet.sections`): up to 16 sections separated by `;`, each
`FFF:rule`, where `FFF` is the first code of the section in hex (the first
section starts at `000`, starts grow) and the rule is:

| Rule | Block | Code step right / down |
|------|-------|------------------------|
| `1x1` | 1 x 1 | 1 / 1 |
| `2x2r` | 2 x 2 (rows: n, n+1 / n+2, n+3) | 1 / 2 |
| `2x2c` | 2 x 2 (columns: n, n+2 / n+1, n+3) | 2 / 1 |
| `c<W>,<H>,<sx>,<sy>` | W x H (W 1 to 64, H 1 to 32, W not wider than the sheet) | sx / sy (1 to 1023) |

Example: `000:1x1;040:2x2r;050:1x1`. Every section starts on a new sheet
row; blocks go from left to right, `sheet_width div W` blocks per block row.
A code not placed yet starts a new block, the block cell (dx, dy) gets code
`base + dx * sx + dy * sy` when that code is in the section and not placed
yet, otherwise the cell stays empty. Results return `sections` normalised
(three upper case hex digits).

## emu_pcg_sheet_png

```
emu_pcg_sheet_png(sheet_width=32, sections="000:1x1", view="color", palette_mode="machine",
                  scale=2, grid=False, transparent=False, first=0, last=1023,
                  want_codes=True, path="", want_data=True)
```

Arguments: `view` `color`, `blue`, `red` or `green` (one plane: a lit dot
in machine colour 1, 2 or 4, the palette does not apply);
`palette_mode` `machine` (palette `0xF1`) or `identity` (index i = colour i);
`scale` 1 to 8 (a dot is scale x scale); `grid` a 1 dot line between
characters; `transparent` dots with index 0 (in a one-plane view unlit dots)
and empty positions get alpha 0 (otherwise opaque black); `first` .. `last` the code range; `path` writes the PNG to a
file on the emulator host instead of `data_b64` (recommended for a whole
sheet); `want_data=False` returns only size and hash.

The picture is the smallest rectangle of sheet positions holding the codes
`first` to `last` (`rect`: `col`, `row`, `cols`, `rows`); positions with
other codes in it are empty. Result fields: `format` (`png`), `width`,
`height`, `byte_size`, `image_sha256` (SHA-256 of the RGBA picture before PNG
encoding), `data_b64` or `path`, `sheet_width`, `sheet_rows`, `sections`,
`rect`, `first`, `last`, `chars` (= last - first + 1), the options back,
`code_rows` and the common fields.

`code_rows[k]` lists the codes of sheet row `rect.row + k` (three hex
digits, `---` for an empty position or a code outside the range). Position
(c, k) of the rectangle starts at picture dot
`(c * (8 * scale + g), k * (8 * scale + g))` with g = 1 with `grid`, else 0;
the picture is `cols * 8 * scale + (cols - 1) * g` dots wide (height the
same way with `rows`).

Errors: `'sheet_width' must be 2 to 128`; `'sections' is not a valid layout
for this sheet width (see emulator://docs/pcg)`; `the layout needs more than
512 sheet rows`; `image too large (more than 8388608 dots); lower 'scale' or
narrow the range`; `'first' and 'last' must be 0 to 1023 with first <=
last`; wrong option values name the option.

## emu_pcg_chars_read

```
emu_pcg_chars_read(codes=[0x4C, 0x4D])
emu_pcg_chars_read(first=0x40, last=0x7F, filter="used", want_pixels=False)
```

Give either `codes` (1 to 1024 codes, no repeats) or `first` and `last`.
`filter`: `all`, `defined` or `used`. `want_bytes`, `want_pixels`,
`want_cells` leave parts out.

Result: `count`, `defined_count`, `used_count` (of the returned characters)
and `chars`, one object per character: `code`, `code_hex`, `defined`,
`used`, `use_count`, `cells` (screen cells showing it, ascending), `blue`,
`red`, `green` (16 hex digits = 8 bytes from the top row) and `pixels`
(8 rows of 8 digits 0 to 7, first digit = left dot), plus the common fields.
Example item: `"red": "3C7EFFFFFFFFDB91"`, `"pixels": ["00222200", ...]`.

Errors: `give either 'codes' or 'first' and 'last'`; `'codes' must be an
array of 1 to 1024 codes 0 to 1023 without repeats`; `'first' and 'last'
must be 0 to 1023 with first <= last`; `'filter' must be 'all', 'defined'
or 'used'`.

## emu_pcg_screen_map

```
emu_pcg_screen_map(col=0, row=0, cols=40, rows=25, format="text")
emu_pcg_screen_map(image=True, scale=1, layers="all", path="C:/tmp/map.png")
```

The rectangle of cells must lie within 40 x 25 (`the cell rectangle must lie
within 40 x 25`). Result: `col`, `row`, `cols`, `rows`, `format`,
`pcg_layer` (bit 0 of port `0xF0`), `priority` (`pcg_over_text` or
`text_over_pcg`), `pcg_cells` (cells with PCG enabled in the rectangle),
`distinct_codes`, the common fields and:

- `format="text"` (default): `pcg_rows`, `text_rows`, `attr_rows`, one
  string per row of the rectangle, tokens separated by one space: PCG code as
  three hex digits or `---` (PCG not enabled), text character and attribute
  as two hex digits.
- `format="cells"`: `cells`, one object per cell row by row: `cell`, `col`,
  `row`, `text_code`, `attr`, `fg`, `bg`, `text_set2`, `pcg_enabled`,
  `pcg_code`, `pcg_code_hex` (`pcg_code` is filled also without enable).

With `image=True` or a non-empty `path` the result also has `image`: a
picture of the rectangle composed by the rule of the PCG Editor window
(`layers` `all`, `pcg` or `text`; `palette_mode`; `scale` 1 to 8;
`transparent` makes dots without colour in the `pcg` layer alpha 0), size
`cols * 8 * scale` x `rows * 8 * scale`, fields `format`, `width`, `height`,
`byte_size`, `image_sha256`, `layers`, `palette_mode`, `scale`,
`transparent`, `data_b64` or `path`.

## emu_pcg_suggest_layout

```
emu_pcg_suggest_layout(first=0, last=1023, sheet_width=32, sections="000:1x1")
```

Does what the suggest button of the PCG Editor window does, for the codes
`first` to `last`. Cells count when they have PCG enabled, a code in the
range and that code appears only once on the screen (repeated background
tiles drop out). The code differences of neighbours right and down give the
steps, runs of neighbours give the block size.

The window always suggests over one section, and so does the tool: the
range is cut to the section `first` falls in. When `last` reaches past the
end of that section, the tool uses the last code of the section instead,
returns it as `last` and sets `range_clamped` to true; codes of the next
sections do not take part (to go on, call again with `first` = the returned
`last` + 1 and the returned `sections`). Example: with
`sections="000:1x1;040:2x2r;050:1x1"` the default range 0 to 1023 becomes 0
to 0x3F.

The tool puts section boundaries at `first` and at the used `last + 1`,
gives the found structure (`code_min` to `code_max`) its own section when it
fits in 16 sections, picks a preset rule when all four values match one,
else a custom rule, and widens the sheet when the block is wider (to the
smallest of 16, 32, 40 that holds it, else to the block width).

Result: `suggested`, `first`, `last` (the last code used), `range_clamped`,
`sheet_width`, `sections` (pass both to
`emu_pcg_sheet_png`) and the common fields; with a suggestion also `gw`,
`gh` (block size), `step_x`, `step_y`, `samples_x`, `samples_y` (pairs of
neighbours that decided the steps), `pairs` (their sum), `code_min`,
`code_max`, `rule` (rule token of the section), `section` (its index) and
`no_room` (true = the section could not be split and the rule covers it
all). Without a suggestion `suggested` is false, `reason` is `nothing on the
screen to learn from in this range` and `sections` only has the boundaries of
the range.

Errors: as `emu_pcg_sheet_png` for `sheet_width`, `sections`, `first`,
`last`; `'first' and 'last' need more than 16 sections`; `the suggested
layout needs more than 512 sheet rows`.

## emu_pcg_chars_write

```
emu_pcg_chars_write(chars=[{"code": "0x4C", "pixels": ["00222200", "02222220", "22633622", "22633622",
                                                     "22222222", "22222222", "22022022", "20020002"]},
                           {"code": 77, "blue": "0000181800000000", "red": "3C7EFFFFFFFFDB91",
                            "green": "0000242400000000"}],
                    refresh=True, expected_state_rev=1234)
```

`chars`: 1 to 1024 items with different codes; each is `code` with either
`pixels` (format of `emu_pcg_chars_read`) or all of `blue`, `red`, `green`
(16 hex digits, upper or lower case); nothing else. Any invalid item is an
error and nothing is written. All characters go in one command of the
emulator (all or nothing, a running program never sees a half written
set); the input recording keeps it as one `regions_write_multi` event
(`emulator://docs/replay`). `refresh` (default true) redraws the emulator
picture right after the write, so a screenshot shows the change also while
paused; with false the next emulated frame shows it. The tool changes the
machine: it returns `state_rev`, accepts `expected_state_rev`
(`emulator://docs/state_revision`) and `on_history_change`
(`emulator://docs/time_travel`).

Result: `written` (characters), `bytes` (24 per character), `items` (three
per run of consecutive codes), `refresh`, `codes` (ascending), `state_rev`.

Errors: `'chars' must be an array of 1 to 1024 characters with distinct
codes`; `chars[i]: give 'code' and either 'pixels' or 'blue', 'red' and
'green'`; `chars[i]: invalid pixels`; `chars[i]: invalid plane hex`;
`chars[i].code must be 0 to 1023`; `Precondition failed: state changed ...`;
`PCG write failed` when the emulator did not run the write (the `Emulator
busy: ...` prefix then says `not executed` or `queue full`: nothing was
written, a retry is safe); `PCG write failed: the region layout changed
during the write, nothing was written; safe to retry`.

## The PCG Editor window (emu_pcg_window_*)

The tools above read and write the machine and do not need the window. The
PCG Editor window has more: sprites, a `.mzpcg` project and Project mode
(editing a copy of the characters, not the machine), undo and redo,
transformations of a selection, export to a file, loading and saving
character sets, and the layout and selection the person at the emulator
sees. `emu_pcg_window_get`, `emu_pcg_window_set` and `emu_pcg_window_action`
control the running window the same way the person does: an action calls
the same code as the button or key of the window, so undo, the unsaved
flags, Live / Project mode and the status bar message are the same.

Use them for sprites, projects, Project mode, undo and export to a file, and
when the person should see the result in the window. To look at or change
characters of the machine without the window, the tools above are simpler
and work in `--headless`.

Properties of the three tools:

- MZ-1500 only, and only in the emulator with its window. With `--headless`
  or `--mcp-pipe` all three return `the PCG Editor window needs the emulator
  window; it is not available with --headless or --mcp-pipe` and change
  nothing; on the MZ-800 and MZ-700 `PCG tools are not available on this
  platform (MZ-1500 only)`.
- All or nothing: `emu_pcg_window_set` and `emu_pcg_window_action` check all
  inputs first (the layout can be built, the selection lies within the sheet
  of the new layout, the sprite exists, the file ...); an invalid input is an
  error and the window does not change. An action that fails also leaves the
  selection given in the call and the status bar message as they were.
- Closed window: `emu_pcg_window_get` works (`open` false; options, sprites
  and the project stay while the window is closed); `emu_pcg_window_set`
  opens the window only with `open=True` or `focus=True`; a successful
  `emu_pcg_window_action` opens a closed window (like "Show in PCG Editor" in
  the Memory Browser) and returns `opened` true.
- An open dialog of the window (a modal or a file dialog the person opened):
  `emu_pcg_window_set` and `emu_pcg_window_action` return `a dialog is open in
  the PCG Editor window (<name>); close it first`; `emu_pcg_window_get` shows
  it in `dialog`. A drawing operation on the canvas in progress: `a drawing
  operation is in progress on the canvas; try again`.
- The tools never open modals or file dialogs of the window: an error goes to
  the response, not into a modal. Status bar messages show in the window like
  after a click.
- Files: a path on the emulator host (UTF-8). An existing target file is an
  error unless `force=True`. Files are read up to 4 MB.
- Confirmations of the window are replaced by `force`: `project_open` with
  unsaved sprites or project characters and `back_to_live` with unsaved
  project characters are errors without `force=True`. Deleting a sprite is
  not confirmed (the call names it).
- History: in the past of the step-back history (`emulator://docs/time_travel`)
  an action that would write to the machine (an edit, `undo`, `redo` or
  `charset_load` in Live mode, `write_to_machine`) is refused; call
  `emu_history_config(truncate_here=True)` first. In Project mode edits
  change the project, not the machine, and are allowed. The tools take no
  `expected_state_rev` or `on_history_change`.
- `machine_written` in an action result is true only when the action really
  wrote to the machine (Live mode and a change that was not empty, or
  `write_to_machine`). Writes and breakpoints of these tools carry the MCP
  origin: they do not change `last_user_action` of `emu_get_state`.
- A character code in a result comes also as `<key>_hex` (`0x041`).

Values (exactly these strings, lower case):

| Option | Values |
|--------|--------|
| `tab` | `characters`, `screen`, `sprites` |
| `chars_view` | `sheet`, `canvas` |
| `zoom`, `screen_zoom`, `sprites_zoom` | `fit`, `fit_width`, `1` to `8` |
| `canvas_zoom` | `fit`, `4`, `8`, `12`, `16`, `24`, `32`, `48` (screen pixels per dot) |
| `view` | `color`, `blue`, `red`, `green` |
| `palette_mode` | `machine`, `identity` |
| `screen_layers` | `all`, `pcg`, `text` |
| `tool` | `pencil`, `eraser`, `fill`, `rect`, `line`, `pick` |
| `mode` (result) | `live`, `project` |
| `dialog` (result) | `""`, `export_png`, `export_failed`, `export`, `save_characters`, `load_characters`, `load_failed`, `write_to_machine`, `new_sprite`, `delete_sprite`, `project_replace`, `project_discard`, `project_error`, `file_dialog` |

### emu_pcg_window_get

```
emu_pcg_window_get()
```

Result (the state of the window):

| Field | Meaning |
|-------|---------|
| `open` | the window is open |
| `tab`, `chars_view`, `mode` | active tab, view of the Characters tab, Live or Project mode |
| `project_name`, `project_path`, `project_has_screen` | file name and full path of the project file (`""` when there is none), the project carries a screen |
| `frozen`, `edit_blocked` | Freeze is on; editing is blocked (frozen in Live mode or no data) |
| `doc_dirty`, `planes_dirty` | unsaved sprites; unsaved project characters |
| `dialog`, `canvas_busy` | open dialog (values above), drawing on the canvas in progress |
| `sheet_width`, `sections`, `sheet_rows`, `layout_error` | layout (form as in `emu_pcg_sheet_png`), sheet height; `layout_error` 0 valid, 1 a block wider than the sheet, 2 more than 512 sheet rows |
| `selection` | `{col, row, cols, rows, count, codes, first_code, first_code_hex}` - sheet selection; `first_code` -1 without `_hex` on an empty place |
| `cursor` | `{col, row, code, code_hex}` - sheet cursor; `code` -1 without `_hex` on an empty place |
| `screen_selection` | `{col, row, cols, rows, cursor_cell}` - selection on the screen map (cell = row * 40 + column) |
| `zoom`, `screen_zoom`, `sprites_zoom`, `canvas_zoom`, `view`, `palette_mode`, `screen_layers` | options (values above) |
| `hl_used`, `hl_changed`, `screen_grid`, `screen_hl_pcg`, `canvas_grid` | switches |
| `tool`, `color_a`, `color_b`, `invert_planes` | canvas tool and colours 0 to 7; planes of invert 1 to 7 (bit 0 blue, 1 red, 2 green) |
| `sprites`, `active_sprite` | `[{index, name, w, h}]` (size in cells); name of the active sprite or `""` |
| `undo`, `redo` | depth of the undo and redo stacks |

### emu_pcg_window_set

```
emu_pcg_window_set(open=True, tab="characters", sheet_width=16, sections="000:1x1;040:2x2r",
                   sel_col=0, sel_row=2, sel_cols=2, sel_rows=2)
```

All arguments are optional; left out = unchanged. The result is the window
state as `emu_pcg_window_get` after the change.

| Argument | Values |
|----------|--------|
| `open`, `focus` | true / false; `focus=True` opens the window and brings it to the front (with `open=False` it is an error) |
| `tab`, `chars_view`, `zoom`, `screen_zoom`, `sprites_zoom`, `canvas_zoom`, `view`, `palette_mode`, `screen_layers`, `tool` | strings from the table above |
| `hl_used`, `hl_changed`, `screen_grid`, `screen_hl_pcg`, `canvas_grid`, `freeze` | true / false; `freeze` only in Live mode |
| `sheet_width`, `sections` | 2 to 128; sections as in `emu_pcg_sheet_png` (without `sheet_width` the current width) |
| `select_code` | one character 0 to 1023 on the sheet |
| `sel_col`, `sel_row`, `sel_cols`, `sel_rows` | sheet rectangle, all four together, not with `select_code` |
| `scr_cell` | one screen cell 0 to 999 |
| `scr_col`, `scr_row`, `scr_cols`, `scr_rows` | screen rectangle within 40 x 25, all four together, not with `scr_cell` |
| `color_a`, `color_b` | 0 to 7 |
| `invert_planes` | 1 to 7 |
| `active_sprite` | name of an existing sprite |

### emu_pcg_window_action

```
emu_pcg_window_action(action="flip_h", select_code=0x41)
```

`action` is required. Every action may first set the sheet selection
(`select_code` or `sel_*`) or the screen selection (`scr_cell` or `scr_*`),
checked as in `emu_pcg_window_set`. Arguments an action does not take are
ignored. A missing required argument is `Invalid parameters: '<argument>' is
required for action '<action>'`.

| `action` | Arguments (default) | Result besides `action`, `opened`, `state` |
|----------|---------------------|--------------------------------------------|
| `grab_from_screen` | screen selection; `name` (`sprite_N`) | `sprite` `{index, name, w, h}`; the window shows the Sprites tab |
| `sprite_from_selection` | sheet selection; `name` | `sprite` |
| `sprite_rename` | `sprite` (active), `name` required | `sprite` |
| `sprite_delete` | `sprite` (active) | `deleted` (name) |
| `sprite_duplicate` | `sprite` (active) | `sprite` (the copy) |
| `export` | `what` required: `sheet`, `selection` or `sprite`; `format` `png` (default, the only one for `sheet`), `asm_char`, `asm_plane`, `hex24`; `path` required; `force` (false); PNG `scale` 1 to 8 (2), `grid` (false), `transparent` (false); ASM and hex `label` (as the window); sprite `sprite` (active), `include_map` (true) | `path`, `bytes`, `format`; PNG `width`, `height` |
| `project_save` | `path` required, `force` | `path`, `bytes` |
| `project_open` | `path` required, `force` | `sprites` (count), `sheet_ignored` |
| `back_to_live` | `force` | - |
| `write_to_machine` | `palette` (false); Project mode only | `written` (characters), `palette_written`, `machine_written` |
| `charset_load` | `path` required; `format` `bin_planes`, `bin_chars`, `png` (PNG by the file signature, else `bin_planes`); `first` 0 to 1023 (0, BIN); `palette_mode` (window option, PNG) | `chars`, `machine_written` |
| `charset_save` | `path` required, `force`; `format` (`bin_planes`); `first` (0) and `count` (1024 - `first`), BIN; `palette_mode` (PNG) | `bytes` |
| `undo`, `redo` | - | `conflicts`, `machine_written` |
| `flip_h`, `flip_v`, `rotate` | sheet selection (at most 8 x 8 characters; `rotate` square) | `changed`, `machine_written` |
| `shift` | `direction` required: `left`, `right`, `up`, `down` | `changed`, `machine_written` |
| `invert` | `planes` 1 to 7 (window option) | `changed`, `machine_written` |
| `clear`, `swap` | sheet selection (`swap` exactly two characters) | `changed`, `machine_written` |
| `suggest_section` | `section` (the section of the character under the cursor; needs a valid window layout) | `suggested`; with a suggestion `rule`, `gw`, `gh`, `step_x`, `step_y`, `samples_x`, `samples_y`, `pairs`, `code_min(_hex)`, `code_max(_hex)`, `section`, `no_room`, `sheet_width`, `sections` (as `emu_pcg_suggest_layout`); else `reason` |
| `break_on_write` | `code` 0 to 1023 or `cell` 0 to 999 (exactly one) | `bp_id`, `bp_created` (false = the same breakpoint exists) |

Formats of character set files: `bin_planes` = three blocks of 8 bytes per
character, blue, red, green (24576 bytes for all 1024 characters);
`bin_chars` = 24 bytes per character (8 blue, 8 red, 8 green); `png` = a
sheet 32 characters wide, one picture dot per character dot, no grid. The
ASM and hex export has the same form as the Export dialog of the window.

### Errors of the window tools

Errors of arguments start with `Invalid parameters:` and name the
argument. Errors of the window (text as returned):

| Error |
|-------|
| `the PCG Editor window needs the emulator window; it is not available with --headless or --mcp-pipe` |
| `the user interface did not take the request within 2000 ms; nothing was done` |
| `the PCG Editor window has no data from the machine` |
| `a dialog is open in the PCG Editor window (<dialog>); close it first` |
| `a drawing operation is in progress on the canvas; try again` |
| `editing is blocked: the view is frozen in Live mode (set freeze false)` |
| `the selection must lie within the sheet (<W> x <H> positions)` |
| `the cell rectangle must lie within 40 x 25` |
| `'sections' is not a valid layout for this sheet width (see emulator://docs/pcg)` |
| `the layout needs more than 512 sheet rows` |
| `select at most 8 x 8 characters to edit them` |
| `the selection has no characters` |
| `rotation needs a square selection` |
| `select exactly two characters to swap them` |
| `nothing to undo`, `nothing to redo` |
| `writing to the machine failed; nothing was written` |
| `the characters were written, but writing the palette failed; the machine palette may be written only partly` |
| `the machine is in the past of the step-back history: this action writes to the machine and would drop the history after this point; call history_config with truncate_here: true first` |
| `write_to_machine needs Project mode (open a project first)` |
| `'freeze' is not available in Project mode` |
| `the window has unsaved sprites or project characters; pass force: true to discard them` |
| `the project characters have unsaved changes; pass force: true to discard them` |
| `the file '<path>' exists; pass force: true to overwrite it` |
| `cannot read the file '<path>': <reason>` |
| `cannot write the file '<path>' (open / write / close): <reason>` |
| `the file '<path>' is too large (at most 4 MB)` |
| `the project '<path>' could not be opened: <reason>` |
| `the characters could not be loaded: <reason>` |
| `the file is not a PNG image that can be read (<reason>)` |
| `no sprite named '<name>'` |
| `there is no active sprite; give 'sprite'` |
| `the name is empty, too long, or used by another sprite` |
| `the sprite list is full (256 sprites)` |
| `the selection is larger than 40 x 25` |
| `there is nothing to export` |
| `the PNG image could not be created` |
| `the project could not be created` |
| `'section' must be 0 to <n>` |
| `the cursor is on an empty place of the sheet; give 'section'` |
| `the window layout is invalid (block is wider than the sheet / layout is too tall, more than 512 rows); give 'section' or change 'sheet_width' or 'sections'` |
| `the breakpoint could not be created` |

`<reason>` of a file error comes from the operating system or the image
library and may be in the language of the system.

### Window recipes

1. A sprite of a figure from the screen and its ASM source: pause, find the
   cells with `emu_pcg_screen_map`, then
   `emu_pcg_window_action(action="grab_from_screen", scr_col=8, scr_row=2, scr_cols=2, scr_rows=2, name="hero")`
   and
   `emu_pcg_window_action(action="export", what="sprite", sprite="hero", format="asm_char", path="C:/tmp/hero.asm")`.
2. Edit characters with undo: `emu_pcg_window_set(select_code=0x41)`, then
   `emu_pcg_window_action(action="flip_h")`; the machine changes at once
   (Live mode). `emu_pcg_window_action(action="undo")` puts the characters
   back.
3. A project: `emu_pcg_window_action(action="project_save", path="C:/tmp/game.mzpcg")`;
   later `emu_pcg_window_action(action="project_open", path="C:/tmp/game.mzpcg", force=True)`
   switches to Project mode; edits change the project only;
   `emu_pcg_window_action(action="write_to_machine", palette=True)` writes it
   to the machine; `emu_pcg_window_action(action="back_to_live", force=True)`
   returns to the machine.

## Recipes

1. Which characters make a figure on the screen: pause, call
   `emu_pcg_screen_map(col=8, row=2, cols=4, rows=4)`, read the codes in
   `pcg_rows`, then `emu_pcg_chars_read(codes=[...])` for their `pixels`.
2. A sheet picture arranged like the game draws its objects:
   `emu_pcg_suggest_layout(first=0x40, last=0x7F)`, then
   `emu_pcg_sheet_png(sheet_width=..., sections=..., path="C:/tmp/sheet.png")`
   with the returned values.
3. Map against the screenshot: `emu_pcg_screen_map(image=True, scale=1)` is
   320 x 200; map dot (x, y) has the colour of the picture dot (32 + 2x,
   16 + y) of `emulator://frame/screenshot.raw` (the MZ-1500 picture doubles
   every dot horizontally). A difference usually means a raster effect (the
   palette or port `0xF0` changed in the middle of the frame), which the map
   does not model.
4. Change a character only if nothing changed since you looked:
   `emu_get_state()` for `state_rev`, then
   `emu_pcg_chars_write(chars=[...], expected_state_rev=...)`.

## What these tools do not do

No raster effects in the middle of a frame in the map; sprites and the
project of the PCG Editor window only through `emu_pcg_window_*` with the
emulator window (a `.mzpcg` project is JSON, it can also be read directly);
no writes of the palette, VRAM or port `0xF0` (use `emu_io_write` and
`emu_region_write`); no CG-ROM or CG-RAM of the MZ-700 / MZ-800 and no
PCG-700. The emulator sets the palette to the identity after reset; that is a
choice of the emulator, not measured on the machine.

The window tools do not draw dot by dot on the canvas (use
`emu_pcg_chars_write`), do not use the clipboard of the window (export goes
to a file only), do not open modals or file dialogs of the window, do not
move sprites in the list or put characters into single sprite cells, and do
not control the other debugger windows.
