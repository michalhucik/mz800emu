# cmake/AddMzTest.cmake
#
# Test framework pro Sharp MZ-800/700/1500 emulátor.
#
# Používá Unity (C unit test framework) + vlastní mztest wrapper a poskytuje
# 4 typy test executables:
#   1. STANDALONE - jen testovaná knihovna + Unity (např. iasm, cmtspeed)
#   2. LIB        - knihovna + emulator core + headless stuby (cfgfile, dsk, ...)
#   3. EMU        - full emulator core + stuby (sanity, snapshot, peripherals)
#   4. UI         - full + ImGui + SDL3 (smoke, functional, visual)
#
# Po include() je dostupné:
#   - target mz_test_framework (STATIC, Unity + mztest)
#   - target mz_test_stubs (STATIC, headless stuby pro video/audio/UI)
#   - target mz_test_core_mz800 (OBJECT, emulator core s MZARCH=800 + MZTEST_HEADLESS)
#   - function mz_add_test(<name> TYPE <type> SOURCES <files>)
#
# Volání:
#   enable_testing() v top-level CMakeLists.txt PŘED include AddMzTest.cmake
#   add_subdirectory(tests) PO include
#
# Per-arch: zatím jen MZ800 (TEST_MZARCH=800). Rozšíření na 700/1500 by vyžadovalo
# samostatné mz_test_core_mz<arch> OBJECT libraries (per arch -DMZARCH).

if(NOT BUILD_TESTING)
    return()
endif()

set(MZ_TEST_DIR ${CMAKE_SOURCE_DIR}/tests)
set(MZ_TEST_FW_DIR ${MZ_TEST_DIR}/framework)

# ----------------------------------------------------------------------------
# mz_test_framework - Unity + mztest (sdílené přes všechny testy)
# ----------------------------------------------------------------------------
add_library(mz_test_framework STATIC
    ${MZ_TEST_FW_DIR}/unity.c
    ${MZ_TEST_FW_DIR}/mztest.c
    ${MZ_TEST_FW_DIR}/mztest_tmpdir.c
)
target_compile_definitions(mz_test_framework PUBLIC
    MZTEST_HEADLESS
    UNITY_INCLUDE_DOUBLE
    MZARCH=800
    MZARCH_NAME="mz800"
)
target_include_directories(mz_test_framework PUBLIC
    ${MZ_TEST_FW_DIR}
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_SOURCE_DIR}/src/emulator
    ${CMAKE_SOURCE_DIR}/src/emulator/hw-generic
)
# Headers adresáře (src/**/headers) - main.h transitivně includuje hodně věcí
# POZN: GLOB_RECURSE s LIST_DIRECTORIES true ignoruje pattern a vraci vsechny
# podadresare pod src/, proto musime filtrovat (jinak by se zaradil i Windows
# shim src/libs/igfd/dirent ktery na Linuxu pada).
file(GLOB_RECURSE _fw_header_dirs LIST_DIRECTORIES true
    "${CMAKE_SOURCE_DIR}/src/*/headers"
)
list(FILTER _fw_header_dirs INCLUDE REGEX "/headers$")
foreach(_hd IN LISTS _fw_header_dirs)
    if(IS_DIRECTORY ${_hd})
        target_include_directories(mz_test_framework PUBLIC ${_hd})
    endif()
endforeach()
# main.h → app.h → <glib.h>; audio.h → SDL3 headers - tranzitivně potřeba
target_link_libraries(mz_test_framework PUBLIC mz::glib mz::sdl3 mz::platform mzlib_mzfatal)
set_target_properties(mz_test_framework PROPERTIES
    ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/build-tests
)

