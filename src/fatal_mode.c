/**
 * @file   fatal_mode.c
 * @brief  Zapnutí neinteraktivního režimu chyb v emulátoru (viz fatal_mode.h).
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 */

#include "fatal_mode.h"

#include <stdlib.h>
#include <string.h>

#include <glib.h>

#include "libs/mzfatal/mzfatal.h"

#ifndef MZARCH_NAME
/** @brief Jméno architektury do záznamu, pokud ho build nedodal. */
#define MZARCH_NAME "mz"
#endif

/**
 * @brief Je proměnná prostředí nastavená na zapnuto?
 * @param name Jméno proměnné.
 * @return true = proměnná existuje, není prázdná a není "0".
 */
static bool fatal_mode_env_on(const char *name)
{
    const char *v = getenv(name);
    return v && v[0] && (0 != strcmp(v, "0"));
}

/**
 * @brief Vyvolá chybu vyžádanou proměnnou FATAL_MODE_ENV_SELFTEST.
 *
 * Hodnoty: "assert" (cesta IM_ASSERT, kód 70), "abort" (abort(), kód 71),
 * "crash" (zápis na adresu 0, kód 72), "glib" (g_error(); GLib hlášení
 * vypíše a volá abort(), kód 71).
 *
 * @pre Režim je zapnutý (jinak by chyba otevřela dialog); bez něj funkce nic nedělá.
 * @post Při platné hodnotě se nevrátí.
 */
static void fatal_mode_selftest(void)
{
    const char *t = getenv(FATAL_MODE_ENV_SELFTEST);
    if (!t || !t[0] || !mzfatal_is_enabled())
        return;
    if (0 == strcmp(t, "assert"))
    {
        mzfatal_imgui_assert(FATAL_MODE_ENV_SELFTEST "=assert", __FILE__, __LINE__);
    }
    else if (0 == strcmp(t, "abort"))
    {
        abort();
    }
    else if (0 == strcmp(t, "crash"))
    {
        volatile int *p = NULL;
        *p = 1;
    }
    else if (0 == strcmp(t, "glib"))
    {
        g_error(FATAL_MODE_ENV_SELFTEST "=glib");
    }
}

bool fatal_mode_enable(bool force)
{
    const bool by_env = fatal_mode_env_on(FATAL_MODE_ENV_ENABLE);
    if (!force && !by_env)
        return mzfatal_is_enabled();

    const char *log_path = getenv(FATAL_MODE_ENV_LOG);
    if (log_path && !log_path[0])
        log_path = NULL;
    if (!log_path && by_env)
        log_path = FATAL_MODE_DEFAULT_LOG;

    mzfatal_enable(MZARCH_NAME "emu", log_path);
    mzfatal_set_message_capture(true);
    fatal_mode_selftest();
    return true;
}
