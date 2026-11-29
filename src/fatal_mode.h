/**
 * @file   fatal_mode.h
 * @brief  Zapnutí neinteraktivního režimu chyb v emulátoru (nad knihovnou mzfatal).
 *
 * Emulátor spuštěný skriptem, testem nebo agentem nesmí po chybě zůstat
 * viset na dialogu. Režim zapíná:
 *  - proměnná prostředí MZ800EMU_NONINTERACTIVE (neprázdná a jiná než "0"),
 *  - volba --headless (i --mcp-pipe, která ji vkládá),
 *  - režim prohlídky oken (větev ui-tour; volá fatal_mode_enable(true)).
 *
 * V zapnutém režimu (viz libs/mzfatal/mzfatal.h): assert, abort() a pád
 * zapíší řádek "MZFATAL ..." na stderr a proces skončí kódem 70, 71 nebo
 * 72; modální hlášky emulátoru (okno zpráv) se nezobrazují, jejich text
 * jde do záznamu kind=message a běh pokračuje.
 *
 * Soubor se záznamy: cesta z MZ800EMU_FATAL_LOG; bez ní při zapnutí
 * proměnnou MZ800EMU_NONINTERACTIVE soubor FATAL_MODE_DEFAULT_LOG
 * v pracovním adresáři procesu; při zapnutí jen volbou --headless nebo
 * prohlídkou žádný soubor (jen stderr), aby běh nezakládal soubory tam,
 * kde o ně nikdo nežádal.
 *
 * Bez zapnutí se chování emulátoru nemění.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 */

#ifndef FATAL_MODE_H
#define FATAL_MODE_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Proměnná prostředí, která režim zapíná (neprázdná a jiná než "0"). */
#define FATAL_MODE_ENV_ENABLE "MZ800EMU_NONINTERACTIVE"
/** @brief Proměnná prostředí s cestou souboru se záznamy. */
#define FATAL_MODE_ENV_LOG "MZ800EMU_FATAL_LOG"
/**
 * @brief Proměnná prostředí pro zkoušku režimu: "assert", "abort", "crash" nebo "glib".
 *
 * Činná jen v zapnutém režimu; emulátor hned po zapnutí vyvolá zadanou
 * chybu (skončí kódem 70, 71, 72, u "glib" 71). Slouží testům a skriptům.
 */
#define FATAL_MODE_ENV_SELFTEST "MZ800EMU_FATAL_SELFTEST"
/** @brief Výchozí soubor se záznamy (v pracovním adresáři procesu). */
#define FATAL_MODE_DEFAULT_LOG "mz800emu-fatal.log"

/**
 * @brief Zapne neinteraktivní režim chyb, pokud je vyžádán.
 *
 * @param force true = zapnout bez ohledu na proměnnou prostředí (--headless, prohlídka).
 * @return true = režim je po volání zapnutý.
 * @post Zapnutý režim: mzfatal_is_enabled(), hlášky emulátoru se přebírají
 *       do záznamu. Je-li navíc nastavena FATAL_MODE_ENV_SELFTEST, funkce
 *       se nevrátí (proces skončí zkoušenou chybou).
 * @note Volat co nejdřív v main(), z hlavního vlákna; opakované volání je bezpečné.
 */
bool fatal_mode_enable(bool force);

#ifdef __cplusplus
}
#endif

#endif /* FATAL_MODE_H */
