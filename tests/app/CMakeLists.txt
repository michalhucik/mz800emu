# tests/app/CMakeLists.txt
# Soubory otevírané zvenku (src/app/): plán dávky, zpráva mezi procesy
# a spojení běžících emulátorů. Bez okna a bez emulátoru.

mz_add_test(app-open-files
    TYPE     STANDALONE
    SOURCES  test_open_files.c
             ${CMAKE_SOURCE_DIR}/src/app/open_files.c
             ${CMAKE_SOURCE_DIR}/src/app/instance_link.c
    LIBS     mzlib_sdlapp mz::sdl3 mz::glib mz::platform
    LABELS   "standalone;app"
)

mz_add_test(app-instance-link
    TYPE     STANDALONE
    SOURCES  test_instance_link.c
             ${CMAKE_SOURCE_DIR}/src/app/instance_link.c
    LIBS     mz::sdl3 mz::glib mz::platform
    LABELS   "standalone;app"
)

foreach(_t app-open-files app-instance-link)
    if(TARGET test_${_t})
        target_include_directories(test_${_t} PRIVATE ${CMAKE_SOURCE_DIR}/src)
    endif()
endforeach()
