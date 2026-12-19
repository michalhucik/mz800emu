---
title: MCP error handling and retry rules
description: How to read failed tool responses - which errors mean "not executed, safe to retry", "partially executed" or a real failure, plus request timing expectations.
---
# MCP error handling and retry rules

Every request gets exactly one response. On failure the tool result
carries an `error` string (raw JSONL: `"success": false`, `"error"`).
The error text tells you whether the emulator **executed** the command,
which decides whether retrying is safe.

Through the bundled MCP server there are two shapes (as observed with the
MCP Python package 1.27; the argument check is done by that package, not
by the emulator, so another version may differ):

- **The tool ran and failed**: a normal result (`isError` false) whose
  text is the JSON `{"error": "..."}`; `structuredContent` is
  `{"result": "<the same JSON as a string>"}` (every tool's output is
  one string), so parse the text or the `result` string, not the object.
- **An argument cannot be converted to the tool's parameter type** (for
  example `1.5` or `"abc"` where an integer is expected, a missing
  required argument): the MCP library refuses the call before the tool
  runs, with `isError` true and a plain text message `Error executing
  tool <name>: ... validation error ...`, no JSON. The check is lenient:
  it converts what it can (`true` to 1, `"2"` to 2, `2.0` to 2) and the
  tool then runs with the converted value, so pass the exact JSON
  types.
- **An unknown argument name** (a typo, or a name from another tool, for
  example `max_frames` where `emu_run_until_addr` has `deadline_frames`):
  refused the same way, before the tool runs, with `... validation error
  ... <name> Extra inputs are not permitted`. Older wrappers ignored
  unknown arguments silently and ran the tool with the defaults.
- **An integer argument given as text that is not a number** (for
  example `"F633"` without `0x` or `h`, `"12b"`, `"1.5"`): refused the
  same way, with `... invalid number 'F633': use decimal 63027, hex
  0xF633 / F633h ...`. The accepted forms are in `emulator://docs/numbers`.

## How a request is processed

Most tools are forwarded to the emulator thread through an internal
command queue. The emulator thread services the queue once per emulated
frame while running, and immediately while paused. The request waits up
to **10 s** for the emulator thread to pick the command up. Once picked
up, the command always runs to completion and its real result is
returned - a started command is never reported as failed just because
it took long. There is one upper bound: if a picked-up command is still
not finished **10 s after the 10 s queue limit** (so about 20 s after the
request at most), the request returns `Emulator busy: command still
running` instead of waiting forever; the emulator keeps processing other
requests meanwhile.

Commands that legitimately run long in the emulator thread (file I/O or
large data) get a much longer limit of **10 minutes** instead of 10 s:
`trace_stop`, `trace_save`, `snapshot_save`, `snapshot_save_buffer`,
`snapshot_load`, `snapshot_load_buffer`, `profiler_export`, `cdl_export`,
all `videorec_*` tools, `media_load_mzf`, `media_run_mzf`, `media_load_binary`,
`media_insert`, `media_eject`, `cmt_open`, `cmt_record`,
`cmt_tape_import`, `cmt_export_tape`, `cmt_tape_analyze`,
`get_frame_screenshot`, `screenshot_save_to_file` (and the wrapper tools
built on them). The 10 s queue limit applies to them as well. A client
with its own shorter timeout (the bundled Python wrapper waits 30 s per
request, 640 s for `emu_cmt_tape_analyze`) may give up earlier, although
the command still completes.

Pick-up is normally a few ms, but host-dependent stalls of the emulator
thread of up to ~1-2 s have been observed. They are not an error on
your side and need no special handling unless they exceed the 10 s
limit (see below).

## Error classes

