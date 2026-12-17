# Headless mode

The emulator can be started in **headless mode** via the CLI option
`--headless`. In this mode no graphics window is created and no audio
device is opened, but the emulation loop runs normally.

## Usage

```
mz800emu --headless
mz800emu --headless --run-mzf <path-to-program.mzf>
mz800emu --headless --no-version-check
```

The process keeps running until externally terminated (`Ctrl+C` on
Linux, `taskkill /F /IM mz800emu.exe` on Windows, or an SDL quit
event), or until an exit condition of an unattended run is met (see
[Unattended runs](#unattended-runs)).

## When to use it

- **CI / batch test runner** - automated tests without requiring a
  display / X server / audio device
- **MCP subprocess** - the MCP client (Claude Code, Claude Desktop)
  spawns the emulator as a child process communicating over a named
  pipe
- **Headless benchmark** - performance measurement without GUI render
  overhead

## What is available in headless mode

| Component | State |
|-----------|-------|
| Z80 CPU emulation | runs normally |
| Peripherals (GDG, CTC, PPI, PSG, FDC, ...) | run normally |
| Framebuffer (in memory, BGRA 928×288) | rendered |
| Snapshot save/load | works |
| CMT hack (`--run-mzf`) | works |
| CMT hack load started by the ROM (boot menu C, `LOAD`) | with a tape inserted it takes the program from the current block of the tape as in the window (choose the block with `cmt_load_directly`, `cmt_tape_seek` or `cmt_tape_step`); without a tape, at a block without a program and after the last program of the tape **no** file dialog: the load is cancelled at once (the ROM reports Break) and a warning goes to stderr. Then load the program with `media_load_mzf` or `--run-mzf`, insert a tape, or switch the CMT hack off with the tape stopped (`cmt_hack_set`) and use the tape signal |
| Console stdout/stderr | only in `FORCE_CONSOLE=1` builds (see below) |
| GUI window | **no** (skipped) |
| Audio output | **no** (no-op SDL audio device) |
| Emulation pace | system clock: 100 % = real time following the crystal (MZ-800: 50.036 frames/s, MZ-1500: 59.923), custom speed and MAX SPEED as in windowed mode |
| ImGui debugger | **no** (context not created) |

Headless emulation therefore runs in real time. To run faster (tests, batches), set the speed at start with `--speed` (`--speed max` = MAX SPEED, `--speed 400` = four times real time; valid range 1-4000 %), or change it at runtime with the MCP `set_speed` tool. The `--speed` option applies to `mz800emu --headless`; with `--mcp-pipe` it is rejected (`Unknown option: --speed`, startup fails); in pipe mode set the speed with `set_speed`.

## Unattended runs

For CI and scripts without an MCP client, the emulator in `--headless`
ends by itself when a condition is met, writes the result to a JSON file
and returns an exit code.

```
mz800emu --headless --speed max --run-mzf test.mzf \
         --exit-on-pc 2000h --fail-on-pc 2100h --timeout-seconds 30 \
         --automation-dir out
```

With the Unicard card (firmware 0.37 and 0.26) and the network cable
plugged in (the default) the card uses the network of the computer. Start
a run that must not reach the network with the environment variable
`MZ800EMU_UNICARD_NET=offline` (see
[devices/unicard.md](../devices/unicard.md), section Network).

### Exit conditions

| Option | Ends the run | Exit code |
|--------|--------------|-----------|
| `--exit-after-frames N` | after N emulated frames | 0 |
| `--timeout-frames N` | after N emulated frames, unless another condition came first | 2 |
| `--timeout-seconds S` | same, in emulated seconds (rounded up to whole 20 ms frames; a program that sets the CKSW bit on the MZ-800 has frames 1.4 % shorter and reaches the limit that much sooner) | 2 |
| `--exit-on-pc ADDR[,skip=N][,code=C]` | when the CPU executes ADDR (after skipping the first N passes) | C, default 0 |
| `--fail-on-pc ADDR[,skip=N]` | when the CPU executes ADDR | 1 |
| `--exit-on-write ADDR[=VAL][,skip=N][,code=C]` | when the program writes to memory address ADDR (only the value VAL, if given) | the written value, or C |
| `--exit-on-out PORT[,skip=N][,code=C]` | when the program writes to I/O port PORT (0-255) | the written value, or C |
| `--bpt FILE` | loads a breakpoint set; a breakpoint with the action `exit` ends the run | from the action |

- The first condition met wins. When `--exit-after-frames` and a timeout
  fall on the same frame, `--exit-after-frames` wins.
- `--exit-on-*` and `--fail-on-pc` can be repeated. They create normal
  breakpoints with the action `exit`; any breakpoint with this action
  works the same way (see
  [Action DSL](../debugger/breakpoints/action-dsl.md)). They and `--bpt`
  need a build with the debugger.
- Numbers: decimal, `0x2000` or `2000h`.
- Frames are counted from the start of the run, after `--run-mzf`. Time
  conditions are checked once per frame; they also work in a build
  without the debugger.
- Use `--timeout-*` as a safety net, so a stuck program does not block
  the CI job.
- The port for `--exit-on-out` is your choice. Pick one that the program
  and the hardware configuration you run do not use; writing to it still
  reaches the emulated hardware.
- In an unattended run (any of the options in this section) the
  breakpoints and `$` variables saved from earlier sessions are neither
  loaded nor saved, so leftovers from the GUI cannot change the result.
  Breakpoints come only from `--bpt` and the `--exit-on-*` /
  `--fail-on-pc` options.

### Exit codes

| Code | Meaning |
|------|---------|
| 0 | success: `--exit-after-frames` done, `--exit-on-pc`, `exit 0` |
| 1 | test failed: `--fail-on-pc`, `exit 1` |
| 2 | timeout |
| 3 | error of the emulator or of the options (invalid option, missing file); with `--replay-record` a recording that did not start or could not be saved |
| 4 | a replay played back with `--exit-at-replay-end` differs from the recording (`replay_desync`, see [../replay.md](../replay.md)) |
| 5 | the run ended, but the changes of a floppy or Quick Disk image could not be saved to its file (see below) |
| 64-255 | free for codes written by the program (`--exit-on-out`, `exit Value`) |

Code 3 for an invalid option is used only when an unattended-run option is
given; otherwise an invalid option returns 1 as before.

When the emulator ends, it makes a last attempt to save the floppy and
Quick Disk images with unsaved changes (cached mode), the same safe save
as everywhere else: a complete recovery copy
`<name>.rescue-YYYYMMDD-HHMMSS[-N].<extension>` next to the original (or in
the subdirectory `rescue` of the configuration directory) first, then the
original (see [README.md](../README.md), section Saving a floppy or Quick
Disk image). It never waits for a dialog. For each image that could not be
saved stderr gets lines starting with `[EXIT]`: the file and the error, and
where the data are - "the complete current image was saved to '<copy>';
open this file next time", "an older copy from an earlier failed save is in
'<copy>'" (the new data are lost) or "the new data cannot be saved and is
lost (no copy could be written)"; then a summary line `[EXIT] N
medium/media with unsaved changes, exit code K`. Code 5 is used only
instead of 0: a code the run already has (1-4, 64-255) stays, and the
unsaved images are only in stderr and in the result file. This applies to
every way of ending without a person deciding: `--headless`, an MCP session
(`--mcp-pipe` returns the emulator's code unchanged, also 5), Ctrl+C and
the end of `--record-frames`. In the GUI, closing the window shows the
**Disk images not saved** window instead (see [README.md](../README.md),
section Quitting with unsaved images); its **Quit anyway** and **Quit**
end with code 0.

An internal error of the emulator in `--headless` never waits on an error
dialog: the emulator writes one line starting with `MZFATAL` to stderr and
ends with code 70 (failed internal check), 71 (abort) or 72 (crash). No
result file is written in that case. These three codes overlap the range
free for program codes; the `MZFATAL` line on stderr and the missing result
file tell them apart. Set the environment variable `MZ800EMU_FATAL_LOG` to
a file path to get the `MZFATAL` lines appended to that file as well.

### Result file and artifacts

| Option | Writes |
|--------|--------|
| `--result-json FILE` | the result as JSON |
| `--automation-dir DIR` | `DIR/result.json` and `DIR/screen.png` (the final screen); the folder is created |
| `--exit-screenshot FILE` | PNG of the final screen |
| `--exit-snapshot FILE` | snapshot (`.mzs`) of the final state |

The result is written at the end, also on a timeout or an error, so a
script can always read it. Video recording (`--record`) and audio capture
(`--audio-capture`) are finished before the process ends, whatever the
exit code.

Example (`--exit-after-frames 100 --automation-dir out`, MZ-800; hashes
and paths shortened):

```json
{
  "schema" : "mz800emu-result/1",
  "emulator" : { "version" : "2.0.6 devel", "build_revision" : -1, "commit" : "5ce317db",
                 "platform" : "MZ-800", "screens_per_second" : 50, "debugger" : true },
  "reason" : "frames",
  "exit_code" : 0,
  "message" : "100 frames done",
  "trigger" : { "kind" : "frames", "option" : "--exit-after-frames" },
  "time" : { "frames" : 100, "frames_total" : 100, "gdg_ticks" : 35442605,
             "gdg_ticks_total" : 35443245, "emulated_seconds" : 1.999966425153485,
             "wall_seconds" : 0.081809 },
  "cpu" : { "pc" : 33667, "sp" : 4334, "af" : 65356, "bc" : 1372, "de" : 842, "hl" : 842,
            "ix" : 16612, "iy" : 0, "af2" : 0, "bc2" : 0, "de2" : 0, "hl2" : 0,
            "i" : 0, "r" : 25, "im" : 1, "iff1" : 0, "iff2" : 0, "halted" : false },
  "raster" : { "beam_row" : 0, "frame_ticks" : 45 },
  "hashes" : { "algorithm" : "sha256", "ram" : "64090b03...", "memext" : "2fb5b470...",
               "vram" : "edf097e8...", "screen" : "f58b3934...", "cpu" : "9c1e07d2..." },
  "artifacts" : { "screenshot" : ".../out/screen.png", "snapshot" : null,
                  "audio_capture" : null, "video" : null },
  "inputs" : { "run_mzf" : ".../Gardner.mzf", "run_mzf_device" : "cmt", "run_mzf_bc" : 256,
               "bpt" : null },
  "warnings" : [ ]
}
```

A run ended by a breakpoint has for example
`"reason" : "exit_action"` and
`"trigger" : { "kind" : "breakpoint", "option" : "--exit-on-pc", "bp_id" : 1, "bp_name" : "cli-exit-on-pc-1", "bp_type" : "PC_EXEC", "hits" : 1 }`
(`option` is null for a breakpoint that did not come from the command
line).

- `emulator.build_revision`: the revision number of an official build, -1
  for other builds.
- `reason`: `frames`, `timeout`, `exit_action` (breakpoint action `exit`),
  `error`, `quit` (the process was ended from outside before a
  condition, for example by `Ctrl+C` or after `--record-frames`), or
  `replay_end` / `replay_desync` (end of a replay played back with
  `--exit-at-replay-end` or `--replay-verify`).
- `replay`: `null`, or the result of the replay used in the run (`path`,
  `outcome`: `ended`, `desync`, `recorded`, ..., `outcome_frame`,
  `frames`, `deviated`, `desync_parts`, `message`).
- `coverage`: `null` without code coverage data, otherwise the coverage
  status as returned by `emu_coverage_status` (`level`, `complete`,
  `units`, `instructions`, `branches`, ...). Collect coverage from the
  start with `--coverage branch` or `--coverage detail` (or `[COVERAGE]
  mode` in the INI), write all rows at the end with
  `--coverage-save-on-exit FILE` (`.csv` = CSV, otherwise JSON, see
  [MCP tools overview](tools-overview.md); a relative path is relative to
  the current directory, as with `--result-json`). `--coverage-key` and
  `--coverage-capacity` set the `detail` level.
- `trigger.hits`: hits of the breakpoint counted after the skipped ones.
- `time.frames` and `time.gdg_ticks` count from the start of the run;
  `frames_total` and `gdg_ticks_total` from the start of the emulation.
  `emulated_seconds` is `gdg_ticks` in seconds of the emulated clock.
- `cpu`: registers as numbers (`af2` ... `hl2` are the shadow registers),
  `halted` true or false.
- `inputs`: `run_mzf` and `bpt` (absolute paths or `null`);
  `run_mzf_device` (the device code choice the program started with:
  `--run-mzf-device`, otherwise the setting `[CMT] run_mzf_device`) and
  `run_mzf_bc` (register BC the program got), both `null` without
  `--run-mzf`.
- `hashes`: SHA-256 of the internal RAM (64 KB), the MemExt RAM (only when
  connected), the VRAM (MZ-800: all four planes), the PCG (MZ-1500), the
  screen (the framebuffer as palette indices) and `cpu` (the Z80 registers
  including the hidden state: WZ, Q, EI delay, pending INT and NMI). Two
  runs with the same options give the same hashes, so a script can compare
  them with a reference.
- After an error before the emulation starts (invalid option), the file
  has only `schema`, `emulator`, `reason`, `exit_code`, `message`,
  `trigger`, `replay`, `artifacts`, `inputs` and `warnings`.
- `unsaved_media`: only when a floppy or Quick Disk image could not be
  saved at the end. The result file written when the run ended is
  completed then: `exit_code` is the real exit code of the process (5
  instead of 0), `warnings` gets the line "N medium/media with unsaved
  changes at exit (see unsaved_media)" and `unsaved_media` is a list of
  objects `medium` (`"FDD 0"`, `"Quick Disk"`), `kind` (`fdd` / `qd`),
  `index`, `path`, `reason` (the save error), `data` (`rescued` = the
  complete current image is in `rescue_copy`, `older_copy` = `rescue_copy`
  has only an older state from an earlier failed save, `lost` = no copy),
  `rescue_copy` (path or `null`) and `discarded` (`true` = the user chose
  **Quit anyway** or **Quit** in the GUI for this image). Without an unsaved image the
  key is missing.

On Windows the standard build has no console output, so the result file
is the reliable channel for a CI job.

### Exit in the GUI and with MCP

The process ends only in `--headless`, and with an MCP TCP server only when
an unattended-run option is given. In the GUI, with `--mcp-pipe`, and in
`--headless` with an MCP TCP server but without such an option, an exit
condition only pauses the emulation: stderr shows the code and the MCP
event `paused` has `reason: "exit"` with `exit_code`, `exit_reason` and
`message`. `emu_run` then returns `stopped_by: "exit"`. The result file is
written if requested. The client decides what to do next.

## Console-enabled build (Windows)

The standard `mz800emu.exe` on Windows is linked as a GUI subsystem =
stdout / stderr are not visible in a pipe. For headless workflow where
you need to see logs:

```
mingw32-make mz800emu FORCE_CONSOLE=1
```

(Equivalent to `cmake -DMZ_FORCE_CONSOLE=ON`.) A `FORCE_CONSOLE=1`
build allocates a console at startup and stdout / stderr are visible
in the terminal or can be redirected to a file via a shell pipe.

The default remains the GUI subsystem (for end users with the Windows
Explorer icon experience).

## Known limitations

- **Window error log at startup** - 2-3 lines of `getSDL_Window_by_name():
  Failed to get window: main_window` - **benign**, callers have a
  `NULL` window guard and continue without error. The message can be
  safely ignored.

## Screenshot in headless mode

Resource `emulator://frame/screenshot.raw` works **also in headless
mode** (= `--mcp-pipe`, `--headless`). The handler
primarily reads the SDL display-ready snapshot
(`g_iface_video->fbsnapshot_pixels`); if NULL, it falls back to the
GDG live buffer (`g_framebuffer.pixels`, statically allocated BSS).

The response contains a `fallback_source` string field:

| `fallback_source` | Meaning |
|-------------------|---------|
| `"sdl_snapshot"` | Primary SDL display path (= typical in GUI mode) |
| `"gdg_live"` | Fallback to GDG live buffer (= typical in headless / race condition) |

### Python client example (raw RGBA → PIL Image)

```python
import base64
from PIL import Image

resp = emu.call('get_frame_screenshot_raw')
data = resp['data']
if not data.get('available'):
    raise RuntimeError(f"Screenshot unavailable: {data.get('reason')}")
print(f"Source: {data['fallback_source']}, "
      f"frame {data['source_screen_id']}")

raw = base64.b64decode(data['data_b64'])
img = Image.frombytes('RGBA', (data['width'], data['height']), raw)
img.save('mz_screen.png')
```

For INDEX8 processing (= without auto expand into RGBA) the
Resource `emulator://frame/framebuffer/info` exposes a 16-entry
palette; the raw pixels would have to be obtained via a different
Tool (= not via screenshot.raw, which performs the RGBA expand on
the backend).

### PNG to a file with area, scale and crop

`emu_screenshot_save_to_file` (command `screenshot_save_to_file`)
writes a PNG straight to a file on the server host. Optional parameters
select what is saved:

| Parameter | Values | Meaning |
|-----------|--------|---------|
| `area` | `full` (default), `canvas` | whole frame with the border, or the picture only |
| `scale` | `framebuffer` (default), `native`, `1` to `4` | see below |
| `crop` | `{"x", "y", "width", "height"}` | cut-out in output pixels, only with `framebuffer` or `native` |

- `framebuffer` - framebuffer pixels 1:1, one pixel per GDG clock
  horizontally and per picture line vertically (MZ-800 full frame
  928x288, canvas 640x200). This is the behaviour without parameters.
- `native` - one image pixel per dot of the computer. When all pairs of
  neighbouring framebuffer pixels in the area are equal (320-dot modes),
  the width is halved (MZ-800 canvas 320x200), otherwise it is kept
  (640x200); lines 1:1. The reply contains `hires`.
- `1` to `4` - the aspect ratio of the emulator window; `2` equals the
  window at 100 % (MZ-800 full frame 928x576). Scale `1` drops every
  second column in the 640-dot modes.

Example - the 256x192 middle of a 320x200 picture:

```python
emu_screenshot_save_to_file(path="C:/tmp/viewport.png", area="canvas",
                            scale="native",
                            crop={"x": 32, "y": 4, "width": 256, "height": 192})
```

An unknown value or a crop outside the image is an error, no file is
written.

### Frame series - every changed frame as PNG

For finding animation bugs, `emu_screenshot_series_start` saves a PNG of
every emulated frame that differs from the last saved one (commands
`screenshot_series_start`, `screenshot_series_stop`,
`screenshot_series_status`).

- Frames are taken in emulated time at the end of each frame, so no frame
  is skipped even at MAX SPEED. When writing cannot keep up, the emulation
  waits. The series only captures while the emulation runs.
- `area`, `scale` and `crop` work as with a single screenshot (default
  scale `native`). Only changes inside them count - with a crop you can
  follow one sprite and ignore the rest of the screen.
- Files: `frame_NNNNNNN.png`, where NNNNNNN is the emulated frame since
  the start of the series (gaps = unchanged frames), and `index.csv` with
  `frame,file,gdg_screen`.
- `only_changed` (default true), `frames` (stop after N emulated frames,
  0 = until stop), `max_files` (safety limit, default 10000), `dir`
  (default: a new folder in the screenshot output folder).

```python
emu_screenshot_series_start(area="canvas", frames=250)   # 5 s of PAL frames
emu_run(frames=250)
emu_screenshot_series_status()   # files, unchanged, dir, stop_reason
```

`emu_screenshot_series_stop(wait=True)` ends a series early and waits until
all frames are written.

### Known limitations

- **Race condition in GUI mode** - if the client requests
  screenshots very often (= at a frequency close to the 50 Hz
  frame rate), the handler may occasionally return
  `fallback_source: "gdg_live"` instead of `"sdl_snapshot"` in
  GUI mode (= the SDL render thread consumed between publish
  windows). The content is byte-identical, so clients typically
  do not need to special-case this.
- **Pre-emu screenshot** - before the first `frame_done` (= just
  after reset / power-on), the screenshot may return a zeroed
  buffer with `source_screen_id: 0`. Clients can detect this case
  via the `source_screen_id == 0` test.

## Related

- [MCP server overview](README.md)
