# Reading trace records page by page (emu_trace_read)

Recipe for an AI client that needs the instruction trace, I/O accesses,
interrupt events, chip events, breakpoint markers, breakpoint `log`
output or Event Viewer events of a program run - without parsing the
binary chunk files. Use
`emu_trace_status` and `emu_trace_read`.

## Channels

| Channel | One record per | Control |
|---------|----------------|---------|
| `cputrack` | executed instruction (and accepted interrupt) | `emu_trace_start` / `emu_trace_stop` |
| `iorqlog` | I/O port access (and MMIO 0E000h-0E008h in MZ-700 mode) | same |
| `intlog` | interrupt signal / state change | same |
| `hwlog` | chip event (GDG, PIO, CTC, PSG, FDC, ...) | same |
| `marklog` | breakpoint action `mark "name"` | same |
| `eventlog` | Event Viewer ring entry | `emu_eventlog_start` / `_stop` / `_clear`, `emu_eventlog_set_mask` |
| `ramlog` | write into memory (RAM write log) | `emu_ramlog_start` / `_stop` / `_clear` - see `emulator://docs/ramlog` |
| `bplog` | breakpoint action `log "..."` or `stop "..."` (the text) | always on; `emu_bplog_clear` empties it |
| `audio_psg_writes`, `audio_levels`, `audio_frames` | audio capture memory: PSG write, level change, frame summary | `emu_audio_capture_start` / `_stop` - see `emulator://docs/audio_capture_read` |

## Recipe

1. `emu_trace_start(channel)` (or `emu_eventlog_start`), then run the
   section of interest (`emu_run`, a breakpoint, ...).
2. Optionally `emu_trace_status(channel)`: `next_seq` = number of
   records, `has_time` = rows carry the time column `t`.
3. `emu_trace_read(channel)` reads from the oldest record;
   `start="newest"` reads the last `limit` records. Continue with
   `cursor=<next_cursor>` until `end_of_data` is true.
4. Recording may keep running: `end_of_data` only means "nothing newer
   yet". Run the emulator again and read on with the same cursor.
5. `emu_trace_stop` closes the recording; the last segment stays
   readable until the channel is started again.

Records still in the RAM buffer are readable too, so even a short run
(well below the 64 MB chunk size) returns data - there is no need to
`emu_trace_save` first.

## Keeping pages small

- A `rows` page stays within `max_chars` (default 20 000 characters),
  below the size at which Claude Code moves a tool result into a file.
- Ask only for the columns you need (`columns=["seq","pc","asm"]`).
- Filter on the server: `filter={"pc_from":0x8000,"pc_to":0x80FF}`
  (cputrack), `{"port":0xCF,"dir":"out"}` (iorqlog),
  `{"chip":0x20}` (hwlog, PSG), `{"t_from":..., "t_to":...}`.
- A filter that matches nothing does not scan forever: after `max_scan`
  records the page returns `scan_exhausted: true`; continue with the
  cursor.

## Reading the rows

- `t` = GDG ticks since emulation start (the same clock in all channels,
  so cputrack rows can be matched with iorqlog rows by time). `frame` =
  emulated frame, `pos` = ticks since the start of the frame.
- iorqlog `t` is the end of the I/O cycle including wait states; `pulse`
  is the /IORQ pulse length in pixel clock ticks including wait states
  (2.5 CPU T-states without waits: 12 on the MZ-800 and the PAL MZ-700,
  10 on the NTSC MZ-700 and the MZ-1500; capped at 255), so the falling edge of /IORQ lies about `pulse` + 3
  ticks before `t`. Rows of type `mreq_mapped` (MMIO in MZ-700 mode, no
  /IORQ) carry 0, as do recordings made by versions before this field
  was filled.
