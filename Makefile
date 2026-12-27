# Makefile - tenký wrapper kolem CMake
#
# Cross-platform: Windows (MSYS2 - MINGW64 nebo UCRT64) i Linux.
# Originální (1330 řádkový) Makefile je zachován jako OLD-Makefile.
# Tento wrapper poskytuje známé příkazy "make", "make mz800emu", "make clean"
# atd. a deleguje vše na CMake.
#
# Build adresář: build/
#   build/build-libs/             - .a archivy
#   build/build-mz800emu/         - mz800emu(.exe)        (MZ-800 PAL)
#   build/build-mz1500emu/        - mz1500emu(.exe)       (MZ-1500 NTSC)
#   build/build-mz700emu-pal/     - mz700emu-pal(.exe)    (MZ-700 EU)
#   build/build-mz700emu-ntsc/    - mz700emu-ntsc(.exe)   (MZ-700 JP)
#   build/CMakeFiles/             - interní (.o files spravované CMake)
#   build/test-tmp/               - TEMP / TMP / TMPDIR testů při make test
#   build/check-nodebugger/       - samostatný build bez debuggeru (make check-nodebugger)
#
# Volby:
#   DEBUG=1                 debug build s -g -O0 (default)
#   DEBUG=0                 release build s -O2 -DNDEBUG
#   FORCE_CONSOLE=1         Windows: zachovat console subsystem
#   MSYSTEM=MINGW64|UCRT64  Windows: vybrat MSYS2 toolchain (default UCRT64)
#   SANITIZE=address|undefined|thread   build se sanitizérem (Linux; default vypnuto)
#   QUIET=                  podrobný výpis (default tichý)
#   GENERATOR=...           CMake generator (auto: Ninja > Make)

# ----------------------------------------------------------------------------
# Detekce platformy
# ----------------------------------------------------------------------------
# Wrapper běží na Windows (MSYS2 prostředí) i Linuxu. Detekce přes built-in
# proměnnou OS - na Windows ji nastavuje OS jako "Windows_NT", na Linuxu
# neexistuje a $(OS) je prázdné.
ifeq ($(OS),Windows_NT)
    MZ_PLATFORM := Windows
else
    MZ_PLATFORM := Linux
endif

# Neúplné prostředí na Windows: WINDIR je nastavená, OS ne. Tak make spustí
# program MSYS2 volaný přes cestu Windows (např. /c/msys64/usr/bin/timeout,
# když je /c/msys64/usr/bin v PATH před /usr/bin) - takový program dostane jen
# MSYSTEM, PATH, SYSTEMDRIVE, SYSTEMROOT, WINDIR, TERM a HOME (ověřeno 2026-11-26).
# Bez OS by wrapper zvolil větev Linux, neexportoval TEMP / TMP a gcc bez TMP,
# TEMP a USERPROFILE padá s "Cannot create temporary file in C:\WINDOWS\";
# testy by navíc běžely bez USERPROFILE, APPDATA a dalších proměnných.
ifeq ($(MZ_PLATFORM),Linux)
ifneq ($(WINDIR)$(windir),)
    $(error Incomplete environment: WINDIR is set but OS is not. make was probably started by an MSYS2 program called by its Windows path (for example /c/msys64/usr/bin/timeout), which passes only a few variables (no OS, TEMP, TMP, USERPROFILE). Run mingw32-make directly, or call such programs from /usr/bin (for example /usr/bin/timeout))
endif
endif

# ============================================================================
# Windows (MSYS2) konfigurace
# ============================================================================
ifeq ($(MZ_PLATFORM),Windows)

# MSYS2/MinGW: GCC nemůže psát temp soubory do C:\Windows
export TEMP := /tmp
export TMP  := /tmp

# Wrapper podporuje MINGW64 i UCRT64. Volba:
#   1. Pokud je nastavená MSYSTEM (typicky shell-startup z MSYS2), použije se ta
#   2. Pokud uživatel vynutí přes `make MSYSTEM=MINGW64`, použije se ta
#   3. Fallback na UCRT64 (preferovaný toolchain - moderní CRT, lepší C99/C11)
MSYSTEM ?= UCRT64

ifeq ($(MSYSTEM),UCRT64)
    MZ_TOOLCHAIN_DIR := C:/msys64/ucrt64
else ifeq ($(MSYSTEM),MINGW64)
    MZ_TOOLCHAIN_DIR := C:/msys64/mingw64
else
    $(error Unsupported MSYSTEM=$(MSYSTEM); use MINGW64 or UCRT64)
endif

MZ_CC    := $(MZ_TOOLCHAIN_DIR)/bin/gcc.exe
MZ_CXX   := $(MZ_TOOLCHAIN_DIR)/bin/g++.exe
MZ_CMAKE := $(MZ_TOOLCHAIN_DIR)/bin/cmake.exe
MZ_NINJA := $(MZ_TOOLCHAIN_DIR)/bin/ninja.exe

# CC/CXX env variables - cmake je respektuje. Nepoužíváme command-line -D,
# protože MSYS2 bash si v argumentech rozkládá `C:/path` na `C` (dvojtečka
# jako separator), zatímco env variables jsou inertní vůči parsing.
export CC  := $(MZ_CC)
export CXX := $(MZ_CXX)

# PATH separator detekce přes built-in $(MAKE_HOST):
#   x86_64-w64-mingw32 (mingw32-make.exe) → Windows-style `;`
#   *-msys, *-pc-cygwin (MSYS make)        → POSIX `:`
# PATH musí být v Makefile přebíjený - gcc potřebuje toolchain/bin pro
# cc1.exe, as.exe, atd. (relativně k jeho cestě nedohledá vše).
ifneq (,$(filter %-w64-mingw32 %-mingw32, $(MAKE_HOST)))
    MZ_PATH_SEP := ;
else
    MZ_PATH_SEP := :
endif

export PATH            := $(MZ_TOOLCHAIN_DIR)/bin$(MZ_PATH_SEP)$(PATH)
export PKG_CONFIG_PATH := $(MZ_TOOLCHAIN_DIR)/lib/pkgconfig$(MZ_PATH_SEP)$(MZ_TOOLCHAIN_DIR)/share/pkgconfig

endif # Windows

# ============================================================================
# Linux konfigurace
# ============================================================================
ifeq ($(MZ_PLATFORM),Linux)

# Na Linuxu používáme systémové cmake/ninja/gcc z PATH (typicky /usr/bin/).
# Žádný toolchain magic, žádný MSYSTEM, žádný PATH override.
MZ_CMAKE := cmake
MZ_NINJA := $(shell command -v ninja 2>/dev/null)

endif # Linux

# ----------------------------------------------------------------------------
# Volby
# ----------------------------------------------------------------------------
DEBUG ?= 1
FORCE_CONSOLE ?= 0
QUIET ?= @

# Generator: Ninja pokud je $(MZ_NINJA) k dispozici, jinak Make-based
# (Windows: "MSYS Makefiles", Linux: "Unix Makefiles").
ifeq ($(MZ_NINJA),)
    ifeq ($(MZ_PLATFORM),Windows)
        DEFAULT_GENERATOR := MSYS Makefiles
    else
        DEFAULT_GENERATOR := Unix Makefiles
    endif
