# IDE8 - user documentation

The IDE8 is a controller of two IDE hard disks on ports 78h to 7Fh. Menu
**HW & Devices > IDE8**, INI section `[IDE8]`, slot `ide8` (Master) in MCP.
With no disk connected the controller is not on the bus.

## Disk images

| Menu item | What it does |
|-----------|--------------|
| **IDE8 Master**, **IDE8 Slave** | connects the disk with the last chosen image, or disconnects it |
| **Set HDD0 Image...**, **Set HDD1 Image...** | chooses an image and connects it (only for a disconnected disk) |

An image is a plain sequence of 512-byte sectors. The default files are
`hdd0-mz800.img` and `hdd1-mz800.img` (after the computer) in the
configuration directory. Writes of the program go straight to the file, so work
on a copy of an image you want to keep.

- **A new image** is created when you connect the disk yourself or choose a
  file that does not exist. It is empty and grows as the program writes. Reading
  past the end of the image returns zeros and does not enlarge the file.
- **A missing image** is not created at the start of the emulator nor after the
  playback of an input recording: the disk stays disconnected, the emulator
  reports it and your choice in the INI file stays.
- A disk with a small image has 1,024,000 sectors (500 MB), the program cannot
  reach further. A larger image is accessible as a whole.

## Write protection

An image is opened read-only when another medium already writes to the file (see
README.md, section One file, one writer) or when the host does not allow
writing. The menu then shows **(read-only: file in use)** or **(read-only: file
not writable)** next to the name, and the IDE8 State window shows the same. A
write of the program ends with an error (status 61h). The protection lasts until
the disk is disconnected.

After an input replay ends the disk is protected until you reset the machine,
the menu shows **(read-only: after input replay)**. **Allow Writing to HDD0** or
**Allow Writing to HDD1**, which then appears in the menu, ends the protection
earlier (see [replay.md](../replay.md), section Media).

## Addressing

Register 7Eh selects the disk and the way of addressing: CHS (sectors from 1) or
LBA (sectors from 0). A sector count of 0 means 256. An address outside the disk
and a disconnected disk end with an error and no sector changes.

**An image filled in LBA mode by version 2.0.8 or older:** these versions read
and wrote one sector off in LBA, sector *n* is at position *n* - 1 in such an
image. A program that addresses the disk in LBA does not find its data after the
change. To repair the image put 512 zero bytes in front of it:

```bash
head -c 512 /dev/zero | cat - old.img > new.img
```

These versions stored a write to sector 0 in LBA somewhere else and overwrote
another sector. Inserting 512 bytes does not bring back what that sector held.

Images filled in CHS mode are not affected. Work on a copy.

## Snapshot and input recording

A snapshot holds the state of the controller and the paths of the images, **not
the contents of the disks**. A disk stays connected only when it was connected
in the snapshot and holds the same file at that moment. Otherwise it is disconnected and the message after
loading lists it; an unfinished write of the program would otherwise end up in
another image. Your choice in the INI file does not change, connect the disk
again in the menu.

An input recording also holds the disk images, as long as all the media fit into
64 MB. A larger image is stored only as a hash and the emulator reports it when
the recording starts: the playback needs the image exactly as it was at the
beginning. Once the program writes to it during the recording it is too late, so
copy the file right away. See [replay.md](../replay.md), section Media.
