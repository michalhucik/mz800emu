# Replay: recording and playing back inputs

Records the inputs of a run once and plays them back exactly - in the
same or a new emulator process, at any speed. Typical uses:

- play a game or a program until a bug shows up, then repeat exactly the
  same run as many times as needed with other breakpoints, trace or the
  RAM Write Log switched on;
- keep a recorded run as a regression test: `--replay-verify` checks in
  CI that a new build still runs it the same way;
- while recording, go back a few seconds and try another way; while
  playing back, jump to any frame (see [Checkpoints, rewind and
  seek](#checkpoints-rewind-and-seek)).

All platforms (MZ-800, MZ-700 PAL and NTSC, MZ-1500). A replay plays back
only in the binary of the same platform and TV system.

## How it works

A recording starts from a complete snapshot of the machine (always with
the RAM disk, whatever the snapshot settings say), taken and loaded back
at the start. Together with it the recording stores the contents of the
mounted media (see [Media](#media)). From then on it stores, in emulated
frames:

- every change of the keyboard (the whole key matrix, keyboard of the
  host, virtual keyboard window and MCP keys together) and of the
  joysticks (host joystick, numeric keypad, MCP),
- resets and autotype,
- tape control (play, stop, pause, eject, block selection, recording to
  tape) and the files chosen in the CMT hack dialog,
- writes of the debugger and of MCP tools (memory, memory regions,
  registers, CPU flags, I/O ports, injected IRQ and NMI),
- every N frames (default 50, one second on PAL) a SHA-256 hash of the
  CPU (registers including the hidden Z80 state), the RAM, the MemExt
  RAM, the VRAM, the PCG and the peripherals (CTC 8253, PIO 8255, Z80
  PIO, PSG, GDG, VRAM controller, floppy and Quick Disk controllers,
  with a QDF image also the track read or write in progress, a connected
  GIDE card), together with the emulated time. The contents of the disks
  are not hashed.

All inputs are taken at the boundary of a frame: a key pressed in the
middle of a frame reaches the emulated computer at the end of that frame,
both while recording and while playing back. The host joystick is read
once per frame as well. Playback loads the start snapshot, applies the
inputs at the same places and compares the hashes. The first frame whose
state differs stops the playback.

The Unicard clock shows, while recording and playing back, the time of
the start of the recording plus the emulated time, so the program sees
the same clock in the playback.

## Recording

| Way | How |
|-----|-----|
| Menu | **Replay -> Record Inputs...** asks for the file (`.mzr`) and starts. **Replay -> Stop Replay** saves it. The same buttons are in the **Replay Control** window (see below). |
| Command line | `--replay-record <file>` records from the first frame; the file is written when the emulator exits. `--replay-hash-interval <N>` sets the frames between hashes (1-100000). |
| MCP | `emu_replay_record_start`, `emu_replay_record_stop`, `emu_replay_rewind`, `emu_replay_status` (see [`mcp-server/tools-overview.md`](mcp-server/tools-overview.md)). |

If the emulation runs, it pauses at the next frame boundary, the
recording starts and the emulation runs on. While recording, the lower
left corner of the picture shows **REPLAY REC** and the frame number.

While recording:

- **Machine settings** (the HW & Devices menu, platform, peripherals, memory
  expansions, ROM) and **loading a snapshot** are not available: the
  replay could not repeat them. Over MCP the tools that change the
  machine this way (snapshot load, media, settings) are refused with an
  explanation. A device change that does not come from the menu (the
  Alt+1..4 shortcut, a file dialog, a device window opened before the
  recording started or a changed joystick type in Joystick Setup) is
  refused with a message as well.
- **The tape** can be controlled as usual (the Virtual CMT window, MCP
  `emu_cmt_*` transport, block seek and recording to tape). Inserting
  another tape, editing the tape (deleting, moving and importing blocks,
  analyzing a recording, the tape information, converting a block to
  another profile), the tape speed, custom pulses, polarity and the loading
  mode (the Loading switch in the Virtual CMT window, Use CMT Hack and
  Enable CPU Boost in the menu) are not available while recording; in
  the Virtual CMT window neither are saving the tape and exporting a block
  or the whole tape.
- **Writes of the debugger** are recorded while the emulation runs and
  while it is paused at a frame boundary - after a pause (the pause
  button or MCP `emu_pause` pause at the end of the frame), after
  `emu_run(frames=N)` or a deadline. In a pause between frame boundaries
  (after a step or a breakpoint) a write is refused: run to the next
  frame boundary first. Tape control and a reset from such a pause wait
  for the next frame boundary.
- **Breakpoint actions** that write (`poke`, `set`) are not recorded;
  the recording gets a warning and plays back correctly only with the
  same breakpoints.
- Recording does not start while autotype runs, Freeze Bytes are active
  or the tape records.

## Playback

| Way | How |
|-----|-----|
| Menu | **Replay -> Play Replay...** asks for the file, loads the start snapshot and runs. **Replay -> Stop Replay** ends it. |
| Command line | `--replay <file>` plays it back after startup. `--exit-at-replay-end` ends the run at the end of the playback, `--replay-verify` does the same at MAX SPEED (see below). |
| MCP | `emu_replay_play` (`pause_after_load` to set breakpoints before it runs), `emu_replay_seek`, `emu_replay_play_stop`, `emu_replay_status`; the end is a pause with reason `replay_end` or `replay_desync` (`emu_wait_stop`). |

While playing back, the picture shows **REPLAY PLAY** with the frame and
the length of the replay. Live input (keyboard, virtual keyboard, host
joystick, MCP keys) is ignored and the Virtual CMT window is disabled
(including the loading mode, Use CMT Hack and Enable CPU Boost in the
menu) - the replay controls the tape. Breakpoints, trace, the RAM Write Log,
screenshots and video recording work as usual; pausing and stepping do
not change the result.

At the end the emulation pauses and a notification shows the result:

| Result | Meaning |
|--------|---------|
| ended | the replay was played to its end, every hash matched |
| differs at frame N | the state differs from the recording; the notification names the parts (`cpu`, `ram`, `memext`, `vram`, `pcg`, `periph`, `time`) |
| deviated | something wrote into the machine during playback (a debugger write, a breakpoint action `poke` / `set`, Freeze Bytes, a reset); the playback went on to the end, but the hashes were not checked after that |

A difference means that the emulated computer does not behave as during
the recording: other emulator version or settings, or input that is not
recorded (see below).

Playback does not start when a joystick port is connected in the
recording and not here (or the other way round), or when the CMT hack is
switched on in one of them and off in the other: change the setting and
play it again.

## Checkpoints, rewind and seek

While recording and while playing back the emulator keeps checkpoints:
every 50 frames (1 second on PAL) the machine state in memory. Parts of
memory unchanged since the previous checkpoint are not copied, only
shared: the first checkpoint with MemExt takes about 2 MB, the next ones
depend on how much of the memory and the screen changed (70 to 550 kB
in our tests). At most 60 checkpoints and 64 MB are kept. When there
would be more, older ones are thinned out: the 16 newest stay one
interval apart, further into the past they get sparser and the first
checkpoint of the recording stays, so rewind and seek reach far into the
past. The **Replay** menu shows how many checkpoints are kept, for which
frames and how much memory they take.

| Action | Menu / key | MCP |
|--------|------------|-----|
| Rewind while recording | **Replay -> Rewind**, `Alt + Shift + J` | `emu_replay_rewind` |
| Rewind while playing back | **Replay -> Rewind**, `Alt + Shift + J` | `emu_replay_rewind` |
| Jump to a frame while playing back | **Replay -> Seek...** | `emu_replay_seek` |
| Jump to a time or instruction while playing back | - | `emu_replay_goto` |
| Step back by single instructions while playing back | **Step Back** in the Debugger window, `Shift + F7` | `emu_step_back` |

**Rewind while recording** returns the machine to the previous
checkpoint and drops everything recorded after it; choosing Rewind again
goes one more checkpoint back. The emulation stays paused there and the
recording goes on from that point when it runs again - try another way,
the saved replay contains only the final path. The replay file counts the
rewinds (`rerecord_count`).

**Seek while playing back** jumps to a frame: forward the playback runs
at maximum speed and pauses at that frame; back it starts from the
nearest checkpoint (or from the beginning of the replay) and runs to the
frame. The speed returns to the previous setting afterwards. The hashes
are checked all the way, breakpoints stay active. While seeking, the
picture shows **REPLAY SEEK** and the target frame. Rewind while playing
back jumps to the previous checkpoint.

**Jump to a time** (MCP only, `emu_replay_goto`) reaches exactly the
start of the instruction at the given time, or a row of a CPU Track trace
recorded during playback, and returns the machine state at that moment.
By default breakpoints do not stop it. The recipe is in the MCP document
`emulator://docs/replay`.

A checkpoint does not hold the contents of the disks. When the emulated
program writes to a floppy disk, Quick Disk, IDE8 or GIDE disk, when the
inserted tape is ejected (also by a new tape or another tape replacing
it) or when a recording into a file starts (MCP `emu_cmt_record` with a
path), the checkpoints before that can no longer be used: a rewind past
it while recording is refused (the disk files of the user are never
overwritten), a seek past it while playing back starts the playback from
its beginning with clean copies of the media.

A write to the Unicard SD card does not block going back and going back
does not undo it: the files on the card stay as the program wrote them,
even when the machine returns to the state before the write.

A recording onto the tape in the deck does not block going back: a
checkpoint remembers the tape, and going back to it removes the blocks
recorded after it and restores the last block, the file name and the
unsaved-changes flag; a checkpoint taken without a tape ejects a tape
created later. A checkpoint taken during a recording continues that
recording after going back. No checkpoint is taken while autotype runs
or while a long recording to tape runs (its recorded signal takes more
than 1 MB).

Checkpoints exist only in memory, not in the replay file. A replay
played in a new process collects its own checkpoints as it runs; a seek
back before the first one starts from the beginning.

The interval, the number and the memory are in the `[REPLAY]` section
of the configuration (numbers are hexadecimal there, like everywhere in
the configuration file; memory in MB):

```
[REPLAY]
checkpoint_interval = 0x32
checkpoint_count = 0x3C
checkpoint_budget_mb = 0x40
```

`checkpoint_interval = 0` switches the checkpoints off,
`checkpoint_budget_mb = 0` does not limit the memory (only the number
applies). Over MCP all three can be set for one recording or playback
(`checkpoint_interval`, `checkpoint_count`, `checkpoint_budget_mb` of
`emu_replay_record_start` and `emu_replay_play`).

## Step back

The Debugger can undo steps: **Step Back** in the toolbar of the Debugger
window (next to Step Into) or `Shift + F7`, in pause. It works in ordinary
debugging with the debugger open (see Step-back history below) and while
an input replay plays. One step back undoes exactly what one Step Into did (one
instruction, one repetition of LDIR and similar instructions, 4 T of
HALT, together with an interrupt accepted right after it); after N steps
back and N steps forward the machine is in the same state as before. The
emulator returns to the nearest checkpoint before the target and replays
to it at maximum speed; breakpoints do not stop it and their actions do
not run.

- The button is disabled when the history does not run (it is off,
  Freeze Bytes are set, the plotter works, an input replay is recorded)
  and no replay plays, or when the playback deviated (a change of the
  machine during playback); its tooltip says why. At the start of the
  history there is nothing to go back to.
- A step back from the first instruction of an interrupt routine returns
  before the instruction that the interrupt followed.
- After a step back the instruction history and the stack history start
  empty and fill again as you step. The call stack (Callstack) shows the
  same as after a step forward to the same place if it was on already
  when that place was played; otherwise it shows only calls made after
  the jump.
- The first step back after a run replays from the nearest checkpoint (at
  most 1 second of emulation with the default interval, within 30 ms in
  our tests) and keeps a short checkpoint just before the target on its
  way. Further steps back replay only from there and take about 1 ms.

### Step Back Over, Step Back Out and Run Back to Cursor

Besides stepping back by an instruction, the Debugger mirrors the other
step commands (keys in the Debugger window and the menu under the arrow
next to the Step Back button, in pause, with the history or while a
replay plays):

- **Shift + F8, Step Back Over:** right after a return from a subroutine it
  goes back to the CALL or RST that called it (after a return from an
  interrupt routine to the instruction after which the interrupt was
  accepted); right after a DJNZ loop or a block instruction (LDIR and
  similar) to its first execution in that run. Otherwise it is one step
  back.
- **Shift + F6, Step Back Out:** goes back to the call of the routine the
  machine is in (in an interrupt routine to the interrupted instruction).
- **Shift + F4, Run Back to Cursor:** goes back to the last pass of the
  selected row of the listing.

For that the emulator searches the history in segments from the nearest
checkpoint into the past, at most 500 frames (10 seconds of emulation),
then replays to the place found. The rules follow the stack pointer SP, so
a program that switches stacks or changes return addresses can fool them:
Step Back Over then does one step back, the others leave the machine where
it was. Ctrl + F5 cancels a long search (the machine goes back where it
was). F6 is the forward Step Out (run to the return from the routine); it
needs the call stack recording (Record in the Callstack window).

### Reverse Continue: back to a breakpoint

**Shift + F5** in the Debugger window (or Reverse Continue in the menu
next to the Step Back button; in pause, with the history or
while a replay plays) takes the machine back to the last hit of an
enabled breakpoint before the current point: a breakpoint on an address
lands on the boundary before the instruction at that address, a memory
or port read or write watch before the instruction that accessed it (a
step forward performs the access), an interrupt breakpoint before the
instruction after which the interrupt was accepted. A hit exactly where
the machine stands does not count, so pressing Shift + F5 again walks
back through the hits.

Breakpoints are evaluated silently during the search: their actions do
not run, the hit count, `skip_count`, `hit_count`, edges and variables do
not change; `skip_count` and `hit_count` do not apply when running back
(every time the condition holds is a hit). Breakpoints on a HW event and
on an interrupt signal are not evaluated when running back. The search
goes at most 3000 frames (60 seconds of emulation); without a hit the
machine stays where it was, and when the search reaches the start of the
history, the machine stays there. Ctrl + F5 cancels the search.

### Step-back history in ordinary debugging

While the debugger is open, the emulator keeps the inputs (keyboard,
joystick, reset, autotype, tape control and debugger writes at a frame
boundary) and checkpoints in the background, as an input recording does,
but only in memory and without a file. So steps can be undone also
without a recording. Switch the history on and off in the menu
**Replay -> Step-Back History** (Off, While debugging, Always) or in the
Replay Control window. The choice is saved in the `[REPLAY]` section of
the configuration, together with the other settings:

```
[REPLAY]
history = DEBUGGER
history_budget_mb = 0x40
history_interval = 0x32
```

`history = DEBUGGER` (default) means the history runs while the debugger
is active; `ALWAYS` always, `OFF` never. `history_budget_mb` is the memory
of the checkpoints in MB (default 64), `history_interval` the frames
between checkpoints (default 50).

The history forbids nothing. A write to memory or registers from the
debugger in a pause between frame boundaries (for example after a step or
at a breakpoint) does not interrupt it: a step back over it returns the
machine to the state before the write, and a step forward or a run over
that place repeats the write. Several writes in one pause count as one.
What cannot be repeated ends the history and a new one starts at that
place; a step back cannot cross it. The history ends at: a change of
devices and media, a change of settings, loading a snapshot, a
breakpoint action `poke` or `set`, the program writing to a floppy, Quick
Disk, IDE8 or GIDE disk, the start of a tape recording into a file, a reset in a
pause, a write to the Unicard SD card, to a virtual Quick Disk directory
and printer output into a file. The network of the Unicard card and
plugging in or unplugging its network cable do not end the history (see
[devices/unicard.md](devices/unicard.md)). A write while the emulation runs and in a
pause at a frame boundary (after running a number of frames) is kept and
a step back repeats it, as well as a reset while running. While Freeze
Bytes are set or the plotter works, the history does not run. While an
input replay is recorded or played, the replay has priority; the history
starts again after it ends.

After a step back the machine is in the past: it plays back from the
history, live keyboard and joystick are ignored. The Debugger window shows
it in a strip under the icon toolbar: "In the past", how many frames and
ticks are left to the end of the history, and two buttons. **Go to end**
takes the machine back to the end of the history (it stays paused),
**Resume live here** drops the history after this place and goes on live
from it. Running the emulation (Continue) plays up to the place you
stepped back from and goes on live. A change in the past (a write to
memory, a reset and so on) drops the history after this place and goes on
live from it; the history before it stays (also before a write to memory
or registers in a pause). A notification in the main
window says that the history was dropped (for a change that cuts the
whole history, also why).

While the history runs, the Unicard clock counts from the host time at
its start plus the emulated time (as in a recording) and the joystick is
read once per frame.

## Replay Control window

**Replay -> Replay Control...** (`Alt + J`) opens a floating window that
can stay open while you play: the state (off, recording, playing,
seeking), the file, the frame and time (with the length of the replay
while playing back), the number of events and checkpoints, the rewinds,
a deviation and the last result. Its buttons start a recording or a
playback, stop it and rewind; the Seek field jumps the playback to a
frame. The keys are shown next to the buttons. The window stays open
after a restart of the emulator if it was open.

The **Step-Back History** section shows the step-back history: the
History choice (Off, While debugging, Always), the state (running, in the
past, off and why, waiting until autotype or a tape recording ends), what
the history started from (switching it on or the reason of the last cut),
its length, the memory of the checkpoints against the budget and the
number of cuts. The Go to end and Resume live here buttons do the same as
in the Debugger window.

Below them is the **timeline** of the history: a bar from its start to
its end, in blue the part the machine is in now, an amber tick at the
places of writes in a pause, a triangle for each bookmark and a vertical
line for the position of the machine. A click or dragging the line (in
pause) moves the machine to the chosen step. **Bookmarks**: the name
field and Add Bookmark name the current position; Go returns to it,
Delete removes it (a bookmark in a part of the history that something cut
is grey and cannot be reached). **Back to Previous Position** takes the
machine back to where it was before the last step back, backward search,
jump or bookmark (the number in parentheses says how many times it can).
A backward search that found nothing and the result of a last write query
show a notification in the main window.

## Media

At the start of a recording the contents of all mounted media are stored
in the replay file:

| Medium | Stored |
|--------|--------|
| floppy disks (all drives of FDC and of the second controller FDC1) | the image as the emulator holds it, including changes not yet saved to the file |
| Quick Disk | the image (also the Unicard loader image) |
| IDE8 disks | the image file and the write protection (also an empty image) |
| disks of the GIDE card | the image file; a writable image always whole |
| tape | the tape file, the current block, the tape speed, custom pulses, polarity and block speeds |
| files chosen in the CMT hack dialog | each chosen file |
| ROM Disk in the Connected state (MZ-800) | the image as the emulator holds it (at most 64 KB, also an empty one); always stored whole |

Playback mounts copies of these media - also in a new process without
the original files - and works on the copies: the emulated program can
write to a disk or record to tape, the original files never change and
the emulator settings (INI) stay as they are. Drives that were empty in
the recording are empty during the playback. After the playback the
media from the settings are mounted again; a tape that was inserted is
inserted again from its beginning, with the speeds of its blocks as
before the playback. When the tape file changed on the disk during the
playback (its blocks differ), the speeds are not restored and the Virtual
CMT window shows a warning.

**After the playback the returned floppy disks, Quick Disk, IDE8 and GIDE
disks are write-protected**, also when you stopped it, it deviated or loading
the start snapshot failed. The machine is in the state of the replayed program
and its next write could damage your images. The emulator reports it and the
menus and the device windows show the reason.

- A **reset** that you request (menu, key, MCP, running a program with a
  reset) ends the protection. A reset made by the program itself or by the
  Unicard card does not.
- For a single medium it ends when you insert the medium again or in its menu:
  **Read-only** for floppy disks and GIDE, **Write Protected** for the Quick
  Disk, **Allow Writing to HDD0 / HDD1** for the IDE8.
- Loading a snapshot does not end it, and another playback brings it back when
  it ends. The settings in the INI file do not change.
- Going back to the start of the replay does not switch the protection on, the
  playback goes on with the copies. A reset while recording does not end it.

**Beware of a snapshot loaded after the reset.** When you reset the machine
first and only then load a snapshot saved during or after the playback, the
protection no longer applies and the program may overwrite your disk according
to the old contents of its memory.

Before the playback the emulator saves the unsaved changes of the inserted
floppies and Quick Disk to their files. When that fails (a read-only file,
a full disk), the playback does not start and the emulator reports the
error `Unsaved changes: ...` with the medium, the file and the reason; the
image and the changes stay (see README.md, section Unsaved changes).

All stored media of one recording together may have up to 64 MB. A
larger image (typically an IDE8 disk) is stored only as a SHA-256 hash
and the recording gets a warning; the playback then needs the same image
mounted (it checks the hash and refuses to start otherwise) and works on
a copy of it.

An IDE8 disk over the limit that the program can write to is reported right
when the recording starts. The playback needs the image as it was at that
moment, so copy the file before the program writes to it. The program goes on
running after the start: pause the emulation first, copy the file after the
start and only then continue. The recording does
not start when the image of an IDE8 disk cannot be read, or when two disks
(IDE8 or GIDE) hold the same file and one of them can write to it.

The ROM Disk counts first against the limit and is never stored as a
hash only: when its image does not fit, the recording does not start.
Playback uses the image from the replay instead of the file (the ROM Disk
file is not read during the playback, not even when going back to a
checkpoint), and after the playback the ROM Disk is back as it was: the
image, the file, the state, the base, the read position, the option
**Boot MZF as from tape** and the Unicard card option. A replay with a ROM
Disk has format version 2; an emulator that knows only version 1 (also
release 2.0.7) refuses to load it instead of playing it with a different
image. Replays without a ROM Disk keep version 1.

A replay without a list of the inserted media is not played: the program would
write straight to your images. Such replays come only from development versions
before October 2026, release 2.0.7 and newer always store the list.

The disks of the GIDE card ([devices/gide.md](devices/gide.md)) differ in
three ways:

- A writable image is never stored as a hash only. When it does not fit into
  the limit, the recording does not start and the message advises to switch
  the disk to **Read-only** or to use a smaller image. A read-only image over
  the limit is stored as a hash and the recording gets a warning.
- When both disks hold the same file and one of them can write to it, the
  recording does not start. Two files with the same contents are fine.
- A recording made without the card disconnects it when played and it stays
  disconnected afterwards; when it was connected before, the emulator reports
  it. A recording with the card connects it at the
  recorded base and it stays connected afterwards. The INI file does not
  change.

A recording with the card connected has format version 3 and older emulators
refuse it.

## Checking a replay in CI

```
mz800emu --headless --replay run.mzr --replay-verify --result-json result.json
```

`--replay-verify` plays the replay at MAX SPEED and ends the process at
its end: exit code 0 when every hash matched (`reason: "replay_end"`),
4 when the state differs (`replay_desync`, `replay.outcome_frame` and
`replay.desync_parts` in `result.json`), 3 when the replay cannot be
started (unreadable file, other platform or TV system, other joystick
or CMT hack setting, an image that is not stored and differs). See
[`mcp-server/headless-mode.md`](mcp-server/headless-mode.md).

Note: a correction of the emulator that changes timing changes the
result legitimately - a difference on a new build means "the behaviour
changed", not necessarily a bug.

## What is not recorded

| Input | What to do |
|-------|------------|
| inserting or ejecting a medium during the recording | not available while recording (the HW & Devices menu is disabled, MCP refuses it); mount the media before the recording |
| Unicard SD card (a directory of the host) | play back with the same SD card contents; the recording gets a warning when the Unicard is connected |
| free space on the Unicard SD card (GETFREE, reserve `sd_min_free_mb`) | the card reads the live free space of the computer's disk: playback can get a different number and with it a different course of the program; play back on a disk with similar free space, or with `sd_min_free_mb = 0` |
| Quick Disk in the virtual (directory) mode | play back with the same directory; the recording gets a warning |
| emulator settings outside the snapshot (INI) | play back with the same settings |

## Replay file

A `.mzr` file is a ZIP archive:

| File | Content |
|------|---------|
| `manifest.json` | format, version, platform, frame length of the TV system (`screen_ticks`), length, hash interval, number of rewinds while recording (`rerecord_count`), warnings, list of media (`media`: slot, file, size, SHA-256, whether it is stored), tape state (`cmt`), start time of the Unicard clock (`rtc_base`) and the offset of the computer's time zone from UTC in seconds (`rtc_utc_offset`, a card with `TIMEZONE` set computes its NTP time from it; missing = 0), joystick types (`joystick_types`), the Unicard network cable at the start (`unicard_net_cable`, missing = unplugged), the state of its connections (`unicard_net_state`) and the settings of the virtual DHCP server (`unicard_net_dhcp`: `ip`, `netmask`, `gateway`, `dns`, `dns2`; playback uses them instead of the INI, missing = default values) |
| `start.mzs` | the start snapshot |
| `inputs.jsonl` | one event per line: frame `f`, position `at` (`b` frame boundary, `d` debugger write while running, `p` pause at a frame boundary), kind `k` (`kbd`, `joy`, `autotype`, `reset`, `cmt`, `cmthack`, `dbg`, `unicard_net`) and its data; the last line is `end`; a file with Unicard network data (`unicard_net`) over 256 MiB in total is not loaded |
| `hashes.csv` | `frame,ticks,cpu,ram,memext,vram,pcg,periph` |
| `media/<slot>.bin` | contents of a stored medium (`fdc0.0`, `qd`, `ide8.0`, `gide.0`, `cmt`, `romdisk`, ...) |

Format version in `manifest.json`: 1 = replay without a ROM Disk, 2 =
replay with a connected ROM Disk (the item `romdisk` must be stored, at
most 64 KB; an empty image has an item of length 0 without a file in the
archive), 3 = replay with the GIDE card connected, even without a disk (it may
have a ROM Disk too). Version 1 with an item `romdisk` and a version that does
not match the card in the start snapshot are refused.

`inputs.jsonl` is text: an event can be removed or moved to see what a
key changed. The hashes then show where the run differs.