# ----------------------------------------------------------------------------
# mz_test_stubs - headless stuby pro video/audio/UI symboly
# ----------------------------------------------------------------------------
add_library(mz_test_stubs STATIC
    ${MZ_TEST_FW_DIR}/stubs/iface_video_stub.c
    ${MZ_TEST_FW_DIR}/stubs/iface_audio_stub.c
    ${MZ_TEST_FW_DIR}/stubs/app_stubs.c
)
target_compile_definitions(mz_test_stubs PUBLIC
    MZTEST_HEADLESS
    MZARCH=800
    MZARCH_NAME="mz800"
)
target_include_directories(mz_test_stubs PUBLIC
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_SOURCE_DIR}/src/emulator
    ${CMAKE_SOURCE_DIR}/src/emulator/hw-generic
)
# Headers adresáře (src/**/headers) - viz pozn. u mz_test_framework vyse.
file(GLOB_RECURSE _stubs_header_dirs LIST_DIRECTORIES true
    "${CMAKE_SOURCE_DIR}/src/*/headers"
)
list(FILTER _stubs_header_dirs INCLUDE REGEX "/headers$")
foreach(_hd IN LISTS _stubs_header_dirs)
    if(IS_DIRECTORY ${_hd})
        target_include_directories(mz_test_stubs PUBLIC ${_hd})
    endif()
endforeach()
target_link_libraries(mz_test_stubs PUBLIC mz::glib mz::sdl3 mz::platform)
set_target_properties(mz_test_stubs PROPERTIES
    ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/build-tests
)

# ----------------------------------------------------------------------------
# mz_test_core_mz800 - emulator core OBJECT library (MZARCH=800, MZTEST_HEADLESS)
#
# Sběr zdrojů odpovídá mz_add_emulator() v AddMzEmu.cmake, ale BEZ:
#   - main.c (testy mají vlastní main z Unity)
#   - src/iface-video/, src/iface-audio/ (stubuje mz_test_stubs)
#   - src/ui-imgui/, src/ui/, src/baseui/ (stubuje mz_test_stubs)
#   - src/version_check/ (stubuje mz_test_stubs)
#   - src/iface/iface_joy.c (stubuje mz_test_stubs)
#   - windows_rc/ (žádné GUI resource)
#   - build_revision.c (test nepoužívá)
# ----------------------------------------------------------------------------
mz_glob_sources(_test_emu_sources
    src/emulator/hw-generic
    src/emulator/debugger
    src/emulator/snapshot
    src/emulator/videorec
    src/emulator/screenshot
    src/emulator/recent_media
    src/emulator/mzarch/mz800
    src/emulator/mcp
)
# main_pipe.c (V0.A.4) má vlastní main() - kolize s Unity testovacím
# main, ani v EMU testovacím prostředí ho nebuildíme.
list(FILTER _test_emu_sources EXCLUDE REGEX "/src/emulator/mcp/main_pipe\\.c$")
mz_glob_flat(_test_emu_flat_emu      src/emulator)
mz_glob_flat(_test_emu_flat_mzarch   src/emulator/mzarch)

# fs_layer.c, time_profiler.c z root src/ - core potřebuje
list(APPEND _test_emu_sources
    ${CMAKE_SOURCE_DIR}/src/fs_layer.c
    ${CMAKE_SOURCE_DIR}/src/time_profiler.c
)

# Generic driver subset z iface/ (bez iface_joy.c, iface_video, iface_audio)
list(APPEND _test_emu_sources
    ${CMAKE_SOURCE_DIR}/src/iface/iface.c
    ${CMAKE_SOURCE_DIR}/src/iface/iface_audio.c
    ${CMAKE_SOURCE_DIR}/src/iface/iface_audio_resampler.c
    ${CMAKE_SOURCE_DIR}/src/iface/iface_keyboard.c
    ${CMAKE_SOURCE_DIR}/src/iface/iface_video.c
)

# baseui/baseui_tools.c - obsahuje pomocné funkce které emu potřebuje
# (baseui.c a baseui_filechooser.c jsou GUI - stubujeme).
# baseui_fchooser_lastdir.c - paměť adresářů dialogu (čisté C + cfgfile),
# registruje ji cfgmain_init().
list(APPEND _test_emu_sources
    ${CMAKE_SOURCE_DIR}/src/baseui/baseui_tools.c
    ${CMAKE_SOURCE_DIR}/src/baseui/baseui_fchooser_lastdir.c
)

