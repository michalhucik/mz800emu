/**
 * @file   fuzz_cfgfile.c
 * @brief  Fuzzovací cíl: čtení souboru INI knihovnou cfgfile.
 *
 * Vstup je obsah konfiguračního souboru emulátoru (INI). Knihovna čte jen
 * ze souboru podle cesty (cfgroot_new(), cfgmodule_parse()), proto cíl vstup
 * zapíše do dočasného souboru, přečte ho a soubor smaže. Jméno souboru
 * obsahuje číslo procesu, takže víc fuzzerů vedle sebe si soubor nepřepíše.
 *
 * Postup odpovídá emulátoru (src/emulator/cfgmain.c a moduly periferií):
 * založit kořen, zaregistrovat moduly a elementy, každý modul načíst
 * cfgmodule_parse() a hodnoty přenést do proměnných (cfgroot_propagate()).
 * Zaregistrované moduly jsou model: jména sekcí a klíčů jsou převzatá ze
 * skutečného INI emulátoru (CFGMAIN, SNAPSHOT, CMT, DISPLAY), aby parser měl
 * co plnit u všech typů elementů (text, bool, číslo, desetinné číslo,
 * výčet); meze a hodnoty výčtů jsou jen pro tento cíl.
 *
 * Hledá se čtení a zápis mimo paměť, nedefinované chování a zacyklení.
 * Návratové kódy se nekontrolují, poškozený soubor smí knihovna odmítnout.
 *
 * Tisk knihovny: varování o odmítnutých hodnotách přebírá tichý příjemce
 * (cfgmodule_set_warning_handler()), chyby otevření souboru jdou přes
 * baseui_show_error_message(), kterou cíl nahrazuje tichou funkcí.
 *
 * Vynechané funkce: zápis INI (cfgroot_save(), cfgroot_write()) tiskne na
 * stdout "Save config into" a nejde ztišit; cfgtools_strtol()
 * a cfgtools_strtol_array() při chybě tisknou na stderr a emulátor je nad
 * hodnotami z INI nevolá.
 *
 * @par Licence:
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <glib.h>
#include <glib/gstdio.h>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

#include "libs/cfgfile/cfgroot.h"
#include "libs/cfgfile/cfgmodule.h"
#include "libs/cfgfile/cfgelement.h"
#include "baseui/baseui.h"

/** Největší zpracovaný vstup; skutečný INI emulátoru má kolem 20 KB. */
#define FUZZ_CFGFILE_MAX_SIZE   ( 256u * 1024u )

/** Počet desetinných elementů modulu CMT (délky pulzů). */
#define FUZZ_CFGFILE_PULSES     4

/** Odkladiště přečtených hodnot; čtení řetězců se tak neodstraní optimalizací. */
static volatile size_t g_fuzz_cfgfile_sink = 0;

/** Počet varování o odmítnutých hodnotách (jen aby příjemce něco dělal). */
static volatile unsigned g_fuzz_cfgfile_warnings = 0;

/** Cesta dočasného souboru INI v UTF-8; vznikne při prvním volání a platí do konce procesu. */
static gchar *g_fuzz_cfgfile_path = NULL;


/**
 * @brief Proměnné aplikace navázané na elementy (cfgelement_bind()).
 *
 * Textové ukazatele plní cfgroot_propagate() novou kopií (malloc); cíl je
 * po každém čtení uvolní. Ostatní proměnné mají šířku, kterou knihovna
 * zapisuje: int pro BOOL a KEYWORD, unsigned pro UNSIGNED, float pro FLOAT.
 */
typedef struct st_FUZZ_CFGFILE_VARS {
    char *config_for;                       /**< CFGMAIN: text */
    char *config_version;                   /**< CFGMAIN: text */
    char *snapshot_dir;                     /**< SNAPSHOT: text */
    int include_ramdisk;                    /**< SNAPSHOT: bool */
    unsigned compression_level;             /**< SNAPSHOT: číslo 0 až 9 */
    int cmtspeed;                           /**< CMT: výčet */
    float pulses[FUZZ_CFGFILE_PULSES];      /**< CMT: desetinná čísla */
    int cpu_boost;                          /**< CMT: bool */
    unsigned rec_autostop_s;                /**< CMT: číslo */
    int dir_order;                          /**< CMT: výčet */
    int color_schema;                       /**< DISPLAY: výčet */
    unsigned custom_fps;                    /**< DISPLAY: číslo */
    bool scanlines;                         /**< DISPLAY: bool navázaný cfgelement_bind_bool() */
} st_FUZZ_CFGFILE_VARS;


