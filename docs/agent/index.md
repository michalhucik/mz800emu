# MCP docs - index

Reference documentation for AI clients of the mz800emu MCP server.
Read individual topics on demand via `resources/read`.

## Topics

| URI | What to look up here |
|-----|----------------------|
| `emulator://docs/numbers` | Writing numbers in tool arguments: a JSON number or text in hex (`"0xF633"`, `"F633h"`, `"$F633"`), binary (`"0b1010"`, `"%1010"`) or octal (`"0o17"`), also in `values` of `emu_bp_create_with_init` / `emu_bp_update`; results add `<key>_hex` (`"0xF633"`) next to addresses, registers, ports, values and masks. |
| `emulator://docs/error_handling` | How to read a failed tool response: which errors mean "not executed, safe to retry" (`Emulator busy: ...`), "partially executed" or a real failure; request timing, the 10 s queue timeout and the ~20 s limit for a started command. |
| `emulator://docs/run_control` | Run control: start a run and wait until it stops (`emu_wait_stop`, `run_seq`, events `paused` / `resumed` with reason, PC, who started the run), deadlines in emulated time (`deadline_frames` / `deadline_ms`), `emu_pause(if_run_seq)` so as not to stop the user's run, `completed` of steps, 20 s limit of stepping loops, SHA-256 of memory and of the screen (`want_data=false`, `emu_frame_hash`). |
| `emulator://docs/state_observe` | Registers, flags, run number, emulated time and up to 16 memory windows (CPU addresses or physical regions by kind and `sub_id`) from **one moment**, with SHA-256 per window (`emu_state_observe`); optional raster, memory map and state part hashes. Use instead of separate register and memory reads while the emulator runs. |
| `emulator://docs/state_revision` | One number that changes whenever the machine state may have changed (MCP, GUI, replay, devices, runs): `state_rev` in `emu_get_state`, `emu_state_observe`, write responses and events; `expected_state_rev` refuses a write after any change since your read; `if_state_rev_differs` answers `not_modified` without reading; known gaps. |
| `emulator://docs/conditional_writes` | Write only if the memory or register still holds what you read: `expected_sha256` on `emu_mem_write` / `emu_mem_write_force` / `emu_region_write`, `expected` on `emu_set_register` / `emu_set_cpu_flags`; `Precondition failed:` errors, order of checks, banking weakness of CPU addresses. |
| `emulator://docs/replay` | Record a run once and repeat it exactly: `emu_replay_record_start` / `_stop`, `emu_replay_play` (also in a new process, any speed), `emu_replay_status`; what is recorded, writes only at frame boundaries, refused tools, `deviated`, first differing frame (`replay_desync`, `desync_parts`), `inputs.jsonl` format, CI check `--replay-verify` (exit code 4). |
| `emulator://docs/time_travel` | Step back while debugging (background history) or while a replay plays: `emu_step_back` (exact inverse of `emu_step_into`), `emu_history_info`, `emu_history_config`, cuts, the past and `on_history_change`, step numbers (`time.step`), where the history starts (`history_begin`), interrupts (`int_ack`), step back over / out and `emu_run_back_to`, `emu_reverse_continue` and `emu_last_write`, breakpoints and tools after a step back, costs. |
| `emulator://docs/memory_layout` | Z80 64 KB address space layout per platform (MZ-700 / MZ-800 native / MZ-800 700-compat / MZ-1500). Banking ports `0xE0..0xE6`. Memory expansion (Memext) replacing the RAM, memory files inside a `.mzs` snapshot. Key ROM entry points, IRQ vectors, text/color VRAM regions. |
| `emulator://docs/devices` | Expansion devices of the MZ-700 core (optional cards): `emu_get_devices`, connect and disconnect with `emu_periph_attach` / `_detach` by device id, options through `emu_settings_get` / `_set` (`applies`: now or on_connect), device memory as regions of kind `device`, a second monitor through `emu_device_screenshot`, snapshots and replay; the PCG-700 (`pcg700`): registers, options, RAM format; the SUC 80-column kit (`suc80`): mode latch, 80-column VRAM layout, attribute option; the K&P 80 column card (`kp80`): ports, options, regions, reading its screen text. |
| `emulator://docs/pcg` | MZ-1500 PCG (programmable characters): `emu_pcg_sheet_png` (the 1024 characters as a PNG sheet arranged by sections with block rules like the PCG Editor window, code of every position), `emu_pcg_chars_read` (plane bytes, dot indexes, where a character is on the screen), `emu_pcg_screen_map` (40 x 25 map of PCG code, enable, text character and attribute, optional picture), `emu_pcg_suggest_layout` (block rule of a code range read from the screen, ready sections), `emu_pcg_chars_write` (write characters into all three planes at once); the PCG Editor window over MCP with `emu_pcg_window_get` / `_set` / `_action` (tabs, selection, layout, sprites, project and Project mode, undo, export to a file; needs the emulator window); planes and VRAM layout, read moment (`palette_stable`), recipes. |
| `emulator://docs/cg` | Character generator on all machines, without the emulator window: `emu_cg_chars_read` (characters of the CG-RAM, CG-ROM, PCG-700 or any memory region as hex bytes and dots, where they are on the text screen, whether they differ from the CG-ROM), `emu_cg_sheet_png` (a source as a PNG sheet with the code of every position), `emu_cg_screen_map` (40 x 25 text screen as display codes, attributes, approximate ASCII, optional picture), `emu_cg_chars_write` (write whole characters in one step); the Character Generator window over MCP with `emu_cg_window_get` / `_set` / `_action` (source, view, selection, options, edits with undo, Restore from CG-ROM, export, CG-ROM actions; needs the emulator window); sources by machine, bit order, read moment, recipes. |
| `emulator://docs/vram` | MZ-800 graphics memory as a PNG without the emulator window (`emu_vram_view_png`): the screen, another display mode, without the HW scroll, a custom / identity / gray palette, chosen planes, both frames A and B, the four planes, raw bytes of a plane; how a dot maps to a plane, offset, bit and CPU address; when to take a screenshot instead; recipes (hidden frame, black screen, comparing pictures). |
| `emulator://docs/unicard` | The Unicard card over MCP: connect and disconnect (`emu_periph_attach` / `_detach` kind `unicard`), firmware ids (`uc1-rev60`, `uc3-0.37`, `uc3-0.26`), the remote key queue of firmware 0.37 (`emu_unicard_rkey`: RKEY 9Ch, 64 codes, full queue, `clear`, reset, errors), the card network (cable `UNICARD/net_cable`, rules `net_profile` / `net_allow` / `net_deny` and their order, fixed bans, rate limits, event `unicard.network_blocked`, `net_dhcp_*`, cloud check and NTP of 0.37, TCP and DNS of 0.26, offline mode `MZ800EMU_UNICARD_NET`), the SD free space reserve `sd_min_free_mb`, recording, snapshots and step back of the card. |
| `emulator://docs/romdisk` | The MZ-800 ROM Disk (SRAM / ROM cartridge on 0F8h or 0A8h): `ROMDISK/state` (DISCONNECTED, CONNECTED only with a usable file, UNICARD), `ROMDISK/base`, `ROMDISK/filepath` (an MZF is converted to a bootable image, with limits), `romdisk` in `emu_media_state` with the IPL analysis, priority over the MZ-1R18, when the IPL boots the image by itself (byte 0 = 0A5h, base 0F8h, no floppy controller), conversion of older INI and snapshots (MZ-1R18 type ROM, `UNICARD/boot_srom`). |
| `emulator://docs/quickdisk` | The Quick Disk drive MZ-1F11 (SIO 0F4h-0F7h): insert an MZQ or QDF image (`emu_media_insert` slot `qd`), MZQ = block stream, QDF = whole track read and written as it is (gaps, sync, CRC, head moving in emulated time, copy-protected disks), files on the disk (`emu_qd_dir`), new formatted or blank image (`emu_qd_new_image`), copy as MZQ or QDF with a conversion report (`emu_qd_save_as`), `emulator://periph/qd`, QDF in the Unicard `qd.cfg` as an emulator extension, snapshots. |
| `emulator://docs/gide` | The experimental GIDE card (two ATA disks and an RTC-72421, all machines, not verified on a real board): `emu_periph_attach` kind `gide`, `GIDE/base`, slots `gide0` / `gide1` with `ro` against `ro_requested`, ports and byte phase of the data port, tested Z80 examples (read and write a sector, read the clock), disks detached after a replay or a snapshot, recording limits, pitfalls. |
| `emulator://docs/bus_map` | Who owns each I/O port and MMIO address (board chips on every core, expansion devices on the MZ-700), output stage `drive` (`none` / `tristate` / `partial` / `open_collector` / `unknown`), flags (`unmapped`, `potential_conflict`, `conflict_seen`, `ghost_seen`), the bus model (`conflict_policy`, `bus_idle` = what an undriven read returns, a model not measured on hardware) with `emu_get_bus_map`; a read without side effects with `emu_bus_peek`; recipes (ports a program reads without an owner, why an attach reports a conflict). |
| `emulator://docs/bp_dsl` | Breakpoint condition expression language: registers, memory deref `[addr]`, port read `port[N]`, operators, built-in functions, `$user_vars`, examples. Same language is used by Watch expressions and Action DSL arguments. |
| `emulator://docs/smart_vars` | `$name` user variables: how to create / read / write from BP action DSL, persistence rules (`.bpt` + `.vars`), lifecycle, reading via `emulator://vars`. |
| `emulator://docs/action_dsl` | BP Action DSL grammar - what runs when a breakpoint fires. Commands: `log`, `set <reg>`, `poke`, `mark`, `$var` writes, `if/then/else`, `enable` / `disable` / `disable_self`, `clear_vars`, `continue`, `stop`, `exit`, plus the forwarding commands `cdl_start` / `cdl_stop` / `cdl_reset` / `cdl_export`, `trace_start` / `trace_stop` / `trace_save`, `snapshot`, `ramlog_*`, `coverage_start` / `coverage_stop` / `coverage_mark` (one smart BP instead of repeated MCP calls). `log` format specs (the text is readable via `emu_trace_read` channel `bplog`), stop vs continue semantics. |
| `emulator://docs/watch_dsl` | Watch expression syntax: three watch modes (`address` / `expr_scalar` / `expr_deref`), supported type tags (`u8`, `i16le`, `ascii`, ...), reading via `emulator://watch`. |
| `emulator://docs/eventlog_mask` | EventLog 64-bit category mask: bit assignments per `en_EVENTLOG_CATEGORY`, common mask recipes ("memory writes only", "IRQ only"), how to pass via `emu_eventlog_set_mask`. |
| `emulator://docs/sharp_display_code` | Sharp MZ ASCII vs display code vs standard ASCII. Mapping tables, inverse video, decoding `emulator://video/text_dump`. |
| `emulator://docs/mz800_keyboard` | Sharp MZ-800 keyboard: physical layout, per-key matrix position + emitted characters, modifiers (SHIFT / CTRL / GRAPH / ALPHA), the four character layers, canonical key names for the `emu_input_send_keys` injection tool, recipes for typing graphics / semigraphics. MZ-700 / MZ-1500 as a diff (no TAB, longer ALPHA). |
| `emulator://docs/cmt_workflow` | Cassette recorder (`emu_cmt_*`): real tape signal vs Direct load through the CMT hack (`emu_cmt_load_directly`) vs `emu_media_run_mzf`, the tape and block model (MCP numbers blocks from 0, the window from 1), all fields of `emulator://periph/cmt` and `emulator://periph/cmt/tape`, transport and stepping (`emu_cmt_tape_step`), recording a SAVE into an MZF, saving and exporting, editing (import, move, delete), analysis of WAV recordings, tape information, check, profile conversion, speeds, one table of what is refused when (tape not stopped, recording, input replay), snapshots, command line, limits and costs, recipes. |
| `emulator://docs/videorec_workflow` | Recording a gameplay video (all builds): `emu_videorec_*` tools, recipe start -> play with keystrokes -> markers -> snapshot retake -> stop, error messages, export of the recording to MP4. |
| `emulator://docs/trace_read` | Reading trace records page by page: `emu_trace_status` / `emu_trace_read` for cputrack, iorqlog, intlog, hwlog, marklog, the Event Viewer ring and the breakpoint action output `bplog` (text of `log` / `stop`) - recipe, cursor, filters, character budget, columns (time `t`, `asm` from recorded bytes, `INT ACK`), `segment_replaced` and `gap`. |
| `emulator://docs/ramlog` | Who wrote a byte: RAM write log `emu_ramlog_start` / `_who_wrote` / `_writers` / `_stop`, channel `ramlog` of `emu_trace_read` - recipe, record fields (`pc` of the writing instruction, physical cell, old / new, source), banking and VRAM planes, hidden unchanged writes, last-writer map after ring wrap. |
| `emulator://docs/coverage` | Which code ran and which branches were taken: code coverage `emu_coverage_start` (`branch` by PC, `detail` by physical cell and code version) / `_read` / `_status` / `_mark` / `_export` - recipe, branch states (`taken_only`, `not_taken_only`, `both`), self-modifying code and banking, completeness, epochs ("what is new after a key press"), cursor. |
| `emulator://docs/memsearch_workflow` | Find a variable (lives, score, timer) without disassembling: `emu_memsearch_start` / `_filter` / `_list` (cheat search over User RAM, VRAM, MemExt, RAM disks; u8-s32, BCD, digits in display code), which filter for which situation (irregular timers: `le` previous + `lt` first), then `emu_watch_add`, `emu_bp_create_with_init` with `bp_hint`, `emu_freeze_add`. |
| `emulator://docs/audio_capture_read` | Analysing sound without hearing it: audio capture memory read via MCP - `emu_audio_capture_summary` (silence, PSG notes, speaker tone or PCM estimate, reference vs output path delay and difference), `emu_trace_read` channels `audio_psg_writes` / `audio_levels` / `audio_frames`, `emu_audio_capture_pcm` (short WAV window, exact 44100 Hz copy); recipe, memory limits, what is heuristic. |
| `emulator://docs/unattended_runs` | Unattended runs for CI without an MCP client: `--headless` with `--exit-on-pc` / `--fail-on-pc` / `--exit-on-write` / `--exit-on-out` / `--exit-after-frames` / `--timeout-*` / `--bpt`, media from the command line (`--fdd`, `--cmt`, `--qd` with `--qd-readonly`), exit codes 0-5 (4 = a replay differs, `--replay-verify`; 5 = a floppy or Quick Disk image could not be saved at exit, recovery copy), `result.json` (reason, time, registers, SHA-256 hashes, artifacts, `unsaved_media`); the breakpoint action `exit` in an MCP session only pauses (`stopped_by: "exit"`). |
| `emulator://docs/screenshot_workflow` | Saving and comparing pictures of the screen: `emu_screenshot_save_to_file` with `area` (full / canvas), `scale` (framebuffer / native dots / window 1-4) and `crop`, picture sizes per build, recipes (what the program drew, a part of the screen, a picture for a person); frame series `emu_screenshot_series_*` - every changed emulated frame as PNG for finding animation bugs. |