# generic_driver/ - file/memory driver
list(APPEND _test_emu_sources
    ${CMAKE_SOURCE_DIR}/src/generic_driver/file_driver.c
)

# app/ je headers-only (app.h, app_main.h, app_thread.h) - žádné .c

add_library(mz_test_core_mz800 OBJECT
    ${_test_emu_sources}
    ${_test_emu_flat_emu}
    ${_test_emu_flat_mzarch}
)
target_compile_definitions(mz_test_core_mz800 PUBLIC
    MZARCH=800
    MZARCH_NAME="mz800"
    MZTVSYS_PAL=50
    MZTVSYS_NTSC=60
    MZTVSYS=MZTVSYS_PAL
    MZTVSYS_NAME="PAL"
    MZTEST_HEADLESS
)
target_include_directories(mz_test_core_mz800 PUBLIC
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_SOURCE_DIR}/src/emulator
    ${CMAKE_SOURCE_DIR}/src/emulator/hw-generic
)

# Headers adresáře z src/**/headers (jako v AddMzEmu.cmake) - viz pozn. vyse
file(GLOB_RECURSE _test_header_dirs LIST_DIRECTORIES true
    "${CMAKE_SOURCE_DIR}/src/*/headers"
)
list(FILTER _test_header_dirs INCLUDE REGEX "/headers$")
foreach(_hd IN LISTS _test_header_dirs)
    if(IS_DIRECTORY ${_hd})
        target_include_directories(mz_test_core_mz800 PUBLIC ${_hd})
    endif()
endforeach()

# Závislosti - core volá GLib funkce přímo, takže jejich headers musí být dostupné.
# mz::platform poskytuje WINDOWS/LINUX defines, které ovlivňují conditional kompilaci
# (např. wd279x.c bez WINDOWS by zapnul FS_LAYER_FATFS s ff.h dependence).
target_link_libraries(mz_test_core_mz800 PUBLIC
    mz::glib mz::json_glib mz::minizip mz::sdl3 mz::platform
)

# ----------------------------------------------------------------------------
# Režim offline sítě karty Unicard pro všechny testy
#
# Síťový kabel karty je ve výchozím INI zapojený ([UNICARD] net_cable = 1);
# testy ale nesmí na internet a jejich běhy musí být deterministické. Vrstva
# sítě hostitele (src/emulator/hw-generic/unicard/unicard_net_host.h) v režimu
# offline nepoužije resolver ani sokety mimo stroj: jména jen z testovací
# tabulky, spojení jen na loopback. Režim zapíná proměnná prostředí
# MZ800EMU_UNICARD_NET=offline; podprocesy (emulátor spuštěný z testu
# v Pythonu) ji dědí. MZ800EMU_UNICARD_NET_RATE=off vypne limity četnosti
# pokusů (token bucket celého procesu): testy otevírají desítky spojení na
# loopback rychle za sebou a jejich výsledek nesmí záviset na tempu běhu.
# Limity samotné ověřuje test unicard_net_policy (injektovaný čas)
# a unicard_net_host (unicard_net_host_set_rate_limit()).
#
# mz_tests_unicard_net_offline() naplánuje na konec zpracování aktuálního
# adresáře (cmake_language(DEFER)) přidání proměnné všem testům, které v něm
# vzniknou: mz_add_test() i přímé add_test(). Volá ji mz_add_test() a ručně
# každý adresář testů, který má jen přímé add_test(). Opakované volání
# v témže adresáři nic nepřidá.
# ----------------------------------------------------------------------------
function(_mz_tests_unicard_net_offline_apply)
    get_property(_tests DIRECTORY PROPERTY TESTS)
    foreach(_t IN LISTS _tests)
        set_property(TEST ${_t} APPEND PROPERTY ENVIRONMENT "MZ800EMU_UNICARD_NET=offline")
        set_property(TEST ${_t} APPEND PROPERTY ENVIRONMENT "MZ800EMU_UNICARD_NET_RATE=off")
    endforeach()
endfunction()

