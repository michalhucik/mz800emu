# Unattended runs (CI without an MCP client)

Recipe for an AI client that prepares a test run for CI or a script:
the emulator in `--headless` ends by itself when a condition is met,
writes `result.json` and returns an exit code. No MCP session is needed.

For the full option reference see the user documentation
`docs/en/mcp-server/headless-mode.md`, section "Unattended runs".

## Recipe

```
mz800emu --headless --speed max --run-mzf test.mzf \
         --exit-on-pc 2000h --fail-on-pc 2100h --timeout-seconds 30 \
         --automation-dir out
echo $?            # 0 pass, 1 fail, 2 timeout, 3 error, 5 disk image not saved
```

1. Decide how the program reports the result:
   - it jumps to a "pass" / "fail" address -> `--exit-on-pc ADDR` /
     `--fail-on-pc ADDR` (add `,skip=N` to ignore the first N passes);
   - it writes a result code to a port or memory cell ->
     `--exit-on-out PORT` / `--exit-on-write ADDR` (exit code = the
     written value; `ADDR=VAL` waits for one value);
   - it only runs for some time -> `--exit-after-frames N`;
   - anything else -> a breakpoint set with the action `exit` loaded by
     `--bpt FILE` (condition and action as in `emulator://docs/bp_dsl`
     and `emulator://docs/action_dsl`).
2. Always add a safety timeout (`--timeout-frames` / `--timeout-seconds`,
   emulated time, exit code 2).
3. Add `--speed max` - headless otherwise runs in real time.
4. Read `out/result.json` (or `--result-json FILE`): `reason`,
   `exit_code`, `message`, `trigger`, `time`, `cpu`, `hashes`,
   `artifacts`. `out/screen.png` is the final screen.

## Media from the command line

Floppy disks (`--fdd N=file`), a tape (`--cmt file`) and a Quick Disk
(`--qd file|dir`) can be inserted at start, also with `--mcp-pipe`.
Always use the options: a file without one (`mz800emu --headless game.mzf`)
is only reported on stderr and not used.
A Quick Disk recipe:

```
mz1500emu --headless --speed max --qd game.qdf --qd-readonly \
          --run-mzf program.mzf --run-mzf-device qd \
          --exit-after-frames 500 --automation-dir out
```

- `--qd` takes an `.mzq` or `.qdf` image (format by the header) or a
  directory with MZF files (virtual Quick Disk). It replaces the medium
  from the INI and takes the drive from the Unicard boot loader for this
  run; check the result with `emulator://periph/qd` (`type` `image` or
  `virtual`, `image_basename`, `readonly`, `fs_readonly`) or
  `emu_media_state` (slot `qd`).
- A `.qdf` image is always write-protected (`fs_readonly: true`);
  `--qd-readonly` protects any medium for this run only (`user_readonly:
  true`), the INI keeps its value.
- The path is saved to the INI at exit like a medium inserted from the
  menu; add `--no-save-ini` when the run must not change the INI.
- Errors: a missing file or directory or `--qd` given twice = exit code 1
  before start (3 with an unattended-run option); an image that cannot be
  opened (a QDF without a block, a QDF over 331 848 bytes) = exit code 3
  in `--headless`, in an MCP session the emulation stays paused.
- To boot from the disk instead of `--run-mzf`, reset and press the key
  the IPL menu offers (on the MZ-1500 `Q`), e.g. `emu_input_send_keys`
  in an MCP session.

## Things to know

- First condition met wins; on the same frame `--exit-after-frames`
  beats the timeout.
- Exit codes: 0 success, 1 test failed, 2 timeout, 3 error of the
  emulator or the options (invalid option, missing `--run-mzf` file;
  with `--replay-record` a recording that could not start or be saved), 4
  a played-back replay differs (`--replay FILE --replay-verify`, see
  `emulator://docs/replay`), 5 the run ended but a floppy or Quick Disk
  image could not be saved (see "Disk images not saved at exit" below),
  64-255 free for program codes. Code 3 for invalid options only when an
  unattended-run option is given (otherwise 1 as before).
- `result.json` is written also on timeout and errors. After an option
  error it has no `time` / `cpu` / `hashes`.
- An internal error of the emulator (failed assert, abort, crash) never
  waits on a dialog in `--headless` / `--mcp-pipe`: stderr gets one line
  `MZFATAL kind=<assert|abort|crash> program=... pid=...` (assert adds
  `file= line= expr=`, crash adds `code= addr=`) and the process ends with
  code 70 (assert), 71 (abort) or 72 (crash) without `result.json`. The
  codes overlap the program range 64-255: the `MZFATAL` line and the
  missing `result.json` tell them apart. `MZ800EMU_FATAL_LOG=<file>`
  appends the lines to a file too. Message windows of the emulator are
  not shown in this mode; their text goes to stderr as
  `MZFATAL kind=message ... level=<error|warning|info> text=...` and the
  run continues.
- `hashes` (SHA-256 of RAM, MemExt, VRAM, PCG, screen and `cpu` =
  registers with the hidden Z80 state) are deterministic: two runs with
  the same options and the same files give the same values, so a script
  can compare them with a reference run.
- Code coverage of the run: `--coverage branch` (or `detail`) collects
  from the start, `result.json` then has `coverage` (status: `complete`,
  `units`, `branches` with `both` / `taken_only` / `not_taken_only`;
  `null` without coverage) and `--coverage-save-on-exit cov.json` (or
  `.csv`) writes all rows - see `emulator://docs/coverage`.