## When to read what

- A tool returned an `error` and you are deciding whether to retry ->
  `error_handling`.
- You have an address or value in hex, or a breakpoint does not stop
  although the code runs -> `numbers`.
- Running the emulator and waiting for it to stop, limiting a run in
  emulated time, comparing memory or the screen by hash -> `run_control`.
- Reading registers and memory that must belong together (a pointer and
  its data) while the emulator runs -> `state_observe`.
- Writing memory or a register only if nobody changed it since you read
  it (a person in the GUI, the running program) -> `conditional_writes`.
- Checking cheaply whether anything changed the paused machine since your
  last read, or writing only if nothing at all changed -> `state_revision`.
- Repeating a run exactly (a bug with other breakpoints, trace, ramlog),
  finding the first frame where two runs differ, CI check of a recorded
  run -> `replay`.
- Stepped past the interesting place, or want to see the steps before a
  breakpoint (while debugging or while a replay plays) -> `time_travel`.
- Setting up a breakpoint with a non-trivial condition -> `bp_dsl`.
- Writing the action that runs when a BP fires (log, poke, set,
  conditional) -> `action_dsl`.
- Need a hit counter / state machine across BPs -> `smart_vars`.
- Adding a memory observation in the Watch panel -> `watch_dsl`.
- Tuning EventLog filter to capture only interesting events ->
  `eventlog_mask`.
