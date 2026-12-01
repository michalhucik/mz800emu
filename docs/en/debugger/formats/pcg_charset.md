# PCG Editor character set - file formats (BIN, PNG)

The **PCG Editor** window (MZ-1500) saves the PCG character set with the
button **Save characters...** and loads it with **Load characters...**
(see [pcg-editor.md](../pcg-editor.md), section Character set). The file
holds only the characters (the PCG planes), not the palette, the screen or
the sprites; those are kept in a project file
([pcg_project.md](pcg_project.md)).

A character has 8 x 8 dots in three planes: **blue** (plane 1), **red**
(plane 2), **green** (plane 3). Each plane of a character is 8 bytes, one
byte per row of dots from top to bottom, the left dot in bit 7. The color
index of a dot is `blue + 2 * red + 4 * green` (0 to 7); index 0 is
transparent.

The window does not read a file larger than 4 MB.


## Binary by planes

Three blocks one after another, each `count * 8` bytes: first the blue
plane of all saved characters, then the red one, then the green one. Inside
a block the characters follow one another, starting with the first saved
character (**From**).

| Offset | Content |
|---|---|
| 0 | blue plane of the characters From to From + count - 1 |
| count * 8 | red plane of the same characters |
| count * 16 | green plane of the same characters |

The whole set (From 000h, 1024 characters) has 3 x 2000h = 24576 bytes and
matches the PCG memory plane by plane.


## Binary by characters (24 bytes each)

For each character 24 bytes: 8 bytes of the blue, 8 bytes of the red and
8 bytes of the green plane. Character From + n starts at offset `n * 24`.
The export **Hex (24 bytes per character)** uses the same byte order.


## From and the number of characters

A BIN file has no header; the number of characters is **file length / 24**
and the length must be a multiple of 24, at most 24576 bytes. The file does
not say its format (by planes or by characters) either: it is chosen in the
dialog **Load Characters**; the window does not guess it from the
extension.

When saving, you choose **From** (000h to 3FFh) and **Count** (1 to
1024 - From). When loading, you choose **From**, where the first character
of the file is written; the characters From to From + count - 1 must lie
in the range 000h to 3FFh, otherwise the file is refused. The other
characters do not change.


## PNG sheet (32 x 32 characters)

A PNG image **256 pixels** wide: 32 characters per row, the character with
code c is at column `c mod 32`, row `c div 32`, one image pixel per
character dot, no grid. A saved image is 256 pixels high (all 1024
characters). An image **8 to 256 pixels high in multiples of 8** can be
loaded; it loads `height / 8 * 32` characters from code 000h, the other
characters do not change.

The pixel colors are the colors of the indexes in the chosen palette
(**Palette**):

- **Machine** - index i in the color of palette entry i of the machine
  (port 0F1h), as the character looks on the screen;
- **Identity** - index i in color i, independent of the machine palette.

The window takes the RGB of the colors from the display color table of the
emulator.

### Transparency and the color rule when loading

The window saves index 0 as a **transparent pixel** (alpha 0). When
loading, each pixel is turned back into an index:

| Pixel | Index |
|---|---|
| alpha 0 | 0 |
| alpha 255, color of index i (1 to 7) in the chosen palette | i |
| alpha 255, black (0, 0, 0), when no index 1 to 7 is black | 0 |
| other alpha | error: the pixel is partly transparent |
| a color that belongs to no index | error: foreign color |
| a color that belongs to two indexes (two indexes have the same color, or an index is black and the pixel is black) | error: ambiguous color |

The image is checked row by row from the top left pixel; the error reports
the first bad pixel (coordinates, color `#RRGGBB` and for an ambiguous
color both indexes) and the characters do not change.

Index 0 is transparent so that the image can always be loaded back: if
index 0 were black, it could not be told apart from an index whose palette
color is black. With the same palette the image was saved with, it loads
back unchanged as long as the palette gives no two indexes the same color
and no index 1 to 7 black; otherwise the dialog **Save Characters** warns
and suggests the **Identity** palette (it gives the indexes 1 to 7 the
machine colors 1 to 7, so none is black).

The image can be drawn in a graphics editor as long as only the index
colors are used and the pixels are not smoothed (smoothing creates partly
transparent pixels or foreign colors).
