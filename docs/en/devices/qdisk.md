# QuickDisk (QD) - user documentation

QuickDisk is the Sharp MZ-1F11 serial disk subsystem connected via SIO
ports 0xF4-0xF7. The mz800new emulator supports three modes:

| Mode     | Description                                                                   |
|----------|-------------------------------------------------------------------------------|
| IMAGE    | classic .MZQ image of a QD disk (typically 64 kB usable, max ~92 kB)          |
| VIRTUAL  | a directory with .MZF files, dynamically presented as QD content              |
| UNICARD  | image managed by UNICARD FW (read-only from the emulator's perspective)       |

IMAGE and UNICARD run through the abstraction over the memory driver
and file driver - the same mechanism as FDC. VIRTUAL mode has a
separate I/O path.

A medium is inserted in the menu HW & Devices > Quick Disk > QD Drive:
**Mount Image...** (IMAGE mode) or **Mount Directory...** (VIRTUAL mode)
and the **Recent** submenu with the most recently inserted images or
directories (at most 12, full path in the tooltip). Both are available
only with an empty drive. Recent offers only the items the drive accepts
in its current mode (an image file, or a directory); a file that no longer
exists is not inserted, it is removed from the history and the emulator
reports it. Right after the submenu opens, a click may end with the
message "Still checking whether the file exists. Try again in a moment"
until the emulator finds out in the background whether the files exist.

## QDF images (read only)

IMAGE mode accepts, besides an .MZQ image, also an image in the QDF format
(a .qdf file: the header `-QD format-` followed by the recording of the
disk as the drive read it, with gaps between the blocks). The Mount
Image... dialog offers both extensions; the format is recognized by the
header, not by the extension. The emulator converts a QDF image into an
MZQ image in memory and always inserts it **write protected**: the menu
shows an orange `[FS R/O]` next to Write Protected and a program that
writes to the disk gets the write-protect error. The emulator never
writes to a .qdf file. The checksums of the blocks (CRC-16) are checked
on insertion; a block with a wrong checksum is loaded too and the
emulator prints a warning on the standard error output. To write to a
disk, use an .MZQ image.

A QDF file larger than 331 848 bytes (four times the length of the
emulated disk plus the header) is not inserted; neither is a QDF image
without a single block. A new image created by typing a new name in the
Mount Image... dialog is always an .MZQ image: a new name with the .qdf
extension is refused with an error message (use .mzq).

## Quick Disk from the command line

A Quick Disk can be inserted already when the emulator starts:

```
mz1500emu --qd game.mzq
mz1500emu --qd game.qdf
mz800emu --qd mzf-directory --qd-readonly
```

`--qd <file>` inserts an `.mzq` or `.qdf` image (the format is
recognized by the header, as in the Mount Image... dialog) and switches
the drive to **MZ 1F11**; `--qd <directory>` inserts the directory as a
virtual Quick Disk (as Mount Directory...). The medium replaces the one
from the INI, also when the drive is on the Unicard boot loader (the
default with a connected Unicard, see the next section): for this run
the drive switches to MZ 1F11 or to the virtual Quick Disk and Unicard
stays connected. The path and the drive type are saved to the INI at exit
like a medium inserted from the menu (`--no-save-ini` turns saving off);
the next start with a connected Unicard switches the drive back to the
Unicard boot loader as usual.

`--qd-readonly` write-protects the Quick Disk for this run only (like
Write Protected in the menu, but without writing to the INI); it also
applies to a medium from the INI and to media inserted later. A `.qdf`
image is write-protected always.

A missing file or directory or `--qd` given twice ends the emulator with
an error before it starts. An image that cannot be opened (for example a
QDF image without a block) is an error: in `--headless` the emulator
exits with code 3, in the window the emulation stays paused and the error
goes to the error output (stderr). The options work in all binaries
(MZ-800, MZ-700, MZ-1500) and with `--mcp-pipe`. Together with
`--run-mzf <file> --run-mzf-device qd` the program started from the
command line finds the disk already in the drive.

## Quick Disk with a connected Unicard

With a connected Unicard (the default setting) the emulator switches the
Quick Disk to the Unicard boot loader (HW & Devices > Quick Disk >
**Unicard Boot Loader**) at every start and whenever Unicard is
connected. This is intended: the Unicard Manager boots from the Quick
Disk (RESET + Q). The .MZQ image saved in the INI file
(`mz1f11_std_filepath`) is then not inserted at startup, even when it was
inserted before the emulator exited; the INI file keeps its path (and
saves the drive type UNICARD on exit). Switching the Quick Disk to
**MZ 1F11** in the menu, or disconnecting Unicard, inserts the image
from the INI file, the same as a start with Unicard disconnected; with
no image in the INI file the drive stays empty. Switching back to the
Unicard boot loader keeps the saved path.

This holds for all card firmware. Only with firmware 0.37 and the ROM Disk
in the **Unicard** state (HW & Devices > ROM Disk, INI `[ROMDISK] state`,
see [romdisk.md](romdisk.md)) the card loads the manager without the Quick Disk (from the
card's RAM disk) and does not switch the Quick Disk to the loader; the
**Unicard Boot Loader** choice can be selected by hand. When the card has its own Quick Disk image in the file
`unicard/qd.cfg` (0.37, and 0.26 on the MZ-700), it goes into the drive
instead of the loader; see [unicard.md](unicard.md). On the MZ-1500 the
image from `qd.cfg` goes, with firmware 0.26, into the card's second drive
at ports 74h to 77h, and this drive (0F4h to 0F7h) does not change. After
the motor stops, the card swaps its image for the next side (`GAME_A.MZQ` ->
`GAME_B.MZQ`); see [unicard.md](unicard.md) and the choice **Auto-change
Quick Disk side** in the Unicard menu.

## Storage mode (IMAGE / UNICARD)

The choice is persisted in the INI key `mz1f11_storage_mode`.

| Mode    | What happens                                                              |
|---------|---------------------------------------------------------------------------|
| CACHED  | The entire .MZQ image is loaded into RAM (memory driver). Changes are    |
|         | kept in the RAM buffer; they are written to the file only on motor-off, |
|         | umount, emu exit or manual "Save now". Default. Low I/O overhead, risk  |
|         | of loss on crash.                                                         |
| DIRECT  | No RAM buffer; every byte goes directly to the file (file driver).      |
|         | Higher I/O overhead, but writes are persistent immediately.               |
| DISCARD | The image is loaded into RAM (memory driver); all writes end up ONLY   |
|         | in the RAM buffer. On motor-off / close / exit NOTHING is written back. |
|         | For test runs without modifying the source file. The "Save now" button  |
|         | can do a one-off force-save even in this mode.                            |

### Switching storage mode at runtime

From the UI menu "Storage mode" the mode can be switched at any time.
If unsaved changes exist (RAM dirty buffer in CACHED/DISCARD) and you
switch to another mode, a popup opens with three options:

1. **Save and switch** - flush the RAM buffer to the file and only then
   switch
2. **Switch and discard** - discard RAM changes and switch
3. **Cancel** - cancel the switch

A switch from CACHED without the popup saves the copy with changes first.
When the file cannot be written, the mode does not change and the changes
stay in memory (message). A save counts only when the whole image was
written and the file was closed without an error; a truncated write (full
disk) counts as an error and the next save writes the whole image again.

## Eject, replace and disconnect with changes that cannot be saved

Ejecting (Unmount, overlay menu F10, MCP `emu_media_eject`), inserting
another image over an inserted one (Mount Image..., Recent, overlay menu, MCP
`emu_media_insert`) and disconnecting or switching the drive (Not Connected,
MZ 1F11, Virtual - Mapped Directory, Unicard Boot Loader in the menu, MCP
`emu_periph_attach` and
`emu_periph_detach`) save the changes of the inserted image first. When
saving fails (a read-only file, a full disk, the drive refers to another
file), the action is refused and the image and its changes stay. The GUI
shows the **Unsaved changes** window with the choice **Eject without
saving**, **Replace without saving** or **Disconnect without saving**; MCP
returns the error `Unsaved changes: ...` and the argument
`discard_unsaved: true` discards the changes. The choice in the window
applies only to the image the window showed: when it is replaced in the
meantime (even by the same file inserted again), nothing is done (message).
Replacing also checks first
that an existing new file can be opened; when it cannot, the drive keeps the
current image. See README.md, section One file, one writer.

An image in CACHED mode (also Save now) is saved through a recovery copy:
first it is written completely to a new file
`<name>.rescue-YYYYMMDD-HHMMSS.mzq` next to the original (when that fails,
to the subdirectory `rescue` of the configuration directory) and only then
the original is overwritten; after success the copy is deleted. When
writing the original fails, the copy stays and the error (also in the
**Unsaved changes** window) names its path. When the emulator window is
closed, an image that cannot be saved is shown in the **Disk images not
saved** window (Retry, Save as..., Cancel quit, Quit anyway). For details
and how to recover the data from the copy see README.md, sections Saving
a floppy or Quick Disk image, Quitting with unsaved images and Recovering
data from a recovery copy.

## Read-only 3-state model

Effective R/O = `user_readonly || fs_readonly`.

| Field         | Meaning                                                                |
|---------------|------------------------------------------------------------------------|
| user_readonly | Persistent user choice. INI key `mz1f11_write_protected`. Mirrored in  |
|               | UI as the "Write Protected" checkbox.                                  |
| fs_readonly   | Runtime auto-detection: if write access to the file cannot be obtained,|
|               | it is 1. In the UI signaled by the label "[FS R/O]" below the checkbox.|
| readonly      | Effective value. When it is 1, a write through SIO fails (host sees a |
|               | write protect error).                                                  |

`fs_readonly` is recomputed on every image open. `user_readonly` is
changed only by user action via the UI checkbox or by INI on startup.
On image close, all three are cleared (mount cycle from a clean state).

Turning Write Protected on for a drive that writes saves its unsaved
changes (CACHED) first; in Direct mode it flushes the program's writes to
the file, so another writer sees them at once. When that fails, the
protection is not turned on and the changes stay in memory. Turning the protection off in Direct mode
opens the file for writing first; a locked file, or one made read-only
after inserting, keeps the protection on. A file that was read-only
already when inserted keeps protecting the disk; turning the protection
off only stores the choice.

Inserting another image over an inserted one closes and saves the
current image first, the same as Unmount.

## UNICARD lock

In UNICARD mode the card sets the protection and the storage mode by the
medium:

| Medium | Write Protected | Storage mode |
|--------|-----------------|--------------|
| Loader (`mzfloader.mzq` or the firmware's fallback loader) | yes | Cached |
| Card image from `unicard/qd.cfg` | no (only a read-only file) | Direct, the card writes to the image |
| Card image from `unicard/qd.cfg` with **Read-only SD** | no | Discard, changes in memory only |
| QDF image from `unicard/qd.cfg` | yes (the emulator cannot write QDF) | Cached, a copy in memory; Discard after **Read-only SD** is turned on at run time |

- The INI values `mz1f11_write_protected` and `mz1f11_storage_mode` are
  **not overwritten** (the user pref for IMAGE mode stays intact)
- The Write Protected + Storage mode UI controls are grayed out in
  UNICARD mode and show the actual state of the medium; their tooltip
  tells which medium the card inserted and how it handles it

## QDisk State debugger window

From the menu DBG / "QDisk State" a window can be opened with the QD
subsystem state. The window refreshes every frame; a value that changed
after at least half a second of quiet is amber for half a second. The
name of the field in the emulator code is in the tooltip of the row
name. The Esc key closes the window too.

- **Drive status**: the drive state word in hex and four cells READONLY,
  SYNC, HEAD HOME, READY (bits IMG_READONLY, IMG_SYNC, HEAD_HOME,
  IMG_READY); under the name the mode (Image / Virtual / Unicard) and
  the connection state.
- **SIO registers**: a table with the columns Channel A and Channel B
  and the rows WR0 to WR7 and RR0 to RR2, each in hex and as eight bit
  cells. Under the table Register pointer A / B (the register selected
  for the next write to the control port).
- **Drive / Storage**: File, Head position (bytes) with a position bar,
  Storage mode, Read-only (the effective protection and, in brackets,
  the reasons user / file system), Output CRC16, Image open, Handler
  type, Handler status, Buffer size, Size requested at open, Buffer
  written, Unsaved changes, Changes in RAM. The image handler rows show
  a dash when no image is open or the handler does not keep the image
  in memory.
- **Virtual mode** (VIRTUAL mode only): Virtual state, Files, Current
  file, Saved file name, MZF body size, MZF file (open / closed).

Open/close via menu DBG / "QDisk State" (toggle).

## Snapshot compatibility

The QD subsystem snapshot saves:

- chip continuity: SIO channel registers, image_position, status
- informational info: `filename`, effective `readonly`

**What is NOT saved:**
- Memory buffer content of the .MZQ image (a snapshot does not carry the
  disk content; unsaved changes stay in the drive after a snapshot load,
  see below)
- User INI settings (`storage_mode`, `user_readonly`) - INI is the
  SSOT for user pref; the snapshot is the SSOT for chip continuity
- The state of the virtual Quick Disk (which MZF file is being read); a
  snapshot saved in the middle of a read or write in virtual mode may
  therefore not continue correctly after it is loaded

**After snapshot load:** the inserted Quick Disk belongs to the emulator,
not to the state of the emulated computer. A snapshot load does not
insert, exchange or eject the disk: the drive keeps the image that was in
it before the load, with its file name, write protection, storage mode
and unsaved changes; an empty drive stays empty. The state of the SIO
chip and of the drive (head position, synchronisation) is restored from
the snapshot. Whether the emulated computer sees a disk in the drive and
whether it is write-protected follows what is really inserted, not the
snapshot. Unsaved changes are still saved to the file the image was
inserted from.

If a different Quick Disk was inserted when the snapshot was saved
(another file, an empty drive instead of a loaded one or the other way
round), the emulator reports it after the load with a line in the message
shared with the floppy disks (see fdc.md):

```
The snapshot was saved with different disks:
Quick Disk: game.mzq (now: work.mzq)
The inserted disks were kept.
```

The emulated program then continues over different content than it
expects; the head position stays as in the snapshot, so a program that
was in the middle of a read when the snapshot was saved reads the other
disk from the same place. To continue exactly where the snapshot was
taken, insert the disk named in the message and load the snapshot again.
A repeated load with the same difference does not show the message
again. The directory of a virtual Quick Disk is not stored in the
snapshot and is therefore not compared.

The drive type (image, virtual directory, Unicard) and its connection are
part of the computer state and are taken from the snapshot for the run
only; the INI keeps the user's choice. When the snapshot switches the
drive between an image (or Unicard) and a virtual directory, the inserted
medium does not belong to the new kind of drive: the emulator closes it
as on eject (unsaved changes are saved to its file) and inserts the
medium the INI holds for the new kind of drive, as on startup. Between
the image and Unicard types the inserted image stays in place.

**An image is never saved to a file other than the one it was loaded
from.** The drive has this safeguard in addition: should the file name of
the drive refer to a different file than the one the drive loaded its
image from, the emulator does not write the in-memory copy to the file
(Save now, motor off, eject, exit, "Save and switch") and reports "The
Quick Disk was not saved: the drive now refers to a different image file
than the one it was loaded from. Re-insert the image to continue." The
unsaved changes then remain in memory only: the emulator refuses ejecting
and replacing the image with the **Unsaved changes** window (see above),
and when the emulator window is closed, the **Disk images not saved**
window offers to save them to another file (**Save as...**). This does not happen after
an ordinary snapshot load. It can happen after playing an older input
replay that carries no media list, and after going back in time while an
input replay is being recorded: there the emulator gives the drive the
file name from the snapshot so that the playback matches the recording.

## Known limitations

- **VIRTUAL has no storage_mode** - its I/O path is always directly to
  the file per .MZF (no RAM cache). The Storage mode UI control is
  irrelevant in VIRTUAL mode.
- **No per-drive structure** - QD is physically a single drive; a
  second disk cannot be mounted (unlike FDC, which has two drive slots
  A/B).
- **Memory buffer of .MZQ is not persisted in the snapshot** - see
  above.
- **The state of the virtual Quick Disk is not stored in the snapshot** -
  see above.

## INI keys reference

| Key                           | Type    | Default  | Meaning                             |
|-------------------------------|---------|----------|-------------------------------------|
| `mz1f11_connected`            | BOOL    | 0        | QD subsystem enabled                |
| `mz1f11_type`                 | INT     | 0        | 0=IMAGE, 1=VIRTUAL, 2=UNICARD       |
| `mz1f11_std_filepath`         | TEXT    | ""       | Path to the .MZQ image              |
| `mz1f11_virt_dirpath`         | TEXT    | ""       | Path to the directory with .MZF files |
| `mz1f11_write_protected`      | BOOL    | 0        | user_readonly                       |
| `mz1f11_storage_mode`         | TEXT    | "cached" | "cached" / "direct" / "discard"     |
