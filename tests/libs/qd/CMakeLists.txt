# Test knihovny qd (Quick Disk: jádro, rozbor stopy, zapisovač, MZQ).
# LIB (ne STANDALONE): generic_driver v emulátoru volá baseui_tools_* a rámec
# mztest potřebuje jádro emulátoru, stejně jako test mzf.
# Data obrazů skládá test sám; obrazy z atlasu se v testu nepoužívají.
mz_add_test(qd
    TYPE     LIB
    SOURCES  test_qd.c
    LABELS   "lib;libs"
)
