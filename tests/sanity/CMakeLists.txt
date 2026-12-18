mz_add_test(sanity
    TYPE     EMU
    SOURCES  test_sanity.c
    LABELS   "emu;sanity"
)

# Zámek poměru stran hlavního okna (window-resize): předání rozhraní videa při
# startu (před startovní velikostí okna), z menu a při propagaci (MCP).
mz_add_test(display-aspect-lock
    TYPE     EMU
    SOURCES  test_display_aspect_lock.c
    LABELS   "emu;sanity"
)
