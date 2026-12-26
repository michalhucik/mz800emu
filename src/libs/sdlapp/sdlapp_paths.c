/**
 * @file   sdlapp_paths.c
 * @brief  Implementace HOME / CFG / WORK directory pro SDL3 aplikace.
 *
 * Detekce binary dir:
 * - Windows: @c GetModuleFileNameW (UTF-16, převod na UTF-8 přes glib)
 * - Linux:   @c /proc/self/exe symlink přes @c readlink
 * - macOS:   @c _NSGetExecutablePath a @c realpath
 *
 * Na macOS se navíc rozpozná aplikace `.app` (sdlapp_paths_macos_bundle()):
 * zdroje programu jsou pak ve složce @c Contents/Resources a nastavení
 * i výstupy v uživatelské složce aplikace, protože zápis do `.app` by
 * porušil její podpis.
 *
 * Path resolution používá @c g_path_is_absolute pro detekci absolutních
 * cest (cross-platform), výsledek sestaví přes @c g_build_filename.
 *
 * @par Licence:
 * GPLv3
 */

#include "sdlapp_paths.h"
#include "sdlapp_options.h"

#include <glib.h>
#include <glib/gstdio.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#include <limits.h>
#endif

#ifdef __APPLE__
#include <mach-o/dyld.h>
#include <stdint.h>
#include <stdlib.h>
#endif

/** @brief Konec složky programu uvnitř aplikace `.app` na macOS. */
#define SDLAPP_PATHS_BUNDLE_SUFFIX ".app/Contents/MacOS"

/** @brief Složka s nastavením aplikací v domovské složce uživatele na macOS. */
#define SDLAPP_PATHS_MACOS_SUPPORT "Library/Application Support"

/* ----------------------------------------------------------------------------
 * Detekce cesty k běžící binárce.
 * Vrací newly-allocated absolute path (g_free), nebo NULL při selhání.
 * ---------------------------------------------------------------------------- */
#ifdef _WIN32
static char *detect_executable_path_win32(void)
{
    /* Windows má cesty potenciálně delší než MAX_PATH s long path support.
     * Začneme s rozumnou velikostí a v případě truncation rozšíříme. */
    DWORD bufsize = 1024;
    wchar_t *wbuf = NULL;
    DWORD len;

    while (1) {
        wbuf = g_malloc(bufsize * sizeof(wchar_t));
        len = GetModuleFileNameW(NULL, wbuf, bufsize);
        if (len == 0) {
            /* Selhání API */
            g_free(wbuf);
            return NULL;
        }
        if (len < bufsize - 1) {
            /* Plná cesta načtená */
            break;
        }
        /* Truncated — zvětšit buffer a zkusit znovu */
        g_free(wbuf);
        bufsize *= 2;
        if (bufsize > 32768) {
            /* Pojistka — Windows MAX path s long path support je 32767 */
            return NULL;
        }
    }

    /* Konverze UTF-16 → UTF-8 */
    GError *err = NULL;
    char *utf8 = g_utf16_to_utf8((const gunichar2 *)wbuf, len, NULL, NULL, &err);
    g_free(wbuf);
    if (!utf8) {
        if (err) {
            g_warning("sdlapp_paths: g_utf16_to_utf8 failed: %s", err->message);
            g_error_free(err);
        }
        return NULL;
    }
    return utf8;
}
#elif defined(__APPLE__)
/**
 * @brief Cesta běžícího programu na macOS.
 *
 * @c /proc tu není. Cestu dá @c _NSGetExecutablePath() a @c realpath() z ní
 * odstraní symbolické odkazy a části `..`, aby šla rozpoznat aplikace `.app`.
 *
 * @return Nový řetězec (g_free), nebo NULL při selhání.
 */