else
    DEFAULT_GENERATOR := Ninja
endif
GENERATOR ?= $(DEFAULT_GENERATOR)

ifeq ($(DEBUG),1)
    BUILD_TYPE := Debug
else
    BUILD_TYPE := Release
endif

ifeq ($(FORCE_CONSOLE),1)
    CMAKE_FORCE_CONSOLE := -DMZ_FORCE_CONSOLE=ON
else
    CMAKE_FORCE_CONSOLE := -DMZ_FORCE_CONSOLE=OFF
endif

BUILD_DIR := build
CMAKE_CACHE := $(BUILD_DIR)/CMakeCache.txt

# Display jméno projektu (= co cmake configure vytiskne). Override-able
# z command line: `make MZ_PROJECT_NAME=cokoli`. Pokud tuto definici
# zakomentuješ, CMakeLists.txt udělá fallback na jméno adresáře projektu.
MZ_PROJECT_NAME ?= mz800emu

CMAKE_CONFIGURE_FLAGS := \
    -S . -B $(BUILD_DIR) \
    -G "$(GENERATOR)" \
    -DCMAKE_BUILD_TYPE=$(BUILD_TYPE) \
    -DMZ_PROJECT_NAME=$(MZ_PROJECT_NAME) \
    $(CMAKE_FORCE_CONSOLE)

# FDC_DIAG propagace: `make FDC_DIAG=1` zapne verbose trace v
# wd279x.c a fdc.c (LOADED/FLUSHED sektory, WRITE TRACK state
# machine, DSK header repair). Bez parametru zůstává cache hodnota
# (default OFF).
ifneq ($(FDC_DIAG),)
    CMAKE_CONFIGURE_FLAGS += -DFDC_DIAG=$(FDC_DIAG)
endif

# RAM_FASTPATH propagace (E1, KROK 1): `make RAM_FASTPATH=1` zapne inline
# page-table fast-path pro cista RAM cteni/zapisy v Z80 jadre. OFF = A5 baseline.
# `make RAM_FASTPATH_VERIFY=1` navic zapne diff-verify (DEBUG, pomale).
ifneq ($(RAM_FASTPATH),)
    CMAKE_CONFIGURE_FLAGS += -DMZ_RAM_FASTPATH=$(RAM_FASTPATH)
endif
ifneq ($(RAM_FASTPATH_VERIFY),)
    CMAKE_CONFIGURE_FLAGS += -DMZ_RAM_FASTPATH_VERIFY=$(RAM_FASTPATH_VERIFY)
endif

# NO_DEBUGGER propagace: `make NO_DEBUGGER=1` vypne debugger subsystém
# (vypne MZ800EMU_CFG_DEBUGGER_ENABLED v mzarch_config.h přes globální
# define MZ800EMU_NO_DEBUGGER). Bez debuggeru je binárka cca o 15 %
# menší (-6.7 MB) a emulace by měla být rychlejší.
ifneq ($(NO_DEBUGGER),)
    CMAKE_CONFIGURE_FLAGS += -DMZ_NO_DEBUGGER=$(NO_DEBUGGER)
endif

# NO_MCP / NO_MCP_TCP propagace: vypíná MCP server backend, respektive
# jen jeho TCP listener. MCP je ve standardním buildu VŽDY zapnutý;
# vypíná se explicitně přes NO_MCP=1 / NO_MCP_TCP=1. Negativní toggle ->
# CMake -DMZ_NO_MCP=ON -> add_compile_definitions MZ800EMU_NO_MCP ->
# #ifndef guard v mzarch_config.h.
#
# Sémantika (cascade):
#   NO_DEBUGGER=1   implicitně vyžaduje NO_MCP=1 (MCP vyžaduje debugger)
#   NO_MCP=1        implicitně vyžaduje NO_MCP_TCP=1 (TCP vyžaduje MCP)
# CMakeLists.txt cascade vynutí automaticky a vypíše message(STATUS).
ifneq ($(NO_MCP),)
    CMAKE_CONFIGURE_FLAGS += -DMZ_NO_MCP=$(NO_MCP)
endif
ifneq ($(NO_MCP_TCP),)
    CMAKE_CONFIGURE_FLAGS += -DMZ_NO_MCP_TCP=$(NO_MCP_TCP)
endif

# SANITIZE propagace: `make SANITIZE=address` (nebo undefined, thread,
# address,undefined) přeloží a slinkuje vše s -fsanitize=<hodnota>. Výchozí
# build (bez proměnné) se nemění. Sanitizéry potřebují běhové knihovny
# překladače: GCC a clang v Linuxu je mají, GCC v MSYS2 (MinGW) ne. Hodnota
# se ukládá do cache CMake, proto měj pro každý sanitizér vlastní klon nebo
# před změnou pusť `make mrproper`. Popis: devdoc/testing/sanitizery.md.
ifneq ($(SANITIZE),)
    CMAKE_CONFIGURE_FLAGS += -DMZ_SANITIZE=$(SANITIZE)
endif

# CMAKE_MAKE_PROGRAM se přidává jen pokud máme explicitní cestu k ninja
# (Windows toolchain). Na Linuxu se ninja najde z PATH automaticky.
ifneq ($(MZ_NINJA),)
ifeq ($(MZ_PLATFORM),Windows)
    CMAKE_CONFIGURE_FLAGS += -DCMAKE_MAKE_PROGRAM=$(MZ_NINJA)
endif
endif

# Detekce nproc pro paralelní build
JOBS := $(shell nproc 2>/dev/null || echo 4)

# Cíle tohoto Makefile se nespouštějí souběžně, ani s `make -jN`. Každý cíl
# volá `cmake --build` nad týmž adresářem $(BUILD_DIR) a překlad paralelizuje
# sám (-j$(JOBS)). Čtyři souběžné běhy ninja si navzájem přepisovaly společné
# knihovny (`ranlib: unable to copy file 'build-libs/libmzlib_*.a'`), překlad
# skončil chybou a poškodil .ninja_log (`ninja: warning: premature end of
# file; recovering` při každém dalším překladu).
.NOTPARALLEL:

# ----------------------------------------------------------------------------
# Default target
# ----------------------------------------------------------------------------
.PHONY: all
all: mz800emu mz1500emu mz700emu-pal mz700emu-ntsc i18n-mo-auto

# ----------------------------------------------------------------------------
# Configure (jen pokud chybí cache)
# ----------------------------------------------------------------------------
ifeq ($(MZ_PLATFORM),Windows)
    MZ_PLATFORM_LABEL := $(MZ_PLATFORM)/$(MSYSTEM)
else
    MZ_PLATFORM_LABEL := $(MZ_PLATFORM)
endif

$(CMAKE_CACHE):
	@echo "Configuring CMake ($(BUILD_TYPE), $(GENERATOR), $(MZ_PLATFORM_LABEL)) ..."
	$(QUIET)$(MZ_CMAKE) $(CMAKE_CONFIGURE_FLAGS)

