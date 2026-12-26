/**
 * @file   sdlapp_paths.h
 * @author Michal Hucik <hucik@ordoz.com>
 * @brief  Aplikační adresáře (HOME / CFG / WORK) pro SDL3 aplikace.
 *
 * Standardní problém: aplikace potřebuje vědět, kde najít své read-only assety
 * (fonty, ikony, lokalizační .mo, ...) a kam zapsat user config (.ini).
 *
 * Spoléhání na CWD je nespolehlivé — klikací spuštění z file manageru má
 * CWD typicky @c C:\\Windows\\System32 nebo @c / na Linuxu, takže emulátor
 * nenajde svoje assety a zapisuje config do náhodného (často read-only)
 * místa.
 *
 * Tento modul zavádí 3 distinct adresáře:
 *
 * - **HOME_DIR** — adresář, kde leží spuštěná binárka. Detekováno přes
 *   @c GetModuleFileName na Windows, @c /proc/self/exe na Linuxu
 *   a @c _NSGetExecutablePath na macOS. V něm aplikace hledá read-only assety
 *   (@c ui_resources/, @c locale/, @c certs/). V aplikaci `.app` na macOS
 *   je to složka @c Contents/Resources, ne složka programu.
 *
 * - **CFG_DIR** — adresář, kam se ukládá user config (@c <app>.ini, ImGui
 *   layout, breakpoints, persistent ramdisk, ...). Default je @c HOME_DIR
 *   (pocket / portable use case — single instalace, side-by-side s exe).
 *   Lze přepnout přes CLI nebo programatically. V aplikaci `.app` na macOS
 *   je to @c ~/Library/Application Support/<jméno programu>: do aplikace se
 *   zapisovat nesmí, porušil by se její podpis.
 *
 * - **DATA_DIR** — výchozí adresář výstupů, které program vytváří sám
 *   (snímky obrazovky, nahrávky). Default je @c HOME_DIR, v aplikaci `.app`
 *   na macOS @c CFG_DIR.
 *
 * - **WORK_DIR** — výchozí adresář pro file dialogy. Default je CWD při
 *   spuštění. IGFD (file dialog) si pak last-path pamatuje per-dialog.
 *   Aplikace `.app` spuštěná z Finderu má CWD @c /, pak je to domovská
 *   složka uživatele.
 *
 * Všechny adresáře lze přepsat CLI options:
 *
 * - @c --home-dir <dirpath> — override binary dir detection (s ním i CFG_DIR a DATA_DIR)
 * - @c --cfg-dir  <dirpath> — override config dir
 * - @c --work-dir <dirpath> — override CWD pro file dialogy
 *
 * @par Lifecycle:
 * @c sdlapp_paths_new() detekuje paths a aplikuje CLI overrides (přes
 * existující @c sdlapp_options framework — musí být tedy volán až po
 * @c sdlapp_options_init). Vrátí strukturu, kterou volající nakonec uvolní
 * přes @c sdlapp_paths_destroy().
 *
 * @par Licence:
 * GPLv3
 */

#ifndef SDLAPP_PATHS_H
#define SDLAPP_PATHS_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Aplikační adresáře.
 *
 * Všechna pole jsou newly-allocated (g_strdup) absolute paths bez koncového
 * separátoru. Po vytvoření jsou read-only pro konzumenty.
 *
 * @invariant Po sdlapp_paths_new() není žádné pole NULL.
 */
typedef struct SdlAppPaths {
    char *home_dir;   /**< Adresář s read-only assety: adresář binárky, v aplikaci `.app` na macOS Contents/Resources. */
    char *cfg_dir;    /**< Adresář pro user config (default = home_dir, v `.app` uživatelská složka aplikace). */
    char *data_dir;   /**< Výchozí adresář výstupů programu (default = home_dir, v `.app` = cfg_dir). */
    char *work_dir;   /**< CWD při spuštění (default file dialogu); v `.app` s CWD "/" domovská složka. */
} SdlAppPaths;

/**
 * @brief Detekuje binary dir, inicializuje paths, aplikuje CLI overrides.
 *
 * Předpoklad: @c sdlapp_options_init() už byl zavolaný. CLI options
 * @c --home-dir / @c --cfg-dir / @c --work-dir se aplikují na default
 * hodnoty (binary dir / home_dir / CWD).
 *
 * Pokud detekce binary dir selže (vzácné — např. /proc nedostupný), použije
 * se CWD jako fallback s warning na stderr.
 *
 * Vedlejší efekt jen na macOS v aplikaci `.app`: založí složku nastavení
 * @c ~/Library/Application Support/<jméno programu>. Když ji založit nejde,
 * zůstane CFG_DIR i DATA_DIR ve složce Resources a vypíše se varování.
 *
 * @return Newly-allocated struct (nikdy NULL — při selhání alokace abort).
 */
