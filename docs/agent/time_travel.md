---
title: Time travel - step back while debugging or while a replay plays
description: How to undo steps of the CPU (emu_step_back, the exact inverse of emu_step_into) while debugging (the background history) or while a recorded replay plays; step back over / out, emu_run_back_to, emu_reverse_continue, emu_last_write, bookmarks and emu_history_back; where the history starts and ends (emu_history_info, history_begin, cuts and soft boundaries), the past and on_history_change, emu_history_config, step numbers (time.step), what a step is (interrupt acceptance, LDIR, HALT), breakpoints and tools during a step back, costs, limits.
---
# Time travel: step back

Recipe for an AI client that stepped past the interesting place, or wants
to see what happened just before a breakpoint.

## Commands

| Command | Does | Moves the machine |
|---------|------|-------------------|
| `emu_step_back(count, mode="into")` | undo `count` steps (exact inverse of `emu_step_into`) | yes |
| `emu_step_back(mode="over")`, `mode="out"` | mirror of `emu_step_over` / `emu_step_out` | yes |
| `emu_run_back_to(addr)` | last pass of `addr` before now | yes |
| `emu_reverse_continue()` | last breakpoint hit before now | yes |
| `emu_last_write(addr, len)` | who wrote to the range last, and when | no (`seek=True`: yes) |
| `emu_history_bookmark(action, name)` | name a position (`set`), `list`, `delete`, `goto` | `goto`: yes |
| `emu_history_back()` | back to the position before the last command that moved the machine | yes |
| `emu_history_info()` | where the history begins and ends, axes, the position | no |
| `emu_history_config(...)` | switch the history on, budget, interval, `truncate_here` | `truncate_here` cuts the future |
| `emu_history_get()` | the last 32 instructions; each row has `step` and `t` | no |

All but `emu_history_info`, `emu_history_config` and `emu_history_get`
need a paused emulator. Moving commands answer with `done`, `run_seq`,
`stop_reason`, `moved`, `flags`, `cost`, `position` and `history`
(section Answer); `emu_history_back` and bookmark `goto` push nothing,
the others push the position they left (up to 32).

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
| `state_changed` | a write to memory, registers, CPU flags or ports, or input, from the debugger or MCP in a pause **between** frame boundaries (e.g. after a step or a breakpoint); also commands that load programs (`emu_media_run_mzf`, `emu_media_load_mzf`, ...). A **soft** boundary: the past stays reachable (below) |
| `device_changed` | media inserted or ejected, peripherals, the tape opened, edited or saved, the CMT hack choosing a file, a change through the Devices menu (not the Unicard network cable, see below) |
| `settings_changed` | settings, platform, CMT hack setting, autotype delays changed while autotype runs |
| `snapshot_loaded` | Load Snapshot, Quick Load, `emu_snapshot_load*`; also a load that failed after it had changed a part of the machine |
| `bp_action` | a breakpoint action `poke` or `set` |
| `media_written` | the program wrote to a floppy, Quick Disk, IDE8, GIDE, or started a tape recording into a file |
| `reset` | a reset that the history did not record (in a pause, from the debugger, starting an MZF) |
| `unicard_sd`, `qdisk_virtual`, `printer` | a write to the Unicard SD card, to a virtual Quick Disk directory, printer output into a file |
| `unicard_net` | the Unicard network data of one history axis exceeded 64 MB (the network itself goes on) |

A write while the emulation runs (applied at the next frame boundary) and
a write in a pause **at** a frame boundary (after `emu_run(frames=N)`) are
recorded, no cut: a step back over them repeats them. A reset while
running is recorded too.

A step back cannot cross a cut, except `state_changed`: it stops at
`begin_step` with `history_begin`.