static char *detect_executable_path_macos(void)
{
    uint32_t size = 0;
    (void)_NSGetExecutablePath(NULL, &size); /* s nulovou velikostí jen ohlásí potřebnou */
    if (size == 0) {
        return NULL;
    }
    char *buf = g_malloc(size);
    if (_NSGetExecutablePath(buf, &size) != 0) {
        g_free(buf);
        return NULL;
    }
    char *real = realpath(buf, NULL);
    g_free(buf);
    if (!real) {
        return NULL;
    }
    char *out = g_strdup(real);
    free(real);
    return out;
}
#else
static char *detect_executable_path_linux(void)
{
    /* /proc/self/exe je symlink na běžící binárku. readlink vrací počet
     * zapsaných bajtů bez NUL terminator. */
    char buf[PATH_MAX + 1];
    ssize_t len = readlink("/proc/self/exe", buf, PATH_MAX);
    if (len <= 0) {
        return NULL;
    }
    buf[len] = '\0';
    return g_strdup(buf);
}
#endif

/**
 * @brief Zjistí cestu běžícího programu podle systému.
 *
 * @return Nový řetězec s absolutní cestou (g_free), nebo NULL při selhání —
 *         volající pak použije pracovní adresář.
 */
static char *detect_executable_path(void)
{
#ifdef _WIN32
    return detect_executable_path_win32();
#elif defined(__APPLE__)
    return detect_executable_path_macos();
#else
    return detect_executable_path_linux();
#endif
}

bool sdlapp_paths_macos_bundle(const char *exe_path, char **resources_dir, char **app_name)
{
    if (resources_dir) *resources_dir = NULL;
    if (app_name) *app_name = NULL;
    if (!exe_path) {
        return false;
    }

    /* Cesty macOS mají jen lomítka; funkce je čistě řetězcová, aby ji šlo
     * testovat na všech systémech. */
    const char *slash = strrchr(exe_path, '/');
    if (!slash || slash[1] == '\0') {
        return false;
    }
    const size_t dir_len = (size_t)(slash - exe_path);
    const size_t suffix_len = strlen(SDLAPP_PATHS_BUNDLE_SUFFIX);
    /* před příponou musí být aspoň jeden znak jména aplikace, který není lomítko */
    if (dir_len <= suffix_len
        || strncmp(exe_path + dir_len - suffix_len, SDLAPP_PATHS_BUNDLE_SUFFIX, suffix_len) != 0
        || exe_path[dir_len - suffix_len - 1] == '/') {
        return false;
    }

    if (resources_dir) {
        /* <aplikace>.app/Contents + /Resources */
        char *contents = g_strndup(exe_path, dir_len - strlen("/MacOS"));
        *resources_dir = g_strconcat(contents, "/Resources", NULL);
        g_free(contents);
    }
    if (app_name) {
        *app_name = g_strdup(slash + 1);
    }
    return true;
}

char *sdlapp_paths_macos_support_dir(const char *user_home, const char *app_name)
{
    if (!user_home || !user_home[0] || !app_name || !app_name[0]) {
        return NULL;
    }
    const char *sep = g_str_has_suffix(user_home, "/") ? "" : "/";
    return g_strconcat(user_home, sep, SDLAPP_PATHS_MACOS_SUPPORT "/", app_name, NULL);
}

/* ----------------------------------------------------------------------------
 * Public API
 * ---------------------------------------------------------------------------- */

