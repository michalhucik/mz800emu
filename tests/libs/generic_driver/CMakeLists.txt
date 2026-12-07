mz_add_test(generic_driver
    TYPE     LIB
    SOURCES  test_generic_driver.c
    LABELS   "lib;libs"
)

# Bezpečné uložení existujícího obrazu (generic_driver_save_memory_safe(),
# rc-save E2a): obnovovací kopie, přepis bez zkrácení, vložená chyba v každé
# fázi, opakování, pevný odkaz, soubor jen pro čtení, čas synchronizace.
mz_add_test(generic_driver_safe_save
    TYPE     LIB
    SOURCES  test_generic_driver_safe_save.c
    LABELS   "lib;libs"
)
