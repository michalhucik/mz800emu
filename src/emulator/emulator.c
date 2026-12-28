#include "main.h"
#include "libs/sdlapp/sdlapp.h"
#ifdef WINDOWS
#include <windows.h>
#endif

#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
#include <glib.h>
#include <setjmp.h>

// Lokalizace
#include "i18n.h"

#include "emulator.h"
#include "emulator_measuring.h"
#include "cfgmain.h"
#include "libs/sdlapp/sdlapp_options.h"
#include "display.h"
#include "mzarch/mzarch_platform_functions.h"
#include "mzarch/mzarch.h"
#include "iface/iface_video.h"
#include "iface/iface_audio.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
#include "debugger/debugger.h"
#include "debugger/bptmap.h"
#include "debugger/run_control/run_log.h"
#include "debugger/run_control/run_control.h"
#endif

#include "libs/generic_driver/memory_driver.h"
#include "generic_driver/file_driver.h"

#include "version_check/version_check.h"
#include "snapshot/snapshot.h"
#include "videorec/videorec.h"
#include "screenshot/screenshot_series.h"
#include "audio_capture.h"
#include "automation.h"
#include "replay.h"
#include "media_exit.h"

st_EMULATOR g_emulator;

jmp_buf jumpBuffer;
int g_emulator_exit_value = 0;

/**
 * @brief Stroj je inicializovaný a ještě se neuklízí (emulator_is_initialized()).
 *
 * 0 -> 1 jednou před hlavní smyčkou, 1 -> 0 na začátku emulator_exit_cleanup(); zapisuje jen
 * vlákno emulace, čte se atomicky.
 */
static gint s_emulator_initialized = 0;

bool emulator_is_initialized(void)
{
    return g_atomic_int_get(&s_emulator_initialized) != 0;
}

/**
 * @brief Úklid běžného konce: dopsání artefaktů, uložení médií a sběr konfigurace jádra.
 *
 * Společný pro emulator_quit(0) i emulator_quit_with_code(). Pořadí je
 * pevné (viz komentáře), volá se jednou za život procesu. INI zde nevzniká:
 * cfgmain_exit_core() jen zachytí hodnoty modulů jádra, soubor zapíše
 * hlavní vlákno po skončení vlákna emulátoru (cfgmain_exit_finish()).
 * Jako první vrátí emulator_is_initialized() na false, aby nové přímé čtení paměti stroje
 * z jiného vlákna úklid nezačalo.
 *
 * Neuložený záznam vstupů z `--replay-record` v automatickém běhu změní kód
 * procesu 0 na AUTOMATION_EXIT_ERROR a doplní se do `result.json`
 * (automation_on_replay_unsaved()).
 *
 * Příprava ukončení (rc-save E2b, media_exit.h): po vrácení hostitelských
 * médií z přehrávání (replay_shutdown(); obrazy záznamu se do souborů
 * hostitele neukládají) poslední pokus o uložení FDD a Quick Disku, dokud
 * média drží buffery (media_exit_at_exit(), výpis na stderr). Uvolnění
 * zařízení (mzarch_platform_fn_exit()) pak už nic neukládá. Zůstalo-li
 * neuložené médium, kód procesu 0 se změní na AUTOMATION_EXIT_MEDIA_UNSAVED
 * (nenulový kód zůstává) a zapsaný `result.json` se doplní skutečným kódem
 * procesu (automation_on_media_unsaved()). Platí bez rozdílu režimu
 * (headless, MCP pipe a TCP, GUI bez dialogu). Média z konečného rozhodnutí
 * uživatele skončit bez uložení (media_exit_set_final(), jen ta, která
 * dialog ukázal, v témže vložení) se neukládají a kód kvůli nim zůstává
 * (rozhodnutí 9 plánu).
 *
 * @pre Vlákno emulátoru; g_emulator_exit_value je nastavený volajícím.
 * @post emulator_is_initialized() vrací false; g_emulator_exit_value
 *       případně AUTOMATION_EXIT_MEDIA_UNSAVED nebo AUTOMATION_EXIT_ERROR.
 */
