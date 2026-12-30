# tests/CMakeLists.txt
#
# Root testovacího adresáře. Definice individuálních testů jsou rozdělené
# podle skupin do per-folder CMakeLists.txt.
#
# Test typy (viz cmake/AddMzTest.cmake pro mz_add_test()):
#   STANDALONE - jen lib + Unity (žádné emu core)
#   LIB        - lib + emu core + headless stuby
#   EMU        - full emu core + stuby
#   UI         - full + ImGui + SDL3 + OpenGL
#
# Po build je dostupné:
#   ctest --test-dir build               (všechny testy)
#   ctest --test-dir build -L lib         (jen LIB testy)
#   ctest --test-dir build -R cfgfile    (regex match)
#   make test                            (rychlá sada, bez testů s labelem full)
#   make test-full                       (všechny testy)

# ----------------------------------------------------------------------------
# Testy jen pro úplnou sadu (label "full")
#
# `make test` je vynechává (ctest -LE full), pouští je `make test-full`.
# Patří sem testy, které při běžném vývoji nejsou potřeba po každé změně
# (Michal rozhodl 2026-12-09):
#   - testy delší než asi 30 s (podle CTestCostData.txt z 2026-12-09),
#   - testy pomocných skriptů a nástrojů (generátor revize buildu, kontrola
#     distribuce, export videa) - na ty se při práci na emulátoru nesahá,
#   - opakování téhož testu na dalších platformách; varianta pro mz800emu
#     (nebo bez přípony) zůstává v rychlé sadě.
# Nic z toho se nemaže: před vydáním nebo při práci na dotčené oblasti se
# testy pouštějí přes `make test-full` nebo jednotlivě (ctest -R <jméno>).
#
# Jména jsou na jednom místě, label přidělí mz_mark_full_tests() v adresáři,
# kde je test registrovaný (vlastnost testu jde v CMake < 3.28 nastavit jen
# v adresáři jeho add_test). Jméno, které se nikde nezaregistrovalo (bez
# Pythonu, jiná platforma, přejmenovaný test), ohlásí konec tohoto souboru.
# ----------------------------------------------------------------------------
set(MZ_FULL_TESTS
    # Pomocné skripty a nástroje
    build_revision_gen_basic
    build_revision_gen_remotes
    build_revision_gen_chains
    build_revision_gen_github
    build_revision_gen_misc
    check_dist_py
    collect_licenses_py
    package_licenses_py
    macos_app_py
    videorec_export_py
    mcp_videorec_export_crystal
    # Dlouhé testy (nad 30 s)
    mcp_audio_psg_bass
    mcp_audio_pcm_frame_index
    mcp_audio_pcm_overwrite
    mcp_audio_crystal_pitch
    mcp_cmt_tmz
    mcp_cmt_unicmt_mzt
    mcp_cmt_snapshot_legacy
    mcp_cmthack_headless
    mcp_dbgapi_io_running
    mcp_busy_stall
    mcp_tt_checkpoints
    mcp_unicard_net_replay
    mcp_unicard_ramdisk_matrix37
    mcp_unicard_ramdisk_matrix37-noinc
    mcp_unicard_ramdisk_matrix26
    mcp_unicard_ramdisk_matrix26-noinc
    mcp_unicard_ramdisk_user64k37
    # Opakování na dalších platformách (mz800emu zůstává v rychlé sadě)
    mcp_step_back_mz700emu-pal
    mcp_step_back_mz1500emu
    mcp_gide_mz700emu-pal
    mcp_gide_mz1500emu
    mcp_cmt_rom_save_mz700emu-pal
    mcp_cmt_rom_save_mz700emu-ntsc
    mcp_cmt_rom_save_mz1500emu
    mcp_cmt_rom_save_direct_mz700emu-pal
    mcp_cmt_rom_save_direct_mz700emu-ntsc
    mcp_cmt_rom_save_direct_mz1500emu
    mcp_cmt_direct_save_mz700emu-pal
    mcp_cmt_direct_save_mz700emu-ntsc
    mcp_cmt_direct_save_mz1500emu
)