.PHONY: configure
configure:
	@echo "Configuring CMake ($(BUILD_TYPE), $(GENERATOR), $(MZ_PLATFORM_LABEL)) ..."
	$(QUIET)$(MZ_CMAKE) $(CMAKE_CONFIGURE_FLAGS)

# ----------------------------------------------------------------------------
# Build targets
# ----------------------------------------------------------------------------
.PHONY: mz800emu mz1500emu mz700emu-pal mz700emu-ntsc
mz800emu: $(CMAKE_CACHE) i18n-mo-auto
	$(QUIET)$(MZ_CMAKE) --build $(BUILD_DIR) --target mz800emu -j$(JOBS)
	@cp -f $(BUILD_DIR)/build-mz800emu/mz800emu* . 2>/dev/null || true

mz1500emu: $(CMAKE_CACHE) i18n-mo-auto
	$(QUIET)$(MZ_CMAKE) --build $(BUILD_DIR) --target mz1500emu -j$(JOBS)
	@cp -f $(BUILD_DIR)/build-mz1500emu/mz1500emu* . 2>/dev/null || true

mz700emu-pal: $(CMAKE_CACHE) i18n-mo-auto
	$(QUIET)$(MZ_CMAKE) --build $(BUILD_DIR) --target mz700emu-pal -j$(JOBS)
	@cp -f $(BUILD_DIR)/build-mz700emu-pal/mz700emu-pal* . 2>/dev/null || true

mz700emu-ntsc: $(CMAKE_CACHE) i18n-mo-auto
	$(QUIET)$(MZ_CMAKE) --build $(BUILD_DIR) --target mz700emu-ntsc -j$(JOBS)
	@cp -f $(BUILD_DIR)/build-mz700emu-ntsc/mz700emu-ntsc* . 2>/dev/null || true

# ----------------------------------------------------------------------------
# Build/debug aliases (kompatibilita s OLD-Makefile)
# ----------------------------------------------------------------------------
.PHONY: debug build
debug:
	$(QUIET)$(MAKE) --no-print-directory DEBUG=1 mz800emu

build:
	$(QUIET)$(MAKE) --no-print-directory DEBUG=0 mz800emu

# ----------------------------------------------------------------------------
# Run
# ----------------------------------------------------------------------------
.PHONY: run
run: mz800emu
	$(QUIET)./mz800emu

# ----------------------------------------------------------------------------
# Test suite (CTest přes CMake)
# Build executables a spuštění registrovaných testů. Filtrování přes
# CTEST_LABEL (např. "lib", "emu", "ui") nebo CTEST_REGEX.
#
# Testy běží paralelně (ctest -j): CTEST_JOBS = počet jader (JOBS), nejvýš
# CTEST_JOBS_MAX. Nad 16 souběžných testů se celkový čas už nezkracuje
# (určuje ho nejdelší test, změřeno na 32 jádrech: -j16 179 s, -j24 174 s,
# sériově 849 s), roste jen zátěž. Testy, které měří reálný čas nebo
# spotřebu CPU, mají v CMake RUN_SERIAL a běží samy. Sériový běh (ladění
# testu, který padá jen v souběhu): make test CTEST_JOBS=1.
#
# Rychlá a úplná sada (Michal rozhodl 2026-12-09): `make test` vynechá testy
# s labelem "full" (dlouhé testy, testy pomocných skriptů, opakování na
# dalších platformách; seznam MZ_FULL_TESTS v tests/CMakeLists.txt).
# `make test-full` (= make test CTEST_FULL=1) pustí všechny. S CTEST_LABEL
# nebo CTEST_REGEX se nic nevynechává: kdo filtruje, chce vybrané testy celé.
# ----------------------------------------------------------------------------
CTEST_LABEL ?=
CTEST_REGEX ?=
CTEST_FULL  ?= 0
CTEST_JOBS_MAX := 16
CTEST_JOBS ?= $(shell n=$(JOBS); [ $$n -gt $(CTEST_JOBS_MAX) ] && n=$(CTEST_JOBS_MAX); echo $$n)
CTEST_ARGS  := --test-dir $(BUILD_DIR) --output-on-failure -j$(CTEST_JOBS)
ifneq ($(CTEST_LABEL),)
    CTEST_ARGS += -L $(CTEST_LABEL)
endif
ifneq ($(CTEST_REGEX),)
    CTEST_ARGS += -R $(CTEST_REGEX)
endif
ifeq ($(CTEST_FULL)$(CTEST_LABEL)$(CTEST_REGEX),0)
    CTEST_ARGS += -LE full
endif

# Helper - postavi vsechny testy a spusti CTest.
# MCP e2e testy spouštějí binárky emulátoru z rootu repozitáře (mz800emu,
# u testů MZ-700 / MZ-1500 i mz700emu-pal, mz700emu-ntsc a mz1500emu).
# cmake --build je staví jen do build/; kopii do rootu dělají jinak až
# targety mz800emu, mz1500emu, mz700emu-pal a mz700emu-ntsc. Bez
# následujícího cp by e2e testy padaly po `make mrproper` (binárka v rootu
# chybí), nebo by po samotném `make test` běžely proti staré binárce
# v rootu. Platforma vypnutá v CMake (MZ_BUILD_*) se tiše přeskočí.
MZ_EMU_TARGETS := mz800emu mz1500emu mz700emu-pal mz700emu-ntsc

# Vlastní dočasný adresář testů: build/test-tmp v absolutní cestě. ctest a
# všechny testy (C, C++, Python, spuštěné emulátory) dostanou TEMP, TMP
# i TMPDIR na tento adresář - GLib g_get_tmp_dir() čte na Windows TEMP, na
# Linuxu TMPDIR, Python tempfile TMPDIR, TEMP, TMP, GetTempPath() TMP a TEMP.
# Na Windows dává mingw32-make CURDIR ve tvaru C:/..., kterému rozumí nativní
# programy (gcc, emulátor, Python) i shell MSYS2; na Linuxu je to běžná cesta.
# Testy tak nepíšou do sdíleného C:\tmp (TEMP=/tmp z exportu výše platí dál
# jen pro překlad) a čistotu běhu jde zkontrolovat.
#
# Před během se obsah adresáře smaže (zbytky minulého běhu by kontrolu po
# běhu zkreslily); po běhu cíl vypíše cestu, když v adresáři něco zůstalo:
# po selhání jsou to podklady k rozboru (testy je ohlásí "kept for
# analysis"), po úspěšném běhu jen varování (test neuklidil, běh neselže).
# override: cíl maže obsah adresáře, z příkazové řádky ho proto změnit nejde.
# Ruční ctest z adresáře buildu tohle nastavení nemá (viz
# devdoc/testing/architektura.md, oddíl Dočasné soubory v TEMP).
override MZ_TEST_TMP_DIR := $(CURDIR)/$(BUILD_DIR)/test-tmp

# Položky, které v TEMP zakládá okolí, ne testy: cíl je nemaže a nehlásí.
# _avast_ = podadresář, který si (podle jména antivir Avast) zakládá v TEMP
# spuštěných programů; viděn 2026-11-26 v build/test-tmp, C:\tmp
# i C:\msys64\tmp (kdo přesně ho zakládá, neověřeno).
MZ_TEST_TMP_FOREIGN := _avast_
MZ_TEST_TMP_FIND_OWN = find "$(MZ_TEST_TMP_DIR)" -mindepth 1 -maxdepth 1 $(foreach n,$(MZ_TEST_TMP_FOREIGN),! -name '$(n)')