static void emulator_exit_cleanup(void)
{
    g_atomic_int_set(&s_emulator_initialized, 0);
    /* cfgmain_exit_core() musí být první exit funkce modulů s konfigurací !!! */
    fprintf(stderr, "Application is normaly exiting...\n");

    version_check_exit();
    /* Záznam vstupů: běžící záznam se uloží (před snapshot_exit, používá
     * snapshot_io), přehrávání se zahodí. */
    if (!replay_shutdown())
    {
        if (g_emulator_exit_value == 0) g_emulator_exit_value = AUTOMATION_EXIT_ERROR;
        st_REPLAY_STATUS st;
        replay_get_status(&st);
        automation_on_replay_unsaved(st.outcome_message, g_emulator_exit_value);
    };
    /* Příprava ukončení: poslední pokus o uložení FDD a QD (hostitelská média
     * už jsou zpět), uvolnění v mzarch_platform_fn_exit() neukládá. Výsledek
     * je velký (cesty), proto na haldě. */
    {
        st_MEDIA_EXIT_REPORT *mr = g_new0(st_MEDIA_EXIT_REPORT, 1);
        /* vynechaná média ("Quit anyway") kód nemění (rozhodnutí 9 plánu) */
        if (media_exit_at_exit(mr) > 0 && g_emulator_exit_value == 0)
            g_emulator_exit_value = AUTOMATION_EXIT_MEDIA_UNSAVED;
        if (mr->count > 0)
        {
            fprintf(stderr, "[EXIT] %d %s with unsaved changes, exit code %d\n", mr->count,
                    (mr->count == 1) ? "medium" : "media", g_emulator_exit_value);
            automation_on_media_unsaved(mr, g_emulator_exit_value);
        };
        g_free(mr);
    }
    /* Video záznam: synchronní stop (flush, sidecar, finalizace AVI, join writeru). */
    videorec_exit();
    /* Série screenshotů: stop a dopsání fronty (join writeru). */
    screenshot_series_exit();
    /* Zachycení zvuku: dopsání souborů a capture.json. */
    audio_capture_exit();
    snapshot_exit();
    /* Sběr konfigurace jádra (háčky save modulů jádra) dřív, než další
     * úklid zruší stav zařízení. Háčky modulů UI zavolá a INI zapíše hlavní
     * vlákno po skončení tohoto vlákna (cfgmain_exit_finish()). */
    cfgmain_exit_core();

    emulator_measuring_exit();
    mzarch_platform_fn_exit();
}


void emulator_quit(int exit_value)
{
#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
    /* Probudit čekání MCP na zastavení běhu (wait_stop), ať dispatch
     * vlákno neblokuje ukončení až do svého timeoutu. */
    run_log_shutdown();
#endif
    if (exit_value == 0)
    {
        /* Konec zvenku (SIGINT, zavření okna, MCP shutdown) nebo po
         * --record-frames / --audio-capture-frames: výsledek s důvodem quit,
         * pokud automatizace běží a výsledek ještě nezapsala. */
        automation_on_quit();
        g_emulator_exit_value = exit_value;
        emulator_exit_cleanup();
    }
    else
    {
        fprintf(stderr, "Oops ... Apppication is abnormaly exiting...\n");
        /* Automatizace: result.json s důvodem error, kód AUTOMATION_EXIT_ERROR. */
        exit_value = automation_on_crash(exit_value);
        g_emulator_exit_value = exit_value;
#if WINDOWS
        // Pokud doslo k chybe, tak nechame chvili otevrene okno, aby uzivatel mohl videt, co se stalo.
        // V --headless okno neni a cekani jen zdrzuje CI (N5).
        if (!sdlapp_option_present("--headless"))
        {
            fprintf(stderr, "Waiting 5 seconds before exit...\n");
            g_usleep(5 * 1000 * 1000);
        };
#endif
    };

    sdlapp_quit(g_sdlapp);

    longjmp(jumpBuffer, 1); // Skok zpět do mz800_main()

    while (1)
    {
    };
}


