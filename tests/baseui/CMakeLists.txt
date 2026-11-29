# Testy baseui vrstvy (čisté C části bez GUI).

# Paměť naposledy použitých adresářů dialogu pro výběr souboru
# (kategorie, seznam posledních, pravidla výchozího umístění, INI).
mz_add_test(fchooser_lastdir
    TYPE     EMU
    SOURCES  test_fchooser_lastdir.c
    LABELS   "emu;baseui"
)

# Překlady z adresáře s diakritikou v cestě (S31): skutečné i18n_init()
# a i18n_lang_set() v podprocesu bez LANG a LC_*, s LC_ALL=en_US,
# LANG=cs_CZ.UTF-8 a LC_ALL=C (jen výpis) nad vlastním katalogem .mo.
mz_add_test(i18n-utf8-home
    TYPE     EMU
    SOURCES  test_i18n_utf8_home.c
             ${CMAKE_SOURCE_DIR}/src/i18n.c
    LABELS   "emu;baseui;i18n"
)
