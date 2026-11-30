---
title: Time travel - step back while debugging or while a replay plays
description: How to undo steps of the CPU (emu_step_back, the exact inverse of emu_step_into) while debugging (the background history) or while a recorded replay plays, where the history starts and ends (emu_history_info, history_begin, cuts and their reasons), the past and on_history_change, emu_history_config, step numbers (time.step), what a step is (interrupt acceptance, LDIR, HALT), breakpoints and tools during a step back, costs, limits.
---
# Time travel: step back

Recipe for an AI client that stepped past the interesting place, or wants
to see what happened just before a breakpoint.

## What a step back is

`emu_step_back(count=1)` undoes the last step. One step is exactly what
`emu_step_into` does: one instruction (one iteration of `LDIR` and the
other block instructions, 4 T in `HALT`, a chain of `DD`/`FD` prefixes
with its opcode), together with an interrupt accepted right after it.
N steps forward and N steps back end in the same state: time, registers,
memory, chips (`emu_machine_hash` is the same).

Every boundary between steps has a **step number**: `time.step` in
`emu_state_observe`, `position.step` in the answers below, `start_step`
and `stop_step` in stop records (`emu_get_stop_history`), `step` in the
`step_done` event. Every step forward adds 1; a reset of the machine does
not zero it; a snapshot keeps it.

How it works: the emulator loads the nearest checkpoint of the history
whose step number is not after the target, replays to the target at MAX
SPEED with user breakpoints suppressed and executes the last instruction
like a Step Into. It is one run (one `run_seq`, one stop record with
reason `step_back`). The emulator must be paused (`emu_pause` first).

## Where it works: two kinds of history

**Background history while debugging** (`history.source` `history`): the
emulator keeps the inputs (keyboard, joystick, reset, autotype, tape
control, debugger writes at a frame boundary) and checkpoints in memory
while the debugger is active. INI `[REPLAY] history` = `OFF`, `DEBUGGER`
(default: while the debugger is active, e.g. the Debugger window is open
or a client activated it) or `ALWAYS`; `emu_history_config(enabled=True)`
keeps it running for an MCP client also without the debugger. Nothing is
refused because of it: a change it cannot replay **cuts** the history,
which then starts again at that point (see Cuts).

```
emu_history_config(enabled=True)         # once, if the debugger is not active
emu_run_until_addr(addr=0x4321)          # or a breakpoint, emu_wait_stop
r = emu_step_back(count=5)               # 5 steps before 4321h
emu_state_observe()                      # registers, memory there
emu_step_into()                          # and forward again
```

**A playing replay** (`history.source` `mzr_play`, `emu_replay_play`, also
paused after load with `pause_after_load`). Recording or playing a replay
stops the background history (`off_reason` `mzr`); it starts again when
the replay ends. A playback that deviated (a write changed the machine
during playback, `deviated` in `emu_replay_status`) cannot step back.

Without either, `emu_step_back` answers `stop_reason: "history_begin"`
with `history_reason` = why: `disabled` (history off), `freeze` (Freeze
Bytes are set: no history while they are), `plotter` (the MZ-1P16 plotter
is active), `waiting` (autotype or a tape recording runs; the history
starts when it ends), `mzr` (a replay is recorded), `deviated`,
`no_history`. It does not move.

## Answer

```
{"done": true, "stop_reason": "step_back", "history_reason": "",
 "moved": true, "steps_done": 5, "requested": 5, "flags": [],
 "cost": {"replayed_steps": 812, "elapsed_ms": 0.9, "short_checkpoint": false},
 "position": {"step": 1234567, "t": 98765432, "frame": 210, "frame_ticks": 12345},
 "pc": 17185, "run_seq": 42,
 "history": {"source": "history", "available": true, "reason": "",
             "begin_step": 1000000, "begin_t": 70000000, "frame": 30,
             "end_frame": 600, "checkpoints": 13, "busy": false,
             "past": true, "begin_reason": "start", "end_step": 1234572, ...}}
```

- `stop_reason`: `step_back` = landed on the target; `history_begin` =
  the start of the history was reached (`steps_done` tells how far it
  went, `moved` false = nothing happened); `interrupted` = something else
  stopped the run first (you paused it); `diverged` = landed after the
  target (should not happen; report it).
- `flags`: `int_ack` = the undone steps contained an accepted interrupt.
  With `count` 1 from the first instruction of an interrupt routine you
  land before the instruction that was followed by the interrupt (the
  state between that instruction and the acceptance is not a stop point,
  the same as for `emu_step_into`).
- `done: false`: the landing did not come within `timeout_ms` (default
  5000); wait with `emu_wait_stop(run_seq=...)` and read the position with
  `emu_history_info`.

## History

`emu_history_info()` tells whether stepping back is possible and where the
history starts (`begin_step`, `begin_t`). For the background history it
also tells `setting`, `active`, `past`, `at_end`, `begin_reason` (why the
current history started: `start` or the reason of the last cut),
`end_step` / `end_t` (the end: the newest point the history knows),
`at_end` (the position is at the end: live, or in the past exactly at
`end_step`),
`bytes` / `budget_bytes` (memory of its checkpoints, INI
`history_budget_mb`, 64 MB; older checkpoints are thinned out), `interval`
(frames between checkpoints, INI `history_interval`, 50) and `cuts`.
`emu_replay_status` has the same object as `history`; its `mode` stays
`off` while only the background history runs.