# Začátek příkazu: vyčistí a založí adresář a nastaví proměnné pro příkaz,
# který následuje hned za ním (použití: $(MZ_TEST_TMP_BEGIN) ctest ...; $(MZ_TEST_TMP_END)).
MZ_TEST_TMP_BEGIN = mkdir -p "$(MZ_TEST_TMP_DIR)" || exit 1; \
    $(MZ_TEST_TMP_FIND_OWN) -exec rm -rf {} + || echo "WARNING: cannot remove previous test temporary files in $(MZ_TEST_TMP_DIR)"; \
    TEMP="$(MZ_TEST_TMP_DIR)" TMP="$(MZ_TEST_TMP_DIR)" TMPDIR="$(MZ_TEST_TMP_DIR)"

# Konec příkazu: zachová návratový kód ctestu a ohlásí zbytky v adresáři.
MZ_TEST_TMP_END = rc=$$?; \
    left=$$($(MZ_TEST_TMP_FIND_OWN) -print 2>/dev/null); \
    if [ -n "$$left" ]; then \
        echo ""; \
        if [ $$rc -ne 0 ]; then \
            echo "Temporary files of failed tests kept for analysis in: $(MZ_TEST_TMP_DIR)"; \
        else \
            echo "WARNING: tests passed but left temporary files in: $(MZ_TEST_TMP_DIR)"; \
        fi; \
        echo "$$left"; \
    fi; \
    exit $$rc

.PHONY: test
test: $(CMAKE_CACHE)
	$(QUIET)$(MZ_CMAKE) --build $(BUILD_DIR) -j$(JOBS)
	$(QUIET)for t in $(MZ_EMU_TARGETS); do cp -f $(BUILD_DIR)/build-$$t/$$t* . 2>/dev/null || true; done
	$(QUIET)$(MZ_TEST_TMP_BEGIN) ctest $(CTEST_ARGS); $(MZ_TEST_TMP_END)

# Úplná sada včetně testů s labelem "full" (před vydáním, nebo když je na to
# důvod); viz CTEST_FULL výše.
.PHONY: test-full
test-full:
	$(QUIET)$(MAKE) --no-print-directory test CTEST_FULL=1

# ----------------------------------------------------------------------------
# Kontrola buildu bez debuggeru (make check-nodebugger)
#
# Postaví všechny čtyři emulátory s NO_DEBUGGER=1 (a tím i NO_MCP=1,
# NO_MCP_TCP=1) v Release, aby se build bez debuggeru nerozbil nepozorovaně.
# Michal rozhodl (2026-12-03), že kontrola NENÍ součástí `make test`: trvá
# celý druhý překlad a běžný vývoj ji nepotřebuje po každé změně. Pouštět
# po změnách, které přidávají nebo přesouvají kód pod
# MZ800EMU_CFG_DEBUGGER_ENABLED / MZ800EMU_CFG_MCP_*_ENABLED, a před vydáním.
#
# Vlastní CMake binary dir $(CHECK_NODBG_DIR) uvnitř $(BUILD_DIR): běžný
# build v $(BUILD_DIR) (jeho CMakeCache, objekty, binárky) cíl nemění ani
# nepřestavuje, binárky nekopíruje do rootu (zůstávají v
# $(CHECK_NODBG_DIR)/build-<cíl>/) a `make clean` adresář smaže s celým
# $(BUILD_DIR). Configure běží jen při chybějící cache; další běhy jsou
# inkrementální (CMake se při změně CMakeLists / seznamu souborů přenastaví
# sám). Volby z příkazové řádky jako FDC_DIAG nebo RAM_FASTPATH se do
# kontroly nepředávají, DEBUG také ne (vždy Release, tak jak se build bez
# debuggeru používá).
# ----------------------------------------------------------------------------
CHECK_NODBG_DIR   := $(BUILD_DIR)/check-nodebugger
CHECK_NODBG_CACHE := $(CHECK_NODBG_DIR)/CMakeCache.txt
CHECK_NODBG_FLAGS := \
    -S . -B $(CHECK_NODBG_DIR) \
    -G "$(GENERATOR)" \
    -DCMAKE_BUILD_TYPE=Release \
    -DMZ_PROJECT_NAME=$(MZ_PROJECT_NAME) \
    $(CMAKE_FORCE_CONSOLE) \
    -DMZ_NO_DEBUGGER=ON \
    $(filter -DCMAKE_MAKE_PROGRAM=%,$(CMAKE_CONFIGURE_FLAGS))

$(CHECK_NODBG_CACHE):
	@echo "Configuring CMake for check-nodebugger (Release, $(GENERATOR), $(MZ_PLATFORM_LABEL), NO_DEBUGGER) ..."
	$(QUIET)$(MZ_CMAKE) $(CHECK_NODBG_FLAGS)

.PHONY: check-nodebugger
check-nodebugger: $(CHECK_NODBG_CACHE)
	$(QUIET)$(MZ_CMAKE) --build $(CHECK_NODBG_DIR) --target $(MZ_EMU_TARGETS) -j$(JOBS)
	@echo "check-nodebugger: OK ($(MZ_EMU_TARGETS) built without debugger in $(CHECK_NODBG_DIR))"

# Per-skupina shortcuts
.PHONY: test-standalone test-lib test-emu test-ui test-snapshot test-peripherals
test-standalone:
	$(QUIET)$(MAKE) --no-print-directory test CTEST_LABEL=standalone
test-lib:
	$(QUIET)$(MAKE) --no-print-directory test CTEST_LABEL=lib
test-emu:
	$(QUIET)$(MAKE) --no-print-directory test CTEST_LABEL=emu
test-ui:
	$(QUIET)$(MAKE) --no-print-directory test CTEST_LABEL=ui
test-snapshot:
	$(QUIET)$(MAKE) --no-print-directory test CTEST_LABEL=snapshot
test-peripherals:
	$(QUIET)$(MAKE) --no-print-directory test CTEST_LABEL=peripherals

# i18n meta testy (kontrolní skripty - bez emulátorového kódu)
# test-i18n-script, test-i18n-words a test-i18n-cited jsou blokující (kód != 0 při nálezu), proto
# běží až po statistikách kompletnosti; vyžadují python3 v PATH.
.PHONY: test-i18n test-i18n-core test-i18n-coverage test-i18n-completeness test-i18n-script test-i18n-words test-i18n-cited
test-i18n: test-i18n-core test-i18n-coverage test-i18n-completeness test-i18n-script test-i18n-words test-i18n-cited

test-i18n-core:
	@bash tools/check_i18n_core.sh

test-i18n-coverage:
	@bash tools/check_i18n_coverage.sh

