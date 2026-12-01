---
title: MZ-1500 PCG (character sheet, characters, screen map, layout suggestion, character write)
description: MZ-1500 only - emu_pcg_sheet_png (the 1024 PCG characters as a PNG sheet arranged like the PCG Editor window, with the code of every position), emu_pcg_chars_read (plane bytes and dot indexes of characters, where they are on the screen), emu_pcg_screen_map (40 x 25 map of PCG code, enable, text character and attribute, optional picture), emu_pcg_suggest_layout (block rule of a code range read from the screen, ready sheet sections), emu_pcg_chars_write (write characters into all three planes at once); data model, read moment, sections format, recipes.
---
# MZ-1500 PCG tools

The MZ-1500 has a programmable character generator (PCG): 1024 characters
of 8 x 8 dots in three planes, shown over or under the text screen. These
tools give an MCP client what the PCG Editor window shows to a person, from
the same code, without opening the window (they work in `--headless` too):

| Tool | What |
|------|------|
| `emu_pcg_sheet_png` | the characters as a PNG sheet, arranged by sections with block rules like the window, and the code of every position |
| `emu_pcg_chars_read` | plane bytes (hex) and dot colour indexes of chosen characters, `defined` / `used`, the screen cells showing them |
| `emu_pcg_screen_map` | 40 x 25 map: PCG code, PCG enable, text character, attribute, colours; optionally a picture of the map |
| `emu_pcg_suggest_layout` | block rule of a code range read from the objects on the screen, and ready `sections` for the sheet |
| `emu_pcg_chars_write` | write characters into all three planes in one step (changes the machine) |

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

No raster effects in the middle of a frame in the map; no sprites and no
project of the PCG Editor window (a `.mzpcg` project is JSON, read it
directly); no writes of the palette, VRAM or port `0xF0` (use `emu_io_write`
and `emu_region_write`); no CG-ROM or CG-RAM of the MZ-700 / MZ-800 and no
PCG-700. The emulator sets the palette to the identity after reset; that is a
choice of the emulator, not measured on the machine.
