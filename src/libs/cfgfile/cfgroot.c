/**
 * @file   cfgroot.c
 * @author Michal Hucik <hucik@ordoz.com>
 * @version 2.0.0
 * @brief  Implementace korenove konfiguracni struktury (INI soubor)
 *
 * Obsahuje logiku pro vytvoreni/destrukci konfiguracniho stromu,
 * registraci modulu, save do INI souboru, propagate a reset.
 * Implementuje take pomocnou funkci cfgcommon_set_text.
 *
 * @par Changelog:
 * - 2026-03-14: Proběhla kompletní revize a refaktorizace. Vytvořeny unit testy.
 * - 2026-11-28: cfgroot_save() zapisuje přes dočasný soubor a přejmenování
 *   (přerušený zápis nechá původní INI celé), testovací háček
 *   cfgroot_set_save_hook().
 * - 2026-11-29: cfgroot_remove_stale_temp_files() (úklid dočasných souborů
 *   po přerušeném uložení), testovací selhání kroků zápisu
 *   cfgroot_set_save_fault() (náhradní přímý zápis).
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

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <sys/stat.h>
#include <glib.h>
#include <glib/gstdio.h>

#include "cfgroot.h"
#include "cfgcommon.h"
#include "cfgfile_internal.h"

#include "baseui/baseui.h"


/**
 * @brief Vytvori novou korenovou konfiguracni strukturu
 * @param filename Cesta k INI souboru (ulozi se ukazatel, nekopiruje se)
 * @return Ukazatel na novou strukturu (nikdy NULL — pri selhani alokace abort)
 */
st_CFGROOT* cfgroot_new ( const char *filename ) {
    st_CFGROOT *r = malloc ( sizeof ( st_CFGROOT ) );
    CFGCOMMON_MALLOC_ERROR ( r == NULL );
    memset ( r, 0x00, sizeof ( st_CFGROOT ) );

    r->filename = filename;
    return r;
}


/**
 * @brief Znici celý konfiguracni strom — moduly, elementy, keyword tabulky
 * @param r Ukazatel na root k zniceni (bezpecne pro NULL)
 */
void cfgroot_destroy ( st_CFGROOT *r ) {

    if ( r == NULL ) return;

    int i;
    for ( i = 0; i < r->modules_count; i++ ) {
        st_CFGMODULE *m = r->modules[i];
        cfgcommon_destroy_module ( m );
    };

    if ( r->modules != NULL ) {
        free ( r->modules );
    };

    free ( r );
}


/**
 * @brief Registruje novy modul (sekci [JMENO] v INI)
 * @param r Ukazatel na root
 * @param module_name Nazev modulu
 * @return Ukazatel na novy modul, nebo NULL pokud modul se stejnym jmenem jiz existuje
 */
st_CFGMODULE* cfgroot_register_new_module ( st_CFGROOT *r, char *module_name ) {

    assert ( r != NULL );

    if ( NULL != cfgroot_get_module_by_name ( r, module_name ) ) return NULL;

    st_CFGMODULE *m = cfgcommon_new_module ( r, module_name );
    if ( NULL == m ) return NULL;

    unsigned modules_count = r->modules_count + 1;

    r->modules = realloc ( r->modules, modules_count * sizeof ( st_CFGMODULE* ) );
    CFGCOMMON_MALLOC_ERROR ( r->modules == NULL );

    r->modules[ r->modules_count++ ] = m;

    return m;
}


/**
 * @brief Vyhleda modul podle jmena (case-insensitive)
 * @param r Ukazatel na root
 * @param module_name Hledany nazev modulu
 * @return Ukazatel na modul, nebo NULL pokud neexistuje
 */
st_CFGMODULE* cfgroot_get_module_by_name ( st_CFGROOT *r, char *module_name ) {

    assert ( r != NULL );

    int i;
    for ( i = 0; i < r->modules_count; i++ ) {
        st_CFGMODULE *m = r->modules[i];
        if ( 0 == strcasecmp ( m->name, module_name ) ) return m;
    };
    return NULL;
}


/**
 * @brief Otevře modul pro registraci daného vlastníka (najde, nebo založí)
 * @param r Ukazatel na root
 * @param module_name Nazev modulu
 * @param owner Vlastník dalších registrací v modulu
 * @return Ukazatel na modul (nikdy NULL)
 */
