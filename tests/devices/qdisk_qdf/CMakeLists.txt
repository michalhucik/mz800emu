# tests/devices/qdisk_qdf/CMakeLists.txt
#
# Standalone test převodu obrazu Quick Disku QDF na proud MZQ a CRC-16/ARC
# (src/emulator/hw-generic/qdisk/qdisk_qdf.c). Modul je čisté C bez
# globálů a bez závislosti na emulátoru.

mz_add_test(qdisk_qdf
    TYPE     STANDALONE
    SOURCES  test_qdisk_qdf.c
             ${CMAKE_SOURCE_DIR}/src/emulator/hw-generic/qdisk/qdisk_qdf.c
    LABELS   "standalone;devices;qdisk"
)
