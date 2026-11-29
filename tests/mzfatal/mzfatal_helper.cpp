/**
 * @file   mzfatal_helper.cpp
 * @brief  Pomocná binárka testů mzfatal: vyvolá zadanou chybu v zapnutém režimu.
 *
 * Spouští ji jako podproces skript run_mzfatal_case.cmake (testy mzfatal_*),
 * který kontroluje návratový kód a stderr. Chybu (assert, pád) binárka
 * vyvolá jen tehdy, když je neinteraktivní režim chyb prokazatelně zapnutý;
 * jinak skončí kódem 99, aby se na ploše nikdy neobjevil dialog.
 *
 * Použití: mzfatal_helper <případ> [soubor se záznamy]
 *   crt-assert  assert() z CRT             -> kód 71, kind=abort
 *   im-assert   IM_ASSERT(false)           -> kód 70, kind=assert
 *   crash       zápis na adresu 0          -> kód 72, kind=crash
 *   abort       abort()                    -> kód 71, kind=abort
 *   message     hláška převzatá do záznamu -> kód 0,  kind=message
 *   report-off  mzfatal_report() bez zapnutí režimu -> kód 0, proces žije dál
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 */

/* Případy crt-assert a im-assert musí fungovat i v buildu s NDEBUG. */
#undef NDEBUG

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "libs/imgui/imgui.h"
#include "libs/mzfatal/mzfatal.h"

/** @brief Návratový kód: režim se nepodařilo zapnout, chyba se nevyvolala. */
#define HELPER_EXIT_NOT_ENABLED 99
/** @brief Návratový kód: neznámý případ nebo chybějící parametr. */
#define HELPER_EXIT_USAGE 98
/** @brief Návratový kód: chyba proces neukončila, ačkoli měla. */
#define HELPER_EXIT_SURVIVED 97

/**
 * @brief Vstupní bod pomocné binárky.
 * @param argc Počet parametrů.
 * @param argv argv[1] = případ, argv[2] = volitelný soubor se záznamy.
 * @return Viz popis souboru; 97 až 99 = selhání samotné binárky.
 */
int main(int argc, char *argv[])
{
    if (argc < 2)
    {
        fprintf(stderr, "usage: mzfatal_helper <case> [log file]\n");
        return HELPER_EXIT_USAGE;
    }
    const char *mode = argv[1];
    const char *log_path = (argc > 2) ? argv[2] : NULL;

    if (0 == strcmp(mode, "report-off"))
    {
        if (mzfatal_is_enabled())
            return HELPER_EXIT_USAGE;
        mzfatal_report("assert", "report-off", "helper.cpp", 1);
        if (mzfatal_message("error", "not captured"))
            return HELPER_EXIT_SURVIVED;
        fprintf(stderr, "helper: still alive\n");
        return 0;
    }

    mzfatal_enable("mzfatal_helper", log_path);
    if (!mzfatal_is_enabled())
        return HELPER_EXIT_NOT_ENABLED;

    if (0 == strcmp(mode, "crt-assert"))
    {
        int zero = 0;
        assert(zero == 1);
    }
    else if (0 == strcmp(mode, "im-assert"))
    {
        bool helper_im_assert_marker = false;
        IM_ASSERT(helper_im_assert_marker);
    }
    else if (0 == strcmp(mode, "crash"))
    {
        volatile int *p = NULL;
        *p = 1;
    }
    else if (0 == strcmp(mode, "abort"))
    {
        abort();
    }
    else if (0 == strcmp(mode, "message"))
    {
        if (mzfatal_message("error", "ignored before capture"))
            return HELPER_EXIT_SURVIVED;
        mzfatal_set_message_capture(true);
        if (!mzfatal_message("error", "first line\nsecond line"))
            return HELPER_EXIT_SURVIVED;
        return 0;
    }
    else
    {
        fprintf(stderr, "helper: unknown case '%s'\n", mode);
        return HELPER_EXIT_USAGE;
    }
    return HELPER_EXIT_SURVIVED;
}
