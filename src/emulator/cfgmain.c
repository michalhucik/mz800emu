/*
 * File:   cfgmain.c
 * Author: Michal Hucik <hucik@ordoz.com>
 *
 * Created on 15. září 2015, 13:54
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

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <errno.h>
#include <time.h>
#include <glib.h>
#include <SDL3/SDL.h>

#include "cfgmain.h"
#include "build_revision/build_revision.h"
#include "baseui/baseui.h"
#include "libs/sdlapp/sdlapp.h"
#include "libs/sdlapp/sdlapp_options.h"
#include "emulator/mzarch/mzarch_platform.h"
#include "emulator/mzarch/mzarch_config.h"
#include "snapshot/snapshot_config.h"
#include "videorec/videorec_config.h"
#include "screenshot/screenshot_config.h"
#include "audio_capture.h"
#include "i18n_lang.h"
#include "baseui/baseui_fchooser_lastdir.h"
#include "recent_media/recent_media.h"
#ifdef MZ800EMU_CFG_MCP_TCP_ENABLED
#include "mcp/mcp_config.h"
#endif

extern SdlApp *g_sdlapp;

struct st_CFGROOT *g_cfgmain;
bool g_cfgmain_ini_file_exists = false;

/** @brief true = načtené INI má `config_version = 1.0` (cfgmain_ini_has_legacy_rom_keywords()). */
static bool s_cfgmain_legacy_rom_keywords = false;

bool cfgmain_ini_has_legacy_rom_keywords(void)
{
    return s_cfgmain_legacy_rom_keywords;
}
const char *g_cfgmail_filename = NULL;

const char *g_build_date = __DATE__; // Formát: "MMM DD YYYY"
const char *g_build_time = __TIME__; // Formát: "HH:MM:SS"

