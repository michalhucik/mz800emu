# tests/fuzz/CMakeLists.txt - fuzzovací cíle čtení souborů
#
# Každý cíl fuzz_<jméno>.c má rozhraní libFuzzeru (LLVMFuzzerTestOneInput):
# dostane bajty a zavolá čtecí API knihovny tak, jak ho volá emulátor.
#
# Z každého cíle vzniknou až dva programy:
#   fuzzreg_<jméno>  - cíl + fuzz_replay_main.c; přehraje uložené vstupy
#                      z regress/<jméno>/. Staví se vždy, libovolným
#                      překladačem, a běží v ctest jako fuzz_regress_<jméno>
#                      (regresní vstupy nalezených pádů a malé platné soubory).
#   fuzz_<jméno>     - skutečný fuzzer, jen s -DMZ_FUZZ=ON (clang, libFuzzer).
#
# Korpusy a výstupy běhů fuzzeru do repozitáře nepatří, jen malé regresní
# vstupy. Popis a postup: devdoc/testing/sanitizery.md.

# Sestaví jeden program cíle.
#   _mz_fuzz_exe(<target> <jméno cíle> <EMU 0|1> <zdroje...> DEPS <knihovny...>)
function(_mz_fuzz_exe target name emu)
    cmake_parse_arguments(ARG "" "" "SOURCES;DEPS" ${ARGN})
    add_executable(${target} ${ARG_SOURCES})
    target_include_directories(${target} PRIVATE ${CMAKE_SOURCE_DIR}/src ${CMAKE_CURRENT_SOURCE_DIR})
    if(emu)
        # cíl nad kódem emulátoru: stejná sada jako testy TYPE EMU
        target_compile_definitions(${target} PRIVATE MZTEST_HEADLESS MZARCH=800 MZARCH_NAME="mz800")
        target_link_libraries(${target} PRIVATE
            mz_test_framework mz_test_core_mz800 mz_test_stubs mz::libs mz::sdl3 mz::glib
            mz::json_glib mz::minizip mz::platform stdc++)
    else()
        # cíl nad knihovnou: knihovny volají baseui_tools_* (alokace, soubory)
        target_sources(${target} PRIVATE ${CMAKE_SOURCE_DIR}/src/baseui/baseui_tools.c)
        target_link_libraries(${target} PRIVATE mz::glib mz::platform)
    endif()
    target_link_libraries(${target} PRIVATE ${ARG_DEPS})
endfunction()

# mz_add_fuzz(<jméno> [EMU] DEPS <knihovny...> [SOURCES <další zdroje...>])
#   EMU - cíl volá kód emulátoru (src/emulator/), ne jen knihovnu ze src/libs/.
function(mz_add_fuzz name)
    cmake_parse_arguments(ARG "EMU" "" "SOURCES;DEPS" ${ARGN})
    set(_emu 0)
    if(ARG_EMU)
        set(_emu 1)
    endif()

    _mz_fuzz_exe(fuzzreg_${name} ${name} ${_emu}
        SOURCES fuzz_${name}.c fuzz_replay_main.c ${ARG_SOURCES} DEPS ${ARG_DEPS})
    set_target_properties(fuzzreg_${name} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/build-tests/fuzz)
    add_test(NAME fuzz_regress_${name}
        COMMAND fuzzreg_${name} ${CMAKE_CURRENT_SOURCE_DIR}/regress/${name})
    set_tests_properties(fuzz_regress_${name} PROPERTIES LABELS "lib;fuzz" TIMEOUT 120)

    if(MZ_FUZZ)
        _mz_fuzz_exe(fuzz_${name} ${name} ${_emu}
            SOURCES fuzz_${name}.c ${ARG_SOURCES} DEPS ${ARG_DEPS})
        target_link_options(fuzz_${name} PRIVATE -fsanitize=fuzzer)
        set_target_properties(fuzz_${name} PROPERTIES
            RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/build-fuzz)
    endif()
endfunction()

mz_add_fuzz(dsk DEPS mzlib_dsk mzlib_generic_driver)
mz_add_fuzz(wav          DEPS mzlib_wav mzlib_generic_driver mzlib_endianity)
mz_add_fuzz(wav_analyzer DEPS mzlib_wav_analyzer mzlib_wav mzlib_generic_driver)
mz_add_fuzz(wav_pulses   DEPS mzlib_wav_analyzer)
mz_add_fuzz(mzf     DEPS mzlib_mzf mzlib_generic_driver mzlib_endianity mzlib_sharpmz_ascii)
mz_add_fuzz(qd      DEPS mzlib_qd mzlib_mzf mzlib_generic_driver mzlib_endianity mzlib_sharpmz_ascii)
mz_add_fuzz(cfgfile DEPS mzlib_cfgfile)
mz_add_fuzz(tzx    DEPS mzlib_tzx mzlib_cmt_stream mzlib_generic_driver)
mz_add_fuzz(tmz    DEPS mzlib_tmz mzlib_tzx mzlib_mztape mzlib_zxtape mzlib_mzf mzlib_cmt_stream
                        mzlib_generic_driver mzlib_mzcmt_fm mzlib_mzcmt_manchester mzlib_mzcmt_turbo
                        mzlib_mzcmt_fastipl mzlib_mzcmt_bsd mzlib_mzcmt_fsk mzlib_mzcmt_slow mzlib_mzcmt_direct)
mz_add_fuzz(mzt    DEPS mzlib_tmz mzlib_tzx mzlib_mztape mzlib_zxtape mzlib_mzf mzlib_cmtspeed mzlib_cmt_stream)
mz_add_fuzz(mztape DEPS mzlib_mztape mzlib_mzf mzlib_cmtspeed mzlib_cmt_stream mzlib_generic_driver)

# Cíle nad kódem emulátoru (mimo src/libs/)
set(_fuzz_cg  ${CMAKE_SOURCE_DIR}/src/emulator/debugger/cg)
set(_fuzz_pcg ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg)
mz_add_fuzz(cg_file     DEPS mz::glib
    SOURCES ${_fuzz_cg}/cg_file.c ${_fuzz_cg}/cg_edit.c ${_fuzz_cg}/cg_glyph.c)
mz_add_fuzz(pcg_project DEPS mz::glib mz::json_glib
    SOURCES ${_fuzz_pcg}/mz1500_pcg_project.c ${_fuzz_pcg}/mz1500_pcg_sprite.c ${_fuzz_pcg}/mz1500_pcg_view.c)
mz_add_fuzz(bp_expr EMU DEPS mz::glib)
mz_add_fuzz(bpt     EMU DEPS mz::glib)
mz_add_fuzz(mzs     EMU DEPS mz::glib)
mz_add_fuzz(mzr     EMU DEPS mz::glib)