test-i18n-completeness:
	@echo ""
	@echo "=== Translation completeness check ==="
	@found=0; \
	for domain in $(I18N_DOMAINS); do \
	    for po in $(I18N_LOCALE_DIR)/*/LC_MESSAGES/$${domain}.po; do \
	        if [ -f "$$po" ]; then \
	            found=1; \
	            lang=$$(echo "$$po" | sed 's|.*/\([a-z]*\)/LC_MESSAGES/.*|\1|'); \
	            stats=$$(msgfmt --statistics -o /dev/null "$$po" 2>&1); \
	            echo "  $${domain} [$$lang]: $$stats"; \
	        fi; \
	    done; \
	done; \
	if [ $$found -eq 0 ]; then echo "  (no .po files found)"; fi

# Písmo překladů (ukrajinština: latinka mimo msgid, smíšené písmo; japonština:
# jen latinka mimo msgid); nejdřív
# vlastní test kontroly (vložené vady musí zachytit), pak katalogy.
test-i18n-script:
	@echo ""
	@python3 tools/check_i18n_script.py --self-test
	@python3 tools/check_i18n_script.py $(I18N_LOCALE_DIR)

# Slova překladů s latinkou (polština: česká slova a slova bez diakritiky mimo msgid;
# italština: apostrof místo přízvuku); nejdřív vlastní test kontroly, pak katalogy.
test-i18n-words:
	@echo ""
	@python3 tools/check_i18n_words.py --self-test
	@python3 tools/check_i18n_words.py $(I18N_LOCALE_DIR)

# Nápovědy citují hodnoty roletek tak, jak je roleta zobrazuje (tabulka v nástroji).
test-i18n-cited:
	@echo ""
	@python3 tools/check_i18n_cited.py $(I18N_LOCALE_DIR)

# Per-test shortcuts (vybírá podle test name přes regex)
# Příklad: 'make test-iasm' = ctest -R '^iasm$$'
# Dočasné soubory jako u 'make test' (build/test-tmp, viz MZ_TEST_TMP_DIR).
test-%: $(CMAKE_CACHE)
	$(QUIET)$(MZ_CMAKE) --build $(BUILD_DIR) --target test_$* -j$(JOBS)
	$(QUIET)$(MZ_TEST_TMP_BEGIN) ctest --test-dir $(BUILD_DIR) --output-on-failure -R "^$*$$"; $(MZ_TEST_TMP_END)

# ----------------------------------------------------------------------------
# Doxygen dokumentace
# ----------------------------------------------------------------------------
.PHONY: docs
docs:
	$(QUIET)doxygen Doxyfile

# ----------------------------------------------------------------------------
# compile_commands.json - symlink na CMake-generovaný v build/
# IDE/clangd ho čekají v root adresáři projektu.
# ----------------------------------------------------------------------------
.PHONY: compile_commands.json
compile_commands.json: $(CMAKE_CACHE)
	$(QUIET)cp -f $(BUILD_DIR)/compile_commands.json . 2>/dev/null || \
	    echo "Warning: $(BUILD_DIR)/compile_commands.json does not exist (run 'make' first)"

# ============================================================================
# i18n - gettext .pot/.po/.mo pipeline
# ============================================================================
I18N_LOCALE_DIR := src/locale
I18N_LANGS      := cs sk ja de it es nl fr pl uk
# Domény gettext všech emulátorů (src/i18n.h: mz<arch>emu). Varianty MZ-700
# PAL a NTSC sdílí doménu mz700emu. Seznam používá dist (katalogy do
# distribuce) a test-i18n-completeness.
I18N_DOMAINS    := mz700emu mz800emu mz1500emu
# MZARCH musí být nastavené dřív než I18N_DOMAIN (:= se vyhodnotí hned, bez
# něj by doména byla "mzemu" a cíle bez MZARCH by žádný katalog nenašly).
MZARCH          ?= 800
I18N_DOMAIN     := mz$(MZARCH)emu

