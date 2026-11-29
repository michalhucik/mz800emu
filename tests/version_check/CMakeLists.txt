# Testy kontroly nových verzí (bez sítě).

# Perioda kontroly při startu: start s oknem a nevyplněnou periodou = týdně
# a poslední kontrola dnešek (první kontrola za týden), běh bez obsluhy ji
# nechá nevyplněnou, vyplněná perioda a den poslední kontroly platí beze změny.
mz_add_test(version_check_period
    TYPE     STANDALONE
    SOURCES  test_version_check_period.c
    LABELS   "standalone;version_check"
)
