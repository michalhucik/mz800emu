# tests/devices/pcg1500/CMakeLists.txt
#
# Standalone test čistého modulu dekódování PCG MZ-1500 pro prohlížeč
# (index bodu, barvy přes paletu, rozvržení archu, příznaky znaků). Modul
# nezávisí na emulátoru ani na MZARCH, překládá se přímo ze zdroje
# v src/emulator/mzarch/mz1500/gdg/.

mz_add_test(pcg1500_view
    TYPE     STANDALONE
    SOURCES  test_pcg1500_view.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_view.c
    LABELS   "standalone;mz1500;pcg"
)

# Sprity (obdélníky kódů PCG), sejmutí z obrazovky a z archu, obraz a textový export.
mz_add_test(pcg1500_sprite
    TYPE     STANDALONE
    SOURCES  test_pcg1500_sprite.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_sprite.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_view.c
    LABELS   "standalone;mz1500;pcg"
)

# Soubor projektu okna PCG Editor (JSON): zápis, čtení, meze a chyby.
mz_add_test(pcg1500_project
    TYPE     STANDALONE
    SOURCES  test_pcg1500_project.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_project.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_sprite.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_view.c
    LIBS     mz::glib mz::json_glib
    LABELS   "standalone;mz1500;pcg"
)

# Editace znaků: množina kódů, plátno, kreslení, transformace, schránka.
mz_add_test(pcg1500_edit
    TYPE     STANDALONE
    SOURCES  test_pcg1500_edit.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_edit.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_view.c
    LABELS   "standalone;mz1500;pcg"
)

# Zásobník změn znaků pro undo a redo editoru (jediný modul editoru, který alokuje).
mz_add_test(pcg1500_undo
    TYPE     STANDALONE
    SOURCES  test_pcg1500_undo.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_undo.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_edit.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_view.c
    LABELS   "standalone;mz1500;pcg"
)

# Soubory sady znaků (BIN po rovinách a po znacích, načtení PNG archu) pro okno PCG Editor.
mz_add_test(pcg1500_file
    TYPE     STANDALONE
    SOURCES  test_pcg1500_file.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_file.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_edit.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_view.c
    LABELS   "standalone;mz1500;pcg"
)

# Mapa obrazovky 40 x 25 (skládání textu a PCG, údaje o buňce) pro okno PCG Editor.
mz_add_test(pcg1500_screen
    TYPE     STANDALONE
    SOURCES  test_pcg1500_screen.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_screen.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_view.c
    LABELS   "standalone;mz1500;pcg"
)

# Dotazy nad kopií stavu PCG pro nástroje MCP (volby, arch s rozsahem kódů, texty mapy a znaků, obraz mapy).
mz_add_test(pcg1500_query
    TYPE     STANDALONE
    SOURCES  test_pcg1500_query.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_query.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_view.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_screen.c
    LABELS   "standalone;mz1500;pcg"
)
