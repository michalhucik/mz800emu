# tests/tools/CMakeLists.txt
#
# Testy pomocných skriptů z docs/tools/. Samotné testy nesmí ležet v docs/
# (docs/ jde celý do `make dist`), proto jsou tady; testovaný skript se
# importuje z docs/tools/ přes sys.path relativně k umístění testu.
#
# videorec_export_py - unit testy čistých funkcí exportu videa
#   (docs/tools/videorec_export.py) + end-to-end testy, které se bez ffmpeg
#   přeskočí (unittest skip, test i tak projde); včetně --clock crystal
#   (zdroj taktu, zlomek snímkové frekvence, přečasování zvuku, výška tónu
#   syntetického AVI). Export skutečného záznamu z emulátoru s krystalem
#   ověřuje mcp_videorec_export_crystal (tests/mcp). Bez interpretu Python3 se
#   test nezaregistruje (jen hláška při configure), nikdy neselže.
#   PYTHONDONTWRITEBYTECODE=1 (a sys.dont_write_bytecode v testu) brání
#   vzniku docs/tools/__pycache__.
#
# coverage_to_lcov_py - převodník exportu pokrytí kódu do lcov
#   (docs/tools/coverage_to_lcov.py): listingy sjasmplus a pasmo (skutečný
#   výstup assemblerů jako fixture), úroveň branch i detail, --offset,
#   pseudo soubor bez listingu, chybové vstupy. Bez assemblerů a lcov.
#
# check_dist_py - kontrola distribuce tools/check_dist.sh (katalogy gettext
#   podle domény, ne podle jména binárky; LICENSE; binárky) nad dočasnými
#   stromy a seznamy I18N_DOMAINS / I18N_LANGS v Makefile proti katalogům
#   v src/locale. Bez bash (bash z System32 se nepoužije) vrací 77 (SKIP).

# macos_app_py - čisté funkce stavby aplikací pro macOS (tools/macos_app.py):
#   verze z cfgmain.h, obrázek PNG z ikony ICO, obsah Info.plist a shoda typů
#   souborů s open_files_kind() v src/app/open_files.c. Nástroje macOS
#   nevolá, běží na všech systémech.

# collect_licenses_py - sběr licencí přibalených DLL pro balík Windows
#   (tools/collect-licenses.sh) nad dočasným stromem s náhradním pacmanem:
#   podsložky licencí, knihovna bez balíku, balík bez licencí, úklid starých
#   licencí. Bez bash vrací 77 (SKIP).

# package_licenses_py - licence vloženého kódu a soupis licenses/README.txt
#   (tools/package_licenses.py) nad dočasnou kopií ui_resources: licence
#   částí, text MPL jen s certifikáty, písmo bez zapsané licence je chyba,
#   cesty v soupisu existují.

# Testy tohoto adresáře v režimu offline sítě karty Unicard (i přímé
# add_test(), cmake/AddMzTest.cmake mz_tests_unicard_net_offline()).
mz_tests_unicard_net_offline()

find_package(Python3 COMPONENTS Interpreter)
if(Python3_FOUND)
    add_test(
        NAME    videorec_export_py
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_videorec_export.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(videorec_export_py PROPERTIES
        LABELS      "tools;videorec;python"
        TIMEOUT     300
        ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1"
    )
    message(STATUS "  tests/tools: registered videorec_export_py "
                   "(Python ${Python3_VERSION})")
    add_test(
        NAME    coverage_to_lcov_py
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_coverage_to_lcov.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(coverage_to_lcov_py PROPERTIES
        LABELS      "tools;coverage;python"
        TIMEOUT     120
        ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1"
    )
    add_test(
        NAME    check_dist_py
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_check_dist.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(check_dist_py PROPERTIES
        LABELS           "tools;dist;python"
        TIMEOUT          120
        SKIP_RETURN_CODE 77
    )
    add_test(
        NAME    collect_licenses_py
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_collect_licenses.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(collect_licenses_py PROPERTIES
        LABELS           "tools;dist;python"
        TIMEOUT          120
        SKIP_RETURN_CODE 77
        ENVIRONMENT      "PYTHONDONTWRITEBYTECODE=1"
    )
    add_test(
        NAME    package_licenses_py
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_package_licenses.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(package_licenses_py PROPERTIES
        LABELS      "tools;dist;python"
        TIMEOUT     120
        ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1"
    )
    add_test(
        NAME    macos_app_py
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_macos_app.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(macos_app_py PROPERTIES
        LABELS      "tools;dist;python"
        TIMEOUT     120
        ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1"
    )
else()
    message(STATUS "  tests/tools: videorec_export_py, coverage_to_lcov_py, check_dist_py, collect_licenses_py, package_licenses_py and macos_app_py "
                   "SKIPPED (Python3 interpreter not found)")
endif()

# Label "full" pro testy tohoto adresáře ze seznamu MZ_FULL_TESTS
# (tests/CMakeLists.txt); bez Pythonu se tu nic neregistruje a funkce nic nedělá.
mz_mark_full_tests()
