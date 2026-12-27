# Building mz800emu on macOS

This guide describes how to compile the `mz800emu` emulator on macOS. It will walk you through installing necessary development tools, downloading the source code, and building the executable.

The guide was tested on macOS Tahoe 26.5.2.

## 0) Prerequisites

You need to know how to open and use the terminal.

You need XCode command line developer tools:
```xcode-select --install```

You need Homebrew https://brew.sh :
```/bin/bash -c "$(curl -fsSL https://raw.githubusercontent.com/Homebrew/install/HEAD/install.sh)"```

## 1) Update your system

Make sure your system is updated:
```softwareupdate --install --all```

Make sure Homebrew is updated:
```
brew update
brew upgrade
```

## 2a) Install required development packages

Install the base development tools and libraries required to compile `mz800emu`:

```
brew install cmake ninja pkg-config git doxygen glib json-glib curl zlib
```

Notes:
- The build system uses CMake (3.20+) with Ninja as the preferred generator.
- `json-glib` is required since the `D.0.5.B.1` release (build/cmake commit `48ed161`).
- `zlib` is required because `find_package(ZLIB)` in CMake links it explicitly
  as a transitive dependency of `minizip-ng`. zlib is also used directly by
  video recording (ZMBV codec).

## 2b) Install SDL3 and SDL3-image

```
brew install sdl3 sdl3_image
```

## 2c) Install minizip-ng

```
brew install minizip-ng
```

## 3) Download the latest mz800emu code

The project moved from SourceForge to GitHub - the SourceForge SVN
repository is no longer updated. Clone the source code from GitHub:

```sh
git clone https://github.com/michalhucik/mz800emu.git
cd mz800emu
```

If you want to build a specific tagged release instead of the latest
development tip, check it out after cloning, for example:

```sh
git checkout v2.0.2-preview
```

Compile the program:

```sh
make
```

### Build without the debugger (optional)

The emulator ships with a built-in debugger (memory map, breakpoints, watch,
callstack, profiler, trace logs, ...). If you do not need it, you can build
a slimmed-down binary by passing `NO_DEBUGGER=1` on the `make` command line:

```sh
make clean
make NO_DEBUGGER=1
```

The CMake configure step prints `MZ_NO_DEBUGGER: ON (debugger subsystem
disabled)` to confirm the flag took effect. The resulting binary is roughly
**15 % smaller** (about -6.7 MB) and the emulator should run slightly faster
(no debug callbacks on the CPU hot path).

The `make clean` before re-configuring is required because CMake caches the
flag - without a clean build the previous configuration would be reused.

Internally `NO_DEBUGGER=1` is forwarded to CMake as `-DMZ_NO_DEBUGGER=ON`,
which defines the global `MZ800EMU_NO_DEBUGGER` macro. The macro suppresses
`MZ800EMU_CFG_DEBUGGER_ENABLED` in `src/emulator/mzarch/mzarch_config.h`.

## 3a) Compile locale files (optional)

If you want translations (Czech, German, Japanese, etc.), you need to compile `.po` files into `.mo` binary catalogs. The build system will remind you if `.mo` files are missing.

```sh
make i18n-compile-all
```

## 4) Running the program

If the program was successfully compiled, you can run it directly from the terminal:

```sh
./mz800emu
```

## 5) Creating a distribution directory

If you want to prepare a directory with all necessary files for distribution:

```sh
make dist
```

All required files (binaries, docs, locale files, `LICENSE`) will be copied into the `./dist` directory. `make dist` then checks the result: every translation catalog (`locale/<language>/LC_MESSAGES/` with `mz800emu.mo`, `mz1500emu.mo` and `mz700emu.mo`, shared by the PAL and NTSC variants), the `LICENSE` file and all four binaries must be present, otherwise it fails with the missing path.

`make dist` does not add the licenses of third-party parts. Before publishing the package run `make dist-licenses`: it adds the licenses of the code built into the programs and writes the list `dist/licenses/README.txt`; it fails when a font in `ui_resources` has no recorded license. `make dist-release` runs `make dist` and `make dist-licenses` in one go.

## 6) Building the applications (.app)

```sh
make portable-mac
```

This runs `make dist` and then builds four real macOS applications from it:

```
portable/mz800emu-<version>-macos-<arch>/
    mz800emu.app  mz1500emu.app  mz700emu-pal.app  mz700emu-ntsc.app
    docs/  mcp-server/  LICENSE  README-macOS.txt
portable/mz800emu-<version>-macos-<arch>.zip
```

Each application carries the libraries it needs from Homebrew (SDL3, GLib,
curl, ...) together with their licenses and the list `licenses/README.txt`, so it
runs on a Mac without Homebrew.
The lowest supported macOS version is the one the bundled libraries were built
for; the script prints it at the end and writes it into `README-macOS.txt`.
The package is built for the processor of the Mac it is built on
(`arm64` or `x86_64`).

Only tools of the system and of the Xcode Command Line Tools are used. Python 3
is required (it is part of the Command Line Tools).

### What is different inside an application

- Settings, breakpoints, labels, RAM disk backups and the default folders for
  screenshots, video and audio recordings are in
  `~/Library/Application Support/<application name>/`, for example
  `~/Library/Application Support/mz800emu/`. Nothing is written into the
  application, so its signature stays valid. The two MZ-700 applications have
  separate folders.
- A file is opened by a double click (after you choose the application with
  Open With), by dropping it onto the icon in Finder or in the Dock, or by
  dropping it onto the window. It works when the emulator is already running
  too. The file types are the same as on the command line: DSK, MZQ, QDF, MZF,
  TMZ, TZX, MZT, M12, TAP, WAV, MZS and MZR. A file opened by a double click or
  dropped onto the icon is handled like a file on the command line (a single
  MZF file is run); an MZF file dropped onto the window is opened as a tape.
- The picture uses the full resolution of Retina displays.
- `--home-dir`, `--cfg-dir` and `--config` still work and override these
  folders.

An emulator started as a plain binary (`./mz800emu`, `dist/mz800emu`) behaves
as before: it reads and writes next to itself.

### First start of a downloaded package

The applications are signed only locally (ad hoc), without an Apple developer
account, and they are not notarized. macOS therefore blocks a downloaded
application on the first start. Open System Settings > Privacy & Security and
click "Open Anyway", or remove the download mark in the terminal:

```sh
xattr -dr com.apple.quarantine <folder with the applications>
```

Applications you built yourself on the same Mac are not blocked.

### MCP server

`mcp-server/` lies next to the applications; `mcpinit.sh` finds the emulator
inside `mz800emu.app` by itself.