- `trigger.hits` counts the breakpoint hits after the skipped ones
  (`skip=2` -> `hits` 1 on the third pass).
- In an unattended run the saved default breakpoint set (`.bpt`) and
  `$` variables (`.vars`) are neither loaded nor saved: breakpoints come
  only from `--bpt` / `--exit-on-*` / `--fail-on-pc`, leftovers from a GUI
  session cannot change the result.
- `--exit-on-*`, `--fail-on-pc` and `--bpt` need a build with the
  debugger; time conditions and `result.json` work in every build.
- Numbers: decimal, `0x2000` or `2000h`. The format string of an `exit`
  message supports `%X`, `%d` ... without a width (`%04X` is not
  supported).
- Video (`--record`) and audio capture (`--audio-capture`) are finished
  before the process ends, whatever the exit code; their paths are in
  `artifacts`.

## Disk images not saved at exit

Every end of the process without a person deciding (`--headless` with an
exit condition, `--exit-after-frames`, `--timeout-*`, `shutdown` or EOF
in `--mcp-pipe`, MCP TCP with an unattended-run option, Ctrl+C, the end of
`--record-frames`) makes one last attempt to save floppy (`--fdd`) and
Quick Disk (`--qd`) images with unsaved changes in cached mode. It never
waits for a dialog. The save is the same safe save as on eject:

1. a complete recovery copy `<name>.rescue-YYYYMMDD-HHMMSS[-N].<ext>`
   next to the original (exclusive create, synced, length checked); when
   that fails, the same name in `<configuration directory>/rescue/` (the
   configuration directory is `--cfg-dir`, else `--home-dir`, else the
   program directory);
2. then the original is overwritten in place without truncating first
   (hard links stay), truncated to the image length if longer;
3. success deletes the copy; a failed original keeps the copy; a failed
   copy (both places) leaves the original untouched and makes no copy.

An image that could not be saved:

- stderr (the log, never stdout in `--mcp-pipe`):

  ```
  [EXIT] FDD 0: the changes to '<file>' were not saved: <reason>
  [EXIT] FDD 0: the complete current image was saved to '<copy>'; open this file next time
  [EXIT] 1 medium with unsaved changes, exit code 5
  ```

  The second line is one of: `the complete current image was saved to
  '<copy>'` (data `rescued`), `the new data cannot be saved and is lost;
  an older copy from an earlier failed save is in '<copy>'`
  (`older_copy`), `the new data cannot be saved and is lost (no copy
  could be written)` (`lost`).
- exit code 5 (`AUTOMATION_EXIT_MEDIA_UNSAVED`) only **instead of 0**: a
  code the run already has (1, 2, 3, 4, 64-255) stays; check
  `unsaved_media` in `result.json` then.
- `result.json` (when requested) is completed after it was written at the
  end of the run: `exit_code` = the real process exit code (also when the
  file said 2 before and the process ends with 5), a line in `warnings`
  and `unsaved_media`:

  ```json
  "unsaved_media": [
    { "medium": "FDD 0", "kind": "fdd", "index": 0, "path": "...a.dsk",
      "reason": "can't write the file (...)", "data": "rescued",
      "rescue_copy": "...a.rescue-20261207-165908.dsk", "discarded": false }
  ]
  ```

  `data`: `rescued` = `rescue_copy` is the complete current image (open
  it instead of `path`, which may be incomplete), `older_copy` =
  `rescue_copy` holds an older state, the new data are lost, `lost` = no
  copy (`rescue_copy` null). `discarded: true` only in the GUI after the
  user chose Quit anyway / Quit (exit code 0 then). The key is missing
  when every image was saved.

Notes:

- `--mcp-pipe` returns the emulator's exit code unchanged (5 too). A
  client that only looks at "0 or not" should treat 5 as "the run
  finished, data are in a copy", not as a failed test.
- The emulator does not delete a recovery copy that stays after an
  error; clean the directory of your images (and
  `<configuration directory>/rescue/`) in CI. Use a private
  `--cfg-dir` so that copies do not land in the user's configuration.
- A save needs free space for one extra complete copy of the image.
- Discard mode, write-protected images, `.qdf`, replay images and RAM
  disks are not saved here (RAM disk errors are only reported).
- The GUI asks instead: closing the window opens the window "Disk images
  not saved" (Retry, Save as..., Cancel quit, Quit anyway); while it is
  open the emulation is paused. Closing the window while a replay plays
  stops the playback first (the exit preparation itself refuses to run
  during playback, so it is never applied to replay images). SIGINT and
  MCP `shutdown` in the GUI end without the dialog (code 5 on failure).

## The action `exit` in an MCP session

With `--mcp-pipe`, in the GUI, and in `--headless` with an MCP TCP server
but without an unattended-run option, `exit` (and the time conditions)
only **pause** the emulation:

- `emu_run` returns `stopped_by: "exit"`;
- the `paused` event (topic `paused`, `emu_event_subscribe`) has
  `reason: "exit"`, `exit_code`, `exit_reason`, `message` and `pc`;
- the process keeps running; the client decides what to do (read state,
  `emu_stop` in pipe mode, continue).

`stop ["fmt", args]` in an action stops like a breakpoint with an empty
action (`stopped_by: "breakpoint"`), with an optional message.
