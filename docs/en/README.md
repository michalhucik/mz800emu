# MZ-800 Emulator

The project moved from SourceForge to GitHub. The latest source code and
releases are now available at <https://github.com/michalhucik/mz800emu>.

Older 1.0.x releases remain archived on the original SourceForge
page: <https://sourceforge.net/projects/mz800emu/>


## Windows

If you want to always have the console displayed on the Windows platform, you have three options:

- Run program from MSYS2 console
- Create shortcut for `mz800emu.exe` and add exec parameter `--console`
- Compile program with parameter `FORCE_CONSOLE=1`

The `--help` and `--version` options also print to the console the program was
started from (cmd.exe, PowerShell) - without `--console`. cmd.exe does not wait
for a windowed program, so the output may appear after the prompt; redirecting
to a file is cleaner, e.g. `mz800emu --version > version.txt`.


## Linux: tool windows and Wayland

Tool windows (debugger, Memory Browser, Virtual CMT, ...) can be dragged out
of the main window as separate windows only with the SDL video driver `x11`.
ImGui does not support separate windows under Wayland, because Wayland does
not let a program position its windows or read the mouse position outside
its own windows; the tool windows then stay inside the main window.

On Linux (and BSD) the emulator therefore asks for `x11` itself; in a Wayland
session it runs through XWayland. When X11 is not available (no XWayland), it
uses `wayland`. The chosen driver is printed to the console at startup
(`SDL video driver: x11`). The `--video-driver` option (see below) or the
`SDL_VIDEO_DRIVER` environment variable override this rule; with
`--video-driver wayland` the tool windows stay inside the main window.
`--headless` and `--mcp-pipe` runs do not change; on a machine without a
display server (CI, server) they use the driver `dummy`, which 2.0.8 and
older need set by hand (`SDL_VIDEO_DRIVER=dummy`).

Under XWayland (GNOME) X11 windows are placed on whole logical points (on
a 200 % scale in 2 px steps) and the window manager does not let them go
under the top bar or partly past the bottom edge of the monitor.


## macOS: applications (.app)

On macOS the emulators can be built as real applications (`make
portable-mac`, see [build_osx.md](../build_osx.md)): `mz800emu.app`,
`mz1500emu.app`, `mz700emu-pal.app` and `mz700emu-ntsc.app`. An emulator
started from an application differs from one started as a plain program in
two things:

- Settings, breakpoints, labels, RAM disk backups and the default folders
  for screenshots and recordings are in
  `~/Library/Application Support/<application name>/` (for example
  `~/Library/Application Support/mz800emu/`), not next to the program.
  Nothing is written into the application. `--home-dir`, `--cfg-dir` and
  `--config` override this.
