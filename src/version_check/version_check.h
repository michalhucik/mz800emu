/* 
 * File:   version_check.h
 * Author: Michal Hucik <hucik@ordoz.com>
 *
 * Created on 28. srpna 2018, 7:47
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


#ifndef VERSION_CHECK_H
#define VERSION_CHECK_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <glib.h>

#define VERSION_CHECK_URL "https://www.ordoz.com/mz800emu/version_check/"

#define VERSION_CHECK_MAJOR_BRANCH "stable"


    typedef enum en_VERSION_CHECK_PERIOD {
        VERSION_CHECK_PERIOD_NEVER = 0,
        VERSION_CHECK_PERIOD_DAILY = 1,
        VERSION_CHECK_PERIOD_WEEKLY = 7,
        VERSION_CHECK_PERIOD_MONTHLY = 30,
        VERSION_CHECK_PERIOD_SOMETIMES = 99,
        VERSION_CHECK_PERIOD_UNKNOWN = 999,
    } en_VERSION_CHECK_PERIOD;

    /**
     * @brief Výchozí perioda kontroly nových verzí (týdně).
     *
     * Použije se ve dvou případech:
     * - při startu s oknem, když v INI není perioda vyplněná
     *   (@c VERSION_CHECK_PERIOD_UNKNOWN), viz version_check_startup_period();
     * - jako předvolba okna Version Check Setup, když je perioda stále
     *   nevyplněná (běh s @c --no-version-check).
     */
#define VERSION_CHECK_DEFAULT_PERIOD VERSION_CHECK_PERIOD_WEEKLY


    /**
     * @brief Určí periodu kontroly verzí, se kterou program po startu pracuje.
     *
     * Nevyplněná perioda (@c VERSION_CHECK_PERIOD_UNKNOWN - nové INI nebo
     * starší INI bez volby) se při startu s oknem nahradí výchozí periodou
     * @ref VERSION_CHECK_DEFAULT_PERIOD. Při běhu bez obsluhy (@c --headless,
     * @c --mcp-pipe, @c --no-version-check a jeho zastaralý alias
     * @c --no-first-run-windows) zůstane nevyplněná, takže se kontrola
     * nespustí a žádný síťový dotaz neodejde. Perioda vyplněná v INI
     * (i @c VERSION_CHECK_PERIOD_NEVER) platí vždy beze změny.
     *
     * Čistá funkce bez vedlejších efektů; zápis do INI dělá volající
     * (version_check_init()).
     *
     * @param stored Perioda načtená z INI.
     * @param unattended TRUE = běh bez obsluhy (bez okna nebo skriptovaný start).
     * @return Perioda pro rozhodnutí o kontrole při startu.
     */
    static inline en_VERSION_CHECK_PERIOD version_check_startup_period ( en_VERSION_CHECK_PERIOD stored, gboolean unattended ) {
        if ( ( stored == VERSION_CHECK_PERIOD_UNKNOWN ) && !unattended ) return VERSION_CHECK_DEFAULT_PERIOD;
        return stored;
    }


    /**
     * @brief Určí den poslední kontroly verzí, se kterým program po startu pracuje.
     *
     * Když version_check_startup_period() nevyplněnou periodu nahradí výchozí
     * (první start s oknem nebo starší INI bez volby), zapíše se jako poslední
     * kontrola dnešek: první dotaz na server tak proběhne nejdřív za
     * @ref VERSION_CHECK_DEFAULT_PERIOD dní a první start neotevře okno
     * s výsledkem. Ve všech ostatních případech (perioda vyplněná v INI, běh
     * bez obsluhy) zůstane den z INI beze změny.
     *
     * Čistá funkce bez vedlejších efektů; zápis do INI dělá volající
     * (version_check_init()).
     *
     * @param stored Perioda načtená z INI.
     * @param unattended TRUE = běh bez obsluhy (viz version_check_startup_period()).
     * @param last_check Den poslední kontroly z INI (dny od 1970-01-01, 0 = nikdy).
     * @param today Dnešní den (version_check_get_unix_days()).
     * @return Den poslední kontroly pro rozhodnutí o kontrole při startu.
     */
    static inline uint32_t version_check_startup_last_check ( en_VERSION_CHECK_PERIOD stored, gboolean unattended,
                                                              uint32_t last_check, uint32_t today ) {
        if ( version_check_startup_period ( stored, unattended ) != stored ) return today;
        return last_check;
    }


    /**
     * @brief Rozhodne, zda je automatická kontrola verzí na řadě.
     *
     * Na řadě je, když je perioda vyplněná a kladná (ne nevyplněná ani
     * @c VERSION_CHECK_PERIOD_NEVER) a od poslední kontroly uplynul aspoň
     * počet dní periody, nebo kontrola ještě neproběhla (@p last_check = 0).
     * Den v budoucnosti (posun hodin zpět) se počítá jako uplynulá perioda
     * (rozdíl bez znaménka přeteče).
     *
     * Čistá funkce bez vedlejších efektů.
     *
     * @param period Perioda (výsledek version_check_startup_period()).
     * @param last_check Den poslední kontroly (dny od 1970-01-01, 0 = nikdy).
     * @param today Dnešní den (version_check_get_unix_days()).
     * @return TRUE = spustit kontrolu, FALSE = nespouštět.
     */
    static inline gboolean version_check_is_due ( en_VERSION_CHECK_PERIOD period, uint32_t last_check, uint32_t today ) {
        if ( ( period == VERSION_CHECK_PERIOD_UNKNOWN ) || ( period <= VERSION_CHECK_PERIOD_NEVER ) ) return FALSE;
        return ( ( last_check == 0 ) || ( ( today - last_check ) >= (uint32_t) period ) ) ? TRUE : FALSE;
    }


    typedef enum en_VERSION_CHECK_PROXY {
        VERSION_CHECK_PROXY_NONE = 0,
        VERSION_CHECK_PROXY_SYSTEM,
        VERSION_CHECK_PROXY_MANUAL,
    } en_VERSION_CHECK_PROXY;


    extern gboolean g_version_check_thread_done;