st_CFGMODULE* cfgroot_open_module ( st_CFGROOT *r, char *module_name, en_CFGOWNER owner ) {

    assert ( r != NULL );

    st_CFGMODULE *m = cfgroot_get_module_by_name ( r, module_name );
    if ( NULL == m ) {
        m = cfgroot_register_new_module ( r, module_name );
    };
    assert ( m != NULL );
    (void) cfgmodule_set_registration_owner ( m, owner );
    return m;
}


/**
 * @brief Přesune modul na konec pořadí zápisu (viz cfgroot.h)
 * @param r Ukazatel na root
 * @param m Modul kořene, nebo NULL
 */
void cfgroot_move_module_to_end ( st_CFGROOT *r, st_CFGMODULE *m ) {

    assert ( r != NULL );
    if ( NULL == m ) return;

    int i;
    for ( i = 0; i < r->modules_count; i++ ) {
        if ( r->modules[i] == m ) break;
    };
    if ( i >= r->modules_count ) return; /* modul nepatří tomuto kořeni */

    for ( ; i < r->modules_count - 1; i++ ) {
        r->modules[i] = r->modules[i + 1];
    };
    r->modules[ r->modules_count - 1 ] = m;
}


/** @brief Pozorovatel háčků (NULL = žádný), viz cfgroot_set_hook_observer(). */
static cfgroot_hook_observer_t g_cfgroot_hook_observer = NULL;

/** @brief Uživatelská data pozorovatele háčků. */
static void *g_cfgroot_hook_observer_data = NULL;


/**
 * @brief Nastaví nebo zruší pozorovatele háčků konfigurace.
 * @param observer Pozorovatel, nebo NULL (zrušit).
 * @param data Data předaná pozorovateli.
 */
void cfgroot_set_hook_observer ( cfgroot_hook_observer_t observer, void *data ) {
    g_cfgroot_hook_observer_data = data;
    g_cfgroot_hook_observer = observer;
}


/**
 * @brief Ohlásí pozorovateli volaný háček (viz cfgfile_internal.h).
 * @param kind Druh háčku.
 * @param owner Vlastník háčku.
 * @param module_name Jméno sekce.
 * @param element_name Jméno klíče, nebo NULL u háčku modulu.
 */
void cfgcommon_notify_hook ( en_CFGHOOK kind, en_CFGOWNER owner, const char *module_name, const char *element_name ) {
    cfgroot_hook_observer_t observer = g_cfgroot_hook_observer;
    if ( NULL != observer ) {
        observer ( kind, owner, module_name, element_name, g_cfgroot_hook_observer_data );
    };
}


/**
 * @brief Resetuje vsechny moduly a elementy na vychozi hodnoty
 * @param r Ukazatel na root
 */
void cfgroot_reset ( st_CFGROOT *r ) {

    assert ( r != NULL );

    int i;
    for ( i = 0; i < r->modules_count; i++ ) {
        st_CFGMODULE *m = r->modules[i];
        cfgmodule_reset ( m );
    };
}


/**
 * @brief Prenese hodnoty vsech elementu do aplikace (pres handlery/pointery/callbacky)
 * @param r Ukazatel na root
 */
void cfgroot_propagate ( st_CFGROOT *r ) {

    assert ( r != NULL );

    int i;
    for ( i = 0; i < r->modules_count; i++ ) {
        st_CFGMODULE *m = r->modules[i];
        cfgmodule_propagate ( m );
    };
}


/** @brief Testovací háček cfgroot_save() (NULL = žádný), viz cfgroot_set_save_hook(). */
static cfgroot_save_hook_t g_cfgroot_save_hook = NULL;

/** @brief Uživatelská data testovacího háčku cfgroot_save(). */
static void *g_cfgroot_save_hook_data = NULL;


/**
 * @brief Nastaví (nebo zruší) testovací háček volaný při ukládání po každém modulu.
 * @param hook Háček, nebo NULL (zrušit).
 * @param data Data předaná háčku.
 */
void cfgroot_set_save_hook ( cfgroot_save_hook_t hook, void *data ) {
    g_cfgroot_save_hook = hook;
    g_cfgroot_save_hook_data = data;
}


/** @brief Testovací selhání kroků zápisu (maska en_CFGROOT_SAVE_FAULT, 0 = žádné), viz cfgroot_set_save_fault(). */
static unsigned g_cfgroot_save_faults = CFGROOT_SAVE_FAULT_NONE;