void emulator_quit_with_code(int exit_value)
{
#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
    run_log_shutdown(); /* viz emulator_quit() */
#endif
    g_emulator_exit_value = exit_value;
    emulator_exit_cleanup();

    sdlapp_quit(g_sdlapp);

    longjmp(jumpBuffer, 1); // Skok zpět do mz800_main()

    while (1)
    {
    };
}

/**
 * @brief Vypíše na standardní výstup tipy a přehled užitečných klávesových zkratek.
 *
 * Volá se jednou při startu emulátorového vlákna po inicializaci modulů.
 * Texty jsou anglicky a nepřekládají se (jádro emulátoru je bez
 * lokalizačních maker); řádky debuggeru jen v buildu s debuggerem.
 *
 * @post Na stdout jsou oddíly "Tips:" a "Some useful shortcut keys:".
 */
static void emulator_print_hint(void)
{

    printf("\nTips:\n");
    printf("   - use right-click on the emulator window for the Menu.\n");
    printf("   - press F10 (or left Alt + left-click on the emulator window) for the Overlay Menu:\n");
    printf("     quick disk and tape swapping, display and sound settings - handy in fullscreen.\n");
    printf("   - ImGui window sizes and positions are stored in mz800emu-imgui.ini\n");

    printf("\nSome useful shortcut keys:\n");

    printf("   Alt + C                - virtual CMT\n");
    printf("   Alt + K                - virtual keyboard\n");

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
    printf("   Alt + D                - debugger\n");
    printf("   Alt + B                - breakpoints\n");
    printf("   Alt + E                - memory browser\n");
#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */

    printf("   Alt + M                - switch MAX / (NORMAL or CUSTOM) speed\n");
    printf("   Alt + Shift + M        - switch CUSTOM / (NORMAL or MAX) speed\n");
    printf("   Alt + N                - set NORMAL speed\n");

    printf("   Alt + [Up/Dwn]         - inc. / dec. CUSTOM speed by 1 %%\n");
    printf("   Alt + Shift + [Up/Dwn] - inc. / dec. CUSTOM speed by 10 %%\n");
    printf("   Alt + [PgUp/PgDwn]     - inc. / dec. CUSTOM speed by 100 %%\n");

    printf("   Alt + P                - switch Paused / Runnning\n");
    printf("   Alt + [1..4]           - mount FD image\n"); // Pokud je FDC odpojeno, tak se automaticky zapne WD279x
    printf("   Alt + Shift + [1..4]   - umount FD image\n");
#ifdef __APPLE__
    /* ImGui na macOS prohazuje Cmd a Ctrl (io.ConfigMacOSXBehaviors) */
    printf("   Alt + Cmd + Enter      - switch fullscreen\n");
#else
    printf("   Alt + Ctrl + Enter     - switch fullscreen\n");
#endif
    printf("   F10                    - open / close the Overlay Menu\n");

#ifdef WINDOWS
    if (IsDebuggerPresent())
    {
        printf("   F11, F12               - reset\n");
    }
    else
    {
        printf("   F12                    - reset\n");
    };
#else  /* WINDOWS */
    printf("   F12                    - reset\n");
#endif /* !WINDOWS */

    printf("\n");
}

/**
 * @brief Vynuluje g_emulator a zaregistruje a načte sekci konfigurace [EMULATOR].
 *
 * Klíč development_mode (BOOL) je vázaný na pole typu bool přes
 * cfgelement_bind_bool(): čtení zapíše jen toto pole a uloží se 0 nebo 1
 * (vazba jako int by četla a přepisovala i sousední pole st_EMULATOR).
 *
 * @pre g_cfgmain existuje (cfgmain_init()); volá se jednou na emulátorovém vlákně.
 * @post g_emulator.development_mode podle konfigurace, ostatní pole g_emulator nulová.
 */