/**
 * @brief Náhrada hlášení chyby uživateli z baseui.c (rozhraní emulátoru).
 *
 * Knihovna cfgfile ji volá makrem baseui_error(), když INI nejde otevřít.
 * Skutečná funkce patří uživatelskému rozhraní a s cílem se nelinkuje;
 * tato nic nevypisuje.
 *
 * @param format Formát ve stylu printf; nepoužije se.
 */
void baseui_show_error_message ( char *format, ... ) {
    (void) format;
}


/**
 * @brief Tichý příjemce varování o hodnotě, kterou čtení INI odmítlo.
 * @param message Text varování; platí jen po dobu volání.
 * @param data Nepoužito.
 */
static void fuzz_cfgfile_warning_cb ( const char *message, void *data ) {
    (void) data;
    g_fuzz_cfgfile_sink += strlen ( message );
    g_fuzz_cfgfile_warnings++;
}


/**
 * @brief Vrátí cestu dočasného souboru INI (jedinečnou pro proces).
 *
 * Adresář je TMPDIR, jinak dočasný adresář podle GLib (g_get_tmp_dir():
 * /tmp v Linuxu, dočasný adresář uživatele ve Windows).
 *
 * @return Cesta v UTF-8; řetězec patří cíli a neuvolňuje se.
 */
static const char* fuzz_cfgfile_path ( void ) {
    if ( !g_fuzz_cfgfile_path ) {
        const char *dir = getenv ( "TMPDIR" );
        if ( !dir || !dir[0] ) dir = g_get_tmp_dir ( );
#ifdef _WIN32
        long pid = (long) _getpid ( );
#else
        long pid = (long) getpid ( );
#endif
        gchar *name = g_strdup_printf ( "fuzz_cfgfile_%ld.ini", pid );
        g_fuzz_cfgfile_path = g_build_filename ( dir, name, NULL );
        g_free ( name );
    };
    return g_fuzz_cfgfile_path;
}


/**
 * @brief Zapíše vstup do dočasného souboru (binárně, beze změny bajtů).
 * @param path Cesta souboru.
 * @param data Vstup; smí být NULL jen při size 0.
 * @param size Počet bajtů.
 * @return 1 při úspěchu, 0 při chybě zápisu.
 */
static int fuzz_cfgfile_store ( const char *path, const uint8_t *data, size_t size ) {
    FILE *fp = g_fopen ( path, "wb" );
    if ( !fp ) return 0;
    size_t written = size ? fwrite ( data, 1, size, fp ) : 0;
    int ok = ( written == size );
    if ( 0 != fclose ( fp ) ) ok = 0;
    return ok;
}


/**
 * @brief Zaregistruje modul CFGMAIN stejně jako cfgmain.c (šest textů).
 * @param r Kořen.
 * @param v Proměnné pro vazbu.
 * @return Modul.
 */
static st_CFGMODULE* fuzz_cfgfile_reg_cfgmain ( st_CFGROOT *r, st_FUZZ_CFGFILE_VARS *v ) {
    st_CFGMODULE *m = cfgroot_register_new_module ( r, "CFGMAIN" );
    st_CFGELEMENT *e;
    e = cfgmodule_register_new_element ( m, "This_is_Config_File_for", CFGENTYPE_TEXT, "" );
    cfgelement_bind ( e, &v->config_for );
    e = cfgmodule_register_new_element ( m, "config_version", CFGENTYPE_TEXT, "" );
    cfgelement_bind ( e, &v->config_version );
    cfgmodule_register_new_element ( m, "emulator_version", CFGENTYPE_TEXT, "" );
    cfgmodule_register_new_element ( m, "emulator_build_time", CFGENTYPE_TEXT, "" );
    cfgmodule_register_new_element ( m, "config_creation_timestamp", CFGENTYPE_TEXT, "" );
    cfgmodule_register_new_element ( m, "config_creation_platform", CFGENTYPE_TEXT, "" );
    return m;
}


/**
 * @brief Zaregistruje modul SNAPSHOT: bool, číslo s mezemi a text.
 * @param r Kořen.
 * @param v Proměnné pro vazbu.
 * @return Modul.
 */
static st_CFGMODULE* fuzz_cfgfile_reg_snapshot ( st_CFGROOT *r, st_FUZZ_CFGFILE_VARS *v ) {
    st_CFGMODULE *m = cfgroot_register_new_module ( r, "SNAPSHOT" );
    st_CFGELEMENT *e;
    e = cfgmodule_register_new_element ( m, "include_ramdisk", CFGENTYPE_BOOL, 0 );
    cfgelement_bind ( e, &v->include_ramdisk );
    cfgmodule_register_new_element ( m, "include_memext", CFGENTYPE_BOOL, 1 );
    e = cfgmodule_register_new_element ( m, "compression_level", CFGENTYPE_UNSIGNED, 6, 0, 9 );
    cfgelement_bind ( e, &v->compression_level );
    e = cfgmodule_register_new_element ( m, "default_directory", CFGENTYPE_TEXT, "" );
    cfgelement_bind ( e, &v->snapshot_dir );
    return m;
}