SdlAppPaths *sdlapp_paths_new(void);

/**
 * @brief Uvolní paths a všechny její řetězce. Bezpečné s NULL.
 *
 * @param paths Pointer na strukturu (může být NULL).
 */
void sdlapp_paths_destroy(SdlAppPaths *paths);

/**
 * @brief Sestaví absolutní cestu z home_dir + relativní cesta.
 *
 * Pokud @p rel je absolutní (např. CLI předal @c "C:/explicit/path"),
 * vrátí jen jeho kopii bez prefixu home_dir.
 *
 * @param paths Pointer na inicializované paths (nesmí být NULL).
 * @param rel   Relativní cesta vůči home_dir (např. @c "ui_resources/font.ttf").
 *              Smí být @c NULL — pak se vrátí kopie samotného home_dir.
 * @return Newly-allocated string. Volající uvolní přes @c g_free().
 */
char *sdlapp_paths_resolve_home(const SdlAppPaths *paths, const char *rel);

/**
 * @brief Sestaví absolutní cestu z cfg_dir + relativní cesta.
 *
 * @param paths Pointer na inicializované paths (nesmí být NULL).
 * @param rel   Relativní cesta vůči cfg_dir.
 * @return Newly-allocated string. Volající uvolní přes @c g_free().
 */
char *sdlapp_paths_resolve_cfg(const SdlAppPaths *paths, const char *rel);

/**
 * @brief Sestaví absolutní cestu z data_dir + relativní cesta.
 *
 * Pro výchozí umístění výstupů, které program vytváří sám (snímky obrazovky,
 * nahrávky). Adresář nezakládá.
 *
 * @param paths Pointer na inicializované paths (nesmí být NULL).
 * @param rel   Relativní cesta vůči data_dir; absolutní se vrátí beze změny,
 *              NULL = kopie data_dir.
 * @return Newly-allocated string. Volající uvolní přes @c g_free().
 */
char *sdlapp_paths_resolve_data(const SdlAppPaths *paths, const char *rel);

/**
 * @brief Rozpozná program uvnitř aplikace `.app` na macOS.
 *
 * Čistě řetězcová funkce bez přístupu k souborům, proto ji jde volat
 * a testovat na všech systémech. Program je v aplikaci, když jeho složka
 * končí `<jméno>.app/Contents/MacOS`.
 *
 * @param exe_path      Absolutní cesta programu s lomítky, bez symbolických
 *                      odkazů; NULL = není v aplikaci.
 * @param resources_dir Výstup, smí být NULL: složka `Contents/Resources`
 *                      aplikace bez koncového lomítka (g_free), jinak NULL.
 * @param app_name      Výstup, smí být NULL: jméno souboru programu (g_free),
 *                      jinak NULL.
 * @return true, když je program v aplikaci `.app`.
 */
bool sdlapp_paths_macos_bundle(const char *exe_path, char **resources_dir, char **app_name);

/**
 * @brief Složka nastavení aplikace na macOS.
 *
 * Čistě řetězcová funkce, složku nezakládá. Odpovídá místu, které pro
 * aplikaci mimo sandbox vrací systém (Application Support uživatele).
 *
 * @param user_home Domovská složka uživatele (s koncovým lomítkem i bez).
 * @param app_name  Jméno programu.
 * @return `<user_home>/Library/Application Support/<app_name>` (g_free);
 *         NULL, když je některý parametr NULL nebo prázdný.
 */
char *sdlapp_paths_macos_support_dir(const char *user_home, const char *app_name);

/**
 * @brief Sestaví absolutní cestu z work_dir + relativní cesta.
 *
 * @param paths Pointer na inicializované paths (nesmí být NULL).
 * @param rel   Relativní cesta vůči work_dir.
 * @return Newly-allocated string. Volající uvolní přes @c g_free().
 */
char *sdlapp_paths_resolve_work(const SdlAppPaths *paths, const char *rel);

#ifdef __cplusplus
}
#endif

#endif /* SDLAPP_PATHS_H */
