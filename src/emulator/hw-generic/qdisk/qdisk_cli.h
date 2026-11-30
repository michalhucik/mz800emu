/**
 * @file qdisk_cli.h
 * @brief CLI volby Quick Disku: --qd, --qd-readonly.
 *
 * - `--qd <soubor|adresář>` vloží při startu médium do Quick Disku:
 *   soubor (obraz .mzq nebo .qdf; formát se pozná podle hlavičky jako
 *   z menu) přepne mechaniku na MZ-1F11 s obrazem (typ IMAGE), adresář
 *   na virtuální Quick Disk nad adresářem se soubory MZF (typ VIRTUAL).
 *   Vložení jde stejnou cestou jako z menu (qdisk_mount_path()): cesta
 *   a typ mechaniky se zapíší do INI (`mz1f11_std_filepath`, resp.
 *   `mz1f11_virtual_filepath`, a `mz1f11_type`), pokud se INI při konci
 *   ukládá (`--no-save-ini` zápis vypne) - stejně jako `--fdd`. Médium
 *   z INI nahradí; mechanika na zavaděči Unicard (výchozí stav
 *   s připojeným Unicardem) se pro tento běh přepne na MZ-1F11 nebo na
 *   virtuální QD (jako MCP `emu_media_insert` slot `qd`), Unicard sám
 *   zůstane připojený.
 * - `--qd-readonly` chrání Quick Disk proti zápisu jen pro tento běh
 *   (do INI se nezapíše); platí pro médium z CLI i z INI a pro média
 *   vložená do mechaniky později. Obraz .qdf je chráněný vždy.
 *
 * Průběh: main() volá qdisk_cli_validate() před inicializací emulátoru
 * (cesta zadaná nejvýš jednou, existuje jako soubor nebo adresář; chyba =
 * konec jako u `--fdd`). Médium vloží emu vlákno v mzarch_main() po resetu
 * přes qdisk_cli_apply(); obraz, který nejde otevřít (např. vadné QDF),
 * je chyba ohlášená žádostí o konec (automation_request_exit(), kód 3
 * v `--headless`, v okně pauza se zprávou) - stejně jako u `--fdd`.
 *
 * Výpisy pro uživatele jsou anglicky (jádro emulátoru bez lokalizace).
 */

#ifndef QDISK_CLI_H
#define QDISK_CLI_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>

    /**
     * @brief Ověří CLI volby Quick Disku a zapamatuje si je.
     *
     * Chyba (anglicky na stderr): `--qd` zadaná víckrát, prázdná cesta,
     * cesta neexistuje nebo není soubor ani adresář.
     *
     * @return true = volby jsou v pořádku (nebo žádná není zadaná);
     *         false = chyba, volající má skončit (automation_cli_error()).
     * @pre sdlapp_options_init() a sdlapp_options_validate() už proběhly.
     * @post Při true drží modul cestu v UTF-8 a příznak read-only až do
     *       konce procesu.
     * @note Hlavní vlákno před startem emu vlákna; volat nejvýš jednou.
     */
    extern bool qdisk_cli_validate ( void );

    /**
     * @brief Je Quick Disk z CLI chráněný proti zápisu (--qd-readonly)?
     *
     * @return true = chránit jen pro tento běh; false = bez volby.
     * @pre qdisk_cli_validate() vrátilo true (jinak vždy false).
     * @note Čte qdisk.c při každém vložení média (obraz i adresář).
     */
    extern bool qdisk_cli_readonly ( void );

    /**
     * @brief Vloží médium z `--qd` (bez volby nic nedělá).
     *
     * Soubor: mechanika se přepne na MZ-1F11 (qdisk_switch_to_mz1f11_no_open(),
     * obraz z INI se neotevírá) a obraz se vloží přes qdisk_mount_path().
     * Adresář: přepnutí na virtuální QD (qdisk_apply_connection()) a vložení
     * adresáře. Když se médium nevloží (obraz nejde otevřít nebo převést),
     * vypíše chybu na stderr a vyžádá konec s chybou
     * (automation_request_exit(), AUTOMATION_EXIT_ERROR).
     *
     * @return true = bez volby nebo vloženo; false = chyba, konec vyžádán.
     * @pre Emu vlákno, mzarch_main() po resetu, před hlavní smyčkou;
     *      qdisk_init() a unicard_init() už proběhly.
     */
    extern bool qdisk_cli_apply ( void );

#ifdef __cplusplus
}
#endif

#endif /* QDISK_CLI_H */
