# Character Generator character set - file formats (BIN, MZF, PNG, ASM, hex)

The **Character Generator** window saves a character set with the **Save
characters** button, loads it with the **Load characters** button and
exports it as text in the **Export...** dialog (see
[character-generator.md](../character-generator.md), sections Saving
characters, Loading characters and Export). The file holds only the
character bytes; it has no header and says nothing about the set, the
machine or the bit order.

A character has 8 x 8 dots and **8 bytes**, one byte per dot row from the
top. The character order is the **display code** (the code a program
writes into the text VRAM); set 2 follows set 1. Both sets are 512
characters = 4096 bytes, one set is 256 characters = 2048 bytes. The RAM
of the PCG-700 card has 2 x 128 characters (codes 80h to 0FFh of both
sets) = 2048 bytes.

The window does not read a file larger than 4 MB.


## Bit order

A row byte holds 8 dots; the file format does not say which bit holds the
left dot. For a binary file and for the text export the window therefore
offers the **Bit order** option:

- **Bit 0 left** - the left dot in bit 0. This is how the characters lie
  in the emulator memory (CG-RAM and CG-ROM of the MZ-800, the emulator's
  CG-ROM images for all machines) and how the MZ-800 reads and draws them:
  on the MZ-800 it is measured that row byte 01h lights on the left and
  80h on the right.
- **Bit 7 left** - the left dot in bit 7. This is how the MZ-1500
  processor reads the CG-ROM in the window after the mapping is switched
  and how the MZ-1500 PCG planes lie (both measured on the machine); the
  data of the PCG-700 card lie the same way according to the card manual
  (not measured on the machine).

The same font is therefore mirrored between the MZ-800 CG-RAM and the
PCG-700 or MZ-1500. The preview when loading shows the characters in the
chosen bit order; if they look mirrored, the chosen order is wrong. The
window remembers the bit order used last.


## Binary

Plain character bytes without a header: character after character,
8 bytes per character, from the first saved character.

When saving you choose **From** (the first character; with two sets the
set and the code in the set) and **Count** (the number of characters);
quick choices **Everything**, **Set 1**, **Set 2** and **Selection** (only
when the selected characters follow each other). The file size is
`Count * 8` bytes; the whole MZ-800 CG-RAM is 4096 bytes.

When loading you choose:

- **Position** - the offset of the first character in the file (hex). The
  font can lie inside a larger file, e.g. in an MZ-800 ROM image from
  offset 1000h; the **-8**, **-1**, **+1**, **+8** buttons move the offset
  by a character or by a byte.
- **Count** - how many characters to load (at most as many as the file
  holds from the offset and as many as fit into the target from **To**);
- **To** - the first target character.

Bytes after the last whole character are not read; the window warns about
them.

**ROM files from the CG-ROM menu.** **Save as ROM...** saves the whole
CG-ROM as a 4096-byte binary file (both sets, left dot in bit 0); the
CG-ROM file of a user-defined ROM of the emulator has the same form.
**Use as user-defined ROM...** saves a 16 KB ROM image (4000h bytes):
0000h to 0FFFh the lower ROM (monitor), 1000h to 1FFFh the CG-ROM, 2000h
to 3FFFh the upper ROM (bytes 0FFh on the MZ-700, which has none); this
is how the "All-in-one file" choice of the user-defined ROM reads it.
Both files can be loaded back as binary data (the 16 KB image from
offset 1000h).


## MZF

If the file is an MZF tape image, only the **body** of the first file can
be read (**Read as: MZF body**): the data after the 128 byte header, in
the length the header gives. The window shows the load address, the length
and the start address from the header. The position of the first character
is given as **Offset in body**, or as the **Address** in memory where the
body is loaded (e.g. the address from which a program copies the
characters into the CG-RAM); an address outside the body is refused.

The MZF choice is available only for a file with a valid header (the body
length matches the file). It is the default for the extensions `.mzf`,
`.m12` and `.mzt` with a valid header; otherwise the window does not guess
the file kind from the extension.


## In file order and By display code

**In file order** writes the characters of the file one after another
from the target character **To**.

**By display code** takes the file character by the display code of the
target character: the file is read as a generator of 2 x 256 characters
and the characters with the same set and code are taken into the target.
The choice is offered when the target is the RAM of the PCG-700 card
(codes 80h to 0FFh), or when the file holds at least a whole generator
from the offset. A 4096 byte font thus loads into the PCG-700 card RAM
without computing an offset: codes 80h to 0FFh are taken from each set.


## PNG sheet (32 characters per row)

A PNG image **256 dots** wide: 32 characters per row, the character with
the order n is at column `n mod 32`, row `n div 32`, one image dot per
character dot, no grid. A saved image has a height by the number of
characters of the source (512 characters = 256 x 128 dots). An image
**8 to 128 dots high in multiples of 8** can be loaded; `height / 8 * 32`
characters are loaded from the target character **To**, the other
characters do not change.

The dots are **black and white**:

| Dot | Meaning |
|---|---|
| alpha 255, white (FFFFFFh) | the dot is lit |
| alpha 255, black (000000h) | background |
| alpha 0 (any color) | background |
| other alpha | error: the dot is partly transparent |
| other color | error: only black and white are allowed |

The image is checked row by row from the top left dot; an error reports
the first bad dot (coordinates and color `#RRGGBB`) and the characters do
not change. PNG has no bit order option: the left dot of a character is
the left dot of the image.

The image can be edited in a graphics editor as long as the dots are not
smoothed (smoothing creates grey or partly transparent dots). A magnified
image with a grid and the sheet colors is made by the **Export...** dialog
in the **PNG image** format; that one cannot be loaded back.


## ASM source

Text for a Z80 assembler: a header in a comment, a label and a `DB` line
with eight bytes per character, followed by the set and code of the
character in a comment. Example (two characters, left dot in bit 0):

```
; Sharp MZ character data, exported by Character Generator
; 2 characters, 8 bytes each from the top row, bit 0 = left dot
cg_chars:
        DB 18h,24h,42h,7Eh,42h,42h,42h,00h  ; 1:41
        DB 0FFh,81h,81h,81h,81h,81h,81h,0FFh  ; 2:C0
```

- A byte is hex with the `h` suffix; if it starts with a letter, it is
  preceded by `0` (`0FFh`).
- The character description is `set:code` (two hex digits) for a source
  with two sets, a three digit order (`041`) for a source with one set.
- The label comes from the **Label** field (default `cg_chars`):
  characters other than plain letters, digits and `_` are replaced by `_`,
  a name that does not start with a letter gets the prefix `cg_`, at most
  31 characters.
- Lines end with LF, the last one too.

The form is meant for common Z80 assemblers; assembling with a particular
assembler has not been verified.


## Hex text

One line per character: the character description, a colon and 8 bytes of
two hex digits:

```
1:41: 18 24 42 7E 42 42 42 00
2:C0: FF 81 81 81 81 81 81 FF
```

The bytes are in the chosen bit order (**Bit order**), as with ASM.


## Which characters the text export takes

- **Selection** - the characters of the selection by sheet rows, without
  empty places;
- **This set** - the whole set of the first selected character (only for a
  source with two sets);
- **Everything** - all characters of the source.

The text can be copied to the clipboard (**Copy**) or saved to a file
(**Save...**, extension `.asm` or `.txt`).