**Unicard network:** network activity of the card (connections, data,
name queries, the link) is no cut, nor is plugging in or unplugging the
network cable (menu, `emu_settings_set` of `UNICARD/net_cable`): the card
sees it as a `link` fact and the history keeps it. Changing the cable in
the past truncates the history there and goes on live, like a write in
the past (over MCP with `on_history_change: "truncate"`). The history keeps what the network
delivered to the card; in the past the card gets it again from the history
and no socket is used (the server sees nothing). The real connections wait
meanwhile: going forward to the point where the step back started (Continue,
a step, `emu_replay_goto` to the end) the card goes on with them, data the
server sent in the meantime arrive. Going on from an earlier point (an input
or a write in the past that truncates the history, a cut) is a network
outage: the connections and pending name queries fail as if the server had
gone down (TCP state 3). The same when a run that does not stop there
(`emu_run_until_ticks`, a step over across it) passes that point and the
card calls the network after it.

**Soft boundary (`state_changed`):** a write in a pause between frame
boundaries does not drop the past. The history before it is kept as an
older axis and the new one starts right after it; step numbers go on
(the write keeps the step number, step S of the write belongs to the newer
axis). A step back from S lands on S - 1 of the older axis: memory and
registers as before the write (flag `crossed_boundary`); `emu_step_back`
over several boundaries, `emu_step_back(mode="over"|"out")`,
`emu_run_back_to`, `emu_reverse_continue` and `emu_last_write` cross them
the same way. Going forward again (a step onto S, Continue, run to an
address) crosses to the newer axis without a stop: the write is back.
Several writes in one pause make one boundary. A write in the past (with
`on_history_change: "truncate"`) drops the future after this point but
keeps the past before it, and a new axis starts there.
`emu_history_info` lists the axes (`history.axes`: `begin_step`,
`end_step`, `begin_reason`, `boundary_after`, `current`; `axis_index`,
`crossings`); `begin_step` of `history` is the start of the oldest axis.
The memory budget covers all axes: over it, the oldest axes are dropped
whole. Limits: a run with `emu_run_until_tstate` or a history goto from an
older axis does not cross, it goes on in the older axis and drops the newer
ones (the write is not repeated); `emu_replay_goto` on the history stays
in the current axis.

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

## Step back over, out, to an address

`emu_step_back(mode="over")` mirrors `emu_step_over`: right after a return
from a subroutine (the last step was a RET that took the return address
from the stack) it lands on the CALL / RST that made the call (`over_call`;
after a return from an interrupt routine on the instruction followed by
the interrupt, `skipped_interrupt`); right after a DJNZ loop or an
LDIR-like block instruction it lands on its first execution in that run
(`series`); otherwise it is one step back (`plain_step`).
`emu_step_back(mode="out")` lands on the call of the routine the machine
is in (in an interrupt routine on the interrupted instruction,
`skipped_interrupt`). `emu_run_back_to(addr)` lands on the last boundary
with PC == `addr` before now.

These search the history backwards in segments (from the nearest
checkpoint to now, then older segments) up to `max_frames` frames (default
500) and then replay to the place found; `cost.passes` and
`cost.frames_scanned` say how much was searched. When nothing is found
within `max_frames` or before the start of the history: `over` falls back
to one step back (`fallback_step`), `out` and `run_back_to` leave the
machine where it was (`tt_timeout`, or `history_begin` at the start of the
history; `moved` false). `emu_pause` during a search cancels it: the
machine goes back where it was (`tt_interrupted`). Other commands wait in
the queue until the search ends. `emu_step_out` (forward) needs the call
stack on (`--callstack`, INI `[CALLSTACK] active`, or Record in the GUI).

## Reverse continue and last write

`emu_reverse_continue()` lands on the last hit of an enabled breakpoint
before now (`stop_reason` `breakpoint`, `reverse` true, `hit` with
`bp_id`, `type`, `addr`, `pc`, `value_before` / `value_after` for
MEM_W, `step`, `t`, `frame`). The landing is the boundary before the
instruction at which the breakpoint hit: PC_EXEC at its address, MEM_R /
MEM_W / IORQ before the accessing instruction (one `emu_step_into`
performs the access), IRQ and SP_THRESHOLD before the instruction after
which the interrupt was accepted / SP dropped. A hit exactly at the
current point does not count; calling it again walks further back.