/**
 * @brief Nastaví (nebo zruší) testovací selhání kroků zápisu INI.
 * @param faults Maska en_CFGROOT_SAVE_FAULT; CFGROOT_SAVE_FAULT_NONE selhání zruší.
 */
void cfgroot_set_save_fault ( unsigned faults ) {
    g_cfgroot_save_faults = faults;
}


/**
 * @brief Zapíše všechny moduly do otevřeného souboru a soubor zavře.
 *
 * Po každém modulu zavolá testovací háček (je-li nastavený); nenulová
 * návratová hodnota háčku se bere jako chyba zápisu a zápis skončí.
 *
 * @param r Root; r->ini_fp se během zápisu nastaví na @p fp, po návratu je NULL.
 * @param fp Soubor otevřený pro zápis v textovém režimu (převezme se, vždy se zavře).
 * @return 1 = vše zapsáno a soubor úspěšně zavřený; 0 = chyba zápisu,
 *         vyprázdnění nebo zavření (errno podle CRT), nebo háček zápis přerušil.
 */
static int cfgroot_save_write ( st_CFGROOT *r, FILE *fp ) {

    int ok = 1;
    r->ini_fp = fp;

    if ( fprintf ( fp, "\n" ) < 0 ) ok = 0;

    int i;
    for ( i = 0; ok && ( i < r->modules_count ); i++ ) {
        st_CFGMODULE *m = r->modules[i];
        cfgmodule_write ( m );
        if ( ( g_cfgroot_save_hook != NULL ) && ( 0 != g_cfgroot_save_hook ( r, i, g_cfgroot_save_hook_data ) ) ) {
            ok = 0;
        };
    };

    if ( ferror ( fp ) ) ok = 0;
    if ( fflush ( fp ) != 0 ) ok = 0;
    if ( fclose ( fp ) != 0 ) ok = 0;
    r->ini_fp = NULL;
    return ok;
}


/**
 * @brief Uloží INI přímo do cílového souboru (otevření "w" zkrátí cíl hned).
 *
 * Náhradní cesta cfgroot_save() tam, kde dočasný soubor a přejmenování nejde
 * (stejné chování jako dřívější cfgroot_save()): přerušený zápis zde nechá
 * cíl neúplný.
 *
 * @param r Root s r->filename (UTF-8).
 * @return 1 = uloženo; 0 = chyba (ohlášená baseui_error()).
 */
static int cfgroot_save_direct ( st_CFGROOT *r ) {

    FILE *fp = baseui_tools_file_open ( r->filename, "w" );
    if ( fp == NULL ) {
        baseui_error ( "Can't open file '%s' to write: %s", r->filename, strerror ( errno ) );
        return 0;
    };
    if ( !cfgroot_save_write ( r, fp ) ) {
        baseui_error ( "Can't write file '%s': %s", r->filename, strerror ( errno ) );
        return 0;
    };
    return 1;
}


/**
 * @brief Ulozi aktualni hodnoty vsech elementu do INI souboru
 *
 * Zápis jde do nového dočasného souboru ve stejném adresáři (šablona
 * "<INI>.tmp-XXXXXX", g_mkstemp_full(), textový režim jako dřív "w") a teprve
 * po úspěšném zápisu a zavření ho g_rename() přejmenuje na cílový soubor
 * (GLib na Windows MoveFileExW s MOVEFILE_REPLACE_EXISTING, ověřeno
 * v libglib-2.0 2.90.0 UCRT64; jinde rename(), které cíl nahradí). Cesta je
 * v UTF-8 (GLib ji na Windows převede do UTF-16).
 *
 * Chování při chybě:
 * - zápis nebo zavření dočasného souboru selže (plný disk apod.): dočasný
 *   soubor se smaže, původní INI zůstane beze změny, chyba se ohlásí
 *   baseui_error();
 * - dočasný soubor nejde vytvořit (adresář bez práva zápisu) nebo ho nejde
 *   přejmenovat na cíl (cíl drží jiný proces, nejde nahradit), nebo je cíl
 *   symbolický odkaz (přejmenování by odkaz nahradilo souborem): dočasný
 *   soubor se smaže a INI se zapíše přímo do cíle jako dřív
 *   (cfgroot_save_direct()), aby se uložilo všude, kde se ukládalo dřív;
 *   cíl jen pro čtení se tak neuloží ani tak (jako dřív);
 * - proces skončí uprostřed zápisu (pád): původní INI zůstane celé,
 *   v adresáři zůstane neúplný dočasný soubor "<INI>.tmp-XXXXXX"; uklidí ho
 *   cfgroot_remove_stale_temp_files() při některém z dalších startů.
 *
 * Na POSIX se dočasnému souboru před přejmenováním nastaví práva
 * existujícího INI (g_chmod()).
 *
 * Před zápisem proběhne sběr všech vlastníků (cfgroot_collect()); zápis
 * sám (cfgroot_write()) háčky nevolá.
 *
 * @param r Ukazatel na root (r->filename v UTF-8)
 * @pre Volá jen jedno vlákno naráz (r->ini_fp se během zápisu používá jako
 *      sdílený stav modulů).
 * @post r->ini_fp == NULL; při úspěchu má cílový soubor nový obsah celý,
 *       jinak (kromě náhradní přímé cesty) původní obsah.
 */
