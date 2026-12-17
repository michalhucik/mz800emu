# GIDE (experimental) - user documentation

GIDE (Generic IDE) is a card with an IDE hard disk interface and a real-time
clock for computers with the Z80. It was designed by Tilmann Reh (1995) and
later also published by the KC-Club (2001, 2002). It sits in the CPU socket,
connects two disks (master and slave) and carries an RTC-72421 clock chip.
The emulator offers it on the **MZ-700, MZ-800 and MZ-1500** in the menu
**HW & Devices > GIDE (experimental)**. By default it is disconnected.

> **Experimental device.** The card in the emulator is built from the
> documentation and the equations of its programmable chips and has not been
> verified on a real board. No source we found documents anybody running a
> GIDE in a Sharp computer.

These programs were tried in the emulator:

- the routines GIDEIDE and GIDERTC (T. Reh, 1995) on all three computers,
- GIDETEST 0.4 (T. Reh, 1995) in CP/M 4.1 on the MZ-800, all options of its
  menu work,
- GIDE09 0.9 (S. Sijnstra, 2000, an extension of Reh's program) in the same
  system, the options 0 to 9 and the switch to the second disk work. The
  options for ATAPI drives end with an error or with the time limit of the
  program, because the card has only disks and refuses ATAPI commands. The
  program had to be compiled again from its source: the original binary needs
  more memory than this CP/M offers and did not start.

**The computer cannot boot from the card.** It has no ROM of its own and the
ROMs of the MZ computers do not know it. The disks are used only by a
program that supports the card.

## Ports

The card takes 16 ports from the selected base and answers on the last
eleven. Only the low byte of the address selects the port; for the clock the
bits A8 to A11 select the register.

| Port (base 80h) | Read | Write |
|-----------------|------|-------|
| 80h to 83h | the card does not react | the card does not react |
| 84h | nothing drives the bus | no effect |
| 85h | clock, register = A8 to A11, bits 0 to 3 valid | clock, bits 0 to 3 |
| 86h | Alternate Status | Device Control (bit 2 = reset of the disks) |
| 87h | 0FFh | no effect |
| 88h | data, low byte of the word first | data, low byte of the word first |
| 89h | Error | Features |
| 8Ah | Sector Count | Sector Count |
| 8Bh | Sector Number (LBA 0 to 7) | same |
| 8Ch | Cylinder Low (LBA 8 to 15) | same |
| 8Dh | Cylinder High (LBA 16 to 23) | same |
| 8Eh | Device/Head (LBA 24 to 27) | same |
| 8Fh | Status | Command |

The base is selected in the submenu **Base Address** (jumpers on the real
card):

| Base | MZ-700 | MZ-800, MZ-1500 |
|------|--------|-----------------|
| 10h, 20h, 30h, 40h, 80h (default), 90h, 0B0h | yes | yes |
| 0A0h | yes | no |

The emulator does not offer the other bases. Most of them lie on ports of the
computer or of other cards, 0C0h only on the MZ-800 (GDG at 0CCh to 0CFh). At
00h the emulator itself uses the ports 01h to 04h for the CMT hack. The
examples of the author of the card use 80h.
An invalid value in the INI file is replaced by 80h with a message on the
console.

A disk transfers 16-bit words, the Z80 reads and writes bytes. Port 88h
therefore alternates between the low and the high byte. An access to ports
89h to 8Fh starts again with the low byte, ports 84h to 87h do not change
the order. So between the two bytes of a word a program must not read the
status at 8Fh, but it may read it at 86h.

## Disks and images

An image is a file of consecutive 512-byte sectors without a header
(extension `.img` or `.dat`). The smallest one has 504 KiB (516 096 B, one
cylinder of 16 heads and 63 sectors), the largest 128 GiB. The length must
be a multiple of 512 bytes. The emulator never changes the length of the
file and writes of the program go straight to it, so there are no unsaved
changes.

The disk identifies itself as `MZ800EMU GIDE DISK` and supports CHS and
28-bit LBA addresses. The default geometry is 16 heads and 63 sectors, a
program can change it with command 91h. Sectors after the last full cylinder
are available only through LBA.

Each disk (**Master**, **Slave**) has its own menu items:

| Item | What it does |
|------|--------------|
| **Select Image...** | inserts an existing image |
| **New Image** > **8 MB**, **32 MB**, **128 MB** | creates an empty image and inserts it |
| **Read-only** | write protection |
| **Reconnect Image** | opens again an image that the emulator detached or could not open |
| **Eject** | ejects the image and forgets its path |

Creating an image stops the emulation and the menu for a while. An existing
file is replaced only after you confirm it in the window **Replace File?**,
and only once the new image is complete. When the new image cannot be created
(for example the host's disk is full), the old file stays as it was. Replacing
a file therefore needs space for both. A file the emulator is using cannot be
chosen as a new image.

The row of the disk shows its state:

| Text in the menu | Meaning |
|------------------|---------|
| Not inserted | no image selected |
| (cannot be opened) | the file is missing or has an unsupported size, the tooltip says why |
| (detached) | the emulator detached the disk to protect the image (see below) |
| (temporary) | a temporary image inserted over MCP, gone after eject |
| (read-only: file in use) | another medium writes to the file |
| (read-only: file not writable) | the file cannot be written |

The **Read-only** option is what you want. The real protection can be
stricter: it also applies when another medium already writes to the file or
when the host does not allow writing. The last two rows of the table show
exactly that. Whether a file is in use is checked when the image is opened.
After the other medium releases the file, insert the image again; the
protection does not go away by itself. A write to a protected disk ends with
an error for the program (ABRT).

Connecting the card, changing the base, changing an image and switching
**Read-only** act like powering the disks off and on: a transfer in progress
is dropped. The card is connected even when an image cannot be used.
Connecting it from the menu reports such an image in a message; at the start
of the emulator and over MCP the reason is only printed to the console.

**The same image in IDE8.** The GIDE card recognises an image already used
by the IDE8 and opens it read-only. The other way round it does not work:
when you open in the IDE8 an image inserted in the GIDE card, both write to
it and its contents can be damaged. Do not insert it in both.

## Clock

When the card is connected, the clock gets the local time of the host. When
a program sets it, it keeps the new time until the card is connected again
or the emulator exits; neither the host's clock nor the INI file changes.
The resolution is one second.

While an input replay is recorded or played and while the step-back history
runs, the clock follows the emulated time. It can therefore jump at the
start and at the end of such a period, and when the emulation was paused or
ran at another speed meanwhile, the jump can be long.

The emulator does not have the interrupt and the periodic output of the
clock chip.

## Snapshot

A snapshot holds the state of the card: the base, the registers, a transfer
in progress, the clock, the paths of the images and their sizes. **It does
not hold the contents of the disks.**

- Loading never opens an image. A disk stays inserted only when the same file
  of the same size is inserted at that moment. Otherwise the disk is
  detached and the message after loading lists it. **Reconnect Image** brings
  it back.
- A snapshot without the card (also an older one) disconnects it. Connect it
  again with **Connected** in the menu.
- **Beware of an old directory.** A snapshot brings back the memory of the
  program, not the disk. When the disk has changed since then, the program
  may hold an old directory in memory and overwrite newer data. After
  loading such a snapshot make the program read the disk again; in CP/M
  Ctrl+C is enough. The same is true for the IDE8.
- An unfinished sector write is not completed after loading, the program gets
  an error.
- When the state of the card in the snapshot is damaged, both disks are
  detached.
- The base and the paths in a snapshot do not change the INI file. When the
  snapshot has another base, the card runs on it, but your setting applies
  again after a restart.
- An older version of the emulator loads a snapshot with the card without it
  and does not warn.

## Input replay

A recording made with the card connected (see
[Replay](../replay.md)) also holds the disk images, as
long as they fit into the common limit of 64 MB. A larger image:

- **writable**: the recording does not start. Switch the disk to
  **Read-only** or use a smaller image.
- **read-only**: only its SHA-256 hash is stored and the playback needs the
  same image inserted.

The same file in both disks is recorded only when both are read-only.
Otherwise the recording does not start: the playback has a separate copy for
each disk and one would not see what the other wrote. Switch both disks to
**Read-only**, eject one of them or use a copy of the file.

Playback works on copies, your images do not change. **After it ends the
disks stay detached**, also when you stopped it or it deviated: the machine
is in the state of the replayed program and a write could damage your image.
The emulator reports it and **Reconnect Image** brings the disks back. The
same happens when the playback fails while loading the start state.

- A recording with an image stored only as a hash can therefore be played a
  second time only after you reconnect the disk.
- A recording made without the card disconnects the card when played, and
  it stays disconnected afterwards. The emulator reports it; **Connected** in
  the menu connects the card again together with its disks. A recording with
  the card connects it at the recorded base and it stays connected afterwards,
  even when the INI file says otherwise. The settings in the INI file do not
  change.

A step back cannot go before a write to a disk or before a disk change, the
history starts again there.

While a replay is recorded or played, the card and its disks cannot be
changed.

## GIDE State window

The window shows the live state of the card, its disks and its clock. It is
meant for writing a driver: it shows which byte of the word comes next, what
the disk reports and where the transfer is. Open it with **Debugger >
Storage > GIDE State** or with **GIDE State (debugger)...** in the menu of the
card. It is read-only and changes nothing on the card. It is most useful with
the emulation paused and while stepping; in a running program the values
change faster than the window is drawn.

The top line belongs to the card:

| Value | Meaning |
|-------|---------|
| Connected, Base address | connection of the card and its first port |
| Selected drive | the disk selected by the last write to the Device/Head port; the command 90h, the end of a software reset (SRST), a machine reset and a power cycle of the card select the master |
| Next byte | which half of the word the next access to the data port transfers |
| Write latch | low byte of the word: a written one waits here for the high byte, after a read it is the byte read |
| Read latch | high byte of the word read, the data port returns it as the second one; writing the low byte of a word sets it to 0FFh |
| Device Control, SRST, nIEN | last write to port base + 6 (86h by default), a machine reset and a power cycle of the card clear it; SRST 1 = the disks are held in reset |

The emulator power cycles the card when a disk is changed or ejected, when the
Read-only option or the base changes and when the card is connected again.

Below are the registers **Status** and **Error** of both disks, bit by bit.
Status is the value the program would read with the disk selected: 80h during
a reset of the disks, 00h for a missing disk, 0FFh without disks. The bits of
Error are grey until Status has ERR; the register then holds only the
diagnostic code after a reset (01h = passed). For a missing disk Error shows
the register of the other disk, which answers for it on the bus.

| Bit | Status | Error |
|-----|--------|-------|
| 7 | BSY - the disk is busy | not used |
| 6 | DRDY - accepts a command | UNC - the image cannot be read or written |
| 5 | DF, always 0 | MC, always 0 |
| 4 | DSC - the heads are in place | IDNF - the sector does not exist |
| 3 | DRQ - waits for a data transfer | MCR, always 0 |
| 2 | CORR, always 0 | ABRT - the command was rejected |
| 1 | IDX, always 0 | TK0NF, always 0 |
| 0 | ERR - the last command failed | AMNF, always 0 |

The table compares both disks:

- **State** is the state of the image: not inserted, open, temporary, image
  detached = detached to protect the image ("detached" in the card menu),
  cannot be opened.
- **Read-only** is the real protection with its reason in brackets: user = your
  option, file in use = another medium writes to the file, file system = the
  file cannot be written, set on insertion = the temporary image was inserted
  read-only.
- Below the path and the size are the current geometry and the registers as
  the program wrote them or a command changed them. **Addressing** is the LBA
  bit of the Drive / head register.
- **Last command** is the last command the disk received, also when it
  rejected it (a question mark = unknown command). The emulator does not save
  it: after loading a snapshot and after a power cycle of the card there is a
  dash, after a step back there may be one too.
- **Transfer**, **Current LBA**, **Position in sector** and **Sectors
  remaining** describe the transfer in progress: direction, sector, how many
  of the 256 words have passed and how many sectors remain, including the
  current one.

The section **Clock** shows the digits of the clock as the program would read
them now, and its control bits. An invalid digit is shown in hexadecimal. With
the card disconnected the window shows only the base and the selected images,
everything else is a dash.

A simple test: stop the program with a breakpoint after the read command (20h
written to port 8Fh) and step over the reads of port 88h. Every read switches
**Next byte**, every second one moves **Position in sector**.

## MCP

- `emu_periph_attach` and `emu_periph_detach` with `kind` `gide` connect and
  disconnect the card. Only the connection is saved to the INI file.
- `emu_media_insert` and `emu_media_eject` have the slots `gide0` (master)
  and `gide1` (slave). An image is given by its path or by its contents in
  `bytes_b64`. Such an image is temporary and over TCP it must be smaller
  than about 6 MiB; insert larger ones by path. A temporary image, with
  everything a program wrote to it, is deleted when it is ejected or
  replaced, when the card is disconnected, when a snapshot detaches it, at
  the start of an input playback and when the emulator exits.
- `emu_media_state` shows for both slots the path, `ro` (the real
  protection) and `ro_requested` (the **Read-only** option). A detached disk
  has `inserted` false and the path from the INI file; `emu_media_insert`
  with the same path connects it again. After a temporary image it is the
  path of the earlier image, or it is empty.
- `emu_settings_set` accepts the keys `GIDE/connected`, `GIDE/base`,
  `GIDE/hdd0_filepath`, `GIDE/hdd0_readonly`, `GIDE/hdd1_filepath` and
  `GIDE/hdd1_readonly`; all apply at once.

## INI keys reference

| Key | Values | Default |
|-----|--------|---------|
| `[GIDE] connected` | `0`, `1` | `0` |
| `[GIDE] base` | `0x10`, `0x20`, `0x30`, `0x40`, `0x80`, `0x90`, `0xB0`, on the MZ-700 also `0xA0` | `0x80` |
| `[GIDE] hdd0_filepath`, `hdd1_filepath` | path of the image (relative to the configuration directory) | empty |
| `[GIDE] hdd0_readonly`, `hdd1_readonly` | `0`, `1` | `0` |

## What is a model of the emulator

The documentation of the card does not say everything. These points are the
emulator's choice and may be different on a real board `[not verified]`:

- the contents of the card's auxiliary registers after power on,
- what is read when both disks are missing (0FFh) or only the master is,
- reading data while the disk offers none (0FFh),
- the year in the clock: 80 to 99 means 19xx, 00 to 79 means 20xx,
- the clock after an invalid date is written.

Disk commands are executed at once, the emulator does not imitate the delays
of a real disk. DMA, ATAPI, LBA48, the 8-bit mode of a disk and disk
interrupts are not supported.

## Sources

- Tilmann Reh: description of the card `GIDE.txt` (1995) and the equations
  of its GAL chips
- KC-Club: club sheets about the card (2001) and the magazine KC-News 1/2002
- Epson: manual of the RTC-72421
- ATA-2, draft standard X3T10/0948D, revision 4c
