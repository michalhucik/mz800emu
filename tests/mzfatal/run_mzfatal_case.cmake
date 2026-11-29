# tests/mzfatal/run_mzfatal_case.cmake
#
# Spustí binárku jako podproces s časovým limitem a zkontroluje návratový
# kód, stderr a volitelně obsah souboru se záznamy. Podproces je nutný:
# testované chyby (assert, abort, pád) proces ukončují.
#
# Parametry (-D):
#   HELPER       cesta k binárce
#   CASE_ARGS    parametry binárky oddělené znakem | (volitelné)
#   EXPECT_CODE  očekávaný návratový kód
#   EXPECT_RE    regulární výraz, který musí být ve stderr (volitelný)
#   LOG          soubor se záznamy; před během se smaže, předá se binárce
#                jako poslední parametr (LOG_AS_ARG=1) nebo v proměnné
#                prostředí MZ800EMU_FATAL_LOG, a po běhu musí obsahovat
#                EXPECT_RE (volitelný)
#   LOG_AS_ARG   1 = LOG předat jako poslední parametr
#   ENV_SET      proměnné prostředí NAME=VALUE oddělené znakem | (volitelné)
#   RUN_TIMEOUT  limit podprocesu v sekundách (výchozí 15)

if(NOT DEFINED RUN_TIMEOUT)
    set(RUN_TIMEOUT 15)
endif()

set(_args "")
if(DEFINED CASE_ARGS AND NOT CASE_ARGS STREQUAL "")
    string(REPLACE "|" ";" _args "${CASE_ARGS}")
endif()

if(DEFINED ENV_SET AND NOT ENV_SET STREQUAL "")
    string(REPLACE "|" ";" _envs "${ENV_SET}")
    foreach(_e IN LISTS _envs)
        string(FIND "${_e}" "=" _pos)
        string(SUBSTRING "${_e}" 0 ${_pos} _ename)
        math(EXPR _pos "${_pos} + 1")
        string(SUBSTRING "${_e}" ${_pos} -1 _eval)
        set(ENV{${_ename}} "${_eval}")
    endforeach()
endif()

if(DEFINED LOG AND NOT LOG STREQUAL "")
    file(REMOVE "${LOG}")
    if(LOG_AS_ARG)
        list(APPEND _args "${LOG}")
    else()
        set(ENV{MZ800EMU_FATAL_LOG} "${LOG}")
    endif()
endif()

execute_process(
    COMMAND "${HELPER}" ${_args}
    TIMEOUT ${RUN_TIMEOUT}
    RESULT_VARIABLE _rc
    OUTPUT_VARIABLE _out
    ERROR_VARIABLE  _err
)

message(STATUS "exit code: ${_rc}")
message(STATUS "stderr: ${_err}")

if(NOT "${_rc}" STREQUAL "${EXPECT_CODE}")
    message(FATAL_ERROR "exit code ${_rc}, expected ${EXPECT_CODE}")
endif()

if(DEFINED EXPECT_RE AND NOT EXPECT_RE STREQUAL "")
    if(NOT _err MATCHES "${EXPECT_RE}")
        message(FATAL_ERROR "stderr does not match '${EXPECT_RE}'")
    endif()
    if(DEFINED LOG AND NOT LOG STREQUAL "")
        if(NOT EXISTS "${LOG}")
            message(FATAL_ERROR "log file '${LOG}' was not created")
        endif()
        file(READ "${LOG}" _log)
        message(STATUS "log: ${_log}")
        if(NOT _log MATCHES "${EXPECT_RE}")
            message(FATAL_ERROR "log file does not match '${EXPECT_RE}'")
        endif()
    endif()
endif()