# Všechny existující .po → odpovídající .mo (auto-build při make all)
I18N_ALL_PO := $(wildcard $(I18N_LOCALE_DIR)/*/LC_MESSAGES/*.po)
I18N_ALL_MO := $(I18N_ALL_PO:.po=.mo)

# Pattern rule: kompilovat .po → .mo (msgfmt)
%.mo: %.po
	@echo "  msgfmt: $<"
	$(QUIET)msgfmt -c -o $@ $<

# i18n-mo-auto: kompiluje pouze zastaralé .mo (závislost na .po timestamp)
.PHONY: i18n-mo-auto
i18n-mo-auto: $(I18N_ALL_MO)

# i18n-update-pot: extract translatable strings ze zdrojáků (pro daný MZARCH)
.PHONY: i18n-update-pot
i18n-update-pot:
	@echo "=== Generating $(I18N_DOMAIN).pot (MZARCH=$(MZARCH)) ==="
	$(QUIET)bash tools/i18n_find_sources.sh $(MZARCH) | sort | \
	    xgettext -k_ -k_L -kN_ -kC_:1c,2 \
	        --language=C++ --from-code=UTF-8 \
	        --package-name=$(I18N_DOMAIN) \
	        --package-version=1.0 \
	        --copyright-holder="Michal Hucik" \
	        -o $(I18N_LOCALE_DIR)/$(I18N_DOMAIN).pot \
	        -f -

# i18n-update-pot-all: pot pro všechny architektury
.PHONY: i18n-update-pot-all
i18n-update-pot-all:
	@for arch in 700 800 1500; do \
	    $(MAKE) --no-print-directory i18n-update-pot MZARCH=$$arch; \
	done

# i18n-update-po: msgmerge nových řetězců do existujících .po (per arch)
#
# POZN: --no-fuzzy-matching je povinné, aby msgmerge nepřiřadil existující
# msgstr novým podobným msgid. Bez něj fuzzy match propagoval "FDC State"
# jako překlad pro "CTC State"/"PPI State"/"PSG State" napříč všemi jazyky
# (regrese z per-chip-panels mutantu, viz Task 3 gdg-panel).
# Když se nenajde žádný katalog (překlep v MZARCH) nebo msgmerge selže, cíl
# skončí chybou.
.PHONY: i18n-update-po
i18n-update-po:
	@found=0; \
	for lang in $(I18N_LANGS); do \
	    po="$(I18N_LOCALE_DIR)/$$lang/LC_MESSAGES/$(I18N_DOMAIN).po"; \
	    if [ -f "$$po" ]; then \
	        found=1; \
	        echo "  msgmerge: $$lang ($(I18N_DOMAIN))"; \
	        msgmerge --update --quiet --no-fuzzy-matching "$$po" $(I18N_LOCALE_DIR)/$(I18N_DOMAIN).pot || exit 1; \
	    fi; \
	done; \
	if [ $$found -eq 0 ]; then \
	    echo "ERROR: no catalog $(I18N_DOMAIN).po found in $(I18N_LOCALE_DIR)/ (MZARCH=$(MZARCH))"; \
	    exit 1; \
	fi

# i18n-update-po-all: msgmerge pro všechny architektury
.PHONY: i18n-update-po-all
i18n-update-po-all:
	@for arch in 700 800 1500; do \
	    $(MAKE) --no-print-directory i18n-update-po MZARCH=$$arch || exit 1; \
	done

# i18n-compile: vynucená kompilace .po → .mo (per arch, na rozdíl od auto)
.PHONY: i18n-compile
i18n-compile:
	@for lang in $(I18N_LANGS); do \
	    po="$(I18N_LOCALE_DIR)/$$lang/LC_MESSAGES/$(I18N_DOMAIN).po"; \
	    if [ -f "$$po" ]; then \
	        echo "  msgfmt: $$lang"; \
	        msgfmt -c -o "$${po%.po}.mo" "$$po"; \
	    fi; \
	done

# i18n-compile-all: kompilace pro všechny architektury
.PHONY: i18n-compile-all
i18n-compile-all:
	@for arch in 700 800 1500; do \
	    $(MAKE) --no-print-directory i18n-compile MZARCH=$$arch; \
	done

# i18n-translate: auto-překlad jednoho jazyka přes Claude API (interaktivní)
.PHONY: i18n-translate
i18n-translate:
	$(QUIET)python3 tools/i18n_translate.py $(I18N_LOCALE_DIR)/$(I18N_DOMAIN).pot $(LANG)

# i18n-translate-all: postupný překlad všech jazyků (každý vyžaduje schválení)
.PHONY: i18n-translate-all
i18n-translate-all:
	@for lang in $(I18N_LANGS); do \
	    echo ""; \
	    echo "=== Translating: $$lang ==="; \
	    python3 tools/i18n_translate.py $(I18N_LOCALE_DIR)/$(I18N_DOMAIN).pot $$lang; \
	done

# i18n-propagate: kopie překladů z mz800emu do mz700emu/mz1500emu (společné
# řetězce přes msgmerge --compendium, arch-specifické zůstanou nepřeložené)
.PHONY: i18n-propagate
i18n-propagate:
	@for lang in $(I18N_LANGS); do \
	    src800="$(I18N_LOCALE_DIR)/$$lang/LC_MESSAGES/mz800emu.po"; \
	    if [ -f "$$src800" ]; then \
	        for arch in 700 1500; do \
	            pot="$(I18N_LOCALE_DIR)/mz$${arch}emu.pot"; \
	            po="$(I18N_LOCALE_DIR)/$$lang/LC_MESSAGES/mz$${arch}emu.po"; \
	            if [ -f "$$pot" ]; then \
	                echo "  propagate: $$lang -> mz$${arch}emu"; \
	                msgmerge --compendium="$$src800" --no-fuzzy-matching \
	                    "$$po" "$$pot" -o "$$po" 2>/dev/null || \
	                msgmerge --compendium="$$src800" --no-fuzzy-matching \
	                    /dev/null "$$pot" -o "$$po"; \
	            fi; \
	        done; \
	    fi; \
	done

# ----------------------------------------------------------------------------
# Distribuce - production build s DLL, locale, docs do dist/
# ----------------------------------------------------------------------------
DIST_DIR := dist

# Release build pro distribuci má vlastní CMake binary dir uvnitř $(BUILD_DIR).
# Vývojový build v $(BUILD_DIR) (jeho CMakeCache, typ buildu, objekty) ani
# binárky v kořeni projektu dist nemění. Adresář se před každým dist celý
# smaže: distribuce vzniká vždy čistým překladem (Michal rozhodl 2026-12-06).
# Testy se v něm nekonfigurují (BUILD_TESTING=OFF) - dist je nestaví a jejich
# generování by stálo desítky sekund. Volby z příkazové řádky FORCE_CONSOLE,
# FDC_DIAG, RAM_FASTPATH*, NO_DEBUGGER, NO_MCP a NO_MCP_TCP se předávají
# stejně jako do vývojového buildu; DEBUG se nepředává (vždy Release).
# Testovací háčky z proměnných prostředí (MZ800EMU_TEST_SAVE_FAULT,
# MZ800EMU_TEST_EXIT_DIALOG) distribuce nikdy nemá: -DMZ_TEST_HOOKS=OFF.
DIST_BUILD_DIR := $(BUILD_DIR)/dist
DIST_CONFIGURE_FLAGS := \
    -S . -B $(DIST_BUILD_DIR) \
    -G "$(GENERATOR)" \
    -DCMAKE_BUILD_TYPE=Release \
    -DMZ_PROJECT_NAME=$(MZ_PROJECT_NAME) \
    $(CMAKE_FORCE_CONSOLE) \
    -DBUILD_TESTING=OFF \
    -DMZ_TEST_HOOKS=OFF \
    $(filter -DFDC_DIAG=% -DMZ_RAM_FASTPATH=% -DMZ_RAM_FASTPATH_VERIFY=% \
             -DMZ_NO_DEBUGGER=% -DMZ_NO_MCP=% -DMZ_NO_MCP_TCP=% \
             -DCMAKE_MAKE_PROGRAM=%,$(CMAKE_CONFIGURE_FLAGS))

.PHONY: dist
dist: i18n-mo-auto
	@# Katalogy všech domén a jazyků ověřit před dlouhým překladem: chybějící
	@# překlad je chyba distribuce, ne tiché vynechání.
	$(QUIET)bash tools/check_dist.sh catalogs $(I18N_LOCALE_DIR) "$(I18N_DOMAINS)" "$(I18N_LANGS)"
	@echo "=== Building release version in $(DIST_BUILD_DIR) (clean) ==="
	$(QUIET)rm -rf $(DIST_BUILD_DIR)
	$(QUIET)$(MZ_CMAKE) $(DIST_CONFIGURE_FLAGS)
	@# Všechny čtyři cíle jedním voláním: překlad jednoho emulátoru se
	@# překrývá s linkováním předchozího.
	$(QUIET)$(MZ_CMAKE) --build $(DIST_BUILD_DIR) --target $(MZ_EMU_TARGETS) -j$(JOBS)
	@echo ""
	@echo "=== Preparing $(DIST_DIR)/ ==="
	$(QUIET)rm -rf $(DIST_DIR)
	$(QUIET)mkdir -p $(DIST_DIR)
	@echo "Copying ui_resources/"
	$(QUIET)cp -r ui_resources $(DIST_DIR)/
	@echo "Copying docs/"
	@# Celý strom jedním cp a pak smazat, co do distribuce nepatří: kopie
	@# po jednotlivých souborech (mkdir + cp na soubor) trvala v MSYS2 20 s.
	@# __pycache__ / *.pyc vznikají spuštěním testů exportního skriptu v docs/tools.
	$(QUIET)cp -R docs $(DIST_DIR)/
	$(QUIET)rm -rf $(DIST_DIR)/docs/unimportant_notes
	$(QUIET)find $(DIST_DIR)/docs -name __pycache__ -type d -prune -exec rm -rf {} +
	$(QUIET)find $(DIST_DIR)/docs -name "*.pyc" -type f -exec rm -f {} +
	@echo "Copying binaries"
	@# Jen binárky z $(DIST_BUILD_DIR), ne maska v kořeni projektu: ta brala
	@# i uživatelská mz800emu.ini a mz800emu-imgui.ini z kořene.
	$(QUIET)for t in $(MZ_EMU_TARGETS); do \
	    for f in "$(DIST_BUILD_DIR)/build-$$t/$$t.exe" "$(DIST_BUILD_DIR)/build-$$t/$$t"; do \
	        if [ -f "$$f" ]; then cp -f "$$f" $(DIST_DIR)/; continue 2; fi; \
	    done; \
	    echo "ERROR: binary of $$t not found in $(DIST_BUILD_DIR)/build-$$t/"; exit 1; \
	done
	@echo "Copying locale .mo files"
	@# Katalog podle domény gettext, ne podle jména binárky: PAL i NTSC
	@# používají mz700emu.mo. Chybějící katalog nebo chyba kopie recept ukončí.
	$(QUIET)for domain in $(I18N_DOMAINS); do \
	    for lang in $(I18N_LANGS); do \
	        mo="$(I18N_LOCALE_DIR)/$$lang/LC_MESSAGES/$$domain.mo"; \
	        dst="$(DIST_DIR)/locale/$$lang/LC_MESSAGES"; \
	        [ -f "$$mo" ] || { echo "ERROR: missing catalog $$mo"; exit 1; }; \
	        mkdir -p "$$dst" || { echo "ERROR: cannot create $$dst"; exit 1; }; \
	        cp -f "$$mo" "$$dst/" || { echo "ERROR: cannot copy $$mo to $$dst"; exit 1; }; \
	    done; \
	done
	@echo "Copying LICENSE"
	$(QUIET)cp -f LICENSE $(DIST_DIR)/LICENSE
	@echo "Copying mcp-server/ (Python MCP wrapper)"
	$(QUIET)mkdir -p $(DIST_DIR)/mcp-server
	$(QUIET)cp -f mcp-server/mcp_server.py $(DIST_DIR)/mcp-server/
	$(QUIET)cp -f mcp-server/mcpinit.sh $(DIST_DIR)/mcp-server/
	$(QUIET)chmod +x $(DIST_DIR)/mcp-server/mcpinit.sh
	$(QUIET)cp -f mcp-server/requirements.txt $(DIST_DIR)/mcp-server/
	$(QUIET)cp -f mcp-server/README.md $(DIST_DIR)/mcp-server/
	$(QUIET)cp -f mcp-server/README.cs.md $(DIST_DIR)/mcp-server/
	@# .mcp.json se v dist nepřikládá - obsahuje absolutní cesty
	@# specifické pro install location. Uživatel ho vyrobí jedním
	@# ./mcp-server/mcpinit.sh po rozbalení dist.
ifeq ($(MZ_PLATFORM),Windows)
	@echo "Copying Windows extras (cacert.pem, libpng DLLs)"
	$(QUIET)mkdir -p $(DIST_DIR)/certs
	$(QUIET)cp -f docs/certs/cacert.pem $(DIST_DIR)/certs/ 2>/dev/null || true
	$(QUIET)cp -f $(MZ_TOOLCHAIN_DIR)/bin/libpng*.dll $(DIST_DIR)/ 2>/dev/null || true
	@echo "Collecting DLL dependencies (tools/collect-dlls.sh)"
	$(QUIET)find $(DIST_DIR) -maxdepth 1 -type f \( -iname "*.exe" -o -iname "*.dll" \) | \
	    while read bin; do \
	        echo "  $$bin"; \
	        bash tools/collect-dlls.sh "$$bin" "$(DIST_DIR)"; \
	    done
endif
	@echo "Checking distribution contents (tools/check_dist.sh)"
	$(QUIET)bash tools/check_dist.sh package $(DIST_DIR) $(I18N_LOCALE_DIR) \
	    "$(I18N_DOMAINS)" "$(I18N_LANGS)" "$(MZ_EMU_TARGETS)" LICENSE
	@echo ""
	@echo "Distribution created in $(DIST_DIR)/"
	@echo "Third-party licenses are not included: run 'make dist-licenses' before publishing the package."

# Licence cizích částí balíku: samostatný cíl, protože sběr licencí knihoven
# DLL (dotazy pacmanu na každou knihovnu) trvá a k vyzkoušení balíku není
# potřeba. dist-licenses doplní licence do hotového $(DIST_DIR)/ a jde pustit
# opakovaně; dist-release je dist a dist-licenses za sebou, tedy balík ke
# zveřejnění. Aplikace pro macOS (portable-mac) si licence přikládají samy.
.PHONY: dist-licenses dist-release
dist-licenses:
	$(QUIET)[ -d "$(DIST_DIR)" ] || { echo "ERROR: $(DIST_DIR)/ not found, run 'make dist' first"; exit 1; }
ifeq ($(MZ_PLATFORM),Windows)
	@echo "Collecting licenses of the bundled DLLs (tools/collect-licenses.sh)"
	$(QUIET)bash tools/collect-licenses.sh "$(DIST_DIR)" "$(MZ_TOOLCHAIN_DIR)"
endif
	@# Až po sběru licencí knihoven: ten složku licenses/ nejdřív smaže
	@# a soupis vypisuje složky, které v ní najde.
	@echo "Adding licenses of the built-in code and the list of licenses (tools/package_licenses.py)"
	$(QUIET)python3 tools/package_licenses.py "$(DIST_DIR)"
	@echo "Licenses added to $(DIST_DIR)/licenses/"

dist-release:
	$(QUIET)$(MAKE) dist
	$(QUIET)$(MAKE) dist-licenses

# Aplikace pro macOS: čtyři <program>.app s přibalenými knihovnami, dokumentace
# a obal MCP ve složce portable/mz800emu-X.Y.Z-macos-<arch>/ a tatáž složka jako
# ZIP. Na rozdíl od dist jdou aplikace otevřít z Finderu, pustit na ně soubor
# a nepotřebují Homebrew. Stavbu popisuje tools/macos_app.py. Jen na macOS.
PORTABLE_DIR := portable

.PHONY: portable-mac portable-mac-clean
portable-mac: dist
	$(QUIET)python3 tools/macos_app.py $(DIST_DIR) $(PORTABLE_DIR)

portable-mac-clean:
	$(QUIET)rm -rf $(PORTABLE_DIR)/mz800emu-*-macos-*

# ----------------------------------------------------------------------------
# Clean
# ----------------------------------------------------------------------------
.PHONY: clean
clean:
	$(QUIET)rm -rf $(BUILD_DIR)
	$(QUIET)rm -f mz800emu mz800emu.exe mz1500emu mz1500emu.exe mz700emu-pal mz700emu-pal.exe mz700emu-ntsc mz700emu-ntsc.exe
	$(QUIET)rm -f compile_commands.json

.PHONY: mrproper
mrproper: clean
	$(QUIET)rm -rf $(DIST_DIR)
	$(QUIET)rm -rf $(PORTABLE_DIR)/mz800emu-*-macos-*
	$(QUIET)rm -f src/build_revision/build_revision.c

.PHONY: rmruntime
rmruntime:
	$(QUIET)rm -f mz[7-8]00*.ini mz[7-8]00*.bpt mz[7-8]00*.vars mz[7-8]00.bookmarks rd-mz[7-8]00.dat mz[7-8]00*.lbl mz[7-8]00*.watch mz1500*.ini mz1500*.bpt mz1500*.vars mz1500.bookmarks rd-mz1500.dat mz1500.lbl mz1500.watch

# ----------------------------------------------------------------------------
# Help
# ----------------------------------------------------------------------------
.PHONY: help
help:
	@echo ""
	@echo "Sharp MZ-800/700/1500 Emulator - Build System (CMake wrapper)"
	@echo "=============================================================="
	@echo ""
	@echo "BUILD TARGETS"
	@echo "  make                         Build all (mz800emu + mz1500emu + mz700emu-pal + mz700emu-ntsc + i18n .mo)"
	@echo "  make all                     Same as 'make' (default target)"
	@echo "  make mz800emu                Build MZ-800 emulator (PAL)"
	@echo "  make mz1500emu               Build MZ-1500 emulator (NTSC)"
	@echo "  make mz700emu-pal            Build MZ-700 emulator (PAL = EU)"
	@echo "  make mz700emu-ntsc           Build MZ-700 emulator (NTSC = JP)"
	@echo "  make debug                   Alias for 'make DEBUG=1 mz800emu'"
	@echo "  make build                   Alias for 'make DEBUG=0 mz800emu'"
	@echo "  make run                     Build and run MZ-800 emulator"
	@echo "  make configure               Re-run cmake configure"
	@echo ""
	@echo "BUILD OPTIONS"
	@echo "  DEBUG=1                      Debug build with -g -O0 (default)"
	@echo "  DEBUG=0                      Release build with -O2 -DNDEBUG"
	@echo "  FORCE_CONSOLE=1              Windows: keep console window open"
	@echo "  MSYSTEM=MINGW64|UCRT64       Windows: select MSYS2 toolchain (default UCRT64)"
	@echo "  GENERATOR=Ninja|...          CMake generator (auto-detected)"
	@echo "  FDC_DIAG=1                   Enable FDC verbose trace (wd279x, fdc)"
	@echo "  NO_DEBUGGER=1                Build without debugger subsystem (~15 % smaller binary)"
	@echo "  NO_MCP=1                     Build without MCP server backend (cascade: implies NO_MCP_TCP=1)"
	@echo "  NO_MCP_TCP=1                 Build without MCP TCP listener (pipe transport only)"
	@echo "  QUIET=                       Show full build commands"
	@echo ""
	@echo "TESTING (CTest)"
	@echo "  make test                    Run the fast test set, without tests labeled 'full' (builds first)"
	@echo "  make test-full               Run all tests, including long ones labeled 'full'"
	@echo "  make test-<name>             Run a specific test (e.g. test-iasm, test-snapshot-io)"
	@echo "  make test-standalone         Standalone tests (without emulator core)"
	@echo "  make test-lib                Library tests (lib + emulator core)"
	@echo "  make test-emu                Emulator core tests (sanity, breakpoints, peripherals, snapshot)"
	@echo "  make test-snapshot           Snapshot tests only (io, xml, mgr)"
	@echo "  make test-peripherals        Peripherals tests only (ctc, pio, psg)"
	@echo "  make test-ui                 UI tests (smoke)"
	@echo "  make test-i18n               i18n meta checks (core + coverage + completeness + script + words + cited)"
	@echo "  make test-i18n-core          i18n core check only"
	@echo "  make test-i18n-coverage      i18n coverage check only"
	@echo "  make test-i18n-completeness  i18n translation completeness statistics"
	@echo "  make test-i18n-script        Script of translations (Ukrainian: no stray Latin, no mixed script; Japanese: no stray Latin)"
	@echo "  make test-i18n-words         Words of translations (Polish: no Czech words, diacritics; Italian: accents, not apostrophes)"
	@echo "  make test-i18n-cited         Help texts quote control values as the controls show them"
	@echo "  CTEST_LABEL=<label>          Filter by label (lib, emu, ui, libs, peripherals, ...)"
	@echo "  CTEST_REGEX=<regex>          Filter by test name regex"
	@echo "  CTEST_JOBS=<n>               Parallel tests (default: CPU cores, max $(CTEST_JOBS_MAX); 1 = serial)"
	@echo "  Tests get TEMP, TMP and TMPDIR = $(BUILD_DIR)/test-tmp (emptied before each run, kept files are listed after it)"
	@echo ""
	@echo "BUILD CHECKS (not part of 'make test')"
	@echo "  make check-nodebugger        Build all four emulators with NO_DEBUGGER=1 (Release) in $(CHECK_NODBG_DIR);"
	@echo "                               the regular build in $(BUILD_DIR) and the binaries in the root stay untouched"
	@echo ""
	@echo "DISTRIBUTION"
	@echo "  make dist                    Clean release build in $(DIST_BUILD_DIR) + DLL + locale + docs into dist/;"
	@echo "                               the regular build in $(BUILD_DIR) and the binaries in the root stay untouched;"
	@echo "                               without third-party licenses"
	@echo "  make dist-licenses           Add the licenses of the bundled libraries, built-in code, fonts and images"
	@echo "                               to an existing dist/ (dist/licenses/ with README.txt)"
	@echo "  make dist-release            dist + dist-licenses: the package to publish"
	@echo ""
	@echo "LOCALIZATION (i18n)"
	@echo "  make i18n-mo-auto                  Compile .po -> .mo (auto-called from 'make all')"
	@echo "  make i18n-update-pot MZARCH=800    Extract translatable strings into .pot"
	@echo "  make i18n-update-pot-all           Extract .pot for all architectures"
	@echo "  make i18n-update-po MZARCH=800     msgmerge .pot -> .po"
	@echo "  make i18n-update-po-all            msgmerge .pot -> .po for all architectures"
	@echo "  make i18n-compile MZARCH=800       Force compile .po -> .mo"
	@echo "  make i18n-compile-all              Force compile for all architectures"
	@echo "  make i18n-translate LANG=cs        Auto-translate one language (Claude API)"
	@echo "  make i18n-translate-all            Auto-translate all languages"
	@echo "  make i18n-propagate                Copy translations mz800emu -> mz700/1500emu"
	@echo ""
	@echo "DOCUMENTATION"
	@echo "  make docs                    Generate Doxygen documentation"
	@echo "  make compile_commands.json   IDE/clangd compilation database"
	@echo ""
	@echo "CLEANING"
	@echo "  make clean                   Remove build/ and binaries"
	@echo "  make portable-mac            macOS only: dist + four .app with bundled libraries -> portable/mz800emu-X.Y.Z-macos-<arch>.zip"
	@echo "  make portable-mac-clean      Remove the macOS packages in portable/"
	@echo "  make mrproper                clean + dist/ + macOS packages + build_revision.c"
	@echo "  make rmruntime               Remove emulator runtime files (.ini, .bpt, .vars, ...)"
	@echo ""
	@echo "CURRENT SETTINGS"
	@echo "  Platform:      $(MZ_PLATFORM_LABEL)"
	@echo "  Build type:    $(BUILD_TYPE)"
	@echo "  Generator:     $(GENERATOR)"
	@echo "  Build dir:     $(BUILD_DIR)"
	@echo "  Parallel jobs: $(JOBS)"
	@echo ""
