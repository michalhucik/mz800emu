# VRAM picture - file format (.mzvram)

The file is saved by the **VRAM Viewer** window (MZ-800) with **Save ->
Picture with mode and palette** and opened with **Load -> Picture** (see
[vram-viewer.md](../vram-viewer.md), section Picture and drawing). It holds
the VRAM planes, the display mode, the palette and the border. Opening it
writes nothing to the machine; only the **Write to machine...** button does.

The file is **JSON text in UTF-8**, the emulator writes it with an indent of
2 spaces. The extension is `.mzvram`. The window does not read a file larger
than 1 MB (1,048,576 bytes).


## Example

```json
{
  "format" : "mz800emu-vram-picture",
  "version" : 1,
  "machine" : "MZ-800",
  "dmd" : 0,
  "palette" : [0, 1, 2, 15],
  "palgrp" : 0,
  "border" : 0,
  "planes" : {
    "I" : "<base64, 8192 bytes>",
    "II" : "<base64, 8192 bytes>"
  }
}
```


## Members

All members are required.

| Member | Contents |
|---|---|
| `format` | Exactly the text `mz800emu-vram-picture` |
| `version` | Integer, the format version; this version of the emulator writes 1 |
| `machine` | Exactly the text `MZ-800` |
| `dmd` | Integer 0 to 15, the display mode (DMD register, port 0CEh) |
| `palette` | Array of 4 integers 0 to 15: the IGRB colors of the entries PLT0 to PLT3 |
| `palgrp` | Integer 0 to 3, the palette group (PALGRP) of the 320x200 16-color mode |
| `border` | Integer 0 to 15, the IGRB color of the border (port 06CFh) |
| `planes` | Object with the planes `I`, `II`, `III`, `IV` in base64, each exactly 8192 bytes when decoded; bit 0 is the left dot |

The file holds planes I and II, or III and IV, or all four. It must always
have all planes the mode `dmd` needs:

| `dmd` | Planes |
|---|---|
| 0, 4 | I, II |
| 1, 5 | III, IV |
| 2, 3, 6, 7 | I to IV |
| 8 to 15 | I, II (MZ-700 text) |

The HW scroll is not in the file. When the view shows it while saving, the
bytes are rearranged so that the picture looks the same without the scroll.


## Reading

- Unknown members are ignored (extensions within the same format version).
- `version` higher than 1 = a file from a newer version of the emulator, the
  window refuses it.
- A missing or damaged member, another plane length or a missing plane of
  the mode = the window refuses the file and changes nothing.
- Base64 is read strictly (RFC 4648): no spaces or line ends, with the `=`
  padding at the end.