/**
 * @brief Zaregistruje modul CMT: výčty, desetinná čísla, bool a číslo.
 * @param r Kořen.
 * @param v Proměnné pro vazbu.
 * @return Modul.
 */
static st_CFGMODULE* fuzz_cfgfile_reg_cmt ( st_CFGROOT *r, st_FUZZ_CFGFILE_VARS *v ) {
    static char *pulse_names[FUZZ_CFGFILE_PULSES] = {
        "mz_custom_pulse_long_high_us", "mz_custom_pulse_long_low_us",
        "mz_custom_pulse_short_high_us", "mz_custom_pulse_short_low_us"
    };
    st_CFGMODULE *m = cfgroot_register_new_module ( r, "CMT" );
    st_CFGELEMENT *e;
    e = cfgmodule_register_new_element ( m, "mz_cmtspeed", CFGENTYPE_KEYWORD, 0,
                                         0, "SPEED_1/1",
                                         1, "SPEED_2/1",
                                         2, "SPEED_2/1_CPM",
                                         3, "SPEED_3/2",
                                         4, "SPEED_7/3",
                                         -1 );
    cfgelement_bind ( e, &v->cmtspeed );
    for ( unsigned i = 0; i < FUZZ_CFGFILE_PULSES; i++ ) {
        /* desetinné parametry musí být double (viz cfgmodule_register_new_element()) */
        e = cfgmodule_register_new_element ( m, pulse_names[i], CFGENTYPE_FLOAT, 470.0, 0.1, 10000.0 );
        cfgelement_bind ( e, &v->pulses[i] );
    };
    cfgmodule_register_new_element ( m, "cmt_polarity_inverted", CFGENTYPE_BOOL, 0 );
    e = cfgmodule_register_new_element ( m, "cpu_boost", CFGENTYPE_BOOL, 1 );
    cfgelement_bind ( e, &v->cpu_boost );
    e = cfgmodule_register_new_element ( m, "rec_autostop_s", CFGENTYPE_UNSIGNED, 0, 0, 3600 );
    cfgelement_bind ( e, &v->rec_autostop_s );
    e = cfgmodule_register_new_element ( m, "dir_order", CFGENTYPE_KEYWORD, 0,
                                         0, "name",
                                         1, "time",
                                         -1 );
    cfgelement_bind ( e, &v->dir_order );
    return m;
}


/**
 * @brief Zaregistruje modul DISPLAY se dvěma vlastníky (jádro a rozhraní).
 *
 * Elementy rozhraní se registrují přes cfgroot_open_module() s vlastníkem
 * CFGOWNER_UI, jak to dělá uživatelské rozhraní emulátoru; čtou se pak
 * zvlášť cfgmodule_parse_owner().
 *
 * @param r Kořen.
 * @param v Proměnné pro vazbu.
 * @return Modul.
 */
static st_CFGMODULE* fuzz_cfgfile_reg_display ( st_CFGROOT *r, st_FUZZ_CFGFILE_VARS *v ) {
    st_CFGMODULE *m = cfgroot_open_module ( r, "DISPLAY", CFGOWNER_CORE );
    st_CFGELEMENT *e;
    e = cfgmodule_register_new_element ( m, "color_schema", CFGENTYPE_KEYWORD, 0,
                                         0, "NORMAL",
                                         1, "GRAYSCALE",
                                         2, "GREEN",
                                         -1 );
    cfgelement_bind ( e, &v->color_schema );
    e = cfgmodule_register_new_element ( m, "custom_fps", CFGENTYPE_UNSIGNED, 0x64, 1, 0x3e8 );
    cfgelement_bind ( e, &v->custom_fps );

    m = cfgroot_open_module ( r, "DISPLAY", CFGOWNER_UI );
    cfgmodule_register_new_element ( m, "startup_size", CFGENTYPE_KEYWORD, 0,
                                     0, "NORMAL",
                                     1, "DOUBLE",
                                     -1 );
    e = cfgmodule_register_new_element ( m, "scanlines", CFGENTYPE_BOOL, 0 );
    cfgelement_bind_bool ( e, &v->scanlines );
    return m;
}


/**
 * @brief Přečte hodnoty všech elementů modulu getterem podle typu.
 * @param m Modul; ne NULL.
 */
