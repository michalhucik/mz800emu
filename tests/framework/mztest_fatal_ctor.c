/**
 * @file   mztest_fatal_ctor.c
 * @brief  Konstruktor testů: před main() zapne neinteraktivní režim chyb.
 *
 * Soubor přidává mz_add_test() (cmake/AddMzTest.cmake) ke zdrojům každého
 * testu. Neúspěšný assert (i IM_ASSERT z ImGui), abort() nebo pád pak
 * test neuvězní na dialogu: na stderr jde řádek "MZFATAL ..." a proces
 * skončí kódem 70, 71 nebo 72 (libs/mzfatal/mzfatal.h). Test sám nic volat
 * nemusí.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 */

#include <stddef.h>

#include "libs/mzfatal/mzfatal.h"

#ifndef MZTEST_FATAL_TAG
/** @brief Jméno testu do záznamu; dodává ho mz_add_test(). */
#define MZTEST_FATAL_TAG "mztest"
#endif

/**
 * @brief Zapne neinteraktivní režim chyb; běží před main().
 * @post mzfatal_is_enabled() vrací true.
 */
__attribute__((constructor)) static void mztest_fatal_ctor(void)
{
    mzfatal_enable(MZTEST_FATAL_TAG, NULL);
}