| `error` text starts with | Executed? | What to do |
|--------------------------|-----------|------------|
| `Emulator busy: command not executed` | **No** - the command was cancelled before the emulator thread picked it up (10 s timeout). Emulator state is unchanged. | Safe to retry the same request. If it repeats, the emulator thread is blocked (e.g. waiting on a file dialog in the GUI); check `emulator://state`. |
| `Emulator busy: command queue full` | **No** - never queued. | Safe to retry after a short delay. |
| `Emulator busy: command still running` | **Unknown** - the emulator thread picked the command up but did not finish it within the limit (~20 s, 10 min for the long-running commands listed above); it may still complete later (its late result is discarded). Later steps of a multi-step tool are not sent. | Do **not** blindly retry. Wait, then check state (`emulator://state`, the resource the command affects). Repeated occurrences mean the emulator thread is stuck. |
| `Emulator busy: command only partially executed` | **Partly** - the tool consists of several internal steps; an earlier step ran, a later one timed out. | Do **not** blindly retry. Re-read the relevant state first (`emulator://breakpoints`, `emulator://cpu/registers`, ...), then decide. |
| `Emulator is shutting down` | **No** | Stop sending requests. |
| `emulator process exited (...)` / `emulator connection closed (...)` (bundled Python wrapper) | **Unknown** - the emulator process ended (e.g. crashed) or the TCP connection dropped while the request was pending. Pipe mode: all emulator state is lost. TCP mode: only the connection was lost, the GUI emulator may still run with its state. | Do not retry blindly. Pipe mode: the next call starts a fresh emulator and reports `restarted: true`; restore your state (e.g. `emu_snapshot_load`) before continuing. TCP mode: the next call reconnects; re-read the state you depend on. |
| `Precondition failed:` | **No** - the emulator thread checked the condition of a conditional write (`expected_sha256`, `expected`, `expected_state_rev`) and changed nothing: the memory, the register or the machine state differs from what you read. The current value is in the text, e.g. `Precondition failed: memory changed (expected_sha256=..., current_sha256=...)`, `Precondition failed: register HL changed (expected=0x1234, current=0x5678)`, `Precondition failed: state changed (expected_state_rev=..., current_state_rev=...)`, `Precondition failed: emulator running (expected_state_rev=...)`. | Do not retry unchanged. Read again (`emu_state_observe`, `emu_mem_read`), decide whether the write still makes sense, then write with the new hash, value or revision (pause first for `expected_state_rev`). See `emulator://docs/conditional_writes`, `emulator://docs/state_revision`. |
| `Invalid parameters`, `Missing required field: ...`, `Invalid id`, `Unknown command`, `frames must be ...` | **No** - rejected before reaching the emulator. | Fix the request; retrying unchanged fails again. |
| anything else, e.g. `bp_remove failed (unknown id?)`, `Pause failed`, `BP_LIST failed` | **Yes** - the emulator executed the command and it failed (unknown ID, invalid data, ...). | Retrying unchanged does not help. Inspect state (e.g. `emulator://breakpoints` for BP IDs). |

The prefixes `Emulator busy:`, `Emulator is shutting down` and
`Precondition failed:` are a stable contract; match on them, not on the
rest of the sentence. A `Precondition failed:` error carries the current
values only in its text (there is no `data` object on errors). An
`Emulator busy:` error (except `command still running`) ends with the tool's
original message in square brackets,
e.g. `Emulator busy: command not executed (...); safe to retry
[bp_remove failed (unknown id?)]` - the bracketed part is kept for
compatibility and does **not** mean the ID is unknown.

## Notes

- `emu_bp_clear` is best-effort: it removes breakpoints one by one and
  returns `count` = how many were actually removed. If it is lower than
  expected, re-read `emulator://breakpoints`.
- `emu_run` with `frames` blocks until the frames elapse or a
  breakpoint / pause stops the emulator; it keeps waiting while emulated
  frames complete, also at a lower emulation speed or on a busy computer
  (it gives up after 5 s without a completed frame, at most after 120 s or
  2x the expected time at the current speed);
  its `stopped_by` field says why. Keep your own client timeout at
  least 30 s (the bundled Python wrapper uses 30 s per request).
- The key and joystick tools with a hold (`emu_input_send_key`,
  `emu_input_send_keys`, `emu_input_send_keys_with_delays`,
  `emu_input_send_joystick`) block until the whole sequence has been
  played in emulated frames (at normal speed 50 frames = 1 s, longer
  when the emulation runs slower). The bundled Python wrapper extends
  its timeout with the sequence length. `interrupted: true` in the
  reply means a breakpoint, a pause or a reset cut the sequence short.
- `emu_run_until_addr`, `emu_snapshot_save`, `emu_snapshot_save_buffer`,
  `emu_snapshot_load` and `emu_snapshot_load_buffer` need a paused
  emulator. On a running one
  they return an error saying so (`Emulator is running ...` /
  `... Emulator is not paused ...`) and change nothing; call
  `emu_pause` and repeat. A snapshot that fails for another reason (full
  disk, unwritable path, damaged file) returns that reason and
  `result_code`.