- intlog `t` of a `pin_edge` row is the moment the emulator processed
  the change, i.e. the end of the instruction in progress (in HALT the
  end of the current 4 T-state step), not the moment of the edge itself.
  The OUT2 edge of the 8253 happens on the HSYNC falling edge (MZ-800:
  `pos` modulo 1136 = 950; `pos` is the line number times 1136 plus
  the column, so this also holds in lines shortened by the CKSW bit,
  where columns 912 to 927 do not occur) up to one instruction earlier. For interrupt
  latency measure from that edge, not from `t`.
- An interrupt request is accepted at the end of an instruction only if
  it arrived at least 8 ticks (1.6 T-states) before it (CTC2: 13 ticks
  after the HSYNC falling edge); otherwise after the next instruction.
- cputrack `asm` is decoded from the bytes the CPU actually fetched (not
  from current memory - banking or self-modifying code cannot change
  it). `t_std` = standard T-states of the instruction, `wait` = extra
  WAIT T-states. A row with `asm` `INT ACK` is an accepted interrupt
  (`pc` = handler address, `t_std` = acknowledge T-states).
- cputrack `t` is missing (`null`, `has_time: false`) when the recording
  uses a PC range filter (`pc_range_lo/hi` in `[TRACE_CPUTRACK]`).
- cputrack `t` is the start of the record, exact across chunk files and
  after a time jump during the recording (snapshot load, replay seek or
  rewind, `emu_replay_goto`): the jump starts a new chunk at the real
  time. `t` of the next record = end of this one.
- `emu_replay_goto(trace={"seq": N, "at": "before"})` returns the full
  machine state (memory too) at any record of a trace recorded during a
  replay playback, see `emulator://docs/replay`.
- HALT and a loop on itself (`JR $`) are one collapsed row whose `wait`
  is the whole time spent in the loop. The same holds for every
  instruction that leaves PC at its own address: the repeating iterations
  of `LDIR`, `LDDR`, `CPIR`, `CPDR`, `INIR`, `INDR`, `OTIR`, `OTDR` and
  `DJNZ $` are one collapsed row, the last iteration is a separate
  ordinary row (16 or 8 T-states). Counting rows therefore does not count
  executions; in format 3 the number of repeating iterations is the
  difference of BC (B for the I/O block instructions and `DJNZ`) between
  the row before and the collapsed row. Exact execution counts per
  address come from the CDL.
- hwlog rows of the `gdg_video` sync edges (HBLN, HS, VBLN, VS) carry the
  moment the emulator processed the edge, up to one instruction
  (including waits) after the edge itself; the edge position in the line
  is fixed (MZ-800: HBLN end 150, HBLN start 790, HS start 928, HS end at
  the end of the line).
- On the MZ-800 `IN (0E0h)` and `IN (0E1h)` are iorqlog rows of type
  `iorq_unconnected` (nothing drives the read), but they switch the VRAM
  on and off; the hwlog records bank switching only for `OUT`.
- Column `kind` (on request): `insn`, `loop` (collapsed row), `int`
  (interrupt acknowledge), `sync` (format 3 only, see below).

## Breakpoint action output (`bplog`)

For planned questions ("SP at every entry into the routine at 8000h",
"HL at every write to 4000h") a breakpoint with a `log` action is
cheaper than a full trace: it costs time only when the breakpoint fires.
The emulator prints the text as `[BP-LOG]` on stdout, which an MCP
client does not see; the same text goes into the channel `bplog`.

1. Create the breakpoint with the action, e.g. `emu_bp_create_with_init`
   with `type` `PC_EXEC`, `addr` 0x8000 and `action`
   `log "SP=%X HL=%X", SP, HL` (see `emulator://docs/action_dsl`). To
   filter by name later, give it a `name`.
2. Run the program.
3. `emu_trace_read(channel="bplog")`. Columns: `seq`, `t`, `frame`,
   `insn_pc`, `sym`, `pc`, `bp`, `name`, `kind`, `text`, `flags`.

