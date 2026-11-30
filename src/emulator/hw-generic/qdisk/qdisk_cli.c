/**
 * @file qdisk_cli.c
 * @brief CLI volby Quick Disku: --qd, --qd-readonly.
 *
 * Popis voleb a průběhu viz qdisk_cli.h. Výpisy pro uživatele jsou anglicky
 * (jádro emulátoru bez lokalizace).
 */

#include <stdio.h>
#include <glib.h>

#include "libs/sdlapp/sdlapp_options.h"
#include "mzarch/mzarch.h"
#include "automation.h"
#include "qdisk.h"
#include "qdisk_request.h"
#include "qdisk_cli.h"


/**
 * @brief Stav voleb (plní qdisk_cli_validate() v hlavním vlákně před startem
 *        emu vlákna, potom se jen čte).
 *
 * @invariant path != NULL jen se zadanou volbou `--qd` (UTF-8, g_malloc);
 *            is_dir platí jen při path != NULL.
 */
static struct {
    gchar *path;        /**< Cesta z --qd, NULL = nezadáno. */
    bool is_dir;        /**< true = adresář (virtuální QD), false = soubor obrazu. */
    bool readonly;      /**< --qd-readonly. */
} s_cli;


bool qdisk_cli_validate ( void ) {
    s_cli.readonly = sdlapp_option_present ( "--qd-readonly" );

    if ( !sdlapp_option_present ( "--qd" ) ) return true;
    if ( sdlapp_option_count ( "--qd" ) > 1 ) {
        fprintf ( stderr, "Error: --qd is given more than once\n" );
        return false;
    };
    gchar *path = mzarch_cli_option_value_utf8 ( "--qd" );
    if ( !path || !path[0] ) {
        fprintf ( stderr, "Error: --qd: missing Quick Disk image file or directory path\n" );
        g_free ( path );
        return false;
    };
    if ( g_file_test ( path, G_FILE_TEST_IS_DIR ) ) {
        s_cli.is_dir = true;
    } else if ( g_file_test ( path, G_FILE_TEST_IS_REGULAR ) ) {
        s_cli.is_dir = false;
    } else {
        fprintf ( stderr, "Error: --qd: Quick Disk image file or directory not found: %s\n", path );
        g_free ( path );
        return false;
    };
    s_cli.path = path;
    return true;
}


bool qdisk_cli_readonly ( void ) {
    return s_cli.readonly;
}


bool qdisk_cli_apply ( void ) {
    if ( !s_cli.path ) return true;

    int rc;
    if ( s_cli.is_dir ) {
        if ( !QDISK_TEST_CONNECTED || !QDISK_TEST_TYPE_VIRTUAL ) {
            ( void ) qdisk_apply_connection ( QDISK_REQ_VIRTUAL );
        };
    } else {
        if ( !QDISK_TEST_CONNECTED || !QDISK_TEST_TYPE_IMAGE ) {
            /* bez qdisk_open(): obraz z INI se neotevírá, hned ho nahradí
             * obraz z CLI (jako MCP emu_media_insert) */
            qdisk_switch_to_mz1f11_no_open ( );
        };
    };
    rc = qdisk_mount_path ( s_cli.path, s_cli.is_dir ? 1 : 0 );

    if ( ( rc == 0 ) && ( g_qdisk.status & QDSTS_IMG_READY ) ) {
        g_print ( "CLI --qd: %s %s inserted%s\n", s_cli.is_dir ? "directory" : "image", s_cli.path,
                 QDISK_TEST_IS_WRITE_PROTECTED ? " (write protected)" : "" );
        return true;
    };

    char *msg = g_strdup_printf ( s_cli.is_dir
                                  ? "--qd: cannot open the directory as a virtual Quick Disk: %s"
                                  : "--qd: cannot open Quick Disk image: %s", s_cli.path );
    fprintf ( stderr, "Error: %s\n", msg );
    automation_request_exit ( AUTOMATION_EXIT_ERROR, AUTOMATION_REASON_ERROR, msg, NULL );
    g_free ( msg );
    return false;
}