- `emu_wait_stop` waits at most 25 s per call (below the 30 s limit of
  the bundled wrapper, which extends its own timeout by `timeout_ms`);
  `done: false` is not an error, call it again. The stepping loops
  `emu_run_until_raster`, `emu_run_until_tstate` and
  `emu_run_until_event` end after at most 20 s of wall-clock time with
  `time_limited: true`. See `emulator://docs/run_control`.
- Send the next request only after the previous response arrived.
- `emu_snapshot_load` and `emu_snapshot_load_buffer` do not touch the
  floppy drives or the Quick Disk drive: every drive
  keeps the image that is inserted (file, write protection, unsaved
  changes) and an empty drive stays empty, whatever was inserted when
  the snapshot was saved. Only the controller state is restored (for the
  Quick Disk the SIO chip and the head position; disk presence and write
  protection seen by the machine follow the inserted medium). When
  the inserted disks differ from the snapshot, the load still succeeds;
  the difference is reported in a GUI message and on the emulator's
  stderr ("Snapshot [media]: the snapshot was saved with different disks,
  the inserted disks were kept:" and one line per drive, `FDD n: <name
  in the snapshot> (now: <name now or empty>)` or `Quick Disk: <name in
  the snapshot> (now: <name now or empty>)`), not in the tool result.
  A snapshot saved with another kind of Quick Disk drive (image or
  Unicard versus virtual directory) switches the drive kind for the run:
  the inserted medium is closed (unsaved changes are saved to its file)
  and the medium configured for the new kind is inserted.
  To reproduce a state exactly, insert the same images with
  `emu_media_insert` before the load and check `emu_media_state`.
- An IDE8 disk is **disconnected** by a snapshot load when another image file
  (or none) was connected in the snapshot than now: the program could finish
  a write into the wrong image. The load still succeeds; stderr has
  "Snapshot [media]: ..." with the line `IDE8 HDDn: <name in the snapshot>
  (<name now> was disconnected)`. The setting in the INI stays; insert the
  image again with `emu_media_insert(slot="ide8")`. An image missing at the
  start of the emulator is not created and the disk stays disconnected.
- The tape is different: a snapshot load reopens it, see
  `emulator://docs/cmt_workflow`.
- A snapshot load sets the connection, type and size of the MZ-1R18
  memory disk from the snapshot, but not the content of its SRAM (that
  is in the backup file of the settings, `[RAMDISK] mr1r18_filepath`).
  When they differ from the settings, the backup file is **not written**
  for the rest of the session (exit, disconnect, settings change): writes
  of the program stay in memory only. The load still succeeds; the
  emulator reports it on stderr ("RAM disk: the snapshot set MZ-1R18
  to ...") and with the event `ramdisk.backup_detached`
  (`emu_event_subscribe(["ramdisk.backup_detached"])`, payload
  `{detached, connected, type, size_kb, settings_connected,
  settings_type, settings_size_kb}`; `type` 0 STD, 1 SRAM, 3 ROM). A
  later snapshot with the settings' state reloads the backup and gives
  `detached: false`. Writing returns only after a change in the Memory
  Disk menu (MCP has no RAM disk setting). A snapshot with the same
  state as the settings changes nothing.
- `emu_media_insert` of a disk image whose file is already inserted in
  another floppy drive succeeds, but the image is inserted
  **write-protected** and the result carries `warning` ("The image is
  already inserted in FDD n. It was inserted write-protected here to
  keep the image file safe."; n = 0-3 for FDC0, 4-7 for FDC1). Only one
  drive may write to one image file: the first one that holds it.
  `emu_media_state` shows `ro: true` for the second slot and writes of
  the emulated program to that drive end with a write-protect error. The
  protection stays until the image leaves that drive: to write through
  the second drive, `emu_media_eject` the image from both drives and
  insert it into the second one only, or insert a copy of the file.
- The same rule holds across media: the MZ-1R18 backup, the Pezik
  backups, the RAM disk image of the Unicard, the Quick Disk image,
  floppy images and the images of IDE8 and GIDE disks (same path, another
  path or a hard link). An image whose file another medium writes to is
  inserted write-protected (a floppy with `warning` "Another medium already
  writes to this image file. ..."), an IDE8 or GIDE disk until it is inserted
  again; unprotecting a Quick Disk or floppy while that medium still writes is
  refused (stderr "... stays write-protected", the INI keeps the
  protection). A RAM disk never takes such a file: the card's MOUNT 4
  fails with the error bit in the card status (stderr "Unicard: RAM disk
  image '...' is written by another medium, not attached"). When the
  emulator starts or loads a snapshot, the MZ-1R18 or Pezik yields
  instead: its backup is not written until the settings change, stderr
  has "RAM disk: the backup file '...' of ... is already written by
  ...", and the event `ramdisk.backup_detached` has the payload
  `{device, detached: true, reason: "shared_file", writer}`. A floppy
  drive in discard mode and the card's RAM disk with Read-only SD do not
  write, so they never block another medium.
- A medium never writes its in-memory copy over newer data of another
  medium. MCP takes over writing to a file only by inserting the medium
  (`emu_media_insert`, the image is read from the file). In the GUI
  (menu, overlay menu): unprotecting a Quick Disk or a floppy drive reads
  the image file again first, and a file that cannot be read again or
  has another length keeps the protection (stderr "... cannot be read
  again; it stays write-protected"); "Save and switch" of a drive in
  discard mode is refused while another medium writes to the file
  (stderr "... is written by ..., not saved"), the mode, the INI and the
  changes in memory stay. Choosing another backup file for a connected
  Pezik or MZ-1R18 writes the memory to the previous backup first and
  reads the new one (FFh where it is missing or shorter).
- Unsaved changes are never lost without an explicit choice.
  `emu_media_eject` and `emu_media_insert` (over an inserted image) with a
  slot `fdc*` or `qd`, and `emu_periph_attach` / `emu_periph_detach` with
  `kind="qd"` (a change of the drive type closes the image), save the
  image's changes first. When they cannot be saved (read-only file, full
  disk, the drive refers to another file), the command fails with an
  error starting `Unsaved changes:` that names the medium, the file and
  the reason (for example `can't write the file: Permission denied`);
  nothing changes, the image and its changes stay. A cached image is
  saved through a recovery copy (`<name>.rescue-YYYYMMDD-HHMMSS[-N].<ext>`
  next to the original, else in `<configuration directory>/rescue/`):
  when the copy was written but the original failed, the reason ends
  with `...; the file may be incomplete, a complete copy of the image is
  in '<copy>'` (or `this attempt did not change the file` when the
  original was not opened) - the copy is the current image, the original
  may be short. When the copy failed, the original is unchanged and the
  reason has no copy path (or `a rescue copy from an earlier failed save
  is in '<copy>'`). A later successful save deletes the copy; a discard
  (`discard_unsaved: true`) keeps the file on disk (stderr names it).
  The same refusal comes when the image file was changed by another
  program (or another drive) since it was inserted or last saved: the
  reason starts with `the file changed on the disk since it was inserted
  or last saved`, the file is not touched and the copy has the current
  image. Repeating does not help and MCP cannot overwrite the file; pass
  `discard_unsaved: true` and insert the file or the copy again.
  Exit without a dialog: `emulator://docs/unattended_runs`, section "Disk
  images not saved at exit" (exit code 5, `unsaved_media`). Fix the cause and
  repeat, or pass `discard_unsaved: true`: only the changes of the
  medium the command closes (the slot's drive, the Quick Disk for
  `periph` kind `qd`, the user's Quick Disk or the card's floppy images for
  `periph` kind `unicard`) are discarded, stderr gets a line and the result has
  `discarded_unsaved`, the list of discarded media (`["FDD 0"]`,
  `["Quick Disk"]`; `[]` = the changes could be saved after all, nothing
  was lost; the key is present whenever the argument was given). The
  discard applies to the medium inserted when the command runs (an image
  inserted by an earlier command included). `discard_unsaved`
  that is not a boolean is a parameter error. Starting a replay playback and loading
  a snapshot that changes the Quick Disk type are refused the same way
  (the error contains `Unsaved changes:`, nothing changes); they take no
  `discard_unsaved` - eject the image first or fix the cause. `emu_media_insert` over an
  inserted image also checks that the new file can be opened; when the
  file exists but cannot be opened, it fails with `... cannot be opened;
  the drive keeps its disk.` and nothing changes (a file that opens but
  is not a valid disk image still leaves the drive empty, the previous
  image saved). The card's MOUNT of a floppy drive whose user image has
  such changes ends with an error (firmware 0.26 and 0.37, also MOUNT
  with an empty name) and the drive stays with the user; the unit
  configuration MOUNT wrote to the SD card stays (as in the firmware) and
  the card tries it again at its next power-on.
- In the GUI (Memory Disk menu, Pezik Settings), a RAM disk change that
  would drop memory which cannot be written to its backup file
  (read-only file, full disk), or that would stop using the backup (a
  Pezik with a backup switched to a Pezik without one: the memory stays,
  it is written to the previous backup first), is refused: the memory,
  connection and settings stay and the GUI offers "Change without saving"
  or "Disconnect without saving" (MCP has no RAM disk setting); at exit
  the error is only reported.
- A "... without saving" choice in the GUI applies only to the medium the
  Unsaved changes window showed, as it was inserted. When the medium is
  changed before the choice runs (another image, the same image ejected
  and inserted again, even through a hard link, a RAM disk backup or
  connection change, a snapshot load; for example by an MCP command),
  nothing is done on any drive, nothing is discarded, stderr gets
  `Device request '...' not done: <medium> changed after the unsaved
  changes dialog, nothing was discarded` and the GUI shows a warning. A
  new medium stays with its changes; a clean one stays too.
  "Save and switch" never writes a Unicard image held with Read-only SD
  (FDD drive or Quick Disk of the card). Unprotecting a floppy drive or
  a Quick Disk is refused when the drive's file name no longer refers to
  the file its image was loaded from (after a snapshot of a replay).
  Changing the write protection of a floppy drive is refused, with the
  image kept in the drive, when its changes cannot be saved or its file
  cannot be opened again; when the image cannot be read only when it is
  opened again, the drive is empty and the INI keeps the path and the
  previous protection. Write-protecting a Quick Disk or floppy drive that
  writes saves its unsaved changes first (refused when that fails);
  unprotecting in direct mode needs the file to open for writing
  (refused for a locked file or one made read-only after inserting; a
  file read-only already at insertion only stores the choice and keeps
  the drive protected). A storage mode switch without
  "Save" from cached saves first (refused when that fails). Inserting a
  Quick Disk image over an inserted one closes and saves the current one
  first. Choosing a RAM disk backup file that exists but cannot be read
  (locked, no read permission) is refused and nothing changes; an
  unreadable backup at startup is connected as `snapshot` (detached, not
  written) so FFh memory never overwrites it.
- `emu_media_state` shows whether each RAM disk writes to its file: the
  list `ramdisk` has `{device, path, file}` for `mz1r18`, `unicard` (the
  RAM disk of the card), `pezik_68` and `pezik_e8`, with `file` =
  `written`, `none` (not connected or without a file), `snapshot`
  (backup detached after a snapshot load, or unreadable at startup),
  `shared_file` (another medium
  writes to the file, this one keeps changes in memory only) or
  `read_only` (card image read-only or Read-only SD).
  `unicard_ramdisk_refused` is the image the card refused to attach
  ("" = none). The card's RAM disk that yielded to a Quick Disk or a
  floppy drive at start or snapshot load stays `shared_file` while the
  card holds the image, even after that medium leaves: the file may
  have newer data, so writing does not resume on its own.
  `emu_periph_attach(kind="unicard")` adds `warning` to its result when
  the card refused its RAM disk image or its RAM disk keeps changes in
  memory only.
- `emu_media_insert(slot="qd")` accepts a Quick Disk image in the MZQ
  format and in the QDF format (16-byte header `-QD format-`, the raw
  track of the disk). The format is recognized by the header, not by
  the extension. A QDF is used as a track, without a conversion, and the
  emulated program can write to it like to an MZQ (see
  `emulator://docs/quickdisk`); `ro: true` write-protects it. A write to
  a protected disk ends with the write-protect state of the drive (SIO
  RR0 CTS = 0). A QDF file larger than 331 848 bytes, or with the header
  alone, is refused (the call fails, the drive stays empty and
  `emulator://periph/qd` shows `readonly: false`, `fs_readonly: false`).
- Bundled Python wrapper: any tool result may carry `restarted: true`
  and `restart_reason` (a failed call: error text ending with
  `[restarted: true; ...]`). It means the previous backend ended
  unexpectedly and this call started a fresh emulator (pipe mode: RAM,
  registers, breakpoints and inserted media are back to defaults) or
  reconnected (TCP mode: the GUI emulator keeps its own state).
  `emu_status` reports the reason as `last_exit` until then.