- Decoding text from `emulator://video/text_dump` or `emu_mem_read` of
  the text VRAM region -> `sharp_display_code`.
- Reading / writing memory and want to know what region is what, or
  reading RAM from a `.mzs` snapshot (Memext!) -> `memory_layout`.
- Using an optional MZ-700 expansion card (character generator, 80 columns)
  or a region of kind `device` -> `devices`.
- Driving a program on the MZ through the Unicard card (connect the card,
  send keys to a program that asks the card for them, the card network,
  a test server on this host, offline runs) -> `unicard`.
- Looking at or changing MZ-1500 PCG characters, finding which characters
  make a figure on the screen, a picture of the character sheet, sprites
  and projects of the PCG Editor window -> `pcg`.
- Reading or changing the characters of the text character generator
  (CG-RAM, CG-ROM, PCG-700, a font in RAM), a picture of them, the text
  screen as codes, or the Character Generator window -> `cg`.
- Loading a program from cassette, starting a program in the same state
  as after a tape load, recording a SAVE to tape, working with a
  multi-block tape, editing a tape, turning a WAV recording into files
  -> `cmt_workflow`.
- Injecting keystrokes via `emu_input_send_keys` and need the exact key names,
  or want to type Sharp graphics / special characters -> `mz800_keyboard`.
