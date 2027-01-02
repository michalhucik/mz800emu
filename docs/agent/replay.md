---
title: Replay - record inputs once, repeat the run exactly
description: How to record a run (keys, joysticks, resets, tape control, debugger writes, the mounted disks and tape) into a .mzr file and play it back exactly in the same or a new process - repeat a bug with other breakpoints, trace or ramlog, go back to a checkpoint while recording, jump to a frame while playing, find the first frame where two runs differ, check a run in CI (--replay-verify, exit code 4).
---
# Replay: record inputs once, repeat the run exactly

Recipe for an AI client that has found a situation worth repeating (a
bug, a crash, a glitch) and wants to repeat exactly the same run with
other observation tools, or to keep it as a regression check.

## What a replay is

A `.mzr` file = a complete start snapshot (always with the RAM disk) +
every input change at a frame boundary + SHA-256 hashes of the state
every N frames. Playback loads the snapshot, applies the same inputs at
the same places and compares the hashes; it stops at the first frame
whose state differs. The emulator core is deterministic from the same
state with the same inputs (also in a new process and in MAX SPEED), so
a replay repeats the run instruction for instruction.

Two limits come from the 20 ms sound timer, which steps the PSG and
whose period in emulated time follows the custom speed setting:

- Play a recording at the custom speed it was recorded at (MAX SPEED is
  fine, it does not change the period). At another speed the PSG state
  differs sooner or later and the playback stops with `state differs at
  frame N (periph)`; which frame depends on the hash interval.
- A recording whose start snapshot has no `speed_sync_ticks` key in
  `hw/gdg.xml` (older versions; the version number in the file does not
  tell them apart) does not hold the phase of that timer. The phase
  then stays as the playing process has it, so the process must be
  prepared the same way as the recording one: the same speed changes
  for the same number of frames before `emu_replay_play`. This also
  holds for a recording made at a steady 100 %: a player that ran at
  another speed earlier has a different phase. Otherwise the playback
  stops with `state differs at frame N (periph)` at the first hashed
  frame. The safe way is a fresh process, the same speed preparation
  without any frame shortened by the CKSW bit (MZ-800), then
  `emu_replay_play`. If the player did run short frames before, their
  effect on the phase is taken out when such a file is loaded, but only
  when the custom speed was set before the first short frame and not
  changed afterwards; a speed change between or after the short frames
  leaves a phase that cannot be reconstructed, and the playback may stop
  at the first hashed frame. Recordings with the key restore the phase
  from the file.

Recorded: keyboard matrix (GUI keyboard, virtual keyboard, `emu_input_*`
and `emu_input_send_keys*` together), joysticks (host joystick read once
per frame, numeric keypad, MCP), resets, autotype, tape control
(`emu_cmt_play`, `_play_paused`, `_stop`, `_pause`, `_eject`,
`emu_cmt_tape_seek`, `emu_cmt_tape_step`, `emu_cmt_record`,
`emu_cmt_new_tape`, the Virtual CMT window), files chosen in the CMT hack dialog,
debugger writes (`emu_mem_write`, `emu_mem_write_force`, region writes,
`emu_set_register`, CPU flags, `emu_io_write`, `emu_irq_inject`,
`emu_nmi_inject`), key codes for the Unicard queue (`emu_unicard_rkey`,
event `"k":"dbg","cmd":"unicard_rkey"`). Stored at the start: contents of all mounted disks
(FDC, FDC1, Quick Disk, IDE8, GIDE) and the tape with its block and speed
settings, up to 64 MB together (a larger image only as SHA-256: the
playback needs the same image mounted). `warning` in the result of
`emu_replay_record_start` names a writable IDE8 disk stored only as a hash:
copy its image file now, before the program writes to it, and insert the copy
for the playback. The recording does not start when two disks (IDE8, GIDE)
hold the same file and one of them can write to it. The Unicard clock runs from the
emulated time: manifest `rtc_base` (host local time at the start) and
`rtc_utc_offset` (offset of the host time zone from UTC in seconds, missing
= 0); the NTP time of card 0.37 (host UTC plus its `TIMEZONE`) comes from
them, so a playback sets the same card clock. Hashed parts: `cpu` (registers and hidden Z80 state),
`ram`, `memext`, `vram`, `pcg`, `periph` (CTC, PIO 8255, Z80 PIO, PSG,
GDG, VRAM controller, floppy and Quick Disk controllers; with a QDF in the
drive also the track state: head movement, transmitter, CRC in progress;
with the GIDE card connected also the state of the card, without the image
paths) and the emulated time. The contents of the disks are not hashed; a Quick
Disk can be compared with `emu_qd_save_as` at the same frame (before the
playback ends, then the drive gets its own image back).