Silent rules while running back: enable, group and zone apply; the
condition is evaluated without side effects (`port[N]!` and `[addr]!`
act like their probe forms); actions do not run; `hits`, `skip_count`,
`hit_count`, GLOBAL edges and `$variables` do not change; no
`breakpoint_hit` event, no `bplog`; `skip_count` and `hit_count` do not
apply (every time the condition holds is a hit); HW_EVENT and IRQ_SIG
breakpoints are ignored. An edge-triggered GLOBAL breakpoint starts each
searched segment with its edge state unknown, so an edge exactly on a
checkpoint boundary is not seen. Default `max_frames` 3000. Without a
hit: `tt_timeout` with `complete` false (the machine stays), or
`history_begin` (the machine stays at the start of the history, like
gdb).

`emu_last_write(addr, len=1)` answers who wrote to a range last and when,
without moving in time: from the RAM write log when it runs, nothing was
dropped and its filter covers the range (`source` `ramlog`, `hit.step`
missing), otherwise by searching the history with a silent write watch
and returning the machine to where it was (`source` `scan`, one run,
`emu_machine_hash` unchanged). CPU writes by CPU address only (no
debugger pokes in `scan`; `ramlog` also sees them). `only_changes=True`
skips writes of the value the cell already had; `before_step` searches
before an older step; `seek=True` lands before the writing instruction.
`found` false always comes with `searched` (`from_step` / `to_step`,
`from_t` / `to_t`) and `complete`.

The RAM write log survives a step back: loading a checkpoint during the
operation cuts the log to the records before that time (the replay to the
target adds them again) instead of emptying it, and `lastwriter(addr)`
never names a writer from the abandoned future (unknown = `-1` when the
log no longer holds an older one).

## Bookmarks and going back

`emu_history_bookmark(action="set", name="before_crash")` remembers the
current step and its history axis; `action="goto"` lands there later
(forward in the past too, across soft boundaries); `list` gives `name`,
`step`, `t`, `valid` and `back_depth`. A bookmark keeps no machine state:
a cut that drops its axis, or a change in the past that drops the future
it lay in, makes it invalid (`valid` false, `goto` refused).
`emu_history_back()` undoes the last move in time: every step back,
backward search, `emu_reverse_continue`, `emu_last_write(seek=True)` and
bookmark `goto` that moved the machine pushed the position it left; an
empty stack answers `stop_reason` `no_previous`.

To jump to an instruction of `emu_history_get`: `emu_step_back(count=
position.step - row.step)` lands before it (PC = `addr`, time = `t`,
registers = `regs` of the row).

## Recipes

**Back from a breakpoint:** let it run with the debugger active (or
`emu_history_config(enabled=True)`); when a breakpoint stops it,
`emu_step_back(count=N)` and inspect. `emu_step_into` goes forward again.

**Who overwrote my variable:** a breakpoint on the consequence (the
place where the wrong value is used), then `emu_last_write(addr)` on the
variable: `hit.pc` is the writer, `hit.value_before` / `value_after` the
change. `emu_last_write(addr, seek=True)` then lands before that write
for inspection, or `emu_reverse_continue()` with a MEM_W watch walks back
through all the writes.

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
  recording; the NTP time of card 0.37 too); the joystick is read once per
  frame.
- **Media (replay):** a checkpoint taken before a write to a disk, Quick
  Disk, IDE8, GIDE or tape file cannot be used; the step back then replays from
  the start of the recording (as `emu_replay_seek` does).
- The rules of `over`, `out` and `emu_run_back_to` use SP and the return
  address on the stack (CALL, RST and accepted interrupts are calls;
  RET, RET cc, RETI, RETN are returns). A program that switches stacks,
  pops its return address and jumps, or pushes an address and returns to
  jump, can fool them; the answer then says `plain_step` /
  `fallback_step` (over) or `tt_timeout` (out, run_back_to), never a wrong
  place silently.