void cfgroot_save ( st_CFGROOT *r ) {

    assert ( r != NULL );

    cfgroot_collect ( r, CFGOWNER_ALL );
    cfgroot_write ( r );
}


/**
 * @brief Sběr hodnot elementů vybraných vlastníků ze všech modulů (viz cfgroot.h)
 * @param r Ukazatel na root
 * @param owners Maska vlastníků
 */
void cfgroot_collect ( st_CFGROOT *r, unsigned owners ) {

    assert ( r != NULL );

    int i;
    for ( i = 0; i < r->modules_count; i++ ) {
        cfgmodule_collect ( r->modules[i], owners );
    };
}


/**
 * @brief Zruší připnutí hodnot, které se od připnutí změnily (viz cfgroot.h)
 * @param r Ukazatel na root
 * @param owners Maska vlastníků
 */
void cfgroot_refresh_save_pins ( st_CFGROOT *r, unsigned owners ) {

    assert ( r != NULL );

    int i;
    for ( i = 0; i < r->modules_count; i++ ) {
        st_CFGMODULE *m = r->modules[i];
        int j;
        for ( j = 0; j < m->elements_count; j++ ) {
            if ( 0 != ( (unsigned) m->elements[j]->owner & owners ) ) cfgelement_refresh_save_pin ( m->elements[j] );
        };
    };
}


static void cfgroot_write_file ( st_CFGROOT *r );


/**
 * @brief Zápis hodnot uložených v elementech do INI souboru (viz cfgroot.h)
 *
 * Postup zápisu a chování při chybě popisuje cfgroot_save(). Po zápisu
 * (i neúspěšném) zahodí texty zachycené sběrem
 * (cfgelement_discard_collected()), další zápis bez sběru by jinak zapsal
 * staré hodnoty.
 *
 * @param r Ukazatel na root (r->filename v UTF-8)
 */
void cfgroot_write ( st_CFGROOT *r ) {

    assert ( r != NULL );

    cfgroot_write_file ( r );

    int i;
    for ( i = 0; i < r->modules_count; i++ ) {
        st_CFGMODULE *m = r->modules[i];
        int j;
        for ( j = 0; j < m->elements_count; j++ ) {
            cfgelement_discard_collected ( m->elements[j] );
        };
    };
}


/**
 * @brief Zapíše INI soubor přes dočasný soubor a přejmenování (tělo cfgroot_write()).
 * @param r Ukazatel na root (r->filename v UTF-8)
 * @post r->ini_fp == NULL.
 */
static void cfgroot_write_file ( st_CFGROOT *r ) {

    printf ( "Save config into: %s\n", r->filename );

    if ( g_file_test ( r->filename, G_FILE_TEST_IS_SYMLINK ) ) {
        (void) cfgroot_save_direct ( r );
        return;
    };

    gchar *tmpname = g_strdup_printf ( "%s.tmp-XXXXXX", r->filename );
    int fd = -1;
    if ( 0 == ( g_cfgroot_save_faults & CFGROOT_SAVE_FAULT_TEMP_CREATE ) ) {
#ifdef O_TEXT
        fd = g_mkstemp_full ( tmpname, O_RDWR | O_TEXT, 0666 );
#else
        fd = g_mkstemp_full ( tmpname, O_RDWR, 0666 );
#endif
    };
    FILE *fp = ( fd >= 0 ) ? fdopen ( fd, "w" ) : NULL;
    if ( fp == NULL ) {
        if ( fd >= 0 ) {
            close ( fd );
            (void) g_remove ( tmpname );
        };
        g_free ( tmpname );
        (void) cfgroot_save_direct ( r );
        return;
    };

    if ( !cfgroot_save_write ( r, fp ) ) {
        int err = errno;
        (void) g_remove ( tmpname );
        baseui_error ( "Can't write file '%s' (the previous file is kept): %s", r->filename, strerror ( err ) );
        g_free ( tmpname );
        return;
    };

#ifndef _WIN32
    GStatBuf st;
    if ( 0 == g_stat ( r->filename, &st ) ) {
        (void) g_chmod ( tmpname, st.st_mode & 07777 );
    };
#endif

    if ( ( 0 != ( g_cfgroot_save_faults & CFGROOT_SAVE_FAULT_RENAME ) ) || ( 0 != g_rename ( tmpname, r->filename ) ) ) {
        (void) g_remove ( tmpname );
        g_free ( tmpname );
        (void) cfgroot_save_direct ( r );
        return;
    };
    g_free ( tmpname );
}


