/* 
 * File:   cfgmain.h
 * Author: Michal Hucik <hucik@ordoz.com>
 *
 * Created on 15. září 2015, 13:58
 * 
 * 
 * ----------------------------- License -------------------------------------
 * 
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 * 
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 * 
 * ---------------------------------------------------------------------------
 */

#ifndef CFGMAIN_H
#define CFGMAIN_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stdbool.h>
#include "libs/cfgfile/cfgroot.h"

    // Povolena konvence a.b.c, nebo a.b.c.d
#define CFGMAIN_EMULATOR_VERSION_NUM_STRING "2.1.0"

    // #define CFGMAIN_EMULATOR_VERSION_TAG "preview"
#define CFGMAIN_EMULATOR_VERSION_TAG "bales0"
    //#define CFGMAIN_EMULATOR_VERSION_TAG "snapshot"
    // #define CFGMAIN_EMULATOR_VERSION_TAG "stable"

#define EMULATOR_VERSION CFGMAIN_EMULATOR_VERSION_NUM_STRING " " CFGMAIN_EMULATOR_VERSION_TAG

#ifdef EMULATOR_VERSION
#define CFGMAIN_EMULATOR_VERSION EMULATOR_VERSION
#else
#define CFGMAIN_EMULATOR_VERSION "unknown"
#endif

#define CFGMAIN_EMULATOR_VERSION_TEXT CFGMAIN_EMULATOR_VERSION

#ifdef LINUX
#define CFGMAIN_PLATFORM    "Linux"
#endif

#ifdef WINDOWS
#ifdef WINDOWS_X86
#define CFGMAIN_PLATFORM    "Windows x86"
#else
#ifdef WINDOWS_X64
#define CFGMAIN_PLATFORM    "Windows x64"
#else
#define CFGMAIN_PLATFORM    "Windows"
#endif
#endif
#endif

    extern struct st_CFGROOT *g_cfgmain;
    extern bool g_cfgmain_ini_file_exists;

/**
 * @brief Verze formátu INI, kterou emulátor zapisuje do `[CFGMAIN] config_version`.
 *
 * 1.0: klíčové slovo `[ROM] rom_type` zapsané s posunem o skryté vývojové
 *      ROM (do verze 2.0.6 a vývojové verze po ní; viz
 *      cfgmain_ini_has_legacy_rom_keywords()).
 * 1.1: `rom_type` je jméno vybrané ROM.
 */
#define CFGMAIN_CONFIG_VERSION "1.1"

/**
 * @brief Nejstarší `[CFGMAIN] emulator_build_time`, od kterého INI formátu 1.0 nese posunutá jména ROM.
 *
 * Den zavedení dynamické tabulky ROM. Tvar jako emulator_build_time
 * ("RRRR-MM-DD hh:mm:ss"), porovnává se jako řetězec.
 */
#define CFGMAIN_LEGACY_ROM_KEYWORDS_SINCE "2026-03-08"

    /**
     * @brief Je načtené INI ve formátu 1.0, kde je `[ROM] rom_type` zapsané s posunem?
     *
     * Do formátu 1.0 se index klíčového slova `rom_type` počítal i přes
     * vývojové ROM, které bez vývojového režimu klíčové slovo nemají; na
     * MZ-800 se tak vybraná ROM zapsala pod jménem jiné (JSS108C jako
     * WILLY_EN) a stejně posunutě se četla. rom.c podle této funkce čte
     * staré INI starým způsobem, aby se uživateli po přechodu na novou
     * verzi nezměnila ROM; při uložení se INI zapíše ve formátu
     * CFGMAIN_CONFIG_VERSION se skutečným jménem.
     *
     * Posun zapisovaly jen verze sestavené od CFGMAIN_LEGACY_ROM_KEYWORDS_SINCE
     * (zavedení dynamické tabulky ROM); starší verze psaly formát 1.0 se
     * správnými jmény, jejich INI se proto čte podle jmen.
     *
     * @return true = INI existovalo, má `config_version = 1.0`
     *         a `emulator_build_time` od CFGMAIN_LEGACY_ROM_KEYWORDS_SINCE;
     *         false = INI neexistuje, je novější, starší, nebo verzi či čas
     *         sestavení neuvádí (ručně psané INI se čte podle jmen).
     * @pre Po cfgmain_init(). Hodnota se za běhu nemění.
     */
    extern bool cfgmain_ini_has_legacy_rom_keywords ( void );

