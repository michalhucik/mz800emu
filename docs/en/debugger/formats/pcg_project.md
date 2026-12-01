# PCG Editor project - file format (.mzpcg)

The **PCG Editor** window (MZ-1500) saves a project file with the button
**Save project...** and reads it with **Open project...** (see
[pcg-editor.md](../pcg-editor.md), section Project). It holds the data the
window works with: PCG characters, palette, port 0F0h, the screen, the sheet
layout and sprites. Opening a project does not write it to the machine; the
characters of the project (optionally the palette too) are written to the
machine only by the button **Write to machine...** in Project mode (see
[pcg-editor.md](../pcg-editor.md), section Writing to the machine). Nothing
writes the screen, port 0F0h or the sprites of the project to the machine.

The file is **JSON text in UTF-8**; the emulator writes it with an indent of
2 spaces. The extension is `.mzpcg`. The window does not read a file larger
than 4 MB (4 194 304 bytes).


## Example

```json
{
  "format" : "mz800emu-pcg-project",
  "version" : 1,
  "machine" : "MZ-1500",
  "pcg" : {
    "blue" : "<base64, 8192 bytes>",
    "red" : "<base64, 8192 bytes>",
    "green" : "<base64, 8192 bytes>"
  },
  "palette" : [0, 1, 2, 3, 4, 5, 6, 7],
  "port_f0" : 3,
  "screen" : {
    "vram" : "<base64, 4096 bytes>"
  },
  "sheet" : {
    "width" : 32,
    "sections" : "000:1x1;100:2x2c"
  },
  "sprites" : [
    { "name" : "hero", "width" : 2, "height" : 2, "cells" : [76, 77, 108, -1] }
  ]
}
```


## Members

| Member | Required | Content |
|---|---|---|
| `format` | yes | Exactly the text `mz800emu-pcg-project` |
| `version` | yes | Integer, the format version; this emulator version writes 1 |
| `machine` | yes | Exactly the text `MZ-1500` |
| `pcg` | yes | Object with the members `blue`, `red`, `green`: planes 1, 2, 3 in base64, each exactly 8192 bytes after decoding (character * 8 + row, bit 7 = left dot) |
| `palette` | yes | Array of 8 integers 0 to 7: palette entry i (port 0F1h) -> color |
| `port_f0` | yes | Integer 0 to 255, the value of port 0F0h (bit 0 PCG layer on, bit 1 priority; other bits are only carried over) |
| `screen` | no | Object with the member `vram`: VRAM 0D000h to 0DFFFh in base64, exactly 4096 bytes after decoding in VRAM order: from 000h the text character codes, from 400h the low 8 bits of the PCG code, from 800h the attributes, from 0C00h the bytes with bits 9 and 8 of the PCG code (bits 7 and 6) and the PCG enable (bit 3) |
| `sheet` | no | Object `width` (sheet width 2 to 128 characters) and `sections` (layout sections in the same notation as `layout_sections` in the window configuration, for example `000:1x1;100:2x2c;200:c2,2,16,1`) |
| `sprites` | no | Array of at most 256 sprites, each an object `name` (1 to 31 bytes of UTF-8 without control characters), `width` (1 to 40), `height` (1 to 25) and `cells` (exactly width * height integers row by row: character code 0 to 1023, or -1 = empty cell) |

When saving, the emulator always writes `screen` and `sheet`; `sprites`
always (an empty array too).


## Reading

- Unknown members are ignored (extensions within the same format version).
- `version` higher than 1 = a file from a newer version of the emulator;
  the window refuses it. A missing `version`, a value below 1 or a type
  other than an integer = the file is not a project.
- A missing or bad required member, `screen` with a length other than 4096
  bytes or an invalid sprite (size, number of cells, cell value, name, more
  than 256 sprites) = the window refuses the file with a reason and changes
  nothing.
- An invalid `sheet` (width outside 2 to 128, bad section notation, a block
  wider than the sheet) does not make the project fail: it is skipped and
  the status line says so.
- A project without `screen` has an empty screen (VRAM all zeros).
- Sprite names repeated in the project get `_2`, `_3`, ... when loaded.
- Base64 is read strictly (RFC 4648): only the characters `A` to `Z`, `a` to
  `z`, `0` to `9`, `+` and `/`, the text length is a multiple of 4 and the
  `=` padding (at most two characters) is only at the end. Spaces, line
  breaks, the characters `-` and `_` (base64url) or missing padding = the
  window refuses the file. Then the length of the decoded data is checked.