function(mz_tests_unicard_net_offline)
    get_property(_deferred DIRECTORY PROPERTY MZ_UNICARD_NET_OFFLINE_DEFERRED)
    if(NOT _deferred)
        set_property(DIRECTORY PROPERTY MZ_UNICARD_NET_OFFLINE_DEFERRED TRUE)
        cmake_language(DEFER CALL _mz_tests_unicard_net_offline_apply)
    endif()
endfunction()

# ----------------------------------------------------------------------------
# mz_add_test(<name>
#     TYPE <STANDALONE|LIB|EMU|UI>
#     SOURCES <files...>
#     [LIBS <library_targets...>]    # pro STANDALONE/LIB - explicit lib targets
#     [ARGS <test_args>]              # CLI args testovaného programu
#     [LABELS <ctest_labels>]         # CTest labels pro filtrování
# )
#
# Vytvoří test executable + add_test() registraci do CTest.
# Binárka jde do build-tests/, pojmenování test_<name>.
# ----------------------------------------------------------------------------
function(mz_add_test name)
    cmake_parse_arguments(ARG ""
        "TYPE"
        "SOURCES;LIBS;ARGS;LABELS"
        ${ARGN})

    # Všechny testy adresáře v režimu offline sítě karty Unicard (viz výše).
    mz_tests_unicard_net_offline()

    if(NOT ARG_TYPE)
        message(FATAL_ERROR "mz_add_test(${name}): TYPE je povinný (STANDALONE|LIB|EMU|UI)")
    endif()
    if(NOT ARG_SOURCES)
        message(FATAL_ERROR "mz_add_test(${name}): SOURCES jsou povinné")
    endif()

    # Debugger-závislé testy (label "debugger") nelze přeložit bez debugger
    # subsystému: jejich API (watch_cache, sym_db, freeze, dasm_export, ...) je
    # schované za #ifdef MZ800EMU_CFG_DEBUGGER_ENABLED v hlavičkách. Při
    # MZ_NO_DEBUGGER registraci přeskočíme (stejný princip jako MZ_NO_MCP guard
    # v tests/mcp/CMakeLists.txt), takže `make test` prochází i v NO_DEBUGGER
    # buildu - debugger testy se v něm jen vynechají, neběží jako fail.
    if(MZ_NO_DEBUGGER AND ARG_LABELS MATCHES "(^|;)debugger(;|$)")
        message(STATUS "  test ${name}: skipped (MZ_NO_DEBUGGER=ON, debugger-dependent)")
        return()
    endif()

    set(target test_${name})
    set_property(GLOBAL APPEND PROPERTY MZ_TEST_TARGETS ${target})
    # mztest_fatal_ctor.c: konstruktor, který před main() zapne neinteraktivní
    # režim chyb (assert, abort a pád bez dialogu, kód 70 až 72). Překládá se
    # přímo do každého testu (ne z knihovny, odkud by ho linker vynechal)
    # a jméno testu dostává v MZTEST_FATAL_TAG.
    add_executable(${target} ${ARG_SOURCES} ${MZ_TEST_FW_DIR}/mztest_fatal_ctor.c)

    target_compile_definitions(${target} PRIVATE
        MZTEST_HEADLESS
        MZARCH=800
        MZARCH_NAME="mz800"
        MZTEST_FATAL_TAG="${name}"
    )

    # Framework (Unity + mztest) je vždy potřeba
    target_link_libraries(${target} PRIVATE mz_test_framework)

    # Per-typ link sada
    if(ARG_TYPE STREQUAL "STANDALONE")
        # Jen testovaná knihovna - ARG_LIBS musí být explicitní
        if(ARG_LIBS)
            target_link_libraries(${target} PRIVATE ${ARG_LIBS})
        endif()

    elseif(ARG_TYPE STREQUAL "LIB" OR ARG_TYPE STREQUAL "EMU")
        # Knihovní/emu testy potřebují celý emulator core + stuby
        target_link_libraries(${target} PRIVATE
            mz_test_core_mz800
            mz_test_stubs
            mz::libs
            mz::sdl3   # snapshot_screenshot používá SDL_Surface
            mz::glib
            mz::json_glib
            mz::minizip
            mz::platform
            stdc++
        )
        if(ARG_LIBS)
            target_link_libraries(${target} PRIVATE ${ARG_LIBS})
        endif()

    elseif(ARG_TYPE STREQUAL "UI")
        # UI testy: emu core + ImGui + SDL3 + OpenGL (žádné stuby pro UI)
        target_link_libraries(${target} PRIVATE
            mz_test_core_mz800
            mz_test_stubs   # iface_video/audio stuby pořád potřeba
            mz::libs
            mz::sdl3
            mz::glib
            mz::json_glib
            mz::minizip
            mz::opengl
            mz::platform
            stdc++
        )
        if(ARG_LIBS)
            target_link_libraries(${target} PRIVATE ${ARG_LIBS})
        endif()

    else()
        message(FATAL_ERROR "mz_add_test(${name}): neznámý TYPE=${ARG_TYPE}")
    endif()

    # Output do build-tests/
    set_target_properties(${target} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/build-tests
    )

    # CTest registrace
    add_test(NAME ${name}
        COMMAND ${target} ${ARG_ARGS}
        WORKING_DIRECTORY ${CMAKE_BINARY_DIR}/build-tests
    )

    # Na Windows test binárky potřebují toolchain/bin v PATH pro DLL load
    # (SDL3.dll, glib-2.0.dll, libstdc++ atd.). Bereme z CMAKE_C_COMPILER cesty.
    if(WIN32)
        get_filename_component(_cc_dir "${CMAKE_C_COMPILER}" DIRECTORY)
        set_tests_properties(${name} PROPERTIES
            ENVIRONMENT "PATH=${_cc_dir};$ENV{PATH}"
        )
    endif()

    if(ARG_LABELS)
        set_tests_properties(${name} PROPERTIES LABELS "${ARG_LABELS}")
    endif()