/**
 * @brief Proměnná prostředí s cestou kontrolního záznamu vláken háčků konfigurace.
 *
 * Je-li při startu nastavená (cesta v UTF-8), cfgmain_init() soubor založí
 * a každý háček konfigurace (propagate, save elementu i modulu) do něj
 * zapíše řádek "<main|other> <prop|save|modprop|modsave> <ui|core>
 * <SEKCE>[/<klíč>]": "main" = vlákno, které volalo cfgmain_init() (hlavní
 * vlákno, vlákno UI), "other" = jiné (vlákno emulátoru). Příkazy
 * SETTINGS_GET a SETTINGS_SET zapisují stejným tvarem přístup k hodnotě
 * prvku (druh "get" / "set", cfgmain_audit_access()). Jen pro testy
 * (tests/mcp/test_cfg_thread_owner.py); bez proměnné se nic nezapisuje.
 */
#define CFGMAIN_THREAD_AUDIT_ENV "MZ800EMU_CFG_THREAD_AUDIT"

    /**
     * @brief Založí kořen konfigurace g_cfgmain a zaregistruje moduly společné všem strojům.
     *
     * @pre Hlavní vlákno, před startem vlákna emulátoru; g_sdlapp existuje.
     * @post g_cfgmain != NULL; s proměnnou CFGMAIN_THREAD_AUDIT_ENV běží
     *       kontrolní záznam vláken háčků.
     */
    extern void cfgmain_init ( void );

    /**
     * @brief Ukončení, první fáze: sběr konfigurace jádra (vlákno emulátoru).
     *
     * Zavolá háčky save prvků vlastníka CFGOWNER_CORE (cfgroot_collect())
     * a zachytí jejich hodnoty; do souboru nezapisuje a kořen neruší.
     * S volbou --no-save-ini háčky nevolá. Musí být první krok úklidu
     * jádra: háčky čtou stav zařízení, který další úklid ruší; hodnoty,
     * které úklid změní po sběru, se do INI nedostanou (jako dřív, kdy se
     * v tomto místě INI rovnou zapsalo).
     *
     * @pre Vlákno emulátoru (emulator_exit_cleanup()), po cfgmain_init();
     *      jednou za běh. Háčky prvků UI nevolá a stavu UI se nedotýká.
     * @post cfgmain_exit_finish() INI zapíše; bez tohoto volání (abnormální
     *       konec) se INI neuloží.
     */
    extern void cfgmain_exit_core ( void );

    /**
     * @brief Ukončení, druhá fáze: sběr konfigurace UI, zápis INI, zrušení kořene.
     *
     * Proběhla-li cfgmain_exit_core() a není --no-save-ini, zavolá háčky
     * save prvků vlastníka CFGOWNER_UI a zapíše INI (cfgroot_write():
     * dočasný soubor a přejmenování). Pak zavře kontrolní záznam a zruší
     * g_cfgmain. Opakované volání nic nedělá.
     *
     * @pre Hlavní vlákno (vlákno UI) po g_thread_join() vlákna emulátoru
     *      a před iface_exit(): stav UI, který háčky čtou (g_gui, stav
     *      oken), ještě existuje a žádné jiné vlákno g_cfgmain nepoužívá.
     * @post g_cfgmain je zrušený (ukazatel neplatný).
     */
    extern void cfgmain_exit_finish ( void );

    /**
     * @brief Obě fáze ukončení na jednom vlákně (testy, běh bez vlákna emulátoru).
     *
     * cfgmain_exit_core() a hned cfgmain_exit_finish().
     *
     * @pre Žádné jiné vlákno g_cfgmain nepoužívá.
     * @post g_cfgmain je zrušený (ukazatel neplatný), kontrolní záznam zavřený.
     */
    extern void cfgmain_exit ( void );

    /* ---- Uložení a čtení konfigurace za běhu přes hranici vláken ---- */

    /**
     * @brief Uložení INI za běhu, první fáze: sběr konfigurace jádra (vlákno emulátoru).
     *
     * Zavolá háčky save prvků vlastníka CFGOWNER_CORE a zachytí jejich
     * hodnoty (cfgroot_collect()); do souboru nezapisuje. Po sběru při
     * ukončení (cfgmain_exit_core()) nedělá nic.
     *
     * @pre Vlákno emulátoru (příkaz DBGAPI_CMD_CFG_COLLECT_CORE), po
     *      cfgmain_init(). Vlákno UI, které o sběr požádalo, čeká na
     *      dokončení příkazu a prvků konfigurace se nedotýká.
     * @post cfgmain_runtime_write() zapíše hodnoty jádra z tohoto okamžiku.
     * @note Zámek uložení (společný s cfgmain_exit_core()
     *       a cfgmain_runtime_write()) drží po dobu sběru.
     */
    extern void cfgmain_runtime_collect_core ( void );

    /**
     * @brief Uložení INI za běhu, druhá fáze: sběr konfigurace UI a zápis (vlákno UI).
     *
     * Zavolá háčky save prvků vlastníka CFGOWNER_UI a zapíše INI
     * (cfgroot_write(): dočasný soubor a přejmenování); hodnoty jádra bere
     * ze sběru cfgmain_runtime_collect_core(). Volba --no-save-ini zápis
     * nepotlačuje (výslovné uložení uživatelem, jako dřív cfgroot_save()).
     * Když vlákno emulátoru mezitím sebralo konfiguraci při ukončení
     * (cfgmain_exit_core()), nezapíše nic: INI zapíše cfgmain_exit_finish()
     * i s hodnotami, které měly jít do tohoto zápisu.
     *
     * @return true = INI zapsáno (chyby zápisu hlásí cfgroot_write() přes
     *         baseui_error()); false = přenecháno uložení při ukončení,
     *         nebo kořen konfigurace už neexistuje.
     * @pre Vlákno UI (hlavní vlákno), po dokončeném
     *      cfgmain_runtime_collect_core().
     * @note Drží zámek uložení po dobu sběru UI a zápisu; vlákno emulátoru
     *       na něm čeká jen při ukončení (cfgmain_exit_core()).
     */
    extern bool cfgmain_runtime_write ( void );

    /**
     * @brief Funkce vykonaná na vlákně UI (cfgmain_ui_call()).
     * @param data Data volajícího.
     */
    typedef void ( *cfgmain_ui_call_fn_t ) ( void *data );

    /**
     * @brief Vykoná funkci na vlákně UI (hlavním vlákně) a počká na dokončení.
     *
     * Požadavek zařadí přes SDL_RunOnMainThread(): hlavní vlákno ho vyřídí
     * při nejbližším zpracování událostí SDL (sdlapp_iteration(): s oknem
     * na začátku snímku před kreslením, v běhu bez okna v téže smyčce,
     * která se budí nejpozději po 20 ms). Volané z hlavního vlákna vykoná
     * funkci hned.
     *
     * Čekání: nevyzvedne-li hlavní vlákno požadavek do @p timeout_ms, nebo
     * je-li vyžádáno ukončení aplikace (sdlapp_quit()), požadavek se zruší
     * a funkce se nevykoná. Vyzvednutý požadavek se čeká do konce bez
     * limitu (funkce pracuje s daty volajícího). Po cfgmain_exit_finish()
     * se žádná funkce nevykoná (konfigurace i stav UI zanikají).
     *
     * @param fn Funkce; smí číst a měnit stav UI a prvky konfigurace
     *           vlastníka CFGOWNER_UI, smí čekat na vlákno emulátoru
     *           (dbgapi), nesmí čekat na vlákno volajícího.
     * @param data Data pro @p fn, platná do návratu.
     * @param timeout_ms Limit čekání na vyzvednutí v ms (<= 0 = bez limitu).
     * @return true = funkce se vykonala; false = nevykonala se (limit,
     *         ukončení, požadavek nešel zařadit).
     * @pre Nevolat z vlákna emulátoru (hlavní vlákno na ně smí čekat přes
     *      dbgapi) ani z vlákna, na které hlavní vlákno právě čeká.
     */
    extern bool cfgmain_ui_call ( cfgmain_ui_call_fn_t fn, void *data, int timeout_ms );

    /**
     * @brief Zapíše do kontrolního záznamu vláken přístup k hodnotě prvku konfigurace.
     *
     * Řádek "<main|other> <druh> <ui|core> <SEKCE>/<klíč>" jako u háčků
     * (CFGMAIN_THREAD_AUDIT_ENV); druh je "get" nebo "set" (čtení a zápis
     * hodnoty prvku a navázané proměnné příkazy SETTINGS_GET
     * a SETTINGS_SET). Bez zapnutého záznamu nedělá nic.
     *
     * @param kind "get" nebo "set" (statický řetězec bez mezer).
     * @param ui_owned true = prvek vlastníka CFGOWNER_UI.
     * @param module_name Sekce. @param element_name Klíč.
     * @note Volá vlákno, které k hodnotě přistupuje.
     */
    extern void cfgmain_audit_access ( const char *kind, bool ui_owned, const char *module_name, const char *element_name );

    extern const char* cfgmain_get_build_date ( void );
    extern const char* cfgmain_get_build_datetime ( void );
    extern char* cfgmain_create_timestamp ( void );
    extern uint32_t cfgmain_get_version_uint32 ( void );

#ifdef __cplusplus
}
#endif

#endif /* CFGMAIN_H */