static void emulator_init(void)
{
    memset(&g_emulator, 0, sizeof(st_EMULATOR));

    CFGMOD *cmod = cfgroot_register_new_module(g_cfgmain, "EMULATOR");
    CFGELM *elm;

    elm = cfgmodule_register_new_element(cmod, "development_mode", CFGENTYPE_BOOL, false);

    /* pole je bool: vazba jako int by ukládala i sousední show_demo_window (257) */
    cfgelement_bind_bool(elm, &g_emulator.development_mode);

    cfgmodule_parse(cmod);
    cfgmodule_propagate(cmod);
}

/**
 * @brief Tělo emulátorového vlákna: čekání na rozběh, inicializace, hlavní smyčka.
 *
 * Postup:
 * 1. Čeká pod g_iface_video->is_initialized_mutex, dokud hlavní vlákno
 *    nerozběhne sdlapp_run() (callback rozběhu nastaví is_initialized
 *    a signalizuje is_initialized_cond, viz iface_video_init()), nebo
 *    dokud není vyžádáno ukončení (sdlapp_quit()). Časový limit 1 s je jen
 *    pojistka pro případ, že callback zaregistrovaný není.
 * 2. Inicializuje emulátor (moduly konfigurace, platforma, snapshot,
 *    měření, volby --speed a --maxspeed-bench) - vždy, i když bylo
 *    ukončení vyžádáno už v kroku 1.
 * 3. Bylo-li ukončení vyžádáno (quit_requested nebo hlavní smyčka
 *    neběží), skončí přes emulator_quit(EXIT_SUCCESS): běžný úklid
 *    a sběr konfigurace jádra (cfgmain_exit_core()); INI pak celé zapíše
 *    hlavní vlákno (cfgmain_exit_finish()). Jinak mzarch_main().
 *
 * Konec emulace (emulator_quit(), emulator_quit_with_code()) se vrací
 * longjmp() do setjmp() na začátku této funkce.
 *
 * @param ptr Nepoužito.
 * @return Ukazatel na g_emulator_exit_value (návratový kód procesu).
 * @pre g_sdlapp a g_iface_video existují (iface_init()); spouští se jednou
 *      za život procesu jako samostatné vlákno, hlavní vlákno potom volá
 *      sdlapp_run().
 * @note Synchronizace: is_initialized se čte a mění jen pod
 *       is_initialized_mutex; příznaky running a quit_requested g_sdlapp se
 *       čtou bez zámku (jako v celé smyčce emulátoru); quit_requested se po
 *       nastavení na TRUE už nikdy nevrací na FALSE.
 */
