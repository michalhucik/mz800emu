/**
 * @file membrowser_diff_window.h
 * @brief Okno Memory Diff: porovnání dvou zdrojů paměti (A a B) bajt po bajtu.
 *
 * UI nad @ref membrowser_diff_engine a vlastními buffery zdrojů. Rozvržení:
 * dva řádky zdrojů A a B (barevný štítek, region, režim, Take Snapshot,
 * stav, vpravo snímek při pauze; v řádku B navíc Refresh a Export...),
 * pruh souhrnu (Changed: X of Y bytes, P %, rozdíl velikostí, přepínač
 * Only changed rows), výpis řádků po 16 bajtech A | B s jantarově
 * zvýrazněnými rozdílnými bajty a stavový řádek.
 *
 * Zdroj A i B nezávisle:
 *   - Live: aktuální obsah vybraného regionu (čte se každý snímek přes
 *     dbgapi_regions_read()).
 *   - Snapshot: obsah pořízený tlačítkem Take Snapshot (nebo Refresh),
 *     drží se do dalšího snímku, změny regionu nebo režimu; se zapnutou
 *     volbou "Snapshot A/B at pause" se pořídí znovu při každém přechodu
 *     emulace do pauzy.
 *
 * Přepínač Only changed rows (pamatuje se v sekci [MEMORY_DIFF_WINDOW]
 * klíčem only_changed_rows) skryje řádky bez rozdílu; každý souvislý blok
 * skrytých řádků nahradí řádek "N unchanged rows hidden". Seznam
 * zobrazených řádků se sestavuje jen při změně dat nebo přepínače.
 *
 * Výpis je hex pohled paměti: adresy a bajty bez předpony (adresa má 4, 6
 * nebo 8 číslic podle velikosti delšího zdroje). Formát exportu se nemění.
 *
 * Threading: jen UI vlákno. Hrana pauzy se zjišťuje v render funkci.
 *
 * ----------------------------- License -------------------------------------
 *
 * GPL-3.0-or-later.
 *
 * ---------------------------------------------------------------------------
 */

#ifndef MEMBROWSER_DIFF_WINDOW_H
#define MEMBROWSER_DIFF_WINDOW_H

#include "mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include <stdbool.h>
#include <stdint.h>

/** @brief Výchozí šířka okna Memory Diff (logické px; výpis A | B bez vodorovného posuvníku a lišta řádku B v němčině bez přetečení). */
#define MB_DIFF_WIN_W 1040.0f
/** @brief Výchozí výška okna Memory Diff (logické px). */
#define MB_DIFF_WIN_H 560.0f
/** @brief Nejmenší šířka okna (logické px; výpis se pak posouvá vodorovně). */
#define MB_DIFF_WIN_MIN_W 600.0f
/** @brief Nejmenší výška okna (logické px). */
#define MB_DIFF_WIN_MIN_H 320.0f

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Render Memory Diff okna (singleton).
 *
 * Lazy-inicializuje stav při prvním volání. Esc s fokusem v okně (ne pod
 * nabídkou ani dialogem) okno zavře.
 *
 * @param p_open Pointer na bool řídící viditelnost. Křížek nebo Esc ho
 *               nastaví na false.
 *
 * @pre Volat pouze z UI vlákna mezi NewFrame a EndFrame.
 */
void membrowser_diff_window_render ( bool *p_open );

/**
 * @brief Cleanup interních buffer alokací (volat při shutdown).
 *
 * Uvolní všechny buffery zdrojů a seznam zobrazených řádků. Bezpečné volat
 * vícekrát.
 */
void membrowser_diff_window_cleanup ( void );

/**
 * @brief Zaregistruje klíče okna do modulu konfigurace (sekce [MEMORY_DIFF_WINDOW]).
 *
 * Klíč only_changed_rows (bool, výchozí false) = přepínač Only changed rows.
 * Volá membrowser_window_register_persistence_all().
 *
 * @param cmod_void Modul konfigurace (st_CFGMODULE *); NULL = nic.
 * @post Hodnota se po cfgmodule_parse() a cfgmodule_propagate() použije při příštím kreslení okna.
 */
void membrowser_diff_window_register_persistence ( void *cmod_void );

/**
 * @brief [test, prohlídka] Nastaví zdroj do režimu Snapshot s daným obsahem.
 *
 * Pro testy oken a prohlídku oken, které potřebují rozdíly bez běžící
 * emulace. Zdroj si data zkopíruje; region zdroje se nemění.
 *
 * @param side  0 = A, 1 = B.
 * @param data  Obsah (zkopíruje se); NULL = vrátit zdroj do výchozího stavu
 *              (region Logical Z80; A Live, B Snapshot bez snímku).
 * @param size  Délka @p data v bajtech (nejvýš 4 MB, víc se ořízne).
 * @pre UI vlákno.
 */
void membrowser_diff_window_test_set_snapshot ( int side, const uint8_t *data, uint32_t size );

/**
 * @brief [test] Počet položek výpisu (datové řádky a oddělovače) v posledním kresleném snímku.
 * @return Počet položek.
 */
uint32_t membrowser_diff_window_test_view_rows ( void );

/**
 * @brief [test] Kolikrát se od startu sestavil seznam řádků pro Only changed rows.
 * @return Počet sestavení.
 */
uint32_t membrowser_diff_window_test_index_builds ( void );

/**
 * @brief [test] Stav přepínače Only changed rows.
 * @return true = skrývá řádky bez rozdílu.
 */
bool membrowser_diff_window_test_only_changed ( void );

/**
 * @brief [test] Nastaví stav přepínače Only changed rows (jako po načtení konfigurace).
 * @param on Stav.
 */
void membrowser_diff_window_test_set_only_changed ( bool on );

/**
 * @brief [test] Proč je tlačítko Export... zakázané.
 *
 * Stav zdrojů se bere z posledního kresleného snímku okna (zdroje Live
 * se čtou při kreslení).
 *
 * @return Přeložený důvod (text bubliny zakázaného tlačítka); NULL = export
 *         je povolený (obě strany mají data).
 * @pre UI vlákno.
 */
const char *membrowser_diff_window_test_export_blocked ( void );

/**
 * @brief [test] Zapíše export do souboru jako po potvrzení souborového dialogu.
 *
 * @param path Cesta k souboru (UTF-8).
 * @return true = soubor zapsán; false = export není povolený (strana bez dat,
 *         soubor se nevytvoří ani nezmění) nebo soubor nejde otevřít (chyba
 *         je v modálu Export Error).
 * @pre UI vlákno, ImGui kontext existuje (výsledek jde do stavového řádku).
 */
bool membrowser_diff_window_test_export ( const char *path );

#ifdef __cplusplus
}
#endif

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */

#endif /* MEMBROWSER_DIFF_WINDOW_H */