- A file can be opened with a double click, by dropping it onto the icon in
  Finder or in the Dock and with Open With, also when the emulator is
  already running. It is handled the same way as a file on the command line
  (see [Opening files](#opening-files)): a single `.mzf` file is run. A file
  dropped onto the window behaves as on the other systems (an `.mzf` file is
  opened as a tape).


## Keyboard mapping

Most keys are located in the same positions as the MZ-800 — like in the emulator from Zdenek Adler.

### Specialities & Differences

| Sharp key    | PC key                  |
|--------------|-------------------------|
| `GRAPH`      | CapsLock                |
| `ALPHA`      | `\` (both keys, see below) |
| `BLANK_KEY`  | `~`                     |
| `ESC`        | Esc, or End             |
| `INST`       | Insert                  |
| `DEL`        | Backspace, or Delete    |
| `@`          | F6                      |
| `\`          | F7                      |
| `?`          | F8                      |
| `LIBRA`      | F9                      |

**Note on `ALPHA`:** On keyboards with a Czech (and generally ISO) layout there
are two physical keys that produce `\`: the standard Backslash and the ISO key
next to the left Shift (reported by the PC as "Oem102" / Non-US Backslash). Both
act as `ALPHA` - no need to worry about which one you have.


### Differences between models (MZ-800 vs MZ-700 / MZ-1500)

The MZ-700 and MZ-1500 keyboards differ from the MZ-800: they have no TAB
key. In its place sits a longer ALPHA key (same width as TAB on the MZ-800),
so the SHIFT row has one key fewer and the left SHIFT is the same size as the
right one. The host Tab key therefore acts as ALPHA on the MZ-700 and
MZ-1500.

| Sharp key    | MZ-800        | MZ-700 / MZ-1500          |
|--------------|---------------|---------------------------|
| `ALPHA`      | PC `\`        | PC `\` or PC Tab          |


## Command-line options

The emulator supports a small set of long options. Options not listed below
are rejected with an error - use `--help` for a generated listing.

| Option | Argument | Description |
|--------|----------|-------------|
| `--help` | - | Print the option list and exit. |
| `--version` | - | Print the version, revision, build date, source origin (branch, commit, uncommitted changes, when available), compiler, compiled-in features, SDL and GLib versions and the host OS, then exit. Works in every binary (`mz800emu`, `mz700emu-pal`, `mz700emu-ntsc`, `mz1500emu`) and with `--mcp-pipe`; neither the emulator nor a window is started. |
| `--console` | - | Windows only: allocate a console window for stdout/stderr. |
| `--new-process` | - | Open the files from the command line in this new emulator instead of handing them over to a running one. See [Opening files](#opening-files). |
| `--run-mzf` | `<filepath>` | Automatically load and run the given MZF file after the emulator boots. The program starts as if the ROM had loaded it from the tape, without running the ROM loader; register BC holds the device code set in the menu HW & Devices > CMT > CMT Options > Device for Direct MZF Start (default CMT). |
| `--run-mzf-device` | `<cmt\|fd\|qd\|rd\|value>` | With `--run-mzf`: the device code in register BC, as if the program was loaded from that device: `cmt` (0100h, on MZ-700 0000h - the value the ROM leaves after a tape load), `fd` (0200h), `qd` (0300h), `rd` or `sram` (0000h), or a number 0-65535 (`512`, `0x0200` or `0200h`; a decimal number is written without leading zeros (`0200` is an error, write `0x0200` or `0200h`)). Some programs, for example the BASIC 1Z-016, choose their default device by it. Applies to this start only; the setting in the menu and in the INI file is kept. An invalid value or a missing `--run-mzf` is an error. |
| `--cmt` | `<filepath\|dir>` | Insert a tape into the virtual cassette recorder at startup: `.tmz`, `.tzx`, `.mzf`, `.m12`, `.mzt`, `.tap`, `.wav` or `.wave` (see [devices/cmt.md](devices/cmt.md)). If the CMT hack is on, it is turned off for this session only (the `.ini` keeps the original setting). In the window, the Virtual CMT window opens. Can be given several times: more files make a new tape from all of them in the given order (a file given twice is on the tape twice; the tape has no file until you save it). A directory adds its `.mzf`, `.m12` and `.mzt` files in the order of `--cmt-order`. A file that cannot be imported is reported (`The remaining files were not imported.`) and the emulator runs with the files before it. Missing file or directory, unknown extension or a directory without such a file = error and exit. |
| `--cmt-recursive` | - | With `--cmt <dir>`: also take the files from subdirectories (by name: the files of a directory first, then its subdirectories; a directory link is skipped). Without `--cmt` = error and exit. |
| `--cmt-order` | `<name\|time>` | With `--cmt <dir>`: the order of the files from a directory - `name` (numbers as numbers, `game2` before `game10`) or `time` (modification time, oldest first, all files together). Applies to this start only; the setting **CMT Options > Directory Order** (`[CMT] dir_order`) is kept. Without `--cmt` = error and exit. |
| `--cmt-play` | - | With `--cmt`: press PLAY after inserting the tape. When the emulator boots through the ROM, the ROM stops the tape motor during its startup, so the tape stands in PLAY with the motor off (Paused); it plays at once only together with `--run-mzf`. |
| `--cmt-play-pause` | - | With `--cmt`: the tape stands in PLAY with the motor off (Paused) and starts moving when the ROM or the program turns the cassette motor on (e.g. `LOAD` in BASIC, loading from the monitor). Cannot be combined with `--cmt-play`. |
| `--cmt-boot` | - | MZ-800 only, with `--cmt`: like `--cmt-play-pause`, and the emulator holds the C key from start until the ROM turns the motor on, so the boot menu loads the program from the tape. Works in both positions of the mode switch. Cannot be combined with `--run-mzf` or `--cmt-play`. With the external recorder (`--cmt-external` or the option in the .ini file) the emulator starts the tape itself when the ROM turns the motor signal on, and the tape then runs whatever the program does with the motor. |
| `--cmt-external` | - | Turns the external tape recorder on for this start only (the option **External recorder** of the Virtual CMT window): the computer does not control the motor of the recorder, so a program that switches the motor off does not stop the tape. The setting in the .ini file is not changed, and neither is it by switching the option during such a run. Works also without `--cmt`. With it `--cmt-play` plays from the start and `--cmt-play-pause` leaves the tape standing until you press Play. Example for a tape with a loader that reads on after the ROM has switched the motor off: `--cmt tape.wav --cmt-boot --cmt-external`. |
| `--fdd` | `<N>=<filepath>` | Insert a DSK image into floppy drive N at startup; the option can be repeated. N 0-3 = drives FDD0-FDD3 of the FDC controller (ports 0xD8 - 0xDF), 4-7 = drives FDD0-FDD3 of the secondary FDC1 controller (ports 0x58 - 0x5F, must be connected). It replaces the disk from the `.ini` in the same drive and the path is saved to the `.ini` like a disk inserted from the menu (unless you use `--no-save-ini`). A missing file, a number outside 0-7 or a drive given twice = error and exit; a disconnected FDC1 or an image that cannot be opened = error (in `--headless` exit with code 3, in the window a pause). See [devices/fdc.md](devices/fdc.md). |
| `--fdd0` .. `--fdd7` | `<filepath>` | Same as `--fdd <N>=<filepath>` for drive 0-7. |
| `--fdd-readonly` | `<N>` | Write-protect drive N (0-7) for this run only; the option can be repeated. Applies to a disk inserted from the command line or from the `.ini`; the `.ini` setting is not changed. |
| `--qd` | `<filepath\|dir>` | Insert a Quick Disk at startup: an `.mzq` or `.qdf` image (the drive switches to MZ-1F11) or a directory with MZF files (virtual Quick Disk). It replaces the medium from the `.ini`, also when the drive is on the Unicard boot loader (Unicard stays connected), and the path is saved to the `.ini` like a medium inserted from the menu (unless you use `--no-save-ini`). Works in all binaries and with `--mcp-pipe`. A missing file or directory or `--qd` given twice = error and exit; an image that cannot be opened = error (in `--headless` exit with code 3, in the window a pause). See [devices/qdisk.md](devices/qdisk.md). |
| `--qd-readonly` | - | Write-protect the Quick Disk for this run only. Applies to a medium inserted from the command line or from the `.ini` and to media inserted later; the `.ini` setting is not changed. |
| `--cdl-mode` | `<off\|window\|always>` | Set the CDL (Memory Heatmap) recording mode. |
| `--cdl-dir` | `<dirpath>` | Set the target directory for CDL export. The directory is created on export if it does not exist. |
| `--cdl-name` | `<basename>` | Set the CDL export basename (without `.json`). The full meta path is `<dir>/<name>.json`; per-region binary files are saved as `<dir>/<name>_<region>.cdl`. |
| `--cdl-save-on-exit` | `<on\|off>` | Enable/disable automatic CDL export when the emulator exits. |
| `--cputrack-mode` | `<off\|window\|always>` | Set the CPU Tracking Log recording mode (one of four trace-suite subsystems). |
| `--cputrack-dir` | `<dirpath>` | Target directory for cputrack export. |
| `--cputrack-name` | `<basename>` | Basename for cputrack export files. |
| `--cputrack-chunk-mb` | `<N>` | RAM chunk size before disk swap (default 64). |
| `--cputrack-max-total-mb` | `<N>` | Max total recording size in MB, 0 = unlimited (default 2048 = 2 GB). |
| `--cputrack-save-on-exit` | `<on\|off>` | Auto-finalize cputrack export when the emulator exits. |
| `--cputrack-regs` | `<on\|off>` | Record CPU registers with every instruction (format 3, 32 bytes per record instead of 12; default off). |
| `--iorqlog-mode` | `<off\|window\|always>` | Set the IORQ Log recording mode. |
| `--iorqlog-dir` | `<dirpath>` | Target directory for iorqlog export. |
| `--iorqlog-name` | `<basename>` | Basename for iorqlog export files. |
| `--iorqlog-chunk-mb` | `<N>` | RAM chunk size before disk swap (default 64). |
| `--iorqlog-max-total-mb` | `<N>` | Max total recording size in MB, 0 = unlimited (default 2048 = 2 GB). |
| `--iorqlog-save-on-exit` | `<on\|off>` | Auto-finalize iorqlog export when the emulator exits. |
| `--intlog-mode` | `<off\|window\|always>` | Set the Interrupt Log recording mode. |
| `--intlog-dir` | `<dirpath>` | Target directory for intlog export. |
| `--intlog-name` | `<basename>` | Basename for intlog export files. |
| `--intlog-chunk-mb` | `<N>` | RAM chunk size before disk swap (default 64). |
| `--intlog-max-total-mb` | `<N>` | Max total recording size in MB, 0 = unlimited (default 2048 = 2 GB). |
| `--intlog-save-on-exit` | `<on\|off>` | Auto-finalize intlog export when the emulator exits. |
| `--hwlog-mode` | `<off\|window\|always>` | Set the HW Log recording mode. |
| `--hwlog-dir` | `<dirpath>` | Target directory for hwlog export. |
| `--hwlog-name` | `<basename>` | Basename for hwlog export files. |
| `--hwlog-chunk-mb` | `<N>` | RAM chunk size before disk swap (default 64). |
| `--hwlog-max-total-mb` | `<N>` | Max total recording size in MB, 0 = unlimited (default 2048 = 2 GB). |
| `--hwlog-save-on-exit` | `<on\|off>` | Auto-finalize hwlog export when the emulator exits. |
| `--hwlog-hs-decimation` | `<N>` | Decimate hwlog `GDG_VIDEO` HS/HBLN edges: emit every N-th edge. `0` = OFF (default; full rate is ~31000 events/sec). |
| `--all-traces-mode` | `<off\|window\|always>` | Shorthand: set the recording mode for ALL four trace-suite subsystems (cputrack, iorqlog, intlog, hwlog) at once. Per-subsystem `--<sys>-mode` takes precedence. |
| `--all-traces-dir` | `<dirpath>` | Shorthand: set the target directory for ALL four trace-suite subsystems. Per-subsystem `--<sys>-dir` takes precedence. |
| `--no-save-ini` | - | Do not write the `.ini` file at exit. CLI overrides become session-only. |
| `--no-version-check` | - | Scripted launch: no online version check at this start, even when the period saved in the `.ini` file says so; when the `.ini` file has no version check period (the first start or an older `.ini` file), the period stays unset. Without the option a start with a window uses the weekly default (see [Version check](#version-check)). Tools -> Version Check works as usual. |
| `--no-first-run-windows` | - | Deprecated, use `--no-version-check` (same effect; kept for existing scripts). |
| `--headless` | - | Run the emulator without a GUI window and without audio output. The SDL3 video and audio subsystems run in no-op mode (no SDL window, no audio device opened). The framebuffer is still rendered into memory (ready for later MCP frame Resources). Intended for CI / batch / subprocess scenarios with no display or audio device available (on Linux and BSD without a display server the SDL video driver `dummy` is used). The process keeps running until SIGINT (Ctrl+C), an SDL quit event or an exit condition of an unattended run (see below). Recommended to combine with `--no-version-check`. |
| `--video-driver` | `<auto\|x11\|wayland\|...>` | SDL video driver. `auto` (default): on Linux and BSD `x11` (through XWayland) with `wayland` as a fallback, because tool windows can be dragged out of the main window only with `x11`; elsewhere the SDL default. Any other value is passed to SDL as is (one driver or a comma-separated list) and overrides the `SDL_VIDEO_DRIVER` environment variable; if the driver cannot be used, the emulator exits with an error. See [Linux: tool windows and Wayland](#linux-tool-windows-and-wayland). |
| `--maxspeed-bench` | - | Start directly in MAX SPEED and periodically (every 5 s) print the MAX SPEED benchmark report to the console (efficiency %, throughput, FB-FPS, distribution). Intended for headless emulation efficiency measurement. Combine with `--headless` and `--run-mzf`. See [`maxspeed-benchmark.md`](maxspeed-benchmark.md). |
| `--speed` | `<percent\|max>` | Set the emulation speed at start: `max` = MAX SPEED (no real-time pacing), an integer 1-4000 = custom speed in percent (100 = normal). Works in the window and with `--headless` (where emulation otherwise runs in real time). Invalid value = error and exit. Combined with `--maxspeed-bench`, MAX SPEED wins. |
| `--mode-switch` | `<700\|800>` | MZ-800 only: position of the rear mode switch (SW1) - `700` = MZ-700 mode, `800` = MZ-800 mode. The ROM reads the switch when it starts a program. Overrides the `[MZ800] mode_switch` value from the `.ini` (same as the Rear DIP Switch menu). Invalid value = error and exit. |
| `--record` | `<file.avi>` | Start video recording right after startup. See [`video-recording.md`](video-recording.md). |
| `--record-frames` | `<count>` | Stop video recording after the given number of frames; with `--headless` the emulator then exits. |
| `--audio-capture` | `<folder>` | Start an audio capture into the folder right after startup (channel levels, PSG writes, reference.wav, sdl.wav; the files are selected in Tools -> Audio Capture -> Settings...). See [`audio-capture.md`](audio-capture.md). |
| `--audio-capture-frames` | `<count>` | Stop the audio capture after the given number of frames; with `--headless` the emulator then exits. |
| `--exit-after-frames` | `<N>` | Unattended run: end after N emulated frames, exit code 0. See [Unattended runs](mcp-server/headless-mode.md#unattended-runs). |
| `--timeout-frames`, `--timeout-seconds` | `<N>`, `<S>` | Unattended run: exit code 2 (timeout) after N frames / S emulated seconds, unless another condition came first. |
| `--exit-on-pc`, `--fail-on-pc` | `<addr>[,skip=N][,code=C]` | Unattended run: end when the CPU executes the address; exit code C (default 0), or 1 for `--fail-on-pc`. Can be repeated. |
| `--exit-on-write`, `--exit-on-out` | `<addr>[=VAL]...`, `<port>...` | Unattended run: end when the program writes to the memory address / I/O port; exit code = the written value, or `code=C`. Can be repeated. |
| `--bpt` | `<file.bpt>` | Unattended run: load breakpoints from the file (the automatically loaded set and variables are not used in an unattended run, nothing is saved at exit). A breakpoint with the action `exit` ends the run. |
| `--result-json`, `--automation-dir` | `<file>`, `<folder>` | Unattended run: write the result (reason, exit code, time, registers, hashes, artifacts) as JSON; `--automation-dir` also saves `screen.png`. |
| `--exit-screenshot`, `--exit-snapshot` | `<file>` | Unattended run: save the final screen as PNG / the final state as a snapshot. |
| `--replay-record` | `<file>` | Record the inputs of the run into a replay file (`.mzr`) from the first frame; the file is written when the emulator exits. See [Replay](replay.md). |
| `--replay-hash-interval` | `<N>` | With `--replay-record`: frames between state hashes (1-100000, default 50). |
| `--replay` | `<file>` | Play a replay file back from its start snapshot; live input is ignored, the playback pauses at the end or at the first differing frame. |
| `--exit-at-replay-end`, `--replay-verify` | - | With `--replay`: end the run at the end of the playback - exit code 0, 4 when the state differs, 3 when the replay cannot start. `--replay-verify` also runs at MAX SPEED. |

### Opening files

A file can also be given to the emulator without an option - on the command
line (also by dropping it on the program icon or through a file type
association of the system) and by dropping it from a file manager on the
main emulator window:

```
mz800emu game.mzf
mz800emu disk1.dsk disk2.dsk
```

| File | What happens |
|------|--------------|
| `.dsk` | It is inserted into a floppy drive. Several images at once get the drives FDD0 to FDD3 of the FDC controller in turn. |
| `.mzq`, `.qdf` | It is inserted into the Quick Disk. A disconnected or virtual Quick Disk is switched to the MZ-1F11 drive first. |
| `.mzf` | From the command line a single file is run as with `--run-mzf`; dropped on the window, or together with other tape files, it is opened as a tape. |
| `.tmz`, `.tzx`, `.mzt`, `.m12`, `.tap`, `.wav`, `.wave` | It is opened as a tape in the virtual cassette recorder. Several files make one tape, like **Open...** in the Virtual CMT window. |
| `.mzs` | The snapshot is loaded. |
| `.mzr` | The input recording is played. |

The files are opened one by one, with the same questions and refusals as
from the menu: the emulator asks about unsaved changes and does not change
a medium while inputs are recorded. A file that cannot be opened is
reported with a message. The Virtual CMT window has its own rules (see
[devices/cmt.md](devices/cmt.md)).

**A running emulator**: when the command line has only files and the same
emulator (for example `mz800emu`) with the same configuration directory is
already running, the new process hands the files over and exits; the window
of the running emulator comes to the front. An emulator started without
files, with `--new-process` or with any other option always runs on its
own. The emulator started first takes the files.

A single `--` ends the options: everything after it is a file, even when
its name starts with a dash. In `--headless` mode, with `--mcp-pipe` and in
an unattended run the files without an option are not used (the console has
a warning); use `--run-mzf`, `--cmt`, `--fdd`, `--qd` or `--replay`.

### CDL export layout

A CDL export consists of one `meta.json` file plus one binary file per
memory region. With `--cdl-dir ./my-runs/` and `--cdl-name session1`
the produced layout is:

```
./my-runs/
    session1.json                # meta + region table (text)
    session1_bus.cdl             # 64K cells × 16 bytes (R, W, X, S uint32 LE)
    session1_ram.cdl
    session1_rom-lower.cdl
    ...
    session1_iorq-8bit.cdl
```

The `meta.json` contains the absolute filenames of the per-region files,
so the GUI Import action only needs the meta file - it parses the region
table and loads the referenced files from the same directory.

### Persistence

CLI options for the CDL settings (`--cdl-mode`, `--cdl-dir`, `--cdl-name`,
`--cdl-save-on-exit`) override the values loaded from the `.ini` file.
On exit the `.ini` is rewritten with the current (overridden) values, so
the override becomes the new default for next runs.

To test a setting without making it permanent, combine the override with
`--no-save-ini`:

```
mz800emu --cdl-mode always --no-save-ini
```

### Examples

```
mz800emu --help

# Boot with a specific MZF, record CDL while debug window is open,
# export CDL on exit (settings persisted to .ini):
mz800emu --run-mzf "Batman Demo.mzf" --cdl-mode window --cdl-save-on-exit on

# One-shot session: record CDL always, export on exit, do not change .ini:
mz800emu --cdl-mode always --cdl-save-on-exit on --no-save-ini

# Custom export directory + custom basename:
mz800emu --cdl-mode always \
         --cdl-dir ./my-cdl-runs/sapo-p/ \
         --cdl-name run-2026-05-01 \
         --cdl-save-on-exit on
```

For details about the CDL file format and per-file semantics see
[`../cz/debugger/formats/cdl_format.md`](../cz/debugger/formats/cdl_format.md) (Czech).


## trace-suite (CPU Tracking, IORQ, Interrupt, HW Logs)

Four independent sequential logging subsystems for deep analysis of
executed code, I/O traffic, interrupts and HW state changes. Each
subsystem can be activated independently via `--<sys>-mode=<off|window|always>`
where `<sys>` = `cputrack` / `iorqlog` / `intlog` / `hwlog`. Per-subsystem
options follow the same pattern as CDL (`-dir`, `-name`, `-save-on-exit`)
plus chunk/total limits for streaming recording.

Output structure (per recording directory):

```
./trace-suite/
    cputrack.json                    # meta + chunks anchor + initial regs/RAM dump
    cputrack_initial_ram.bin         # 64 KB CPU RAM snapshot
    cputrack_initial_vram.bin        # 32 KB VRAM (MZ-800)
    cputrack_initial_memext.bin      # 512 KB Memext (if attached)
    cputrack.000.bin                 # chunk 0 - 12 B per CPU instruction
    cputrack.001.bin                 # chunk 1
    ...
    iorqlog.json                     # meta + chunks anchor
    iorqlog.000.bin                  # 24 B per I/O event
    intlog.json
    intlog.000.bin                   # 24 B per interrupt event
    hwlog.json
    hwlog.000.bin                    # 24 B per HW state change event
```

Per-subsystem format details:

- [`../cz/debugger/formats/CPU-track_format.md`](../cz/debugger/formats/CPU-track_format.md) - CPU Tracking Log (Czech)
- [`../cz/debugger/formats/IORQ-log_format.md`](../cz/debugger/formats/IORQ-log_format.md) - IORQ Log (Czech)
- [`../cz/debugger/formats/INT-log_format.md`](../cz/debugger/formats/INT-log_format.md) - Interrupt Log (Czech)
- [`../cz/debugger/formats/HW-log_format.md`](../cz/debugger/formats/HW-log_format.md) - HW Log (Czech)
- [`../cz/debugger/Trace_Suite.md`](../cz/debugger/Trace_Suite.md) - User overview, GUI menu, INI persistence (Czech)

Other debugger documents:

- [`debugger/code-coverage.md`](debugger/code-coverage.md) - Code coverage:
  executed code and branch results (Coverage tab in CPU Profiler, marks in
  Disassembly, `--coverage*`, `[COVERAGE]`, lcov via `docs/tools/`)
- [`debugger/bus-map.md`](debugger/bus-map.md) - Bus Map (HW & Devices
  menu): who owns which I/O port and MMIO address (board chips, on the
  MZ-700 also expansion devices),
  output stage, conflicts, undriven-bus model, activity
- [`debugger/ram-write-log.md`](debugger/ram-write-log.md) - RAM Write Log:
  who wrote a byte, write history of a cell, newest writes
  (`--ramlog-*`, `[RAMLOG]`)
- [`debugger/memory-search.md`](debugger/memory-search.md) - Memory Search:
  find a variable (lives, score, timer) by narrowing candidates, then
  Watch, write breakpoint or Freeze (`[MEMSEARCH_WINDOW]`)
- [`debugger/disassembler-window.md`](debugger/disassembler-window.md) -
  standalone Disassembler window V1 (range disasm, S/L/D/W auto-labels,
  sym_db/CDL gating, export .asm/.s for pasmo/sjasmplus/sdcc-asz80)

### Examples

```
# Record CPU instructions during a session, into custom directory:
mz800emu --run-mzf program.mzf --cputrack-mode always \
         --cputrack-dir ./traces/batman/ --cputrack-name run-001 \
         --cputrack-save-on-exit on

# All four subsystems at once:
mz800emu --cputrack-mode always --iorqlog-mode always \
         --intlog-mode always --hwlog-mode always

# Same effect using the shorthand (active + shared directory):
mz800emu --all-traces-mode always --all-traces-dir ./logs/run-1/

# Mix shorthand with one per-subsystem override (everything always
# except hwlog, which stays off):
mz800emu --all-traces-mode always --hwlog-mode off

# Constrain disk usage with chunk size + total cap:
mz800emu --cputrack-mode always \
         --cputrack-chunk-mb 32 --cputrack-max-total-mb 512
```


## Overlay menu

The `F10` key (or `Alt` + left mouse button over the picture, or the
**Overlay Menu...** item of the classic menu) opens a
full-screen menu over the emulator picture; `F10` or `Esc` closes it. Opening
the menu pauses the emulation and closing it restores the state from before.
Six tabs (digits `1` to `6`): Media (floppy disks, cassette, Quick Disk,
recently inserted media), Machine, Display, Sound, Input and Capture. The
classic menu on the right mouse button works as before; over the open
overlay menu the right mouse button closes it and opens the classic menu.
For details see [`overlay-menu.md`](overlay-menu.md).

## UI scale

Interface -> UI Scale sets the size of the text and controls in the menus
and in all tool windows: 75, 90, 100 (default), 110, 125 or 150 %. The value
multiplies the scale of the monitor the main window is on, so on a monitor
set to 175 % the default 100 % gives the same size as before. The change
applies at once, without a restart; the emulator picture and the overlay
menu do not change. Windows that already have a stored size keep it, so
after a larger change some of them may need resizing by hand.

The setting is stored in the INI file as `[UI] ui_scale_percent`. Like other
numbers in the INI file it is written in hexadecimal (`0x4b` = 75 %,
`0x64` = 100 %, `0x96` = 150 %); a value outside 75 to 150 % is clamped to
the nearest limit.

## Cassette recorder (Virtual CMT)

HW & Devices -> CMT -> Show Virtual CMT (`Alt + C`) opens the virtual
cassette recorder: TMZ, TZX, MZF, MZT, TAP and WAV tapes, playing the real
signal or loading at once through the CMT hack, recording what the computer
saves, saving the tape and programs to files, editing the tape and finding
programs in WAV recordings. For details see [`devices/cmt.md`](devices/cmt.md).

## Screenshots

Tools -> Screenshot -> Save Screenshot (`Alt + F`) saves a PNG of the picture
shown in the window; area (with or without the border) and scale (native dots
or 1x to 4x of the window) are set in Settings... Record Changed Frames
(`Alt + Shift + F`) saves every changed emulated frame, for finding animation
bugs. For details see [`screenshots.md`](screenshots.md).

## Sound

Interface -> Audio... opens the Audio Mixer window with the volume of the
speaker (CTC0) and of the PSG channels. The option **Hardware output filter**
(on by default, `[AUDIO] output_filter` in the INI file) turns on the low-pass
filter a real MZ-800 has between the sound chip and the amplifier (first
order, 346 Hz corner with the volume at maximum): the sound is duller, like
from the computer's own speaker. With the option off you get the previous,
brighter sound of the emulator. It can be switched at any time while running
and it also applies to the audio capture and the video recording.

The emulator makes up for the loss of volume behind the filter, as the
amplifier does on the real computer: by 8 dB with the filter on, by 4 dB with
it off (and in the MZ-700 emulators). A 440 Hz tone is therefore equally loud
in both states; low tones are 4 dB stronger with the filter on, high tones
weaker. The make-up gain does not change the ratios between the sources (the
speaker against the PSG). Peaks above 0.7 of full scale are softly
compressed, so even all sources at full level do not clip the output hard;
below that the output is exactly linear. The make-up gain is a choice of the
emulator, not a measured value: the loudness of the real computer is set by
its volume knob.

The indicators in the Audio Mixer window show the peak: a channel playing at
full level with its volume at 0 dB lights its whole indicator, a constant
level (which is not audible) lights nothing. The indicator in the
**All channels** row shows the peak of the whole output before the master
volume and mute; lit amber segments at its end mean that the peaks are being
compressed. The slider in the same row sets all channels to the same volume.

The speaker (CTC0, beeps, music
through the 8253 and the tape signal) is AC coupled as on the real computer:
a constant level fades out within about a second. A constant level of the
whole output fades out the same way (MZ-800 and MZ-1500): there is a capacitor
in series behind the sound chip, the time constant of 0.57 s is calculated
from the schematic and oscilloscope measurements agree (0.55 s, range 0.44 to
0.69 s). When the computer is silent the output reaches zero within a few
seconds.

The master listening volume (**Master volume**) and **Mute** are in the
overlay menu on the Sound tab (`F10`, see [`overlay-menu.md`](overlay-menu.md))
and in the Audio Mixer window (mute is there a button with a speaker icon to
the right of Master volume; a muted output shows the icon crossed out). The master volume has a range of 0 to 200 %
(100 % by default, marked on the slider; a double-click sets it back): up to
100 % it attenuates, above 100 % it boosts by up to 6 dB and the sound then
goes through a soft limiter, so the peaks are not cut off. The emulation is
paused while the overlay menu is open; to hear the changes at once, turn on the **Listen** switch on the
Sound tab. They are applied only at the sound output of
the emulator, so they do not change the channel volumes and do not get into
the sound of a video or into the audio capture. The master volume is saved
(`[AUDIO] volume_master` in the INI file for 0 to 100 % and
`volume_master_boost` for the per cent above 100 %, written in hexadecimal
in the file, `0x00` to `0x64`); mute is not saved, the emulator
always starts unmuted. While muted, the title of the main window carries the
mark **MUTED**, both while running and while paused.

How well founded the sound output is:

- **MZ-800** - measured on a real computer (levels, filter, speaker coupling).
- **MZ-1500** - derived from the MZ-800, not measured.
- **MZ-700** - estimated from the schematic, without measurements. According to
  the schematic the MZ-700 has no filter in front of the amplifier, so the
  MZ-700 emulators do not have the option Hardware output filter (neither in
  the window nor in the INI file) and the sound uses the previous filters of
  the emulator. On the real computer the speaker is DC coupled; the emulator
  still lets a constant speaker level fade out, because a sound card cannot
  reproduce it and steps would click (there is no series capacitor as in the
  MZ-800). The speaker volume is the same as for an MZ-800 in
  MZ-700 mode. An MZ-800 in MZ-700 mode uses the sound path of the MZ-800.

## Audio capture

Tools -> Audio Capture -> Record Audio Capture (`Alt + Q`) records into a new
folder what the sound hardware does: changes of the channel levels, PSG
writes, the exact sound and the sound you hear (two WAV files to compare) -
for finding sound bugs. Also from the command line (`--audio-capture`) and
over MCP. For details see [`audio-capture.md`](audio-capture.md).

## Replay

Replay -> Record Inputs... records the inputs of a run (keyboard, joystick,
resets, debugger writes) from a start snapshot; Replay -> Play Replay...
repeats exactly the same run, also in a new process and at any speed, so a
bug can be studied again and again with other breakpoints or trace, and
stops at the first frame where the state differs. `--replay-verify` checks
a recorded run in CI. For details see [`replay.md`](replay.md).

## Plotter MZ-1P16 (MZ-800, MZ-1500)

HW & Devices -> Printer -> Plotter MZ-1P16 connected (or `--mz1p16` at
start) opens the plotter window and connects the emulated four-color pen
plotter to the printer interface; the plotter is connected while the
window is open. The window shows the drawing and saves it as a PNG
image. For details see [`devices/plotter.md`](devices/plotter.md).

## Memory Disk MZ-1R18 and snapshots

A snapshot keeps the state of the machine, also the connection, type and
size of the MZ-1R18 memory disk, but not the content of its SRAM (that is in
the backup file). When a loaded snapshot sets a different connection, type
or size than the settings (menu HW & Devices > Memory Disk, INI
[RAMDISK] mr1r18_*), the emulator stops writing the backup file for the rest
of the session: changes the program makes in the SRAM are not saved on exit,
on disconnect or on a settings change, and the backup file keeps its length
and content. The Memory Disk menu then shows "Backup file not written (state
from snapshot)", the console has a line about it and MCP sends the event
ramdisk.backup_detached. Writing comes back when you change the MZ-1R18
settings yourself in the Memory Disk menu (a new start takes the settings from the INI again): the memory disk loads the backup file again
and saves to it as usual. As the snapshot does not contain the SRAM content,
loading a snapshot with a different size resizes the live memory (cuts it
or fills it up with FFh) and the changes since the last write to the backup
file (exit, disconnect, settings change) are lost. A snapshot with the same connection, type and size
as the settings changes nothing. The state is saved in the snapshot, so a
later snapshot or a step back keeps it.

The same holds for a Pezik with a backup (0E8h and 68h): when a snapshot
connects or disconnects the Pezik differently from the settings, the backup
file is not written until you change the Pezik settings yourself (console,
event ramdisk.backup_detached with the field device). A snapshot with Pezik
0E8h resolves the ports shared with the MZ-1R18 the same way as connecting
the Pezik from the menu: a connected MZ-1R18 wins (Pezik 0E8h stays
disconnected), the RAM disk of the Unicard is first written to the SD card
and gives the ports up, and when it cannot be written, it stays and Pezik
0E8h is not connected.

## One file, one writer

At most one medium writes to one file on the host's disk: the MZ-1R18
backup, the RAM disk of the Unicard, the backup of Pezik 0E8h and 68h, the
Quick Disk image, floppy images and the images of IDE8 and GIDE disks. The same file is recognised also through
a different path or a hard link. A medium that does not write to the file (a
floppy drive in discard mode, the card's RAM disk with Read-only SD, a backup
that is not written) does not hold it.

A Quick Disk, a floppy drive or an IDE8 or GIDE disk that gets the file later
than another medium that already writes to it gets it write-protected (the
program sees the protection); see also [devices/ide8.md](devices/ide8.md) and
[devices/gide.md](devices/gide.md). The protection lasts until eject; the first medium going away
does not lift it. A Quick Disk or floppy drive you write-protected yourself
does not hold the file; when you remove the protection and another medium
writes to the file meanwhile, the emulator refuses it with a message and both
the protection and the setting stay.

A medium that holds its image in memory never writes that copy over newer
data of another medium. When you remove the protection of a Quick Disk or a
floppy drive, it first reads the image file again (another medium may have
written to it meanwhile); when the file cannot be read again or has another
length, the protection stays. A Quick Disk or floppy drive in discard mode
does not save its changes with **Save and switch** while another medium
writes to the file: the emulator shows a message and the mode and the
changes stay as they were. When you choose another backup file for a
connected Pezik or MZ-1R18, the emulator first writes the memory to the
previous backup file and then reads the new one (FFh where the new file is
missing or shorter); the new file never gets the content of the previous one.
When the new backup file exists but cannot be read (locked by another
program, no read permission), the emulator refuses the change with a message
and the RAM disk stays as it was; the same applies to connecting a
disconnected RAM disk. A backup that cannot be read at startup is not written
until you change the settings (as after a snapshot), so empty memory never
overwrites it.
When the memory of the MZ-1R18 or a Pezik cannot be written to its backup
file (a read-only file, a full disk), a change in the Memory Disk menu or in
the Pezik Settings window that would drop the memory or stop using the
backup (another backup file, type or size, a Pezik without a backup,
disconnecting) is refused: the memory, the connection and the settings stay
(see Unsaved changes below). A Pezik with a backup switched to a Pezik
without a backup keeps its memory, but writes it to the previous backup
first. When the emulator exits, it only reports the error. Removing the protection of a floppy drive or a Quick Disk is
refused when the drive now refers to another file than the one its image was
loaded from (after a snapshot of a replay of recorded inputs). Changing the
protection of a floppy drive opens its image again: when its changes cannot
be saved or the file cannot be opened again (a deleted file), the emulator
refuses the change with a message and the drive keeps the image. When the
image cannot be read only when it is opened again, the drive is empty, but
the settings keep the path and the previous protection.

Turning the protection of a Quick Disk or floppy drive that writes on saves
its unsaved changes first; when that fails, the protection is not turned on
and the changes stay in memory. Removing the protection then reads again
only a copy without own changes. In direct mode, removing the protection
opens the file for writing first; when that fails (a locked file, or one
made read-only after inserting), the protection stays. A file that was
read-only already when inserted keeps protecting the drive and removing
the protection only stores the choice. The same for switching the storage mode from cached: when the
changes cannot be saved, the mode does not change. Inserting another Quick
Disk image over an inserted one closes and saves the current image first, as
ejecting does.

### Unsaved changes

The own unsaved changes of a medium are never lost without an explicit
choice to discard them. Ejecting or replacing a floppy or Quick Disk image
(menu, keyboard shortcut, Recent, overlay menu F10, MCP), disconnecting or
switching the Quick Disk drive and RAM disk changes (Memory Disk menu, Pezik
Settings window) save the medium's changes first; when that fails (a
read-only file, a full disk, the drive refers to another file), the action
is refused and the medium and its changes stay. Replacing an image also
checks first that the new file can be opened; when it cannot, the drive
keeps the current image.

Actions that close a medium only as a side effect behave the same way:

- **the Unicard** - connecting a card that takes over the Quick Disk
  (loading the manager from Quick Disk, not from ROM Disk), disconnecting
  the card, changing its firmware or SD root while the card holds a floppy
  image from the SD card with changes. The Unsaved changes window then
  offers **Change without saving** (**Disconnect without saving** when
  disconnecting); with Cancel the card stays as it was.
- **starting a replay playback** (`.mzr`) - the playback does not start and
  the emulator reports the error `Unsaved changes: ...` with the medium,
  the file and the reason.
- **loading a snapshot** that changes the Quick Disk type - nothing is
  loaded and the emulator reports the error `Unsaved changes: ...`.

Playback and snapshots have no Unsaved changes window: fix the cause (make
the file writable, free disk space) or eject the image without saving
first.

The emulator then shows the **Unsaved changes** window: the medium, the
file and the save error. You can fix the cause (for example make the file
writable) and repeat the action, or choose **Eject without saving**,
**Replace without saving**, **Disconnect without saving** or **Change
without saving** (by the action). Everything that can be saved is then
saved and only the changes of the medium the window showed are discarded;
the console has a line about it. When another medium cannot be saved
either (for example when disconnecting all RAM disks), the action is
refused again and the window shows that medium; a medium you did not see
in the window is never discarded. The default
button is **Cancel** (Enter and Esc); the action is then not performed.

The choice in the window applies only to the medium the window showed, as
it was inserted. When the medium is changed in the meantime (another image,
the same image ejected and inserted again, another backup or a new
connection of a RAM disk; for example through MCP or by loading a
snapshot), the action is not performed, nothing is discarded and the
emulator reports it with a message. Repeat the action then.

MCP: `emu_media_eject`, `emu_media_insert`, `emu_periph_attach` and
`emu_periph_detach` (Quick Disk and the Unicard) without the argument `discard_unsaved`
refuse such an action with the error `Unsaved changes: ...` naming the
medium, the file and the reason; with `discard_unsaved: true` they discard
the changes of the medium the command closes and the result has
`discarded_unsaved`, the list of discarded media (`["FDD 0"]`,
`["Quick Disk"]`, empty = nothing was discarded). The changes of the medium
inserted when the command runs are discarded. MCP has no RAM disk
settings.

The MOUNT command of the Unicard (firmware 0.26 and 0.37) does not take a
user's drive whose changes cannot be saved; it ends with an error the
program sees (also MOUNT with an empty name) and the drive stays with the
user. The unit configuration MOUNT wrote to the SD card stays (as in the
firmware): the card tries it again at its next power-on. Firmware
uc1 leaves the drive too, the error is only on the console. When the
emulator exits, a save error of a RAM disk is only reported (console);
floppy and Quick Disk images that cannot be saved are shown in the **Disk
images not saved** window when the window is closed (see Quitting with
unsaved images below).

A RAM disk has no write protection, so it does not get a file another medium
already writes to. The emulator refuses an MZ-1R18 or Pezik choice in the menu
and in the Pezik Settings window with a message and changes nothing. The
card's MOUNT 4 command of such an image ends with an error the program sees,
and the RAM disk in use stays. When the emulator starts and when it loads a
snapshot, it has to set the state up: the MZ-1R18 or Pezik yields (it keeps
working, but its backup file is not written until you change its settings)
and the card's RAM disk yields only to a Quick Disk or a floppy drive (the
changes stay in memory until the card attaches the image again, even when the
Quick Disk or the floppy leaves: the file may have newer data). The console
has a line about each refusal and yield. The emulator shows the state too:
the Memory Disk menu shows a yielded MZ-1R18 or Pezik (a Pezik also in the
Pezik Settings window), the Unicard menu a refused image and a yielded RAM
disk of the card.

### Saving a floppy or Quick Disk image

The emulator saves a floppy or Quick Disk image in cached mode (also
**Save and switch** from discard mode) so that a write error never leaves
only a damaged file:

1. First it writes the whole image from memory to a new file next to the
   original, the recovery copy `<name>.rescue-YYYYMMDD-HHMMSS.<extension>`
   (date and time of the save; when a file of that name exists already,
   `-1`, `-2` ... is added), for example `game.rescue-20261207-165908.dsk`.
   The copy keeps the extension of the original, so the file chooser shows
   it among images of the same kind. The copy counts only when it was
   written to the disk completely and closed without an error.
2. When the copy cannot be created or written next to the original (a
   read-only directory, a full disk), it is written with the same name to
   the subdirectory `rescue` of the configuration directory (the program
   directory by default, in a macOS application
   `~/Library/Application Support/<application name>/`, otherwise
   `--home-dir` or `--cfg-dir`); the
   subdirectory is created when it is needed. When that fails too, the
   save ends with an error and the original stays as it was.
3. Only then it overwrites the original: without truncating it first and
   in place (the file is not deleted or renamed, hard links and file
   permissions stay), at the end it truncates it to the image length if
   it is longer. A deleted original is created again.
4. When the original was written completely and closed without an error,
   the copy is deleted.

Before the emulator overwrites the original, it checks that the file has the
same content as when it was inserted or last saved. When another program
(or another drive of the emulator) has changed it in the meantime, the
original stays as it is, only the recovery copy is made and the emulator
reports an error ("the file changed on the disk since it was inserted or
last saved ..."). The **Unsaved changes** window and the **Disk images not
saved** window then offer **Overwrite the file**: it saves the changes from
the emulator over the other change. The choice applies only to the medium
the window showed it for. MCP cannot overwrite the file this way: the
command ends with the error `Unsaved changes: ...`, and with
`discard_unsaved: true` it discards the changes from the emulator. Direct
mode is not checked.

A save therefore needs free space for one more complete copy of the
image. Direct mode writes straight to the file and makes no copy.

When writing the original fails, the copy stays and the emulator reports
the error with its path: "a complete copy of the image is in '<path>'".
The message also says whether this attempt left the original unchanged
("this attempt did not change the file") or whether it may be incomplete
("the file may be incomplete"). The changes stay in memory as unsaved,
the emulator refuses ejecting or replacing the image and the **Unsaved
changes** window shows the path of the copy in the error (see Unsaved
changes above). The next save after you remove the cause (free space,
allow writing) writes the newest data to the original and deletes the
copy; when the image has not changed meanwhile, it uses the same copy.
When even writing the copy fails (also in the configuration directory),
the message names both errors and the original stays unchanged.

A copy left after an error is not deleted on eject without saving
(**Eject without saving**), on replacing or closing the image or when
the emulator exits: it stays on the disk and the console has a line with
its path. Delete it yourself when you have recovered the data or no
longer need it.

### Quitting with unsaved images

When floppies or the Quick Disk have unsaved changes when you close the
emulator window, the emulator pauses the emulation and tries to save them
all. When that takes longer, it shows the **Quitting** window with the
message "Saving disk images..." and the button **Cancel quit**. When the
tape has unsaved changes too, it asks about the tape first (see
devices/cmt.md) and saves the floppies after that. When saving succeeds,
the emulator quits as before.

When an image cannot be saved, the **Disk images not saved** window
appears. For each such medium (Floppy drive FDD n, Quick Disk) it shows:

- **File** - the image file,
- **Error** - the save error,
- **Data** - where the current data are: complete in the recovery copy
  ("The current image is complete in the recovery copy below. Open the
  copy next time: the original file may be incomplete."), the copy holds
  only an older state from an earlier failed save ("... holds an older
  state from an earlier failed save."), or nowhere ("... could not be
  saved anywhere and no copy exists."),
- **Recovery copy** - the path of the recovery copy, when there is one,
- **Save as...** - saves the whole current image to another file; after
  success the medium has the row **Saved as** with the path.

Buttons:

- **Retry** - tries again to save all media to their files (for example
  after freeing space or closing a program that locked the file). When
  everything is saved, the emulator quits and deletes the copies;
  otherwise the window shows what still cannot be saved.
- **Save as...** (of a medium) - opens the file chooser in the directory
  of the original with the proposed name `<name>-saved.<extension>`. The
  image is written to a temporary file next to the target first and
  replaces the target only when it is complete and verified; when that
  fails, the target stays as it was and the medium shows the error "Save
  as failed: ...". The original, the path in the settings and the unsaved
  changes flag do not change: at the next start the emulator inserts the
  original file again, so open the saved file yourself. A target is
  refused when it is the original or the recovery copy of a medium, a file
  of another inserted medium (floppy, Quick Disk, RAM disk backup, the
  image of a connected ROM Disk, tape, IDE8 or GIDE image, printer output), a file the emulator writes to (the files of
  a running audio capture including `capture.json`, the PSG write log), a
  file in the SD card of a connected Unicard (also when the path goes
  through a link or a directory junction), or a file that Save as of
  another medium wrote during the same quit.
- **Overwrite the file** (of a medium) - only when another program has
  changed the file in the meantime: saves the changes from the emulator
  over it.
- **Cancel quit** (also Esc) - the emulator does not quit, the media stay
  inserted with their changes and the emulation continues (when quitting
  paused it).
- **Quit anyway** - quits without another attempt to save the media the
  window showed. Their data stay only in a recovery copy (Data:
  complete), an older copy has only an older state and changes without a
  complete copy are lost. The message above the buttons sums this up.

When you save all media with **Save as...**, the buttons are only
**Cancel quit** and **Quit**. **Quit** and **Quit anyway** apply only to
the media in the window as they were shown: when a medium is replaced
meanwhile or a program writes to it again (the emulation was started
for example over MCP), the emulator tries to save it again when it quits
and reports an error on the console. The console has a line starting
with `[EXIT]` about every step.

When the window is closed while an input replay plays, the emulator stops
the playback first ("Stopping replay playback...") and then saves your
media. When the playback cannot be stopped, the window shows the reason
with the buttons **Retry** and **Cancel quit**.

Quitting without a window (`--headless`, MCP, unattended runs, Ctrl+C in
the console) does not ask: the emulator makes the same last attempt to
save the media, prints for each unsaved medium the file, the error and the
path of the copy (or that the data are lost) on the console and ends with
exit code 5 instead of 0 (see [Unattended
runs](mcp-server/headless-mode.md#unattended-runs)). After **Quit anyway**
and **Quit** in the window the exit code is 0. RAM disks (MZ-1R18, Pezik)
and the second Quick Disk drive of the Unicard are not part of this
window.

### Recovering data from a recovery copy

A recovery copy is the complete image of the medium at the moment of the
save. You find it:

- in the error message (the Unsaved changes window, row Error) and in the
  Disk images not saved window (row Recovery copy),
- on the console (the `[EXIT]` lines when quitting and the "stays in"
  line after an eject without saving),
- next to the original as `<name>.rescue-YYYYMMDD-HHMMSS[-N].<extension>`,
  or in the subdirectory `rescue` of the configuration directory.

Steps:

1. The copy shown by the last message is the one to use. When several
   copies of the same image are left, the newest state is in the one with
   the latest date and time in its name. A copy the Disk images not saved
   window describes as an older state does not have the current data.
2. You can insert the copy into the drive right away (Mount, Recent) and
   work with it as with an image.
3. To put it in place of the original, eject the image or quit the
   emulator (an inserted image could be written to the original again),
   rename or delete the original and rename the copy to the name of the
   original. An original after the error "the file may be incomplete" is
   usually incomplete; do not use it until you have checked the data.
4. The emulator does not delete copies left after an error. Delete the
   remaining copies when you have recovered the data.

## Unicard

The Unicard with an SD card (a directory on the host's disk) and a choice of
firmware: uc1 and uc3 0.37 on the MZ-800, uc3 0.26 on the MZ-700 and
MZ-1500 (menu HW & Devices > Unicard). Firmware, SD card, loading the
manager, card units, the card network (the network cable is plugged in by
default) and the differences from the real card: see
[devices/unicard.md](devices/unicard.md).

## GIDE card (experimental)

The card of Tilmann Reh (1995) with two IDE hard disks and a real-time clock,
on all three computers, disconnected by default (menu HW & Devices > GIDE
(experimental)). In the emulator it is built from documentation and has not
been verified on a real board. The computer cannot boot from it. Ports, disk
images, input replay and snapshots: see [devices/gide.md](devices/gide.md).

## Expansion devices (MZ-700)

The MZ-700 emulator can connect optional expansion units of the real MZ-700
from the menu **HW & Devices** (each unit has its own submenu with the
options and **Settings...**, a window with all options of the unit);
by default none is connected.

| Unit | Description |
|------|-------------|
| PCG-700 (HAL) | programmable character generator, 2 KB RAM for the characters 80h-FFh, see [devices/pcg700.md](devices/pcg700.md) |
| SUC 80-column kit | 80 columns x 25 rows from the existing VRAM (kit of the Sharp Users Club UK), see [devices/suc80.md](devices/suc80.md) |
| K&P 80 Column Card | 80-column card of Kersten & Partner with its own video RAM and an output for a second monitor (window K&P 80 Column Monitor), see [devices/kp80.md](devices/kp80.md) |

The expansion devices share the Z80 data bus as on the real machine: each
one declares how it drives the bus (write only, tri-state driver, some
bits), a write reaches every device decoding the address and a read is
composed from the answers of all of them. Bits nobody drives return the
undriven-bus model (by default the last byte read from memory; optionally
a constant, INI section `[DEVBUS]`, keys `bus_idle`, `bus_idle_value`) -
not measured on real hardware. Two drivers on the same bits are a
conflict; the default policy does not connect the second device
(`conflict = refuse`), the policies `and` and `first` are models for
experiments and report every conflicting read. The debugger window Bus
Map shows who owns which address ([debugger/bus-map.md](debugger/bus-map.md)).

## MAX SPEED benchmark

Measuring emulation efficiency in MAX SPEED mode - how much "real MZ-800 time"
gets executed per one real second (100 % = real hardware speed). Open the window
from the **Emulator -> MAX SPEED Benchmark...** menu; the `Alt + T` key prints the
report to the console and `Alt + Shift + T` resets the measurement. For headless
measurement use the `--maxspeed-bench` option.

For details see [`maxspeed-benchmark.md`](maxspeed-benchmark.md).

## About window and DSK Tools

**About...** (the root menu, the right mouse button over the picture) shows
the version and the build, a photo of the machine (it grows with the UI
scale up to the width of the text), the web page, the copyright (2015 up
to the year of the build), thanks and the licence. **Close** or Esc closes
it; Esc that closes the menu of the web link closes only the menu. The
window opens only from the menu, not by itself on the first start.

**Tools -> DSK Tools...** opens the window **DSK Tools - mzdisk**: tools for
DSK images are in the separate application mzdisk. **Copy URL** copies the
address of its project page, **Open URL** opens it in the web browser (when
the browser cannot be opened, the window says so and stays open) and
**Close** (also Enter or Esc) closes the window. The global keyboard
shortcuts work while the window has the focus.

## Version check

The emulator checks online for a new version **once a week** by default.
On the first start (and with an older `.ini` file without the choice) it
uses this default without asking and saves it to the `.ini` file; the
settings window does not open by itself. That start also counts as the
last check, so the first check runs a week later and the first start shows
no window with its result.

**Tools -> Version Check -> Version Check Setup** sets the period and the
proxy server; the period **never** turns the check off. **Tools -> Version Check -> Make Online Version Check** checks now.
A period saved in the `.ini` file, including never, always applies.

Runs without a window (`--headless`, `--mcp-pipe`) and runs with
`--no-version-check` do not use the default: when the `.ini` file has
no period, the period stays unset and they do not check. With
`--no-version-check` there is no check at that start even when the period
saved in the `.ini` file says so. The older option `--no-first-run-windows`
is deprecated and has the same effect.


## Known issues

### ImGui

If you run into problems with the application remembering the wrong size or position of windows, you can edit or delete the `mz800emu-imgui.ini` file.
