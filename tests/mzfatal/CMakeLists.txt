# tests/mzfatal/CMakeLists.txt
#
# Testy neinteraktivního režimu chyb (src/libs/mzfatal, src/fatal_mode.c).
#
# mzfatal_helper je pomocná binárka, která v zapnutém režimu vyvolá zadanou
# chybu. Na Windows je to GUI aplikace (WIN32_EXECUTABLE) jako emulátor
# a testy UI: právě u nich CRT hlásí assert dialogem, pokud režim nezabere.
# Každý test ji spouští jako podproces přes run_mzfatal_case.cmake
# (limit podprocesu 15 s, limit testu 20 s), takže případný dialog test
# neuvězní.
#
# mzfatal_emu_*: totéž s binárkou emulátoru a zkouškou
# MZ800EMU_FATAL_SELFTEST (činná jen v zapnutém režimu, chybu vyvolá hned
# na začátku main(), tedy dřív, než vznikne okno).
#
# mzfatal-ctor: test z mz_add_test() bez jakéhokoli volání má režim zapnutý.

# Testy tohoto adresáře v režimu offline sítě karty Unicard (i přímé
# add_test(), cmake/AddMzTest.cmake mz_tests_unicard_net_offline()).
mz_tests_unicard_net_offline()

add_executable(mzfatal_helper mzfatal_helper.cpp)
target_link_libraries(mzfatal_helper PRIVATE mzlib_imgui mzlib_mzfatal)
set_target_properties(mzfatal_helper PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/build-tests
    WIN32_EXECUTABLE TRUE
)

# mz_add_mzfatal_run(<jméno> <binárka> <parametry> <proměnné> <kód> <regex> [LOG_ARG|LOG_ENV])
#
# Zaregistruje test, který spustí <binárka> <parametry> (oddělené |)
# s proměnnými prostředí <proměnné> (NAME=VALUE oddělené |) a čeká návratový
# kód <kód> a stderr odpovídající <regex>. LOG_ARG předá soubor se záznamy
# jako poslední parametr, LOG_ENV v proměnné MZ800EMU_FATAL_LOG; soubor pak
# musí obsahovat totéž.
function(mz_add_mzfatal_run name exe args envs code regex)
    set(_log "")
    set(_log_as_arg 0)
    if("LOG_ARG" IN_LIST ARGN)
        set(_log "${CMAKE_BINARY_DIR}/build-tests/${name}.log")
        set(_log_as_arg 1)
    elseif("LOG_ENV" IN_LIST ARGN)
        set(_log "${CMAKE_BINARY_DIR}/build-tests/${name}.log")
    endif()
    add_test(NAME ${name}
        COMMAND ${CMAKE_COMMAND}
            -DHELPER=${exe}
            "-DCASE_ARGS=${args}"
            "-DENV_SET=${envs}"
            -DEXPECT_CODE=${code}
            "-DEXPECT_RE=${regex}"
            -DLOG=${_log}
            -DLOG_AS_ARG=${_log_as_arg}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/run_mzfatal_case.cmake
        WORKING_DIRECTORY ${CMAKE_BINARY_DIR}/build-tests
    )
    set_tests_properties(${name} PROPERTIES LABELS "mzfatal" TIMEOUT 20)
    if(WIN32)
        get_filename_component(_cc_dir "${CMAKE_C_COMPILER}" DIRECTORY)
        set_tests_properties(${name} PROPERTIES ENVIRONMENT "PATH=${_cc_dir};$ENV{PATH}")
    endif()
endfunction()

set(_helper $<TARGET_FILE:mzfatal_helper>)
mz_add_mzfatal_run(mzfatal_crt_assert ${_helper} crt-assert "" 71
    "MZFATAL kind=abort program=mzfatal_helper pid=[0-9]+")
mz_add_mzfatal_run(mzfatal_im_assert  ${_helper} im-assert  "" 70
    "MZFATAL kind=assert program=mzfatal_helper pid=[0-9]+ file=.*mzfatal_helper.cpp line=[0-9]+ expr=helper_im_assert_marker"
    LOG_ARG)
mz_add_mzfatal_run(mzfatal_crash      ${_helper} crash      "" 72
    "MZFATAL kind=crash program=mzfatal_helper pid=[0-9]+ code=0x[0-9a-f]+ addr=0x[0-9a-f]+"
    LOG_ARG)
mz_add_mzfatal_run(mzfatal_abort      ${_helper} abort      "" 71
    "MZFATAL kind=abort program=mzfatal_helper pid=[0-9]+"
    LOG_ARG)
mz_add_mzfatal_run(mzfatal_message    ${_helper} message    "" 0
    "MZFATAL kind=message program=mzfatal_helper pid=[0-9]+ level=error text=first line.nsecond line"
    LOG_ARG)
mz_add_mzfatal_run(mzfatal_report_off ${_helper} report-off "" 0
    "MZFATAL kind=assert program=. pid=[0-9]+ file=helper.cpp line=1 expr=report-off")

# Emulátor: režim zapnutý volbou --headless i proměnnou prostředí.
if(MZ_BUILD_MZ800)
    set(_emu $<TARGET_FILE:mz800emu>)
    mz_add_mzfatal_run(mzfatal_emu_assert ${_emu} --headless "MZ800EMU_FATAL_SELFTEST=assert" 70
        "MZFATAL kind=assert program=mz800emu pid=[0-9]+ file=.*fatal_mode.c line=[0-9]+ expr=MZ800EMU_FATAL_SELFTEST=assert"
        LOG_ENV)
    mz_add_mzfatal_run(mzfatal_emu_abort ${_emu} "" "MZ800EMU_NONINTERACTIVE=1|MZ800EMU_FATAL_SELFTEST=abort" 71
        "MZFATAL kind=abort program=mz800emu pid=[0-9]+"
        LOG_ENV)
    mz_add_mzfatal_run(mzfatal_emu_crash ${_emu} --headless "MZ800EMU_FATAL_SELFTEST=crash" 72
        "MZFATAL kind=crash program=mz800emu pid=[0-9]+ code=0x[0-9a-f]+ addr=0x[0-9a-f]+"
        LOG_ENV)
    # g_error(): GLib hlášení vypíše a volá abort().
    mz_add_mzfatal_run(mzfatal_emu_glib ${_emu} --headless "MZ800EMU_FATAL_SELFTEST=glib" 71
        "MZFATAL kind=abort program=mz800emu pid=[0-9]+"
        LOG_ENV)
    # Bez zapnutého režimu se zkouška neprovede (--version skončí kódem 0 dřív, než vznikne okno).
    mz_add_mzfatal_run(mzfatal_emu_selftest_needs_mode ${_emu} --version "MZ800EMU_FATAL_SELFTEST=crash" 0 "")
endif()

mz_add_test(mzfatal-ctor
    TYPE     STANDALONE
    SOURCES  test_mzfatal_ctor.c
    LABELS   "standalone;mzfatal"
)
