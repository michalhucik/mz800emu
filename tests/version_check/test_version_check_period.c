/**
 * @file   test_version_check_period.c
 * @brief  Testy kontroly nových verzí při startu (version_check_startup_period(),
 *         version_check_startup_last_check(), version_check_is_due()).
 *
 * Ověřuje rozhodnutí, se kterou periodou a dnem poslední kontroly program
 * po startu pracuje:
 * - start s oknem a nevyplněnou periodou (nové INI nebo starší INI bez
 *   volby) = výchozí perioda týdně a poslední kontrola dnešek, kontrola
 *   proběhne až za týden (okno nastavení se neotevírá, zápis do INI dělá
 *   version_check_init());
 * - běh bez obsluhy (--headless, --mcp-pipe, --no-version-check
 *   a zastaralý alias --no-first-run-windows) = perioda zůstane
 *   nevyplněná, kontrola se nespustí;
 * - perioda vyplněná v INI (i "never") a den poslední kontroly platí
 *   beze změny.
 *
 * Standalone - jen hlavička version_check.h (inline funkce) a Unity,
 * žádná síť ani emulátor.
 *
 * @par Licence:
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
 */

#include "unity.h"

#include "version_check/version_check.h"


/** @brief Unity setUp - nic nepřipravuje. */
void setUp ( void ) {
}


/** @brief Unity tearDown - nic neuklízí. */
void tearDown ( void ) {
}


/** @brief Výchozí perioda je týdně. */
static void test_default_period_is_weekly ( void ) {
    TEST_ASSERT_EQUAL_INT ( VERSION_CHECK_PERIOD_WEEKLY, VERSION_CHECK_DEFAULT_PERIOD );
}


/** @brief Start s oknem a nevyplněnou periodou: platí týdně. */
static void test_window_unknown_becomes_weekly ( void ) {
    TEST_ASSERT_EQUAL_INT ( VERSION_CHECK_PERIOD_WEEKLY,
                            version_check_startup_period ( VERSION_CHECK_PERIOD_UNKNOWN, FALSE ) );
}


/** @brief Běh bez obsluhy a nevyplněná perioda: zůstane nevyplněná (žádná kontrola). */
static void test_unattended_unknown_stays_unknown ( void ) {
    TEST_ASSERT_EQUAL_INT ( VERSION_CHECK_PERIOD_UNKNOWN,
                            version_check_startup_period ( VERSION_CHECK_PERIOD_UNKNOWN, TRUE ) );
}


/** @brief Perioda vyplněná v INI platí beze změny při startu s oknem i bez obsluhy. */
static void test_stored_period_kept ( void ) {
    static const en_VERSION_CHECK_PERIOD stored[] = {
        VERSION_CHECK_PERIOD_NEVER,
        VERSION_CHECK_PERIOD_DAILY,
        VERSION_CHECK_PERIOD_WEEKLY,
        VERSION_CHECK_PERIOD_MONTHLY,
    };
    for ( unsigned i = 0; i < sizeof ( stored ) / sizeof ( stored[0] ); i++ ) {
        TEST_ASSERT_EQUAL_INT ( stored[i], version_check_startup_period ( stored[i], FALSE ) );
        TEST_ASSERT_EQUAL_INT ( stored[i], version_check_startup_period ( stored[i], TRUE ) );
    }
}


/** @brief Zvolený dnešní den testů (dny od 1970-01-01, 2026-11-29). */
#define TEST_TODAY 20786u


/**
 * @brief První start s oknem: poslední kontrola = dnešek, kontrola se nespustí.
 *
 * Nové INI (last_check 0) i starší INI bez periody se starším dnem
 * poslední kontroly: po nastavení výchozí periody je poslední kontrola
 * dnešek, takže kontrola dnes není na řadě a proběhne až za týden.
 */
