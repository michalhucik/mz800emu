/**
 * @file mztest_tmpdir.h
 * @brief Dočasné adresáře a soubory testů v TEMP s úklidem podle výsledku běhu.
 *
 * Test si dočasný adresář založí přes mztest_tmpdir_make() (nebo cestu
 * souboru, který sám zapíše přímo do g_get_tmp_dir(), zaregistruje přes
 * mztest_tmp_register()) a na konci main() zavolá mztest_tmpdir_finish()
 * s počtem selhání (typicky výsledkem UNITY_END()). Po úspěšném běhu se
 * všechny zaregistrované cesty smažou (adresáře rekurzivně); po selhání
 * zůstanou k rozboru a jejich cesty se vypíšou na stderr.
 *
 * Registr je globální pro proces a není chráněný zámkem: funkce volat jen
 * z hlavního vlákna testu.
 *
 * Licence: GPLv3
 */

#ifndef MZTEST_TMPDIR_H
#define MZTEST_TMPDIR_H

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Založí dočasný adresář v TEMP a zaregistruje ho k úklidu.
 *
 * @param tmpl Šablona jména pro g_dir_make_tmp() (např. "replay_rw_XXXXXX").
 * @return Cesta adresáře (vlastní ji registr; volající ji neuvolňuje a smí ji
 *         používat do mztest_tmpdir_finish()), nebo NULL, když adresář nejde
 *         založit (chyba se vypíše na stderr).
 * @post Při úspěchu je cesta v registru a mztest_tmpdir_finish() ji uklidí.
 */
const char *mztest_tmpdir_make(const char *tmpl);

/**
 * @brief Vrátí společný dočasný adresář procesu testu; při prvním volání ho založí.
 *
 * Náhrada g_get_tmp_dir() pro testy, které skládají jména souborů samy
 * (např. "mztest_cmt_edit_<náhodné číslo>.tmz"): soubory pak leží v jednom
 * adresáři, který mztest_tmpdir_finish() uklidí najednou.
 *
 * @param tmpl Šablona jména pro g_dir_make_tmp(); použije se jen při prvním volání.
 * @return Cesta adresáře (vlastní ji registr, platí do mztest_tmpdir_finish()),
 *         nebo g_get_tmp_dir(), když adresář nejde založit (chyba se vypíše).
 * @post Po mztest_tmpdir_finish() další volání založí nový adresář.
 */
const char *mztest_tmpdir_shared(const char *tmpl);

/**
 * @brief Zaregistruje k úklidu cestu, kterou test vytvořil sám (soubor nebo adresář).
 *
 * Pro soubory, které test zapisuje přímo do g_get_tmp_dir() pod pevným nebo
 * náhodným jménem. Neexistující cesta při úklidu nevadí.
 *
 * @param path Cesta (zkopíruje se; NULL se ignoruje).
 */
void mztest_tmp_register(const char *path);

/**
 * @brief Uklidí zaregistrované cesty podle výsledku běhu.
 *
 * @param failures Počet selhání běhu (0 = úspěch).
 * @return Hodnota @p failures (pro `return mztest_tmpdir_finish(UNITY_END());`).
 * @post Při @p failures == 0 jsou zaregistrované cesty smazané (cesta, kterou
 *       smazat nejde, se vypíše jako varování a test kvůli ní neselže); jinak
 *       zůstanou a vypíšou se jako "kept for analysis". Registr je prázdný.
 */
int mztest_tmpdir_finish(int failures);

#ifdef __cplusplus
}
#endif

#endif /* MZTEST_TMPDIR_H */
