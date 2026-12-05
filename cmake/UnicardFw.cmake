# cmake/UnicardFw.cmake
#
# Moduly firmwaru karty Unicard (src/emulator/hw-generic/unicard/fw/<id>/).
#
# Každý podadresář fw/ je jeden firmware (devdoc/unicard/firmware-moduly.md).
# Pro každý vznikne volba MZ_UNICARD_FW_<ID> (výchozí ON). Vypnutý modul:
#   - jeho zdroje se nepřekládají (mz_unicard_fw_filter() v mz_glob_sources()),
#   - definice UNICARD_FW_DISABLE_<ID> vyřadí jeho řádek z registru
#     (unicard_fw_registry.c).
# Sestavení s vypnutým modulem tak ověřuje, že na modulu nic mimo registr
# nezávisí (stejně jako by byl adresář smazaný).

file(GLOB _mz_unicard_fw_dirs LIST_DIRECTORIES true
    "${CMAKE_SOURCE_DIR}/src/emulator/hw-generic/unicard/fw/*")
set(MZ_UNICARD_FW_MODULES "")
foreach(_dir IN LISTS _mz_unicard_fw_dirs)
    if(IS_DIRECTORY ${_dir})
        get_filename_component(_mod ${_dir} NAME)
        list(APPEND MZ_UNICARD_FW_MODULES ${_mod})
    endif()
endforeach()

foreach(_mod IN LISTS MZ_UNICARD_FW_MODULES)
    string(TOUPPER ${_mod} _MOD)
    option(MZ_UNICARD_FW_${_MOD} "Unicard: build firmware module fw/${_mod}" ON)
    if(NOT MZ_UNICARD_FW_${_MOD})
        add_compile_definitions(UNICARD_FW_DISABLE_${_MOD})
        message(STATUS "Unicard firmware module fw/${_mod}: disabled")
    endif()
endforeach()

# ----------------------------------------------------------------------------
# mz_unicard_fw_filter(<list_var>)
#
# Odebere ze seznamu zdrojů soubory vypnutých modulů firmwaru.
# ----------------------------------------------------------------------------
function(mz_unicard_fw_filter list_var)
    set(_l ${${list_var}})
    foreach(_mod IN LISTS MZ_UNICARD_FW_MODULES)
        string(TOUPPER ${_mod} _MOD)
        if(NOT MZ_UNICARD_FW_${_MOD})
            list(FILTER _l EXCLUDE REGEX "/hw-generic/unicard/fw/${_mod}/")
        endif()
    endforeach()
    set(${list_var} ${_l} PARENT_SCOPE)
endfunction()
