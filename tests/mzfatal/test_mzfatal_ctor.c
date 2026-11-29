/**
 * @file   test_mzfatal_ctor.c
 * @brief  Test: každý test z mz_add_test() má neinteraktivní režim chyb zapnutý bez vlastního volání.
 *
 * Tento soubor záměrně nevolá mzfatal_enable() ani mztest_init(); režim
 * zapíná konstruktor tests/framework/mztest_fatal_ctor.c, který
 * mz_add_test() přidává ke každému testu.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 */

#include "libs/mzfatal/mzfatal.h"
#include "unity.h"

/** @brief Unity: příprava před testem (nic). */
void setUp(void)
{
}

/** @brief Unity: úklid po testu (nic). */
void tearDown(void)
{
}

/** @brief Režim je zapnutý už při vstupu do main(). */
static void test_enabled_before_main(void)
{
    TEST_ASSERT_TRUE(mzfatal_is_enabled());
}

/** @brief Testy hlášky programu nepřebírají (fronta okna zpráv zůstává ke zkoumání). */
static void test_messages_not_captured_by_default(void)
{
    TEST_ASSERT_FALSE(mzfatal_message("error", "not captured in tests"));
}

/**
 * @brief Vstupní bod testu.
 * @return Počet neúspěšných testů.
 */
int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_enabled_before_main);
    RUN_TEST(test_messages_not_captured_by_default);
    return UNITY_END();
}