gpointer emulator_thread(gpointer ptr)
{
    (void)ptr;

    if (setjmp(jumpBuffer) == 0)
    {
        // Tady se dostaneme pouze pri prvnim volani

        // g_print("%s() - Start\n", __func__);

        APP_MUTEX_LOCK(g_iface_video->is_initialized_mutex);
        if (!g_iface_video->is_initialized)
        {
            g_print("%s() - Waiting for video interface initialization...\n", __func__);
            /* Čeká se na rozběh hlavní smyčky (sdlapp_run()): ohlásí ho
             * callback iface_video_main_loop_started() (is_initialized +
             * signál), takže vlákno se rozběhne hned. Časový limit je jen
             * pojistka pro případ, že callback zaregistrovaný není (pak
             * rozhodne running). Smyčka musí vyskočit i při vyžádaném
             * ukončení (sdlapp_quit před rozběhem sdlapp_run): running
             * a "quit požadován" jsou jinak nerozlišitelné (oba FALSE). */
            while ((!g_iface_video->is_initialized) && (!sdlapp_is_running(g_sdlapp)) && (!sdlapp_is_quit_requested(g_sdlapp)))
            {
                APP_COND_WAIT_TIMEOUT_MS(g_iface_video->is_initialized_cond, g_iface_video->is_initialized_mutex, 1000);
            };

            if (sdlapp_is_quit_requested(g_sdlapp))
            {
                /* Ukončení vyžádáno ještě před inicializací emulátoru
                 * (např. MCP shutdown hned po hello). Inicializace níže
                 * se přesto dokončí a vlákno skončí normálně přes
                 * emulator_quit() (viz konec inicializace): jen tak se
                 * zaregistrují všechny moduly konfigurace a INI se uloží
                 * celé (cfgmain_exit_core() zde, zápis cfgmain_exit_finish()
                 * na hlavním vlákně), stejně jako při ukončení po
                 * startu. Dřív vlákno skončilo bez inicializace a INI
                 * se neuložilo. */
                g_print("%s() - Exit request detected before init, finishing init first\n", __func__);            }
            else
            {
                g_print("%s() - Video interface initialized!\n", __func__);
            };
        };
        APP_MUTEX_UNLOCK(g_iface_video->is_initialized_mutex);

        emulator_init();
        display_init();

        version_check_init();

        // inicializace callbacku pro generic driver
        file_driver_init();
        memory_driver_init();

        replay_init();
        mzarch_platform_fn_init();
        snapshot_init();
        videorec_init();
        emulator_print_hint();
        if (g_iface_video_callbacks->set_window_focus)
        {
            g_iface_video_callbacks->set_window_focus();
        }
        else
        {
            WARN("Video: set window focus - callback is not implemented\n");
        };

        emulator_measuring_init();

        /* --speed <procenta|max>: počáteční rychlost emulace. Hodnota byla
         * ověřena už v main() (neplatná = ukončení před startem emulátoru).
         * `max` zapne MAX SPEED, číslo nastaví vlastní rychlost v % (100 =
         * normální). Aplikuje se PŘED --maxspeed-bench, takže ten při
         * souběhu vždy vyhrává (benchmark měří MAX SPEED); souběh s jinou
         * hodnotou než `max` se hlásí varováním. */
        if (sdlapp_option_present("--speed"))
        {
            bool speed_max = false;
            int speed_percent = 100;
            if (customspeed_parse_cli_value(sdlapp_option_value("--speed"), &speed_max, &speed_percent))
            {
                if (speed_max)
                {
                    emulator_max_speed(true);
                }
                else
                {
                    customspeed_set_request(speed_percent);
                    emulator_max_speed(false);
                    if (sdlapp_option_present("--maxspeed-bench"))
                    {
                        fprintf(stderr, "Warning: --speed %d is overridden by --maxspeed-bench (MAX SPEED)\n", speed_percent);
                    };
                };
            };
        };

        /* --maxspeed-bench: headless A/B režim - spusť v MAX SPEED a nech
         * sampling thread periodicky tisknout report na konzoli. */
        if (sdlapp_option_present("--maxspeed-bench"))
        {
            g_emulator_measuring.maxspeed.console_output_enabled = true;
            emulator_max_speed(true);
        };

        /* Ukončení vyžádané před inicializací nebo během ní: konec hned,
         * běžnou cestou (úklid, uložení INI, longjmp zpět sem). Kontrola
         * quit_requested je nutná: sdlapp_run() po dřívějším sdlapp_quit()
         * nastaví running zase na TRUE, takže kontrola running
         * v mzarch_main() by ukončení nepoznala. */
        if (sdlapp_is_quit_requested(g_sdlapp) || !sdlapp_is_running(g_sdlapp))
        {
            emulator_quit(EXIT_SUCCESS);
        };

        /* paměť, ROM a periferie jsou připravené: vlákno UI smí číst regiony přímo */
        g_atomic_int_set(&s_emulator_initialized, 1);
        mzarch_main();
    }
    else
    {
        // Tady se dostaneme pri navratu z mz800_main_quit()
        // printf("%s() - end\n", __func__);
    }

    // printf("%s():%d - end done!\n", __func__, __LINE__);
    return &g_emulator_exit_value;
}

void emulator_switch_to_normal_speed(void)
{
    customspeed_store_speed();
    customspeed_set_request(100);
    emulator_max_speed(false);
}

void emulator_switch_to_custom_speed(void)
{
    customspeed_restore_speed();
    emulator_max_speed(false);
}

