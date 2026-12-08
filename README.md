# mz800emu

[![Build](https://github.com/michalhucik/mz800emu/actions/workflows/build.yml/badge.svg)](https://github.com/michalhucik/mz800emu/actions/workflows/build.yml)
[![Latest release](https://img.shields.io/github/v/release/michalhucik/mz800emu)](https://github.com/michalhucik/mz800emu/releases/latest)

<p align="center">
  <img src="ui_resources/imgui/images/mz800-photo.png" alt="Sharp MZ-800" title="Sharp MZ-800" width="270">
  <img src="ui_resources/imgui/images/mz700-photo.png" alt="Sharp MZ-700" title="Sharp MZ-700" width="270">
  <img src="ui_resources/imgui/images/mz1500-photo.png" alt="Sharp MZ-1500" title="Sharp MZ-1500" width="270">
</p>

An open-source emulator of the 8-bit Sharp **MZ-800**, **MZ-700** and **MZ-1500** home computers, with a full Z80 debugger and tools for automation.

The emulation is checked against the real machines: the timing of the GDG video chip, wait states, the sound output and many undocumented details were measured with a logic analyzer and an oscilloscope on a real MZ-800, MZ-700 and MZ-1500, and some of them cross-checked with a simulation of the GDG netlist (see [GDG Documented](https://www.ordoz.com/gdg-documented/)).

[Česky](README_cz.md)

## Download

Windows builds are attached to the [releases](https://github.com/michalhucik/mz800emu/releases). Unpack the archive and run `mz800emu.exe`, `mz700emu-pal.exe`, `mz700emu-ntsc.exe` or `mz1500emu.exe`. On Linux and macOS, build from source (see [Building](#building)).

Start with the user manual: [docs/en/README.md](docs/en/README.md). Press **F10** in the emulator window to open the overlay menu with media, machine, display, sound, input and capture settings.

## Highlights

- **Three machines, one codebase**: MZ-800, MZ-700 (PAL and NTSC) and MZ-1500, each as its own program.
- **Accuracy measured on real hardware**: cycle-accurate Z80A, exact GDG timing (VRAM wait states, mid-line mode and resolution switches, hardware scroll, undocumented display modes), ROM wait states of the MZ-700 and MZ-1500, sound filtered like the real output stage, timing derived from the real crystal.
- **Many peripherals**: cassette deck with tape editing, floppy disks, Quick Disk, RAM disks, ROM Disk, Unicard with its network, IDE8, plotter, MZ-700 expansion cards.
- **A full debugger**, including stepping backwards in time.
- **Automation**: an MCP server for AI agents and scripts, a headless mode for CI, deterministic input replay.
- **Capture**: screenshots, video recording and audio capture.
- **11 languages** of the user interface.

## Features

### Emulated hardware

- Z80A CPU ([z80-mz800](https://github.com/michalhucik/z80-mz800) library), GDG WHID 65040-032 video chip, i8253 CTC, i8255 PIO, Z80 PIO, SN76489AN PSG.
- MZ-800 with or without the MZ-1R25 VRAM extension; MZ-700 PAL and NTSC; MZ-1500 with PCG.
- **Virtual CMT** cassette deck: TMZ, TZX, MZF, M12, MZT, TAP and WAV; recording onto the tape, block editing, finding programs (also turbo and CP/M formats) inside WAV recordings. See [devices/cmt.md](docs/en/devices/cmt.md).
- Floppy disk controller WD279x with four drives (DSK and Extended DSK). See [devices/fdc.md](docs/en/devices/fdc.md).
- Quick Disk: MZQ and QDF images, or a directory with MZF files. See [devices/qdisk.md](docs/en/devices/qdisk.md).
- RAM disks MZ-1R18 and Pezik, MemExt memory extension, ROM Disk (MZ-800). See [devices/romdisk.md](docs/en/devices/romdisk.md).
- **Unicard** with firmware uc1 and 0.37 (MZ-800) and 0.26 (MZ-700, MZ-1500), including the SD card, the card's drives and its network. See [devices/unicard.md](docs/en/devices/unicard.md).
- IDE8 hard disk interface, MZ-1P16 plotter ([devices/plotter.md](docs/en/devices/plotter.md)), joysticks.
- MZ-700 expansion: PCG-700 ([devices/pcg700.md](docs/en/devices/pcg700.md)), SUC 80-column kit, K&P 80 Column Card.
- Images with unsaved changes are never dropped silently: when they cannot be saved, the emulator keeps them and says why.

### Debugger

- Disassembly with an inline assembler, a CPU registers window, breakpoints with conditions, groups and actions ([breakpoints](docs/en/debugger/breakpoints/README.md)), watches, symbols, bookmarks and variables.
- **Step back**, Reverse Continue, Step Back Over / Out and Run Back to Cursor ([replay.md](docs/en/replay.md)).
- Memory Browser ([memory-browser](docs/en/debugger/memory-browser/README.md)), Memory Map, Memory Heatmap, Memory Search, Memory Diff, RAM Write Log.
- State windows of every chip, I/O Ports, Bus Map, Events, CPU Profiler with code coverage, call stack, stack monitor, Trace Suite.
- Character Generator and PCG Editor, PSG Audio Scope with MIDI export.

### Automation and capture

- **MCP server** (TCP or pipe) with over 200 tools to control the machine, the media and the debugger. See [mcp-server/README.md](docs/en/mcp-server/README.md).
- **Headless mode** for unattended runs with exit codes and a JSON result ([headless-mode.md](docs/en/mcp-server/headless-mode.md)).
- **Input replay** (`.mzr`): record and play back the keyboard and joystick deterministically ([replay.md](docs/en/replay.md)).
- Snapshots (`.mzs`), [screenshots](docs/en/screenshots.md), [video recording](docs/en/video-recording.md), [audio capture](docs/en/audio-capture.md).

### User interface

- Overlay menu (F10) with recent media, classic menu, virtual keyboard, autotype, adjustable UI scale and emulation speed. See [overlay-menu.md](docs/en/overlay-menu.md) and [README-hotkeys.md](docs/en/README-hotkeys.md).
- Languages: English, Czech, German, Spanish, French, Italian, Japanese, Dutch, Polish, Slovak, Ukrainian.

## Documentation

- [User manual](docs/en/README.md) - command line, keyboard, devices, media handling
- [Keyboard shortcuts](docs/en/README-hotkeys.md)
- [Devices](docs/en/devices/) and [debugger](docs/en/debugger/) pages
- [MCP server](docs/en/mcp-server/README.md)
- [Changelog](docs/en/Changelog.txt)
- Czech documentation: [docs/cz/](docs/cz/)

## Technology

- C / C++ (C11 / C++17)
- [SDL3](https://www.libsdl.org/) for video, audio, input
- [Dear ImGui](https://github.com/ocornut/imgui) for the GUI
- [GLib](https://gitlab.gnome.org/GNOME/glib) for utilities
- [libcurl](https://curl.se/libcurl/) and [minizip-ng](https://github.com/zlib-ng/minizip-ng) for I/O
- CMake build system (also supports legacy GNU make on MSYS2)

## Supported platforms

- **Windows** (MSYS2 / UCRT64 toolchain; prebuilt binaries in the releases)
- **Linux** (tested on Ubuntu 24.04)
- **macOS** (built in CI, see the build guide)
- BSD systems may work but are not regularly tested

## Building

Detailed build instructions:

- [docs/build_windows.md](docs/build_windows.md) - Windows via MSYS2
- [docs/build_ubuntu.md](docs/build_ubuntu.md) - Ubuntu / Linux
- [docs/build_osx.md](docs/build_osx.md) - macOS

Quick build (when dependencies are already installed):

```sh
cmake -S . -B build -G Ninja
cmake --build build
```

The binaries are created in `build/build-<target>/` (for example
`build/build-mz800emu/mz800emu`) and can be started from there.

## Related projects

- [z80-mz800](https://github.com/michalhucik/z80-mz800) - Z80A CPU core and disassembler
- [TapeMZ](https://github.com/michalhucik/TapeMZ) - tape archive format for Sharp MZ
- [mzdisk](https://github.com/michalhucik/mzdisk) - disk image tools for Sharp MZ
- [GDG Documented](https://www.ordoz.com/gdg-documented/) - behaviour of the MZ-800 GDG chip (WHID 65040-032) from a gate-level netlist simulation, with notes on what was measured on a real MZ-800 (in Czech)

## History

The project was previously hosted on [SourceForge](https://sourceforge.net/projects/mz800emu/), where the older 1.0.x releases remain archived. All development now happens here on GitHub; the SourceForge page receives release archives only.

## License

GNU General Public License v3.0 (GPLv3). See [LICENSE](LICENSE).

## Author

Michal Hučík (https://github.com/michalhucik)