static void test_window_first_start_postpones_check ( void ) {
    static const uint32_t stored_last[] = { 0u, TEST_TODAY - 30u, TEST_TODAY };
    for ( unsigned i = 0; i < sizeof ( stored_last ) / sizeof ( stored_last[0] ); i++ ) {
        en_VERSION_CHECK_PERIOD period = version_check_startup_period ( VERSION_CHECK_PERIOD_UNKNOWN, FALSE );
        uint32_t last = version_check_startup_last_check ( VERSION_CHECK_PERIOD_UNKNOWN, FALSE, stored_last[i], TEST_TODAY );
        TEST_ASSERT_EQUAL_UINT32 ( TEST_TODAY, last );
        TEST_ASSERT_FALSE ( version_check_is_due ( period, last, TEST_TODAY ) );
        TEST_ASSERT_FALSE ( version_check_is_due ( period, last, TEST_TODAY + 6u ) );
        TEST_ASSERT_TRUE ( version_check_is_due ( period, last, TEST_TODAY + 7u ) );
    }
}


/** @brief Perioda vyplněná v INI a běh bez obsluhy: den poslední kontroly z INI beze změny. */
static void test_last_check_kept ( void ) {
    static const en_VERSION_CHECK_PERIOD stored[] = {
        VERSION_CHECK_PERIOD_NEVER,
        VERSION_CHECK_PERIOD_DAILY,
        VERSION_CHECK_PERIOD_WEEKLY,
        VERSION_CHECK_PERIOD_MONTHLY,
    };
    for ( unsigned i = 0; i < sizeof ( stored ) / sizeof ( stored[0] ); i++ ) {
        TEST_ASSERT_EQUAL_UINT32 ( 0u, version_check_startup_last_check ( stored[i], FALSE, 0u, TEST_TODAY ) );
        TEST_ASSERT_EQUAL_UINT32 ( 5u, version_check_startup_last_check ( stored[i], TRUE, 5u, TEST_TODAY ) );
    }
    TEST_ASSERT_EQUAL_UINT32 ( 0u, version_check_startup_last_check ( VERSION_CHECK_PERIOD_UNKNOWN, TRUE, 0u, TEST_TODAY ) );
}


/** @brief Rozhodnutí o kontrole: nevyplněná a "never" nikdy, jinak podle uplynulých dní. */
static void test_is_due ( void ) {
    TEST_ASSERT_FALSE ( version_check_is_due ( VERSION_CHECK_PERIOD_UNKNOWN, 0u, TEST_TODAY ) );
    TEST_ASSERT_FALSE ( version_check_is_due ( VERSION_CHECK_PERIOD_NEVER, 0u, TEST_TODAY ) );
    TEST_ASSERT_TRUE ( version_check_is_due ( VERSION_CHECK_PERIOD_WEEKLY, 0u, TEST_TODAY ) );
    TEST_ASSERT_FALSE ( version_check_is_due ( VERSION_CHECK_PERIOD_MONTHLY, TEST_TODAY - 29u, TEST_TODAY ) );
    TEST_ASSERT_TRUE ( version_check_is_due ( VERSION_CHECK_PERIOD_MONTHLY, TEST_TODAY - 30u, TEST_TODAY ) );
    TEST_ASSERT_TRUE ( version_check_is_due ( VERSION_CHECK_PERIOD_DAILY, TEST_TODAY - 1u, TEST_TODAY ) );
}


/**
 * @brief Spustí testy.
 * @return 0 = všechny prošly, jinak počet selhání (Unity).
 */
int main ( void ) {
    UNITY_BEGIN ();
    RUN_TEST ( test_default_period_is_weekly );
    RUN_TEST ( test_window_unknown_becomes_weekly );
    RUN_TEST ( test_unattended_unknown_stays_unknown );
    RUN_TEST ( test_stored_period_kept );
    RUN_TEST ( test_window_first_start_postpones_check );
    RUN_TEST ( test_last_check_kept );
    RUN_TEST ( test_is_due );
    return UNITY_END ();
}