- No start is needed: the channel is always live, empty
  (`next_seq` 0) until an action runs; a cursor taken while it is empty
  stays valid. The ring keeps the last 4096 records; older ones are lost
  (`lost`, `gap`).
- `t`, `frame`, `insn_pc` and `pc` are `Cycle`, `Frame`, `InsnPC` and
  `PC` of the breakpoint expression at that moment. In MEM_R / MEM_W /
  IORQ breakpoints `insn_pc` is the accessing instruction and `pc` is
  already behind it; `sym` is the symbol of `insn_pc`.
- `kind` is `log` or `stop` (the message of `stop "..."`, the action that
  paused the emulation). `bp` is the breakpoint id, `name` its name.
- Text longer than 239 bytes is cut (`flags` `text_truncated`).
- Filters: `{"bp": 3}` or `{"bp": "entry"}` (id or exact name),
  `{"kind": "stop"}`, `pc_from`/`pc_to` (`insn_pc`), `t_from`/`t_to`.
- `emu_bplog_clear` empties the ring (new segment, old cursors return
  `segment_replaced`). Reset and snapshot load do not empty it.

## Registers in the instruction trace

Questions like "what was HL just before this instruction" or "when did
SP become 10F0h" need a cputrack recording with registers:

1. `emu_trace_start("cputrack", regs=True)` - format 3, 32 bytes per
   record instead of 12 (`emu_trace_status`: `has_regs: true`,
   `format_version` 3). It fails while cputrack is already recording in
   format 2; stop it first.
2. Ask for register columns: `columns=["seq","pc","asm","hl","sp"]`
   (`af bc de hl ix iy sp wz` hex16, `i r` hex8, `iff1 iff2 im halted`
   numbers). They are not in the default columns.
3. `regs="after"` (default) shows the state after the record,
   `regs="before"` the state before it (= the previous record, also across
   pages; `null` where it is not known).
4. Find the moment a register got a value with a register filter:
   `filter={"hl":"0xC000"}` with `regs="after"` returns the records after
   which HL was C000h - the first row is where it got the value; a range
   is `{"sp":[0x1000,0x10FF]}`.
   Filters combine with `pc_from`/`pc_to`.

`sync` rows (`asm` `SYNC start`, `SYNC pc_range`, `SYNC write`) carry the
CPU state at the start of the recording, when execution returns into the
PC range record filter, and after a change outside an instruction (your
`emu_set_register`, a reset, a snapshot load, a breakpoint action `set`).
They take no time. `emu_trace_status` also returns `initial_regs`, the
state at the start of the last recording.

Without a trace, `emu_history_get` returns the registers before each of
the last 32 executed instructions (`regs` in every entry) whenever the
instruction history runs (debug window open, an enabled breakpoint, or
`[DEBUGGER] cpuhist_mode = ALWAYS`). `recording: false` in the answer
means it does not run now and the entries are old; skip entries with
`valid: false`, they were never written.

## Errors and gaps

- `segment_replaced: ...` - the channel was restarted (or the Event
  Viewer ring cleared) since the cursor was issued; read again from the
  start.
- `gap: {from_seq, to_seq}` - the Event Viewer ring overwrote these
  records before they were read; the page continues at `first_seq`.
  Trace Suite channels never lose records (`lost` is 0); they stop at
  `max_total_mb` (`truncated: true`) and the emulation keeps running.
  The byte limit of breakpoint actions (`[BREAKPOINTS] fwd_byte_limit_mb`,
  run result `stopped_by: "bp_action_saturation"`) pauses the emulation
  only for a channel that a breakpoint action started or saves, never
  for a trace started with `emu_trace_start`.
- `format="raw_b64"` returns the raw records (`record_size`,
  `format_version`) for scripts; the layouts are in the Trace Suite
  format documentation.
- `register columns and filters need a cputrack segment recorded with
  regs` - the recording is format 2; start a new one with `regs=True`.