static void fuzz_cfgfile_read_values ( st_CFGMODULE *m ) {
    for ( int i = 0; i < m->elements_count; i++ ) {
        st_CFGELEMENT *e = m->elements[i];
        /* hledání podle jména, jak hodnoty čte emulátor */
        if ( e != cfgmodule_get_element_by_name ( m, e->name ) ) abort ( );
        switch ( e->type ) {
            case CFGENTYPE_TEXT:
            {
                const char *txt = cfgelement_get_text_value ( e );
                if ( txt ) g_fuzz_cfgfile_sink += strlen ( txt );
                break;
            }
            case CFGENTYPE_BOOL:
                g_fuzz_cfgfile_sink += (size_t) cfgelement_get_bool_value ( e );
                break;
            case CFGENTYPE_KEYWORD:
            {
                g_fuzz_cfgfile_sink += (size_t) cfgelement_get_keyword_value ( e );
                const char *kw = cfgelement_get_keyword_by_value ( e );
                if ( kw ) g_fuzz_cfgfile_sink += strlen ( kw );
                break;
            }
            case CFGENTYPE_UNSIGNED:
                g_fuzz_cfgfile_sink += cfgelement_get_unsigned_value ( e );
                break;
            case CFGENTYPE_FLOAT:
                g_fuzz_cfgfile_sink += ( cfgelement_get_float_value ( e ) > 0.0f ) ? 1u : 0u;
                break;
            default:
                break;
        };
    };
}


/**
 * @brief Uvolní texty, které cfgroot_propagate() předal do proměnných.
 * @param v Proměnné; ukazatele se vynulují.
 */
static void fuzz_cfgfile_free_texts ( st_FUZZ_CFGFILE_VARS *v ) {
    free ( v->config_for );
    free ( v->config_version );
    free ( v->snapshot_dir );
    v->config_for = NULL;
    v->config_version = NULL;
    v->snapshot_dir = NULL;
}


/**
 * @brief Vstupní bod libFuzzeru.
 *
 * @param data Obsah souboru INI.
 * @param size Počet bajtů.
 * @return Vždy 0.
 *
 * @note Vedlejší efekt: po dobu volání existuje dočasný soubor
 *       fuzz_cfgfile_<pid>.ini; před návratem se smaže.
 */
int LLVMFuzzerTestOneInput ( const uint8_t *data, size_t size ) {
    if ( size > FUZZ_CFGFILE_MAX_SIZE ) return 0;

    const char *path = fuzz_cfgfile_path ( );
    if ( !fuzz_cfgfile_store ( path, data, size ) ) {
        (void) g_remove ( path );
        return 0;
    };

    cfgmodule_set_warning_handler ( fuzz_cfgfile_warning_cb, NULL );

    st_FUZZ_CFGFILE_VARS vars;
    memset ( &vars, 0, sizeof ( vars ) );

    st_CFGROOT *r = cfgroot_new ( path );

    /* jako emulátor: modul zaregistrovat a hned načíst ze souboru */
    st_CFGMODULE *m_main = fuzz_cfgfile_reg_cfgmain ( r, &vars );
    (void) cfgmodule_parse ( m_main );
    st_CFGMODULE *m_snapshot = fuzz_cfgfile_reg_snapshot ( r, &vars );
    (void) cfgmodule_parse ( m_snapshot );
    st_CFGMODULE *m_cmt = fuzz_cfgfile_reg_cmt ( r, &vars );
    (void) cfgmodule_parse ( m_cmt );

    /* modul se dvěma vlastníky: každý čte jen své klíče */
    st_CFGMODULE *m_display = fuzz_cfgfile_reg_display ( r, &vars );
    (void) cfgmodule_parse_owner ( m_display, CFGOWNER_CORE );
    (void) cfgmodule_parse_owner ( m_display, CFGOWNER_UI );

    /* hodnoty do proměnných aplikace a zpět do elementů (sběr před uložením, bez zápisu souboru) */
    cfgroot_propagate ( r );
    fuzz_cfgfile_read_values ( m_main );
    fuzz_cfgfile_read_values ( m_snapshot );
    fuzz_cfgfile_read_values ( m_cmt );
    fuzz_cfgfile_read_values ( m_display );
    cfgroot_collect ( r, CFGOWNER_ALL );
    fuzz_cfgfile_free_texts ( &vars );

    /* druhé čtení téhož souboru přes hodnoty z prvního: výchozí hodnoty a znovu načíst */
    cfgroot_reset ( r );
    (void) cfgmodule_parse ( m_cmt );
    (void) cfgmodule_parse ( m_display );
    fuzz_cfgfile_read_values ( m_cmt );
    fuzz_cfgfile_read_values ( m_display );

    cfgroot_destroy ( r );
    cfgmodule_set_warning_handler ( NULL, NULL );
    (void) g_remove ( path );
    return 0;
}
