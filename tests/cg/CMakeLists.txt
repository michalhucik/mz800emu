# tests/cg/CMakeLists.txt
#
# Standalone testy čistých modulů okna Character Generator: znaky znakového
# generátoru (bod znaku, obraz znaku a archu, rozvržení, příznaky, rozdíl,
# export), editace znaků (množina, plátno, kreslení, transformace, schránka)
# soubory sady znaků (binární data, MZF), mapa textu obrazovky 40 x 25
# a převody pro nástroje MCP (jména voleb, znak jako hex a body, řádky jako text).
# Moduly nezávisí na emulátoru ani na MZARCH, překládají se přímo ze zdrojů
# v src/emulator/debugger/cg/.

mz_add_test(cg_glyph
    TYPE     STANDALONE
    SOURCES  test_cg_glyph.c
             ${CMAKE_SOURCE_DIR}/src/emulator/debugger/cg/cg_glyph.c
    LABELS   "standalone;debugger;cg"
)

mz_add_test(cg_edit
    TYPE     STANDALONE
    SOURCES  test_cg_edit.c
             ${CMAKE_SOURCE_DIR}/src/emulator/debugger/cg/cg_edit.c
             ${CMAKE_SOURCE_DIR}/src/emulator/debugger/cg/cg_glyph.c
    LABELS   "standalone;debugger;cg"
)

mz_add_test(cg_file
    TYPE     STANDALONE
    SOURCES  test_cg_file.c
             ${CMAKE_SOURCE_DIR}/src/emulator/debugger/cg/cg_file.c
             ${CMAKE_SOURCE_DIR}/src/emulator/debugger/cg/cg_edit.c
             ${CMAKE_SOURCE_DIR}/src/emulator/debugger/cg/cg_glyph.c
    LABELS   "standalone;debugger;cg"
)

mz_add_test(cg_screen
    TYPE     STANDALONE
    SOURCES  test_cg_screen.c
             ${CMAKE_SOURCE_DIR}/src/emulator/debugger/cg/cg_screen.c
             ${CMAKE_SOURCE_DIR}/src/emulator/debugger/cg/cg_glyph.c
    LABELS   "standalone;debugger;cg"
)

# Úpravy textu obrazovky v buňkách
mz_add_test(cg_text
    TYPE     STANDALONE
    SOURCES  test_cg_text.c
             ${CMAKE_SOURCE_DIR}/src/emulator/debugger/cg/cg_text.c
             ${CMAKE_SOURCE_DIR}/src/emulator/debugger/cg/cg_screen.c
             ${CMAKE_SOURCE_DIR}/src/emulator/debugger/cg/cg_glyph.c
    LABELS   "standalone;debugger;cg"
)

# Pohledy okna VRAM Viewer (čistý modul nad knihovnou vram_sim a mapou textu)
mz_add_test(vram_view
    TYPE     STANDALONE
    SOURCES  test_vram_view.c
             ${CMAKE_SOURCE_DIR}/src/emulator/debugger/vram_view/vram_view.c
             ${CMAKE_SOURCE_DIR}/src/emulator/debugger/cg/cg_screen.c
             ${CMAKE_SOURCE_DIR}/src/emulator/debugger/cg/cg_glyph.c
             ${CMAKE_SOURCE_DIR}/src/libs/vram_sim/vram_sim.c
             ${CMAKE_SOURCE_DIR}/src/libs/vram_sim/vram_sim_modes.c
             ${CMAKE_SOURCE_DIR}/src/libs/vram_sim/vram_sim_render.c
    LABELS   "standalone;debugger;vram_view"
)

# Obrázek VRAM mimo stroj: soubor JSON, převod z bodů RGBA, export ASM a hex
mz_add_test(vram_pic
    TYPE     STANDALONE
    SOURCES  test_vram_pic.c
             ${CMAKE_SOURCE_DIR}/src/emulator/debugger/vram_view/vram_pic.c
             ${CMAKE_SOURCE_DIR}/src/libs/vram_sim/vram_sim.c
             ${CMAKE_SOURCE_DIR}/src/libs/vram_sim/vram_sim_modes.c
             ${CMAKE_SOURCE_DIR}/src/libs/vram_sim/vram_sim_render.c
    LIBS     mz::glib mz::json_glib
    LABELS   "standalone;debugger;vram_view"
)

# Kreslení do obrázku VRAM v kódech bodů
mz_add_test(vram_draw
    TYPE     STANDALONE
    SOURCES  test_vram_draw.c
             ${CMAKE_SOURCE_DIR}/src/emulator/debugger/vram_view/vram_draw.c
             ${CMAKE_SOURCE_DIR}/src/libs/vram_sim/vram_sim.c
             ${CMAKE_SOURCE_DIR}/src/libs/vram_sim/vram_sim_modes.c
             ${CMAKE_SOURCE_DIR}/src/libs/vram_sim/vram_sim_render.c
    LIBS     mz::glib
    LABELS   "standalone;debugger;vram_view"
)

mz_add_test(cg_query
    TYPE     STANDALONE
    SOURCES  test_cg_query.c
             ${CMAKE_SOURCE_DIR}/src/emulator/debugger/cg/cg_query.c
             ${CMAKE_SOURCE_DIR}/src/emulator/debugger/cg/cg_screen.c
             ${CMAKE_SOURCE_DIR}/src/emulator/debugger/cg/cg_glyph.c
    LABELS   "standalone;debugger;cg"
)

mz_add_test(cg_undo
    TYPE     STANDALONE
    SOURCES  test_cg_undo.c
             ${CMAKE_SOURCE_DIR}/src/emulator/debugger/cg/cg_undo.c
             ${CMAKE_SOURCE_DIR}/src/emulator/debugger/cg/cg_edit.c
             ${CMAKE_SOURCE_DIR}/src/emulator/debugger/cg/cg_glyph.c
    LABELS   "standalone;debugger;cg"
)