## Cuts

The background history cannot replay these; each ends it and a new one
starts right there with `begin_reason`:

| Reason | What |
|--------|------|
| `state_changed` | a write to memory, registers, CPU flags or ports, or input, from the debugger or MCP in a pause **between** frame boundaries (e.g. after a step or a breakpoint); also commands that load programs (`emu_media_run_mzf`, `emu_media_load_mzf`, ...) |
| `device_changed` | media inserted or ejected, peripherals, the tape opened, edited or saved, the CMT hack choosing a file, a change through the Devices menu |
| `settings_changed` | settings, platform, CMT hack setting, autotype delays changed while autotype runs |
| `snapshot_loaded` | Load Snapshot, Quick Load, `emu_snapshot_load*` |
| `bp_action` | a breakpoint action `poke` or `set` |
| `media_written` | the program wrote to a floppy, Quick Disk, IDE8, or started a tape recording into a file |
| `reset` | a reset that the history did not record (in a pause, from the debugger, starting an MZF) |
| `unicard_sd`, `qdisk_virtual`, `printer` | a write to the Unicard SD card, to a virtual Quick Disk directory, printer output into a file |

A write while the emulation runs (applied at the next frame boundary) and
a write in a pause **at** a frame boundary (after `emu_run(frames=N)`) are
recorded, no cut: a step back over them repeats them. A reset while
running is recorded too.

A step back cannot cross a cut: it stops at `begin_step` with
`history_begin`.

## The past

After a step back on the background history the machine is **in the
past** (`past` true): the history is played back from memory, live input
(keyboard, joystick) is ignored. Continue (`emu_resume`, `emu_run`) replays
to `end_t` and goes on live at the next frame boundary after it; the
history then grows again. Breakpoints work normally while it replays.

A change in the past drops the history after this point (`end_step`
becomes `now`) and goes on live from here; the history before it stays.
Commands that change the machine are **refused** there unless they say
they agree:

```
emu_mem_write(addr=0x4000, data_hex="00", on_history_change="truncate")
# or once, then any commands:
emu_history_config(truncate_here=True)
```

The error without it names `on_history_change`. In the GUI such a change
is done without asking.

## Moving on the history

`emu_replay_goto(t=...)` works on the background history too (not with
`frame`): a time between `begin_t` and `end_t`. Forward (in the past) it
replays to the time; backward it loads the nearest checkpoint of the
history and replays from it (the machine goes into the past, the
instruction and stack history are emptied as after a step back).
`emu_replay_goto(t=history.end_t)` goes back to the end and stays paused
there with `at_end` true; Continue then goes on live. A time outside the
history is refused ("before the start" / "after the end of the
history"). Moving in the past (goto, step back, Continue) changes nothing
and needs no `on_history_change`.

## Recipes

**Back from a breakpoint:** let it run with the debugger active (or
`emu_history_config(enabled=True)`); when a breakpoint stops it,
`emu_step_back(count=N)` and inspect. `emu_step_into` goes forward again.

**What happened before a crash:** when the program ends up somewhere
wrong, pause, `emu_history_info()` (how far back it goes, `begin_reason`),
step back in large counts (`count=10000`) until the state is still good,
then forward with `emu_step_into` / `emu_run_until_addr` to find the
instruction that broke it.

## Things to know

- **Breakpoints** do not stop a step back and their actions do not run
  (hit counters stay). Stepping forward afterwards uses them normally.
- **Tools after a step back:** the instruction history and the stack
  history are emptied (they belonged to the undone future) and fill again
  as you step. The shadow call stack returns with the state: with the
  call stack on (GUI, `--callstack` or INI `[CALLSTACK] active`) every checkpoint keeps a copy,
  so after a step back `emu_callstack_get` shows the same frames as a
  forward stop at that point. A checkpoint taken with the call stack off
  (or a replay from the start) cannot do that: the stack is emptied and
  answers `partial: true` (frames from before the jump are missing) until
  a machine reset. The RAM write log is emptied, as after any snapshot
  load.
- **Screen:** after a step back the screen shows the state at the landing
  point, including a frame drawn half way (palette and border changes in
  the middle of a frame are kept).
- **Cost:** one load of a checkpoint (a few ms) plus replaying from it.
  The first step back after a run replays up to one checkpoint interval
  (50 frames by default); on the way it keeps a short checkpoint about
  2000 steps before the target, so the following steps back replay only
  a few thousand steps. `cost` in the answer of `emu_step_back` shows the
  replayed steps.
- **Unicard clock:** while the background history runs, the Unicard RTC
  counts from the host time at its start plus the emulated time (as in a
  recording); the joystick is read once per frame.
- **Media (replay):** a checkpoint taken before a write to a disk, Quick
  Disk, IDE8 or tape file cannot be used; the step back then replays from
  the start of the recording (as `emu_replay_seek` does).
- `mode` other than `into` (step back over a call, out of a routine) is
  not available yet.