endfunction()

# ----------------------------------------------------------------------------
# Sdílení objektů mezi testy
#
# Mnoho testů uvádí v SOURCES tytéž zdroje produktu (src/ui-imgui/uikit/*.cpp,
# overlay_style.cpp, ...), aby je přeložily se skutečným jádrem a vlastními
# stuby. Bez sdílení se každý takový zdroj překládá pro každý test znovu
# (uikit více než 40krát).
#
# mz_tests_share_objects() se volá jednou na konci konfigurace (odloženě
# z tests/CMakeLists.txt). Projde všechny cíle z mz_add_test() a zdroj, který
# se ve dvou a více testech překládá se shodným nastavením, přesune do
# společné knihovny OBJECT (cíl mzts_<otisk>). Testy pak místo zdroje linkují
# její objekt.
#
# Shodné nastavení = shodné vlastnosti cíle COMPILE_DEFINITIONS (bez
# MZTEST_FATAL_TAG), INCLUDE_DIRECTORIES, COMPILE_OPTIONS, LINK_LIBRARIES
# a standard jazyka. Přeložený objekt je tedy stejný, jako by ho test
# přeložil sám; co se liší třeba jen jednou definicí, se nesdílí.
#
# Omezení:
#   - MZTEST_FATAL_TAG smí číst jen mztest_fatal_ctor.c (ten se nesdílí).
#   - Vlastnosti zdrojových souborů (set_source_files_properties) se
#     v tests/ nepoužívají; sdílený objekt by je nepřevzal.
#   - Nastavení na úrovni adresáře (add_compile_definitions, ...) je jen
#     v kořenovém CMakeLists.txt, platí tedy pro testy i sdílené knihovny.
#
# Vypnutí: -DMZ_TEST_SHARE_OBJECTS=OFF (každý test překládá vše sám).
# ----------------------------------------------------------------------------
option(MZ_TEST_SHARE_OBJECTS "Share identical object files between tests" ON)

# Vlastnosti cíle, které určují překlad zdroje (klíč sdílení).
set(_MZ_TEST_SHARE_PROPS
    COMPILE_DEFINITIONS INCLUDE_DIRECTORIES COMPILE_OPTIONS LINK_LIBRARIES
    C_STANDARD C_STANDARD_REQUIRED C_EXTENSIONS
    CXX_STANDARD CXX_STANDARD_REQUIRED CXX_EXTENSIONS)

