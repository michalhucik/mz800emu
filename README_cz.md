# mz800emu

[![Build](https://github.com/michalhucik/mz800emu/actions/workflows/build.yml/badge.svg)](https://github.com/michalhucik/mz800emu/actions/workflows/build.yml)
[![Latest release](https://img.shields.io/github/v/release/michalhucik/mz800emu)](https://github.com/michalhucik/mz800emu/releases/latest)

<p align="center">
  <img src="ui_resources/imgui/images/mz800-photo.png" alt="Sharp MZ-800" title="Sharp MZ-800" width="270">
  <img src="ui_resources/imgui/images/mz700-photo.png" alt="Sharp MZ-700" title="Sharp MZ-700" width="270">
  <img src="ui_resources/imgui/images/mz1500-photo.png" alt="Sharp MZ-1500" title="Sharp MZ-1500" width="270">
</p>

Open-source emulátor 8bitových počítačů Sharp **MZ-800**, **MZ-700** a **MZ-1500** s plnohodnotným debuggerem Z80 a nástroji pro automatizaci.

Emulace se ověřuje proti skutečným strojům: časování videočipu GDG, wait states, zvukový výstup a řada nedokumentovaných detailů byly změřeny logickým analyzátorem a osciloskopem na skutečných MZ-800, MZ-700 a MZ-1500 a část z nich porovnána se simulací netlistu GDG (viz [GDG Documented](https://www.ordoz.com/gdg-documented/)).

[English](README.md)

## Stažení

Sestavení pro Windows jsou přiložena k [vydáním](https://github.com/michalhucik/mz800emu/releases). Archiv rozbalte a spusťte `mz800emu.exe`, `mz700emu-pal.exe`, `mz700emu-ntsc.exe` nebo `mz1500emu.exe`. Na Linuxu a macOS emulátor sestavte ze zdrojových kódů (viz [Sestavení](#sestavení)).

Začněte uživatelskou příručkou: [docs/cz/README.md](docs/cz/README.md). Klávesa **F10** v okně emulátoru otevře overlay menu s nastavením médií, stroje, zobrazení, zvuku, vstupů a záznamu.

## Hlavní rysy

- **Tři stroje, jeden zdrojový kód**: MZ-800, MZ-700 (PAL i NTSC) a MZ-1500, každý jako samostatný program.
- **Přesnost změřená na skutečném hardwaru**: cyklově přesný Z80A, přesné časování GDG (wait states při přístupu do VRAM, přepínání módů a rozlišení uprostřed řádku, hardwarový scroll, nedokumentované zobrazovací módy), wait states při čtení z ROM u MZ-700 a MZ-1500, zvuk filtrovaný jako skutečný výstupní stupeň, časování odvozené od skutečného krystalu.
- **Řada periferií**: kazetový magnetofon s editací pásky, diskety, Quick Disk, RAM disky, ROM Disk, Unicard včetně sítě, IDE8, plotter, rozšiřující karty MZ-700.
- **Plnohodnotný debugger** včetně krokování zpět v čase.
- **Automatizace**: MCP server pro AI agenty a skripty, headless režim pro CI, deterministický záznam a přehrávání vstupů.
- **Záznam**: snímky obrazovky, záznam videa a záznam zvuku.
- **11 jazyků** uživatelského rozhraní.

## Vlastnosti

### Emulovaný hardware

- Procesor Z80A (knihovna [z80-mz800](https://github.com/michalhucik/z80-mz800)), videočip GDG WHID 65040-032, i8253 CTC, i8255 PIO, Z80 PIO, SN76489AN PSG.
- MZ-800 s rozšířením VRAM MZ-1R25 i bez něj; MZ-700 PAL a NTSC; MZ-1500 s PCG.
- Kazetový magnetofon **Virtual CMT**: TMZ, TZX, MZF, M12, MZT, TAP a WAV; nahrávání na pásku, úpravy bloků, hledání programů (i turbo a CP/M formátů) v nahrávkách WAV. Viz [devices/cmt.md](docs/cz/devices/cmt.md).
- Řadič disket WD279x se čtyřmi mechanikami (DSK a Extended DSK). Viz [devices/fdc.md](docs/cz/devices/fdc.md).
- Quick Disk: obrazy MZQ a QDF nebo adresář se soubory MZF. Viz [devices/qdisk.md](docs/cz/devices/qdisk.md).
- RAM disky MZ-1R18 a Pezik, paměťové rozšíření MemExt, ROM Disk (MZ-800). Viz [devices/romdisk.md](docs/cz/devices/romdisk.md).
- **Unicard** s firmwarem uc1 a 0.37 (MZ-800) a 0.26 (MZ-700, MZ-1500) včetně SD karty, mechanik karty a její sítě. Viz [devices/unicard.md](docs/cz/devices/unicard.md).
- Rozhraní pevného disku IDE8, plotter MZ-1P16 ([devices/plotter.md](docs/cz/devices/plotter.md)), joysticky.
- Rozšíření MZ-700: PCG-700 ([devices/pcg700.md](docs/cz/devices/pcg700.md)), 80sloupcová stavebnice SUC, karta K&P 80 Column Card.
- Obrazy s neuloženými změnami se nikdy tiše nezahodí: když je nejde uložit, emulátor je ponechá a řekne proč.

### Debugger

- Disassembler s inline assemblerem, okno registrů CPU, breakpointy s podmínkami, skupinami a akcemi ([breakpointy](docs/cz/debugger/breakpoints/README.md)), watche, symboly, záložky a proměnné.
- **Krok zpět**, Reverse Continue, Step Back Over / Out a Run Back to Cursor ([replay.md](docs/cz/replay.md)).
- Memory Browser ([memory-browser](docs/cz/debugger/memory-browser/README.md)), Memory Map, Memory Heatmap, Memory Search, Memory Diff, RAM Write Log.
- Stavová okna všech čipů, I/O Ports, Bus Map, Events, CPU Profiler s pokrytím kódu, zásobník volání, monitor zásobníku, Trace Suite.
- Character Generator a PCG Editor, PSG Audio Scope s exportem do MIDI.

### Automatizace a záznam

- **MCP server** (TCP nebo pipe) s více než 200 nástroji pro ovládání stroje, médií a debuggeru. Viz [mcp-server/README.md](docs/cz/mcp-server/README.md).
- **Headless režim** pro běhy bez obsluhy s návratovými kódy a výsledkem v JSON ([headless-mode.md](docs/cz/mcp-server/headless-mode.md)).
- **Záznam vstupů** (`.mzr`): deterministický záznam a přehrávání klávesnice a joysticku ([replay.md](docs/cz/replay.md)).
- Snapshoty (`.mzs`), [snímky obrazovky](docs/cz/screenshots.md), [záznam videa](docs/cz/video-recording.md), [záznam zvuku](docs/cz/audio-capture.md).

### Uživatelské rozhraní

- Overlay menu (F10) s naposledy použitými médii, klasické menu, virtuální klávesnice, autotype, nastavitelná velikost rozhraní a rychlost emulace. Viz [overlay-menu.md](docs/cz/overlay-menu.md) a [README-hotkeys.md](docs/cz/README-hotkeys.md).
- Jazyky: angličtina, čeština, němčina, španělština, francouzština, italština, japonština, nizozemština, polština, slovenština, ukrajinština.

## Dokumentace

- [Uživatelská příručka](docs/cz/README.md) - příkazová řádka, klávesnice, zařízení, práce s médii
- [Klávesové zkratky](docs/cz/README-hotkeys.md)
- Stránky [zařízení](docs/cz/devices/) a [debuggeru](docs/cz/debugger/)
- [MCP server](docs/cz/mcp-server/README.md)
- [Changelog](docs/cz/Changelog.txt)
- Anglická dokumentace: [docs/en/](docs/en/)

## Technologie

- C / C++ (C11 / C++17)
- [SDL3](https://www.libsdl.org/) pro video, zvuk a vstupy
- [Dear ImGui](https://github.com/ocornut/imgui) pro GUI
- [GLib](https://gitlab.gnome.org/GNOME/glib) pro utility
- [libcurl](https://curl.se/libcurl/) a [minizip-ng](https://github.com/zlib-ng/minizip-ng) pro I/O
- Build systém CMake (podporován je i starší GNU make v MSYS2)

## Podporované platformy

- **Windows** (toolchain MSYS2 / UCRT64; hotová sestavení ve vydáních)
- **Linux** (testováno na Ubuntu 24.04)
- **macOS** (sestavuje se v CI, viz návod k sestavení)
- Systémy BSD mohou fungovat, ale nejsou pravidelně testovány

## Sestavení

Podrobné návody k sestavení:

- [docs/build_windows.md](docs/build_windows.md) - Windows přes MSYS2
- [docs/build_ubuntu.md](docs/build_ubuntu.md) - Ubuntu / Linux
- [docs/build_osx.md](docs/build_osx.md) - macOS

Rychlé sestavení (pokud jsou závislosti již nainstalované):

```sh
cmake -S . -B build -G Ninja
cmake --build build
```

Binárky vzniknou v `build/build-<target>/` (například
`build/build-mz800emu/mz800emu`) a lze je spouštět přímo odtamtud.

## Související projekty

- [z80-mz800](https://github.com/michalhucik/z80-mz800) - jádro CPU Z80A a disassembler
- [TapeMZ](https://github.com/michalhucik/TapeMZ) - formát páskového archivu pro Sharp MZ
- [mzdisk](https://github.com/michalhucik/mzdisk) - nástroje pro diskové obrazy Sharp MZ
- [GDG Documented](https://www.ordoz.com/gdg-documented/) - chování čipu GDG (WHID 65040-032) z MZ-800 podle simulace netlistu na úrovni hradel, s vyznačením, co bylo změřeno na skutečném MZ-800

## Historie

Projekt byl dříve hostován na [SourceForge](https://sourceforge.net/projects/mz800emu/), kde zůstávají archivována starší vydání 1.0.x. Veškerý vývoj nyní probíhá zde na GitHubu; na SourceForge se nahrávají jen archivy s vydáními.

## Licence

GNU General Public License v3.0 (GPLv3). Viz [LICENSE](LICENSE).

## Autor

Michal Hučík (https://github.com/michalhucik)
