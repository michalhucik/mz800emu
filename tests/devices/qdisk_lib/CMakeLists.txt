# tests/devices/qdisk_lib/CMakeLists.txt
#
# Části emulátoru, které skládají nebo čtou obraz Quick Disku mimo emulaci SIO
# (zavaděč karty Unicard, jméno zavaděče). Testy zachycují chování před
# náhradou knihovnou src/libs/qd/ a platí i po ní.

mz_add_test(qdisk_lib
    TYPE     EMU
    SOURCES  test_qdisk_lib.c
    LABELS   "emu;devices;qdisk"
)
