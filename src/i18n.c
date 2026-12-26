/**
 * @file   i18n.c
 * @brief  Implementace i18n_init() — bind gettext domain proti home_dir/locale.
 *
 * Hledá locale/ relativně k @c g_sdlapp->paths->home_dir. V dist/ je
 * @c locale/ vedle binárky, ve vývoji v repo není a fallback na
 * @c src/locale/ kde @c make i18n-mo-auto generuje .mo soubory.
 *
 * Kompiluje se jako samostatný .c (na rozdíl od inline v i18n.h),
 * protože potřebuje glib a sdlapp_paths headers.
 */

#include "i18n.h"
#include "i18n_textdomain.h"
#include <glib.h>
#include <glib/gstdio.h>
#include <sys/stat.h>
#include "libs/sdlapp/sdlapp.h"

extern SdlApp *g_sdlapp;

/**
 * @brief Nastaví locale z prostředí a připojí textovou doménu gettext.
 *
 * setlocale(LC_ALL, "") (přes libintl.h je to libintl_setlocale()), pak
 * adresář `locale/` vůči home_dir, není-li, `src/locale/`. Existence
 * adresáře se zkouší g_stat() (cesta v UTF-8, nezávisle na locale CRT).
 * Adresář se doméně připojí ve Windows wbindtextdomain() s cestou v UTF-16
 * (katalog se najde i v adresáři s diakritikou nezávisle na locale CRT),
 * jinde bindtextdomain(). Ve Windows se drží kopie cesty v UTF-16 do
 * dalšího volání (viz komentář v těle).
 *
 * Jazyk rozhraní volí až i18n_lang_apply() (proměnná LANGUAGE). V locale
 * "C" (LC_ALL=C) libintl LANGUAGE nebere a texty zůstanou anglicky
 * (pozorováno spuštěním, ve zdroji libintl [neověřeno]).
 *
 * @pre g_sdlapp a jeho paths existují (po sdlapp_new()).
 * @post Locale CRT podle prostředí (LANG / LC_ALL, jinak podle systému),
 *       doména I18N_TEXTDOMAIN vrací texty v UTF-8.
 */
void i18n_init(void)
{
    setlocale(LC_ALL, "");

    char *localedir = sdlapp_paths_resolve_home(g_sdlapp->paths, "locale");
    /* Cesta v UTF-8: g_stat() nezávisí na locale CRT (stat() v locale "C"
     * adresář s diakritikou v cestě "nenajde"). */
    GStatBuf st;
    if (g_stat(localedir, &st) != 0) {
        /* Vývoj v repo: HOME_DIR je repo root, .mo jsou v src/locale/ */
        char *fallback = sdlapp_paths_resolve_home(g_sdlapp->paths, "src/locale");
        if (g_stat(fallback, &st) == 0) {
            g_free(localedir);
            localedir = fallback;
        } else {
            g_free(fallback);
        }
    }
#ifdef _WIN32
    /* Cesta v UTF-8: bindtextdomain() ji předá úzké funkci CRT podle locale
     * (bez LANG / LC_* v prostředí je CRT po setlocale() v kódové stránce
     * ANSI, s LC_ALL=en_US také), takže katalog v adresáři s diakritikou
     * nenajde. wbindtextdomain() (libintl.h, jen _WIN32) bere cestu
     * v UTF-16. Zda libintl řetězec kopíruje, je [neověřeno] ve zdroji
     * libintl: buffer proto žije do dalšího volání (uvolní se až po novém
     * navázání). */
    static gunichar2 *s_wlocaledir = NULL;
    gunichar2 *wdir = g_utf8_to_utf16(localedir, -1, NULL, NULL, NULL);
    if (wdir) {
        wbindtextdomain(I18N_TEXTDOMAIN, (const wchar_t *)wdir);
        g_free(s_wlocaledir);
        s_wlocaledir = wdir;
    } else {
        /* cesta není platné UTF-8: úzká funkce jako dřív */
        bindtextdomain(I18N_TEXTDOMAIN, localedir);
    }
#else
    bindtextdomain(I18N_TEXTDOMAIN, localedir);
#endif
    g_free(localedir);

    /* ImGui vyžaduje UTF-8; na Windows by gettext jinak vracel cp1250 */
    bind_textdomain_codeset(I18N_TEXTDOMAIN, "UTF-8");
    textdomain(I18N_TEXTDOMAIN);
}