- Recording a video of a game (with chapters and retakes) and exporting it
  for YouTube -> `videorec_workflow`.
- Reading what the CPU executed, which ports it touched, interrupts or
  Event Viewer events after a run -> `trace_read`.
- Logging registers or values every time a breakpoint fires ("SP at every
  entry into X") without a full trace -> breakpoint action `log`
  (`action_dsl`) and channel `bplog` (`trace_read`).
- Finding out which code wrote a value into memory, or which code writes
  into an area -> `ramlog`.
- Finding untested code or conditional jumps that went only one way,
  which code a key press or a level adds, or which version of
  self-modifying code ran -> `coverage`.
- Finding where a program keeps a value (lives, score, a timer) or making
  it constant (cheat) -> `memsearch_workflow`.
- Finding out what a program plays (notes, silence, speaker PCM) or whether
  the audio output differs from the emulated sound -> `audio_capture_read`.
- Preparing a test run for CI or a script that ends by itself with an exit
  code and a result file, or a breakpoint action `exit` stopped your MCP
  session with `stopped_by: "exit"` -> `unattended_runs`.
- Checking what a program draws, comparing the screen with expected pixels
  or saving a part of the screen, or catching an animation bug frame by
  frame (frame series) -> `screenshot_workflow`.

## Live state resources (not docs)

These return current runtime state, not documentation. Read them for
context before / during analysis:

- `emulator://state` - paused / running, frame, transport, `state_rev`,
  `last_user_action` (the last action of a person in the GUI).
- `emulator://platform/info` - architecture, mode, clocks, scanline geometry.
- `emulator://cpu/registers` - Z80 register snapshot.
- `emulator://memory/map` - current 16 x 4 KB banking snapshot, `kind`
  and `source` per slot.
- `emulator://memory/{addr_hex}/{length}` - template URI to read a memory range.
- `emulator://breakpoints`, `emulator://watch`, `emulator://vars` - debugger state.
- `emulator://video/text_dump` - 40x25 text VRAM dump (when applicable).

The full live list is in `emulator://config/peripherals` and is also
discoverable via the standard `resources/list` method.

## User knowledge base (`emulator://kb/*`)

If the user configured a knowledge base directory, their own Markdown
notes appear under the separate `emulator://kb/<topic>` namespace
(discoverable via `resources/list`). These are user-authored and not
part of this project reference; read them when present for
machine-specific or task-specific context.