Playback works on copies of the media: the program may write to a disk
or record to tape, the original files and the INI do not change, after
the playback the media from the INI are mounted again. A connected ROM
Disk is stored whole (media item `romdisk`, never hash only; too large =
the recording does not start) and such a `.mzr` has format version 2,
which older builds refuse (`emulator://docs/romdisk`). With the GIDE card
connected the format version is 3 (also without a disk): a writable image is
never hash only (too large = the recording does not start;
`emulator://docs/gide`).

After the playback, also a stopped, deviated or failed one, the floppy disks,
Quick Disk, IDE8 and GIDE disks are inserted again but **write-protected**:
`ro_until_reset` true in `emu_media_state`, `outcome_message` ends with "the
disks are write-protected until you reset the machine". The machine is in the
state of the replayed program and its next write could damage the images.
`emu_reset` ends the protection of all of them, `emu_media_insert` of the
inserted one; loading a snapshot, a reset made by the program or the Unicard
and the INI do not. Do not load a snapshot saved during or after the playback
once you have reset the machine, unless the images are copies: the protection
is gone then. A `.mzr` without a media list is refused ("the replay has no list
of inserted media, it cannot be played safely"); only development builds before
October 2026 wrote such files, 2.0.7 and newer always store the list.

Not recorded: Unicard SD directory (warning), Quick Disk in directory
mode (warning), INI settings. Snapshot load, inserting or ejecting media,
inserting another tape, tape speed and polarity (`emu_cmt_set_*`,
`emu_cmt_tape_set_block_speed`), the CMT hack switch and Direct load
(`emu_cmt_hack_set`, `emu_cmt_load_directly`), settings tools,
`emu_cmt_save` and the tape edits
(`emu_cmt_tape_delete_blocks`, `emu_cmt_tape_move_block`,
`emu_cmt_tape_import`, `emu_cmt_tape_analyze` with `apply` "add" or
"replace", `emu_cmt_tape_info` with `set`, `emu_cmt_tape_convert_block`)
are refused while recording; reading tools (`emu_cmt_tape_analyze`
without apply, `emu_cmt_tape_info` without `set`, `emu_cmt_tape_check`)
stay allowed. While
playing, inserting and ejecting media and attaching and detaching peripherals
is refused (`command media_eject is not allowed while a replay is played`):
the machine works on copies and the change would be lost at the end.
`emu_cmt_save` and `emu_cmt_record` with a path are refused too
(`Saving the tape is not allowed while a replay is played`, `Recording to
a file is not allowed while a replay is played`): they would write your
files from the playback's tape; the tape edits fail as well (`The tape
cannot be edited while an input replay is recorded or played`), and so
do `emu_cmt_hack_set` and `emu_cmt_load_directly` (`The loading mode
cannot be changed while an input replay is recorded or played`);
`emu_cmt_record` without a path is allowed
(the playback is marked deviated, no file is written) and
`emu_cmt_export_block` and `emu_cmt_export_tape` stay allowed (an
explicit export of what you see).
A tape with
unsaved changes (or without a file) is stored in the replay as an image
from memory; when it does not fit into the rest of the 64 MB, the start
of the recording is refused with `Tape with unsaved changes is too large
for an input recording; save the tape first` (only a hash would be
stored and the playback could not get the tape). The 0x18 blocks of an
opened WAV file keep their WAV type (Invert WAV signal option) in the playback. Going back to a checkpoint returns the tape exactly: it
removes the blocks a recording to tape appended after it, restores the
previous last block byte for byte, the unsaved-changes flag and the file
name (a recording with a tape file extension saves the tape at STOP), and
a checkpoint taken without a tape ejects a tape created later by
recording or `emu_cmt_new_tape` - silently, without dialogs, without
writing files and without reporting a discarded recording. A checkpoint
during a recording carries the recording and continues it; it is skipped
while a long recording to tape runs (edge buffer over 1 MB).

## Recipe: record a bug, then investigate it with other tools

1. Bring the machine to the start point (load a program, a snapshot),
   pause at a frame boundary: `emu_run(frames=1)`.
2. `emu_replay_record_start(path="bug.mzr")`.
3. Drive the program: `emu_input_send_keys_with_delays`, `emu_run`,
   writes. Until the bug shows.
4. `emu_replay_record_stop()` - `outcome: "recorded"`.
5. Repeat as often as needed, each time with other tools:
   ```
   emu_replay_play(path="bug.mzr", pause_after_load=true)
   emu_bp_add(...)            # or emu_ramlog_start, emu_trace_start ...
   r = emu_resume()
   emu_wait_stop(run_seq=r["run_seq"])   # a breakpoint, or reason "replay_end"
   ```
   Breakpoints that only observe (`log`, `mark`, trace, ramlog, CDL)
   keep the replay valid. A breakpoint `poke` / `set`, `emu_mem_write`
   or Freeze Bytes during playback mark it `deviated` (it goes on, the
   hashes are no longer checked) - `emu_replay_status` shows it. Tape
   tools that would write your files are refused during playback
   (`emu_cmt_save`, `emu_cmt_record` with a path).

## Recipe: go back and try another way (rewind)

Checkpoints are on by default: the machine state in memory every 50
frames (`checkpoint_interval` of `emu_replay_record_start`; 0 = off).
At most `checkpoint_count` (60) of them and `checkpoint_budget_mb` (64 MB)
are kept: above either limit older checkpoints are thinned out (the 16
newest stay one interval apart, the gaps grow into the past, the first
one stays). `emu_replay_status().checkpoints` shows `count`, `short`,
`first_frame`, `last_frame`, `bytes`, `budget_bytes`.

```
emu_replay_record_start(path="try.mzr")
emu_run(frames=600)              # play on ... a wrong move at about 560
emu_replay_rewind()              # back to the checkpoint 550, paused there
emu_replay_rewind()              # once more: 500
emu_replay_rewind(frames=300)    # or: the newest checkpoint >= 300 frames back
emu_input_send_keys_with_delays(...)   # another way from there
emu_replay_record_stop()         # the file holds only the final path, rerecord_count = number of rewinds
```

A rewind past a write to a disk (FDC, Quick Disk, IDE8, GIDE), the start of a
recording to tape with a file path, or a tape eject is refused (`a disk
or the tape was written or ejected after frame N`): checkpoints do not
hold media contents and the user files are never overwritten. A recording
to tape without a path is not a media write: going back removes what it
appended. No checkpoint is taken while autotype runs (nor during a long
tape recording, see What a replay is).


## Recipe: jump to a frame while playing (seek)

```
emu_replay_play(path="bug.mzr", pause_after_load=true)
s = emu_replay_seek(frame=12000) # runs at MAX SPEED, seeking: true, run_seq
emu_wait_stop(run_seq=s["run_seq"])  # reason "replay_seek", paused at frame 12000
emu_bp_add(...); emu_resume()    # investigate from there
emu_replay_seek(frame=11500)     # back: from a checkpoint of this playback
```

A seek back without a usable checkpoint (before the first one, or past
a media write) starts the playback from the beginning with clean media
copies and runs to the frame - always correct, only slower. The hashes
are checked during the seek; breakpoints stay active and may stop it
early (then `seeking` stays true and the seek goes on after
`emu_resume`). `emu_replay_rewind` while playing = a seek to the
previous checkpoint. Checkpoints are not in the `.mzr` file: a new
process collects its own while it plays.

Wait with the `run_seq` from the answer of `emu_replay_seek` /
`emu_replay_rewind`: the seek starts only after the answer, so
`emu_wait_stop()` without `run_seq` may still return the previous stop.
No `run_seq` in the answer = no run, the emulator already stands at the
target. The same holds for `emu_replay_play` without `pause_after_load`:
take `run_seq` from `emu_get_state` before it and wait for that number + 1.

Typical use after a desync: the playback ends at the desync frame N;
play again with `pause_after_load`, `emu_replay_seek(frame=N-50)`, then
step with trace or ramlog to the difference.

## Recipe: the state at any moment (goto)

`emu_replay_goto` jumps the playing replay to a time and returns the
state there in the shape of `emu_state_observe`. Record the inputs once,
then ask about any instruction as often as you like:

```
emu_replay_play(path="bug.mzr", pause_after_load=true)
s = emu_replay_seek(frame=900); emu_wait_stop(run_seq=s["run_seq"])
emu_trace_start("cputrack", regs=True)     # trace of the part you study,
emu_run(frames=20)                         # recorded during playback
emu_trace_stop("cputrack")
rows = emu_trace_read("cputrack", filter={"pc_from": 0xC000, "pc_to": 0xC0FF})
emu_replay_goto(trace={"seq": 123456, "at": "before"},
                observe={"windows": [{"addr": 0xD000, "len": 40}]})
# -> state before record 123456: registers, the screen line, trace_check
```

- Targets: `t` (GDG ticks: the `t` column of `emu_trace_read`,
  `time.ticks` of `emu_state_observe`, `stop_ticks`, `Cycle` of
  breakpoint conditions), `frame` + `frame_ticks` (absolute, as in
  `emu_state_observe`; the tick is counted from the real start of that
  frame, so both forms land on the same point even after frames
  shortened by the CKSW bit of the MZ-800; a tick at or beyond the end
  of the frame returns `reached: false` with `out_of_range: true`; the
  stop record of that run carries `out_of_range: true` as well, so the
  result is also available after a deferred `emu_wait_stop(run_seq)`,
  and its reason is `replay_goto_out_of_range` instead of `replay_goto`
  (or stays `replay_end` when the run ended at the end of the
  recording); a target before the start point of the recording is
  refused), or `trace`
  `{seq, at}` (`before` = state before
  the record, `after` = after it) on the current cputrack segment without
  a PC filter. The playback produces the same trace as the original run,
  so a trace recorded during playback is a valid map of the replay.
- The stop is the start of the first instruction whose time is >= the
  target (`exact` = an instruction started exactly there). An interrupt
  acknowledge is not a stop point: a target right before it returns the
  state after the acknowledge (`after_int_ack: true`).
- On a register trace (`regs=True`) the answer has `trace_check`
  (`match`, `mismatch` `{reg: [expected, got]}`): registers of the trace
  against the reached state.
- The jump starts from the nearest usable checkpoint (`seek_from`
  `checkpoint` with `seek_from_frame`, `restart`, or `none` for a target
  ahead in the current frame). `checkpoint=true` saves a checkpoint at
  the frame boundary where the approach starts, so further jumps nearby
  are fast; newer checkpoints stay.
- User breakpoints are suppressed during the jump (they neither stop it
  nor run their actions, no `bplog` lines); `breakpoints="keep"` keeps
  them (`stopped_by: "breakpoint"`). A running trace keeps recording; the
  time jump starts a new chunk, so its `t` column stays right.
- The answer waits up to `timeout_ms` (default 20000). `done: false`
  means the jump still runs: `emu_wait_stop(run_seq=...)` (reason
  `replay_goto`), then `emu_state_observe`.
- Errors: no playback, a target before the start or after the end of
  the replay, a trace record outside the current segment.

Stepping back by single steps (the exact inverse of `emu_step_into`)
while a replay plays or while debugging without a replay (the background
history, which recording or playing a replay stops):
`emulator://docs/time_travel` (`emu_step_back`).

## Recipe: when did a condition first hold

Go to the start of the interval, then run with a condition-only
breakpoint and a deadline:

```
emu_replay_goto(t=t_from)
emu_bp_create_with_init(addr=0, fields=["type","expr","enabled"],
                        values={"type": "GLOBAL", "expr": "HL == 0xC000", "enabled": True})
r = emu_resume(deadline_ticks=t_to - t_from); emu_wait_stop(run_seq=r["run_seq"])
# reason "breakpoint" = first instruction start with HL == C000h;
# "deadline" = the condition did not hold in the interval
```

The condition (`expr`, see `emulator://docs/bp_dsl`) may test memory too
(`[0x2000] == 0`), which a register trace cannot answer.

## Rules while recording

| Situation | What happens |
|-----------|--------------|
| write while running | taken at the frame boundary, recorded with position `d` |
| write while paused at a frame boundary (after `emu_pause` sent while running, `emu_run(frames=N)`, a deadline, or right after the start) | recorded with position `p` |
| write while paused **between** boundaries (after a step, a breakpoint, `emu_run_until_addr`) | refused: "changes the machine in a pause between frame boundaries" - run to a boundary first (`emu_run(frames=1)`) |
| keys (`emu_input_*`, HID scripts) | taken from the key matrix at each frame boundary; in a pause only at a boundary |
| tape control (`emu_cmt_play`, `_play_paused`, `_stop`, `_pause`, `_eject`, `emu_cmt_tape_seek`, `emu_cmt_tape_step`, `emu_cmt_record`, `emu_cmt_new_tape`) | recorded as a `cmt` event like a debugger write (running: `d`, pause at a boundary: `p`, refused between boundaries) |
| `emu_snapshot_load*`, `emu_media_*` (except `emu_media_state`), `emu_cmt_open`, `emu_cmt_set_*` (speed, pulses, polarity, boost, MZF size check), `emu_cmt_hack_set`, `emu_cmt_load_directly`, `emu_cmt_tape_set_block_speed`, `emu_cmt_save`, the tape edits and the changing tape tools (`emulator://docs/cmt_workflow`, What is refused when), `emu_settings_set`, `emu_platform_set`, `emu_periph_*`, `emu_memmap_set`, `emu_io_read`, `emu_freeze_add` | refused: "is not allowed while recording a replay" |
| reset (`emu_reset`, F12) | taken at the next frame boundary (in a pause at a boundary at once) |
| breakpoint action `poke` / `set` | not recorded; warning in the manifest |

The refusal text comes inside the error of the tool
(`... [MEM_WRITE failed]`). Steps, breakpoints, trace and reads work as
usual while recording.

## Finding where two runs differ

Playback reports the first frame with a hash difference: `emu_wait_stop`
returns `reason: "replay_desync"`, `emu_replay_status` gives
`outcome_frame` and `desync_parts` (`cpu`, `ram`, `memext`, `vram`,
`pcg`, `periph`, `time`). The emulation is paused at that frame boundary - read
memory and registers there. For a finer search record with a smaller
`hash_interval` (down to 1 = every frame).

`inputs.jsonl` inside the `.mzr` (ZIP) is text: removing or moving one
event and playing back shows what that input changed. Lines:
`{"f":frame,"at":"b"|"d"|"p","k":"kbd","m":[10 column bytes]}`,
`"k":"joy","p":port,"s":state`, `"k":"autotype"`, `"k":"reset"`,
`"k":"cmt","op":"play"|"pause"|...,"v":value`, `"k":"cmthack","media":K`,
`"k":"unicard_net","e":"link"|"conn"|"fail"|"data"|"close"|"dns"|"dnsfail"|"sent","c":id,"v":value`
(Unicard network fact at the frame boundary, `"d"` = received bytes in base64
only for `data`; playback takes the facts from the recording and opens no
socket; plugging or unplugging the network cable while recording is a `link`
fact, while playing it is refused; manifest `unicard_net_cable`, missing = 0,
`unicard_net_state` and `unicard_net_dhcp` (the `net_dhcp_*` INI settings of
the recording, `{"ip":"a.b.c.d","netmask":..,"gateway":..,"dns":..,"dns2":..}`;
playback gives the card these instead of the INI, missing = the default
values); network data over 64 MB end in a warning and a network outage),
`"k":"dbg","cmd":"mem_write_checked","args":{...}`, last
`{"f":N,"k":"end"}`. Edits from the PCG Editor window (MZ-1500) and writes of
`emu_pcg_chars_write` are recorded as
`"k":"dbg","cmd":"regions_write_multi","args":{"items":[{"kind":..,"sub_id":..,"offset":..,"data":"<hex>"},...],"refresh":0|1}`
(one event per write of the window or per call of the tool, with all three planes of the
characters written). Edits from the Character Generator window (CG-RAM on the MZ-800, RAM of the
PCG-700 card on the MZ-700) are recorded the same way, one `regions_write_multi` event per write
of the window with `"refresh":1`. So are writes to the CG-ROM (region `cgrom`, from that window,
the Memory Browser or `emu_region_write`); the start snapshot carries an edited CG-ROM. The
hashed parts do not include the ROM, so `--replay-verify` notices a CG-ROM that differs only
when a program read of it changes the hashed state; compare `emu_region_read` of `cgrom` or `emu_machine_hash` part `rom`.

## CI check without an MCP client

```
mz800emu --headless --replay bug.mzr --replay-verify --result-json result.json
```

Exit code 0 = every hash matched (`reason: "replay_end"`), 4 = the state
differs (`reason: "replay_desync"`, `replay.outcome_frame`,
`replay.desync_parts`), 3 = the replay cannot start (other platform or TV
system, a joystick port or the CMT hack set differently, an image that
is not stored in the replay and differs). `--replay-record
FILE --exit-after-frames N` records a run of the command line. See
`emulator://docs/unattended_runs`.

## Status fields

`emu_replay_status()`: `mode` (`off` / `recording` / `playing`),
`frame`, `frames` (length of the played / last played replay), `events`,
`hashes`, `hash_interval`, `warnings`, `deviated`, `deviation`, `path`,
`outcome` (`none`, `recorded`, `ended`, `desync`, `stopped`, `error`),
`outcome_frame`, `outcome_message`, `desync_parts`, `rerecord_count`,
`seeking`, `seek_target`, `goto_active`, `goto_target_t` (the running
or last `emu_replay_goto`), `checkpoints` (`interval`, `capacity`,
`count`, `short`, `first_frame`, `last_frame`, `bytes`, `budget_bytes`;
`bytes` counts memory pages shared by several checkpoints once, `short`
are the checkpoints a step back keeps inside a frame near the position,
seek and rewind do not use them).
