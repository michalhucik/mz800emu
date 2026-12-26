# Unicard - user documentation

Unicard is an expansion card with an SD card: a program on the MZ works with
it through ports 50h and 51h (files, directories, the clock), and the card
can insert floppy, RAM disk and Quick Disk images from its SD card into the
computer. The emulator replaces the SD card with a directory on the host's
disk.

## Firmware

The emulator has a separate emulation for each firmware version. It
emulates the released versions as they behave on the real card, including
their bugs; what differs from the real card is in the section
[Differences from the real card](#differences-from-the-real-card).

| Firmware | Machine | Manager on the SD card | Loading the manager |
|----------|---------|------------------------|---------------------|
| uc1 (rev.60) | MZ-800 (default) | V2.4 | from the Quick Disk (RESET and Q) |
| uc3 (v0.37) | MZ-800 | V2.11b | from the Quick Disk (RESET and Q); with the ROM Disk in the **Unicard** state the card's loader after a reset, as on the real card |
| uc3 (v0.26) | MZ-700, MZ-1500 | V2.11b | from the Quick Disk (RESET and Q) |

The firmware is selected in the menu **HW & Devices > Unicard > Firmware:
...** (the MZ-700 and MZ-1500 have only one, so the choice is not there).
Switching disconnects and reconnects the card. In the INI the choice is in
the section `[UNICARD]`, key `firmware` (`uc1-rev60`, `uc3-0.37`,
`uc3-0.26`). An older INI with the key `fw_version` (0 = uc1, 1 = uc3) still
loads; on the MZ-800 `fw_version = 1` means firmware 0.37.

Firmware uc1 behaves differently from version 2.0.7 in three points: the
MOUNT command with a unit number over 7 ends with an error (before, the card
waited for further parameters), the free space reserve (section SD card)
lowers the free space reported by the GETFREE command and ends writing to a
nearly full disk earlier, and an image that the MOUNT command inserts into an
FDD drive does not change the drive's settings and disconnecting the card
gives the drive back the user's image (as with 0.37 and 0.26, see below;
with Read-only SD the program's writes stay only in memory).
`sd_min_free_mb = 0` gives the 2.0.7 behaviour of the reserve.

Up to and including version 2.0.8, firmware uc1 did not know the commands
RTCSETD (60h) and RTCSETT (61h); now they set the card's date and time, which
RTCGETD and RTCGETT then return. Only an offset against the host's clock
changes; it lasts until the emulator exits and is saved in the snapshot. The
card does not check the values and just adds them up: 31 February 2021 is
3 March 2021, 25 hours is 1 o'clock of the next day. Month 0 or above 13 has
no defined result on the card, the emulator leaves the clock unchanged. The
uc1 command CHDIR with a path to a file now ends with an error (accepted up
to version 2.0.8).

## SD card

The SD card is a directory, by default `SD-mz800`, `SD-mz700` or
`SD-mz1500` next to the emulator's configuration (**Set SD Root
Directory...**, INI `sd_root`). **Read-only SD** protects the files on
the SD card: commands that write then return a write protection error. The
card's units (Quick Disk, FDD drives, RAM disk, see below) keep working: they
get the image as writable, as on the real card, but the program's writes stay
only in the emulator's memory and never reach the files on the SD card.
Changing the Quick Disk side works. Turning the option on applies at once,
also to images the card inserted before: nothing is written to them from then
on. After turning the option off, images are written again only after they are
inserted again (MOUNT, MZ reset, side change, connecting the card again).
The protection is checked when a file is opened (as FatFs does on the card):
a file the program opened for writing before the option was turned on, a COPY
in progress and a cloud download carry on until the file is closed. A file the
card had open and a snapshot or a step back restores opens read-only while the
option is on. Changing the storage mode or the write protection of an FDD
drive holding a card image in the menu reads the image from the file again
(the program's writes in memory are dropped), but Read-only SD still protects
it. It also still protects it after a replay of recorded inputs ends.
**Save and switch** (switching a drive in discard mode to another storage
mode) does not write a card image held with Read-only SD to the SD card: the
emulator refuses it with a message, also after the option is turned off.

The emulator installs the manager and the loader of the selected firmware
into the directory `unicard/` on the SD card. When the card connects, it
checks whether the installation belongs to the selected firmware (**Check
runtime version on connect**); if not, it offers **Reinitialize** (overwrites
the manager's files and connects the card), **Continue** (connects the card
with the installation as it is) or **Cancel** (the card stays
disconnected). **Reinitialize Runtime...** restores the installation by
hand. Firmware 0.37 also accepts another manager if `unicard/mzfloader.cfg`
points to it; the loader `unicard/mzfloader.mzq` may be missing, but the
check does not accept the loader of another firmware (an SD card prepared
for uc1 or 0.26), because the Quick Disk would load it.

With firmware uc3 (0.37 and 0.26) a program sees the file names as it would
see them on a card with FAT: long names of up to 32 characters in the CP852
encoding, short 8.3 names and `~1` aliases. A file whose name FAT cannot
have is not visible to the card. A file whose long name contains a
character outside CP852 (for example `Ж.txt`) is seen by a program only
under its 8.3 alias (`_~1.TXT`) and opened only through it, as on the card;
on the card the alias was made by the computer that wrote the file.
A directory listing has the directories
first, then the files by name.

The **free space reserve** (`[UNICARD] sd_min_free_mb`, MiB, default 1024,
0 = off) protects the computer's disk from being filled by a program on the
MZ. It applies to all firmware:

- a write that would grow a file into the reserve is cut short as on a full
  card (only what fits is written); a write past the current end of the file
  also counts the gap before it, and when not even the gap fits, nothing is
  written;
- uc3 (0.37, 0.26): seeking past the end of a file open for writing extends
  the file at once (the disk space is taken), at most up to the reserve; the
  pointer stops there;
- uc1: growing a file by changing its length into the reserve is refused as
  a whole (the file stays as it was).

Overwriting inside a file, truncating and deleting keep working. The free
space reported to the card (GETFREE) is the space available to the emulator
(on Windows including the user's quotas) minus the reserve. When the emulator
cannot find out the free space, a write with the reserve on ends with a disk
error.

What the reserve guarantees: the emulator measures the free space once per at
most 256 KiB of file growth, so space other programs take in the meantime can
shrink the reserve by at most that much. On Windows and Linux seeking past the
end of a file really takes the space; on other systems the file may stay
sparse and take the space only when data is written.

## Loading the manager

**All firmware (default):** with the card connected the Quick Disk is
switched to the Unicard loader (see [qdisk.md](qdisk.md)) and the Q key after
a reset loads the manager (with an FDC controller connected the IPL first
tries the floppy, "Make ready FD", and you press Q in its menu). Without an
FDC controller and without the MZ-1R18 RAM disk the IPL ROM reads the Quick
Disk right after a reset and the manager loads without a key. With 0.37
the Quick Disk loader (the file `unicard/mzfloader.mzq`) contains the same
short loader the real card presents as a RAM disk (`UC3SROM037`): it reads
`unicard/mzfloader.cfg` and loads the program it points to.

**0.37 like the real card:** the real card with firmware 0.37 loads the
manager by itself after a reset: it presents itself as a RAM disk with a
short loader and the IPL ROM starts it without a key. The emulator does not
do this by default (a deliberate difference): the card only sets up media
and does not touch the emulator's devices unless the user chooses so. With
the card the IPL then behaves after a reset as without it (with the default
MZ-1R18 RAM disk without valid contents it prints `SRAM: check sum error`
and offers the Quick Disk, cassette and monitor) and a program from another
medium loads as without the card. Two separate options turn on the real
card's behaviour:

- **HW & Devices > ROM Disk > Unicard** (INI `[ROMDISK] state = UNICARD`,
  see [romdisk.md](romdisk.md)): the card serves its loader on ports 0F8h,
  0F9h (and 0A8h, 0A9h). Only in this state does the card touch these ports.
  Loading applies at the next MZ reset (or when the card connects) and only
  with firmware 0.37.
- **HW & Devices > Unicard > Hide empty floppy drive A from IPL** (INI
  `[UNICARD] fdc_hide_empty = 1`): the IPL ROM does not see the floppy unit
  when drive A of the controller the card manages (**Managed FDC**) is empty
  or when the file `unicard/fd0disabled.cfg` is on the SD card. The real card
  sends the IPL to the RAM disk this way. Without the option the card does
  not touch the emulator's FDC controller and the IPL shows Floppy as without
  the card. The option applies from the next MZ reset, only with firmware
  0.37 (greyed out with the others) and does not depend on the ROM Disk.

For the IPL to load the manager from the ROM disk by itself, it must not
find a floppy controller: switch both options on and leave drive A empty, or
disconnect the FDC controller. Otherwise the IPL tries the floppy first and
stops in its menu. With the ROM Disk in the Unicard state also:

- the card presents itself as a RAM disk only when the MZ-1R18 RAM disk is
  connected (the default setting); without it the manager does not load
  after a reset and the monitor command `EB` loads it;
- the Quick Disk stays an MZ-1F11 drive as set; the Unicard loader can be
  chosen in it by hand (**Unicard Boot Loader** in the Quick Disk menu);
- the card's Quick Disk image (`qd.cfg`) takes the drive over, the Quick Disk
  settings in the INI do not change.

An older INI with the option **Load manager after reset (SROM)** (`[UNICARD]
boot_srom = 1`) is converted at start to the ROM Disk in the Unicard state
and hiding drive A is switched on too, so the card boots as before. Both
options are in snapshots and input recordings; they cannot be changed while
recording or playing back. Snapshots and recordings from older versions run
as when they were made: with firmware 0.37 they always get hiding drive A
(older versions always did it, regardless of the option) and with `boot_srom`
on (in versions before that option always) also the ROM Disk Unicard.

## Card units (0.37 and 0.26)

Firmware 0.37 and 0.26 insert, when the card connects, the images named in
the files `unicard/*.cfg` on the SD card, and a program can change them with
the MOUNT command. The emulator inserts them into its own devices:

| Unit | File | Emulator device |
|------|------|-----------------|
| 0 to 3 | `fd0.cfg` to `fd3.cfg` | the drives of the FDC controller the card manages (**Managed FDC**, default FDC0) |
| 4 | `ramdisc.cfg` | the MZ-1R18 RAM disk (an image of at least 64 KB; on the MZ-1500 port 0A9h selects the bank) |
| 5 | `qd.cfg` | the Quick Disk (0.37, and 0.26 on the MZ-700); on the MZ-1500 a second Quick Disk drive at ports 74h to 77h beside the built-in one; the card's image is inserted again after every reset |
| 6, 7 | `emm.cfg`, `sasi.cfg` | the emulator has none; MOUNT only writes the cfg file and reports whether the image exists |

The Quick Disk image in `qd.cfg` can be MZQ or QDF (in both drives, on
the MZ-1500 also in the second one). The firmware of the real card does
not know the QDF format; a QDF image is an **emulator extension**. The
card handles it like an MZQ (writes go straight to the image on the SD
card), the emulator reads and writes it as a track, see
[qdisk.md](qdisk.md), section MZQ and QDF images.

Where the card has no image, the device stays as the user set it. The card's
images do not change the settings in the INI. The second Quick Disk drive on
the MZ-1500 belongs to the card only: without an image or without the card
nothing answers at ports 74h to 77h, and the built-in drive (0F4h to 0F7h)
does not change. Writes go straight into the image on the SD card. The second
drive has no menu and no window. Disconnecting the card gives
the devices back the images from the settings (the card's RAM disk is
written to the SD card first). When the card's RAM disk cannot be written
(the image file is temporarily unavailable), the card is disconnected at
once, but its RAM disk stays attached until the changes are written; right
after that the RAM disk from the settings comes back.

A drive into which the card inserted an image (or which it emptied) is held
by the card in the FDC controller where that happened. Changing **Managed
FDC** while the card is connected does not move it: the card gives it back
when it is disconnected or when a MOUNT command inserts an image into the
new controller. **Read-only SD** and disconnecting the card act on the drives
the card actually holds. When you insert or eject a disk in such a drive
yourself (menu, shortcut, MCP), the drive is yours from then on:
disconnecting the card does not change it and Read-only SD does not apply
to it. This holds also when you insert the same file the card inserted.
The card takes it again only with the next MOUNT or when the card is
connected again. When a MOUNT ends with an error (the file is missing on
the card) or the card image cannot be opened (the file is not a valid disk),
you get the drive back with your image. When your image is missing or cannot
be opened at that moment, the drive stays empty and the INI setting does not
change. When a replay of recorded inputs ends, the drive gets back the image
it held before, together with its owner.

You can also switch a Quick Disk taken by the card in the Quick Disk menu
(for example to the MZ-1F11 with your own image). Your choice then stays
until the card is next connected or disconnected: an MZ reset, a side
change and MOUNT 5 do not take the drive back (MOUNT 5 writes `qd.cfg` and
reports an error; the card inserts the new image only the next time it is
connected). Disconnecting the card gives the
Quick Disk back the state it had before the card was connected: a
disconnected drive stays disconnected, a virtual one virtual, otherwise the
MZ-1F11 with the image from the settings. The INI always keeps your Quick
Disk choice. The same holds when a loaded snapshot gives the drive to the
card, also to a card that was already connected but did not hold the Quick
Disk: disconnecting the card gives the drive the state from before the load.

The card does not close an image with unsaved changes that cannot be saved
(a read-only file, a full disk; see README.md, section Unsaved changes).
Connecting a card that takes over the Quick Disk first saves the changes of
your Quick Disk image; disconnecting the card and changing its firmware or
SD root first save the changes of the floppy images the card holds. When
that fails, the action is refused, the card stays as it was and the Unsaved
changes window offers **Change without saving** (**Disconnect without
saving** when disconnecting); MCP `emu_periph_attach` and
`emu_periph_detach` with `kind: "unicard"` return the error `Unsaved
changes: ...` and with `discard_unsaved: true` discard the changes. Only
the changes of a medium the action really closes are discarded: when the
card does not connect again after a firmware or SD root change (runtime
file check), a Quick Disk left in the drive keeps its changes. The
card's Quick Disk image (`qd.cfg`) does not take over a drive with such
changes (it stays yours, the console has a line about it). This also holds
when connecting a card that loads the manager from the ROM Disk and
inserts the `qd.cfg` image only after it is switched on: the card connects
(the action is done, no Unsaved changes window), the emulator reports it
in a message and the card inserts its image at the next MZ reset once the
changes of your disk can be saved (or you eject it). The MOUNT
command into a card drive whose image has such changes ends with an error.

When you change the MZ-1R18 in the **Memory Disk** menu (size, type,
disconnect) while the card's RAM disk is attached, the emulator first writes
the card's RAM disk to the SD card and then uses your settings with your
backup file; the card's data never get into it. When the card's RAM disk
cannot be written, nothing changes.

When the image of the card's RAM disk is the same file as the backup of the
MZ-1R18 or a Pezik, a Quick Disk or a floppy image (also through a different
path or a hard link), only one medium writes to it (section One file, one
writer in README.md). The MOUNT 4 command of an image another medium already
writes to ends with an error (as for an image that cannot be opened) and the
RAM disk in use stays; with Read-only SD the card attaches the image, because
it does not write to it. When the emulator starts and when it loads a
snapshot, the card attaches the image and the MZ-1R18 or Pezik yields (its
backup file is not written); towards a Quick Disk or a floppy drive the card
yields (the changes of the card's RAM disk stay in memory until the card
attaches the image again). The emulator refuses changing the MZ-1R18 backup
to the image attached by the card with a message. The menu HW & Devices >
Unicard shows a refused image and a yielded RAM disk of the card below the
connection item (with the image path in the tooltip).

The card changes the sides of a Quick Disk image by itself (0.37 and 0.26):
after the motor of the card's Quick Disk stops and `QD_CHANGE` seconds pass,
it opens the next side of the image. In the image path from `qd.cfg` (or from
the MOUNT 5 command) it finds the first dot (even one in a directory); if the
character two places before it is `_` or `-`, it increases the character just
before the dot by one (`GAME_A.MZQ` -> `GAME_B.MZQ`, `GAME-1.MZQ` ->
`GAME-2.MZQ`). When the next file is not on the SD card, it opens the same one
again; it never goes back to the first side. Turning the motor on before the
time is up cancels the change, and an MZ reset inserts the image from
`qd.cfg` again. `QD_CHANGE` is read from `unicard/unicard.cfg` (section
`[MZ]` or the lines before the first section, e.g. `QD_CHANGE = 5`) when the
card connects; the default, and the value for 0 or less, is 3. Firmware 0.26
does not read the last line of the file when it has no line end. The time
follows the emulation (MZ frames), so recording and replaying the input and a
snapshot in the middle of the wait behave the same. This applies only to the
card's image, not to the Unicard boot loader or a user image. **Auto-change
Quick Disk side** (INI `qd_auto_change`, on by default) turns the change off:
the image then stays even when the card would change it. The choice is in the
snapshot; it cannot be changed while input is being recorded or replayed.

When the card opens neither the next file nor the current one during a change
(deleted, or with the read-only attribute), it stays without a file like the
real card: the drive still belongs to the card, but reads return the same
512 B page of the old image over and over (the page the program read last),
and writes are not stored anywhere. On the MZ-800 and the MZ-700 the Quick
Disk window shows the name `[unicard:no-medium]`. The next motor stop tries
the change again; an MZ reset or MOUNT 5 inserts the image from `qd.cfg`
again.

Changes in the RAM disk go to the SD card as on the real card:

- **0.37:** changed blocks of 512 B after 1 s without a write, all of them at
  once on an MZ reset.
- **0.26:** a changed page of 512 B when another page is accessed and after
  1 s without a write; a reset does not write it.

The card command MOUNT 4 first writes the changes of the current image, so
mounting the same image again loses nothing. With 0.26 the emulator differs
from the card firmware here, which does not write the changed page on
MOUNT 4.

When a write to the SD card fails (for example, the image file is
temporarily unavailable), the changes stay in memory and the emulator tries
again after another second. An image that cannot be saved is not swapped
(MOUNT 4 ends without the new image, the current one stays with its
changes), and when the card is disconnected it is detached only after a
successful write, so the changes are not lost.

## Network (0.37 and 0.26)

Firmware 0.37 and 0.26 have a network port and the emulator connects it to
the network of the computer: TCP connections that a program on the MZ opens
are opened by the emulator as ordinary connections of the computer, and
names are resolved the same way as for other programs of the computer.
Servers therefore see the address of the computer. Firmware uc1 has no
network.

The **network cable** is plugged in by default. It can be unplugged in the
menu **HW & Devices > Unicard > Network > Network cable connected** (the
submenu is greyed out with uc1), in the INI (`[UNICARD] net_cable = 0`) or over MCP (`emu_settings_set`
with the key `UNICARD/net_cable` and the value `false`). The card notices
the change at its next link check (within 1 s). Without the cable the card
sends nothing and receives nothing. Connections opened before unplugging
stay as on the real card: data the program sends meanwhile are repeated by
the card and leave after plugging in; when they cannot be delivered even
after the twelfth repetition, the card drops the connection. An idle
connection stays.

**The time limits of the card run in emulated time.** The card with
firmware 0.37 waits for data from the cloud server for 10 s at most and
for the reply of the relay for 15 s at most; both are counted in the time
of the emulated computer, not by the clock of your computer. With the
emulation speed above 100 % a real server therefore has proportionally
less time to answer: in MAX SPEED mode only a fraction of a second may be
left of the 10 s, and the request then ends with an error even though the
network is fine. Run programs that use the network at normal speed.

What the card sends into the network on its own and on the program's
request:

| Firmware | When | What |
|----------|------|------|
| 0.37 | 2 s after joining the network, then every 60 s | cloud check: resolves the name `CLOUDHOST` (default `api.mzpico.com`) and sends an HTTP request `GET /list?path=/` to port 80; the result is the item `CLOUD` of the card's status overview (GETCONFIG STATUS) |
| 0.37 | only with `TIMEZONE` in `unicard/network.cfg`, from joining the network until the clock is set | resolves the name `NTP_SERVER` (default `pool.ntp.org`); the emulator sends no query to the time server (see [differences](#differences-from-the-real-card)) |
| 0.37 | only when the program uses the NET commands | a connection to the relay (`NETRELAY`, default `api.mzpico.com:80`, or `NETRELAYADDR`) |
| 0.37, 0.26 | only when the program uses TCP, DNS or the `cloud:` volume (0.37) | the connections and queries the program asks for |

Firmware 0.26 sends nothing into the network on its own. The DHCP server
(0.37 with `DHCP=1` in `unicard/network.cfg`) is replaced by a virtual
server of the emulator, nothing goes into the network. The card reads the
network settings from `unicard/network.cfg` (with 0.26 also from the section
`[NETWORK]` of `unicard/unicard.cfg`) at power on, even without the cable;
with 0.26 TCPSTATUS therefore shows `TCPADDR` and `TCPPORT` right after
power on.

### Where the card may connect

What a program on the MZ may reach is set by the user in the menu
**HW & Devices > Unicard > Network** (greyed out with uc1), in the INI or
over MCP. A program on the MZ cannot change the rules. The default setting
lets through only web servers on the internet.

**Profile** (`[UNICARD] net_profile`):

| Profile | Menu | Allowed targets without own rules |
|---------|------|-----------------------------------|
| `internet` (default) | Internet (web ports) | public internet addresses, TCP ports 80 and 443 |
| `internet_lan` | Internet and local network | in addition the private networks 10.0.0.0/8, 172.16.0.0/12 and 192.168.0.0/16, ports 80 and 443 |
| `custom` | Custom rules only | only the targets in `net_allow` |
| `loopback` | This computer only | only 127.0.0.0/8 (servers on this computer), all ports; names are not resolved |
| `all` | Everything | all addresses and ports except the fixed bans and `net_deny` |
| `off` | Off | no connection and no name lookup; the cable still decides what the firmware sees on the network port |

A "public address" is an address outside all ranges in the tables below.
With the `internet` profile firmware 0.37 reaches the MZPico cloud (port 80)
and the relay with the default `NETRELAY`.

**Own rules** (`net_allow`, `net_deny`; in the menu **Advanced rules...**):
items separated by commas in the form `target:port`. The target is an IPv4
address, a network with a prefix (`192.168.1.0/24`, prefix 0 to 32, the bits
after the prefix zero) or `public` (public addresses as with the `internet`
profile). The port is a number 1 to 65535, a range (`6500-6510`) or `*`.
DNS names are not allowed in rules. Example:
`net_allow = 192.168.1.50:6502, public:23`. `net_allow` allows targets in
addition to the profile, `net_deny` forbids and wins over everything that is
allowed. A list has at most 64 items.

An invalid rule in the INI switches the network off at start (like the
profile `off`); the emulator reports the key and the item on the console and
in red in the menu **Network**. An invalid value from the dialog or from MCP
is refused as a whole and the previous rules stay in effect; the dialog does
not enable OK until the rules are valid.

**Order:** an unplugged cable or the profile `off` = blocked; offline mode
(see below) lets through only 127.0.0.0/8; then the fixed bans, `net_deny`,
`net_allow` and finally the profile. No rule and not even the profile `all`
opens the fixed bans:

| Target | Why | Source |
|--------|-----|--------|
| 0.0.0.0/8 | "this network", not a target | RFC 791 |
| 224.0.0.0/4 | multicast | RFC 1112 |
| 240.0.0.0/4 including 255.255.255.255 | reserved, broadcast | RFC 1112 section 4, RFC 919 |
| 192.0.2.0/24, 198.51.100.0/24, 203.0.113.0/24 | documentation networks | RFC 5737 |
| 169.254.169.254, 169.254.170.2 | cloud metadata services (AWS EC2, AWS ECS) | [AWS IMDS](https://docs.aws.amazon.com/AWSEC2/latest/UserGuide/instancedata-data-retrieval.html), [AWS ECS](https://docs.aws.amazon.com/sdkref/latest/guide/feature-container-credentials.html) |
| 100.100.100.200 | Alibaba Cloud metadata service | [Alibaba Cloud](https://www.alibabacloud.com/help/en/ecs/user-guide/view-instance-metadata/) |
| 168.63.129.16 | Azure platform services | [Azure](https://learn.microsoft.com/en-us/azure/virtual-network/what-is-ip-address-168-63-129-16) |
| port 0, the port of the emulator's MCP server | on every address | - |

Ranges that only a `net_allow` rule or the profile `all` opens (the profile
`loopback` opens 127.0.0.0/8, `internet_lan` the private networks):

| Range | What it is | Source |
|-------|------------|--------|
| 127.0.0.0/8 | this computer | RFC 1122 |
| 10.0.0.0/8, 172.16.0.0/12, 192.168.0.0/16 | private networks | RFC 1918 |
| 100.64.0.0/10 | shared address space of providers | RFC 6598 |
| 169.254.0.0/16 | link-local addresses | RFC 3927 |
| 198.18.0.0/15 | network benchmarking | RFC 2544 |

Ranges according to the IANA
[IPv4 Special-Purpose Address Registry](https://www.iana.org/assignments/iana-ipv4-special-registry/iana-ipv4-special-registry.xhtml)
and the [IPv4 Multicast Address Space Registry](https://www.iana.org/assignments/multicast-addresses/multicast-addresses.xhtml).

Limitation: the emulator does not find out the addresses of the computer's
own network interfaces. The profile `internet` therefore lets through a
connection to the public address of this computer (port 80 or 443) and
`internet_lan` to its address in the local network; a `net_deny` rule can
forbid them.

**Names:** a successful name lookup does not allow a connection, the address
from it goes through the same check. The system name resolution is used only
with the profiles `internet`, `internet_lan`, `custom` and `all`; with
`internet` and `internet_lan` the emulator does not look up names without a
dot nor names in `.local` (the card gets "name not found").

**Limits** for the whole run of the emulator (chosen values): at most 60 new
TCP connections per minute with a burst of 8, at most 30 system name lookups
per minute with a burst of 4; failed attempts count too, neither an MZ reset
nor a snapshot restores them.

**What the program and the user see:** a blocked connection ends as if the
server did not answer (the card lets the connecting time out), a blocked
lookup as a failed DNS query. The emulator reports a block on the console
(the first attempt for each target, a summary of repetitions on a rule
change and at the end) and the menu **Network** shows the last blocked
target with the reason and the number of blocks since start. A rule change
takes effect at once: open connections the rules no longer allow end
without sending pending data (for the program like a server failure) and
pending name lookups fail.

INI options, section `[UNICARD]`:

| Key | Default | Meaning |
|-----|---------|---------|
| `net_cable` | 1 | the network cable is plugged in |
| `net_profile` | `internet` | the profile (see above) |
| `net_allow` | empty | targets allowed in addition to the profile |
| `net_deny` | empty | denied targets, they win |
| `net_allow_loopback` | 0 | only for older INI files: 1 is converted at start to `127.0.0.0/8:*` at the end of `net_allow` and the key is reset to 0 (saved with the INI) |
| `net_dhcp_ip` | 192.168.1.100 | the address the virtual DHCP server gives to card 0.37; 0.0.0.0 = there is no DHCP server in the network (after five attempts the card uses the static address from `network.cfg`) |
| `net_dhcp_netmask` | 255.255.255.0 | netmask from DHCP |
| `net_dhcp_gateway` | 192.168.1.1 | gateway from DHCP |
| `net_dhcp_dns` | 192.168.1.1 | first DNS server from DHCP |
| `net_dhcp_dns2` | 0.0.0.0 | second DNS server from DHCP (0.0.0.0 = none) |

Only the program on the MZ sees the addresses from DHCP; connections always
go through the network of the computer. An invalid address in the INI is
replaced by the default one at start (with a warning).

**Offline mode** for scripts and tests: with the environment variable
`MZ800EMU_UNICARD_NET=offline` the emulator uses neither the network nor
the name resolution of the computer. It knows names only from the variable
`MZ800EMU_UNICARD_NET_HOSTS` in the form `name=a.b.c.d[,name=a.b.c.d...]`
(the card does not find other names) and connects only to this computer
(127.0.0.0/8), and only when the rules let it through
(`net_allow = 127.0.0.0/8:*` or the profile `loopback`). The cloud check of
0.37 then ends with `FAIL`. All tests of the emulator run in offline mode
and with the rate limits off (`MZ800EMU_UNICARD_NET_RATE=off`). Names from
`MZ800EMU_UNICARD_NET_HOSTS` also work without offline mode (they are
resolved without a query into the network).

## Snapshots, step back and input recording

Snapshots and step back save the state of the card (a command in progress,
an open file and the position in it, a directory listing, the working
directory, with uc3 also the card units, with 0.37 also the state of the
loader). The content of the SD card is not part of a snapshot; a write to
the SD card ends the step-back history. The machine fingerprint (`emu_machine_hash`)
has its own part `unicard` for the card.

A file, directory or Quick Disk image from a snapshot is opened only when it
really lies in the root of the SD card: after resolving all links the
emulator checks that the root of the SD card is one of its parent
directories (by the identity of the directories in the file system, not by
the text of the path). A symbolic link or a directory junction inside the SD
card that leads outside it is not opened by a snapshot; a link with its
target inside the SD card works. When the emulator cannot check this, it does
not open the file. It does not guard against another program changing the
directories on the computer's disk exactly between the check and the
opening.

A snapshot carries unsaved changes of the card RAM disk (with the **Include
RAM disk content** option) only for the same image. When a different image is
attached at load time (another SD card or another file), it stays
unchanged, including the file length.

A snapshot that connects the card (the card was not connected before the
load) takes the Quick Disk over like connecting it from the menu:
disconnecting the card then gives the Quick Disk back the state it had
before the load (disconnected, virtual, MZ-1F11) and the INI keeps your
choice. A snapshot with Pezik 0E8h over the card's RAM disk: the card's RAM
disk is written to the SD card and gives the ports up; when it cannot be
written, it stays and Pezik 0E8h is not connected (README.md, section Memory
Disk MZ-1R18 and snapshots).

Network: snapshots and step back carry the network state of the card, not
the connections of the computer. After loading a snapshot the connections
fail as if the server went down. An input recording stores everything the
network delivered to the card (also unplugging and plugging in the cable
while recording), and the playback does not use the network: the server
gets nothing and the cable cannot be changed during the playback. The time
card 0.37 gets over NTP is the time of the recording, both when recording
and when playing back. Neither the network nor the cable cuts the step-back
history: in the past the card gets the data from the history and the
connections of the computer wait; when the emulation reaches the point
where the step back started, the connections go on. Going on from an
earlier point (a change in the past, also unplugging or plugging in the
cable) drops the history after that point and is a network outage for the
card.

A reset the card causes (the BOOT command, GDGSYNC) is not written into an
input recording: on playback the same instruction of the program causes it.
Codes put into the RKEY key queue with `emu_unicard_rkey` are an input: a
recording stores them and the playback puts them in at the same frame. The
queue is part of a snapshot.

## MCP

`emu_periph_attach(kind="unicard")` and `emu_periph_detach(kind="unicard")`
connect and disconnect the card like the menu item **Unicard Connected**;
the answer carries the firmware identifier in `type`. MCP does not select
the firmware.

`emu_unicard_rkey(codes=[...], clear=false)` fills the remote key queue of
firmware 0.37 (the RKEY command 9Ch): a program on the MZ that asks the card
for keys reads one code per RKEY command (write 9Ch to port 50h, read port
51h, an empty queue gives 00h). On the real card the queue is filled by the
`KEY` command of the card's shell (serial line, telnet); the tool does the
same: the queue holds 64 codes, codes that do not fit are not taken (`added`
is less than `requested`), `clear` empties the queue first (`KEY CLR`),
without codes and without `clear` the tool only returns the queue state
(`queued`); such a call is a read, an input recording does not store it and
it does not change the machine. A reset of the MZ empties the queue. The queue does not affect the MZ keyboard:
programs that read only the keyboard (games) do not see the codes. The
program chooses the codes, the card passes them unchanged. Firmware uc1 and
0.26 have no queue and the tool ends with an error, as it does without a
connected card.

The network cable of the card is plugged in and unplugged over MCP with
`emu_settings_set` and the key `UNICARD/net_cable` (`true` or `false`).
The network rules are changed the same way (`UNICARD/net_profile`,
`UNICARD/net_allow`, `UNICARD/net_deny`; also while recording input, not
during playback), as is the free space reserve of the SD card
(`UNICARD/sd_min_free_mb`). The tool refuses an invalid value and changes
nothing. Blocked connections and lookups raise the event
`unicard.network_blocked` (subscribe with `emu_event_subscribe`).

See [mcp-server/tools-overview.md](../mcp-server/tools-overview.md).

## Wait states of the card

The card holds the processor with the /WAIT signal until it has served an
access. The emulator models this for the uc3 firmware after measurements by
the firmware developer on a card in an MZ-800 PAL (average over 65,536
accesses, T states more than on a port without a device):

| Firmware | IN 50h (status) | IN 51h (data) | OUT 50h (command) | OUT 51h (data) |
|----------|-----------------|---------------|-------------------|----------------|
| 0.37 | 29.5 | 33.6 | 3.0 | 23.6 |
| 0.26 | 20.1 | 22.0 | 2.1 | 18.5 |

- The mirrors 52h and 53h wait like 50h and 51h (only 50h and 51h were
  measured).
- The real card answers depending on where it is in its main loop, so single
  accesses differ in length. The emulator gives whole T states and adds up
  the fraction separately for each of these four kinds of access; the
  average over many accesses matches the table, and playing an input
  recording or loading a snapshot gives the same lengths (the sum of the
  fractions is part of the card state).
- 0.26 is in the emulator for the MZ-700 and MZ-1500; it was not measured
  there, the MZ-800 numbers apply (the firmware's main loop is the same,
  according to the developer).
- The uc1 firmware does not lengthen accesses (not measured).
- Accesses from the debugger (MCP `emu_io_read` and `emu_io_write`,
  `port[N]!` in a breakpoint condition) are not lengthened.

On the MZ-700 and MZ-1500 the 0.26 firmware also lengthens writes to the
ports it listens to (no change without the card, with other firmware and on
other ports):

| Machine | Ports |
|---------|-------|
| MZ-700 | CEh, CFh, E0h to E6h, F0h |
| MZ-1500 | CCh, CEh, CFh, E1h, E3h to E6h, F0h, F1h |
| both, when the card could read the SD root at power-on | D2h, D3h, D4h, D7h |

- CCh to CFh, E0h to E3h and D2h, D3h, D4h, D7h: +1 T (the card releases
  them at once; the firmware developer measured this with version 0.36 on
  an MZ-800).
- E4h to E6h: +2 T (the card releases them only after reading the data
  from the bus).
- F0h to F3h (palette, on the MZ-1500 also PCG): the card releases them
  only after recalculating the palette, even later; not measured, the
  emulator does not lengthen them.
- These lengths were not measured with the 0.26 firmware. +2 T comes from
  a measurement on an MZ-700 PAL with the card (`OUT (0E4h)` +2 T) that ran
  with a much older card firmware (version unknown); on an MZ-1500, also
  with older firmware, `OUT (0E4h)` gave +1 T.
- Firmware 0.37 on the MZ-800 does not lengthen these writes (according to
  the developer, since 0.37).

## Differences from the real card

All firmware:

- The order of a directory listing comes from the emulator, not from the
  order of the entries on the FAT: by name regardless of letter case, with
  uc3 also directories first. `~1` aliases are assigned in this order.
- Card commands (OPEN, CLOSE, SEEK, writing the byte that fills a page on
  the SD, MOUNT, UNLINK, ...) finish at once; wait states are modelled only
  for a single port access (see Wait states of the card). The real card
  holds /WAIT during longer commands while it works with the SD, which
  depends on the particular SD card and the state of the file system. For an
  idea, from the firmware developer's measurements: 0.37 OPEN 2.6 to 4.9 ms,
  CLOSE after a write 7 to 48 ms, a long SEEK in a 100 MB file 15 ms,
  SETCONFIG 24 ms, UNLINK 6.8 ms; 0.26 OPEN 2.6 to 3.7 ms, the longest byte
  of a write 11.7 ms, a long SEEK 16.7 ms. Uc1 not measured.
- Times, attributes and free space come from the host's disk; the free
  space is reduced by the reserve `sd_min_free_mb`.
- When the card disconnects and when the emulator exits, a write into a file
  in progress is finished (the real card loses it on power off).

Firmware uc3 (0.37 and 0.26):

- Names that cannot be on a FAT (invalid characters, two names that differ
  only in letter case, a name ending with a dot or a space) are missing from
  the listing. A file whose name is exactly 32 characters long can only be
  found through its 8.3 alias.
- Deleting or renaming an open file and moving a directory into its own
  subdirectory end with an access error (the card does them).
- Extending a file by seeking past its end fills zeros (on the card the
  content of old clusters stays).
- INTCALLER always returns 00h (the card reports there the interrupts of its
  floppy controller and serial line; the emulator's FDC controller serves the
  card's drives and the emulator has no serial line of the card).
- The card's clock: a valid date and time from RTCSETD and RTCSETT only
  change an offset against the host's clock, which lasts until the emulator
  exits (the card has a battery-backed clock).
- Network: the computer makes the connections and resolves the names (the
  card has no address of its own in the network). The card gets data from
  the network at the end of an emulation frame, at most 20 ms later than
  on the card.
- Network: the card accepts no incoming connections; the emulator has no
  FTP server and no telnet shell of the card.
- The MZ reset by the BOOT command happens at once before the next
  instruction (the card keeps the processor waiting for about 250 ms and
  then resets it).
- Where the firmware leaves a value undefined or overflows its buffer
  (parameters after an unknown command, a name that is too long, with 0.26
  also reading the output after an unknown command), the emulator returns
  00h and cuts the name or takes all of it.
- Without a file `fdN.cfg` the drive keeps the user's image (on the card the
  drive is empty).
- The card's Quick Disk: the card extends an image shorter than 61455 bytes
  when it inserts it, the emulator leaves it unchanged.
- The card's Quick Disk without a file (after a failed side change) reads
  only the page of the last access; the card also switches once to the page
  it read ahead after it.
- The emulator has no EMM and no SASI of the card.

Firmware 0.37:

- The card's loader after a reset (a RAM disk with the loader at ports F8h
  and F9h) is not presented by default and the manager loads from the Quick
  Disk (see Loading the manager, ROM Disk in the Unicard state). Without
  this state the card does not touch ports 0A8h, 0A9h or 0F8h to 0FAh. The
  card's RAM disk from `ramdisc.cfg` works without it too.
- The card hides an empty drive A of the FDC controller from the IPL only
  with the option **Hide empty floppy drive A from IPL** (default off).
- Reading the output after an unknown command returns the last byte the
  card returned when the status or the data were read (as the released
  program of the card does; not measured on the card). Reads of the card's
  RAM disk, Quick Disk and drives, which change the same value on the card,
  do not affect it in the emulator.
- OpenCPU: 64 KB of memory, a program for the card's processor does not run
  (the command finishes at once); after power on the memory is zero.
- Network: the MAC address is fixed, 00:1C:EE:00:00:00 (the card derives it
  from the number of its processor); `HWADDR` in `network.cfg` overrides it.
- Network: a virtual server of the emulator serves DHCP (options
  `net_dhcp_*`) and gives the address 1 s after the card detects the cable;
  lease renewal is not modelled.
- Network: the computer resolves a name again on each query (the card keeps
  resolved names for as long as they are valid).
- NTP: the card sends no query to the time server. 50 ms after the name
  `NTP_SERVER` is resolved it gets the time of the computer in UTC (the
  delay is chosen, not measured on the card) and computes the local time
  from it by `TIMEZONE` as the real card does. The server therefore does
  not need to speak NTP; a name that is not resolved (also in offline
  mode) leads to repeated attempts and the state `FAIL` as on the card.
- Cloud and NET: the `User-Agent` header is `Unicard (mz800emu)` instead
  of `Unicard`.
- The card's floppy controller: the emulator's FDC controller serves the
  card's drives.
- The card's RAM disk is the emulator's MZ-1R18 RAM disk: the card has an
  image only when the MZ-1R18 is connected.
- Connecting the card at run time does not reset the MZ (the real card
  powers on with the computer and resets it after starting).
- COPY copies in steps of 4 ms of emulated time; on the card the speed
  depends on the SD card.
- The emulator has no card shell (serial line, telnet); the RKEY key queue
  is filled by the MCP tool `emu_unicard_rkey` (see MCP): while running at
  a frame boundary of the emulation, in a pause where the emulation stands
  (the real card takes the codes at any moment).

Firmware 0.26:

- The card's Quick Disk on the MZ-1500 (ports 74h to 77h) uses the same
  Quick Disk model as the built-in drive.
- Network: the computer resolves the names; the card always sends its DNS
  queries to the OpenDNS server 208.67.222.222 (`DNSADDR` in `network.cfg`
  has no effect on that).
- TCPSEND with a length over 253 bytes: card 0.26 does not check the length
  and also sends the contents of its memory past the parameter buffer; the
  emulator sends the same number of bytes, but 00h instead of the memory
  past the buffer (what the card has there is not known).
- RTCSETD and RTCSETT do not check the values (the check with error 2
  came in 0.27) and the card's clock takes them as the card does: the year
  is stored as `year - 20` in one byte (1980 to 1999 overflow, RTCGETD then
  returns 2076 to 2095), the day, month and time as BCD cut to the width of
  the clock fields (day 45 -> 05, minute 99 -> 19); RTCSETD clears the day
  of the week. With an invalid value (31.02., 32.01., 24:59:58, 23:59:60,
  ...) the clock goes on counting as on the card (31.02. -> 01.03.,
  32.01. -> 33.01., 31.13. -> 01.14., 24:59:59 -> 25:00:00,
  23:59:60 -> 23:59:61): a field overflows only from its last valid value,
  otherwise it goes up by 1. Ten such transitions were measured; what the
  measurement does not cover (e.g. 30.02., tens beyond the field width) is
  the emulator's model. An invalid time counts from the setting by the host's
  clock (with an input recording by the emulated time) and is kept in the
  card state (snapshot); no 0.26 command returns the day of the week.
- Changing the Quick Disk side with an image path longer than 31 characters:
  0.26 overwrites its own memory (a bug fixed in 0.37); the emulator behaves
  like 0.37.
- The emulator's MZ-1R18 RAM disk serves the card's RAM disk: writing the
  address to ports F8h and F9h and loading from the card's RAM disk are not
  there.
- On the MZ-700 the emulator runs the same 0.26 source code as for the
  MZ-1500 (version text `MZ700 v0.26`); there is no released 0.26 for the
  MZ-700.
