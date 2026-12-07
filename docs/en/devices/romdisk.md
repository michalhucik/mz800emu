# ROM Disk - user documentation

The ROM Disk is a cartridge with SRAM or ROM and sequential access (also
called "SRAM disk", device code `RD:` in the monitor). The emulator has it
for the **MZ-800** only (the documents behind the emulator give these ports
for the cartridge only for the MZ-800; on the MZ-700 and MZ-1500 the MZ-1R18
RAM disk stays, including its ROM type). Menu **HW & Devices > ROM Disk**.

## Ports

| Port (base 0F8h) | Port (base 0A8h) | Direction | Function |
|------------------|------------------|-----------|----------|
| 0F8h | 0A8h | IN | REWIND - pointer to the start |
| 0F9h | 0A9h | IN | byte at the pointer, pointer + 1 |
| 0FAh | 0AAh | OUT | write; no effect on a ROM, pointer + 1 |

On a real cartridge a jumper selects the base (**Port Base** in the menu).
After a reset the IPL ROM tries the cartridge **only on base 0F8h**; on base
0A8h the program starts only with the monitor command `EB` (the monitor
tries both bases, 0F8h first).

## States

| State | What is on the ports |
|-------|----------------------|
| **Disconnected** (default) | nothing: ports 0F8h to 0FAh belong to the MZ-1R18 RAM disk (when connected), otherwise the bus value is read |
| **Connected** | the user's image, read only (**ROM Disk File...**), on the selected base; only with a file |
| **Unicard** | the loader of the Unicard card with firmware 0.37 (see [unicard.md](unicard.md), Loading the manager) |

On base 0F8h the ROM Disk takes priority over the MZ-1R18 RAM disk: while
the ROM Disk is connected, the MZ-1R18 is not on 0F8h to 0FAh and stays on
0E9h to 0EBh only. In the **Unicard** state the card gets the ports and,
as before, the MZ-1R18 comes after it.

The **Unicard** state is available only with a connected Unicard card whose
firmware has the loader (0.37); otherwise it is greyed out. Without this
state the card does not touch ports 0A8h, 0A9h or 0F8h to 0FAh and the
manager loads from the Quick Disk (RESET and Q).

The **Connected** state needs an image file. Without a selected file the
**Connected** item opens the file selection first; cancelling it changes
nothing. A file that cannot be used (missing, empty, or an MZF the IPL
cannot load) is reported and a connected ROM Disk is disconnected. An INI
with the state `CONNECTED` without a file or with a file that cannot be used
is switched to `DISCONNECTED` at start, with a line on the console.

Why: without an image the ports read FFh, the IPL does not find the
cartridge and goes on with the Quick Disk. With a Unicard card the Quick
Disk holds the card's loader, so Connected without an image booted the
Unicard manager just like the Unicard state (only by another path). The
same applies to an image the IPL does not accept; the menu shows it
(section **IPL Boot**, see below).

## Image