#define VERSION_CHECK_TEST_THREAD_DONE  ( g_version_check_thread_done == TRUE )


    typedef struct st_VERSION_BRANCH {
        guint32 elm_version;
        GString *tag;
        guint32 version;
        guint32 revision;
        GString *date;
        GString *msg;
    } st_VERSION_BRANCH;


    typedef struct st_VERSION_REPORT {
        guint32 elm_version;
        guint32 count_branch;
        st_VERSION_BRANCH **branch;
    } st_VERSION_REPORT;


    /**
     * @brief Zaregistruje sekci [VERSION_CHECK] v INI a podle periody případně spustí kontrolu verzí.
     *
     * Nevyplněnou periodu při startu s oknem nastaví na výchozí
     * (@ref VERSION_CHECK_DEFAULT_PERIOD) a jako poslední kontrolu zapíše
     * dnešek (obojí se uloží do INI), takže první kontrola proběhne nejdřív
     * za týden; při běhu bez obsluhy (@c --headless, @c --mcp-pipe,
     * @c --no-version-check, zastaralý alias @c --no-first-run-windows)
     * obojí ponechá (viz version_check_startup_period(),
     * version_check_startup_last_check()). Okno nastavení kontroly se při
     * startu neotevírá. Je-li kontrola podle periody a posledního data
     * kontroly na řadě (version_check_is_due()), spustí ji na pozadí
     * (version_check_run_test()).
     *
     * @pre Konfigurace (g_cfgmain) a volby příkazové řádky jsou inicializované.
     * @post Prvky sekce [VERSION_CHECK] jsou zaregistrované a načtené z INI.
     */
    extern void version_check_init ( void );
    extern void version_check_exit ( void );

    extern void version_check_run_test ( gboolean manual );
    extern void version_check_parse_thread_response ( void );

    extern uint32_t version_check_get_unix_days ( void );
    extern en_VERSION_CHECK_PERIOD version_check_get_period ( void );
    extern void version_check_set_period ( en_VERSION_CHECK_PERIOD period );
    extern uint32_t version_check_get_last_check ( void );
    extern void version_check_update_last_check ( void );
    extern void version_check_set_ignored ( char *tag, uint32_t version, uint32_t revision );
    extern en_VERSION_CHECK_PROXY version_check_get_proxy_settings ( void );
    extern void version_check_set_proxy_settings ( en_VERSION_CHECK_PROXY use_proxy );
    extern const char* version_check_get_proxy_server ( void );
    extern void version_check_set_proxy_server ( const char *proxy_server );

    extern st_VERSION_REPORT* version_check_report_new ( guint32 elm_version );
    extern void version_check_report_free ( st_VERSION_REPORT *report );
    extern st_VERSION_BRANCH* version_check_branch_new ( guint32 elm_version, gchar *tag, guint32 version, guint32 revision, gchar *date );
    extern void version_check_branch_free ( st_VERSION_BRANCH *branch );
    extern void version_check_branch_set_msg ( st_VERSION_BRANCH *branch, const gchar *msg );
    extern st_VERSION_BRANCH* version_check_copy_branch ( st_VERSION_BRANCH *branch );
    extern void version_check_report_add_branch ( st_VERSION_REPORT *report, st_VERSION_BRANCH *branch );
    extern GString* version_check_create_version_string ( guint32 version );

#ifdef __cplusplus
}
#endif

#endif /* VERSION_CHECK_H */