# mz_mark_full_tests() - přidá label "full" testům aktuálního adresáře,
# které jsou v MZ_FULL_TESTS.
#
# Volá se na konci CMakeLists.txt podadresáře, který registruje některý test
# ze seznamu (po všech add_test). Funkce běží v rozsahu volajícího adresáře,
# set_property(TEST) proto testy najde. Testy mimo seznam nemění.
#
# Vedlejší efekt: jména označených testů přidá do globální vlastnosti
# MZ_FULL_TESTS_MARKED, podle které konec tests/CMakeLists.txt hlásí
# jména ze seznamu, která se nezaregistrovala.
#
function(mz_mark_full_tests)
    get_directory_property(_dir_tests TESTS)
    foreach(_t IN LISTS _dir_tests)
        if(_t IN_LIST MZ_FULL_TESTS)
            set_property(TEST ${_t} APPEND PROPERTY LABELS full)
            set_property(GLOBAL APPEND PROPERTY MZ_FULL_TESTS_MARKED ${_t})
        endif()
    endforeach()
endfunction()

# Standalone (lib + Unity)
add_subdirectory(libs/iasm)
add_subdirectory(libs/cmtspeed)
add_subdirectory(libs/cpu_z80)
add_subdirectory(libs/sdlapp)
add_subdirectory(app)
add_subdirectory(libs/z80meta)
add_subdirectory(libs/dasm_sym)
add_subdirectory(libs/dasm_h_suffix_sym)
add_subdirectory(libs/dasm_export)
add_subdirectory(libs/dasm_motorola_ix)
add_subdirectory(libs/dasm_prefix)
add_subdirectory(libs/psg_scope)
add_subdirectory(libs/mzglyphs)
add_subdirectory(libs/mcs48)
add_subdirectory(libs/mz1p16)
add_subdirectory(devices/pcg700)
add_subdirectory(devices/suc80)
add_subdirectory(devices/kp80)
add_subdirectory(devices/qdisk_lib)
add_subdirectory(devices/pcg1500)
add_subdirectory(cg)

# Lib (lib + emu core + stuby)
add_subdirectory(libs/cfgfile)
add_subdirectory(libs/cmt_stream)
add_subdirectory(libs/cmt_edge)
add_subdirectory(libs/dsk)
add_subdirectory(libs/generic_driver)
add_subdirectory(libs/mzf)
add_subdirectory(libs/qd)
add_subdirectory(libs/mztape)
add_subdirectory(libs/sharpmz_ascii)
add_subdirectory(libs/vram_sim)
add_subdirectory(libs/wav)
add_subdirectory(libs/avirec)
add_subdirectory(libs/zxtape)
add_subdirectory(libs/tmz)
add_subdirectory(videorec)
add_subdirectory(screenshot)
add_subdirectory(audio)

# Python testy pomocných skriptů z docs/tools/ (bez Pythonu se neregistrují)
add_subdirectory(tools)

# Neinteraktivní režim chyb (podprocesy s pomocnou binárkou)
add_subdirectory(mzfatal)

# Informace o buildu: generátor build_revision.c a volba --version
add_subdirectory(buildinfo)

# Emu core
add_subdirectory(sanity)
add_subdirectory(debugger)
add_subdirectory(memory)
add_subdirectory(peripherals)
add_subdirectory(snapshot)
add_subdirectory(replay)
add_subdirectory(baseui)
add_subdirectory(recent_media)
add_subdirectory(version_check)

# UI
add_subdirectory(ui)

# MCP backend (V0.A.2+) - standalone testy; tests/mcp/CMakeLists.txt
# sám rozhoduje (MZ_NO_MCP guard) jestli se zaregistrují.
add_subdirectory(mcp)

# Jména z MZ_FULL_TESTS, která žádný adresář neoznačil: test se v této
# konfiguraci nezaregistroval (bez Pythonu, MZ_NO_MCP), nebo byl přejmenován
# a seznam je třeba opravit. Jen hlášení, konfigurace nekončí chybou.
get_property(_mz_full_marked GLOBAL PROPERTY MZ_FULL_TESTS_MARKED)
set(_mz_full_missing ${MZ_FULL_TESTS})
if(_mz_full_marked)
    list(REMOVE_ITEM _mz_full_missing ${_mz_full_marked})
endif()
list(LENGTH _mz_full_marked _mz_full_count)
message(STATUS "  tests: ${_mz_full_count} tests labeled 'full' (only in make test-full)")
if(_mz_full_missing)
    message(STATUS "  tests: not registered, cannot label 'full': ${_mz_full_missing}")
endif()
add_subdirectory(fuzz)

# Sdílení objektů mezi testy (cmake/AddMzTest.cmake): až na konci konfigurace,
# kdy jsou definované všechny testy i jejich vlastnosti.
cmake_language(DEFER DIRECTORY ${CMAKE_SOURCE_DIR} CALL mz_tests_share_objects)