The image is any file, or an MZF file (see [MZF as a ROM disk](#mzf-as-a-rom-disk));
the emulator only reads it and never writes to it.
At most the first 64 KB are used (the pointer is 16 bits wide in the
emulator; the documents behind the emulator give neither the pointer width
nor the size of real cartridges, so this is a choice of the emulator). Past
the end of the file FFh is read. A file that cannot be read or is empty is
reported and the image stays empty (FFh). The image is read again when you select a
file, at start and when you switch to the Connected state.

## Booting by itself after a reset

After a reset the MZ-800 IPL ROM tries the floppy, the ROM Disk (on 0F8h
only) and the Quick Disk in this order. It boots the ROM Disk by itself
when:

- the IPL does not find a floppy controller: the FDC is disconnected
  (**FD Controller > Not Connected**), or a Unicard card with firmware 0.37
  and the option **Hide empty floppy drive A from IPL** on hides it (drive A
  empty, or a disk in it and the file `unicard/fd0disabled.cfg` on the SD
  card). The IPL looks for the controller first (it writes 0A5h to the
  track register on port 0D9h and reads it back); when it finds it, it
  tries to boot the disk in drive A, or without a disk prints
  `Make ready FD` and stays in its menu. In both cases it does not get to
  the ROM disk. A card with firmware uc1 or 0.26 does not hide the
  controller;
- **byte 0 of the image is 0A5h**: the IPL checks for the cartridge by
  writing 0A5h to position 0 and reading it back, and a write does not
  change a ROM.

The image has the layout the monitor reads and writes (`ES`, `EB`): a
9-byte header followed by the data.

| Offset | Length | Content |
|--------|--------|---------|
| 0 | 2 | data length (FSIZE); the low byte must be 0A5h |
| 2 | 2 | load address |
| 4 | 2 | start address |
| 6 | 2 | data checksum = number of one bits in the data (16 bits) |
| 8 | 1 | header checksum = number of one bits in bytes 0 to 7 |
| 9 | FSIZE | data |

A program of another length has to be padded so that the low byte of the
length is 0A5h. For an MZF file the emulator does this by itself.

The IPL always loads the data to 1200h, then moves them to the load address
and jumps to the start address. With the switch in the MZ-800 position it
switches to the MZ-800 mode before the move and turns the palette and the
border black. When the image does not fit, the IPL does not load it:

- byte 0 is not 0A5h: the IPL does not find the cartridge and goes on with
  the Quick Disk;
- the header or data checksum does not match: the IPL prints
  `SRAM:Check sum err` and stays in its menu;
- the high byte of the length is above 80h: the IPL does not load all data
  (see the MZF limits).

## MZF as a ROM disk

An MZF file can be connected as a ROM disk directly. When loading it, the
emulator converts it to an image the IPL boots after a reset: it makes the
9-byte header (length, load and start address from the MZF header, both
checksums) and adds zero bytes after the data so that the low byte of the
length is 0A5h (at most 255 bytes; the data checksum includes them). The
IPL copies this padding after the program. The file on the disk does not
change.

The emulator recognises an MZF by the extension `.mzf`, `.mzt` or `.m12` (a
file with this extension must have a valid MZF header, otherwise it is
refused), or by its content: a valid MZF header (name ended by 0Dh), the
file exactly 128 bytes + the length from the header, and byte 0 other than
0A5h. Other files are images without conversion. From an `.mzt` file with
several files the first one is used.

Limits (from the code of the ROM monitor: `@RDLOAD` 0E6DAh, `]GOPGM`
0ECFCh); an MZF that does not meet them is refused with a message:

| Limit | Why |
|-------|-----|
| length with padding at most 80A5h (32,933 bytes) | `@RDLOAD` reads whole 256-byte blocks in a loop that ends as soon as the high byte of the length is above 80h |
| load address at least 1000h, or 0000h with start address 0000h | below 1000h there is ROM; `]GOPGM` maps RAM there (`OUT 0E0h`) only when both addresses are 0000h |
| load address + length with padding at most 0D000h | the IPL runs in the MZ-700 mode with VRAM at 0D000h |
| file type other than 01h | the MZF is converted, but the IPL starts it as machine code; the menu warns about it |

These limits apply to the program the IPL loads from the header at the start
of the image (and the monitor command `EB` with the same routine `@RDLOAD`),
not to the whole ROM disk. An image without conversion can have up to 64 KB,
and a program reads the content after the program in the header by itself
through the ROM disk ports.

The move from 1200h to the load address also handles an overlap (a load
address below 1200h, above it, and 1201h to 12FFh). Memory 1000h to 11FFh
is the work area of the monitor and the IPL stack; a program loaded there
overwrites it only during the move, when the IPL no longer needs it.

An MZF with code in its header (start address in 10F0h to 116Fh, for
example a loader in the header comment) does not run from the ROM disk
without the loader, because the IPL does not write the MZF header to memory
(at 1102h it puts only the 9-byte ROM disk header). For that, and for MZF
files longer than 80A5h, use **Boot MZF as from tape**.

## MZF with the emulator's loader (Boot MZF as from tape)

The option **ROM Disk > Boot MZF as from tape (adds a loader)** (INI
`[ROMDISK] mzf_loader`, off by default) is an extra service of the emulator.
A plain ROM disk cannot do this: the emulator adds a short loader (99 bytes
of Z80 code) to the image. On a real cartridge it would run the same way,
because it is just more code in the image. Without the option an MZF is
converted as before (section above).

With the option the image is: the ROM disk header (9 bytes) and the loader
(length 0A5h, code and 00h padding), then the whole MZF header (128 bytes)
and the program data. After a reset the IPL loads and starts only the
loader. The loader reads on from the ROM disk port (the pointer is right
after its data), puts the MZF header to 10F0h-116Fh and the program straight
to its load address, and starts it at its start address. So an MZF with code
in its header (for example Batman Demo) and programs longer than 80A5h run
too.

The program gets the machine as after loading from tape through the IPL
(key C): the MZF header at 10F0h, interrupts disabled, IM 1, stack 10F0h,
BC = 0100h (the tape device code), HL = 1200h, BC' = 0 and DE', HL' as after
the move from 1200h the IPL does for tape (load address above 1200h:
HL' = 11FFh, DE' = address - 1; otherwise HL' = 1200h + length,
DE' = address + length). Mode and memory map are the same as for tape: the
loader is started by the IPL routine that also starts a program from tape.
Only DE and AF differ, and the program is not copied from 1200h (1200h holds
the loader or nothing).

Where the loader lives: at 1200h, where the IPL loads it. When the program
covers 1200h-12A4h, the loader sits at 0CF5Bh-0CFFFh, right below the VRAM.
It stays away from the header at 10F0h, the IPL stack below 10F0h and the
monitor work area 1000h-11FFh, which a program from tape gets set up.

Limits with the loader (an MZF that breaks them is refused with a message):

| Limit | Why |
|-------|-----|
| load address at least 1000h, or 0000h with start address 0000h | as for tape; the loader then maps RAM at 0000h itself (`OUT 0E0h`) |
| load address + length at most 0D000h | memory map as for tape, VRAM at 0D000h |
| the program must not cover both 1200h-12A4h and 0CF5Bh-0CFFFh | the loader needs one of them |

The 80A5h limit now applies only to the loader. The whole image always fits
in 64 KB. The loader needs no padding after the program. An MZF of a type
other than 01h is started as machine code, like the IPL does.

The loader reads from base + 1 (0F9h; with base 0A8h from 0A9h for the
command `EB`); changing the base rebuilds the image from the file. When the
file has gone in the meantime or cannot be converted, the emulator reports
the error for a connected ROM Disk and refuses the change of the base: the
ROM Disk stays as it was (the same image on the old ports, reading
continues from the same position). For a ROM Disk that is not connected
the base changes and the image is built when it is connected. An image without conversion and an MZF without the loader do not
depend on the base; changing the base only moves the ports and does not
read the file. Without the option the
emulator refuses an MZF longer than 80A5h and the message offers the option.
Turning the option on or off reloads the image from the file; an MZF that is
not usable with the new setting disconnects a connected ROM Disk. The loader
does not check the MZF data (the IPL checksum covers only the loader).

The loader source is `src/emulator/hw-generic/romdisk/romdisk_loader.asm`.
## Analysis in the menu

In the Connected state the menu shows the section **IPL Boot**: whether the
IPL boots the image by itself after a reset and, if not, why. The analysis
follows the order of the IPL: first the floppy controller, then the image
(no image, base 0A8h, byte 0 other than 0A5h, header or data checksum does
not match, length above 80FFh). For an MZF it shows the name, type, load
and start address, length and padding, for an image without conversion
the length and addresses from its header. With **Boot MZF as from tape** it
says that the MZF is loaded through the emulator's loader and where the
loader sits; the tooltip shows the limits.

When the IPL finds a floppy controller after a reset (the FDC is connected
and the card does not hide it), the menu says that the IPL does not get to
the ROM disk, tells how to get past the controller (disconnect it, or with
a 0.37 card turn on **Hide empty floppy drive A from IPL** and leave drive
A empty), and on the line **Without the floppy controller** shows the
analysis of the image alone. With a disk in drive A and the card option on,
the file `unicard/fd0disabled.cfg` on the SD card decides; until the card
has read it after it was connected (it reads it the first time the IPL
looks for the controller), the menu says so. When the card hides the
controller, the menu says that too. The analysis predicts the state after a
reset: it uses the setting of the card option, which applies from the
reset.

## Snapshots and input replay

A snapshot keeps the state, the base, the pointer, the file path and the
option **Boot MZF as from tape** (when it differs from the current setting,
the image is rebuilt on load as in the snapshot; the INI does not change). The
image is a medium of the computer the emulator runs on (as with the Quick
Disk): loading a snapshot does not change the image, and when the path in
the snapshot differs from the selected file, the message after the load
says so. Loading a snapshot does not change the INI settings. A snapshot
with the Connected state is the exception to "Connected only with a file":
when the selected file cannot be used, the ROM Disk stays Connected with an
empty image (FFh) and the log has a line about it; the menu analysis shows
"No image".

The ROM Disk cannot be changed while an input replay is recorded or played.
An input recording carries the image of a connected ROM Disk (at most
64 KB) and playback uses it instead of the file; after the playback the
image, the file, the settings and the read position from before the
playback are back (see [Replay](../replay.md), section Media).

An older snapshot (without the ROM Disk) loads as before: with a Unicard
0.37 card and booting by the card switched on (the former option
`boot_srom`) the ROM Disk gets the Unicard state, otherwise Disconnected.
An older snapshot with an MZ-1R18 RAM disk of type ROM runs with this type
unchanged.

## Conversion of older settings

- MZ-1R18 of type **ROM Disk** (INI `[RAMDISK] mr1r18_type = ROM`): the ROM
  type of the MZ-1R18 is gone on the MZ-800 (the MZ-700 and MZ-1500 keep it,
  they have no ROM Disk). A connected MZ-1R18 of this type is converted
  at start to **Unbacked RAM Disk** (`STANDARD`) and its file goes to the
  ROM Disk in the Connected state on base 0F8h. The content of the file is
  then visible on ports 0F8h to 0FAh only (before also on 0E9h to 0EBh).
- Unicard card with the option **Load manager after reset (SROM)** (INI
  `[UNICARD] boot_srom = 1`): converted to the ROM Disk in the Unicard state
  and **Hide empty floppy drive A from IPL** is switched on, so the card
  boots as before. The emulator keeps saving `boot_srom` with the same value
  as the Unicard state, so that older versions boot the same with the new
  INI.

The conversion applies only to an INI without the key `[ROMDISK] state`;
with it, the key decides.

## MCP

- `emu_settings_set` / `emu_settings_get`: `ROMDISK/state`
  (`DISCONNECTED`, `CONNECTED`, `UNICARD`), `ROMDISK/base` (`F8`, `A8`),
  `ROMDISK/filepath`, `ROMDISK/mzf_loader` (`true`, `false`).
  `UNICARD/boot_srom` stays as an older alias of the
  Unicard state (true = Unicard, false = Disconnected when the state is
  Unicard). `CONNECTED` works only with a usable file: set
  `ROMDISK/filepath` first, otherwise the emulator returns an error and
  keeps the state. A file that cannot be used returns an error and
  disconnects a connected ROM Disk.
- `emu_media_state`: object `romdisk` with the state, base, path, image
  length (for an MZF the converted image), pointer, the analysis `ipl`
  (whether the IPL boots the image, and why not) and `mzf` for a converted
  MZF. In `ipl` the `reason` is `fdc_first` when the IPL finds a floppy
  controller first; `fdc` tells what the IPL sees (`none` controller
  disconnected, `hidden` the card hides it, `seen`, `unknown` decided by
  `unicard/fd0disabled.cfg`, which the card has not read yet) and
  `image_reason` is the reason from the image alone. For an MZF with the
  loader, `mzf` has `loader` = true and `loader_addr` (1200h or 0CF5Bh);
  `ipl.fsize`, `ipl.fstrt` and `ipl.fexec` are then the loader's length and
  address.

## INI keys reference

| Key | Values | Default |
|-----|--------|---------|
| `[ROMDISK] state` | `DISCONNECTED`, `CONNECTED`, `UNICARD` | `DISCONNECTED` |
| `[ROMDISK] base` | `F8`, `A8` | `F8` |
| `[ROMDISK] filepath` | path to the image (relative to the configuration directory) | empty |
| `[ROMDISK] mzf_loader` | `0`, `1` (MZF with the emulator's loader) | `0` |
