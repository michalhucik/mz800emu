# tests/buildinfo/CMakeLists.txt
#
# Testy informací o buildu:
#
# build_revision_gen - generátor tools/generate_build_revision_git.sh ve
#   scénářích bez gitu, bez remotů, s nas1 remotem, s řetězem lokálních
#   klonů, s GitHub upstreamem (revize 250 + počet commitů) a s escapováním
#   jména větve. Bez bash nebo git vrací 77 (SKIP). Scénáře jsou nezávislé,
#   proto se registrují jako pět testů build_revision_gen_<skupina>
#   (volba --scenarios), které při paralelním ctest běží souběžně; jeden
#   test se všemi scénáři trval sériově 71 s a pod zátěží až 123 s a byl
#   nejdelším testem celé sady. Skupiny ale sdílí RESOURCE_LOCK
#   msys_bash_git: běží po jedné (souběžně s ostatními testy). Pět skupin
#   naráz spouštělo souběžně stovky procesů bash a git MSYS2, které se
#   vzájemně brzdí; v jednom běhu `make test` (2026-10-28) skupina chains
#   překročila limit 300 s a v remotes jeden běh generátoru 120 s.
#
# version_cli - volba --version všech postavených binárek (exit 0, verze,
#   platforma, shoda s vygenerovaným build_revision.c). Cesty binárek
#   předává generator expression $<TARGET_FILE:...>, takže test nepotřebuje
#   kopii binárek v kořeni repozitáře.
#
# Bez interpretu Python3 se testy nezaregistrují (jen hláška při configure).

# Testy tohoto adresáře v režimu offline sítě karty Unicard (i přímé
# add_test(), cmake/AddMzTest.cmake mz_tests_unicard_net_offline()).
mz_tests_unicard_net_offline()

find_package(Python3 COMPONENTS Interpreter)
if(Python3_FOUND)
    # Skupina scénářů: jméno a čísla (viz docstring testu).
    set(_mz_brgen_groups
        "basic=1,2,3,4"
        "remotes=5"
        "chains=6"
        "github=7"
        "misc=8,9,10")
    foreach(_g IN LISTS _mz_brgen_groups)
        string(REPLACE "=" ";" _gl "${_g}")
        list(GET _gl 0 _gname)
        list(GET _gl 1 _gnums)
        add_test(
            NAME    build_revision_gen_${_gname}
            COMMAND ${Python3_EXECUTABLE}
                    ${CMAKE_CURRENT_SOURCE_DIR}/test_build_revision_gen.py
                    --scenarios ${_gnums}
            WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
        )
        set_tests_properties(build_revision_gen_${_gname} PROPERTIES
            LABELS           "tools;buildinfo;python"
            TIMEOUT          300
            SKIP_RETURN_CODE 77
            RESOURCE_LOCK    msys_bash_git
        )
    endforeach()

    set(_mz_version_exes "")
    if(MZ_BUILD_MZ800)
        list(APPEND _mz_version_exes "mz800emu=$<TARGET_FILE:mz800emu>")
    endif()
    if(MZ_BUILD_MZ700_PAL)
        list(APPEND _mz_version_exes "mz700emu-pal=$<TARGET_FILE:mz700emu-pal>")
    endif()
    if(MZ_BUILD_MZ700_NTSC)
        list(APPEND _mz_version_exes "mz700emu-ntsc=$<TARGET_FILE:mz700emu-ntsc>")
    endif()
    if(MZ_BUILD_MZ1500)
        list(APPEND _mz_version_exes "mz1500emu=$<TARGET_FILE:mz1500emu>")
    endif()

    if(_mz_version_exes)
        add_test(
            NAME    version_cli
            COMMAND ${Python3_EXECUTABLE}
                    ${CMAKE_CURRENT_SOURCE_DIR}/test_version_cli.py
                    ${_mz_version_exes}
            WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
        )
        set_tests_properties(version_cli PROPERTIES
            LABELS  "e2e;buildinfo;python"
            TIMEOUT 180
        )
    endif()
    message(STATUS "  tests/buildinfo: registered build_revision_gen_*, version_cli "
                   "(Python ${Python3_VERSION})")
else()
    message(STATUS "  tests/buildinfo: SKIPPED (Python3 interpreter not found)")
endif()

# Label "full" pro testy tohoto adresáře ze seznamu MZ_FULL_TESTS
# (tests/CMakeLists.txt); bez Pythonu se tu nic neregistruje a funkce nic nedělá.
mz_mark_full_tests()
