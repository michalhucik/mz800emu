---
title: Time travel - step back while a replay plays
description: How to undo steps of the CPU (emu_step_back, the exact inverse of emu_step_into) while a recorded replay plays, where the history starts and ends (emu_history_info, history_begin), step numbers (time.step), what a step is (interrupt acceptance, LDIR, HALT), breakpoints and tools during a step back, costs, limits.
---
# Time travel: step back while a replay plays

Recipe for an AI client that stepped past the interesting place, or wants
to see what happened just before a breakpoint, while a recorded run
(`.mzr`, see `emulator://docs/replay`) plays.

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

How it works: the emulator loads the nearest checkpoint of the playback
whose step number is not after the target, replays to the target at MAX
SPEED with user breakpoints suppressed and executes the last instruction
like a Step Into. It is one run (one `run_seq`, one stop record with
reason `step_back`).

## Where it works

Only while a replay is playing (`emu_replay_play`, also paused after load
with `pause_after_load`). Without one, or when the playback deviated
(a write changed the machine during playback, see `deviated` in
`emu_replay_status`), `emu_step_back` answers `stop_reason:
"history_begin"` with `history_reason` `no_history` or `deviated` and does
not move. The emulator must be paused (`emu_pause` first).

```
emu_replay_play(path="bug.mzr", pause_after_load=True)
emu_run_until_addr(addr=0x4321)          # or a breakpoint, emu_wait_stop
r = emu_step_back(count=5)               # 5 steps before 4321h
emu_state_observe()                      # registers, memory there
emu_step_into()                          # and forward again
```

## Answer

```
{"done": true, "stop_reason": "step_back", "history_reason": "",
 "moved": true, "steps_done": 5, "requested": 5, "flags": [],
 "cost": {"replayed_steps": 812, "elapsed_ms": 0.9, "short_checkpoint": false},
 "position": {"step": 1234567, "t": 98765432, "frame": 210, "frame_ticks": 12345},
 "pc": 17185, "run_seq": 42,
 "history": {"source": "mzr_play", "available": true, "reason": "",
             "begin_step": 1000000, "begin_t": 70000000, "frame": 30,
             "end_frame": 600, "checkpoints": 13, "busy": false}}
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
history starts: `begin_step` is the step number at the start of the
playback; `end_frame` the length of the recording in frames. A step back
past the start stops at the start.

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
  The first step back after a run replays up to `checkpoint_interval`
  frames (50 by default); on the way it keeps a short checkpoint about
  2000 steps before the target, so the following steps back replay only
  a few thousand steps. `cost` in the answer of `emu_step_back` shows the
  replayed steps.
- **Media:** a checkpoint taken before a write to a disk, Quick Disk, IDE8
  or tape file cannot be used; the step back then replays from the start
  of the recording (as `emu_replay_seek` does).
- `mode` other than `into` (step back over a call, out of a routine) is
  not available yet.
