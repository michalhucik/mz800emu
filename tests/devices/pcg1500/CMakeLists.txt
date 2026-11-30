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