/**
 * @brief Smaže staré dočasné soubory "<INI>.tmp-XXXXXX" vedle INI (viz cfgroot.h)
 *
 * Jméno se porovnává přesně (včetně velikosti písmen): jméno INI, ".tmp-"
 * a právě CFGROOT_TEMP_SUFFIX_LEN znaků, které g_mkstemp_full() dosazuje za
 * "XXXXXX" (písmena a číslice ASCII). Symbolický odkaz, adresář ani jiný
 * druh položky se nemaže. Čas změny v budoucnosti se bere jako stáří 0.
 *
 * @param r Ukazatel na root (r->filename v UTF-8)
 * @param min_age_s Nejmenší stáří souboru v sekundách (podle času poslední změny)
 * @return Počet smazaných souborů.
 */
int cfgroot_remove_stale_temp_files ( const st_CFGROOT *r, long min_age_s ) {

    assert ( r != NULL );
    if ( ( r->filename == NULL ) || ( r->filename[0] == '\0' ) ) return 0;

    gchar *dirname = g_path_get_dirname ( r->filename );
    gchar *basename = g_path_get_basename ( r->filename );
    gchar *prefix = g_strdup_printf ( "%s.tmp-", basename );
    size_t prefix_len = strlen ( prefix );
    int removed = 0;

    GDir *dir = g_dir_open ( dirname, 0, NULL );
    if ( dir != NULL ) {
        time_t now = time ( NULL );
        const gchar *name;
        while ( ( name = g_dir_read_name ( dir ) ) != NULL ) {
            if ( 0 != strncmp ( name, prefix, prefix_len ) ) continue;
            const char *suffix = name + prefix_len;
            if ( strlen ( suffix ) != CFGROOT_TEMP_SUFFIX_LEN ) continue;
            int i;
            for ( i = 0; i < CFGROOT_TEMP_SUFFIX_LEN; i++ ) {
                if ( !g_ascii_isalnum ( suffix[i] ) ) break;
            };
            if ( i != CFGROOT_TEMP_SUFFIX_LEN ) continue;

            gchar *path = g_build_filename ( dirname, name, NULL );
            GStatBuf st;
            if ( !g_file_test ( path, G_FILE_TEST_IS_SYMLINK ) && ( 0 == g_stat ( path, &st ) ) && S_ISREG ( st.st_mode )
                 && ( st.st_mtime <= now ) && ( ( now - st.st_mtime ) >= (time_t) min_age_s ) ) {
                if ( 0 == g_remove ( path ) ) removed++;
            };
            g_free ( path );
        };
        g_dir_close ( dir );
    };

    g_free ( prefix );
    g_free ( basename );
    g_free ( dirname );
    return removed;
}


/**
 * @brief Nastavi textovy retezec s automatickou realokaci
 *
 * Centralni funkce pro kopirovani textovych retezcu v knihovne cfgfile.
 * Pokud cilovy ukazatel jiz obsahuje alokovany retezec, provede realloc.
 *
 * @param mem_point Ukazatel na ukazatel na cilovy retezec
 * @param txt Zdrojovy textovy retezec k nakopirovani
 */
void cfgcommon_set_text ( char **mem_point, char *txt ) {

    if ( *mem_point == txt ) {
        return;
    };

    unsigned length = strlen ( txt ) + 1;
    *mem_point = realloc ( *mem_point, length );
    CFGCOMMON_MALLOC_ERROR ( *mem_point == NULL );
    strcpy ( *mem_point, txt );
}