/**
 * @brief Přepne MAX SPEED bez ohledu na původce (společné jádro).
 *
 * Nastaví g_emulator.max_speed, vypíše novou rychlost na stdout, aktualizuje
 * měření MAX SPEED benchmarku a stav audio bufferu. Příznak max_speed_boost
 * neřeší - to dělají volající (emulator_max_speed, emulator_max_speed_boost).
 *
 * @param value true = MAX SPEED, false = normální/vlastní rychlost.
 */
static void emulator_max_speed_apply(bool value)
{
    value = (value) ? true : false;
    if (value == g_emulator.max_speed)
        return;

    g_emulator.max_speed = value;

    if (EMULATOR_TEST_MAX_SPEED)
    {
        printf("Max emulation speed.\n");
    }
    else
    {
        emulator_measuring_frame_timing_reset();

        if (CUSTOMSPEED_TEST_SPEED_100)
        {
            printf("Normal emulation speed.\n");
        }
        else
        {
            customspeed_print();
        };
    };

    // MAX SPEED benchmark: otevři/uzavři měřený segment podle nové rychlosti
    emulator_measuring_maxspeed_update_segment();

    iface_audio_update_buffer_state();
}

/* Doxygen viz emulator.h. */
void emulator_max_speed(bool value)
{
    /* O rychlosti rozhodl uživatel - automatika ji už nesmí vypnout. */
    g_emulator.max_speed_boost = false;
    emulator_max_speed_apply(value);
}

/* Doxygen viz emulator.h. */
void emulator_max_speed_boost(bool value)
{
    if (value)
    {
        if (g_emulator.max_speed)
            return; /* běží už (uživatelská nebo dřívější automatická) */
        g_emulator.max_speed_boost = true;
        emulator_max_speed_apply(true);
        return;
    };

    if (!g_emulator.max_speed_boost)
        return; /* MAX SPEED nezapnula automatika - nesahat */
    g_emulator.max_speed_boost = false;
    emulator_max_speed_apply(false);
}

void emulator_pause(bool value)
{
    value = (value) ? true : false;

    if (value == g_emulator.paused)
        return;

    if (value)
    {
        emulator_measuring_frame_timing_reset();
        MZ800_MAIN_SET_EVENT(MZEVENT_BREAK_EMULATION_PAUSED, 0);
    };

    g_emulator.paused = value;

    // MAX SPEED benchmark: pauza ukončuje měřený segment, unpauza jej (v MAX SPEED) obnoví
    emulator_measuring_maxspeed_update_segment();

    iface_audio_pause_emulation(g_emulator.paused);

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
    /* Zastavili jsme: dočasný breakpoint (Run to cursor, Step over,
     * MCP run_until_addr / step_out) platí jen do příští pauzy, ať ji
     * způsobil on sám, jiný breakpoint nebo uživatel. Dřív se mazal jen
     * s otevřeným oknem debuggeru, takže v headless MCP nebo se zavřeným
     * debuggerem zůstal v bpmap a každý další průchod adresou emulaci
     * znovu zastavil (mcp-inbox-fixes). */
    if (g_emulator.paused)
    {
        bptmap_reset_temporary_event();
        /* Zastavení na čase platí také jen do příští pauzy. */
        run_control_stop_at_clear();
    };
    if (TEST_DEBUGGER_ACTIVE)
    {
        if (!g_emulator.paused)
        {
            if (g_iface_video_callbacks->set_window_focus)
            {
                g_iface_video_callbacks->set_window_focus();
            }
            else
            {
                WARN("Video: set window focus - callback is not implemented\n");
            };
        };
    };
    if (!g_emulator.paused)
    {
        g_debugger.run_to_temporary_breakpoint = 0;
    };
#endif
}

const char *emulator_get_speed_status_as_text(void)
{
    if (EMULATOR_TEST_PAUSED)
        return _("PAUSED");

    if (EMULATOR_TEST_MAX_SPEED)
        return _("Max speed");

    if (!CUSTOMSPEED_TEST_SPEED_100)
        return _("Custom speed");

    return _("Normal speed");
}

/* Doxygen viz emulator.h. */
const char *emulator_get_mute_status_as_text(void)
{
    return iface_audio_get_mute() ? _("MUTED") : NULL;
}