SdlAppPaths *sdlapp_paths_new(void)
{
    SdlAppPaths *paths = g_malloc0(sizeof(SdlAppPaths));

    /* HOME_DIR: adresář binárky bez koncového oddělovače, fallback CWD při selhání */
    char *exe_path = detect_executable_path();
    if (exe_path) {
        paths->home_dir = g_path_get_dirname(exe_path);
    } else {
        paths->home_dir = g_get_current_dir();
        g_warning("sdlapp_paths: binary dir detection failed, fallback to CWD: %s",
                  paths->home_dir);
    }

    /* CFG_DIR a DATA_DIR: default = HOME_DIR */
    paths->cfg_dir = g_strdup(paths->home_dir);
    paths->data_dir = g_strdup(paths->home_dir);

    /* WORK_DIR: CWD při spuštění */
    paths->work_dir = g_get_current_dir();

#ifdef __APPLE__
    /* Aplikace `.app`: zdroje jsou v Contents/Resources. Do aplikace se
     * nezapisuje (porušil by se podpis), nastavení a výstupy proto patří do
     * uživatelské složky aplikace. Program přeložený mimo `.app` se chová
     * jako v Linuxu. */
    char *resources = NULL;
    char *app_name = NULL;
    if (sdlapp_paths_macos_bundle(exe_path, &resources, &app_name)) {
        g_free(paths->home_dir);
        paths->home_dir = resources;
        resources = NULL;

        char *support = sdlapp_paths_macos_support_dir(g_get_home_dir(), app_name);
        if (support && g_mkdir_with_parents(support, 0755) == 0) {
            g_free(paths->cfg_dir);
            g_free(paths->data_dir);
            paths->cfg_dir = g_strdup(support);
            paths->data_dir = g_strdup(support);
        } else {
            g_warning("sdlapp_paths: cannot create the settings folder %s, using %s",
                      support ? support : "(unknown)", paths->cfg_dir);
        }
        g_free(support);

        /* Z Finderu je pracovní adresář kořen disku: nedá se do něj zapisovat
         * a jako výchozí složka dialogů je k ničemu. */
        if (g_strcmp0(paths->work_dir, "/") == 0) {
            g_free(paths->work_dir);
            paths->work_dir = g_strdup(g_get_home_dir());
        }
    }
    g_free(resources);
    g_free(app_name);
#endif
    g_free(exe_path);

    /* CLI overrides — sdlapp_option_value vrací NULL, pokud option nebyl předán.
     * Pokud je předaná hodnota relativní, ponecháme ji jak je (resolve_*
     * funkce ji pak přiloží k base — ale CLI override by neměla být relativní).
     * Pro jistotu logujeme warning u relativní cesty. */
    const char *opt_home = sdlapp_option_value("--home-dir");
    if (opt_home) {
        if (!g_path_is_absolute(opt_home)) {
            g_warning("sdlapp_paths: --home-dir is not an absolute path: %s", opt_home);
        }
        g_free(paths->home_dir);
        paths->home_dir = g_strdup(opt_home);
        /* CFG_DIR a DATA_DIR sledují home_dir, dokud je nepřepneme samostatně */
        g_free(paths->cfg_dir);
        paths->cfg_dir = g_strdup(opt_home);
        g_free(paths->data_dir);
        paths->data_dir = g_strdup(opt_home);
    }

    const char *opt_cfg = sdlapp_option_value("--cfg-dir");
    if (opt_cfg) {
        if (!g_path_is_absolute(opt_cfg)) {
            g_warning("sdlapp_paths: --cfg-dir is not an absolute path: %s", opt_cfg);
        }
        g_free(paths->cfg_dir);
        paths->cfg_dir = g_strdup(opt_cfg);
    }

    const char *opt_work = sdlapp_option_value("--work-dir");
    if (opt_work) {
        if (!g_path_is_absolute(opt_work)) {
            g_warning("sdlapp_paths: --work-dir is not an absolute path: %s", opt_work);
        }
        g_free(paths->work_dir);
        paths->work_dir = g_strdup(opt_work);
    }

    return paths;
}

void sdlapp_paths_destroy(SdlAppPaths *paths)
{
    if (!paths) return;
    g_free(paths->home_dir);
    g_free(paths->cfg_dir);
    g_free(paths->data_dir);
    g_free(paths->work_dir);
    g_free(paths);
}

/* Společná pomocná funkce pro resolve_*. */
static char *resolve_against(const char *base, const char *rel)
{
    if (!rel) {
        return g_strdup(base);
    }
    if (g_path_is_absolute(rel)) {
        return g_strdup(rel);
    }
    return g_build_filename(base, rel, NULL);
}

char *sdlapp_paths_resolve_home(const SdlAppPaths *paths, const char *rel)
{
    g_return_val_if_fail(paths != NULL, NULL);
    return resolve_against(paths->home_dir, rel);
}

char *sdlapp_paths_resolve_cfg(const SdlAppPaths *paths, const char *rel)
{
    g_return_val_if_fail(paths != NULL, NULL);
    return resolve_against(paths->cfg_dir, rel);
}

char *sdlapp_paths_resolve_data(const SdlAppPaths *paths, const char *rel)
{
    g_return_val_if_fail(paths != NULL, NULL);
    return resolve_against(paths->data_dir, rel);
}

char *sdlapp_paths_resolve_work(const SdlAppPaths *paths, const char *rel)
{
    g_return_val_if_fail(paths != NULL, NULL);
    return resolve_against(paths->work_dir, rel);
}