const char *g_months[] = {
    "Jan", "Feb", "Mar", "Apr", "May", "Jun",
    "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};

const char *cfgmain_get_build_date(void)
{

    char month_str[4];
    int day, year, month = 0;

    sscanf(g_build_date, "%s %d %d", month_str, &day, &year);

    for (int i = 0; i < 12; i++)
    {
        if (strcmp(month_str, g_months[i]) == 0)
        {
            month = i + 1;
            break;
        };
    };

    static char build_date[] = "0000-00-00";
    snprintf(build_date, sizeof(build_date), "%04d-%02d-%02d", year, month, day);

    return build_date;
}

const char *cfgmain_get_build_datetime(void)
{

    char month_str[4];
    int day, year, month = 0;

    sscanf(g_build_date, "%s %d %d", month_str, &day, &year);

    for (int i = 0; i < 12; i++)
    {
        if (strcmp(month_str, g_months[i]) == 0)
        {
            month = i + 1;
            break;
        };
    };

    static char build_datetime[] = "0000-00-00 00:00:00";
    snprintf(build_datetime, sizeof(build_datetime), "%04d-%02d-%02d %s", year, month, day, g_build_time);

    return build_datetime;
}

char *cfgmain_create_timestamp(void)
{
    static char timestamp[] = "0000-00-00 00:00:00";
    time_t t;
    struct tm *tmp;

    t = time(NULL);
    tmp = localtime(&t);

    if (tmp == NULL)
    {
        fprintf(stderr, "%s():%d - localtime error: %s\n", __func__, __LINE__, strerror(errno));
        return timestamp;
    };

    if (strftime(timestamp, sizeof(timestamp), "%Y-%m-%d %H:%M:%S", tmp) == 0)
    {
        fprintf(stderr, "%s():%d - strftime error: %s\n", __func__, __LINE__, strerror(errno));
        return timestamp;
    };
    return timestamp;
}

void cfgmain_savecfg(void *m, void *data)
{
    (void)data;

    GString *str = g_string_new(NULL);
    g_string_printf(str, "%s Emulator", g_mzarch_full_name);
    cfgelement_set_text_value(cfgmodule_get_element_by_name((CFGMOD *)m, "This_is_Config_File_for"), str->str);
    g_string_free(str, TRUE);

    cfgelement_set_text_value(cfgmodule_get_element_by_name((CFGMOD *)m, "config_version"), CFGMAIN_CONFIG_VERSION);
    cfgelement_set_text_value(cfgmodule_get_element_by_name((CFGMOD *)m, "emulator_version"), CFGMAIN_EMULATOR_VERSION_TEXT);
    cfgelement_set_text_value(cfgmodule_get_element_by_name((CFGMOD *)m, "emulator_build_time"), cfgmain_get_build_datetime());
    cfgelement_set_text_value(cfgmodule_get_element_by_name((CFGMOD *)m, "config_creation_timestamp"), cfgmain_create_timestamp());
    cfgelement_set_text_value(cfgmodule_get_element_by_name((CFGMOD *)m, "config_creation_platform"), CFGMAIN_PLATFORM);
}

/**
 * @brief true = kořen g_cfgmain existuje a čeká na cfgmain_exit_finish().
 *
 * Nastavuje cfgmain_init(), shazuje cfgmain_exit_finish(); obojí hlavní
 * vlákno (v testech jediné vlákno).
 */
static bool s_cfgmain_alive = false;

/**
 * @brief 1 = vlákno emulátoru dokončilo sběr konfigurace jádra (cfgmain_exit_core()).
 *
 * Zapisuje vlákno emulátoru, čte hlavní vlákno po g_thread_join() (join je
 * bariéra, atomický přístup je pojistka). 0 po abnormálním konci: INI se
 * pak neukládá, jako dřív.
 */
static gint s_cfgmain_core_collected = 0;

/**
 * @brief Zámek uložení konfigurace.
 *
 * Drží ho sběr jádra (cfgmain_exit_core(), cfgmain_runtime_collect_core();
 * vlákno emulátoru) a sběr UI se zápisem za běhu (cfgmain_runtime_write();
 * vlákno UI). Chrání texty zachycené sběrem jádra před souběhem zápisu za
 * běhu se sběrem při ukončení. Uvnitř zámku se nečeká na jiné vlákno.
 */
static GMutex s_cfgmain_save_mutex;

/** @brief 1 = konfigurace se ruší (cfgmain_exit_finish()), požadavky na vlákno UI (cfgmain_ui_call()) se už nevykonávají. Atomicky. */
static gint s_cfgmain_ui_calls_closed = 0;

/* ---- Kontrolní záznam vláken háčků konfigurace (jen na vyžádání) ---- */

/** @brief Soubor kontrolního záznamu (NULL = záznam vypnutý, běžný stav). */
static FILE *s_cfgmain_audit_fp = NULL;
/** @brief Zámek zápisu do s_cfgmain_audit_fp (háčky volají dvě vlákna). */
static GMutex s_cfgmain_audit_mutex;
/** @brief Vlákno, které volalo cfgmain_init() (hlavní vlákno = vlákno UI). */
static GThread *s_cfgmain_audit_main_thread = NULL;

/**
 * @brief Pozorovatel háčků konfigurace: zapíše řádek kontrolního záznamu.
 *
 * Řádek: "<vlákno> <druh> <vlastník> <SEKCE>[/<klíč>]", kde vlákno je
 * "main" (vlákno, které volalo cfgmain_init(), tedy hlavní vlákno a vlákno
 * UI) nebo "other" (vlákno emulátoru a jiná), druh "prop", "save",
 * "modprop", "modsave", vlastník "ui" nebo "core".
 *
 * @param kind Druh háčku. @param owner Vlastník háčku.
 * @param module_name Sekce. @param element_name Klíč, nebo NULL.
 * @param data Nepoužito.
 * @note Volá se z vlákna, které háček volá; zápis chrání s_cfgmain_audit_mutex.
 */
static void cfgmain_audit_observer(en_CFGHOOK kind, en_CFGOWNER owner, const char *module_name, const char *element_name, void *data)
{
    (void)data;
    static const char *const kinds[] = {"prop", "save", "modprop", "modsave"};
    const char *thread = (g_thread_self() == s_cfgmain_audit_main_thread) ? "main" : "other";
    g_mutex_lock(&s_cfgmain_audit_mutex);
    if (s_cfgmain_audit_fp)
    {
        fprintf(s_cfgmain_audit_fp, "%s %s %s %s%s%s\n", thread, kinds[kind], (owner == CFGOWNER_UI) ? "ui" : "core", module_name,
                element_name ? "/" : "", element_name ? element_name : "");
        fflush(s_cfgmain_audit_fp);
    };
    g_mutex_unlock(&s_cfgmain_audit_mutex);
}

void cfgmain_audit_access(const char *kind, bool ui_owned, const char *module_name, const char *element_name)
{
    if (!s_cfgmain_audit_fp) /* běžný stav: záznam vypnutý (ukazatel se mění jen při startu a ukončení) */
        return;
    const char *thread = (g_thread_self() == s_cfgmain_audit_main_thread) ? "main" : "other";
    g_mutex_lock(&s_cfgmain_audit_mutex);
    if (s_cfgmain_audit_fp)
    {
        fprintf(s_cfgmain_audit_fp, "%s %s %s %s/%s\n", thread, kind, ui_owned ? "ui" : "core", module_name, element_name);
        fflush(s_cfgmain_audit_fp);
    };
    g_mutex_unlock(&s_cfgmain_audit_mutex);
}

/**
 * @brief Zapne kontrolní záznam, je-li nastavená proměnná prostředí.
 *
 * Proměnná CFGMAIN_THREAD_AUDIT_ENV nese cestu souboru (UTF-8); soubor se
 * založí znovu a každý háček konfigurace do něj zapíše řádek
 * (cfgmain_audit_observer()). Slouží testu "háčky modulů UI volá jen
 * vlákno UI" (tests/mcp/test_cfg_thread_owner.py); bez proměnné se nic
 * nenastavuje a háčky nic nehlásí.
 *
 * @pre Volá cfgmain_init() na hlavním vlákně, před prvním háčkem a před
 *      startem vlákna emulátoru.
 */
static void cfgmain_audit_init(void)
{
    const char *path = g_getenv(CFGMAIN_THREAD_AUDIT_ENV);
    if (!path || !path[0])
        return;
    s_cfgmain_audit_fp = baseui_tools_file_open(path, "w");
    if (!s_cfgmain_audit_fp)
    {
        fprintf(stderr, "%s(): can't open '%s': %s\n", __func__, path, strerror(errno));
        return;
    };
    s_cfgmain_audit_main_thread = g_thread_self();
    cfgroot_set_hook_observer(cfgmain_audit_observer, NULL);
}

/**
 * @brief Ukončí kontrolní záznam (zavře soubor); bez záznamu nic nedělá.
 * @pre Háčky konfigurace už žádné vlákno nevolá (po uložení INI).
 */
static void cfgmain_audit_exit(void)
{
    if (!s_cfgmain_audit_fp)
        return;
    cfgroot_set_hook_observer(NULL, NULL);
    g_mutex_lock(&s_cfgmain_audit_mutex);
    fclose(s_cfgmain_audit_fp);
    s_cfgmain_audit_fp = NULL;
    g_mutex_unlock(&s_cfgmain_audit_mutex);
}

void cfgmain_init(void)
{
    /* Kontrolní záznam vláken háčků (jen s proměnnou prostředí), před prvním háčkem. */
    cfgmain_audit_init();

    /* CLI option --config přebíjí default (cfg-dir/mz<arch>emu.ini). */
    const char *opt_config = sdlapp_option_value("--config");
    if (opt_config) {
        g_cfgmail_filename = g_strdup(opt_config);
    } else {
        GString *str = g_string_new(NULL);
        g_string_printf(str, "%semu.ini", g_mzarch_platform_name);
        char *rel = g_string_free(str, FALSE);
        g_cfgmail_filename = sdlapp_paths_resolve_cfg(g_sdlapp->paths, rel);
        g_free(rel);
    }

    g_cfgmain = cfgroot_new(g_cfgmail_filename);
    s_cfgmain_alive = true;
    g_atomic_int_set(&s_cfgmain_core_collected, 0);
    g_atomic_int_set(&s_cfgmain_ui_calls_closed, 0);

    CFGMOD *cmod = cfgroot_register_new_module(g_cfgmain, "CFGMAIN");

    cfgmodule_set_save_cb(cmod, &cfgmain_savecfg, NULL);

    cfgmodule_register_new_element(cmod, "This_is_Config_File_for", CFGENTYPE_TEXT, "");
    cfgmodule_register_new_element(cmod, "config_version", CFGENTYPE_TEXT, "");
    cfgmodule_register_new_element(cmod, "emulator_version", CFGENTYPE_TEXT, "");
    cfgmodule_register_new_element(cmod, "emulator_build_time", CFGENTYPE_TEXT, "");
    cfgmodule_register_new_element(cmod, "config_creation_timestamp", CFGENTYPE_TEXT, "");
    cfgmodule_register_new_element(cmod, "config_creation_platform", CFGENTYPE_TEXT, "");

    if (EXIT_SUCCESS == cfgmodule_parse(cmod))
    {
        g_cfgmain_ini_file_exists = true;
        /* verze formátu načteného INI (savecfg ji při ukládání přepíše aktuální) */
        const char *cfg_version = cfgelement_get_text_value(cfgmodule_get_element_by_name(cmod, "config_version"));
        /* Posun jmen ROM zapisoval až kód s dynamickou tabulkou ROM (od
         * 2026-03-08); starší verze psaly formát 1.0 se správnými jmény. Čas
         * sestavení je "RRRR-MM-DD hh:mm:ss", porovnání řetězců stačí. */
        const char *cfg_build = cfgelement_get_text_value(cfgmodule_get_element_by_name(cmod, "emulator_build_time"));
        s_cfgmain_legacy_rom_keywords = (cfg_version && (0 == strcmp(cfg_version, "1.0"))
                                         && cfg_build && (strcmp(cfg_build, CFGMAIN_LEGACY_ROM_KEYWORDS_SINCE) >= 0));
        printf("INFO: restore configuration from %s\n", g_cfgmail_filename);
    }
    else
    {
        printf("INFO: create new configuration file %s\n", g_cfgmail_filename);
    };

    /* Registrace snapshot konfigurace */
    snapshot_config_init();

    /* Registrace konfigurace video záznamu (sekce [VIDEOREC]) */
    videorec_config_init();

    /* Registrace nastavení screenshotu z GUI (sekce [SCREENSHOT]) */
    screenshot_config_init();

    /* Registrace výběru souborů zachycení zvuku z GUI a CLI (sekce [AUDIO_CAPTURE]) */
    audio_capture_config_init();

    /* Registrace paměti adresářů dialogu pro výběr souboru (sekce [FILECHOOSER]) */
    baseui_fchooser_lastdir_config_init();
    /* Cesty dialogu mění a čte UI (výběr souboru na vlákně UI): háčky sekce
     * patří vlastníkovi UI. Registrace proběhla s výchozím vlastníkem, proto
     * se přeznačí zde (baseui o vlastnících neví). */
    {
        CFGMOD *fmod = cfgroot_get_module_by_name(g_cfgmain, "FILECHOOSER");
        if (fmod)
            cfgmodule_assign_owner(fmod, CFGOWNER_UI);
    }

    /* Registrace historie naposledy vložených médií (sekce [RECENT_MEDIA]);
     * musí být načtená dřív, než zařízení při startu vloží média z příkazové řádky */
    recent_media_config_init();

    /* Běh bez okna (--headless; --mcp-pipe si --headless doplňuje sám,
     * mcp_pipe_main()): média z příkazové řádky nevkládá uživatel u okna,
     * ale skript. Zápis do historie proto zůstává pozastavený po celý běh
     * (záměrně bez párového recent_media_resume()), aby skriptované běhy
     * neplnily uživateli pruh Recent media. Načtená historie se nemění. */
    if (sdlapp_option_present("--headless"))
    {
        recent_media_suspend();
    };

    /* Registrace jazykové konfigurace */
    i18n_lang_config_init();

#ifdef MZ800EMU_CFG_MCP_TCP_ENABLED
    /* Registrace MCP konfigurace (V0.B.4 - sekce [MCP] s 4 klíči:
     * tcp_port, bind_address, profile, auto_start_tcp). Vyžaduje
     * MCP TCP backend (NO_MCP_TCP=0). */
    mcp_config_init();
#endif
}

void cfgmain_exit_core(void)
{
    /* Zámek uložení: zápis INI za běhu (cfgmain_runtime_write() na vlákně
     * UI) čte texty zachycené sběrem jádra a po zápisu je zahazuje; sběr při
     * ukončení proto počká, až případný zápis doběhne. */
    g_mutex_lock(&s_cfgmain_save_mutex);
    /* CLI option --no-save-ini potlačí finální save .ini souboru. Použití pro
     * dočasné session - např. otestovat nastavení bez persistence. */
    if (!sdlapp_option_present("--no-save-ini"))
    {
        cfgroot_collect(g_cfgmain, CFGOWNER_CORE);
    }
    g_atomic_int_set(&s_cfgmain_core_collected, 1);
    g_mutex_unlock(&s_cfgmain_save_mutex);
}

void cfgmain_runtime_collect_core(void)
{
    g_mutex_lock(&s_cfgmain_save_mutex);
    if (!g_atomic_int_get(&s_cfgmain_core_collected))
        cfgroot_collect(g_cfgmain, CFGOWNER_CORE);
    g_mutex_unlock(&s_cfgmain_save_mutex);
}

bool cfgmain_runtime_write(void)
{
    bool written = false;
    g_mutex_lock(&s_cfgmain_save_mutex);
    /* Po sběru při ukončení se nezapisuje: zápis by zahodil texty, které
     * čekají na cfgmain_exit_finish(). */
    if (s_cfgmain_alive && !g_atomic_int_get(&s_cfgmain_core_collected))
    {
        cfgroot_collect(g_cfgmain, CFGOWNER_UI);
        cfgroot_write(g_cfgmain);
        written = true;
    };
    g_mutex_unlock(&s_cfgmain_save_mutex);
    return written;
}

/* ---- Požadavek na vlákno UI (cfgmain_ui_call()) ---- */

/** @brief Stav požadavku na vlákno UI. */
typedef enum en_CFGMAIN_UI_JOB_STATE
{
    CFGMAIN_UI_JOB_PENDING = 0, /**< Zařazený, hlavní vlákno ho ještě nevyzvedlo */
    CFGMAIN_UI_JOB_RUNNING,     /**< Hlavní vlákno právě vykonává funkci */
    CFGMAIN_UI_JOB_DONE,        /**< Funkce se vykonala */
    CFGMAIN_UI_JOB_CANCELED     /**< Zrušený volajícím (limit, ukončení) nebo odmítnutý po cfgmain_exit_finish(); funkce se nevykoná */
} en_CFGMAIN_UI_JOB_STATE;

/**
 * @brief Požadavek na vlákno UI.
 *
 * Vlastní ho společně volající a callback SDL (počet odkazů refs, uvolní
 * ten, kdo odkaz pustí poslední): volající smí po zrušení odejít dřív,
 * než hlavní vlákno callback zavolá.
 *
 * @invariant state mění jen držitel mutex; fn a data se čtou jen ve stavu
 *            RUNNING (volající do té doby čeká, data jsou platná).
 */
typedef struct st_CFGMAIN_UI_JOB
{
    GMutex mutex;                  /**< Zámek stavu */
    GCond cond;                    /**< Signál změny stavu pro volajícího */
    en_CFGMAIN_UI_JOB_STATE state; /**< Stav požadavku */
    gint refs;                     /**< Počet odkazů (atomicky) */
    cfgmain_ui_call_fn_t fn;       /**< Funkce k vykonání na vlákně UI */
    void *data;                    /**< Data volajícího pro fn */
} st_CFGMAIN_UI_JOB;

/**
 * @brief Pustí odkaz na požadavek, poslední odkaz ho uvolní.
 * @param job Požadavek.
 */
static void cfgmain_ui_job_unref(st_CFGMAIN_UI_JOB *job)
{
    if (!g_atomic_int_dec_and_test(&job->refs))
        return;
    g_mutex_clear(&job->mutex);
    g_cond_clear(&job->cond);
    g_free(job);
}

/**
 * @brief Callback SDL_RunOnMainThread(): vykoná požadavek na hlavním vlákně.
 *
 * Zrušený požadavek a požadavek po cfgmain_exit_finish() nevykoná.
 *
 * @param userdata Požadavek (st_CFGMAIN_UI_JOB *), callback drží jeden odkaz.
 * @note Hlavní vlákno, uvnitř zpracování událostí SDL.
 */
static void SDLCALL cfgmain_ui_job_run(void *userdata)
{
    st_CFGMAIN_UI_JOB *job = (st_CFGMAIN_UI_JOB *)userdata;
    g_mutex_lock(&job->mutex);
    if (job->state == CFGMAIN_UI_JOB_PENDING)
    {
        if (g_atomic_int_get(&s_cfgmain_ui_calls_closed))
        {
            job->state = CFGMAIN_UI_JOB_CANCELED;
        }
        else
        {
            job->state = CFGMAIN_UI_JOB_RUNNING;
            g_mutex_unlock(&job->mutex);
            job->fn(job->data);
            g_mutex_lock(&job->mutex);
            job->state = CFGMAIN_UI_JOB_DONE;
        };
        g_cond_broadcast(&job->cond);
    };
    g_mutex_unlock(&job->mutex);
    cfgmain_ui_job_unref(job);
}

bool cfgmain_ui_call(cfgmain_ui_call_fn_t fn, void *data, int timeout_ms)
{
    if (!fn || g_atomic_int_get(&s_cfgmain_ui_calls_closed))
        return false;
    if (SDL_IsMainThread())
    {
        fn(data);
        return true;
    };

    st_CFGMAIN_UI_JOB *job = g_new0(st_CFGMAIN_UI_JOB, 1);
    g_mutex_init(&job->mutex);
    g_cond_init(&job->cond);
    job->state = CFGMAIN_UI_JOB_PENDING;
    job->fn = fn;
    job->data = data;
    g_atomic_int_set(&job->refs, 2); /* volající a callback */

    if (!SDL_RunOnMainThread(cfgmain_ui_job_run, job, false))
    {
        fprintf(stderr, "%s(): SDL_RunOnMainThread failed: %s\n", __func__, SDL_GetError());
        cfgmain_ui_job_unref(job); /* odkaz callbacku, který se nezavolá */
        cfgmain_ui_job_unref(job);
        return false;
    };

    const gint64 deadline = (timeout_ms > 0) ? g_get_monotonic_time() + (gint64)timeout_ms * 1000 : 0;
    g_mutex_lock(&job->mutex);
    while (job->state == CFGMAIN_UI_JOB_PENDING)
    {
        const gint64 now = g_get_monotonic_time();
        if ((deadline && now >= deadline) || sdlapp_is_quit_requested(g_sdlapp))
        {
            /* hlavní vlákno požadavek nevyzvedlo: zrušit, callback ho pak přeskočí */
            job->state = CFGMAIN_UI_JOB_CANCELED;
            break;
        };
        /* krátké úseky: ukončení aplikace čekajícího nebudí */
        gint64 until = now + 20 * 1000;
        if (deadline && until > deadline)
            until = deadline;
        g_cond_wait_until(&job->cond, &job->mutex, until);
    };
    while (job->state == CFGMAIN_UI_JOB_RUNNING)
        g_cond_wait(&job->cond, &job->mutex);
    const bool done = (job->state == CFGMAIN_UI_JOB_DONE);
    g_mutex_unlock(&job->mutex);
    cfgmain_ui_job_unref(job);
    return done;
}

void cfgmain_exit_finish(void)
{
    if (!s_cfgmain_alive)
        return; /* cfgmain_init() neproběhla, nebo už uklizeno */
    /* Od teď se žádný požadavek na vlákno UI nevykoná (i kdyby ho SDL
     * zavolala až při SDL_Quit()): kořen i stav UI zanikají. */
    g_atomic_int_set(&s_cfgmain_ui_calls_closed, 1);
    s_cfgmain_alive = false;
    if (g_atomic_int_get(&s_cfgmain_core_collected) && !sdlapp_option_present("--no-save-ini"))
    {
        cfgroot_collect(g_cfgmain, CFGOWNER_UI);
        cfgroot_write(g_cfgmain);
    }
    cfgmain_audit_exit();
    cfgroot_destroy(g_cfgmain);
    if (g_cfgmail_filename)
    {
        g_free((char *)g_cfgmail_filename);
        g_cfgmail_filename = NULL;
    };
}

void cfgmain_exit(void)
{
    cfgmain_exit_core();
    cfgmain_exit_finish();
}

uint32_t cfgmain_get_version_uint32(void)
{

    static uint32_t version = 0;
    if (version)
        return version;

    char *src = CFGMAIN_EMULATOR_VERSION_NUM_STRING;

    int i;
    int src_len = strlen(CFGMAIN_EMULATOR_VERSION_NUM_STRING);
    int start = 0;
    int byte = 3;

    for (i = 0; i <= src_len; i++)
    {
        if ((src[i] == '.') || (src[i] == 0x00))
        {
            if (byte < 0)
            {
                fprintf(stderr, "%s():%d - Bad version string '%s'\n", __func__, __LINE__, CFGMAIN_EMULATOR_VERSION_NUM_STRING);
                version = 0;
                return 0;
            };
            int len = i - start;
            char *buff = (char *)baseui_tools_mem_alloc0(len + 1);
            strncpy(buff, &src[start], len);
            start = i + 1;
            uint32_t value = atoi(buff);
            baseui_tools_mem_free(buff);
            version += (value & 0xff) * (1 << (byte * 8));
            byte--;
        };
    };

    return version;
}