# _mz_test_share_key(<out_var> <target>)
#
# Vrátí v <out_var> otisk nastavení překladu cíle <target> (viz výše).
function(_mz_test_share_key out_var target)
    set(_key "")
    foreach(_p IN LISTS _MZ_TEST_SHARE_PROPS)
        get_target_property(_v ${target} ${_p})
        if(_p STREQUAL "COMPILE_DEFINITIONS" AND _v)
            list(FILTER _v EXCLUDE REGEX "^MZTEST_FATAL_TAG=")
        endif()
        string(APPEND _key "${_p}=${_v}|")
    endforeach()
    string(SHA1 _hash "${_key}")
    set(${out_var} ${_hash} PARENT_SCOPE)
endfunction()

# mz_tests_share_objects()
#
# Viz popis výše. Volat jednou, až jsou definované všechny testy a nastavené
# jejich vlastnosti (target_compile_definitions po mz_add_test()).
function(mz_tests_share_objects)
    if(NOT MZ_TEST_SHARE_OBJECTS)
        return()
    endif()
    get_property(_targets GLOBAL PROPERTY MZ_TEST_TARGETS)

    # 1. průchod: kolikrát se který zdroj překládá s kterým nastavením
    foreach(_t IN LISTS _targets)
        _mz_test_share_key(_key ${_t})
        set(_key_${_t} ${_key})
        get_target_property(_srcs ${_t} SOURCES)
        get_target_property(_dir ${_t} SOURCE_DIR)
        set(_abs_${_t} "")
        foreach(_s IN LISTS _srcs)
            if(_s MATCHES "^\\$<")
                list(APPEND _abs_${_t} "${_s}")
                continue()
            endif()
            get_filename_component(_a "${_s}" ABSOLUTE BASE_DIR "${_dir}")
            list(APPEND _abs_${_t} "${_a}")
            string(SHA1 _id "${_key}|${_a}")
            if(DEFINED _count_${_id})
                math(EXPR _count_${_id} "${_count_${_id}} + 1")
            else()
                set(_count_${_id} 1)
            endif()
        endforeach()
    endforeach()

    # 2. průchod: opakované zdroje nahradit objektem společné knihovny
    set(_n_libs 0)
    set(_n_saved 0)
    foreach(_t IN LISTS _targets)
        set(_new "")
        foreach(_a IN LISTS _abs_${_t})
            if(_a MATCHES "^\\$<" OR _a MATCHES "/mztest_fatal_ctor\\.c$")
                list(APPEND _new "${_a}")
                continue()
            endif()
            string(SHA1 _id "${_key_${_t}}|${_a}")
            if(_count_${_id} LESS 2)
                list(APPEND _new "${_a}")
                continue()
            endif()
            string(SUBSTRING ${_id} 0 16 _short)
            set(_lib mzts_${_short})
            if(NOT TARGET ${_lib})
                add_library(${_lib} OBJECT "${_a}")
                foreach(_p IN LISTS _MZ_TEST_SHARE_PROPS)
                    get_target_property(_v ${_t} ${_p})
                    if(_p STREQUAL "COMPILE_DEFINITIONS" AND _v)
                        list(FILTER _v EXCLUDE REGEX "^MZTEST_FATAL_TAG=")
                    endif()
                    if(NOT _v MATCHES "-NOTFOUND$")
                        set_property(TARGET ${_lib} PROPERTY ${_p} "${_v}")
                    endif()
                endforeach()
                math(EXPR _n_libs "${_n_libs} + 1")
            else()
                math(EXPR _n_saved "${_n_saved} + 1")
            endif()
            list(APPEND _new "$<TARGET_OBJECTS:${_lib}>")
        endforeach()
        set_property(TARGET ${_t} PROPERTY SOURCES "${_new}")
    endforeach()
    message(STATUS "Tests: ${_n_libs} shared object files, ${_n_saved} compilations saved")
endfunction()
